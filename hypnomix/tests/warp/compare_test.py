#!/usr/bin/env python3
"""Self-tests for hypnomix/tests/warp/compare.py using synthetic signals only."""

from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile

import numpy as np
import soundfile as sf

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

import compare

SR = 44100
PASSES: list[str] = []
FAILS: list[str] = []


def check(name: str, ok: bool, detail: str = "") -> None:
    (PASSES if ok else FAILS).append(name)
    tag = "ok   - " if ok else "FAIL - "
    print(tag + name + (f"  ({detail})" if detail else ""), flush=True)


def make_burst_track(duration_s: float = 4.0, rate: int = SR, seed: int = 7) -> np.ndarray:
    """Synthetic stereo track: gentle sine bed + sharp decaying tone bursts."""
    n = int(round(duration_s * rate))
    t = np.arange(n, dtype=np.float64) / rate
    sig = 0.08 * np.sin(2.0 * np.pi * 220.0 * t)
    out = np.stack([sig, 0.9 * sig], axis=1)

    burst_len = int(0.06 * rate)
    tb = np.arange(burst_len, dtype=np.float64) / rate
    burst = 0.45 * np.sin(2.0 * np.pi * 880.0 * tb) * np.exp(-tb * 40.0)
    for onset in np.arange(0.4, duration_s - 0.2, 0.4):
        i = int(round(onset * rate))
        out[i : i + burst_len] += burst[:, None]

    rng = np.random.default_rng(seed)
    out += rng.normal(0.0, 1e-4, out.shape)
    return out


def resample_stretch(x: np.ndarray, factor: float) -> np.ndarray:
    """Simple linear-interpolation resampling to simulate a slight time stretch."""
    n = len(x)
    src_idx = np.linspace(0.0, (n - 1) / factor, n)
    src_idx = np.clip(src_idx, 0.0, n - 1)
    out = np.empty_like(x)
    for ch in range(x.shape[1]):
        out[:, ch] = np.interp(src_idx, np.arange(n, dtype=np.float64), x[:, ch])
    return out


