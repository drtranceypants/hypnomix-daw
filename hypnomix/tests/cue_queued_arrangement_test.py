#!/usr/bin/env python3
"""Arrangement keeps playing while a launched clip is queued (WaitingToStart) until its quantized boundary.

  cue_queued_arrangement_test.py [--engine hypnomix/engine/engine-dev] [--port 5400]
                                 [--session DIR] [--source ~/hypnomix-daw/test-sessions/e2e/Demo]

Verifies Ableton Live parity item (b) on Demo's Drums track (Dummy backend):
1. Launch a SILENT WAV clip in Drums slot 0 (quantize='bar') early in bar 20 (~1.9 s before bar 21):
   - While slot 0 is state='waiting_to_start', leftArrangement=False & cueOverridesDisk=False,
     and Drums STILL meters loud Arrangement audio (> -30 dB) — NOT premature silence!
2. Cancel the queued clip (cue_stop now:true) before bar 21 arrives:
   - leftArrangement stays False and Drums Arrangement keeps playing (> -30 dB) across bar 21.
3. Relaunch the SILENT WAV clip mid-bar (bar 20) and let it cross bar 21:
   - While waiting_to_start: Drums Arrangement plays (> -30 dB), leftArrangement=False.
   - Once bar 21 crosses: slot 0 becomes state='running', leftArrangement=True,
     cueOverridesDisk=True, and Drums drops to silence (< -60 dB) because Arrangement is
     silenced at the exact quantized boundary and the silent clip took over.
4. Stop slot 0 (cue_stop now:true) -> Drums stays silent (< -60 dB, leftArrangement=True);
   cue_back_to_arrangement -> Drums Arrangement returns (> -30 dB, leftArrangement=False).
5. Launch an audible 440 Hz clip (quantize='bar') mid-bar -> Arrangement plays while waiting,
   then clip plays cleanly after bar boundary with leftArrangement=True & cueOverridesDisk=True.

Exit status = number of failed checks.
"""
import argparse, json, math, os, shutil, signal, socket, struct, subprocess, sys, tempfile, time, urllib.request, wave

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=5400)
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
    tmp_root = tempfile.mkdtemp(prefix="hx-queued-arr-")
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
silent_wav = os.path.join(sess, "silent-2bar.wav")
tone_wav = os.path.join(sess, "tone-440.wav")
make_wav(silent_wav, amp=0, seconds=4.0)
make_wav(tone_wav, freq=440.0, amp=12000, seconds=4.0)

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


def mcp(tool, args=None):
    req_n[0] += 1
    body = json.dumps({"jsonrpc": "2.0", "id": req_n[0], "method": "tools/call",
                       "params": {"name": tool, "arguments": args or {}}}).encode()
    req = urllib.request.Request(f"http://127.0.0.1:{a.port}/mcp", data=body,
                                 headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=30) as r:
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
    def extract(key, alt=None):
        v = rs[0].get(key, rs[0].get(alt) if alt else None)
        if isinstance(v, list):
            v = max([float(x) for x in v if x is not None] or [-200.0])
        elif v is not None:
            v = float(v)
        else:
            v = -200.0
        return v
    return extract("peakDb", "peak_db"), extract("rmsDb", "rms_db")


def peak_db(tid):
    return meter_db(tid)[0]


def max_peak_db(tid, polls=8, interval=0.05):
    best = -200.0
    for _ in range(polls):
        v = peak_db(tid)
        if v > best:
            best = v
        time.sleep(interval)
    return best


def wait_quiet_db(tid, timeout=6.0):
    q = 0.0
    t0 = time.time()
    while time.time() - t0 < timeout and q >= -60.0:
        time.sleep(0.2)
        q = peak_db(tid)
    return q


