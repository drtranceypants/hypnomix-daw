#!/usr/bin/env python3
"""Loop wrap under change: editing the loop while rolling, and live input during the wrap (eng-mpe-loop-wrap).

  mpe_loop_edit_test.py [--engine hypnomix/engine/engine-dev] [--port 5180] --scratch DIR [--keep] [--only NAME]

Tests (Dummy backend, silent; Src plays a clip, Rec's input monitor reads what Src sends):
  1. loop_edit (twice: Src in MPE mode, then a plain MIDI track):
     Held notes with bend, channel pressure and CC 74 on channels 2-5. While rolling in a loop:
       a. loop end moved earlier, still after the playhead
       b. loop end moved before the playhead (the transport jumps back to loop start)
       c. loop start moved later
       d. loop shrunk to shorter than one process cycle
       e. a normal loop again, then looping turned off mid-pass (playback runs on past every note-off)
     Checks: no note-on while the same note already sounds (no duplicate), every clip note ended before stop
     (by its own note-off: after looping is off the clip plays out), the controller restore at every wrap is
     exactly the loop-start state of one loop range (the one in force, or the one just replaced: never a mix of
     two, never missing), at most one reset burst per process cycle, and the engine still answers.
  2. live_input (Src in MPE mode, record-armed in auto monitoring, so rolling it plays disk AND input):
     Live notes on channel 1 from the Dummy "Midi Event Generators" port 1 (Short Sequence: held notes, 2 s
     cycle) while a loop wraps: a steady loop, then a loop whose end is moved twice while live notes play.
     The session splits the cycle at the loop end (AutoLoop event), so the disk reader's read ends exactly at
     loop end and the wrap goes out through the deferred path, at the start of the next sub-cycle.
     Checks: no wrap cuts a live note (no CC 123 / CC 64 = 0 / note-off for it on its channel while it is held),
     no controller restore on channel 1 while a live note holds it, restores do happen on channel 1 in wraps
     with no live note in that cycle (control), the clip's own notes on channels 1 and 2 are still ended at
     every wrap (also while a live note holds channel 1), and no duplicate clip note-on.

Exit status: number of failed checks (0 = all pass).
"""
import argparse, json, os, re, shutil, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(HERE, "mpe"))
import mpe_smf, mpe_engine  # noqa: E402
from mpe_engine import NAME  # noqa: E402

PPQ = mpe_smf.PPQ  # 1920
SPT = 12.5         # samples per tick at 120 BPM, 48 kHz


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


class Collector:
    """Reads Rec's input monitor on a thread; mark() returns the index of the next event (an epoch boundary)."""

    def __init__(self, eng, rec_id):
        self.eng, self.rec_id = eng, rec_id
        r = eng.call("midi_monitor_get", {"track_id": rec_id, "reset": True})
        self.since = r.get("nextSince", 0)
        self.events, self.missed = [], 0
        self.lock = threading.RLock()
        self.stop_flag = False
        self.th = threading.Thread(target=self._run, daemon=True)
        self.th.start()

    def _poll(self):
        with self.lock:  # one read at a time: two reads from the same 'since' would duplicate events
            r = self.eng.call("midi_monitor_get", {"track_id": self.rec_id, "since": self.since, "max_events": 4096})
            evs = r.get("recent", [])
            self.missed += int(r.get("missed", 0) or 0)
            self.events.extend(evs)
            self.since = r.get("nextSince", self.since + len(evs))

    def _run(self):
        while not self.stop_flag:
            try:
                self._poll()
            except Exception as e:  # engine gone: the main thread reports it
                print("   monitor poll error:", e, flush=True)
                return
            time.sleep(0.02)

    def mark(self):
        with self.lock:
            self._poll()
            return len(self.events)

    def finish(self):
        self.stop_flag = True
        self.th.join(5)
        self._poll()
        return self.events


def sample_events(spec):
    return [(t * SPT, m) for t, m in mpe_smf.events(spec)]


def loop_state(evs, L, E, mpe):
    """The restore DiskReader::update_loop_start_state builds for loop L..E: {ch(1-based): {kind: value}}."""
    st = {c: {} for c in range(16)}
    if mpe:  # lower zone, 15 members: every channel
        for c in range(16):
            st[c] = {"bend": 8192, "pressure": 0, "cc74": 64}
    for t, m in evs:
        if t >= E:
            break
        kind, ch = m[0] & 0xF0, m[0] & 0x0F
        if t < L:
            if kind == 0xE0:
                st[ch]["bend"] = m[1] | (m[2] << 7)
            elif kind == 0xD0:
                st[ch]["pressure"] = m[1]
            elif kind == 0xB0 and m[1] == 74:
                st[ch]["cc74"] = m[2]
        else:
            if kind == 0xE0 and "bend" not in st[ch]:
                st[ch]["bend"] = 8192
            elif kind == 0xD0 and "pressure" not in st[ch]:
                st[ch]["pressure"] = 0
    return {c + 1: v for c, v in st.items() if v}


