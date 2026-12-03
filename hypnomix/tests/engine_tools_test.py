#!/usr/bin/env python3
"""session_autosave, track_set_gain, engine health fields and the tool-name error barrier, over MCP on the Dummy backend.

  engine_tools_test.py [--engine hypnomix/engine/engine-dev] [--port 5016] --scratch DIR [--keep]

Checks, on a new Demo session:
  autosave   session_autosave writes <snapshot>.pending, leaves the session dirty, keeps the snapshot name and does not
             touch the main .ardour file; with path it also writes a copy there; refuses the session's own file and a
             relative path; works while the transport is rolling
  gain       track_set_gain by id and by name, clamps to the fader's range, refuses a missing track and a bad number
  health     engine_get_latency carries dsp_load (0..100) and xruns (integer, never goes down)
  barrier    a handler that throws (a badly typed argument) answers with a JSON-RPC error that has the request id and
             names the tool
Exit status: number of failed checks.
"""
import argparse
import hashlib
import json
import os
import shutil
import signal
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

TOP = Path(__file__).resolve().parents[2]
ok = fail = 0


def check(name, cond, detail=""):
    global ok, fail
    if cond:
        ok += 1
        print(f"ok   - {name}", flush=True)
    else:
        fail += 1
        print(f"FAIL - {name} {str(detail)[:700]}", flush=True)
    return cond


