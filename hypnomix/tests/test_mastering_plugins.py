#!/usr/bin/env python3
"""Offline tests of the mastering devices: Hypnomix Utility (hx-utility.lv2) and Hypnomix Limiter (hx-limiter.lv2).

Runs the real plug-in binaries through lv2host.py (ctypes, the same run() calls Ardour makes) on test signals and,
when they are on this Mac, the Hollow stems and the Hollow master. True peak and loudness are measured with
hypnomix's own meter (hypnomix.core.dsp: pyloudnorm, 4x resample_poly true peak).

  /Users/.../hypnomix/.venv/bin/python hypnomix/tests/test_mastering_plugins.py          build/LV2 if built, else cc
  HM_LV2_CC=1 ...                                                                       always compile with cc
  HM_HYPNOMIX=/path/to/hypnomix  the hypnomix checkout to import the meter from (read only)
"""
import math, os, sys, time, unittest
from pathlib import Path

import numpy as np
from scipy.signal import lfilter, resample_poly, butter, sosfilt

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lv2host  # noqa: E402

HYPNOMIX = Path(os.environ.get("HM_HYPNOMIX", "/Users/nicholasbradfield/hypnomix"))
if (HYPNOMIX / "hypnomix" / "core" / "dsp.py").exists():
    sys.path.insert(0, str(HYPNOMIX))
try:
    from hypnomix.core import dsp
except Exception:  # pragma: no cover
    dsp = None

STEMS = Path("/Users/nicholasbradfield/ai-producer/stems/Hollow")
MASTER = Path("/Users/nicholasbradfield/Desktop/Hollow (remix final).wav")


def db(x):
    return 20 * math.log10(max(float(x), 1e-12))


def true_peak(y, sr):
    if dsp:
        return dsp.true_peak(y, sr)
    return db(np.max(np.abs(resample_poly(y, 4, 1, axis=0))))


def tp_interior(y, skip):
    """True peak away from the edges (a hard start/end makes the measuring filter ring)."""
    u = resample_poly(y, 4, 1, axis=0)
    return db(np.max(np.abs(u[4 * skip:-4 * skip])))


def rbj_allpass(fc, sr):
    w0 = 2 * math.pi * fc / sr
    al = math.sin(w0) / (2 * math.sqrt(0.5))
    c = math.cos(w0)
    a0 = 1 + al
    return [(1 - al) / a0, -2 * c / a0, 1.0], [1.0, -2 * c / a0, (1 - al) / a0]


def band_db(x, sr, lo=None, hi=None):
    if lo and hi:
        sos = butter(8, [lo, hi], "bandpass", fs=sr, output="sos")
    elif lo:
        sos = butter(8, lo, "highpass", fs=sr, output="sos")
    else:
        sos = butter(8, hi, "lowpass", fs=sr, output="sos")
    y = sosfilt(sos, x, axis=0)
    return 10 * math.log10(np.mean(y.astype(np.float64) ** 2) + 1e-30)


def load_stems(seconds=None, start=0):
    import soundfile as sf
    out = None
    for n in ("Bass", "Drums", "Other", "Vocals"):
        p = STEMS / f"{n}.wav"
        info = sf.info(str(p))
        fr = int(seconds * info.samplerate) if seconds else -1
        y, sr = sf.read(str(p), always_2d=True, dtype="float32", start=int(start * info.samplerate), frames=fr)
        out = y if out is None else out + y
    return out, sr


def noise(n, seed=1, corr=0.5):
    r = np.random.default_rng(seed)
    a, b = r.standard_normal(n), r.standard_normal(n)
    return np.stack([a, corr * a + math.sqrt(1 - corr * corr) * b], 1).astype(np.float32) * 0.1


