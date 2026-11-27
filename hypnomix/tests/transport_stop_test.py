#!/usr/bin/env python3
"""transport_stop really stops, and what comes right after it is not lost: end-to-end through hypnomix-engine + MCP.

  transport_stop_test.py [--engine hypnomix/engine/engine-dev] [--port 4943] --session DIR [--reps 50]
                         [--source ~/hypnomix-daw/test-sessions/e2e/Demo]

DIR is made fresh (an APFS clone of the source session where it can be). On the Dummy backend:

1. --reps times in a row: transport_play, roll a little, transport_stop (its reply must say stopped, and
   transport_get_state right after must read stopped: the reply waits until the stop is done), then at once
   transport_locate_sample to a new sample; transport_get_state must show the transport stopped at that sample.
   Before the fix a locate sent while the stop was still declicking was dropped by the transport state machine
   (TransportFSM: Locate in DeclickToStop was a bad transition), so the playhead stayed where it stopped.
2. --reps times in a row: transport_play, roll a little, transport_stop, then at once cue_launch a clip on a
   loops track; the clip must start running (on its next bar line) and the transport roll. Then cue_stop now:true.
3. The same with the stop sent 0-60 ms after transport_play, before the transport has started rolling.
Exit status = number of failed checks.
"""
import argparse, json, os, random, shutil, signal, socket, subprocess, sys, time, urllib.request

import numpy as np
import soundfile as sf

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=4943)
ap.add_argument("--session", required=True, help="a folder to make (removed first)")
ap.add_argument("--source", default=os.path.expanduser("~/hypnomix-daw/test-sessions/e2e/Demo"))
ap.add_argument("--reps", type=int, default=50)
ap.add_argument("--keep", action="store_true", help="keep the session copy")
a = ap.parse_args()

FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


sess = os.path.abspath(a.session)
if os.path.exists(sess):
    shutil.rmtree(sess)
os.makedirs(os.path.dirname(sess), exist_ok=True)
if subprocess.run(["cp", "-cR", a.source, sess], capture_output=True).returncode:
    shutil.copytree(a.source, sess)
name = os.path.basename(a.source.rstrip("/"))
snap = os.path.join(sess, name + ".ardour")
if not os.path.exists(snap):
    sys.exit(f"no {name}.ardour in {a.source}")
for f in os.listdir(sess):
    if f.endswith((".pending", ".bak")) or f == "instant.xml":
        os.remove(os.path.join(sess, f))

af = os.path.join(sess, "interchange", name, "audiofiles")
L, SR = sf.read(os.path.join(af, "Drums%L.wav"), dtype="float32")
R, _ = sf.read(os.path.join(af, "Drums%R.wav"), dtype="float32")
BAR = 4 * 60 * SR // 120                       # the session: 120 BPM, 4/4
loop = os.path.join(sess, "loop-in.wav")
sf.write(loop, np.stack([L[20 * BAR:22 * BAR], R[20 * BAR:22 * BAR]], 1), SR, subtype="PCM_24")

proc = None


def start():
    global proc
    for i in range(90):
        s = socket.socket()
        try:
            s.bind(("127.0.0.1", a.port))
            break
        except OSError:
            if i == 89:
                sys.exit(f"port {a.port} is in use: pick another with --port")
            time.sleep(0.5)
        finally:
            s.close()
    out = os.path.join(sess, "..", os.path.basename(sess) + "-engine.out")
    open(out, "a").write("\n--- start\n")
    proc = subprocess.Popen([a.engine, "--backend", "None (Dummy)", "--port", str(a.port), "--no-websockets",
                             "--parent-pid", str(os.getpid()), snap],
                            stdout=open(out, "a"), stderr=subprocess.STDOUT)
    t0 = time.time()
    while time.time() - t0 < 120:
        txt = open(out).read().split("--- start")[-1]
        if "HYPNOMIX-ENGINE READY" in txt:
            return
        if proc.poll() is not None:
            sys.exit("engine exited: " + txt[-800:])
        time.sleep(0.2)
    sys.exit("engine did not get ready")


def stop():
    global proc
    if proc and proc.poll() is None:
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(60)
        except subprocess.TimeoutExpired:
            proc.kill()
    proc = None


N = [0]


def call(name, args=None, timeout=120):
    N[0] += 1
    body = json.dumps({"jsonrpc": "2.0", "id": N[0], "method": "tools/call",
                       "params": {"name": name, "arguments": args or {}}}).encode()
    req = urllib.request.Request(f"http://127.0.0.1:{a.port}/mcp", data=body,
                                 headers={"Content-Type": "application/json", "Accept": "application/json, text/event-stream"})
    r = json.loads(urllib.request.urlopen(req, timeout=timeout).read())
    if "error" in r:
        return None, r["error"]
    res = r.get("result", {})
    if res.get("isError"):
        return None, {"code": 0, "message": json.dumps(res)[:400]}
    return res.get("structuredContent", res), None


