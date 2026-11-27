#!/usr/bin/env python3
"""Offline tests of the tone, glue and warmth devices: ACE EQ's high-pass/low-pass bands (a-eq.lv2), ACE
Compressor's Range, Auto release and Mix (a-comp.lv2, mono and stereo) and Hypnomix Saturator (hx-saturator.lv2).

Runs the real plug-in binaries through lv2host.py (ctypes, the same run() calls Ardour makes) on test signals.

Old sessions must sound the same: the new ports are appended and their defaults run the original code. That is
checked against the plug-in as it was before this change (OLD_REV), output compared bit for bit:
  default            OLD_REV's source and this tree's source, both compiled with cc and waf's --optimize flags
  HM_OLD_LV2=<dir>   an older build's LV2 folder (e.g. another worktree's build/libs/LV2) against this tree's
                     build/libs/LV2 (after ./waf)

  python hypnomix/tests/test_eq_comp_saturator.py        (the hypnomix venv: numpy + scipy)
"""
import math, os, re, subprocess, sys, time, unittest
from pathlib import Path

import numpy as np
from scipy.signal import butter, sosfilt

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lv2host  # noqa: E402

OLD_REV = os.environ.get("HM_OLD_REV", "c05b888357")     # the last commit before the new ports
NEW_EQ = {"hpon", "hpfreq", "hpslope", "lpon", "lpfreq", "lpslope"}
NEW_COMP = {"range", "autorel", "mix"}
LAT = 48                                                  # Hypnomix Saturator's latency


def db(x):
    return 20 * math.log10(max(float(x), 1e-30))


def dc_blocked(x, sr, hz=3.0):
    """Hypnomix Saturator's DC blocker (one pole at 3 Hz), in float64"""
    from scipy.signal import lfilter
    r = 1 - 2 * math.pi * hz / sr
    return lfilter([1, -1], [1, -r], np.asarray(x, np.float64), axis=0)


def rms(x):
    return float(np.sqrt(np.mean(np.asarray(x, np.float64) ** 2)))


def noise(n, ch=2, seed=1, amp=0.1):
    r = np.random.default_rng(seed)
    return (r.standard_normal((n, ch)) * amp).astype(np.float32)


def sine(f, n, sr, amp=0.5, ch=1, phase=0.0):
    t = np.arange(n) / sr
    y = (amp * np.sin(2 * math.pi * f * t + phase)).astype(np.float32)
    return np.stack([y] * ch, 1) if ch > 1 else y


_LIBS = {}


def old_and_new(name):
    """(old binary, new binary) for the null tests, or a reason string when they cannot be had."""
    if name in _LIBS:
        return _LIBS[name]
    olddir = os.environ.get("HM_OLD_LV2")
    if olddir:
        old, new = lv2host.built_binary(name, olddir), lv2host.built_binary(name)
        res = (old, new) if old and new else f"no {name} binary in {olddir} or in this tree's build"
    else:
        src = lv2host.git_source(OLD_REV, name)
        if not src:
            res = f"git cannot show {name} at {OLD_REV}"
        else:
            old = lv2host.compile_source(src, f"{name}-old", lv2host.CC_FLAGS)
            new = lv2host.compile_source(lv2host.TREE / "libs" / "plugins" / f"{name}.lv2" / f"{name}.c",
                                         f"{name}-new", lv2host.CC_FLAGS)
            res = (old, new)
    _LIBS[name] = res
    return res


