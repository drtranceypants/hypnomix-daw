#!/usr/bin/env python3
"""LIVE_GAPS.md "Not verified": does RubberBand's keyframe map (LuaAPI::Rubberband::set_mapping)
leave the spans it does not move bit-identical?

  setmapping_check.py [STEM.wav] [WORKDIR]

Builds setmapping_check.cc against Homebrew's RubberBand (the library this fork links), takes
10 s of the Demo vocal stem (a phrase at 2.22-5.81 s), and maps 2.10 s -> 2.13 s and
5.90 s -> 5.93 s with identity anchors at 1.0 s and 6.6 s (the phrase 30 ms later), plus an
identity-only map. Prints, per engine, how much of the unmoved head (0-1 s) and tail (6.6-10 s)
is bit-identical, the largest difference there, the output length, and the phrase's lag.
Exit 0 always: it reports; the conclusion is in the printout.
"""
import os, subprocess, sys
import numpy as np
import soundfile as sf

HERE = os.path.dirname(os.path.abspath(__file__))
STEM = sys.argv[1] if len(sys.argv) > 1 else os.path.expanduser("~/hypnomix-daw/test-sessions/stems/Demo/Vocals.wav")
WORK = sys.argv[2] if len(sys.argv) > 2 else os.path.expanduser("~/hypnomix-daw/test-sessions/warp/setmapping")
os.makedirs(WORK, exist_ok=True)
exe = os.path.join(WORK, "setmapping_check")
subprocess.check_call(["c++", "-std=c++17", "-O2", os.path.join(HERE, "setmapping_check.cc"), "-I/opt/homebrew/include",
                       "-L/opt/homebrew/lib", "-lrubberband", "-lsndfile", "-o", exe])
x, sr = sf.read(STEM, dtype="float32", start=10 * 44100, stop=20 * 44100)
src = os.path.join(WORK, "excerpt.wav")
sf.write(src, x, sr, subtype="FLOAT")

S = lambda t: str(int(round(t * sr)))
moved = [S(1.0), S(1.0), S(2.10), S(2.13), S(5.90), S(5.93), S(6.6), S(6.6)]
ident = [S(1.0), S(1.0), S(6.6), S(6.6)]
names = {0: "R2 default", 1: "R2 percussive (LuaAPI percussive=false)", 2: "R3 finer"}


def lag_ms(y, a, b, rng):
    ref = x[int(a * sr):int(b * sr)].mean(1)
    yy = y.mean(1)
    best = max(range(-rng, rng), key=lambda L: float(np.dot(ref, yy[int(a * sr) + L:int(b * sr) + L])))
    return best / sr * 1000


for eng in (0, 1, 2):
    for drain in ("lua", "full"):
        for label, m in (("moved", moved), ("identity", ident)):
            out = os.path.join(WORK, f"{label}_{eng}_{drain}.wav")
            subprocess.check_call([exe, src, out, str(eng), drain] + m, stdout=subprocess.DEVNULL)
            y, _ = sf.read(out, dtype="float32")
            n = min(len(x), len(y))
            d = np.abs(x[:n] - y[:n]).max(1)

            def span(a, b):
                s = d[int(a * sr):int(b * sr)]
                return f"{np.mean(s == 0) * 100:5.1f}% identical, max diff {s.max():.1e}"
            extra = f", phrase lag {lag_ms(y, 2.5, 5.5, 2000):.2f} ms" if label == "moved" else ""
            print(f"{names[eng]:42s} drain={drain:4s} {label:8s} len {len(y)}/{len(x)} | head {span(0, 1)} | "
                  f"tail {span(6.6, 9.9)}{extra}")
