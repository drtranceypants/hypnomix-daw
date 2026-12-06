#!/usr/bin/env python3
"""No stale _cue_overrides_disk while stopped & exact Cycle 1 behavior on restart (cues_test style, Dummy backend).

  cue_stop_restart_cycle1_test.py [--engine hypnomix/engine/engine-dev] [--port 5401]
                                  [--session DIR] [--source ~/hypnomix-daw/test-sessions/e2e/Demo]

Verifies Ableton Live parity item (c) on Demo's Drums + Vocals tracks:
1. Baseline bounce of Drums bars 21-22 captures loud Arrangement audio (> -30 dB).
2. Play clip on Drums -> transport_stop: while STILL STOPPED, cueOverridesDisk must be False
   (never stale!) while leftArrangement remains True in cue_list and track_get_info.
3. Press transport_play at bar 21 WITHOUT Back to Arrangement: Drums stays SILENT (< -60 dB)
   from Cycle 1 onward while Vocals plays its Arrangement (> -30 dB).
4. Stop -> call cue_back_to_arrangement WHILE STOPPED -> flags immediately False while stopped ->
   bounce of Drums bars 21-22 matches baseline sample-for-sample from sample 0 (zero Cycle-1
   stale silence!), and live transport_play at bar 21 immediately meters > -20 dB.
5. Stop at bar 21 (loud Drums Arrangement at sample 21*BAR, leftArrangement=False), load a
   SILENT WAV clip in Drums slot 0 (quantize='bar'), wait for meter to settle < -60 dB, and
   cue_launch from stopped: Cycle 1 and onward must stay < -60 dB (ZERO Arrangement bleed on
   Cycle 1!) with leftArrangement=True and cueOverridesDisk=True.
6. Stop -> cue_back_to_arrangement while stopped -> transport_play at bar 21 -> Drums Arrangement
   plays loud (> -20 dB) again immediately.

Exit status = number of failed checks.
"""
import argparse, json, math, os, shutil, signal, socket, struct, subprocess, sys, tempfile, time, urllib.request, wave

import numpy as np
import soundfile as sf

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=5401)
ap.add_argument("--session", default=None)
ap.add_argument("--source", default=os.path.expanduser("~/hypnomix-daw/test-sessions/e2e/Demo"))
ap.add_argument("--keep", action="store_true")
a = ap.parse_args()

FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


tmp_root = None
if a.session:
    sess = os.path.abspath(a.session)
    if os.path.exists(sess):
        shutil.rmtree(sess)
    os.makedirs(os.path.dirname(sess), exist_ok=True)
else:
    tmp_root = tempfile.mkdtemp(prefix="hx-cycle1-")
    sess = os.path.join(tmp_root, "Demo")

if subprocess.run(["cp", "-cR", a.source, sess], capture_output=True).returncode:
    shutil.copytree(a.source, sess)
name = os.path.basename(a.source.rstrip("/"))
snap = os.path.join(sess, name + ".ardour")
if not os.path.exists(snap):
    sys.exit(f"no {name}.ardour in {a.source}")
for f in os.listdir(sess):
    if f.endswith((".pending", ".bak")) or f == "instant.xml":
        os.remove(os.path.join(sess, f))

SR = 48000
BAR = 4 * 60 * SR // 120  # 120 BPM 4/4 -> 96000 samples (2.0 s)


