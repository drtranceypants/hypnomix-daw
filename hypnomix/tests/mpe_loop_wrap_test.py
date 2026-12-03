#!/usr/bin/env python3
"""MPE loop wrap and mid-note export chase tests (eng-mpe-loop-wrap).

  mpe_loop_wrap_test.py [--engine hypnomix/engine/engine-dev] [--port 4948] --scratch DIR [--keep]

Tests:
  1. loop_wrap:
     - Silent Dummy backend with `--midi "8 in, 8 out, Loopback"`.
     - Src (MPE lower zone, 15 members) plays a clip with:
       * Before loop start (tick 960): ch 2 bend = +1.0 st (raw 8363), CC 74 = 55, pressure = 40;
         note on ch 2 spanning into the loop (ticks 960..2400).
       * At loop start (tick 1900): ch 3 note-on (key 64, ticks 1900..3000) with bend = -0.5 st,
         CC 74 = 80, pressure = 60.
       * Inside loop (tick 2600): ch 2 bend changes to +3.0 st, CC 74 = 100, pressure = 90.
     - Loop range ticks 1900..3400 (at 120 BPM, 48 kHz, 1920 PPQ -> 1 tick = 12.5 samples).
     - Src MIDI output wired to system:midi_playback_dummy_1 -> loopback -> system:midi_capture_dummy_1 -> Rec.
     - Read back with midi_monitor_get on Rec over 3 passes:
       * On every wrap (passes 2 and 3), the sustain-off (CC 64=0) / all-notes-off (CC 123=0)
         reset burst arrives BEFORE the first note-on of the new pass (ch 3 key 64).
       * On every wrap, ch 2's bend, CC 74, and channel pressure are restored to their
         in-force values at loop_start (bend=8363, CC 74=55, pressure=40) BEFORE ch 3's note-on.
       * Ch 4 plays only inside the loop (tick 2700, no reset after its note-off): on every wrap
         its bend, pressure and CC 74 go back to neutral (8192, 0, 64), nothing stale carries over.
  2. export_chase:
     - A MIDI track with a held note (ticks 0..3840) and pitch bend (+2.0 st) at tick 0,
       plus a built-in synth plugin.
     - Offline `track_bounce` starting mid-note (ticks 960..2880) produces non-silent audio
       (proving the held note and its controller state were chased after the export seek).

Exit status: number of failed checks (0 = all pass).
"""
import argparse, json, math, os, re, shutil, struct, sys, time, wave

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(HERE, "mpe"))
import mpe_smf, mpe_engine  # noqa: E402
from mpe_engine import NAME, EngineError  # noqa: E402

PPQ = mpe_smf.PPQ  # 1920
SR = 48000
SPB = SR // 2      # 24000 samples per beat at 120 BPM
SPT = SPB / PPQ    # 12.5 samples per tick


class Checks:
    def __init__(self):
        self.n_fail = 0
        self.n_ok = 0

    def ok(self, cond, what, detail=""):
        if cond:
            self.n_ok += 1
        else:
            self.n_fail += 1
        tag = "ok    " if cond else "FAIL  "
        print(f"   {tag}{what}" + (f"  [{detail}]" if detail else ""), flush=True)
        return cond


def poll_monitor_events(eng, rec_id, duration_s, since=0):
    """Collect all midi_monitor_get recent events over duration_s seconds."""
    events = []
    t_end = time.time() + duration_s
    while time.time() < t_end:
        res = eng.call("midi_monitor_get", {"track_id": rec_id, "since": since, "max_events": 256})
        evs = res.get("recent", [])
        if evs:
            events.extend(evs)
            since = res.get("nextSince", since + len(evs))
        time.sleep(0.03)
    return events


