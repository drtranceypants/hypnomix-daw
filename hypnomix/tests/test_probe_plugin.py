#!/usr/bin/env python3
"""Offline and optional engine smoke tests for Hypnomix Probe (LV2) (libs/plugins/hx-probe.lv2).

  python3 hypnomix/tests/test_probe_plugin.py
  HM_LV2_CC=1 python3 hypnomix/tests/test_probe_plugin.py
  python3 hypnomix/tests/test_probe_plugin.py --engine hypnomix/engine/engine-dev --port 5127
"""
import argparse
import math
import os
import shutil
import sys
import tempfile
import time
import unittest
from pathlib import Path

import numpy as np
from scipy.signal import lfilter, resample_poly

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import lv2host  # noqa: E402

RAW_SYMS = [
    "raw_kL", "raw_kR", "raw_pL", "raw_pR", "raw_rL", "raw_rR",
    "raw_mid", "raw_side", "raw_lr", "raw_lowL", "raw_lowR", "raw_lowLR",
    "raw_b0", "raw_b1", "raw_b2", "raw_b3", "raw_b4", "raw_b5", "raw_b6", "raw_b7",
]
BAND_SYMS = [
    "band_sub", "band_bass", "band_upper_bass", "band_low_mid",
    "band_mid", "band_upper_mid", "band_presence", "band_air",
]
SPLITS = [60.0, 120.0, 250.0, 500.0, 2000.0, 4000.0, 8000.0]


def _kweight_coeffs(sr):
    K = math.tan(math.pi * 1681.974450955533 / sr)
    Q = 0.7071752369554196
    Vh = 10.0 ** (3.999843853973347 / 20.0)
    Vb = Vh ** 0.4996667741545416
    a0 = 1.0 + K / Q + K * K
    b1 = [(Vh + Vb * K / Q + K * K) / a0, 2.0 * (K * K - Vh) / a0, (Vh - Vb * K / Q + K * K) / a0]
    a1 = [1.0, 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0]

    K = math.tan(math.pi * 38.13547087602444 / sr)
    Q = 0.5003270373238773
    a0 = 1.0 + K / Q + K * K
    b2 = [1.0, -2.0, 1.0]
    a2 = [1.0, 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0]
    return (b1, a1), (b2, a2)


def _xo_coeffs(f, sr):
    w = math.tan(math.pi * min(f, sr * 0.45) / sr)
    p = (w - 1.0) / (w + 1.0)
    g = w / (1.0 + w)
    K = w
    a0 = 1.0 + K + K * K
    a1 = 2.0 * (K * K - 1.0) / a0
    a2 = (1.0 - K + K * K) / a0
    lb = K * K / a0
    op = ([g, g, 0.0], [1.0, p, 0.0])
    lo = ([lb, 2.0 * lb, lb], [1.0, a1, a2])
    hi = ([1.0 / a0, -2.0 / a0, 1.0 / a0], [1.0, a1, a2])
    return op, lo, hi


