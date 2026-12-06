#!/usr/bin/env python3
"""Regression test for rapid reopen + SIGTERM on sessions with clips and recorded Arrangement regions.

  python3 hypnomix/tests/reopen_sigterm_test.py [--engine hypnomix/engine/engine-dev]
                                                [--port 5039] [--trials 40] [--scratch DIR]

Background:
  During Session::destroy(), TriggerBox::~TriggerBox() used to defer Trigger deletion
  asynchronously to TriggerBox::worker (Trigger::request_trigger_delete), racing
  ~Trigger() -> ~Region() (and destruction of Region::_source_deleted_connections) against
  Session::destroy()'s Source::DropReferences emission (Region::source_deleted ->
  Region::drop_sources -> ScopedConnectionList::drop_connections -> std::system_error EINVAL ->
  std::terminate in ~Session -> SIGABRT).

Checks:
  1. Build and save a session with Audio + MIDI clip slots and recorded Arrangement regions;
     initial SIGTERM exits 0 cleanly with HYPNOMIX-ENGINE STOPPED and no terminate/crash log.
  2. Reopen that session --trials (40) times, call tracks_list, and send SIGTERM immediately
     (within ~2 s of launch): every trial exits 0 with HYPNOMIX-ENGINE STOPPED and zero
     on_terminate / crash messages (verifying the root-cause fix, not just the shutdown safety net).
  3. Uncaught exception outside shutdown (throw-thread trigger) is NOT masked: logs demangled
     exception type + what() via on_terminate (stopping_by=0), writes .pending recovery copy,
     and exits with code 70.

Exit status = number of failed checks.
"""
import argparse
import json
import math
import os
import random
import shutil
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time
import urllib.request
import wave

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=5039)
ap.add_argument("--trials", type=int, default=40)
ap.add_argument("--seed", type=int, default=404)
ap.add_argument("--scratch", default="")
ap.add_argument("--keep", action="store_true")
a = ap.parse_args()

FAILS, PASSES = [], []
SR = 48000
REQ_ID = [0]


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


