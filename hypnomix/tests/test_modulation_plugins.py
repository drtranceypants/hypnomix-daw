#!/usr/bin/env python3
"""Offline tests for Hypnomix Chorus (urn:hypnomix:chorus) and Hypnomix Phaser (urn:hypnomix:phaser)."""
import ctypes as C
import struct
import sys
import time
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lv2host

SR = 48000


class _URIDMap(C.Structure):
    _fields_ = [
        ("handle", C.c_void_p),
        ("map", C.CFUNCTYPE(C.c_uint32, C.c_void_p, C.c_char_p)),
    ]


class _LV2Feature(C.Structure):
    _fields_ = [
        ("URI", C.c_char_p),
        ("data", C.c_void_p),
    ]


class SyncPlugin(lv2host.Plugin):
    """lv2host.Plugin subclass that provides LV2_URID__map and can send time:Position BPM atoms."""

    def __init__(self, name, sr):
        self._uris = {}
        self._next_urid = 1

        def _map_cb(_handle, uri_bytes):
            u = uri_bytes.decode("utf-8")
            if u not in self._uris:
                self._uris[u] = self._next_urid
                self._next_urid += 1
            return self._uris[u]

        self._map_cb_ref = C.CFUNCTYPE(C.c_uint32, C.c_void_p, C.c_char_p)(_map_cb)
        self._urid_map = _URIDMap(None, self._map_cb_ref)
        self._feat = _LV2Feature(b"http://lv2plug.in/ns/ext/urid#map", C.cast(C.pointer(self._urid_map), C.c_void_p))
        self._feats = (C.c_void_p * 2)(C.cast(C.pointer(self._feat), C.c_void_p), None)

        self.lib = C.CDLL(str(lv2host.binary(name)))
        self.lib.lv2_descriptor.restype = C.POINTER(lv2host._Descriptor)
        self.d = self.lib.lv2_descriptor(0).contents
        self.sr = sr
        self.h = self.d.instantiate(C.pointer(self.d), sr, b"", self._feats)
        assert self.h, f"instantiate failed for {name}"
        self.idx = lv2host.ports(name)
        ins, sc, outs = lv2host.audio_ports(name)
        self.ins, self.sc, self.outs = ins, sc, outs
        self.audio = tuple(ins + sc + outs)
        self.ctl = {s: (C.c_float * 1)(v) for s, v in lv2host.defaults(name).items()}
        self._atom_buf = (C.c_ubyte * 256)()
        for s, i in self.idx.items():
            if s in self.audio:
                continue
            if s == "bpm_in":
                self.d.connect_port(self.h, i, C.cast(self._atom_buf, C.c_void_p))
                continue
            if s not in self.ctl:
                self.ctl[s] = (C.c_float * 1)(0.0)
            self.d.connect_port(self.h, i, C.cast(self.ctl[s], C.c_void_p))
        self.d.activate(self.h)

    def set_bpm(self, bpm):
        """Forge an LV2_Atom_Sequence containing a single time:Position object with beatsPerMinute."""
        urid_obj = self._uris["http://lv2plug.in/ns/ext/atom#Object"]
        urid_pos = self._uris["http://lv2plug.in/ns/ext/time#Position"]
        urid_bpm = self._uris["http://lv2plug.in/ns/ext/time#beatsPerMinute"]
        urid_flt = self._uris["http://lv2plug.in/ns/ext/atom#Float"]
        # Property: key(u32), context(u32), val.size(u32), val.type(u32), float(f32), pad(4)
        prop = struct.pack("<IIIIf4x", urid_bpm, 0, 4, urid_flt, float(bpm))
        # Object body: id(u32), otype(u32), props...
        obj_body = struct.pack("<II", 0, urid_pos) + prop
        # Event: time_frames(i64), atom.size(u32), atom.type(u32), obj_body
        ev = struct.pack("<qII", 0, len(obj_body), urid_obj) + obj_body
        # Sequence body: unit(u32), pad(u32), events...
        seq_body = struct.pack("<II", 0, 0) + ev
        # Sequence atom header: size(u32), type(u32) (0 = Sequence)
        seq = struct.pack("<II", len(seq_body), 0) + seq_body
        C.memmove(self._atom_buf, seq, len(seq))


