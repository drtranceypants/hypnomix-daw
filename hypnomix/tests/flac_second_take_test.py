#!/usr/bin/env python3
"""Multi-take FLAC recording (including concurrent playback and >0 dBFS peaks) on the Dummy backend.

  flac_second_take_test.py [--engine hypnomix/engine/engine-dev] [--port 5148] [--scratch DIR] [--keep]

Regression test for Engine 0.5.0 Known Issue #1:
  A second FLAC take recorded while the first take plays stops the transport at ~2.7 s
  (131072 samples / 48 kHz = first DiskWriter::do_flush chunk) and leaves a damaged
  86-byte header-only FLAC file on disk when any sample exceeds unity (|x| > 1.0), because
  SndFileSource did not enable SFC_SET_CLIPPING for clamped integer/FLAC formats.

Checks:
  format       session_set_record_format with FLAC 24-bit, 32-bit float -> 24-bit fallback, and 16-bit
  take1_24     Take 1 on Vox (24-bit FLAC, >= 4 s) records cleanly, valid fLaC, non-zero audio
  take2_track2 Track 2 (Vox2) records 24-bit FLAC (>= 4 s) while Backing + Vox Take 1 play (sum > 0 dBFS)
  take2_same   Take 2 overdub on Vox (>= 4 s) while Backing + Take 1 play (layered, sum > 0 dBFS)
  take3_same   Take 3 consecutive overdub on Vox (>= 4 s) in 32-bit->24-bit FLAC mode
  take_16bit   16-bit FLAC multi-take (Take 1 -> Take 2 while playing, sum > 0 dBFS, >= 4 s each)
  decode       Every recorded FLAC passes STREAMINFO check, flac -t, ffmpeg PCM decode (non-zero RMS),
               sndfile-info, and soundfile (when installed) with duration matching recorded region length
  reopen       Session save + reopen preserves all FLAC regions, plays non-zero audio, and records another take
  log_clean    Zero 'cannot write to disk' / 'Butler write-behind failure' errors in engine log

Exit status: number of failed checks.
"""
import argparse
import glob
import math
import os
import shutil
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time
import urllib.request
import json
import wave

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

NAME = "FlacTakesDemo"
SR = 48000


class Checks:
    def __init__(self):
        self.n_fail = 0
        self.n_ok = 0

    def ok(self, cond, name, detail=""):
        if cond:
            self.n_ok += 1
            print(f"ok   - {name}", flush=True)
        else:
            self.n_fail += 1
            print(f"FAIL - {name} {detail}", flush=True)
        return cond


class EngineError(RuntimeError):
    pass


class Engine:
    def __init__(self, exe, port, scratch, log_path):
        self.exe = exe
        self.port = int(port)
        self.scratch = scratch
        self.log = log_path
        self.proc = None
        self.n = 0
        self.log_f = None

    def start(self, args, timeout=120):
        for i in range(60):
            s = socket.socket()
            s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            try:
                s.bind(("127.0.0.1", self.port))
                break
            except OSError:
                if i == 59:
                    raise EngineError(f"port {self.port} is in use: pick another with --port")
                time.sleep(0.5)
            finally:
                s.close()

        home = os.path.join(self.scratch, "home")
        hm_home = os.path.join(self.scratch, "hm_home")
        hm_app = os.path.join(self.scratch, "hm_app")
        hm_user = os.path.join(self.scratch, "hm_user")
        for d in (home, hm_home, hm_app, hm_user):
            os.makedirs(d, exist_ok=True)

        env = dict(
            os.environ,
            HOME=home,
            XDG_CONFIG_HOME=os.path.join(home, ".config"),
            HYPNOMIX_HOME=hm_home,
            HYPNOMIX_APP_HOME=hm_app,
            HYPNOMIX_USER_HOME=hm_user,
            HYPNOMIX_DISKCARE="off",
        )
        with open(self.log, "a") as f:
            f.write("\n--- start " + " ".join(args) + "\n")
        self.log_f = open(self.log, "a")
        cmd = [
            self.exe,
            "--backend", "None (Dummy)",
            "--device", "Loopback",
            "--port", str(self.port),
            "--no-websockets",
            "--parent-pid", str(os.getpid()),
        ] + args
        self.proc = subprocess.Popen(cmd, stdout=self.log_f, stderr=subprocess.STDOUT, env=env)
        t0 = time.time()
        while time.time() - t0 < timeout:
            txt = open(self.log).read().split("--- start")[-1]
            if "HYPNOMIX-ENGINE READY" in txt:
                return
            if "HYPNOMIX-ENGINE ERROR" in txt or self.proc.poll() is not None:
                self.stop()
                raise EngineError("engine did not start: " + txt[-800:])
            time.sleep(0.2)
        self.stop()
        raise EngineError(f"engine did not get ready in {timeout} s")

    def stop(self):
        if self.proc and self.proc.poll() is None:
            self.proc.send_signal(signal.SIGTERM)
            try:
                self.proc.wait(60)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
        self.proc = None
        if self.log_f:
            try:
                self.log_f.close()
            except Exception:
                pass
            self.log_f = None

    def call(self, name, args=None, timeout=60):
        self.n += 1
        body = json.dumps({
            "jsonrpc": "2.0",
            "id": self.n,
            "method": "tools/call",
            "params": {"name": name, "arguments": args or {}},
        }).encode()
        req = urllib.request.Request(
            f"http://127.0.0.1:{self.port}/mcp",
            data=body,
            headers={
                "Content-Type": "application/json",
                "Accept": "application/json, text/event-stream",
            },
        )
        r = json.loads(urllib.request.urlopen(req, timeout=timeout).read())
        if "error" in r:
            raise EngineError(f"{name}: {r['error']}")
        res = r.get("result", {})
        if res.get("isError"):
            raise EngineError(f"{name}: {json.dumps(res)[:400]}")
        return res.get("structuredContent", res)


