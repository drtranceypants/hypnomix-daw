#!/usr/bin/env python3
"""Session-to-Arrangement region recording: end-to-end through hypnomix-engine + MCP (Dummy backend).

Tests:
1. session_set_cue_record(enabled=True) + rolling + clip launches + mid-clip stop writes
   trimmed Audio AND MIDI regions onto each track's Arrangement playlist at exact timeline
   positions (and one session_undo removes them cleanly).
2. Global transport_set_record_enable(enabled=True) + scene switches (scene 0 -> scene 1)
   writes consecutive trimmed regions for both scenes, and turning record off while rolling
   flushes immediately (sessionRegionsWritten > 0).
3. Recording Session clips past the current end of the song writes regions past song end
   and extends the session range end marker past the recorded region; write_markers=False
   suppresses cue markers while still writing regions.
4. cue_capture_to_arrangement remains backwards-compatible and also honors optional
   length_samples trimming.

Exit status = number of failed checks.
"""
import argparse, json, math, os, shutil, signal, socket, struct, subprocess, sys, tempfile, time, urllib.request, wave

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=5391)
ap.add_argument("--keep", action="store_true")
a = ap.parse_args()

SR = 48000
BAR = 2 * SR  # 120 BPM, 4/4 -> 2 seconds/bar = 96000 samples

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
    """Write a minimal 2-bar (8-beat) Format-0 SMF with notes at beats 0, 2, 4, 6."""
    tpq = 480
    def vlq(val):
        out = [val & 0x7F]
        val >>= 7
        while val:
            out.append((val & 0x7F) | 0x80)
            val >>= 7
        return bytes(reversed(out))
    trk = bytearray()
    # 4 half-note events across 8 beats (beats 0, 2, 4, 6)
    for idx in range(4):
        trk += vlq(0 if idx == 0 else tpq) + bytes([0x90, note + idx, 100])
        trk += vlq(tpq) + bytes([0x80, note + idx, 0])
    # End of track at beat 8
    trk += vlq(0) + b"\xFF\x2F\x00"
    hdr = b"MThd" + struct.pack(">IHHH", 6, 0, 1, tpq)
    mtrk = b"MTrk" + struct.pack(">I", len(trk)) + bytes(trk)
    with open(path, "wb") as f:
        f.write(hdr + mtrk)


scratch = tempfile.mkdtemp(prefix="hx-sess-rec-")
sess_dir = os.path.join(scratch, "SessRec")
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