def numpy_reference_last_block(x, sr):
    """Reference implementation of the 20 raw values on the last 100 ms block of stereo array x."""
    bl = int(round(0.1 * sr))
    n_blocks = len(x) // bl
    assert n_blocks >= 1
    x64 = x[:n_blocks * bl].astype(np.float64)
    L, R = x64[:, 0], x64[:, 1]

    (kb1, ka1), (kb2, ka2) = _kweight_coeffs(sr)
    kL = lfilter(kb2, ka2, lfilter(kb1, ka1, L))
    kR = lfilter(kb2, ka2, lfilter(kb1, ka1, R))

    op120, lo120, _ = _xo_coeffs(120.0, sr)
    lowL = lfilter(lo120[0], lo120[1], lfilter(op120[0], op120[1], L))
    lowR = lfilter(lo120[0], lo120[1], lfilter(op120[0], op120[1], R))

    m2 = L + R
    s2 = L - R
    bands = []
    cur = m2.copy()
    for f in SPLITS:
        op, lo, hi = _xo_coeffs(f, sr)
        lo1 = lfilter(op[0], op[1], cur)
        bands.append(lfilter(lo[0], lo[1], lo1))
        cur = lfilter(hi[0], hi[1], cur - lo1)
    bands.append(cur)

    sl = slice((n_blocks - 1) * bl, n_blocks * bl)
    vals = [
        math.sqrt(float(np.mean(kL[sl] ** 2))),
        math.sqrt(float(np.mean(kR[sl] ** 2))),
        float(np.max(np.abs(L[sl]))),
        float(np.max(np.abs(R[sl]))),
        math.sqrt(float(np.mean(L[sl] ** 2))),
        math.sqrt(float(np.mean(R[sl] ** 2))),
        math.sqrt(0.25 * float(np.mean(m2[sl] ** 2))),
        math.sqrt(0.25 * float(np.mean(s2[sl] ** 2))),
        float(np.mean(L[sl] * R[sl])),
        math.sqrt(float(np.mean(lowL[sl] ** 2))),
        math.sqrt(float(np.mean(lowR[sl] ** 2))),
        float(np.mean(lowL[sl] * lowR[sl])),
    ]
    for b in bands:
        vals.append(math.sqrt(0.25 * float(np.mean(b[sl] ** 2))))

    # Also compute BS.1770 loudness on the last 400 ms (4 blocks) if available
    k4 = min(4, n_blocks)
    sl4 = slice((n_blocks - k4) * bl, n_blocks * bl)
    ms4 = float(np.mean(kL[sl4] ** 2) + np.mean(kR[sl4] ** 2))
    mom_lufs = -0.691 + 10.0 * math.log10(ms4) if ms4 > 0 else -120.0
    return vals, mom_lufs


def pink_ish(n, sr, seed=1, corr=0.3):
    rng = np.random.default_rng(seed)
    w1 = rng.standard_normal(n)
    w2 = rng.standard_normal(n)
    # simple 1-pole low-pass for pink-ish tilt
    a = math.exp(-2.0 * math.pi * 400.0 / sr)
    b = [1.0 - a]
    aa = [1.0, -a]
    p1 = lfilter(b, aa, w1)
    p2 = lfilter(b, aa, corr * w1 + math.sqrt(1.0 - corr * corr) * w2)
    x = np.stack([p1, p2], axis=1).astype(np.float32)
    x /= max(float(np.max(np.abs(x))), 1e-6)
    return x * 0.25


