#!/usr/bin/env python3
"""Insert time and delete time over MCP (gap survey §3): session_insert_time, session_delete_time.

  ripple_time_test.py [--engine hypnomix/engine/engine-dev] [--port 5017] [--scratch DIR] [--keep]

New Demo session (120 BPM, 4/4) on the Dummy backend:
  - two audio tracks (Lead, Keys) with regions (including one crossing bar 5)
  - markers (Intro at bar 2, Chorus at bar 6)
  - tempo change at bar 7 (140 BPM)
  - gain automation on Lead (bar 2 and bar 6)
Checks:
  insert   insert 2 bars at bar 5 shifts regions, markers, tempo, automation by 2 bars; splits region across bar 5
  undo     one session_undo restores regions, markers, tempo map, and automation
  delete   session_delete_time removes [bar 5, bar 7) and closes the gap; undo restores
  subset   tracks=["Lead"] shifts Lead and leaves Keys untouched
  persist  save, stop, reopen preserves the shifted state
Exit status: number of failed checks.
"""
import argparse, json, math, os, shutil, signal, struct, subprocess, sys, tempfile, time, urllib.request, wave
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


def start(engine, args, port, log):
    eng = subprocess.Popen([engine, "--backend", "None (Dummy)", "--port", str(port), "--no-websockets",
                            "--parent-pid", str(os.getpid())] + args,
                           stdout=subprocess.PIPE, stderr=open(log, "a"), text=True)
    t0 = time.time()
    while time.time() - t0 < 180:
        line = eng.stdout.readline()
        if not line:
            break
        if line.startswith("HYPNOMIX-ENGINE READY"):
            return eng
        if line.startswith("HYPNOMIX-ENGINE ERROR"):
            print(line.strip())
            break
    eng.kill()
    return None


def stop(eng):
    if eng and eng.poll() is None:
        eng.send_signal(signal.SIGTERM)
        try:
            eng.wait(60)
        except subprocess.TimeoutExpired:
            eng.kill()


def make_wav(path, sr, secs):
    n = int(sr * secs)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(sr)
        frames = bytearray()
        for i in range(n):
            v = int(12000 * math.sin(2.0 * math.pi * 220.0 * i / sr))
            frames += struct.pack("<h", v)
        w.writeframes(frames)


def near(a, b, tol):
    return a is not None and b is not None and abs(a - b) <= tol


def region_starts(mcp, track_id):
    res = mcp.call("track_get_regions", {"id": track_id})
    regs = res.get("regions", [])
    return sorted([(int(r["startSample"]), int(r["lengthSamples"])) for r in regs])


def marker_pos(mcp, name):
    res = mcp.call("markers_list", {})
    for m in res.get("markers", []):
        if m.get("name") == name:
            p = m.get("startSample", m.get("sample", m.get("startSamples", m.get("position"))))
            return int(p)
    return None


def gain_points(mcp, track_id):
    res = mcp.call("automation_get", {"track_id": track_id, "control": "gain"})
    return sorted([(float(p["time"]), float(p["value"])) for p in res.get("pointList", [])])


