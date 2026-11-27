#!/usr/bin/env python3
"""Test Hypnomix Probe / Main / Bass Mono and the mastering-chain actions headlessly.

Runs hypnomix/tests/meters_test.lua in Ardour's Lua interpreter (the Dummy backend's sine inputs), then checks
the readings against a numpy port of the hypnomix meter (the REAPER probe's hypnomix_meter.jsfx-inc, which is the
Live probe's), the chain the action built, Match target, and the CPU each processor costs.

  python3 hypnomix/tests/test_lua_meters.py                 the bundled app's interpreter (Lua fallback meter)
  HM_LUA=build python3 hypnomix/tests/test_lua_meters.py   this tree's build (the C++ meter; after ./waf)

Needs numpy and scipy (the hypnomix venv has them: /Users/.../hypnomix/.venv/bin/python).
"""
import math, os, re, subprocess, sys, tempfile, unittest
from pathlib import Path

import numpy as np
from scipy.signal import lfilter

TREE = Path(os.environ.get("HM_TREE", Path(__file__).resolve().parents[2]))
BUNDLE = Path(os.environ.get("HM_BUNDLE", "~/hypnomix-daw/dist/Hypnomix.app/Contents")).expanduser()
SR = 48000
AMP = np.float32(0.12589)                      # the Dummy backend's -18 dBFS sines


def interpreter():
    """(argv, env) to run a Lua file in Ardour's interpreter, or None."""
    env = dict(os.environ)
    if os.environ.get("HM_LUA") == "build":         # this tree's build, with ardev's environment
        if not (TREE / "build" / "luasession" / "luasession").exists():
            return None
        return ["sh", "-c", 'TOP="$0"; . "$TOP/build/gtk2_ardour/ardev_common_waf.sh"; '
                'exec "$TOP/build/luasession/luasession" "$@"', str(TREE)], env
    exe = BUNDLE / "lib" / "hypnomix9-lua"
    if not exe.exists():
        return None
    env.update(ARDOUR_DATA_PATH=f"{TREE / 'share'}:{BUNDLE / 'Resources'}", ARDOUR_CONFIG_PATH=str(BUNDLE / "Resources"),
               ARDOUR_DLL_PATH=str(BUNDLE / "lib"))
    return [str(exe)], env


# ---------------------------------------------------------------- the reference meter (numpy)
def kweight(x):
    K = math.tan(math.pi * 1681.974450955533 / SR); Q = 0.7071752369554196
    Vh = 10 ** (3.999843853973347 / 20); Vb = Vh ** 0.4996667741545416
    a0 = 1 + K / Q + K * K
    x = lfilter([(Vh + Vb * K / Q + K * K) / a0, 2 * (K * K - Vh) / a0, (Vh - Vb * K / Q + K * K) / a0],
                [1, 2 * (K * K - 1) / a0, (1 - K / Q + K * K) / a0], x)
    K = math.tan(math.pi * 38.13547087602444 / SR); Q = 0.5003270373238773
    a0 = 1 + K / Q + K * K
    return lfilter([1, -2, 1], [1, 2 * (K * K - 1) / a0, (1 - K / Q + K * K) / a0], x)


def xo(x, f):
    w = math.tan(math.pi * min(f, SR * 0.45) / SR)
    p, g = (w - 1) / (w + 1), w / (1 + w)
    K = w; a0 = 1 + K + K * K
    a = [1, 2 * (K * K - 1) / a0, (1 - K + K * K) / a0]
    lo1 = lfilter([g, g], [1, p], x)
    low = lfilter([K * K / a0, 2 * K * K / a0, K * K / a0], a, lo1)
    high = lfilter([1 / a0, -2 / a0, 1 / a0], a, x - lo1)
    return low, high


