#!/usr/bin/env python3
"""Region source file paths and section offsets over MCP (Dummy backend).

  region_source_test.py [--engine hypnomix/engine/engine-dev] [--port 5125] --scratch DIR [--keep]

Checks:
  mono      synthetic mono WAV imported via session_import_audio: region_get_info and track_get_regions
            both report sourceFiles (1 absolute existing path matching import reply and samples),
            sourceStartSamples=0, sourceLengthSamples=file length, sourceChannels=1,
            sourceFileLengthSamples=file length
  trim      region_resize_samples trims from the start: sourceStartSamples advances by the trim,
            sourceLengthSamples shrinks by the trim, sourceFileLengthSamples and sourceFiles stay the same
  midi      MIDI region in track_get_regions and region_get_info has no source* fields
  stereo    synthetic stereo WAV imported via session_import_audio: sourceChannels=2, sourceFiles
            matches import reply, all paths exist and are absolute

Exit status: number of failed checks. No audio device.
"""
import argparse, math, os, shutil, struct, sys, wave

import numpy as np
import soundfile as sf

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "mpe"))
from mpe_engine import Engine  # noqa: E402

NAME = "Demo"
SOURCE_KEYS = (
    "sourceFiles",
    "sourceStartSamples",
    "sourceLengthSamples",
    "sourceChannels",
    "sourceFileLengthSamples",
)


class Checks:
    def __init__(self):
        self.n_fail, self.n_ok = 0, 0

    def ok(self, cond, what, detail=""):
        if cond:
            self.n_ok += 1
        else:
            self.n_fail += 1
        print(
            "   " + ("ok    " if cond else "FAIL  ") + what
            + (("  [" + str(detail)[:400] + "]") if detail else ""),
            flush=True,
        )
        return cond


def write_mono_wav(path, sr=48000, n=48000):
    data = np.linspace(-0.5, 0.5, n, dtype=np.float32)
    data[1234] = 0.85
    sf.write(path, data, sr, subtype="PCM_24")
    return sf.read(path, dtype="float32")


