#!/usr/bin/env python3
"""audio_get_device / audio_set_device (engine 0.5.0): switching the device live with the session open, on Dummy.

  audio_device_test.py [--engine hypnomix/engine/engine-dev] [--port 5199] [--scratch DIR] [--keep]

The Dummy backend's devices are signal generators on its capture ports ("Silence", "Sine Wave", ...), so a
short take recorded from system:capture_1 shows whether a switch really reached the audio: silence before, a sine
after. (A recording, not the meters: the engine's default monitoring model is external, so a track does not pass
its input through to its meter.)

Checks:
  get        backend, one-device (separateIO false), the device list, rate, buffer size, the session's rate
  switch     Silence -> Sine Wave: running again, same session (tracks, clean), hardware connections carried over,
             a take recorded now holds the sine
  rolling    a switch while the transport rolls stops it first; the transport rolls again afterwards
  live       a buffer size alone changes while running (Dummy can), no restart (live true)
  rate       a sample-rate change restarts at the new rate; the session keeps its own rate (reported)
  unchanged  the current settings again: changed false
  refusals   unknown device (with the list), a rate or buffer size the device does not offer (with the list),
             two different devices on a one-device backend, nothing to change, an unknown argument, a bad number;
             a refused call changes nothing

Exit status: number of failed checks.
"""
import argparse, os, shutil, struct, sys, tempfile, time
from pathlib import Path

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


def refusal(eng, args):
    """The error text when audio_set_device refuses args, else None."""
    try:
        eng.call("audio_set_device", args)
    except EngineError as e:
        return str(e)
    return None


