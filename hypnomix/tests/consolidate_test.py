#!/usr/bin/env python3
"""Consolidate (Cmd+J) over MCP test (r22-eng-consolidate, port 5143).

Checks:
- Refusals with specific error messages: bad track_id, empty range, end <= start, unknown mode,
  unconsolidating a plain region, unconsolidating a MIDI region.
- Audio render mode: 3 audio regions with a gap, clip gain and fades, rendered to match the
  original track_bounce to -90 dB; partial-overlap audio outside [start, end] preserved;
  undo restores the 3 regions and their playback.
- Audio combine + region_unconsolidate round-trip, each step one undo.
- Refuses while the track is recording.
- MIDI consolidation: merges notes across regions at exact times (checked with midi_note_list),
  clips a note at its region's end, leaves out a note trimmed off a region's start; undo restores.
"""
import argparse, json, math, os, shutil, subprocess, sys, tempfile, time, urllib.request
import numpy as np
import soundfile as sf


class McpClient:
    def __init__(self, port):
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.n = 0

    def call_raw(self, name, args=None, timeout=60):
        self.n += 1
        body = json.dumps({
            "jsonrpc": "2.0",
            "id": self.n,
            "method": "tools/call",
            "params": {"name": name, "arguments": args or {}},
        }).encode()
        req = urllib.request.Request(self.url, data=body, headers={"Content-Type": "application/json"})
        return json.loads(urllib.request.urlopen(req, timeout=timeout).read())

    def call(self, name, args=None, timeout=60):
        res = self.call_raw(name, args, timeout)
        if "error" in res:
            raise RuntimeError(f"{name} failed: {res['error']}")
        r = res.get("result", {})
        if r.get("isError"):
            raise RuntimeError(f"{name} error: {r}")
        return r.get("structuredContent", r)


def err_msg(raw):
    if "error" in raw:
        return str(raw["error"].get("message", raw["error"]))
    r = raw.get("result", {})
    if r.get("isError"):
        return json.dumps(r)
    return ""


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


def bounce(mcp, tid, path, sr, secs):
    b = mcp.call("track_bounce", {
        "track_id": tid, "path": str(path), "start_samples": 0, "end_samples": int(secs * sr),
        "bit_depth": 32, "wait_ms": 120000,
    }, timeout=180)
    if b.get("state") != "done":
        raise RuntimeError("bounce: " + json.dumps(b)[:300])
    x, _ = sf.read(str(path), always_2d=True)
    return x[:, 0]


def diff_db(a, b):
    n = min(len(a), len(b))
    rms = float(np.sqrt(np.mean((a[:n] - b[:n]) ** 2)))
    return -140.0 if rms <= 1e-7 else 20.0 * math.log10(rms)


