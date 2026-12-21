#!/usr/bin/env python3
"""Offline DSP + optional engine smoke test for HypnoMix Sampler (libs/plugins/hx-sampler.lv2).

Offline (default):
  python3 hypnomix/tests/test_hx_sampler.py

With engine smoke on port 5124:
  python3 hypnomix/tests/test_hx_sampler.py --engine hypnomix/engine/engine-dev --port 5124 --scratch /tmp/hx-sampler
"""
import argparse
import os
import struct
import sys
import tempfile
import time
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


ZONES_PROP = "urn:hypnomix:sampler:zones"
ZONE_KEY0 = 30


def zone_level(i):
    return 0.01 * (i + 1)


def make_large_zone_table(root, sr=48000):
    """64 zones (the sampler's maximum), one key each, every sample a DC level of its own, under long
    folder and file names so the table is ~40 KB (real zone tables with long iCloud paths run 1-9 KB)."""
    d = Path(root) / ("zone-folder-" + "a" * 180) / ("second-level-" + "b" * 180)
    d.mkdir(parents=True, exist_ok=True)
    lines, paths = [], []
    for i in range(64):
        wav = d / (f"zone{i:02d}-" + "c" * 160 + ".wav")
        write_wav_f32(wav, np.full((4096, 2), zone_level(i), dtype=np.float32), sr)
        key = ZONE_KEY0 + i
        # path|lo_key|hi_key|root_key|lo_vel|hi_vel|rr_group|rr_idx|gain_db|pan|tune_cents|start|end|loop
        lines.append(f"{wav}|{key}|{key}|{key}|0|127|0|0|0|0|0|0|1|0")
        paths.append(str(wav))
    return "\n".join(lines), paths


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
        p.set("voices", 8)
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

    # 7. A large zone table (64 zones, > 20 KB) survives save/restore whole: the zone string used to be
    #    cut at 16 KB, so the last zones were lost on reload.
    with tempfile.TemporaryDirectory(prefix="hx-sampler-zones-") as td:
        zones, paths = make_large_zone_table(Path(td), sr)
        assert len(zones.encode()) > 20000, len(zones.encode())
        z = lv2host.InstrumentPlugin("hx-sampler", sr=sr, libs=["-lsndfile"])
        z.set("root_note", 60)
        z.restore_state({z.urid(ZONES_PROP): (zones.encode() + b"\0", z.urid("http://lv2plug.in/ns/ext/atom#String"), 0)})
        back = z.save_state().get(z.urid(ZONES_PROP))
        assert back is not None and back[0].rstrip(b"\0") == zones.encode(), \
            f"zone table not kept whole: {len(back[0]) if back else 0} of {len(zones.encode())} bytes"
        z2 = lv2host.InstrumentPlugin("hx-sampler", sr=sr, libs=["-lsndfile"])
        z2.set("root_note", 60)
        z2.restore_state({k: v for k, v in z.save_state().items()})
        for zi in (0, 63):  # first and last zone play their own sample after the round trip
            key = ZONE_KEY0 + zi
            out = z2.run_midi(256, [(0, bytes([0x90, key, 127]))])
            z2.run_midi(256, [(0, bytes([0xB0, 123, 0]))])
            want = zone_level(zi)
            assert abs(float(out[10, 0]) - want) < 1e-4, f"zone {zi} (key {key}): {float(out[10, 0])} != {want}"
        z.close()
        z2.close()

    # 8. Static check: zero allocations / file I/O in run() and audio helpers
    src = (lv2host.TREE / "libs" / "plugins" / "hx-sampler.lv2" / "hx-sampler.c").read_text()
    run_idx = src.index("static void\nrun (")
    deact_idx = src.index("static LV2_Worker_Status work(")
    run_body = src[run_idx:deact_idx]
    for forbidden in ("malloc", "calloc", "realloc", "free", "sf_open", "fopen", "open("):
        assert forbidden not in run_body, f"Forbidden call '{forbidden}' found in run()"

    print("PASS offline hx-sampler tests")


