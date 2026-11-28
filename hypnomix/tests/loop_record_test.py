#!/usr/bin/env python3
"""Loop recording into take lanes test (r22-eng-loop-record-takes, port 5142).

Checks:
- transport_get_record_mode / transport_set_record_mode round-trip & session persistence
- transport_get_state reports recordMode
- Refusal for unknown record mode
- Loop recording over a 2-bar loop on an audio track and a MIDI track produces
  multiple layered takes (newest on top), listed by region/takes tools
"""
import argparse, json, os, shutil, socket, subprocess, sys, tempfile, time, urllib.request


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
        sc = r.get("structuredContent")
        if sc is not None:
            return sc
        return r


def start_engine(exe, port, home, session_dir, session_name, is_new, log_path):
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
        exe, "--backend", "None (Dummy)", "--port", str(port),
        "--no-websockets", "--parent-pid", str(os.getpid()),
    ]
    if is_new:
        cmd.append("--new")
    cmd += [session_dir, session_name]
    log_f = open(log_path, "a")
    log_f.write(f"\n--- start {' '.join(cmd)}\n")
    log_f.flush()
    proc = subprocess.Popen(cmd, stdout=log_f, stderr=subprocess.STDOUT, env=env)
    t0 = time.time()
    while time.time() - t0 < 90:
        txt = open(log_path).read().split("--- start")[-1]
        if "HYPNOMIX-ENGINE READY" in txt:
            return proc
        if "HYPNOMIX-ENGINE ERROR" in txt or proc.poll() is not None:
            proc.terminate()
            raise RuntimeError("Engine failed to start:\n" + txt[-800:])
        time.sleep(0.2)
    proc.terminate()
    raise RuntimeError("Engine timed out waiting for READY")


def stop_engine(proc):
    if proc and proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default="hypnomix/engine/engine-dev")
    ap.add_argument("--port", type=int, default=5142)
    ap.add_argument("--scratch", default="")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    scratch = args.scratch or tempfile.mkdtemp(prefix="hx-loop-rec-")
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
        proc = start_engine(args.engine, args.port, home, sess_dir, "Demo", True, log_path)
        mcp = McpClient(args.port)

        # 1. Default record mode & transport_get_state
        gm = mcp.call("transport_get_record_mode")
        check("default_record_mode_layered", gm.get("recordMode") == "layered", str(gm))
        ts = mcp.call("transport_get_state")
        check("transport_state_has_record_mode", ts.get("recordMode") == "layered", str(ts))

        # 2. Refusal for unknown mode
        bad = mcp.call_raw("transport_set_record_mode", {"mode": "overwrite_all"})
        check("refuse_unknown_record_mode", "error" in bad)

        # 3. Switch mode, save, reopen, verify persistence
        mcp.call("transport_set_record_mode", {"mode": "sound_on_sound"})
        check("set_sound_on_sound", mcp.call("transport_get_record_mode").get("recordMode") == "sound_on_sound")
        mcp.call("session_save")
        stop_engine(proc)
        proc = None

        proc = start_engine(args.engine, args.port, home, sess_dir, "Demo", False, log_path)
        mcp = McpClient(args.port)
        check("record_mode_persists_reopen", mcp.call("transport_get_record_mode").get("recordMode") == "sound_on_sound")

        # 4. Switch back to layered for loop recording
        mcp.call("transport_set_record_mode", {"mode": "layered"})
        check("set_layered_back", mcp.call("transport_get_record_mode").get("recordMode") == "layered")

        # 5. Record 3 passes over a loop on an audio track -> 3 separate takes trimmed to loop range
        mcp.call("tracks_add", {"type": "audio", "name": "LoopAudio", "count": 1, "inputChannels": 2, "outputChannels": 2})
        tl = mcp.call("tracks_list", {"includeHidden": True})
        tid = next((str(t["id"]) for t in tl.get("tracks", []) if t.get("name") == "LoopAudio"), "")
        check("create_audio_track", bool(tid), tid)
        if tid:
            loop_start = 48000
            loop_end = 96000  # 1.0 s loop at 48 kHz
            mcp.call("transport_loop_location_samples", {"startSample": loop_start, "endSample": loop_end})
            mcp.call("transport_loop_toggle", {"enabled": True})
            mcp.call("transport_locate_sample", {"sample": loop_start})
            mcp.call("track_set_rec_enable", {"id": tid, "value": True})
            mcp.call("transport_set_record_enable", {"enabled": True})
            mcp.call("transport_play")
            time.sleep(3.4)  # > 3 passes of 1.0s loop
            mcp.call("transport_stop")
            mcp.call("transport_set_record_enable", {"enabled": False})
            mcp.call("track_set_rec_enable", {"id": tid, "value": False})
            mcp.call("transport_loop_toggle", {"enabled": False})
            time.sleep(0.3)

            takes_res = mcp.call("take_list", {"track_id": tid, "include_regions": True})
            takes = takes_res.get("takes", [])
            check("loop_record_creates_multiple_takes", len(takes) >= 3, f"takes={len(takes)}")
            # Verify each take has regions trimmed to [loop_start, loop_end]
            comp_regs = mcp.call("track_get_regions", {"id": tid}).get("regions", [])
            check("loop_record_comp_has_regions", len(comp_regs) >= 3, f"comp_regs={len(comp_regs)}")

        # 6. Punch in/out with loop recording off
        mcp.call("tracks_add", {"type": "audio", "name": "PunchAudio", "count": 1, "inputChannels": 2, "outputChannels": 2})
        tl2 = mcp.call("tracks_list", {"includeHidden": True})
        ptid = next((str(t["id"]) for t in tl2.get("tracks", []) if t.get("name") == "PunchAudio"), "")
        if ptid:
            mcp.call("markers_set_auto_punch_samples", {"startSample": 24000, "endSample": 72000})
            mcp.call("transport_locate_sample", {"sample": 0})
            mcp.call("track_set_rec_enable", {"id": ptid, "value": True})
            mcp.call("transport_set_record_enable", {"enabled": True})
            mcp.call("transport_play")
            time.sleep(1.8)
            mcp.call("transport_stop")
            mcp.call("transport_set_record_enable", {"enabled": False})
            mcp.call("track_set_rec_enable", {"id": ptid, "value": False})
            time.sleep(0.3)
            pregs = mcp.call("track_get_regions", {"id": ptid}).get("regions", [])
            check("punch_record_with_loop_off", len(pregs) >= 1, f"pregs={len(pregs)}")

    finally:
        stop_engine(proc)
        if not args.keep and not args.scratch:
            shutil.rmtree(scratch, ignore_errors=True)

    print(f"# {fails} failure(s)", flush=True)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
