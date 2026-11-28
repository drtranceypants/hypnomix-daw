#!/usr/bin/env python3
"""Cue slot recording, cue recording to timeline markers, and capture to Arrangement over MCP.

  python3 hypnomix/tests/cue_capture_test.py [--engine hypnomix/engine/engine-dev] [--port 5025] [--scratch DIR]

Runs a new Demo session on the Dummy backend with its Sine Wave test-signal input:
1. Refuses cue_record_arm while the track is Arrangement-record-enabled.
2. Records 1 bar of the Dummy Sine Wave input into slot 0 of track "Lead" via cue_record_arm + cue_record_stop,
   then launches slot 0 and verifies the recorded slot plays the captured signal via meters_get.
3. Captures slot 0 to track "Keys" at bar 1 via cue_capture_to_arrangement, bounces "Keys" over that range,
   and verifies the bounced audio matches the slot's captured audio sample-exact (and tests one-step undo).
4. Enables session_set_cue_record, rolls transport, launches scenes 0 and 1, stops transport, and verifies
   cue markers were written on the timeline at the launch times via markers_list.

Exit status = number of failed checks.
"""
import argparse, json, os, shutil, signal, socket, subprocess, sys, tempfile, time, urllib.request

import numpy as np
import soundfile as sf

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=5025)
ap.add_argument("--scratch", default="")
ap.add_argument("--keep", action="store_true")
a = ap.parse_args()

FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


scratch = os.path.abspath(a.scratch) if a.scratch else tempfile.mkdtemp(prefix="hx-cue-capture-")
os.makedirs(scratch, exist_ok=True)
sess_dir = os.path.join(scratch, "Demo")
if os.path.exists(sess_dir):
    shutil.rmtree(sess_dir)
log_path = os.path.join(scratch, "engine.out")

SR = 48000
BAR = 4 * 60 * SR // 120  # 120 BPM, 4/4 -> 96000 samples (2.0 s)

proc = None
N = [0]


def wait_port_free(port):
    for i in range(60):
        s = socket.socket()
        try:
            s.bind(("127.0.0.1", port))
            return
        except OSError:
            if i == 59:
                sys.exit(f"port {port} is in use")
            time.sleep(0.5)
        finally:
            s.close()


def start_engine():
    global proc
    wait_port_free(a.port)
    env = os.environ.copy()
    env["HOME"] = os.path.join(scratch, "home")
    env["HYPNOMIX_HOME"] = os.path.join(scratch, "hm_home")
    env["HYPNOMIX_APP_HOME"] = os.path.join(scratch, "hm_app")
    env["HYPNOMIX_DISKCARE"] = "off"
    for d in (env["HOME"], env["HYPNOMIX_HOME"], env["HYPNOMIX_APP_HOME"]):
        os.makedirs(d, exist_ok=True)
    with open(log_path, "w") as lf:
        lf.write("--- start\n")
    proc = subprocess.Popen(
        [
            a.engine,
            "--new",
            "--rate", str(SR),
            "--backend", "None (Dummy)",
            "--device", "Sine Wave",
            "--port", str(a.port),
            "--no-websockets",
            "--parent-pid", str(os.getpid()),
            sess_dir,
            "Demo",
        ],
        stdout=open(log_path, "a"),
        stderr=subprocess.STDOUT,
        env=env,
    )
    t0 = time.time()
    while time.time() - t0 < 120:
        txt = open(log_path).read()
        if "HYPNOMIX-ENGINE READY" in txt:
            return
        if proc.poll() is not None:
            sys.exit("engine exited early:\n" + txt[-1000:])
        time.sleep(0.2)
    sys.exit("engine did not become ready")


def stop_engine():
    global proc
    if proc and proc.poll() is None:
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(30)
        except subprocess.TimeoutExpired:
            proc.kill()
    proc = None


def call(name, args=None, timeout=60):
    N[0] += 1
    body = json.dumps({
        "jsonrpc": "2.0",
        "id": N[0],
        "method": "tools/call",
        "params": {"name": name, "arguments": args or {}},
    }).encode()
    req = urllib.request.Request(
        f"http://127.0.0.1:{a.port}/mcp",
        data=body,
        headers={"Content-Type": "application/json", "Accept": "application/json, text/event-stream"},
    )
    r = json.loads(urllib.request.urlopen(req, timeout=timeout).read())
    if "error" in r:
        return None, r["error"]
    res = r.get("result", {})
    if res.get("isError"):
        return None, {"code": 0, "message": json.dumps(res)[:400]}
    sc = res.get("structuredContent")
    if sc is not None:
        return sc, None
    txt = "".join(c.get("text", "") for c in res.get("content", []))
    try:
        return json.loads(txt), None
    except Exception:
        return {"text": txt}, None