def track_regions(mcp, tid):
    res = mcp.call("track_get_regions", {"id": tid})
    return res.get("regions", [])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default="hypnomix/engine/engine-dev")
    ap.add_argument("--port", type=int, default=5143)
    ap.add_argument("--scratch", default="")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    scratch = args.scratch or tempfile.mkdtemp(prefix="hx-consolidate-")
    os.makedirs(scratch, exist_ok=True)
    home = os.path.join(scratch, "home")
    sess_dir = os.path.join(scratch, "Demo")
    log_path = os.path.join(scratch, "engine.log")
    sr = 48000

    # Generate 1s stereo test WAV
    t = np.arange(sr, dtype=np.float32) / sr
    tone = 0.25 * np.sin(2.0 * np.pi * 440.0 * t)
    wav_path = os.path.join(scratch, "tone.wav")
    sf.write(wav_path, np.column_stack([tone, tone]), sr)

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

        # 1. Create audio track via tracks_add
        mcp.call("tracks_add", {"type": "audio", "name": "Keys", "count": 1, "inputChannels": 2, "outputChannels": 2})
        tl = mcp.call("tracks_list", {"includeHidden": True})
        tid = next((str(tr["id"]) for tr in tl.get("tracks", []) if tr.get("name") == "Keys"), "")
        check("create_audio_track", bool(tid), tid)

        # 2. Refusals checking actual error messages
        e = err_msg(mcp.call_raw("region_consolidate", {"track_id": "999999", "start": 0, "end": sr}))
        check("refuse_bad_track", "not found" in e.lower(), e)
        e = err_msg(mcp.call_raw("region_consolidate", {"track_id": tid, "start": 0, "end": sr}))
        check("refuse_empty_range", "no regions" in e.lower(), e)
        e = err_msg(mcp.call_raw("region_consolidate", {"track_id": tid, "start": sr, "end": 0}))
        check("refuse_bad_range", "greater than start" in e.lower(), e)
        e = err_msg(mcp.call_raw("region_consolidate", {"track_id": tid, "start": 0, "end": sr, "mode": "bogus"}))
        check("refuse_bad_mode", "render" in e.lower() and "combine" in e.lower(), e)
        e = err_msg(mcp.call_raw("region_unconsolidate", {"region_id": "999999"}))
        check("refuse_bad_unconsolidate", "not found" in e.lower(), e)

        # 3. Audio render mode: 3 regions with a gap, clip gain and fades
        for pos_s in (0, 2, 3):
            mcp.call("session_import_audio", {"paths": [wav_path], "mode": "to_track", "track_id": tid, "position_samples": pos_s * sr})
        regs = track_regions(mcp, tid)
        check("imported_3_audio_regions", len(regs) == 3, f"count={len(regs)}")
        if len(regs) == 3:
            r0 = str(regs[0].get("regionId") or regs[0].get("id"))
            mcp.call("region_set_gain_db", {"regionId": r0, "db": -6.0})
            mcp.call("region_set_fades", {"region_id": r0, "fade_in_samples": 4800, "fade_out_samples": 4800})
            e = err_msg(mcp.call_raw("region_unconsolidate", {"region_id": r0}))
            check("refuse_plain_region_unconsolidate", "compound" in e.lower(), e)

            orig_b = bounce(mcp, tid, os.path.join(scratch, "orig.wav"), sr, 4.5)
            # Consolidate full [0, 4s] covering all 3 regions + gap + clip gain + fades
            res = mcp.call("region_consolidate", {"track_id": tid, "start": 0, "end": 4 * sr, "mode": "render"})
            check("audio_render_consolidate_ok", res.get("ok") is True and res.get("mode") == "render", json.dumps(res))
            after_regs = track_regions(mcp, tid)
            check("audio_render_creates_one_region", len(after_regs) == 1, f"count={len(after_regs)}")
            cons_b = bounce(mcp, tid, os.path.join(scratch, "cons.wav"), sr, 4.5)
            d_db = diff_db(orig_b, cons_b)
            check("audio_render_matches_original_within_90db", d_db < -90.0, f"diff={d_db:.1f} dB")

            # Undo restores 3 original regions and playback
            mcp.call("session_undo")
            undo_regs = track_regions(mcp, tid)
            undo_b = bounce(mcp, tid, os.path.join(scratch, "undo.wav"), sr, 4.5)
            u_db = diff_db(orig_b, undo_b)
            check("audio_render_undo_restores", len(undo_regs) == 3 and u_db < -90.0, f"count={len(undo_regs)} diff={u_db:.1f} dB")

            # Partial overlap [0.5s, 3.5s] preserves audio outside the range
            mcp.call("region_consolidate", {"track_id": tid, "start": int(0.5 * sr), "end": int(3.5 * sr), "mode": "render"})
            part_regs = track_regions(mcp, tid)
            part_b = bounce(mcp, tid, os.path.join(scratch, "part.wav"), sr, 4.5)
            p_db = diff_db(orig_b, part_b)
            check("partial_overlap_preserved", len(part_regs) == 3 and p_db < -90.0, f"count={len(part_regs)} diff={p_db:.1f} dB")
            mcp.call("session_undo")
            pu_db = diff_db(orig_b, bounce(mcp, tid, os.path.join(scratch, "part_undo.wav"), sr, 4.5))
            check("partial_overlap_undo_restores", len(track_regions(mcp, tid)) == 3 and pu_db < -90.0, f"diff={pu_db:.1f} dB")

            # 4. Combine + unconsolidate round-trip, each one undo
            comb = mcp.call("region_consolidate", {"track_id": tid, "start": 0, "end": 4 * sr, "mode": "combine"})
            comb_id = comb.get("regionId", "")
            comb_regs = track_regions(mcp, tid)
            check("audio_combine_creates_one_region", comb.get("ok") is True and len(comb_regs) == 1, f"count={len(comb_regs)}")

            uncomb = mcp.call("region_unconsolidate", {"region_id": comb_id})
            uncomb_regs = track_regions(mcp, tid)
            check("audio_unconsolidate_restores_3", uncomb.get("ok") is True and len(uncomb_regs) == 3, f"count={len(uncomb_regs)}")

            mcp.call("session_undo")
            check("undo_unconsolidate_restores_compound", len(track_regions(mcp, tid)) == 1, f"count={len(track_regions(mcp, tid))}")
            mcp.call("session_undo")
            check("undo_combine_restores_originals", len(track_regions(mcp, tid)) == 3, f"count={len(track_regions(mcp, tid))}")

            # Refused while the track records (after the audio checks: recording adds a region)
            mcp.call("track_set_rec_enable", {"id": tid, "value": True})
            mcp.call("transport_set_record_enable", {"enabled": True})
            mcp.call("transport_play", {})
            time.sleep(1.0)
            e = err_msg(mcp.call_raw("region_consolidate", {"track_id": tid, "start": 0, "end": 4 * sr}))
            check("refuse_while_recording", "recording" in e.lower(), e)
            mcp.call("transport_stop", {})
            time.sleep(1.0)
            mcp.call("transport_set_record_enable", {"enabled": False})
            mcp.call("track_set_rec_enable", {"id": tid, "value": False})

        # 5. MIDI consolidation: merges notes at exact times, refuses unconsolidate, undo restores
        mcp.call("tracks_add", {"type": "midi", "name": "Synth", "count": 1})
        tl2 = mcp.call("tracks_list", {"includeHidden": True})
        mtid = next((str(tr["id"]) for tr in tl2.get("tracks", []) if tr.get("name") == "Synth"), "")
        check("create_midi_track", bool(mtid), mtid)
        if mtid:
            mcp.call("midi_region_add_bbt", {"trackId": mtid, "startBar": 1, "startBeat": 1, "endBar": 2, "endBeat": 1})
            mcp.call("midi_region_add_bbt", {"trackId": mtid, "startBar": 2, "startBeat": 1, "endBar": 3, "endBeat": 1})
            m_init = track_regions(mcp, mtid)
            r1_id = str(m_init[0].get("regionId") or m_init[0].get("id"))
            r2_id = str(m_init[1].get("regionId") or m_init[1].get("id"))
            mcp.call("midi_note_add_region_beat", {"regionId": r1_id, "note": 60, "regionBeat": 0.0, "lengthBeats": 1.0, "velocity": 100})
            mcp.call("midi_note_add_region_beat", {"regionId": r2_id, "note": 64, "regionBeat": 1.0, "lengthBeats": 1.0, "velocity": 90})
            # Plays past the region's end: heard only up to the end (beat 8)
            mcp.call("midi_note_add_region_beat", {"regionId": r2_id, "note": 67, "regionBeat": 3.5, "lengthBeats": 1.0, "velocity": 80})

            e = err_msg(mcp.call_raw("region_unconsolidate", {"region_id": r1_id}))
            check("refuse_midi_unconsolidate", "midi" in e.lower(), e)

            mcons = mcp.call("region_consolidate", {"track_id": mtid, "start_bar": 1, "end_bar": 3, "mode": "render"})
            mc_id = str(mcons.get("regionId") or "")
            mregs = track_regions(mcp, mtid)
            notes = mcp.call("midi_note_list", {"regionId": mc_id}).get("notes", [])
            got = sorted((n.get("note"), float(n.get("startRegionBeats")), float(n.get("lengthBeats"))) for n in notes)
            want = [(60, 0.0, 1.0), (64, 5.0, 1.0), (67, 7.5, 0.5)]
            check("midi_consolidate_merges_notes_exact_times", len(mregs) == 1 and got == want, f"regs={len(mregs)} notes={got}")

            mcp.call("session_undo")
            check("midi_consolidate_undo_restores", len(track_regions(mcp, mtid)) == 2, f"regs={len(track_regions(mcp, mtid))}")

            # A note trimmed off a region's start is not heard, so it is not merged
            mcp.call("midi_note_add_region_beat", {"regionId": r1_id, "note": 52, "regionBeat": 2.0, "lengthBeats": 0.5, "velocity": 70})
            mcp.call("region_resize_bbt", {"regionId": r1_id, "startBar": 1, "startBeat": 2, "endBar": 2, "endBeat": 1})
            mcons = mcp.call("region_consolidate", {"track_id": mtid, "start_bar": 1, "end_bar": 3})
            notes = mcp.call("midi_note_list", {"regionId": str(mcons.get("regionId"))}).get("notes", [])
            got = sorted((n.get("note"), float(n.get("startRegionBeats"))) for n in notes)
            want = [(52, 2.0), (64, 5.0), (67, 7.5)]
            check("midi_consolidate_skips_trimmed_notes", got == want, f"notes={got}")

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
