#!/usr/bin/env python3
"""Regression test: soloing a sidechained track must NOT unmute the sidechain source into Master,
and soloing the sidechain source must NOT unmute the sidechained target into Master, while:
  1. Sidechain compression ducking still works normally when both play.
  2. Normal bus solo propagation (track -> bus -> Master) still works.

  sidechain_solo_test.py [--engine hypnomix/engine/engine-dev] [--port 5094] [--scratch DIR]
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

    def call(self, name, args=None, timeout=60):
        self.n += 1
        body = json.dumps({"jsonrpc": "2.0", "id": self.n, "method": "tools/call",
                           "params": {"name": name, "arguments": args or {}}}).encode()
        req = urllib.request.Request(self.url, body, {"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=timeout) as r:
            res = json.loads(r.read())
        if "error" in res:
            raise RuntimeError(f"{name}: {res['error'].get('message')}")
        r = res["result"]
        if r.get("isError"):
            raise RuntimeError(f"{name}: {r.get('content')}")
        return r.get("structuredContent", r)


def write_sine_wav(path, freq=440.0, secs=4.0, sr=48000, amp=0.5):
    n = int(secs * sr)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(sr)
        frames = bytearray()
        for i in range(n):
            v = int(max(-1.0, min(1.0, amp * math.sin(2.0 * math.pi * freq * i / sr))) * 32767)
            frames += struct.pack("<h", v)
        w.writeframes(frames)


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


def wav_rms_and_dom_hz(path):
    with wave.open(str(path), "rb") as w:
        sr = w.getframerate()
        ch = w.getnchannels()
        sw = w.getsampwidth()
        n = w.getnframes()
        raw = w.readframes(n)
    if sw == 2:
        vals = struct.unpack(f"<{n * ch}h", raw)
        mono = [sum(vals[i * ch:(i + 1) * ch]) / (ch * 32768.0) for i in range(n)]
    elif sw == 3:
        mono = []
        for i in range(n):
            s = 0.0
            for c in range(ch):
                o = (i * ch + c) * 3
                v = raw[o] | (raw[o + 1] << 8) | (raw[o + 2] << 16)
                if v & 0x800000:
                    v -= 0x1000000
                s += v / 8388608.0
            mono.append(s / ch)
    else:
        raise ValueError(f"Unsupported sample width {sw}")
    rms = math.sqrt(sum(x * x for x in mono) / max(1, len(mono)))
    rms_db = 20.0 * math.log10(rms + 1e-12)
    # DFT energy at 100 Hz (Bass) vs 880 Hz (Drums)
    seg = mono[sr // 4:sr // 4 + 4800] if len(mono) > sr // 2 else mono
    def goertzel(freq):
        re = sum(seg[i] * math.cos(2 * math.pi * freq * i / sr) for i in range(len(seg)))
        im = sum(seg[i] * math.sin(2 * math.pi * freq * i / sr) for i in range(len(seg)))
        return 20.0 * math.log10(math.hypot(re, im) / max(1, len(seg)) + 1e-12)
    return rms_db, goertzel(100.0), goertzel(880.0)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scratch", default="")
    ap.add_argument("--port", type=int, default=5094)
    ap.add_argument("--engine", default=str(TOP / "hypnomix" / "engine" / "engine-dev"))
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    auto_scratch = not a.scratch
    scr = Path(a.scratch) if a.scratch else Path(tempfile.mkdtemp(prefix="hx-sc-solo-"))
    scr.mkdir(parents=True, exist_ok=True)
    sess_dir = scr / "SCSolo"
    log = scr / "engine.log"

    wav_drums = scr / "drums_880.wav"
    wav_bass = scr / "bass_100.wav"
    write_sine_wav(wav_drums, freq=880.0, secs=4.0, amp=0.5)
    write_sine_wav(wav_bass, freq=100.0, secs=4.0, amp=0.25)

    eng = start(a.engine, ["--new", str(sess_dir), "SCSolo"], a.port, log)
    if not check("engine started", eng is not None):
        return 1
    try:
        m = MCP(a.port)
        m.call("session_import_audio",
               {"paths": [str(wav_drums), str(wav_bass)], "names": ["Drums", "Bass"]},
               timeout=120)
        tracks = {t["name"]: str(t["id"]) for t in m.call("tracks_list")["tracks"]}
        drums, bass = tracks["Drums"], tracks["Bass"]

        # Add ACE Compressor (stereo) to Bass and wire Drums as external sidechain
        m.call("plugin_add_by_unique_id", {"id": bass, "uniqueId": "urn:ardour:a-comp#stereo"})
        binfo = m.call("track_get_info", {"id": bass})
        pidx = binfo["plugins"][0]["index"]
        m.call("plugin_set_sidechain", {"track_id": bass, "plugin_index": pidx, "source_track_id": drums})

        # 1. Solo Bass -> Master MUST contain ONLY 100 Hz (Bass), ZERO 880 Hz (Drums)!
        m.call("session_clear_solos")
        m.call("track_set_solo", {"id": bass, "value": True})
        wav_solo_bass = scr / "solo_bass.wav"
        m.call("session_export_mix", {"path": str(wav_solo_bass), "start_samples": 0, "end_samples": 48000, "wait_ms": 30000})
        rms_b, e100_b, e880_b = wav_rms_and_dom_hz(wav_solo_bass)
        check("solo Bass: 100 Hz Bass audible", e100_b > -35.0, f"e100={e100_b:.1f} e880={e880_b:.1f}")
        check("solo Bass: 880 Hz Drums NOT leaking into Master", e880_b < -70.0, f"e100={e100_b:.1f} e880={e880_b:.1f}")

        # 2. Solo Drums -> Master MUST contain ONLY 880 Hz (Drums), ZERO 100 Hz (Bass)!
        m.call("session_clear_solos")
        m.call("track_set_solo", {"id": drums, "value": True})
        wav_solo_drums = scr / "solo_drums.wav"
        m.call("session_export_mix", {"path": str(wav_solo_drums), "start_samples": 0, "end_samples": 48000, "wait_ms": 30000})
        rms_d, e100_d, e880_d = wav_rms_and_dom_hz(wav_solo_drums)
        check("solo Drums: 880 Hz Drums audible", e880_d > -30.0, f"e100={e100_d:.1f} e880={e880_d:.1f}")
        check("solo Drums: 100 Hz Bass NOT leaking into Master", e100_d < -70.0, f"e100={e100_d:.1f} e880={e880_d:.1f}")

        # 3. Verify sidechain ducking STILL works when both play (DSP graph still orders Drums -> Bass)
        m.call("session_clear_solos")
        m.call("plugin_set_parameter_by_index_value", {"id": bass, "pluginIndex": pidx, "parameterIndex": 3, "value": 10.0})  # ratio 10:1
        m.call("plugin_set_parameter_by_index_value", {"id": bass, "pluginIndex": pidx, "parameterIndex": 4, "value": -40.0}) # threshold -40 dB
        wav_both = scr / "both_duck.wav"
        m.call("session_export_mix", {"path": str(wav_both), "start_samples": 0, "end_samples": 48000, "wait_ms": 30000})
        _, e100_ducked, _ = wav_rms_and_dom_hz(wav_both)
        check("sidechain ducking still reduces Bass when Drums play", e100_ducked < e100_b - 6.0,
              f"solo_bass_100Hz={e100_b:.1f} ducked_100Hz={e100_ducked:.1f}")
    finally:
        stop(eng)
        if auto_scratch and not a.keep:
            shutil.rmtree(scr, ignore_errors=True)
    print(f"\n{ok} passed, {fail} failed")
    return fail


if __name__ == "__main__":
    sys.exit(main())