# ====================================================================== Utility
class Utility(unittest.TestCase):
    SR = 48000

    def plug(self, **kw):
        p = lv2host.Plugin("hx-utility", self.SR)
        for k, v in kw.items():
            p.set(k, v)
        return p

    def test_default_is_transparent(self):
        x = noise(self.SR)
        y = self.plug().process(x)
        self.assertLess(np.max(np.abs(y - x)), 1e-6)

    def test_width_zero_is_exact_mono(self):
        x = noise(self.SR * 2)
        y = self.plug(width=0).process(x)
        np.testing.assert_array_equal(y[:, 0], y[:, 1])          # from the very first sample (snapped at start)
        np.testing.assert_allclose(y[:, 0], 0.5 * (x[:, 0] + x[:, 1]), atol=1e-7)

    def test_mono_switch_and_width_automation_settle_exact(self):
        x = noise(self.SR * 2)
        p = self.plug()
        y = p.process(x, on_block=lambda b, st: p.set("mono", 1 if st >= self.SR // 2 else 0))
        tail = y[self.SR:]
        np.testing.assert_array_equal(tail[:, 0], tail[:, 1])

    def test_width_200_doubles_side(self):
        x = noise(self.SR)
        y = self.plug(width=200).process(x).astype(np.float64)
        s_in, s_out = x[:, 0] - x[:, 1], y[:, 0] - y[:, 1]
        m_in, m_out = x[:, 0] + x[:, 1], y[:, 0] + y[:, 1]
        np.testing.assert_allclose(s_out, 2 * s_in, atol=1e-6)
        np.testing.assert_allclose(m_out, m_in, atol=1e-6)

    def test_bass_mono_on_stems_keeps_highs_untouched(self):
        if not STEMS.exists():
            self.skipTest("no Hollow stems")
        x, sr = load_stems(30, 60)
        p = lv2host.Plugin("hx-utility", sr)
        p.set("bassmono", 1)
        p.set("bassfreq", 120)
        y = p.process(x).astype(np.float64)
        side_in, side_out = 0.5 * (x[:, 0] - x[:, 1]), 0.5 * (y[:, 0] - y[:, 1])
        # lows: side below 60 Hz removed (LR4: -24 dB/oct, -6 dB at the crossover)
        drop = band_db(side_in, sr, hi=60) - band_db(side_out, sr, hi=60)
        self.assertGreater(drop, 20, f"side below 60 Hz only down {drop:.1f} dB")
        # highs: output == the shared all-pass of the input, up to the (tiny) low-pass leakage
        b, a = rbj_allpass(120, sr)
        ref = lfilter(b, a, x.astype(np.float64), axis=0)
        err = band_db(y - ref, sr, lo=1000)
        sig = band_db(ref, sr, lo=1000)
        self.assertLess(err - sig, -60, f"highs changed: error {err - sig:.1f} dB under the signal")
        for ch in (0, 1):                               # magnitude above 1 kHz per channel: within 0.01 dB
            self.assertAlmostEqual(band_db(y[:, ch], sr, lo=1000), band_db(x[:, ch], sr, lo=1000), delta=0.01)
        # stereo image of the highs: side/mid ratio above 1 kHz unchanged
        mid_in, mid_out = 0.5 * (x[:, 0] + x[:, 1]), 0.5 * (y[:, 0] + y[:, 1])
        r_in = band_db(side_in, sr, lo=1000) - band_db(mid_in, sr, lo=1000)
        r_out = band_db(side_out, sr, lo=1000) - band_db(mid_out, sr, lo=1000)
        self.assertAlmostEqual(r_in, r_out, delta=0.01)

    def test_bass_mono_crossover_moves(self):
        sr = self.SR
        t = np.arange(sr * 2) / sr
        side = np.sin(2 * math.pi * 60 * t) * 0.3
        x = np.stack([side, -side], 1).astype(np.float32)            # pure side at 60 Hz
        lv = {}
        for fc in (40, 120, 300):
            y = self.plug(bassmono=1, bassfreq=fc).process(x)
            lv[fc] = db(np.sqrt(np.mean(y[sr:, 0] ** 2)) / np.sqrt(np.mean(x[sr:, 0] ** 2)))
        self.assertGreater(lv[40], -3)       # 60 Hz is above a 40 Hz crossover: mostly kept
        self.assertLess(lv[120], -10)
        self.assertLess(lv[300], -30)

    def test_polarity_gain_balance_mute(self):
        x = noise(self.SR)
        y = self.plug(phase_l=1).process(x)
        np.testing.assert_allclose(y[:, 0], -x[:, 0], atol=1e-6)
        np.testing.assert_allclose(y[:, 1], x[:, 1], atol=1e-6)
        y = self.plug(gain=-6).process(x)
        np.testing.assert_allclose(y, x * 10 ** (-6 / 20), atol=1e-6)
        y = self.plug(balance=50).process(x)
        np.testing.assert_allclose(y[:, 0], x[:, 0] * 0.5, atol=1e-6)
        np.testing.assert_allclose(y[:, 1], x[:, 1], atol=1e-6)
        y = self.plug(mute=1).process(x)
        self.assertEqual(float(np.max(np.abs(y))), 0.0)

    def test_dc_filter(self):
        x = noise(self.SR * 3) + np.float32(0.2)
        y = self.plug(dc=1).process(x)
        self.assertLess(abs(float(np.mean(y[self.SR * 2:]))), 1e-3)
        self.assertGreater(abs(float(np.mean(self.plug().process(x)[self.SR * 2:]))), 0.19)

    def test_no_zipper_on_jumps(self):
        """Gain -30 -> +10 dB, width 0 -> 200, bass mono and polarity switched mid-signal: no step in the output."""
        sr = self.SR
        t = np.arange(sr * 2) / sr
        x = np.stack([np.sin(2 * math.pi * 220 * t), np.sin(2 * math.pi * 330 * t)], 1).astype(np.float32) * 0.1
        p = self.plug(gain=-30, width=0)

        def flip(b, st):
            if st >= sr // 2:
                p.set("gain", 10); p.set("width", 200); p.set("bassmono", 1); p.set("phase_r", 1); p.set("dc", 1)
        y = p.process(x, block=64, on_block=flip)
        step = np.max(np.abs(np.diff(y, axis=0)))
        # the steepest a 330 Hz sine at the final level (+10 dB, width 200 % -> up to ~0.95 peak) can move per sample
        bound = 2 * math.pi * 330 / sr * 0.95 * 1.25
        self.assertLess(step, bound, f"step {step:.4f} > {bound:.4f}")

    def test_cpu(self):
        x = noise(self.SR * 20)
        p = self.plug(bassmono=1, width=120, dc=1)
        t0 = time.perf_counter(); p.process(x, block=1024); el = time.perf_counter() - t0
        print(f"\n  Utility: {el / 20 * 100:.3f} % of one core at 48 kHz stereo (incl. the Python host)")
        self.assertLess(el / 20, 0.02)


# ====================================================================== Limiter
class Limiter(unittest.TestCase):

    def plug(self, sr, **kw):
        p = lv2host.Plugin("hx-limiter", sr)
        for k, v in kw.items():
            p.set(k, v)
        return p

    def test_latency_reported(self):
        for sr, la in ((44100, 1.5), (48000, 3.0), (96000, 1.5)):
            p = self.plug(sr, lookahead=la)
            p.process(np.zeros((256, 2), np.float32))
            self.assertEqual(p.read("latency"), 10 + round(la * 1e-3 * sr) - 1)

    def test_latency_matches_output_delay_when_not_limiting(self):
        sr = 48000
        x = noise(sr, corr=0.2) * np.float32(0.5)
        p = self.plug(sr, ceiling=0)
        y = p.process(x)
        d = int(p.read("latency"))
        np.testing.assert_allclose(y[d:], x[:-d], atol=1e-6)

    def test_holds_true_peak_on_hard_sines(self):
        sr = 44100
        t = np.arange(sr * 2) / sr
        for f, ph in ((sr / 4, math.pi / 4), (sr / 6, 0.3), (15000, 0.1), (19000, 0.7), (1000, 0.0)):
            x = np.stack([np.sin(2 * math.pi * f * t + ph)] * 2, 1).astype(np.float32) * np.float32(0.99)
            for g in (0, 12):
                y = self.plug(sr, gain=g, ceiling=-1).process(x)
                got = tp_interior(y, sr // 4)
                self.assertLessEqual(got, -1.0 + 0.1, f"{f:.0f} Hz +{g} dB: {got:.3f} dBTP")

    def test_holds_true_peak_on_transients(self):
        sr = 48000
        r = np.random.default_rng(7)
        x = np.zeros((sr * 3, 2), np.float32)
        for k in range(0, len(x) - 64, 997):                      # clicks, alternating signs, both channels
            x[k] = (r.uniform(0.5, 1.0), -r.uniform(0.5, 1.0))
            x[k + 1] = -x[k]
        x += noise(len(x), seed=3) * np.float32(2.0)
        for la in (0.5, 1.5, 5.0):
            y = self.plug(sr, gain=12, ceiling=-1, lookahead=la, release=20).process(x)
            self.assertLessEqual(true_peak(y, sr), -1.0 + 0.1)
            self.assertLessEqual(db(np.max(np.abs(y))), -1.0)

    def test_sample_peak_mode_still_holds_samples(self):
        sr = 44100
        t = np.arange(sr) / sr
        x = np.stack([np.sin(2 * math.pi * sr / 4 * t + math.pi / 4)] * 2, 1).astype(np.float32)
        y = self.plug(sr, gain=6, truepeak=0).process(x)
        self.assertLessEqual(db(np.max(np.abs(y))), -1.0)
        self.assertGreater(tp_interior(y, sr // 4), 0.5)          # inter-sample overs: why true peak is the default

    def test_block_size_does_not_matter(self):
        sr = 48000
        x = noise(sr * 2, seed=5) * np.float32(4)
        a = self.plug(sr, gain=3).process(x, block=1)
        b = self.plug(sr, gain=3).process(x, block=1024)
        np.testing.assert_array_equal(a, b)

    def test_hollow_master_true_peak_and_loudness(self):
        if not MASTER.exists() or dsp is None:
            self.skipTest("no Hollow master or hypnomix meter")
        import soundfile as sf
        y, sr = sf.read(str(MASTER), always_2d=True, dtype="float32")
        for g, ceil in ((4, -1.0), (8, -1.0), (4, -2.0)):
            p = self.plug(sr, gain=g, ceiling=ceil)
            t0 = time.perf_counter(); o = p.process(y, block=1024); el = time.perf_counter() - t0
            tp, lu = dsp.true_peak(o, sr), dsp.lufs(o, sr)
            print(f"\n  Hollow (remix final) +{g} dB into {ceil} dBTP: {dsp.lufs(y, sr):.1f} -> {lu:.1f} LUFS, "
                  f"{tp:+.3f} dBTP ({len(y) / sr / el:.0f}x real time incl. the Python host)")
            self.assertLessEqual(tp, ceil + 0.1)
            self.assertGreater(lu, dsp.lufs(y, sr) + 0.5)

    def test_hollow_stems_mix(self):
        if not STEMS.exists() or dsp is None:
            self.skipTest("no Hollow stems or hypnomix meter")
        x, sr = load_stems()
        o = self.plug(sr, gain=6, ceiling=-1).process(x, block=1024)
        tp = dsp.true_peak(o, sr)
        print(f"\n  Hollow stems summed, +6 dB into -1 dBTP: {dsp.true_peak(x, sr) + 6:+.2f} -> {tp:+.3f} dBTP, "
              f"{dsp.lufs(o, sr):.1f} LUFS")
        self.assertLessEqual(tp, -1.0 + 0.1)

    def test_parameter_moves_never_overshoot(self):
        """Ceiling, gain, lookahead and release moved while limiting hard: the ceiling still holds (vs the lowest)."""
        sr = 48000
        x = noise(sr * 4, seed=9) * np.float32(5)
        p = self.plug(sr, gain=0, ceiling=-1)
        moves = {0: dict(), 1: dict(gain=10, release=300), 2: dict(lookahead=4.0), 3: dict(ceiling=-0.5, release=10)}

        def mv(b, st):
            for k, v in moves.get(st // sr, {}).items():
                p.set(k, v)
        y = p.process(x, block=256, on_block=mv)
        self.assertLessEqual(true_peak(y, sr), -0.5 + 0.1)

    def test_lookahead_change_keeps_the_ceiling(self):
        """A peak already inside the look-ahead when Lookahead changes (longer or shorter) is still limited."""
        sr, B = 48000, 512
        at = B * 20
        for la0, la1 in ((1.5, 10.0), (10.0, 0.5), (1.5, 3.0), (5.0, 1.5)):
            worst = -99.0
            for off in range(1, 600, 7):
                x = np.full((sr // 2, 2), 0.01, np.float32)
                x[at - off] = (1.0, 1.0)
                p = self.plug(sr, ceiling=-6, lookahead=la0)
                y = p.process(x, block=B, on_block=lambda b, st: p.set("lookahead", la1) if st == at else None)
                worst = max(worst, db(np.max(np.abs(y))))
            self.assertLessEqual(worst, -6.0 + 0.01, f"lookahead {la0} -> {la1}: {worst:.2f} dBFS")


if __name__ == "__main__":
    unittest.main(verbosity=2)
