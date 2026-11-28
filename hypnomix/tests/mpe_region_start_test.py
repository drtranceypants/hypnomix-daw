#!/usr/bin/env python3
"""MIDI region start controller state for Discrete lists (split / front trim), on the silent backend.

  mpe_region_start_test.py [--engine hypnomix/engine/engine-dev] [--port 5104] --scratch DIR [--only NAME,...] [--keep]

Checks, by name:
  split_bent        one note per member channel with non-zero bend, channel pressure and CC 74 before note-on and a
                    second bend point later; split with region_split inside the notes between controller points;
                    play and record: the right half's first events on each channel are bend, pressure and CC 74 at
                    the values in force at the split, at the split tick, before any later point; the left half's
                    events are unchanged
  trim_front        the same through a front trim (region_resize_samples with a later startSample): the trimmed
                    region's first events on each channel are bend, pressure and CC 74 in force at the new start
  no_mode_refire    a Reset All Controllers (CC 121, Discrete by default) before the notes is not sent again at the
                    right half's start: channel mode messages and data increment / decrement are actions, not state
  linear_unchanged  the same clip with Linear lists gives the same Linear ramp behaviour at that split (not touched
                    by the Discrete region-start path)
  at_point          a split exactly on a controller point gives that point once, not twice

Exit status: number of failed checks. No audio device, no MIDI device, no microphone. See hypnomix/MPE.md.
"""
import argparse, os, shutil, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(HERE, "mpe"))
import mpe_smf, mpe_engine  # noqa: E402
from mpe_engine import NAME, EngineError  # noqa: E402

PPQ = mpe_smf.PPQ                 # 1920 ticks per beat
SR = 48000
SPB = SR // 2                     # 24000 samples per beat at 120 BPM (12.5 samples/tick)
MIDDIR = os.path.join("interchange", NAME, "midifiles")


def ticks_to_samples(ticks):
    return int(round(ticks * SPB / float(PPQ)))


class Checks:
    def __init__(self):
        self.n_fail, self.n_ok, self.lines = 0, 0, []

    def ok(self, cond, what, detail=""):
        if cond:
            self.n_ok += 1
        else:
            self.n_fail += 1
        line = ("ok    " if cond else "FAIL  ") + what + (("  [" + detail + "]") if detail else "")
        print("   " + line, flush=True)
        self.lines.append(line)
        return cond

    def skip(self, what, reason):
        line = "SKIP  " + what + "  [" + reason + "]"
        print("   " + line, flush=True)
        self.lines.append(line)


def base_spec():
    """Two member channels (2, 3), each with one note, initial bend/pressure/CC74 at tick 240 and a second bend at 2400."""
    return {
        "zone": "lower",
        "members": 15,
        "member_range": 48,
        "global_range": 2,
        "setup_tick": None,
        "end": 4800,
        "notes": [
            {
                "ch": 2, "key": 60, "vel": 100, "on": 240, "off": 3600,
                "bend": 2.0, "pressure": 70, "slide": 90,
                "bend_curve": [(2400, 6.0)],
                "reset": True,
            },
            {
                "ch": 3, "key": 64, "vel": 95, "on": 240, "off": 3600,
                "bend": -3.0, "pressure": 55, "slide": 30,
                "bend_curve": [(2400, -1.0)],
                "reset": True,
            },
        ],
    }


def read_events(path):
    ppq, ev = mpe_smf.read(path)
    sc = PPQ / float(ppq)
    return [(int(round(t * sc)), m) for t, m in ev]


