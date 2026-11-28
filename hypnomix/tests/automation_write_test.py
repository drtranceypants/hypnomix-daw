#!/usr/bin/env python3
"""Automation recording over MCP (write/touch/latch), on the Dummy backend.

  automation_write_test.py [--engine hypnomix/engine/engine-dev] [--port 5080] --scratch DIR [--keep]

A new session "Demo" with one audio track ("Lead"). Checks:
  1. Touch mode: set gain lane to touch, start transport, move fader at 3 points over ~1 s, stop.
     automation_get returns >= 2 points and state == 'touch'; automation_list reports state == 'touch'.
  2. Write mode with no moves: set gain lane to write, roll ~0.6 s with no fader moves, stop.
     automation_get returns >= 2 points forming a flat line; automation_list reports state == 'write'.
  3. Latch mode: set gain lane to latch, roll, move fader, stop.
     automation_get returns >= 2 points and state == 'latch'.
  4. Unknown state gives JSON-RPC error code -32602.

Exit status: number of failed checks.
"""
import argparse, json, os, shutil, signal, subprocess, sys, time, urllib.request
from pathlib import Path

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


def start(engine, args, port, log):
    eng = subprocess.Popen(
        [engine, "--backend", "None (Dummy)", "--port", str(port), "--no-websockets",
         "--parent-pid", str(os.getpid())] + args,
        stdout=subprocess.PIPE, stderr=open(log, "a"), text=True,
    )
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
            eng.wait(30)
        except subprocess.TimeoutExpired:
            eng.kill()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default="hypnomix/engine/engine-dev")
    ap.add_argument("--port", type=int, default=5080)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    scr = Path(a.scratch)
    if scr.exists():
        shutil.rmtree(scr)
    scr.mkdir(parents=True)
    sess = scr / "Demo"
    log = scr / "engine.log"

    eng = start(a.engine, ["--new", str(sess), "Demo"], a.port, log)
    if not check("engine started", eng is not None, f"see {log}"):
        return 1

    try:
        m = MCP(a.port)
        # Create an audio track
        m.call("tracks_add", {"type": "audio", "name": "Lead", "count": 1})
        tl = m.call("tracks_list", {"includeHidden": True}).get("tracks", [])
        tr = next((t for t in tl if t.get("name") == "Lead"), {})
        tid = str(tr.get("id", ""))
        check("created Lead track", bool(tid), tl)

        # Unknown state -> -32602
        bad = m.raw("automation_set_state", {"track_id": tid, "control": "gain", "state": "bogus"})
        check("unknown mode returns -32602",
              "error" in bad and bad["error"].get("code") == -32602, bad)

        # 1. Touch mode: 3 fader moves over ~1 s while rolling
        st = m.call("automation_set_state", {"track_id": tid, "control": "gain", "state": "touch"})
        check("set state touch", st.get("state") == "touch", st)

        al = m.call("automation_list", {"track_id": tid})
        gain_ctl = next((c for c in al.get("controls", []) if c.get("control") == "gain"), {})
        check("automation_list reports touch", gain_ctl.get("state") == "touch", gain_ctl)

        m.call("transport_locate", {"sample": 0})
        m.call("transport_play", {})
        time.sleep(0.15)
        m.call("track_set_fader_db", {"id": tid, "db": -3.0})
        time.sleep(0.35)
        m.call("track_set_fader_db", {"id": tid, "db": -9.0})
        time.sleep(0.35)
        m.call("track_set_fader_db", {"id": tid, "db": -1.5})
        time.sleep(0.25)
        m.call("transport_stop", {})
        time.sleep(0.15)

        ag = m.call("automation_get", {"track_id": tid, "control": "gain"})
        pts = ag.get("pointList", [])
        check("touch recorded >= 2 points", len(pts) >= 2, f"got {len(pts)}: {pts[:5]}")
        check("touch state reads back", ag.get("state") == "touch", ag.get("state"))
        vals = [p["value"] for p in pts if p.get("value") is not None]
        check("touch recorded varied gain values",
              len(vals) >= 2 and (max(vals) - min(vals)) > 1.0, vals[:10])

        # 2. Write mode with no moves leaves a flat line
        m.call("automation_clear", {"track_id": tid, "control": "gain"})
        m.call("track_set_fader_db", {"id": tid, "db": -6.0})
        st_w = m.call("automation_set_state", {"track_id": tid, "control": "gain", "state": "write"})
        check("set state write", st_w.get("state") == "write", st_w)

        al_w = m.call("automation_list", {"track_id": tid})
        gain_w = next((c for c in al_w.get("controls", []) if c.get("control") == "gain"), {})
        check("automation_list reports write", gain_w.get("state") == "write", gain_w)

        m.call("transport_locate", {"sample": 0})
        m.call("transport_play", {})
        time.sleep(0.6)
        m.call("transport_stop", {})
        time.sleep(0.15)

        ag_w = m.call("automation_get", {"track_id": tid, "control": "gain"})
        pts_w = ag_w.get("pointList", [])
        vals_w = [p["value"] for p in pts_w if p.get("value") is not None]
        check("write mode with no moves leaves >= 2 points", len(pts_w) >= 2, pts_w)
        check("write mode with no moves is flat",
              len(vals_w) >= 2 and (max(vals_w) - min(vals_w)) < 0.25, vals_w[:10])

        # 3. Latch mode records fader move while rolling
        m.call("automation_clear", {"track_id": tid, "control": "gain"})
        st_l = m.call("automation_set_state", {"track_id": tid, "control": "gain", "state": "latch"})
        check("set state latch", st_l.get("state") == "latch", st_l)
        m.call("transport_locate", {"sample": 0})
        m.call("transport_play", {})
        time.sleep(0.2)
        m.call("track_set_fader_db", {"id": tid, "db": -12.0})
        time.sleep(0.4)
        m.call("transport_stop", {})
        time.sleep(0.15)

        ag_l = m.call("automation_get", {"track_id": tid, "control": "gain"})
        pts_l = ag_l.get("pointList", [])
        check("latch recorded >= 2 points", len(pts_l) >= 2, pts_l)
        check("latch state reads back", ag_l.get("state") == "latch", ag_l.get("state"))
    finally:
        stop(eng)
        if not a.keep and fail == 0:
            shutil.rmtree(scr, ignore_errors=True)

    print(f"# {ok} passed, {fail} failed", flush=True)
    return fail


if __name__ == "__main__":
    sys.exit(main())
