#!/usr/bin/env python3
"""SIGTERM after clip recording: the engine quits cleanly (Dummy backend, Sine Wave input).

  python3 hypnomix/tests/engine_sigterm_test.py [--engine hypnomix/engine/engine-dev] [--port 5035]
                                                [--scratch DIR] [--rounds 5] [--seconds 300] [--seed 1]

The app stops engines with SIGTERM on every quit and restart. After a run of clip-slot recording the engine used to
die with signal 11 on that SIGTERM: a take that had just finished was still being turned into a source by the shared
trigger worker thread while ~Session freed the session directory and trigger boxes (SIGSEGV in
SessionDirectory::sources_root_2X via TriggerBoxThread::build_audio_source). Session::destroy now drains the worker.

1. --rounds (5) times: reopen the session, --seconds (300) of random slot recording on 24 tracks, then a 4-bar take
   on every track and SIGTERM 20-60 ms after they all end (their sources are being built): exit 0, no crash.
2. SIGTERM while recording (Arrangement recording on 8 tracks plus slots recording): exit 0, and the session reopens
   (READY, tracks listed, transport answers) and quits cleanly again. Starting that recording used to end the engine
   (exit 70, bad_optional_access in DiskWriter::run).
Exit status = number of failed checks.
"""
import argparse, json, os, random, shutil, signal, socket, subprocess, sys, tempfile, time, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=5035)
ap.add_argument("--scratch", default="")
ap.add_argument("--rounds", type=int, default=5)
ap.add_argument("--seconds", type=float, default=300)
ap.add_argument("--tracks", type=int, default=24)
ap.add_argument("--seed", type=int, default=1)
ap.add_argument("--session", default="", help="run on a copy of this .ardour file (XML only, no audio) instead of a "
                "new session; every audio track records")
ap.add_argument("--keep", action="store_true")
a = ap.parse_args()

FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


scratch = os.path.abspath(a.scratch) if a.scratch else tempfile.mkdtemp(prefix="hx-sigterm-")
os.makedirs(scratch, exist_ok=True)
SNAP = os.path.splitext(os.path.basename(a.session))[0] if a.session else "Demo"
sess_dir = os.path.join(scratch, SNAP)
if os.path.exists(sess_dir):
    shutil.rmtree(sess_dir)
if a.session:
    os.makedirs(sess_dir)
    shutil.copy(a.session, os.path.join(sess_dir, SNAP + ".ardour"))
log_path = os.path.join(scratch, "engine.out")
SR = 48000
BAR = 4 * 60 * SR // 120
TAKE_BARS = 4

proc = None
N = [0]


def wait_port_free(port):
    for i in range(60):
        s = socket.socket()
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)  # the engine reuses it too; TIME_WAIT is fine
        try:
            s.bind(("127.0.0.1", port))
            return
        except OSError:
            if i == 59:
                sys.exit(f"port {port} is in use")
            time.sleep(0.5)
        finally:
            s.close()


def run_log():
    return open(log_path).read().split("--- start")[-1]


def start_engine(new=False):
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
        [a.engine, *(["--new"] if new else []), "--rate", str(SR), "--backend", "None (Dummy)",
         "--device", "Sine Wave", "--port", str(a.port), "--no-websockets", "--parent-pid", str(os.getpid()),
         *([sess_dir, SNAP] if new else [os.path.join(sess_dir, SNAP + ".ardour")])],
        stdout=open(log_path, "a"), stderr=subprocess.STDOUT, env=env)
    t0 = time.time()
    while time.time() - t0 < 120:
        if "HYPNOMIX-ENGINE READY" in run_log():
            return True
        if proc.poll() is not None:
            return False
        time.sleep(0.2)
    return False


def sigterm():
    """SIGTERM the engine; returns (exit code or 'hang', crashed?)."""
    global proc
    proc.send_signal(signal.SIGTERM)
    try:
        rc = proc.wait(60)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()
        rc = "hang"
    proc = None
    return rc, "crashed: signal" in run_log()


def call(name, args=None, timeout=60):
    N[0] += 1
    body = json.dumps({"jsonrpc": "2.0", "id": N[0], "method": "tools/call",
                       "params": {"name": name, "arguments": args or {}}}).encode()
    req = urllib.request.Request(f"http://127.0.0.1:{a.port}/mcp", data=body,
                                 headers={"Content-Type": "application/json",
                                          "Accept": "application/json, text/event-stream"})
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


def track_ids():
    tl = must("tracks_list")
    return [str(t["id"]) for t in tl.get("tracks", tl)
            if (t.get("type") == "audio_track" if a.session else str(t.get("name", "")).startswith("Rec"))]


