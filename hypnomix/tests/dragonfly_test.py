#!/usr/bin/env python3
"""Tests for bundled Dragonfly Reverb LV2 plug-ins (r26-eng-dragonfly-bundle).

With a private HOME (and isolated HYPNOMIX_* env vars, HYPNOMIX_DISKCARE=off), checks:
  1. plugin_list_available lists all four Dragonfly reverbs (Hall, Room, Plate, Early Reflections).
  2. plugin_add_by_plugin_id loads Dragonfly Hall Reverb on an audio track.
  3. plugin_get_description shows its controls.
  4. Bouncing a short click through it gives a reverb tail that is longer and not silent
     compared with the dry click.

Skipped (exit 0) if the four Dragonfly .lv2 bundles are not present in --lv2-dir
(default: <repo>/build/libs/LV2).
"""
import argparse
import json
import math
import os
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time
import urllib.request
import wave
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOP = HERE.parent.parent

BUNDLES = [
    "DragonflyHallReverb.lv2",
    "DragonflyRoomReverb.lv2",
    "DragonflyPlateReverb.lv2",
    "DragonflyEarlyReflections.lv2",
]
EXPECTED_NAMES = [
    "Dragonfly Hall Reverb",
    "Dragonfly Room Reverb",
    "Dragonfly Plate Reverb",
    "Dragonfly Early Reflections",
]

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=str(TOP / "hypnomix" / "engine" / "engine-dev"))
ap.add_argument("--lv2-dir", default=str(TOP / "build" / "libs" / "LV2"))
ap.add_argument("--port", type=int, default=5162)
ap.add_argument("--scratch", default=None)
a = ap.parse_args()

lv2_dir = Path(a.lv2_dir).resolve()
missing = [b for b in BUNDLES if not (lv2_dir / b).is_dir()]
if missing:
    print(f"SKIP dragonfly_test: missing LV2 bundles in {lv2_dir}: {', '.join(missing)}")
    sys.exit(0)

FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


def write_click_wav(path, sr=48000, duration_s=1.0):
    """Write a stereo 16-bit WAV with a short 2 ms click at 50 ms and silence after."""
    n_frames = int(sr * duration_s)
    click_start = int(0.05 * sr)
    click_len = int(0.002 * sr)
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(sr)
        frames = bytearray()
        for i in range(n_frames):
            if click_start <= i < click_start + click_len:
                # 1 kHz burst with Hann window
                t = (i - click_start) / click_len
                v = 0.8 * math.sin(2.0 * math.pi * 1000.0 * (i - click_start) / sr) * (0.5 - 0.5 * math.cos(2.0 * math.pi * t))
                s = max(-32767, min(32767, int(v * 32767)))
            else:
                s = 0
            frames += struct.pack("<hh", s, s)
        wf.writeframes(bytes(frames))


def read_wav_samples(path):
    """Return (sr, list_of_peak_per_frame_float_0_to_1)."""
    with wave.open(str(path), "rb") as wf:
        sr = wf.getframerate()
        ch = wf.getnchannels()
        sw = wf.getsampwidth()
        raw = wf.readframes(wf.getnframes())
    if sw == 2:
        fmt = f"<{len(raw) // 2}h"
        vals = struct.unpack(fmt, raw)
        scale = 32768.0
    elif sw == 3:
        vals = []
        for i in range(0, len(raw), 3):
            b = raw[i:i + 3]
            v = int.from_bytes(b + (b"\xff" if b[2] & 0x80 else b"\x00"), "little", signed=True)
            vals.append(v)
        scale = 8388608.0
    else:
        raise RuntimeError(f"unsupported sample width {sw}")
    peaks = []
    for i in range(0, len(vals), ch):
        peaks.append(max(abs(vals[i + c]) for c in range(ch)) / scale)
    return sr, peaks


def tail_stats(sr, peaks, after_s=0.10, threshold=1e-3):
    """Measure RMS and last audible frame (in seconds) after `after_s`."""
    start = int(after_s * sr)
    tail = peaks[start:]
    if not tail:
        return 0.0, 0.0
    rms = math.sqrt(sum(x * x for x in tail) / len(tail))
    last_idx = 0
    for idx in range(len(peaks) - 1, -1, -1):
        if peaks[idx] > threshold:
            last_idx = idx
            break
    return rms, last_idx / sr


scratch = Path(os.path.abspath(a.scratch or tempfile.mkdtemp(prefix="dragonfly-test-")))
scratch.mkdir(parents=True, exist_ok=True)
home_dir = scratch / "home"
hx_home = scratch / "hx_home"
hx_app = scratch / "hx_app"
hx_user = scratch / "hx_user"
vst3_dir = scratch / "vst3"
vst2_dir = scratch / "vst2"
session_dir = scratch / "DragonflyDemo"
for d in (home_dir, hx_home, hx_app, hx_user, vst3_dir, vst2_dir):
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True, exist_ok=True)
shutil.rmtree(session_dir, ignore_errors=True)

click_wav = scratch / "click.wav"
dry_wav = scratch / "dry.wav"
wet_wav = scratch / "wet.wav"
write_click_wav(click_wav, sr=48000, duration_s=0.5)

env = dict(os.environ)
env.update({
    "HOME": str(home_dir),
    "HYPNOMIX_HOME": str(hx_home),
    "HYPNOMIX_APP_HOME": str(hx_app),
    "HYPNOMIX_USER_HOME": str(hx_user),
    "HYPNOMIX_DISKCARE": "off",
    "HYPNOMIX_VST3_PATH": str(vst3_dir),
    "HYPNOMIX_VST2_PATH": str(vst2_dir),
    "LV2_PATH": str(lv2_dir),
})

