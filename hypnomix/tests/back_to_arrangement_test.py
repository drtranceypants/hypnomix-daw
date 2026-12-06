#!/usr/bin/env python3
"""Back-to-Arrangement per-track Session precedence test (Dummy backend).

Tests:
1. Filled but unlaunched clip slots leave sessionDiffersFromArrangement=False per track and top-level.
2. Launching a clip on Track A sets Track A's sessionDiffersFromArrangement=True while Track B stays False.
3. Stopping Track A's clip (cue_stop) keeps Track A's sessionDiffersFromArrangement=True (Session precedence latch).
4. Per-track cue_back_to_arrangement(track_id=A) stops Track A's clip and clears Track A's flag WITHOUT
   stopping transport and WITHOUT affecting Track B's playing clip.
5. Global cue_back_to_arrangement (and alias session_back_to_arrangement) returns all tracks to Arrangement
   without stopping the transport and clears top-level sessionDiffersFromArrangement to False.
6. Clearing all clips on a latched track also clears sessionDiffersFromArrangement.

Exit status = number of failed checks.
"""
import argparse, json, math, os, shutil, signal, struct, subprocess, sys, tempfile, time, urllib.request, wave

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=5393)
ap.add_argument("--keep", action="store_true")
a = ap.parse_args()

SR = 48000
FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


def make_wav(path, seconds=2.0, freq=440.0):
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


scratch = tempfile.mkdtemp(prefix="hx-bta-")
sess_dir = os.path.join(scratch, "BtaSess")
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


def by_tid(cl):
    return {t["trackId"]: t for t in cl["tracks"]}