def decode(ev):
    """Return list of (tick, ch_1based, kind, val) for bend/pressure/cc74/note_on/note_off."""
    out = []
    for t, m in ev:
        st = m[0] & 0xF0
        ch = (m[0] & 0x0F) + 1
        if st == 0xE0 and len(m) == 3:
            out.append((t, ch, "bend", m[1] | (m[2] << 7)))
        elif st == 0xD0 and len(m) == 2:
            out.append((t, ch, "pressure", m[1]))
        elif st == 0xB0 and len(m) == 3 and m[1] == 74:
            out.append((t, ch, "cc74", m[2]))
        elif st == 0xB0 and len(m) == 3 and m[1] == 121:
            out.append((t, ch, "cc121", m[2]))
        elif st == 0x90 and len(m) == 3 and m[2] > 0:
            out.append((t, ch, "note_on", m[1]))
        elif (st == 0x80 and len(m) == 3) or (st == 0x90 and len(m) == 3 and m[2] == 0):
            out.append((t, ch, "note_off", m[1]))
    return out


def split_and_record(eng, base, scratch, name, spec, discrete, split_tick, edit="split"):
    d = os.path.join(scratch, name, NAME)
    mid = os.path.join(scratch, name + ".mid")
    mpe_smf.write(mid, spec)
    mpe_engine.prepare(base, d, mid, spec["end"], 0, discrete=discrete)

    before = mpe_engine.midifiles(d)
    eng.start([os.path.join(d, NAME + ".ardour")])
    try:
        ids = mpe_engine.tracks(eng)
        regs = eng.call("track_get_regions", {"id": ids["Src"]})
        rlist = regs.get("regions", regs)
        if not rlist:
            raise EngineError("Src has no regions")
        reg_id = rlist[0].get("id") or rlist[0].get("regionId") or str(mpe_engine.REG_ID)
        if edit == "trim":
            res = eng.call("region_resize_samples", {"regionId": str(reg_id), "startSample": ticks_to_samples(split_tick)})
            if not res.get("resized"):
                raise EngineError("region_resize_samples failed: %r" % res)
        else:
            split_res = eng.call("region_split", {"regionId": str(reg_id), "sample": ticks_to_samples(split_tick)})
            if not split_res.get("split"):
                raise EngineError("region_split failed: %r" % split_res)

        eng.call("track_set_rec_enable", {"id": ids["Rec"], "value": True})
        eng.call("transport_locate_sample", {"sample": 0})
        eng.call("transport_set_record_enable", {"enabled": True})
        time.sleep(0.4)
        eng.call("transport_play")
        # Wait until transport passes the clip end (end=4800 ticks = 60000 samples = 1.25 s)
        target_sample = ticks_to_samples(spec["end"]) + SR // 4
        t0 = time.time()
        while time.time() - t0 < 15.0:
            st = eng.call("transport_get_state")
            pos = st.get("sample", st.get("positionSample", 0))
            if pos >= target_sample:
                break
            time.sleep(0.15)
        eng.call("transport_stop")
        eng.call("transport_set_record_enable", {"enabled": False})
        time.sleep(0.4)
        eng.call("session_save")
    finally:
        eng.stop()

    after = mpe_engine.midifiles(d)
    new = [f for f in after if f not in before and f != "mpe-input.mid"]
    new.sort(key=lambda f: after[f])
    if not new:
        raise EngineError("no recorded MIDI file for " + name)
    rec_path = os.path.join(d, MIDDIR, new[-1])
    return read_events(rec_path)


def measure_offset(decoded, expected_on_tick=240):
    ons = [t for t, _, k, _ in decoded if k == "note_on"]
    if not ons:
        return 0
    return ons[0] - expected_on_tick


