#!/usr/bin/env python3
"""Region (clip) effects over MCP (Dummy backend).

  region_fx_engine_test.py [--engine hypnomix/engine/engine-dev] [--port 5130] [--scratch DIR] [--keep]

Checks:
  add/list   import a synthetic tone, add a stock LV2 effect to the region, list it, check region_get_info fx_count
  params     describe the region effect, set a parameter by control ID, read it back
  bypass     toggle enabled off vs on and verify region audio analysis (peak/RMS) differs
  undo       session_undo undoes enable, remove, and add
  reopen     re-add, set parameter, session_save, reload, verify effect and parameter survive
  errors     bad region_id and out-of-range index return one-sentence errors

Exit status: number of failed checks. No audio device.
"""
import argparse
import math
import os
import shutil
import struct
import sys
import tempfile
import wave

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(HERE, "mpe"))
from mpe_engine import Engine, EngineError  # noqa: E402

NAME = "Demo"


class Checks:
    def __init__(self):
        self.n_fail, self.n_ok = 0, 0

    def ok(self, cond, what, detail=""):
        if cond:
            self.n_ok += 1
        else:
            self.n_fail += 1
        print("   " + ("ok    " if cond else "FAIL  ") + what + (("  [" + str(detail)[:400] + "]") if detail else ""),
              flush=True)
        return cond


