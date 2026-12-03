#!/usr/bin/env python3
"""MPE note edit expression test (eng-note-edit-expression).

  mpe_note_edit_test.py [--engine hypnomix/engine/engine-dev] [--port 4951] --scratch DIR [--keep]

Uses the silent Dummy backend with --midi "8 in, 8 out, Loopback", wiring Src's MIDI output
to system:midi_playback_dummy_1 and system:midi_capture_dummy_1 to Rec's MIDI input, reading
events back via midi_monitor_get on Rec.

Checks:
  1. Moving the second note of the clean 4-note MPE chord by +1 beat (default carry_expression
     on an MPE track) moves its pitch bend, channel pressure, and CC 74 (slide) by +1 beat
     while leaving the other three notes and their expression unchanged.
  2. Changing a note's channel onto a channel with a sounding note in that span is refused
     with a warning.
  3. Deleting a note with carry_expression deletes its expression points.
  4. Moving a note with carry_expression=false leaves its expression points in place.
"""
import argparse, json, os, shutil, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(HERE, "mpe"))
import mpe_smf, mpe_engine  # noqa: E402
from mpe_engine import NAME, EngineError  # noqa: E402

PPQ = mpe_smf.PPQ
BAR = 4 * PPQ
SR = 48000
SPB = SR // 2  # samples per beat at 120 BPM (24000)


def make_note(ch, key, on, off, bend, steps=6, every=120, bend_step=0.1):
    pts = [on + k * every for k in range(1, steps + 1) if on + k * every < off]
    return {
        "ch": ch, "key": key, "vel": 90 + ch, "on": on, "off": off,
        "bend": bend, "slide": 40 + ch, "pressure": 5 + ch,
        "bend_curve": [(t, bend + k * bend_step) for k, t in enumerate(pts, 1)],
        "pressure_curve": [(t, min(127, 10 + ch + 3 * k)) for k, t in enumerate(pts, 1)],
        "slide_curve": [(t, min(127, 40 + ch + 2 * k)) for k, t in enumerate(pts, 1)],
        "reset": False,
    }


CHORD = [
    (2, 60, -1.0),
    (3, 64, 0.5),
    (4, 67, 0.0),
    (5, 72, 0.25),
]


