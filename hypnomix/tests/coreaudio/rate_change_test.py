#!/usr/bin/env python3
"""Another program changes the sound device's sample rate while a session is open: the engine takes its rate back
and keeps running (Ardour halts with "Sample Rate Changed").

    rate_change_test.py --engine hypnomix/engine/engine-dev --device "NAME" [--port 4951] [--scratch DIR]

Not part of run_all.sh: it uses a real CoreAudio device and changes its rate, so name a device nothing else is using
(a virtual loopback device is ideal). The device's rate is put back at the end. Needs a C compiler (set_rate.c)."""
import argparse, json, os, signal, subprocess, sys, tempfile, time, urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
ok = bad = 0


def check(name, cond, detail=""):
    global ok, bad
    ok, bad = ok + bool(cond), bad + (not cond)
    print(("ok   " if cond else "FAIL ") + name + (f"  ({detail})" if detail and not cond else ""))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", required=True)
    ap.add_argument("--device", required=True)
    ap.add_argument("--port", type=int, default=4951)
    ap.add_argument("--scratch")
    a = ap.parse_args()
    scratch = Path(a.scratch or tempfile.mkdtemp())
    scratch.mkdir(parents=True, exist_ok=True)
    tool = scratch / "set_rate"
    subprocess.run(["cc", str(HERE / "set_rate.c"), "-framework", "CoreAudio", "-framework", "CoreFoundation", "-o", str(tool)], check=True)

    def rate(new=None):
        r = subprocess.run([str(tool), a.device] + ([str(new)] if new else []), capture_output=True, text=True)
        return int(r.stdout.strip() or 0)

    before = rate()
    if not before:
        print(f"no device named {a.device}"); return 2
    ours, theirs = (44100, 48000)
    out = open(scratch / "engine.out", "w"); err = open(scratch / "engine.err", "w")
    p = subprocess.Popen([a.engine, "--new", "--rate", str(ours), "--output-device", a.device, "--port", str(a.port),
                          "--no-websockets", str(scratch / "RateSession"), "Rate"], stdout=out, stderr=err, start_new_session=True)
    try:
        for _ in range(240):
            if "HYPNOMIX-ENGINE READY" in (scratch / "engine.out").read_text() or p.poll() is not None:
                break
            time.sleep(0.5)
        check("the engine starts on the device", p.poll() is None and "READY" in (scratch / "engine.out").read_text(), (scratch / "engine.out").read_text()[-300:])
        check("the device is on the session's rate", rate() == ours, str(rate()))

        def alive():
            if p.poll() is not None:
                return False
            body = json.dumps({"jsonrpc": "2.0", "id": 1, "method": "tools/list"}).encode()
            try:
                with urllib.request.urlopen(urllib.request.Request(f"http://127.0.0.1:{a.port}/mcp", body, {"Content-Type": "application/json"}), timeout=10) as r:
                    return b"tools" in r.read()
            except OSError:
                return False

        for i in (1, 2):
            rate(theirs)
            time.sleep(4)
            check(f"change {i}: the engine put the device back on {ours} Hz", rate() == ours, str(rate()))
            check(f"change {i}: the engine still runs and answers", alive())
            time.sleep(11)                      # outside the 10 s window, so the next change counts afresh
        check("the engine said what it did", "setting it back" in (scratch / "engine.err").read_text())
        check("it did not halt", "HYPNOMIX-ENGINE STOPPED" not in (scratch / "engine.out").read_text())
    finally:
        if p.poll() is None:
            os.killpg(p.pid, signal.SIGTERM)
            try: p.wait(30)
            except subprocess.TimeoutExpired: os.killpg(p.pid, signal.SIGKILL)
        rate(before)
    print(f"# {ok} passed, {bad} failed; logs in {scratch}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
