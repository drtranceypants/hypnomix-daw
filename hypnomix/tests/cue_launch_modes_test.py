#!/usr/bin/env python3
"""Verify Launch Modes (Trigger re-trigger, Gate, Repeat, Toggle, Legato) and Global Launch Quantization (Dummy backend).

Exit status = number of failed checks.
"""
import argparse, json, math, os, shutil, signal, struct, subprocess, sys, tempfile, time, urllib.request, wave

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=5395)
ap.add_argument("--keep", action="store_true")
a = ap.parse_args()

SR = 48000
BAR = 2 * SR      # 120 BPM, 4/4 -> 96000 samples / bar
BEAT = BAR // 4   # 24000 samples / beat (0.5 s)
FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


def make_wav(path, seconds=4.0, freq=440.0):
    n = int(SR * seconds)
    with wave.open(path, "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(SR)
        buf = bytearray()
        for i in range(n):
            v = int(0.45 * 32767 * math.sin(2.0 * math.pi * freq * i / SR))
            buf += struct.pack("<hh", v, v)
        w.writeframes(bytes(buf))


def make_midi_2bars(path, note=60):
    tpq = 480
    def vlq(val):
        out = [val & 0x7F]
        val >>= 7
        while val:
            out.append((val & 0x7F) | 0x80)
            val >>= 7
        return bytes(reversed(out))
    trk = bytearray()
    for idx in range(4):
        trk += vlq(0 if idx == 0 else tpq) + bytes([0x90, note + idx, 100])
        trk += vlq(tpq) + bytes([0x80, note + idx, 0])
    trk += vlq(0) + b"\xFF\x2F\x00"
    hdr = b"MThd" + struct.pack(">IHHH", 6, 0, 1, tpq)
    mtrk = b"MTrk" + struct.pack(">I", len(trk)) + bytes(trk)
    with open(path, "wb") as f:
        f.write(hdr + mtrk)


scratch = tempfile.mkdtemp(prefix="hx-launch-")
sess_dir = os.path.join(scratch, "LaunchSess")
log_path = os.path.join(scratch, "engine.out")

env = os.environ.copy()
for k, sub in (("HOME", "home"), ("HYPNOMIX_HOME", "hm"), ("HYPNOMIX_APP_HOME", "app")):
    d = os.path.join(scratch, sub)
    os.makedirs(d, exist_ok=True)
    env[k] = d
env["HYPNOMIX_DISKCARE"] = "off"

proc = None
rpc_id = [0]


def call(name, args=None, timeout=60):
    rpc_id[0] += 1
    body = json.dumps({
        "jsonrpc": "2.0", "id": rpc_id[0], "method": "tools/call",
        "params": {"name": name, "arguments": args or {}},
    }).encode()
    req = urllib.request.Request(
        f"http://127.0.0.1:{a.port}/mcp", data=body,
        headers={"Content-Type": "application/json", "Accept": "application/json, text/event-stream"},
    )
    r = json.loads(urllib.request.urlopen(req, timeout=timeout).read())
    if "error" in r:
        return None, r["error"]
    res = r.get("result", {})
    if res.get("isError"):
        return None, {"code": 0, "message": json.dumps(res)[:400]}
    return res.get("structuredContent", res), None


def must(name, args=None, timeout=60):
    r, e = call(name, args, timeout)
    if e:
        raise RuntimeError(f"{name} failed: {e}")
    return r


def get_track(tid):
    cl = must("cue_list", {"track_id": tid})
    return cl["tracks"][0], cl


try:
    proc = subprocess.Popen(
        [
            a.engine, "--new", "--rate", str(SR), "--backend", "None (Dummy)",
            "--port", str(a.port), "--no-websockets", "--parent-pid", str(os.getpid()),
            sess_dir, "LaunchSess",
        ],
        stdout=open(log_path, "w"), stderr=subprocess.STDOUT, env=env,
    )
    t0 = time.time()
    while time.time() - t0 < 60:
        if os.path.exists(log_path) and "HYPNOMIX-ENGINE READY" in open(log_path).read():
            break
        if proc.poll() is not None:
            sys.exit(f"engine exited early: {proc.returncode}\n" + open(log_path).read()[-1200:])
        time.sleep(0.1)

    wav_a = os.path.join(scratch, "a.wav")
    wav_b = os.path.join(scratch, "b.wav")
    mid_a = os.path.join(scratch, "a.mid")
    mid_b = os.path.join(scratch, "b.mid")
    make_wav(wav_a, seconds=4.0, freq=440.0)
    make_wav(wav_b, seconds=4.0, freq=660.0)
    make_midi_2bars(mid_a, note=60)
    make_midi_2bars(mid_b, note=67)

    must("tracks_add", {"type": "audio", "name": "AudL", "count": 1, "inputChannels": 2, "outputChannels": 2})
    must("tracks_add", {"type": "midi", "name": "MidL", "count": 1})
    tl = must("tracks_list")
    by = {t["name"]: t["id"] for t in tl.get("tracks", tl)}
    aud_id, mid_id = by["AudL"], by["MidL"]

    must("cue_set_clip", {"track_id": aud_id, "slot": 0, "file": wav_a, "beats": 8, "quantize": "beat"})
    must("cue_set_clip", {"track_id": aud_id, "slot": 1, "file": wav_b, "beats": 8, "quantize": "beat"})
    must("cue_set_clip", {"track_id": mid_id, "slot": 0, "file": mid_a, "quantize": "beat"})
    must("cue_set_clip", {"track_id": mid_id, "slot": 1, "file": mid_b, "quantize": "beat"})

    # 1. Trigger (launch_style="trigger") re-trigger of playing clip + cue_unbang ignored
    p = must("cue_set_props", {"track_id": aud_id, "slot": 0, "launch_style": "trigger", "quantize": "beat"})
    check("launch_style='trigger' maps to retrigger", p.get("launchStyle") == "retrigger", json.dumps(p))

    must("transport_locate_sample", {"sample": 0})
    must("cue_launch", {"track_id": aud_id, "slot": 0})
    # Wait until well past 35% of the 4s clip (~1.5s)
    t0 = time.time()
    pos_before = 0.0
    while time.time() - t0 < 5.0:
        tr, _ = get_track(aud_id)
        s0 = tr["slots"][0]
        if s0.get("state") == "running" and s0.get("positionFraction", 0) >= 0.35:
            pos_before = s0["positionFraction"]
            break
        time.sleep(0.03)
    # Re-launch playing Trigger clip!
    must("cue_launch", {"track_id": aud_id, "slot": 0})
    # Wait across the next beat boundary (<= 0.7s) and verify position reset back near 0!
    retriggered = False
    pos_after = pos_before
    t0 = time.time()
    while time.time() - t0 < 2.0:
        tr, _ = get_track(aud_id)
        s0 = tr["slots"][0]
        pf = s0.get("positionFraction", 1.0)
        if s0.get("state") == "running" and pf < pos_before - 0.15:
            retriggered = True
            pos_after = pf
            break
        time.sleep(0.02)
    check("Trigger re-launch resets playing clip position on quantize boundary",
          retriggered, f"pos_before={pos_before:.3f} pos_after={pos_after:.3f}")

    # cue_unbang on Trigger clip does NOT stop it
    must("cue_unbang", {"track_id": aud_id, "slot": 0})
    time.sleep(0.15)
    tr, _ = get_track(aud_id)
    check("cue_unbang ignored by Trigger clip", tr.get("playingSlot") == 0, tr.get("playingState"))
    must("cue_stop", {"track_id": aud_id, "now": True})
    time.sleep(0.08)

    # 2. Gate: down starts, up (cue_unbang) stops immediately
    must("cue_set_props", {"track_id": aud_id, "slot": 0, "launch_style": "gate", "quantize": "none"})
    must("cue_launch", {"track_id": aud_id, "slot": 0})
    time.sleep(0.12)
    tr_down, _ = get_track(aud_id)
    must("cue_unbang", {"track_id": aud_id, "slot": 0})
    time.sleep(0.08)
    tr_up, _ = get_track(aud_id)
    check("Gate plays on launch and stops immediately on cue_unbang",
          tr_down.get("playingSlot") == 0 and tr_down.get("playingState") == "running"
          and tr_up.get("playingSlot") == -1 and tr_up.get("playingState") == "stopped",
          f"down=({tr_down.get('playingSlot')},{tr_down.get('playingState')}) up=({tr_up.get('playingSlot')},{tr_up.get('playingState')})")

    # 3. Repeat: repeats every quantize step while held, stops on cue_unbang
    must("cue_set_props", {"track_id": aud_id, "slot": 0, "launch_style": "repeat", "quantize": "eighth"})
    must("cue_launch", {"track_id": aud_id, "slot": 0})
    time.sleep(0.85)  # ~3.4 eighth-notes at 120 BPM
    tr_held, _ = get_track(aud_id)
    lc = tr_held["slots"][0].get("loopCount", 0)
    must("cue_unbang", {"track_id": aud_id, "slot": 0})
    # Wait up to 2.5s (global quantize is still bar = 2s, or let's set global quantize=beat first? Wait: stop_quantized uses global quantize = bar = 2s!)
    stopped_repeat = False
    t0 = time.time()
    while time.time() - t0 < 3.0:
        tr_rel, _ = get_track(aud_id)
        if tr_rel.get("playingSlot") == -1:
            stopped_repeat = True
            break
        time.sleep(0.04)
    check("Repeat retriggers at quantize rate while held and stops on cue_unbang",
          tr_held.get("playingSlot") == 0 and lc >= 2 and stopped_repeat,
          f"held_slot={tr_held.get('playingSlot')} loopCount={lc} stopped_after_unbang={stopped_repeat}")

    # 4. Toggle: launch 1 starts, launch 2 stops
    must("cue_set_props", {"track_id": aud_id, "slot": 0, "launch_style": "toggle", "quantize": "none"})
    must("cue_set_global_quantize", {"quantize": "none"})
    must("cue_launch", {"track_id": aud_id, "slot": 0})
    time.sleep(0.1)
    tr_t1, _ = get_track(aud_id)
    must("cue_launch", {"track_id": aud_id, "slot": 0})
    time.sleep(0.15)
    tr_t2, _ = get_track(aud_id)
    check("Toggle starts on first launch and stops on second launch",
          tr_t1.get("playingSlot") == 0 and tr_t2.get("playingSlot") == -1,
          f"t1={tr_t1.get('playingSlot')} t2={tr_t2.get('playingSlot')}")
    must("cue_set_global_quantize", {"quantize": "bar"})

    # 5. Legato accepted and preserves previous clip's play position (Audio AND MIDI!)
    pa = must("cue_set_props", {"track_id": aud_id, "slot": 1, "legato": True, "launch_style": "trigger", "quantize": "none"})
    pm = must("cue_set_props", {"track_id": mid_id, "slot": 1, "legato": True, "launch_style": "trigger", "quantize": "none"})
    check("cue_set_props accepts legato=True on Audio & MIDI",
          pa.get("legato") is True and pm.get("legato") is True,
          f"aud={pa.get('legato')} mid={pm.get('legato')}")

    must("cue_set_props", {"track_id": aud_id, "slot": 0, "launch_style": "trigger", "quantize": "none", "legato": False})
    must("cue_set_props", {"track_id": mid_id, "slot": 0, "launch_style": "trigger", "quantize": "none", "legato": False})
    must("cue_launch", {"track_id": aud_id, "slot": 0})
    must("cue_launch", {"track_id": mid_id, "slot": 0})
    # Wait until both are near 40% (~1.6s into 4s clip)
    t0 = time.time()
    aud_p0 = mid_p0 = 0.0
    while time.time() - t0 < 5.0:
        at, _ = get_track(aud_id)
        mt, _ = get_track(mid_id)
        aud_p0 = at["slots"][0].get("positionFraction", 0)
        mid_p0 = mt["slots"][0].get("positionFraction", 0)
        if aud_p0 >= 0.35 and mid_p0 >= 0.35:
            break
        time.sleep(0.03)
    must("cue_launch", {"track_id": aud_id, "slot": 1})
    must("cue_launch", {"track_id": mid_id, "slot": 1})
    time.sleep(0.08)
    at1, _ = get_track(aud_id)
    mt1, _ = get_track(mid_id)
    aud_p1 = next(s for s in at1["slots"] if s["slot"] == 1).get("positionFraction", 0)
    mid_p1 = next(s for s in mt1["slots"] if s["slot"] == 1).get("positionFraction", 0)
    check("Audio Legato switch takes over previous clip's play position",
          at1.get("playingSlot") == 1 and aud_p1 >= aud_p0 - 0.05 and aud_p1 > 0.30,
          f"slot0={aud_p0:.3f} -> slot1={aud_p1:.3f}")
    check("MIDI Legato switch takes over previous clip's play position",
          mt1.get("playingSlot") == 1 and mid_p1 >= mid_p0 - 0.05 and mid_p1 > 0.30,
          f"slot0={mid_p0:.3f} -> slot1={mid_p1:.3f}")
    must("cue_stop", {"now": True})
    must("transport_stop")

    # 6. Global Launch Quantization + clip quantize="global" + "thirtysecond"
    _, cl0 = get_track(aud_id)
    check("Default globalQuantize is 'bar'", cl0.get("globalQuantize") == "bar", cl0.get("globalQuantize"))
    _, bad_gq = call("cue_set_global_quantize", {"quantize": "global"})
    check("cue_set_global_quantize refuses 'global'", bad_gq is not None, str(bad_gq))

    g32 = must("session_set_global_quantize", {"quantize": "thirtysecond"})
    _, cl32 = get_track(aud_id)
    check("Global quantize accepts 'thirtysecond' (1/32) via alias and shows in cue_list",
          g32.get("globalQuantize") == "thirtysecond" and cl32.get("globalQuantize") == "thirtysecond",
          json.dumps(g32))

    # Set slot 0 and slot 1 to quantize="global"
    g0 = must("cue_set_props", {"track_id": aud_id, "slot": 0, "quantize": "global", "legato": False})
    must("cue_set_props", {"track_id": aud_id, "slot": 1, "quantize": "global", "legato": False})
    check("Slot accepts quantize='global' and reads it back", g0.get("quantize") == "global", json.dumps(g0))

    # With globalQuantize='none', launching slot 0 mid-bar starts IMMEDIATELY (not waiting for bar line!)
    must("cue_set_global_quantize", {"quantize": "none"})
    must("transport_locate_sample", {"sample": 0})
    must("transport_play")
    while must("transport_get_state")["sample"] < int(0.15 * BAR):
        time.sleep(0.01)
    t_launch = time.perf_counter()
    must("cue_launch", {"track_id": aud_id, "slot": 0})
    tr_imm, _ = get_track(aud_id)
    dt_imm = time.perf_counter() - t_launch
    check("Clip with quantize='global' starts immediately when globalQuantize='none'",
          tr_imm.get("playingSlot") == 0 and tr_imm.get("playingState") == "running" and dt_imm < 0.5,
          f"state={tr_imm.get('playingState')} dt={dt_imm:.3f}s")

    # With globalQuantize='beat', switching to slot 1 (quantize='global') happens at next BEAT (not bar!)
    must("cue_set_global_quantize", {"quantize": "beat"})
    # Wait until just after a beat line in first half of a bar (e.g. bar 2 + 0.15 beat)
    while must("transport_get_state")["sample"] < BAR + int(0.15 * BEAT):
        time.sleep(0.01)
    t_sw = time.perf_counter()
    must("cue_launch", {"track_id": aud_id, "slot": 1})
    sw_done = False
    sw_sample = 0
    while time.perf_counter() - t_sw < 1.2:
        tr_b, cl_b = get_track(aud_id)
        if tr_b.get("playingSlot") == 1 and tr_b.get("playingState") == "running":
            sw_done = True
            sw_sample = cl_b["sample"]
            break
        time.sleep(0.015)
    check("Clip with quantize='global' switches on BEAT (~0.5s) when globalQuantize='beat' (well before next bar)",
          sw_done and (time.perf_counter() - t_sw) < 0.85 and sw_sample < 2 * BAR,
          f"sw_done={sw_done} dt={time.perf_counter() - t_sw:.3f}s sample={sw_sample} (2*BAR={2*BAR})")

    # 7. TRIGGER_UI_SET seqlock safety (Finding 7): rapid cue_set_props while RT begin_switch() reads nxt->quantization()
    #    must never spin forever; verify transport continues advancing cleanly and broken non-reloading seqlock is gone.
    import threading
    must("cue_set_props", {"track_id": aud_id, "slot": 0, "quantize": "none", "legato": False})
    must("cue_set_props", {"track_id": aud_id, "slot": 1, "quantize": "none", "legato": False})
    must("cue_launch", {"track_id": aud_id, "slot": 0})
    prop_errs = []
    stop_props = threading.Event()
    def hammer_props():
        lid = 70000
        q_cycle = ("none", "sixteenth", "eighth", "beat")
        idx = 0
        while not stop_props.is_set():
            lid += 1
            idx += 1
            try:
                body = json.dumps({
                    "jsonrpc": "2.0", "id": lid, "method": "tools/call",
                    "params": {"name": "cue_set_props", "arguments": {
                        "track_id": aud_id, "slot": 1,
                        "quantize": q_cycle[idx % len(q_cycle)],
                        "legato": (idx % 2 == 0),
                    }},
                }).encode()
                req = urllib.request.Request(
                    f"http://127.0.0.1:{a.port}/mcp", data=body,
                    headers={"Content-Type": "application/json", "Accept": "application/json"},
                )
                json.loads(urllib.request.urlopen(req, timeout=10).read())
            except Exception as exc:
                prop_errs.append(str(exc))
                break
    t_prop = threading.Thread(target=hammer_props, daemon=True)
    t_prop.start()
    s_before_sw = must("transport_get_state")["sample"]
    try:
        for i in range(40):
            must("cue_launch", {"track_id": aud_id, "slot": i % 2, "wait": False})
            if i % 10 == 0:
                must("session_save")
            time.sleep(0.01)
    finally:
        stop_props.set()
        t_prop.join(timeout=5)
    s_after_sw = must("transport_get_state")["sample"]
    tb_cc = os.path.join(TOP, "libs", "ardour", "triggerbox.cc")
    has_broken_seqlock = ("do { val = ui_state.name; } while (ui_state.generation.load () != g);" in open(tb_cc, "r", encoding="utf-8").read()) if os.path.exists(tb_cc) else False
    check("TRIGGER_UI_SET seqlock reloads g inside loop and never freezes RT during concurrent cue_set_props + switches",
          len(prop_errs) == 0 and s_after_sw > s_before_sw and not has_broken_seqlock,
          f"errs={len(prop_errs)} advanced={s_after_sw - s_before_sw} has_broken_seqlock={has_broken_seqlock}")

    # 8. Stretched Repeat accuracy (Finding 9): stretchable=True Repeat 1/32 at 240 BPM (repeat_len=1500 samples)
    #    must not overshoot to 1024-sample buffer multiples (2048-2320 samples).
    must("cue_stop", {"now": True})
    must("transport_stop")
    must("tempo_set_points", {"points": [{"bar": 1, "bpm": 240}], "mode": "replace-all"})
    must("cue_set_props", {
        "track_id": aud_id, "slot": 0,
        "launch_style": "repeat", "quantize": "thirtysecond", "stretchable": True,
    })
    must("session_set_cue_record", {"enabled": True, "write_regions": True, "write_markers": False})
    must("transport_locate_sample", {"sample": 0})
    must("cue_launch", {"track_id": aud_id, "slot": 0})
    time.sleep(0.55)  # ~17 repeats at 1500 samples (31.25 ms) each
    must("cue_stop", {"track_id": aud_id, "now": True})
    must("transport_stop")
    must("session_set_cue_record", {"enabled": False, "flush": False})
    rep_regs = must("track_get_regions", {"id": aud_id}).get("regions", [])
    rep_lens = [r["lengthSamples"] for r in rep_regs]
    interior = rep_lens[:-1] if len(rep_lens) > 1 else rep_lens
    check("Stretched Repeat 1/32 at 240 BPM produces exact 1500-sample steps (no buffer-multiple overshoot)",
          len(interior) >= 8 and all(abs(x - 1500) <= 4 for x in interior),
          f"n={len(rep_lens)} interior_sample={interior[:8]} min={min(interior) if interior else 0} max={max(interior) if interior else 0}")

    # 9. Complete seqlock tear protection (#7 finish): all ui_state.generation writers use even/odd pairing,
    #    readers reject odd generations (g & 1u), UIState::operator= does not clobber generation, and hammering
    #    multi-word quantization + direct-set name/gain yields zero torn BBT triples.
    valid_q_triples = {(1, 0, 0), (0, 1, 0), (0, 0, 480), (0, 0, 240), (-1, 0, 0)}
    q_names = ("bar", "beat", "sixteenth", "thirtysecond", "none")
    torn_reads = []
    tear_errs = []
    stop_tear = threading.Event()
    must("cue_launch", {"track_id": aud_id, "slot": 0})
    def hammer_multiword():
        lid = 80000
        idx = 0
        while not stop_tear.is_set():
            lid += 1
            idx += 1
            try:
                body = json.dumps({
                    "jsonrpc": "2.0", "id": lid, "method": "tools/call",
                    "params": {"name": "cue_set_props", "arguments": {
                        "track_id": aud_id, "slot": 1,
                        "quantize": q_names[idx % len(q_names)],
                        "gain_db": -1.0 if (idx % 2 == 0) else -3.0,
                        "name": f"Seq{idx % 4}",
                    }},
                }).encode()
                req = urllib.request.Request(
                    f"http://127.0.0.1:{a.port}/mcp", data=body,
                    headers={"Content-Type": "application/json", "Accept": "application/json"},
                )
                json.loads(urllib.request.urlopen(req, timeout=10).read())
            except Exception as exc:
                tear_errs.append(str(exc))
                break
    t_tear = threading.Thread(target=hammer_multiword, daemon=True)
    t_tear.start()
    try:
        for _ in range(30):
            cl_t = must("cue_list", {"track_id": aud_id})
            for sl in cl_t["tracks"][0]["slots"]:
                if sl.get("slot") == 1 and not sl.get("empty"):
                    q = sl.get("quantization", {})
                    triple = (q.get("bars"), q.get("beats"), q.get("ticks"))
                    if triple not in valid_q_triples:
                        torn_reads.append(triple)
            time.sleep(0.01)
    finally:
        stop_tear.set()
        t_tear.join(timeout=5)
    tb_cc_txt = open(tb_cc, "r", encoding="utf-8").read() if os.path.exists(tb_cc) else ""
    tb_h = os.path.join(TOP, "libs", "ardour", "ardour", "triggerbox.h")
    tb_h_txt = open(tb_h, "r", encoding="utf-8").read() if os.path.exists(tb_h) else ""
    single_inc_writers = tb_cc_txt.count("ui_state.generation.compare_exchange_strong (g, g+1)")
    odd_reject_count = tb_cc_txt.count("while (g & 1u)")
    op_eq_idx = tb_h_txt.find("UIState& operator=")
    op_eq_clobbers = ("generation = 0;" in tb_h_txt[op_eq_idx:op_eq_idx + 220]) if op_eq_idx >= 0 else False
    check("Seqlock tear protection: all ui_state writers paired, getters reject odd generation, 0 torn reads",
          len(tear_errs) == 0 and len(torn_reads) == 0 and single_inc_writers == 0 and odd_reject_count >= 2 and not op_eq_clobbers,
          f"errs={len(tear_errs)} torn={torn_reads[:4]} single_inc_writers={single_inc_writers} "
          f"odd_reject={odd_reject_count} op_eq_clobbers={op_eq_clobbers}")

    must("tempo_set_points", {"points": [{"bar": 1, "bpm": 120}], "mode": "replace-all"})
    must("cue_set_global_quantize", {"quantize": "bar"})
    must("cue_stop", {"now": True})
    must("transport_stop")

finally:
    if proc and proc.poll() is None:
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(10)
        except subprocess.TimeoutExpired:
            proc.kill()
    if not a.keep and not FAILS:
        shutil.rmtree(scratch, ignore_errors=True)

print(f"\n# {len(PASSES)} passed, {len(FAILS)} failed")
for f in FAILS:
    print("  FAIL:", f)
sys.exit(len(FAILS))