class MCP:
    def __init__(self, port):
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.n = 0

    def raw(self, name, args=None, timeout=60):
        self.n += 1
        body = json.dumps({"jsonrpc": "2.0", "id": self.n, "method": "tools/call",
                           "params": {"name": name, "arguments": args or {}}}).encode()
        req = urllib.request.Request(self.url, body, {"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return json.loads(r.read())

    def call(self, name, args=None, timeout=60):
        res = self.raw(name, args, timeout)
        if "error" in res:
            raise RuntimeError(f"{name}: {res['error'].get('message')}")
        r = res["result"]
        if r.get("isError"):
            raise RuntimeError(f"{name}: {r.get('content')}")
        return r.get("structuredContent", r)

    def error(self, name, args=None):
        res = self.raw(name, args)
        if "error" in res:
            return res["error"].get("message", "error")
        return json.dumps(res["result"].get("content")) if res["result"].get("isError") else ""


def start(engine, args, port, log, env):
    eng = subprocess.Popen(
        [engine, "--backend", "None (Dummy)", "--port", str(port), "--no-websockets",
         "--parent-pid", str(os.getpid())] + args,
        stdout=subprocess.PIPE, stderr=open(log, "a"), text=True, env=env)
    t0 = time.time()
    while time.time() - t0 < 180:
        line = eng.stdout.readline()
        if not line:
            break
        if line.startswith("HYPNOMIX-ENGINE READY"):
            return eng
        if line.startswith("HYPNOMIX-ENGINE ERROR"):
            print(line.strip(), flush=True)
            break
    eng.kill()
    return None


def stop(eng):
    if eng and eng.poll() is None:
        eng.send_signal(signal.SIGTERM)
        try:
            eng.wait(60)
        except subprocess.TimeoutExpired:
            eng.kill()


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--port", type=int, default=5016)
    ap.add_argument("--engine", default=str(TOP / "hypnomix" / "engine" / "engine-dev"))
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    scr = Path(a.scratch).expanduser().resolve()
    if scr.exists():
        shutil.rmtree(scr)
    scr.mkdir(parents=True)
    env = os.environ.copy()
    env["HOME"] = str(scr / "home")
    env["HYPNOMIX_HOME"] = str(scr / "hx_home")
    env["HYPNOMIX_APP_HOME"] = str(scr / "hx_app_home")
    env["HYPNOMIX_DISKCARE"] = "off"
    (scr / "home").mkdir()

    sess = scr / "Demo"
    eng = start(a.engine, ["--new", "--rate", "48000", str(sess), "Demo"], a.port, scr / "engine.log", env)
    if not check("engine READY on new Demo session", eng is not None):
        return 1
    m = MCP(a.port)
    try:
        main_file = sess / "Demo.ardour"
        pending = sess / "Demo.pending"

        # ---------------------------------------------------------------- autosave
        m.call("tracks_add", {"name": "SavedTrack", "type": "audio", "inputChannels": 1, "outputChannels": 2})
        m.call("session_save")
        main_hash = sha(main_file)
        m.call("tracks_add", {"name": "UnsavedTrack", "type": "audio", "inputChannels": 1, "outputChannels": 2})
        info0 = m.call("session_list_snapshots")
        check("autosave: session is dirty before", info0.get("dirty") is True and info0.get("current") == "Demo", info0)

        r = m.call("session_autosave")
        check("autosave: result path is the .pending file", r.get("path") == str(pending) and r.get("pendingPath") == str(pending), r)
        check("autosave: result shape", r.get("snapshotName") == "Demo" and r.get("dirty") is True and r.get("bytes", 0) > 0, r)
        check("autosave: .pending holds the unsaved edit", pending.is_file() and "UnsavedTrack" in pending.read_text(errors="replace"))
        check("autosave: main session file untouched", sha(main_file) == main_hash)
        info1 = m.call("session_list_snapshots")
        check("autosave: session still dirty, same snapshot", info1.get("dirty") is True and info1.get("current") == "Demo", info1)
        check("autosave: still one snapshot file", sorted(p.name for p in sess.glob("*.ardour")) == ["Demo.ardour"],
              sorted(p.name for p in sess.glob("*.ardour")))

        dest = scr / "out" / "Demo.autosave.ardour"
        dest.parent.mkdir()
        r2 = m.call("session_autosave", {"path": str(dest)})
        txt = dest.read_text(errors="replace") if dest.is_file() else ""
        check("autosave: path argument writes the copy", r2.get("path") == str(dest) and "<Session" in txt and "UnsavedTrack" in txt, r2)
        check("autosave: no temp file left", not Path(str(dest) + ".tmp").exists())
        check("autosave: main file still untouched", sha(main_file) == main_hash)
        e = m.error("session_autosave", {"path": str(main_file)})
        check("autosave: refuses the session's own file", "own file" in e, e)
        e = m.error("session_autosave", {"path": "relative.ardour"})
        check("autosave: refuses a relative path", "absolute" in e, e)
        e = m.error("session_autosave", {"bogus": 1})
        check("autosave: refuses unknown arguments", "Unknown argument" in e, e)

        m.call("transport_play")
        time.sleep(0.5)
        r3 = m.call("session_autosave", {"path": str(dest)})
        st = m.call("transport_get_state")
        check("autosave: works while rolling", bool(r3.get("path")) and st.get("state") == "rolling", (r3, st))
        m.call("transport_stop")

        m.call("session_save")
        check("autosave: a normal save still works and writes the main file", sha(main_file) != main_hash)

        # ---------------------------------------------------------------- track_set_gain
        t = m.call("tracks_add", {"name": "GainTrack", "type": "audio", "inputChannels": 1, "outputChannels": 2})
        tid = (t.get("tracks") or [t])[0].get("id") or t.get("id")
        if not tid:
            tid = next(x["id"] for x in m.call("tracks_list").get("tracks", []) if x.get("name") == "GainTrack")
        g = m.call("track_set_gain", {"id": str(tid), "db": -6})
        check("gain: set -6 dB by id", abs(g.get("db", 99) + 6.0) < 0.1 and g.get("clamped") is False, g)
        f = m.call("track_get_fader", {"id": str(tid)})
        check("gain: track_get_fader agrees", abs(float(f.get("db", 99)) + 6.0) < 0.1, f)
        g = m.call("track_set_gain", {"name": "GainTrack", "db": 20})
        check("gain: +20 dB is clamped to the fader range, by name", g.get("clamped") is True and 5.9 <= g.get("db", 0) <= 6.1, g)
        g = m.call("track_set_gain", {"id": str(tid), "gain_db": -400})
        check("gain: far below the floor is clamped to silence", g.get("clamped") is True and g.get("db") <= -190, g)
        check("gain: unknown track refused", "not found" in m.error("track_set_gain", {"id": "99999999", "db": 0}).lower())
        check("gain: non-number refused", "number" in m.error("track_set_gain", {"id": str(tid), "db": "loud"}))
        check("gain: missing db refused", "Missing db" in m.error("track_set_gain", {"id": str(tid)}))

        # ---------------------------------------------------------------- health fields
        l1 = m.call("engine_get_latency")
        check("health: dsp_load is a percentage", isinstance(l1.get("dsp_load"), (int, float)) and 0 <= l1["dsp_load"] <= 100, l1.get("dsp_load"))
        check("health: xruns is an integer", isinstance(l1.get("xruns"), int) and l1["xruns"] >= 0, l1.get("xruns"))
        check("health: existing fields kept", all(k in l1 for k in ("sample_rate", "buffer_size", "backend", "io_latency_ms")), list(l1))
        time.sleep(0.5)
        l2 = m.call("engine_get_latency")
        check("health: xruns never goes down", l2.get("xruns", -1) >= l1.get("xruns", 0))

        # ---------------------------------------------------------------- error barrier
        res = m.raw("transport_set_record_enable", {})   # its handler reads a required argument that is missing: it throws
        err = res.get("error") or {}
        check("barrier: a throwing handler answers with a JSON-RPC error carrying the request id", res.get("id") == m.n and err.get("code") in (-32602, -32603), res)
        check("barrier: the message names the tool", "record_enable" in err.get("message", ""), err)
        check("barrier: engine alive afterwards", "sampleRate" in m.call("session_get_info"))
    finally:
        stop(eng)
        if not a.keep:
            shutil.rmtree(scr, ignore_errors=True)

    print(f"# engine_tools_test: {ok} ok, {fail} failed", flush=True)
    return min(fail, 125)


if __name__ == "__main__":
    sys.exit(main())
