#!/usr/bin/env python3
"""Track freeze over MCP (LIVE_GAPS #23): track_freeze_state, track_freeze, track_unfreeze, on the Dummy backend.

  freeze_test.py [--engine hypnomix/engine/engine-dev] [--port 4991] --scratch DIR [--keep]

A new session "Demo" with one audio track holding a 2 s sine region and ACE Amplifier at -6 dB.
Checks:
  initial    track_freeze_state is "no" before freezing
  freeze     track_freeze -> state "frozen", frozen playlist + ACE Amplifier listed, undoable=false
  bypassed   bounce matches pre-freeze audio, and raising ACE Amplifier gain to +12 dB changes nothing while frozen
  persist    save, stop, reopen -> still frozen
  unfreeze   track_unfreeze -> state "unfrozen", ACE Amplifier affects the audio again
  refusals   unfreeze when not frozen, freeze master bus, freeze empty track, freeze already-frozen track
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
            eng.wait(10)


def write_sine_wav(path, secs=2.0, freq=1000.0, amp=0.5, sr=48000):
    n = int(secs * sr)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(sr)
        frames = bytearray()
        for i in range(n):
            v = int(max(-1.0, min(1.0, amp * math.sin(2.0 * math.pi * freq * i / sr))) * 32767)
            frames += struct.pack("<hh", v, v)
        w.writeframes(bytes(frames))


def wav_rms_db(path):
    with wave.open(str(path), "rb") as w:
        ch = w.getnchannels()
        sw = w.getsampwidth()
        n = w.getnframes()
        raw = w.readframes(n)
    # skip first/last 0.1s to avoid any fade/edge
    sr = 48000
    skip = min(n // 4, int(0.1 * sr))
    start = skip * ch
    end = (n - skip) * ch
    if sw == 2:
        samples = struct.unpack(f"<{n * ch}h", raw)[start:end]
        scale = 32768.0
    elif sw == 3:
        samples = []
        for idx in range(start, end):
            b = raw[idx * 3: idx * 3 + 3]
            val = int.from_bytes(b, "little", signed=True)
            samples.append(val)
        scale = 8388608.0
    else:
        raise RuntimeError(f"Unsupported sample width {sw}")
    if not samples:
        return -120.0
    acc = sum((s / scale) ** 2 for s in samples)
    rms = math.sqrt(acc / len(samples))
    return 20.0 * math.log10(max(rms, 1e-12))


def bounce_rms(m, tid, out_path, secs=2.0, sr=48000):
    b = m.call("track_bounce", {
        "track_id": tid,
        "path": str(out_path),
        "start_samples": 0,
        "end_samples": int(secs * sr),
        "bit_depth": 16,
        "wait_ms": 60000,
    }, timeout=120)
    if b.get("state") != "done":
        raise RuntimeError(f"track_bounce did not finish: {b}")
    return wav_rms_db(out_path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=str(TOP / "hypnomix/engine/engine-dev"))
    ap.add_argument("--port", type=int, default=4991)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    scr = Path(a.scratch).resolve()
    if scr.exists():
        shutil.rmtree(scr)
    scr.mkdir(parents=True)
    sess = scr / "Demo"
    log = scr / "engine.log"

    tone = scr / "tone.wav"
    write_sine_wav(tone, secs=2.0, freq=1000.0, amp=0.5, sr=48000)

    eng = start(a.engine, ["--new", str(sess), "Demo"], a.port, log)
    if not check("engine started", eng is not None, f"see {log}"):
        return 1

    try:
        m = MCP(a.port)

        # Import audio as a new track "Lead"
        m.call("session_import_audio", {"paths": [str(tone)], "names": ["Lead"], "mode": "new_tracks"}, timeout=120)
        tl = m.call("tracks_list")
        tracks = tl.get("tracks", tl.get("routes", []))
        lead = next((t for t in tracks if t.get("name") == "Lead"), None)
        master = next((t for t in tracks if t.get("isMaster") or t.get("name") == "Master"), None)
        if not check("Lead track created", lead is not None, tl):
            return fail
        tid = str(lead["id"])

        # Add ACE Amplifier and set gain to -6 dB
        avail = m.call("plugin_list_available", {"search": "ACE Amplifier"})
        plugins = avail.get("plugins", [])
        amp_info = next((p for p in plugins if "ACE Amplifier" in p.get("name", "")), None)
        if not check("ACE Amplifier available", amp_info is not None, avail):
            return fail
        amp_id = amp_info.get("pluginId") or amp_info.get("id") or amp_info.get("uri")
        added = m.call("plugin_add_by_plugin_id", {"id": tid, "pluginId": amp_id})
        pidx = int(added.get("pluginIndex", 0))
        desc = m.call("plugin_get_description", {"id": tid, "pluginIndex": pidx})
        params = desc.get("parameters", [])
        gain_param = next((p for p in params if "gain" in p.get("label", "").lower() or "gain" in p.get("name", "").lower()), params[0])
        gain_idx = gain_param["index"]
        m.call("plugin_set_parameter_by_index_value", {"id": tid, "pluginIndex": pidx, "parameterIndex": gain_idx, "value": -6.0})

        # Initial freeze state
        st0 = m.call("track_freeze_state", {"track_id": tid})
        check("initial state is no", st0.get("state") == "no" and st0.get("frozen") is False, st0)

        # Bounce before freeze
        rms_before = bounce_rms(m, tid, scr / "before.wav")
        check("pre-freeze bounce around -15 dBFS", -18.0 < rms_before < -12.0, f"rms={rms_before:.2f} dB")

        # Freeze track
        fr = m.call("track_freeze", {"track_id": tid}, timeout=120)
        check("track_freeze returns frozen",
              fr.get("state") == "frozen" and fr.get("frozen") is True and fr.get("undoable") is False, fr)
        check("frozen playlist and processor reported",
              bool(fr.get("playlist")) and bool(fr.get("originalPlaylist")) and
              any("ACE Amplifier" in p.get("name", "") for p in fr.get("processorsFrozen", [])), fr)

        st1 = m.call("track_freeze_state", {"track_id": tid})
        check("track_freeze_state reports frozen", st1.get("state") == "frozen" and st1.get("frozen") is True, st1)

        # Bounce while frozen -> matches pre-freeze
        rms_frozen = bounce_rms(m, tid, scr / "frozen.wav")
        check("frozen bounce matches pre-freeze", abs(rms_frozen - rms_before) < 0.5,
              f"before={rms_before:.2f}, frozen={rms_frozen:.2f}")

        # Change plug-in gain to +12 dB while frozen -> should NOT affect sound
        m.call("plugin_set_parameter_by_index_value", {"id": tid, "pluginIndex": pidx, "parameterIndex": gain_idx, "value": 12.0})
        rms_frozen_tweaked = bounce_rms(m, tid, scr / "frozen_tweaked.wav")
        check("plug-in change ignored while frozen", abs(rms_frozen_tweaked - rms_frozen) < 0.5,
              f"frozen={rms_frozen:.2f}, tweaked={rms_frozen_tweaked:.2f}")

        # Save, stop, reopen -> frozen state survives
        m.call("session_save")
        stop(eng)
        eng = start(a.engine, [str(sess), "Demo"], a.port, log)
        if not check("engine reopened", eng is not None, f"see {log}"):
            return fail
        m = MCP(a.port)

        st_reopen = m.call("track_freeze_state", {"track_id": tid})
        check("frozen state survives save and reopen",
              st_reopen.get("state") == "frozen" and st_reopen.get("frozen") is True and
              any("ACE Amplifier" in p.get("name", "") for p in st_reopen.get("processorsFrozen", [])), st_reopen)

        # Refusal: freeze already-frozen track
        err_dup = m.error("track_freeze", {"track_id": tid})
        check("refuses already-frozen track", bool(err_dup), err_dup)

        # Unfreeze -> plug-in runs again
        uf = m.call("track_unfreeze", {"track_id": tid})
        check("track_unfreeze returns unfrozen",
              uf.get("state") == "unfrozen" and uf.get("frozen") is False and uf.get("undoable") is False, uf)

        # Set gain to +6 dB after unfreeze -> should be ~12 dB louder than frozen (-6 dB)
        m.call("plugin_set_parameter_by_index_value", {"id": tid, "pluginIndex": pidx, "parameterIndex": gain_idx, "value": 6.0})
        rms_unfrozen = bounce_rms(m, tid, scr / "unfrozen.wav")
        check("plug-in runs again after unfreeze", rms_unfrozen > rms_frozen + 9.0,
              f"frozen={rms_frozen:.2f}, unfrozen={rms_unfrozen:.2f}")

        # Refusals
        err_uf = m.error("track_unfreeze", {"track_id": tid})
        check("refuses unfreeze when not frozen", bool(err_uf), err_uf)

        if master:
            err_bus = m.error("track_freeze", {"track_id": str(master["id"])})
            check("refuses master bus", bool(err_bus), err_bus)

        m.call("tracks_add", {"type": "audio", "name": "Empty", "count": 1})
        tl2 = m.call("tracks_list")
        tracks2 = tl2.get("tracks", tl2.get("routes", []))
        empty_tr = next((t for t in tracks2 if t.get("name") == "Empty"), None)
        empty_id = str(empty_tr["id"]) if empty_tr else ""
        if check("empty track created", bool(empty_id), tl2):
            err_empty = m.error("track_freeze", {"track_id": empty_id})
            check("refuses empty track", bool(err_empty), err_empty)
    finally:
        stop(eng)
        if not a.keep and fail == 0:
            shutil.rmtree(scr, ignore_errors=True)

    print(f"# {ok} ok, {fail} failed")
    return fail


if __name__ == "__main__":
    sys.exit(main())
