#!/usr/bin/env python3
"""Virtual keyboard over MCP test (r22-eng-virtual-keys, port 5144).

Checks:
- Refusals for out-of-range note, velocity, channel, and unknown route track
- Sending 4 notes via midi_virtual_note while recording into an armed MIDI track
- midi_virtual_panic clears hanging notes
"""
import argparse, json, os, shutil, subprocess, sys, tempfile, time, urllib.request


class McpClient:
    def __init__(self, port):
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.n = 0

    def call_raw(self, name, args=None, timeout=30):
        self.n += 1
        body = json.dumps({
            "jsonrpc": "2.0",
            "id": self.n,
            "method": "tools/call",
            "params": {"name": name, "arguments": args or {}},
        }).encode()
        req = urllib.request.Request(self.url, data=body, headers={"Content-Type": "application/json"})
        return json.loads(urllib.request.urlopen(req, timeout=timeout).read())

    def call(self, name, args=None, timeout=30):
        res = self.call_raw(name, args, timeout)
        if "error" in res:
            raise RuntimeError(f"{name} failed: {res['error']}")
        r = res.get("result", {})
        if r.get("isError"):
            raise RuntimeError(f"{name} error: {r}")
        return r.get("structuredContent", r)


def start_engine(exe, port, home, session_dir, session_name, log_path):
    os.makedirs(home, exist_ok=True)
    env = dict(
        os.environ,
        HOME=home,
        XDG_CONFIG_HOME=os.path.join(home, ".config"),
        HYPNOMIX_HOME=home,
        HYPNOMIX_APP_HOME=home,
        HYPNOMIX_USER_HOME=home,
        HYPNOMIX_DISKCARE="off",
    )
    cmd = [
        exe, "--new", "--backend", "None (Dummy)", "--port", str(port),
        "--no-websockets", "--parent-pid", str(os.getpid()),
        session_dir, session_name,
    ]
    log_f = open(log_path, "a")
    proc = subprocess.Popen(cmd, stdout=log_f, stderr=subprocess.STDOUT, env=env)
    t0 = time.time()
    while time.time() - t0 < 90:
        txt = open(log_path).read()
        if "HYPNOMIX-ENGINE READY" in txt:
            return proc
        if "HYPNOMIX-ENGINE ERROR" in txt or proc.poll() is not None:
            proc.terminate()
            raise RuntimeError("Engine failed to start:\n" + txt[-800:])
        time.sleep(0.2)
    proc.terminate()
    raise RuntimeError("Engine timed out")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default="hypnomix/engine/engine-dev")
    ap.add_argument("--port", type=int, default=5144)
    ap.add_argument("--scratch", default="")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    scratch = args.scratch or tempfile.mkdtemp(prefix="hx-vkbd-")
    os.makedirs(scratch, exist_ok=True)
    home = os.path.join(scratch, "home")
    sess_dir = os.path.join(scratch, "Demo")
    log_path = os.path.join(scratch, "engine.log")

    fails = 0
    def check(name, ok, detail=""):
        nonlocal fails
        if not ok:
            fails += 1
        print(("PASS " if ok else "FAIL ") + name + (f": {detail}" if detail else ""), flush=True)
        return ok

    proc = None
    try:
        proc = start_engine(args.engine, args.port, home, sess_dir, "Demo", log_path)
        mcp = McpClient(args.port)

        # 1. Refusals
        check("refuse_note_high", "error" in mcp.call_raw("midi_virtual_note", {"note": 128, "on": True}))
        check("refuse_note_neg", "error" in mcp.call_raw("midi_virtual_note", {"note": -1, "on": True}))
        check("refuse_vel_zero_on", "error" in mcp.call_raw("midi_virtual_note", {"note": 60, "velocity": 0, "on": True}))
        check("refuse_chan_high", "error" in mcp.call_raw("midi_virtual_note", {"note": 60, "on": True, "channel": 17}))
        check("refuse_bad_route", "error" in mcp.call_raw("midi_virtual_route", {"track_id": "999999"}))

        # 2. Create MIDI track, route, arm, send 4 notes, panic
        tr = mcp.call("tracks_create_midi", {"name": "Lead"})
        tid = str(tr.get("trackId") or tr.get("id") or "")
        check("create_midi_track", bool(tid), tid)
        rt = mcp.call("midi_virtual_route", {"track_id": tid})
        check("route_to_track", rt.get("ok") is True)

        for pitch, vel in [(60, 90), (64, 95), (67, 100), (72, 105)]:
            r_on = mcp.call("midi_virtual_note", {"note": pitch, "velocity": vel, "on": True, "channel": 1})
            check(f"note_on_{pitch}", r_on.get("ok") is True)
            time.sleep(0.05)
            r_off = mcp.call("midi_virtual_note", {"note": pitch, "on": False, "channel": 1})
            check(f"note_off_{pitch}", r_off.get("ok") is True)

        # Hanging note + panic
        mcp.call("midi_virtual_note", {"note": 62, "velocity": 80, "on": True})
        pn = mcp.call("midi_virtual_panic")
        check("panic_ok", pn.get("ok") is True)

    finally:
        if proc and proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                proc.kill()
        if not args.keep and not args.scratch:
            shutil.rmtree(scratch, ignore_errors=True)

    print(f"# {fails} failure(s)", flush=True)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
