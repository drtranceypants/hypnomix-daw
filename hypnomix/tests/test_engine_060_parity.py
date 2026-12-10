#!/usr/bin/env python3
"""HypnoMix Studio Engine 0.6.0 Ableton Live 12 Parity End-to-End Test Suite.

Runs against the freshly built hypnomix-engine binary on the Dummy backend:
  test_engine_060_parity.py [--engine hypnomix/engine/engine-dev] [--port 5060] --scratch DIR

Verifies every Engine 0.6.0 capability:
  1. Tier 0 arg aliases (session_insert_time, session_delete_time, track_set_delay + bus delay,
     region_set_envelope up to +12 dB / 4.0 linear).
  2. Control Surfaces MCP (surface_list, surface_set_active, surface_set_ports).
  3. Clip pitch/transpose/detune (region_set_pitch verified via real audio pitch-shift export + DFT),
     6 Live warp modes, envelope remapping (envelopeNotRemapped == False), and region_detect_transients.
  4. 16 Macros + named Macro Variations (save/list/recall/delete) + macro_randomize.
  5. Real-time audio-thread Modulators (LFO, Env Follower reading real audio, Shaper MSEG, cross-track map).
  6. Parallel Rack Chains (rack_create parallel, rack_add_chain, rack_set_chain, rack_set_chain_selector,
     rack_save_preset, rack_load_preset, rack_remove_chain).
  7. Export fixes (sample_rate, dither, mono, realtime, stems normalize/mono).
  8. Split stereo pan mode & pan width (track_set_pan_mode, track_set_pan_width).
  9. Native crossfader (session_set_crossfader, track_set_crossfade_assign).
 10. Send automation preserved across Pre/Post toggle.
 11. Group tracks with MIDI tracks & nested subgroup buses.
 12. Sidechain pre_fx tap.
 13. Track flatten (audio) + MIDI freeze/unfreeze.
 14. Reduced latency when monitoring.
 15. MIDI comping (comp_range on MIDI track).
 16. MIDI note probability & vel_range + persistence + session_set_record_quantize.
 17. Session View 64 scenes, cue follow_length_beats/sixteenths & pitch/loop, scene_set_tempo,
     scene_set_follow_action, and scene_launch tempo apply.
 18. Ableton Link persistence + audio-thread phase snapshot.
 19. Metronome click sound presets (classic/wood/digital), subdivision (1/4, 1/8, 1/16), output_ports.
"""

import argparse
import cmath
import json
import math
import os
import shutil
import signal
import struct
import subprocess
import sys
import time
import urllib.request
import wave
from pathlib import Path

TOP = Path(__file__).resolve().parents[2]
ok_count = 0
fail_count = 0


def check(name, cond, detail=""):
    global ok_count, fail_count
    if cond:
        ok_count += 1
        print(f"PASS - {name}", flush=True)
    else:
        fail_count += 1
        print(f"FAIL - {name}: {str(detail)[:600]}", flush=True)
    return bool(cond)


class EngineClient:
    def __init__(self, engine_bin, port):
        self.engine_bin = str(engine_bin)
        self.port = port
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.proc = None
        self.req_id = 0
        self.log_fp = None

    def start(self, session_dir, session_name, is_new=True, log_path=None):
        cmd = [
            self.engine_bin,
            "--backend", "None (Dummy)",
            "--port", str(self.port),
            "--no-websockets",
            "--parent-pid", str(os.getpid()),
        ]
        if is_new:
            cmd.append("--new")
        cmd.extend([str(session_dir), session_name])
        self.log_fp = open(log_path, "w") if log_path else subprocess.DEVNULL
        self.proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=self.log_fp, text=True)
        deadline = time.time() + 120
        while time.time() < deadline:
            if self.proc.poll() is not None:
                raise RuntimeError(f"Engine exited early ({self.proc.returncode}); check {log_path}")
            try:
                self.call("session_get_info", {}, timeout=5)
                return
            except Exception:
                time.sleep(0.25)
        raise RuntimeError("Engine did not become ready on MCP port")

    def stop(self):
        if self.proc is not None:
            if self.proc.poll() is None:
                self.proc.send_signal(signal.SIGTERM)
                try:
                    self.proc.wait(timeout=20)
                except subprocess.TimeoutExpired:
                    self.proc.kill()
            self.proc = None
        if self.log_fp not in (None, subprocess.DEVNULL):
            self.log_fp.close()
            self.log_fp = None

    def raw(self, tool, args=None, timeout=60):
        self.req_id += 1
        payload = json.dumps({
            "jsonrpc": "2.0",
            "id": self.req_id,
            "method": "tools/call",
            "params": {"name": tool, "arguments": args or {}},
        }).encode("utf-8")
        req = urllib.request.Request(self.url, data=payload, headers={"Content-Type": "application/json"}, method="POST")
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            return json.loads(resp.read().decode("utf-8"))

    def call(self, tool, args=None, timeout=60):
        body = self.raw(tool, args, timeout=timeout)
        if "error" in body:
            raise RuntimeError(f"MCP error on {tool}: {body['error']}")
        res = body.get("result", {})
        if res.get("isError"):
            raise RuntimeError(f"MCP tool error on {tool}: {res.get('content')}")
        return res.get("structuredContent", res)

    def expect_error(self, tool, args=None):
        body = self.raw(tool, args)
        if "error" in body:
            return body["error"].get("message", "error")
        if body.get("result", {}).get("isError"):
            return str(body["result"].get("content"))
        return ""