def write_stereo_wav(path, sr=48000, n=24000):
    t = np.arange(n, dtype=np.float32) / sr
    left = 0.25 * np.sin(2.0 * math.pi * 220.0 * t)
    right = 0.25 * np.sin(2.0 * math.pi * 440.0 * t)
    data = np.stack([left, right], axis=1).astype(np.float32)
    sf.write(path, data, sr, subtype="PCM_24")
    return sf.read(path, dtype="float32")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default="hypnomix/engine/engine-dev")
    ap.add_argument("--port", type=int, default=5125)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    scr = os.path.abspath(args.scratch)
    if os.path.exists(scr):
        shutil.rmtree(scr)
    os.makedirs(scr, exist_ok=True)
    sess_dir = os.path.join(scr, NAME)

    mono_wav = os.path.join(scr, "mono.wav")
    stereo_wav = os.path.join(scr, "stereo.wav")
    mono_samples, mono_sr = write_mono_wav(mono_wav)
    stereo_samples, stereo_sr = write_stereo_wav(stereo_wav)
    mono_len = len(mono_samples)
    stereo_len = len(stereo_samples)

    c = Checks()
    eng = Engine(args.engine, args.port, os.path.join(scr, "home"), os.path.join(scr, "engine.log"))
    try:
        eng.start(["--new", "--rate", "48000", sess_dir, NAME])

        # 1. Mono import
        imp = eng.call("session_import_audio", {"paths": [mono_wav]})
        items = imp.get("imported", imp.get("items", []))
        c.ok(len(items) == 1, "mono import returned 1 item", items)
        it = items[0]
        tid = it["trackId"]
        rid = it["regionId"]
        imp_files = it["sourceFiles"]
        c.ok(len(imp_files) == 1 and os.path.isabs(imp_files[0]) and os.path.isfile(imp_files[0]),
             "import reply has 1 absolute existing sourceFile", imp_files)

        info = eng.call("region_get_info", {"regionId": rid})
        tregs = eng.call("track_get_regions", {"id": tid})["regions"]
        c.ok(len(tregs) == 1, "track_get_regions returned 1 mono region", len(tregs))
        reg = tregs[0]

        for label, obj in (("region_get_info", info), ("track_get_regions", reg)):
            c.ok(obj.get("sourceFiles") == imp_files, f"{label}: sourceFiles matches import", obj.get("sourceFiles"))
            c.ok(obj.get("sourceStartSamples") == 0, f"{label}: sourceStartSamples == 0", obj.get("sourceStartSamples"))
            c.ok(obj.get("sourceLengthSamples") == mono_len,
                 f"{label}: sourceLengthSamples == {mono_len}", obj.get("sourceLengthSamples"))
            c.ok(obj.get("sourceChannels") == 1, f"{label}: sourceChannels == 1", obj.get("sourceChannels"))
            c.ok(obj.get("sourceFileLengthSamples") == mono_len,
                 f"{label}: sourceFileLengthSamples == {mono_len}", obj.get("sourceFileLengthSamples"))

        read_back, read_sr = sf.read(info["sourceFiles"][0], dtype="float32")
        c.ok(read_sr == mono_sr, "imported WAV sample rate matches", (read_sr, mono_sr))
        c.ok(len(read_back) == mono_len and np.allclose(read_back, mono_samples, atol=1e-4),
             "imported WAV samples match generated mono WAV")

        # 2. Trim from the start via region_resize_samples
        trim = 4800
        start_pos = reg["startSample"]
        end_pos = reg["endSample"]
        eng.call("region_resize_samples", {
            "regionId": rid,
            "startSample": start_pos + trim,
            "endSample": end_pos,
        })
        info2 = eng.call("region_get_info", {"regionId": rid})
        reg2 = eng.call("track_get_regions", {"id": tid})["regions"][0]
        for label, obj in (("region_get_info after trim", info2), ("track_get_regions after trim", reg2)):
            c.ok(obj.get("sourceFiles") == imp_files, f"{label}: sourceFiles unchanged", obj.get("sourceFiles"))
            c.ok(obj.get("sourceStartSamples") == trim,
                 f"{label}: sourceStartSamples == {trim}", obj.get("sourceStartSamples"))
            c.ok(obj.get("sourceLengthSamples") == mono_len - trim,
                 f"{label}: sourceLengthSamples == {mono_len - trim}", obj.get("sourceLengthSamples"))
            c.ok(obj.get("sourceFileLengthSamples") == mono_len,
                 f"{label}: sourceFileLengthSamples unchanged", obj.get("sourceFileLengthSamples"))

        # 3. MIDI region has no source* fields
        eng.call("tracks_add", {"type": "midi", "name": "Keys"})
        tl = eng.call("tracks_list", {"includeHidden": True})
        tracks = tl.get("tracks", tl)
        mtid = next(r["id"] for r in tracks if r.get("name") == "Keys")
        eng.call("midi_region_add", {"trackId": mtid, "name": "Clip", "startSample": 0, "endSample": 48000})
        mtregs = eng.call("track_get_regions", {"id": mtid})["regions"]
        c.ok(len(mtregs) == 1, "MIDI track has 1 region", len(mtregs))
        mrid = mtregs[0]["regionId"]
        minfo = eng.call("region_get_info", {"regionId": mrid})
        for label, obj in (("MIDI region_get_info", minfo), ("MIDI track_get_regions", mtregs[0])):
            present = [k for k in SOURCE_KEYS if k in obj]
            c.ok(not present, f"{label}: no source* fields", present)

        # 4. Stereo import
        simp = eng.call("session_import_audio", {"paths": [stereo_wav]})
        sitems = simp.get("imported", simp.get("items", []))
        c.ok(len(sitems) == 1, "stereo import returned 1 item", sitems)
        sit = sitems[0]
        stid = sit["trackId"]
        srid = sit["regionId"]
        simp_files = sit["sourceFiles"]
        sinfo = eng.call("region_get_info", {"regionId": srid})
        sreg = eng.call("track_get_regions", {"id": stid})["regions"][0]
        for label, obj in (("stereo region_get_info", sinfo), ("stereo track_get_regions", sreg)):
            sfiles = obj.get("sourceFiles", [])
            c.ok(sfiles == simp_files, f"{label}: sourceFiles matches import", sfiles)
            c.ok(len(sfiles) in (1, 2) and all(os.path.isabs(p) and os.path.isfile(p) for p in sfiles),
                 f"{label}: sourceFiles paths exist and are absolute", sfiles)
            c.ok(obj.get("sourceChannels") == 2, f"{label}: sourceChannels == 2", obj.get("sourceChannels"))
            c.ok(obj.get("sourceStartSamples") == 0, f"{label}: sourceStartSamples == 0", obj.get("sourceStartSamples"))
            c.ok(obj.get("sourceLengthSamples") == stereo_len,
                 f"{label}: sourceLengthSamples == {stereo_len}", obj.get("sourceLengthSamples"))
            c.ok(obj.get("sourceFileLengthSamples") == stereo_len,
                 f"{label}: sourceFileLengthSamples == {stereo_len}", obj.get("sourceFileLengthSamples"))
        print(f"   info  stereo sourceFiles count={len(simp_files)} (paths={simp_files})", flush=True)
    finally:
        eng.stop()
        if not args.keep and os.path.exists(args.scratch):
            shutil.rmtree(args.scratch, ignore_errors=True)

    print(f"# {c.n_ok} ok, {c.n_fail} failed", flush=True)
    sys.exit(c.n_fail)


if __name__ == "__main__":
    main()