def make_wav(path, freq=440.0, amp=10000, seconds=4.0):
    n = int(SR * seconds)
    with wave.open(path, "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(SR)
        if amp == 0:
            wf.writeframes(b"\x00" * (n * 4))
        else:
            buf = bytearray()
            for i in range(n):
                v = int(amp * math.sin(2.0 * math.pi * freq * i / SR))
                buf += struct.pack("<hh", v, v)
            wf.writeframes(bytes(buf))


home_dir = os.path.join(sess, "_home")
os.makedirs(home_dir, exist_ok=True)
os.makedirs(os.path.join(sess, "export"), exist_ok=True)
tone_wav = os.path.join(sess, "tone-440.wav")
silent_wav = os.path.join(sess, "silent-2bar.wav")
make_wav(tone_wav, freq=440.0, amp=12000, seconds=4.0)
make_wav(silent_wav, amp=0, seconds=4.0)

proc = None
req_n = [0]


def start():
    global proc
    for i in range(60):
        s = socket.socket()
        try:
            s.bind(("127.0.0.1", a.port))
            break
        except OSError:
            if i == 59:
                sys.exit(f"port {a.port} is in use")
            time.sleep(0.25)
        finally:
            s.close()
    env = dict(os.environ)
    env["HOME"] = home_dir
    env["HYPNOMIX_HOME"] = os.path.join(home_dir, ".hypnomix")
    env["HYPNOMIX_APP_HOME"] = os.path.join(home_dir, ".hypnomix-app")
    env["HYPNOMIX_DISKCARE"] = "off"
    out = os.path.join(sess, "engine.out")
    proc = subprocess.Popen(
        [a.engine, "--backend", "None (Dummy)", "--port", str(a.port), "--no-websockets",
         "--parent-pid", str(os.getpid()), snap],
        stdout=open(out, "wb"), stderr=subprocess.STDOUT, env=env,
    )
    t0 = time.time()
    while time.time() - t0 < 90:
        txt = open(out, "rb").read().decode("utf-8", "replace")
        if "HYPNOMIX-ENGINE READY" in txt:
            return
        if proc.poll() is not None:
            sys.exit(f"engine exited ({proc.returncode}):\n" + txt[-1000:])
        time.sleep(0.2)
    sys.exit("engine did not become ready")


def mcp(tool, args=None, timeout=60):
    req_n[0] += 1
    body = json.dumps({"jsonrpc": "2.0", "id": req_n[0], "method": "tools/call",
                       "params": {"name": tool, "arguments": args or {}}}).encode()
    req = urllib.request.Request(f"http://127.0.0.1:{a.port}/mcp", data=body,
                                 headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        res = json.loads(r.read().decode())
    if "error" in res:
        raise RuntimeError(f"{tool} failed: {res['error']}")
    r0 = res["result"]
    if "structuredContent" in r0:
        return r0["structuredContent"]
    c = r0["content"]
    txt = c[-1]["text"]
    try:
        return json.loads(txt)
    except Exception:
        return txt


def meter_db(tid):
    m = mcp("meters_get", {"route_ids": [tid], "ensure_rms": True})
    rs = m.get("routes") or m.get("meters") or []
    if not rs:
        return -200.0, -200.0
    def extract(k, alt):
        v = rs[0].get(k, rs[0].get(alt))
        if isinstance(v, list):
            v = max([float(x) for x in v if x is not None] or [-200.0])
        elif v is not None:
            v = float(v)
        else:
            v = -200.0
        return v
    return extract("peakDb", "peak_db"), extract("rmsDb", "rms_db")


def max_meter_db(tid, polls=8, interval=0.05):
    best_p, best_r = -200.0, -200.0
    for _ in range(polls):
        p, r = meter_db(tid)
        if p > best_p:
            best_p = p
        if r > best_r:
            best_r = r
        time.sleep(interval)
    return best_p, best_r


def wait_quiet(tid, timeout=6.0):
    p, r = 0.0, 0.0
    t0 = time.time()
    while time.time() - t0 < timeout and (p >= -60.0 or r >= -60.0):
        time.sleep(0.2)
        p, r = meter_db(tid)
    return p, r


def bounce_drums(tid, tag):
    path = os.path.join(sess, "export", f"drums-{tag}.wav")
    b = mcp("track_bounce", {"track_id": tid, "path": path,
                             "start_samples": 20 * BAR, "end_samples": 22 * BAR, "wait_ms": 120000}, timeout=180)
    if b.get("state") != "done" or not os.path.exists(path):
        raise RuntimeError(f"track_bounce {tag} did not finish: {b}")
    data, _ = sf.read(path, dtype="float32")
    pk = float(np.abs(data).max()) if data.size else 0.0
    db = 20.0 * math.log10(pk) if pk > 1e-10 else -200.0
    return db, data


try:
    start()
    tracks = mcp("tracks_list")["tracks"]
    by = {t["name"]: str(t["id"]) for t in tracks}
    drums = by["Drums"]
    vocals = by["Vocals"]

    # 1. Baseline bounce of Drums bars 21-22
    base_db, base = bounce_drums(drums, "baseline")
    check("Baseline Drums bounce (bars 21-22) has Arrangement audio (> -30 dB)", base_db > -30.0, f"{base_db:.1f} dB")

    # Put clips in Drums slot 0 (tone) and slot 1 (silent)
    mcp("cue_set_clip", {"track_id": drums, "slot": 0, "file": tone_wav, "quantize": "none"})
    mcp("cue_set_clip", {"track_id": drums, "slot": 1, "file": silent_wav, "quantize": "bar"})

    # 2. Launch tone clip on Drums -> transport_stop -> verify cueOverridesDisk=False (NOT stale) while stopped & leftArrangement=True
    mcp("transport_locate_sample", {"sample": 20 * BAR})
    mcp("cue_launch", {"track_id": drums, "slot": 0})
    time.sleep(0.15)
    td_play = mcp("cue_list", {"track_id": drums})["tracks"][0]
    mcp("transport_stop")
    cl_stop = mcp("cue_list", {"track_id": drums})
    td_stop = cl_stop["tracks"][0]
    info_stop = mcp("track_get_info", {"id": drums})
    check("Right after transport_stop, cueOverridesDisk is False (not stale) while leftArrangement stays True",
          td_play.get("cueOverridesDisk") is True
          and cl_stop.get("rolling") is False
          and td_stop.get("playingSlot") == -1
          and td_stop.get("cueOverridesDisk") is False
          and td_stop.get("leftArrangement") is True
          and info_stop.get("cueOverridesDisk") is False
          and info_stop.get("leftArrangement") is True,
          f"play={td_play.get('cueOverridesDisk')} stop_cue={td_stop.get('leftArrangement')}/{td_stop.get('cueOverridesDisk')} stop_info={info_stop.get('leftArrangement')}/{info_stop.get('cueOverridesDisk')}")

    # 3. Wait for meter to decay, then press transport_play WITHOUT Back to Arrangement -> Drums stays SILENT from Cycle 1 while Vocals plays!
    wait_quiet(drums)
    mcp("transport_locate_sample", {"sample": 20 * BAR})
    mcp("transport_play")
    pk_d, rms_d = max_meter_db(drums, polls=10, interval=0.05)
    pk_v, _ = max_meter_db(vocals, polls=10, interval=0.05)
    check("Rolling again without Back to Arrangement keeps Drums SILENT (< -60 dB) from Cycle 1 while Vocals plays (> -30 dB)",
          pk_d < -60.0 and rms_d < -60.0 and pk_v > -30.0,
          f"drums=(peak={pk_d:.1f}, rms={rms_d:.1f}) vocals={pk_v:.1f} dB")

    # 4. Stop -> cue_back_to_arrangement WHILE STOPPED -> flags immediately clear -> bounce matches baseline sample-for-sample from sample 0!
    mcp("transport_stop")
    bta = mcp("cue_back_to_arrangement", {"track_id": drums})
    td_bta = mcp("cue_list", {"track_id": drums})["tracks"][0]
    info_bta = mcp("track_get_info", {"id": drums})
    back_db, back = bounce_drums(drums, "after-bta")
    same_all = (base.shape == back.shape and float(np.abs(base - back).max()) < 1e-4)
    same_first_block = (base.shape == back.shape and float(np.abs(base[:1024] - back[:1024]).max()) < 1e-4)
    mcp("transport_locate_sample", {"sample": 20 * BAR})
    mcp("transport_play")
    pk_live, _ = max_meter_db(drums, polls=8, interval=0.05)
    check("Back to Arrangement while stopped clears flags immediately and restores Cycle-1 Arrangement audio sample-exact",
          bta.get("leftArrangement") is False
          and td_bta.get("leftArrangement") is False
          and td_bta.get("cueOverridesDisk") is False
          and info_bta.get("leftArrangement") is False
          and back_db > -30.0
          and same_first_block
          and same_all
          and pk_live > -20.0,
          f"back_db={back_db:.1f} first1024_exact={same_first_block} all_exact={same_all} live={pk_live:.1f} dB")

    # 5. Adversarial Cycle-1 bleed check: stop at bar 20 (loud Drums Arrangement, leftArrangement=False),
    # let meter settle < -60 dB, then launch SILENT clip (slot 1, quantize='bar') from STOPPED!
    # Cycle 1 must silence Arrangement with ZERO bleed (< -60 dB peak & RMS)!
    mcp("transport_stop")
    wait_quiet(drums)
    mcp("transport_locate_sample", {"sample": 20 * BAR})
    mcp("cue_launch", {"track_id": drums, "slot": 1})
    pk_c1, rms_c1 = max_meter_db(drums, polls=12, interval=0.04)
    td_c1 = mcp("cue_list", {"track_id": drums})["tracks"][0]
    check("Launching silent clip from stopped on bar 20 has ZERO Cycle-1 Arrangement bleed (< -60 dB) and sets flags True",
          pk_c1 < -60.0 and rms_c1 < -60.0
          and td_c1.get("playingSlot") == 1
          and td_c1.get("leftArrangement") is True
          and td_c1.get("cueOverridesDisk") is True,
          f"pk={pk_c1:.1f} rms={rms_c1:.1f} slot={td_c1.get('playingSlot')} flags={td_c1.get('leftArrangement')}/{td_c1.get('cueOverridesDisk')}")

    # 6. Stop -> Back to Arrangement while stopped -> roll from bar 20 -> loud Arrangement audio returns!
    mcp("transport_stop")
    mcp("cue_back_to_arrangement")
    mcp("transport_locate_sample", {"sample": 20 * BAR})
    mcp("transport_play")
    pk_end, _ = max_meter_db(drums, polls=10, interval=0.05)
    check("Stop + Back to Arrangement + restart rolls Drums Arrangement immediately (> -20 dB)",
          pk_end > -20.0, f"pk={pk_end:.1f} dB")

    # 7. Stop immediately after a queued launch from settled stopped state cancels the launch without latching leftArrangement
    mcp("transport_stop")
    mcp("cue_back_to_arrangement")
    mcp("transport_locate_sample", {"sample": 20 * BAR + 4096})
    time.sleep(0.1)  # let locate settle into Stopped
    mcp("scene_launch", {"scene": 1})
    mcp("transport_stop")
    time.sleep(0.15)
    cl_can = mcp("cue_list", {"track_id": drums})
    td_can = cl_can["tracks"][0]
    info_can = mcp("track_get_info", {"id": drums})
    check("Stop canceling a scene launch made just before it stays stopped and does not latch leftArrangement",
          cl_can.get("rolling") is False
          and td_can.get("playingSlot") == -1
          and td_can.get("leftArrangement") is False
          and td_can.get("cueOverridesDisk") is False
          and info_can.get("leftArrangement") is False,
          f"rolling={cl_can.get('rolling')} slot={td_can.get('playingSlot')} flags={td_can.get('leftArrangement')}/{td_can.get('cueOverridesDisk')}")

    # 8. Rapid cue_launch(wait=False) / scene_launch -> transport_stop race check:
    # must never queue StartRoll behind EndRoll (>1s stop hang) and a normal cold cue_launch must not emit duplicate TransportStateChange.
    mcp("transport_locate_sample", {"sample": 0})
    out_log = os.path.join(sess, "engine.out")
    tsc_cold_before = open(out_log, "rb").read().decode("utf-8", "replace").count("cannot have two events of type TransportStateChange")
    for i in range(6):
        mcp("cue_launch", {"track_id": drums, "slot": 0, "wait": False})
        time.sleep(0.20)  # let transport roll past 2048-sample latency preroll
        mcp("transport_stop")
    tsc_cold_after = open(out_log, "rb").read().decode("utf-8", "replace").count("cannot have two events of type TransportStateChange")
    stop_times_ms = []
    stop_errors = []
    for i in range(120):
        delay = (i % 10) * 0.005  # sweep 0..45 ms across the 21.3 ms audio cycle
        if i % 2 == 0:
            mcp("cue_launch", {"track_id": drums, "slot": 0, "wait": False})
        else:
            mcp("scene_launch", {"scene": 0})
        if delay > 0:
            time.sleep(delay)
        t_s0 = time.perf_counter()
        try:
            mcp("transport_stop")
            stop_times_ms.append((time.perf_counter() - t_s0) * 1000.0)
        except Exception as exc:
            stop_times_ms.append((time.perf_counter() - t_s0) * 1000.0)
            stop_errors.append(f"iter {i}: {exc}")
    max_stop = max(stop_times_ms) if stop_times_ms else 0.0
    check("120x rapid cue_launch(wait=False)/scene_launch -> transport_stop has 0 hangs (>1s), 0 errors, and 0 duplicate cold-launch TransportStateChange",
          len(stop_errors) == 0 and max_stop < 1000.0 and (tsc_cold_after - tsc_cold_before) == 0,
          f"errors={len(stop_errors)} max_stop_ms={max_stop:.1f} cold_dup_tsc={tsc_cold_after - tsc_cold_before}"
          + (f" first_err={stop_errors[0]}" if stop_errors else ""))

    # 9. R2-B: Launch immediately after a stop that pre-empted an in-flight locate (locating_to_stop:
    #    DeclickToLocate / WaitingForLocate) must wait for locate+stop settlement instead of slipping through
    #    while state=='locating' and being wiped by non_realtime_locate -> shutdown_from_fwd().
    mcp("transport_stop")
    mcp("cue_set_props", {"track_id": drums, "slot": 0, "quantize": "none"})
    # Put clips on two extra tracks + a cue marker so far locates keep Butler in WaitingForLocate (~300 ms)
    mcp("tracks_add", {"type": "audio", "name": "LocPad", "count": 3, "inputChannels": 2, "outputChannels": 2})
    tl_loc = mcp("tracks_list")
    loc_pads = [t["id"] for t in tl_loc.get("tracks", tl_loc) if str(t.get("name", "")).startswith("LocPad")]
    for lp in loc_pads:
        mcp("cue_set_clip", {"track_id": lp, "slot": 0, "file": tone_wav, "beats": 4, "quantize": "none"})
    mcp("session_set_cue_record", {"enabled": True, "write_regions": False, "write_markers": True})
    mcp("transport_locate_sample", {"sample": 0})
    mcp("transport_play")
    time.sleep(0.1)
    mcp("scene_launch", {"scene": 0})
    time.sleep(0.2)
    mcp("transport_stop")
    mcp("session_set_cue_record", {"enabled": False, "flush": False})
    far_mark_sample = 3 * 3600 * SR
    mcp("markers_add", {"name": "FarLocateMark", "sample": far_mark_sample})
    r2b_slipped = []
    r2b_missed = []
    r2b_launch_ms = []
    for k in range(5):
        mcp("transport_locate_sample", {"sample": 2 * BAR + 1000})
        mcp("transport_play")
        time.sleep(0.05)
        # transport_next_marker queues request_locate(FarLocateMark @ 3h) and returns immediately (DeclickToLocate/WaitingForLocate)
        mv = mcp("transport_next_marker")
        # transport_stop pre-empts the locate into locating_to_stop() and returns fast while locate is still running
        mcp("transport_stop")
        t_l0 = time.perf_counter()
        mcp("cue_launch", {"track_id": drums, "slot": 0, "wait": False})
        r2b_launch_ms.append((time.perf_counter() - t_l0) * 1000.0)
        st_imm = mcp("transport_get_state")
        if st_imm.get("state") == "locating":
            r2b_slipped.append((k, round(r2b_launch_ms[-1], 1), st_imm.get("state"), mv.get("targetSample")))
        time.sleep(0.35)
        cl_b = mcp("cue_list", {"track_id": drums})
        tr_b = cl_b["tracks"][0]
        st_b = tr_b["slots"][0].get("state")
        if not (cl_b.get("rolling") is True and tr_b.get("playingSlot") == 0 and st_b == "running"):
            r2b_missed.append((k, cl_b.get("rolling"), tr_b.get("playingSlot"), st_b))
        mcp("transport_stop")
    check("R2-B: cue_launch after locating_to_stop (WaitingForLocate/DeclickToLocate) does not slip through while locating and plays 5/5",
          len(r2b_slipped) == 0 and len(r2b_missed) == 0,
          f"slipped={r2b_slipped} missed={r2b_missed} launch_ms={[round(x, 1) for x in r2b_launch_ms]}")

    mcp("transport_stop")

finally:
    if proc and proc.poll() is None:
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(10)
        except subprocess.TimeoutExpired:
            proc.kill()
    if not a.keep and not FAILS:
        shutil.rmtree(tmp_root if tmp_root else sess, ignore_errors=True)

print(f"\n# {len(PASSES)} passed, {len(FAILS)} failed")
for f in FAILS:
    print("  FAIL:", f)
sys.exit(len(FAILS))
