#!/usr/bin/env python3
"""VCA faders over MCP, on the Dummy backend.

  vca_test.py [--engine hypnomix/engine/engine-dev] [--port 5031] [--scratch DIR] [--keep]

A new session "Demo" with three audio tracks (Lead, Keys, Bass) each playing a steady 1 kHz tone.
Checks, each printed:
  create     vca_create makes a VCA; vca_list lists it at 0 dB, unmuted, unsoloed, no tracks
  assign     vca_assign assigns Lead and Keys; vca_list reports both in assignedTrackIds
  gain       vca_set_gain_db(-6) lowers Lead and Keys by ~6 dB in a bounce while Bass stays at unity
  mute_solo  vca_set_mute(true/false) and vca_set_solo(true/false) update state and mute/unmute tracks
  persist    session_save, stop, reopen: VCA, gain, and track assignments survive
  unassign   vca_unassign removes Keys; only Lead remains assigned
  remove     vca_remove without confirm is refused; confirm: true removes the VCA and vca_list is empty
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

    def raw(self, name, args=None, timeout=120):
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

    def call(self, name, args=None, timeout=120):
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
    eng = subprocess.Popen(
        [engine, "--backend", "None (Dummy)", "--port", str(port), "--no-websockets",
         "--parent-pid", str(os.getpid())] + args,
        stdout=subprocess.PIPE,
        stderr=open(log, "a"),
        text=True,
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


def write_tone_wav(path, sr, secs, freq, dbfs):
    n = int(sr * secs)
    amp = (10 ** (dbfs / 20.0)) * 32767.0
    frames = bytearray()
    for i in range(n):
        s = int(max(-32767, min(32767, round(amp * math.sin(2.0 * math.pi * freq * i / sr)))))
        frames += struct.pack("<h", s)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(sr)
        w.writeframes(bytes(frames))


def wav_rms_db(path):
    with wave.open(str(path), "rb") as w:
        ch = w.getnchannels()
        sw = w.getsampwidth()
        n = w.getnframes()
        raw = w.readframes(n)
    if sw != 2 or n == 0:
        raise RuntimeError(f"unexpected wav format: ch={ch} sw={sw} n={n}")
    samples = struct.unpack(f"<{n * ch}h", raw)
    # use channel 0, middle 50% to avoid any edge ramp
    ch0 = samples[0::ch]
    a = len(ch0) // 4
    b = (len(ch0) * 3) // 4
    seg = ch0[a:b]
    if not seg:
        return -200.0
    mean_sq = sum((s / 32768.0) ** 2 for s in seg) / len(seg)
    return 10.0 * math.log10(mean_sq) if mean_sq > 0.0 else -200.0


def bounce_rms_db(m, tid, path, sr, secs):
    b = m.call("track_bounce", {
        "track_id": tid,
        "path": str(path),
        "start_samples": 0,
        "end_samples": int(secs * sr),
        "bit_depth": 16,
        "wait_ms": 120000,
    }, timeout=180)
    if b.get("state") != "done":
        raise RuntimeError("bounce failed: " + json.dumps(b)[:300])
    return wav_rms_db(path)


def add_audio_track(m, name, wav_path):
    m.call("session_import_audio", {"paths": [str(wav_path)], "names": [name]}, timeout=300)
    tracks = m.call("tracks_list", {"includeHidden": True}).get("tracks", [])
    for t in tracks:
        if t.get("name") == name:
            return str(t["id"])
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=str(TOP / "hypnomix/engine/engine-dev"))
    ap.add_argument("--port", type=int, default=5031)
    ap.add_argument("--scratch", default="")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    scratch = Path(args.scratch) if args.scratch else Path(tempfile.mkdtemp(prefix="hx-vca-"))
    scratch.mkdir(parents=True, exist_ok=True)
    sess = scratch / "Demo"
    log = scratch / "engine.log"
    tone = scratch / "tone.wav"
    sr = 48000
    secs = 2.0
    write_tone_wav(tone, sr, secs, 1000.0, -12.0)

    eng = start(args.engine, ["--new", str(sess), "Demo"], args.port, log)
    if not check("engine starts", eng is not None, f"see {log}"):
        return 1

    try:
        m = MCP(args.port)

        # Create three tracks: Lead, Keys, Bass
        lead = add_audio_track(m, "Lead", tone)
        keys = add_audio_track(m, "Keys", tone)
        bass = add_audio_track(m, "Bass", tone)
        check("three tracks created", bool(lead and keys and bass), f"lead={lead} keys={keys} bass={bass}")

        # Baseline bounce levels at unity
        lead_0 = bounce_rms_db(m, lead, scratch / "lead_0.wav", sr, secs)
        keys_0 = bounce_rms_db(m, keys, scratch / "keys_0.wav", sr, secs)
        bass_0 = bounce_rms_db(m, bass, scratch / "bass_0.wav", sr, secs)
        check("baseline tones audible", lead_0 > -25 and keys_0 > -25 and bass_0 > -25,
              f"lead={lead_0:.2f} keys={keys_0:.2f} bass={bass_0:.2f}")

        # Create a VCA
        vca = m.call("vca_create", {"name": "Music VCA"})
        vca_id = vca.get("id")
        check("vca_create returns id and name", bool(vca_id) and vca.get("name") == "Music VCA", vca)

        lst = m.call("vca_list").get("vcas", [])
        check("vca_list shows new VCA", len(lst) == 1 and lst[0]["id"] == vca_id
              and abs(lst[0]["gainDb"]) < 0.05 and not lst[0]["mute"] and not lst[0]["solo"]
              and lst[0]["assignedTrackIds"] == [], lst)

        # Assign Lead and Keys to the VCA
        assigned = m.call("vca_assign", {"vca_id": vca_id, "track_ids": [lead, keys]})
        check("vca_assign assigns Lead and Keys",
              set(assigned.get("assignedTrackIds", [])) == {lead, keys}, assigned)

        # Set VCA gain to -6 dB: Lead and Keys drop by ~6 dB, Bass stays unchanged
        g_res = m.call("vca_set_gain_db", {"vca_id": vca_id, "db": -6.0})
        check("vca_set_gain_db(-6) reports -6 dB", abs(g_res.get("gainDb", 0.0) - (-6.0)) < 0.1, g_res)

        lead_6 = bounce_rms_db(m, lead, scratch / "lead_6.wav", sr, secs)
        keys_6 = bounce_rms_db(m, keys, scratch / "keys_6.wav", sr, secs)
        bass_6 = bounce_rms_db(m, bass, scratch / "bass_6.wav", sr, secs)
        check("Lead dropped by ~6 dB", abs((lead_6 - lead_0) - (-6.0)) < 0.5,
              f"lead_0={lead_0:.2f} lead_6={lead_6:.2f} diff={lead_6 - lead_0:.2f}")
        check("Keys dropped by ~6 dB", abs((keys_6 - keys_0) - (-6.0)) < 0.5,
              f"keys_0={keys_0:.2f} keys_6={keys_6:.2f} diff={keys_6 - keys_0:.2f}")
        check("Bass stayed unchanged", abs(bass_6 - bass_0) < 0.2,
              f"bass_0={bass_0:.2f} bass_6={bass_6:.2f} diff={bass_6 - bass_0:.2f}")

        # Mute and solo
        m_on = m.call("vca_set_mute", {"vca_id": vca_id, "on": True})
        check("vca_set_mute(true)", m_on.get("mute") is True, m_on)
        m_off = m.call("vca_set_mute", {"vca_id": vca_id, "on": False})
        check("vca_set_mute(false)", m_off.get("mute") is False, m_off)

        s_on = m.call("vca_set_solo", {"vca_id": vca_id, "on": True})
        check("vca_set_solo(true)", s_on.get("solo") is True, s_on)
        s_off = m.call("vca_set_solo", {"vca_id": vca_id, "on": False})
        check("vca_set_solo(false)", s_off.get("solo") is False, s_off)

        # The set_mute/set_solo replies echo the request; read the real state back (VCA and tracks)
        def settled(key, want):
            seen = None
            for _ in range(40):
                v = m.call("vca_list")["vcas"][0][key]
                t = {n: m.call("track_get_info", {"id": tid}).get(key)
                     for n, tid in (("Lead", lead), ("Keys", keys), ("Bass", bass))}
                seen = (v, t)
                if v is want and t["Lead"] is want and t["Keys"] is want and t["Bass"] is False:
                    return True, seen
                time.sleep(0.05)
            return False, seen

        for key, tool in (("mute", "vca_set_mute"), ("solo", "vca_set_solo")):
            m.call(tool, {"vca_id": vca_id, "on": True})
            good, seen = settled(key, True)
            check(f"{key} on reaches the VCA, Lead and Keys but not Bass", good, seen)
            m.call(tool, {"vca_id": vca_id, "on": False})
            good, seen = settled(key, False)
            check(f"{key} off clears the VCA, Lead and Keys", good, seen)

        # Save, stop, reopen: assignments and gain persist
        m.call("session_save")
        stop(eng)
        eng = start(args.engine, [str(sess), "Demo"], args.port, log)
        if not check("engine reopens saved session", eng is not None, f"see {log}"):
            return fail

        m = MCP(args.port)
        lst2 = m.call("vca_list").get("vcas", [])
        check("VCA persists across save/reopen",
              len(lst2) == 1 and lst2[0]["name"] == "Music VCA"
              and abs(lst2[0]["gainDb"] - (-6.0)) < 0.1
              and set(lst2[0]["assignedTrackIds"]) == {lead, keys}, lst2)
        vca_id = lst2[0]["id"]

        # Unassign Keys
        un = m.call("vca_unassign", {"vca_id": vca_id, "track_ids": [keys]})
        check("vca_unassign removes Keys", un.get("assignedTrackIds") == [lead], un)

        # Remove without confirm refused, then remove with confirm: true
        err_no_confirm = m.error("vca_remove", {"vca_id": vca_id, "confirm": False})
        check("vca_remove without confirm refused", bool(err_no_confirm), err_no_confirm)

        rem = m.call("vca_remove", {"vca_id": vca_id, "confirm": True})
        check("vca_remove with confirm succeeds", rem.get("removed") is True, rem)
        check("vca_list empty after remove", m.call("vca_list").get("vcas") == [])
    finally:
        stop(eng)
        if not args.keep and not args.scratch:
            shutil.rmtree(scratch, ignore_errors=True)

    print(f"# {ok} passed, {fail} failed", flush=True)
    return fail


if __name__ == "__main__":
    sys.exit(main())
