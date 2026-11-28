#!/usr/bin/env python3
"""Offline DSP + optional engine smoke test for HypnoMix Sampler (libs/plugins/hx-sampler.lv2).

Offline (default):
  python3 hypnomix/tests/test_hx_sampler.py

With engine smoke on port 5124:
  python3 hypnomix/tests/test_hx_sampler.py --engine hypnomix/engine/engine-dev --port 5124 --scratch /tmp/hx-sampler
"""
import argparse
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lv2host

SAMPLE_PROP = "urn:hypnomix:sampler:sample"


def write_wav_f32(path, data, sr=48000):
    """Write a float32 (IEEE float, format tag 3) stereo WAV file."""
    data = np.ascontiguousarray(data, dtype=np.float32)
    if data.ndim == 1:
        data = np.column_stack([data, data])
    n_frames, n_ch = data.shape
    raw = data.tobytes()
    with open(path, "wb") as f:
        f.write(b"RIFF")
        f.write(struct.pack("<I", 36 + len(raw)))
        f.write(b"WAVE")
        f.write(b"fmt ")
        f.write(struct.pack("<IHHIIHH", 16, 3, n_ch, sr, sr * n_ch * 4, n_ch * 4, 32))
        f.write(b"data")
        f.write(struct.pack("<I", len(raw)))
        f.write(raw)


def test_offline():
    sr = 48000
    with tempfile.TemporaryDirectory(prefix="hx-sampler-test-") as td:
        td = Path(td)

        # 1. Bit-exact at root note (gain 0 dB = 1.0, attack=0, release=0)
        n = 2048
        t = np.arange(n, dtype=np.float32)
        wav = np.column_stack([
            0.5 * np.sin(2.0 * np.pi * 440.0 * t / sr),
            0.3 * np.cos(2.0 * np.pi * 660.0 * t / sr),
        ]).astype(np.float32)
        wav_path = td / "tone.wav"
        write_wav_f32(wav_path, wav, sr)

        p = lv2host.InstrumentPlugin("hx-sampler", sr=sr, libs=["-lsndfile"])
        p.patch_set_path(SAMPLE_PROP, str(wav_path))
        p.set("root_note", 60)
        p.set("start", 0.0)
        p.set("end", 1.0)
        p.set("loop", 0)
        p.set("attack", 0.0)
        p.set("release", 0.0)
        p.set("gain", 0.0)
        p.set("one_shot", 0)

        out = p.run_midi(n + 512, [(0, bytes([0x90, 60, 127]))])
        assert np.array_equal(out[:n], wav), f"Not bit-exact at root note: max diff {np.max(np.abs(out[:n] - wav))}"
        assert np.all(out[n:] == 0.0), "Expected silence after sample end"

        # 2. +12 semitones: 2x speed, half length
        out_oct = p.run_midi(n, [(0, bytes([0x90, 72, 127]))])
        half = n // 2
        diff_oct = np.max(np.abs(out_oct[:half] - wav[0:n:2]))
        assert diff_oct < 1e-6, f"+12st mismatch: {diff_oct}"
        assert np.max(np.abs(out_oct[half:])) == 0.0, "+12st did not stop at half length"

        # 3. One-shot ignores note-off
        p.set("one_shot", 1)
        out_os = p.run_midi(n + 256, [(0, bytes([0x90, 60, 127])), (256, bytes([0x80, 60, 0]))])
        assert np.array_equal(out_os[:n], wav), "One-shot did not ignore note-off"

        # 4. Classic loop is seamless at loop point
        ramp = np.linspace(-0.8, 0.8, 1024, dtype=np.float32)
        ramp_wav = np.column_stack([ramp, ramp])
        ramp_path = td / "ramp.wav"
        write_wav_f32(ramp_path, ramp_wav, sr)
        p.patch_set_path(SAMPLE_PROP, str(ramp_path))
        p.set("one_shot", 0)
        p.set("loop", 1)
        out_loop = p.run_midi(4096, [(0, bytes([0x90, 60, 127]))])
        # Must still be playing well past 1024 frames
        assert np.max(np.abs(out_loop[2048:3072])) > 0.5, "Loop did not sustain"
        # Max sample-to-sample step across the whole looped playback must be bounded by crossfade
        max_step = float(np.max(np.abs(np.diff(out_loop[10:4096, 0]))))
        assert max_step < 0.08, f"Loop discontinuity too large: max_step={max_step}"

        # 5. 8 voices hold simultaneously (and 9th steals oldest)
        dc = np.full((1024, 2), 0.1, dtype=np.float32)
        dc_path = td / "dc.wav"
        write_wav_f32(dc_path, dc, sr)
        p.patch_set_path(SAMPLE_PROP, str(dc_path))
        p.set("loop", 0)
        p.set("one_shot", 0)
        evs_8 = [(0, bytes([0x90, 60 + k, 127])) for k in range(8)]
        out_8 = p.run_midi(256, evs_8)
        assert abs(float(out_8[10, 0]) - 0.8) < 1e-5, f"Expected 8 voices = 0.8, got {out_8[10, 0]}"
        evs_9 = [(0, bytes([0x90, 60 + k, 127])) for k in range(9)]
        p.run_midi(256, [(0, bytes([0xB0, 123, 0]))])  # all notes off
        out_9 = p.run_midi(256, evs_9)
        assert abs(float(out_9[10, 0]) - 0.8) < 1e-5, f"Expected cap at 8 voices = 0.8, got {out_9[10, 0]}"

        # 6. State save / restore
        saved = p.save_state()
        assert len(saved) == 1, f"Expected 1 saved state property, got {len(saved)}"
        p2 = lv2host.InstrumentPlugin("hx-sampler", sr=sr, libs=["-lsndfile"])
        p2.restore_state(saved)
        out_r = p2.run_midi(256, [(0, bytes([0x90, 60, 127]))])
        assert abs(float(out_r[10, 0]) - 0.1) < 1e-5, f"Restored state did not play sample: {out_r[10, 0]}"

        p.close()
        p2.close()

    # 7. Static check: zero allocations / file I/O in run() and audio helpers
    src = (lv2host.TREE / "libs" / "plugins" / "hx-sampler.lv2" / "hx-sampler.c").read_text()
    run_idx = src.index("static void\nrun (")
    deact_idx = src.index("static void\ndeactivate (")
    run_body = src[run_idx:deact_idx]
    for forbidden in ("malloc", "calloc", "realloc", "free", "sf_open", "fopen", "open("):
        assert forbidden not in run_body, f"Forbidden call '{forbidden}' found in run()"

    print("PASS offline hx-sampler tests")