def test_chorus_impulse_and_sweep():
    # 1) Static delay at rate 0: tap within 1 sample of set delay
    for delay_ms in (5.0, 12.5, 25.0):
        p = lv2host.Plugin("hx-chorus", SR)
        p.set("mode", 0)
        p.set("delay", delay_ms)
        p.set("rate", 0.0)
        p.set("amount", 0.0)
        p.set("feedback", 0.0)
        p.set("mix", 100.0)
        x = np.zeros((4096, 2), np.float32)
        x[0, :] = 1.0
        y = p.process(x)
        expected = delay_ms * SR / 1000.0
        peak_l = int(np.argmax(np.abs(y[:, 0])))
        peak_r = int(np.argmax(np.abs(y[:, 1])))
        assert abs(peak_l - expected) <= 1.0, f"chorus L tap {peak_l} vs {expected}"
        assert abs(peak_r - expected) <= 1.0, f"chorus R tap {peak_r} vs {expected}"
        p.close()

    # 2) LFO sweep: measure tap position across one LFO period (2 Hz -> 0.5 s)
    p = lv2host.Plugin("hx-chorus", SR)
    p.set("mode", 2)       # Vibrato: single voice per side, clean tap tracking
    p.set("delay", 10.0)   # 480 samples
    p.set("rate", 2.0)     # 2 Hz -> period = 0.5 s
    p.set("amount", 100.0) # +/- 50% of 10 ms -> 5..15 ms (240..720 samples)
    p.set("feedback", 0.0)
    p.set("mix", 100.0)
    # Send an impulse every 1200 samples (25 ms) over 0.6 s (24 impulses)
    n = int(0.6 * SR)
    step = 1200
    x = np.zeros((n, 2), np.float32)
    imp_times = list(range(0, n - 1000, step))
    for t in imp_times:
        x[t, :] = 1.0
    y = p.process(x)
    taps = []
    for t in imp_times:
        seg = np.abs(y[t + 100 : t + 1000, 0])
        taps.append(100 + int(np.argmax(seg)))
    min_tap, max_tap = min(taps), max(taps)
    # Expected sweep: 240 to 720 samples (depth = 240 samples each side)
    assert min_tap < 280 and max_tap > 680, f"chorus sweep too narrow: {min_tap}..{max_tap}"
    p.close()
    print("PASS test_chorus_impulse_and_sweep")


def test_chorus_vibrato_no_dry():
    p = lv2host.Plugin("hx-chorus", SR)
    p.set("mode", 2)      # Vibrato
    p.set("delay", 10.0)  # 480 samples
    p.set("rate", 0.0)
    p.set("amount", 0.0)
    p.set("mix", 50.0)    # even with mix=50, vibrato must be wet-only
    x = np.zeros((2048, 2), np.float32)
    x[0, :] = 1.0
    y = p.process(x)
    assert abs(y[0, 0]) < 1e-6 and abs(y[0, 1]) < 1e-6, f"vibrato leaked dry: {y[0]}"
    assert np.max(np.abs(y[470:490, 0])) > 0.8, "vibrato missing wet tap"
    p.close()
    print("PASS test_chorus_vibrato_no_dry")


def _count_notches(mag_db, freqs, fmin=80.0, fmax=16000.0, min_prominence=3.0):
    mask = (freqs >= fmin) & (freqs <= fmax)
    m = mag_db[mask]
    f = freqs[mask]
    notches = []
    for i in range(1, len(m) - 1):
        if m[i] < m[i - 1] and m[i] < m[i + 1]:
            # Check local prominence against nearby peaks
            lo = max(0, i - 40)
            hi = min(len(m), i + 41)
            local_max = max(np.max(m[lo:i]), np.max(m[i + 1 : hi]))
            if local_max - m[i] >= min_prominence:
                notches.append((f[i], m[i], local_max - m[i]))
    return notches


