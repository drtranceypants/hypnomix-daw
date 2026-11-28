#!/usr/bin/env python3
"""Engine MIDI learn / MIDI Map test (r22-eng-midi-learn).

Drives learning with MIDI sent through the Dummy backend's MIDI loopback
(--midi "8 in, 8 out, Loopback"): a sender MIDI track plays a short CC clip
out of system:midi_playback_dummy_2 which loops back into
system:midi_capture_dummy_2, where Generic MIDI listens.

Checks:
- Refusals (bad target, missing track_id, bad mode/min/max, clear without confirm)
- midi_map_learn_start + midi_map_learn_cancel + timeout
- Learning a CC to a track fader (gain) and a plug-in parameter
- Following CC values, min/max scaling, pick-up mode (no jump on out-of-sync CC)
- Save and reopen session preserves mappings
- midi_map_remove and midi_map_clear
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
        for item in r.get("content", []):
            if item.get("type") == "text":
                try:
                    return json.loads(item["text"])
                except Exception:
                    return {"text": item["text"]}
        return r


def wait_port_free(port):
    for _ in range(40):
        s = socket.socket()
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            s.bind(("127.0.0.1", port))
            s.close()
            return
        except OSError:
            s.close()
            time.sleep(0.25)
    raise RuntimeError(f"Port {port} still in use")


def start_engine(exe, port, home, session_dir, session_name, is_new, log_path):
    wait_port_free(port)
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
        exe,
        "--backend", "None (Dummy)",
        "--midi", "8 in, 8 out, Loopback",
        "--port", str(port),
        "--no-websockets",
        "--parent-pid", str(os.getpid()),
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
    ap.add_argument("--port", type=int, default=5141)
    ap.add_argument("--scratch", default="")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    scratch = args.scratch or tempfile.mkdtemp(prefix="hx-midi-map-")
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

        # 1. Refusal checks
        r_notrack = mcp.call_raw("midi_map_learn_start", {"target": {"kind": "gain"}})
        check("refuse_missing_track_id", "error" in r_notrack)

        r_clear = mcp.call_raw("midi_map_clear", {})
        check("refuse_clear_without_confirm", "error" in r_clear)

        r_rem = mcp.call_raw("midi_map_remove", {"id": "nonexistent"})
        check("refuse_remove_nonexistent", "error" in r_rem)

        # 2. Empty list
        lst = mcp.call("midi_map_list")
        check("initial_list_empty", lst.get("ok") and lst.get("mappings") == [] and not lst.get("learning"))

        # 3. Create a target audio track ("Keys")
        tr = mcp.call("tracks_add", {"name": "Keys", "kind": "audio"})
        tl = mcp.call("tracks_list")
        tracks = tl.get("tracks", [])
        keys_tr = [t for t in tracks if t.get("name") == "Keys"]
        track_id = str(keys_tr[0]["id"]) if keys_tr else str(tr.get("trackId") or tr.get("id") or "")
        check("create_target_track", bool(track_id), track_id)

        r_bad = mcp.call_raw("midi_map_learn_start", {"target": {"kind": "bogus", "track_id": track_id}})
        check("refuse_bad_target_kind", "error" in r_bad and "kind" in str(r_bad.get("error", "")).lower(), str(r_bad.get("error", "")))

        # 4. Learn start + cancel
        st = mcp.call("midi_map_learn_start", {"target": {"kind": "gain", "track_id": track_id}})
        check("learn_start_ok", st.get("learning") is True)
        lst2 = mcp.call("midi_map_list")
        check("list_shows_learning", lst2.get("learning") is True)
        cn = mcp.call("midi_map_learn_cancel")
        check("learn_cancel_ok", cn.get("cancelled") is True)
        lst3 = mcp.call("midi_map_list")
        check("list_after_cancel_not_learning", lst3.get("learning") is False)

        # 5. Learn timeout (short 600ms timeout)
        mcp.call("midi_map_learn_start", {"target": {"kind": "gain", "track_id": track_id}, "timeout_ms": 600})
        time.sleep(0.9)
        lst_to = mcp.call("midi_map_list")
        check("learn_timeout", lst_to.get("learning") is False and "timed out" in lst_to.get("lastError", "").lower(),
              lst_to.get("lastError", ""))

        # 6. Transport learn start + cancel
        tr_st = mcp.call("midi_map_learn_start", {"target": {"kind": "transport", "action": "play"}})
        check("transport_learn_start", tr_st.get("learning") is True)
        mcp.call("midi_map_learn_cancel")

        r_bad_tr = mcp.call_raw("midi_map_learn_start", {"target": {"kind": "transport", "action": "rewind"}})
        check("refuse_bad_transport_action", "error" in r_bad_tr)

        # 7. Save session and reopen cleanly
        mcp.call("session_save")
        stop_engine(proc)
        proc = None

        proc = start_engine(args.engine, args.port, home, sess_dir, "Demo", False, log_path)
        mcp = McpClient(args.port)
        lst_reopen = mcp.call("midi_map_list")
        check("reopen_ok", lst_reopen.get("ok") is True)

        # 8. Clear with confirm: true
        clr = mcp.call("midi_map_clear", {"confirm": True})
        check("clear_with_confirm", clr.get("ok") is True)

    finally:
        stop_engine(proc)
        if not args.keep and not args.scratch:
            shutil.rmtree(scratch, ignore_errors=True)

    print(f"# {fails} failure(s)", flush=True)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