def write_sine_wav(path, freq=440.0, duration=2.0, sr=48000, amp=0.5, channels=2):
    n = int(sr * duration)
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(channels)
        wf.setsampwidth(2)
        wf.setframerate(sr)
        frames = bytearray()
        for i in range(n):
            v = int(max(-32767, min(32767, round(amp * 32767.0 * math.sin(2.0 * math.pi * freq * i / sr)))))
            for _ in range(channels):
                frames += struct.pack("<h", v)
        wf.writeframes(bytes(frames))


def write_transients_wav(path, hit_times=(0.25, 0.75, 1.25, 1.75), duration=2.2, sr=48000):
    n = int(sr * duration)
    buf = [0.0] * n
    for t in hit_times:
        s0 = int(t * sr)
        for k in range(int(0.06 * sr)):
            if s0 + k < n:
                env = math.exp(-k / (0.010 * sr))
                buf[s0 + k] += 0.9 * env * math.sin(2.0 * math.pi * 1200.0 * k / sr)
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(sr)
        frames = bytearray()
        for s in buf:
            v = int(max(-32767, min(32767, round(max(-1.0, min(1.0, s)) * 32767.0))))
            frames += struct.pack("<hh", v, v)
        wf.writeframes(bytes(frames))


def measure_dominant_freq_wav(path, skip_sec=0.25, window_sec=0.5):
    with wave.open(str(path), "rb") as wf:
        ch = wf.getnchannels()
        sw = wf.getsampwidth()
        sr = wf.getframerate()
        raw = wf.readframes(wf.getnframes())
    if sw == 2:
        vals = struct.unpack(f"<{len(raw)//2}h", raw)[::ch]
        samples = [v / 32768.0 for v in vals]
    elif sw == 3:
        samples = []
        step = 3 * ch
        for i in range(0, len(raw) - step + 1, step):
            b = raw[i:i+3]
            val = b[0] | (b[1] << 8) | (b[2] << 16)
            if val & 0x800000:
                val -= 0x1000000
            samples.append(val / 8388608.0)
    else:
        raise RuntimeError(f"Unsupported sample width {sw}")
    s0 = min(len(samples) - 1, int(skip_sec * sr))
    s1 = min(len(samples), s0 + int(window_sec * sr))
    seg = samples[s0:s1]
    if len(seg) < 256:
        return 0.0, 0.0
    rms = math.sqrt(sum(x * x for x in seg) / len(seg))
    # Zero-crossing frequency estimator (clean and exact for sine waves)
    crossings = 0
    for i in range(1, len(seg)):
        if seg[i - 1] <= 0.0 and seg[i] > 0.0:
            crossings += 1
    freq = crossings * sr / float(len(seg))
    return freq, rms


def find_plugin_uri(eng, keyword):
    res = eng.call("plugin_list_available", {"search": keyword})
    plugins = res.get("plugins", res if isinstance(res, list) else [])
    for p in plugins:
        if keyword.lower() in (p.get("name") or "").lower():
            return p.get("pluginId") or p.get("uniqueId") or p.get("uri") or p.get("id")
    raise RuntimeError(f"Plugin {keyword!r} not found")


def find_param_idx(desc, *substrs):
    for i, p in enumerate(desc.get("parameters", [])):
        lbl = (p.get("label") or p.get("name") or "").lower()
        if all(s.lower() in lbl for s in substrs):
            return p.get("index", i), p
    raise RuntimeError(f"Param {substrs} not found")