def wait_transport_past(target, timeout=20.0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if must("transport_get_state").get("sample", 0) >= target:
            return
        time.sleep(0.05)


rng = random.Random(a.seed)
try:
    if not start_engine(new=not a.session):
        sys.exit("engine did not start:\n" + run_log()[-1000:])
    if not a.session:
        must("tracks_add", {"type": "audio", "name": "Rec", "count": a.tracks, "inputChannels": 2,
                            "outputChannels": 2})
        must("session_save")
    a.tracks = len(track_ids())
    rc, crashed = sigterm()
    if not a.tracks:
        check("the session has audio tracks", False)
        sys.exit(1)
    check(f"session with {a.tracks} audio tracks", rc == 0 and not crashed and a.tracks > 0, f"rc={rc}")

    # 1. slot recording, then finish a take on every track at once and SIGTERM straight away
    bad = []
    for r in range(a.rounds):
        if not start_engine():
            bad.append((r, "no start", run_log()[-300:]))
            continue
        ids = track_ids()
        t0, n = time.time(), 0
        while time.time() - t0 < a.seconds and proc.poll() is None:
            n += 1
            x = rng.random()
            try:
                if x < 0.15:
                    call("scene_launch", {"scene": rng.randrange(4)})
                elif x < 0.50:
                    for _ in range(rng.choice([1, 2, 4])):
                        call("cue_record_arm", {"track_id": rng.choice(ids), "slot": rng.randrange(4),
                                                "bars": rng.choice([1, 2]), "start_transport": True})
                elif x < 0.72:
                    call("cue_record_stop", {"track_id": rng.choice(ids), "stop_transport": rng.random() < 0.05})
                elif x < 0.80:
                    call("transport_play")
                elif x < 0.84:
                    call("transport_stop")
                elif x < 0.90:
                    call("cue_stop", {"track_id": rng.choice(ids)})
                else:
                    time.sleep(rng.choice([0.05, 0.2, 0.5]))
            except Exception:
                pass
        if proc.poll() is not None:
            bad.append((r, f"died during the run rc={proc.returncode}", run_log()[-300:]))
            proc = None
            continue
        # every track records a 4-bar take (8 s, ~150 MB in all) ending on the same bar line; quit just after it,
        # while the trigger worker is still writing the 24 new sources
        try:
            call("cue_stop", {"now": True})
            call("transport_play")
            pos = must("transport_get_state").get("sample", 0)
            wait_transport_past((pos // BAR + 1) * BAR + SR // 20, timeout=10.0)   # just past a bar line
            for t in ids:
                call("cue_record_arm", {"track_id": t, "slot": 3, "bars": TAKE_BARS})
            pos = must("transport_get_state").get("sample", 0)
            take_end = (pos // BAR + 1 + TAKE_BARS) * BAR   # each take starts on the next bar line
            wait_transport_past(take_end + SR // 50 + r * SR // 100, timeout=30.0)
        except Exception as ex:
            bad.append((r, "calls failed", str(ex)[:100]))
        rc, crashed = sigterm()
        if rc != 0 or crashed:
            bad.append((r, rc, "crashed" if crashed else "", run_log()[-300:]))
        print(f"#   round {r + 1}: {n} actions, exit {rc}{' CRASHED' if crashed else ''}", flush=True)
    check(f"{a.rounds}x {a.seconds:.0f} s slot recording then SIGTERM: exit 0, no crash", not bad, str(bad)[:600])

    # 2. SIGTERM while recording (Arrangement + slots), then the session reopens
    ok_start = start_engine()
    ids = track_ids() if ok_start else []
    rc, crashed = "not started", False
    if ok_start:
        try:
            # record-enabled tracks + global record, then play: a seek as the roll started cleared the capture
            # start but not the cached record status (DiskWriter::run threw bad_optional_access, exit 70)
            for t in ids[:8]:
                call("track_set_rec_enable", {"id": t, "value": True})
            call("transport_set_record_enable", {"enabled": True})
            call("transport_play")
            for t in ids[8:]:
                call("cue_record_arm", {"track_id": t, "slot": 1, "bars": 2, "start_transport": True})
            wait_transport_past(int(2.5 * BAR), timeout=20.0)
            rec = bool(must("transport_get_state").get("recording", True))
            rc, crashed = sigterm()
            check("SIGTERM while recording: exit 0, no crash", rc == 0 and not crashed and rec,
                  f"rc={rc} crashed={crashed} recording={rec}")
        except Exception as ex:
            code = proc.poll() if proc else None
            check("SIGTERM while recording: exit 0, no crash", False,
                  f"engine died while recording (exit {code}): {ex}; " + run_log()[-200:])
            if proc and proc.poll() is None:
                proc.kill()
            proc = None
    else:
        check("SIGTERM while recording: exit 0, no crash", False, "engine did not start")
    reopened = start_engine()
    detail = ""
    if reopened:
        try:
            st = must("transport_get_state")
            n_ids = len(track_ids())
            reopened = n_ids == a.tracks and "sample" in st
            detail = f"tracks={n_ids}"
        except Exception as ex:
            reopened, detail = False, str(ex)[:100]
        rc2, crashed2 = sigterm()
        reopened = reopened and rc2 == 0 and not crashed2
        detail += f" rc={rc2} crashed={crashed2}"
    else:
        detail = run_log()[-300:]
    check("... and the session reopens and quits cleanly", reopened, detail)

finally:
    if proc and proc.poll() is None:
        proc.kill()
    if not a.keep and not FAILS and not a.scratch:
        shutil.rmtree(scratch, ignore_errors=True)

print(f"\n# {len(PASSES)} passed, {len(FAILS)} failed")
sys.exit(len(FAILS))
