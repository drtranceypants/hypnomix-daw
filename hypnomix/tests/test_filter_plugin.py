#!/usr/bin/env python3
"""Offline tests of Hypnomix Filter (hx-filter.lv2).

Runs the real plug-in binary through lv2host.py (ctypes, the same run() calls the engine makes):
  - LP/HP -3 dB within 2 % of set frequency at Q 0.707 (12 and 24 dB/oct)
  - Slope ~-12 / -24 dB one octave out within 0.5 dB
  - BP peak at frequency, Notch depth > 30 dB
  - Resonance peak height rises with Q
  - LFO period equals 1/rate within one block; synced rate matches 120 BPM 1/4 and the host BPM (time:Position)
  - A mode change inside a crossfade does not click; a NaN / Inf input does not stick
  - Stereo phase 180 makes L/R cutoffs opposite
  - Envelope follower modulates cutoff
  - No zipper (high-frequency energy of a modulated sine under a bound)
  - Mix 0 is the input bit for bit
  - Output finite with Q 10 and full drive (24 dB) at 44.1 / 48 / 96 kHz
  - CPU under 1 % of a core at 48 kHz stereo
"""
import ctypes as C, math, struct, sys, time, unittest
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lv2host  # noqa: E402


def db(x):
    return 20.0 * math.log10(max(float(x), 1e-12))


def noise(n, seed=1):
    r = np.random.default_rng(seed)
    a = r.standard_normal(n).astype(np.float32) * 0.1
    b = r.standard_normal(n).astype(np.float32) * 0.1
    return np.stack([a, b], 1)


def measure_mag_db(plug, freqs, sr=48000):
    """Measure steady-state magnitude response (dB) at each frequency in freqs using pure sines."""
    mags = []
    n = int(sr * 0.12)
    skip = int(sr * 0.04)
    t = np.arange(n, dtype=np.float64) / sr
    for f in freqs:
        s = (0.1 * np.sin(2.0 * math.pi * f * t)).astype(np.float32)
        x = np.stack([s, s], 1)
        y = plug.process(x)
        rms_in = float(np.sqrt(np.mean(x[skip:, 0].astype(np.float64) ** 2)))
        rms_out = float(np.sqrt(np.mean(y[skip:, 0].astype(np.float64) ** 2)))
        mags.append(db(rms_out / max(rms_in, 1e-12)))
    return mags