def run_loop_wrap(exe, port, scratch):
    print("== loop_wrap ==", flush=True)
    c = Checks()
    home = os.path.join(scratch, "home_loop")
    base = os.path.join(scratch, "base_loop", NAME)
    work = os.path.join(scratch, "work_loop", NAME)
    log = os.path.join(scratch, "loop_wrap.log")

    eng = mpe_engine.Engine(exe, port, home, log)
    mpe_engine.make_base(eng, base)

    # Build a synthetic MPE SMF:
    # - Before loop_start (1900): ch 2 has bend=+1.0st (raw 8363 on 48st range), CC 74=55, pressure=40,
    #   note 60 from 960..2400.
    # - At loop_start (1900): ch 3 has bend=-0.5st, CC 74=80, pressure=60, note 64 from 1900..3000.
    # - Inside loop (2600): ch 2 changes bend=+3.0st, CC 74=100, pressure=90.
    # - Loop range: 1900..3400 ticks (1500 ticks = 0.78125 beats = 0.390625 s at 120 BPM).
    spec = {
        "zone": "lower",
        "members": 15,
        "member_range": 48,
        "global_range": 2,
        "setup_tick": None,
        "end": 4 * PPQ,
        "notes": [
            {
                "ch": 2, "key": 60, "vel": 96, "on": 960, "off": 2400,
                "bend": 1.0, "slide": 55, "pressure": 40,
                "bend_curve": [(2600, 3.0)],
                "slide_curve": [(2600, 100)],
                "pressure_curve": [(2600, 90)],
            },
            {
                "ch": 3, "key": 64, "vel": 100, "on": 1900, "off": 3000,
                "bend": -0.5, "slide": 80, "pressure": 60,
            },
            # Inside the loop only, no reset after its note-off and nothing on ch 4 before loop
            # start: without the wrap's neutral values its bend/pressure/CC 74 would carry over.
            {
                "ch": 4, "key": 67, "vel": 90, "on": 2700, "off": 3200,
                "bend": 2.0, "slide": 90, "pressure": 70, "reset": False,
            },
        ],
    }
    raw_bend_ch2 = mpe_smf.bend14(1.0, 48)
    mid_path = os.path.join(scratch, "loop_wrap.mid")
    mpe_smf.write(mid_path, spec)

    # Prepare session with region at sample 0, Discrete interpolation
    snap = mpe_engine.prepare(base, work, mid_path, 4 * PPQ, region_at_ticks=0, discrete=True)
    loop_out, loop_in = "system:midi_playback_dummy_2", "system:midi_capture_dummy_2"
    x = open(snap).read()
    x = x.replace(f'<Connection other="{loop_out}"/>', "")
    x, k = re.subn(
        r'(<Port name="Src/midi_out 1" type="midi" direction="Output">)<Connection other="Rec/midi_in 1"/>',
        rf'\1<Connection other="{loop_out}"/>',
        x,
    )
    assert k == 1, "failed to re-point Src/midi_out 1 to loopback"
    open(snap, "w").write(x)

    eng.start(["--midi", "8 in, 8 out, Loopback", snap])
    try:
        ids = mpe_engine.tracks(eng)
        src_id, rec_id = ids["Src"], ids["Rec"]

        # Enable MPE on Src
        eng.call("track_set_mpe", {
            "track_id": src_id, "zone": "lower", "members": 15,
            "member_bend_range": 48, "global_bend_range": 2,
        })

        # Wire Rec input to loopback capture port
        eng.call("midi_track_connect_input", {
            "track_id": rec_id, "port": loop_in, "exclusive": True,
        })

        # Attach monitor and reset
        eng.call("midi_monitor_get", {"track_id": rec_id, "reset": True})

        # Set loop range 1900..3400 ticks (in samples)
        loop_start_samples = int(round(1900 * SPT))
        loop_end_samples = int(round(3400 * SPT))
        eng.call("transport_loop_location_samples", {"startSample": loop_start_samples, "endSample": loop_end_samples})
        eng.call("transport_loop_toggle", {})
        eng.call("transport_locate_sample", {"sample": loop_start_samples})
        time.sleep(0.15)

        # Drain any setup/locate events before rolling
        r0 = eng.call("midi_monitor_get", {"track_id": rec_id, "reset": True})
        since0 = r0.get("nextSince", 0)

        # Roll for ~4 passes (1 pass = 0.39s -> 1.7s captures 4+ passes)
        eng.call("transport_play", {})
        events = poll_monitor_events(eng, rec_id, 1.7, since=since0)
        eng.call("transport_stop", {})
        time.sleep(0.1)

        # Analyze events: find each ch 3 key 64 note-on (marks each pass start)
        pass_note_indices = [
            i for i, e in enumerate(events)
            if e.get("type") == "note_on" and e.get("ch") == 3 and e.get("key") == 64
        ]
        c.ok(len(pass_note_indices) >= 3, "captured at least 3 loop passes",
             f"found {len(pass_note_indices)} passes, total events={len(events)}")

        if len(pass_note_indices) >= 3:
            # Check wraps before pass 2 and pass 3 (or 2nd and 3rd wrapped passes)
            wrapped_passes = [
                p for p in range(1, len(pass_note_indices))
                if any(
                    e.get("type") == "note_off" and e.get("ch") == 3 and e.get("key") == 64
                    for e in events[pass_note_indices[p - 1] + 1 : pass_note_indices[p]]
                )
            ]
            c.ok(len(wrapped_passes) >= 2, "at least 2 complete loop wraps (3 passes)",
                 f"wrapped_passes={wrapped_passes}")
            for w_num, p_idx in enumerate(wrapped_passes[:2], start=2):
                prev_start = pass_note_indices[p_idx - 1]
                curr_start = pass_note_indices[p_idx]
                window = events[prev_start + 1 : curr_start]

                # 1. Reset burst (CC 64=0 and CC 123=0) must appear in window BEFORE curr_start
                cc123_in_window = [
                    e for e in window
                    if e.get("type") == "cc" and e.get("cc") == 123 and e.get("value") == 0
                ]
                cc64_in_window = [
                    e for e in window
                    if e.get("type") == "cc" and e.get("cc") == 64 and e.get("value") == 0
                ]
                c.ok(len(cc123_in_window) >= 16 and len(cc64_in_window) >= 16,
                     f"pass {w_num}: reset burst (CC 64=0, CC 123=0) arrives before pass note-on",
                     f"cc64={len(cc64_in_window)}, cc123={len(cc123_in_window)}")

                # 2. No CC 123 while ch 3 key 64 is sounding (between curr_start and its note_off)
                note_off_idx = next(
                    (j for j in range(curr_start + 1, len(events))
                     if events[j].get("type") == "note_off" and events[j].get("ch") == 3 and events[j].get("key") == 64),
                    len(events),
                )
                during_note = events[curr_start + 1 : note_off_idx]
                stray_cc123 = [
                    e for e in during_note
                    if e.get("type") == "cc" and e.get("cc") == 123
                ]
                c.ok(len(stray_cc123) == 0,
                     f"pass {w_num}: no late CC 123 while loop-start note is sounding",
                     f"stray={len(stray_cc123)}")

                # 3. Ch 2 controller state restored to loop_start values (bend, CC 74, pressure) before pass note-on
                ch2_bends = [e.get("value") for e in window if e.get("type") == "bend" and e.get("ch") == 2]
                ch2_cc74 = [e.get("value") for e in window if e.get("type") == "cc" and e.get("ch") == 2 and e.get("cc") == 74]
                ch2_pres = [e.get("value") for e in window if e.get("type") == "pressure" and e.get("ch") == 2]

                c.ok(bool(ch2_bends) and ch2_bends[-1] == raw_bend_ch2,
                     f"pass {w_num}: ch 2 pitch bend restored to loop_start ({raw_bend_ch2}) before note-on",
                     f"last={ch2_bends[-1] if ch2_bends else None}")
                c.ok(bool(ch2_cc74) and ch2_cc74[-1] == 55,
                     f"pass {w_num}: ch 2 CC 74 restored to loop_start (55) before note-on",
                     f"last={ch2_cc74[-1] if ch2_cc74 else None}")
                c.ok(bool(ch2_pres) and ch2_pres[-1] == 40,
                     f"pass {w_num}: ch 2 channel pressure restored to loop_start (40) before note-on",
                     f"last={ch2_pres[-1] if ch2_pres else None}")

                # 4. Ch 4 (moved only inside the loop) goes back to neutral at the wrap: no stale
                #    bend / pressure / CC 74 carried into the next pass
                ch4_bends = [e.get("value") for e in window if e.get("type") == "bend" and e.get("ch") == 4]
                ch4_cc74 = [e.get("value") for e in window if e.get("type") == "cc" and e.get("ch") == 4 and e.get("cc") == 74]
                ch4_pres = [e.get("value") for e in window if e.get("type") == "pressure" and e.get("ch") == 4]
                c.ok(bool(ch4_bends) and ch4_bends[-1] == 8192,
                     f"pass {w_num}: ch 4 pitch bend back to centre (8192) at the wrap",
                     f"bends={ch4_bends}")
                c.ok(bool(ch4_cc74) and ch4_cc74[-1] == 64,
                     f"pass {w_num}: ch 4 CC 74 back to 64 at the wrap",
                     f"cc74={ch4_cc74}")
                c.ok(bool(ch4_pres) and ch4_pres[-1] == 0,
                     f"pass {w_num}: ch 4 channel pressure back to 0 at the wrap",
                     f"pressure={ch4_pres}")
    finally:
        eng.stop()
    return c


