#!/usr/bin/env python3
"""Offline tests for Hypnomix Reverb (libs/plugins/hx-reverb.lv2).

Runs the plug-in binary through lv2host.py (ctypes) on impulses and noise to verify:
- Schroeder T30 RT60 within 15% of Decay Time at 1, 3 and 8 s
- First wet energy arrives at the pre-delay within 1 ms
- Low cut 300 Hz gives -3 dB near 300 Hz on the wet spectrum
- High damping makes high-band RT60 shorter than mid-band RT60
- Freeze holds energy for 10 s without growth
- Stereo Width 0 gives mono wet
- Dry/Wet 0 is the input bit for bit
- Stability at 30 s decay for 60 s of noise at 44.1, 48 and 96 kHz
- CPU time bound
"""
import math
import sys
import time
import unittest
from pathlib import Path

import numpy as np
from scipy.signal import butter, sosfilt

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lv2host  # noqa: E402


def schroeder_t30(ir, sr):
    """Estimate RT60 from an impulse response via Schroeder backward integration (T30: -5 to -35 dB)."""
    if ir.ndim == 2:
        e = np.sum(ir.astype(np.float64) ** 2, axis=1)
    else:
        e = ir.astype(np.float64) ** 2
    edc = np.cumsum(e[::-1])[::-1]
    edc_max = edc[0]
    if edc_max <= 0.0:
        return 0.0
    edc_db = 10.0 * np.log10(np.maximum(edc / edc_max, 1e-20))
    idx = np.where((edc_db <= -5.0) & (edc_db >= -35.0))[0]
    if len(idx) < 10:
        return 0.0
    t = idx / float(sr)
    slope, _ = np.polyfit(t, edc_db[idx], 1)
    if slope >= 0.0:
        return float("inf")
    return -60.0 / slope