def must(name, args=None):
    res, err = call(name, args)
    if err is not None:
        raise RuntimeError(f"{name}({args}) failed: {err}")
    return res


def wait_transport_past(target_sample, timeout=20.0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        st = must("transport_get_state")
        if st.get("sample", 0) >= target_sample:
            return st.get("sample", 0)
        time.sleep(0.05)
    return must("transport_get_state").get("sample", 0)


try:
    start_engine()

    # Create two audio tracks: Lead (for cue slot recording) and Keys (for Arrangement capture verification)
    must("tracks_add", {"type": "audio", "name": "Lead", "count": 1, "inputChannels": 2, "outputChannels": 2})
    must("tracks_add", {"type": "audio", "name": "Keys", "count": 1, "inputChannels": 2, "outputChannels": 2})
    tl = must("tracks_list")
    by_name = {t["name"]: str(t["id"]) for t in tl.get("tracks", tl)}
    lead_id = by_name.get("Lead")
    keys_id = by_name.get("Keys")
    check("created Lead and Keys audio tracks", bool(lead_id and keys_id), f"Lead={lead_id} Keys={keys_id}")

    # 1. Refusal when track is Arrangement-record-enabled
    must("track_set_rec_enable", {"id": lead_id, "value": True})
    time.sleep(0.15)
    _, err = call("cue_record_arm", {"track_id": lead_id, "slot": 0, "bars": 1})
    check("cue_record_arm refused when track is Arrangement-record-enabled", err is not None, str(err))
    must("track_set_rec_enable", {"id": lead_id, "value": False})
    time.sleep(0.15)

    # 2. Record 1 bar of Dummy Sine Wave test-signal into Lead slot 0
    must("transport_locate_sample", {"sample": 0})
    arm_res = must("cue_record_arm", {"track_id": lead_id, "slot": 0, "bars": 1, "start_transport": True})
    check("cue_record_arm armed slot 0", arm_res.get("armed") is True, json.dumps(arm_res))

    # Armed at bar 1: a two-bar count-in, then 1 bar of capture (bar 3 to bar 4, samples 2*BAR..3*BAR)
    pos = wait_transport_past(int(3.25 * BAR), timeout=25.0)
    stop_res = must("cue_record_stop", {"track_id": lead_id, "slot": 0, "stop_transport": True, "wait": True})
    check("cue_record_stop finalized capture into slot 0",
          stop_res.get("hasClip") is True and bool(stop_res.get("regionId")) and stop_res.get("lengthSamples", 0) > 0,
          f"pos={pos} res={json.dumps(stop_res)}")
    rec_len = stop_res.get("lengthSamples", 0)
    check("bars=1 recorded one bar into slot 0", BAR <= rec_len <= BAR + SR // 20, f"lengthSamples={rec_len} bar={BAR}")

    # Verify cue_list reports the captured clip
    cl = must("cue_list", {"track_id": lead_id})
    lead_slots = cl["tracks"][0]["slots"]
    check("cue_list shows recorded clip in slot 0",
          len(lead_slots) == 1 and lead_slots[0]["slot"] == 0 and bool(lead_slots[0].get("regionId")),
          json.dumps(lead_slots))

    # Launch slot 0 and verify it plays the captured test signal
    must("transport_locate_sample", {"sample": 0})
    must("cue_launch", {"track_id": lead_id, "slot": 0})
    wait_transport_past(int(1.2 * BAR), timeout=15.0)
    peak_db = -200.0
    for _ in range(15):
        m = must("meters_get", {"route_ids": [lead_id]})
        rs = m.get("routes") or m.get("meters") or []
        if rs:
            v = rs[0].get("peakDb", rs[0].get("peak_db", rs[0].get("peak", -200.0)))
            if v is not None:
                peak_db = max(peak_db, float(v))
        if peak_db > -40.0:
            break
        time.sleep(0.05)
    must("cue_stop", {"track_id": lead_id, "now": True})
    must("transport_stop")
    check("recorded slot 0 plays captured test signal", peak_db > -40.0, f"peak={peak_db:.1f} dB")

    # 3. Capture slot 0 to Arrangement on Keys at BAR, verify sample-exact audio, and test undo
    _, empty_err = call("cue_capture_to_arrangement", {"track_id": lead_id, "slot": 1, "at_sample": BAR})
    check("cue_capture_to_arrangement refused on empty slot", empty_err is not None, str(empty_err))

    cap = must("cue_capture_to_arrangement", {
        "track_id": lead_id,
        "slot": 0,
        "at_sample": BAR,
        "target_track_id": keys_id,
    })
    check("cue_capture_to_arrangement created region at BAR",
          bool(cap.get("regionId")) and cap.get("startSample") == BAR and cap.get("lengthSamples", 0) > 0 and cap.get("undoable") is True,
          json.dumps(cap))

    # Bounce Keys over [BAR, BAR + lengthSamples] and compare sample-exact against the captured WAV source
    cap_len = cap["lengthSamples"]
    bounce_path = os.path.join(scratch, "keys_bounce.wav")
    must("track_bounce", {
        "track_id": keys_id,
        "path": bounce_path,
        "start_samples": BAR,
        "end_samples": BAR + cap_len,
        "wait_ms": 60000,
    })
    bounced, b_sr = sf.read(bounce_path, dtype="float32")
    # Find the captured audiofile in interchange/Demo/audiofiles/
    af_dir = os.path.join(sess_dir, "interchange", "Demo", "audiofiles")
    wavs = sorted(os.path.join(af_dir, f) for f in os.listdir(af_dir) if f.endswith(".wav"))
    check("captured audiofile exists in session audiofiles", len(wavs) >= 1, str(wavs))
    if wavs:
        if len(wavs) >= 2 and any("%L" in w for w in wavs):
            wl = next(w for w in wavs if "%L" in w)
            wr = next(w for w in wavs if "%R" in w)
            src_audio = np.stack([sf.read(wl, dtype="float32")[0], sf.read(wr, dtype="float32")[0]], axis=1)
        else:
            src_audio = sf.read(wavs[0], dtype="float32")[0]
            if src_audio.ndim == 1:
                src_audio = np.stack([src_audio, src_audio], axis=1)
        n = min(len(bounced), len(src_audio), cap_len)
        margin = 128
        max_amp = float(np.max(np.abs(bounced[:n]))) if n > 0 else 0.0
        # TriggerBox captures with a small pre-capture offset into the WAV; locate exact offset
        slack = max(0, len(src_audio) - n)
        best_diff = 1.0
        best_off = 0
        if n > 2 * margin:
            ref = bounced[margin:n - margin]
            # only offsets whose first sample matches (to float rounding) can be sample-exact
            cands = np.nonzero(np.abs(src_audio[margin:margin + slack + 1, 0] - ref[0, 0]) < 1e-6)[0]
            for off in (int(c) for c in cands):
                d = float(np.max(np.abs(ref - src_audio[off + margin:off + n - margin])))
                if d < best_diff:
                    best_diff = d
                    best_off = off
                    if d < 1e-5:
                        break
        check("captured Arrangement region audio matches slot source sample-exact",
              n > 2 * margin and max_amp > 0.01 and best_diff < 1e-4,
              f"n={n} offset={best_off} max_amp={max_amp:.4f} max_diff={best_diff:.6f}")

    # Verify one undo step removes the captured region
    must("session_undo")
    regs_after_undo = must("track_get_regions", {"id": keys_id})
    keys_regs = regs_after_undo.get("regions", [])
    check("session_undo removes captured Arrangement region in one step", len(keys_regs) == 0, str(keys_regs))

    # 4. Cue recording to timeline markers
    cr_on = must("session_set_cue_record", {"enabled": True})
    check("session_set_cue_record enabled", cr_on.get("cueRecording") is True, json.dumps(cr_on))

    must("transport_locate_sample", {"sample": 0})
    must("transport_play")
    wait_transport_past(int(0.25 * BAR), timeout=10.0)
    must("scene_launch", {"scene": 0})
    wait_transport_past(int(1.25 * BAR), timeout=15.0)
    must("scene_launch", {"scene": 1})
    wait_transport_past(int(1.75 * BAR), timeout=15.0)
    must("transport_stop")

    ml = must("markers_list")
    cue_markers = [m for m in ml.get("markers", []) if m.get("isCueMarker") or "cueId" in m]
    cue_ids = [m.get("cueId") for m in cue_markers]
    check("cue recording wrote cue markers for scenes 0 and 1",
          0 in cue_ids and 1 in cue_ids,
          f"cue_markers={json.dumps(cue_markers)}")
    # each launch was quantized to the next bar line: scene 0 at bar 2, scene 1 at bar 3
    at = {m.get("cueId"): m.get("startSample") for m in cue_markers}
    check("cue markers sit at the launch times (bar 2 and bar 3)",
          at.get(0) == BAR and at.get(1) == 2 * BAR, f"positions={at}")

finally:
    stop_engine()
    if not a.keep and not FAILS and not a.scratch:
        shutil.rmtree(scratch, ignore_errors=True)

print(f"\n# {len(PASSES)} passed, {len(FAILS)} failed")
sys.exit(len(FAILS))
