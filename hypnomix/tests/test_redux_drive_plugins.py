#!/usr/bin/env python3
"""Offline tests for Hypnomix Redux (urn:hypnomix:redux) and Hypnomix Drive (urn:hypnomix:drive)."""
import math
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lv2host as H

SR = 48000.0
CLIP = 0.8413951


def stereo(x):
    return np.column_stack([x, x]).astype(np.float32)


def sine(freq, n, amp=0.5, sr=SR):
    t = np.arange(n, dtype=np.float64) / sr
    return (amp * np.sin(2.0 * np.pi * freq * t)).astype(np.float32)


def spectrum_db(x, sr=SR):
    n = len(x)
    w = np.hanning(n)
    spec = np.abs(np.fft.rfft(x.astype(np.float64) * w)) / (0.5 * np.sum(w))
    freqs = np.fft.rfftfreq(n, 1.0 / sr)
    return freqs, 20.0 * np.log10(np.maximum(spec, 1e-12))


def bin_mag(x, target_hz, sr=SR, width_bins=3):
    n = len(x)
    w = np.hanning(n)
    spec = np.abs(np.fft.rfft(x.astype(np.float64) * w)) / (0.5 * np.sum(w))
    k = int(round(target_hz * n / sr))
    lo = max(1, k - width_bins)
    hi = min(len(spec), k + width_bins + 1)
    return float(np.max(spec[lo:hi]))


def thd_ratio(x, f0, sr=SR, max_harm=9):
    fund = bin_mag(x, f0, sr)
    h2_sum = 0.0
    for m in range(2, max_harm + 1):
        if m * f0 >= 0.45 * sr:
            break
        h = bin_mag(x, m * f0, sr)
        h2_sum += h * h
    return math.sqrt(h2_sum) / max(fund, 1e-12)


def naive_drive_shape(type_idx, u):
    u = u.astype(np.float64)
    if type_idx == 0:  # Overdrive
        neg_c = 0.72 * CLIP
        return np.where(u >= 0.0, CLIP * np.tanh(u / CLIP), neg_c * np.tanh(u / neg_c))
    elif type_idx == 1:  # Distortion
        neg_c = 0.62 * CLIP
        return np.where(u >= 0.0, CLIP * np.tanh(1.8 * u / CLIP), neg_c * np.tanh(1.8 * u / neg_c))
    else:  # Fuzz
        bias = 0.35 * (np.sqrt(u * u + 0.02) - math.sqrt(0.02))
        b = u + bias
        neg_c = 0.50 * CLIP
        return np.where(b >= 0.0, CLIP * np.tanh(2.8 * b / CLIP), neg_c * np.tanh(2.8 * b / neg_c))


def aliasing_db(x, f0, sr=SR):
    """Total energy in non-harmonic bins (aliasing) relative to the fundamental, in dB."""
    n = len(x)
    w = np.hanning(n)
    spec = np.abs(np.fft.rfft(x.astype(np.float64) * w)) / (0.5 * np.sum(w))
    freqs = np.fft.rfftfreq(n, 1.0 / sr)
    mask = np.ones(len(spec), dtype=bool)
    mask[:5] = False  # skip DC
    # mask out fundamental and true harmonics below Nyquist
    m = 1
    while m * f0 < 0.5 * sr:
        k = int(round(m * f0 * n / sr))
        mask[max(0, k - 4):min(len(spec), k + 5)] = False
        m += 1
    fund = bin_mag(x, f0, sr)
    alias_rms = math.sqrt(float(np.sum(spec[mask] ** 2)))
    return 20.0 * math.log10(max(alias_rms, 1e-12) / max(fund, 1e-12))


# --- Hypnomix Redux tests ---

def test_redux_bit_depth():
    ramp = np.linspace(-1.0, 1.0, 16384, dtype=np.float32)
    for dc_shift in (0, 1):
        for bits in (1, 2, 4, 8):
            p = H.Plugin("hx-redux", SR)
            p.set("bit_depth", bits)
            p.set("dither", 0)
            p.set("dc_shift", dc_shift)
            p.set("downsample", 1)
            p.set("mix", 100)
            y = p.process(stereo(ramp))[:, 0]
            uniq = np.unique(np.round(y, 6))
            assert len(uniq) <= (1 << bits), (
                f"Redux {bits}-bit (dc_shift={dc_shift}): got {len(uniq)} distinct levels > {1 << bits}"
            )
            assert len(uniq) >= min(1 << bits, 2), f"Redux {bits}-bit collapsed to {len(uniq)} level(s)"
            p.close()
    print("PASS redux_bit_depth")


