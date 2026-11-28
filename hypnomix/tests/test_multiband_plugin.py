#!/usr/bin/env python3
"""Offline tests for HypnoMix Multiband LV2 (libs/plugins/hx-multiband.lv2).

Runs the real plug-in binary through lv2host.py (ctypes, same run() calls as the engine).
"""
import math
import sys
import time
import unittest
from pathlib import Path

import numpy as np
from scipy.signal import lfilter

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lv2host  # noqa: E402


def db(x):
    return 20.0 * math.log10(max(float(x), 1e-12))


def rbj_allpass(fc, sr):
    w0 = 2.0 * math.pi * fc / sr
    al = math.sin(w0) / (2.0 * math.sqrt(0.5))
    c = math.cos(w0)
    a0 = 1.0 + al
    return [(1.0 - al) / a0, -2.0 * c / a0, 1.0], [1.0, -2.0 * c / a0, (1.0 - al) / a0]


def sine_stereo(freq, sr, seconds, amp_db=-6.0):
    n = int(round(sr * seconds))
    t = np.arange(n, dtype=np.float64) / sr
    a = 10.0 ** (amp_db / 20.0)
    s = (a * np.sin(2.0 * math.pi * freq * t)).astype(np.float32)
    return np.stack([s, s], axis=1)


def rms_db(x):
    return 10.0 * math.log10(float(np.mean(x.astype(np.float64) ** 2)) + 1e-30)


def peak_db(x):
    return db(np.max(np.abs(x)))