def check_split_bent(eng, base, scratch, ck):
    spec = base_spec()
    split_tick = 1440  # strictly between 240 (initial) and 2400 (second bend)
    ev = split_and_record(eng, base, scratch, "split_bent", spec, discrete=True, split_tick=split_tick)
    dec = decode(ev)
    off = measure_offset(dec, 240)
    adj = [(t - off, ch, k, v) for t, ch, k, v in dec]

    expected = {
        2: {"bend": mpe_smf.bend14(2.0, 48), "pressure": 70, "cc74": 90, "bend2": mpe_smf.bend14(6.0, 48)},
        3: {"bend": mpe_smf.bend14(-3.0, 48), "pressure": 55, "cc74": 30, "bend2": mpe_smf.bend14(-1.0, 48)},
    }

    for ch, exp in expected.items():
        ch_ev = [(t, k, v) for t, c, k, v in adj if c == ch]
        # Left half: initial bend, pressure, cc74, note_on at ~240
        left = [(t, k, v) for t, k, v in ch_ev if t < split_tick - 10]
        left_kinds = {k: v for _, k, v in left}
        ck.ok(left_kinds.get("bend") == exp["bend"] and left_kinds.get("pressure") == exp["pressure"]
              and left_kinds.get("cc74") == exp["cc74"] and "note_on" in left_kinds,
              f"split_bent ch{ch}: left half unchanged", f"left={left}")

        # Right half: at split_tick (within +/- 5 ticks), first controller events must be bend, pressure, cc74
        right_ctrl = [(t, k, v) for t, k, v in ch_ev if t >= split_tick - 5 and k in ("bend", "pressure", "cc74")]
        at_split = [(t, k, v) for t, k, v in right_ctrl if abs(t - split_tick) <= 5]
        at_split_map = {k: v for _, k, v in at_split}
        ck.ok(at_split_map == {"bend": exp["bend"], "pressure": exp["pressure"], "cc74": exp["cc74"]},
              f"split_bent ch{ch}: right half starts with bend, pressure, cc74 at split",
              f"got={at_split_map} expected={{'bend': {exp['bend']}, 'pressure': {exp['pressure']}, 'cc74': {exp['cc74']}}}")

        # Later bend point at 2400 still arrives after the split events
        later_bends = [(t, v) for t, k, v in right_ctrl if k == "bend" and abs(t - 2400) <= 5]
        ck.ok(len(later_bends) == 1 and later_bends[0][1] == exp["bend2"],
              f"split_bent ch{ch}: later bend point at 2400 intact", f"later={later_bends}")


def check_trim_front(eng, base, scratch, ck):
    """Front trim through region_resize_samples (a later startSample trims the front, region->trim_to)."""
    spec = base_spec()
    trim_tick = 1440
    ev = split_and_record(eng, base, scratch, "trim_front", spec, discrete=True, split_tick=trim_tick, edit="trim")
    dec = decode(ev)
    # No note-on survives the trim, so align on the first event instead: the trimmed region starts at trim_tick.
    if not dec:
        ck.ok(False, "trim_front: recorded events", "nothing recorded")
        return
    off = dec[0][0] - trim_tick
    ck.ok(abs(off) <= 45, "trim_front: first recorded event at the new region start", f"first={dec[0]}")
    adj = [(t - off, ch, k, v) for t, ch, k, v in dec]
    expected = {
        2: {"bend": mpe_smf.bend14(2.0, 48), "pressure": 70, "cc74": 90},
        3: {"bend": mpe_smf.bend14(-3.0, 48), "pressure": 55, "cc74": 30},
    }
    for ch, exp in expected.items():
        at_start = [(k, v) for t, c, k, v in adj if c == ch and abs(t - trim_tick) <= 5
                    and k in ("bend", "pressure", "cc74")]
        ck.ok(sorted(at_start) == sorted(exp.items()),
              f"trim_front ch{ch}: trimmed region starts with bend, pressure, cc74 once each",
              f"got={at_start} expected={exp}")


def check_no_mode_refire(eng, base, scratch, ck):
    """CC 121 is Discrete by default (EventTypeMap); it must not be re-sent at the right half's start."""
    spec = base_spec()
    spec["marker"] = (100, 2, 121, 0)
    split_tick = 1440
    ev = split_and_record(eng, base, scratch, "no_mode_refire", spec, discrete=True, split_tick=split_tick)
    dec = decode(ev)
    resets = [(t, ch) for t, ch, k, _ in dec if k == "cc121"]
    off = measure_offset(dec, 240)
    ck.ok(len(resets) == 1 and abs(resets[0][0] - off - 100) <= 5,
          "no_mode_refire: CC 121 before the notes played once, not again at the split", f"cc121={resets} off={off}")


