#!/usr/bin/env python3
"""MIDI note edit+add (one undo step) and midi_note_preview over MCP on the Dummy backend.

  midi_note_add_test.py [--engine hypnomix/engine/engine-dev] [--port 5011] [--scratch DIR] [--keep]

Exit status: number of failed checks.
"""
import argparse
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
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
        body = json.dumps({
            "jsonrpc": "2.0",
            "id": self.n,
            "method": "tools/call",
            "params": {"name": name, "arguments": args or {}},
        }).encode()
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
        stdout=subprocess.PIPE,
        stderr=open(log, "a"),
        text=True,
        env=env,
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
            eng.wait(60)
        except subprocess.TimeoutExpired:
            eng.kill()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scratch", default="")
    ap.add_argument("--port", type=int, default=5011)
    ap.add_argument("--engine", default=str(TOP / "hypnomix" / "engine" / "engine-dev"))
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    auto_scratch = not a.scratch
    scr = Path(a.scratch) if a.scratch else Path(tempfile.mkdtemp(prefix="hx-midi-add-"))
    scr.mkdir(parents=True, exist_ok=True)
    sess_dir = scr / "Demo"
    if sess_dir.exists():
        shutil.rmtree(sess_dir)

    env = os.environ.copy()
    home_dir = scr / "home"
    hx_home = scr / "hx-home"
    hx_app_home = scr / "hx-app-home"
    for d in (home_dir, hx_home, hx_app_home):
        d.mkdir(parents=True, exist_ok=True)
    env["HOME"] = str(home_dir)
    env["HYPNOMIX_HOME"] = str(hx_home)
    env["HYPNOMIX_APP_HOME"] = str(hx_app_home)
    env["HYPNOMIX_DISKCARE"] = "off"

    log = scr / "engine.log"
    eng = start(a.engine, ["--new", str(sess_dir), "Demo"], a.port, log, env)
    if not check("engine starts", eng is not None, f"see {log}"):
        return 1

    try:
        mcp = MCP(a.port)

        # Create MIDI track "Keys" and add an ACE synth
        tr = mcp.call("tracks_add", {"type": "midi", "name": "Keys"})
        routes = tr.get("routes") or tr.get("tracks") or []
        track_id = None
        if isinstance(routes, list) and routes:
            track_id = routes[0].get("id") if isinstance(routes[0], dict) else routes[0]
        if not track_id:
            tl = mcp.call("tracks_list", {})
            for r in tl.get("tracks", []) + tl.get("routes", []):
                if r.get("name") == "Keys":
                    track_id = r.get("id")
                    break
        check("midi track created", bool(track_id), tr)

        avail = mcp.call("plugin_list_available", {"search": "Reasonable"})
        plugins = avail.get("plugins", [])
        synth = next((p for p in plugins if "Reasonable" in p.get("name", "")), plugins[0] if plugins else None)
        if synth:
            mcp.call("plugin_add_by_plugin_id", {"id": track_id, "pluginId": synth["pluginId"]})
            check("ACE synth added", True)
        else:
            check("ACE synth found", False, avail)

        # Create a 4-bar MIDI region
        reg = mcp.call("midi_region_add_bbt", {
            "trackId": track_id,
            "name": "Keys Clip",
            "startBar": 1, "startBeat": 1,
            "endBar": 5, "endBeat": 1,
        })
        region_id = reg.get("created", {}).get("regionId") or reg.get("region", {}).get("id") or reg.get("regionId") or reg.get("id")
        check("midi region created", bool(region_id), reg)

        # Add one initial note
        n0 = mcp.call("midi_note_add_region_beat", {
            "regionId": region_id,
            "note": 60,
            "velocity": 90,
            "channel": 1,
            "regionBeat": 0.0,
            "lengthBeats": 1.0,
        })
        n0_id = n0["added"]["noteId"]
        check("initial note added", isinstance(n0_id, int), n0)

        # 1. midi_note_edit with BOTH edits and add (including MPE channel 3) in ONE call / ONE undo step
        res = mcp.call("midi_note_edit", {
            "regionId": region_id,
            "edits": [
                {"noteId": n0_id, "deltaSemitones": 2, "velocity": 110},
            ],
            "add": [
                {"note": 64, "velocity": 100, "channel": 3, "startBeats": 1.0, "lengthBeats": 1.0},
                {"note": 67, "channel": 4, "start_beats": 2.0, "length_beats": 0.5},
            ],
        })
        added_ids = res.get("addedIds", [])
        added_note_ids = res.get("addedNoteIds", [])
        check("edit+add returns 2 new noteIds", len(added_ids) == 2 and added_ids == added_note_ids, res)
        check("summary counts changed=1 added=2", res["summary"]["changed"] == 1 and res["summary"]["added"] == 2, res["summary"])

        notes_after = mcp.call("midi_note_list", {"regionId": region_id})["notes"]
        by_id = {n["noteId"]: n for n in notes_after}
        check("total notes is 3", len(notes_after) == 3, notes_after)
        check("existing note edited", by_id[n0_id]["note"] == 62 and by_id[n0_id]["velocity"] == 110, by_id.get(n0_id))
        check("added note 1 keeps MPE channel 3", by_id[added_ids[0]]["note"] == 64 and by_id[added_ids[0]]["channel"] == 3, by_id.get(added_ids[0]))
        check("added note 2 keeps MPE channel 4 & default vel 100", by_id[added_ids[1]]["note"] == 67 and by_id[added_ids[1]]["channel"] == 4 and by_id[added_ids[1]]["velocity"] == 100, by_id.get(added_ids[1]))

        # Undo once: must remove both adds AND revert the edit together
        mcp.call("session_undo", {})
        notes_undone = mcp.call("midi_note_list", {"regionId": region_id})["notes"]
        check("single undo removes adds and reverts edit",
              len(notes_undone) == 1 and notes_undone[0]["noteId"] == n0_id
              and notes_undone[0]["note"] == 60 and notes_undone[0]["velocity"] == 90,
              notes_undone)

        # Redo once: must restore both adds and the edit
        mcp.call("session_redo", {})
        notes_redone = mcp.call("midi_note_list", {"regionId": region_id})["notes"]
        check("single redo restores adds and edit", len(notes_redone) == 3, notes_redone)

        # Add-only call (no edits) with snake_case region_id
        res2 = mcp.call("midi_note_edit", {
            "region_id": region_id,
            "add": [{"note": 72, "velocity": 80, "channel": 5, "start_beats": 3.0, "length_beats": 0.5}],
        })
        check("add-only call succeeds", len(res2.get("addedIds", [])) == 1, res2)

        # 2. midi_note_preview: returns ok and leaves session clean (dirty flag unchanged)
        mcp.call("session_save", {})
        info_before = mcp.call("session_list_snapshots", {})
        dirty_before = info_before.get("dirty")
        check("session clean after save", dirty_before is False, info_before)

        prev = mcp.call("midi_note_preview", {
            "track_id": track_id,
            "note": 60,
            "velocity": 100,
            "duration_ms": 100,
            "channel": 2,
        })
        check("midi_note_preview returns ok", prev.get("ok") is True and prev.get("durationMs") == 100, prev)
        time.sleep(0.2)
        info_after = mcp.call("session_list_snapshots", {})
        check("midi_note_preview leaves session clean", info_after.get("dirty") == dirty_before, info_after)

        # 3. Refusals for bad notes / velocities / durations / channels
        check("refuse edit empty", bool(mcp.error("midi_note_edit", {"regionId": region_id})))
        check("refuse add note > 127", bool(mcp.error("midi_note_edit", {"regionId": region_id, "add": [{"note": 128, "startBeats": 0, "lengthBeats": 1}]})))
        check("refuse add note < 0", bool(mcp.error("midi_note_edit", {"regionId": region_id, "add": [{"note": -1, "startBeats": 0, "lengthBeats": 1}]})))
        check("refuse add velocity > 127", bool(mcp.error("midi_note_edit", {"regionId": region_id, "add": [{"note": 60, "velocity": 128, "startBeats": 0, "lengthBeats": 1}]})))
        check("refuse add length <= 0", bool(mcp.error("midi_note_edit", {"regionId": region_id, "add": [{"note": 60, "startBeats": 0, "lengthBeats": 0}]})))
        check("refuse add channel 17", bool(mcp.error("midi_note_edit", {"regionId": region_id, "add": [{"note": 60, "channel": 17, "startBeats": 0, "lengthBeats": 1}]})))

        check("refuse preview note 128", bool(mcp.error("midi_note_preview", {"track_id": track_id, "note": 128, "velocity": 100})))
        check("refuse preview note -1", bool(mcp.error("midi_note_preview", {"track_id": track_id, "note": -1, "velocity": 100})))
        check("refuse preview velocity 128", bool(mcp.error("midi_note_preview", {"track_id": track_id, "note": 60, "velocity": 128})))
        check("refuse preview velocity -1", bool(mcp.error("midi_note_preview", {"track_id": track_id, "note": 60, "velocity": -1})))
        check("refuse preview duration 49", bool(mcp.error("midi_note_preview", {"track_id": track_id, "note": 60, "velocity": 100, "duration_ms": 49})))
        check("refuse preview duration 2001", bool(mcp.error("midi_note_preview", {"track_id": track_id, "note": 60, "velocity": 100, "duration_ms": 2001})))
        check("refuse preview channel 0", bool(mcp.error("midi_note_preview", {"track_id": track_id, "note": 60, "velocity": 100, "channel": 0})))
        check("refuse preview unknown arg", bool(mcp.error("midi_note_preview", {"track_id": track_id, "note": 60, "velocity": 100, "bogus": 1})))

    finally:
        stop(eng)
        if auto_scratch and not a.keep and fail == 0:
            shutil.rmtree(scr, ignore_errors=True)

    print(f"# {ok} passed, {fail} failed", flush=True)
    return fail


if __name__ == "__main__":
    sys.exit(main())