def test_redux_dither_and_dc_shift():
    sig = sine(440.0, 8192, amp=0.05)
    p0 = H.Plugin("hx-redux", SR)
    p0.set("bit_depth", 4)
    p0.set("dither", 0)
    p0.set("dc_shift", 0)
    y0 = p0.process(stereo(sig))[:, 0]
    p0.close()

    p1 = H.Plugin("hx-redux", SR)
    p1.set("bit_depth", 4)
    p1.set("dither", 1)
    p1.set("dc_shift", 0)
    y1 = p1.process(stereo(sig))[:, 0]
    p1.close()
    assert not np.allclose(y0, y1), "TPDF dither had no effect"

    p2 = H.Plugin("hx-redux", SR)
    p2.set("bit_depth", 4)
    p2.set("dither", 0)
    p2.set("dc_shift", 1)
    y2 = p2.process(stereo(np.zeros(1024, dtype=np.float32)))[:, 0]
    p2.close()
    assert abs(float(np.mean(y2))) > 0.01, "DC shift did not offset zero input"
    print("PASS redux_dither_and_dc_shift")


def test_redux_downsample_hard():
    x = sine(317.0, 2048, amp=0.8)
    for k in (4, 8, 16):
        p = H.Plugin("hx-redux", SR)
        p.set("bit_depth", 16)
        p.set("downsample", k)
        p.set("mode", 0)  # Hard
        p.set("mix", 100)
        y = p.process(stereo(x))[:, 0]
        p.close()
        for start in range(0, len(y) - k, k):
            blk = y[start:start + k]
            assert np.all(blk == blk[0]), f"Hard downsample k={k} did not hold constant at {start}: {blk}"
    print("PASS redux_downsample_hard")


def test_redux_downsample_soft():
    k = 8
    new_nyquist = SR / (2.0 * k)  # 3000 Hz
    x = sine(1000.0, 16384, amp=0.7)

    p_hard = H.Plugin("hx-redux", SR)
    p_hard.set("bit_depth", 16)
    p_hard.set("downsample", k)
    p_hard.set("mode", 0)
    y_hard = p_hard.process(stereo(x))[4096:, 0]
    p_hard.close()

    p_soft = H.Plugin("hx-redux", SR)
    p_soft.set("bit_depth", 16)
    p_soft.set("downsample", k)
    p_soft.set("mode", 1)
    y_soft = p_soft.process(stereo(x))[4096:, 0]
    p_soft.close()

    freqs, db_hard = spectrum_db(y_hard)
    _, db_soft = spectrum_db(y_soft)
    above = freqs > new_nyquist * 1.2
    e_hard = 10.0 * np.log10(np.mean(10.0 ** (db_hard[above] / 10.0)))
    e_soft = 10.0 * np.log10(np.mean(10.0 ** (db_soft[above] / 10.0)))
    atten = e_hard - e_soft
    assert atten >= 10.0, f"Soft mode image attenuation above {new_nyquist} Hz only {atten:.1f} dB (< 10 dB)"
    print(f"PASS redux_downsample_soft (image attenuation {atten:.1f} dB)")


def test_redux_filters_and_bypass():
    x = sine(8000.0, 8192, amp=0.5)
    p = H.Plugin("hx-redux", SR)
    p.set("mix", 0)
    y_dry = p.process(stereo(x))[:, 0]
    assert np.array_equal(y_dry, x), "Redux Dry/Wet 0% is not bit-exact"
    p.close()

    p = H.Plugin("hx-redux", SR)
    p.set("enable", 0)
    p.set("bit_depth", 2)
    p.set("downsample", 16)
    y_dis = p.process(stereo(x))[:, 0]
    assert np.array_equal(y_dis, x), "Redux Enable 0 is not bit-exact"
    p.close()

    p = H.Plugin("hx-redux", SR)
    p.set("pre_filter", 1000.0)
    y_pre = p.process(stereo(x))[2048:, 0]
    p.close()
    assert float(np.sqrt(np.mean(y_pre ** 2))) < 0.05, "Redux Pre Filter did not attenuate 8 kHz"

    p = H.Plugin("hx-redux", SR)
    p.set("post_filter", 1000.0)
    y_post = p.process(stereo(x))[2048:, 0]
    p.close()
    assert float(np.sqrt(np.mean(y_post ** 2))) < 0.05, "Redux Post Filter did not attenuate 8 kHz"
    print("PASS redux_filters_and_bypass")


