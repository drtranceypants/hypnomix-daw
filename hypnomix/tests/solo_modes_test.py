#!/usr/bin/env python3
"""Solo isolate, solo safe, listen (AFL/PFL), solo modes, clear solos, and monitor section over MCP.

  solo_modes_test.py [--engine hypnomix/engine/engine-dev] [--port 5029] [--scratch DIR] [--keep]

A new session "Demo" with three audio tracks (Lead, Keys, Bass). Checks:
  init       track_get_info has soloIsolate/soloSafe/listen; session_info has soloMode/monitorSection
  isolate    solo_isolate keeps Keys audible when Lead is soloed (measured with meters_get); Bass is silent
  safe       solo_safe on Bass ignores track_set_solo
  clear      session_clear_solos clears all solos
  no_mon     track_set_listen and after_fader/pre_fader refuse cleanly without a monitor section
  monitor    session_set_monitor_section(true) enables monitor section; listen refuses in in_place mode;
             solo mode switches; listen on the silent Lead cuts the mix from the monitor bus (meters_get)
  persist    save, stop, reopen: soloIsolate, soloSafe, and monitor section persist
Exit status: number of failed checks.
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


def write_sine_wav(path, freq=440.0, secs=8.0, sr=48000, amp=0.5):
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


def until(fn, secs=3.0):
    """Poll fn until it returns True (engine state can settle on the realtime thread a moment later)."""
    t0 = time.time()
    while time.time() - t0 < secs:
        if fn():
            return True
        time.sleep(0.05)
    return bool(fn())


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


def meter_peak(mt, tid):
    for r in mt.get("routes", []):
        if str(r.get("id")) == str(tid):
            pks = [c.get("peakDb") for c in r.get("channels", []) if c.get("peakDb") is not None]
            return float(max(pks)) if pks else -200.0
    return -200.0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scratch", default="")
    ap.add_argument("--port", type=int, default=5029)
    ap.add_argument("--engine", default=str(TOP / "hypnomix" / "engine" / "engine-dev"))
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    auto_scratch = not a.scratch
    scr = Path(a.scratch) if a.scratch else Path(tempfile.mkdtemp(prefix="hx-solo-"))
    if scr.exists() and not auto_scratch:
        shutil.rmtree(scr)
    scr.mkdir(parents=True, exist_ok=True)
    sess_dir = scr / "Demo"
    log = scr / "engine.log"

    wav_lead = scr / "lead.wav"
    wav_keys = scr / "keys.wav"
    wav_bass = scr / "bass.wav"
    write_sine_wav(wav_lead, freq=440.0, amp=0.0)
    write_sine_wav(wav_keys, freq=554.37, amp=0.5)
    write_sine_wav(wav_bass, freq=220.0, amp=0.5)

    eng = start(a.engine, ["--new", str(sess_dir), "Demo"], a.port, log)
    if not check("engine started (new Demo)", eng is not None, log.read_text()[-400:] if log.exists() else ""):
        return 1
    try:
        m = MCP(a.port)
        m.call("session_import_audio",
               {"paths": [str(wav_lead), str(wav_keys), str(wav_bass)],
                "names": ["Lead", "Keys", "Bass"]},
               timeout=300)
        tracks = {t["name"]: t["id"] for t in m.call("tracks_list")["tracks"]}
        check("three tracks created", all(k in tracks for k in ("Lead", "Keys", "Bass")), tracks)
        lead, keys, bass = tracks["Lead"], tracks["Keys"], tracks["Bass"]

        # 1. Initial states
        si = m.call("session_get_info")
        check("initial soloMode is in_place", si.get("soloMode") == "in_place", si)
        check("initial monitorSection is false", si.get("monitorSection") is False, si)
        info_lead = m.call("track_get_info", {"id": lead})
        check("track_get_info has soloIsolate=false", info_lead.get("soloIsolate") is False, info_lead)
        check("track_get_info has soloSafe=false", info_lead.get("soloSafe") is False, info_lead)
        check("track_get_info has listen=false", info_lead.get("listen") is False, info_lead)

        # 2. Solo isolate: Lead is silent and soloed; Keys (isolated) keeps Master audible; un-isolating Keys mutes Master
        r_iso = m.call("track_set_solo_isolate", {"track_id": keys, "on": True})
        check("track_set_solo_isolate returns true", r_iso.get("soloIsolate") is True, r_iso)
        check("track_get_info reflects soloIsolate=true",
              until(lambda: m.call("track_get_info", {"id": keys}).get("soloIsolate") is True))
        m.call("track_set_solo", {"id": lead, "value": True})
        time.sleep(0.15)
        master_id = next(t["id"] for t in m.call("tracks_list")["tracks"] if t["name"] == "Master")
        m.call("meters_get", {"route_ids": [master_id], "ensure_rms": True})
        m.call("transport_locate", {"sample": 0})
        m.call("transport_play")
        max_master_iso = -200.0
        for _ in range(12):
            time.sleep(0.1)
            mt = m.call("meters_get", {"route_ids": [master_id]})
            max_master_iso = max(max_master_iso, meter_peak(mt, master_id))
        m.call("track_set_solo_isolate", {"track_id": keys, "on": False})
        # The peak meter falls off over time: poll until it has dropped (or give up after 4 s)
        master_muted = 0.0
        for _ in range(40):
            time.sleep(0.1)
            mt = m.call("meters_get", {"route_ids": [master_id]})
            master_muted = meter_peak(mt, master_id)
            if master_muted < max_master_iso - 15.0:
                break
        m.call("transport_stop")
        check("solo-isolated Keys keeps Master audible when Lead is soloed",
              max_master_iso > -20.0, f"master_iso={max_master_iso}")
        check("without solo-isolate, Master drops by solo-mute cut (>=15 dB)",
              master_muted < max_master_iso - 15.0,
              f"master_iso={max_master_iso}, master_muted={master_muted}")
        # Re-enable solo-isolate on Keys so save/reopen verifies persistence
        m.call("track_set_solo_isolate", {"track_id": keys, "on": True})
        time.sleep(0.15)

        # 3. Solo safe: Bass ignores solo
        r_safe = m.call("track_set_solo_safe", {"track_id": bass, "on": True})
        check("track_set_solo_safe returns true", r_safe.get("soloSafe") is True, r_safe)
        check("track_get_info reflects soloSafe=true",
              until(lambda: m.call("track_get_info", {"id": bass}).get("soloSafe") is True))
        m.call("track_set_solo", {"id": bass, "value": True})
        time.sleep(0.5)
        check("solo-safe Bass ignores solo",
              m.call("track_get_info", {"id": bass}).get("solo") is False)

        # 4. Clear solos
        r_clr = m.call("session_clear_solos")
        check("session_clear_solos returns cleared=true", r_clr.get("cleared") is True, r_clr)
        check("Lead solo cleared",
              until(lambda: m.call("track_get_info", {"id": lead}).get("solo") is False))

        # 5. Listen and AFL/PFL refuse without monitor section
        err_listen = m.error("track_set_listen", {"track_id": lead, "on": True})
        check("track_set_listen refuses without monitor section",
              "monitor section" in err_listen.lower(), err_listen)
        err_mode = m.error("session_set_solo_mode", {"mode": "after_fader"})
        check("session_set_solo_mode(after_fader) refuses without monitor section",
              "monitor section" in err_mode.lower(), err_mode)

        # 6. Enable monitor section, switch solo modes, toggle listen
        r_mon = m.call("session_set_monitor_section", {"on": True})
        check("session_set_monitor_section(true) succeeds", r_mon.get("monitorSection") is True, r_mon)
        check("session_get_info reflects monitorSection=true",
              m.call("session_get_info").get("monitorSection") is True)

        err_sip = m.error("track_set_listen", {"track_id": lead, "on": True})
        check("track_set_listen refuses in in_place mode", "solo mode" in err_sip.lower(), err_sip)

        r_afl = m.call("session_set_solo_mode", {"mode": "after_fader"})
        check("solo mode switches to after_fader", r_afl.get("mode") == "after_fader", r_afl)
        r_pfl = m.call("session_set_solo_mode", {"mode": "pre_fader"})
        check("solo mode switches to pre_fader", r_pfl.get("mode") == "pre_fader", r_pfl)
        check("session_get_info reflects soloMode=pre_fader",
              m.call("session_get_info").get("soloMode") == "pre_fader")

        r_lon = m.call("track_set_listen", {"track_id": lead, "on": True})
        check("track_set_listen(true) succeeds with monitor section", r_lon.get("listen") is True, r_lon)
        check("track_get_info reflects listen=true",
              until(lambda: m.call("track_get_info", {"id": lead}).get("listen") is True))

        # Listening to the silent Lead must cut the master mix from the monitor bus (Keys and Bass play)
        mon_id = next((t["id"] for t in m.call("tracks_list")["tracks"] if t["name"] == "Monitor"), None)
        check("monitor route listed", mon_id is not None)
        if mon_id is not None:
            m.call("meters_get", {"route_ids": [mon_id], "ensure_rms": True})
            m.call("transport_locate", {"sample": 0})
            m.call("track_set_listen", {"track_id": lead, "on": False})
            m.call("transport_play")
            mon_open = -200.0
            for _ in range(12):
                time.sleep(0.1)
                mon_open = max(mon_open, meter_peak(m.call("meters_get", {"route_ids": [mon_id]}), mon_id))
            m.call("track_set_listen", {"track_id": lead, "on": True})
            mon_cue = mon_open
            for _ in range(40):
                time.sleep(0.1)
                mon_cue = meter_peak(m.call("meters_get", {"route_ids": [mon_id]}), mon_id)
                if mon_cue < mon_open - 30.0:
                    break
            m.call("transport_stop")
            check("monitor carries the mix before listen", mon_open > -20.0, f"monitor={mon_open}")
            check("listen on silent Lead cuts the mix from the monitor bus (>=30 dB)",
                  mon_cue < mon_open - 30.0, f"open={mon_open}, cue={mon_cue}")

        m.call("session_clear_solos")
        check("session_clear_solos clears listen",
              until(lambda: m.call("track_get_info", {"id": lead}).get("listen") is False))

        r_sip = m.call("session_set_solo_mode", {"mode": "in_place"})
        check("solo mode switches back to in_place", r_sip.get("mode") == "in_place", r_sip)

        # 7. Save and reopen
        m.call("session_save")
    finally:
        stop(eng)

    eng2 = start(a.engine, [str(sess_dir / "Demo.ardour")], a.port, log)
    if not check("engine reopened Demo", eng2 is not None, log.read_text()[-400:] if log.exists() else ""):
        return 1
    try:
        m2 = MCP(a.port)
        tracks2 = {t["name"]: t["id"] for t in m2.call("tracks_list")["tracks"]}
        check("reopen preserves monitorSection=true",
              m2.call("session_get_info").get("monitorSection") is True)
        check("reopen preserves Keys soloIsolate=true",
              m2.call("track_get_info", {"id": tracks2["Keys"]}).get("soloIsolate") is True)
        check("reopen preserves Bass soloSafe=true",
              m2.call("track_get_info", {"id": tracks2["Bass"]}).get("soloSafe") is True)
    finally:
        stop(eng2)
        if not a.keep and auto_scratch:
            shutil.rmtree(scr, ignore_errors=True)

    print(f"# {ok} passed, {fail} failed", flush=True)
    return fail


if __name__ == "__main__":
    sys.exit(main())
