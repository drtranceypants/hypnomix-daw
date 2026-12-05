#!/usr/bin/env python3
"""Record format (engine 0.5.0) and a clean session on open, on the Dummy backend.

  record_format_test.py [--engine hypnomix/engine/engine-dev] [--port 5146] [--scratch DIR] [--keep]

Checks:
  get/set      session_get_record_format / session_set_record_format: file type, bit depth, create fades; refusals
  flac_float   FLAC has no 32-bit float: asking for it gives 24-bit FLAC, with a note
  clean        setting the record format leaves a clean session clean (it is the app's preference, sent on every open)
  take_flac    a take recorded with FLAC / 24-bit / no fades is a 24-bit FLAC file and its region has no fades
  take_wav16   a take recorded with WAV / 16-bit / fades is a 16-bit WAV file and its region has its fades
  reopen       a saved, unchanged session is clean when opened again, and stays clean when the app restores the click
               (transport_set_click) and the record format; a real change still makes it dirty

Exit status: number of failed checks.
"""
import argparse, glob, os, shutil, struct, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(HERE, "mpe"))
from mpe_engine import Engine, EngineError  # noqa: E402

NAME = "Demo"


class Checks:
    def __init__(self):
        self.n_fail, self.n_ok = 0, 0

    def ok(self, cond, name, detail=""):
        if cond:
            self.n_ok += 1
            print(f"ok   - {name}", flush=True)
        else:
            self.n_fail += 1
            print(f"FAIL - {name} {detail}", flush=True)
        return cond


def dirty(eng):
    return eng.call("session_list_snapshots").get("dirty")


def refused(eng, args):
    try:
        eng.call("session_set_record_format", args)
        return False
    except EngineError:
        return True


def audio_files(sess_dir):
    return set(glob.glob(os.path.join(sess_dir, "interchange", NAME, "audiofiles", "*")))


def bits_of(path):
    """(container, bits per sample, float) read from the file header itself."""
    with open(path, "rb") as f:
        head = f.read(4096)
    if head[:4] == b"fLaC":                                   # STREAMINFO: 4 bytes marker, 4 block header, 34 bytes body
        si = head[8:8 + 34]
        packed = int.from_bytes(si[10:18], "big")             # 20 rate, 3 channels-1, 5 bits-1, 36 total samples
        return "flac", ((packed >> 36) & 0x1F) + 1, False
    if head[:4] in (b"RIFF", b"RF64"):
        i = 12
        while i + 8 <= len(head):
            cid, size = head[i:i + 4], struct.unpack("<I", head[i + 4:i + 8])[0]
            if cid == b"fmt ":
                tag, _, _, _, _, bits = struct.unpack("<HHIIHH", head[i + 8:i + 24])
                if tag == 0xFFFE and size >= 40:
                    tag = struct.unpack("<H", head[i + 32:i + 34])[0]
                return "wav", bits, tag == 3
            i += 8 + size + (size & 1)
    if head[:4] == b"FORM":
        return "aiff", None, False
    return "?", None, False


