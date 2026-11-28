#!/usr/bin/env python3
"""Region extras & track delay over MCP: region/rename, region/consolidate, track/set_delay.

  region_tools_test.py [--engine hypnomix/engine/engine-dev] [--port 5005] [--scratch DIR] [--keep]

A new session "Demo" on the Dummy backend (48 kHz). Checks:
  rename       region/rename + session/undo restores original name
  consolidate  refuses empty range; consolidates two tone regions into one whose bounce
               matches the two originals within 1e-6; session/undo brings both back
  delay        track/set_delay +10 ms and -10 ms shift the track's bounce by +/-480 samples
               at 48 kHz; refusals outside -1000..1000 ms; track/get_info reports delayMs
  persist      save, stop, reopen: delayMs and regions survive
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

    def error(self, name, args=None):
        res = self.raw(name, args)
        if "error" in res:
            return res["error"].get("message", "error")
        return json.dumps(res["result"].get("content")) if res["result"].get("isError") else ""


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
            print(line.strip(), flush=True)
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


def write_tone_wav(path, freq_hz, n_samples, sr=48000, amp=0.5):
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(sr)
        frames = bytearray()
        for i in range(n_samples):
            val = int(round(amp * 32767.0 * math.sin(2.0 * math.pi * freq_hz * i / sr)))
            frames += struct.pack("<h", max(-32768, min(32767, val)))
        wf.writeframes(frames)


def read_wav_float(path):
    """Read a 16-bit/24-bit/32-bit-float WAV into a list of mono floats (channel 0)."""
    data = Path(path).read_bytes()
    assert data[:4] == b"RIFF" and data[8:12] == b"WAVE", f"Not WAV: {path}"
    pos = 12
    fmt = ch = bits = None
    raw = None
    while pos + 8 <= len(data):
        cid = data[pos:pos + 4]
        csz = struct.unpack_from("<I", data, pos + 4)[0]
        body = data[pos + 8:pos + 8 + csz]
        if cid == b"fmt ":
            fmt, ch = struct.unpack_from("<HH", body, 0)
            bits = struct.unpack_from("<H", body, 14)[0]
        elif cid == b"data":
            raw = body
        pos += 8 + csz + (csz & 1)
    assert raw is not None and fmt is not None, f"Incomplete WAV: {path}"
    out = []
    if fmt == 3 and bits == 32:
        step = 4 * ch
        for off in range(0, len(raw) - step + 1, step):
            out.append(struct.unpack_from("<f", raw, off)[0])
    elif fmt == 1 and bits == 16:
        step = 2 * ch
        for off in range(0, len(raw) - step + 1, step):
            out.append(struct.unpack_from("<h", raw, off)[0] / 32768.0)
    elif fmt == 1 and bits == 24:
        step = 3 * ch
        for off in range(0, len(raw) - step + 1, step):
            b0, b1, b2 = raw[off], raw[off + 1], raw[off + 2]
            v = b0 | (b1 << 8) | (b2 << 16)
            if v & 0x800000:
                v -= 0x1000000
            out.append(v / 8388608.0)
    else:
        raise ValueError(f"Unsupported WAV format fmt={fmt} bits={bits}")
    return out


def bounce_track(mcp, track_id, start_s, end_s, out_dir, name):
    out_path = Path(out_dir) / f"{name}.wav"
    res = mcp.call("track/bounce", {
        "track_id": track_id,
        "start_samples": start_s,
        "end_samples": end_s,
        "path": str(out_path),
        "bit_depth": 32,
        "wait_ms": 30000,
    }, timeout=60)
    path = res.get("path") or str(out_path)
    assert path and Path(path).exists(), f"Bounce file missing: {res}"
    return read_wav_float(path)


def max_abs_diff(a, b):
    n = min(len(a), len(b))
    assert n > 0, "Empty comparison"
    return max(abs(a[i] - b[i]) for i in range(n))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=str(TOP / "hypnomix/engine/engine-dev"))
    ap.add_argument("--port", type=int, default=5005)
    ap.add_argument("--scratch", default="")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    tmp_created = False
    if args.scratch:
        scr = Path(args.scratch)
        scr.mkdir(parents=True, exist_ok=True)
    else:
        scr = Path(tempfile.mkdtemp(prefix="hx-region-tools-"))
        tmp_created = True

    sdir = scr / "Demo"
    if sdir.exists():
        shutil.rmtree(sdir)
    tones_dir = scr / "tones"
    bounces_dir = scr / "bounces"
    tones_dir.mkdir(parents=True, exist_ok=True)
    bounces_dir.mkdir(parents=True, exist_ok=True)
    log = scr / "engine.log"

    sr = 48000
    tone1 = tones_dir / "tone440.wav"
    tone2 = tones_dir / "tone660.wav"
    write_tone_wav(tone1, 440.0, 24000, sr=sr)
    write_tone_wav(tone2, 660.0, 24000, sr=sr)

    eng = start(args.engine, ["--new", str(sdir), "Demo"], args.port, log)
    if not check("engine_start", eng is not None, f"see {log}"):
        sys.exit(1)

    try:
        mcp = MCP(args.port)

        # Create an audio track "Lead" and import two regions back-to-back at 48000
        added = mcp.call("tracks/add", {"type": "audio", "name": "Lead", "count": 1, "channels": 1})
        tracks = added.get("created", {}).get("routes") or added.get("tracks") or added.get("routes") or []
        track_id = str(tracks[0]["id"]) if tracks else None
        check("track_created", bool(track_id), added)

        mcp.call("session_import_audio", {
            "paths": [str(tone1), str(tone2)],
            "mode": "to_track",
            "track_id": track_id,
            "position_samples": 48000,
        }, timeout=120)
        regs = mcp.call("track/get_regions", {"id": track_id}).get("regions", [])
        check("two_regions_imported", len(regs) == 2, regs)
        r1 = sorted(regs, key=lambda r: r.get("positionSamples", r.get("position", 0)))[0]
        r1_id = str(r1.get("regionId") or r1.get("id"))
        r1_orig_name = r1["name"]

        # 1. region/rename + undo
        ren = mcp.call("region/rename", {"region_id": r1_id, "name": "LeadVerse"})
        check("region_rename_reply", ren.get("name") == "LeadVerse" and ren.get("oldName") == r1_orig_name, ren)
        regs_after_ren = mcp.call("track/get_regions", {"id": track_id}).get("regions", [])
        r1_now = next((r for r in regs_after_ren if str(r.get("regionId") or r.get("id")) == r1_id), None)
        check("region_rename_applied", r1_now is not None and r1_now["name"] == "LeadVerse", r1_now)

        mcp.call("session/undo")
        regs_after_undo = mcp.call("track/get_regions", {"id": track_id}).get("regions", [])
        r1_undone = next((r for r in regs_after_undo if str(r.get("regionId") or r.get("id")) == r1_id), None)
        check("region_rename_undo", r1_undone is not None and r1_undone["name"] == r1_orig_name, r1_undone)

        # 2. region/consolidate: refuse empty range, bounce before, consolidate, bounce after, compare, undo
        err_empty = mcp.error("region/consolidate", {"track_id": track_id, "start_sample": 0, "end_sample": 24000})
        check("consolidate_refuse_empty", bool(err_empty), err_empty)

        before = bounce_track(mcp, track_id, 48000, 96000, bounces_dir, "before")
        cons = mcp.call("region/consolidate", {
            "track_id": track_id, "start_sample": 48000, "end_sample": 96000, "name": "LeadConsolidated"
        })
        check("consolidate_reply", cons.get("name") == "LeadConsolidated" and cons.get("undoable") is True, cons)
        regs_cons = mcp.call("track/get_regions", {"id": track_id}).get("regions", [])
        check("consolidate_one_region", len(regs_cons) == 1 and regs_cons[0]["name"] == "LeadConsolidated", regs_cons)

        after = bounce_track(mcp, track_id, 48000, 96000, bounces_dir, "after")
        diff = max_abs_diff(before, after)
        check("consolidate_matches_originals", diff <= 1e-6, f"max_abs_diff={diff}")

        mcp.call("session/undo")
        regs_undone = mcp.call("track/get_regions", {"id": track_id}).get("regions", [])
        check("consolidate_undo_restores_two", len(regs_undone) == 2, regs_undone)

        # 3. track/set_delay: refusals, +10 ms (+480 samples), -10 ms (-480 samples)
        check("delay_refuse_high", bool(mcp.error("track/set_delay", {"track_id": track_id, "ms": 1001})))
        check("delay_refuse_low", bool(mcp.error("track/set_delay", {"track_id": track_id, "ms": -1001})))

        dpos = mcp.call("track/set_delay", {"track_id": track_id, "ms": 10.0})
        check("delay_pos_reply", dpos.get("delayMs") == 10.0 and dpos.get("delaySamples") == 480, dpos)
        tinfo = mcp.call("track/get_info", {"id": track_id})
        check("delay_in_track_info", tinfo.get("delayMs") == 10.0, tinfo)

        b_pos = bounce_track(mcp, track_id, 48000, 96000, bounces_dir, "delay_pos")
        # +480 samples delay: b_pos[480:] should match before[:-480]
        diff_pos = max_abs_diff(b_pos[480:], before[:-480])
        check("delay_pos_bounce_shift", diff_pos <= 1e-5, f"max_abs_diff={diff_pos}")

        dneg = mcp.call("track/set_delay", {"track_id": track_id, "ms": -10.0})
        check("delay_neg_reply", dneg.get("delayMs") == -10.0 and dneg.get("delaySamples") == -480, dneg)
        b_neg = bounce_track(mcp, track_id, 48000, 96000, bounces_dir, "delay_neg")
        # -480 samples delay: b_neg[:-480] should match before[480:]
        diff_neg = max_abs_diff(b_neg[:-480], before[480:])
        check("delay_neg_bounce_shift", diff_neg <= 1e-5, f"max_abs_diff={diff_neg}")

        # 4. Save and reopen
        mcp.call("session/save")
    finally:
        stop(eng)

    eng2 = start(args.engine, [str(sdir / "Demo.ardour")], args.port, log)
    if not check("engine_reopen", eng2 is not None, f"see {log}"):
        sys.exit(fail)

    try:
        mcp2 = MCP(args.port)
        tinfo2 = mcp2.call("track/get_info", {"id": track_id})
        check("persist_delay_ms", tinfo2.get("delayMs") == -10.0, tinfo2)
        regs2 = mcp2.call("track/get_regions", {"id": track_id}).get("regions", [])
        check("persist_regions", len(regs2) == 2, regs2)
    finally:
        stop(eng2)
        if tmp_created and not args.keep:
            shutil.rmtree(scr, ignore_errors=True)

    print(f"\n# {ok} passed, {fail} failed", flush=True)
    sys.exit(fail)


if __name__ == "__main__":
    main()