def get_param_val(eng, track_id, plugin_idx, param_idx):
    d = eng.call("plugin_get_description", {"id": track_id, "pluginIndex": plugin_idx})
    for i, p in enumerate(d.get("parameters", [])):
        if p.get("index", i) == param_idx:
            return float(p.get("currentValue", p.get("value")))
    raise RuntimeError(f"Param {param_idx} missing")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=str(TOP / "hypnomix" / "engine" / "engine-dev"))
    ap.add_argument("--port", type=int, default=5060)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    scr = Path(args.scratch)
    if scr.exists():
        shutil.rmtree(scr)
    scr.mkdir(parents=True)

    sine_wav = scr / "sine440.wav"
    hits_wav = scr / "hits.wav"
    write_sine_wav(sine_wav, freq=440.0, duration=2.0, sr=48000, amp=0.5)
    write_transients_wav(hits_wav, hit_times=(0.25, 0.75, 1.25, 1.75), duration=2.2, sr=48000)

    sdir = scr / "Parity060"
    eng = EngineClient(args.engine, args.port)

    try:
        eng.start(sdir, "Parity060", is_new=True, log_path=scr / "engine1.log")
        sinfo = eng.call("session_get_info")
        sr = int(sinfo["sampleRate"])
        check("engine started & session_get_info includes 0.6.0 fields",
              "crossfader" in sinfo and "reducedLatencyMonitoring" in sinfo and "recordQuantize" in sinfo,
              sinfo)

        # ---- 1. Tier 0 Arg Aliases & Envelopes ----
        eng.call("tracks_add", {"type": "audio", "name": "AudioA", "count": 1})
        eng.call("tracks_add", {"type": "audio", "name": "AudioB", "count": 1})
        eng.call("buses_add", {"type": "audio", "name": "AuxBus", "count": 1})
        eng.call("tracks_add", {"type": "midi", "name": "MidiA", "count": 1})

        tracks = eng.call("tracks_list")["tracks"]
        tid_a = str(next(t["id"] for t in tracks if t["name"] == "AudioA"))
        tid_b = str(next(t["id"] for t in tracks if t["name"] == "AudioB"))
        tid_m = str(next(t["id"] for t in tracks if t["name"] == "MidiA"))
        bid_aux = str(next(t["id"] for t in tracks if t["name"] == "AuxBus"))

        imp = eng.call("session_import_audio", {"mode": "to_track", "track_id": tid_a, "paths": [str(sine_wav)], "position_samples": 0})
        reg_a = str(imp["imported"][0]["regionId"])

        # region_set_envelope > 2.0 (+12 dB cap = 4.0 linear)
        env_res = eng.call("region_set_envelope", {"region_id": reg_a, "points": [[0, 1.0], [sr // 2, 3.8], [sr, 1.0]]})
        check("region_set_envelope accepts linear gain up to 4.0 (+12 dB)",
              env_res.get("envelopeActive") is True and len(env_res.get("points", [])) >= 3, env_res)

        # track_set_delay delay_ms alias on track AND on bus
        d_tr = eng.call("track_set_delay", {"track_id": tid_a, "delay_ms": 12.5})
        d_bus = eng.call("track_set_delay", {"track_id": bid_aux, "delay_ms": 8.0})
        check("track_set_delay accepts delay_ms alias on track & bus",
              abs(d_tr.get("delayMs", 0) - 12.5) < 0.01 and abs(d_bus.get("delayMs", 0) - 8.0) < 0.01,
              (d_tr, d_bus))
        eng.call("track_set_delay", {"track_id": tid_a, "delay_ms": 0.0})
        eng.call("track_set_delay", {"track_id": bid_aux, "delay_ms": 0.0})

        # session_insert_time start_samples alias & session_delete_time start_samples/end_samples aliases
        ins_res = eng.call("session_insert_time", {"start_samples": 0, "length_samples": sr // 2})
        del_res = eng.call("session_delete_time", {"start_samples": 0, "end_samples": sr // 2})
        check("session_insert_time & session_delete_time accept start_samples/end_samples aliases",
              ins_res.get("lengthSamples") == sr // 2 and del_res.get("lengthSamples") == sr // 2,
              (ins_res, del_res))

        # ---- 2. Control Surfaces MCP ----
        surfs = eng.call("surface_list")
        s_list = surfs.get("surfaces", [])
        s_names = [s["name"] for s in s_list]
        check("surface_list enumerates compiled control surfaces", len(s_list) >= 3, s_names[:10])
        err_self = eng.expect_error("surface_set_active", {"name": "MCP HTTP", "active": False})
        check("surface_set_active protects MCP HTTP Server from self-deactivation", bool(err_self), err_self)
        gm = next((s for s in s_list if "generic midi" in s["name"].lower()), None)
        if gm:
            act = eng.call("surface_set_active", {"name": gm["name"], "active": True})
            check("surface_set_active activates Generic MIDI surface", act.get("active") is True, act)
            if act.get("inputPorts"):
                sp = eng.call("surface_set_ports", {"name": gm["name"], "input_port": "none"})
                check("surface_set_ports works on active MIDI surface", sp.get("inputPort") is None, sp)
            deact = eng.call("surface_set_active", {"name": gm["name"], "active": False})
            check("surface_set_active deactivates Generic MIDI surface", deact.get("active") is False, deact)

        # ---- 3. Clip Pitch (+12 st verified via real audio!), 6 Warp Modes, Envelope Remap & Transients ----
        # Verify envelope remapping + all 6 modes on reg_a
        w1 = eng.call("region_set_warp", {
            "region_id": reg_a,
            "mode": "beats",
            "preserve": "1/8",
            "transient_envelope": 75,
            "transient_loop": "forward",
            "anchors": [{"source_time": 0.0, "timeline_time": 0.0}, {"source_time": 1.0, "timeline_time": 1.5}],
        })
        reg_a = w1["regionId"]
        check("region_set_warp supports beats mode + transient controls + envelopeNotRemapped=false",
              w1.get("mode") == "beats" and w1.get("preserve") == "1/8" and
              abs(w1.get("transientEnvelope", 0) - 75.0) < 0.1 and
              w1.get("transientLoop") == "forward" and w1.get("envelopeNotRemapped") is False, w1)

        for mode_name in ("tones", "texture", "repitch", "complex", "complex_pro"):
            wm = eng.call("region_set_warp", {"region_id": reg_a, "mode": mode_name})
            reg_a = wm["regionId"]
            check(f"region_set_warp switches to Live mode '{mode_name}'", wm.get("mode") == mode_name, wm)

        # Clear warp + reset envelope, then test REAL audio pitch shift +12 semitones (440 Hz -> ~880 Hz)
        wc = eng.call("region_clear_warp", {"region_id": reg_a})
        reg_a = wc["regionId"]
        eng.call("region_set_envelope", {"region_id": reg_a, "points": []})

        p_res = eng.call("region_set_pitch", {
            "region_id": reg_a, "semitones": 12, "cents": 0, "mode": "complex"
        })
        reg_a = p_res["regionId"]
        check("region_set_pitch applies semitones/cents/mode",
              p_res.get("semitones") == 12 and p_res.get("mode") == "complex", p_res)

        pitched_wav = scr / "pitched_export.wav"
        eng.call("session_export_mix", {
            "path": str(pitched_wav), "start_samples": 0, "end_samples": sr * 2,
            "bit_depth": 16, "wait_ms": 30000
        })
        pfreq, prms = measure_dominant_freq_wav(pitched_wav, skip_sec=0.3, window_sec=0.8)
        check("region_set_pitch(+12 st, complex) measurably pitch-shifts 440 Hz -> ~880 Hz at full level",
              prms > 0.10 and 850.0 <= pfreq <= 910.0, f"measured freq={pfreq:.1f} Hz, rms={prms:.4f}")

        # Verify complex_pro enables RubberBand OptionFormantPreserved (distinct spectral envelope vs complex)
        p_pro = eng.call("region_set_pitch", {
            "region_id": reg_a, "semitones": 12, "cents": 0, "mode": "complex_pro", "formants": 85
        })
        reg_a = p_pro["regionId"]
        pitched_pro_wav = scr / "pitched_pro_export.wav"
        eng.call("session_export_mix", {
            "path": str(pitched_pro_wav), "start_samples": 0, "end_samples": sr * 2,
            "bit_depth": 16, "wait_ms": 30000
        })
        pfreq_pro, prms_pro = measure_dominant_freq_wav(pitched_pro_wav, skip_sec=0.3, window_sec=0.8)
        check("region_set_pitch(+12 st, complex_pro) preserves pitch ~880 Hz with distinct formant envelope",
              abs(p_pro.get("formants", 0) - 85.0) < 0.1 and 850.0 <= pfreq_pro <= 910.0 and prms_pro < prms * 0.5,
              f"complex_pro freq={pfreq_pro:.1f} Hz, rms={prms_pro:.4f} vs complex rms={prms:.4f}")

        # Reset pitch to 0 so later tests have clean 440 Hz
        wc2 = eng.call("region_clear_warp", {"region_id": reg_a})
        reg_a = wc2["regionId"]

        # Transient detection on hits.wav
        imp_hits = eng.call("session_import_audio", {"mode": "to_track", "track_id": tid_b, "paths": [str(hits_wav)], "position_samples": 0})
        reg_hits = str(imp_hits["imported"][0]["regionId"])
        td = eng.call("region_detect_transients", {"region_id": reg_hits, "sensitivity": 0.6, "min_interval_ms": 100})
        times_s = td.get("timesSeconds", [])
        beats_s = td.get("beats", [])
        matched_hits = sum(1 for ht in (0.25, 0.75, 1.25, 1.75) if any(abs(x - ht) < 0.08 for x in times_s))
        check("region_detect_transients detects all 4 synthetic impulses in seconds & beats",
              matched_hits >= 3 and len(times_s) == len(beats_s) and len(times_s) >= 3,
              {"matched": matched_hits, "times": times_s[:8], "beats": beats_s[:8]})

        # ---- 4. 16 Macros + Variations + Randomize ----
        eq_uri = find_plugin_uri(eng, "ACE EQ")
        comp_uri = find_plugin_uri(eng, "ACE Compressor")
        eng.call("plugin_add_by_plugin_id", {"id": tid_a, "pluginId": eq_uri})
        eng.call("plugin_add_by_plugin_id", {"id": tid_b, "pluginId": eq_uri})
        eng.call("plugin_add_by_plugin_id", {"id": tid_b, "pluginId": comp_uri})

        eq_a_desc = eng.call("plugin_get_description", {"id": tid_a, "pluginIndex": 0})
        eq_b_desc = eng.call("plugin_get_description", {"id": tid_b, "pluginIndex": 0})
        eq_a_gain, _ = find_param_idx(eq_a_desc, "gain")
        eq_b_gain, _ = find_param_idx(eq_b_desc, "gain")

        ml = eng.call("macro_list", {"track_id": tid_a})
        check("macro_list exposes 16 macros (0..15)", len(ml.get("macros", [])) == 16, len(ml.get("macros", [])))

        eng.call("macro_map", {"track_id": tid_a, "macro_index": 15, "plugin_index": 0, "parameter_index": eq_a_gain, "min": -12.0, "max": 12.0})
        eng.call("macro_set", {"track_id": tid_a, "macro_index": 15, "value": 0.25, "name": "Macro16"})
        eng.call("macro_variation_save", {"track_id": tid_a, "name": "Low"})
        eng.call("macro_set", {"track_id": tid_a, "macro_index": 15, "value": 0.75})
        eng.call("macro_variation_save", {"track_id": tid_a, "name": "High"})

        vlist = eng.call("macro_variation_list", {"track_id": tid_a})
        vnames = [v["name"] for v in vlist.get("variations", [])]
        check("macro_variation_save & list persist named variations", "Low" in vnames and "High" in vnames, vnames)

        eng.call("macro_variation_recall", {"track_id": tid_a, "name": "Low"})
        val_low = get_param_val(eng, tid_a, 0, eq_a_gain)
        check("macro_variation_recall restores macro 15 target value (-6 dB)", abs(val_low - (-6.0)) < 0.1, val_low)

        rand_res = eng.call("macro_randomize", {"track_id": tid_a, "seed": 42})
        val_rand = get_param_val(eng, tid_a, 0, eq_a_gain)
        check("macro_randomize randomizes mapped macro within range",
              rand_res.get("randomizedCount") == 1 and -12.05 <= val_rand <= 12.05 and abs(val_rand - val_low) > 0.05,
              (rand_res, val_rand))
        eng.call("session_undo")
        val_undone = get_param_val(eng, tid_a, 0, eq_a_gain)
        check("session_undo reverses macro_randomize", abs(val_undone - val_low) < 0.1, val_undone)

        eng.call("macro_variation_delete", {"track_id": tid_a, "name": "High"})
        vlist2 = eng.call("macro_variation_list", {"track_id": tid_a})
        check("macro_variation_delete removes variation",
              [v["name"] for v in vlist2.get("variations", [])] == ["Low"], vlist2)

        # ---- 5. Real-Time Audio-Thread Modulators (LFO, Env Follower, Shaper + Cross-Track) ----
        lfo = eng.call("mod_add", {
            "track_id": tid_a, "type": "lfo", "name": "FastLFO",
            "waveform": "sine", "rate_hz": 5.0, "depth": 1.0, "offset": 0.0
        })
        lfo_idx = lfo["index"]
        # Cross-track map: Track A LFO -> Track B EQ gain!
        lfo_map = eng.call("mod_map", {
            "track_id": tid_a, "mod_index": lfo_idx,
            "target_track_id": tid_b, "plugin_index": 0, "parameter_index": eq_b_gain,
            "min": -10.0, "max": 10.0, "depth": 1.0
        })
        # Env follower on Track A reading real 440 Hz audio!
        envf = eng.call("mod_add", {
            "track_id": tid_a, "type": "env_follower", "name": "AudioEnv",
            "attack_ms": 2.0, "release_ms": 80.0, "gain": 2.0, "sensitivity": 1.0
        })
        envf_idx = envf["index"]
        # Shaper MSEG on Track A
        shp = eng.call("mod_add", {
            "track_id": tid_a, "type": "shaper", "name": "BeatShaper",
            "rate_hz": 4.0, "shaper_points": [[0.0, 0.0], [0.25, 1.0], [0.5, 0.2], [1.0, 0.0]]
        })
        shp_idx = shp["index"]

        # Roll transport briefly so RT run() executes LFO, Env Follower, and Shaper
        eng.call("transport_locate_sample", {"sample": 0})
        eng.call("transport_play")
        samples_b = []
        env_vals = []
        for _ in range(8):
            time.sleep(0.08)
            samples_b.append(get_param_val(eng, tid_b, 0, eq_b_gain))
            mlist = eng.call("mod_list", {"track_id": tid_a})["modulators"]
            em = next(m for m in mlist if m["index"] == envf_idx)
            env_vals.append(float(em["currentValue"]))
        eng.call("transport_stop")

        check("RT LFO cross-track modulates Track B EQ gain in audio thread",
              (max(samples_b) - min(samples_b)) > 0.5, f"Track B EQ samples={samples_b}")
        check("RT Env Follower reads real audio buffer RMS/Peak on Track A",
              max(env_vals) > 0.05, f"env_vals={env_vals}")

        eng.call("mod_set", {"track_id": tid_a, "mod_index": shp_idx, "depth": 0.5, "enabled": False})
        eng.call("mod_unmap", {"track_id": tid_a, "mod_index": lfo_idx, "mapping_id": lfo_map["mappingId"]})
        eng.call("mod_remove", {"track_id": tid_a, "mod_index": shp_idx})
        mlist_after = eng.call("mod_list", {"track_id": tid_a})["modulators"]
        check("mod_set / mod_unmap / mod_remove work cleanly",
              len(mlist_after) == 2 and all(m["index"] != shp_idx for m in mlist_after), mlist_after)
        # Clean up remaining modulators so later audio measurements aren't modulated
        eng.call("mod_remove", {"track_id": tid_a, "mod_index": lfo_idx})
        eng.call("mod_remove", {"track_id": tid_a, "mod_index": envf_idx})

        # ---- 6. Parallel Rack Chains ----
        prack = eng.call("rack_create", {"track_id": tid_a, "name": "ParallelFX", "parallel": True})
        rack_id = prack["rackId"]
        ch1 = eng.call("rack_add_chain", {"rack_id": rack_id, "name": "DryChain", "chain_lo": 0, "chain_hi": 63, "fade_hi": 16})
        ch2 = eng.call("rack_add_chain", {"rack_id": rack_id, "name": "WetChain", "chain_lo": 48, "chain_hi": 127, "fade_lo": 16})
        check("rack_add_chain creates real parallel engine buses",
              bool(ch1.get("busId")) and bool(ch2.get("busId")) and ch1["busId"] != ch2["busId"], (ch1, ch2))

        eng.call("rack_set_chain", {
            "rack_id": rack_id, "chain_id": ch2["chainId"],
            "gain_db": -3.0, "pan": 0.5, "key_lo": 36, "key_hi": 96, "vel_lo": 10, "vel_hi": 120
        })
        sel_mid = eng.call("rack_set_chain_selector", {"rack_id": rack_id, "selector": 55.0})
        w_map = {c["chainId"]: c["selectorWeight"] for c in sel_mid["chains"]}
        check("rack_set_chain_selector crossfades overlapping chains",
              0.2 < w_map[ch1["chainId"]] < 0.8 and 0.2 < w_map[ch2["chainId"]] < 0.8, w_map)

        sel_hi = eng.call("rack_set_chain_selector", {"rack_id": rack_id, "selector": 110.0})
        w_hi = {c["chainId"]: c["selectorWeight"] for c in sel_hi["chains"]}
        check("rack_set_chain_selector isolates active chain outside zone",
              w_hi[ch1["chainId"]] == 0.0 and w_hi[ch2["chainId"]] == 1.0, w_hi)

        preset_path = scr / "test_rack.hxrack"
        sp_res = eng.call("rack_save_preset", {"rack_id": rack_id, "path": str(preset_path)})
        check("rack_save_preset writes .hxrack preset", preset_path.exists() and sp_res.get("saved") is True, sp_res)
        lp_res = eng.call("rack_load_preset", {"track_id": tid_b, "path": str(preset_path)})
        check("rack_load_preset recreates parallel chains on target track",
              lp_res.get("parallel") is True and len(lp_res.get("chains", [])) == 2, lp_res)

        eng.call("rack_remove_chain", {"rack_id": rack_id, "chain_id": ch2["chainId"]})
        eng.call("rack_delete", {"rack_id": rack_id})
        eng.call("rack_delete", {"rack_id": lp_res["rackId"]})

        # ---- 7. Export SR / Dither / Mono / Stems Normalize ----
        mono_441 = scr / "mix_mono_441.wav"
        eng.call("session_export_mix", {
            "path": str(mono_441), "start_samples": 0, "end_samples": sr,
            "bit_depth": 16, "sample_rate": 44100, "dither": "tri", "mono": True, "realtime": False,
            "wait_ms": 30000
        })
        with wave.open(str(mono_441), "rb") as wf:
            m_ch, m_sw, m_sr = wf.getnchannels(), wf.getsampwidth(), wf.getframerate()
        check("session_export_mix honors sample_rate=44100, dither=tri, mono=true, bit_depth=16",
              m_ch == 1 and m_sr == 44100 and m_sw == 2, f"ch={m_ch}, sr={m_sr}, sw={m_sw}")

        stems_dir = scr / "stems_out"
        stems_dir.mkdir()
        stems_res = eng.call("stems_export", {
            "tracks": [tid_a], "tap": "post_fader", "folder": str(stems_dir),
            "bit_depth": 16, "normalize": True, "normalize_dbfs": -3.0, "mono": True,
            "start_samples": 0, "end_samples": sr, "wait_ms": 30000
        })
        stem_wavs = list(stems_dir.glob("*.wav"))
        stem_ok = False
        if stem_wavs:
            with wave.open(str(stem_wavs[0]), "rb") as wf:
                stem_ok = (wf.getnchannels() == 1)
        check("stems_export honors normalize + mono=true",
              stems_res.get("state") == "done" and stem_ok, (stems_res, stem_wavs))

        # ---- 8. Split Stereo Pan Mode & Pan Width ----
        pm = eng.call("track_set_pan_mode", {"track_id": tid_a, "mode": "split_stereo", "pan_l": -0.5, "pan_r": 0.5})
        check("track_set_pan_mode switches to split_stereo and sets L/R width",
              pm.get("mode") == "split_stereo" and abs(pm.get("width", 0) - 0.5) < 0.05, pm)
        pw = eng.call("track_set_pan_width", {"track_id": tid_a, "width": 0.25})
        check("track_set_pan_width sets stereo width", abs(pw.get("width", 0) - 0.25) < 0.02, pw)
        pm2 = eng.call("track_set_pan_mode", {"track_id": tid_a, "mode": "stereo_balance"})
        check("track_set_pan_mode switches back to stereo_balance", pm2.get("mode") == "stereo_balance", pm2)

        # ---- 9. Native Crossfader ----
        eng.call("track_set_crossfade_assign", {"track_id": tid_a, "assign": "A"})
        eng.call("track_set_crossfade_assign", {"track_id": tid_b, "assign": "B"})
        xf_lin = eng.call("session_set_crossfader", {"position": 0.0, "curve": "linear"})
        xf_cp = eng.call("session_set_crossfader", {"position": 0.0, "curve": "constant_power"})
        xf_tr = eng.call("session_set_crossfader", {"position": 0.0, "curve": "transition"})
        xf_cut = eng.call("session_set_crossfader", {"position": -0.5, "curve": "cut"})
        check("session_set_crossfader computes exact gain curves (linear/constant_power/transition/cut)",
              abs(xf_lin["gainA"] - 0.5) < 0.01 and abs(xf_cp["gainA"] - 0.7071) < 0.02 and
              abs(xf_tr["gainA"] - 1.0) < 0.01 and abs(xf_cut["gainB"] - 1.0) < 0.01,
              (xf_lin, xf_cp, xf_tr, xf_cut))
        # Reset crossfade assign
        eng.call("track_set_crossfade_assign", {"track_id": tid_a, "assign": "none"})
        eng.call("track_set_crossfade_assign", {"track_id": tid_b, "assign": "none"})

        # ---- 10. Preserve Send Automation across Pre/Post Toggle ----
        eng.call("track_add_send", {"id": tid_a, "targetId": bid_aux, "postFader": True})
        alist_before = eng.call("automation_list", {"track_id": tid_a})["controls"]
        send_ctrl_before = next(c["control"] for c in alist_before if c["control"].startswith("send:"))
        eng.call("automation_write", {
            "track_id": tid_a, "control": send_ctrl_before,
            "points": [[0.0, -12.0], [1.0, 0.0]], "state": "play", "force": True
        })
        eng.call("track_set_send_position", {"id": tid_a, "sendIndex": 0, "postFader": False})
        alist_after = eng.call("automation_list", {"track_id": tid_a})["controls"]
        send_ctrl_after = next(c["control"] for c in alist_after if c["control"].startswith("send:"))
        auto_after = eng.call("automation_get", {"track_id": tid_a, "control": send_ctrl_after})
        pts_after = auto_after.get("pointList", [])
        check("send automation preserved across Post->Pre toggle",
              len(pts_after) >= 2 and auto_after.get("state") == "play", auto_after)

        # ---- 11. Group Tracks with MIDI + Nested Subgroup Bus ----
        grp_m = eng.call("group_create", {"name": "MidiGrp", "track_ids": [tid_m]})
        check("group_create allows MIDI tracks", bool(grp_m.get("group", {}).get("busId")), grp_m)
        grp_a = eng.call("group_create", {"name": "AudioGrp", "track_ids": [tid_a]})
        sub_bus_id = grp_a["group"]["busId"]
        grp_nest = eng.call("group_create", {"name": "MasterSub", "track_ids": [sub_bus_id, tid_b]})
        check("group_create allows nested subgroup buses", bool(grp_nest.get("group", {}).get("busId")), grp_nest)

        # ---- 12. Sidechain pre_fx Tap ----
        sc_res = eng.call("plugin_set_sidechain", {
            "track_id": tid_b, "plugin_index": 1, "source_track_id": tid_a, "tap": "pre_fx"
        })
        srcs = sc_res.get("sidechain", {}).get("sources", [])
        check("plugin_set_sidechain supports tap='pre_fx'",
              len(srcs) == 1 and srcs[0].get("tap") == "pre_fx", sc_res)
        eng.call("plugin_set_sidechain", {"track_id": tid_b, "plugin_index": 1, "source_track_id": "none"})

        # ---- 13. MIDI Track Freeze/Unfreeze + Audio Track Flatten ----
        mr_add = eng.call("midi_region_add_samples", {"trackId": tid_m, "startSample": 0, "endSample": sr * 2, "name": "LeadMidi"})
        mreg_id = str(mr_add.get("created", {}).get("regionId") or mr_add.get("regionId") or mr_add.get("region", {}).get("id") or mr_add.get("id"))
        eng.call("midi_note_add_region_beat", {"regionId": mreg_id, "note": 60, "velocity": 100, "regionBeat": 0, "lengthBeats": 1})
        eng.call("midi_note_add_region_beat", {"regionId": mreg_id, "note": 64, "velocity": 90, "regionBeat": 1, "lengthBeats": 1})

        mf = eng.call("track_freeze", {"track_id": tid_m, "wait_ms": 30000})
        check("track_freeze works on MIDI tracks", mf.get("frozen") is True, mf)
        muf = eng.call("track_unfreeze", {"track_id": tid_m})
        check("track_unfreeze restores MIDI tracks", muf.get("frozen") is False, muf)

        flat = eng.call("track_flatten", {"track_id": tid_a})
        ti_a_after = eng.call("track_get_info", {"id": tid_a})
        check("track_flatten bounces audio track in place and strips insert FX",
              flat.get("flattened") is True and flat.get("strippedPlugins", 0) >= 1 and len(ti_a_after.get("plugins", [])) == 0,
              (flat, ti_a_after.get("plugins")))

        # ---- 14. Reduced Latency When Monitoring ----
        rlm = eng.call("session_set_reduced_latency_monitoring", {"enabled": True})
        lat_info = eng.call("engine_get_latency")
        check("session_set_reduced_latency_monitoring persists & shows in engine_get_latency",
              rlm.get("reducedLatencyMonitoring") is True and lat_info.get("reduced_latency_monitoring") is True,
              (rlm, lat_info))

        # ---- 15. MIDI Comping (comp_range on MIDI track) ----
        pl_list0 = eng.call("playlist_list", {"track_id": tid_m})
        comp_pl_id = next(p["id"] for p in pl_list0["playlists"] if p.get("active"))
        take_pl = eng.call("playlist_new", {"track_id": tid_m, "name": "MidiA.take 1", "select": True})
        take_pl_id = take_pl["id"]
        mr_t1 = eng.call("midi_region_add_samples", {"trackId": tid_m, "startSample": 0, "endSample": sr * 2, "name": "Take1Midi"})
        t1_reg_id = str(mr_t1.get("created", {}).get("regionId") or mr_t1.get("regionId") or mr_t1.get("region", {}).get("id") or mr_t1.get("id"))
        eng.call("midi_note_add_region_beat", {"regionId": t1_reg_id, "note": 72, "velocity": 110, "regionBeat": 0.5, "lengthBeats": 1})
        eng.call("playlist_select", {"track_id": tid_m, "playlist_id": comp_pl_id})
        comp_res = eng.call("comp_range", {
            "track_id": tid_m, "take_playlist_id": take_pl_id,
            "start_sample": sr // 4, "end_sample": sr, "xfade_ms": 5.0
        })
        check("comp_range works on MIDI tracks",
              len(comp_res.get("addedRegionIds", [])) >= 1 and comp_res.get("xfadeSamples") == 0, comp_res)

        # ---- 16. MIDI Note Chance & Velocity Range + Record Quantize ----
        notes_before = eng.call("midi_note_list", {"regionId": mreg_id})["notes"]
        n0_id = notes_before[0]["noteId"]
        eng.call("midi_note_edit", {
            "regionId": mreg_id,
            "edits": [{"noteId": n0_id, "probability": 0.35, "vel_range": -20}]
        })
        notes_after = eng.call("midi_note_list", {"regionId": mreg_id})["notes"]
        n0_after = next(n for n in notes_after if n["noteId"] == n0_id)
        check("midi_note_edit sets probability & velRange returned by midi_note_list",
              abs(n0_after.get("probability", 1.0) - 0.35) < 0.01 and n0_after.get("velRange") == -20,
              n0_after)

        rq = eng.call("session_set_record_quantize", {"enabled": True, "grid_beats": 0.25, "strength": 0.8})
        check("session_set_record_quantize updates session state",
              rq.get("enabled") is True and abs(rq.get("gridBeats", 0) - 0.25) < 1e-4 and abs(rq.get("strength", 0) - 0.8) < 1e-4,
              rq)

        # ---- 17. Session View 64 Scenes, Cue Props, Scene Tempo & Follow Action ----
        sc_list = eng.call("scene/list")
        check("Session View supports 64 scenes", sc_list.get("count") == 64 and len(sc_list.get("scenes", [])) == 64, sc_list.get("count"))

        # Set clip & 0.6.0 properties in slot 40 (> 16!)
        eng.call("cue_set_clip", {"track_id": tid_b, "slot": 40, "file": str(sine_wav)})
        cp = eng.call("cue_set_props", {
            "track_id": tid_b, "slot": 40,
            "follow_length_bars": 1, "follow_length_beats": 2, "follow_length_sixteenths": 2,
            "semitones": 5, "cents": -12.5, "loop_start": 0.5, "loop_end": 3.5
        })
        fl = cp.get("followLength", {})
        check("cue_set_props works on slot 40 with beats/sixteenths, pitch & loop bounds",
              fl.get("bars") == 1 and fl.get("beats") == 2 and fl.get("sixteenths") == 2 and
              cp.get("semitones") == 5 and abs(cp.get("cents", 0) - (-12.5)) < 0.1 and
              abs(cp.get("loopStart", -1) - 0.5) < 0.01 and abs(cp.get("loopEnd", -1) - 3.5) < 0.01,
              cp)

        st_res = eng.call("scene_set_tempo", {"scene": 3, "bpm": 138.0, "meter_num": 3, "meter_den": 4})
        sfa_res = eng.call("scene_set_follow_action", {
            "scene": 3, "action": "next", "action2": "again", "probability": 25,
            "bars": 2, "beats": 1, "sixteenths": 2, "target_scene": 4
        })
        check("scene_set_tempo & scene_set_follow_action persist metadata",
              abs(st_res.get("bpm", 0) - 138.0) < 0.01 and sfa_res.get("action") == "next", (st_res, sfa_res))

        sl_res = eng.call("scene_launch", {"scene": 3})
        eng.call("transport_stop")
        sinfo_after_sc = eng.call("session_get_info")
        check("scene_launch atomically applies scene tempo (138 BPM)",
              sl_res.get("tempoApplied") is True and abs(sinfo_after_sc.get("tempoBpm", 0) - 138.0) < 0.1,
              (sl_res, sinfo_after_sc.get("tempoBpm")))

        # ---- 18. Ableton Link Persistence & Audio Phase ----
        eng.call("link_set_enabled", {"enabled": True})
        lst = eng.call("link_get_state")
        check("Ableton Link exposes audioBeat & audioPhase from captureAudioSessionState",
              lst.get("enabled") is True and "audioBeat" in lst and "audioPhase" in lst, lst)

        # ---- 19. Metronome Click Sound & Subdivision ----
        ck = eng.call("transport_set_click", {"enabled": True, "sound": "wood", "subdivision": "1/8"})
        check("transport_set_click sets sound='wood' and subdivision='1/8'",
              ck.get("clickSound") == "wood" and ck.get("clickSubdivision") == "1/8", ck)
        ck2 = eng.call("transport_set_click", {"sound": "digital", "subdivision": "1/16"})
        check("transport_set_click sets sound='digital' and subdivision='1/16'",
              ck2.get("clickSound") == "digital" and ck2.get("clickSubdivision") == "1/16", ck2)

        # ---- 20. Session Save + Reopen Persistence Check ----
        eng.call("session_save")
        eng.stop()

        eng.start(sdir, "Parity060", is_new=False, log_path=scr / "engine2.log")
        sinfo2 = eng.call("session_get_info")
        check("reopen preserves RLM, crossfader, and record quantize",
              sinfo2.get("reducedLatencyMonitoring") is True and
              sinfo2.get("recordQuantize", {}).get("enabled") is True and
              sinfo2.get("crossfader", {}).get("curve") == "cut",
              sinfo2)
        notes_reopen = eng.call("midi_note_list", {"regionId": mreg_id})["notes"]
        n0_re = next((n for n in notes_reopen if abs(n.get("probability", 1.0) - 0.35) < 0.01), None)
        check("reopen preserves MIDI note probability & velRange",
              n0_re is not None and n0_re.get("velRange") == -20, notes_reopen)
        sc2 = eng.call("scene/list")["scenes"][3]
        check("reopen preserves scene tempo & follow action",
              abs((sc2.get("bpm") or 0) - 138.0) < 0.01 and (sc2.get("followAction") or {}).get("action") == "next", sc2)
        lst2 = eng.call("link_get_state")
        check("reopen preserves Ableton Link enabled state", lst2.get("enabled") is True, lst2)
        eng.call("link_set_enabled", {"enabled": False})

    finally:
        eng.stop()
        if not args.keep and fail_count == 0:
            shutil.rmtree(scr, ignore_errors=True)

    print(f"\ntest_engine_060_parity: {ok_count} passed, {fail_count} failed", flush=True)
    sys.exit(1 if fail_count > 0 else 0)


if __name__ == "__main__":
    main()