def reference(L, R, skip=SR * 2, block=4800):
    """The 20 values, averaged over whole blocks after `skip` samples (steady state)."""
    rms = lambda v: float(np.sqrt(np.mean(v[skip:skip + 10 * block] ** 2)))
    kl, kr = kweight(L), kweight(R)
    mid, side = 0.5 * (L + R), 0.5 * (L - R)
    ll, _ = xo(L, 120); lr_, _ = xo(R, 120)
    out = {"kL": rms(kl), "kR": rms(kr), "pL": float(np.abs(L).max()), "pR": float(np.abs(R).max()),
           "rL": rms(L), "rR": rms(R), "mid": rms(mid), "side": rms(side),
           "lr": float(np.mean((L * R)[skip:skip + 10 * block])), "lowL": rms(ll), "lowR": rms(lr_),
           "lowLR": float(np.mean((ll * lr_)[skip:skip + 10 * block]))}
    x = mid
    for i, f in enumerate([60, 120, 250, 500, 2000, 4000, 8000]):
        low, x = xo(x, f)
        out[f"b{i}"] = rms(low)
    out["b7"] = rms(x)
    return out


def sine(f, n=SR * 4):
    t = np.arange(n)
    return (AMP * np.sin(2 * np.pi * f * t / SR)).astype(np.float64)


def db(v):
    return 20 * math.log10(v) if v > 0 else -200.0


