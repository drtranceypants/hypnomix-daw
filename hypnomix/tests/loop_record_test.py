#!/usr/bin/env python3
"""Loop recording into take lanes test (r22-eng-loop-record-takes, port 5142).

Checks:
- transport_get_record_mode / transport_set_record_mode round-trip & session persistence
- transport_get_state reports recordMode, punchIn, punchOut
- Refusal for unknown record mode
- Loop recording over a 1.0 s (48000-sample) loop on BOTH an audio track AND a MIDI track
  produces exact 3 takes at [48000, 96000] (partial final pass < 50% dropped), newest active
- Single session_undo removes all take playlists and clears the comp
- Turning loop off before stop (unset_play_loop path) after 2 wraps produces exact 2 takes
- Non-loop multi-punch with loop range set (loop OFF) is NOT treated as loop capture
- Real auto-punch (transport_set_punch + markers_set_auto_punch_samples) records exact [24000, 72000]
- non_layered mode replaces underlying region instead of stacking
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
        exe, "--backend", "None (Dummy)", "--midi", "8 in, 8 out, Loopback",
        "--port", str(port), "--no-websockets", "--parent-pid", str(os.getpid()),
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


def reg_pos(r):
    return r.get("positionSamples", r.get("startSample", r.get("startSamples", r.get("position", r.get("start", -1)))))


def reg_len(r):
    return r.get("lengthSamples", r.get("lengthSample", r.get("length", -1)))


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
        check("transport_state_has_punch_flags", ts.get("punchIn") is False and ts.get("punchOut") is False, str(ts))

        # 2. Refusal for unknown mode
        bad = mcp.call_raw("transport_set_record_mode", {"mode": "overwrite_all"})
        check("refuse_unknown_record_mode", "error" in bad)

        # 3. Switch mode, create MidiSrc for MIDI loopback test, save, wire MidiSrc->loopback, reopen, verify persistence
        mcp.call("transport_set_record_mode", {"mode": "sound_on_sound"})
        check("set_sound_on_sound", mcp.call("transport_get_record_mode").get("recordMode") == "sound_on_sound")
        mcp.call("tracks_add", {"type": "midi", "name": "MidiSrc", "count": 1})
        mcp.call("tracks_add", {"type": "midi", "name": "LoopMidi", "count": 1})
        tl_m = mcp.call("tracks_list", {"includeHidden": True})
        msrc_id = next((str(t["id"]) for t in tl_m.get("tracks", []) if t.get("name") == "MidiSrc"), "")
        mid = next((str(t["id"]) for t in tl_m.get("tracks", []) if t.get("name") == "LoopMidi"), "")
        check("create_midi_track", bool(mid) and bool(msrc_id), f"src={msrc_id} dst={mid}")
        if msrc_id:
            mcp.call("midi_note_import_json_to_new_region_samples", {
                "trackId": msrc_id,
                "startSample": 48000,
                "endSample": 96000,
                "name": "SrcNotes",
                "midi": {"midi_events": [{"bar": 1, "b": 1, "n": 60, "v": 100, "l": 0.5}]},
            })
        mcp.call("session_save")
        stop_engine(proc)
        proc = None

        # Wire MidiSrc/midi_out 1 -> system:midi_playback_dummy_1 in the saved session XML
        ardour_file = os.path.join(sess_dir, "Demo.ardour")
        xml = open(ardour_file).read()
        xml = xml.replace(
            '<Port name="MidiSrc/midi_out 1" type="midi" direction="Output"/>',
            '<Port name="MidiSrc/midi_out 1" type="midi" direction="Output"><Connection other="system:midi_playback_dummy_1"/></Port>',
        )
        open(ardour_file, "w").write(xml)

        proc = start_engine(exe, args.port, home, sess_dir, "Demo", False, log_path)
        mcp = McpClient(args.port)
        check("record_mode_persists_reopen", mcp.call("transport_get_record_mode").get("recordMode") == "sound_on_sound")

        # 4. Switch back to layered for loop recording
        mcp.call("transport_set_record_mode", {"mode": "layered"})
        check("set_layered_back", mcp.call("transport_get_record_mode").get("recordMode") == "layered")

        loop_start = 48000
        loop_end = 96000
        loop_len = loop_end - loop_start

        # 5a. Audio track: 3 full passes over [48000, 96000] + single undo
        mcp.call("tracks_add", {"type": "audio", "name": "LoopAudio", "count": 1, "inputChannels": 2, "outputChannels": 2})
        tl = mcp.call("tracks_list", {"includeHidden": True})
        tid = next((str(t["id"]) for t in tl.get("tracks", []) if t.get("name") == "LoopAudio"), "")
        check("create_audio_track", bool(tid), tid)
        if tid:
            mcp.call("transport_loop_location_samples", {"startSample": loop_start, "endSample": loop_end})
            mcp.call("transport_locate_sample", {"sample": loop_start})
            mcp.call("track_set_rec_enable", {"id": tid, "value": True})
            mcp.call("transport_set_record_enable", {"enabled": True})
            mcp.call("transport_loop_toggle", {"enabled": True})
            wraps = wait_wraps(mcp, 3)
            time.sleep(0.15)
            mcp.call("transport_stop")
            mcp.call("transport_set_record_enable", {"enabled": False})
            mcp.call("track_set_rec_enable", {"id": tid, "value": False})
            mcp.call("transport_loop_toggle", {"enabled": False})
            time.sleep(0.3)

            takes_res = mcp.call("take_list", {"track_id": tid, "include_regions": True})
            takes = takes_res.get("takes", [])
            summary = [(t.get("name"), t.get("active"), [(reg_pos(r), reg_len(r)) for r in t.get("regions", [])]) for t in takes]
            exact_ok = (
                wraps == 3
                and len(takes) == 3
                and all(len(t.get("regions", [])) == 1 and reg_pos(t["regions"][0]) == loop_start and reg_len(t["regions"][0]) == loop_len for t in takes)
            )
            check("audio_loop_3_exact_takes", exact_ok, f"wraps={wraps} takes={summary}")
            active_flags = [t.get("active") for t in takes]
            check("audio_loop_newest_take_active", active_flags == [False, False, True], f"active={active_flags}")

            # Single undo must remove all take playlists and clear the comp
            mcp.call("session_undo")
            time.sleep(0.2)
            takes_after_undo = mcp.call("take_list", {"track_id": tid, "include_regions": True}).get("takes", [])
            regs_after_undo = mcp.call("track_get_regions", {"id": tid}).get("regions", [])
            check("audio_loop_single_undo_clears_takes_and_comp",
                  len(takes_after_undo) == 0 and len(regs_after_undo) == 0,
                  f"takes={len(takes_after_undo)} regs={len(regs_after_undo)}")

        # 5b. MIDI track: 3 full passes over [48000, 96000] (fed by MidiSrc via Dummy loopback)
        tl_m = mcp.call("tracks_list", {"includeHidden": True})
        mid = next((str(t["id"]) for t in tl_m.get("tracks", []) if t.get("name") == "LoopMidi"), "")
        if mid:
            mcp.call("midi_track_connect_input", {"track_id": mid, "port": "system:midi_capture_dummy_1", "exclusive": True})
            mcp.call("transport_loop_location_samples", {"startSample": loop_start, "endSample": loop_end})
            mcp.call("transport_locate_sample", {"sample": loop_start})
            mcp.call("track_set_rec_enable", {"id": mid, "value": True})
            mcp.call("transport_set_record_enable", {"enabled": True})
            mcp.call("transport_loop_toggle", {"enabled": True})
            wraps_m = wait_wraps(mcp, 3)
            time.sleep(0.15)
            mcp.call("transport_stop")
            mcp.call("transport_set_record_enable", {"enabled": False})
            mcp.call("track_set_rec_enable", {"id": mid, "value": False})
            mcp.call("transport_loop_toggle", {"enabled": False})
            time.sleep(0.3)

            takes_m = mcp.call("take_list", {"track_id": mid, "include_regions": True}).get("takes", [])
            summary_m = [(t.get("name"), t.get("active"), [(reg_pos(r), reg_len(r)) for r in t.get("regions", [])]) for t in takes_m]
            exact_m = (
                wraps_m == 3
                and len(takes_m) == 3
                and all(len(t.get("regions", [])) == 1 and reg_pos(t["regions"][0]) == loop_start and reg_len(t["regions"][0]) == loop_len for t in takes_m)
            )
            check("midi_loop_3_exact_takes", exact_m, f"wraps={wraps_m} takes={summary_m}")
            active_m = [t.get("active") for t in takes_m]
            check("midi_loop_newest_take_active", active_m == [False, False, True], f"active={active_m}")

        # 5c. End loop recording by turning loop OFF before transport_stop (unset_play_loop path)
        mcp.call("tracks_add", {"type": "audio", "name": "LoopOffAudio", "count": 1, "inputChannels": 2, "outputChannels": 2})
        tl_off = mcp.call("tracks_list", {"includeHidden": True})
        tid_off = next((str(t["id"]) for t in tl_off.get("tracks", []) if t.get("name") == "LoopOffAudio"), "")
        if tid_off:
            mcp.call("transport_loop_location_samples", {"startSample": loop_start, "endSample": loop_end})
            mcp.call("transport_locate_sample", {"sample": loop_start})
            mcp.call("track_set_rec_enable", {"id": tid_off, "value": True})
            mcp.call("transport_set_record_enable", {"enabled": True})
            mcp.call("transport_loop_toggle", {"enabled": True})
            wraps2 = wait_wraps(mcp, 2)
            mcp.call("transport_loop_toggle", {"enabled": False})
            time.sleep(0.15)
            mcp.call("transport_stop")
            mcp.call("transport_set_record_enable", {"enabled": False})
            mcp.call("track_set_rec_enable", {"id": tid_off, "value": False})
            time.sleep(0.3)

            takes_off = mcp.call("take_list", {"track_id": tid_off, "include_regions": True}).get("takes", [])
            summary_off = [(t.get("name"), t.get("active"), [(reg_pos(r), reg_len(r)) for r in t.get("regions", [])]) for t in takes_off]
            exact_off = (
                wraps2 == 2
                and len(takes_off) == 2
                and all(len(t.get("regions", [])) == 1 and reg_pos(t["regions"][0]) == loop_start and reg_len(t["regions"][0]) == loop_len for t in takes_off)
            )
            check("loop_off_before_stop_2_exact_takes", exact_off, f"wraps={wraps2} takes={summary_off}")

            # 5c2. Loop-record again while the newest take is active: 2 new takes, the older ones untouched,
            # the newest active, and one undo goes back to the first recording's takes
            mcp.call("transport_locate_sample", {"sample": loop_start})
            mcp.call("track_set_rec_enable", {"id": tid_off, "value": True})
            mcp.call("transport_set_record_enable", {"enabled": True})
            mcp.call("transport_loop_toggle", {"enabled": True})
            wraps3 = wait_wraps(mcp, 2)
            time.sleep(0.15)
            mcp.call("transport_stop")
            mcp.call("transport_set_record_enable", {"enabled": False})
            mcp.call("track_set_rec_enable", {"id": tid_off, "value": False})
            mcp.call("transport_loop_toggle", {"enabled": False})
            time.sleep(0.3)
            takes_again = mcp.call("take_list", {"track_id": tid_off, "include_regions": True}).get("takes", [])
            summary_again = [(t.get("name"), t.get("active"), [(reg_pos(r), reg_len(r)) for r in t.get("regions", [])]) for t in takes_again]
            again_ok = (
                wraps3 == 2
                and len(takes_again) == 4
                and all(len(t.get("regions", [])) == 1 and reg_pos(t["regions"][0]) == loop_start and reg_len(t["regions"][0]) == loop_len for t in takes_again)
                and [t.get("active") for t in takes_again] == [False, False, False, True]
            )
            check("second_loop_recording_adds_takes", again_ok, f"wraps={wraps3} takes={summary_again}")
            mcp.call("session_undo")
            time.sleep(0.2)
            takes_undo2 = mcp.call("take_list", {"track_id": tid_off, "include_regions": True}).get("takes", [])
            summary_undo2 = [(t.get("name"), t.get("active"), [(reg_pos(r), reg_len(r)) for r in t.get("regions", [])]) for t in takes_undo2]
            check("second_loop_recording_single_undo", summary_undo2 == summary_off, f"takes={summary_undo2}")

        # 5d. Regression: non-loop multi-punch with loop range set (loop OFF) must NOT split into loop takes or trim
        mcp.call("tracks_add", {"type": "audio", "name": "MultiPunchAudio", "count": 1, "inputChannels": 2, "outputChannels": 2})
        tl_mp = mcp.call("tracks_list", {"includeHidden": True})
        mpid = next((str(t["id"]) for t in tl_mp.get("tracks", []) if t.get("name") == "MultiPunchAudio"), "")
        if mpid:
            mcp.call("transport_loop_location_samples", {"startSample": 24000, "endSample": 120000})
            mcp.call("transport_loop_toggle", {"enabled": False})
            mcp.call("transport_locate_sample", {"sample": 0})
            mcp.call("track_set_rec_enable", {"id": mpid, "value": True})
            mcp.call("transport_play")
            time.sleep(0.2)
            mcp.call("transport_set_record_enable", {"enabled": True})
            time.sleep(0.6)
            mcp.call("transport_set_record_enable", {"enabled": False})
            time.sleep(0.2)
            mcp.call("transport_set_record_enable", {"enabled": True})
            time.sleep(0.5)
            mcp.call("transport_set_record_enable", {"enabled": False})
            mcp.call("transport_stop")
            mcp.call("track_set_rec_enable", {"id": mpid, "value": False})
            time.sleep(0.3)

            mp_takes = mcp.call("take_list", {"track_id": mpid, "include_regions": True}).get("takes", [])
            mp_regs = sorted(mcp.call("track_get_regions", {"id": mpid}).get("regions", []), key=reg_pos)
            mp_ok = (len(mp_takes) == 1 and len(mp_regs) == 2 and reg_pos(mp_regs[0]) < 24000)
            check("non_loop_multi_punch_untouched", mp_ok,
                  f"takes={len(mp_takes)} regs={[(reg_pos(r), reg_len(r)) for r in mp_regs]}")

        # 6. Real auto-punch with loop off: exact [24000, 72000]
        mcp.call("tracks_add", {"type": "audio", "name": "PunchAudio", "count": 1, "inputChannels": 2, "outputChannels": 2})
        tl2 = mcp.call("tracks_list", {"includeHidden": True})
        ptid = next((str(t["id"]) for t in tl2.get("tracks", []) if t.get("name") == "PunchAudio"), "")
        if ptid:
            mcp.call("markers_set_auto_punch_samples", {"startSample": 24000, "endSample": 72000})
            mcp.call("transport_set_punch", {"punchIn": True, "punchOut": True})
            mcp.call("transport_locate_sample", {"sample": 0})
            mcp.call("track_set_rec_enable", {"id": ptid, "value": True})
            mcp.call("transport_set_record_enable", {"enabled": True})
            mcp.call("transport_play")
            # Wait until transport passes 84000 (past punch-out at 72000)
            deadline = time.time() + 10.0
            while time.time() < deadline:
                if mcp.call("transport_get_state").get("sample", 0) >= 84000:
                    break
                time.sleep(0.05)
            mcp.call("transport_stop")
            mcp.call("transport_set_record_enable", {"enabled": False})
            mcp.call("track_set_rec_enable", {"id": ptid, "value": False})
            mcp.call("transport_set_punch", {"punchIn": False, "punchOut": False})
            time.sleep(0.3)
            pregs = mcp.call("track_get_regions", {"id": ptid}).get("regions", [])
            p_ok = (len(pregs) == 1 and reg_pos(pregs[0]) == 24000 and reg_len(pregs[0]) == 48000)
            check("punch_record_exact_range", p_ok,
                  f"pregs={[(reg_pos(r), reg_len(r)) for r in pregs]}")

        # 7. non_layered mode replaces underlying region instead of stacking
        mcp.call("tracks_add", {"type": "audio", "name": "NonLayeredAudio", "count": 1, "inputChannels": 2, "outputChannels": 2})
        tl3 = mcp.call("tracks_list", {"includeHidden": True})
        nlid = next((str(t["id"]) for t in tl3.get("tracks", []) if t.get("name") == "NonLayeredAudio"), "")
        if nlid:
            mcp.call("transport_set_record_mode", {"mode": "non_layered"})
            mcp.call("markers_set_auto_punch_samples", {"startSample": 0, "endSample": 48000})
            mcp.call("transport_set_punch", {"punchIn": True, "punchOut": True})
            for _ in range(2):
                mcp.call("transport_locate_sample", {"sample": 0})
                mcp.call("track_set_rec_enable", {"id": nlid, "value": True})
                mcp.call("transport_set_record_enable", {"enabled": True})
                mcp.call("transport_play")
                deadline = time.time() + 10.0
                while time.time() < deadline:
                    if mcp.call("transport_get_state").get("sample", 0) >= 56000:
                        break
                    time.sleep(0.05)
                mcp.call("transport_stop")
                mcp.call("transport_set_record_enable", {"enabled": False})
                mcp.call("track_set_rec_enable", {"id": nlid, "value": False})
                time.sleep(0.2)
            mcp.call("transport_set_punch", {"punchIn": False, "punchOut": False})
            nl_regs = mcp.call("track_get_regions", {"id": nlid}).get("regions", [])
            check("non_layered_replaces_not_stacks", len(nl_regs) == 1,
                  f"nl_regs={[(reg_pos(r), reg_len(r)) for r in nl_regs]}")

    finally:
        stop_engine(proc)
        if not args.keep and not args.scratch:
            shutil.rmtree(scratch, ignore_errors=True)

    print(f"# {fails} failure(s)", flush=True)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
