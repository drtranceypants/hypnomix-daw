#!/usr/bin/env python3
"""MIDI CC, pitch bend and pressure over MCP: midi_cc_list, midi_cc_write, midi_cc_clear, on the Dummy backend.

  midi_cc_test.py [--engine hypnomix/engine/engine-dev] [--port 5013] [--scratch DIR] [--keep]

A new session "Demo" with a MIDI track and MIDI region. Checks:
  empty      fresh region has 0 controller lists
  cc_ramp    write a mod-wheel (CC 1) ramp on ch 1, read back with midi_cc_list
  bend       write a pitch-bend curve (-8192..8191) on ch 1, read back
  range      replace-range keeps points outside start_beats..end_beats
  mpe        per-note MPE expression on member channel 2 (discrete bend + CC 74) survives writes to channel 1
  clear      midi_cc_clear removes a range or whole list
  undo_redo  each write and clear is one undo step (session_undo / session_redo)
  persist    save, stop, reopen: CC and bend lists survive and SMF file on disk contains the MIDI events;
             midi_note_get_json also reads the region cleanly
Exit status: number of failed checks.
"""
import argparse, json, os, shutil, signal, subprocess, sys, tempfile, time, urllib.request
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
    eng = subprocess.Popen([engine, "--backend", "None (Dummy)", "--port", str(port), "--no-websockets",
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
            print(line.strip())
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
            eng.wait(10)


def find_list(lists, channel, kind, controller=None):
    for item in lists:
        if item.get("channel") == channel and item.get("kind") == kind:
            if kind != "cc" or item.get("controller") == controller:
                return item
    return None


def pts_close(got, want, tol=1e-3):
    if len(got) != len(want):
        return False
    for g, (wb, wv) in zip(got, want):
        if abs(g["beat"] - wb) > tol or abs(g["value"] - wv) > tol:
            return False
    return True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=str(TOP / "hypnomix/engine/engine-dev"))
    ap.add_argument("--port", type=int, default=5013)
    ap.add_argument("--scratch", default="")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    own_scratch = not args.scratch
    scr = Path(args.scratch) if args.scratch else Path(tempfile.mkdtemp(prefix="hx-midi-cc-"))
    scr.mkdir(parents=True, exist_ok=True)
    sess = scr / "Demo"
    log = scr / "engine.log"

    env = os.environ.copy()
    env["HOME"] = str(scr / "home")
    env["HYPNOMIX_HOME"] = str(scr / "hx-home")
    env["HYPNOMIX_APP_HOME"] = str(scr / "hx-app")
    env["HYPNOMIX_DISKCARE"] = "off"
    for k in ("HOME", "HYPNOMIX_HOME", "HYPNOMIX_APP_HOME"):
        Path(env[k]).mkdir(parents=True, exist_ok=True)

    eng = start(args.engine, ["--new", str(sess), "Demo"], args.port, log, env)
    if not check("engine started", eng is not None, f"see {log}"):
        sys.exit(1)

    try:
        mcp = MCP(args.port)

        # Create MIDI track + 4-bar MIDI region + one note
        tr = mcp.call("tracks_add", {"type": "midi", "name": "Keys", "count": 1})
        routes = tr.get("created", {}).get("routes") or []
        track_id = routes[0]["id"] if routes else ""
        check("midi track created", bool(track_id), tr)

        reg = mcp.call("midi_region_add_bbt", {
            "trackId": track_id, "name": "Lead",
            "startBar": 1, "startBeat": 1, "endBar": 5, "endBeat": 1,
        })
        region_id = reg.get("created", {}).get("regionId") or reg.get("regionId") or ""
        check("midi region created", bool(region_id), reg)

        mcp.call("midi_note_add_region_beat", {
            "regionId": region_id, "note": 60, "velocity": 100, "channel": 1,
            "regionBeat": 0.0, "lengthBeats": 4.0,
        })

        # 1. Empty region
        r0 = mcp.call("midi_cc_list", {"region_id": region_id})
        check("empty region has 0 cc lists", r0.get("count") == 0 and r0.get("lists") == [], r0)

        # 2. Write mod-wheel (CC 1) ramp and read back
        w1 = mcp.call("midi_cc_write", {
            "region_id": region_id, "channel": 1, "kind": "cc", "controller": 1,
            "mode": "replace-all",
            "points": [{"beat": 0.0, "value": 0}, {"beat": 2.0, "value": 64}, {"beat": 4.0, "value": 127}],
        })
        check("mod-wheel write undoable", w1.get("undoable") is True and w1.get("pointCount") == 3, w1)

        l1 = mcp.call("midi_cc_list", {"region_id": region_id})
        cc1 = find_list(l1["lists"], 1, "cc", 1)
        check("mod-wheel ramp read back", cc1 is not None and pts_close(cc1["points"], [(0.0, 0), (2.0, 64), (4.0, 127)]), l1)

        # 3. Write pitch-bend list (-8192..8191) and read back
        w2 = mcp.call("midi_cc_write", {
            "region_id": region_id, "channel": 1, "kind": "bend",
            "mode": "replace-all",
            "points": [{"beat": 0.0, "value": 0}, {"beat": 1.0, "value": 4096}, {"beat": 2.0, "value": -4096}, {"beat": 3.0, "value": 0}],
        })
        check("pitch-bend write undoable", w2.get("undoable") is True and w2.get("pointCount") == 4, w2)

        l2 = mcp.call("midi_cc_list", {"region_id": region_id, "include_pressure": False})
        bend1 = find_list(l2["lists"], 1, "bend")
        check("pitch-bend read back", bend1 is not None and pts_close(bend1["points"], [(0.0, 0), (1.0, 4096), (2.0, -4096), (3.0, 0)]), l2)

        # 4. replace-range keeps outside points
        w3 = mcp.call("midi_cc_write", {
            "region_id": region_id, "channel": 1, "kind": "cc", "controller": 1,
            "mode": "replace-range", "start_beats": 1.0, "end_beats": 3.0,
            "points": [{"beat": 1.5, "value": 100}, {"beat": 2.5, "value": 20}],
        })
        check("replace-range wrote 2 and removed 1", w3.get("written") == 2 and w3.get("removed") == 1, w3)
        l3 = mcp.call("midi_cc_list", {"region_id": region_id, "controllers": [1], "include_bend": False, "include_pressure": False})
        cc1_r = find_list(l3["lists"], 1, "cc", 1)
        check("replace-range kept outside points", cc1_r is not None and pts_close(cc1_r["points"], [(0.0, 0), (1.5, 100), (2.5, 20), (4.0, 127)]), l3)

        # 5. MPE member channel (ch 2 discrete bend + CC 74) survives writes to ch 1
        mcp.call("midi_cc_write", {
            "region_id": region_id, "channel": 2, "kind": "bend", "discrete": True,
            "mode": "replace-all",
            "points": [{"beat": 0.5, "value": 2048}, {"beat": 1.5, "value": -2048}],
        })
        mcp.call("midi_cc_write", {
            "region_id": region_id, "channel": 2, "kind": "cc", "controller": 74, "discrete": True,
            "mode": "replace-all",
            "points": [{"beat": 0.5, "value": 90}],
        })
        # Now overwrite ch 1 bend completely
        mcp.call("midi_cc_write", {
            "region_id": region_id, "channel": 1, "kind": "bend",
            "mode": "replace-all",
            "points": [{"beat": 0.0, "value": 0}, {"beat": 4.0, "value": 8191}],
        })
        lmpe = mcp.call("midi_cc_list", {"region_id": region_id, "channels": [2]})
        ch2_bend = find_list(lmpe["lists"], 2, "bend")
        ch2_cc74 = find_list(lmpe["lists"], 2, "cc", 74)
        check("MPE ch 2 bend survived ch 1 write (discrete)", ch2_bend is not None and ch2_bend["interpolation"] == "discrete" and pts_close(ch2_bend["points"], [(0.5, 2048), (1.5, -2048)]), lmpe)
        check("MPE ch 2 CC 74 survived ch 1 write (discrete)", ch2_cc74 is not None and ch2_cc74["interpolation"] == "discrete" and pts_close(ch2_cc74["points"], [(0.5, 90)]), lmpe)

        # 6. Clear range on CC 1, then undo/redo
        c1 = mcp.call("midi_cc_clear", {
            "region_id": region_id, "channel": 1, "kind": "cc", "controller": 1,
            "start_beats": 1.0, "end_beats": 3.0,
        })
        check("clear range removed 2 points", c1.get("removed") == 2 and c1.get("pointCount") == 2 and c1.get("undoable") is True, c1)
        lc1 = mcp.call("midi_cc_list", {"region_id": region_id, "channels": [1], "controllers": [1], "include_bend": False, "include_pressure": False})
        check("after clear range, outside points remain", pts_close(find_list(lc1["lists"], 1, "cc", 1)["points"], [(0.0, 0), (4.0, 127)]), lc1)

        # Undo clear -> 4 points back
        mcp.call("session_undo", {})
        lu1 = mcp.call("midi_cc_list", {"region_id": region_id, "channels": [1], "controllers": [1], "include_bend": False, "include_pressure": False})
        check("undo clear restored 4 points", pts_close(find_list(lu1["lists"], 1, "cc", 1)["points"], [(0.0, 0), (1.5, 100), (2.5, 20), (4.0, 127)]), lu1)

        # Redo clear -> 2 points again
        mcp.call("session_redo", {})
        lr1 = mcp.call("midi_cc_list", {"region_id": region_id, "channels": [1], "controllers": [1], "include_bend": False, "include_pressure": False})
        check("redo clear removed 2 points again", pts_close(find_list(lr1["lists"], 1, "cc", 1)["points"], [(0.0, 0), (4.0, 127)]), lr1)

        # Undo clear + undo ch1 bend write -> ch1 bend back to 4 points
        mcp.call("session_undo", {})  # undo clear
        mcp.call("session_undo", {})  # undo ch1 bend replace-all
        lb_undo = mcp.call("midi_cc_list", {"region_id": region_id, "channels": [1], "include_pressure": False})
        check("undo ch1 bend write restored 4-point bend", pts_close(find_list(lb_undo["lists"], 1, "bend")["points"], [(0.0, 0), (1.0, 4096), (2.0, -4096), (3.0, 0)]), lb_undo)
        mcp.call("session_redo", {})  # redo ch1 bend replace-all
        lb_redo = mcp.call("midi_cc_list", {"region_id": region_id, "channels": [1], "include_pressure": False})
        check("redo ch1 bend write restored 2-point bend", pts_close(find_list(lb_redo["lists"], 1, "bend")["points"], [(0.0, 0), (4.0, 8191)]), lb_redo)

        # Refusal checks
        check("refuse out-of-range CC value", bool(mcp.error("midi_cc_write", {
            "region_id": region_id, "channel": 1, "kind": "cc", "controller": 1,
            "points": [{"beat": 0.0, "value": 200}],
        })))
        check("refuse out-of-range bend value", bool(mcp.error("midi_cc_write", {
            "region_id": region_id, "channel": 1, "kind": "bend",
            "points": [{"beat": 0.0, "value": 9000}],
        })))

        # 7. Save, stop, reopen, verify persistence + SMF bytes + midi_note_get_json
        mcp.call("session_save", {})
        stop(eng)
        eng = None

        # Check SMF .mid file on disk actually has CC 1 (0xB0 0x01) and pitch bend (0xE0)
        mid_files = list((sess / "interchange" / "Demo" / "midifiles").glob("*.mid"))
        check("SMF .mid file exists on disk", len(mid_files) >= 1, mid_files)
        if mid_files:
            raw = mid_files[0].read_bytes()
            check("SMF contains ch1 CC 1 (0xB0 0x01) and ch1 bend (0xE0)", b"\xb0\x01" in raw and b"\xe0" in raw, f"len={len(raw)}")

        eng = start(args.engine, [str(sess / "Demo.ardour")], args.port, log, env)
        if not check("engine reopened", eng is not None, f"see {log}"):
            sys.exit(1)

        mcp2 = MCP(args.port)
        lp = mcp2.call("midi_cc_list", {"region_id": region_id})
        check("reopen preserved ch1 CC 1", pts_close(find_list(lp["lists"], 1, "cc", 1)["points"], [(0.0, 0), (1.5, 100), (2.5, 20), (4.0, 127)]), lp)
        check("reopen preserved ch1 bend", pts_close(find_list(lp["lists"], 1, "bend")["points"], [(0.0, 0), (4.0, 8191)]), lp)
        check("reopen preserved ch2 MPE bend", pts_close(find_list(lp["lists"], 2, "bend")["points"], [(0.5, 2048), (1.5, -2048)]), lp)

        nj = mcp2.call("midi_note_get_json", {"regionId": region_id})
        check("midi_note_get_json reads region cleanly", bool(nj), nj)

    finally:
        stop(eng)
        if own_scratch and not args.keep:
            shutil.rmtree(scr, ignore_errors=True)

    print(f"# {ok} ok, {fail} failed", flush=True)
    sys.exit(fail)


if __name__ == "__main__":
    main()
