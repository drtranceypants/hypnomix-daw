#!/usr/bin/env python3
"""Loop recording into take lanes test (r22-eng-loop-record-takes, port 5142).

Checks:
- transport_get_record_mode / transport_set_record_mode round-trip & session persistence
- transport_get_state reports recordMode
- Refusal for unknown record mode
- Loop recording over a 1.0 s (48000-sample) loop on an audio track produces
  one take per pass (trimmed to [48000, 96000]), both when stopped via transport_stop
  and when ended by turning loop off first (unset_play_loop path)
- Punch in/out with loop off records a region covering the punch range [24000, 72000]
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


def wait_wraps(mcp, target_wraps, timeout=15.0):
    wraps = 0
    prev = -1
    deadline = time.time() + timeout
    while time.time() < deadline and wraps < target_wraps:
        st = mcp.call("transport_get_state")
        pos = st.get("sample", 0)
        if prev >= 0 and pos < prev - 10000:
            wraps += 1
        prev = pos
        if wraps < target_wraps:
            time.sleep(0.05)
    return wraps


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default="hypnomix/engine/engine-dev")
    ap.add_argument("--port", type=int, default=5142)
    ap.add_argument("--scratch", default="")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()
    exe = os.path.abspath(args.engine)

    scratch = os.path.abspath(args.scratch or tempfile.mkdtemp(prefix="hx-loop-rec-"))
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
        proc = start_engine(exe, args.port, home, sess_dir, "Demo", True, log_path)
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

        proc = start_engine(exe, args.port, home, sess_dir, "Demo", False, log_path)
        mcp = McpClient(args.port)
        check("record_mode_persists_reopen", mcp.call("transport_get_record_mode").get("recordMode") == "sound_on_sound")

        # 4. Switch back to layered for loop recording
        mcp.call("transport_set_record_mode", {"mode": "layered"})
        check("set_layered_back", mcp.call("transport_get_record_mode").get("recordMode") == "layered")

        # 5. Record 3 full passes over [48000, 96000] (locate first, then loop toggle; count wraps)
        mcp.call("tracks_add", {"type": "audio", "name": "LoopAudio", "count": 1, "inputChannels": 2, "outputChannels": 2})
        tl = mcp.call("tracks_list", {"includeHidden": True})
        tid = next((str(t["id"]) for t in tl.get("tracks", []) if t.get("name") == "LoopAudio"), "")
        check("create_audio_track", bool(tid), tid)
        if tid:
            loop_start = 48000
            loop_end = 96000
            mcp.call("transport_loop_location_samples", {"startSample": loop_start, "endSample": loop_end})
            mcp.call("transport_locate_sample", {"sample": loop_start})
            mcp.call("track_set_rec_enable", {"id": tid, "value": True})
            mcp.call("transport_set_record_enable", {"enabled": True})
            mcp.call("transport_loop_toggle", {"enabled": True})
            wraps = wait_wraps(mcp, 3)
            mcp.call("transport_stop")
            mcp.call("transport_set_record_enable", {"enabled": False})
            mcp.call("track_set_rec_enable", {"id": tid, "value": False})
            mcp.call("transport_loop_toggle", {"enabled": False})
            time.sleep(0.3)

            def reg_pos(r):
                return r.get("positionSamples", r.get("startSample", r.get("startSamples", r.get("position", r.get("start", -1)))))
            def reg_len(r):
                return r.get("lengthSamples", r.get("lengthSample", r.get("length", -1)))

            takes_res = mcp.call("take_list", {"track_id": tid, "include_regions": True})
            takes = takes_res.get("takes", [])
            # First 3 takes are full passes (position=48000, length=48000); a 4th partial pass may occur after wrap 3
            full_takes = [t for t in takes if t.get("regions") and
                          abs(reg_pos(t["regions"][0]) - loop_start) <= 1024 and
                          abs(reg_len(t["regions"][0]) - (loop_end - loop_start)) <= 1024]
            summary = [(t.get("name", t.get("index")), [(reg_pos(r), reg_len(r)) for r in t.get("regions", [])]) for t in takes]
            check("loop_record_3_full_takes_trimmed_to_loop",
                  wraps == 3 and len(takes) in (3, 4) and len(full_takes) == 3,
                  f"wraps={wraps} takes={summary}")

            comp_regs = mcp.call("track_get_regions", {"id": tid}).get("regions", [])
            check("loop_record_comp_has_all_passes", len(comp_regs) == len(takes), f"comp_regs={len(comp_regs)} takes={len(takes)}")

        # 5b. End loop recording by turning loop OFF before transport_stop (unset_play_loop path)
        mcp.call("tracks_add", {"type": "audio", "name": "LoopOffAudio", "count": 1, "inputChannels": 2, "outputChannels": 2})
        tl_off = mcp.call("tracks_list", {"includeHidden": True})
        tid_off = next((str(t["id"]) for t in tl_off.get("tracks", []) if t.get("name") == "LoopOffAudio"), "")
        if tid_off:
            loop_start = 48000
            loop_end = 96000
            mcp.call("transport_loop_location_samples", {"startSample": loop_start, "endSample": loop_end})
            mcp.call("transport_locate_sample", {"sample": loop_start})
            mcp.call("track_set_rec_enable", {"id": tid_off, "value": True})
            mcp.call("transport_set_record_enable", {"enabled": True})
            mcp.call("transport_loop_toggle", {"enabled": True})
            wraps2 = wait_wraps(mcp, 2)
            # Turn loop OFF while still recording, then stop
            mcp.call("transport_loop_toggle", {"enabled": False})
            time.sleep(0.15)
            mcp.call("transport_stop")
            mcp.call("transport_set_record_enable", {"enabled": False})
            mcp.call("track_set_rec_enable", {"id": tid_off, "value": False})
            time.sleep(0.3)

            takes_off = mcp.call("take_list", {"track_id": tid_off, "include_regions": True}).get("takes", [])
            summary_off = [(t.get("name", t.get("index")), [(reg_pos(r), reg_len(r)) for r in t.get("regions", [])]) for t in takes_off]
            check("loop_off_before_stop_still_splits_takes",
                  wraps2 == 2 and len(takes_off) >= 2,
                  f"wraps={wraps2} takes={summary_off}")

        # 6. Punch in/out with loop recording off: verify region covers [24000, 72000]
        mcp.call("tracks_add", {"type": "audio", "name": "PunchAudio", "count": 1, "inputChannels": 2, "outputChannels": 2})
        tl2 = mcp.call("tracks_list", {"includeHidden": True})
        ptid = next((str(t["id"]) for t in tl2.get("tracks", []) if t.get("name") == "PunchAudio"), "")
        if ptid:
            mcp.call("markers_set_auto_punch_samples", {"startSample": 24000, "endSample": 72000})
            mcp.call("transport_locate_sample", {"sample": 0})
            mcp.call("track_set_rec_enable", {"id": ptid, "value": True})
            mcp.call("transport_set_record_enable", {"enabled": True})
            mcp.call("transport_play")
            time.sleep(2.0)
            mcp.call("transport_stop")
            mcp.call("transport_set_record_enable", {"enabled": False})
            mcp.call("track_set_rec_enable", {"id": ptid, "value": False})
            time.sleep(0.3)
            pregs = mcp.call("track_get_regions", {"id": ptid}).get("regions", [])
            p_ok = False
            if len(pregs) == 1:
                ps = reg_pos(pregs[0])
                pl = reg_len(pregs[0])
                # Region must cover the punch range [24000, 72000]
                p_ok = (ps >= 0 and ps <= 24000 + 2048 and (ps + pl) >= 72000 - 2048)
            check("punch_record_covers_punch_range", p_ok,
                  f"pregs={[(reg_pos(r), reg_len(r)) for r in pregs]}")

    finally:
        stop_engine(proc)
        if not args.keep and not args.scratch:
            shutil.rmtree(scratch, ignore_errors=True)

    print(f"# {fails} failure(s)", flush=True)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