def clean_spec():
    return {
        "zone": "lower",
        "members": 15,
        "setup_tick": None,
        "end": 3 * BAR,
        "notes": [make_note(c, k, PPQ // 2, 2 * PPQ, b) for c, k, b in CHORD],
    }


def play_and_monitor(eng, rec_id, end_samples):
    """Reset monitor, play from sample 0 to end_samples, return decoded events."""
    eng.call("transport_stop")
    eng.call("transport_locate", {"sample": 0})
    eng.call("midi_monitor_get", {"track_id": rec_id, "reset": True})
    eng.call("transport_play")
    deadline = time.time() + 15.0
    while time.time() < deadline:
        st = eng.call("transport_get_state")
        pos = st.get("positionSamples", st.get("sample", 0))
        if pos >= end_samples:
            break
        time.sleep(0.05)
    eng.call("transport_stop")
    time.sleep(0.1)
    events = []
    since = 0
    while True:
        mon = eng.call("midi_monitor_get", {"track_id": rec_id, "since": since, "max_events": 2000})
        batch = mon.get("recent", [])
        events.extend(batch)
        next_since = mon.get("nextSince", since)
        if not batch or next_since <= since:
            break
        since = next_since
    # Drop the transport-stop reset: at stop the engine sends CC 64 = 0 and CC 123 = 0 on every channel and, on
    # an MPE track, bend 8192 / pressure 0 / CC 74 = 64 on the zone's channels, all at the stop's sample time.
    # Those are not playback of the edited notes (this test has no loop, so the first CC 123 is the stop).
    stop_t = next((e["time"] for e in events
                   if e.get("type") == "cc" and e.get("cc") == 123), None)
    if stop_t is not None:
        events = [e for e in events if e["time"] < stop_t]
    return events


def by_channel_and_type(events):
    """Group events by (ch_1based, type) -> list of (time_samples, event)."""
    out = {}
    for ev in events:
        ch = ev.get("ch")
        tp = ev.get("type")
        if ch is None or tp is None:
            continue
        if tp == "cc" and ev.get("cc") == 74:
            tp = "cc74"
        out.setdefault((ch, tp), []).append((ev.get("time", 0), ev))
    return out


def first_time(grouped, ch, tp):
    lst = grouped.get((ch, tp), [])
    return lst[0][0] if lst else None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=4951)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    if os.path.exists(args.scratch):
        shutil.rmtree(args.scratch)
    os.makedirs(args.scratch, exist_ok=True)

    home = os.path.join(args.scratch, "home")
    log = os.path.join(args.scratch, "engine.log")
    base = os.path.join(args.scratch, "base", NAME)
    run_dir = os.path.join(args.scratch, "run", NAME)

    os.environ["HYPNOMIX_DISKCARE"] = "off"
    os.environ["HYPNOMIX_HOME"] = home
    os.environ["HYPNOMIX_APP_HOME"] = home
    os.environ["HYPNOMIX_USER_HOME"] = home

    eng = mpe_engine.Engine(args.engine, args.port, home, log)
    fails = 0

    def check(cond, msg, detail=""):
        nonlocal fails
        if not cond:
            fails += 1
        tag = "PASS" if cond else "FAIL"
        print(f"  {tag}  {msg}" + (f" [{detail}]" if detail else ""), flush=True)

    try:
        mpe_engine.make_base(eng, base)
        spec = clean_spec()
        mid_path = os.path.join(args.scratch, "clean.mid")
        mpe_smf.write(mid_path, spec)
        mpe_engine.prepare(base, run_dir, mid_path, length_ticks=spec["end"], region_at_ticks=BAR, discrete=True)

        # Start engine with Dummy Loopback MIDI ports
        eng.start(["--midi", "8 in, 8 out, Loopback", run_dir, NAME])
        ids = mpe_engine.tracks(eng)
        src_id, rec_id = ids["Src"], ids["Rec"]

        # Enable MPE on Src (Src/midi_out 1 -> Rec/midi_in 1 is wired by prepare())
        eng.call("track_set_mpe", {"track_id": src_id, "zone": "lower", "members": 15})

        # Find region and notes on Src
        reg_id = str(mpe_engine.REG_ID)
        notes_resp = eng.call("midi_note_list", {"regionId": reg_id})
        notes = sorted(notes_resp["notes"], key=lambda n: n["channel"])
        check(len(notes) == 4, "4 notes in clean set", f"got {len(notes)}")

        # Baseline playback (0 .. 3.5 bars = 14 beats = 336000 samples)
        end_samples = 14 * SPB
        base_ev = play_and_monitor(eng, rec_id, end_samples)
        base_g = by_channel_and_type(base_ev)
        check(first_time(base_g, 3, "note_on") is not None, "baseline ch3 note_on captured")
        check(first_time(base_g, 3, "bend") is not None, "baseline ch3 pitch_bend captured")
        check(first_time(base_g, 3, "pressure") is not None, "baseline ch3 pressure captured")
        check(first_time(base_g, 3, "cc74") is not None, "baseline ch3 slide (CC 74) captured")

        # 1. Move second note (channel 3) by +1 beat (carry_expression defaults to true on MPE track)
        n2 = [n for n in notes if n["channel"] == 3][0]
        edit1 = eng.call("midi_note_edit", {
            "regionId": reg_id,
            "edits": [{"noteId": n2["noteId"], "deltaBeats": 1.0}],
        })
        check(edit1["summary"]["carryExpression"] is True, "carry_expression defaults true on MPE track")
        check(edit1["summary"]["expressionPointsMoved"] > 0, "expression points moved > 0",
              f"moved={edit1['summary']['expressionPointsMoved']}")

        after1_ev = play_and_monitor(eng, rec_id, end_samples)
        after1_g = by_channel_and_type(after1_ev)

        tol = 64  # exact sample alignment expected; small margin for rounding
        ref0 = first_time(base_g, 2, "note_on")
        ref1 = first_time(after1_g, 2, "note_on")
        for tp in ("note_on", "bend", "pressure", "cc74"):
            t0 = first_time(base_g, 3, tp)
            t1 = first_time(after1_g, 3, tp)
            delta = ((t1 - ref1) - (t0 - ref0)) if (t0 is not None and t1 is not None) else None
            check(delta is not None and abs(delta - SPB) <= tol,
                  f"ch3 {tp} moved by +1 beat",
                  f"rel0={t0 - ref0 if t0 else None}, rel1={t1 - ref1 if t1 else None}, delta={delta}, expected={SPB}")

        # Other channels (2, 4, 5) unchanged
        for ch in (2, 4, 5):
            for tp in ("note_on", "bend", "pressure", "cc74"):
                t0 = first_time(base_g, ch, tp)
                t1 = first_time(after1_g, ch, tp)
                delta = ((t1 - ref1) - (t0 - ref0)) if (t0 is not None and t1 is not None) else None
                check(delta is not None and abs(delta) <= tol,
                      f"ch{ch} {tp} unchanged",
                      f"rel0={t0 - ref0 if t0 else None}, rel1={t1 - ref1 if t1 else None}, delta={delta}")

        # 2. Channel change onto a channel with a sounding note (move ch4 onto ch2, which overlaps)
        n3 = [n for n in notes if n["channel"] == 4][0]
        edit2 = eng.call("midi_note_edit", {
            "regionId": reg_id,
            "edits": [{"noteId": n3["noteId"], "channel": 2}],
        })
        check(edit2["summary"]["invalid"] == 1 and edit2["summary"]["changed"] == 0,
              "channel collision refused", f"summary={edit2['summary']}")
        check(any("sounding note" in w for w in edit2.get("warnings", [])),
              "channel collision warning emitted", f"warnings={edit2.get('warnings')}")

        # 3. Delete note on ch4 with carry_expression (default true) -> expression deleted
        edit3 = eng.call("midi_note_edit", {
            "regionId": reg_id,
            "edits": [{"noteId": n3["noteId"], "delete": True}],
        })
        check(edit3["summary"]["deleted"] == 1 and edit3["summary"]["expressionPointsDeleted"] > 0,
              "delete note deletes expression points", f"summary={edit3['summary']}")
        after3_ev = play_and_monitor(eng, rec_id, end_samples)
        after3_g = by_channel_and_type(after3_ev)
        for tp in ("note_on", "bend", "pressure", "cc74"):
            check(first_time(after3_g, 4, tp) is None, f"ch4 {tp} absent after delete")

        # 4. Move note on ch5 with carry_expression=false -> note moves, expression stays
        n4 = [n for n in notes if n["channel"] == 5][0]
        edit4 = eng.call("midi_note_edit", {
            "regionId": reg_id,
            "carry_expression": False,
            "edits": [{"noteId": n4["noteId"], "deltaBeats": 1.0}],
        })
        check(edit4["summary"]["carryExpression"] is False and edit4["summary"]["expressionPointsMoved"] == 0,
              "carry_expression=false moves 0 expression points", f"summary={edit4['summary']}")
        after4_ev = play_and_monitor(eng, rec_id, end_samples)
        after4_g = by_channel_and_type(after4_ev)
        ref4 = first_time(after4_g, 2, "note_on")
        t_note = (first_time(after4_g, 5, "note_on") - ref4) - (first_time(base_g, 5, "note_on") - ref0)
        t_bend = (first_time(after4_g, 5, "bend") - ref4) - (first_time(base_g, 5, "bend") - ref0)
        check(abs(t_note - SPB) <= tol, "ch5 note_on moved with carry_expression=false", f"delta={t_note}")
        check(abs(t_bend) <= tol, "ch5 pitch_bend stayed with carry_expression=false", f"delta={t_bend}")

    finally:
        eng.stop()
        if not args.keep and os.path.exists(args.scratch):
            shutil.rmtree(args.scratch, ignore_errors=True)

    print(f"\nResult: {fails} failure(s)")
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