try:
    start()
    tracks = mcp("tracks_list")["tracks"]
    by = {t["name"]: str(t["id"]) for t in tracks}
    drums = by["Drums"]

    mcp("cue_set_clip", {"track_id": drums, "slot": 0, "file": silent_wav, "quantize": "bar", "follow_action": "again"})
    mcp("cue_set_clip", {"track_id": drums, "slot": 1, "file": tone_wav, "quantize": "bar", "follow_action": "again"})

    # 1. Use quantize='2bars' (4.0 s window from bar 20..22) so we can unambiguously
    # verify Arrangement keeps playing (fresh peak jumps & live rmsDb > -30 dB) for > 2 s
    # while the silent clip sits in WaitingToStart.
    mcp("cue_set_props", {"track_id": drums, "slot": 0, "quantize": "2bars"})
    mcp("transport_locate_sample", {"sample": 20 * BAR + 4096})
    mcp("transport_play")
    time.sleep(0.1)
    mcp("cue_launch", {"track_id": drums, "slot": 0})

    time.sleep(0.4)
    cl_q = mcp("cue_list", {"track_id": drums})
    td_q = cl_q["tracks"][0]
    s0_q = td_q["slots"][0]
    # Sample for ~2.0 s while still well inside bars 20..22 (waiting_to_start):
    # If Arrangement were silenced, rmsDb would drop < -60 dB and peakDb would decay monotonically.
    peak_samples, rms_samples = [], []
    for _ in range(16):
        pk, rm = meter_db(drums)
        peak_samples.append(pk)
        rms_samples.append(rm)
        time.sleep(0.12)
    cl_q2 = mcp("cue_list", {"track_id": drums})
    td_q2 = cl_q2["tracks"][0]
    queued_still_arr = (
        s0_q.get("state") == "waiting_to_start"
        and td_q.get("leftArrangement") is False
        and td_q.get("cueOverridesDisk") is False
        and td_q2["slots"][0].get("state") == "waiting_to_start"
        and td_q2.get("leftArrangement") is False
        and max(peak_samples[-6:]) > -20.0
        and max(rms_samples[-6:]) > -35.0
        and any(peak_samples[i] > peak_samples[i - 1] + 0.5 for i in range(1, len(peak_samples)))
    )
    check("While clip is WaitingToStart (~2.4 s), Arrangement keeps playing fresh peaks & RMS (> -20/-35 dB) with flags False",
          queued_still_arr,
          f"st1={s0_q.get('state')} st2={td_q2['slots'][0].get('state')} flags={td_q.get('leftArrangement')}/{td_q.get('cueOverridesDisk')} peaks={[round(x, 1) for x in peak_samples]} rms={[round(x, 1) for x in rms_samples]}")

    # 2. Cancel queued clip BEFORE bar 22 arrives -> leftArrangement stays False & Arrangement keeps playing!
    mcp("cue_stop", {"track_id": drums, "now": True})
    mcp("cue_set_props", {"track_id": drums, "slot": 0, "quantize": "bar"})
    time.sleep(1.5)  # crosses bar 22
    cl_c = mcp("cue_list", {"track_id": drums})
    td_c = cl_c["tracks"][0]
    db_after_cancel = max_peak_db(drums, polls=10, interval=0.05)
    check("Canceling queued clip before bar boundary keeps leftArrangement=False and Arrangement playing (> -30 dB)",
          td_c.get("playingSlot") == -1
          and td_c.get("leftArrangement") is False
          and td_c.get("cueOverridesDisk") is False
          and db_after_cancel > -30.0,
          f"db={db_after_cancel:.1f} dB flags={td_c.get('leftArrangement')}/{td_c.get('cueOverridesDisk')}")

    # 3. Relaunch silent clip at bar 20+4096 and let it cross bar 21 -> switches from Arrangement to silent clip AT bar 21!
    mcp("transport_locate_sample", {"sample": 20 * BAR + 4096})
    time.sleep(0.1)
    mcp("cue_launch", {"track_id": drums, "slot": 0})
    time.sleep(0.3)
    td_pre = mcp("cue_list", {"track_id": drums})["tracks"][0]
    db_pre = max_peak_db(drums, polls=6, interval=0.05)

    # Wait until slot 0 enters running (at bar 21)
    t0 = time.time()
    td_run = None
    while time.time() - t0 < 4.0:
        td_cur = mcp("cue_list", {"track_id": drums})["tracks"][0]
        if td_cur["slots"][0].get("state") == "running":
            td_run = td_cur
            break
        time.sleep(0.03)
    db_silent_clip = wait_quiet_db(drums, timeout=6.0)
    check("At quantized bar boundary, silent clip takes over (running, leftArrangement=True, cueOverridesDisk=True, Drums drops < -60 dB)",
          td_pre["slots"][0].get("state") == "waiting_to_start"
          and db_pre > -25.0
          and td_run is not None
          and td_run.get("leftArrangement") is True
          and td_run.get("cueOverridesDisk") is True
          and db_silent_clip < -60.0,
          f"pre_st={td_pre['slots'][0].get('state')} pre_db={db_pre:.1f} run_flags={(td_run or {}).get('leftArrangement')}/{(td_run or {}).get('cueOverridesDisk')} clip_db={db_silent_clip:.1f}")

    # 4. Stop running clip -> stays silent (leftArrangement=True); Back to Arrangement -> Arrangement resumes!
    mcp("cue_stop", {"track_id": drums, "now": True})
    time.sleep(0.25)
    td_st = mcp("cue_list", {"track_id": drums})["tracks"][0]
    db_still_silent = max_peak_db(drums, polls=6, interval=0.05)
    bta = mcp("cue_back_to_arrangement", {"track_id": drums})
    mcp("transport_locate_sample", {"sample": 20 * BAR})
    time.sleep(0.15)
    db_back = max_peak_db(drums, polls=10, interval=0.05)
    check("After stopping clip Drums stays silent (< -60 dB); Back to Arrangement restores Arrangement (> -30 dB)",
          td_st.get("leftArrangement") is True
          and td_st.get("cueOverridesDisk") is False
          and db_still_silent < -60.0
          and bta.get("rolling") is True
          and bta.get("leftArrangement") is False
          and db_back > -30.0,
          f"silent={db_still_silent:.1f} back={db_back:.1f} bta={bta}")

    # 5. Audible 440 Hz clip queued mid-bar -> Arrangement plays while queued, clip plays after bar boundary
    mcp("transport_locate_sample", {"sample": 20 * BAR + 4096})
    time.sleep(0.1)
    mcp("cue_launch", {"track_id": drums, "slot": 1})
    time.sleep(0.25)
    td_q_aud = mcp("cue_list", {"track_id": drums})["tracks"][0]
    db_q_aud = max_peak_db(drums, polls=4, interval=0.05)
    t0 = time.time()
    td_r_aud = None
    while time.time() - t0 < 4.0:
        cur = mcp("cue_list", {"track_id": drums})["tracks"][0]
        if cur["slots"][1].get("state") == "running":
            td_r_aud = cur
            break
        time.sleep(0.03)
    time.sleep(0.1)
    db_r_aud = max_peak_db(drums, polls=6, interval=0.05)
    check("Audible 440 Hz clip queued mid-bar keeps Arrangement playing then transitions smoothly to running clip",
          td_q_aud["slots"][1].get("state") == "waiting_to_start"
          and td_q_aud.get("leftArrangement") is False
          and db_q_aud > -25.0
          and td_r_aud is not None
          and td_r_aud.get("leftArrangement") is True
          and td_r_aud.get("cueOverridesDisk") is True
          and db_r_aud > -20.0,
          f"q_st={td_q_aud['slots'][1].get('state')} q_db={db_q_aud:.1f} r_db={db_r_aud:.1f} r_flags={(td_r_aud or {}).get('leftArrangement')}/{(td_r_aud or {}).get('cueOverridesDisk')}")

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