class TestHxReverb(unittest.TestCase):
    def test_rt60_mid_band(self):
        sr = 48000
        for decay in (1.0, 3.0, 8.0):
            p = lv2host.Plugin("hx-reverb", sr)
            p.set("mix", 100.0)
            p.set("predelay", 0.0)
            p.set("decay", decay)
            p.set("high_damp_ratio", 1.0)
            p.set("low_damp_ratio", 1.0)
            p.set("er_level", 0.0)
            n = int((decay * 1.5 + 0.5) * sr)
            x = np.zeros((n, 2), np.float32)
            x[0, :] = 1.0
            y = p.process(x)
            p.close()
            # Measure mid band (500-2000 Hz)
            sos = butter(4, [500.0, 2000.0], btype="bandpass", fs=sr, output="sos")
            ym = sosfilt(sos, y, axis=0)
            rt60 = schroeder_t30(ym, sr)
            err = abs(rt60 - decay) / decay
            self.assertLess(err, 0.15, f"decay={decay}s measured RT60={rt60:.3f}s (err={err*100:.1f}%)")

    def test_predelay_arrival(self):
        sr = 48000
        for pd_ms in (0.0, 25.0, 120.0):
            p = lv2host.Plugin("hx-reverb", sr)
            p.set("mix", 100.0)
            p.set("predelay", pd_ms)
            p.set("er_level", 50.0)
            n = int(0.3 * sr)
            x = np.zeros((n, 2), np.float32)
            x[0, :] = 1.0
            y = p.process(x)
            p.close()
            mag = np.max(np.abs(y), axis=1)
            nz = np.where(mag > 1e-4)[0]
            self.assertGreater(len(nz), 0, f"no wet energy for predelay={pd_ms}ms")
            first_ms = nz[0] * 1000.0 / sr
            self.assertAlmostEqual(first_ms, pd_ms, delta=1.0,
                                   msg=f"predelay={pd_ms}ms first energy at {first_ms:.3f}ms")

    def test_low_cut_300hz(self):
        sr = 48000
        n = int(3.0 * sr)
        x = np.zeros((n, 2), np.float32)
        x[0, :] = 1.0

        p_ref = lv2host.Plugin("hx-reverb", sr)
        p_ref.set("mix", 100.0)
        p_ref.set("low_cut", 20.0)
        p_ref.set("high_damp_ratio", 1.0)
        y_ref = p_ref.process(x)
        p_ref.close()

        p_cut = lv2host.Plugin("hx-reverb", sr)
        p_cut.set("mix", 100.0)
        p_cut.set("low_cut", 300.0)
        p_cut.set("high_damp_ratio", 1.0)
        y_cut = p_cut.process(x)
        p_cut.close()

        freqs = np.fft.rfftfreq(n, 1.0 / sr)
        s_ref = np.sum(np.abs(np.fft.rfft(y_ref, axis=0)) ** 2, axis=1)
        s_cut = np.sum(np.abs(np.fft.rfft(y_cut, axis=0)) ** 2, axis=1)

        # Average power ratio in a narrow band around 300 Hz vs passband (1-2 kHz)
        b300 = (freqs >= 270.0) & (freqs <= 330.0)
        bmid = (freqs >= 1000.0) & (freqs <= 2000.0)
        db_300 = 10.0 * math.log10(np.sum(s_cut[b300]) / max(np.sum(s_ref[b300]), 1e-30))
        db_mid = 10.0 * math.log10(np.sum(s_cut[bmid]) / max(np.sum(s_ref[bmid]), 1e-30))
        rel = db_300 - db_mid
        self.assertAlmostEqual(rel, -3.0, delta=1.2,
                               msg=f"low_cut 300 Hz relative gain at 300 Hz = {rel:.2f} dB")

    def test_high_damping(self):
        sr = 48000
        decay = 4.0
        p = lv2host.Plugin("hx-reverb", sr)
        p.set("mix", 100.0)
        p.set("predelay", 0.0)
        p.set("decay", decay)
        p.set("high_damp_freq", 3000.0)
        p.set("high_damp_ratio", 0.25)
        p.set("er_level", 0.0)
        n = int(6.0 * sr)
        x = np.zeros((n, 2), np.float32)
        x[0, :] = 1.0
        y = p.process(x)
        p.close()

        sos_mid = butter(4, [400.0, 1200.0], btype="bandpass", fs=sr, output="sos")
        sos_hi = butter(4, [6000.0, 14000.0], btype="bandpass", fs=sr, output="sos")
        rt_mid = schroeder_t30(sosfilt(sos_mid, y, axis=0), sr)
        rt_hi = schroeder_t30(sosfilt(sos_hi, y, axis=0), sr)
        self.assertLess(rt_hi, rt_mid * 0.6,
                        f"expected high-band RT60 ({rt_hi:.2f}s) much shorter than mid ({rt_mid:.2f}s)")

    def test_freeze_holds_energy(self):
        sr = 48000
        p = lv2host.Plugin("hx-reverb", sr)
        p.set("mix", 100.0)
        p.set("decay", 2.0)
        p.set("er_level", 0.0)

        # Excite with a short burst of noise (0.25 s)
        rng = np.random.default_rng(42)
        burst = (rng.standard_normal((int(0.25 * sr), 2)) * 0.2).astype(np.float32)
        p.process(burst)

        # Turn Freeze on and run 10 seconds of silence
        p.set("freeze", 1.0)
        silence = np.zeros((10 * sr, 2), np.float32)
        y = p.process(silence)
        p.close()

        self.assertTrue(np.all(np.isfinite(y)), "non-finite samples during Freeze")
        rms_start = float(np.sqrt(np.mean(y[sr:2 * sr] ** 2)))
        rms_end = float(np.sqrt(np.mean(y[9 * sr:10 * sr] ** 2)))
        self.assertGreater(rms_start, 1e-3, "Freeze had no energy")
        # Energy held without growth (and without significant decay)
        self.assertLessEqual(rms_end, rms_start * 1.05,
                             f"Freeze grew: start={rms_start:.5f} end={rms_end:.5f}")
        self.assertGreaterEqual(rms_end, rms_start * 0.85,
                                f"Freeze decayed too much: start={rms_start:.5f} end={rms_end:.5f}")

    def test_width_zero_mono_wet(self):
        sr = 48000
        p = lv2host.Plugin("hx-reverb", sr)
        p.set("mix", 100.0)
        p.set("width", 0.0)
        rng = np.random.default_rng(7)
        x = (rng.standard_normal((sr, 2)) * 0.2).astype(np.float32)
        y = p.process(x)
        p.close()
        diff = float(np.max(np.abs(y[:, 0] - y[:, 1])))
        self.assertLess(diff, 1e-6, f"width=0 wet L-R max diff={diff}")

    def test_dry_wet_zero_bit_exact(self):
        sr = 48000
        p = lv2host.Plugin("hx-reverb", sr)
        p.set("mix", 0.0)
        rng = np.random.default_rng(99)
        x = (rng.standard_normal((sr // 2, 2)) * 0.5).astype(np.float32)
        y = p.process(x)
        p.close()
        self.assertTrue(np.array_equal(x, y), "Dry/Wet 0% was not bit-for-bit identical to input")

    def test_stability_30s_decay_60s_noise(self):
        rng = np.random.default_rng(123)
        for sr in (44100, 48000, 96000):
            p = lv2host.Plugin("hx-reverb", sr)
            p.set("mix", 100.0)
            p.set("decay", 30.0)
            p.set("high_damp_ratio", 0.5)
            # Process 60 s in 5 s chunks to keep peak memory small
            chunk = int(5 * sr)
            max_abs = 0.0
            for _ in range(12):
                x = (rng.standard_normal((chunk, 2)) * 0.1).astype(np.float32)
                y = p.process(x)
                self.assertTrue(np.all(np.isfinite(y)), f"non-finite output at {sr} Hz")
                m = float(np.max(np.abs(y)))
                if m > max_abs:
                    max_abs = m
            p.close()
            self.assertLess(max_abs, 50.0, f"unstable blow-up at {sr} Hz: max={max_abs}")

    def test_parameter_jumps_do_not_click(self):
        """A sudden Size, Decay, damping or Freeze move on a ringing tail glides instead of stepping (no click:
        no broadband burst above 6 kHz on a 200 Hz tail)."""
        sr = 48000
        t = np.arange(4 * sr) / sr
        x = np.stack([0.3 * np.sin(2 * np.pi * 200 * t)] * 2, 1).astype(np.float32)
        x[2 * sr:] = 0.0
        hp = butter(6, 6000.0, btype="highpass", fs=sr, output="sos")
        for sym, a, b in (("size", 1.0, 2.0), ("size", 2.0, 0.25), ("decay", 2.0, 30.0),
                          ("high_damp_ratio", 0.5, 0.1), ("freeze", 0.0, 1.0)):
            p = lv2host.Plugin("hx-reverb", sr)
            p.set("mix", 100.0)
            p.set("high_cut", 4000.0)
            p.set("high_damp_freq", 2000.0)
            p.set(sym, a)

            def jump(i, st, p=p, sym=sym, b=b):
                if st >= int(2.5 * sr):
                    p.set(sym, b)
            y = p.process(x, on_block=jump)
            p.close()
            h = sosfilt(hp, y[:, 0].astype(np.float64))
            peak = float(np.max(np.abs(h[int(2.5 * sr) - 256:int(2.5 * sr) + 4096])))
            self.assertLess(peak, 5e-4, f"{sym} {a} -> {b} clicked: HF peak {peak:.2e}")

    def test_nan_control_values_do_not_poison(self):
        """A NaN control value is treated as the control's minimum; the output stays finite and recovers."""
        sr = 48000
        rng = np.random.default_rng(3)
        x = (rng.standard_normal((sr // 2, 2)) * 0.1).astype(np.float32)
        defaults = lv2host.defaults("hx-reverb")
        for sym in ("decay", "mix", "size", "predelay", "width", "low_cut", "high_cut", "er_level"):
            p = lv2host.Plugin("hx-reverb", sr)
            p.set("mix", 50.0)
            p.set(sym, float("nan"))
            y = p.process(x)
            p.set(sym, defaults[sym])
            y2 = p.process(x)
            p.close()
            self.assertTrue(np.all(np.isfinite(y)) and np.all(np.isfinite(y2)), f"NaN {sym} gave non-finite output")

    def test_cpu_bound(self):
        sr = 48000
        dur_s = 10.0
        n = int(dur_s * sr)
        rng = np.random.default_rng(5)
        x = (rng.standard_normal((n, 2)) * 0.1).astype(np.float32)
        p = lv2host.Plugin("hx-reverb", sr)
        p.set("mix", 50.0)
        p.set("decay", 4.0)
        t0 = time.perf_counter()
        p.process(x, block=512)
        elapsed = time.perf_counter() - t0
        p.close()
        # Must run much faster than real-time (< 15% of 10 s = 1.5 s)
        self.assertLess(elapsed, 1.5, f"CPU too slow: {elapsed:.3f}s for {dur_s}s audio")


if __name__ == "__main__":
    unittest.main(verbosity=2)
