#!/usr/bin/env python3
"""Retroactive Capture MIDI test (port 5043, Dummy backend with MIDI loopback).

  capture_midi_test.py [--engine hypnomix/engine/engine-dev] [--port 5043] --scratch DIR [--keep]

Uses the Dummy backend with --midi "8 in, 8 out, Loopback", as in mpe_input_test.py:
a Src track plays a known note file into the loopback while a Rec track listens with
monitoring on and record off. Checks:
  - midi_capture_status before and after playback
  - midi_capture with transport stopped (lands at playhead snapped to nearest bar;
    notes match pitch, velocity, relative timing within 1 tick; clears the ring)
  - midi_capture with transport rolling (lands at original timeline positions)
  - 2 s phrase split (only the most recent phrase is captured)
  - midi_capture_clear empties the ring
  - undo removes the captured region in one step
  - refusals on bus / audio track / bad arguments
"""
import argparse
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import time
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(HERE, "mpe"))
import mpe_smf, mpe_engine  # noqa: E402

mpe_engine.NAME = "Demo"  # session folder and snapshot name used by mpe_engine.prepare

PPQ = mpe_smf.PPQ
BAR = 4 * PPQ
LOOP_OUT, LOOP_IN = "system:midi_playback_dummy_2", "system:midi_capture_dummy_2"

results = []


def check(name, ok, detail=""):
    results.append({"check": name, "ok": bool(ok), "detail": detail})
    print(("PASS " if ok else "FAIL ") + name + (": " + detail if detail else ""), flush=True)
    return ok


class Engine(mpe_engine.Engine):
    def __init__(self, exe, port, home, log, extra=()):
        super().__init__(exe, port, home, log)
        self.extra = list(extra)

    def start(self, args, timeout=120):
        for i in range(60):
            sk = socket.socket()
            sk.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            try:
                sk.bind(("127.0.0.1", self.port))
                break
            except OSError:
                if i == 59:
                    raise mpe_engine.EngineError("port %d is in use" % self.port)
                time.sleep(0.5)
            finally:
                sk.close()
        os.makedirs(self.home, exist_ok=True)
        env = dict(os.environ, HOME=self.home, XDG_CONFIG_HOME=os.path.join(self.home, ".config"),
                   HYPNOMIX_HOME=os.path.join(self.home, "hx"),
                   HYPNOMIX_APP_HOME=os.path.join(self.home, "hx-app"),
                   HYPNOMIX_DISKCARE="off")
        cmd = [self.exe, "--backend", "None (Dummy)", "--port", str(self.port), "--no-websockets",
               "--parent-pid", str(os.getpid())] + self.extra + list(args)
        with open(self.log, "a") as f:
            f.write("\n--- start " + " ".join(cmd) + "\n")
        self.proc = subprocess.Popen(cmd, stdout=open(self.log, "a"), stderr=subprocess.STDOUT, env=env)
        t0 = time.time()
        while time.time() - t0 < timeout:
            txt = open(self.log).read().split("--- start")[-1]
            if "HYPNOMIX-ENGINE READY" in txt:
                return
            if "HYPNOMIX-ENGINE ERROR" in txt or self.proc.poll() is not None:
                self.stop()
                raise mpe_engine.EngineError("engine did not start: " + txt[-600:])
            time.sleep(0.2)
        self.stop()
        raise mpe_engine.EngineError("engine did not get ready in %d s" % timeout)

    def call_raw(self, name, args=None, timeout=60):
        self.n += 1
        body = json.dumps({"jsonrpc": "2.0", "id": self.n, "method": "tools/call",
                           "params": {"name": name, "arguments": args or {}}}).encode()
        req = urllib.request.Request(f"http://127.0.0.1:{self.port}/mcp", data=body,
                                     headers={"Content-Type": "application/json"})
        return json.loads(urllib.request.urlopen(req, timeout=timeout).read())


def is_error(r):
    if "error" in r:
        return True
    return bool(r.get("result", {}).get("isError"))


def note(ch, key, vel, on, off):
    return {"ch": ch, "key": key, "vel": vel, "on": on, "off": off, "bend": 0.0, "slide": 64, "pressure": 0}