def test_engine(engine_bin, port, scratch):
    """plugin_list_available lists the sampler, plugin_add_by_plugin_id adds it to a MIDI track in a new Demo
    session, plugin_set_property loads a sample (refusing an unknown property), and the saved session keeps it."""
    sys.path.insert(0, str(Path(__file__).resolve().parent / "mpe"))
    from mpe_engine import Engine, EngineError

    scratch = Path(scratch).resolve()
    scratch.mkdir(parents=True, exist_ok=True)
    sess_dir = scratch / "Demo"
    wav_path = scratch / "kick.wav"
    write_wav_f32(wav_path, np.full((512, 2), 0.25, dtype=np.float32), 48000)

    eng = Engine(str(engine_bin), port, str(scratch / "home"), str(scratch / "engine.log"))
    eng.start(["--new", "--rate", "48000", str(sess_dir), "Demo"])
    try:
        lst = eng.call("plugin_list_available", {"search": "HypnoMix Sampler"})
        items = lst.get("plugins", lst) if isinstance(lst, dict) else lst
        match = [pl for pl in items if pl.get("name") == "HypnoMix Sampler"]
        assert match, f"HypnoMix Sampler not in plugin_list_available: {str(lst)[:400]}"
        plugin_id = match[0].get("pluginId") or f"{match[0].get('type')}:{match[0].get('uniqueId')}"

        eng.call("tracks_add", {"type": "midi", "name": "Keys", "count": 1})
        tl = eng.call("tracks_list", {"includeHidden": True})
        track_id = [t["id"] for t in tl.get("tracks", tl) if t.get("name") == "Keys"][0]
        eng.call("plugin_add_by_plugin_id", {"id": track_id, "pluginId": plugin_id})
        idx = None
        for i in range(16):
            try:
                d = eng.call("plugin_get_description", {"id": track_id, "pluginIndex": i})
            except EngineError:
                break
            if (d.get("plugin") or {}).get("name") == "HypnoMix Sampler":
                idx = i
                break
        assert idx is not None, "HypnoMix Sampler was not added to the MIDI track"

        try:
            eng.call("plugin_set_property", {"id": track_id, "pluginIndex": idx,
                                             "propertyUri": "urn:hypnomix:sampler:nope", "value": str(wav_path)})
            raise AssertionError("an undeclared property was not refused")
        except EngineError:
            pass

        res = eng.call("plugin_set_property", {"id": track_id, "pluginIndex": idx, "propertyUri": SAMPLE_PROP,
                                               "value": str(wav_path), "valueType": "path"})
        assert res.get("propertyUri") == SAMPLE_PROP, res
        time.sleep(2.0)  # the Dummy backend runs: the patch:Set reaches run(), the worker loads the file
        # plugin_set_file waits until the sampler reports the file it now plays (patch:Set on its notify port)
        conf = eng.call("plugin_set_file", {"id": track_id, "pluginIndex": idx, "property": SAMPLE_PROP,
                                            "path": str(wav_path)})
        assert conf.get("confirmed") is True, conf
        eng.call("session_save")
    finally:
        eng.stop()

    states = list(sess_dir.rglob("state.ttl"))
    txt = "".join(p.read_text(errors="replace") for p in states)
    assert SAMPLE_PROP in txt and "kick" in txt, f"the saved session does not keep the sample: {states}"
    print("PASS engine smoke hx-sampler test")