def wav_rms(path):
    """Parse RIFF WAV (including BWF/float32/PCM16/PCM24) and return RMS."""
    data = open(path, "rb").read()
    if len(data) < 12 or data[:4] not in (b"RIFF", b"RF64"):
        return 0.0
    pos = 12
    fmt_tag = bits = 0
    pcm = b""
    while pos + 8 <= len(data):
        cid = data[pos : pos + 4]
        csz = struct.unpack_from("<I", data, pos + 4)[0]
        body = data[pos + 8 : pos + 8 + csz]
        if cid == b"fmt " and len(body) >= 16:
            fmt_tag, _nch, _sr, _br, _ba, bits = struct.unpack_from("<HHIIHH", body, 0)
        elif cid == b"data":
            pcm = body
        pos += 8 + csz + (csz & 1)
    if not pcm:
        return 0.0
    if fmt_tag == 3 and bits == 32:
        n = len(pcm) // 4
        samples = struct.unpack(f"<{n}f", pcm[: n * 4])
        scale = 1.0
    elif fmt_tag == 1 and bits == 16:
        n = len(pcm) // 2
        samples = struct.unpack(f"<{n}h", pcm[: n * 2])
        scale = 32768.0
    elif fmt_tag == 1 and bits == 24:
        samples = [int.from_bytes(pcm[i : i + 3], "little", signed=True) for i in range(0, len(pcm) - 2, 3)]
        scale = 8388608.0
    else:
        return 0.0
    return math.sqrt(sum((s / scale) ** 2 for s in samples) / len(samples)) if samples else 0.0


