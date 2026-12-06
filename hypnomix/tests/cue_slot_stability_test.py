#!/usr/bin/env python3
"""Cue slot recording stays up: engine stability regressions over MCP (Dummy backend, Sine Wave input).

  python3 hypnomix/tests/cue_slot_stability_test.py [--engine hypnomix/engine/engine-dev] [--port 5033]
                                                    [--scratch DIR] [--seconds 60] [--seed 1]

Each check guards a crash or freeze found in v1.1.0 testing (fixes on claude/eng-110):
1. Transport stop while a slot is recording: the transport must stay stopped. The take finished by the stop was
   queued to play, the queued slot asked for a roll, and the transport started again ("ignores stop").
2. Re-arming slots while a take is being captured (arm_from_another_thread reset the shared arm info and freed its
   buffers under the audio thread).
3. Recording over a slot that is playing, with scene launches (AudioTrigger::audio_run read past the new take with
   the old clip's read bounds: SIGSEGV in veclib_mix_buffers_no_gain).
4. A far locate with cue markers and a short looping clip answers within seconds (TriggerBox::fast_forward walked
   the clip loop by loop under the processor lock for minutes).
5. --seconds of random arm / record-stop / scene / play / stop / cue_stop: the engine must stay up.
6. SIGTERM while rolling: the engine exits cleanly (the butler pushed refills to the I/O task list after session
   teardown had dropped it: crash on close).
Exit status = number of failed checks.
"""
import argparse, json, os, random, shutil, signal, socket, subprocess, sys, tempfile, time, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=5033)
ap.add_argument("--scratch", default="")
ap.add_argument("--seconds", type=float, default=60)
ap.add_argument("--seed", type=int, default=1)
ap.add_argument("--keep", action="store_true")
a = ap.parse_args()

FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


scratch = os.path.abspath(a.scratch) if a.scratch else tempfile.mkdtemp(prefix="hx-cue-stability-")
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


def start_engine(new=True):
    global proc
    wait_port_free(a.port)
    env = os.environ.copy()
    env["HOME"] = os.path.join(scratch, "home")
    env["HYPNOMIX_HOME"] = os.path.join(scratch, "hm_home")
    env["HYPNOMIX_APP_HOME"] = os.path.join(scratch, "hm_app")
    env["HYPNOMIX_DISKCARE"] = "off"
    for d in (env["HOME"], env["HYPNOMIX_HOME"], env["HYPNOMIX_APP_HOME"]):
        os.makedirs(d, exist_ok=True)
    with open(log_path, "a") as lf:
        lf.write("--- start\n")
    proc = subprocess.Popen(
        [
            a.engine,
            *(["--new"] if new else []),
            "--rate", str(SR),
            "--backend", "None (Dummy)",
            "--device", "Sine Wave",
            "--port", str(a.port),
            "--no-websockets",
            "--parent-pid", str(os.getpid()),
            *([sess_dir, "Demo"] if new else [os.path.join(sess_dir, "Demo.ardour")]),
        ],
        stdout=open(log_path, "a"),
        stderr=subprocess.STDOUT,
        env=env,
    )
    t0 = time.time()
    while time.time() - t0 < 120:
        txt = open(log_path).read().split("--- start")[-1]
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


def alive():
    if proc is None or proc.poll() is not None:
        return False
    try:
        r, e = call("transport_get_state", timeout=15)
        return e is None
    except Exception:
        return False


def rolling():
    return bool(must("transport_get_state").get("rolling"))


def slot_state(tid, slot):
    c = must("cue_list", {"track_id": tid})
    return next((x.get("state") for x in c["tracks"][0]["slots"] if x["slot"] == slot), None)