def tempo_bars(mcp):
    mp = mcp.call("tempo_get_map", {})
    return [(int(t["bbt"]["bar"]), round(float(t["bpm"]), 2)) for t in mp.get("tempos", [])]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scratch", default="")
    ap.add_argument("--port", type=int, default=5017)
    ap.add_argument("--engine", default=str(TOP / "hypnomix" / "engine" / "engine-dev"))
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    created_tmp = not a.scratch
    scr = Path(a.scratch) if a.scratch else Path(tempfile.mkdtemp(prefix="hm-ripple-"))
    sdir = scr / "Demo"
    if sdir.exists():
        shutil.rmtree(sdir)
    scr.mkdir(parents=True, exist_ok=True)
    log = scr / "engine.log"

    eng = start(a.engine, ["--new", str(sdir), "Demo"], a.port, log)
    if not check("start", eng is not None, f"engine did not start (see {log})"):
        sys.exit(1)

    mcp = MCP(a.port)
    try:
        info = mcp.call("session_get_info", {})
        sr = int(info.get("sampleRate", 48000))
        bar_secs = 2.0  # 120 BPM, 4/4 -> 2.0 s per bar
        bar_samples = int(sr * bar_secs)

        # Create audio fixtures: 2-bar clip (4 s) and 1-bar clip (2 s)
        wav2 = scr / "clip2.wav"
        wav1 = scr / "clip1.wav"
        make_wav(wav2, sr, 2 * bar_secs)
        make_wav(wav1, sr, 1 * bar_secs)

        # Create Lead with a 2-bar region crossing bar 5 (bar 4..6 = 3..5 bars from 0)
        imp_lead = mcp.call("session_import_audio", {
            "paths": [str(wav2)], "names": ["Lead"], "position_samples": 3 * bar_samples,
        })
        lead_id = str(imp_lead["imported"][0]["trackId"])
        # Add a second 1-bar region on Lead at bar 7 (6..7 bars from 0)
        mcp.call("session_import_audio", {
            "paths": [str(wav1)], "mode": "to_track", "track_id": lead_id, "position_samples": 6 * bar_samples,
        })
        # Create Keys with a 1-bar region at bar 6 (5..6 bars from 0)
        imp_keys = mcp.call("session_import_audio", {
            "paths": [str(wav1)], "names": ["Keys"], "position_samples": 5 * bar_samples,
        })
        keys_id = str(imp_keys["imported"][0]["trackId"])

        # Markers: Intro at bar 2, Chorus at bar 6
        mcp.call("markers_add", {"name": "Intro", "bar": 2, "beat": 1})
        mcp.call("markers_add", {"name": "Chorus", "bar": 6, "beat": 1})

        # Tempo change at bar 7 (140 BPM)
        mcp.call("tempo_set_points", {"mode": "replace-all", "points": [
            {"bar": 1, "bpm": 120},
            {"bar": 7, "bpm": 140},
        ]})

        # Gain automation on Lead: bar 2 (2.0 s) and bar 6 (10.0 s)
        mcp.call("automation_write", {"track_id": lead_id, "control": "gain", "mode": "replace-all", "points": [
            {"time": 1 * bar_secs, "value": -6.0},
            {"time": 5 * bar_secs, "value": 0.0},
        ]})

        lead_before = region_starts(mcp, lead_id)
        keys_before = region_starts(mcp, keys_id)
        intro_before = marker_pos(mcp, "Intro")
        chorus_before = marker_pos(mcp, "Chorus")
        tempo_before = tempo_bars(mcp)
        auto_before = gain_points(mcp, lead_id)

        check("setup", len(lead_before) == 2 and len(keys_before) == 1 and chorus_before == 5 * bar_samples and (7, 140.0) in tempo_before,
              f"lead={lead_before} keys={keys_before} chorus={chorus_before} tempo={tempo_before}")

        # 1. Insert 2 bars at bar 5 (sample = 4 * bar_samples)
        ins = mcp.call("session_insert_time", {"at_bar": 5, "length_bars": 2})
        check("insert_reply", ins.get("atSample") == 4 * bar_samples and ins.get("lengthSamples") == 2 * bar_samples and ins.get("undoable") is True, ins)

        lead_after = region_starts(mcp, lead_id)
        keys_after = region_starts(mcp, keys_id)
        # Lead had (3..5) split at 4 -> (3..4) and (6..7), plus (6..7) shifted to (8..9)
        check("insert_split_and_shift_lead",
              len(lead_after) == 3
              and near(lead_after[0][0], 3 * bar_samples, 8) and near(lead_after[0][1], 1 * bar_samples, 8)
              and near(lead_after[1][0], 6 * bar_samples, 8) and near(lead_after[1][1], 1 * bar_samples, 8)
              and near(lead_after[2][0], 8 * bar_samples, 8),
              f"lead_after={lead_after}")
        check("insert_shift_keys",
              len(keys_after) == 1 and near(keys_after[0][0], 7 * bar_samples, 8),
              f"keys_after={keys_after}")
        check("insert_markers",
              marker_pos(mcp, "Intro") == intro_before and marker_pos(mcp, "Chorus") == 7 * bar_samples,
              f"Intro={marker_pos(mcp, 'Intro')} Chorus={marker_pos(mcp, 'Chorus')}")
        check("insert_tempo",
              (9, 140.0) in tempo_bars(mcp),
              f"tempo={tempo_bars(mcp)}")
        auto_after = gain_points(mcp, lead_id)
        check("insert_automation",
              len(auto_after) >= 2 and near(auto_after[0][0], 1 * bar_secs, 0.01) and near(auto_after[-1][0], 7 * bar_secs, 0.01),
              f"auto_after={auto_after}")

        # 2. Undo restores everything in ONE step
        mcp.call("session_undo", {})
        check("undo_regions",
              region_starts(mcp, lead_id) == lead_before and region_starts(mcp, keys_id) == keys_before,
              f"lead={region_starts(mcp, lead_id)} keys={region_starts(mcp, keys_id)}")
        check("undo_markers",
              marker_pos(mcp, "Intro") == intro_before and marker_pos(mcp, "Chorus") == chorus_before,
              f"Chorus={marker_pos(mcp, 'Chorus')}")
        check("undo_tempo",
              tempo_bars(mcp) == tempo_before,
              f"tempo={tempo_bars(mcp)}")
        check("undo_automation",
              len(gain_points(mcp, lead_id)) == len(auto_before)
              and near(gain_points(mcp, lead_id)[1][0], auto_before[1][0], 0.01),
              f"auto={gain_points(mcp, lead_id)}")

        # 3. Delete time [bar 5, bar 7) -> removes 2 bars and closes the gap
        dl = mcp.call("session_delete_time", {"start": 4 * bar_samples, "end": 6 * bar_samples})
        check("delete_reply", dl.get("lengthSamples") == 2 * bar_samples and dl.get("undoable") is True, dl)
        lead_del = region_starts(mcp, lead_id)
        # Lead (3..5) cut at 4..5 -> (3..4); Lead (6..7) shifted to (4..5)
        check("delete_regions_lead",
              len(lead_del) == 2
              and near(lead_del[0][0], 3 * bar_samples, 8) and near(lead_del[0][1], 1 * bar_samples, 8)
              and near(lead_del[1][0], 4 * bar_samples, 8),
              f"lead_del={lead_del}")
        check("delete_marker_removed",
              marker_pos(mcp, "Intro") == intro_before and marker_pos(mcp, "Chorus") is None,
              f"Chorus={marker_pos(mcp, 'Chorus')}")
        check("delete_tempo",
              (5, 140.0) in tempo_bars(mcp),
              f"tempo={tempo_bars(mcp)}")

        # Undo delete restores everything
        mcp.call("session_undo", {})
        check("undo_delete",
              region_starts(mcp, lead_id) == lead_before and marker_pos(mcp, "Chorus") == chorus_before and tempo_bars(mcp) == tempo_before,
              f"lead={region_starts(mcp, lead_id)} chorus={marker_pos(mcp, 'Chorus')} tempo={tempo_bars(mcp)}")

        # 4. Tracks subset leaves Keys untouched
        mcp.call("session_insert_time", {
            "at_bar": 5, "length_bars": 2,
            "tracks": ["Lead"],
            "move_markers": False, "move_tempo": False,
        })
        check("subset_lead_shifted", len(region_starts(mcp, lead_id)) == 3, region_starts(mcp, lead_id))
        check("subset_keys_untouched", region_starts(mcp, keys_id) == keys_before, region_starts(mcp, keys_id))
        check("subset_markers_untouched", marker_pos(mcp, "Chorus") == chorus_before, marker_pos(mcp, "Chorus"))
        check("subset_tempo_untouched", tempo_bars(mcp) == tempo_before, tempo_bars(mcp))

        # 5. Save, stop, reopen: shifted state persists
        expected_lead = region_starts(mcp, lead_id)
        expected_keys = region_starts(mcp, keys_id)
        mcp.call("session_save", {})
        stop(eng)
        eng = start(a.engine, [str(sdir), "Demo"], a.port, log)
        if check("reopen", eng is not None, f"engine did not reopen (see {log})"):
            check("persist_regions",
                  region_starts(mcp, lead_id) == expected_lead and region_starts(mcp, keys_id) == expected_keys,
                  f"lead={region_starts(mcp, lead_id)} keys={region_starts(mcp, keys_id)}")
    finally:
        stop(eng)
        if created_tmp and not a.keep:
            shutil.rmtree(scr, ignore_errors=True)

    print(f"# {ok} passed, {fail} failed", flush=True)
    sys.exit(fail)


if __name__ == "__main__":
    main()
