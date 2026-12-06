#!/usr/bin/env python3
"""Verify MCP cue/scene launch & property latency improvements (Dummy backend).

Asserts that the unconditional 60 ms sleeps are gone and that immediate (quantize='none')
clip/scene switches land cleanly without stalling:
1. cue_launch rolling RPC latency (default wait=True): median < 35 ms (was ~73.6 ms).
2. cue_launch rolling quantize='none' switch-to-running: 10/10 succeed, median < 40 ms (was 5/10 timeouts >2000 ms).
3. cue_launch cold click-to-sound (stopped transport -> audible meter > -60 dB): median < 50 ms (was ~74.8 ms).
4. cue_launch with wait=False RPC latency: median < 10 ms.
5. scene_launch rolling quantize='none' switch-to-running: 10/10 succeed, median < 40 ms.
6. cue_set_props RPC latency: median < 15 ms (was ~73.5 ms).

Exit status = number of failed checks.
"""
import argparse, json, math, os, shutil, signal, statistics, struct, subprocess, sys, tempfile, time, urllib.request, wave

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=5396)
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
            v = int(0.5 * 32767 * math.sin(2.0 * math.pi * freq * i / SR))
            buf += struct.pack("<hh", v, v)
        w.writeframes(bytes(buf))


scratch = tempfile.mkdtemp(prefix="hx-lat-test-")
sess_dir = os.path.join(scratch, "LatSess")
log_path = os.path.join(scratch, "engine.out")

env = os.environ.copy()
for k, sub in (("HOME", "home"), ("HYPNOMIX_HOME", "hm"), ("HYPNOMIX_APP_HOME", "app")):
    d = os.path.join(scratch, sub)
    os.makedirs(d, exist_ok=True)
    env[k] = d
env["HYPNOMIX_DISKCARE"] = "off"

proc = None
rpc_id = [0]


def rpc(method, params=None, timeout=15):
    rpc_id[0] += 1
    body = json.dumps({
        "jsonrpc": "2.0", "id": rpc_id[0], "method": "tools/call",
        "params": {"name": method, "arguments": params or {}},
    }).encode()
    req = urllib.request.Request(
        f"http://127.0.0.1:{a.port}/mcp", data=body,
        headers={"Content-Type": "application/json", "Accept": "application/json, text/event-stream"},
    )
    t0 = time.perf_counter()
    with urllib.request.urlopen(req, timeout=timeout) as r:
        data = json.loads(r.read().decode())
    dt_ms = (time.perf_counter() - t0) * 1000.0
    if "error" in data:
        raise RuntimeError(f"RPC error {method}: {data['error']}")
    res = data["result"]
    if res.get("isError"):
        raise RuntimeError(f"Tool error {method}: {res}")
    sc = res.get("structuredContent")
    return (sc if sc is not None else json.loads(res["content"][0]["text"])), dt_ms


