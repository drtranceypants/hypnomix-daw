#!/usr/bin/env python3
"""A MIDI region made longer than its notes (the piano roll's whole-clip Dup), on the Dummy backend.

  midi_region_extend_test.py [--engine hypnomix/engine/engine-dev] [--port 5147] [--scratch DIR] [--keep]

Checks:
  extend    region_resize_samples doubles a 2-bar MIDI region holding notes (end past its content)
  notes     midi_note_import_json_into_region then puts the copies in bars 3-4, inside the region
  undo      the page's two steps ("resize region", then "import midi json") undo one by one, back to 2 bars and 2 notes
  reopen    saved and opened again, the doubled region keeps its length and all four notes

Exit status: number of failed checks.
"""
import argparse, os, shutil, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(HERE, "mpe"))
from mpe_engine import Engine  # noqa: E402

NAME = "Demo"
SR = 48000
BAR = SR * 2            # 4/4 at 120 bpm: one bar is 2 s


def midi(events):
    return {"ticks_per_quarter": 960, "time_signature": "4/4", "channel_base": "one", "midi_events": events}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=5147)
    ap.add_argument("--scratch", default=None)
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()
    scratch = args.scratch or tempfile.mkdtemp(prefix="hx-midi-extend-")
    os.makedirs(scratch, exist_ok=True)
    sess_dir = os.path.join(scratch, NAME)
    if os.path.exists(sess_dir):
        shutil.rmtree(sess_dir)
    ok = fail = 0

    def check(cond, name, detail=""):
        nonlocal ok, fail
        if cond:
            ok += 1
            print(f"ok   - {name}", flush=True)
        else:
            fail += 1
            print(f"FAIL - {name} {detail}", flush=True)

    eng = Engine(args.engine, args.port, os.path.join(scratch, "home"), os.path.join(scratch, "engine.log"))
    try:
        eng.start(["--new", "--rate", str(SR), sess_dir, NAME])
        eng.call("tracks_add", {"type": "midi", "name": "Keys"})
        tid = next(t["id"] for t in eng.call("tracks_list")["tracks"] if t.get("name") == "Keys")
        r = eng.call("midi_region_add_samples", {"trackId": tid, "name": "Clip", "startSample": 0, "endSample": 2 * BAR})
        rid = str((r.get("created") or {}).get("regionId") or r.get("regionId") or r.get("id"))
        eng.call("midi_note_import_json_into_region", {"regionId": rid, "midi": midi([
            {"bar": 1, "b": 1, "n": 60, "v": 100, "l": 1},
            {"bar": 2, "b": 3, "n": 64, "v": 90, "l": 1.5},
        ])})

        def length():
            return int(eng.call("region_get_info", {"regionId": rid}).get("lengthSamples") or 0)

        def notes():
            return eng.call("midi_note_list", {"regionId": rid}).get("notes") or []

        check(length() == 2 * BAR and len(notes()) == 2, "a 2-bar region with 2 notes", (length(), len(notes())))
        eng.call("region_resize_samples", {"regionId": rid, "startSample": 0, "endSample": 4 * BAR})
        check(length() == 4 * BAR, "region_resize_samples makes it 4 bars (past its notes)", length())
        eng.call("midi_note_import_json_into_region", {"regionId": rid, "midi": midi([
            {"bar": 3, "b": 1, "n": 60, "v": 100, "l": 1},
            {"bar": 4, "b": 3, "n": 64, "v": 90, "l": 1.5},
        ])})
        ns = sorted(notes(), key=lambda n: n["startRegionBeats"])
        check(len(ns) == 4, "the copies are in the region", len(ns))
        check([round(n["startRegionBeats"], 3) for n in ns] == [0, 6, 8, 14], "at one clip length later",
              [n["startRegionBeats"] for n in ns])
        u1 = eng.call("session_undo", {"count": 1})
        check(str(u1.get("nextRedo", "")).lower() == "import midi json" and len(notes()) == 2,
              "undo 1 takes the copies back", (u1.get("nextRedo"), len(notes())))
        u2 = eng.call("session_undo", {"count": 1})
        check(str(u2.get("nextRedo", "")).lower() == "resize region" and length() == 2 * BAR,
              "undo 2 takes the length back", (u2.get("nextRedo"), length()))
        eng.call("session_redo", {"count": 2})
        check(length() == 4 * BAR and len(notes()) == 4, "redo puts both back", (length(), len(notes())))
        eng.call("session_save")
        eng.stop()
        eng.start([sess_dir, NAME])
        regs = eng.call("track_get_regions", {"id": tid}).get("regions") or []
        rid = str(regs[0].get("id") or regs[0].get("regionId")) if regs else rid
        check(length() == 4 * BAR and len(notes()) == 4, "reopened: 4 bars and 4 notes", (length(), len(notes())))
    except Exception as e:
        check(False, "unexpected error", repr(e))
    finally:
        eng.stop()
        if not args.keep and not args.scratch:
            shutil.rmtree(scratch, ignore_errors=True)
    print(f"\n{ok} passed, {fail} failed", flush=True)
    return fail


if __name__ == "__main__":
    sys.exit(main())
