#!/usr/bin/env python3
"""Measuring helper for real-time vs offline warp tests.

Functions:
  load(path) -> (samples float64 [n, ch], rate)
  align(a, b, max_lag_s=0.05, rate=44100) -> lag in samples
  exact_spans(a, b, spans, lag=0, rate=44100) -> per-span max abs diff and bit-identical flag
  stretched_match(a, b, span, lag=0, rate=44100, ...) -> RMS diff dB, LSD dB, onset error ms + pass/fail
  clicks(a, threshold_db=18.0, rate=44100) -> list of click times in seconds

CLI:
  python3 compare.py A.wav B.wav --exact 0:2.5 --stretched 2.5:6 [--json]
"""

from __future__ import annotations

import argparse
import json
import sys
from typing import Iterable, Sequence

import numpy as np
import soundfile as sf


def load(path: str) -> tuple[np.ndarray, int]:
    """Load an audio file as float64 [n, ch] and return (samples, rate)."""
    data, rate = sf.read(path, dtype="float64", always_2d=True)
    return np.ascontiguousarray(data, dtype=np.float64), int(rate)


def _to_2d(x: np.ndarray) -> np.ndarray:
    arr = np.asarray(x, dtype=np.float64)
    if arr.ndim == 1:
        return arr[:, None]
    return arr


def _slice_pair(
    a: np.ndarray, b: np.ndarray, t0: float, t1: float, lag: int, rate: int
) -> tuple[np.ndarray, np.ndarray]:
    """Slice [t0, t1) from a and [t0+lag, t1+lag) from b, clamped to valid bounds."""
    a2 = _to_2d(a)
    b2 = _to_2d(b)
    i0 = int(round(t0 * rate))
    i1 = int(round(t1 * rate))
    j0 = i0 + int(lag)
    if i0 < 0:
        j0 -= i0
        i0 = 0
    if j0 < 0:
        i0 -= j0
        j0 = 0
    n = min(i1 - i0, len(a2) - i0, len(b2) - j0)
    if n <= 0:
        ch = min(a2.shape[1], b2.shape[1])
        return np.zeros((0, ch), dtype=np.float64), np.zeros((0, ch), dtype=np.float64)
    return a2[i0 : i0 + n], b2[j0 : j0 + n]


def align(a: np.ndarray, b: np.ndarray, max_lag_s: float = 0.05, rate: int = 44100) -> int:
    """Estimate lag in samples via FFT cross-correlation on mono sums.

    Positive lag means b is delayed relative to a (b[i + lag] aligns with a[i]).
    Reports the lag without modifying either array.
    """
    ma = _to_2d(a).mean(axis=1)
    mb = _to_2d(b).mean(axis=1)
    if len(ma) == 0 or len(mb) == 0:
        return 0
    max_lag = min(int(round(max_lag_s * rate)), max(len(ma), len(mb)) - 1)
    if max_lag <= 0:
        return 0

    n_fft = 1 << (len(ma) + len(mb) - 1).bit_length()
    fa = np.fft.rfft(ma, n_fft)
    fb = np.fft.rfft(mb, n_fft)
    cc = np.fft.irfft(np.conj(fa) * fb, n_fft)

    pos = cc[: max_lag + 1]
    neg = cc[n_fft - max_lag :]
    # Combine lags [-max_lag .. +max_lag]
    window = np.concatenate([neg, pos])
    if float(np.max(np.abs(window))) == 0.0:
        return 0
    best_idx = int(np.argmax(window))
    return best_idx - max_lag


def exact_spans(
    a: np.ndarray,
    b: np.ndarray,
    spans: Iterable[tuple[float, float]],
    lag: int = 0,
    rate: int = 44100,
) -> list[dict]:
    """Compare each (t0, t1) span in seconds for exactness.

    Returns a list of dicts with span, max_abs_diff, bit_identical, samples_compared,
    samples_expected and complete. A span that runs past the end of either file (beyond
    the |lag| samples a shift can cost) is not complete and so never bit-identical, and
    files with different channel counts are never bit-identical.
    """
    results = []
    same_ch = _to_2d(a).shape[1] == _to_2d(b).shape[1]
    for t0, t1 in spans:
        sa, sb = _slice_pair(a, b, float(t0), float(t1), lag, rate)
        expected = max(0, int(round(float(t1) * rate)) - int(round(float(t0) * rate)))
        complete = expected > 0 and len(sa) >= expected - abs(int(lag))
        if len(sa) == 0 or not same_ch:
            max_diff = float(np.max(np.abs(sa - sb))) if len(sa) and same_ch else 0.0
            ident = False
        else:
            max_diff = float(np.max(np.abs(sa - sb)))
            ident = bool(complete and np.array_equal(sa, sb))
        results.append(
            {
                "span": [float(t0), float(t1)],
                "max_abs_diff": max_diff,
                "bit_identical": ident,
                "samples_compared": int(len(sa)),
                "samples_expected": int(expected),
                "complete": bool(complete),
            }
        )
    return results