def wav_peak(path):
    """Highest |sample| of a WAV (16/24/32-bit PCM or 32-bit float), all channels."""
    data = Path(path).read_bytes()
    pos, fmt_tag, bps, pcm = 12, 0, 0, b""
    while pos + 8 <= len(data):
        cid, csz = data[pos:pos + 4], struct.unpack_from("<I", data, pos + 4)[0]
        pos += 8
        if cid == b"fmt ":
            fmt_tag, _, _, _, _, bps = struct.unpack_from("<HHIIHH", data, pos)
        elif cid == b"data":
            pcm = data[pos:pos + csz]
            break
        pos += csz + (csz & 1)
    if not pcm:
        return 0.0
    if fmt_tag in (3, 65534) and bps == 32:
        vals = struct.unpack(f"<{len(pcm) // 4}f", pcm[:len(pcm) // 4 * 4])
    elif bps == 16:
        vals = [v / 32768.0 for v in struct.unpack(f"<{len(pcm) // 2}h", pcm[:len(pcm) // 2 * 2])]
    elif bps == 24:
        vals = [int.from_bytes(pcm[k:k + 3], "little", signed=True) / 8388608.0 for k in range(0, len(pcm) - 2, 3)]
    elif bps == 32:
        vals = [v / 2147483648.0 for v in struct.unpack(f"<{len(pcm) // 4}i", pcm[:len(pcm) // 4 * 4])]
    else:
        raise RuntimeError(f"unsupported WAV: tag {fmt_tag}, {bps} bits")
    return max((abs(v) for v in vals), default=0.0)


def record_take(eng, tid, audio_dir, seconds=0.8):
    """Record a short take on track tid from its input; the peak of the new file (None when nothing was written)."""
    before = set(audio_dir.glob("*.wav")) if audio_dir.exists() else set()
    eng.call("transport_locate_sample", {"sample": 0})
    eng.call("track_set_rec_enable", {"id": str(tid), "value": True})
    eng.call("transport_set_record_enable", {"enabled": True})
    eng.call("transport_play")
    time.sleep(seconds)
    eng.call("transport_stop")
    eng.call("transport_set_record_enable", {"enabled": False})
    eng.call("track_set_rec_enable", {"id": str(tid), "value": False})
    time.sleep(0.3)
    new = sorted(set(audio_dir.glob("*.wav")) - before, key=lambda p: p.stat().st_mtime) if audio_dir.exists() else []
    return wav_peak(new[-1]) if new else None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=5199)
    ap.add_argument("--scratch", default=None)
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    scratch = args.scratch or tempfile.mkdtemp(prefix="hx-audio-device-test-")
    os.makedirs(scratch, exist_ok=True)
    sess_dir = os.path.join(scratch, NAME)
    if os.path.exists(sess_dir):
        shutil.rmtree(sess_dir)

    c = Checks()
    eng = Engine(args.engine, args.port, os.path.join(scratch, "home"), os.path.join(scratch, "engine.log"))
    try:
        eng.start(["--new", "--rate", "48000", sess_dir, NAME])
        eng.call("tracks_add", {"type": "audio", "name": "In", "inputChannels": 1, "outputChannels": 2})
        tid = next(t["id"] for t in eng.call("tracks_list").get("tracks", []) if t.get("name") == "In")
        hw = eng.call("io_list_hardware")
        caps = [p.get("name") for p in (hw.get("audioInputs") or hw.get("inputs") or hw.get("capture") or [])
                if isinstance(p, dict)]
        cap = next((n for n in caps if n), "system:capture_1")
        eng.call("track_connect_input", {"track_id": str(tid), "channel": 0, "port": cap, "exclusive": True})
        audio_dir = Path(sess_dir) / "interchange" / NAME / "audiofiles"
        eng.call("session_save")
        n_tracks = len(eng.call("tracks_list").get("tracks", []))

        # get
        g = eng.call("audio_get_device")
        c.ok("Dummy" in g.get("backend", "") and g.get("running") is True and g.get("separateIO") is False,
             "get: Dummy backend, running, one device for both directions", g)
        c.ok("Sine Wave" in (g.get("outputDevices") or []) and g.get("outputDevices") == g.get("inputDevices"),
             "get: lists the Dummy generators as devices", g.get("outputDevices"))
        c.ok(g.get("sampleRate") == 48000 and g.get("sessionSampleRate") == 48000 and g.get("bufferSize", 0) > 0,
             "get: 48 kHz engine and session, a buffer size", g)
        c.ok(g.get("canChangeBufferSizeLive") is True and g.get("dirty") is False and g.get("undoable") is False,
             "get: Dummy changes buffer size live; session clean; nothing to undo", g)
        start_dev = g.get("outputDevice")
        if start_dev == "Sine Wave":     # start from silence so the switch is audible
            eng.call("audio_set_device", {"output_device": "Silence"})
        quiet = record_take(eng, tid, audio_dir)
        c.ok(quiet is not None and quiet < 1e-4, "a take recorded on 'Silence' is silent", quiet)
        eng.call("session_save")

        # refusals change nothing
        before = eng.call("audio_get_device")
        e = refusal(eng, {"output_device": "No Such Device"})
        c.ok(e is not None and "Sine Wave" in e, "refuses an unknown device and lists the real ones", e)
        e = refusal(eng, {"sample_rate": 50000})
        c.ok(e is not None and "48000" in e, "refuses a sample rate the device does not offer, with the list", e)
        e = refusal(eng, {"buffer_size": 300})
        c.ok(e is not None and "256" in e, "refuses a buffer size the device does not offer, with the list", e)
        e = refusal(eng, {"output_device": "Sine Wave", "input_device": "Pink Noise"})
        c.ok(e is not None and "one device" in e, "refuses two different devices on a one-device backend", e)
        c.ok(refusal(eng, {}) is not None, "refuses a call with nothing to change")
        c.ok(refusal(eng, {"output_device": "Sine Wave", "colour": "red"}) is not None, "refuses an unknown argument")
        c.ok(refusal(eng, {"buffer_size": "lots"}) is not None and refusal(eng, {"buffer_size": 256.5}) is not None,
             "refuses a buffer size that is not a whole number")
        c.ok(refusal(eng, {"sample_rate": -1}) is not None, "refuses a negative sample rate")
        after = eng.call("audio_get_device")
        c.ok(all(after.get(k) == before.get(k) for k in ("outputDevice", "sampleRate", "bufferSize", "running")),
             "a refused call changes nothing", (before, after))

        # switch device, with the transport rolling
        eng.call("transport_play")
        t0 = time.time()
        while time.time() - t0 < 5 and not eng.call("transport_get_state").get("rolling"):
            time.sleep(0.1)
        s = eng.call("audio_set_device", {"output_device": "Sine Wave"})
        c.ok(s.get("changed") is True and s.get("outputDevice") == "Sine Wave" and s.get("inputDevice") == "Sine Wave",
             "switch: now on 'Sine Wave'", s)
        c.ok(s.get("running") is True and s.get("live") is True, "switch: engine running again", s)
        c.ok(eng.call("transport_get_state").get("rolling") is False, "switch: the transport was stopped first")
        c.ok(len(eng.call("tracks_list").get("tracks", [])) == n_tracks, "switch: the session is still open, same tracks")
        c.ok(s.get("dirty") is False, "switch: the session stays clean", s)
        c.ok(s.get("reconnected", 0) >= 3 and s.get("notReconnected") == [],
             "switch: the track input and the master outputs are connected to the new device", s.get("reconnected"))
        eng.call("transport_play")
        t0 = time.time()
        rolled = False
        while time.time() - t0 < 5:
            st = eng.call("transport_get_state")
            if st.get("rolling") and int(st.get("positionSamples", st.get("sample", 0)) or 0) > 0:
                rolled = True
                break
            time.sleep(0.1)
        eng.call("transport_stop")
        c.ok(rolled, "switch: the transport rolls again afterwards")
        c.ok(eng.call("audio_get_device").get("outputDevice") == "Sine Wave", "get reads back the new device")
        loud = record_take(eng, tid, audio_dir)
        c.ok(loud is not None and loud > 0.05, "switch: a take recorded now holds the sine", loud)
        eng.call("session_save")

        # buffer size alone: live, no restart
        b = eng.call("audio_set_device", {"buffer_size": 256})
        c.ok(b.get("bufferSize") == 256 and b.get("live") is True and b.get("changed") is True,
             "buffer size 256 changed live", b)
        lat = eng.call("engine_get_latency")
        c.ok(int(lat.get("buffer_size", lat.get("bufferSize", lat.get("buffer_samples", 0))) or 0) == 256,
             "engine_get_latency agrees: 256", lat)

        # sample rate: restart at the new rate, the session keeps its own
        r = eng.call("audio_set_device", {"sample_rate": 44100})
        c.ok(r.get("sampleRate") == 44100 and r.get("running") is True and r.get("sessionSampleRate") == 48000,
             "sample rate 44100: running at 44.1 kHz, session still 48 kHz (reported)", r)
        r2 = eng.call("audio_set_device", {"sampleRate": 48000, "bufferSize": 512})
        c.ok(r2.get("sampleRate") == 48000 and r2.get("bufferSize") == 512 and r2.get("running") is True,
             "camelCase arguments: back to 48 kHz, buffer 512", r2)

        # nothing to do
        u = eng.call("audio_set_device", {"device": "Sine Wave", "sample_rate": 48000})
        c.ok(u.get("changed") is False, "the current settings again: changed false", u)

        eng.call("audio_set_device", {"output_device": "Silence"})
        c.ok(eng.call("session_list_snapshots").get("dirty") is False, "after all the switches the session is clean")
        c.ok(eng.call("session_save") is not None, "the session still saves")
    except EngineError as e:
        c.ok(False, "engine error", str(e))
    finally:
        eng.stop()
        if not args.keep and not args.scratch:
            shutil.rmtree(scratch, ignore_errors=True)

    print(f"\n{c.n_ok} passed, {c.n_fail} failed")
    return c.n_fail


if __name__ == "__main__":
    sys.exit(main())