def test_phaser_notches_and_feedback():
    n = 16384
    freqs = np.fft.rfftfreq(n, 1.0 / SR)
    x = np.zeros((n, 2), np.float32)
    x[0, :] = 1.0

    for stages in (2, 4, 6, 8, 12):
        p = lv2host.Plugin("hx-phaser", SR)
        p.set("mode", 0)
        p.set("stages", stages)
        p.set("center", 1500.0)
        p.set("spread", 0.0)
        p.set("feedback", 0.0)
        p.set("rate", 0.0)
        p.set("amount", 0.0)
        p.set("mix", 50.0)
        y = p.process(x)
        mag = 20.0 * np.log10(np.maximum(np.abs(np.fft.rfft(y[:, 0])), 1e-9))
        notches = _count_notches(mag, freqs, fmin=50.0, fmax=20000.0, min_prominence=6.0)
        assert len(notches) == stages // 2, f"stages={stages}: expected {stages // 2} notches, got {len(notches)} at {[round(f,1) for f,_,_ in notches]}"
        p.close()

    # Feedback deepens peak-to-notch contrast
    contrasts = []
    for fb in (0.0, 50.0, 80.0):
        p = lv2host.Plugin("hx-phaser", SR)
        p.set("mode", 0)
        p.set("stages", 4)
        p.set("center", 1500.0)
        p.set("spread", 0.0)
        p.set("feedback", fb)
        p.set("rate", 0.0)
        p.set("amount", 0.0)
        p.set("mix", 50.0)
        y = p.process(x)
        mag = 20.0 * np.log10(np.maximum(np.abs(np.fft.rfft(y[:, 0])), 1e-9))
        # Compare peak height above 0 dB (resonance) + notch depth
        peak_db = float(np.max(mag[(freqs >= 100) & (freqs <= 18000)]))
        contrasts.append(peak_db)
        p.close()
    assert contrasts[1] > contrasts[0] + 2.0 and contrasts[2] > contrasts[1] + 2.0, (
        f"feedback did not deepen phaser response: {contrasts}"
    )
    print("PASS test_phaser_notches_and_feedback")


def test_flanger_comb_spacing():
    n = 16384
    freqs = np.fft.rfftfreq(n, 1.0 / SR)
    x = np.zeros((n, 2), np.float32)
    x[0, :] = 1.0

    for delay_ms in (2.0, 5.0):
        p = lv2host.Plugin("hx-phaser", SR)
        p.set("mode", 1)       # Flanger
        p.set("delay", delay_ms)
        p.set("feedback", 0.0)
        p.set("rate", 0.0)
        p.set("amount", 0.0)
        p.set("mix", 50.0)
        y = p.process(x)
        mag = 20.0 * np.log10(np.maximum(np.abs(np.fft.rfft(y[:, 0])), 1e-9))
        notches = _count_notches(mag, freqs, fmin=100.0, fmax=4000.0, min_prominence=10.0)
        notch_freqs = [f for f, _, _ in notches]
        assert len(notch_freqs) >= 4, f"flanger delay={delay_ms} ms: too few notches {notch_freqs}"
        spacings = np.diff(notch_freqs)
        expected_spacing = 1000.0 / delay_ms
        mean_spacing = float(np.mean(spacings))
        assert abs(mean_spacing - expected_spacing) < 10.0, (
            f"flanger delay={delay_ms} ms: spacing {mean_spacing:.1f} Hz vs {expected_spacing:.1f} Hz"
        )
        p.close()
    print("PASS test_flanger_comb_spacing")