class MultibandTests(unittest.TestCase):
    SR = 48000

    def plug(self, **kw):
        p = lv2host.Plugin("hx-multiband", self.SR)
        for k, v in kw.items():
            p.set(k, v)
        return p

    def test_unity_flat_magnitude_and_allpass_phase(self):
        """All bands at unity: flat magnitude within 0.05 dB (20 Hz-20 kHz) and exact all-pass phase."""
        n = self.SR * 2
        imp = np.zeros((n, 2), dtype=np.float32)
        imp[0, 0] = 1.0
        imp[0, 1] = 1.0

        f1, f2 = 120.0, 2500.0
        y = self.plug(xover_low=f1, xover_high=f2).process(imp)

        # Frequency response of impulse
        H = np.fft.rfft(y[:, 0].astype(np.float64))
        freqs = np.fft.rfftfreq(n, 1.0 / self.SR)
        mask = (freqs >= 20.0) & (freqs <= 20000.0)
        mag_db = 20.0 * np.log10(np.abs(H[mask]) + 1e-30)
        self.assertLess(np.max(np.abs(mag_db)), 0.05, f"max mag error: {np.max(np.abs(mag_db))} dB")

        # Compare time-domain output against analytical cascade AP2(f1) * AP2(f2)
        b1, a1 = rbj_allpass(f1, self.SR)
        b2, a2 = rbj_allpass(f2, self.SR)
        ref = lfilter(b2, a2, lfilter(b1, a1, imp[:, 0].astype(np.float64)))
        err = np.max(np.abs(y[:, 0].astype(np.float64) - ref))
        self.assertLess(err, 1e-5, f"all-pass phase mismatch: max diff {err}")

    def test_crossover_split_minus_6db(self):
        """Band split is -6 dB at each crossover frequency."""
        f1, f2 = 200.0, 3000.0

        # At f1: Low solo and Mid solo should each be ~ -6.02 dB
        x1 = sine_stereo(f1, self.SR, 0.5, amp_db=-6.0)
        in_rms1 = rms_db(x1[self.SR // 4:])

        y_lo = self.plug(xover_low=f1, xover_high=f2, low_solo=1).process(x1)
        y_mid = self.plug(xover_low=f1, xover_high=f2, mid_solo=1).process(x1)
        self.assertAlmostEqual(rms_db(y_lo[self.SR // 4:]) - in_rms1, -6.02, delta=0.25)
        self.assertAlmostEqual(rms_db(y_mid[self.SR // 4:]) - in_rms1, -6.02, delta=0.25)

        # At f2: Mid solo and High solo should each be ~ -6.02 dB
        x2 = sine_stereo(f2, self.SR, 0.5, amp_db=-6.0)
        in_rms2 = rms_db(x2[self.SR // 4:])

        y_mid2 = self.plug(xover_low=f1, xover_high=f2, mid_solo=1).process(x2)
        y_hi2 = self.plug(xover_low=f1, xover_high=f2, high_solo=1).process(x2)
        self.assertAlmostEqual(rms_db(y_mid2[self.SR // 4:]) - in_rms2, -6.02, delta=0.25)
        self.assertAlmostEqual(rms_db(y_hi2[self.SR // 4:]) - in_rms2, -6.02, delta=0.25)

    def test_downward_compression_low_band_leaves_mid_untouched(self):
        """Loud low tone is compressed by expected static curve (within 0.5 dB); mid tone untouched."""
        # Use RMS mode for exact steady-state sine curve
        # Low tone: 60 Hz at -6 dBFS peak -> -9.01 dBFS RMS
        # Above threshold -21 dB, ratio 4:1 -> excess 11.99 dB -> GR = -11.99 * 0.75 = -8.99 dB
        x_low = sine_stereo(60.0, self.SR, 1.0, amp_db=-6.0)
        p = self.plug(
            xover_low=200.0,
            xover_high=3000.0,
            rms_mode=1,
            low_above_thresh=-21.0,
            low_above_ratio=4.0,
            low_attack=5.0,
            low_release=50.0,
        )
        y_low = p.process(x_low)
        steady_in = rms_db(x_low[self.SR // 2:])
        steady_out = rms_db(y_low[self.SR // 2:])
        expected_gr = (-21.0 - steady_in) * (1.0 - 1.0 / 4.0)
        self.assertAlmostEqual(steady_out - steady_in, expected_gr, delta=0.5)
        self.assertAlmostEqual(p.read("low_gr"), expected_gr, delta=0.5)
        self.assertAlmostEqual(p.read("mid_gr"), 0.0, delta=0.1)

        # Mid tone: 1000 Hz at -6 dBFS -> untouched by low band compressor
        x_mid = sine_stereo(1000.0, self.SR, 0.5, amp_db=-6.0)
        p2 = self.plug(
            xover_low=200.0,
            xover_high=3000.0,
            rms_mode=1,
            low_above_thresh=-21.0,
            low_above_ratio=4.0,
        )
        y_mid = p2.process(x_mid)
        self.assertAlmostEqual(rms_db(y_mid[self.SR // 4:]), rms_db(x_mid[self.SR // 4:]), delta=0.1)

    def test_upward_compression_and_expansion(self):
        """Below-threshold ratio > 1 raises a quiet tone; ratio < 1 expands it downward."""
        # Quiet mid tone: 1 kHz at -46 dBFS peak (-49.01 dBFS RMS)
        x = sine_stereo(1000.0, self.SR, 1.0, amp_db=-46.0)
        in_rms = rms_db(x[self.SR // 2:])

        # Upward compression: below_thresh -30 dB, ratio 2:1 -> boost = (-30 - in_rms) * 0.5
        p_up = self.plug(
            rms_mode=1,
            mid_below_thresh=-30.0,
            mid_below_ratio=2.0,
            mid_attack=5.0,
            mid_release=50.0,
        )
        y_up = p_up.process(x)
        expected_boost = (-30.0 - in_rms) * (1.0 - 1.0 / 2.0)
        self.assertGreater(expected_boost, 5.0)
        self.assertAlmostEqual(rms_db(y_up[self.SR // 2:]) - in_rms, expected_boost, delta=0.5)
        self.assertAlmostEqual(p_up.read("mid_gr"), expected_boost, delta=0.5)

        # Downward expansion: below_thresh -30 dB, ratio 0.5 -> cut = (-30 - in_rms) * (1 - 2) < 0
        p_exp = self.plug(
            rms_mode=1,
            mid_below_thresh=-30.0,
            mid_below_ratio=0.5,
            mid_attack=5.0,
            mid_release=50.0,
        )
        y_exp = p_exp.process(x)
        self.assertLess(rms_db(y_exp[self.SR // 2:]) - in_rms, -5.0)

    def test_amount_zero_is_transparent(self):
        """Amount 0 % scales every ratio to 1 (no compression/expansion)."""
        x = sine_stereo(60.0, self.SR, 0.5, amp_db=-3.0)
        p = self.plug(
            amount=0.0,
            low_above_thresh=-30.0,
            low_above_ratio=10.0,
            low_below_thresh=-10.0,
            low_below_ratio=4.0,
        )
        y = p.process(x)
        self.assertAlmostEqual(rms_db(y[self.SR // 4:]), rms_db(x[self.SR // 4:]), delta=0.05)
        self.assertAlmostEqual(p.read("low_gr"), 0.0, delta=0.01)

    def test_solo_isolates_band(self):
        """Solo isolates a single band and attenuates out-of-band tones."""
        x_lo = sine_stereo(50.0, self.SR, 0.5, amp_db=-6.0)
        x_hi = sine_stereo(8000.0, self.SR, 0.5, amp_db=-6.0)
        x = x_lo + x_hi

        y_lo = self.plug(xover_low=200.0, xover_high=2500.0, low_solo=1).process(x)
        y_hi = self.plug(xover_low=200.0, xover_high=2500.0, high_solo=1).process(x)

        # Low solo passes 50 Hz, rejects 8 kHz
        y_lo_only_hi = self.plug(xover_low=200.0, xover_high=2500.0, low_solo=1).process(x_hi)
        self.assertLess(rms_db(y_lo_only_hi[self.SR // 4:]) - rms_db(x_hi[self.SR // 4:]), -40.0)
        self.assertAlmostEqual(rms_db(y_lo[self.SR // 4:]), rms_db(x_lo[self.SR // 4:]), delta=0.2)

        # High solo passes 8 kHz, rejects 50 Hz
        y_hi_only_lo = self.plug(xover_low=200.0, xover_high=2500.0, high_solo=1).process(x_lo)
        self.assertLess(rms_db(y_hi_only_lo[self.SR // 4:]) - rms_db(x_lo[self.SR // 4:]), -40.0)
        self.assertAlmostEqual(rms_db(y_hi[self.SR // 4:]), rms_db(x_hi[self.SR // 4:]), delta=0.2)

    def test_attack_and_release_time_constants(self):
        """Attack and release time constants within 20 %."""
        # Step signal: 0.2s at -40 dB, 0.4s at -4 dB, 0.8s at -40 dB (1 kHz sine, Peak mode)
        s1 = sine_stereo(1000.0, self.SR, 0.2, amp_db=-40.0)
        s2 = sine_stereo(1000.0, self.SR, 0.4, amp_db=-4.0)
        s3 = sine_stereo(1000.0, self.SR, 0.8, amp_db=-40.0)
        x = np.concatenate([s1, s2, s3], axis=0)

        att_ms = 40.0
        rel_ms = 200.0
        p = self.plug(
            rms_mode=0,
            mid_above_thresh=-24.0,
            mid_above_ratio=4.0,
            mid_attack=att_ms,
            mid_release=rel_ms,
        )
        gr_trace = []

        def after(b, st, m):
            gr_trace.append((st + m, p.read("mid_gr")))

        p.process(x, block=64, after_block=after)
        times = np.array([t / self.SR for t, _ in gr_trace])
        grs = np.array([g for _, g in gr_trace])

        # Steady-state GR during loud section (around t = 0.55s)
        steady_gr = float(grs[np.argmin(np.abs(times - 0.55))])
        self.assertLess(steady_gr, -10.0)

        # Attack: time from t=0.2s to reach 63.2% of steady_gr
        target_att = 0.632 * steady_gr
        idx_att = np.where((times >= 0.2) & (grs <= target_att))[0][0]
        meas_att_ms = (times[idx_att] - 0.2) * 1000.0
        self.assertAlmostEqual(meas_att_ms, att_ms, delta=att_ms * 0.20)

        # Release: time from t=0.6s to recover 63.2% back toward 0 (i.e. reach 36.8% of steady_gr)
        target_rel = 0.368 * steady_gr
        idx_rel = np.where((times >= 0.6) & (grs >= target_rel))[0][0]
        meas_rel_ms = (times[idx_rel] - 0.6) * 1000.0
        self.assertAlmostEqual(meas_rel_ms, rel_ms, delta=rel_ms * 0.20)

    def test_no_clicks_on_parameter_moves(self):
        """Moving gains, amount, solo, bypass, enable, and crossovers produces no clicks."""
        x = sine_stereo(440.0, self.SR, 1.0, amp_db=-12.0)
        p = self.plug()

        def move(b, st):
            if b == 10:
                p.set("mid_gain", 6.0)
            elif b == 20:
                p.set("amount", 0.0)
            elif b == 30:
                p.set("mid_solo", 1.0)
            elif b == 40:
                p.set("mid_solo", 0.0)
            elif b == 50:
                p.set("mid_bypass", 1.0)
            elif b == 60:
                p.set("xover_low", 300.0)
                p.set("xover_high", 4000.0)
            elif b == 70:
                p.set("enable", 0.0)

        y = p.process(x, block=512, on_block=move)
        # Max sample-to-sample jump on a 440 Hz sine at -6 dBFS max is ~ 0.5 * 2*pi*440/48000 = 0.029
        diff = np.max(np.abs(np.diff(y[256:, 0])))
        self.assertLess(diff, 0.15, f"click detected: max sample jump {diff}")

    def test_no_ringing_on_big_crossover_moves_any_block_size(self):
        """A wide crossover jump glides inside the block: no overshoot at large or tiny block sizes."""
        for blk in (4, 64, 1024, 4096):
            x = sine_stereo(1000.0, self.SR, 1.5, amp_db=-6.0)
            p = self.plug(xover_low=20.0, xover_high=18000.0)

            def move(b, st, p=p, blk=blk):
                if st <= self.SR // 2 < st + blk:
                    p.set("xover_low", 4000.0)
                    p.set("xover_high", 4400.0)
                if st <= self.SR < st + blk:
                    p.set("xover_low", 20.0)
                    p.set("xover_high", 18000.0)

            y = p.process(x, block=blk, on_block=move)
            self.assertLess(peak_db(y[4096:, 0]) - peak_db(x[:, 0]), 1.0, f"block {blk}: crossover move rings")

    def test_cpu_bound(self):
        """Processes 10 seconds of 48 kHz stereo well under 5 % real-time."""
        x = sine_stereo(440.0, self.SR, 10.0, amp_db=-6.0)
        p = self.plug(
            low_above_thresh=-18.0, low_above_ratio=3.0,
            mid_above_thresh=-18.0, mid_above_ratio=3.0,
            high_above_thresh=-18.0, high_above_ratio=3.0,
        )
        t0 = time.perf_counter()
        p.process(x, block=512)
        dt = time.perf_counter() - t0
        self.assertLess(dt, 0.5, f"too slow: {dt:.3f}s for 10s audio")


if __name__ == "__main__":
    unittest.main(verbosity=2)