# ====================================================================== ACE EQ: high-pass / low-pass
class EqCuts(unittest.TestCase):
    SR = 48000

    def plug(self, sr=None, **kw):
        p = lv2host.Plugin("a-eq", sr or self.SR)
        for k, v in kw.items():
            p.set(k, v)
        return p

    def gain_db(self, p, f, sr=None):
        sr = sr or self.SR
        x = sine(f, sr, sr, 0.25)
        y = p.process(x)[:, 0]
        return db(rms(y[sr // 2:]) / rms(x[sr // 2:]))

    @staticmethod
    def bilinear_butterworth_db(f, fc, sr, order, highpass):
        """the exact response of the plug-in's design: Butterworth, bilinear transform, prewarped at fc"""
        w = math.tan(math.pi * f / sr) / math.tan(math.pi * fc / sr)
        r = w ** (2 * order)
        return -10 * math.log10(1 + (1 / r if highpass else r))

    def test_old_sessions_are_bit_identical(self):
        """Every original setting, new ports at their defaults: the output equals the previous plug-in's, bit for
        bit, also while gains, frequencies and the enable switch move (the smoothing path)."""
        libs = old_and_new("a-eq")
        if isinstance(libs, str):
            self.skipTest(libs)
        old_lib, new_lib = libs
        sr = self.SR
        x = noise(sr * 3, ch=1, seed=4)[:, 0] + sine(97, sr * 3, sr, 0.2)
        settings = [{}, dict(freql=90, gl=3, freq1=300, g1=-4, bw1=1.5, freq2=3000, g2=2, freq4=8000, g4=5,
                             freqh=10000, gh=-2, master=1.5),
                    dict(gl=-12, gh=12, g3=6, filtog2=0, master=-3)]
        known = set(lv2host.ports("a-eq")) - NEW_EQ
        for st in settings:
            ys = []
            for lib, kn in ((old_lib, known), (new_lib, None)):
                p = lv2host.Plugin("a-eq", sr, lib=lib, known=kn)
                for k, v in st.items():
                    p.set(k, v)

                def move(b, start, p=p):
                    if start >= sr:
                        p.set("g1", 6); p.set("freq1", 1200)
                    if start >= 2 * sr:
                        p.set("enable", 0)
                ys.append(p.process(x, block=256, on_block=move))
            np.testing.assert_array_equal(ys[0], ys[1], err_msg=str(st))

    def test_off_by_default(self):
        d = lv2host.defaults("a-eq")
        self.assertEqual((d["hpon"], d["lpon"]), (0, 0))
        self.assertEqual(lv2host.ports("a-eq")["hpon"], 26)          # appended after the original 26 ports

    def test_slopes_minus3_at_frequency_and_one_octave_out(self):
        for kind, fc in (("hp", 200.0), ("lp", 2000.0)):
            for slope, order in ((12, 2), (24, 4), (48, 8)):
                p = self.plug(**{kind + "on": 1, kind + "freq": fc, kind + "slope": slope})
                at = self.gain_db(p, fc)
                octave = fc / 2 if kind == "hp" else fc * 2
                p = self.plug(**{kind + "on": 1, kind + "freq": fc, kind + "slope": slope})
                out = self.gain_db(p, octave)
                exact = self.bilinear_butterworth_db(octave, fc, self.SR, order, kind == "hp")
                msg = f"{kind} {slope} dB/oct at {fc} Hz: {at:.2f} dB at fc, {out:.2f} dB one octave out"
                self.assertAlmostEqual(at, -3.01, delta=0.05, msg=msg)
                self.assertAlmostEqual(out, exact, delta=0.05, msg=msg)
                self.assertAlmostEqual(out, -slope, delta=0.15 * slope, msg=msg)    # about 12/24/48 dB down
                # and nothing in the pass band moves: two octaves inside is within 0.1 dB
                p = self.plug(**{kind + "on": 1, kind + "freq": fc, kind + "slope": slope})
                inside = self.gain_db(p, fc * 4 if kind == "hp" else fc / 4)
                self.assertGreater(inside, -0.1 if slope > 12 else -0.3, msg)

    def test_low_cut_25hz_like_the_chain(self):
        """the Live chain's low cut (12 dB/oct at 25 Hz) on the EQ itself: rumble down, the bass untouched"""
        p = self.plug(hpon=1, hpfreq=25, hpslope=12)
        self.assertLess(self.gain_db(p, 10), -15)
        p = self.plug(hpon=1, hpfreq=25, hpslope=12)
        self.assertGreater(self.gain_db(p, 100), -0.3)

    def test_both_bands_and_the_bells_together(self):
        p = self.plug(hpon=1, hpfreq=100, hpslope=24, lpon=1, lpfreq=8000, lpslope=24, freq2=1000, g2=6, bw2=1)
        self.assertAlmostEqual(self.gain_db(p, 1000), 6.0, delta=0.3)
        p = self.plug(hpon=1, hpfreq=100, hpslope=24, lpon=1, lpfreq=8000, lpslope=24)
        self.assertAlmostEqual(self.gain_db(p, 100), -3.01, delta=0.1)
        p = self.plug(hpon=1, hpfreq=100, hpslope=24, lpon=1, lpfreq=8000, lpslope=24)
        self.assertAlmostEqual(self.gain_db(p, 8000), -3.01, delta=0.1)

    def test_switches_and_slope_changes_do_not_click(self):
        """High-pass switched on, its slope changed twice and the low-pass switched on and off while a sine plays:
        no sample-to-sample step above what the sine itself can do."""
        sr = self.SR
        x = sine(440, sr * 3, sr, 0.5)
        p = self.plug(hpfreq=300)
        ev = {sr // 2: ("hpon", 1), sr: ("hpslope", 48), 3 * sr // 2: ("hpslope", 24), 2 * sr: ("lpon", 1),
              5 * sr // 2: ("lpon", 0)}

        def flip(b, st):
            for at, (k, v) in ev.items():
                if st <= at < st + 64:
                    p.set(k, v)
        y = p.process(x, block=64, on_block=flip)[:, 0]
        bound = 2 * math.pi * 440 / sr * 0.5 * 1.3
        self.assertLess(float(np.max(np.abs(np.diff(y)))), bound)
        # and it settles to the filtered level: 24 dB/oct at 300 Hz takes 440 Hz down by a known amount
        exact = self.bilinear_butterworth_db(440, 300, sr, 4, True)
        self.assertAlmostEqual(db(rms(y[-sr // 4:]) / rms(x[-sr // 4:])), exact, delta=0.1)

    def test_frequency_sweep_is_smooth_and_lands(self):
        sr = self.SR
        x = noise(sr * 2, ch=1, seed=8)[:, 0]
        p = self.plug(hpon=1, hpfreq=20, hpslope=24)
        y = p.process(x, block=128, on_block=lambda b, st: p.set("hpfreq", 2000) if st >= sr // 2 else None)
        self.assertTrue(np.all(np.isfinite(y)))
        q = self.plug(hpon=1, hpfreq=2000, hpslope=24)
        z = q.process(x, block=128)
        np.testing.assert_allclose(y[-sr // 2:], z[-sr // 2:], atol=1e-5)

    def test_disable_fades_the_cuts_out(self):
        sr = self.SR
        p = self.plug(hpon=1, hpfreq=1000, hpslope=48)
        x = sine(250, sr * 2, sr, 0.5)
        y = p.process(x, on_block=lambda b, st: p.set("enable", 0) if st >= sr else None)[:, 0]
        self.assertLess(db(rms(y[sr // 2:sr]) / 0.3536), -40)
        self.assertAlmostEqual(db(rms(y[-sr // 4:]) / rms(x[-sr // 4:])), 0.0, delta=0.05)

    def test_high_sample_rate_and_limits(self):
        for sr in (44100, 96000):
            p = self.plug(sr=sr, lpon=1, lpfreq=20000, lpslope=48)        # near (or over) Nyquist: limited, stable
            y = p.process(noise(sr, ch=1)[:, 0])
            self.assertTrue(np.all(np.isfinite(y)))
            p = self.plug(sr=sr, hpon=1, hpfreq=10, hpslope=48)
            self.assertTrue(np.all(np.isfinite(p.process(noise(sr, ch=1)[:, 0]))))


# ====================================================================== ACE Compressor: Range, Auto, Mix
class CompExtras(unittest.TestCase):
    SR = 48000

    def stereo(self, **kw):
        p = lv2host.Plugin("a-comp", self.SR, variant="a-comp#stereo", index=1)
        for k, v in kw.items():
            p.set(k, v)
        return p

    def mono(self, **kw):
        p = lv2host.Plugin("a-comp", self.SR)
        for k, v in kw.items():
            p.set(k, v)
        return p

    def gr_trace(self, p, x, sc=None, block=64):
        gr = []
        y = p.process(x, block=block, sc=sc, after_block=lambda b, st, m: gr.append(p.read("gr")))
        return y, np.array(gr)

    def test_port_indices(self):
        st, mo = lv2host.ports("a-comp", "a-comp#stereo"), lv2host.ports("a-comp")
        self.assertEqual([st[s] for s in ("range", "autorel", "mix")], [16, 17, 18])
        self.assertEqual([mo[s] for s in ("range", "autorel", "mix")], [14, 15, 16])
        d = lv2host.defaults("a-comp", "a-comp#stereo")
        self.assertEqual((d["range"], d["autorel"], d["mix"]), (60, 0, 100))

    def test_old_sessions_are_bit_identical(self):
        """mono and stereo, sidechain on and off, settings moving: the previous plug-in's output bit for bit"""
        libs = old_and_new("a-comp")
        if isinstance(libs, str):
            self.skipTest(libs)
        sr = self.SR
        x2 = noise(sr * 3, seed=2, amp=0.3) * np.linspace(0.2, 2.0, sr * 3, dtype=np.float32)[:, None]
        key = sine(3, sr * 3, sr, 0.9)
        cases = [({}, None), (dict(att=5, rel=200, kn=4, rat=6, thr=-24, mak=6), None),
                 (dict(att=1, rel=50, rat=20, thr=-30, sidech=1), key)]
        for variant, index, x in (("a-comp#stereo", 1, x2), (None, 0, x2[:, 0])):
            known = set(lv2host.ports("a-comp", variant)) - NEW_COMP
            for st, sc in cases:
                ys, grs = [], []
                for lib, kn in ((libs[0], known), (libs[1], None)):
                    p = lv2host.Plugin("a-comp", sr, variant=variant, index=index, lib=lib, known=kn)
                    for k, v in st.items():
                        p.set(k, v)

                    def move(b, start, p=p):
                        if start >= sr:
                            p.set("thr", -18); p.set("mak", 3)
                        if start >= 2 * sr:
                            p.set("enable", 0)
                    gr = []
                    y = p.process(x, block=200, sc=sc, on_block=move,
                                  after_block=lambda b, s0, m, p=p, gr=gr: gr.append(p.read("gr")))
                    ys.append(y); grs.append(gr)
                np.testing.assert_array_equal(ys[0], ys[1], err_msg=f"{variant} {st}")
                self.assertEqual(grs[0], grs[1])

    def test_range_caps_gain_reduction(self):
        sr = self.SR
        x = sine(440, sr * 2, sr, 0.9, ch=2)
        free = None
        for rng in (60, 12, 6, 3, 1, 0):
            p = self.stereo(thr=-40, rat=20, att=1, rel=50, range=rng)
            y, gr = self.gr_trace(p, x)
            held = db(rms(y[sr:]) / rms(x[sr:]))
            if rng == 60:
                free = max(gr)
                self.assertGreater(free, 30)                    # off: ratio 20 into -40 dB takes ~35 dB
            else:
                self.assertLessEqual(max(gr), rng + 1e-4, f"Range {rng}")
                self.assertAlmostEqual(held, -rng, delta=0.05 + 0.01 * rng, msg=f"Range {rng}: {held:.2f} dB")

    def test_range_with_auto_release_and_sidechain(self):
        sr = self.SR
        x = sine(220, sr * 2, sr, 0.3, ch=2)
        key = sine(55, sr * 2, sr, 0.95)
        p = self.stereo(thr=-30, rat=10, sidech=1, range=4, autorel=1)
        y, gr = self.gr_trace(p, x, sc=key)
        self.assertLessEqual(max(gr), 4 + 1e-4)
        self.assertGreater(max(gr), 3.5)

    def test_mix_zero_is_the_dry_signal(self):
        sr = self.SR
        x = noise(sr * 2, seed=6, amp=0.5)
        for p, xx in ((self.stereo(thr=-40, rat=20, mak=12, mix=0), x), (self.mono(thr=-40, rat=20, mix=0), x[:, 0])):
            y = p.process(xx)
            np.testing.assert_array_equal(y.reshape(xx.shape), xx)

    def test_mix_blends_in_phase(self):
        """Mix 50 % = half the compressed signal (with makeup) plus half the dry one, sample for sample"""
        sr = self.SR
        x = noise(sr * 2, seed=7, amp=0.4)
        wet = self.stereo(thr=-30, rat=8, mak=6).process(x)
        half = self.stereo(thr=-30, rat=8, mak=6, mix=50).process(x)
        np.testing.assert_allclose(half, 0.5 * x + 0.5 * wet, atol=2e-6)

    def test_mix_moves_without_steps(self):
        sr = self.SR
        x = sine(330, sr * 2, sr, 0.8, ch=2)
        p = self.stereo(thr=-40, rat=20, mak=0)
        y = p.process(x, block=64, on_block=lambda b, st: p.set("mix", 0 if st >= sr else 100))
        bound = 2 * math.pi * 330 / sr * 0.8 * 1.2
        self.assertLess(float(np.max(np.abs(np.diff(y[sr // 2:, 0])))), bound)
        np.testing.assert_array_equal(y[-sr // 4:], x[-sr // 4:])            # lands exactly on dry

    def test_auto_release_is_program_dependent(self):
        """After a short peak the reduction lets go quickly; after a long loud passage it lets go slowly (no pump
        on dense material). With Auto off the release is the same either way."""
        sr = self.SR

        def recovery(dur, **kw):
            n = int(sr * (dur + 3))
            x = np.full((n, 2), 0.02, np.float32)
            loud = sine(200, int(dur * sr), sr, 0.9, ch=2)
            x[:len(loud)] += loud
            p = self.stereo(thr=-30, rat=6, att=5, **kw)
            _, gr = self.gr_trace(p, x, block=48)                   # 1 ms per reading
            end = int(dur * 1000)
            top = gr[end - 1]
            below = np.nonzero(gr[end:] < 0.25 * top)[0]
            return (below[0] if len(below) else 3000), top

        short_auto, top_s = recovery(0.03, autorel=1)
        long_auto, top_l = recovery(2.0, autorel=1)
        short_man, _ = recovery(0.03, rel=150)
        long_man, _ = recovery(2.0, rel=150)
        print(f"\n  Auto release: 75 % recovered {short_auto} ms after a 30 ms peak, {long_auto} ms after 2 s "
              f"(manual 150 ms: {short_man} / {long_man} ms)")
        self.assertGreater(top_s, 3); self.assertGreater(top_l, 10)
        self.assertLess(short_auto, 150)
        self.assertGreater(long_auto, 3 * short_auto)
        self.assertGreater(long_auto, 400)
        self.assertLess(abs(long_man - short_man), 40)

    def test_auto_release_switching_is_continuous(self):
        sr = self.SR
        x = sine(300, sr * 3, sr, 0.9, ch=2)
        p = self.stereo(thr=-30, rat=6)
        gr = []
        p.process(x, block=64, on_block=lambda b, st: p.set("autorel", 1 if sr <= st < 2 * sr else 0),
                      after_block=lambda b, st, m: gr.append(p.read("gr")))
        self.assertLess(float(np.max(np.abs(np.diff(gr[10:])))), 1.0)

    def test_no_latency(self):
        """Range, Auto and Mix add no latency: an impulse comes out where it went in"""
        sr = self.SR
        x = np.zeros((sr, 2), np.float32)
        x[1000] = 0.5
        y = self.stereo(range=3, autorel=1, mix=50, thr=-60, rat=4).process(x)
        self.assertEqual(int(np.argmax(np.abs(y[:, 0]))), 1000)

    def test_cpu(self):
        x = noise(self.SR * 20)
        p = self.stereo(thr=-20, rat=4, range=6, autorel=1, mix=70)
        t0 = time.perf_counter(); p.process(x, block=1024); el = time.perf_counter() - t0
        print(f"\n  ACE Compressor (Range, Auto, Mix): {el / 20 * 100:.3f} % of one core (incl. the Python host)")
        self.assertLess(el / 20, 0.02)


# ====================================================================== Hypnomix Saturator
class Saturator(unittest.TestCase):
    SR = 48000

    def plug(self, sr=None, **kw):
        p = lv2host.Plugin("hx-saturator", sr or self.SR)
        for k, v in kw.items():
            p.set(k, v)
        return p

    @staticmethod
    def spectrum(y, sr, f0, nharm=40):
        """(harmonics / fundamental dB, everything else / fundamental dB): Blackman-Harris over one second"""
        seg = np.asarray(y[-sr:], np.float64)
        n = len(seg)
        k = np.arange(n)
        w = 0.35875 - 0.48829 * np.cos(2 * np.pi * k / n) + 0.14128 * np.cos(4 * np.pi * k / n) \
            - 0.01168 * np.cos(6 * np.pi * k / n)
        S = np.abs(np.fft.rfft(seg * w)) ** 2
        fr = np.fft.rfftfreq(n, 1 / sr)
        mask_h = np.zeros(len(S), bool)
        fund = S[np.abs(fr - f0) <= 8].sum()
        for h in range(2, nharm):
            if h * f0 < sr / 2 - 10:
                mask_h |= np.abs(fr - h * f0) <= 8
        fund_mask = np.abs(fr - f0) <= 8
        harm = S[mask_h].sum()
        rest = S[~mask_h & ~fund_mask & (fr > 20)].sum()
        return 10 * math.log10(harm / fund + 1e-30), 10 * math.log10(rest / fund + 1e-30)

    def test_latency_reported_and_mix_zero_is_the_delayed_input(self):
        for sr in (44100, 48000, 96000):
            p = self.plug(sr=sr, drive=24, curve=2, mix=0)
            x = noise(sr, seed=3, amp=0.5)
            y = p.process(x)
            self.assertEqual(p.read("latency"), LAT)
            np.testing.assert_array_equal(y[LAT:], x[:-LAT])
            self.assertEqual(float(np.max(np.abs(y[:LAT]))), 0.0)

    def test_bypass_is_the_delayed_input(self):
        sr = self.SR
        x = noise(sr * 2, seed=5, amp=0.3)
        p = self.plug(drive=20, enable=0)
        y = p.process(x)
        np.testing.assert_array_equal(y[LAT:], x[:-LAT])

    def test_low_level_is_clean_and_in_time(self):
        """Hard Clip under its clip level, no drive: the input delayed by 48 samples through the 3 Hz DC blocker,
        to the oversampling filter's pass-band ripple"""
        sr = self.SR
        x = sosfilt(butter(12, 16000, "lowpass", fs=sr, output="sos"), noise(sr * 2, seed=9, amp=0.05), axis=0)
        x = x.astype(np.float32)
        y = self.plug(curve=2).process(x)
        ref = dc_blocked(x, sr)
        err = y[LAT + sr // 2:] - ref[sr // 2:-LAT]
        self.assertLess(db(rms(err) / rms(x)), -70)                     # the FIR's pass-band ripple
        s = sine(1000, sr * 2, sr, 0.3, ch=2)
        y = self.plug(curve=2).process(s)
        self.assertLess(db(rms(y[LAT + sr:] - dc_blocked(s, sr)[sr:-LAT]) / rms(s)), -70)

    def test_thd_rises_with_drive(self):
        sr = self.SR
        x = sine(1234.5, sr * 2, sr, 0.5, ch=2)
        for curve in (0, 1, 2):
            thd = []
            for drive in (0, 6, 12, 24, 36):
                y = self.plug(curve=curve, drive=drive).process(x)[:, 0]
                thd.append(self.spectrum(y, sr, 1234.5)[0])
            print(f"\n  curve {curve}: THD " + ", ".join(f"{d} dB drive {t:.1f} dB" for d, t in zip((0, 6, 12, 24, 36), thd)))
            for a, b in zip(thd, thd[1:]):
                self.assertGreater(b, a - 0.2, f"curve {curve}: {thd}")
            self.assertGreater(thd[-1] - thd[0], 20 if curve != 2 else 100)
            self.assertGreater(thd[-1], -10)

    def test_output_stays_under_the_ceiling(self):
        """Mix 100 %, Output 0 dB: the output never reaches 0 dBFS at any drive, curve, rate or signal"""
        for sr in (44100, 48000, 96000):
            sigs = [sine(f, sr, sr, 0.9, ch=2, phase=0.3) for f in (60, 1000, 5000, 11025, 17000)]
            sigs.append(noise(sr, seed=11, amp=0.8))
            for curve in (0, 1, 2):
                for drive in (0, 12, 36):
                    for x in sigs:
                        y = self.plug(sr=sr, curve=curve, drive=drive).process(x)
                        self.assertLess(float(np.max(np.abs(y))), 1.0, f"{sr} curve {curve} drive {drive}")

    def test_oversampling_keeps_aliasing_down(self):
        """The same curve at 1x (no oversampling) folds far more energy back into the audio band"""
        sr = self.SR
        f0 = 2345.6
        x = sine(f0, sr * 2, sr, 0.5)
        for curve, fn in ((1, np.tanh), (2, lambda u: np.clip(u, -1, 1))):
            for drive in (12, 24):
                y = self.plug(curve=curve, drive=drive).process(np.stack([x, x], 1))[:, 0]
                naive = fn(x.astype(np.float64) * 10 ** (drive / 20))
                _, alias = self.spectrum(y, sr, f0)
                _, alias_naive = self.spectrum(naive, sr, f0)
                print(f"\n  curve {curve} drive {drive}: aliasing {alias:.1f} dB (1x: {alias_naive:.1f} dB)")
                self.assertLess(alias, alias_naive - 15)
                self.assertLess(alias, -40 if drive == 12 else -35)

    def test_dc_safe(self):
        """an asymmetric wave clipped hard: no DC offset comes out (and a DC input is not passed on wet)"""
        sr = self.SR
        t = np.arange(sr * 3) / sr
        a = (0.4 * np.sin(2 * math.pi * 100 * t) + 0.35 * np.sin(2 * math.pi * 200 * t + 0.6)).astype(np.float32)
        for drive in (6, 18):
            y = self.plug(curve=2, drive=drive).process(np.stack([a, a], 1))[:, 0]
            shift = abs(float(np.mean(np.clip(a * 10 ** (drive / 20), -0.8414, 0.8414))))   # the curve alone
            left = abs(float(np.mean(y[-sr:])))
            print(f"\n  DC: Hard Clip +{drive} dB of an asymmetric wave shifts it by {shift:.4f}; out {left:.5f}")
            self.assertGreater(shift, 0.01)
            # what is left is the safety knee rounding the (shifted) flat tops: a small part of it
            self.assertLess(left, max(0.1 * shift, 1e-4))
        y = self.plug(curve=1).process(np.full((sr * 3, 2), 0.3, np.float32))
        self.assertLess(abs(float(np.mean(y[-sr // 2:]))), 1e-3)

    def test_moves_without_zipper(self):
        """drive 0 -> 24 dB, the curve switched twice, output and mix moved, mid-signal: no steps"""
        sr = self.SR
        x = sine(220, sr * 2, sr, 0.3, ch=2)
        p = self.plug(curve=0)
        ev = {sr // 4: ("drive", 24), sr // 2: ("curve", 2), 3 * sr // 4: ("curve", 1), sr: ("output", -12),
              5 * sr // 4: ("mix", 30)}

        def flip(b, st):
            for at, (k, v) in ev.items():
                if st <= at < st + 64:
                    p.set(k, v)
        y = p.process(x, block=64, on_block=flip)[:, 0]
        # the steepest a fully squared 220 Hz wave at 0 dBFS can move per sample after band-limiting
        bound = 2 * math.pi * 20000 / sr * 1.0
        self.assertLess(float(np.max(np.abs(np.diff(y)))), bound)
        jumps = np.abs(np.diff(y[sr // 4:sr // 4 + sr // 50]))
        self.assertLess(float(np.max(jumps)), 0.25)

    def test_block_size_does_not_matter(self):
        sr = self.SR
        x = noise(sr, seed=12, amp=0.6)
        a = self.plug(drive=12, curve=1, mix=60).process(x, block=1)
        b = self.plug(drive=12, curve=1, mix=60).process(x, block=1024)
        np.testing.assert_array_equal(a, b)

    def test_output_gain(self):
        sr = self.SR
        x = sine(1000, sr * 2, sr, 0.1, ch=2)
        y0 = self.plug(curve=2).process(x)
        y1 = self.plug(curve=2, output=-6).process(x)
        np.testing.assert_allclose(y1, y0 * 10 ** (-6 / 20), atol=1e-6)

    def test_cpu(self):
        x = noise(self.SR * 10, amp=0.5)
        p = self.plug(drive=12, curve=1, mix=80)
        t0 = time.perf_counter(); p.process(x, block=1024); el = time.perf_counter() - t0
        print(f"\n  Hypnomix Saturator: {el / 10 * 100:.3f} % of one core at 48 kHz stereo (incl. the Python host)")
        self.assertLess(el / 10, 0.05)


# ====================================================================== the chain's controls
class ChainLabels(unittest.TestCase):
    """The mastering chain (share/scripts/hypnomix_master_chain.lua, hypnomix/tools/hypnomix_devices_mcp.py) finds
    controls by label and Ardour numbers them in port order: every label it sets is still there, at the same n."""

    def labels(self, name, variant=None):
        ttl = lv2host._ttl(name, variant)
        out = []
        for blk in ttl.split("lv2:index ")[1:]:
            blk = blk.split("]", 1)[0]
            nm = re.search(r'lv2:name "([^"]+)"', blk)
            out.append(nm.group(1) if nm else None)
        return out

    def test_chain_labels_exist_and_keep_their_numbers(self):
        lua = (lv2host.TREE / "share" / "scripts" / "hypnomix_master_chain.lua").read_text()
        for name, variant, uri in (("a-eq", None, "urn:ardour:a-eq"), ("a-comp", "a-comp#stereo", "urn:ardour:a-comp#stereo"),
                                   ("hx-saturator", None, "urn:hypnomix:saturator")):
            now = self.labels(name, variant)
            blk = lua.split(f'lv2 = "{uri}"', 1)
            self.assertEqual(len(blk), 2, f"{uri} not in the chain")
            used = re.findall(r'\{ "([^"]+)", ', re.split(r"stage = |fallback = ", blk[1], 1)[0])
            self.assertGreater(len(used), 3, uri)
            for label in used:
                self.assertIn(label, now, f"{uri}: the chain sets {label!r}")
            try:
                old = subprocess.run(["git", "-C", str(lv2host.TREE), "show",
                                      f"{OLD_REV}:libs/plugins/{name}.lv2/{variant or name}.ttl.in"],
                                     check=True, capture_output=True, text=True).stdout
            except Exception:
                continue
            old_labels = []
            for b in old.split("lv2:index ")[1:]:
                nm = re.search(r'lv2:name "([^"]+)"', b.split("]", 1)[0])
                old_labels.append(nm.group(1) if nm else None)
            self.assertEqual(now[:len(old_labels)], old_labels, f"{name}: the original ports moved")


if __name__ == "__main__":
    unittest.main(verbosity=2)