def ev_kind(e):
    t = e.get("type")
    if t == "cc":
        return "cc74" if e.get("cc") == 74 else None
    return t if t in ("bend", "pressure") else None


def bursts(events, buf):
    """Times at which a loop wrap's reset burst (CC 123 on 8+ channels) went out, in order. A locate's burst
    (the transport jumping to loop start when looping starts or the loop moves away from the playhead) is an
    immediate event, written at the last sample of a cycle with no controller restore: not a wrap."""
    by_t = {}
    for e in events:
        if e.get("type") == "cc" and e.get("cc") == 123:
            by_t.setdefault(e["time"], set()).add(e["ch"])
    ts = sorted(t for t, chs in by_t.items() if len(chs) >= 8)
    return [t for t in ts if not (t % buf == buf - 1 and not restore_at(events, t))]


def restore_at(events, t):
    out = {}
    for e in events:
        if e["time"] == t and ev_kind(e):
            out.setdefault(e["ch"], {})[ev_kind(e)] = e["value"]
    return out


def note_problems(events, ignore_ch_keys=()):
    """(duplicate note-ons, notes still open at the end) for the clip's notes."""
    on, dups = {}, []
    for e in events:
        if e.get("type") not in ("note_on", "note_off"):
            if e.get("type") == "cc" and e.get("cc") == 123:
                for k in [k for k in on if k[0] == e["ch"]]:
                    del on[k]
            continue
        k = (e["ch"], e["key"])
        if k in ignore_ch_keys:
            continue
        if e["type"] == "note_on":
            if k in on:
                dups.append((k, on[k], e["time"]))
            on[k] = e["time"]
        else:
            on.pop(k, None)
    return dups, on


def engine_buffer(eng):
    r = eng.call("engine_get_latency")
    for k in ("bufferSize", "bufferSamples", "buffer_size", "buffer_samples", "blockSize"):
        if isinstance(r.get(k), int):
            return r[k]
    for v in r.values():
        if isinstance(v, dict):
            for k in ("samples", "bufferSize"):
                if isinstance(v.get(k), int):
                    return v[k]
    raise RuntimeError("no buffer size in engine_get_latency: %r" % r)


def position(eng):
    st = eng.call("transport_get_state")
    return int(st.get("positionSamples", st.get("sample", 0)))


def set_loop(eng, L, E):
    eng.call("transport_loop_location_samples", {"startSample": int(L), "endSample": int(E)})


# ---------------------------------------------------------------------------------------------- loop_edit

EDIT_SPEC = {
    "zone": "lower", "members": 15, "member_range": 48, "global_range": 2, "setup_tick": None,
    "end": 4 * PPQ,
    "notes": [
        # held from before every loop start to after every loop end; moves inside the loop
        {"ch": 2, "key": 60, "vel": 96, "on": 400, "off": 7000, "bend": 1.0, "slide": 55, "pressure": 40,
         "bend_curve": [(3000, 3.0)], "slide_curve": [(3000, 100)], "pressure_curve": [(3000, 90)]},
        # short note inside the loop
        {"ch": 3, "key": 64, "vel": 100, "on": 2000, "off": 2600, "bend": -0.5, "slide": 80, "pressure": 60},
        # inside the loop only, no reset after it: its expression must not carry into the next pass
        {"ch": 4, "key": 67, "vel": 90, "on": 3500, "off": 6500, "bend": 2.0, "slide": 90, "pressure": 70,
         "reset": False},
        # held across several loop ends
        {"ch": 5, "key": 72, "vel": 90, "on": 1000, "off": 5000, "bend": 0.25, "slide": 30, "pressure": 20,
         "bend_curve": [(4200, -1.0)]},
    ],
}