# ---------------------------------------------------------------- the test
class LuaMeters(unittest.TestCase):
    out = None

    @classmethod
    def setUpClass(cls):
        run = interpreter()
        if not run:
            raise unittest.SkipTest("no Ardour Lua interpreter (set HM_BUNDLE, or HM_LUA=build)")
        argv, env = run
        tmp = tempfile.mkdtemp(prefix="hm-meters-")
        env.update(HM_DIR=str(Path(tmp) / "session"), HM_SCRIPTS=str(TREE / "share" / "scripts"))
        p = subprocess.run(argv + [str(TREE / "hypnomix" / "tests" / "meters_test.lua")], env=env,
                           capture_output=True, text=True, timeout=300)
        cls.log = p.stdout + p.stderr
        cls.R, cls.S, cls.C = {}, {}, []
        for line in cls.log.splitlines():
            m = re.match(r"R (\S+) (.+)=([-+0-9.eEinfa]+)$", line)
            if m:
                cls.R.setdefault(m.group(1), {})[m.group(2)] = float(m.group(3))
            m = re.match(r"S (.+) ([0-9.]+) ([0-9.]+)$", line)
            if m:
                cls.S.setdefault(m.group(1), []).append((float(m.group(2)), float(m.group(3))))
            if line.startswith("C "):
                cls.C.append(line[2:])
        cls.ok = "\nOK" in cls.log

    def test_00_ran(self):
        self.assertTrue(self.ok, self.log[-3000:])

    def check_raw(self, where, ref):
        got = self.R[where]
        for k, v in ref.items():
            g = got[f"raw {k}"]
            if k in ("lr", "lowLR"):
                self.assertAlmostEqual(g, v, delta=max(1e-4, abs(v) * 0.02), msg=f"{where} {k}")
            elif v > 10 ** (-60 / 20):
                self.assertAlmostEqual(db(g), db(v), delta=0.05, msg=f"{where} {k}: {db(g):.3f} vs {db(v):.3f} dB")
            else:   # far down a filter skirt: the block's phase matters more
                self.assertAlmostEqual(db(g), db(v), delta=1.5, msg=f"{where} {k}: {db(g):.2f} vs {db(v):.2f} dB")

    def test_stereo_probe_matches_reference(self):
        self.check_raw("stereo", reference(sine(1000), sine(500)))

    def test_mono_probe_is_measured_as_both_channels(self):
        self.check_raw("mono", reference(sine(1000), sine(1000)))
        self.assertIn("mono probe channels in=1 out=1", self.C)

    def test_derived_readings(self):
        st = self.R["stereo"]
        ref = reference(sine(1000), sine(500))
        lk = -0.691 + 10 * math.log10(ref["kL"] ** 2 + ref["kR"] ** 2)
        # windows over seconds: a dropout of the Dummy backend on a busy machine shows here, hence 0.15
        for k in ("Momentary LUFS", "Short-term LUFS", "Integrated LUFS"):
            self.assertAlmostEqual(st[k], lk, delta=0.15, msg=k)
        self.assertAlmostEqual(st["Peak dBFS"], -18.0, delta=0.01)
        self.assertAlmostEqual(st["True peak dBTP"], -18.0, delta=0.05)
        self.assertAlmostEqual(st["RMS dBFS"], -21.01, delta=0.15)
        self.assertAlmostEqual(st["Crest dB"], 3.01, delta=0.15)
        self.assertAlmostEqual(st["Correlation"], 0.0, delta=0.01)
        self.assertAlmostEqual(st["Side vs mid dB"], 0.0, delta=0.05)
        self.assertAlmostEqual(self.R["mono"]["Correlation"], 1.0, delta=1e-4)
        self.assertEqual(self.R["mono"]["Side vs mid dB"], -120)
        self.assertGreater(st["Block"], 20)   # ~37 in 4 s; fewer when the machine is busy
        self.assertEqual(st["Playing"], 1)
        for i, name in enumerate(["Sub", "Bass", "Upper bass", "Low-mid", "Mid", "Upper-mid", "Presence"]):
            if ref[f"b{i}"] < 1e-3:   # far down the filter skirts: a dropout's click (busy machine) lands here
                self.assertLess(st[f"{name} dB"], -55, msg=name)
            else:
                self.assertAlmostEqual(st[f"{name} dB"], db(ref[f"b{i}"]), delta=0.15, msg=name)

    def test_main_card_and_readings(self):
        m = self.R["main"]
        self.assertEqual((m["Target LUFS"], m["Ceiling dBTP"], m["Amount %"], m["Match gain dB"]), (-14, -1, 100, 0))
        self.assertAlmostEqual(m["Momentary LUFS"], self.R["stereo"]["Momentary LUFS"], delta=0.02)
        self.assertAlmostEqual(m["Short-term vs target LU"], m["Short-term LUFS"] + 14, delta=0.01)
        self.assertAlmostEqual(m["Max true peak vs ceiling dB"], m["Max true peak dBTP"] + 1, delta=0.01)

    def test_chain_built_in_order_before_main(self):
        order = [c.split(" ", 1)[1] for c in self.C if c.startswith("master[")]
        # Warmth (Hypnomix Saturator, added switched off) sits after the glue when this build has it
        warm = "Hypnomix Saturator" in order
        if warm:
            k = order.index("Hypnomix Saturator")
            self.assertEqual(order[k - 1], "ACE Compressor (stereo)", order)
            order = order[:k] + order[k + 1:]
        names = ["ACE High/Low Pass Filter", "ACE EQ", "ACE Compressor (stereo)", "Width",
                 "ACE Amplifier", "Limiter", "Hypnomix Main", "Fader"]
        # Width and Limiter are the Hypnomix LV2 devices when this build has them (libs/plugins/hx-*.lv2),
        # else the fallbacks the action uses (the Lua bass mono; x42 dpl or ACE Compressor as a peak catcher)
        alt = {"Width": {"Hypnomix Utility", "Hypnomix Bass Mono"},
               "Limiter": {"Hypnomix Limiter", "x42-dpl Digital Peak Limiter Stereo", "ACE Compressor (stereo)"}}
        got = order[-len(names):]
        self.assertEqual(len(got), len(names), order)
        for g, n in zip(got, names):
            self.assertIn(g, alt.get(n, {n}), order)
        if os.environ.get("HM_LUA") == "build":
            self.assertEqual((got[3], got[5]), ("Hypnomix Utility", "Hypnomix Limiter"), order)
            self.assertTrue(warm, "this build has Hypnomix Saturator: the Warmth stage")
            self.assertIn("inactive Hypnomix Saturator", self.C)            # added switched off, as in Live
            self.assertEqual([c for c in self.C if c.startswith("older")], [])  # Range and Auto release were set
        self.assertEqual([c for c in self.C if c.startswith("missed")], [])

    def test_chain_rebuild_replaces_and_respects_no(self):
        order = [c.split(" ", 1)[1] for c in self.C if c.startswith("rebuilt[")]
        self.assertEqual(order.count("ACE Amplifier"), 1, order)
        self.assertEqual(order[-2:], ["Hypnomix Main", "Fader"], order)
        self.assertEqual(len(order), 9 if "Hypnomix Saturator" in order else 8, order)
        self.assertIn("kept true", self.C)

    def test_match_target_lands_on_target(self):
        said = [c for c in self.C if c.startswith("match")]
        self.assertTrue(any("on target" in s for s in said), said)
        self.assertAlmostEqual(self.R["main-after"]["Short-term LUFS"], -14.0, delta=0.4)

    def test_bass_mono_keeps_the_image_above_the_split(self):
        b = self.R["bassmono"]
        self.assertAlmostEqual(b["RMS dBFS"], -21.01, delta=0.1)
        self.assertAlmostEqual(b["Correlation"], 0.0, delta=0.02)
        self.assertAlmostEqual(b["Side vs mid dB"], 0.0, delta=0.1)

    def test_true_peak_between_samples(self):
        """12 kHz at 45 degrees, 0.5 peak: every sample is at 0.354 (-9.03 dBFS), the true peak is -6.02 dBTP."""
        for where in ("direct", "direct-lua"):
            d = self.R[where]
            self.assertAlmostEqual(d["Peak dBFS"], -9.03, delta=0.02, msg=where)
            self.assertAlmostEqual(d["True peak dBTP"], -6.02, delta=0.3, msg=where)
        for k in ("Momentary LUFS", "raw kL", "raw kR", "raw b6", "raw b7"):   # the C++ core and the Lua fallback agree
            self.assertAlmostEqual(self.R["direct"][k], self.R["direct-lua"][k], delta=abs(self.R["direct"][k]) * 1e-3 + 1e-6, msg=k)

    def test_cpu(self):
        """us per 1024-sample period (21.3 ms at 48 kHz), timed in one process for both meters."""
        native = self.R["direct"]["Native meter"] == 1
        us, us_lua = self.S["direct"][0][0], self.S["direct-lua"][0][0]
        print(f"\nProbe dsp_run: {us:.0f} us per 1024 samples = {100 * us / 21333:.2f} % of a core"
              f" ({'C++ meter' if native else 'no C++ meter in this build: Lua fallback'});"
              f" Lua fallback {us_lua:.0f} us = {100 * us_lua / 21333:.2f} %;"
              f" in the engine (get_stats avg) {self.S['probe'][0][0]:.0f} us", file=sys.stderr)
        if native:
            self.assertLess(us, 150)
            self.assertLess(us, us_lua / 4)


class Sources(unittest.TestCase):
    def test_meter_blocks_identical(self):
        d = TREE / "share" / "scripts"
        blk = lambda f: re.search(r"-- >>> hypnomix meter.*?-- <<< hypnomix meter", (d / f).read_text(), re.S).group(0)
        self.assertEqual(blk("hypnomix_probe.lua"), blk("hypnomix_main.lua"))

    def test_names(self):
        d = TREE / "share" / "scripts"
        for f, n in [("hypnomix_probe.lua", "Hypnomix Probe"), ("hypnomix_main.lua", "Hypnomix Main"),
                     ("hypnomix_bass_mono.lua", "Hypnomix Bass Mono"),
                     ("hypnomix_master_chain.lua", "Hypnomix: Build mastering chain"),
                     ("hypnomix_match_target.lua", "Hypnomix: Match target (one round)")]:
            self.assertIn(f'name        = "{n}"', (d / f).read_text(), f)


if __name__ == "__main__":
    unittest.main(verbosity=2)
