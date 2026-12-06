#!/usr/bin/env python3
"""Per-route left_arrangement latch & Back to Arrangement audio precedence (cues_test style, Dummy backend).

  arrangement_precedence_test.py [--engine hypnomix/engine/engine-dev] [--port 5399]
                                 [--session DIR] [--source ~/hypnomix-daw/test-sessions/e2e/Demo]

Verifies Ableton Live parity item (a) on real Arrangement tracks (Drums + Vocals):
1. Putting an unlaunched clip in Drums slot 0 keeps Drums Arrangement playing (> -30 dB)
   with leftArrangement=False and cueOverridesDisk=False in cue_list and track_get_info.
2. Launching Drums slot 0 plays the clip and sets leftArrangement=True & cueOverridesDisk=True
   in both cue_list and track_get_info, while Vocals stays leftArrangement=False and keeps
   playing its Arrangement (> -30 dB).
3. Stopping Drums slot 0 (cue_stop now:true) while rolling keeps Drums SILENT (< -60 dB)
   with leftArrangement=True and cueOverridesDisk=False (does NOT revert to Arrangement),
   while Vocals keeps playing its Arrangement (> -30 dB).
4. Calling cue_back_to_arrangement for Drums while rolling clears leftArrangement=False,
   keeps transport rolling, and immediately restores Drums Arrangement audio (> -30 dB).
5. Launching clips on Drums + Vocals, then global session_back_to_arrangement clears both
   tracks, keeps transport rolling, and restores Arrangement audio on both tracks.

Exit status = number of failed checks.
"""
import argparse, json, math, os, shutil, signal, socket, struct, subprocess, sys, tempfile, time, urllib.request, wave

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=5399)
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
    tmp_root = tempfile.mkdtemp(prefix="hx-arr-prec-")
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