def _band_power(mono: np.ndarray, rate: int, n_fft: int = 2048, hop: int = 512, n_bands: int = 40) -> np.ndarray:
    """Mean power spectrum grouped into n_bands log-spaced bands from 50 Hz to 16 kHz."""
    if len(mono) < n_fft:
        padded = np.zeros(n_fft, dtype=np.float64)
        padded[: len(mono)] = mono
        frames = padded[None, :]
    else:
        n_frames = 1 + (len(mono) - n_fft) // hop
        idx = np.arange(n_fft)[None, :] + np.arange(n_frames)[:, None] * hop
        frames = mono[idx]

    win = np.hanning(n_fft)
    spec = np.fft.rfft(frames * win[None, :], axis=1)
    power = np.mean(np.abs(spec) ** 2, axis=0)
    freqs = np.fft.rfftfreq(n_fft, d=1.0 / rate)

    f_lo = 50.0
    f_hi = min(16000.0, rate * 0.5)
    edges = np.geomspace(f_lo, f_hi, n_bands + 1)
    bands = np.zeros(n_bands, dtype=np.float64)
    for k in range(n_bands):
        mask = (freqs >= edges[k]) & (freqs < edges[k + 1])
        if np.any(mask):
            bands[k] = float(np.mean(power[mask]))
        else:
            center = np.sqrt(edges[k] * edges[k + 1])
            nearest = int(np.argmin(np.abs(freqs - center)))
            bands[k] = float(power[nearest])
    return bands


def _energy_flux_onsets(mono: np.ndarray, rate: int, win: int = 512, hop: int = 64) -> np.ndarray:
    """Detect onset times (seconds) using simple positive energy flux."""
    if len(mono) < win + hop:
        return np.array([], dtype=np.float64)
    n_frames = 1 + (len(mono) - win) // hop
    idx = np.arange(win)[None, :] + np.arange(n_frames)[:, None] * hop
    rms = np.sqrt(np.mean(mono[idx] ** 2, axis=1))
    flux = np.maximum(0.0, np.diff(rms, prepend=rms[0]))
    peak = float(np.max(flux))
    if peak < 1e-5:
        return np.array([], dtype=np.float64)

    thr = max(float(np.mean(flux) + 2.0 * np.std(flux)), 0.15 * peak, 1e-5)
    min_sep = max(1, int(round(0.05 * rate / hop)))
    onsets = []
    last = -min_sep
    for i in range(1, len(flux) - 1):
        if flux[i] >= thr and flux[i] >= flux[i - 1] and flux[i] >= flux[i + 1]:
            if i - last >= min_sep:
                onsets.append((i * hop) / rate)
                last = i
    return np.array(onsets, dtype=np.float64)


