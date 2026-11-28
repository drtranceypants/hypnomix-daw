#!/usr/bin/env python3
"""Offline tests (and optional engine smoke) for HypnoMix De-esser (hx-deess.lv2).

Runs the real LV2 binary through lv2host.py on synthetic signals (1 kHz tone + 7 kHz noise bursts):
  python3 hypnomix/tests/test_deess_plugin.py
  HM_LV2_CC=1 python3 hypnomix/tests/test_deess_plugin.py
  python3 hypnomix/tests/test_deess_plugin.py --engine hypnomix/engine/engine-dev --port 5102
"""
import argparse, math, os, shutil, sys, tempfile, time, unittest
from pathlib import Path

import numpy as np
from scipy.signal import butter, sosfilt

HERE = Path(__file__).resolve().parent
TOP = HERE.parents[1]
sys.path.insert(0, str(HERE))
import lv2host  # noqa: E402


def band_db(x, sr, lo=None, hi=None):
    if lo and hi:
        sos = butter(8, [lo, hi], "bandpass", fs=sr, output="sos")
    elif lo:
        sos = butter(8, lo, "highpass", fs=sr, output="sos")
    else:
        sos = butter(8, hi, "lowpass", fs=sr, output="sos")
    y = sosfilt(sos, x, axis=0)
    return 10.0 * math.log10(np.mean(y.astype(np.float64) ** 2) + 1e-30)


def make_test_signal(sr=48000, seconds=2.0, seed=7):
    """1 kHz tone (-18 dBFS) plus short 7 kHz band-passed noise bursts (-6 dBFS)."""
    n = int(sr * seconds)
    t = np.arange(n, dtype=np.float64) / sr
    tone = 0.125 * np.sin(2.0 * math.pi * 1000.0 * t)
    rng = np.random.default_rng(seed)
    raw = rng.standard_normal(n)
    sos = butter(6, [6000.0, 8500.0], "bandpass", fs=sr, output="sos")
    sib = sosfilt(sos, raw)
    sib /= max(float(np.sqrt(np.mean(sib ** 2))), 1e-12)
    sib *= 0.35

    env = np.zeros(n, dtype=np.float64)
    bursts = [(a_s, b_s) for a_s, b_s in ((0.3, 0.55), (0.9, 1.15), (1.5, 1.75)) if b_s <= seconds]
    ramp = int(0.005 * sr)
    for a_s, b_s in bursts:
        a, b = int(a_s * sr), int(b_s * sr)
        env[a:b] = 1.0
        env[a:a + ramp] = np.linspace(0.0, 1.0, ramp)
        env[b - ramp:b] = np.linspace(1.0, 0.0, ramp)

    mono = (tone + env * sib).astype(np.float32)
    return np.stack([mono, mono], axis=1), bursts


