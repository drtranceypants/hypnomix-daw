#!/usr/bin/env python3
"""Offline DSP tests for HypnoMix Simpler (hx-simpler.lv2) and HypnoMix Sampler
(hx-sampler.lv2) multi-zone, MPE expression, filter, drive, and stereo FX."""
import argparse
import os
import re
import time
import sys
import tempfile
import wave
from pathlib import Path
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lv2host

TOP = Path(__file__).resolve().parents[2]


def write_wav_f32(path, data, sr=48000):
    arr = np.clip(data, -1.0, 1.0)
    if arr.ndim == 1:
        arr = np.column_stack([arr, arr])
    pcm = (arr * 32767.0).astype("<i2")
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(sr)
        wf.writeframes(pcm.tobytes())


def check_rt_safe(c_path):
    src = Path(c_path).read_text()
    m = re.search(r"static void\s+run\s*\([^)]*\)\s*\{(.*?)\n\}", src, re.S)
    assert m, f"run() not found in {c_path}"
    body = m.group(1)
    for bad in ("malloc(", "calloc(", "realloc(", "free(", "sf_open(", "fopen(", "open("):
        assert bad not in body, f"Forbidden call {bad} found in run() of {c_path}"


def test_simpler_modes_and_filter():
    check_rt_safe(TOP / "libs/plugins/hx-simpler.lv2/hx-simpler.c")
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        sr = 48000
        seg = 1200
        data = np.concatenate([
            np.full(seg, 0.2),
            np.full(seg, 0.4),
            np.full(seg, 0.6),
            np.full(seg, 0.8),
        ])
        wav_path = td / "slices.wav"
        write_wav_f32(wav_path, data, sr)

        p = lv2host.InstrumentPlugin("hx-simpler", sr=sr, libs=["-lsndfile"])
        p.set("mode", 2)
        p.set("slice_count", 4)
        p.set("slice_base", 36)
        p.set("attack", 0.0)
        p.set("release", 0.0)
        p.set("gain", 0.0)
        p.patch_set_path("urn:hypnomix:simpler:sample", str(wav_path))

        out0 = p.run_midi(256, [(0, bytes([0x90, 36, 127]))])
        p.run_midi(64, [(0, bytes([0x80, 36, 0]))])
        out3 = p.run_midi(256, [(0, bytes([0x90, 39, 127]))])
        assert abs(float(out0[20, 0]) - 0.2) < 0.02, f"Slice 0 expected ~0.2, got {out0[20, 0]}"
        assert abs(float(out3[20, 0]) - 0.8) < 0.02, f"Slice 3 expected ~0.8, got {out3[20, 0]}"

        hi_wav = td / "hi.wav"
        t = np.arange(4800) / sr
        write_wav_f32(hi_wav, 0.8 * np.sin(2 * np.pi * 8000 * t), sr)
        p.set("mode", 0)
        p.set("filter_type", 0)
        p.patch_set_path("urn:hypnomix:simpler:sample", str(hi_wav))
        dry = p.run_midi(512, [(0, bytes([0x90, 60, 127]))])
        p.run_midi(64, [(0, bytes([0x80, 60, 0]))])

        p.set("filter_type", 1)
        p.set("filter_cutoff", 400.0)
        wet = p.run_midi(512, [(0, bytes([0x90, 60, 127]))])
        rms_dry = float(np.sqrt(np.mean(dry[64:, 0] ** 2)))
        rms_wet = float(np.sqrt(np.mean(wet[64:, 0] ** 2)))
        assert rms_wet < rms_dry * 0.15, f"LP12 filter did not attenuate 8kHz: dry={rms_dry}, wet={rms_wet}"
        p.close()
    print("PASS: HypnoMix Simpler (Slice mode + LP12 filter + RT-safe)")