def stretched_match(
    a: np.ndarray,
    b: np.ndarray,
    span: tuple[float, float],
    lag: int = 0,
    rate: int = 44100,
    max_rms_diff_db: float = -6.0,
    max_lsd_db: float = 6.0,
    max_onset_err_ms: float = 10.0,
    max_missing_onsets: int = 0,
) -> dict:
    """Compare a stretched span between a and b.

    Reports:
      - rms_diff_db: RMS difference in dB relative to b
      - lsd_db: log-spectral distance in dB over 40 bands (50 Hz - 16 kHz)
      - onset_err_ms: median onset timing error in ms (energy-flux onsets, each onset
        matched to the nearest one in the other file, both ways), with onset_max_ms,
        the onset counts and onsets_missing (onsets with no partner within 50 ms)
    Each metric includes a pass/fail against the given thresholds. Onsets in only one
    file, more than max_missing_onsets unpartnered onsets, or an empty span all fail.
    """
    t0, t1 = float(span[0]), float(span[1])
    sa, sb = _slice_pair(a, b, t0, t1, lag, rate)
    if len(sa) == 0:
        return {
            "span": [t0, t1],
            "rms_diff_db": None,
            "rms_pass": False,
            "lsd_db": None,
            "lsd_pass": False,
            "onset_err_ms": None,
            "onset_pass": False,
            "passed": False,
            "error": "span is outside one of the files",
        }

    eps = 1e-12
    rms_diff = float(np.sqrt(np.mean((sa - sb) ** 2)))
    rms_b = float(np.sqrt(np.mean(sb ** 2)))
    rms_diff_db = float(20.0 * np.log10(max(rms_diff, eps) / max(rms_b, eps)))

    ma = sa.mean(axis=1)
    mb = sb.mean(axis=1)
    pa = _band_power(ma, rate)
    pb = _band_power(mb, rate)
    lsd_db = float(np.sqrt(np.mean((10.0 * np.log10(pa + eps) - 10.0 * np.log10(pb + eps)) ** 2)))

    oa = _energy_flux_onsets(ma, rate)
    ob = _energy_flux_onsets(mb, rate)
    onset_max_ms: float | None
    if len(oa) > 0 and len(ob) > 0:
        errs = [float(np.min(np.abs(oa - t))) * 1000.0 for t in ob]
        errs += [float(np.min(np.abs(ob - t))) * 1000.0 for t in oa]
        onset_err_ms: float | None = float(np.median(errs))
        onset_max_ms = float(np.max(errs))
        missing = int(sum(e > 50.0 for e in errs))
        onset_pass = bool(onset_err_ms <= max_onset_err_ms and missing <= max_missing_onsets)
    elif len(oa) == 0 and len(ob) == 0:
        onset_err_ms, onset_max_ms, missing, onset_pass = 0.0, 0.0, 0, True
    else:
        onset_err_ms, onset_max_ms = None, None
        missing = int(len(oa) + len(ob))
        onset_pass = False

    rms_pass = bool(rms_diff_db <= max_rms_diff_db)
    lsd_pass = bool(lsd_db <= max_lsd_db)

    return {
        "span": [t0, t1],
        "rms_diff_db": rms_diff_db,
        "rms_threshold_db": float(max_rms_diff_db),
        "rms_pass": rms_pass,
        "lsd_db": lsd_db,
        "lsd_threshold_db": float(max_lsd_db),
        "lsd_pass": lsd_pass,
        "onset_err_ms": onset_err_ms,
        "onset_threshold_ms": float(max_onset_err_ms),
        "onset_max_ms": onset_max_ms,
        "onsets_a": int(len(oa)),
        "onsets_b": int(len(ob)),
        "onsets_missing": missing,
        "onset_pass": onset_pass,
        "passed": bool(rms_pass and lsd_pass and onset_pass),
    }


def clicks(a: np.ndarray, threshold_db: float = 18.0, rate: int = 44100) -> list[float]:
    """Return times (seconds) of sample-to-sample jumps far above the local level."""
    arr = _to_2d(a)
    if len(arr) < 4:
        return []

    d = np.max(np.abs(np.diff(arr, axis=0)), axis=1)
    half_win = max(16, int(round(0.01 * rate)))
    guard = 4

    sq = d ** 2
    cs = np.concatenate([[0.0], np.cumsum(sq)])
    n = len(d)
    idx = np.arange(n)

    left_lo = np.maximum(0, idx - half_win)
    left_hi = np.maximum(0, idx - guard)
    right_lo = np.minimum(n, idx + guard + 1)
    right_hi = np.minimum(n, idx + half_win + 1)

    sum_sq = (cs[left_hi] - cs[left_lo]) + (cs[right_hi] - cs[right_lo])
    count = np.maximum(1, (left_hi - left_lo) + (right_hi - right_lo))
    local_rms = np.sqrt(sum_sq / count)

    ratio_db = 20.0 * np.log10((d + 1e-12) / np.maximum(local_rms, 1e-5))
    cand = np.flatnonzero((ratio_db > threshold_db) & (d > 1e-3))
    if len(cand) == 0:
        return []

    debounce = max(1, int(round(0.01 * rate)))
    out = []
    grp_start = 0
    for k in range(1, len(cand) + 1):
        if k == len(cand) or cand[k] - cand[k - 1] > debounce:
            group = cand[grp_start:k]
            best = group[int(np.argmax(d[group]))]
            out.append(float((best + 1) / rate))
            grp_start = k
    return out