class Deesser(unittest.TestCase):
    SR = 48000

    def plug(self, sr=None, **kw):
        p = lv2host.Plugin("hx-deess", sr or self.SR)
        for k, v in kw.items():
            p.set(k, v)
        return p

    def test_bypass_and_below_threshold_bit_exact(self):
        x, _ = make_test_signal(self.SR, 1.0)
        y_off = self.plug(enable=0).process(x)
        np.testing.assert_array_equal(y_off, x)

        y_quiet = self.plug(threshold=0.0).process(x * 0.05)
        np.testing.assert_array_equal(y_quiet, x * 0.05)

    def test_split_band_reduces_sibilance_keeps_1khz(self):
        x, bursts = make_test_signal(self.SR, 2.0)
        p = self.plug(freq=6500, threshold=-30, range=8, release=60, wide=0, listen=0)
        gr_log = []
        y = p.process(x, block=256, after_block=lambda b, st, m: gr_log.append((st, p.read("gr"))))

        # Measure during the middle of the second burst (steady state)
        a = int((bursts[1][0] + 0.04) * self.SR)
        b = int((bursts[1][1] - 0.02) * self.SR)
        in_sib = band_db(x[a:b], self.SR, 6000, 9000)
        out_sib = band_db(y[a:b], self.SR, 6000, 9000)
        drop = in_sib - out_sib
        self.assertGreaterEqual(drop, 4.0, f"expected >= 4 dB sibilance drop, got {drop:.2f} dB")
        self.assertLessEqual(drop, 8.5, f"drop {drop:.2f} dB exceeded Range (8) + 0.5 dB")

        # 1 kHz tone moves less than 0.2 dB in split-band mode
        in_1k = band_db(x[a:b], self.SR, 800, 1200)
        out_1k = band_db(y[a:b], self.SR, 800, 1200)
        self.assertLess(abs(in_1k - out_1k), 0.2, f"1 kHz moved by {in_1k - out_1k:.3f} dB")

        # Gain Reduction meter reads within 1 dB of measured band drop
        burst_gr = [g for st, g in gr_log if a <= st < b]
        med_gr = float(np.median(burst_gr))
        self.assertLess(abs(med_gr - drop), 1.0, f"GR {med_gr:.2f} dB vs drop {drop:.2f} dB")

    def test_wide_lowers_whole_signal_during_bursts(self):
        x, bursts = make_test_signal(self.SR, 2.0)
        y = self.plug(freq=6500, threshold=-30, range=8, release=60, wide=1).process(x)
        a = int((bursts[1][0] + 0.04) * self.SR)
        b = int((bursts[1][1] - 0.02) * self.SR)
        in_1k = band_db(x[a:b], self.SR, 800, 1200)
        out_1k = band_db(y[a:b], self.SR, 800, 1200)
        self.assertGreater(in_1k - out_1k, 4.0, f"Wide should lower 1 kHz too, got {in_1k - out_1k:.2f} dB")

    def test_listen_isolates_detector_band(self):
        rng = np.random.default_rng(11)
        x = (rng.standard_normal((self.SR * 2, 2)) * 0.1).astype(np.float32)
        y = self.plug(freq=6500, listen=1).process(x)
        tail = y[self.SR // 2:]
        hi_db = band_db(tail, self.SR, 5000, 10000)
        lo_db = band_db(tail, self.SR, hi=2000)
        self.assertGreaterEqual(hi_db - lo_db, 30.0, f"Listen <2kHz only {hi_db - lo_db:.1f} dB below 5-10kHz")

    def test_split_band_extreme_range_keeps_1khz(self):
        x, bursts = make_test_signal(self.SR, 1.0)
        a, b = int(bursts[0][0] * self.SR), int(bursts[0][1] * self.SR)
        in_1k = band_db(x[a:b], self.SR, 800, 1200)
        for freq in (4000, 6500):
            y = self.plug(freq=freq, threshold=-50, range=24, wide=0).process(x)
            out_1k = band_db(y[a:b], self.SR, 800, 1200)
            drop_1k = in_1k - out_1k
            self.assertLess(abs(drop_1k), 1.0, f"Split-band at {freq} Hz / Range 24 moved 1 kHz by {drop_1k:.2f} dB")

    def test_split_band_extreme_range_keeps_2khz_at_default_freq(self):
        sr = self.SR
        x, bursts = make_test_signal(sr, 1.0)
        t = np.arange(x.shape[0]) / sr
        x = (x + (0.02 * np.sin(2.0 * math.pi * 2000.0 * t))[:, None]).astype(np.float32)
        a, b = int((bursts[0][0] + 0.04) * sr), int((bursts[0][1] - 0.02) * sr)
        y = self.plug(freq=6500, threshold=-50, range=24, wide=0).process(x)
        drop_2k = band_db(x[a:b], sr, 1850, 2150) - band_db(y[a:b], sr, 1850, 2150)
        self.assertGreaterEqual(drop_2k, -0.05, f"2 kHz boosted by {-drop_2k:.2f} dB")
        self.assertLess(drop_2k, 2.0, f"Split-band at 6500 Hz / Range 24 cut 2 kHz by {drop_2k:.2f} dB")

    def test_zero_latency(self):
        n = 4096
        x = np.zeros((n, 2), np.float32)
        x[500, :] = 0.05  # below threshold, impulse
        y = self.plug(threshold=-10).process(x)
        self.assertEqual(int(np.argmax(np.abs(y[:, 0]))), 500)
        np.testing.assert_array_equal(y, x)

    def test_block_size_invariant(self):
        x, _ = make_test_signal(self.SR, 0.5)
        y1 = self.plug(freq=6500, threshold=-30, range=8).process(x, block=1)
        y1024 = self.plug(freq=6500, threshold=-30, range=8).process(x, block=1024)
        np.testing.assert_array_equal(y1, y1024)

    def test_stability_60s_multi_rate_and_cpu(self):
        rng = np.random.default_rng(42)
        for sr in (44100, 48000, 96000):
            p = self.plug(sr=sr, freq=7000, threshold=-28, range=12, release=50)
            chunk = (rng.standard_normal((sr, 2)) * 0.2).astype(np.float32)
            t0 = time.perf_counter()
            max_abs = 0.0
            for _ in range(60):
                y = p.process(chunk, block=1024)
                self.assertTrue(np.all(np.isfinite(y)), f"non-finite output at {sr} Hz")
                m = float(np.max(np.abs(y)))
                if m > max_abs:
                    max_abs = m
            elapsed = time.perf_counter() - t0
            self.assertLess(max_abs, 5.0, f"output grew to {max_abs} at {sr} Hz")
            self.assertLess(elapsed, 15.0, f"60 s at {sr} Hz took {elapsed:.2f} s (too slow)")


def run_engine_smoke(engine_path, port):
    sys.path.insert(0, str(HERE / "mpe"))
    from mpe_engine import Engine, EngineError

    scr = tempfile.mkdtemp(prefix="hx-deess-smoke-")
    try:
        sess = os.path.join(scr, "Demo")
        eng = Engine(engine_path, port, os.path.join(scr, "home"), os.path.join(scr, "engine.log"))
        eng.start(["--new", "--rate", "48000", sess, "Demo"])
        try:
            eng.call("tracks_add", {"type": "audio", "name": "Demo", "count": 1,
                                    "inputChannels": 2, "outputChannels": 2})
            tl = eng.call("tracks_list", {"includeHidden": True})
            tracks = tl.get("tracks", tl)
            rid = next(r["id"] for r in tracks if r.get("name") == "Demo")

            lst = eng.call("plugin_list_available", {"search": "De-esser"})
            items = lst.get("plugins", lst) if isinstance(lst, dict) else lst
            pid = None
            for item in items:
                if item.get("name") == "HypnoMix De-esser":
                    pid = item.get("pluginId") or f"{item.get('type')}:{item.get('uniqueId')}"
                    break
            assert pid, f"HypnoMix De-esser not found in plugin_list_available: {items}"

            eng.call("plugin_add_by_plugin_id", {"id": rid, "pluginId": pid})
            desc = eng.call("plugin_get_description", {"id": rid, "pluginIndex": 0})
            pname = desc["plugin"].get("name") or desc["plugin"].get("displayName")
            assert pname == "HypnoMix De-esser", f"unexpected plugin name: {pname}"
            print(f"engine smoke OK: {pname} ({pid}) added to Demo")
        finally:
            eng.stop()
    finally:
        shutil.rmtree(scr, ignore_errors=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=None, help="optional engine binary for MCP smoke test")
    ap.add_argument("--port", type=int, default=5102)
    args, rest = ap.parse_known_args()

    suite = unittest.defaultTestLoader.loadTestsFromTestCase(Deesser)
    res = unittest.TextTestRunner(verbosity=2).run(suite)
    if not res.wasSuccessful():
        sys.exit(1)

    if args.engine:
        run_engine_smoke(args.engine, args.port)


if __name__ == "__main__":
    main()