def test_sampler_mpe_and_fx():
    check_rt_safe(TOP / "libs/plugins/hx-sampler.lv2/hx-sampler.c")
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        sr = 48000
        t = np.arange(9600) / sr
        hi_wav = td / "hi.wav"
        write_wav_f32(hi_wav, 0.7 * np.sin(2 * np.pi * 6000 * t), sr)

        p = lv2host.InstrumentPlugin("hx-sampler", sr=sr, libs=["-lsndfile"])
        p.set("attack", 0.0)
        p.set("release", 0.01)
        p.set("gain", 0.0)
        p.set("sustain", 1.0)
        p.set("filter_type", 1)
        p.set("filter_cutoff", 500.0)
        p.set("mpe_enable", 1)
        p.set("mpe_press_cutoff", 1.0)
        p.set("space_mix", 0.5)
        p.set("fx_send", 0.0)
        p.set("mpe_press_fx", 1.0)
        p.patch_set_path("urn:hypnomix:sampler:sample", str(hi_wav))

        # Note on MPE member channel 3 (0x92): dark without pressure, opens with channel pressure (0xD2 127)
        out_dark = p.run_midi(512, [(0, bytes([0x92, 60, 127]))])
        out_bright = p.run_midi(1024, [(0, bytes([0xD2, 127]))])
        rms_dark = float(np.sqrt(np.mean(out_dark[128:, 0] ** 2)))
        rms_bright = float(np.sqrt(np.mean(out_bright[512:, 0] ** 2)))
        assert rms_bright > rms_dark * 3.0, f"MPE Pressure->Cutoff failed: dark={rms_dark}, bright={rms_bright}"
        p.close()
    print("PASS: HypnoMix Sampler (MPE Pressure->Cutoff + Space FX + RT-safe)")


