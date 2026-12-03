#!/usr/bin/env python3
"""Loop wrap and stop through an installed third-party VST3 synth on an MPE track (eng-mpe-loop-wrap).

  mpe_synth_wrap_test.py [--engine hypnomix/engine/engine-dev] [--port 5185] --scratch DIR [--keep]

Uses the first of Surge XT, Vital, Equator2 that is installed (user or system VST3 folder) and that the engine
scans and loads; only that bundle is scanned (HYPNOMIX_VST3_PATH points at a folder holding a link to it), so no
other installed plug-in is touched. Exits 77 (skip) when none is installed.

Src (MPE lower zone, so the engine sends the synth the MPE Configuration Message and bend ranges) plays one note
on member channel 2 that starts inside the loop and is held past the loop end, with a pitch bend; the loop
(0.5 .. 3.0 s) has no note in its first 1.7 s (the note: 2.2 .. 3.4 s). Silent Dummy backend, Src's meter in RMS mode.
Checks:
  - the plug-in loads on the MPE track and the engine keeps answering
  - rolling in the loop: sound while the note plays (2.4 .. 2.95 s into the timeline)
  - after each wrap the note is ended: the RMS meter reads below -50 dB 1.2 .. 1.65 s after the wrap (the meter falls slowly)
    until the next note-on
  - after stop: silent within 1.5 s
  - offline track_bounce 0 .. 4.0 s (no loop): audio while the note plays, silent tail after its note-off

Exit status: number of failed checks (0 = all pass), 77 = no synth to test.
"""
import argparse, math, os, pwd, shutil, sys, time, wave

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(HERE, "mpe"))
import mpe_smf, mpe_engine  # noqa: E402
from mpe_engine import NAME  # noqa: E402

PPQ = mpe_smf.PPQ
SR = 48000
SPT = 12.5
QUIET_DB = -60.0   # "silent" in the bounce: RMS below this
METER_QUIET_DB = -50.0  # "silent" on the live RMS meter (it falls ~30 dB in the first 0.6 s; a held note reads ~-17)
LOUD_DB = -45.0    # "sounding": RMS above this

REAL_HOME = pwd.getpwuid(os.getuid()).pw_dir
CANDIDATES = [  # (name shown by the scan, bundle)
    ("Surge XT", "Surge XT.vst3"),
    ("Vital", "Vital.vst3"),
    ("Equator2", "Equator2.vst3"),
]
VST3_DIRS = [os.path.join(REAL_HOME, "Library/Audio/Plug-Ins/VST3"), "/Library/Audio/Plug-Ins/VST3"]


class Checks:
    def __init__(self):
        self.n_fail = 0
        self.n_ok = 0

    def ok(self, cond, what, detail=""):
        if cond:
            self.n_ok += 1
        else:
            self.n_fail += 1
        print(f"   {'ok    ' if cond else 'FAIL  '}{what}" + (f"  [{detail}]" if detail else ""), flush=True)
        return cond


def find_bundle(bundle):
    for d in VST3_DIRS:
        p = os.path.join(d, bundle)
        if os.path.isdir(p):
            return p
    return None


def wav_window_db(path, t0, t1):
    with wave.open(path, "rb") as w:
        nch, width, rate = w.getnchannels(), w.getsampwidth(), w.getframerate()
        w.setpos(int(t0 * rate))
        raw = w.readframes(max(0, int((t1 - t0) * rate)))
    if width != 2 or not raw:
        return None
    import array
    a = array.array("h", raw)
    if not a:
        return None
    ms = sum(x * x for x in a) / len(a) / (32768.0 ** 2)
    return 10 * math.log10(ms) if ms > 0 else -200.0