try:
    proc = subprocess.Popen(
        [
            a.engine, "--new", "--rate", str(SR), "--backend", "None (Dummy)",
            "--port", str(a.port), "--no-websockets", "--parent-pid", str(os.getpid()),
            sess_dir, "BtaSess",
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
    make_wav(wav_a, freq=440.0)
    make_wav(wav_b, freq=660.0)

    must("tracks_add", {"type": "audio", "name": "TrackA", "count": 1, "inputChannels": 2, "outputChannels": 2})
    must("tracks_add", {"type": "audio", "name": "TrackB", "count": 1, "inputChannels": 2, "outputChannels": 2})
    tl = must("tracks_list")
    by = {t["name"]: t["id"] for t in tl.get("tracks", tl)}
    ta, tb = by["TrackA"], by["TrackB"]

    must("cue_set_clip", {"track_id": ta, "slot": 0, "file": wav_a, "quantize": "none"})
    must("cue_set_clip", {"track_id": tb, "slot": 0, "file": wav_b, "quantize": "none"})

    # 1. Unlaunched clips do NOT differ from Arrangement
    cl = must("cue_list")
    tr = by_tid(cl)
    check("Unlaunched clips leave sessionDiffersFromArrangement=False everywhere",
          cl.get("sessionDiffersFromArrangement") is False
          and tr[ta].get("sessionDiffersFromArrangement") is False
          and tr[tb].get("sessionDiffersFromArrangement") is False,
          json.dumps({"top": cl.get("sessionDiffersFromArrangement"), "A": tr[ta].get("sessionDiffersFromArrangement"), "B": tr[tb].get("sessionDiffersFromArrangement")}))

    # 2. Launch Track A clip -> Track A differs, Track B stays False
    must("cue_launch", {"track_id": ta, "slot": 0})
    time.sleep(0.15)
    cl = must("cue_list")
    tr = by_tid(cl)
    check("Launching Track A sets Track A & top-level flag=True while Track B stays False",
          cl.get("rolling") is True
          and cl.get("sessionDiffersFromArrangement") is True
          and tr[ta].get("sessionDiffersFromArrangement") is True
          and tr[ta].get("playingSlot") == 0
          and tr[tb].get("sessionDiffersFromArrangement") is False,
          json.dumps({"top": cl.get("sessionDiffersFromArrangement"), "A": tr[ta], "B": tr[tb]}))

    # 3. Stop Track A clip -> Track A stays latched in Session precedence
    must("cue_stop", {"track_id": ta, "now": True})
    time.sleep(0.15)
    cl = must("cue_list")
    tr = by_tid(cl)
    check("Stopping Track A clip keeps sessionDiffersFromArrangement=True (Session precedence latch)",
          tr[ta].get("playingSlot") == -1
          and tr[ta].get("sessionDiffersFromArrangement") is True
          and cl.get("sessionDiffersFromArrangement") is True,
          json.dumps({"top": cl.get("sessionDiffersFromArrangement"), "A_slot": tr[ta].get("playingSlot"), "A_diff": tr[ta].get("sessionDiffersFromArrangement")}))

    # 4. Launch both tracks via scene_launch(0), then per-track Back to Arrangement on Track A only
    must("scene_launch", {"scene": 0})
    time.sleep(0.15)
    cl = must("cue_list")
    tr = by_tid(cl)
    check("scene_launch 0 starts both tracks and sets both flags True",
          tr[ta].get("playingSlot") == 0 and tr[tb].get("playingSlot") == 0
          and tr[ta].get("sessionDiffersFromArrangement") is True
          and tr[tb].get("sessionDiffersFromArrangement") is True,
          json.dumps({"A": tr[ta].get("playingSlot"), "B": tr[tb].get("playingSlot")}))

    bta_a = must("cue_back_to_arrangement", {"track_id": ta})
    cl = must("cue_list")
    tr = by_tid(cl)
    check("Per-track cue_back_to_arrangement clears Track A only, keeps transport rolling and Track B playing",
          bta_a.get("rolling") is True
          and bta_a.get("sessionDiffersFromArrangement") is True
          and ta in bta_a.get("tracksCleared", [])
          and cl.get("rolling") is True
          and tr[ta].get("playingSlot") == -1
          and tr[ta].get("sessionDiffersFromArrangement") is False
          and tr[tb].get("playingSlot") == 0
          and tr[tb].get("sessionDiffersFromArrangement") is True,
          json.dumps({"bta_a": bta_a, "A": tr[ta].get("sessionDiffersFromArrangement"), "B_slot": tr[tb].get("playingSlot")}))

    # 5. Global Back to Arrangement (via alias session_back_to_arrangement) returns all tracks without stopping transport
    bta_all = must("session_back_to_arrangement", {})
    cl = must("cue_list")
    tr = by_tid(cl)
    check("Global Back to Arrangement stops remaining clips, clears all flags, keeps transport rolling",
          bta_all.get("all") is True
          and bta_all.get("rolling") is True
          and bta_all.get("sessionDiffersFromArrangement") is False
          and cl.get("rolling") is True
          and cl.get("sessionDiffersFromArrangement") is False
          and tr[ta].get("playingSlot") == -1 and tr[tb].get("playingSlot") == -1
          and tr[ta].get("sessionDiffersFromArrangement") is False
          and tr[tb].get("sessionDiffersFromArrangement") is False,
          json.dumps({"bta_all": bta_all, "top": cl.get("sessionDiffersFromArrangement")}))

    # 6. Clearing the last slot on a latched track resets sessionDiffersFromArrangement
    must("cue_launch", {"track_id": ta, "slot": 0})
    time.sleep(0.1)
    must("cue_stop", {"track_id": ta, "now": True})
    time.sleep(0.1)
    must("cue_set_clip", {"track_id": ta, "slot": 0, "clear": True})
    time.sleep(0.1)
    cl = must("cue_list", {"track_id": ta})
    check("Clearing last clip on latched track clears sessionDiffersFromArrangement",
          cl["tracks"][0].get("sessionDiffersFromArrangement") is False,
          json.dumps(cl["tracks"][0]))

    # 7. Atomic playing snapshot: concurrent launch + cue_back_to_arrangement + cue_list hammer (0 races/crashes)
    # and verify mcp_http_server.cc never touches TriggerBox::currently_playing() off the RT thread.
    must("cue_set_clip", {"track_id": ta, "slot": 0, "file": wav_a, "quantize": "none"})
    import threading
    hammer_errs = []
    stop_hammer = threading.Event()
    def poll_cue_list():
        local_id = 50000
        while not stop_hammer.is_set():
            local_id += 1
            try:
                body = json.dumps({
                    "jsonrpc": "2.0", "id": local_id, "method": "tools/call",
                    "params": {"name": "cue_list", "arguments": {}},
                }).encode()
                req = urllib.request.Request(
                    f"http://127.0.0.1:{a.port}/mcp", data=body,
                    headers={"Content-Type": "application/json", "Accept": "application/json"},
                )
                json.loads(urllib.request.urlopen(req, timeout=10).read())
            except Exception as exc:
                hammer_errs.append(str(exc))
                break
    t_poll = threading.Thread(target=poll_cue_list, daemon=True)
    t_poll.start()
    bta_left_playing = 0
    try:
        for i in range(40):
            tid = ta if (i % 2 == 0) else tb
            must("cue_launch", {"track_id": tid, "slot": 0, "wait": False})
            time.sleep(0.01)
            must("cue_back_to_arrangement", {"track_id": tid})
            cl_chk = must("cue_list", {"track_id": tid})
            if cl_chk["tracks"][0].get("playingSlot") != -1:
                bta_left_playing += 1
    finally:
        stop_hammer.set()
        t_poll.join(timeout=5)
    mcp_src = os.path.join(TOP, "libs", "surfaces", "mcp_http", "mcp_http_server.cc")
    off_thread_cp = open(mcp_src, "r", encoding="utf-8").read().count("->currently_playing") if os.path.exists(mcp_src) else 0
    check("Atomic playing snapshot: 40x concurrent launch/BTA/cue_list clean and 0 off-thread currently_playing() calls",
          len(hammer_errs) == 0 and bta_left_playing == 0 and off_thread_cp == 0,
          f"hammer_errs={len(hammer_errs)} bta_left_playing={bta_left_playing} off_thread_cp={off_thread_cp}")

    # 8. R2-A: Stopped Back to Arrangement followed by cue_launch at +0, +80, +400 ms must launch 30/30,
    # and a launch queued immediately after BTA while rolling must never be dropped by that BTA.
    must("cue_set_props", {"track_id": ta, "slot": 0, "quantize": "none"})
    r2a_lost = []
    trial_idx = 0
    for delay_ms in (0, 80, 400):
        for k in range(10):
            must("cue_launch", {"track_id": ta, "slot": 0, "wait": True})
            time.sleep(0.05)
            must("transport_stop")
            if trial_idx % 2 == 0:
                must("cue_back_to_arrangement", {})
            else:
                must("cue_back_to_arrangement", {"track_id": ta})
            if delay_ms > 0:
                time.sleep(delay_ms / 1000.0)
            must("cue_launch", {"track_id": ta, "slot": 0, "wait": True})
            time.sleep(0.08)
            cl_a = must("cue_list", {"track_id": ta})
            tr_a = cl_a["tracks"][0]
            st_a = tr_a["slots"][0].get("state")
            ok_play = (cl_a.get("rolling") is True and tr_a.get("playingSlot") == 0 and st_a == "running")
            if not ok_play and delay_ms == 0:
                # Re-check at +400 ms to confirm whether permanently lost
                time.sleep(0.32)
                cl_a = must("cue_list", {"track_id": ta})
                tr_a = cl_a["tracks"][0]
                st_a = tr_a["slots"][0].get("state")
                ok_play = (cl_a.get("rolling") is True and tr_a.get("playingSlot") == 0 and st_a == "running")
            if not ok_play:
                r2a_lost.append((delay_ms, k, cl_a.get("rolling"), tr_a.get("playingSlot"), st_a))
            trial_idx += 1
    check("Stopped BTA followed by cue_launch at +0/+80/+400 ms plays 30/30 times",
          len(r2a_lost) == 0,
          f"passed={30 - len(r2a_lost)}/30 lost={r2a_lost[:5]}")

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