def run_tests() -> int:
    with tempfile.TemporaryDirectory(prefix="warp-compare-test-") as tmp:
        sig = make_burst_track(duration_s=4.0, rate=SR)
        path_a = os.path.join(tmp, "a.wav")
        path_b = os.path.join(tmp, "b.wav")
        sf.write(path_a, sig, SR, subtype="DOUBLE")
        sf.write(path_b, sig, SR, subtype="DOUBLE")

        # 1. load + identical files -> bit-identical
        a, ra = compare.load(path_a)
        b, rb = compare.load(path_b)
        check("load returns float64 [n, ch] and rate", a.dtype == np.float64 and a.ndim == 2 and ra == SR and rb == SR)
        ex = compare.exact_spans(a, b, [(0.0, 1.5), (1.5, 4.0)], lag=0, rate=SR)
        check(
            "identical files are bit-identical across all spans",
            all(r["bit_identical"] and r["max_abs_diff"] == 0.0 for r in ex),
            str(ex),
        )

        # 2. 1-sample change found in the right span only
        b_mod = b.copy()
        b_mod[int(2.2 * SR), 0] += 1e-3
        ex_mod = compare.exact_spans(a, b_mod, [(0.0, 2.0), (2.0, 3.0), (3.0, 4.0)], lag=0, rate=SR)
        check(
            "1-sample change detected in middle span only",
            ex_mod[0]["bit_identical"]
            and (not ex_mod[1]["bit_identical"])
            and abs(ex_mod[1]["max_abs_diff"] - 1e-3) < 1e-9
            and ex_mod[2]["bit_identical"],
            str(ex_mod),
        )

        # 3. known lag recovered (both positive and negative)
        known_lag = 37
        b_delayed = np.zeros_like(a)
        b_delayed[known_lag:] = a[:-known_lag]
        est_pos = compare.align(a, b_delayed, max_lag_s=0.05, rate=SR)
        check("positive lag recovered exactly", est_pos == known_lag, f"got {est_pos}, expected {known_lag}")

        b_early = np.zeros_like(a)
        b_early[:-known_lag] = a[known_lag:]
        est_neg = compare.align(a, b_early, max_lag_s=0.05, rate=SR)
        check("negative lag recovered exactly", est_neg == -known_lag, f"got {est_neg}, expected {-known_lag}")

        ex_lag = compare.exact_spans(a, b_delayed, [(0.5, 3.5)], lag=est_pos, rate=SR)
        check("exact_spans with recovered lag is bit-identical", ex_lag[0]["bit_identical"], str(ex_lag))

        # 4. time-stretched-by-resampling copy passes with loose thresholds, fails with tight ones
        b_stretched = resample_stretch(a, factor=1.005)
        loose = compare.stretched_match(
            b_stretched,
            a,
            (0.2, 3.8),
            lag=0,
            rate=SR,
            max_rms_diff_db=6.0,
            max_lsd_db=10.0,
            max_onset_err_ms=25.0,
        )
        tight = compare.stretched_match(
            b_stretched,
            a,
            (0.2, 3.8),
            lag=0,
            rate=SR,
            max_rms_diff_db=-40.0,
            max_lsd_db=0.1,
            max_onset_err_ms=0.5,
        )
        check("resampled stretch passes with loose thresholds", loose["passed"], str(loose))
        check("resampled stretch fails with tight thresholds", not tight["passed"], str(tight))

        # 5. injected click is found; clean sine has no clicks
        t = np.arange(2 * SR, dtype=np.float64) / SR
        clean = np.stack([0.4 * np.sin(2.0 * np.pi * 440.0 * t)] * 2, axis=1)
        clean_clicks = compare.clicks(clean, threshold_db=18.0, rate=SR)
        check("clean sine has no clicks", len(clean_clicks) == 0, str(clean_clicks))

        clicked = clean.copy()
        click_t = 1.0
        clicked[int(round(click_t * SR)), 0] += 0.5
        found_clicks = compare.clicks(clicked, threshold_db=18.0, rate=SR)
        check(
            "injected click is found at expected time",
            len(found_clicks) == 1 and abs(found_clicks[0] - click_t) < 0.005,
            str(found_clicks),
        )

        # 4b. spans past the end of a file never pass vacuously; missing onsets fail
        short = compare.exact_spans(a, a[: SR], [(0.0, 3.0), (2.0, 3.0)], lag=0, rate=SR)
        check(
            "span past the end of a file is incomplete and not bit-identical",
            all(not r["complete"] and not r["bit_identical"] for r in short),
            str(short),
        )
        out = compare.stretched_match(a, a[: SR], (2.0, 3.0), lag=0, rate=SR)
        check("stretched span outside a file fails", not out["passed"], str(out))
        quiet = np.zeros_like(a) + 1e-4 * np.random.default_rng(3).normal(size=a.shape)
        silent = compare.stretched_match(quiet, a, (0.2, 3.8), lag=0, rate=SR, max_rms_diff_db=20.0, max_lsd_db=1e3)
        check("onsets in only one file fail the onset check", not silent["onset_pass"], str(silent))
        thin = a.copy()
        burst_at, burst_len = int(round(2.0 * SR)), int(0.06 * SR)
        tb = np.arange(burst_len, dtype=np.float64) / SR
        thin[burst_at : burst_at + burst_len] -= (0.45 * np.sin(2.0 * np.pi * 880.0 * tb) * np.exp(-tb * 40.0))[:, None]
        gone = compare.stretched_match(thin, a, (0.2, 3.8), lag=0, rate=SR, max_rms_diff_db=20.0, max_lsd_db=1e3)
        check("a dropped onset fails the onset check", not gone["onset_pass"] and gone["onsets_missing"] >= 1, str(gone))

        # 6. CLI smoke test (--json)
        cli_cmd = [
            sys.executable,
            os.path.join(HERE, "compare.py"),
            path_a,
            path_b,
            "--exact",
            "0:1.5",
            "--stretched",
            "1.5:3.5",
            "--json",
        ]
        res = subprocess.run(cli_cmd, capture_output=True, text=True)
        parsed = json.loads(res.stdout) if res.stdout.strip() else {}
        check(
            "CLI returns 0 and valid JSON on identical files",
            res.returncode == 0 and parsed.get("passed") is True and parsed.get("lag_samples") == 0,
            f"rc={res.returncode}, stderr={res.stderr.strip()}",
        )

    print(f"\n{len(PASSES)} passed, {len(FAILS)} failed")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(run_tests())