# --- Hypnomix Drive tests ---

def test_drive_thd_and_even_harmonics():
    f0 = 500.0
    x = sine(f0, 16384, amp=0.25)
    for t_idx, name in ((0, "Overdrive"), (1, "Distortion"), (2, "Fuzz")):
        thds = []
        for drv in (0.0, 12.0, 24.0, 36.0):
            p = H.Plugin("hx-drive", SR)
            p.set("type", t_idx)
            p.set("drive", drv)
            p.set("mix", 100)
            y = p.process(stereo(x))[4096:, 0]
            p.close()
            thds.append(thd_ratio(y, f0))
            if drv == 24.0:
                h1 = bin_mag(y, f0)
                h2 = bin_mag(y, 2.0 * f0)
                h2_db = 20.0 * math.log10(max(h2, 1e-12) / max(h1, 1e-12))
                assert h2_db > -35.0, f"{name} at +24 dB has weak 2nd harmonic ({h2_db:.1f} dB)"
        assert thds[0] < thds[1] < thds[2], f"{name} THD did not rise with drive: {thds}"
    print("PASS drive_thd_and_even_harmonics")


def test_drive_ceiling_at_max_drive():
    x = sine(1000.0, 16384, amp=0.9)
    for t_idx, name in ((0, "Overdrive"), (1, "Distortion"), (2, "Fuzz")):
        p = H.Plugin("hx-drive", SR)
        p.set("type", t_idx)
        p.set("drive", 48.0)
        p.set("output", 0.0)
        p.set("mix", 100.0)
        y = p.process(stereo(x))[:, 0]
        p.close()
        peak = float(np.max(np.abs(y)))
        assert peak < 1.0, f"{name} at +48 dB exceeded 0 dBFS: peak={peak:.6f}"
    print("PASS drive_ceiling_at_max_drive")


def test_drive_aliasing_4x_vs_naive():
    f0 = 2300.0
    n = 32768
    x = sine(f0, n, amp=0.5)
    gain = 10.0 ** (24.0 / 20.0)
    for t_idx, name in ((0, "Overdrive"), (1, "Distortion"), (2, "Fuzz")):
        p = H.Plugin("hx-drive", SR)
        p.set("type", t_idx)
        p.set("drive", 24.0)
        p.set("mix", 100.0)
        y_os = p.process(stereo(x))[4096:, 0]
        p.close()

        y_naive = naive_drive_shape(t_idx, x[4096:] * gain)
        a_os = aliasing_db(y_os, f0)
        a_naive = aliasing_db(y_naive, f0)
        improvement = a_naive - a_os
        assert improvement >= 20.0, (
            f"{name} aliasing reduction {improvement:.1f} dB < 20 dB (4x={a_os:.1f} dB, naive={a_naive:.1f} dB)"
        )
    print("PASS drive_aliasing_4x_vs_naive")


def test_drive_latency_and_dry_bit_exact():
    n = 4096
    rng = np.random.default_rng(42)
    x = rng.uniform(-0.8, 0.8, size=n).astype(np.float32)

    p = H.Plugin("hx-drive", SR)
    p.set("mix", 0.0)
    p.set("drive", 24.0)
    y = p.process(stereo(x))[:, 0]
    reported = int(round(p.read("latency")))
    p.close()

    assert reported == 48, f"Expected reported latency 48, got {reported}"
    assert np.array_equal(y[reported:], x[:-reported]), "Drive Dry/Wet 0% does not equal delayed input bit-for-bit"

    # Measure actual impulse delay through wet path at 0 dB drive
    imp = np.zeros(512, dtype=np.float32)
    imp[100] = 0.25
    p2 = H.Plugin("hx-drive", SR)
    p2.set("drive", 0.0)
    p2.set("mix", 100.0)
    y_imp = p2.process(stereo(imp))[:, 0]
    p2.close()
    peak_idx = int(np.argmax(np.abs(y_imp)))
    measured = peak_idx - 100
    assert measured == reported, f"Measured latency {measured} != reported {reported}"
    print(f"PASS drive_latency_and_dry_bit_exact (latency={reported})")


