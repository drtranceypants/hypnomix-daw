#!/usr/bin/env python3
"""Verify cue_list lengthSeconds, position progress, and playing/queued states for Audio & MIDI clips (Dummy backend).

Exit status = number of failed checks.
"""
import argparse, json, math, os, shutil, signal, struct, subprocess, sys, tempfile, time, urllib.request, wave

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=5394)
ap.add_argument("--keep", action="store_true")
a = ap.parse_args()

SR = 48000
BAR = 2 * SR  # 120 BPM, 4/4 -> 2 s/bar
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


scratch = tempfile.mkdtemp(prefix="hx-cuelist-")
sess_dir = os.path.join(scratch, "CueListSess")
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
            sess_dir, "CueListSess",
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

    wav_a = os.path.join(scratch, "aud2b.wav")
    wav_b = os.path.join(scratch, "aud2b_b.wav")
    mid_a = os.path.join(scratch, "mid2b.mid")
    mid_b = os.path.join(scratch, "mid2b_b.mid")
    make_wav(wav_a, seconds=4.0, freq=440.0)
    make_wav(wav_b, seconds=4.0, freq=550.0)
    make_midi_2bars(mid_a, note=60)
    make_midi_2bars(mid_b, note=67)

    must("tracks_add", {"type": "audio", "name": "AudProg", "count": 1, "inputChannels": 2, "outputChannels": 2})
    must("tracks_add", {"type": "midi", "name": "MidProg", "count": 1})
    tl = must("tracks_list")
    by = {t["name"]: t["id"] for t in tl.get("tracks", tl)}
    aud_id, mid_id = by["AudProg"], by["MidProg"]

    must("cue_set_clip", {"track_id": aud_id, "slot": 0, "file": wav_a, "beats": 8, "quantize": "bar"})
    must("cue_set_clip", {"track_id": aud_id, "slot": 1, "file": wav_b, "beats": 8, "quantize": "bar"})
    must("cue_set_clip", {"track_id": mid_id, "slot": 0, "file": mid_a, "quantize": "bar"})
    must("cue_set_clip", {"track_id": mid_id, "slot": 1, "file": mid_b, "quantize": "bar"})

    # 1. Stopped state: BOTH Audio and MIDI report beats, lengthSamples, lengthSeconds
    at, cl = get_track(aud_id)
    mt, _ = get_track(mid_id)
    a0 = at["slots"][0]
    m0 = mt["slots"][0]
    check("Audio slot reports lengthSeconds (~4.0s), lengthSamples, beats when stopped",
          abs(a0.get("lengthSeconds", 0) - 4.0) < 0.05 and a0.get("lengthSamples") == 2 * BAR and abs(a0.get("beats", 0) - 8.0) < 0.1,
          json.dumps(a0))
    check("MIDI slot reports lengthSeconds (~4.0s), lengthSamples, beats when stopped",
          abs(m0.get("lengthSeconds", 0) - 4.0) < 0.05 and abs(m0.get("lengthSamples", 0) - 2 * BAR) <= 10 and abs(m0.get("beats", 0) - 8.0) < 0.1,
          json.dumps(m0))
    check("Stopped tracks report playingState='stopped', queuedSlot=-1, queuedStop=False",
          at.get("playingState") == "stopped" and at.get("queuedSlot") == -1 and at.get("queuedStop") is False
          and mt.get("playingState") == "stopped" and mt.get("queuedSlot") == -1 and mt.get("queuedStop") is False,
          f"aud={at.get('playingState')} mid={mt.get('playingState')}")

    # 2. Launch mid-bar with quantize=bar -> both Audio & MIDI show queued=True and queuedSlot=0 while waiting_to_start!
    must("transport_locate_sample", {"sample": 0})
    must("transport_play")
    while must("transport_get_state")["sample"] < int(0.15 * BAR):
        time.sleep(0.01)
    must("scene_launch", {"scene": 0})
    time.sleep(0.08)
    at, _ = get_track(aud_id)
    mt, _ = get_track(mid_id)
    a0, m0 = at["slots"][0], mt["slots"][0]
    check("Audio waiting_to_start reports queued=True, queuedSlot=0, playingState='waiting_to_start', activelyPlaying=False",
          a0.get("state") == "waiting_to_start" and a0.get("queued") is True and a0.get("activelyPlaying") is False
          and at.get("queuedSlot") == 0 and at.get("playingState") == "waiting_to_start",
          json.dumps({"track": {k: at[k] for k in ("playingSlot", "playingState", "queuedSlot")}, "slot0": {k: a0[k] for k in ("state", "playing", "activelyPlaying", "queued")}}))
    check("MIDI waiting_to_start reports queued=True, queuedSlot=0, playingState='waiting_to_start', activelyPlaying=False",
          m0.get("state") == "waiting_to_start" and m0.get("queued") is True and m0.get("activelyPlaying") is False
          and mt.get("queuedSlot") == 0 and mt.get("playingState") == "waiting_to_start",
          json.dumps({"track": {k: mt[k] for k in ("playingSlot", "playingState", "queuedSlot")}, "slot0": {k: m0[k] for k in ("state", "playing", "activelyPlaying", "queued")}}))

    # 3. Wait past bar 2 -> both Audio & MIDI are running and progress strictly advances!
    while must("transport_get_state")["sample"] < int(1.15 * BAR):
        time.sleep(0.02)
    at1, _ = get_track(aud_id)
    mt1, _ = get_track(mid_id)
    time.sleep(0.45)
    at2, _ = get_track(aud_id)
    mt2, _ = get_track(mid_id)
    a1, a2 = at1["slots"][0], at2["slots"][0]
    m1, m2 = mt1["slots"][0], mt2["slots"][0]
    check("Audio running progress advances (positionFraction, positionSeconds, remainingSeconds)",
          a1.get("activelyPlaying") is True and a2.get("activelyPlaying") is True
          and 0.0 < a1.get("positionFraction", 0) < a2.get("positionFraction", 0) < 1.0
          and 0.0 < a1.get("positionSeconds", 0) < a2.get("positionSeconds", 0) < a2.get("lengthSeconds", 0)
          and a2.get("remainingSeconds", 99) < a1.get("remainingSeconds", 0)
          and at2.get("queuedSlot") == -1 and at2.get("playingState") == "running",
          f"f1={a1.get('positionFraction'):.4f} f2={a2.get('positionFraction'):.4f} s1={a1.get('positionSeconds'):.3f} s2={a2.get('positionSeconds'):.3f}")
    check("MIDI running progress advances (positionFraction, positionSeconds, remainingSeconds)",
          m1.get("activelyPlaying") is True and m2.get("activelyPlaying") is True
          and 0.0 < m1.get("positionFraction", 0) < m2.get("positionFraction", 0) < 1.0
          and 0.0 < m1.get("positionSeconds", 0) < m2.get("positionSeconds", 0) < m2.get("lengthSeconds", 0)
          and m2.get("remainingSeconds", 99) < m1.get("remainingSeconds", 0)
          and mt2.get("queuedSlot") == -1 and mt2.get("playingState") == "running",
          f"f1={m1.get('positionFraction'):.4f} f2={m2.get('positionFraction'):.4f} s1={m1.get('positionSeconds'):.3f} s2={m2.get('positionSeconds'):.3f}")

    # 4. Queue slot 1 while slot 0 plays -> slot 0 waiting_to_switch, slot 1 queued=True, track queuedSlot=1
    must("cue_launch", {"track_id": mid_id, "slot": 1})
    mt_sw, _ = get_track(mid_id)
    ms0 = next(s for s in mt_sw["slots"] if s["slot"] == 0)
    ms1 = next(s for s in mt_sw["slots"] if s["slot"] == 1)
    check("MIDI switch shows slot 0 waiting_to_switch & activelyPlaying, slot 1 queued=True, track queuedSlot=1",
          ms0.get("state") == "waiting_to_switch" and ms0.get("activelyPlaying") is True
          and ms1.get("queued") is True and mt_sw.get("queuedSlot") == 1,
          json.dumps({"queuedSlot": mt_sw.get("queuedSlot"), "s0": ms0.get("state"), "s1_q": ms1.get("queued")}))

    # 5. Quantized stop -> queuedStop=True on slot and track while waiting for bar line
    must("cue_stop", {"track_id": aud_id, "now": False})
    time.sleep(0.05)
    at_st, _ = get_track(aud_id)
    as0 = at_st["slots"][0]
    check("Quantized cue_stop reports queuedStop=True on slot and track",
          at_st.get("queuedStop") is True and as0.get("queuedStop") is True and at_st.get("playingState") == "waiting_to_stop",
          json.dumps({"track_qs": at_st.get("queuedStop"), "state": at_st.get("playingState"), "slot_qs": as0.get("queuedStop")}))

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