def test_engine_zone_roundtrip(engine_bin, port, scratch):
    """plugin_set_property with a > 20 KB zone table reaches the sampler, the saved session keeps all of it,
    and after a reopen the sampler restores it (re-saving writes it all again). The engine used to forge the
    patch:Set into a PATH_MAX (1024 on macOS) stack buffer, so a table over ~1 KB never reached the plug-in."""
    sys.path.insert(0, str(Path(__file__).resolve().parent / "mpe"))
    from mpe_engine import Engine, EngineError

    scratch = Path(scratch).resolve()
    scratch.mkdir(parents=True, exist_ok=True)
    sess_dir = scratch / "Zones"
    zones, paths = make_large_zone_table(scratch / "samples")
    assert len(zones.encode()) > 20000

    def sampler_index(eng, track_id):
        for i in range(16):
            try:
                d = eng.call("plugin_get_description", {"id": track_id, "pluginIndex": i})
            except EngineError:
                return None
            if (d.get("plugin") or {}).get("name") == "HypnoMix Sampler":
                return i
        return None

    def saved_tables():
        """zone tables in the session's saved plug-in states, newest first"""
        out = []
        for st in sorted(sess_dir.rglob("state.ttl"), key=lambda p: p.stat().st_mtime, reverse=True):
            txt = st.read_text(errors="replace")
            if ZONES_PROP in txt:
                out.append((st, txt))
        return out

    eng = Engine(str(engine_bin), port, str(scratch / "home"), str(scratch / "engine1.log"))
    eng.start(["--new", "--rate", "48000", str(sess_dir), "Zones"])
    try:
        lst = eng.call("plugin_list_available", {"search": "HypnoMix Sampler"})
        items = lst.get("plugins", lst) if isinstance(lst, dict) else lst
        match = [pl for pl in items if pl.get("name") == "HypnoMix Sampler"]
        plugin_id = match[0].get("pluginId") or f"{match[0].get('type')}:{match[0].get('uniqueId')}"
        eng.call("tracks_add", {"type": "midi", "name": "Keys", "count": 1})
        tl = eng.call("tracks_list", {"includeHidden": True})
        track_id = [t["id"] for t in tl.get("tracks", tl) if t.get("name") == "Keys"][0]
        eng.call("plugin_add_by_plugin_id", {"id": track_id, "pluginId": plugin_id})
        idx = sampler_index(eng, track_id)
        assert idx is not None, "HypnoMix Sampler was not added"
        eng.call("plugin_set_property", {"id": track_id, "pluginIndex": idx, "propertyUri": ZONES_PROP,
                                         "value": zones, "valueType": "string"})
        time.sleep(2.0)  # Dummy backend: the patch:Set reaches run(), the worker loads 64 samples
        eng.call("session_save")
    finally:
        eng.stop()
    tables = saved_tables()
    assert tables, "the saved session has no zone table at all"
    first = tables[0][1]
    missing = [p for p in paths if p not in first]
    assert not missing, f"saved zone table lacks {len(missing)} of 64 zones ({tables[0][0]})"

    # reopen, then save again. Saving asks the plug-in for its state and writes a new state dir only when it
    # differs from the one loaded, so if the sampler had not restored the table the session would now point
    # at a state without it. Check the state dir the saved session points at.
    eng = Engine(str(engine_bin), port, str(scratch / "home"), str(scratch / "engine2.log"))
    eng.start([str(sess_dir), "Zones"])
    try:
        time.sleep(2.0)
        eng.call("session_save")
    finally:
        eng.stop()
    import xml.etree.ElementTree as ET
    root = ET.parse(sess_dir / "Zones.ardour").getroot()
    procs = [pr for pr in root.iter("Processor") if pr.get("unique-id") == "urn:hypnomix:sampler"]
    assert len(procs) == 1, f"expected one sampler in the saved session, found {len(procs)}"
    lv = procs[0].find("lv2")
    st = sess_dir / "plugins" / procs[0].get("id") / lv.get("state-dir") / "state.ttl"
    again = st.read_text(errors="replace") if st.exists() else ""
    missing2 = [p for p in paths if p not in again]
    assert not missing2, f"after reopen + save the session's sampler state lacks {len(missing2)} of 64 zones ({st})"
    print(f"PASS engine hx-sampler zone table round trip ({len(zones.encode())} bytes, 64 zones)")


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
        test_engine_zone_roundtrip(args.engine, args.port, os.path.join(scratch, "zones"))


if __name__ == "__main__":
    main()