def test_drive_tone_band_dynamics():
    # Tone tilt around 1 kHz: high sine boosted when tone > 0, cut when tone < 0
    hi = sine(5000.0, 8192, amp=0.1)
    p_hi = H.Plugin("hx-drive", SR)
    p_hi.set("drive", 0.0)
    p_hi.set("tone", 12.0)
    y_hi = p_hi.process(stereo(hi))[2048:, 0]
    p_hi.close()

    p_lo = H.Plugin("hx-drive", SR)
    p_lo.set("drive", 0.0)
    p_lo.set("tone", -12.0)
    y_lo = p_lo.process(stereo(hi))[2048:, 0]
    p_lo.close()
    assert float(np.sqrt(np.mean(y_hi ** 2))) > 2.0 * float(np.sqrt(np.mean(y_lo ** 2))), "Tone tilt did not affect 5 kHz"

    # Band filter: band_low=1000 attenuates 100 Hz
    low = sine(100.0, 8192, amp=0.3)
    p_bp = H.Plugin("hx-drive", SR)
    p_bp.set("drive", 0.0)
    p_bp.set("band_low", 1000.0)
    y_bp = p_bp.process(stereo(low))[2048:, 0]
    p_bp.close()
    assert float(np.sqrt(np.mean(y_bp ** 2))) < 0.02, "Band Low HPF did not attenuate 100 Hz"

    # Dynamics: post-shaper compression reduces loud steady level
    loud = sine(440.0, 16384, amp=0.5)
    p_d0 = H.Plugin("hx-drive", SR)
    p_d0.set("drive", 18.0)
    p_d0.set("dynamics", 0.0)
    y_d0 = p_d0.process(stereo(loud))[4096:, 0]
    p_d0.close()

    p_d1 = H.Plugin("hx-drive", SR)
    p_d1.set("drive", 18.0)
    p_d1.set("dynamics", 100.0)
    y_d1 = p_d1.process(stereo(loud))[4096:, 0]
    p_d1.close()
    assert float(np.sqrt(np.mean(y_d1 ** 2))) < 0.7 * float(np.sqrt(np.mean(y_d0 ** 2))), "Dynamics did not compress wet output"
    print("PASS drive_tone_band_dynamics")


def max_step(y):
    return float(np.max(np.abs(np.diff(y.astype(np.float64)))))


def test_filters_switch_on_without_click():
    """A low-pass that is switched on (or toggled) mid-signal starts from the signal: no jump to zero."""
    x = sine(200.0, 48000, amp=0.5)
    sig_step = max_step(x)
    cases = (("hx-redux", "pre_filter", 20000.0, 19000.0), ("hx-redux", "post_filter", 20000.0, 19000.0),
             ("hx-drive", "band_high", 20000.0, 15000.0))
    for name, sym, off, on in cases:
        p = H.Plugin(name, SR)
        p.set("mix", 100.0)
        # toggle every 50 blocks of 64 once the smoothers have settled (block 16 on)
        y = p.process(stereo(x), block=64,
                      on_block=lambda b, st, p=p, sym=sym: p.set(sym, on if b >= 16 and (b // 50) % 2 else off))
        y = y[1024:, 0]
        p.close()
        assert max_step(y) < 2.0 * sig_step, f"{name} {sym} click: step {max_step(y):.4f} (signal {sig_step:.4f})"
    print("PASS filters_switch_on_without_click")


def main():
    test_redux_bit_depth()
    test_redux_dither_and_dc_shift()
    test_redux_downsample_hard()
    test_redux_downsample_soft()
    test_redux_filters_and_bypass()
    test_drive_thd_and_even_harmonics()
    test_drive_ceiling_at_max_drive()
    test_drive_aliasing_4x_vs_naive()
    test_drive_latency_and_dry_bit_exact()
    test_drive_tone_band_dynamics()
    test_filters_switch_on_without_click()
    print("ALL PASS")


if __name__ == "__main__":
    main()