def rms_db(eng, rid):
    r = eng.call("meters_get", {"route_ids": [rid]})
    for m in r.get("routes", r.get("meters", [])):
        if str(m.get("id")) == str(rid) or len(r.get("routes", [])) == 1:
            v = m.get("rmsDb")
            if isinstance(v, list):
                v = max([x for x in v if x is not None], default=None)
            return -200.0 if v is None else float(v)
    raise RuntimeError("no meter for route %s: %r" % (rid, r))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=5185)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()
    found = [(n, find_bundle(b)) for n, b in CANDIDATES if find_bundle(b)]
    if not found:
        print("SKIP: none of Surge XT, Vital, Equator2 is installed as VST3")
        sys.exit(77)
    if os.path.exists(args.scratch):
        shutil.rmtree(args.scratch)
    os.makedirs(args.scratch, exist_ok=True)
    c = Checks()

    spec = {
        "zone": "lower", "members": 15, "member_range": 48, "global_range": 2, "setup_tick": None,
        "end": 8 * PPQ,
        "notes": [{"ch": 2, "key": 60, "vel": 110, "on": 8448, "off": 13056, "bend": 0.5, "slide": 64,
                   "pressure": 80}],  # 2.2 s .. 3.4 s (1920 ticks = 0.5 s)
    }
    home = os.path.join(args.scratch, "home")
    base = os.path.join(args.scratch, "base", NAME)
    work = os.path.join(args.scratch, "work", NAME)
    eng = mpe_engine.Engine(args.engine, args.port, home, os.path.join(args.scratch, "synth.log"))
    mpe_engine.make_base(eng, base)
    mid = os.path.join(args.scratch, "synth.mid")
    mpe_smf.write(mid, spec)
    snap = mpe_engine.prepare(base, work, mid, 8 * PPQ, region_at_ticks=0, discrete=True)

    chosen = None
    for name, path in found:
        vdir = os.path.join(args.scratch, "vst3-" + name.replace(" ", "_"))
        os.makedirs(vdir, exist_ok=True)
        os.symlink(path, os.path.join(vdir, os.path.basename(path)))
        os.environ["HYPNOMIX_VST3_PATH"] = vdir
        print(f"-- trying {name} ({path})", flush=True)
        eng.start([snap])
        try:
            eng.call("plugin_rescan", {"formats": ["vst3"], "force": True, "timeoutSec": 60})
            t_end = time.time() + 180
            st = {}
            while time.time() < t_end:
                st = eng.call("plugin_scan_status")
                if not st.get("scanning", st.get("running", st.get("inProgress", False))):
                    break
                time.sleep(1)
            avail = eng.call("plugin_list_available", {"search": name.split()[0]}).get("plugins", [])
            inst = [p for p in avail if "vst3" in str(p.get("type", "")).lower() or "vst3" in str(p.get("pluginId", "")).lower()]
            print(f"   scan: {st} -> {[(p.get('name'), p.get('type'), p.get('isInstrument')) for p in inst]}", flush=True)
            inst = [p for p in inst if (p.get("name") or "").lower().startswith(name.lower())
                    and "effect" not in (p.get("name") or "").lower()]
            if not inst:
                print(f"   {name}: not found by the scan", flush=True)
                eng.stop()
                continue
            ids = mpe_engine.tracks(eng)
            src = ids["Src"]
            r = eng.call("plugin_add_by_plugin_id", {"id": src, "pluginId": inst[0]["pluginId"]})
            print(f"   add: {str(r)[:200]}", flush=True)
            chosen = (name, src)
            break
        except Exception as e:
            print(f"   {name}: {e}", flush=True)
            eng.stop()
    if not chosen:
        c.ok(False, "one of the installed synths scans and loads as a VST3 instrument", str(found))
        print(f"\nSummary: {c.n_ok} passed, {c.n_fail} failed", flush=True)
        sys.exit(c.n_fail)
    name, src = chosen
    try:
        c.ok(eng.call("transport_get_state") is not None, f"{name} loaded on the MPE track; the engine answers")
        eng.call("track_set_mpe", {"track_id": src, "zone": "lower", "members": 15, "member_bend_range": 48})
        try:
            d = eng.call("plugin_get_description", {"id": src, "pluginIndex": 0})
            mpe_params = [p for p in d.get("parameters", []) if "mpe" in str(p.get("name", "")).lower()]
            print(f"   MPE-named parameters: {[(p.get('index'), p.get('name')) for p in mpe_params][:5]}", flush=True)
        except Exception as e:
            print("   plugin_get_description:", e, flush=True)
        eng.call("meters_get", {"route_ids": [src], "ensure_rms": True})

        L, E = int(0.5 * SR), int(3.0 * SR)
        eng.call("transport_loop_location_samples", {"startSample": L, "endSample": E})
        eng.call("transport_loop_toggle", {"enabled": True})
        eng.call("transport_locate_sample", {"sample": L})
        time.sleep(0.5)
        eng.call("transport_play")
        samples = []
        t_end = time.time() + 9.0
        while time.time() < t_end:
            st = eng.call("transport_get_state")
            pos = int(st.get("positionSamples", st.get("sample", 0)))
            samples.append((time.time(), pos, rms_db(eng, src)))
            time.sleep(0.03)
        eng.call("transport_stop")
        t_stop = time.time()
        after = []
        while time.time() < t_stop + 2.0:
            after.append((time.time() - t_stop, rms_db(eng, src)))
            time.sleep(0.05)
        t0 = samples[0][0]
        if args.keep:
            with open(os.path.join(args.scratch, "meter_series.txt"), "w") as f:
                for t, p, db in samples:
                    f.write(f"{t - t0:.3f} {p / SR:.3f} {db:.1f}\n")
        late = [(p, db) for t, p, db in samples if t - t0 > 2.6]  # from the second pass on
        loud = [db for p, db in late if 2.4 * SR <= p < 2.95 * SR]
        quiet = [db for p, db in late if 1.7 * SR <= p < 2.15 * SR]  # 1.2 .. 1.65 s after the wrap
        c.ok(loud and min(loud) > LOUD_DB, f"{name}: sound while the note plays in the loop",
             f"min {min(loud) if loud else None:.1f} dB over {len(loud)} reads")
        c.ok(quiet and max(quiet) < METER_QUIET_DB,
             f"{name}: silent again after every wrap (the held note ended at the loop end), below "
             f"{METER_QUIET_DB} dB",
             f"max {max(quiet) if quiet else None:.1f} dB over {len(quiet)} reads")
        tail = [db for t, db in after if t > 1.5]
        c.ok(tail and max(tail) < METER_QUIET_DB, f"{name}: silent 1.5 s after stop", f"max {max(tail) if tail else None:.1f} dB")

        out = os.path.join(args.scratch, "synth_bounce.wav")
        eng.call("transport_loop_toggle", {"enabled": False})
        r = eng.call("track_bounce", {"track_id": src, "path": out, "start_samples": 0,
                                      "end_samples": int(4.0 * SR), "bit_depth": 16, "wait_ms": 30000})
        path = r.get("path", out)
        if c.ok(os.path.isfile(path), f"{name}: offline bounce wrote a WAV", path):
            on = wav_window_db(path, 2.4, 3.3)
            tail = wav_window_db(path, 3.75, 4.0)
            c.ok(on is not None and on > LOUD_DB, f"{name}: bounce has the note", f"{on:.1f} dB")
            c.ok(tail is not None and tail < QUIET_DB, f"{name}: bounce tail silent after the note-off",
                 f"{tail:.1f} dB")
            if args.keep:
                print("   bounce kept at", path)
        c.ok(eng.call("transport_get_state") is not None, f"{name}: engine still answers at the end")
    finally:
        eng.stop()
    print(f"\nSummary: {c.n_ok} passed, {c.n_fail} failed ({name})", flush=True)
    if not args.keep:
        shutil.rmtree(args.scratch, ignore_errors=True)
    sys.exit(c.n_fail)


if __name__ == "__main__":
    main()
