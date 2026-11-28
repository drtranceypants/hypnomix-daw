#!/usr/bin/env python3
"""MPE loopback harness: play MPE-shaped MIDI through the engine and diff what was recorded against what was written.

  mpe_loopback.py [--engine hypnomix/engine/engine-dev] [--port 4945] --scratch DIR
                  [--only NAME[,NAME...]] [--keep] [--json OUT] [--list]

For each named scenario: build an MPE MIDI file from a small spec (hypnomix/tests/mpe/mpe_smf.py: zone, member
channels, notes with bend / pressure / slide curves, the setup in specification order, initial values before each
note-on), put it on track Src of a two-track session whose MIDI output feeds track Rec (port to port inside the
engine, on the silent Dummy backend), record Rec from sample 0, and compare the recording with the file by channel
and kind, allowing for the constant capture latency (hypnomix/tests/mpe/mpe_diff.py).

Each scenario has an expected verdict on the engine as it is today. Known defects are EXPECTED FAILURES (xfail):
the scenario must fail and its failure must include the named defect tag, and none of its "absent" tags (defects a
landed step fixed, named in "fixed_by"). When a later plan step fixes a defect,
the scenario passes, the harness reports XPASS for it (a mismatch, exit status non-zero) and names the step: flip
its "expect" to "pass" in SCENARIOS in the same commit as the fix.

Exit status = number of scenarios that did not match their expectation (0 when all match). DIR is made fresh
(removed first) and removed at the end unless --keep. No audio device, no MIDI device, no microphone.
See hypnomix/MPE.md.
"""
import argparse, json, os, shutil, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(HERE, "mpe"))
import mpe_smf, mpe_diff, mpe_engine  # noqa: E402

PPQ = mpe_smf.PPQ
BAR = 4 * PPQ


def note(ch, key, on, off, bend=0.0, steps=0, every=90, bend_step=0.05, **kw):
    """A note with initial values and, optionally, STEPS points of bend / pressure / slide every EVERY ticks."""
    n = {"ch": ch, "key": key, "vel": 90 + ch, "on": on, "off": off, "bend": bend, "slide": 40 + ch, "pressure": 0}
    if steps:
        pts = [on + k * every for k in range(1, steps + 1) if on + k * every < off]
        n["bend_curve"] = [(t, bend + k * bend_step) for k, t in enumerate(pts, 1)]
        # every point a new value: the engine keeps one point per value change (a repeat is not an event)
        n["pressure_curve"] = [(t, min(127, 2 * k)) for k, t in enumerate(pts, 1)]
        n["slide_curve"] = [(t, min(127, 40 + ch + k)) for k, t in enumerate(pts, 1)]
    n.update(kw)
    return n


def dense_note(ch, key, on, steps, every):
    """A note with STEPS points of bend / pressure / slide every EVERY ticks, every value new (they cycle)."""
    off = on + (steps + 1) * every
    pts = [on + k * every for k in range(1, steps + 1)]
    return {"ch": ch, "key": key, "vel": 90 + ch, "on": on, "off": off, "bend": 0.0, "slide": 40, "pressure": 0,
            "bend_curve": [(t, 0.01 * k) for k, t in enumerate(pts, 1)],
            "pressure_curve": [(t, 1 + k % 120) for k, t in enumerate(pts, 1)],
            "slide_curve": [(t, 41 + k % 80) for k, t in enumerate(pts, 1)]}


CHORD = [(2, 60, -1.0), (3, 64, 0.5), (4, 67, 0.0), (5, 72, 0.25)]