try:
    proc = subprocess.Popen(
        [
            a.engine, "--new", "--rate", str(SR), "--backend", "None (Dummy)",
            "--port", str(a.port), "--no-websockets", "--parent-pid", str(os.getpid()),
            sess_dir, "LatSess",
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

    rpc("tracks_add", {"name": "LoopA", "type": "audio"})
    tl, _ = rpc("tracks_list", {})
    tid = str(next(x["id"] for x in tl["tracks"] if x["name"] == "LoopA"))

    rpc("cue_set_clip", {"track_id": tid, "slot": 0, "file": wav_a, "quantize": "none"})
    rpc("cue_set_clip", {"track_id": tid, "slot": 1, "file": wav_b, "quantize": "none"})
    time.sleep(0.1)

    def wait_running(slot, t_start):
        while (time.perf_counter() - t_start) < 1.5:
            cl, _ = rpc("cue_list", {"track_id": tid})
            tr_obj = cl["tracks"][0]
            sl = tr_obj["slots"][slot]
            if tr_obj.get("playingSlot") == slot and sl.get("state") == "running":
                return (time.perf_counter() - t_start) * 1000.0
            time.sleep(0.002)
        return -1.0

    def wait_sound(t_start):
        while (time.perf_counter() - t_start) < 1.5:
            m, _ = rpc("meters_get", {"route_ids": [tid]})
            rs = m.get("routes") or m.get("meters") or []
            if rs:
                v = rs[0].get("peakDb", rs[0].get("peak_db", rs[0].get("peak")))
                if isinstance(v, list):
                    v = max([x for x in v if x is not None] or [-200.0])
                if v is not None and float(v) > -60.0:
                    return (time.perf_counter() - t_start) * 1000.0
            time.sleep(0.002)
        return -1.0

    # 1 & 2. Rolling cue_launch (wait=True default, quantize=none)
    rpc("transport_play", {})
    time.sleep(0.08)
    cue_rpc_ms, cue_run_ms = [], []
    for i in range(10):
        slot = i % 2
        t0 = time.perf_counter()
        _, dt = rpc("cue_launch", {"track_id": tid, "slot": slot})
        cue_rpc_ms.append(dt)
        cue_run_ms.append(wait_running(slot, t0))
        time.sleep(0.05)

    check("cue_launch rolling RPC median < 35 ms (was ~73.6 ms)",
          statistics.median(cue_rpc_ms) < 35.0,
          f"median={statistics.median(cue_rpc_ms):.2f} ms min={min(cue_rpc_ms):.2f} max={max(cue_rpc_ms):.2f}")
    check("cue_launch rolling quantize='none' switches 10/10 succeed with median < 40 ms",
          all(x > 0 for x in cue_run_ms) and statistics.median(cue_run_ms) < 40.0,
          f"median={statistics.median(cue_run_ms):.2f} ms samples={[round(x, 1) for x in cue_run_ms]}")

    # 3. Cold cue_launch -> audible meter
    cold_rpc_ms, cold_sound_ms = [], []
    for i in range(5):
        rpc("cue_stop", {"track_id": tid, "now": True})
        rpc("transport_stop", {})
        time.sleep(0.15)
        slot = i % 2
        t0 = time.perf_counter()
        _, dt = rpc("cue_launch", {"track_id": tid, "slot": slot})
        cold_rpc_ms.append(dt)
        cold_sound_ms.append(wait_sound(t0))

    check("cue_launch cold click-to-sound median < 50 ms (was ~74.8 ms)",
          all(x > 0 for x in cold_sound_ms) and statistics.median(cold_sound_ms) < 50.0,
          f"rpc_med={statistics.median(cold_rpc_ms):.2f} ms sound_med={statistics.median(cold_sound_ms):.2f} ms samples={[round(x, 1) for x in cold_sound_ms]}")

    # 4. Fire-and-forget cue_launch(wait=False)
    fast_rpc_ms = []
    for i in range(8):
        _, dt = rpc("cue_launch", {"track_id": tid, "slot": i % 2, "wait": False})
        fast_rpc_ms.append(dt)
        time.sleep(0.04)
    check("cue_launch(wait=False) RPC median < 10 ms",
          statistics.median(fast_rpc_ms) < 10.0,
          f"median={statistics.median(fast_rpc_ms):.2f} ms max={max(fast_rpc_ms):.2f}")

    # 5. Rolling scene_launch (quantize=none)
    scene_rpc_ms, scene_run_ms = [], []
    for i in range(10):
        sc = i % 2
        t0 = time.perf_counter()
        _, dt = rpc("scene_launch", {"scene": sc})
        scene_rpc_ms.append(dt)
        scene_run_ms.append(wait_running(sc, t0))
        time.sleep(0.05)
    check("scene_launch rolling quantize='none' switches 10/10 succeed with median < 40 ms",
          all(x > 0 for x in scene_run_ms) and statistics.median(scene_run_ms) < 40.0,
          f"rpc_med={statistics.median(scene_rpc_ms):.2f} ms run_med={statistics.median(scene_run_ms):.2f} ms samples={[round(x, 1) for x in scene_run_ms]}")

    # 6. cue_set_props RPC latency
    props_rpc_ms = []
    for i in range(8):
        _, dt = rpc("cue_set_props", {"track_id": tid, "slot": 0, "gain_db": -1.0 if i % 2 else 0.0})
        props_rpc_ms.append(dt)
    check("cue_set_props RPC median < 15 ms (was ~73.5 ms)",
          statistics.median(props_rpc_ms) < 15.0,
          f"median={statistics.median(props_rpc_ms):.2f} ms max={max(props_rpc_ms):.2f}")

    # 7. Zero-sleep cue_set_props(quantize='none') immediately followed by cue_launch uses new quantize
    rpc("cue_stop", {"now": True})
    time.sleep(0.06)
    rpc("cue_set_props", {"track_id": tid, "slot": 0, "quantize": "bar"})
    time.sleep(0.06)
    rpc("transport_locate_sample", {"sample": 20000})  # mid-bar (~1.58 s before bar 2)
    rpc("transport_play", {})
    time.sleep(0.06)
    rpc("cue_set_props", {"track_id": tid, "slot": 0, "quantize": "none"})
    t0 = time.perf_counter()
    rpc("cue_launch", {"track_id": tid, "slot": 0})
    imm_ms = wait_running(0, t0)
    check("cue_set_props(quantize='none') immediately followed by cue_launch starts without bar wait",
          0 < imm_ms < 120.0, f"ms={imm_ms:.1f}")

    rpc("cue_stop", {"now": True})
    rpc("transport_stop", {})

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