def make_wav(path, freq=440.0, amp=10000, seconds=2.0):
    n = int(SR * seconds)
    with wave.open(path, "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(SR)
        buf = bytearray()
        for i in range(n):
            v = int(amp * math.sin(2.0 * math.pi * freq * i / SR))
            buf += struct.pack("<hh", v, v)
        wf.writeframes(bytes(buf))


home_dir = os.path.join(sess, "_home")
os.makedirs(home_dir, exist_ok=True)
clip_wav = os.path.join(sess, "tone-440.wav")
make_wav(clip_wav, freq=440.0, amp=12000, seconds=4.0)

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


def peak_db(tid):
    m = mcp("meters_get", {"route_ids": [tid]})
    rs = m.get("routes") or m.get("meters") or []
    if not rs:
        return -200.0
    v = rs[0].get("peakDb", rs[0].get("peak_db"))
    if isinstance(v, list):
        v = max([float(x) for x in v if x is not None] or [-200.0])
    elif v is not None:
        v = float(v)
    else:
        v = -200.0
    return v


def max_peak_db(tid, polls=6, interval=0.05):
    best = -200.0
    for _ in range(polls):
        v = peak_db(tid)
        if v > best:
            best = v
        time.sleep(interval)
    return best


def wait_quiet_db(tid, timeout=6.0):
    """PeakMeter falls back slowly (~20 dB/s); poll like cues_test.py until < -60 dB."""
    q = 0.0
    t0 = time.time()
    while time.time() - t0 < timeout and q >= -60.0:
        time.sleep(0.2)
        q = peak_db(tid)
    return q


def track_cue(tid):
    cl = mcp("cue_list", {"track_id": tid})
    return cl, cl["tracks"][0]


try:
    start()
    tracks = mcp("tracks_list")["tracks"]
    by = {t["name"]: str(t["id"]) for t in tracks}
    drums = by["Drums"]
    vocals = by["Vocals"]

    # Put unlaunched clips in Drums & Vocals slot 0 (quantize=none so launch is immediate)
    mcp("cue_set_clip", {"track_id": drums, "slot": 0, "file": clip_wav, "quantize": "none"})
    mcp("cue_set_clip", {"track_id": vocals, "slot": 0, "file": clip_wav, "quantize": "none"})

    # 1. Unlaunched clips keep Arrangement audio playing on Drums (> -30 dB) and flags False
    mcp("transport_locate_sample", {"sample": 20 * BAR})
    mcp("transport_play")
    time.sleep(0.15)
    drums_arr_db = max_peak_db(drums)
    vocals_arr_db = max_peak_db(vocals)
    cl_d, td = track_cue(drums)
    info_d = mcp("track_get_info", {"id": drums})
    check("Unlaunched clip keeps Drums Arrangement playing (> -30 dB) with leftArrangement=False",
          drums_arr_db > -30.0
          and td.get("leftArrangement") is False
          and td.get("cueOverridesDisk") is False
          and td.get("sessionDiffersFromArrangement") is False
          and info_d.get("leftArrangement") is False
          and info_d.get("cueOverridesDisk") is False,
          f"drums={drums_arr_db:.1f} dB vocals={vocals_arr_db:.1f} dB cue={td.get('leftArrangement')}/{td.get('cueOverridesDisk')} info={info_d.get('leftArrangement')}/{info_d.get('cueOverridesDisk')}")

    # 2. Launch Drums slot 0 -> leftArrangement=True & cueOverridesDisk=True in cue_list & track_get_info; Vocals untouched
    mcp("cue_launch", {"track_id": drums, "slot": 0})
    time.sleep(0.15)
    cl_all = mcp("cue_list")
    by_cl = {t["trackId"]: t for t in cl_all["tracks"]}
    info_d = mcp("track_get_info", {"id": drums})
    info_v = mcp("track_get_info", {"id": vocals})
    drums_clip_db = max_peak_db(drums)
    vocals_still_db = max_peak_db(vocals)
    check("Launching Drums sets leftArrangement=True & cueOverridesDisk=True while Vocals keeps playing Arrangement",
          cl_all.get("leftArrangement") is True
          and cl_all.get("sessionDiffersFromArrangement") is True
          and by_cl[drums].get("leftArrangement") is True
          and by_cl[drums].get("cueOverridesDisk") is True
          and info_d.get("leftArrangement") is True
          and info_d.get("cueOverridesDisk") is True
          and by_cl[vocals].get("leftArrangement") is False
          and info_v.get("leftArrangement") is False
          and drums_clip_db > -30.0
          and vocals_still_db > -30.0,
          f"drums={drums_clip_db:.1f} dB vocals={vocals_still_db:.1f} dB d_flags={by_cl[drums].get('leftArrangement')}/{by_cl[drums].get('cueOverridesDisk')}")

    # 3. Stop Drums clip while rolling -> Drums stays SILENT (< -60 dB), leftArrangement stays True, cueOverridesDisk False!
    mcp("cue_stop", {"track_id": drums, "now": True})
    drums_silent_db = wait_quiet_db(drums)
    vocals_during_silent_db = max_peak_db(vocals)
    cl_d, td = track_cue(drums)
    info_d = mcp("track_get_info", {"id": drums})
    check("After cue_stop, Drums stays SILENT (< -60 dB) with leftArrangement=True & cueOverridesDisk=False (Vocals still plays)",
          drums_silent_db < -60.0
          and vocals_during_silent_db > -30.0
          and td.get("playingSlot") == -1
          and td.get("leftArrangement") is True
          and td.get("cueOverridesDisk") is False
          and td.get("sessionDiffersFromArrangement") is True
          and info_d.get("leftArrangement") is True
          and info_d.get("cueOverridesDisk") is False,
          f"drums={drums_silent_db:.1f} dB vocals={vocals_during_silent_db:.1f} dB flags={td.get('leftArrangement')}/{td.get('cueOverridesDisk')}")

    # 4. Per-track cue_back_to_arrangement on Drums while rolling -> Arrangement resumes (> -30 dB) & transport stays rolling!
    bta = mcp("cue_back_to_arrangement", {"track_id": drums})
    # Relocate to bar 20 while still rolling so we always measure a loud drum section (avoiding bar-23 rest)
    mcp("transport_locate_sample", {"sample": 20 * BAR})
    time.sleep(0.15)
    drums_back_db = max_peak_db(drums, polls=12, interval=0.05)
    cl_d, td = track_cue(drums)
    info_d = mcp("track_get_info", {"id": drums})
    check("Per-track cue_back_to_arrangement restores Drums Arrangement (> -30 dB) without stopping transport",
          bta.get("rolling") is True
          and bta.get("leftArrangement") is False
          and bta.get("sessionDiffersFromArrangement") is False
          and drums in bta.get("tracksCleared", [])
          and drums_back_db > -30.0
          and td.get("leftArrangement") is False
          and td.get("cueOverridesDisk") is False
          and info_d.get("leftArrangement") is False,
          f"drums_back={drums_back_db:.1f} dB bta={bta}")

    # 5. Launch both Drums and Vocals, stop both (silent), then global session_back_to_arrangement restores both!
    mcp("transport_locate_sample", {"sample": 20 * BAR})
    mcp("cue_launch", {"track_id": drums, "slot": 0})
    mcp("cue_launch", {"track_id": vocals, "slot": 0})
    time.sleep(0.15)
    mcp("cue_stop", {"now": True})
    both_silent_d = wait_quiet_db(drums)
    both_silent_v = wait_quiet_db(vocals)
    bta_all = mcp("session_back_to_arrangement", {})
    time.sleep(0.15)
    both_back_d = max_peak_db(drums)
    both_back_v = max_peak_db(vocals)
    cl_final = mcp("cue_list")
    check("Global session_back_to_arrangement clears both latched tracks and restores Arrangement audio while rolling",
          both_silent_d < -60.0 and both_silent_v < -60.0
          and bta_all.get("all") is True
          and bta_all.get("rolling") is True
          and bta_all.get("leftArrangement") is False
          and cl_final.get("leftArrangement") is False
          and both_back_d > -30.0 and both_back_v > -30.0,
          f"silent=({both_silent_d:.1f},{both_silent_v:.1f}) back=({both_back_d:.1f},{both_back_v:.1f}) bta={bta_all}")

    # 6. TOCTOU race check (Finding 6): 60x rapid phase-swept cue_launch(wait=False) -> cue_back_to_arrangement
    #    must never leave leftArrangement stuck True after BTA, and Route must use packed atomic CAS (no split _bta_gen TOCTOU).
    stuck_after_bta = 0
    for i in range(60):
        mcp("cue_launch", {"track_id": drums, "slot": 0, "wait": False})
        d_s = (i % 8) * 0.004  # sweep 0..28 ms across the 21.3 ms audio cycle
        if d_s > 0:
            time.sleep(d_s)
        mcp("cue_back_to_arrangement", {"track_id": drums})
        time.sleep(0.03)
        _, td_chk = track_cue(drums)
        if td_chk.get("leftArrangement") or td_chk.get("cueOverridesDisk") or td_chk.get("playingSlot") != -1:
            stuck_after_bta += 1
    route_h_path = os.path.join(TOP, "libs", "ardour", "ardour", "route.h")
    has_split_bta_gen = ("_bta_gen" in open(route_h_path, "r", encoding="utf-8").read()) if os.path.exists(route_h_path) else False
    check("Packed atomic BTA state: 60x phase-swept launch->BTA has 0 stuck tracks and no split _bta_gen TOCTOU",
          stuck_after_bta == 0 and not has_split_bta_gen,
          f"stuck_after_bta={stuck_after_bta} has_split_bta_gen={has_split_bta_gen}")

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