class ProbeOffline(unittest.TestCase):
    SR = 48000

    def test_bit_exact_passthrough(self):
        rng = np.random.default_rng(7)
        cases = [
            rng.standard_normal((self.SR // 2, 2)).astype(np.float32) * 0.3,
            np.zeros((self.SR // 4, 2), dtype=np.float32),
            np.full((self.SR // 4, 2), 1.0, dtype=np.float32),
        ]
        for x in cases:
            p = lv2host.Plugin("hx-probe", self.SR)
            y = p.process(x, block=512)
            self.assertTrue(np.array_equal(x, y), "enabled pass-through must be bit-exact")

            p_off = lv2host.Plugin("hx-probe", self.SR)
            p_off.set("enable", 0)
            y_off = p_off.process(x, block=512)
            self.assertTrue(np.array_equal(x, y_off), "disabled pass-through must be bit-exact")
            self.assertEqual(p_off.read("block"), 0.0)

    def test_sine_1khz_loudness_and_peak(self):
        sr = self.SR
        amp = 10.0 ** (-20.0 / 20.0)
        t = np.arange(sr * 4, dtype=np.float64) / sr
        s = (amp * np.sin(2.0 * math.pi * 1000.0 * t)).astype(np.float32)
        x = np.stack([s, s], axis=1)

        p = lv2host.Plugin("hx-probe", sr)
        p.process(x, block=512)

        _, ref_lufs = numpy_reference_last_block(x, sr)
        for sym in ("momentary", "short_term", "integrated"):
            self.assertAlmostEqual(p.read(sym), ref_lufs, delta=0.1, msg=f"{sym} mismatch")
        self.assertAlmostEqual(p.read("peak"), -20.0, delta=0.05)

    def test_true_peak_12khz(self):
        sr = self.SR
        amp = 0.9
        t = np.arange(sr // 2, dtype=np.float64) / sr
        # 12 kHz at 48 kHz with 45 deg phase: samples are at +-amp*cos(pi/4), true peak is amp
        s = (amp * np.sin(2.0 * math.pi * 12000.0 * t + math.pi / 4.0)).astype(np.float32)
        x = np.stack([s, s], axis=1)

        p = lv2host.Plugin("hx-probe", sr)
        p.process(x, block=512)
        expected_tp_db = 20.0 * math.log10(amp)
        self.assertAlmostEqual(p.read("true_peak"), expected_tp_db, delta=0.3)

    def test_raw_values_against_numpy_reference(self):
        sr = self.SR
        for name, x in [
            ("pinkish", pink_ish(sr * 2, sr, seed=42, corr=0.25)),
            ("mono_both", np.repeat(pink_ish(sr * 2, sr, seed=99, corr=1.0)[:, :1], 2, axis=1)),
        ]:
            p = lv2host.Plugin("hx-probe", sr)
            p.process(x, block=512)
            ref, _ = numpy_reference_last_block(x, sr)
            for idx, (sym, rv) in enumerate(zip(RAW_SYMS, ref)):
                got = p.read(sym)
                if abs(rv) < 1e-6:
                    self.assertLess(abs(got - rv), 1e-5, f"{name} {sym}: got {got}, ref {rv}")
                else:
                    rel = abs(got - rv) / abs(rv)
                    self.assertLess(rel, 1e-3, f"{name} {sym}: got {got}, ref {rv}, rel {rel}")
            if name == "mono_both":
                self.assertAlmostEqual(p.read("correlation"), 1.0, delta=1e-3)
                self.assertLess(p.read("side_vs_mid"), -100.0)

    def test_hard_left_and_low_correlation(self):
        sr = self.SR
        x = pink_ish(sr * 2, sr, seed=11, corr=0.0)
        x[:, 1] = 0.0
        p = lv2host.Plugin("hx-probe", sr)
        p.process(x, block=512)
        self.assertAlmostEqual(p.read("correlation"), 0.0, delta=1e-3)

        t = np.arange(sr * 2, dtype=np.float64) / sr
        s40 = (0.2 * np.sin(2.0 * math.pi * 40.0 * t)).astype(np.float32)

        p_in = lv2host.Plugin("hx-probe", sr)
        p_in.process(np.stack([s40, s40], axis=1), block=512)
        self.assertAlmostEqual(p_in.read("low_correlation"), 1.0, delta=1e-2)

        p_inv = lv2host.Plugin("hx-probe", sr)
        p_inv.process(np.stack([s40, -s40], axis=1), block=512)
        self.assertAlmostEqual(p_inv.read("low_correlation"), -1.0, delta=1e-2)

    def test_eight_bands_peak_in_correct_band(self):
        sr = self.SR
        freqs = [40.0, 90.0, 180.0, 350.0, 1000.0, 3000.0, 6000.0, 12000.0]
        t = np.arange(sr, dtype=np.float64) / sr
        for bi, f in enumerate(freqs):
            s = (0.2 * np.sin(2.0 * math.pi * f * t)).astype(np.float32)
            p = lv2host.Plugin("hx-probe", sr)
            p.process(np.stack([s, s], axis=1), block=512)
            levels = [p.read(sym) for sym in BAND_SYMS]
            self.assertEqual(int(np.argmax(levels)), bi, f"tone {f} Hz peaked in {levels}")

    def test_block_counter_rates_and_block_size_invariance(self):
        for sr in (44100, 48000, 96000):
            x = pink_ish(sr, sr, seed=3)
            p = lv2host.Plugin("hx-probe", sr)
            p.process(x, block=512)
            self.assertEqual(p.read("block"), 10.0, f"expected 10 blocks in 1 s at {sr} Hz")

        sr = self.SR
        x = pink_ish(sr // 2, sr, seed=5)
        outs = {}
        for bs in (1, 64, 1024):
            p = lv2host.Plugin("hx-probe", sr)
            p.process(x, block=bs)
            outs[bs] = {sym: p.read(sym) for sym in (
                ["block", "momentary", "short_term", "integrated", "peak", "true_peak",
                 "max_true_peak", "rms", "crest", "correlation", "low_correlation", "side_vs_mid"]
                + BAND_SYMS + RAW_SYMS
            )}
        for bs in (64, 1024):
            for sym, v1 in outs[1].items():
                self.assertEqual(outs[bs][sym], v1, f"block size {bs} vs 1 differed on {sym}")

    def test_reset_restarts_integrated(self):
        sr = self.SR
        t = np.arange(sr * 2, dtype=np.float64) / sr
        loud = (0.5 * np.sin(2.0 * math.pi * 1000.0 * t)).astype(np.float32)
        quiet = (0.05 * np.sin(2.0 * math.pi * 1000.0 * t)).astype(np.float32)

        p = lv2host.Plugin("hx-probe", sr)
        p.process(np.stack([loud, loud], axis=1), block=512)
        int_loud = p.read("integrated")
        mtp_loud = p.read("max_true_peak")
        self.assertGreater(int_loud, -15.0)

        p.process(np.stack([quiet[:512], quiet[:512]], axis=1), block=512)
        p.set("reset", 1)
        p.process(np.stack([quiet, quiet], axis=1), block=512)
        int_quiet = p.read("integrated")
        mtp_quiet = p.read("max_true_peak")
        self.assertLess(int_quiet, int_loud - 15.0)
        self.assertLess(mtp_quiet, mtp_loud - 15.0)

    def test_reset_mid_block_keeps_block_raw_values(self):
        # a Reset inside a 100 ms block leaves that block's raw peaks whole (the Live probe's values)
        # and leaves that block out of the new max true peak
        sr = self.SR
        t = np.arange(sr, dtype=np.float64) / sr
        loud = (0.5 * np.sin(2.0 * math.pi * 1000.0 * t)).astype(np.float32)
        quiet = (0.05 * np.sin(2.0 * math.pi * 1000.0 * t)).astype(np.float32)
        p = lv2host.Plugin("hx-probe", sr)
        p.process(np.stack([loud, loud], axis=1), block=480)
        p.process(np.stack([loud[:2400], loud[:2400]], axis=1), block=480)
        p.set("reset", 1)
        p.process(np.stack([quiet[:2400], quiet[:2400]], axis=1), block=480)
        self.assertEqual(p.read("block"), 11.0)
        self.assertAlmostEqual(p.read("raw_pL"), 0.5, delta=1e-3)
        self.assertEqual(p.read("max_true_peak"), -120.0)
        p.process(np.stack([quiet[:4800], quiet[:4800]], axis=1), block=480)
        self.assertAlmostEqual(p.read("max_true_peak"), 20.0 * math.log10(0.05), delta=0.3)

    def test_stability_60s_all_rates(self):
        for sr in (44100, 48000, 96000):
            rng = np.random.default_rng(sr)
            chunk = (rng.standard_normal((sr, 2)) * 0.1).astype(np.float32)
            p = lv2host.Plugin("hx-probe", sr)
            for _ in range(60):
                p.process(chunk, block=1024)
            for sym in (["block", "momentary", "short_term", "integrated", "peak", "true_peak",
                         "max_true_peak", "rms", "crest", "correlation", "low_correlation", "side_vs_mid"]
                        + BAND_SYMS + RAW_SYMS):
                val = p.read(sym)
                self.assertTrue(math.isfinite(val), f"non-finite {sym}={val} at {sr}")
            self.assertEqual(p.read("block"), 600.0)

    def test_cpu_under_half_percent(self):
        import ctypes as C
        sr = 48000
        block = 512
        secs = 10.0
        n_blocks = int(sr * secs // block)
        x = pink_ish(block, sr, seed=123)
        in_l = np.ascontiguousarray(x[:, 0], dtype=np.float32)
        in_r = np.ascontiguousarray(x[:, 1], dtype=np.float32)
        out_l = np.zeros(block, dtype=np.float32)
        out_r = np.zeros(block, dtype=np.float32)
        p = lv2host.Plugin("hx-probe", sr)
        for buf, sym in ((in_l, "in_l"), (in_r, "in_r"), (out_l, "out_l"), (out_r, "out_r")):
            p.d.connect_port(p.h, p.idx[sym], buf.ctypes.data_as(C.c_void_p))
        for _ in range(100):
            p.d.run(p.h, block)
        t0 = time.process_time()
        for _ in range(n_blocks):
            p.d.run(p.h, block)
        dt = time.process_time() - t0
        pct = 100.0 * dt / (n_blocks * block / sr)
        print(f"\n   hx-probe CPU: {pct:.3f}% of one core ({secs:.0f}s @ 48 kHz, 512-sample blocks in {dt:.3f}s)")
        self.assertLess(pct, 0.5, f"CPU too high: {pct:.3f}%")


def run_engine_smoke(engine_path, port):
    sys.path.insert(0, str(HERE / "mpe"))
    from mpe_engine import Engine, EngineError

    scr = tempfile.mkdtemp(prefix="hx-probe-smoke-")
    try:
        sess = os.path.join(scr, "Demo")
        eng = Engine(engine_path, port, os.path.join(scr, "home"), os.path.join(scr, "engine.log"))
        eng.start(["--new", "--rate", "48000", sess, "Demo"])
        try:
            eng.call("tracks_add", {"type": "audio", "name": "Demo", "count": 1, "inputChannels": 2, "outputChannels": 2})
            tl = eng.call("tracks_list", {"includeHidden": True})
            tracks = tl.get("tracks", tl)
            rid = next(r["id"] for r in tracks if r.get("name") == "Demo")

            lst = eng.call("plugin_list_available", {"search": "Hypnomix Probe (LV2)"})
            items = lst.get("plugins", lst) if isinstance(lst, dict) else lst
            pid = None
            for pl in items:
                if pl.get("name") == "Hypnomix Probe (LV2)":
                    pid = pl.get("pluginId") or f"{pl.get('type')}:{pl.get('uniqueId')}"
                    break
            assert pid, f"Hypnomix Probe (LV2) not in catalog: {items}"

            eng.call("plugin_add_by_plugin_id", {"id": rid, "pluginId": pid})
            desc = eng.call("plugin_get_description", {"id": rid, "pluginIndex": 0})
            params = desc.get("parameters", [])
            in_labels = {p["label"] for p in params if p.get("isInput")}
            out_labels = {p["label"] for p in params if p.get("isOutput")}
            for need in ("What it is", "Priority", "Protect", "Enable", "Reset"):
                assert need in in_labels, f"missing input {need} in {in_labels}"
            for need in ("Block", "Momentary LUFS", "Short-term LUFS", "Integrated LUFS",
                         "Peak dBFS", "True peak dBTP", "Max true peak dBTP", "RMS dBFS",
                         "Crest dB", "Correlation", "Low correlation", "Side vs mid dB",
                         "Sub dB", "Air dB", "raw kL", "raw b7"):
                assert need in out_labels, f"missing output {need} in {out_labels}"

            msi = eng.call("meters_stream_info", {})
            assert isinstance(msi, dict), f"meters_stream_info failed: {msi}"
            print(f"Engine smoke PASS: {pid}, {len(in_labels)} inputs, {len(out_labels)} outputs, meters_stream_info ok")
        finally:
            eng.stop()
    finally:
        shutil.rmtree(scr, ignore_errors=True)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=None)
    ap.add_argument("--port", type=int, default=5127)
    args, rest = ap.parse_known_args()
    if args.engine:
        run_engine_smoke(args.engine, args.port)
    else:
        unittest.main(argv=[sys.argv[0]] + rest)
