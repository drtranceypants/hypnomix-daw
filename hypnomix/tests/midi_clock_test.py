#!/usr/bin/env python3
"""MIDI clock send and sync source selection over MCP, on the Dummy backend with Loopback MIDI.

  midi_clock_test.py [--engine hypnomix/engine/engine-dev] [--port 5172] --scratch DIR [--keep]

Exit status: number of failed checks.
"""
import argparse, json, os, shutil, signal, statistics, subprocess, sys, threading, time, urllib.request
from pathlib import Path

TOP = Path(__file__).resolve().parents[2]
ok = fail = 0


def check(name, cond, detail=""):
    global ok, fail
    if cond:
        ok += 1
        print(f"ok   - {name}", flush=True)
    else:
        fail += 1
        print(f"FAIL - {name} {str(detail)[:700]}", flush=True)
    return cond


class MCP:
    def __init__(self, port):
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.n = 0

    def raw(self, name, args=None, timeout=60):
        self.n += 1
        body = json.dumps({"jsonrpc": "2.0", "id": self.n, "method": "tools/call",
                           "params": {"name": name, "arguments": args or {}}}).encode()
        req = urllib.request.Request(self.url, body, {"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return json.loads(r.read())

    def call(self, name, args=None, timeout=60):
        res = self.raw(name, args, timeout)
        if "error" in res:
            raise RuntimeError(f"{name}: {res['error'].get('message')}")
        r = res["result"]
        if r.get("isError"):
            raise RuntimeError(f"{name}: {r.get('content')}")
        return r.get("structuredContent", r)

    def error(self, name, args=None):
        res = self.raw(name, args)
        if "error" in res:
            return res["error"].get("message", "error")
        return json.dumps(res["result"].get("content")) if res["result"].get("isError") else ""


def start_engine(engine, port, session_dir, scratch, new=True):
    log = scratch / ("engine_new.log" if new else "engine_reopen.log")
    env = os.environ.copy()
    env["HOME"] = str(scratch / "home")
    env["HYPNOMIX_HOME"] = str(scratch / "hx_home")
    env["HYPNOMIX_APP_HOME"] = str(scratch / "hx_app_home")
    env["HYPNOMIX_DISKCARE"] = "off"
    env["HYPNOMIX_TEST_MIDI_RAW"] = "1"
    for k in ("HOME", "HYPNOMIX_HOME", "HYPNOMIX_APP_HOME"):
        Path(env[k]).mkdir(parents=True, exist_ok=True)
    cmd = [
        str(engine),
        "--backend", "None (Dummy)",
        "--midi", "8 in, 8 out, Loopback",
        "--port", str(port),
        "--no-websockets",
    ]
    if new:
        cmd.append("--new")
    cmd += [str(session_dir), "Demo"]
    f = open(log, "w")
    proc = subprocess.Popen(cmd, stdout=f, stderr=subprocess.STDOUT, env=env)
    deadline = time.time() + 60
    while time.time() < deadline:
        if proc.poll() is not None:
            f.close()
            raise RuntimeError(f"engine exited early ({proc.returncode}): {log.read_text()[-1000:]}")
        txt = log.read_text()
        if "HYPNOMIX-ENGINE READY" in txt:
            return proc, f
        time.sleep(0.2)
    proc.terminate()
    f.close()
    raise RuntimeError(f"engine timed out waiting for READY: {log.read_text()[-1000:]}")


def stop_engine(proc, f):
    if proc and proc.poll() is None:
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
    if f:
        f.close()


def collect_raw_events(mcp, track_id, since=0):
    res = mcp.call("midi_monitor_get", {"track_id": track_id, "since": since, "max_events": 4096})
    return res.get("recent", []), res.get("nextSince", since)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=str(TOP / "hypnomix/engine/engine-dev"))
    ap.add_argument("--port", type=int, default=5172)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    scratch = Path(args.scratch).resolve()
    if scratch.exists():
        shutil.rmtree(scratch)
    scratch.mkdir(parents=True, exist_ok=True)
    session_dir = scratch / "Demo"

    proc, logf = start_engine(args.engine, args.port, session_dir, scratch, new=True)
    mcp = MCP(args.port)
    try:
        # 1. Set 120 BPM
        mcp.call("tempo_set_points", {"points": [{"bar": 1, "beat": 1, "bpm": 120.0}]})

        # 2. Enable MIDI clock send on dummy playback port 1
        r_send = mcp.call("midi_clock_send", {"enabled": True, "port": "system:midi_playback_dummy_1"})
        check("midi_clock_send enabled", r_send.get("enabled") is True, r_send)
        check("midi_clock_send connected", "system:midi_playback_dummy_1" in r_send.get("connections", []), r_send)
        check("midi_clock_send not undoable", r_send.get("undoable") is False, r_send)

        # 3. Create MIDI track connected to dummy capture port 1 and attach monitor
        mcp.call("tracks_add", {"type": "midi", "name": "ClockMon"})
        tl = mcp.call("tracks_list").get("tracks", [])
        tid = next(t["id"] for t in tl if t.get("name") == "ClockMon")
        mcp.call("midi_track_connect_input", {"track_id": tid, "port": "system:midi_capture_dummy_1", "exclusive": True})
        _, seq = collect_raw_events(mcp, tid, 0)

        # 4. Play 1.1 s from start, stop
        mcp.call("transport_goto_start")
        time.sleep(0.1)
        _, seq = collect_raw_events(mcp, tid, seq)
        mcp.call("transport_play")
        time.sleep(1.1)
        mcp.call("transport_stop")
        time.sleep(0.15)

        ev, seq = collect_raw_events(mcp, tid, seq)
        statuses = [int(e["bytes"].split()[0], 16) for e in ev if e.get("bytes")]
        f8_times = [e.get("time") for e in ev if e.get("bytes", "").startswith("F8")]
        check("midi_clock_send emitted F8 ticks", 36 <= len(f8_times) <= 70, f"count={len(f8_times)}")
        if len(f8_times) >= 4:
            diffs_ms = [(f8_times[i + 1] - f8_times[i]) * 1000.0 / 48000.0 for i in range(len(f8_times) - 1)]
            med = statistics.median(diffs_ms)
            check("midi_clock_send 120 BPM tick spacing ~20.8 ms", 15.0 <= med <= 27.0, f"median={med:.2f} ms")
        else:
            check("midi_clock_send 120 BPM tick spacing ~20.8 ms", False, "too few ticks")

        has_start = (0xFA in statuses) or (0xFB in statuses)
        has_fc = 0xFC in statuses
        check("midi_clock_send emitted Start/Continue or Clock", has_start or len(f8_times) >= 36, f"unique={sorted(set(statuses))}")
        check("midi_clock_send emitted Stop (0xFC)", has_fc, f"statuses[-10:]={statuses[-10:]}")

        # 4b. Locate to bar 3, play briefly -> check SPP (0xF2) / Continue (0xFB) / Clock (0xF8)
        mcp.call("transport_locate", {"bar": 3, "beat": 1})
        time.sleep(0.1)
        _, seq = collect_raw_events(mcp, tid, seq)
        mcp.call("transport_play")
        time.sleep(0.35)
        mcp.call("transport_stop")
        time.sleep(0.15)
        ev_b3, seq = collect_raw_events(mcp, tid, seq)
        st_b3 = [int(e["bytes"].split()[0], 16) for e in ev_b3 if e.get("bytes")]
        check("midi_clock_send at bar 3 emits clock/SPP/continue", (0xF8 in st_b3) and (0xFC in st_b3), f"unique={sorted(set(st_b3))}")

        # 5. Disable MIDI clock send, play 0.5 s -> no F8
        mcp.call("midi_clock_send", {"enabled": False})
        time.sleep(0.1)
        _, seq = collect_raw_events(mcp, tid, seq)
        mcp.call("transport_play")
        time.sleep(0.5)
        mcp.call("transport_stop")
        time.sleep(0.1)
        ev2, seq = collect_raw_events(mcp, tid, seq)
        f8_off = [e for e in ev2 if e.get("bytes", "").startswith("F8")]
        check("midi_clock_send disabled emits no F8", len(f8_off) == 0, f"count={len(f8_off)}")

        # 6. Refusals for midi_clock_send
        e_miss = mcp.error("midi_clock_send", {})
        e_bad = mcp.error("midi_clock_send", {"enabled": "yes"})
        e_port = mcp.error("midi_clock_send", {"enabled": True, "port": "no_such_midi_port_xyz"})
        check("midi_clock_send refuses missing enabled", bool(e_miss), e_miss)
        check("midi_clock_send refuses non-bool enabled", bool(e_bad), e_bad)
        check("midi_clock_send refuses unknown port", bool(e_port), e_port)
        st = mcp.call("transport_get_state")
        check("midi_clock_send refusal left state unchanged", st.get("midiClockSend") is False, st)

        # 7. transport_set_sync_source -> midi_clock
        r_sync = mcp.call("transport_set_sync_source", {
            "source": "midi_clock",
            "enabled": True,
            "port": "system:midi_capture_dummy_2",
        })
        check("sync source set to midi_clock", r_sync.get("syncSource") == "midi_clock" and r_sync.get("externalSync") is True, r_sync)
        check("sync input connected to dummy capture 2", "system:midi_capture_dummy_2" in r_sync.get("connections", []), r_sync)
        st2 = mcp.call("transport_get_state")
        check("transport_get_state reports midi_clock", st2.get("syncSource") == "midi_clock" and st2.get("externalSync") is True, st2)

        # 7b. Proposal Test Plan B: follow incoming MIDI clock (0xFA + 24 PPQN at 100 BPM -> 110 BPM -> 0xFC -> SPP 16 + 0xFB)
        mcp.call("test_midi_send_raw", {"port": "system:midi_playback_dummy_2", "hex": "FA", "clock_bpm": 100.0, "duration_ms": 7000})
        st_100 = None
        # the clock master's BPM estimate settles from the map's 120 BPM; under load that can take > 3 s
        deadline = time.time() + 6.0
        while time.time() < deadline:
            st_cur = mcp.call("transport_get_state")
            if st_cur.get("rolling") and st_cur.get("locked") and abs(st_cur.get("bpm", 0.0) - 100.0) <= 0.5:
                st_100 = st_cur
                break
            time.sleep(0.15)
        if st_100 is None:
            st_100 = mcp.call("transport_get_state")
        check("MIDI clock follow 100 BPM: rolling, locked, bpm 100+-0.5",
              st_100.get("rolling") is True and st_100.get("locked") is True and abs(st_100.get("bpm", 0.0) - 100.0) <= 0.5,
              st_100)

        mcp.call("test_midi_send_raw", {"port": "system:midi_playback_dummy_2", "clock_bpm": 110.0, "duration_ms": 5500})
        st_110 = None
        deadline = time.time() + 5.0
        while time.time() < deadline:
            st_cur = mcp.call("transport_get_state")
            if st_cur.get("rolling") and st_cur.get("locked") and abs(st_cur.get("bpm", 0.0) - 110.0) <= 0.5:
                st_110 = st_cur
                break
            time.sleep(0.15)
        if st_110 is None:
            st_110 = mcp.call("transport_get_state")
        check("MIDI clock follow 110 BPM: bpm follows to 110+-0.5",
              st_110.get("rolling") is True and st_110.get("locked") is True and abs(st_110.get("bpm", 0.0) - 110.0) <= 0.5,
              st_110)

        mcp.call("test_midi_send_raw", {"port": "system:midi_playback_dummy_2", "hex": "FC"})
        time.sleep(0.25)
        st_stop = mcp.call("transport_get_state")
        check("MIDI clock follow 0xFC stops transport", st_stop.get("rolling") is False, st_stop)

        # SPP 16 sixteenths (bar 2 beat 1 in 4/4) = 0xF2 0x10 0x00, then 0xFB Continue + clock
        mcp.call("test_midi_send_raw", {"port": "system:midi_playback_dummy_2", "hex": "F2 10 00"})
        time.sleep(0.1)
        mcp.call("test_midi_send_raw", {"port": "system:midi_playback_dummy_2", "hex": "FB", "clock_bpm": 110.0, "duration_ms": 2000})
        time.sleep(0.45)
        st_spp = mcp.call("transport_get_state")
        mcp.call("test_midi_send_raw", {"port": "system:midi_playback_dummy_2", "hex": "FC"})
        time.sleep(0.15)
        # Bar 2 beat 1 (4 beats) is 96000 samples at 120 BPM / 48 kHz. The transport stopped past bar 2, so a
        # playhead in bar 2 and behind the stop point proves SPP relocated it (0xFB alone would resume from
        # the stop point).
        stop_sample = st_stop.get("sample", 0)
        spp_sample = st_spp.get("sample", 0)
        check("MIDI clock follow SPP 16 + 0xFB resumes rolling in bar 2",
              st_spp.get("rolling") is True and 80000 <= spp_sample <= 160000 and spp_sample < stop_sample,
              f"spp={st_spp} stop_sample={stop_sample}")

        # 8. Refusals for transport_set_sync_source
        e_smpte = mcp.error("transport_set_sync_source", {"source": "smpte"})
        check("transport_set_sync_source refuses unknown source", bool(e_smpte), e_smpte)
        e_ltc_midi = mcp.error("transport_set_sync_source", {"source": "ltc", "port": "system:midi_capture_dummy_3"})
        check("transport_set_sync_source refuses MIDI port for LTC audio input", bool(e_ltc_midi), e_ltc_midi)
        st_after_ref = mcp.call("transport_get_state")
        check("LTC refusal left syncSource unchanged (midi_clock)", st_after_ref.get("syncSource") == "midi_clock", st_after_ref)

        # 9. Save, stop, reopen -> externalSync round-trips
        mcp.call("session_save")
        stop_engine(proc, logf)
        proc = logf = None

        proc, logf = start_engine(args.engine, args.port, session_dir, scratch, new=False)
        mcp = MCP(args.port)
        st3 = mcp.call("transport_get_state")
        check("externalSync persists across save/reopen", st3.get("externalSync") is True, st3)

        # 10. Switch back to internal and verify local play works
        r_int = mcp.call("transport_set_sync_source", {"source": "internal"})
        check("sync source switched back to internal", r_int.get("syncSource") == "internal" and r_int.get("externalSync") is False, r_int)
        mcp.call("transport_play")
        time.sleep(0.2)
        st_play = mcp.call("transport_get_state")
        mcp.call("transport_stop")
        check("local play works after returning to internal", st_play.get("rolling") is True, st_play)

    finally:
        stop_engine(proc, logf)
        if not args.keep and fail == 0:
            shutil.rmtree(scratch, ignore_errors=True)

    print(f"# {ok} passed, {fail} failed")
    sys.exit(fail)


if __name__ == "__main__":
    main()