def must(name, args=None, timeout=120):
    r, e = call(name, args, timeout)
    if e:
        stop()
        sys.exit(f"{name} failed: {e}")
    return r


rng = random.Random(7)
try:
    start()
    must("tracks_add", {"type": "audio", "name": "loops", "count": 1, "inputChannels": 2, "outputChannels": 2})
    tl = must("tracks_list")
    lt = {t["name"]: t["id"] for t in tl.get("tracks", tl)}["loops"]
    r = must("cue_set_clip", {"track_id": lt, "slot": 0, "file": loop})
    check("a clip is in the loops track's slot 0", not r["empty"], r.get("name"))

    # 1. play -> stop -> locate -> get_state
    bad_reply, bad_state, lost, stop_ms = [], [], [], []
    for i in range(a.reps):
        must("transport_play")
        time.sleep(rng.uniform(0.15, 0.4))
        t0 = time.time()
        s, e = call("transport_stop")
        stop_ms.append((time.time() - t0) * 1000)
        if e or s.get("rolling") or s.get("state") != "stopped":
            bad_reply.append((i, e or s))
        g = must("transport_get_state")
        if g["rolling"] or g["state"] != "stopped":
            bad_state.append((i, g))
        target = rng.randrange(10 * SR, 120 * SR)
        must("transport_locate_sample", {"sample": target})
        g = must("transport_get_state")
        if g["rolling"] or g["sample"] != target:
            lost.append((i, target, g))
    check(f"{a.reps}x transport_stop replies stopped", not bad_reply, str(bad_reply[:3]))
    check(f"{a.reps}x transport_get_state right after the stop reads stopped", not bad_state, str(bad_state[:3]))
    check(f"{a.reps}x play -> stop -> locate: stopped at the new sample", not lost,
          f"{len(lost)} lost, e.g. {lost[:3]}")
    print(f"     transport_stop took {min(stop_ms):.0f}-{max(stop_ms):.0f} ms (median {sorted(stop_ms)[len(stop_ms) // 2]:.0f})")

    # 2. play -> stop -> cue_launch -> the clip runs
    missed = []
    for i in range(a.reps):
        must("transport_play")
        time.sleep(rng.uniform(0.15, 0.4))
        must("transport_stop")
        must("cue_launch", {"track_id": lt, "slot": 0})
        ok, st = False, None
        t0 = time.time()
        while time.time() - t0 < 4.5:              # starts on the next bar line (a bar = 2 s)
            c = must("cue_list", {"track_id": lt})
            sl = next(x for x in c["tracks"][0]["slots"] if x["slot"] == 0)
            st = (sl["state"], c["rolling"])
            if sl["state"] == "running" and c["rolling"]:
                ok = True
                break
            time.sleep(0.03)
        if not ok:
            missed.append((i, st))
        must("cue_stop", {"now": True})
    check(f"{a.reps}x play -> stop -> cue_launch: the clip runs", not missed, f"{len(missed)} missed, e.g. {missed[:3]}")

    # 3. the same with the stop sent before the play has even started rolling (0-60 ms after transport_play): the
    #    stop must not answer "stopped" while the play is still queued (it then landed after the launch and took it)
    missed = []
    for i in range(max(10, a.reps // 2)):
        must("transport_play")
        time.sleep(rng.uniform(0.0, 0.06))
        must("transport_stop")
        must("cue_launch", {"track_id": lt, "slot": 0})
        ok, st = False, None
        t0 = time.time()
        while time.time() - t0 < 4.5:
            c = must("cue_list", {"track_id": lt})
            sl = next(x for x in c["tracks"][0]["slots"] if x["slot"] == 0)
            st = (sl["state"], c["rolling"])
            if sl["state"] == "running" and c["rolling"]:
                ok = True
                break
            time.sleep(0.03)
        if not ok:
            missed.append((i, st))
        must("cue_stop", {"now": True})
        must("transport_stop")
    check(f"{max(10, a.reps // 2)}x play -> (0-60 ms) -> stop -> cue_launch: the clip runs", not missed,
          f"{len(missed)} missed, e.g. {missed[:3]}")
    must("transport_stop")
finally:
    stop()
    if not a.keep:
        shutil.rmtree(sess, ignore_errors=True)
        try:
            os.remove(os.path.join(os.path.dirname(sess), os.path.basename(sess) + "-engine.out"))
        except OSError:
            pass

print(f"\n{len(PASSES)} passed, {len(FAILS)} failed")
for f in FAILS:
    print("  FAIL", f)
sys.exit(len(FAILS))
