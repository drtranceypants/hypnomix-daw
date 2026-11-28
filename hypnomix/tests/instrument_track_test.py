#!/usr/bin/env python3
"""Instrument tracks and SF2 loading over MCP: track_add_midi, instrument_set, sf2_load, on the Dummy backend.

  instrument_track_test.py [--engine hypnomix/engine/engine-dev] [--port 5073] --scratch DIR [--keep]

A new session "Demo" (120 BPM, 4/4). Checks, each printed:
  add_midi   create a MIDI track with the bundled synth (Reasonable Synth) as its first processor
  render_rs  add a MIDI region with notes and bounce the track: non-silent audio
  swap_inst  instrument_set swaps the instrument to ACE Fluid Synth
  sf2_refuse sf2_load refuses a missing file, a non-.sf2/.sf3 file and a .sf2 that is not a soundfont, in one sentence
  sf2_load   generate a minimal valid SF2 with a sine sample, load it via sf2_load, report presets, and bounce non-silent audio
Exit status: number of failed checks.
"""
import argparse, json, math, os, shutil, signal, struct, subprocess, sys, time, urllib.request, wave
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


def write_minimal_sine_sf2(path: Path, sr: int = 44100, freq: float = 440.0):
    """Write a minimal valid SoundFont 2 (.sf2) file with one 440 Hz sine wave preset (Bank 0, Program 0)."""
    def chunk(tag: bytes, data: bytes) -> bytes:
        pad = b"\x00" if (len(data) & 1) else b""
        return tag + struct.pack("<I", len(data)) + data + pad

    def list_chunk(list_type: bytes, body: bytes) -> bytes:
        return chunk(b"LIST", list_type + body)

    # 1 second looped sine wave (44100 samples) + 46 zero samples required after sample end by SF2 spec
    n_samples = sr
    pcm = bytearray()
    for i in range(n_samples):
        val = int(28000 * math.sin(2.0 * math.pi * freq * i / sr))
        pcm += struct.pack("<h", val)
    pcm += b"\x00\x00" * 46

    # INFO list
    info = b"".join([
        chunk(b"ifil", struct.pack("<HH", 2, 1)),
        chunk(b"isng", b"EMU8000\x00"),
        chunk(b"INAM", b"TestSine\x00\x00"),
    ])
    info_list = list_chunk(b"INFO", info)

    # sdta list
    sdta_list = list_chunk(b"sdta", chunk(b"smpl", bytes(pcm)))

    # pdta list: 1 preset ("Sine", bank 0, prog 0) -> 1 instrument ("SineInst") -> 1 sample ("SineWave")
    def pad20(s: bytes) -> bytes:
        return s[:19] + b"\x00" * (20 - len(s[:19]))

    # phdr: 38 bytes each (preset + terminal EOP)
    phdr = struct.pack("<20sHHHIII", pad20(b"Sine"), 0, 0, 0, 0, 0, 0)
    phdr += struct.pack("<20sHHHIII", pad20(b"EOP"), 0, 0, 1, 0, 0, 0)

    # pbag: 4 bytes each (gen_idx, mod_idx) + terminal
    pbag = struct.pack("<HH", 0, 0) + struct.pack("<HH", 1, 0)

    # pmod: 10 bytes terminal
    pmod = b"\x00" * 10

    # pgen: 4 bytes each (oper=41 instrument -> 0) + terminal
    pgen = struct.pack("<HH", 41, 0) + struct.pack("<HH", 0, 0)

    # inst: 22 bytes each (name, bag_idx) + terminal EOI
    inst = struct.pack("<20sH", pad20(b"SineInst"), 0)
    inst += struct.pack("<20sH", pad20(b"EOI"), 1)

    # ibag: 4 bytes each + terminal
    ibag = struct.pack("<HH", 0, 0) + struct.pack("<HH", 2, 0)

    # imod: 10 bytes terminal
    imod = b"\x00" * 10

    # igen: oper=54 sampleModes=1 (loop continuously), oper=53 sampleID=0 + terminal
    igen = struct.pack("<HH", 54, 1) + struct.pack("<HH", 53, 0) + struct.pack("<HH", 0, 0)

    # shdr: 46 bytes each + terminal EOS
    # name(20), start(I), end(I), startLoop(I), endLoop(I), sampleRate(I), origPitch(B), pitchCorr(b), sampleLink(H), sampleType(H)
    shdr = struct.pack("<20sIIIIIBbHH", pad20(b"SineWave"), 0, n_samples, 0, n_samples, sr, 69, 0, 0, 1)
    shdr += struct.pack("<20sIIIIIBbHH", pad20(b"EOS"), 0, 0, 0, 0, 0, 0, 0, 0, 0)

    pdta = b"".join([
        chunk(b"phdr", phdr),
        chunk(b"pbag", pbag),
        chunk(b"pmod", pmod),
        chunk(b"pgen", pgen),
        chunk(b"inst", inst),
        chunk(b"ibag", ibag),
        chunk(b"imod", imod),
        chunk(b"igen", igen),
        chunk(b"shdr", shdr),
    ])
    pdta_list = list_chunk(b"pdta", pdta)

    body = b"sfbk" + info_list + sdta_list + pdta_list
    riff = b"RIFF" + struct.pack("<I", len(body)) + body
    path.write_bytes(riff)


