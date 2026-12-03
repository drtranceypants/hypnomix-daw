#!/usr/bin/env python3
"""Engine metronome click and count-in over MCP on the Dummy backend.

  click_test.py [--engine hypnomix/engine/engine-dev] [--port 5015] --scratch DIR [--keep]

Checks, on a new Demo session (120 BPM, 4/4, 48 kHz):
  state      transport_get_state includes clickEnabled, clickGainDb, clickRecordOnly, clickEmphasis, countInBars
  refuse     out-of-range gain_db, invalid count-in bars, unknown arguments
  capture    Click/audio_out 1 routed to a capture track: click on, roll 2 s -> clicks at tempo beat times within 1 ms
  gain       changing gain_db (-12 dB vs 0 dB) changes the captured click peak level accordingly
  off        click disabled produces a silent capture
  count_in   count-in of 1 bar delays recording start by one bar (2.0 s at 120 BPM 4/4)
  persist    save, stop, reopen: countInBars (session file) and clickGainDb (user config session_port.rc) are kept
Exit status: number of failed checks.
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
import xml.etree.ElementTree as ET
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
        body = json.dumps({
            "jsonrpc": "2.0",
            "id": self.n,
            "method": "tools/call",
            "params": {"name": name, "arguments": args or {}},
        }).encode()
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


def start(engine, args, port, log, env):
    eng = subprocess.Popen(
        [engine, "--backend", "None (Dummy)", "--port", str(port), "--no-websockets",
         "--parent-pid", str(os.getpid())] + args,
        stdout=subprocess.PIPE,
        stderr=open(log, "a"),
        text=True,
        env=env,
    )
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


def read_wav_mono(path):
    """Read a WAV (16/24-bit PCM or 32-bit float) as a list of float samples in [-1, 1]."""
    with open(path, "rb") as f:
        data = f.read()
    # Parse RIFF/RF64 chunks
    if data[:4] not in (b"RIFF", b"RF64"):
        raise RuntimeError(f"Not a WAV file: {path}")
    pos = 12
    fmt_tag = ch = sr = bps = 0
    pcm = b""
    while pos + 8 <= len(data):
        cid = data[pos:pos + 4]
        csz = struct.unpack_from("<I", data, pos + 4)[0]
        pos += 8
        if cid == b"fmt ":
            fmt_tag, ch, sr, _, _, bps = struct.unpack_from("<HHIIHH", data, pos)
        elif cid == b"data":
            pcm = data[pos:pos + csz]
            break
        pos += csz + (csz & 1)
    if not pcm or ch == 0:
        return sr, []
    if fmt_tag in (3, 65534) and bps == 32:
        n = len(pcm) // 4
        vals = struct.unpack(f"<{n}f", pcm)
        return sr, list(vals[::ch])
    if fmt_tag == 1 and bps == 16:
        n = len(pcm) // 2
        vals = struct.unpack(f"<{n}h", pcm)
        return sr, [v / 32768.0 for v in vals[::ch]]
    raise RuntimeError(f"Unsupported WAV format: tag={fmt_tag} bps={bps}")


def find_click_onsets(samples, sr, threshold=0.02, min_gap_s=0.15):
    """Return list of onset times (seconds) where |sample| crosses threshold."""
    onsets = []
    min_gap = int(min_gap_s * sr)
    last = -min_gap
    for i, s in enumerate(samples):
        if abs(s) >= threshold and (i - last) >= min_gap:
            onsets.append(i / float(sr))
            last = i
    return onsets


def wire_click_to_track(session_file, track_name):
    """Connect Click/audio_out 1 to track_name/audio_in 1 in the saved session XML."""
    tree = ET.parse(session_file)
    root = tree.getroot()
    wired = False
    for route in root.findall(".//Route"):
        if route.get("name") == track_name:
            for io in route.findall("IO"):
                if io.get("direction") == "Input":
                    for port in io.findall("Port"):
                        if port.get("type") == "audio":
                            # Remove existing connections and connect Click/audio_out 1
                            for c in list(port.findall("Connection")):
                                port.remove(c)
                            ET.SubElement(port, "Connection", {"other": "Click/audio_out 1"})
                            wired = True
                            break
    tree.write(session_file, encoding="utf-8", xml_declaration=True)
    return wired


def newest_wav(audio_dir, before_set):
    after = set(audio_dir.glob("*.wav"))
    created = sorted(after - before_set, key=lambda p: p.stat().st_mtime)
    return created[-1] if created else None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scratch", default="")
    ap.add_argument("--port", type=int, default=5015)
    ap.add_argument("--engine", default=str(TOP / "hypnomix" / "engine" / "engine-dev"))
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    if a.scratch:
        scr = Path(a.scratch).expanduser().resolve()
        if scr.exists():
            shutil.rmtree(scr)
        scr.mkdir(parents=True)
    else:
        scr = Path(tempfile.mkdtemp(prefix="hx-click-"))

    # Isolate HOME so RC config changes never touch the user's real home
    env = os.environ.copy()
    iso_home = scr / "home"
    iso_home.mkdir(parents=True, exist_ok=True)
    env["HOME"] = str(iso_home)
    env["HYPNOMIX_HOME"] = str(scr / "hx_home")
    env["HYPNOMIX_APP_HOME"] = str(scr / "hx_app_home")
    env["HYPNOMIX_DISKCARE"] = "off"

    sess = scr / "Demo"
    log = scr / "engine.log"
    eng = start(a.engine, ["--new", "--rate", "48000", str(sess), "Demo"], a.port, log, env)
    if not check("engine READY on new Demo session", eng is not None):
        return 1

    m = MCP(a.port)
    try:
        sr = int(m.call("session_get_info").get("sampleRate") or 48000)

        # ---------------------------------------------------------------- state & refuse
        st0 = m.call("transport_get_state")
        check(
            "state: transport_get_state includes click and count-in fields",
            all(k in st0 for k in ("clickEnabled", "clickGainDb", "clickRecordOnly", "clickEmphasis", "countInBars")),
            st0,
        )
        check("state: countInBars starts at 0", st0.get("countInBars") == 0, st0)

        for what, tool, args, word in (
            ("gain_db below -40", "transport_set_click", {"gain_db": -50}, "-40"),
            ("gain_db above +6", "transport_set_click", {"gain_db": 10}, "+6"),
            ("unknown arg on set_click", "transport_set_click", {"bogus": True}, "Unknown argument"),
            ("count_in bars=3", "transport_set_count_in", {"bars": 3}, "0, 1, 2, or 4"),
            ("count_in missing bars", "transport_set_count_in", {}, "required"),
        ):
            e = m.error(tool, args)
            check("refuse: " + what, word in e, e)

        # Verify Click IO is connected by default in the saved session XML
        m.call("tracks_add", {"name": "ClickCap", "type": "audio", "inputChannels": 1, "outputChannels": 2})
        m.call("session_save")
        stop(eng)

        session_file = sess / "Demo.ardour"
        port_rcs = list(iso_home.rglob("session_port.rc"))
        click_conns = []
        if port_rcs:
            ptree = ET.parse(port_rcs[0])
            click_conns = [c.get("other") for c in ptree.getroot().findall(".//Click//ExtConnection") if c.get("other")]
        check("routing: Click IO connected to main physical outputs by default", len(click_conns) >= 2,
              f"port_rcs={port_rcs} conns={click_conns}")

        # Route Click/audio_out 1 -> ClickCap/audio_in 1 so we can capture the exact click waveform
        check("setup: wired Click/audio_out 1 to ClickCap", wire_click_to_track(session_file, "ClickCap"))

        eng = start(a.engine, [str(sess), "Demo"], a.port, log, env)
        if not check("reopen: engine READY with ClickCap wired", eng is not None):
            return fail

        tracks = m.call("tracks_list").get("tracks", [])
        cap_track = next((t for t in tracks if t.get("name") == "ClickCap"), None)
        if not check("setup: found ClickCap track", cap_track is not None, tracks):
            return fail
        cap_id = cap_track["id"]

        audio_dir = sess / "interchange" / "Demo" / "audiofiles"

        def capture_click(duration_s):
            before = set(audio_dir.glob("*.wav")) if audio_dir.exists() else set()
            m.call("transport_locate_sample", {"sample": 0})
            m.call("track_set_rec_enable", {"id": cap_id, "value": True})
            m.call("transport_set_record_enable", {"enabled": True})
            m.call("transport_play")
            time.sleep(duration_s)
            m.call("transport_stop")
            m.call("transport_set_record_enable", {"enabled": False})
            m.call("track_set_rec_enable", {"id": cap_id, "value": False})
            wav = newest_wav(audio_dir, before)
            if not wav:
                return None, []
            return read_wav_mono(wav)

        # ---------------------------------------------------------------- capture: click on at 0 dB
        r = m.call("transport_set_click", {"enabled": True, "gain_db": 0.0, "record_only": False, "emphasis": True})
        check("click on: reply shows enabled=True, gain=0.0", r.get("clickEnabled") is True and abs(r.get("clickGainDb", 99)) < 0.1, r)

        wav_sr, samples_0db = capture_click(2.2)
        peak_0db = max((abs(s) for s in samples_0db), default=0.0)
        onsets = find_click_onsets(samples_0db, wav_sr or sr, threshold=0.02)
        # At 120 BPM, beats are at 0.0, 0.5, 1.0, 1.5, 2.0 s
        check("capture: at least 3 clicks detected in 2.2 s roll", len(onsets) >= 3, f"onsets={onsets}, peak={peak_0db}")
        if len(onsets) >= 3:
            # Check beat spacing (every beat 0.500 s apart within 1 ms) and alignment to 0.5 s grid
            diffs = [abs((t % 0.5) if (t % 0.5) <= 0.25 else (0.5 - (t % 0.5))) for t in onsets[:4]]
            max_err_ms = max(diffs) * 1000.0
            check(f"capture: click beat times within 1 ms (max err {max_err_ms:.3f} ms)", max_err_ms <= 1.0, f"onsets={onsets}")

        # ---------------------------------------------------------------- gain: -12 dB
        m.call("transport_set_click", {"gain_db": -12.0})
        st_g = m.call("transport_get_state")
        check("gain: transport_get_state reads -12 dB", abs(st_g.get("clickGainDb", 0) - (-12.0)) <= 0.2, st_g)
        _, samples_m12 = capture_click(1.2)
        peak_m12 = max((abs(s) for s in samples_m12), default=0.0)
        if peak_0db > 0 and peak_m12 > 0:
            delta_db = 20.0 * math.log10(peak_m12 / peak_0db)
            check(f"gain: -12 dB lowers click peak by ~12 dB (got {delta_db:.2f} dB)", -14.0 <= delta_db <= -10.0,
                  f"peak_0db={peak_0db:.4f}, peak_m12={peak_m12:.4f}")
        else:
            check("gain: non-zero peaks for 0 dB and -12 dB", False, f"peak_0db={peak_0db}, peak_m12={peak_m12}")

        # ---------------------------------------------------------------- off: silent
        m.call("transport_set_click", {"enabled": False})
        st_off = m.call("transport_get_state")
        check("off: transport_get_state reads clickEnabled=False", st_off.get("clickEnabled") is False, st_off)
        _, samples_off = capture_click(1.0)
        peak_off = max((abs(s) for s in samples_off), default=0.0)
        check("off: click disabled is silent", peak_off < 1e-6, f"peak_off={peak_off}")

        # ---------------------------------------------------------------- count-in: 1 bar
        # 1 bar at 120 BPM 4/4 = 2.0 s. Start recording at sample 0, sleep 1.0 s -> still counting in (rolling=False, sample=0).
        # Then sleep another 2.0 s (total 3.0 s) -> rolling=True, recorded region length ~1.0 s (delayed by 1 bar).
        ci_r = m.call("transport_set_count_in", {"bars": 1})
        check("count-in: set to 1 bar", ci_r.get("countInBars") == 1, ci_r)
        regs_before = {str(r.get("id") or r.get("regionId"))
                       for r in m.call("track_get_regions", {"id": cap_id}).get("regions", [])}
        m.call("transport_locate_sample", {"sample": 0})
        m.call("track_set_rec_enable", {"id": cap_id, "value": True})
        m.call("transport_set_record_enable", {"enabled": True})
        m.call("transport_play")
        time.sleep(0.8)
        st_mid = m.call("transport_get_state")
        check("count-in: during 1-bar count-in (0.8 s), transport has not started rolling yet",
              st_mid.get("rolling") is False and st_mid.get("sample") == 0, st_mid)
        time.sleep(2.2)
        st_after = m.call("transport_get_state")
        check("count-in: after 1 bar (3.0 s total), transport is rolling past 0",
              st_after.get("rolling") is True and st_after.get("sample", 0) > 0, st_after)
        m.call("transport_stop")
        m.call("transport_set_record_enable", {"enabled": False})
        m.call("track_set_rec_enable", {"id": cap_id, "value": False})
        # The recorded region starts at the roll position (sample 0) and holds only the ~1 s after the count-in,
        # not the whole ~3 s: recording started one bar (2.0 s) after play was pressed.
        new_regs = [r for r in m.call("track_get_regions", {"id": cap_id}).get("regions", [])
                    if str(r.get("id") or r.get("regionId")) not in regs_before]
        reg = new_regs[-1] if new_regs else {}
        reg_len_s = reg.get("lengthSamples", 0) / float(sr)
        check("count-in: recorded region starts at the roll position",
              bool(reg) and abs(int(reg.get("startSample", -1))) <= 64, reg)
        check(f"count-in: recorded region is about 1 s, not 3 s (got {reg_len_s:.2f} s)",
              0.2 <= reg_len_s <= 1.6, reg)

        # ---------------------------------------------------------------- persist: save & reopen
        m.call("transport_set_click", {"enabled": True, "gain_db": -6.0, "record_only": True, "emphasis": False})
        m.call("transport_set_count_in", {"bars": 4})
        m.call("session_save")
        stop(eng)

        eng = start(a.engine, [str(sess), "Demo"], a.port, log, env)
        if not check("persist: engine READY after reopen", eng is not None):
            return fail
        st_re = m.call("transport_get_state")
        check("persist: countInBars=4 kept per session", st_re.get("countInBars") == 4, st_re)
        check("persist: clickGainDb=-6.0 kept across reopen (user config session_port.rc, not the session file)",
              abs(st_re.get("clickGainDb", 0) - (-6.0)) <= 0.2, st_re)
    except Exception as e:  # noqa: BLE001
        check("no exception", False, repr(e))
    finally:
        stop(eng)
        if not a.keep and fail == 0:
            shutil.rmtree(scr, ignore_errors=True)
    print(f"# {ok} ok, {fail} failed")
    return fail


if __name__ == "__main__":
    sys.exit(main())