def _parse_span(spec: str) -> tuple[float, float]:
    parts = spec.split(":")
    if len(parts) != 2:
        raise argparse.ArgumentTypeError(f"span must be START:END in seconds, got {spec!r}")
    t0, t1 = float(parts[0]), float(parts[1])
    if t1 <= t0:
        raise argparse.ArgumentTypeError(f"span end must be > start, got {spec!r}")
    return (t0, t1)


def main(argv: Sequence[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Compare two audio files for warp testing.")
    ap.add_argument("a", help="First WAV file (e.g. real-time bounce)")
    ap.add_argument("b", help="Second WAV file (e.g. offline reference)")
    ap.add_argument("--exact", action="append", default=[], type=_parse_span, help="Unmoved span START:END (seconds)")
    ap.add_argument("--stretched", action="append", default=[], type=_parse_span, help="Stretched span START:END (seconds)")
    ap.add_argument("--max-lag", type=float, default=0.05, help="Max lag search in seconds (default: 0.05)")
    ap.add_argument("--rms-db", type=float, default=-6.0, help="Max RMS diff in dB for stretched spans")
    ap.add_argument("--lsd-db", type=float, default=6.0, help="Max log-spectral distance in dB for stretched spans")
    ap.add_argument("--onset-ms", type=float, default=10.0, help="Max onset timing error in ms for stretched spans")
    ap.add_argument("--onset-missing", type=int, default=0, help="Max onsets without a partner within 50 ms")
    ap.add_argument("--click-db", type=float, default=18.0, help="Click detection threshold in dB")
    ap.add_argument("--json", action="store_true", dest="as_json", help="Print machine-readable JSON")
    args = ap.parse_args(argv)

    a, rate_a = load(args.a)
    b, rate_b = load(args.b)
    if rate_a != rate_b:
        print(f"error: sample rate mismatch ({rate_a} vs {rate_b})", file=sys.stderr)
        return 2
    if a.shape[1] != b.shape[1]:
        print(f"error: channel count mismatch ({a.shape[1]} vs {b.shape[1]})", file=sys.stderr)
        return 2

    lag = align(a, b, max_lag_s=args.max_lag, rate=rate_a)
    ex = exact_spans(a, b, args.exact, lag=lag, rate=rate_a)
    st = [
        stretched_match(
            a,
            b,
            sp,
            lag=lag,
            rate=rate_a,
            max_rms_diff_db=args.rms_db,
            max_lsd_db=args.lsd_db,
            max_onset_err_ms=args.onset_ms,
            max_missing_onsets=args.onset_missing,
        )
        for sp in args.stretched
    ]
    cl_a = clicks(a, threshold_db=args.click_db, rate=rate_a)
    cl_b = clicks(b, threshold_db=args.click_db, rate=rate_b)

    ok = all(r["bit_identical"] for r in ex) and all(r["passed"] for r in st)
    report = {
        "rate": rate_a,
        "lag_samples": lag,
        "lag_ms": lag / rate_a * 1000.0,
        "exact": ex,
        "stretched": st,
        "clicks_a": cl_a,
        "clicks_b": cl_b,
        "passed": ok,
    }

    if args.as_json:
        print(json.dumps(report, indent=2))
    else:
        print(f"rate: {rate_a} Hz, lag: {lag} samples ({report['lag_ms']:.3f} ms)")
        for r in ex:
            status = "PASS" if r["bit_identical"] else "FAIL"
            short = "" if r["complete"] else f", only {r['samples_compared']} of {r['samples_expected']} samples"
            print(f"exact {r['span'][0]}:{r['span'][1]} s -> {status} (max_abs_diff={r['max_abs_diff']:.3e}{short})")
        for r in st:
            status = "PASS" if r["passed"] else "FAIL"
            if "error" in r:
                print(f"stretched {r['span'][0]}:{r['span'][1]} s -> {status} ({r['error']})")
                continue
            onset = "n/a" if r["onset_err_ms"] is None else f"{r['onset_err_ms']:.2f} ms"
            print(
                f"stretched {r['span'][0]}:{r['span'][1]} s -> {status} "
                f"(rms_diff={r['rms_diff_db']:.2f} dB, lsd={r['lsd_db']:.2f} dB, onset_err={onset}, "
                f"onsets {r['onsets_a']}/{r['onsets_b']}, missing {r['onsets_missing']})"
            )
        print(f"clicks: A={len(cl_a)} {cl_a[:10]}, B={len(cl_b)} {cl_b[:10]}")

    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