def run_export_chase(exe, port, scratch):
    print("== export_chase ==", flush=True)
    c = Checks()
    home = os.path.join(scratch, "home_exp")
    base = os.path.join(scratch, "base_exp", NAME)
    work = os.path.join(scratch, "work_exp", NAME)
    log = os.path.join(scratch, "export_chase.log")

    eng = mpe_engine.Engine(exe, port, home, log)
    mpe_engine.make_base(eng, base)

    # Single held note from tick 0..3840 (2 beats = 1.0 s) on ch 1 with pitch bend
    spec = {
        "zone": "lower",
        "members": 15,
        "member_range": 2,
        "global_range": 2,
        "setup_tick": None,
        "end": 2 * PPQ,
        "notes": [
            {
                "ch": 1, "key": 60, "vel": 100, "on": 0, "off": 2 * PPQ,
                "bend": 2.0, "slide": 64, "pressure": 50,
            },
        ],
    }
    mid_path = os.path.join(scratch, "export_chase.mid")
    mpe_smf.write(mid_path, spec)
    mpe_engine.prepare(base, work, mid_path, 2 * PPQ, region_at_ticks=0, discrete=True)

    eng.start([work, NAME])
    try:
        ids = mpe_engine.tracks(eng)
        src_id = ids["Src"]

        # Find Reasonable Synth (built-in LV2 synth that requires no soundfont)
        avail = eng.call("plugin_list_available", {"type": "lv2"})
        plugins = avail.get("plugins", [])
        synth = None
        for p in plugins:
            name = (p.get("name") or "").lower()
            if "reasonable" in name:
                synth = p
                break
        if not synth:
            for p in plugins:
                name = (p.get("name") or "").lower()
                if "general midi" in name or "synth" in name:
                    synth = p
                    break
        if not synth:
            c.ok(False, "found built-in LV2 synth for track_bounce", f"available={len(plugins)}")
            return c

        eng.call("plugin_add_by_plugin_id", {
            "id": src_id, "pluginId": synth["pluginId"],
        })

        # Bounce mid-note: ticks 960..2880 (0.25s..0.75s, strictly inside note 0..3840)
        start_s = int(round(960 * SPT))
        end_s = int(round(2880 * SPT))
        out_wav = os.path.join(scratch, "mid_note_bounce.wav")
        res = eng.call("track_bounce", {
            "track_id": src_id,
            "path": out_wav,
            "start_samples": start_s,
            "end_samples": end_s,
            "bit_depth": 16,
            "wait_ms": 15000,
        })
        wav_path = res.get("path", out_wav)
        exists = os.path.isfile(wav_path)
        c.ok(exists, "mid-note track_bounce produced WAV file", wav_path)
        if exists:
            rms = wav_rms(wav_path)
            c.ok(rms > 0.001,
                 "mid-note track_bounce audio is non-silent (chased held note)",
                 f"rms={rms:.5f}, synth={synth.get('name')}, state={res.get('state')}, size={os.path.getsize(wav_path)}")
    finally:
        eng.stop()
    return c


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=4948)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    if os.path.exists(args.scratch):
        shutil.rmtree(args.scratch)
    os.makedirs(args.scratch, exist_ok=True)

    c1 = run_loop_wrap(args.engine, args.port, args.scratch)
    c2 = run_export_chase(args.engine, args.port + 1, args.scratch)
    total_fail = c1.n_fail + c2.n_fail
    total_ok = c1.n_ok + c2.n_ok
    print(f"\nSummary: {total_ok} passed, {total_fail} failed", flush=True)
    if not args.keep:
        shutil.rmtree(args.scratch, ignore_errors=True)
    sys.exit(total_fail)


if __name__ == "__main__":
    main()