out_path = scratch / "engine.out"
err_path = scratch / "engine.err"
cmd = [str(Path(a.engine).resolve()), "--new", "--backend", "None (Dummy)", "--port", str(a.port), "--no-websockets", str(session_dir), "DragonflyDemo"]
proc = subprocess.Popen(cmd, env=env, cwd=str(scratch), stdout=open(out_path, "w"), stderr=open(err_path, "w"))

N = [0]


def tool(name, arguments=None, timeout=120):
    N[0] += 1
    body = json.dumps({
        "jsonrpc": "2.0",
        "id": N[0],
        "method": "tools/call",
        "params": {"name": name, "arguments": arguments or {}},
    }).encode()
    req = urllib.request.Request(
        f"http://127.0.0.1:{a.port}/mcp",
        data=body,
        headers={"Content-Type": "application/json", "Accept": "application/json, text/event-stream"},
    )
    r = json.loads(urllib.request.urlopen(req, timeout=timeout).read())
    if "error" in r:
        return None, r["error"].get("message", str(r["error"]))
    res = r.get("result", {})
    if res.get("isError"):
        return None, json.dumps(res)[:400]
    return res.get("structuredContent", res), None


try:
    ready = False
    t0 = time.time()
    while time.time() - t0 < 120:
        if out_path.exists() and "HYPNOMIX-ENGINE READY" in out_path.read_text():
            ready = True
            break
        if proc.poll() is not None:
            break
        time.sleep(0.2)
    check("engine starts with private HOME and Dragonfly LV2_PATH", ready,
          (out_path.read_text() + err_path.read_text())[-400:] if not ready else "")

    if ready:
        # 1. plugin_list_available lists all four reverbs
        lst, err = tool("plugin_list_available", {"search": "Dragonfly"})
        plugins = (lst or {}).get("plugins", []) if err is None else []
        by_name = {p.get("name"): p for p in plugins}
        found_names = [n for n in EXPECTED_NAMES if n in by_name]
        check("plugin_list_available lists all four Dragonfly reverbs",
              err is None and len(found_names) == 4,
              f"found={found_names}" if err is None else err)

        if "Dragonfly Hall Reverb" in by_name:
            hall_id = by_name["Dragonfly Hall Reverb"].get("pluginId") or by_name["Dragonfly Hall Reverb"].get("id")

            # Import the short click onto a new audio track
            imp, imp_err = tool("session_import_audio", {"paths": [str(click_wav)], "names": ["Click"]})
            track_id = imp["imported"][0]["trackId"] if (imp_err is None and imp and imp.get("imported")) else None
            check("imported click audio onto audio track", track_id is not None, imp_err or str(track_id))

            if track_id is not None:
                # Dry bounce first (2 seconds at 48 kHz = 96000 samples)
                dry_res, dry_err = tool("session_export_mix", {
                    "path": str(dry_wav),
                    "start_samples": 0,
                    "end_samples": 96000,
                    "bit_depth": 16,
                    "wait_ms": 60000,
                })
                check("dry click bounce completed",
                      dry_err is None and dry_res and dry_res.get("state") == "done" and dry_wav.is_file(),
                      dry_err or json.dumps(dry_res)[:200])

                # 2. plugin_add_by_plugin_id loads Dragonfly Hall on the audio track
                add_res, add_err = tool("plugin_add_by_plugin_id", {"id": track_id, "pluginId": hall_id})
                plugin_idx = add_res.get("pluginIndex") if (add_err is None and add_res) else None
                check("plugin_add_by_plugin_id loads Dragonfly Hall Reverb",
                      add_err is None and plugin_idx is not None,
                      add_err or json.dumps(add_res)[:200])

                if plugin_idx is not None:
                    # 3. plugin_get_description shows its controls
                    desc, desc_err = tool("plugin_get_description", {"id": track_id, "pluginIndex": plugin_idx})
                    params = (desc or {}).get("parameters", []) if desc_err is None else []
                    param_names = [p.get("label") or p.get("name", "") for p in params]
                    check("plugin_get_description shows Dragonfly Hall controls",
                          desc_err is None and len(params) >= 5,
                          desc_err or f"{len(params)} params: {param_names[:8]}")

                    # 4. Wet bounce through Dragonfly Hall
                    wet_res, wet_err = tool("session_export_mix", {
                        "path": str(wet_wav),
                        "start_samples": 0,
                        "end_samples": 96000,
                        "bit_depth": 16,
                        "wait_ms": 60000,
                    })
                    check("wet click bounce completed",
                          wet_err is None and wet_res and wet_res.get("state") == "done" and wet_wav.is_file(),
                          wet_err or json.dumps(wet_res)[:200])

                    if dry_wav.is_file() and wet_wav.is_file():
                        sr_d, peaks_d = read_wav_samples(dry_wav)
                        sr_w, peaks_w = read_wav_samples(wet_wav)
                        dry_rms, dry_end = tail_stats(sr_d, peaks_d)
                        wet_rms, wet_end = tail_stats(sr_w, peaks_w)
                        check("wet reverb tail is longer and not silent compared with dry click",
                              wet_rms > 1e-4 and wet_rms > dry_rms * 5.0 and wet_end > dry_end + 0.1,
                              f"dry_rms={dry_rms:.6f} dry_end={dry_end:.3f}s | wet_rms={wet_rms:.6f} wet_end={wet_end:.3f}s")
finally:
    if proc.poll() is None:
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(30)
        except subprocess.TimeoutExpired:
            proc.kill()

print(f"\n{len(PASSES)} passed, {len(FAILS)} failed  (scratch {scratch})")
sys.exit(len(FAILS))
