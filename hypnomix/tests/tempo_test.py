#!/usr/bin/env python3
"""The tempo map over MCP (LIVE_GAPS #15): tempo_get_map, tempo_set_points, tempo_set_meter, on the Dummy backend.

  tempo_test.py [--engine hypnomix/engine/engine-dev] [--port 4973] --scratch DIR [--keep]

A new session "Demo" (120 BPM, 4/4). Checks, each printed:

  read       the new session's map: one tempo (120, bar 1), one meter (4/4), no BBT markers
  write      replace-all with a ramp: bar 5 at 100, bar 9 ramping 100 -> 140, bar 13 at 140; every point lands at
             the time the tempo math gives (a ramp is linear in tempo over its beats), within 2 ms
  refuse     tempos outside 20-400 BPM, a ramp with no later point, replace-all with no point at bar 1, two
             points on one beat, bar and time together, unknown arguments; nothing changes
  undo       one call is one undo step (session_undo / session_redo)
  range      replace-range by bars keeps the points outside; a point given in seconds lands on the nearest beat;
             note_type 8 counts eighths; the transport reads the new tempo where it stands
  meter      tempo_set_meter 3/4 from bar 3 moves later bars; removing it is one undo step
  persist    save, stop, reopen: the same map (ramp included)
Exit status: number of failed checks.
"""
import argparse, json, math, os, shutil, signal, subprocess, sys, time, urllib.request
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


def start(engine, args, port, log):
    eng = subprocess.Popen([engine, "--backend", "None (Dummy)", "--port", str(port), "--no-websockets",
                            "--parent-pid", str(os.getpid())] + args,
                           stdout=subprocess.PIPE, stderr=open(log, "a"), text=True)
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


def near(a, b, tol):
    return a is not None and b is not None and abs(a - b) <= tol


def at_bar(mp, bar, beat=1):
    return next((t for t in mp["tempos"] if t["bbt"]["bar"] == bar and t["bbt"]["beat"] == beat), None)


def summary(mp):
    return [(t["bbt"]["bar"], t["bbt"]["beat"], round(t["time"], 4), round(t["bpm"], 3), round(t["bpmEnd"], 3)) for t in mp["tempos"]]