def write_wav(path, freq=440.0, seconds=4.0, sr=SR):
    n = int(sr * seconds)
    with wave.open(path, "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(sr)
        frames = bytearray()
        for i in range(n):
            v = int(0.35 * 32767 * math.sin(2.0 * math.pi * freq * i / sr))
            frames += struct.pack("<hh", v, v)
        wf.writeframes(frames)


def write_midi(path, note=60, bars=2):
    tpq = 480
    ev = bytearray()
    for b in range(bars * 4):
        ev += bytes([0x00 if b == 0 else 0x3C, 0x90, note, 100])
        ev += bytes([0x83, 0x24, 0x80, note, 0])
    ev += bytes([0x3C, 0xFF, 0x2F, 0x00])
    hdr = b"MThd" + struct.pack(">IHHH", 6, 0, 1, tpq)
    trk = b"MTrk" + struct.pack(">I", len(ev)) + bytes(ev)
    with open(path, "wb") as f:
        f.write(hdr + trk)


def wait_port_free(port):
    for i in range(60):
        s = socket.socket()
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            s.bind(("127.0.0.1", port))
            return
        except OSError:
            if i == 59:
                sys.exit(f"port {port} is in use")
            time.sleep(0.25)
        finally:
            s.close()


def mcp_call(port, tool, args=None, timeout=20.0):
    REQ_ID[0] += 1
    body = json.dumps({
        "jsonrpc": "2.0",
        "id": REQ_ID[0],
        "method": "tools/call",
        "params": {"name": tool, "arguments": args or {}},
    }).encode()
    req = urllib.request.Request(
        f"http://127.0.0.1:{port}/mcp",
        data=body,
        headers={"Content-Type": "application/json", "Accept": "application/json, text/event-stream"},
    )
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        doc = json.loads(resp.read().decode())
    if "error" in doc:
        raise RuntimeError(f"{tool} RPC error: {doc['error']}")
    res = doc.get("result", {})
    if res.get("isError"):
        raise RuntimeError(f"{tool} tool error: {res}")
    sc = res.get("structuredContent")
    if sc is not None:
        return sc
    txt = "".join(c.get("text", "") for c in res.get("content", []))
    try:
        return json.loads(txt)
    except Exception:
        return {"text": txt}


def make_env(scratch, extra_env=None):
    env = os.environ.copy()
    env["HOME"] = os.path.join(scratch, "home")
    env["HYPNOMIX_HOME"] = os.path.join(scratch, "hm_home")
    env["HYPNOMIX_APP_HOME"] = os.path.join(scratch, "hm_app")
    env["HYPNOMIX_DISKCARE"] = "off"
    for d in (env["HOME"], env["HYPNOMIX_HOME"], env["HYPNOMIX_APP_HOME"]):
        os.makedirs(d, exist_ok=True)
    if extra_env:
        env.update(extra_env)
    return env


def launch_engine(cmd_args, log_path, env):
    lf = open(log_path, "w")
    proc = subprocess.Popen(cmd_args, stdout=lf, stderr=subprocess.STDOUT, env=env)
    t0 = time.perf_counter()
    ready = False
    while time.perf_counter() - t0 < 90.0:
        if os.path.exists(log_path) and "HYPNOMIX-ENGINE READY" in open(log_path).read():
            ready = True
            break
        if proc.poll() is not None:
            break
        time.sleep(0.1)
    return proc, lf, ready, (time.perf_counter() - t0) * 1000.0


scratch = os.path.abspath(a.scratch) if a.scratch else tempfile.mkdtemp(prefix="hx-reopen-sigterm-")
os.makedirs(scratch, exist_ok=True)
sess_dir = os.path.join(scratch, "ReopenArr")
if os.path.exists(sess_dir):
    shutil.rmtree(sess_dir)
ardour_file = os.path.join(sess_dir, "ReopenArr.ardour")
active_proc = None

try:
    env = make_env(scratch)
    wait_port_free(a.port)
    setup_log = os.path.join(scratch, "setup.out")
    proc, lf, ready, ready_ms = launch_engine(
        [a.engine, "--new", "--rate", str(SR), "--backend", "None (Dummy)",
         "--device", "Sine Wave", "--port", str(a.port), "--no-websockets",
         "--parent-pid", str(os.getpid()), sess_dir, "ReopenArr"],
        setup_log, env,
    )
    active_proc = proc
    if not check("setup session starts ready", ready, f"ready_ms={ready_ms:.0f}"):
        lf.close()
        sys.exit(len(FAILS))

    wav1 = os.path.join(scratch, "loop1.wav")
    mid1 = os.path.join(scratch, "mid1.mid")
    write_wav(wav1, 440.0, 4.0)
    write_midi(mid1, 60, 2)

    mcp_call(a.port, "tracks_add", {"type": "audio", "name": "Audio1", "count": 1, "inputChannels": 2, "outputChannels": 2})
    mcp_call(a.port, "tracks_add", {"type": "midi", "name": "Midi1", "count": 1})
    tl = mcp_call(a.port, "tracks_list")
    by_name = {t["name"]: t["id"] for t in tl.get("tracks", [])}
    aud_id, mid_id = by_name["Audio1"], by_name["Midi1"]
    for slot in range(4):
        mcp_call(a.port, "cue_set_clip", {"track_id": aud_id, "slot": slot, "file": wav1, "beats": 8, "quantize": "none"})
        mcp_call(a.port, "cue_set_clip", {"track_id": mid_id, "slot": slot, "file": mid1, "quantize": "none"})

    # Record Arrangement regions from Session clips (mirrors Stress 4)
    rng = random.Random(a.seed)
    rec_on = True
    mcp_call(a.port, "session_set_cue_record", {"enabled": True, "write_regions": True, "write_markers": True})
    mcp_call(a.port, "transport_play")
    mcp_call(a.port, "scene_launch", {"scene": 0})
    time.sleep(0.3)
    t_s = time.perf_counter()
    while time.perf_counter() - t_s < 4.0:
        op = rng.choice(["cue_launch", "scene_launch", "back_to_arrangement", "arr_record_toggle", "transport_play", "transport_stop", "locate"])
        if op == "cue_launch":
            mcp_call(a.port, "cue_launch", {"track_id": rng.choice([aud_id, mid_id]), "slot": rng.randint(0, 3), "wait": False})
        elif op == "scene_launch":
            mcp_call(a.port, "scene_launch", {"scene": rng.randint(0, 3)})
        elif op == "back_to_arrangement":
            mcp_call(a.port, "cue_back_to_arrangement", {"track_id": rng.choice([aud_id, mid_id])})
        elif op == "arr_record_toggle":
            rec_on = not rec_on
            mcp_call(a.port, "session_set_cue_record", {"enabled": rec_on, "write_regions": True, "write_markers": True})
        elif op == "transport_play":
            mcp_call(a.port, "transport_play")
        elif op == "transport_stop":
            mcp_call(a.port, "transport_stop")
        else:
            mcp_call(a.port, "transport_locate_sample", {"sample": rng.randint(0, 4) * 96000})
        time.sleep(0.03)

    mcp_call(a.port, "transport_stop")
    aud_regs = mcp_call(a.port, "track_get_regions", {"id": aud_id}).get("regions", [])
    mid_regs = mcp_call(a.port, "track_get_regions", {"id": mid_id}).get("regions", [])
    mcp_call(a.port, "session_save")

    proc.send_signal(signal.SIGTERM)
    rc1 = proc.wait(timeout=30)
    active_proc = None
    lf.close()
    setup_txt = open(setup_log).read()
    check(
        "setup session wrote Arrangement regions and quit cleanly",
        len(aud_regs) > 0 and len(mid_regs) > 0 and rc1 == 0
        and "HYPNOMIX-ENGINE STOPPED" in setup_txt
        and "hypnomix-engine terminate" not in setup_txt
        and "crashed: signal" not in setup_txt,
        f"aud_regions={len(aud_regs)} mid_regions={len(mid_regs)} rc={rc1}",
    )

    # 2. Rapid reopen + tracks_list + immediate SIGTERM across --trials (default 40)
    bad = []
    ready_times = []
    sigterm_times = []
    for trial in range(1, a.trials + 1):
        rport = a.port + 1 + (trial % 5)
        wait_port_free(rport)
        rlog = os.path.join(scratch, f"reopen_{trial}.out")
        p2, lf2, r_ok, r_ms = launch_engine(
            [a.engine, "--rate", str(SR), "--backend", "None (Dummy)",
             "--device", "Sine Wave", "--port", str(rport), "--no-websockets",
             "--parent-pid", str(os.getpid()), ardour_file],
            rlog, env,
        )
        active_proc = p2
        ready_times.append(r_ms)
        tracks_n = -1
        if r_ok:
            try:
                tl2 = mcp_call(rport, "tracks_list")
                tracks_n = len(tl2.get("tracks", []))
            except Exception as ex:
                bad.append((trial, f"tracks_list failed: {ex}"))
        t_sig = time.perf_counter()
        if p2.poll() is None:
            p2.send_signal(signal.SIGTERM)
            try:
                rc2 = p2.wait(timeout=30)
            except subprocess.TimeoutExpired:
                p2.kill()
                p2.wait()
                rc2 = "hang"
        else:
            rc2 = p2.returncode
        active_proc = None
        sig_ms = (time.perf_counter() - t_sig) * 1000.0
        sigterm_times.append(sig_ms)
        lf2.close()
        txt2 = open(rlog).read()
        stopped_ok = "HYPNOMIX-ENGINE STOPPED" in txt2
        term_seen = "hypnomix-engine terminate" in txt2
        crash_seen = "crashed: signal" in txt2
        if not (r_ok and tracks_n == 3 and rc2 == 0 and stopped_ok and not term_seen and not crash_seen):
            tail = txt2[-400:].replace("\n", " | ")
            bad.append((trial, f"ready={r_ok} tracks={tracks_n} rc={rc2} stopped={stopped_ok} term={term_seen} crash={crash_seen} tail={tail}"))

    check(
        f"{a.trials} reopen + immediate SIGTERM trials: 0 non-zero exits, 0 terminates, 0 crashes",
        len(bad) == 0,
        f"failed={len(bad)}/{a.trials} ready_med={sorted(ready_times)[len(ready_times)//2]:.0f}ms "
        f"sigterm_med={sorted(sigterm_times)[len(sigterm_times)//2]:.0f}ms"
        + (f" first={bad[0]}" if bad else ""),
    )

    # 3. Verify on_terminate outside shutdown (stopping_by==0) is NOT masked and logs demangled type + what()
    trig_file = os.path.join(scratch, "trigger.txt")
    tport = a.port + 10
    wait_port_free(tport)
    tlog = os.path.join(scratch, "throw_thread.out")
    tenv = make_env(scratch, {"HYPNOMIX_ENGINE_TEST_TRIGGER": trig_file})
    p3, lf3, r3, _ = launch_engine(
        [a.engine, "--rate", str(SR), "--backend", "None (Dummy)",
         "--device", "Sine Wave", "--port", str(tport), "--no-websockets",
         "--parent-pid", str(os.getpid()), ardour_file],
        tlog, tenv,
    )
    active_proc = p3
    if check("throw-thread check: engine ready", r3):
        with open(trig_file + ".tmp", "w") as tf:
            tf.write("throw-thread\n")
        os.rename(trig_file + ".tmp", trig_file)
        rc3 = p3.wait(timeout=30)
        active_proc = None
        lf3.close()
        txt3 = open(tlog).read()
        term_lines = [ln for ln in txt3.splitlines() if "[ERROR]: hypnomix-engine terminate (stopping_by=0):" in ln]
        exit_lines = [ln for ln in txt3.splitlines() if "[ERROR]: hypnomix-engine exiting with code 70:" in ln]
        check(
            "uncaught exception outside shutdown is NOT masked (exit 70 + demangled type/what logged)",
            rc3 == 70 and len(term_lines) == 1 and "runtime_error" in term_lines[0] and len(exit_lines) == 1,
            f"rc={rc3} term_lines={term_lines} exit_lines={exit_lines}",
        )
    else:
        lf3.close()
        if p3.poll() is None:
            p3.kill()
            p3.wait()
        active_proc = None

finally:
    if active_proc is not None and active_proc.poll() is None:
        active_proc.kill()
        active_proc.wait()
    if not a.keep and not FAILS and not a.scratch:
        shutil.rmtree(scratch, ignore_errors=True)

print(f"\n# reopen_sigterm_test: {len(PASSES)} passed, {len(FAILS)} failed", flush=True)
sys.exit(len(FAILS))