# Simple phrase: 3 notes across 1.5 beats (at 120 BPM = 0.75 s)
SPEC_PHRASE = {
    "zone": "lower", "members": 15, "setup_tick": None, "end": BAR,
    "notes": [
        note(2, 60, 100, 0, PPQ // 2),
        note(3, 64, 90, PPQ // 2, PPQ),
        note(4, 67, 110, PPQ, PPQ + PPQ // 2),
    ],
}

# Two phrases separated by > 2 s (at 120 BPM, 6 beats = 3.0 s)
SPEC_TWO_PHRASES = {
    "zone": "lower", "members": 15, "setup_tick": None, "end": 3 * BAR,
    "notes": [
        note(2, 60, 100, 0, PPQ // 2),
        note(3, 72, 105, 7 * PPQ, 7 * PPQ + PPQ // 2),
        note(4, 76, 95, 7 * PPQ + PPQ // 2, 8 * PPQ),
    ],
}


# One note held for 3 s (6 beats at 120 BPM) with no other events while it sounds: the silence
# rule must not split it from its own note-off
SPEC_HELD = {
    "zone": "lower", "members": 15, "setup_tick": None, "end": 3 * BAR,
    "notes": [
        note(2, 62, 100, 0, 6 * PPQ),
    ],
}


def get_regions(eng, track_id):
    r = eng.call("track_get_regions", {"id": track_id})
    return r.get("regions", [])


def get_notes(eng, region_id):
    r = eng.call("midi_note_list", {"regionId": region_id})
    return r.get("notes", [])


def wait_transport_sample(eng, target_sample, timeout=25.0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        st = eng.call("transport_get_state")
        pos = st.get("positionSamples", st.get("playheadSample", 0))
        if pos >= target_sample:
            return
        time.sleep(0.1)


def run_tests(a, scratch):
    home = os.path.join(scratch, "home")
    log = os.path.join(scratch, "engine.log")
    eng = Engine(a.engine, a.port, home, log, extra=["--midi", "8 in, 8 out, Loopback"])

    base = os.path.join(scratch, "base", "Demo")
    os.makedirs(os.path.dirname(base), exist_ok=True)
    eng.start(["--new", "--rate", "48000", base, "Demo"])
    try:
        eng.call("tracks_add", {"type": "midi", "name": "Src", "count": 1})
        eng.call("tracks_add", {"type": "midi", "name": "Rec", "count": 1})
        eng.call("tracks_add", {"type": "audio", "name": "Audio1", "count": 1})
        ids = mpe_engine.tracks(eng)
        rec = ids["Rec"]
        aud = ids["Audio1"]
        mst = [t for t in eng.call("tracks_list").get("tracks", []) if t.get("name") == "Master"]

        # Refusals: audio track, master bus, unknown track, bad args
        check("refused: audio track status", is_error(eng.call_raw("midi_capture_status", {"track_id": aud})))
        check("refused: audio track capture", is_error(eng.call_raw("midi_capture", {"track_id": aud})))
        check("refused: audio track clear", is_error(eng.call_raw("midi_capture_clear", {"track_id": aud})))
        if mst:
            check("refused: master bus capture", is_error(eng.call_raw("midi_capture", {"track_id": mst[0]["id"]})))
        check("refused: bad track_id", is_error(eng.call_raw("midi_capture_status", {"track_id": "abc"})))
        check("refused: bad at mode", is_error(eng.call_raw("midi_capture", {"track_id": rec, "at": "nowhere"})))
        check("refused: capture when empty", is_error(eng.call_raw("midi_capture", {"track_id": rec})))

        st0 = eng.call("midi_capture_status", {"track_id": rec})
        check("initial status is empty and not capturable",
              st0.get("events") == 0 and st0.get("capturable") is False, json.dumps(st0))
        eng.call("session_save")
    finally:
        eng.stop()

    # Scenario 1: Rolling capture (original_time), stopped capture (playhead -> nearest bar), undo, clear
    d1 = os.path.join(scratch, "sc1", "Demo")
    mid1 = os.path.join(scratch, "phrase.mid")
    mpe_smf.write(mid1, SPEC_PHRASE)
    snap1 = mpe_engine.prepare(base, d1, mid1, SPEC_PHRASE["end"], BAR, discrete=True)
    x = open(snap1).read().replace('<Connection other="%s"/>' % LOOP_OUT, "")
    x, k = re.subn(r'(<Port name="Src/midi_out 1" type="midi" direction="Output">)<Connection other="Rec/midi_in 1"/>',
                   r'\1<Connection other="%s"/>' % LOOP_OUT, x)
    check("sc1: Src routed to loopback", k == 1)
    open(snap1, "w").write(x)

    eng.start([snap1])
    try:
        ids = mpe_engine.tracks(eng)
        rec = ids["Rec"]
        eng.call("midi_track_connect_input", {"track_id": rec, "port": LOOP_IN, "exclusive": True})
        eng.call("track_set_rec_enable", {"id": rec, "value": False})
        eng.call("midi_capture_clear", {"track_id": rec})

        # Play Src while Rec is NOT recording (monitoring input only)
        eng.call("transport_locate_sample", {"sample": 0})
        eng.call("transport_play")
        time.sleep(3.5)
        eng.call("transport_stop")
        time.sleep(0.3)

        st = eng.call("midi_capture_status", {"track_id": rec})
        check("sc1: status sees captured notes", st.get("capturable") is True and st.get("noteOns", 0) >= 3,
              json.dumps(st))

        # Capture at original_time (transport was rolling during playback)
        cap = eng.call("midi_capture", {"track_id": rec})
        check("sc1: rolling capture uses original_time", cap.get("mode") == "original_time" and cap.get("noteOns") == 3,
              json.dumps(cap))
        # At 120 BPM, 1 bar = 2.0 s = 96000 samples (Src region starts at BAR)
        check("sc1: original_time lands near bar 2 (96000 samples)",
              abs(cap.get("startSample", 0) - 96000) < 4800, "startSample=%s" % cap.get("startSample"))
        st_after = eng.call("midi_capture_status", {"track_id": rec})
        check("sc1: capture cleared the ring", st_after.get("events") == 0 and st_after.get("capturable") is False)

        notes = get_notes(eng, cap["regionId"])
        pitches = sorted(n.get("note", n.get("pitch")) for n in notes)
        vels = sorted(n.get("velocity", n.get("vel")) for n in notes)
        check("sc1: captured notes match pitches and velocities",
              pitches == [60, 64, 67] and vels == [90, 100, 110], json.dumps(notes)[:300])

        starts = sorted(n.get("startRegionBeats") for n in notes)
        check("sc1: relative timing within 1 tick (0, 0.5, 1.0 beats)",
              len(starts) == 3 and all(abs(x - y) <= 1.0 / PPQ + 1e-9 for x, y in zip(starts, [0.0, 0.5, 1.0])),
              "starts=%s" % starts)

        # Undo removes the captured region in one step
        eng.call("session_undo")
        regs = get_regions(eng, rec)
        check("sc1: undo removes captured region in one step",
              all(r.get("regionId", r.get("id")) != cap["regionId"] for r in regs), "regions=%d" % len(regs))

        # Play again, then capture with at='playhead' when playhead is at 2.2s (snaps to bar 2 = 96000)
        eng.call("midi_capture_clear", {"track_id": rec})
        eng.call("transport_locate_sample", {"sample": 0})
        eng.call("transport_play")
        time.sleep(3.5)
        eng.call("transport_stop")
        time.sleep(0.3)
        eng.call("transport_locate_sample", {"sample": 105600})  # 2.2 s -> nearest bar is bar 2 (96000)
        cap_ph = eng.call("midi_capture", {"track_id": rec, "at": "playhead"})
        check("sc1: playhead capture snaps to nearest bar (96000)",
              cap_ph.get("mode") == "playhead" and abs(cap_ph.get("startSample", 0) - 96000) < 100,
              json.dumps(cap_ph))

        cap_ph_notes = len(get_notes(eng, cap_ph["regionId"]))

        # trim_silence false keeps the lead-in from the bar the first note was played in
        eng.call("transport_locate_sample", {"sample": 0})
        eng.call("transport_play")
        time.sleep(3.5)
        eng.call("transport_stop")
        time.sleep(0.3)
        cap_nt = eng.call("midi_capture", {"track_id": rec, "at": "original_time", "trim_silence": False})
        lead = cap_nt.get("leadInSamples", -1)
        nt_starts = sorted(n.get("startRegionBeats") for n in get_notes(eng, cap_nt["regionId"]))
        check("sc1: trim_silence false starts on the bar (96000) and keeps the lead-in",
              abs(cap_nt.get("startSample", 0) - 96000) <= 1 and 0 <= lead < 4800 and len(nt_starts) == 3
              and abs(nt_starts[0] - lead / 24000.0) <= 1.0 / PPQ + 1e-9,
              "cap=%s starts=%s" % (json.dumps(cap_nt), nt_starts))
        check("refused: trim_silence not a boolean",
              is_error(eng.call_raw("midi_capture", {"track_id": rec, "trim_silence": "maybe"})))
        check("refused: unknown argument", is_error(eng.call_raw("midi_capture", {"track_id": rec, "bogus": 1})))

        # Clear test
        eng.call("transport_locate_sample", {"sample": 0})
        eng.call("transport_play")
        time.sleep(3.5)
        eng.call("transport_stop")
        time.sleep(0.3)
        clr = eng.call("midi_capture_clear", {"track_id": rec})
        st_clr = eng.call("midi_capture_status", {"track_id": rec})
        check("sc1: midi_capture_clear empties ring",
              clr.get("cleared") is True and st_clr.get("events") == 0, json.dumps(clr))
        eng.call("session_save")
    finally:
        eng.stop()

    # The captured region and its notes survive a save and reopen
    eng.start([snap1])
    try:
        rec = mpe_engine.tracks(eng)["Rec"]
        ids_after = [r.get("regionId", r.get("id")) for r in get_regions(eng, rec)]
        kept = cap_ph["regionId"] in ids_after
        n_after = len(get_notes(eng, cap_ph["regionId"])) if kept else -1
        check("sc1: captured region and notes survive save and reopen",
              kept and n_after == cap_ph_notes == 3, "kept=%s notes=%s/%s" % (kept, n_after, cap_ph_notes))
    finally:
        eng.stop()

    # Scenario 2: 2 s phrase split
    d2 = os.path.join(scratch, "sc2", "Demo")
    mid2 = os.path.join(scratch, "two_phrases.mid")
    mpe_smf.write(mid2, SPEC_TWO_PHRASES)
    snap2 = mpe_engine.prepare(base, d2, mid2, SPEC_TWO_PHRASES["end"], BAR, discrete=True)
    x2 = open(snap2).read().replace('<Connection other="%s"/>' % LOOP_OUT, "")
    x2, k2 = re.subn(r'(<Port name="Src/midi_out 1" type="midi" direction="Output">)<Connection other="Rec/midi_in 1"/>',
                     r'\1<Connection other="%s"/>' % LOOP_OUT, x2)
    open(snap2, "w").write(x2)

    eng.start([snap2])
    try:
        ids = mpe_engine.tracks(eng)
        rec = ids["Rec"]
        eng.call("midi_track_connect_input", {"track_id": rec, "port": LOOP_IN, "exclusive": True})
        eng.call("track_set_rec_enable", {"id": rec, "value": False})
        eng.call("midi_capture_clear", {"track_id": rec})

        eng.call("transport_locate_sample", {"sample": 0})
        eng.call("transport_play")
        wait_transport_sample(eng, 13 * 24000)  # 4 beats lead + 8 beats phrase + 1 beat margin
        eng.call("transport_stop")
        time.sleep(0.3)

        cap2 = eng.call("midi_capture", {"track_id": rec})
        notes2 = get_notes(eng, cap2["regionId"])
        pitches2 = sorted(n.get("note", n.get("pitch")) for n in notes2)
        check("sc2: 2 s phrase split captures only the second phrase (pitches 72, 76)",
              cap2.get("noteOns") == 2 and pitches2 == [72, 76],
              "cap=%s notes=%s" % (json.dumps(cap2), pitches2))
    finally:
        eng.stop()

    # Scenario 3: a note held longer than 2 s stays in one phrase with its note-off
    d3 = os.path.join(scratch, "sc3", "Demo")
    mid3 = os.path.join(scratch, "held.mid")
    mpe_smf.write(mid3, SPEC_HELD)
    snap3 = mpe_engine.prepare(base, d3, mid3, SPEC_HELD["end"], BAR, discrete=True)
    x3 = open(snap3).read().replace('<Connection other="%s"/>' % LOOP_OUT, "")
    x3, k3 = re.subn(r'(<Port name="Src/midi_out 1" type="midi" direction="Output">)<Connection other="Rec/midi_in 1"/>',
                     r'\1<Connection other="%s"/>' % LOOP_OUT, x3)
    open(snap3, "w").write(x3)

    eng.start([snap3])
    try:
        rec = mpe_engine.tracks(eng)["Rec"]
        eng.call("midi_track_connect_input", {"track_id": rec, "port": LOOP_IN, "exclusive": True})
        eng.call("track_set_rec_enable", {"id": rec, "value": False})
        eng.call("midi_capture_clear", {"track_id": rec})
        eng.call("transport_locate_sample", {"sample": 0})
        eng.call("transport_play")
        wait_transport_sample(eng, 11 * 24000)  # 4 beats lead + 6 beats held note + 1 beat margin
        eng.call("transport_stop")
        time.sleep(0.3)
        cap3 = eng.call("midi_capture", {"track_id": rec})
        notes3 = get_notes(eng, cap3["regionId"])
        lens3 = [n.get("lengthBeats") for n in notes3]
        check("sc3: a note held over 3 s is captured whole (about 6 beats)",
              k3 == 1 and cap3.get("noteOns") == 1 and len(notes3) == 1 and abs((lens3[0] or 0) - 6.0) <= 2.0 / PPQ,
              "cap=%s lengths=%s" % (json.dumps(cap3), lens3))
    finally:
        eng.stop()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=5043)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()
    scratch = os.path.abspath(a.scratch)
    if os.path.exists(scratch):
        shutil.rmtree(scratch)
    os.makedirs(scratch)
    try:
        run_tests(a, scratch)
    except Exception as e:
        check("capture_midi_test ran", False, repr(e))
    finally:
        if not a.keep:
            shutil.rmtree(scratch, ignore_errors=True)
    fails = sum(1 for r in results if not r["ok"])
    print("# %d checks, %d failed" % (len(results), fails))
    return fails


if __name__ == "__main__":
    sys.exit(main())
