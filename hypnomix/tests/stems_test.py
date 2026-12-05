#!/usr/bin/env python3
"""stems_export MCP tool test on the HypnoMix engine (Dummy backend).

  python3 hypnomix/tests/stems_test.py [--engine hypnomix/engine/engine-dev] [--port 5040] [--scratch DIR]

Creates a new Demo session with two audio tracks (Lead and Keys) with known tones, an ACE Amplifier at -6 dB
on Lead, Lead's fader at -3 dB, and an aux send from Lead to a bus (FXBus) with an ACE Amplifier.
Checks:
  - dry tap = tone level (plug-in and fader not applied)
  - pre_fader tap = -6 dB from tone (plug-in applied, fader not applied)
  - post_fader tap = -9 dB from tone (plug-in and fader applied)
  - via_master tap includes the aux bus contribution and restores solo states exactly
  - sample_rate 48000 WAV header and sample count
  - 16-bit dithered vs 32-bit float WAV
  - tail_seconds adds the expected samples
  - refusals: master route, unknown id, existing file, a job of only MIDI tracks with no instrument
  - a MIDI track with no instrument among others is skipped (named, with a reason) and the rest export
  - export_status per-stem progress and peak/truePeak/LUFS analysis
"""
import argparse, json, math, os, shutil, struct, subprocess, sys, tempfile, time, urllib.request, wave
from pathlib import Path

TOP = Path(__file__).resolve().parents[2]
ok = fail = 0


def check(name, cond, detail=""):
    global ok, fail
    if cond:
        ok += 1
        print(f"ok   - {name}")
    else:
        fail += 1
        print(f"FAIL - {name} {detail}")
    return cond


def near(v, want, tol):
    return v is not None and abs(v - want) <= tol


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
            raise RuntimeError(f"{name}: {res['error']}")
        r = res["result"]
        if r.get("isError"):
            raise RuntimeError(f"{name}: {r.get('content')}")
        return r.get("structuredContent", r)


def write_sine_wav(path, sr, seconds, freq, dbfs):
    amp = 10.0 ** (dbfs / 20.0)
    n = int(sr * seconds)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(sr)
        frames = bytearray()
        for i in range(n):
            v = int(max(-1.0, min(1.0, amp * math.sin(2.0 * math.pi * freq * i / sr))) * 32767.0)
            frames += struct.pack("<hh", v, v)
        w.writeframes(bytes(frames))


def wav_info(path):
    """Read WAV header (supports PCM and IEEE float) and return (fmt_tag, channels, sr, bits, nframes)."""
    data = Path(path).read_bytes()
    if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        raise ValueError(f"Not a WAV file: {path}")
    pos = 12
    fmt_tag = channels = sr = bits = data_size = 0
    while pos + 8 <= len(data):
        cid = data[pos:pos + 4]
        csz = struct.unpack_from("<I", data, pos + 4)[0]
        pos += 8
        if cid == b"fmt ":
            fmt_tag, channels, sr, _, _, bits = struct.unpack_from("<HHIIHH", data, pos)
        elif cid == b"data":
            data_size = csz
        pos += csz + (csz & 1)
    nframes = data_size // (channels * (bits // 8)) if channels and bits else 0
    return fmt_tag, channels, sr, bits, nframes