def take(eng, tid, sess_dir, seconds=1.5):
    before = audio_files(sess_dir)
    eng.call("track_set_rec_enable", {"id": tid, "value": True})
    eng.call("transport_locate_sample", {"sample": 0})
    eng.call("transport_set_record_enable", {"enabled": True})
    time.sleep(0.3)
    eng.call("transport_play")
    time.sleep(seconds)
    eng.call("transport_stop")
    eng.call("transport_set_record_enable", {"enabled": False})
    eng.call("track_set_rec_enable", {"id": tid, "value": False})
    time.sleep(0.8)
    new = sorted(audio_files(sess_dir) - before)
    regs = eng.call("track_get_regions", {"id": tid}).get("regions") or []
    last = max(regs, key=lambda r: int(r.get("id") or r.get("regionId") or 0)) if regs else None
    info = eng.call("region_get_info", {"regionId": str(last.get("id") or last.get("regionId"))}) if last else {}
    return new, info


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=5146)
    ap.add_argument("--scratch", default=None)
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    scratch = args.scratch or tempfile.mkdtemp(prefix="hx-recfmt-test-")
    os.makedirs(scratch, exist_ok=True)
    sess_dir = os.path.join(scratch, NAME)
    if os.path.exists(sess_dir):
        shutil.rmtree(sess_dir)

    c = Checks()
    eng = Engine(args.engine, args.port, os.path.join(scratch, "home"), os.path.join(scratch, "engine.log"))
    try:
        eng.start(["--new", "--rate", "48000", sess_dir, NAME])
        tr = eng.call("tracks_add", {"type": "audio", "name": "Rec", "inputChannels": 1})
        tl = eng.call("tracks_list").get("tracks", [])
        tid = next(t["id"] for t in tl if t.get("name") == "Rec")
        eng.call("session_save")
        c.ok(dirty(eng) is False, "clean after save")

        # get / set
        g = eng.call("session_get_record_format")
        c.ok(g.get("fileType") == "wav" and g.get("bitDepth") == 32 and g.get("float") is True and g.get("createFades") is True,
             "a new session records 32-bit float WAV with fades", g)
        s = eng.call("session_set_record_format", {"file_type": "flac", "bit_depth": 24, "create_fades": False})
        c.ok(s.get("fileType") == "flac" and s.get("bitDepth") == 24 and s.get("createFades") is False and s.get("extension") == ".flac",
             "set FLAC 24-bit, no fades", s)
        c.ok(s.get("dirty") is False and dirty(eng) is False, "setting the record format leaves a clean session clean", s)
        c.ok(eng.call("session_get_record_format").get("fileType") == "flac", "get reads back what was set")
        f32 = eng.call("session_set_record_format", {"fileType": "flac", "bitDepth": 32})
        c.ok(f32.get("bitDepth") == 24 and f32.get("float") is False and "32-bit float" in (f32.get("note") or ""),
             "FLAC with 32-bit float is 24-bit FLAC, with a note", f32)
        c.ok(refused(eng, {"file_type": "ogg"}), "refuses an unknown file type")
        c.ok(refused(eng, {"bit_depth": 20}), "refuses an unknown bit depth")
        c.ok(refused(eng, {}), "refuses a call with nothing to set")
        c.ok(refused(eng, {"file_type": "wav", "colour": "red"}), "refuses an unknown argument")

        # takes
        eng.call("session_set_record_format", {"file_type": "flac", "bit_depth": 24, "create_fades": False})
        new, info = take(eng, tid, sess_dir)
        flacs = [p for p in new if p.endswith(".flac")]
        c.ok(len(flacs) == 1, "the take is a .flac file", new)
        if flacs:
            kind, bits, flt = bits_of(flacs[0])
            c.ok(kind == "flac" and bits == 24, "the FLAC take is 24-bit", (kind, bits))
        c.ok(info.get("fadeInActive") is False and info.get("fadeOutActive") is False,
             "Create Fades off: the take's region has no fades", {k: info.get(k) for k in ("fadeInActive", "fadeOutActive")})

        eng.call("session_set_record_format", {"file_type": "wav", "bit_depth": 16, "create_fades": True})
        new, info = take(eng, tid, sess_dir)
        wavs = [p for p in new if p.endswith(".wav")]
        c.ok(len(wavs) == 1, "the take is a .wav file", new)
        if wavs:
            kind, bits, flt = bits_of(wavs[0])
            c.ok(kind == "wav" and bits == 16 and not flt, "the WAV take is 16-bit PCM", (kind, bits, flt))
        c.ok(info.get("fadeInActive") is True and info.get("fadeOutActive") is True,
             "Create Fades on: the take's region has its fades", {k: info.get(k) for k in ("fadeInActive", "fadeOutActive")})

        # reopen: clean, and the app's restores on open keep it clean
        eng.call("session_save")
        eng.stop()
        eng.start([sess_dir, NAME])
        c.ok(dirty(eng) is False, "a saved, unchanged session is clean when opened again")
        time.sleep(1.0)
        c.ok(dirty(eng) is False, "and still clean a second later")
        eng.call("transport_set_click", {"enabled": True, "gain_db": -6, "emphasis": True})
        c.ok(dirty(eng) is False, "restoring the click (on, -6 dB) keeps it clean")
        eng.call("transport_set_click", {"enabled": False})
        eng.call("session_set_record_format", {"file_type": "aiff", "bit_depth": 24, "create_fades": True})
        c.ok(dirty(eng) is False, "restoring the record format keeps it clean")
        eng.call("track_rename", {"id": tid, "newName": "Rec 2"})
        c.ok(dirty(eng) is True, "a real change still makes it dirty")
        eng.call("session_set_record_format", {"file_type": "wav"})
        c.ok(dirty(eng) is True, "the record format never cleans a dirty session")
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