def test_tempo_sync_120bpm():
    # At 120 BPM: 1/4 note (div=4) -> 2.0 Hz (period 0.5 s); 1/8 note (div=8) -> 4.0 Hz (period 0.25 s).
    # 90 BPM 1/4 -> 1.5 Hz proves the time:Position atom is read (the plug-ins start at 120 BPM).
    for name in ("hx-chorus", "hx-phaser"):
        for bpm, div_val, expected_hz in ((120.0, 4, 2.0), (120.0, 8, 4.0), (90.0, 4, 1.5)):
            p = SyncPlugin(name, SR)
            p.set_bpm(bpm)
            p.set("sync", 1.0)
            p.set("div", float(div_val))
            p.set("amount", 100.0)
            p.set("feedback", 0.0)
            p.set("mix", 50.0)
            if name == "hx-chorus":
                p.set("mode", 2)  # Vibrato: 1 voice
                p.set("delay", 10.0)
            else:
                p.set("mode", 1)  # Flanger
                p.set("delay", 5.0)

            # Measure modulation envelope periodicity on a 25 Hz sine over 2.0 seconds
            # (25 Hz has < 0.25 cycles across 10 ms delay, so |y - x| tracks delay monotonically)
            dur = 2.0
            n = int(dur * SR)
            t = np.arange(n, dtype=np.float64) / SR
            s = (0.5 * np.sin(2.0 * np.pi * 25.0 * t)).astype(np.float32)
            x = np.column_stack([s, s])
            y = p.process(x)

            # Compute short-time RMS envelope (every 240 samples = 5 ms -> 200 Hz envelope rate)
            hop = 240
            env = np.array([
                float(np.sqrt(np.mean((y[i : i + hop, 0] - x[i : i + hop, 0]) ** 2)))
                for i in range(0, n - hop, hop)
            ])
            env -= np.mean(env)
            spec = np.abs(np.fft.rfft(env))
            efreqs = np.fft.rfftfreq(len(env), hop / SR)
            # Restrict to LFO band (0.5 - 20 Hz)
            band = (efreqs >= 0.5) & (efreqs <= 20.0)
            dom_f = float(efreqs[band][int(np.argmax(spec[band]))])
            ok = abs(dom_f - expected_hz) <= 0.25
            assert ok, f"{name} sync div={div_val} at {bpm} BPM: dom_f={dom_f:.2f} Hz vs {expected_hz} Hz"
            p.close()
    print("PASS test_tempo_sync_120bpm")


def test_dry_wet_zero_and_bypass_bit_identical():
    rng = np.random.default_rng(42)
    x = rng.uniform(-0.8, 0.8, size=(4096, 2)).astype(np.float32)
    for name in ("hx-chorus", "hx-phaser"):
        # Dry/Wet 0%
        p = lv2host.Plugin(name, SR)
        p.set("mix", 0.0)
        y = p.process(x)
        assert np.array_equal(y, x), f"{name} mix=0 not bit-identical"
        p.close()

        # Enable 0
        p = lv2host.Plugin(name, SR)
        p.set("mix", 100.0)
        p.set("enable", 0.0)
        y = p.process(x)
        assert np.array_equal(y, x), f"{name} enable=0 not bit-identical"
        p.close()
    print("PASS test_dry_wet_zero_and_bypass_bit_identical")


def test_max_feedback_stability():
    rng = np.random.default_rng(123)
    x = rng.uniform(-0.9, 0.9, size=(SR, 2)).astype(np.float32)
    for name, modes in (("hx-chorus", (0, 1, 2)), ("hx-phaser", (0, 1))):
        for mode in modes:
            for fb in (95.0, -95.0):
                p = lv2host.Plugin(name, SR)
                p.set("mode", mode)
                p.set("feedback", fb)
                p.set("mix", 50.0)
                y = p.process(x)
                assert np.all(np.isfinite(y)), f"{name} mode={mode} fb={fb} produced non-finite"
                assert float(np.max(np.abs(y))) < 10.0, f"{name} mode={mode} fb={fb} blew up: {np.max(np.abs(y))}"
                p.close()
    print("PASS test_max_feedback_stability")