def wav_peak(path: Path) -> float:
    with wave.open(str(path), "rb") as w:
        sw = w.getsampwidth()
        n = w.getnframes()
        raw = w.readframes(n)
    if not raw:
        return 0.0
    if sw == 2:
        vals = struct.unpack(f"<{len(raw)//2}h", raw)
        return max(abs(v) for v in vals) / 32768.0
    if sw == 3:
        peak = 0
        for i in range(0, len(raw), 3):
            v = raw[i] | (raw[i + 1] << 8) | (raw[i + 2] << 16)
            if v & 0x800000:
                v -= 0x1000000
            if abs(v) > peak:
                peak = abs(v)
        return peak / 8388608.0
    if sw == 4:
        vals = struct.unpack(f"<{len(raw)//4}f", raw)
        return max(abs(v) for v in vals)
    return 0.0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--port", type=int, default=5073)
    ap.add_argument("--engine", default=str(TOP / "hypnomix" / "engine" / "engine-dev"))
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    scr = Path(a.scratch)
    if scr.exists():
        shutil.rmtree(scr)
    scr.mkdir(parents=True)
    sess_dir = scr / "Demo"
    log = scr / "engine.log"

    eng = start(a.engine, ["--new", str(sess_dir), "Demo"], a.port, log)
    if not check("engine started", eng is not None, f"see {log}"):
        return 1

    try:
        mcp = MCP(a.port)

        # 1. Create MIDI track with bundled Reasonable Synth
        r = mcp.call("track_add_midi", {"name": "Keys", "instrument": "Reasonable Synth"})
        track_id = r.get("trackId", "")
        inst = r.get("instrument") or {}
        check("track_add_midi created track", bool(track_id) and r.get("type") == "midi", r)
        check("track_add_midi installed instrument first",
              inst.get("pluginIndex") == 0 and "reasonable" in inst.get("name", "").lower(), r)

        # 2. Add a MIDI region with notes and bounce to verify non-silent audio
        reg = mcp.call("midi_region_add", {"trackId": track_id, "startSample": 0, "endSample": 96000, "name": "Riff"})
        reg_id = (reg.get("created") or {}).get("regionId") or reg.get("regionId") or ""
        check("midi_region_add created region", bool(reg_id), reg)

        mcp.call("midi_note_add", {
            "regionId": reg_id,
            "note": 69,
            "velocity": 100,
            "regionBeat": 0.0,
            "lengthBeats": 2.0,
            "channel": 1,
        })

        wav1 = scr / "bounce_rs.wav"
        b1 = mcp.call("track_bounce", {
            "track_id": track_id,
            "path": str(wav1),
            "start_samples": 0,
            "end_samples": 96000,
            "wait_ms": 30000,
        })
        pk1 = wav_peak(wav1) if wav1.exists() else 0.0
        check("bounce with Reasonable Synth is non-silent", wav1.exists() and pk1 > 1e-4, f"peak={pk1} resp={b1}")

        # 3. Swap instrument to ACE Fluid Synth via instrument_set
        sw = mcp.call("instrument_set", {"track_id": track_id, "instrument": "urn:ardour:a-fluidsynth"})
        sw_inst = sw.get("instrument") or {}
        proc_id = sw_inst.get("processorId", "")
        check("instrument_set swapped to ACE Fluid Synth",
              bool(proc_id) and "fluid" in sw_inst.get("name", "").lower() and sw_inst.get("pluginIndex") == 0, sw)

        # 4. sf2_load refuses missing file and non-.sf2/.sf3 file
        err_missing = mcp.error("sf2_load", {"track_id": track_id, "processor_id": proc_id, "path": str(scr / "nope.sf2")})
        check("sf2_load refuses missing file", bool(err_missing) and "\n" not in err_missing.strip(), err_missing)

        bad_ext = scr / "not_a_sf.txt"
        bad_ext.write_text("hello")
        err_ext = mcp.error("sf2_load", {"track_id": track_id, "processor_id": proc_id, "path": str(bad_ext)})
        check("sf2_load refuses non-.sf2/.sf3 file", bool(err_ext) and "\n" not in err_ext.strip(), err_ext)

        # a .sf2 name on a file that is not a soundfont: the player never confirms it, so it must not report success
        garbage = scr / "garbage.sf2"
        garbage.write_bytes(b"not a soundfont")
        err_garbage = mcp.error("sf2_load", {"track_id": track_id, "processor_id": proc_id, "path": str(garbage)})
        check("sf2_load refuses a .sf2 file that is not a soundfont", bool(err_garbage) and "\n" not in err_garbage.strip(), err_garbage)

        # 5. Generate minimal valid SF2 with sine sample, load it, and bounce non-silent audio
        sf2_path = scr / "test_sine.sf2"
        write_minimal_sine_sf2(sf2_path)
        sf = mcp.call("sf2_load", {"track_id": track_id, "processor_id": proc_id, "path": str(sf2_path)})
        check("sf2_load loaded generated SF2", sf.get("path") == str(sf2_path), sf)
        check("sf2_load reported presets/banks", sf.get("presetCount", 0) >= 1 and len(sf.get("banks", [])) >= 1, sf)

        wav2 = scr / "bounce_sf2.wav"
        b2 = mcp.call("track_bounce", {
            "track_id": track_id,
            "path": str(wav2),
            "start_samples": 0,
            "end_samples": 96000,
            "wait_ms": 30000,
        })
        pk2 = wav_peak(wav2) if wav2.exists() else 0.0
        check("bounce with loaded SF2 is non-silent", wav2.exists() and pk2 > 1e-4, f"peak={pk2} resp={b2}")

    finally:
        stop(eng)
        if not a.keep and fail == 0:
            shutil.rmtree(scr, ignore_errors=True)

    print(f"# {ok} passed, {fail} failed")
    return fail


if __name__ == "__main__":
    sys.exit(main())