def make_backing_wav(path, seconds=15.0, sr=SR, amp=0.85):
    """Create a stereo 48 kHz 16-bit WAV at -1.4 dBFS so Backing alone stays < 1.0,
    and Backing + Take 1 summed on Master exceeds 0 dBFS (> 1.0) via Dummy Loopback."""
    n = int(seconds * sr)
    scale = int(amp * 32767)
    with wave.open(path, "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(sr)
        chunk = 8192
        for start in range(0, n, chunk):
            end = min(n, start + chunk)
            buf = bytearray()
            for i in range(start, end):
                t = i / sr
                s = math.sin(2.0 * math.pi * 440.0 * t)
                v = max(-32767, min(32767, int(scale * s)))
                buf += struct.pack("<hh", v, v)
            w.writeframes(buf)


def audio_files(sess_dir):
    return set(glob.glob(os.path.join(sess_dir, "interchange", NAME, "audiofiles", "*")))


def parse_flac_streaminfo(path):
    """Parse FLAC magic + STREAMINFO block (pure Python)."""
    with open(path, "rb") as f:
        head = f.read(64)
    if len(head) < 42 or head[:4] != b"fLaC":
        return None
    block_type = head[4] & 0x7F
    block_len = int.from_bytes(head[5:8], "big")
    if block_type != 0 or block_len < 34:
        return None
    si = head[8:42]
    packed = int.from_bytes(si[10:18], "big")
    sample_rate = (packed >> 44) & 0xFFFFF
    channels = ((packed >> 41) & 0x7) + 1
    bits_per_sample = ((packed >> 36) & 0x1F) + 1
    total_samples = packed & 0xFFFFFFFFF
    return {
        "sample_rate": sample_rate,
        "channels": channels,
        "bits": bits_per_sample,
        "frames": total_samples,
    }


def verify_flac_file(c, label, path, expected_bits, min_frames=140000, region_len=None):
    size = os.path.getsize(path)
    c.ok(size > 1000, f"{label}: FLAC file is non-empty (>1 KB, not 86-byte stub)",
         f"path={os.path.basename(path)} size={size}")
    si = parse_flac_streaminfo(path)
    c.ok(
        si is not None and si["sample_rate"] == SR and si["bits"] == expected_bits and si["frames"] >= min_frames,
        f"{label}: valid fLaC header ({expected_bits}-bit, {SR} Hz, >= {min_frames} frames)",
        f"streaminfo={si}",
    )
    if region_len is not None and si is not None:
        diff = abs(si["frames"] - region_len)
        c.ok(
            diff <= SR // 5,
            f"{label}: FLAC frame count matches recorded region length",
            f"flac_frames={si['frames']} region_len={region_len} diff={diff}",
        )

    # Verify with flac -t if available
    if shutil.which("flac"):
        r = subprocess.run(["flac", "-t", "--totally-silent", path], capture_output=True, text=True)
        c.ok(r.returncode == 0, f"{label}: flac -t integrity check passes", r.stderr.strip())

    # Verify with sndfile-info if available
    if shutil.which("sndfile-info"):
        r = subprocess.run(["sndfile-info", path], capture_output=True, text=True)
        si_frames = None
        for line in r.stdout.splitlines():
            if line.strip().startswith("Frames") and ":" in line:
                try:
                    si_frames = int(line.split(":", 1)[1].strip())
                except ValueError:
                    pass
        c.ok(
            r.returncode == 0 and f"Sample Rate : {SR}" in r.stdout and si_frames is not None and si_frames >= min_frames,
            f"{label}: sndfile-info decodes cleanly with >= {min_frames} frames",
            f"rc={r.returncode} frames={si_frames}",
        )

    # Decode PCM audio and verify non-zero signal via soundfile (if installed) or ffmpeg
    rms = None
    peak = None
    decoded_frames = 0
    try:
        import soundfile as sf  # type: ignore
        has_sf = True
    except ImportError:
        has_sf = False

    if has_sf:
        try:
            data, dsr = sf.read(path, dtype="float32", always_2d=True)
            decoded_frames = len(data)
            if decoded_frames > 0:
                sq = 0.0
                pk = 0.0
                for v in data[:, 0]:
                    fv = float(v)
                    av = abs(fv)
                    if av > pk:
                        pk = av
                    sq += fv * fv
                rms = math.sqrt(sq / decoded_frames)
                peak = pk
            c.ok(
                dsr == SR and decoded_frames >= min_frames and peak is not None and peak > 0.05 and rms is not None and rms > 0.01,
                f"{label}: soundfile decodes valid non-zero audio",
                f"sr={dsr} frames={decoded_frames} peak={peak} rms={rms}",
            )
        except Exception as e:
            c.ok(False, f"{label}: soundfile decodes valid non-zero audio", repr(e))
    elif shutil.which("ffmpeg"):
        r = subprocess.run(
            ["ffmpeg", "-v", "error", "-i", path, "-f", "f32le", "-acodec", "pcm_f32le", "-"],
            capture_output=True,
        )
        raw = r.stdout
        decoded_frames = len(raw) // 4
        if r.returncode == 0 and decoded_frames > 0:
            samples = struct.unpack(f"<{decoded_frames}f", raw)
            peak = max(abs(x) for x in samples)
            rms = math.sqrt(sum(x * x for x in samples) / decoded_frames)
        c.ok(
            r.returncode == 0 and decoded_frames >= min_frames and peak is not None and peak > 0.05 and rms is not None and rms > 0.01,
            f"{label}: ffmpeg decodes valid non-zero audio",
            f"rc={r.returncode} frames={decoded_frames} peak={peak} rms={rms} err={r.stderr.decode(errors='replace')[:200]}",
        )


def record_take(c, eng, tid, sess_dir, label, target_samples=192000, timeout=15.0, locate_sample=0, expected_bits=24, disarm_after=True):
    """Arm tid, roll transport until `target_samples` (>= 4.0 s so DiskWriter::do_flush triggers at 2.73 s),
    verify transport never stops prematurely, stop, and validate the resulting FLAC file & region."""
    before_files = audio_files(sess_dir)
    before_regs = {
        str(r.get("id") or r.get("regionId"))
        for r in (eng.call("track_get_regions", {"id": tid}).get("regions") or [])
    }

    eng.call("track_set_rec_enable", {"id": tid, "value": True})
    if locate_sample is not None:
        eng.call("transport_locate_sample", {"sample": locate_sample})
    eng.call("transport_set_record_enable", {"enabled": True})
    time.sleep(0.2)
    eng.call("transport_play")

    t0 = time.time()
    stopped_early = None
    max_sample = 0
    while time.time() - t0 < timeout:
        st = eng.call("transport_get_state")
        elapsed = time.time() - t0
        cur_sample = int(st.get("sample", 0))
        if cur_sample > max_sample:
            max_sample = cur_sample
        if elapsed > 0.35 and not st.get("rolling", False):
            stopped_early = (round(elapsed, 2), cur_sample, st.get("state"))
            break
        if cur_sample >= target_samples:
            break
        time.sleep(0.15)

    end_st = eng.call("transport_get_state")
    c.ok(
        stopped_early is None and end_st.get("rolling") is True and max_sample >= target_samples,
        f"{label}: transport rolled past 2.73 s write-chunk without stopping",
        f"stopped_early={stopped_early} max_sample={max_sample} end_rolling={end_st.get('rolling')}",
    )

    eng.call("transport_stop")
    eng.call("transport_set_record_enable", {"enabled": False})
    if disarm_after:
        eng.call("track_set_rec_enable", {"id": tid, "value": False})
    time.sleep(0.8)

    new_files = sorted(audio_files(sess_dir) - before_files)
    flacs = [p for p in new_files if p.endswith(".flac")]
    c.ok(len(flacs) == 1, f"{label}: created 1 new .flac file", f"new_files={[os.path.basename(p) for p in new_files]}")

    after_regs = eng.call("track_get_regions", {"id": tid}).get("regions") or []
    new_regs = [r for r in after_regs if str(r.get("id") or r.get("regionId")) not in before_regs]
    c.ok(len(new_regs) >= 1, f"{label}: created new region on track", f"new_regs={len(new_regs)}")
    reg_len = None
    if new_regs:
        r0 = max(new_regs, key=lambda r: int(r.get("id") or r.get("regionId") or 0))
        reg_len = r0.get("lengthSamples", r0.get("length"))
        c.ok(reg_len is not None and reg_len >= target_samples - SR // 5,
             f"{label}: region has expected duration (>= {target_samples - SR // 5} samples)", f"len={reg_len}")

    if flacs:
        verify_flac_file(c, label, flacs[0], expected_bits=expected_bits, min_frames=target_samples - SR // 5, region_len=reg_len)

    return flacs, new_regs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=5148)
    ap.add_argument("--scratch", default=None)
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    scratch = os.path.abspath(args.scratch) if args.scratch else tempfile.mkdtemp(prefix="hx-flac-takes-test-")
    os.makedirs(scratch, exist_ok=True)
    sess_dir = os.path.join(scratch, NAME)
    if os.path.exists(sess_dir):
        shutil.rmtree(sess_dir)
    log_path = os.path.join(scratch, "engine.log")
    if os.path.exists(log_path):
        os.unlink(log_path)

    backing_wav = os.path.join(scratch, "backing.wav")
    make_backing_wav(backing_wav, seconds=15.0, sr=SR, amp=0.85)

    c = Checks()
    eng = Engine(args.engine, args.port, scratch, log_path)
    recorded_flacs = []
    try:
        eng.start(["--new", "--rate", str(SR), sess_dir, NAME])

        # Import Backing track (-1.4 dBFS stereo tone; Backing + Take 1 sums > 0 dBFS through Loopback)
        imp = eng.call("session_import_audio", {"paths": [backing_wav], "names": ["Backing"]})
        c.ok(bool(imp.get("imported")), "imported Backing track", imp)

        eng.call("tracks_add", {"type": "audio", "name": "Vox", "inputChannels": 1})
        eng.call("tracks_add", {"type": "audio", "name": "Vox2", "inputChannels": 1})
        tl = eng.call("tracks_list").get("tracks", [])
        vox_id = next(t["id"] for t in tl if t.get("name") == "Vox")
        vox2_id = next(t["id"] for t in tl if t.get("name") == "Vox2")

        # Wire both Vox and Vox2 to system:capture_1 (Master L loopback)
        eng.call("track_connect_input", {"track_id": vox_id, "channel": 0, "port": "system:capture_1", "exclusive": True})
        eng.call("track_connect_input", {"track_id": vox2_id, "channel": 0, "port": "system:capture_1", "exclusive": True})

        # 1. Check 24-bit FLAC format setting
        fmt24 = eng.call("session_set_record_format", {"file_type": "flac", "bit_depth": 24, "create_fades": True})
        c.ok(fmt24.get("fileType") == "flac" and fmt24.get("bitDepth") == 24 and fmt24.get("extension") == ".flac",
             "set record format to 24-bit FLAC", fmt24)

        # 2. Take 1 on Vox (24-bit FLAC, 4.0 s; Backing plays at -1.4 dBFS)
        f, _ = record_take(c, eng, vox_id, sess_dir, "take1_vox_24bit", target_samples=192000, expected_bits=24, disarm_after=True)
        recorded_flacs.extend(f)

        # 3. Take 2 on Vox2 while Backing + Vox Take 1 both play back simultaneously (Master sum > 0 dBFS!)
        f, _ = record_take(c, eng, vox2_id, sess_dir, "take2_vox2_while_take1_plays_24bit", target_samples=192000, expected_bits=24, disarm_after=True)
        recorded_flacs.extend(f)

        # 4. Take 2 overdub/layering on Vox itself while Backing + Vox Take 1 + Vox2 play (sum > 0 dBFS!)
        f, _ = record_take(c, eng, vox_id, sess_dir, "take2_vox_overdub_24bit", target_samples=192000, expected_bits=24, disarm_after=False)
        recorded_flacs.extend(f)

        # 5. Test 32-bit float -> 24-bit FLAC fallback and record consecutive Take 3 on Vox (still armed!)
        fmt32 = eng.call("session_set_record_format", {"file_type": "flac", "bit_depth": 32, "create_fades": False})
        c.ok(
            fmt32.get("fileType") == "flac" and fmt32.get("bitDepth") == 24 and fmt32.get("float") is False
            and "32-bit float" in (fmt32.get("note") or ""),
            "FLAC 32-bit float falls back to 24-bit FLAC with note",
            fmt32,
        )
        f, _ = record_take(c, eng, vox_id, sess_dir, "take3_vox_consecutive_24bit", target_samples=192000, expected_bits=24, disarm_after=True)
        recorded_flacs.extend(f)

        # 6. Test 16-bit FLAC multi-take while prior FLAC takes play (sum > 0 dBFS!)
        fmt16 = eng.call("session_set_record_format", {"file_type": "flac", "bit_depth": 16, "create_fades": True})
        c.ok(fmt16.get("fileType") == "flac" and fmt16.get("bitDepth") == 16, "set record format to 16-bit FLAC", fmt16)
        f, _ = record_take(c, eng, vox2_id, sess_dir, "take4_vox2_16bit_over_playing_flac", target_samples=192000, expected_bits=16, disarm_after=True)
        recorded_flacs.extend(f)
        f, _ = record_take(c, eng, vox_id, sess_dir, "take5_vox_16bit_over_playing_flac", target_samples=192000, expected_bits=16, disarm_after=True)
        recorded_flacs.extend(f)

        # 7. Save, stop, reopen and verify persistence + playback + another FLAC take
        eng.call("session_save")
        vox_regs_before = eng.call("track_get_regions", {"id": vox_id}).get("regions") or []
        vox2_regs_before = eng.call("track_get_regions", {"id": vox2_id}).get("regions") or []
        eng.stop()

        eng.start([sess_dir, NAME])
        vox_regs_after = eng.call("track_get_regions", {"id": vox_id}).get("regions") or []
        vox2_regs_after = eng.call("track_get_regions", {"id": vox2_id}).get("regions") or []
        c.ok(
            len(vox_regs_after) == len(vox_regs_before) and len(vox_regs_after) >= 4,
            "reopen preserves all Vox FLAC take regions",
            f"before={len(vox_regs_before)} after={len(vox_regs_after)}",
        )
        c.ok(
            len(vox2_regs_after) == len(vox2_regs_before) and len(vox2_regs_after) >= 2,
            "reopen preserves all Vox2 FLAC take regions",
            f"before={len(vox2_regs_before)} after={len(vox2_regs_after)}",
        )

        # Verify reopened FLAC takes play back non-zero audio
        eng.call("transport_locate_sample", {"sample": 0})
        eng.call("transport_play")
        peak_db = -200.0
        for _ in range(15):
            m = eng.call("meters_get", {"route_ids": [vox_id, vox2_id]})
            for rt in (m.get("routes") or []):
                v = rt.get("peakDb")
                if v is not None and float(v) > peak_db:
                    peak_db = float(v)
            if peak_db > -30.0:
                break
            time.sleep(0.1)
        eng.call("transport_stop")
        c.ok(peak_db > -30.0, "reopened FLAC takes play non-zero audio", f"peakDb={peak_db:.1f}")

        # Record one more 24-bit FLAC take after reopen while prior FLAC takes play
        eng.call("session_set_record_format", {"file_type": "flac", "bit_depth": 24, "create_fades": True})
        f, _ = record_take(c, eng, vox2_id, sess_dir, "take6_vox2_after_reopen_24bit", target_samples=192000, expected_bits=24, disarm_after=True)
        recorded_flacs.extend(f)

        eng.call("session_save")
        eng.stop()

        # 8. Check engine log for disk write failures
        log_txt = open(log_path).read() if os.path.exists(log_path) else ""
        write_errs = [
            line for line in log_txt.splitlines()
            if "cannot write to disk" in line.lower() or "butler write-behind failure" in line.lower()
        ]
        c.ok(len(write_errs) == 0, "engine log has zero disk write / butler write-behind failures", write_errs[:5])

    except Exception as e:
        c.ok(False, "unexpected error", repr(e))
    finally:
        eng.stop()
        if not args.keep and not args.scratch:
            shutil.rmtree(scratch, ignore_errors=True)

    print(f"\n{c.n_ok} passed, {c.n_fail} failed", flush=True)
    return c.n_fail


if __name__ == "__main__":
    sys.exit(main())