def test_no_click_on_mode_or_stages_change():
    # A switch of Mode (both plug-ins) or Stages (phaser) mid-sine must not jump: the largest second difference
    # around the change stays within 3x the steady-state one (before the fix: 150x to 800x).
    def worst(name, sym, v0, v1):
        p = lv2host.Plugin(name, SR)
        p.set("rate", 0.5)
        p.set(sym, v0)
        t = np.arange(SR) / SR
        s = (0.5 * np.sin(2 * np.pi * 220.0 * t)).astype(np.float32)
        x = np.column_stack([s, s])

        def ob(_i, st):
            if st >= SR // 2:
                p.set(sym, v1)
        y = p.process(x, block=256, on_block=ob)
        p.close()
        d2 = np.abs(np.diff(y, 2, axis=0))
        steady = max(d2[SR // 4 : SR // 2 - 512].max(), d2[SR // 2 + 4096 :].max())
        return d2[SR // 2 - 4 : SR // 2 + 4096].max() / steady
    cases = [("hx-chorus", "mode", a, b) for a in (0, 1, 2) for b in (0, 1, 2) if a != b]
    cases += [("hx-phaser", "mode", 0, 1), ("hx-phaser", "mode", 1, 0),
              ("hx-phaser", "stages", 2, 12), ("hx-phaser", "stages", 12, 2)]
    for name, sym, a, b in cases:
        r = worst(name, sym, a, b)
        print(f"  {name} {sym} {a}->{b}: {r:.2f}x")
        assert r < 3.0, f"{name} {sym} {a}->{b} clicks: {r:.1f}x the steady second difference"
    print("PASS test_no_click_on_mode_or_stages_change")


def test_no_denormal_tail():
    # An impulse into max feedback, then silence: the tail decays to exact zero, never to subnormal floats.
    tiny = np.finfo(np.float32).tiny
    for name, modes in (("hx-chorus", (0, 1, 2)), ("hx-phaser", (0, 1))):
        for mode in modes:
            p = lv2host.Plugin(name, SR)
            p.set("mode", mode)
            p.set("feedback", 95.0)
            p.set("mix", 100.0)
            x = np.zeros((4 * SR, 2), np.float32)
            x[0, :] = 1.0
            y = p.process(x)
            p.close()
            sub = int(np.sum((y != 0) & (np.abs(y) < tiny)))
            assert sub == 0, f"{name} mode={mode}: {sub} subnormal output samples"
    print("PASS test_no_denormal_tail")


def test_cpu_bound():
    rng = np.random.default_rng(7)
    x = rng.uniform(-0.5, 0.5, size=(SR, 2)).astype(np.float32)  # 1 second of 48 kHz stereo
    for name in ("hx-chorus", "hx-phaser"):
        p = lv2host.Plugin(name, SR)
        if name == "hx-phaser":
            p.set("stages", 12)  # worst-case stage count
        p.process(x[:1024])  # warm up
        best_dt = min(
            (lambda: (t0 := time.perf_counter(), p.process(x, block=512), time.perf_counter() - t0)[2])()
            for _ in range(3)
        )
        pct = best_dt * 100.0
        assert pct < 15.0, f"{name} too slow: {pct:.2f}% of real-time"
        print(f"  CPU {name}: {pct:.2f}% of 1 core (48 kHz stereo)")
        p.close()
    print("PASS test_cpu_bound")


if __name__ == "__main__":
    test_chorus_impulse_and_sweep()
    test_chorus_vibrato_no_dry()
    test_phaser_notches_and_feedback()
    test_flanger_comb_spacing()
    test_tempo_sync_120bpm()
    test_dry_wet_zero_and_bypass_bit_identical()
    test_max_feedback_stability()
    test_no_click_on_mode_or_stages_change()
    test_no_denormal_tail()
    test_cpu_bound()
    print("ALL MODULATION PLUGIN TESTS PASSED")