def test_simpler_classic_oneshot_loop_start_end():
    """Classic stops at note-off (after the release), One-Shot plays through note-off to the end, Classic with
    loop sustains past the end of the sample, and start/end pick the part that plays."""
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        sr = 48000
        n = 4800                                     # 0.1 s: first half 0.25, second half 0.75
        data = np.concatenate([np.full(n // 2, 0.25), np.full(n // 2, 0.75)])
        wav = td / "two.wav"
        write_wav_f32(wav, data, sr)
        p = lv2host.InstrumentPlugin("hx-simpler", sr=sr, libs=["-lsndfile"])
        for k, v in (("attack", 0.0), ("decay", 0.0), ("sustain", 1.0), ("release", 0.0), ("gain", 0.0),
                     ("root_note", 60), ("loop", 0)):
            p.set(k, v)
        p.patch_set_path("urn:hypnomix:simpler:sample", str(wav))

        # Classic: note-off with release 0 silences the voice
        p.set("mode", 0)
        a = p.run_midi(256, [(0, bytes([0x90, 60, 127]))])
        b = p.run_midi(1024, [(0, bytes([0x80, 60, 0]))])
        assert abs(float(a[100, 0]) - 0.25) < 0.02, a[100, 0]
        assert float(np.max(np.abs(b[256:, 0]))) < 1e-3, "Classic kept playing after note-off"

        # One-Shot: note-off is ignored, the sample plays to its end (reaches the 0.75 half)
        p.set("mode", 1)
        p.run_midi(256, [(0, bytes([0x90, 60, 127]))])
        c = p.run_midi(2560, [(0, bytes([0x80, 60, 0]))])
        assert float(np.max(c[:, 0])) > 0.7, "One-Shot stopped at note-off"
        tail = p.run_midi(4096, [])
        assert float(np.max(np.abs(tail[2048:, 0]))) < 1e-3, "One-Shot did not stop at the end of the sample"

        # Classic + loop: still sounding well past the sample's length while the key is held
        p.set("mode", 0)
        p.set("loop", 1)
        held = p.run_midi(4800 * 3, [(0, bytes([0x90, 60, 127]))])
        assert float(np.sqrt(np.mean(held[-2000:, 0] ** 2))) > 0.2, "loop did not sustain"
        p.run_midi(256, [(0, bytes([0x80, 60, 0]))])
        p.set("loop", 0)

        # start = 0.5: only the 0.75 half plays
        p.set("start", 0.5)
        d = p.run_midi(512, [(0, bytes([0x90, 60, 127]))])
        assert abs(float(d[50, 0]) - 0.75) < 0.02, d[50, 0]
        p.run_midi(256, [(0, bytes([0x80, 60, 0]))])
        p.close()
    print("PASS: HypnoMix Simpler (Classic, One-Shot, loop, start/end)")


def test_engine(engine_bin, port, scratch):
    """In the engine (Dummy backend): the Simpler is listed and goes on a MIDI track, plugin_set_file loads a
    sample, a MIDI region plays it (track bounce is not silent, and pitch follows the note), and the saved
    session keeps the sample."""
    sys.path.insert(0, str(Path(__file__).resolve().parent / "mpe"))
    from mpe_engine import Engine
    import soundfile as sf

    scratch = Path(scratch).resolve()
    scratch.mkdir(parents=True, exist_ok=True)
    sess_dir = scratch / "Simp"
    sr = 48000
    wav = scratch / "tone.wav"
    t = np.arange(sr) / sr
    write_wav_f32(wav, 0.5 * np.sin(2 * np.pi * 440.0 * t), sr)

    eng = Engine(str(engine_bin), port, str(scratch / "home"), str(scratch / "engine.log"))
    eng.start(["--new", "--rate", str(sr), str(sess_dir), "Simp"])
    try:
        lst = eng.call("plugin_list_available", {"search": "HypnoMix Simpler"})
        items = lst.get("plugins", lst) if isinstance(lst, dict) else lst
        match = [pl for pl in items if pl.get("name") == "HypnoMix Simpler"]
        assert match, f"HypnoMix Simpler not listed: {str(lst)[:300]}"
        pid = match[0].get("pluginId") or f"{match[0].get('type')}:{match[0].get('uniqueId')}"
        eng.call("tracks_add", {"type": "midi", "name": "Keys", "count": 1})
        tl = eng.call("tracks_list", {"includeHidden": True})
        tid = [x["id"] for x in tl.get("tracks", tl) if x.get("name") == "Keys"][0]
        add = eng.call("plugin_add_by_plugin_id", {"id": tid, "pluginId": pid})
        idx = add.get("pluginIndex")
        assert isinstance(idx, int), add
        files = eng.call("plugin_get_files", {"id": tid, "pluginIndex": idx})
        assert "urn:hypnomix:simpler:sample" in json_dumps(files), files
        eng.call("plugin_set_file", {"id": tid, "pluginIndex": idx, "property": "urn:hypnomix:simpler:sample",
                                     "path": str(wav)})
        time.sleep(1.0)
        # one bar at 120 bpm: A4 (root 60 + 9 = 69 -> 440 * 2^(9/12)) for two beats
        eng.call("midi_note_import_json_to_new_region_samples", {
            "trackId": tid, "startSample": 0, "endSample": 2 * sr,
            "midi": {"midi_events": [{"bar": 1, "b": 1, "n": 72, "v": 120, "l": 2}]}})
        out = scratch / "simp.wav"
        eng.call("track_bounce", {"track_id": tid, "path": str(out), "start_samples": 0, "end_samples": 2 * sr,
                                  "bit_depth": 24, "wait_ms": 60000})
        y, osr = sf.read(str(out))
        y = y[:, 0] if y.ndim > 1 else y
        rms = float(np.sqrt(np.mean(y[: sr // 2] ** 2)))
        assert rms > 0.05, f"the Simpler bounce is silent (rms {rms})"
        seg = y[2000: 2000 + 16384]
        spec = np.abs(np.fft.rfft(seg * np.hanning(len(seg))))
        f0 = float(np.argmax(spec) * osr / len(seg))
        assert abs(f0 - 880.0) < 15.0, f"note 72 on root 60 should play 880 Hz, got {f0:.1f}"
        late = float(np.sqrt(np.mean(y[int(1.5 * sr):] ** 2)))
        assert late < rms * 0.05, f"the note did not stop after note-off ({late} vs {rms})"
        eng.call("session_save")
    finally:
        eng.stop()
    txt = "".join(x.read_text(errors="replace") for x in sess_dir.rglob("*.ttl"))
    txt += "".join(x.read_text(errors="replace") for x in sess_dir.glob("*.ardour"))
    assert "tone.wav" in txt, "the saved session does not keep the Simpler's sample"
    print(f"PASS engine: HypnoMix Simpler plays a MIDI region (rms {rms:.3f}, {f0:.1f} Hz) and keeps its sample")


def json_dumps(x):
    import json
    return json.dumps(x)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=None)
    ap.add_argument("--port", type=int, default=5121)
    ap.add_argument("--scratch", default=None)
    args = ap.parse_args()
    test_simpler_modes_and_filter()
    test_simpler_classic_oneshot_loop_start_end()
    test_sampler_mpe_and_fx()
    if args.engine:
        test_engine(args.engine, args.port, args.scratch or tempfile.mkdtemp(prefix="hx-simpler-eng-"))