def write_tone_wav(path, sr=48000, secs=1.0, freq=440.0, amp=0.5):
    n = int(sr * secs)
    with wave.open(path, "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(sr)
        frames = bytearray()
        for i in range(n):
            v = int(max(-1.0, min(1.0, amp * math.sin(2.0 * math.pi * freq * i / sr))) * 32767.0)
            frames += struct.pack("<hh", v, v)
        w.writeframes(bytes(frames))


def wav_peak(path):
    with wave.open(path, "rb") as w:
        sw = w.getsampwidth()
        raw = w.readframes(w.getnframes())
    if sw == 2:
        vals = struct.unpack(f"<{len(raw) // 2}h", raw)
        return max((abs(v) for v in vals), default=0) / 32768.0
    if sw == 3:
        peak = 0
        for i in range(0, len(raw), 3):
            v = int.from_bytes(raw[i:i + 3], "little", signed=True)
            if abs(v) > peak:
                peak = abs(v)
        return peak / 8388608.0
    if sw == 4:
        vals = struct.unpack(f"<{len(raw) // 4}i", raw)
        return max((abs(v) for v in vals), default=0) / 2147483648.0
    return 0.0


def find_plugin_id(eng, names):
    for name in names:
        lst = eng.call("plugin_list_available", {"search": name, "type": "lv2"})
        items = lst.get("plugins", lst) if isinstance(lst, dict) else lst
        for p in items:
            if p.get("name") == name:
                return name, p.get("pluginId") or f"{p.get('type')}:{p.get('uniqueId')}"
    return None, None


def one_sentence(msg):
    s = (msg or "").strip()
    return bool(s) and "\n" not in s and len(s) < 240


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=5130)
    ap.add_argument("--scratch", default=None)
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    created_tmp = a.scratch is None
    scr = os.path.abspath(a.scratch) if a.scratch else tempfile.mkdtemp(prefix="hx-region-fx-")
    if not created_tmp:
        if os.path.exists(scr):
            shutil.rmtree(scr)
        os.makedirs(scr)

    os.environ["HYPNOMIX_HOME"] = os.path.join(scr, "hx-home")
    os.environ["HYPNOMIX_APP_HOME"] = os.path.join(scr, "hx-app")
    os.environ["HYPNOMIX_DISKCARE"] = "off"

    sess = os.path.join(scr, NAME)
    wav_path = os.path.join(scr, "tone.wav")
    write_tone_wav(wav_path)

    eng = Engine(a.engine, a.port, os.path.join(scr, "home"), os.path.join(scr, "engine.log"))
    c = Checks()

    print("== region_fx add / list / params / bypass / undo")
    eng.start(["--new", "--rate", "48000", sess, NAME])
    try:
        imp = eng.call("session_import_audio", {"paths": [wav_path], "track_name": "Tone"})
        items = imp.get("items") or imp.get("imported") or imp.get("regions") or []
        rid = items[0].get("regionId") or items[0].get("id") if items else None
        tid = items[0].get("trackId") if items else None
        c.ok(bool(rid) and bool(tid), "imported synthetic tone region", f"region={rid} track={tid}")

        info0 = eng.call("region_get_info", {"regionId": rid, "includeAnalysis": True})
        c.ok(info0.get("fx_count") == 0, "region_get_info starts with fx_count == 0", info0.get("fx_count"))

        pname, pid = find_plugin_id(eng, ("Hypnomix Saturator", "ACE Amplifier", "ACE EQ"))
        c.ok(bool(pid), "found bundled LV2 effect in catalog", f"{pname} ({pid})")

        added = eng.call("region_fx_add", {"region_id": rid, "plugin_id": pid})
        c.ok(added.get("index") == 0 and len(added.get("fx", [])) == 1, "region_fx_add adds effect at index 0", added)

        listed = eng.call("region_fx_list", {"region_id": rid})
        fx_list = listed.get("fx", [])
        c.ok(len(fx_list) == 1 and fx_list[0].get("index") == 0 and fx_list[0].get("enabled") is True and bool(fx_list[0].get("plugin_id")),
             "region_fx_list returns [{index, name, plugin_id, enabled}]", fx_list)

        info1 = eng.call("region_get_info", {"regionId": rid})
        c.ok(info1.get("fx_count") == 1, "region_get_info reports fx_count == 1", info1.get("fx_count"))

        desc = eng.call("region_fx_get_description", {"region_id": rid, "index": 0})
        params = [p for p in desc.get("parameters", []) if p.get("isInput") and p.get("isControl")]
        c.ok(bool(params), "region_fx_get_description returns input parameters", len(params))

        # Pick a gain/drive parameter that audibly changes level
        target_p = next((p for p in params if "gain" in p.get("label", "").lower() or "output" in p.get("label", "").lower()), params[0])
        ctrl_id = target_p["controlId"]
        target_val = -12.0 if target_p["lower"] <= -12.0 <= target_p["upper"] else (target_p["lower"] + target_p["upper"]) * 0.25

        set_res = eng.call("region_fx_set_parameter", {"region_id": rid, "index": 0, "control": ctrl_id, "value": target_val})
        c.ok(abs(float(set_res.get("value", 999)) - target_val) < 1e-2, "region_fx_set_parameter sets value", set_res)

        desc2 = eng.call("region_fx_get_description", {"region_id": rid, "index": 0})
        read_p = next((p for p in desc2.get("parameters", []) if p.get("controlId") == ctrl_id), None)
        c.ok(read_p is not None and abs(float(read_p.get("currentValue", 999)) - target_val) < 1e-2,
             "region_fx_get_description reads back updated parameter", read_p)

        # Compare bounced track peak with region effect ON vs OFF (bypassed)
        on_wav = os.path.join(scr, "bounce_on.wav")
        eng.call("track_bounce", {"track_id": tid, "path": on_wav, "start_samples": 0, "end_samples": 48000, "wait_ms": 15000})
        on_amp = wav_peak(on_wav) if os.path.exists(on_wav) else None

        byp = eng.call("region_fx_set_enabled", {"region_id": rid, "index": 0, "enabled": False})
        c.ok(byp.get("enabled") is False, "region_fx_set_enabled bypasses effect", byp)

        off_wav = os.path.join(scr, "bounce_off.wav")
        eng.call("track_bounce", {"track_id": tid, "path": off_wav, "start_samples": 0, "end_samples": 48000, "wait_ms": 15000})
        off_amp = wav_peak(off_wav) if os.path.exists(off_wav) else None
        c.ok(on_amp is not None and off_amp is not None and abs(float(on_amp) - float(off_amp)) > 0.05,
             "bounced peak amplitude differs with effect on vs bypassed", f"on={on_amp:.4f} off={off_amp:.4f}")

        # Undo bypass -> back to enabled
        eng.call("session_undo", {})
        after_undo_byp = eng.call("region_fx_list", {"region_id": rid}).get("fx", [])
        c.ok(len(after_undo_byp) == 1 and after_undo_byp[0].get("enabled") is True,
             "session_undo restores enabled state", after_undo_byp)

        # Undo add -> fx_count back to 0
        eng.call("session_undo", {})
        after_undo_add = eng.call("region_fx_list", {"region_id": rid}).get("fx", [])
        c.ok(len(after_undo_add) == 0, "session_undo removes added region effect", after_undo_add)

        # Re-add, set parameter, test remove + undo, then save
        eng.call("region_fx_add", {"region_id": rid, "plugin_id": pid})
        eng.call("region_fx_set_parameter", {"region_id": rid, "index": 0, "control": ctrl_id, "value": target_val})
        eng.call("region_fx_remove", {"region_id": rid, "index": 0})
        c.ok(len(eng.call("region_fx_list", {"region_id": rid}).get("fx", [])) == 0, "region_fx_remove removes effect")
        eng.call("session_undo", {})
        c.ok(len(eng.call("region_fx_list", {"region_id": rid}).get("fx", [])) == 1, "session_undo restores removed effect")

        # Error checks: bad region_id and bad index give one-sentence errors
        for label, tool, args in (
            ("bad region_id", "region_fx_list", {"region_id": "nonexistent-region-id"}),
            ("bad index", "region_fx_get_description", {"region_id": rid, "index": 99}),
        ):
            try:
                eng.call(tool, args)
                c.ok(False, f"{label} rejected with one-sentence error", "call succeeded unexpectedly")
            except EngineError as exc:
                c.ok(one_sentence(str(exc)), f"{label} rejected with one-sentence error", str(exc))

        eng.call("session_save", {})
    finally:
        eng.stop()

    print("== reload session")
    eng2 = Engine(a.engine, a.port, os.path.join(scr, "home"), os.path.join(scr, "engine-reload.log"))
    eng2.start([sess, NAME])
    try:
        listed2 = eng2.call("region_fx_list", {"region_id": rid})
        fx2 = listed2.get("fx", [])
        c.ok(len(fx2) == 1 and fx2[0].get("enabled") is True, "region effect survives save and reload", fx2)
        desc_r = eng2.call("region_fx_get_description", {"region_id": rid, "index": 0})
        read_r = next((p for p in desc_r.get("parameters", []) if p.get("controlId") == ctrl_id), None)
        c.ok(read_r is not None and abs(float(read_r.get("currentValue", 999)) - target_val) < 1e-2,
             "region effect parameter survives save and reload", read_r)
    finally:
        eng2.stop()

    print(f"# {c.n_ok} passed, {c.n_fail} failed")
    if not a.keep and c.n_fail == 0:
        shutil.rmtree(scr, ignore_errors=True)
    return min(c.n_fail, 125)


if __name__ == "__main__":
    sys.exit(main())