def ramp_secs(quarters, b0, b1):
    """Seconds a ramp linear in tempo over `quarters` beats takes from b0 to b1 BPM (quarter notes)."""
    if abs(b1 - b0) < 1e-9:
        return quarters * 60.0 / b0
    return quarters / (b1 - b0) * math.log(b1 / b0) * 60.0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--port", type=int, default=4973)
    ap.add_argument("--engine", default=str(TOP / "hypnomix" / "engine" / "engine-dev"))
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    scr = Path(a.scratch).expanduser().resolve()
    if scr.exists():
        shutil.rmtree(scr)
    scr.mkdir(parents=True)
    sess = scr / "Demo"
    log = scr / "engine.log"
    eng = start(a.engine, ["--new", "--rate", "48000", str(sess), "Demo"], a.port, log)
    if not check("engine READY on a new session", eng is not None):
        return 1
    m = MCP(a.port)
    try:
        sr = int(m.call("session_get_info").get("sampleRate") or 48000)
        # ---------------------------------------------------------------- read
        mp0 = m.call("tempo_get_map")
        check("read: one tempo at bar 1, 120 BPM, not ramped", len(mp0["tempos"]) == 1 and mp0["tempos"][0]["bbt"]["bar"] == 1
              and near(mp0["tempos"][0]["bpm"], 120, 1e-6) and not mp0["tempos"][0]["ramped"], mp0["tempos"])
        check("read: one meter 4/4, no BBT markers", len(mp0["meters"]) == 1 and mp0["meters"][0]["divisionsPerBar"] == 4
              and mp0["meters"][0]["noteValue"] == 4 and mp0["bbtMarkers"] == [], mp0["meters"])

        # ---------------------------------------------------------------- write
        P = [{"bar": 1, "bpm": 120}, {"bar": 5, "bpm": 100}, {"bar": 9, "bpm": 100, "bpm_end": 140}, {"bar": 13, "bpm": 140}]
        r = m.call("tempo_set_points", {"points": P, "mode": "replace-all"})
        check("write: replace-all answers with the new map, undoable", r["undoable"] is True and len(r["tempos"]) == 4, summary(r))
        mp = m.call("tempo_get_map")
        t5, t9, t13 = at_bar(mp, 5), at_bar(mp, 9), at_bar(mp, 13)
        e5, e9 = 16 * 0.5, 16 * 0.5 + 16 * 0.6
        e13 = e9 + ramp_secs(16, 100, 140)
        check("write: bar 5 at 8.000 s (16 beats of 120)", t5 and near(t5["time"], e5, 0.002), summary(mp))
        check("write: bar 9 at 17.600 s, ramped 100 -> 140", t9 and near(t9["time"], e9, 0.002) and t9["ramped"]
              and near(t9["bpm"], 100, 1e-3) and near(t9["bpmEnd"], 140, 1e-3), t9)
        check(f"write: bar 13 at {e13:.4f} s (the ramp's 16 beats, linear in tempo)", t13 and near(t13["time"], e13, 0.002), t13)
        check("write: sample positions match the times", all(abs(t["sample"] - t["time"] * sr) <= 1.5 for t in mp["tempos"]),
              [(t["sample"], t["time"]) for t in mp["tempos"]])
        ref = summary(mp)

        # ---------------------------------------------------------------- refuse
        for what, args, word in (
                ("a tempo under 20 BPM", {"points": [{"bar": 2, "bpm": 10}]}, "20 to 400"),
                ("a tempo over 400 BPM", {"points": [{"bar": 2, "bpm": 500}]}, "20 to 400"),
                ("a ramp end over 400 BPM", {"points": [{"bar": 2, "bpm": 120, "bpm_end": 401}]}, "20 to 400"),
                ("a ramp on the last point", {"points": [{"bar": 20, "bpm": 120, "bpm_end": 130}]}, "no later tempo point"),
                ("replace-all with no point at bar 1", {"points": [{"bar": 3, "bpm": 120}], "mode": "replace-all"}, "bar 1"),
                ("two points on one beat", {"points": [{"bar": 3, "bpm": 120}, {"time": 4.0, "bpm": 100}]}, "same beat"),
                ("bar and time together", {"points": [{"bar": 3, "time": 2.0, "bpm": 120}]}, "not both"),
                ("a fractional beat", {"points": [{"bar": 3, "beat": 1.5, "bpm": 120}]}, "whole number"),
                ("an unknown argument", {"points": [{"bar": 3, "bpm": 120}], "ramp": True}, "Unknown argument"),
                ("an unknown point field", {"points": [{"bar": 3, "bpm": 120, "curve": 1}]}, "Unknown point field"),
                ("a point outside the range", {"points": [{"bar": 3, "bpm": 120}], "start_bar": 5, "end_bar": 6}, "outside"),
                ("note_type 3", {"points": [{"bar": 3, "bpm": 120, "note_type": 3}]}, "note_type")):
            e = m.error("tempo_set_points", args)
            check("refuse: " + what, word in e, e)
        check("refuse: the map is unchanged", summary(m.call("tempo_get_map")) == ref, summary(m.call("tempo_get_map")))

        # ---------------------------------------------------------------- undo
        m.call("session_undo")
        check("undo: back to one tempo of 120", summary(m.call("tempo_get_map")) == summary(mp0), summary(m.call("tempo_get_map")))
        m.call("session_redo")
        check("redo: the four points again", summary(m.call("tempo_get_map")) == ref, summary(m.call("tempo_get_map")))

        # ---------------------------------------------------------------- range
        r = m.call("tempo_set_points", {"points": [{"bar": 5, "bpm": 90}], "start_bar": 5, "end_bar": 8})
        mp = m.call("tempo_get_map")
        t5, t9 = at_bar(mp, 5), at_bar(mp, 9)
        check("range: bar 5 now 90, one point replaced", t5 and near(t5["bpm"], 90, 1e-3) and r["removed"] == 1, summary(mp))
        check("range: bar 9 keeps its 100 -> 140 ramp and moves to 8 + 16 x 2/3 s", t9 and t9["ramped"] and near(t9["bpmEnd"], 140, 1e-3)
              and near(t9["time"], 8 + 16 * 60 / 90, 0.002), t9)
        r = m.call("tempo_set_points", {"points": [{"time": 4.1, "bpm": 110}]})
        t3 = at_bar(m.call("tempo_get_map"), 3)
        check("range: a point at 4.1 s lands on the nearest beat (bar 3 beat 1, 4.000 s)", t3 and near(t3["time"], 4.0, 1e-4)
              and near(t3["bpm"], 110, 1e-3), summary(m.call("tempo_get_map")))
        r = m.call("tempo_set_points", {"points": [{"bar": 3, "bpm": 240, "note_type": 8}]})
        t3 = at_bar(r, 3)
        check("range: note_type 8 at 240 is 120 quarter notes a minute", t3 and t3["noteType"] == 8 and near(t3["quarterBpm"], 120, 1e-3), t3)
        m.call("transport_locate_sample", {"sample": int(10.0 * sr)})
        ts = m.call("session_get_info")
        check("range: the session reads 90 BPM at the playhead, 10 s (bar 5 .. 9)", near(ts.get("tempoBpm"), 90, 0.01), ts)

        # ---------------------------------------------------------------- meter
        before = m.call("tempo_get_map")
        r = m.call("tempo_set_meter", {"bar": 3, "divisions_per_bar": 3, "note_value": 4})
        print("     under 3/4 from bar 3:", summary(r))
        check("meter: 3/4 from bar 3", len(r["meters"]) == 2 and r["meters"][1]["bbt"]["bar"] == 3 and r["meters"][1]["divisionsPerBar"] == 3,
              r["meters"])
        e = m.error("tempo_set_meter", {"bar": 1, "remove": True})
        check("meter: the first meter cannot be removed", "first meter" in e, e)
        for what, args, word in (
                ("0 divisions refused", {"bar": 4, "divisions_per_bar": 0}, "1 to 99"),
                ("100 divisions refused", {"bar": 4, "divisions_per_bar": 100}, "1 to 99"),
                ("note_value 32 refused", {"bar": 4, "divisions_per_bar": 4, "note_value": 32}, "1, 2, 4, 8 or 16"),
                ("note_value 3 refused", {"bar": 4, "divisions_per_bar": 4, "note_value": 3}, "1, 2, 4, 8 or 16")):
            e = m.error("tempo_set_meter", args)
            check("meter: " + what, word in e, e)
        m.call("session_undo")
        check("meter: undo puts the map back", summary(m.call("tempo_get_map")) == summary(before) and len(m.call("tempo_get_map")["meters"]) == 1)
        m.call("session_redo")
        r = m.call("tempo_set_meter", {"bar": 3, "remove": True})
        check("meter: remove the change at bar 3", len(r["meters"]) == 1, r["meters"])
        m.call("session_undo")
        check("meter: the remove is one undo step", len(m.call("tempo_get_map")["meters"]) == 2)
        m.call("tempo_set_meter", {"bar": 3, "remove": True})
        for dpb, nv in ((1, 1), (33, 2), (40, 4), (77, 8), (99, 16)):
            r = m.call("tempo_set_meter", {"bar": 4, "divisions_per_bar": dpb, "note_value": nv})
            m4 = next((x for x in r["meters"] if x["bbt"]["bar"] == 4), None)
            check(f"meter: {dpb}/{nv} at bar 4 accepted",
                  m4 is not None and m4["divisionsPerBar"] == dpb and m4["noteValue"] == nv,
                  r["meters"])

        # ---------------------------------------------------------------- persist
        ref_map = m.call("tempo_get_map")
        ref = summary(ref_map)
        ref_meters = [(x["bbt"]["bar"], x["divisionsPerBar"], x["noteValue"]) for x in ref_map["meters"]]
        m.call("session_save")
        stop(eng)
        eng = start(a.engine, [str(sess), "Demo"], a.port, log)
        if not check("reopen: engine READY", eng is not None):
            return fail
        got_map = m.call("tempo_get_map")
        got = summary(got_map)
        got_meters = [(x["bbt"]["bar"], x["divisionsPerBar"], x["noteValue"]) for x in got_map["meters"]]
        check("persist: the same tempo map after reopening (ramp included)", got == ref and got_meters == ref_meters,
              (ref, got, ref_meters, got_meters))
    except Exception as e:  # noqa: BLE001
        check("no exception", False, repr(e))
    finally:
        stop(eng)
        if not a.keep and fail == 0:
            shutil.rmtree(scr, ignore_errors=True)
    print(f"# {ok} ok, {fail} failed")
    return fail


if __name__ == "__main__":
    sys.exit(main())