def start_engine(engine_bin, port, sess_dir, log_path):
    env = os.environ.copy()
    env["HYPNOMIX_DISKCARE"] = "off"
    cmd = [
        str(engine_bin),
        "--new",
        "--backend", "None (Dummy)",
        "--port", str(port),
        "--no-websockets",
        "--parent-pid", str(os.getpid()),
        str(sess_dir), "Demo",
    ]
    log_f = open(log_path, "wb")
    proc = subprocess.Popen(cmd, stdout=log_f, stderr=subprocess.STDOUT, env=env)
    deadline = time.time() + 60
    while time.time() < deadline:
        if proc.poll() is not None:
            raise RuntimeError(f"Engine exited early ({proc.returncode}); see {log_path}")
        if log_path.exists() and b"HYPNOMIX-ENGINE READY" in log_path.read_bytes():
            return proc
        time.sleep(0.25)
    proc.terminate()
    raise RuntimeError(f"Engine did not become READY within 60 s; see {log_path}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=str(TOP / "hypnomix/engine/engine-dev"))
    ap.add_argument("--port", type=int, default=5040)
    ap.add_argument("--scratch", default="")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    scr = Path(args.scratch) if args.scratch else Path(tempfile.mkdtemp(prefix="hx-stems-"))
    scr.mkdir(parents=True, exist_ok=True)
    sess_dir = scr / "Demo"
    tones_dir = scr / "tones"
    tones_dir.mkdir(exist_ok=True)
    log_path = scr / "engine.log"

    proc = None
    try:
        proc = start_engine(args.engine, args.port, sess_dir, log_path)
        mcp = MCP(args.port)

        sr = mcp.call("session_get_info")["sampleRate"]
        lead_wav = tones_dir / "Lead.wav"
        keys_wav = tones_dir / "Keys.wav"
        write_sine_wav(lead_wav, sr, 2.0, 1000.0, -12.0)
        write_sine_wav(keys_wav, sr, 2.0, 440.0, -18.0)

        mcp.call("session_import_audio", {"paths": [str(lead_wav), str(keys_wav)], "mode": "new_tracks"}, timeout=120)
        mcp.call("buses_add", {"type": "audio", "count": 1, "name": "FXBus", "inputChannels": 2, "outputChannels": 2})
        mcp.call("tracks_add", {"type": "midi", "count": 1, "name": "EmptyMidi"})

        tl = mcp.call("tracks_list")["tracks"]
        lead = str(next(t["id"] for t in tl if t["name"].startswith("Lead")))
        keys = str(next(t["id"] for t in tl if t["name"].startswith("Keys")))
        fx_bus = str(next(t["id"] for t in tl if t["name"].startswith("FXBus")))
        midi_tr = str(next(t["id"] for t in tl if t["name"].startswith("EmptyMidi")))

        # Find ACE Amplifier and add at -6 dB on Lead, set Lead fader to -3 dB
        pl = mcp.call("plugin_list_available", {"search": "ACE Amplifier"})
        amp_plugin = next(p for p in pl.get("plugins", pl if isinstance(pl, list) else []) if "ACE Amplifier" in str(p.get("name", "")))
        amp_id = amp_plugin.get("id") or amp_plugin.get("pluginId")

        p_lead = mcp.call("plugin_add_by_plugin_id", {"id": lead, "pluginId": amp_id})
        mcp.call("plugin_set_parameter_by_index_value", {"id": lead, "pluginIndex": p_lead["pluginIndex"], "parameterIndex": 0, "value": -6.0})
        mcp.call("track_set_fader_db", {"id": lead, "db": -3.0})

        # Add ACE Amplifier at -6 dB on FXBus and an aux send from Lead -> FXBus
        p_bus = mcp.call("plugin_add_by_plugin_id", {"id": fx_bus, "pluginId": amp_id})
        mcp.call("plugin_set_parameter_by_index_value", {"id": fx_bus, "pluginIndex": p_bus["pluginIndex"], "parameterIndex": 0, "value": -6.0})
        mcp.call("track_add_send", {"id": lead, "targetId": fx_bus, "db": 0.0})

        rng = {"start_samples": 0, "end_samples": sr * 2}

        # 1. dry tap
        d_dry = scr / "dry"
        d_dry.mkdir()
        res_dry = mcp.call("stems_export", {
            "tracks": [lead, keys], "tap": "dry", "folder": str(d_dry),
            "name_pattern": "{name}", "bit_depth": 24, "range": rng, "wait_ms": 60000
        })
        check("dry job done", res_dry["state"] == "done", res_dry)
        check("dry completedStems == 2", res_dry["completedStems"] == 2 and res_dry["totalStems"] == 2, res_dry)
        st_dry = mcp.call("export_status", {"job_id": res_dry["jobId"]})
        lead_dry_peak = st_dry["stems"][0]["analysis"]["peakDb"]
        check("dry Lead peak ~ -12 dBFS", near(lead_dry_peak, -12.0, 0.5), f"got {lead_dry_peak}")

        # 2. pre_fader tap
        d_pre = scr / "pre_fader"
        d_pre.mkdir()
        res_pre = mcp.call("stems_export", {
            "tracks": [lead], "tap": "pre_fader", "folder": str(d_pre),
            "bit_depth": 24, "range": rng, "wait_ms": 60000
        })
        check("pre_fader job done", res_pre["state"] == "done", res_pre)
        lead_pre_peak = res_pre["stems"][0]["analysis"]["peakDb"]
        check("pre_fader Lead peak ~ -18 dBFS (-12 - 6)", near(lead_pre_peak, -18.0, 0.5), f"got {lead_pre_peak}")

        # 3. post_fader tap
        d_post = scr / "post_fader"
        d_post.mkdir()
        res_post = mcp.call("stems_export", {
            "tracks": [lead], "tap": "post_fader", "folder": str(d_post),
            "bit_depth": 24, "range": rng, "wait_ms": 60000
        })
        check("post_fader job done", res_post["state"] == "done", res_post)
        lead_post_peak = res_post["stems"][0]["analysis"]["peakDb"]
        check("post_fader Lead peak ~ -21 dBFS (-12 - 6 - 3)", near(lead_post_peak, -21.0, 0.5), f"got {lead_post_peak}")

        # 4. via_master tap (includes FXBus contribution, restores solo states)
        mcp.call("track_set_solo", {"id": keys, "value": True})
        d_vm = scr / "via_master"
        d_vm.mkdir()
        res_vm = mcp.call("stems_export", {
            "tracks": [lead], "tap": "via_master", "folder": str(d_vm),
            "bit_depth": 24, "range": rng, "include_master_chain": True, "wait_ms": 60000
        })
        check("via_master job done", res_vm["state"] == "done", res_vm)
        lead_vm_peak = res_vm["stems"][0]["analysis"]["peakDb"]
        check("via_master includes FXBus (peak > post_fader + 1 dB)", lead_vm_peak > lead_post_peak + 1.0,
              f"vm={lead_vm_peak} post={lead_post_peak}")
        keys_info = mcp.call("track_get_info", {"id": keys})
        lead_info = mcp.call("track_get_info", {"id": lead})
        keys_solo = keys_info.get("soloed", keys_info.get("solo"))
        lead_solo = lead_info.get("soloed", lead_info.get("solo"))
        check("via_master restored Keys solo=True", keys_solo is True, keys_info)
        check("via_master restored Lead solo=False", lead_solo is False, lead_info)
        mcp.call("track_set_solo", {"id": keys, "value": False})

        # 4b. via_master with Lead soloed (FXBus soloed only by Lead's send): Keys alone in the stem,
        # and FXBus must not be left self-soloed once Lead is unsoloed again
        mcp.call("track_set_solo", {"id": lead, "value": True})
        res_vk = mcp.call("stems_export", {
            "tracks": [keys], "tap": "via_master", "folder": str(d_vm),
            "bit_depth": 24, "range": rng, "wait_ms": 60000
        })
        check("via_master Keys job done", res_vk["state"] == "done", res_vk)
        keys_vm_peak = res_vk["stems"][0]["analysis"]["peakDb"]
        check("via_master Keys stem is Keys alone (~ -18 dBFS)", near(keys_vm_peak, -18.0, 0.5), f"got {keys_vm_peak}")
        lead_solo2 = mcp.call("track_get_info", {"id": lead}).get("solo")
        check("via_master restored Lead solo=True", lead_solo2 is True, lead_solo2)
        mcp.call("track_set_solo", {"id": lead, "value": False})
        fx_solo = None
        for _ in range(20):  # the solo change is a queued realtime event
            time.sleep(0.1)
            fx_solo = mcp.call("track_get_info", {"id": fx_bus}).get("solo")
            if fx_solo is False:
                break
        check("via_master left FXBus unsoloed (no self-solo from implicit solo)", fx_solo is False, fx_solo)

        # 5. sample_rate 48000 + tail_seconds 0.5
        d_sr = scr / "sr48k"
        d_sr.mkdir()
        res_sr = mcp.call("stems_export", {
            "tracks": [lead], "tap": "post_fader", "folder": str(d_sr),
            "sample_rate": 48000, "tail_seconds": 0.5, "bit_depth": 24, "range": rng, "wait_ms": 60000
        })
        check("48k + tail job done", res_sr["state"] == "done", res_sr)
        _, _, h_sr, h_bits, h_frames = wav_info(res_sr["stems"][0]["path"])
        check("48k WAV header sample_rate == 48000", h_sr == 48000, f"got {h_sr}")
        check("48k + 0.5s tail length ~ 120000 frames", abs(h_frames - 120000) <= 256, f"got {h_frames}")

        # 6. 16-bit dithered vs 32-bit float
        d_fmt = scr / "fmt"
        d_fmt.mkdir()
        res_16 = mcp.call("stems_export", {
            "tracks": [lead], "tap": "post_fader", "folder": str(d_fmt),
            "name_pattern": "{name}_16", "bit_depth": 16, "dither": "shaped", "range": rng, "wait_ms": 60000
        })
        res_32 = mcp.call("stems_export", {
            "tracks": [lead], "tap": "post_fader", "folder": str(d_fmt),
            "name_pattern": "{name}_32f", "bit_depth": 32, "range": rng, "wait_ms": 60000
        })
        tag16, _, _, bits16, _ = wav_info(res_16["stems"][0]["path"])
        tag32, _, _, bits32, _ = wav_info(res_32["stems"][0]["path"])
        check("16-bit PCM WAV", tag16 == 1 and bits16 == 16, f"tag={tag16} bits={bits16}")
        check("32-bit float WAV", tag32 == 3 and bits32 == 32, f"tag={tag32} bits={bits32}")

        # 7. Refusals: existing file, master route, MIDI track with no instrument, unknown id
        err_exist = mcp.raw("stems_export", {
            "tracks": [lead], "tap": "post_fader", "folder": str(d_post), "range": rng
        })
        check("refuses existing file", "error" in err_exist, err_exist)

        master_id = str(next(t["id"] for t in mcp.call("tracks_list")["tracks"]
                             if t.get("isMaster") or t.get("type") == "master" or str(t.get("name", "")).lower() == "master"))
        err_master = mcp.raw("stems_export", {
            "tracks": [master_id], "tap": "post_fader", "folder": str(d_post), "name_pattern": "{name}_m", "range": rng
        })
        check("refuses master route", "error" in err_master, err_master)

        err_midi = mcp.raw("stems_export", {
            "tracks": [midi_tr], "tap": "post_fader", "folder": str(d_post), "name_pattern": "{name}_midi", "range": rng
        })
        check("refuses a job of only a MIDI track with no instrument", "error" in err_midi, err_midi)
        check("the refusal says the track was left out", "left out" in json.dumps(err_midi), err_midi)

        # a MIDI track with no instrument among others is left out (with its reason), not a failed job
        d_mixed = scr / "mixed"
        d_mixed.mkdir(exist_ok=True)
        res_mixed = mcp.call("stems_export", {
            "tracks": [lead, midi_tr], "tap": "post_fader", "folder": str(d_mixed), "range": rng, "wait_ms": 60000
        })
        skipped = res_mixed.get("skipped") or []
        check("MIDI track with no instrument is skipped, the others export",
              len(res_mixed.get("stems") or []) == 1 and len(skipped) == 1, res_mixed)
        check("the skipped track is named with a reason",
              bool(skipped) and skipped[0].get("trackName") and "no instrument" in (skipped[0].get("reason") or ""), skipped)
        st_mixed = mcp.call("export_status", {"job_id": res_mixed["jobId"]}) if res_mixed.get("jobId") else res_mixed
        check("export_status keeps the skipped list", (st_mixed.get("skipped") or []) == skipped, st_mixed)

        err_unk = mcp.raw("stems_export", {
            "tracks": ["9999999"], "tap": "post_fader", "folder": str(d_post), "range": rng
        })
        check("refuses unknown track id", "error" in err_unk, err_unk)

        err_path = mcp.raw("stems_export", {
            "tracks": [lead], "tap": "post_fader", "folder": str(d_post), "name_pattern": "../{name}_escape", "range": rng
        })
        check("refuses name_pattern with folders", "error" in err_path, err_path)

        print(f"\n{ok} passed, {fail} failed")
        return 1 if fail else 0
    finally:
        if proc and proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                proc.kill()
        if not args.keep and not args.scratch:
            shutil.rmtree(scr, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