def mcp_call(url, method, params=None, req_id=1):
    body = json.dumps({"jsonrpc": "2.0", "id": req_id, "method": method, "params": params or {}}).encode()
    req = urllib.request.Request(url, data=body, headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=15) as resp:
        return json.loads(resp.read().decode())


def mcp_tool(url, name, args=None, req_id=1):
    res = mcp_call(url, "tools/call", {"name": name, "arguments": args or {}}, req_id=req_id)
    assert "error" not in res, f"MCP error in {name}: {res}"
    return res["result"]


def test_engine(engine_bin, port, scratch):
    scratch = Path(scratch)
    scratch.mkdir(parents=True, exist_ok=True)
    sess_dir = scratch / "Demo"
    wav_path = scratch / "kick.wav"
    write_wav_f32(wav_path, np.full((512, 2), 0.25, dtype=np.float32), 48000)

    env = os.environ.copy()
    env["HOME"] = str(scratch / "home")
    env["HYPNOMIX_HOME"] = str(scratch / "hx-home")
    env["HYPNOMIX_APP_HOME"] = str(scratch / "hx-app-home")
    env["HYPNOMIX_DISKCARE"] = "off"
    for k in ("HOME", "HYPNOMIX_HOME", "HYPNOMIX_APP_HOME"):
        Path(env[k]).mkdir(parents=True, exist_ok=True)

    log_path = scratch / "engine.log"
    with open(log_path, "w") as logf:
        proc = subprocess.Popen(
            [str(engine_bin), "--new", "--backend", "None (Dummy)", "--port", str(port),
             "--no-websockets", str(sess_dir), "Demo"],
            stdout=logf, stderr=subprocess.STDOUT, env=env,
        )
    try:
        url = f"http://127.0.0.1:{port}/mcp"
        ready = False
        for _ in range(120):
            if log_path.exists() and "HYPNOMIX-ENGINE READY" in log_path.read_text():
                ready = True
                break
            if proc.poll() is not None:
                break
            time.sleep(0.5)
        assert ready, f"Engine did not become ready. Log:\n{log_path.read_text()}"

        # 1. plugin_list_available lists HypnoMix Sampler
        avail = mcp_tool(url, "plugin_list_available", {"search": "HypnoMix Sampler"}, req_id=2)
        sc = avail.get("structuredContent") or {}
        plugins = sc.get("plugins") or []
        match = [pl for pl in plugins if "urn:hypnomix:sampler" in str(pl.get("uniqueId", "")) or
                 pl.get("name") == "HypnoMix Sampler"]
        assert match, f"HypnoMix Sampler not found in plugin_list_available: {avail}"
        plugin_id = match[0]["pluginId"]

        # 2. Add MIDI track and add HypnoMix Sampler via plugin_add_by_plugin_id
        tr = mcp_tool(url, "track_add_midi", {"name": "SamplerTrack"}, req_id=3)
        track_id = (tr.get("structuredContent") or {}).get("id") or (tr.get("structuredContent") or {}).get("trackId")
        assert track_id, f"Could not get MIDI track id: {tr}"

        added = mcp_tool(url, "plugin_add_by_plugin_id", {"trackId": track_id, "pluginId": plugin_id}, req_id=4)
        plugin_idx = (added.get("structuredContent") or {}).get("pluginIndex", 0)

        # 3. Set sample path via plugin_set_property
        prop_res = mcp_tool(url, "plugin_set_property", {
            "trackId": track_id,
            "pluginIndex": plugin_idx,
            "propertyUri": SAMPLE_PROP,
            "value": str(wav_path),
            "valueType": "path",
        }, req_id=5)
        assert (prop_res.get("structuredContent") or {}).get("propertyUri") == SAMPLE_PROP

        print("PASS engine smoke hx-sampler test")
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=None)
    ap.add_argument("--port", type=int, default=5124)
    ap.add_argument("--scratch", default=None)
    args = ap.parse_args()

    test_offline()
    if args.engine:
        scratch = args.scratch or tempfile.mkdtemp(prefix="hx-sampler-eng-")
        test_engine(args.engine, args.port, scratch)


if __name__ == "__main__":
    main()