SCENARIOS = [
    {
        "name": "clean_chord",
        "what": "a 4-note chord on members 2-5, initial values before each note-on, 10 steps of bend, pressure and "
                "slide per note, reset after each note-off; Discrete lists",
        "spec": {"zone": "lower", "members": 15, "setup_tick": None, "end": 2 * BAR,
                 "notes": [note(c, k, PPQ // 2, 2 * PPQ, b, steps=10) for c, k, b in CHORD]},
        "region_at": BAR, "discrete": True,
        "expect": "pass", "flips": None,
        "why": "control: with Discrete lists and no setup the engine carries a chord 1:1 today",
    },
    {
        "name": "glide",
        "what": "one held note (member 2) with a single initial bend of -1 semitone and the reset to centre after its "
                "note-off; the engine's default (Linear) lists",
        "spec": {"zone": "lower", "members": 15, "setup_tick": None, "end": 2 * BAR,
                 "notes": [note(2, 60, PPQ // 2, 3 * PPQ, -1.0)]},
        "region_at": BAR, "discrete": False,
        "expect": "xfail", "defects": ["glide"],
        "flips": "A2 (mpe-fix writes Discrete lists into the session) for this file. New recordings already play "
                 "it 1:1 (mpe_track_test.py glide_take; the engine makes a capture's recorded lists Discrete, and "
                 "B3's MPE mode makes all 48 bend / pressure / CC 74 lists Discrete); this hand-written Linear "
                 "file stays a failure until A2",
        "why": "bend and pressure lists are Linear: two stored points play back as a ramp across the note",
    },
    {
        "name": "glide_discrete",
        "what": "the same held note with Discrete lists (what A2 will write)",
        "spec": {"zone": "lower", "members": 15, "setup_tick": None, "end": 2 * BAR,
                 "notes": [note(2, 60, PPQ // 2, 3 * PPQ, -1.0)]},
        "region_at": BAR, "discrete": True,
        "expect": "pass", "flips": None,
        "why": "control for A2: Discrete lists play the two bend points as two events",
    },
    {
        "name": "setup_order",
        "what": "the setup burst in specification order at tick 240 (reset, configuration message, RPN 0 on the "
                "global and 15 member channels), then one note; Discrete lists",
        "spec": {"zone": "lower", "members": 15, "setup_tick": PPQ // 8, "end": 2 * BAR,
                 "notes": [note(2, 60, PPQ, 2 * PPQ)]},
        "region_at": BAR, "discrete": True,
        "expect": "xfail", "defects": ["collapsed"], "absent": ["order", "file_order"],
        "fixed_by": "B4(a) (same-tick controllers keep the order they were written in)",
        "flips": "collapsed (the global channel's configuration message overwritten by its RPN 0 at the same "
                 "tick) needs a model that keeps same-tick values. On a track in MPE mode (B3, done) this clip's "
                 "own setup is kept out of playback and the engine sends the setup itself, in order "
                 "(mpe_track_test.py tap); this scenario plays it on a track without MPE, so it stays a failure",
        "why": "a controller's two values at one tick keep only one (the order was fixed by B4(a))",
    },
    {
        "name": "setup_spaced",
        "what": "the setup burst at tick 240 with the configuration message one tick before the RPN 0s, then one "
                "note; Discrete lists for every controller (a Linear CC 6 list with two points emits an "
                "extrapolated value at the region start)",
        "spec": {"zone": "lower", "members": 15, "setup_tick": PPQ // 8, "config_gap": 1, "end": 2 * BAR,
                 "notes": [note(2, 60, PPQ, 2 * PPQ)]},
        "region_at": BAR, "discrete": "all",
        "expect": "pass", "fixed_by": "B4(a) (same-tick controllers keep the order they were written in)",
        "why": "with no controller written twice at one tick, the whole setup (reset, configuration message, "
               "RPN 0 on every channel) plays and is saved in specification order",
    },
    {
        "name": "setup_tick0",
        "what": "the same setup burst at tick 0 of the file (region one bar into the timeline, so not in the "
                "record-start window); Discrete lists",
        "spec": {"zone": "lower", "members": 15, "setup_tick": 0, "end": 2 * BAR,
                 "notes": [note(2, 60, PPQ, 2 * PPQ)]},
        "region_at": BAR, "discrete": True,
        "expect": "xfail", "defects": ["collapsed", "file_collapsed"],
        "absent": ["file_tick0_lost", "tick0_lost", "order", "file_order"],
        "fixed_by": "B4(b) (an inclusive search of a control list sees its point at the start again) and B4(a)",
        "flips": "collapsed needs B3 (as in setup_order)",
        "why": "tick-0 controllers now play and are saved; only the global channel's collapsed configuration "
                "message is left",
    },
    {
        "name": "dense16",
        "what": "notes on all 16 channels for two beats, 48 points each of bend, pressure and slide (about 2400 "
                "events); the engine's default (Linear) lists",
        "spec": {"zone": "lower", "members": 15, "setup_tick": None, "end": 3 * BAR,
                 "notes": [note(c, 48 + 2 * c, PPQ // 2 + 20 * c, PPQ // 2 + 20 * c + 2 * PPQ, 0.0, steps=48,
                                every=80, bend_step=0.02) for c in range(1, 17)]},
        "region_at": BAR, "discrete": False,
        "expect": "xfail", "defects": ["glide"], "absent": ["truncated"],
        "fixed_by": "B4(e) (the recorder writes its MIDI ring out once it is half full)",
        "flips": "A2 (Discrete lists) for this file; B3 for new takes",
        "why": "Linear lists still glide (about 6500 events played for 2368 written), but the whole stream is "
                "recorded now, note-offs on time",
    },
    {
        "name": "dense16_discrete",
        "what": "the same dense 16-channel stream with Discrete lists",
        "spec": {"zone": "lower", "members": 15, "setup_tick": None, "end": 3 * BAR,
                 "notes": [note(c, 48 + 2 * c, PPQ // 2 + 20 * c, PPQ // 2 + 20 * c + 2 * PPQ, 0.0, steps=48,
                                every=80, bend_step=0.02) for c in range(1, 17)]},
        "region_at": BAR, "discrete": True,
        "expect": "pass", "flips": None,
        "why": "control for A2: Discrete lists play a dense clip whole",
    },
    {
        "name": "dense16_long",
        "what": "notes on all 16 channels for four beats, 150 points each of bend, pressure and slide (about 7400 "
                "events, three times what the recorder's MIDI ring holds); Discrete lists",
        "spec": {"zone": "lower", "members": 15, "setup_tick": None, "end": 3 * BAR,
                 "notes": [dense_note(c, 48 + 2 * c, PPQ // 2 + 10 * c, 150, 48) for c in range(1, 17)]},
        "region_at": BAR, "discrete": True,
        "expect": "pass", "fixed_by": "B4(e) (the recorder writes its MIDI ring out once it is half full)",
        "why": "the recorder's ring holds about 2500 events and was written out only every write chunk (about "
               "3 s): a denser take lost everything that did not fit, and its note-offs came only at stop",
    },
    {
        "name": "record_start_chord",
        "what": "a 4-note chord with its initial values at tick 5, the region at the very start of the timeline, "
                "recorded from sample 0; Discrete lists",
        "spec": {"zone": "lower", "members": 15, "setup_tick": None, "end": BAR,
                 "notes": [note(c, k, 5, PPQ, b) for c, k, b in CHORD]},
        "region_at": 0, "discrete": True, "repeat": 4,
        "expect": "pass", "fixed_by": "B4(b) (record-start window: what the take starts with is kept at its "
                                      "first sample)",
        "why": "events in the record-start window (the first recorded cycle plus the capture latency) used to be "
                "skipped; the engine now keeps controllers, bend, pressure, program, SysEx and notes struck there "
                "(with their note-offs) at the take's first sample. A take with no capture latency has an empty "
                "window, so the summary says how many takes exercised it",
    },
    {
        "name": "back_to_back_channel",
        "what": "two back-to-back notes on member channel 2: note A's off and note B's initial bend, CC 74, "
                "pressure and note-on at the same tick; Discrete lists",
        "spec": {"zone": "lower", "members": 15, "setup_tick": None, "end": 2 * BAR,
                 "notes": [
                     note(2, 60, PPQ // 2, PPQ, -0.5, slide=30, pressure=20, reset=False),
                     note(2, 64, PPQ, 2 * PPQ, 0.5, slide=90, pressure=50),
                 ]},
        "region_at": BAR, "discrete": True,
        "expect": "pass", "flips": None,
        "why": "guard for reused-channel same-tick order: note A's note-off must precede note B's CC 74, "
               "pressure, bend and note-on",
    },
]


def run_one(sc, eng, base, scratch, take=0):
    d = os.path.join(scratch, sc["name"] + ("-%d" % take if take else ""), mpe_engine.NAME)
    mid = os.path.join(scratch, sc["name"] + ".mid")
    written = mpe_smf.write(mid, sc["spec"])
    end = sc["spec"]["end"]
    mpe_engine.prepare(base, d, mid, end, sc["region_at"], sc["discrete"])
    secs = (sc["region_at"] + end) / PPQ * 0.5 + 1.0           # 120 BPM: a beat is 0.5 s
    rec, src_after, info = mpe_engine.record(eng, d, secs)
    if not rec:
        return {"ok": False, "tags": ["nothing_recorded"], "examples": ["no new MIDI file in the session"],
                "written": len(written), "recorded": 0}
    ppq, recorded = mpe_smf.read(rec)
    g, _ = mpe_smf.zone_channels(sc["spec"])
    res = mpe_diff.compare(written, sc["region_at"], ppq, recorded, global_ch=g)
    ftags, fdet = mpe_diff.file_check(written, src_after)
    res["file_tags"], res["file_notes"] = ftags, fdet
    res["tags"] = sorted(set(res["tags"]) | set(ftags))
    res["ok"] = res["ok"] and not ftags
    res["recorded_file"] = os.path.relpath(rec, scratch)
    res["info"] = info
    return res


def judge(sc, res):
    """(matches expectation, label)."""
    expect = sc["expect"]
    if expect == "xfail_if_latency":
        early = -(res.get("offset_ticks") or 0)
        if res.get("tags") == ["harness_error"] or early >= 4:
            expect = "xfail"
        else:
            if res["ok"]:
                return (True, "PASS (capture latency %.0f ticks here: the record-start window is empty, so the "
                              "defect cannot show on this backend)" % early)
            return (False, "FAIL (no capture latency, so expected to pass)")
    if expect == "pass":
        return (res["ok"], "PASS" if res["ok"] else "FAIL (expected to pass%s)"
                % ("; fixed by " + sc["fixed_by"] if sc.get("fixed_by") else ""))
    want = sc["defects"]
    if res["ok"]:
        return (False, "XPASS (expected %s; fixed by %s: flip expect to pass)" % (",".join(want), sc["flips"]))
    gone = [d for d in want if d not in res["tags"]]
    back = [d for d in sc.get("absent", []) if d in res["tags"]]
    if back:
        return (False, "FAIL with %s, which %s fixed" % (",".join(back), sc.get("fixed_by", "an earlier step")))
    if not gone:
        return (True, "XFAIL %s" % ",".join(want))
    return (False, "FAIL, but %s no longer shows (got %s): a partial fix? update the expected defects"
            % (",".join(gone), ",".join(res["tags"])))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=4945)
    ap.add_argument("--scratch", help="a folder to make (removed first)")
    ap.add_argument("--only", help="comma-separated scenario names")
    ap.add_argument("--keep", action="store_true", help="keep the scratch folder")
    ap.add_argument("--json", help="write the per-scenario results here")
    ap.add_argument("--list", action="store_true", help="list the scenarios and their expectations")
    a = ap.parse_args()
    names = [s["name"] for s in SCENARIOS]
    if len(set(names)) != len(names):
        sys.exit("duplicate scenario names")
    if a.list:
        for s in SCENARIOS:
            print("%-20s expect %-5s %s%s" % (s["name"], s["expect"], ",".join(s.get("defects", [])),
                                              ("  (flips: %s)" % s["flips"]) if s.get("flips") else ""))
        return 0
    if not a.scratch:
        ap.error("--scratch is required")
    todo = SCENARIOS
    if a.only:
        want = a.only.split(",")
        bad = [w for w in want if w not in names]
        if bad:
            sys.exit("unknown scenario(s): " + ", ".join(bad))
        todo = [s for s in SCENARIOS if s["name"] in want]
    scratch = os.path.abspath(a.scratch)
    if os.path.exists(scratch):
        shutil.rmtree(scratch)
    os.makedirs(scratch)
    eng = mpe_engine.Engine(a.engine, a.port, os.path.join(scratch, "home"), os.path.join(scratch, "engine.out"))
    results, mismatches = {}, 0
    t0 = time.time()
    try:
        base = os.path.join(scratch, "base", mpe_engine.NAME)
        mpe_engine.make_base(eng, base)
        for sc in todo:
            takes = []
            for k in range(int(sc.get("repeat", 1))):
                try:
                    r = run_one(sc, eng, base, scratch, k)
                except Exception as e:                   # one scenario's engine trouble must not hide the others
                    eng.stop()
                    r = {"ok": False, "tags": ["harness_error"], "examples": [repr(e)[:400]]}
                takes.append((r,) + judge(sc, r))
            bad = [t for t in takes if not t[1]]
            res, good, label = bad[0] if bad else takes[-1]
            if len(takes) > 1:
                res = dict(res, takes=[{"offset_ticks": t[0].get("offset_ticks"), "tags": t[0].get("tags"),
                                        "verdict": t[2]} for t in takes])
                lat = [t for t in takes if -(t[0].get("offset_ticks") or 0) >= 4]
                label = "%s; %d take(s), %d with capture latency (offsets %s)%s" % (
                    label.split(" (")[0], len(takes), len(lat),
                    ",".join(str(t[0].get("offset_ticks")) for t in takes),
                    "" if not lat else ", each lost its start" if all("start_lost" in t[0].get("tags", []) for t in lat)
                    else "")
            res.update({"expect": sc["expect"], "defects": sc.get("defects"), "flips": sc.get("flips"),
                        "verdict": label, "matches": good})
            results[sc["name"]] = res
            mismatches += 0 if good else 1
            print("%s %-20s %s" % ("ok  " if good else "BAD ", sc["name"], label), flush=True)
            print("       written %s, recorded %s, missing %s, extra %s, late note-offs %s, offset %s ticks; tags %s"
                  % (res.get("written"), res.get("recorded"), res.get("missing"), res.get("extra"),
                     res.get("late_offs"), res.get("offset_ticks"), ",".join(res.get("tags", [])) or "-"))
            for line in res.get("examples", [])[:4]:
                print("       " + line[:300])
            for line in res.get("file_notes", []):
                print("       file: " + line)
    finally:
        eng.stop()
        if a.json:
            with open(a.json, "w") as f:
                json.dump(results, f, indent=1, default=str)
        if not a.keep:
            shutil.rmtree(scratch, ignore_errors=True)
    xf = [n for n, r in results.items() if r["matches"] and r["verdict"].startswith("XFAIL")]
    print("\n# %d scenario(s), %d matched their expectation, %d did not (%.0f s)"
          % (len(results), len(results) - mismatches, mismatches, time.time() - t0))
    if xf:
        print("# expected failures (flip to pass as these land):")
        for n in xf:
            print("#   %-20s %-28s -> %s" % (n, ",".join(results[n]["defects"]), results[n]["flips"]))
    return mismatches


if __name__ == "__main__":
    sys.exit(main())