class FilterPluginTest(unittest.TestCase):
    SR = 48000

    def plug(self, sr=None, **kw):
        p = lv2host.Plugin("hx-filter", sr or self.SR)
        for k, v in kw.items():
            p.set(k, v)
        return p

    def test_lp_hp_cutoff_and_slopes(self):
        fc = 1000.0
        for mode, name in ((0, "LP"), (1, "HP")):
            for slope, expected_oct_db in ((0, -12.3), (1, -24.1)):
                p = self.plug(mode=mode, slope=slope, freq=fc, q=0.70710678)
                # -3 dB point: check 0.98*fc and 1.02*fc bracket -3.01 dB, or fc itself is within ~0.3 dB
                f_oct = fc * 2.0 if mode == 0 else fc * 0.5
                f_lo, f_hi = fc * 0.98, fc * 1.02
                m_lo, m_fc, m_hi, m_oct = measure_mag_db(p, [f_lo, fc, f_hi, f_oct], self.SR)
                # At -3 dB, the true -3 dB frequency must lie within [0.98*fc, 1.02*fc]
                if mode == 0:
                    self.assertGreater(m_lo, -3.05, f"{name} slope {slope}: m_lo={m_lo:.2f}")
                    self.assertLess(m_hi, -2.95, f"{name} slope {slope}: m_hi={m_hi:.2f}")
                else:
                    self.assertLess(m_lo, -2.95, f"{name} slope {slope}: m_lo={m_lo:.2f}")
                    self.assertGreater(m_hi, -3.05, f"{name} slope {slope}: m_hi={m_hi:.2f}")
                self.assertAlmostEqual(m_fc, -3.01, delta=0.15, msg=f"{name} slope {slope} at fc")
                self.assertAlmostEqual(m_oct, expected_oct_db, delta=0.5,
                                       msg=f"{name} slope {slope} one octave out: {m_oct:.2f} dB")

    def test_bp_and_notch(self):
        fc = 1000.0
        # Band Pass peaks at fc
        p_bp = self.plug(mode=2, slope=0, freq=fc, q=2.0)
        m_low, m_fc, m_high = measure_mag_db(p_bp, [500.0, fc, 2000.0], self.SR)
        self.assertGreater(m_fc, m_low + 6.0)
        self.assertGreater(m_fc, m_high + 6.0)
        self.assertAlmostEqual(m_fc, 0.0, delta=0.3)

        # Notch depth > 30 dB at fc
        p_n = self.plug(mode=3, slope=0, freq=fc, q=2.0)
        m_low, m_fc, m_high = measure_mag_db(p_n, [250.0, fc, 4000.0], self.SR)
        self.assertLess(m_fc, -30.0, f"Notch depth only {m_fc:.1f} dB")
        self.assertGreater(m_low, -1.0)
        self.assertGreater(m_high, -1.0)

    def test_resonance_peak_rises_with_q(self):
        fc = 1000.0
        peaks = []
        for q in (0.7071, 2.0, 5.0, 8.0):
            p = self.plug(mode=0, slope=0, freq=fc, q=q)
            m = measure_mag_db(p, [fc], self.SR)[0]
            peaks.append(m)
        for a, b in zip(peaks, peaks[1:]):
            self.assertGreater(b, a + 2.0, f"Resonance peaks did not rise: {peaks}")

    def test_lfo_rate_and_sync(self):
        sr = self.SR
        # Feed a 2 kHz sine into an LP filter centered at 1 kHz modulated by +/- 2 octaves
        n = sr * 3
        t = np.arange(n, dtype=np.float64) / sr
        s = (0.2 * np.sin(2.0 * math.pi * 2000.0 * t)).astype(np.float32)
        x = np.stack([s, s], 1)

        def measure_period(plug):
            y = plug.process(x, block=512)[:, 0].astype(np.float64)
            # Envelope of the 2 kHz carrier in 64-sample windows
            w = 64
            env = np.sqrt(np.mean(y[: (len(y) // w) * w].reshape(-1, w) ** 2, axis=1))
            env = env - np.mean(env)
            # Autocorrelation to find period
            ac = np.correlate(env, env, mode="full")[len(env) - 1:]
            min_lag = int(0.15 * sr / w)
            max_lag = int(1.0 * sr / w)
            peak_lag = min_lag + int(np.argmax(ac[min_lag:max_lag]))
            return peak_lag * w / sr

        # Free rate: 2.5 Hz -> period = 0.4 s
        p_free = self.plug(mode=0, slope=0, freq=1000.0, q=0.7071, lfo_amount=2.0, lfo_rate=2.5, lfo_sync=0)
        period_free = measure_period(p_free)
        self.assertAlmostEqual(period_free, 1.0 / 2.5, delta=512 / sr)

        # Synced rate: default 120 BPM, 1/4 (div=4) -> 2.0 Hz -> period = 0.5 s
        p_sync = self.plug(mode=0, slope=0, freq=1000.0, q=0.7071, lfo_amount=2.0, lfo_sync=1, lfo_div=4)
        period_sync = measure_period(p_sync)
        self.assertAlmostEqual(period_sync, 0.5, delta=512 / sr)

    def test_lfo_stereo_phase_180_opposite(self):
        sr = self.SR
        n = sr * 2
        t = np.arange(n, dtype=np.float64) / sr
        s = (0.2 * np.sin(2.0 * math.pi * 2000.0 * t)).astype(np.float32)
        x = np.stack([s, s], 1)
        p = self.plug(mode=0, slope=0, freq=1000.0, q=0.7071, lfo_amount=2.0, lfo_rate=2.0, lfo_phase=180.0)
        y = p.process(x, block=512).astype(np.float64)
        w = 256
        env_l = np.log(np.sqrt(np.mean(y[: (n // w) * w, 0].reshape(-1, w) ** 2, axis=1)) + 1e-12)
        env_r = np.log(np.sqrt(np.mean(y[: (n // w) * w, 1].reshape(-1, w) ** 2, axis=1)) + 1e-12)
        corr = float(np.corrcoef(env_l, env_r)[0, 1])
        self.assertLess(corr, -0.9, f"Expected opposite L/R envelopes at 180 deg phase, got corr={corr:.3f}")

    def test_envelope_follower_opens_filter(self):
        sr = self.SR
        n = sr
        t = np.arange(n, dtype=np.float64) / sr
        # Quiet then loud 2 kHz sine into 300 Hz LP with positive envelope amount
        s = np.sin(2.0 * math.pi * 2000.0 * t)
        s[: n // 2] *= 0.05
        s[n // 2:] *= 0.8
        x = np.stack([s, s], 1).astype(np.float32)
        p = self.plug(mode=0, slope=0, freq=300.0, q=0.7071, env_amount=3.0, env_attack=5.0, env_release=50.0)
        y = p.process(x)
        # Ratio of output/input should be much higher in the loud half than the quiet half
        g_quiet = float(np.sqrt(np.mean(y[sr // 4: sr // 2, 0] ** 2))) / 0.05
        g_loud = float(np.sqrt(np.mean(y[3 * sr // 4:, 0] ** 2))) / 0.8
        self.assertGreater(db(g_loud) - db(g_quiet), 10.0)

    def test_no_zipper_on_modulated_sine(self):
        sr = self.SR
        n = sr * 2
        t = np.arange(n, dtype=np.float64) / sr
        s = (0.2 * np.sin(2.0 * math.pi * 220.0 * t)).astype(np.float32)
        x = np.stack([s, s], 1)
        p = self.plug(mode=0, slope=1, freq=1000.0, q=2.0, lfo_amount=2.0, lfo_rate=3.0)
        y = p.process(x, block=64)[sr // 4:, 0].astype(np.float64)
        # Check high-frequency energy (> 6 kHz) relative to fundamental (220 Hz)
        spec = np.abs(np.fft.rfft(y * np.hanning(len(y))))
        freqs = np.fft.rfftfreq(len(y), 1.0 / sr)
        hf_energy = float(np.sum(spec[freqs > 6000.0] ** 2))
        total_energy = float(np.sum(spec ** 2)) + 1e-30
        hf_db = 10.0 * math.log10(hf_energy / total_energy + 1e-30)
        self.assertLess(hf_db, -60.0, f"Zipper noise too high: {hf_db:.1f} dB")

    def test_mode_and_slope_change_do_not_click(self):
        sr = self.SR
        t = np.arange(sr, dtype=np.float64) / sr
        s = (0.3 * np.sin(2.0 * math.pi * 300.0 * t)).astype(np.float32)
        x = np.stack([s, s], 1)
        for change, kw in (({"slope": 1}, dict(slope=0)), ({"slope": 0}, dict(slope=1)), ({"mode": 1}, dict(mode=0))):
            p = self.plug(freq=1000.0, q=0.7071, **kw)
            a = p.process(x[: sr // 2], block=256)
            for k, v in change.items():
                p.set(k, v)
            b = p.process(x[sr // 2:], block=256)
            d = np.abs(np.diff(np.concatenate([a, b])[:, 0].astype(np.float64)))
            base = d[sr // 4: sr // 2 - 100].max()
            self.assertLess(d[sr // 2 - 50: sr // 2 + 2000].max(), base * 2.0, f"click after {change}")

    def test_change_during_crossfade_does_not_click(self):
        # a second mode change inside the 10 ms crossfade waits for it to end instead of cutting it short
        sr = self.SR
        t = np.arange(sr, dtype=np.float64) / sr
        s = (0.3 * np.sin(2.0 * math.pi * 300.0 * t)).astype(np.float32)
        x = np.stack([s, s], 1)
        p = self.plug(freq=500.0, q=0.7071)
        a = p.process(x[:24000], block=64)
        p.set("mode", 1)
        b = p.process(x[24000:24128], block=64)
        p.set("mode", 2)
        c = p.process(x[24128:], block=64)
        y = np.concatenate([a, b, c])[:, 0].astype(np.float64)
        d = np.abs(np.diff(y))
        self.assertLess(d[23950:26500].max(), d[12000:23900].max() * 2.0, "click on a change inside the crossfade")
        # the deferred change landed: at 300 Hz into 500 Hz, band pass keeps ~0.80, high pass ~0.34, low pass ~0.94
        g = np.sqrt(np.mean(c[-4800:, 0].astype(np.float64) ** 2)) / (0.3 / math.sqrt(2.0))
        self.assertAlmostEqual(g, 0.80, delta=0.05, msg=f"gain {g:.3f}: the second change did not land as band pass")

    def test_nan_or_inf_input_recovers(self):
        t = np.arange(4800, dtype=np.float64) / self.SR
        s = (0.3 * np.sin(2.0 * math.pi * 300.0 * t)).astype(np.float32)
        x = np.stack([s, s], 1)
        for bad_v in (np.nan, np.inf):
            for slope in (0, 1):
                p = self.plug(freq=500.0, q=2.0, slope=slope, env_amount=2.0, drive=6.0)
                bad = x[:512].copy()
                bad[100, 0] = bad_v
                p.process(bad)
                y = p.process(np.concatenate([x] * 10))
                self.assertTrue(np.all(np.isfinite(y[-4800:])), f"stuck after {bad_v} input, slope {slope}")

    def test_lfo_sync_follows_host_bpm(self):
        # time:Position with time:beatsPerMinute on the atom port, as the engine sends it
        sr, blk = self.SR, 512
        uris = {}
        mapf_t = C.CFUNCTYPE(C.c_uint32, C.c_void_p, C.c_char_p)

        def umap(_h, u):
            return uris.setdefault(u.decode(), len(uris) + 1)

        class Map(C.Structure):
            _fields_ = [("handle", C.c_void_p), ("map", mapf_t)]

        class Feat(C.Structure):
            _fields_ = [("URI", C.c_char_p), ("data", C.c_void_p)]

        mapf = mapf_t(umap)
        m = Map(None, mapf)
        f = Feat(b"http://lv2plug.in/ns/ext/urid#map", C.cast(C.pointer(m), C.c_void_p))
        feats = (C.POINTER(Feat) * 2)(C.pointer(f), None)
        lib = C.CDLL(str(lv2host.binary("hx-filter")))
        lib.lv2_descriptor.restype = C.POINTER(lv2host._Descriptor)
        d = lib.lv2_descriptor(0).contents
        h = d.instantiate(C.pointer(d), sr, b"", C.cast(feats, C.POINTER(C.c_void_p)))
        self.assertTrue(h)
        idx, dflt = lv2host.ports("hx-filter"), lv2host.defaults("hx-filter")
        ctl = {}
        for sym, i in idx.items():
            if sym not in ("in_l", "in_r", "out_l", "out_r", "bpm_in"):
                ctl[sym] = (C.c_float * 1)(dflt.get(sym, 0.0))
                d.connect_port(h, i, C.cast(ctl[sym], C.c_void_p))
        for k, v in dict(freq=1000.0, lfo_amount=2.0, lfo_sync=1, lfo_div=4).items():
            ctl[k][0] = v
        seq = (C.c_uint8 * 1024)()
        U = lambda u: umap(None, u.encode())
        AT, TM = "http://lv2plug.in/ns/ext/atom#", "http://lv2plug.in/ns/ext/time#"

        def write_seq(bpm):
            ev = b""
            if bpm:
                val = struct.pack("<IIf", 4, U(AT + "Float"), bpm) + b"\0" * 4
                obody = struct.pack("<II", 0, U(TM + "Position")) + struct.pack("<II", U(TM + "beatsPerMinute"), 0) + val
                ev = struct.pack("<qII", 0, len(obody) - 4, U(AT + "Object")) + obody
            data = struct.pack("<IIII", 8 + len(ev), U(AT + "Sequence"), 0, 0) + ev
            C.memmove(seq, data, len(data))

        d.connect_port(h, idx["bpm_in"], C.cast(seq, C.c_void_p))
        bufs = {sym: np.zeros(blk, np.float32) for sym in ("in_l", "in_r", "out_l", "out_r")}
        for sym, b in bufs.items():
            d.connect_port(h, idx[sym], b.ctypes.data_as(C.c_void_p))
        d.activate(h)
        n = sr * 4
        x = (0.2 * np.sin(2.0 * math.pi * 2000.0 * np.arange(n) / sr)).astype(np.float32)
        for bpm in (90.0, 140.0):
            y = np.zeros(n)
            for b, st in enumerate(range(0, n, blk)):
                write_seq(bpm if b == 0 else None)
                bufs["in_l"][:] = x[st:st + blk]
                bufs["in_r"][:] = x[st:st + blk]
                d.run(h, blk)
                y[st:st + blk] = bufs["out_l"]
            w = 64
            env = np.sqrt(np.mean(y.reshape(-1, w) ** 2, axis=1))
            env -= env.mean()
            ac = np.correlate(env, env, "full")[len(env) - 1:]
            lo, hi = int(0.15 * sr / w), int(1.5 * sr / w)
            period = (lo + int(np.argmax(ac[lo:hi]))) * w / sr
            self.assertAlmostEqual(period, 60.0 / bpm, delta=blk / sr, msg=f"synced 1/4 at {bpm} BPM")
        d.cleanup(h)

    def test_mix_zero_is_bit_exact(self):
        x = noise(self.SR)
        y = self.plug(mode=0, slope=1, freq=300.0, q=5.0, drive=18.0, mix=0.0).process(x)
        np.testing.assert_array_equal(y, x)

    def test_finite_extreme_q_and_drive_all_rates(self):
        for sr in (44100, 48000, 96000):
            x = noise(sr // 2) * 5.0
            for mode in (0, 1, 2, 3):
                for slope in (0, 1):
                    p = self.plug(sr=sr, mode=mode, slope=slope, freq=1000.0, q=10.0, drive=24.0,
                                  lfo_amount=3.0, lfo_rate=10.0)
                    y = p.process(x)
                    self.assertTrue(np.all(np.isfinite(y)), f"Non-finite output at sr={sr}, mode={mode}, slope={slope}")

    def test_cpu_under_one_percent(self):
        x = noise(self.SR * 20)
        p = self.plug(mode=0, slope=1, freq=1000.0, q=2.0, drive=12.0,
                      lfo_amount=1.5, lfo_rate=2.0, lfo_phase=90.0, env_amount=1.0)
        t0 = time.process_time()
        p.process(x, block=1024)
        el = time.process_time() - t0
        pct = el / 20.0 * 100.0
        print(f"\n  Filter: {pct:.3f} % of one core at 48 kHz stereo (incl. Python host)")
        self.assertLess(pct, 1.0, f"CPU {pct:.3f} % >= 1.0 %")


if __name__ == "__main__":
    unittest.main(verbosity=2)