rng = random.Random(a.seed)
try:
    start_engine()
    for n in ("Lead", "Keys", "Bass"):
        must("tracks_add", {"type": "audio", "name": n, "count": 1, "inputChannels": 2, "outputChannels": 2})
    tl = must("tracks_list")
    ids = {t["name"]: str(t["id"]) for t in tl.get("tracks", tl)}
    audio = [ids["Lead"], ids["Keys"], ids["Bass"]]
    lead = ids["Lead"]
    check("made three audio tracks", all(audio), str(ids))

    # 1. stop while a slot records: stays stopped
    restarted = []
    for i in range(8):
        must("transport_locate_sample", {"sample": 0})
        must("cue_record_arm", {"track_id": lead, "slot": i % 4, "bars": 4, "start_transport": True})
        wait_transport_past(int(BAR * 1.3), timeout=15.0)       # the take starts on bar 2
        call("transport_stop")                                    # an error here is checked below
        time.sleep(1.5)
        if rolling():
            restarted.append(i)
        must("cue_stop", {"now": True})
    check("8x transport_stop while a slot records: the transport stays stopped", not restarted, str(restarted))

    # 2. re-arm churn while capturing
    must("transport_play")
    for i in range(80):
        t = rng.choice(audio)
        if rng.random() < 0.7:
            call("cue_record_arm", {"track_id": t, "slot": rng.randrange(4), "bars": 1})
        else:
            call("cue_record_stop", {"track_id": t})
        time.sleep(rng.choice([0.0, 0.01, 0.05, 0.3]))
    must("transport_stop")
    check("80 rapid cue_record_arm / cue_record_stop while rolling: engine up", alive())

    # 3. record over a playing slot, with scene launches
    must("transport_locate_sample", {"sample": 0})
    must("cue_record_arm", {"track_id": lead, "slot": 0, "bars": 2, "start_transport": True})
    wait_transport_past(int(BAR * 3.5), timeout=20.0)
    for i in range(12):
        must("cue_launch", {"track_id": lead, "slot": 0})
        time.sleep(rng.uniform(0.2, 2.2))
        call("cue_record_arm", {"track_id": lead, "slot": 0, "bars": 1})
        time.sleep(rng.uniform(0.0, 2.5))
        call("scene_launch", {"scene": rng.randrange(2)})
        time.sleep(rng.uniform(0.5, 2.5))
    must("transport_stop")
    must("cue_stop", {"now": True})
    check("12x record over a playing slot with scene launches: engine up", alive())

    # 4. far locate with cue markers and a short looping clip
    must("session_set_cue_record", {"enabled": True})
    must("transport_locate_sample", {"sample": 0})
    must("transport_play")
    wait_transport_past(int(0.25 * BAR), timeout=10.0)
    must("scene_launch", {"scene": 0})
    wait_transport_past(int(2.5 * BAR), timeout=15.0)
    must("transport_stop")
    must("session_set_cue_record", {"enabled": False})
    ml = must("markers_list")
    cues = [m for m in ml.get("markers", []) if m.get("isCueMarker") or "cueId" in m]
    check("a cue marker was written", bool(cues), json.dumps(cues)[:200])
    slow = []
    for far in (3 * 3600 * SR, 24 * 3600 * SR):
        t0 = time.time()
        r, e = call("transport_locate_sample", {"sample": far}, timeout=120)
        dt = time.time() - t0
        if e or dt > 10 or not alive():
            slow.append((far, round(dt, 1), e))
    check("locates 3 h and 24 h past cue markers answer within 10 s", not slow, str(slow))
    must("transport_locate_sample", {"sample": 0})

    # 5. random slot recording stress
    t0, n = time.time(), 0
    while time.time() - t0 < a.seconds and proc.poll() is None:
        n += 1
        r = rng.random()
        try:
            if r < 0.15:
                call("scene_launch", {"scene": rng.randrange(4)})
            elif r < 0.45:
                for _ in range(rng.choice([1, 2, 3])):
                    call("cue_record_arm", {"track_id": rng.choice(audio), "slot": rng.randrange(4),
                                            "bars": rng.choice([1, 2]), "start_transport": True})
            elif r < 0.70:
                call("cue_record_stop", {"track_id": rng.choice(audio), "stop_transport": rng.random() < 0.05})
            elif r < 0.78:
                call("transport_play")
            elif r < 0.82:
                call("transport_stop")
            elif r < 0.88:
                call("cue_stop", {"track_id": rng.choice(audio)})
            else:
                time.sleep(rng.choice([0.05, 0.2, 0.5]))
        except Exception:
            pass
    check(f"{a.seconds:.0f} s random slot recording ({n} actions): engine up", alive())

    # 6. SIGTERM while rolling exits cleanly
    bad = []
    for i in range(3):
        if i:
            start_engine(new=False)
        must("transport_play")
        time.sleep(1.0 + i)
        proc.send_signal(signal.SIGTERM)
        try:
            rc = proc.wait(60)
        except subprocess.TimeoutExpired:
            proc.kill()
            rc = "hang"
        tail = open(log_path).read().split("--- start")[-1]
        if rc != 0 or "crashed: signal" in tail:
            bad.append((i, rc))
        proc = None
    check("3x SIGTERM while rolling: clean exit", not bad, str(bad))

finally:
    stop_engine()
    if not a.keep and not FAILS and not a.scratch:
        shutil.rmtree(scratch, ignore_errors=True)

print(f"\n# {len(PASSES)} passed, {len(FAILS)} failed")
sys.exit(len(FAILS))