def wait_sample_past(target, timeout=15.0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        st = must("transport_get_state")
        if st.get("sample", 0) >= target:
            return st["sample"]
        time.sleep(0.02)
    raise TimeoutError(f"transport did not reach {target}")


def get_regions(tid):
    res = must("track_get_regions", {"id": tid})
    return sorted(res.get("regions", []), key=lambda x: x.get("positionSamples", x.get("startSample", 0)))


try:
    proc = subprocess.Popen(
        [
            a.engine, "--new", "--rate", str(SR), "--backend", "None (Dummy)",
            "--port", str(a.port), "--no-websockets", "--parent-pid", str(os.getpid()),
            sess_dir, "SessRec",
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

    wav_a = os.path.join(scratch, "clip_a.wav")
    wav_b = os.path.join(scratch, "clip_b.wav")
    mid_a = os.path.join(scratch, "clip_a.mid")
    mid_b = os.path.join(scratch, "clip_b.mid")
    make_wav(wav_a, seconds=4.0, freq=440.0)   # 2 bars
    make_wav(wav_b, seconds=4.0, freq=660.0)   # 2 bars
    make_midi_2bars(mid_a, note=60)            # 2 bars
    make_midi_2bars(mid_b, note=67)            # 2 bars

    must("tracks_add", {"type": "audio", "name": "AudioSess", "count": 1, "inputChannels": 2, "outputChannels": 2})
    must("tracks_add", {"type": "midi", "name": "MidiSess", "count": 1})
    tl = must("tracks_list")
    by = {t["name"]: t["id"] for t in tl.get("tracks", tl)}
    aud_id = by["AudioSess"]
    mid_id = by["MidiSess"]

    # Load 2-bar clips into slots 0 & 1 on both tracks (quantize=bar)
    must("cue_set_clip", {"track_id": aud_id, "slot": 0, "file": wav_a, "beats": 8, "quantize": "bar", "name": "Aud0"})
    must("cue_set_clip", {"track_id": aud_id, "slot": 1, "file": wav_b, "beats": 8, "quantize": "bar", "name": "Aud1"})
    must("cue_set_clip", {"track_id": mid_id, "slot": 0, "file": mid_a, "quantize": "bar", "name": "Mid0"})
    must("cue_set_clip", {"track_id": mid_id, "slot": 1, "file": mid_b, "quantize": "bar", "name": "Mid1"})

    # 1. session_set_cue_record(enabled=True): launch scene 0 at bar 2, stop mid-clip at ~bar 3 (1 bar of 2-bar clip)
    cr = must("session_set_cue_record", {"enabled": True, "write_regions": True, "write_markers": True})
    check("session_set_cue_record returns writeRegions=True & writeMarkers=True",
          cr.get("cueRecording") is True and cr.get("writeRegions") is True and cr.get("writeMarkers") is True,
          json.dumps(cr))

    must("transport_locate_sample", {"sample": 0})
    must("transport_play")
    wait_sample_past(int(0.25 * BAR))
    must("scene_launch", {"scene": 0})
    wait_sample_past(int(1.8 * BAR))
    must("transport_stop")

    aud_regs = get_regions(aud_id)
    mid_regs = get_regions(mid_id)
    check("Audio track received 1 region from Session record", len(aud_regs) == 1, json.dumps(aud_regs))
    check("MIDI track received 1 region from Session record", len(mid_regs) == 1, json.dumps(mid_regs))
    if aud_regs:
        r0 = aud_regs[0]
        pos = r0.get("positionSamples", r0.get("startSample", -1))
        ln = r0.get("lengthSamples", -1)
        check("Audio region starts at bar 2 (BAR) and is trimmed (< 2*BAR)",
              abs(pos - BAR) <= 2048 and int(0.5 * BAR) <= ln < int(1.6 * BAR),
              f"pos={pos} (BAR={BAR}) len={ln} (2*BAR={2*BAR})")
    if mid_regs:
        r0 = mid_regs[0]
        pos = r0.get("positionSamples", r0.get("startSample", -1))
        ln = r0.get("lengthSamples", -1)
        check("MIDI region starts at bar 2 (BAR) and is trimmed (< 2*BAR)",
              abs(pos - BAR) <= 2048 and int(0.5 * BAR) <= ln < int(1.6 * BAR),
              f"pos={pos} (BAR={BAR}) len={ln}")

    # One-step undo removes both tracks' recorded regions
    must("session_undo")
    check("Single session_undo removes recorded Audio and MIDI regions",
          len(get_regions(aud_id)) == 0 and len(get_regions(mid_id)) == 0,
          f"aud={len(get_regions(aud_id))} mid={len(get_regions(mid_id))}")

    # 2. Global transport_set_record_enable(True): switch scene 0 -> scene 1, then turn off record while rolling!
    must("transport_locate_sample", {"sample": 0})
    must("transport_set_record_enable", {"enabled": True})
    must("transport_play")
    wait_sample_past(int(0.2 * BAR))
    must("scene_launch", {"scene": 0})
    wait_sample_past(int(1.25 * BAR))
    must("scene_launch", {"scene": 1})
    wait_sample_past(int(2.6 * BAR))
    # Disarm record WHILE STILL ROLLING -> flushes regions immediately!
    rec_off = must("transport_set_record_enable", {"enabled": False})
    must("cue_stop", {"now": True})
    must("transport_stop")

    aud_regs2 = get_regions(aud_id)
    mid_regs2 = get_regions(mid_id)
    check("Disarming global record while rolling flushed regions immediately",
          rec_off.get("sessionRegionsWritten", 0) >= 4 and len(aud_regs2) == 2 and len(mid_regs2) == 2,
          f"flushed={rec_off.get('sessionRegionsWritten')} aud={len(aud_regs2)} mid={len(mid_regs2)}")
    if len(aud_regs2) == 2:
        p0, l0 = aud_regs2[0]["startSample"], aud_regs2[0]["lengthSamples"]
        p1, l1 = aud_regs2[1]["startSample"], aud_regs2[1]["lengthSamples"]
        check("Audio scene 0 (~bar 2..3) followed by scene 1 (~bar 3..)",
              abs(p0 - BAR) <= 2048 and abs(l0 - BAR) <= 2048 and abs(p1 - 2 * BAR) <= 2048 and l1 > int(0.3 * BAR),
              f"r0=({p0},{l0}) r1=({p1},{l1})")

    # Clear for Test 3
    must("session_undo")

    # 3. Record PAST the current end of the song (e.g. bar 20, well past initial song end) with write_markers=False
    # Remove any cue markers written in Test 1 so fast_forward doesn't pre-launch slot 0 at far_start
    for m in must("markers_list").get("markers", []):
        if m.get("isCue") or (m.get("cueId") is not None):
            must("markers_delete_by_location_id", {"locationId": m["locationId"]})

    def session_end_sample():
        ms = must("markers_list").get("markers", [])
        for m in ms:
            if m.get("isSessionRange") and m.get("boundary") == "end":
                return int(m.get("startSample", 0))
        return 0

    end_before = session_end_sample()
    far_bar = max(20, int(end_before // BAR) + 6)
    far_start = far_bar * BAR

    # Count existing cue markers before
    ml_before = [m for m in must("markers_list").get("markers", []) if m.get("isCue") or (m.get("cueId") is not None)]

    must("session_set_cue_record", {"enabled": True, "write_regions": True, "write_markers": False})
    must("transport_locate_sample", {"sample": far_start})
    must("transport_play")
    wait_sample_past(far_start + int(0.2 * BAR))
    must("cue_launch", {"track_id": aud_id, "slot": 0})
    wait_sample_past(far_start + int(1.6 * BAR))
    must("transport_stop")

    aud_far = get_regions(aud_id)
    end_after = session_end_sample()
    ml_after = [m for m in must("markers_list").get("markers", []) if m.get("isCue") or (m.get("cueId") is not None)]
    check("Recording past song end writes region at far bar",
          len(aud_far) == 1 and abs(aud_far[0]["startSample"] - (far_start + BAR)) <= 2048,
          f"far_bar={far_bar} regs={json.dumps(aud_far)}")
    if aud_far:
        reg_end = aud_far[0]["startSample"] + aud_far[0]["lengthSamples"]
        check("Session range end extended past newly recorded region",
              end_after >= reg_end and end_after > end_before,
              f"end_before={end_before} reg_end={reg_end} end_after={end_after}")
    check("write_markers=False suppressed cue markers while writing regions",
          len(ml_after) == len(ml_before),
          f"before={len(ml_before)} after={len(ml_after)}")

    # 4. cue_capture_to_arrangement compatibility + optional length_samples trim
    cap_full = must("cue_capture_to_arrangement", {"track_id": aud_id, "slot": 1, "at_sample": 4 * BAR})
    check("cue_capture_to_arrangement full clip still works",
          cap_full.get("startSample") == 4 * BAR and abs(cap_full.get("lengthSamples", 0) - 2 * BAR) <= 4,
          json.dumps(cap_full))
    cap_trim = must("cue_capture_to_arrangement", {"track_id": aud_id, "slot": 1, "at_sample": 7 * BAR, "length_samples": BAR // 2})
    check("cue_capture_to_arrangement trims to optional length_samples",
          cap_trim.get("startSample") == 7 * BAR and cap_trim.get("lengthSamples") == BAR // 2,
          json.dumps(cap_trim))

    # 5. Stop immediately canceling a queued launch (before bar boundary) writes 0 phantom regions
    before_cancel_aud = len(get_regions(aud_id))
    before_cancel_mid = len(get_regions(mid_id))
    must("session_set_cue_record", {"enabled": True, "write_regions": True, "write_markers": False})
    must("transport_locate_sample", {"sample": int(0.15 * BAR)})
    must("transport_play")
    time.sleep(0.05)
    must("scene_launch", {"scene": 0})
    must("transport_stop")
    time.sleep(0.1)
    st_cancel = must("transport_get_state")
    after_cancel_aud = len(get_regions(aud_id))
    after_cancel_mid = len(get_regions(mid_id))
    check("Stop canceling a scene launch made just before it stays stopped and writes 0 phantom regions",
          st_cancel.get("rolling") is False
          and after_cancel_aud == before_cancel_aud
          and after_cancel_mid == before_cancel_mid,
          f"rolling={st_cancel.get('rolling')} aud={before_cancel_aud}->{after_cancel_aud} mid={before_cancel_mid}->{after_cancel_mid}")

    # 6. Single-thread region flush (Finding 3): concurrent transport_stop + UI-thread undoable commands
    # must never run begin_reversible_command concurrently from Butler and UI threads.
    import threading
    race_errs = []
    must("cue_set_props", {"track_id": aud_id, "slot": 0, "quantize": "none"})
    for i in range(12):
        must("session_set_cue_record", {"enabled": True, "write_regions": True, "write_markers": False})
        must("transport_locate_sample", {"sample": (10 + i * 2) * BAR})
        must("cue_launch", {"track_id": aud_id, "slot": 0})
        time.sleep(0.12)
        t_ui_err = []
        def ui_edit(idx=i):
            try:
                body = json.dumps({
                    "jsonrpc": "2.0", "id": 90000 + idx, "method": "tools/call",
                    "params": {"name": "tempo_set_meter", "arguments": {"bar": 2, "divisions_per_bar": 3 if (idx % 2 == 0) else 4, "note_value": 4}},
                }).encode()
                req = urllib.request.Request(
                    f"http://127.0.0.1:{a.port}/mcp", data=body,
                    headers={"Content-Type": "application/json", "Accept": "application/json"},
                )
                r = json.loads(urllib.request.urlopen(req, timeout=15).read())
                if "error" in r or r.get("result", {}).get("isError"):
                    t_ui_err.append(str(r))
            except Exception as exc:
                t_ui_err.append(str(exc))
        th = threading.Thread(target=ui_edit)
        th.start()
        must("transport_stop")
        th.join(timeout=15)
        race_errs.extend(t_ui_err)
    st_src = os.path.join(TOP, "libs", "ardour", "session_transport.cc")
    butler_direct_flush = open(st_src, "r", encoding="utf-8").read().count("flush_arrangement_regions (") if os.path.exists(st_src) else 0
    # Subtract calls to request_flush_arrangement_regions (which queue to UI loop)
    if os.path.exists(st_src):
        st_txt = open(st_src, "r", encoding="utf-8").read()
        butler_direct_flush = st_txt.count("TriggerBox::flush_arrangement_regions")
    log_txt = open(log_path, "r", encoding="utf-8", errors="replace").read()
    has_hist_err = ("abort_reversible_command" in log_txt) or ("transaction already" in log_txt.lower())
    check("Single-thread flush: 12x concurrent stop + UI undoable edit clean and 0 direct Butler flushes",
          len(race_errs) == 0 and not has_hist_err and butler_direct_flush == 0,
          f"race_errs={len(race_errs)} hist_err={has_hist_err} butler_direct_flush={butler_direct_flush}")
    must("cue_set_props", {"track_id": aud_id, "slot": 0, "quantize": "bar"})
    must("tempo_set_meter", {"bar": 2, "remove": True})

    # 7. Head trimming (Finding 4): sourceStartSamples must equal the offset for
    #    (a) Audio & MIDI cue_capture_to_arrangement with clip_offset_samples,
    #    (b) auto-punch-in recording, and (c) mid-clip session_set_cue_record(enabled=True).
    def clear_track_regions(tid):
        for reg in get_regions(tid):
            must("region_remove", {"region_id": reg["regionId"]})

    clear_track_regions(aud_id)
    clear_track_regions(mid_id)

    # 7a. Audio & MIDI cue_capture_to_arrangement with clip_offset_samples=48000, length_samples=48000
    cap_aud_off = must("cue_capture_to_arrangement", {
        "track_id": aud_id, "slot": 0, "at_sample": 0,
        "length_samples": 48000, "clip_offset_samples": 48000,
    })
    aud_cap_regs = get_regions(aud_id)
    aud_cap_ss = aud_cap_regs[0].get("sourceStartSamples", -1) if aud_cap_regs else -1
    check("Head trim (Audio capture): sourceStartSamples == 48000 and lengthSamples == 48000",
          len(aud_cap_regs) == 1
          and aud_cap_ss == 48000
          and aud_cap_regs[0].get("lengthSamples") == 48000
          and cap_aud_off.get("sourceStartSamples") == 48000,
          f"cap={cap_aud_off} reg={aud_cap_regs}")

    cap_mid_off = must("cue_capture_to_arrangement", {
        "track_id": mid_id, "slot": 0, "at_sample": 0,
        "length_samples": 48000, "clip_offset_samples": 48000,
    })
    mid_cap_regs = get_regions(mid_id)
    mid_cap_ss = mid_cap_regs[0].get("sourceStartSamples", -1) if mid_cap_regs else -1
    check("Head trim (MIDI capture): sourceStartSamples == 48000 and lengthSamples == 48000",
          len(mid_cap_regs) == 1
          and abs(mid_cap_ss - 48000) <= 4
          and abs(mid_cap_regs[0].get("lengthSamples", -1) - 48000) <= 4
          and abs(cap_mid_off.get("sourceStartSamples", -1) - 48000) <= 4,
          f"cap={cap_mid_off} reg={mid_cap_regs}")

    # 7b. Auto-punch-in [48000, 144000] during session_set_cue_record(enabled=True)
    clear_track_regions(aud_id)
    clear_track_regions(mid_id)
    must("cue_set_props", {"track_id": aud_id, "slot": 0, "quantize": "none"})
    must("cue_set_props", {"track_id": mid_id, "slot": 0, "quantize": "none"})
    must("markers_set_auto_punch_samples", {"startSample": 48000, "endSample": 144000})
    must("transport_set_punch", {"punchIn": True, "punchOut": True})
    must("session_set_cue_record", {"enabled": True, "write_regions": True, "write_markers": False})
    must("transport_locate_sample", {"sample": 0})
    must("scene_launch", {"scene": 0})
    wait_sample_past(160000)
    must("transport_stop")
    must("transport_set_punch", {"punchIn": False, "punchOut": False})
    must("session_set_cue_record", {"enabled": False, "flush": False})
    punch_aud = get_regions(aud_id)
    punch_mid = get_regions(mid_id)
    pa_ss = punch_aud[0].get("sourceStartSamples", -1) if punch_aud else -1
    pm_ss = punch_mid[0].get("sourceStartSamples", -1) if punch_mid else -1
    check("Head trim (auto-punch-in [48000, 144000]): Audio & MIDI sourceStartSamples == 48000",
          len(punch_aud) == 1 and len(punch_mid) == 1
          and punch_aud[0]["startSample"] == 48000 and punch_aud[0]["lengthSamples"] == 96000
          and abs(pa_ss - 48000) <= 2048
          and abs(pm_ss - 48000) <= 2048,
          f"aud={punch_aud} mid={punch_mid}")

    # 7c. Mid-clip session_set_cue_record(enabled=True) ~0.8s into playback
    clear_track_regions(aud_id)
    clear_track_regions(mid_id)
    must("transport_locate_sample", {"sample": 0})
    must("scene_launch", {"scene": 0})
    wait_sample_past(36000)
    must("session_set_cue_record", {"enabled": True, "write_regions": True, "write_markers": False})
    wait_sample_past(84000)
    must("transport_stop")
    must("session_set_cue_record", {"enabled": False, "flush": False})
    midclip_aud = get_regions(aud_id)
    midclip_mid = get_regions(mid_id)
    ma_ss = midclip_aud[0].get("sourceStartSamples", -1) if midclip_aud else -1
    mm_ss = midclip_mid[0].get("sourceStartSamples", -1) if midclip_mid else -1
    check("Head trim (mid-clip record enable): Audio & MIDI sourceStartSamples matches startSample offset",
          len(midclip_aud) == 1 and len(midclip_mid) == 1
          and midclip_aud[0]["startSample"] >= 30000
          and abs(ma_ss - midclip_aud[0]["startSample"]) <= 2048
          and abs(mm_ss - midclip_mid[0]["startSample"]) <= 2048,
          f"aud={midclip_aud} mid={midclip_mid}")

    must("cue_set_props", {"track_id": aud_id, "slot": 0, "quantize": "bar"})
    must("cue_set_props", {"track_id": mid_id, "slot": 0, "quantize": "bar"})

    # 8. Ring overflow safety (Finding 5): exceeding ring capacity must drop & count cleanly
    #    (never stretching the last region to fallback_end) and report droppedRecordingEvents in cue_list & log.
    clear_track_regions(aud_id)
    clear_track_regions(mid_id)
    must("tempo_set_points", {"points": [{"bar": 1, "bpm": 400}], "mode": "replace-all"})
    must("cue_set_props", {
        "track_id": aud_id, "slot": 0,
        "launch_style": "repeat", "quantize": "thirtysecond", "stretchable": False,
    })
    must("session_set_cue_record", {"enabled": True, "write_regions": True, "write_markers": False})
    must("transport_locate_sample", {"sample": 0})
    must("cue_launch", {"track_id": aud_id, "slot": 0})
    wait_sample_past(int(10.2 * SR))  # ~544 repeats at 900 samples/repeat (> 511 pairs)
    cl_ovf = must("cue_list", {"track_id": aud_id})
    must("cue_stop", {"track_id": aud_id, "now": True})
    must("transport_stop")
    must("session_set_cue_record", {"enabled": False, "flush": False})
    ovf_regs = get_regions(aud_id)
    ovf_lens = [r["lengthSamples"] for r in ovf_regs]
    max_ovf_len = max(ovf_lens) if ovf_lens else 0
    dropped_top = cl_ovf.get("droppedRecordingEvents", -1)
    dropped_tr = cl_ovf["tracks"][0].get("droppedRecordingEvents", -1)
    log_ovf = open(log_path, "r", encoding="utf-8", errors="replace").read()
    check("Ring overflow drops & counts cleanly without stretching final region (reported in cue_list + log)",
          len(ovf_regs) >= 250
          and max_ovf_len <= 1800
          and dropped_top > 0
          and dropped_tr > 0
          and "dropped" in log_ovf.lower(),
          f"n={len(ovf_regs)} max_len={max_ovf_len} last3={ovf_lens[-3:]} dropped_top={dropped_top} dropped_tr={dropped_tr}")
    must("tempo_set_points", {"points": [{"bar": 1, "bpm": 120}], "mode": "replace-all"})
    must("cue_set_props", {
        "track_id": aud_id, "slot": 0,
        "launch_style": "oneshot", "quantize": "bar", "stretchable": True,
    })

    # 9. WaitingForRetrigger recording (Finding 8): re-launching a playing 'trigger' clip while recording
    #    must split into 2 separate Arrangement regions (both with sourceStartSamples == 0).
    clear_track_regions(aud_id)
    clear_track_regions(mid_id)
    must("cue_set_props", {"track_id": aud_id, "slot": 0, "launch_style": "trigger", "quantize": "beat"})
    must("cue_set_props", {"track_id": mid_id, "slot": 0, "launch_style": "trigger", "quantize": "beat"})
    must("session_set_cue_record", {"enabled": True, "write_regions": True, "write_markers": False})
    must("transport_locate_sample", {"sample": 0})
    must("cue_launch", {"track_id": aud_id, "slot": 0, "wait": False})
    must("cue_launch", {"track_id": mid_id, "slot": 0, "wait": False})
    wait_sample_past(int(0.6 * SR))   # past beat 2 (24000) -> retrigger will land on beat 3 (48000)
    must("cue_launch", {"track_id": aud_id, "slot": 0, "wait": False})
    must("cue_launch", {"track_id": mid_id, "slot": 0, "wait": False})
    wait_sample_past(int(1.6 * SR))
    must("transport_stop")
    must("session_set_cue_record", {"enabled": False, "flush": False})
    rt_aud = get_regions(aud_id)
    rt_mid = get_regions(mid_id)
    check("WaitingForRetrigger recording writes 2 Audio & 2 MIDI regions split at beat 3 with sourceStartSamples=0",
          len(rt_aud) == 2 and len(rt_mid) == 2
          and abs(rt_aud[0]["startSample"] - 0) <= 2048
          and abs(rt_aud[0]["endSample"] - 48000) <= 2048
          and abs(rt_aud[1]["startSample"] - 48000) <= 2048
          and rt_aud[1].get("sourceStartSamples", -1) == 0
          and abs(rt_mid[1]["startSample"] - 48000) <= 2048
          and rt_mid[1].get("sourceStartSamples", -1) == 0,
          f"aud={[(r['startSample'], r['endSample'], r.get('sourceStartSamples')) for r in rt_aud]} "
          f"mid={[(r['startSample'], r['endSample'], r.get('sourceStartSamples')) for r in rt_mid]}")
    must("cue_set_props", {"track_id": aud_id, "slot": 0, "launch_style": "oneshot", "quantize": "bar"})
    must("cue_set_props", {"track_id": mid_id, "slot": 0, "launch_style": "oneshot", "quantize": "bar"})

    # 10. R2-C2: Post-record flush generation wait — transport_stop stays fast (< 500 ms), while immediate
    #     track_get_regions and session_save right after stop with heavy did_record (10 armed tracks) must
    #     see all newly recorded regions 10/10 times and persist them to disk.
    clear_track_regions(aud_id)
    must("cue_set_props", {"track_id": aud_id, "slot": 0, "quantize": "none"})
    must("tracks_add", {"type": "audio", "name": "RecArm", "count": 10, "inputChannels": 2, "outputChannels": 2})
    tl2 = must("tracks_list")
    armed_ids = [t["id"] for t in tl2.get("tracks", tl2) if str(t.get("name", "")).startswith("RecArm")]
    for aid in armed_ids:
        must("track_set_rec_enable", {"id": aid, "value": True})
    r2c2_misses = []
    r2c2_stop_ms = []
    last_saved_rid = None
    ardour_xml = os.path.join(sess_dir, "SessRec.ardour")
    for k in range(10):
        before_n = len(get_regions(aud_id))
        must("transport_locate_sample", {"sample": k * 48000})
        must("transport_set_record_enable", {"enabled": True})
        must("cue_launch", {"track_id": aud_id, "slot": 0, "wait": True})
        time.sleep(0.25)
        t_stop0 = time.perf_counter()
        must("transport_stop")
        r2c2_stop_ms.append((time.perf_counter() - t_stop0) * 1000.0)
        imm_regs = get_regions(aud_id)
        must("session_save")
        if len(imm_regs) < before_n + 1:
            time.sleep(0.25)
            delayed_regs = get_regions(aud_id)
            r2c2_misses.append((k, before_n, len(imm_regs), len(delayed_regs)))
        else:
            last_saved_rid = imm_regs[-1].get("regionId")
    saved_has_last = (last_saved_rid is not None and os.path.exists(ardour_xml)
                      and f'id="{last_saved_rid}"' in open(ardour_xml, "r", encoding="utf-8", errors="ignore").read())
    for aid in armed_ids:
        must("track_set_rec_enable", {"id": aid, "value": False})
    must("transport_set_record_enable", {"enabled": False})
    check("R2-C2: immediate track_get_regions & session_save after did_record stop see new regions 10/10 (fast stop)",
          len(r2c2_misses) == 0 and saved_has_last and max(r2c2_stop_ms) < 500.0,
          f"passed={10 - len(r2c2_misses)}/10 misses={r2c2_misses[:4]} saved_has_last={saved_has_last} "
          f"stop_ms_max={max(r2c2_stop_ms):.1f}")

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