def run_loop_edit(eng, c, src_id, rec_id, mpe, buf):
    label = "MPE" if mpe else "plain MIDI"
    print(f"-- loop_edit, {label} track", flush=True)
    eng.call("track_set_mpe", {"track_id": src_id, "zone": "lower" if mpe else "off"})
    evs = sample_events(EDIT_SPEC)

    L, E = 1200 * SPT, 4600 * SPT  # 15000 .. 57500
    set_loop(eng, L, E)
    eng.call("transport_loop_toggle", {"enabled": False})
    eng.call("transport_loop_toggle", {"enabled": True})
    eng.call("transport_locate_sample", {"sample": int(L)})
    time.sleep(0.3)

    col = Collector(eng, rec_id)
    epochs = [(0, (L, E), "initial")]
    eng.call("transport_play")
    time.sleep(1.2)

    def edit(newL, newE, what, roll):
        set_loop(eng, newL, newE)
        epochs.append((col.mark(), (newL, newE), what))
        time.sleep(roll)

    # a. loop end earlier, after the playhead: wait until the playhead is early in a pass
    t_end = time.time() + 2
    while time.time() < t_end and not (L + 2000 < position(eng) < L + 14000):
        time.sleep(0.01)
    p = position(eng)
    edit(L, max(p + 12000, 3300 * SPT), "end earlier, after the playhead", 1.2)
    E = epochs[-1][1][1]
    # b. loop end before the playhead
    t_end = time.time() + 2
    while time.time() < t_end and not (position(eng) > L + 12000):
        time.sleep(0.01)
    p = position(eng)
    newE = max(L + 4000, p - 6000)
    edit(L, newE, "end before the playhead", 1.2)
    E = newE
    # c. loop start later
    edit(1600 * SPT, 4000 * SPT, "start later", 1.2)
    L, E = 1600 * SPT, 4000 * SPT
    # d. shorter than one process cycle
    edit(2200 * SPT, 2200 * SPT + buf // 3, "shorter than one cycle", 0.5)
    # e. normal loop, then looping off mid-pass; the clip then plays out to its end (7680 ticks)
    edit(1200 * SPT, 4600 * SPT, "normal again", 1.0)

    eng.call("transport_loop_toggle", {"enabled": False})
    epochs.append((col.mark(), None, "loop off"))
    t_end = time.time() + 4
    while time.time() < t_end and position(eng) < 7300 * SPT:
        time.sleep(0.05)
    time.sleep(0.2)
    pre_stop = col.mark()
    eng.call("transport_stop")
    time.sleep(0.3)
    events = col.finish()
    if os.environ.get("HX_DUMP"):
        json.dump({"events": events, "epochs": epochs},
                  open(os.path.join(os.environ["HX_DUMP"], f"edit-{'mpe' if mpe else 'plain'}.json"), "w"))
    alive = eng.call("transport_get_state") is not None
    c.ok(alive, f"{label}: engine still answers after the edits")
    c.ok(col.missed == 0, f"{label}: monitor read every event", f"missed={col.missed}")

    # duplicates and stuck notes (before the stop burst: the clip played out with looping off)
    dups, still_on = note_problems(events[:pre_stop])
    c.ok(not dups, f"{label}: no note-on while the same note already sounds", f"{dups[:4]}")
    c.ok(not still_on, f"{label}: every clip note ended by its note-off before stop (no stuck note)",
         f"open={still_on}")

    # restores
    bt = bursts(events[:pre_stop], buf)
    idx_of_t = {}
    for i, e in enumerate(events):
        idx_of_t.setdefault(e["time"], i)
    per_epoch = {}
    for t in bt:
        i = idx_of_t[t]
        k = max(j for j, ep in enumerate(epochs) if ep[0] <= i)
        per_epoch.setdefault(k, []).append(t)
    print(f"   wraps per epoch: " + ", ".join(f"{epochs[k][2]}={len(v)}" for k, v in sorted(per_epoch.items())),
          flush=True)
    for k, ep in enumerate(epochs):
        if ep[1] is None:
            continue
        ts = per_epoch.get(k, [])
        if ep[2] == "shorter than one cycle":
            cyc = {}
            for t in ts:
                cyc[t // buf] = cyc.get(t // buf, 0) + 1
            c.ok(len(ts) >= 2 and max(cyc.values()) == 1,
                 f"{label}: loop shorter than a cycle: wraps go on, at most one reset burst per cycle",
                 f"bursts={len(ts)}, max per cycle={max(cyc.values()) if cyc else 0}")
        want = loop_state(evs, ep[1][0], ep[1][1], mpe)
        prev = epochs[k - 1][1] if k > 0 and epochs[k - 1][1] else None
        want_prev = loop_state(evs, prev[0], prev[1], mpe) if prev else None
        bad = []
        for n, t in enumerate(ts):
            got = restore_at(events, t)
            if got == want or (n == 0 and want_prev is not None and got == want_prev):
                continue
            bad.append((t, got))
        if ep[2] != "shorter than one cycle":
            c.ok(len(ts) >= 1, f"{label}: '{ep[2]}': at least one wrap", f"wraps={len(ts)}")
        firsts_ok = bool(ts) and (restore_at(events, ts[0]) == want
                                  or (want_prev is not None and restore_at(events, ts[0]) == want_prev))
        later_ok = all(restore_at(events, t) == want for t in ts[1:])
        c.ok(not bad and (firsts_ok or not ts) and later_ok,
             f"{label}: '{ep[2]}': every wrap restores exactly one loop range's loop-start state "
             f"(the first may still use the range just replaced, the rest the new one)",
             f"wraps={len(ts)} bad={bad[:2]} want={want}")
    # nothing restored after looping went off (no deferred wrap fires)
    off_idx = epochs[-1][0]
    late = [t for t in bt if idx_of_t[t] >= off_idx]
    c.ok(len(late) <= 1, f"{label}: no reset burst once looping is off (one in flight at most)", f"late={late}")



def test_loop_edit(exe, port, scratch):
    print("== loop_edit ==", flush=True)
    c = Checks()
    home = os.path.join(scratch, "home_edit")
    base = os.path.join(scratch, "base_edit", NAME)
    work = os.path.join(scratch, "work_edit", NAME)
    eng = mpe_engine.Engine(exe, port, home, os.path.join(scratch, "loop_edit.log"))
    mpe_engine.make_base(eng, base)
    mid = os.path.join(scratch, "loop_edit.mid")
    mpe_smf.write(mid, EDIT_SPEC)
    snap = mpe_engine.prepare(base, work, mid, 4 * PPQ, region_at_ticks=0, discrete=True)
    eng.start([snap])
    try:
        ids = mpe_engine.tracks(eng)
        buf = engine_buffer(eng)
        print(f"   buffer {buf} samples", flush=True)
        run_loop_edit(eng, c, ids["Src"], ids["Rec"], True, buf)
        run_loop_edit(eng, c, ids["Src"], ids["Rec"], False, buf)
    finally:
        eng.stop()
    return c


# --------------------------------------------------------------------------------------------- live_input

LIVE_KEYS = {64, 66, 68, 71}  # the generator's Short Sequence, channel 1


def live_spec(L, E):
    lt, et = int(L / SPT), int(E / SPT)
    return {
        "zone": "lower", "members": 15, "member_range": 48, "global_range": 2, "setup_tick": None,
        "end": 4 * PPQ,
        "notes": [
            # channel 1 (the live channel): expression set before loop start (a short note, no reset after it) ...
            {"ch": 1, "key": 48, "vel": 80, "on": lt - 300, "off": lt - 100, "bend": 0.5, "slide": 40,
             "pressure": 30, "reset": False},
            # ... and a clip note inside the loop, held past loop end (ended at every wrap, live note or not)
            {"ch": 1, "key": 50, "vel": 80, "on": lt + 100, "off": 7600, "bend": 0.5, "slide": 40, "pressure": 30},
            # channel 2: a clip note inside the loop, held past loop end (ended at every wrap)
            {"ch": 2, "key": 60, "vel": 96, "on": lt + 200, "off": 7600, "bend": 1.0, "slide": 70, "pressure": 50},
        ],
    }


def live_holds(events):
    """[(key, on_time, off_time)] for live notes on channel 1."""
    on, out = {}, []
    for e in events:
        if e.get("ch") != 1 or e.get("key") not in LIVE_KEYS:
            continue
        if e["type"] == "note_on":
            on[e["key"]] = e["time"]
        elif e["type"] == "note_off" and e["key"] in on:
            out.append((e["key"], on.pop(e["key"]), e["time"]))
    return out + [(k, t, float("inf")) for k, t in on.items()]  # still held when the capture ended


def test_live_input(exe, port, scratch):
    print("== live_input ==", flush=True)
    c = Checks()
    home = os.path.join(scratch, "home_live")
    base = os.path.join(scratch, "base_live", NAME)
    work = os.path.join(scratch, "work_live", NAME)
    eng = mpe_engine.Engine(exe, port, home, os.path.join(scratch, "live_input.log"))
    mpe_engine.make_base(eng, base)
    # loop on cycle boundaries if the buffer is a power of two up to 8192 (checked below)
    L = 2 * 8192
    E_aligned = L + 3 * 8192            # 0.512 s
    E_mid = E_aligned + 333            # not a whole number of cycles
    spec = live_spec(L, E_mid)
    mid = os.path.join(scratch, "live_input.mid")
    mpe_smf.write(mid, spec)
    snap = mpe_engine.prepare(base, work, mid, 4 * PPQ, region_at_ticks=0, discrete=True)
    x = open(snap).read()
    x = re.sub(r'<Connection other="system:midi_capture_dummy_\d+"/>', "", x)  # only what we connect below
    open(snap, "w").write(x)
    eng.start(["--midi", "Midi Event Generators", snap])
    try:
        ids = mpe_engine.tracks(eng)
        src_id, rec_id = ids["Src"], ids["Rec"]
        buf = engine_buffer(eng)
        c.ok(8192 % buf == 0, "buffer divides 8192 (the aligned loop ends on a cycle boundary)", f"buffer={buf}")
        eng.call("track_set_mpe", {"track_id": src_id, "zone": "lower", "members": 15})
        eng.call("midi_track_connect_input", {"track_id": src_id, "port": "system:midi_capture_dummy_1",
                                              "exclusive": True})
        eng.call("track_set_monitoring", {"track_id": src_id, "mode": "auto"})
        eng.call("track_set_rec_enable", {"id": src_id, "value": True})
        evs = sample_events(spec)
        results = {}
        free_total = [0]
        for name, E in (("steady loop", E_mid), ("loop end moved", E_aligned)):
            eng.call("transport_stop")
            set_loop(eng, L, E)
            eng.call("transport_loop_toggle", {"enabled": False})
            time.sleep(0.2)
            eng.call("transport_locate_sample", {"sample": L})
            time.sleep(0.3)
            col = Collector(eng, rec_id)
            # enabling the loop starts loop play (transport_play after it would leave the loop)
            r = eng.call("transport_loop_toggle", {"enabled": True})
            time.sleep(0.3)
            c.ok(eng.call("transport_loop_toggle", {"enabled": True}).get("playLoop") is True,
                 f"{name}: loop play on", str(r.get("playLoop")))
            if name == "loop end moved":
                # Move the loop end twice while live notes play (each move rebuilds the loop-start snapshot):
                # first so the next wrap lands near a cycle boundary, then so the period is whole cycles.
                def wraps_now():
                    ev = list(col.events[:col.mark()])
                    fc = next((e["time"] for e in ev if e.get("ch") == 2 and e.get("type") == "note_on"), None)
                    return [t for t in bursts(ev, buf) if fc is not None and t >= fc]
                t_end = time.time() + 5
                while time.time() < t_end and len(wraps_now()) < 2:
                    time.sleep(0.02)
                w = wraps_now()
                if len(w) >= 2:
                    extra = (E - L) - (w[-1] - w[-2])   # loop length minus wrap period (seen: 1)
                    o = w[-1] % buf
                    set_loop(eng, L, L + 24 * buf - o + extra)
                    t_end = time.time() + 2
                    while time.time() < t_end and len(wraps_now()) < len(w) + 1:
                        time.sleep(0.01)
                    set_loop(eng, L, L + 24 * buf + extra)
                    E = L + 24 * buf + extra
                time.sleep(7.0)
            else:
                time.sleep(6.0)
            pre_stop = col.mark()
            eng.call("transport_stop")
            time.sleep(0.2)
            events = col.finish()[:pre_stop]
            results[name] = (events, E)
            if os.environ.get("HX_DUMP"):
                json.dump(events, open(os.path.join(os.environ["HX_DUMP"], f"live-{name}.json"), "w"))
            c.ok(col.missed == 0, f"{name}: monitor read every event", f"missed={col.missed}")

            first_clip = next((e["time"] for e in events if e.get("ch") == 2 and e.get("type") == "note_on"), 0)
            bt = [t for t in bursts(events, buf) if t >= first_clip]
            holds = live_holds(events)
            c.ok(len(holds) >= 4, f"{name}: live notes reach the track output while rolling (input monitored)",
                 f"holds={len(holds)}")
            c.ok(len(bt) >= 6, f"{name}: the loop wraps", f"wraps={len(bt)}")
            print(f"   wrap offsets in the engine cycle: {[t % buf for t in bt]}", flush=True)
            # a locate (here: the loop end moved behind the playhead) panics the port (upstream MidiPort:
            # CC 64 = 0 and CC 123 on every channel at the cycle's last sample); that is not a wrap
            cc123_t = {e["time"] for e in events if e.get("type") == "cc" and e.get("cc") == 123}
            locates = {t for t in cc123_t if t % buf == buf - 1 and t not in bt}
            if locates:
                print(f"   locate panics (not wraps, not checked): {sorted(locates)}", flush=True)
            spanned, cut, overwritten = 0, [], []
            for key, t_on, t_off in holds:
                inside = [t for t in bt if t_on < t < t_off]
                if not inside:
                    continue
                spanned += 1
                for e in events:
                    if not (t_on < e["time"] < t_off) or e.get("ch") != 1 or e["time"] in locates:
                        continue
                    if e.get("type") == "cc" and e.get("cc") in (64, 123, 120):
                        cut.append((key, e["time"], e["cc"]))
                    elif e.get("type") == "note_off" and e.get("key") == key:
                        cut.append((key, e["time"], "note_off"))
                    elif ev_kind(e) and e["time"] in inside:
                        overwritten.append((key, e["time"], ev_kind(e), e["value"]))
            c.ok(spanned >= 1, f"{name}: live notes held across a wrap", f"{spanned}")
            c.ok(not cut, f"{name}: no wrap cuts a live note (no CC 64/123 or note-off on its channel)", f"{cut[:4]}")
            c.ok(not overwritten, f"{name}: no loop-start restore on channel 1 while a live note holds it",
                 f"{overwritten[:4]}")
            # control: wraps while channel 1 is free restore its loop-start state
            want1 = loop_state(evs, L, E, True).get(1)
            # free: no live note sounds at any time in the wrap's cycle (the input is tracked a cycle at a time)
            free = [t for t in bt if not any(t_on < (t // buf + 1) * buf and t_off >= (t // buf) * buf
                                             for _, t_on, t_off in holds)]
            restored = [t for t in free if restore_at(events, t).get(1) == want1]
            free_total[0] += len(free)
            c.ok(len(restored) == len(free),
                 f"{name}: wraps with channel 1 free restore its loop-start state ({want1})",
                 f"{len(restored)}/{len(free)}")
            # the clip's own notes are still ended
            def ended(ch, key):
                """(wraps where the clip note sounded just before, those of them that end it)"""
                due, done = [], []
                for t in bt:
                    last = [e["type"] for e in events if e["time"] < t and e.get("ch") == ch and e.get("key") == key
                            and e.get("type") in ("note_on", "note_off")]
                    if last and last[-1] == "note_on":
                        due.append(t)
                        if any(e["time"] == t and e.get("ch") == ch and e.get("type") == "note_off"
                               and e.get("key") == key for e in events):
                            done.append(t)
                return due, done
            due2, done2 = ended(2, 60)
            c.ok(len(due2) >= 5 and done2 == due2, f"{name}: the clip's channel 2 note is ended at every wrap",
                 f"{len(done2)}/{len(due2)} wraps where it sounded")
            due1, done1 = ended(1, 50)
            held_wraps = [t for t in due1 if any(a < t < b for _, a, b in holds)]
            c.ok(len(due1) >= 5 and done1 == due1 and held_wraps,
                 f"{name}: the clip's note on the live channel is ended at every wrap, also while a live note "
                 f"holds the channel", f"{len(done1)}/{len(due1)}, {len(held_wraps)} with a live note held")
            dups, _ = note_problems(events, ignore_ch_keys={(1, k) for k in LIVE_KEYS})
            c.ok(not dups, f"{name}: no duplicate clip note-on", f"{dups[:3]}")
        c.ok(free_total[0] >= 1, "some wraps came with channel 1 free (the restore control ran)", f"{free_total[0]}")
        eng.call("track_set_rec_enable", {"id": src_id, "value": False})
    finally:
        eng.stop()
    return c


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=5180)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--only", choices=["loop_edit", "live_input"])
    args = ap.parse_args()
    if os.path.exists(args.scratch):
        shutil.rmtree(args.scratch)
    os.makedirs(args.scratch, exist_ok=True)
    cs = []
    if args.only in (None, "loop_edit"):
        cs.append(test_loop_edit(args.engine, args.port, args.scratch))
    if args.only in (None, "live_input"):
        cs.append(test_live_input(args.engine, args.port + 1, args.scratch))
    ok, fail = sum(x.n_ok for x in cs), sum(x.n_fail for x in cs)
    print(f"\nSummary: {ok} passed, {fail} failed", flush=True)
    if not args.keep:
        shutil.rmtree(args.scratch, ignore_errors=True)
    sys.exit(min(fail, 125))


if __name__ == "__main__":
    main()