def check_linear_unchanged(eng, base, scratch, ck):
    spec = base_spec()
    split_tick = 1440
    ev_lin = split_and_record(eng, base, scratch, "linear_unchanged", spec, discrete=False, split_tick=split_tick)
    dec_lin = decode(ev_lin)
    bends_ch2 = [(t, v) for t, ch, k, v in dec_lin if ch == 2 and k == "bend"]
    # With Linear interpolation, a 2-point bend ramp (240 -> 2400) produces many interpolated bend events (> 20)
    # and our Discrete-only path must not touch Linear lists.
    ck.ok(len(bends_ch2) > 20,
          "linear_unchanged: Linear list still ramps unchanged", f"ch2 bend count={len(bends_ch2)}")


def check_at_point(eng, base, scratch, ck):
    spec = base_spec()
    split_tick = 2400  # exactly on the second bend point
    ev = split_and_record(eng, base, scratch, "at_point", spec, discrete=True, split_tick=split_tick)
    dec = decode(ev)
    off = measure_offset(dec, 240)
    adj = [(t - off, ch, k, v) for t, ch, k, v in dec]

    expected_bend2 = {2: mpe_smf.bend14(6.0, 48), 3: mpe_smf.bend14(-1.0, 48)}
    expected_rest = {2: {"pressure": 70, "cc74": 90}, 3: {"pressure": 55, "cc74": 30}}

    for ch in (2, 3):
        at_2400_bends = [(t, v) for t, c, k, v in adj if c == ch and k == "bend" and abs(t - split_tick) <= 5]
        ck.ok(len(at_2400_bends) == 1 and at_2400_bends[0][1] == expected_bend2[ch],
              f"at_point ch{ch}: bend at split point emitted once, not twice", f"bends={at_2400_bends}")
        at_2400_rest = {k: v for t, c, k, v in adj if c == ch and k in ("pressure", "cc74") and abs(t - split_tick) <= 5}
        ck.ok(at_2400_rest == expected_rest[ch],
              f"at_point ch{ch}: pressure and cc74 (no point at 2400) still emitted at split",
              f"got={at_2400_rest} expected={expected_rest[ch]}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=5104)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--only", default="")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    only = set(x.strip() for x in args.only.split(",") if x.strip()) if args.only else None
    scratch = os.path.abspath(args.scratch)
    os.makedirs(scratch, exist_ok=True)
    home = os.path.join(scratch, "home")
    log = os.path.join(scratch, "engine.log")
    base = os.path.join(scratch, "base", NAME)

    eng = mpe_engine.Engine(args.engine, args.port, home, log)
    ck = Checks()
    try:
        mpe_engine.make_base(eng, base)
        if not only or "split_bent" in only:
            print("== split_bent", flush=True)
            check_split_bent(eng, base, scratch, ck)
        if not only or "trim_front" in only:
            print("== trim_front", flush=True)
            check_trim_front(eng, base, scratch, ck)
        if not only or "no_mode_refire" in only:
            print("== no_mode_refire", flush=True)
            check_no_mode_refire(eng, base, scratch, ck)
        if not only or "linear_unchanged" in only:
            print("== linear_unchanged", flush=True)
            check_linear_unchanged(eng, base, scratch, ck)
        if not only or "at_point" in only:
            print("== at_point", flush=True)
            check_at_point(eng, base, scratch, ck)
    finally:
        eng.stop()

    print(f"\n# {ck.n_ok} ok, {ck.n_fail} failed", flush=True)
    if not args.keep and ck.n_fail == 0:
        shutil.rmtree(scratch, ignore_errors=True)
    sys.exit(ck.n_fail)


if __name__ == "__main__":
    main()
