#!/usr/bin/env python3
"""A tiny offline LV2 host (ctypes) for the Hypnomix plug-ins: no lilv, no GUI, no audio device.

It loads the plug-in binary, reads the port indices from the bundle's .ttl, and runs numpy buffers through it in
blocks, the way Ardour calls run(). Used by test_mastering_plugins.py.

  binary(name)  the built bundle's binary in build/libs/LV2/<name>.lv2/ (after ./waf), else compiles
                libs/plugins/<name>.lv2/<name>.c with cc into a temp dir (the same file waf builds)
"""
import ctypes as C
import os, re, subprocess, tempfile
from pathlib import Path

import numpy as np

TREE = Path(os.environ.get("HM_TREE", Path(__file__).resolve().parents[2]))
_TMP = None


class _Descriptor(C.Structure):
    pass


_Handle = C.c_void_p
_Descriptor._fields_ = [
    ("URI", C.c_char_p),
    ("instantiate", C.CFUNCTYPE(_Handle, C.POINTER(_Descriptor), C.c_double, C.c_char_p, C.POINTER(C.c_void_p))),
    ("connect_port", C.CFUNCTYPE(None, _Handle, C.c_uint32, C.c_void_p)),
    ("activate", C.CFUNCTYPE(None, _Handle)),
    ("run", C.CFUNCTYPE(None, _Handle, C.c_uint32)),
    ("deactivate", C.c_void_p),
    ("cleanup", C.CFUNCTYPE(None, _Handle)),
    ("extension_data", C.c_void_p),
]


def binary(name):
    """Path to the plug-in binary: this tree's build if there is one, else a fresh cc build of the same source."""
    global _TMP
    for ext in (".dylib", ".so", ".dll"):
        p = TREE / "build" / "libs" / "LV2" / f"{name}.lv2" / f"{name}{ext}"
        if p.exists() and os.environ.get("HM_LV2_CC") != "1":
            return p
    if _TMP is None:
        _TMP = tempfile.mkdtemp(prefix="hx-lv2-")
    out = Path(_TMP) / f"{name}.so"
    if not out.exists():
        inc = ["-I/opt/homebrew/include"] if Path("/opt/homebrew/include").exists() else []
        subprocess.run(["cc", "-O2", "-std=c99", "-shared", "-fPIC", *inc, "-o", str(out),
                        str(TREE / "libs" / "plugins" / f"{name}.lv2" / f"{name}.c"), "-lm"], check=True)
    return out


def ports(name):
    """{symbol: index} from the bundle's .ttl.in."""
    ttl = (TREE / "libs" / "plugins" / f"{name}.lv2" / f"{name}.ttl.in").read_text()
    return {s: int(i) for i, s in re.findall(r'lv2:index (\d+) ;\s*lv2:(?:name "[^"]*" ;\s*lv2:)?symbol "([^"]+)"', ttl)}


def defaults(name):
    ttl = (TREE / "libs" / "plugins" / f"{name}.lv2" / f"{name}.ttl.in").read_text()
    out = {}
    for blk in ttl.split("lv2:index ")[1:]:
        sym = re.search(r'lv2:symbol "([^"]+)"', blk).group(1)
        d = re.search(r"lv2:default ([-\d.]+)", blk)
        if d:
            out[sym] = float(d.group(1))
    return out


class Plugin:
    """One instance. set(symbol, value) between process() calls; read(symbol) for output controls."""

    def __init__(self, name, sr, audio=("in_l", "in_r", "out_l", "out_r")):
        self.lib = C.CDLL(str(binary(name)))
        self.lib.lv2_descriptor.restype = C.POINTER(_Descriptor)
        self.d = self.lib.lv2_descriptor(0).contents
        self.sr = sr
        feats = (C.c_void_p * 1)(None)
        self.h = self.d.instantiate(C.pointer(self.d), sr, b"", feats)
        assert self.h, "instantiate failed"
        self.idx = ports(name)
        self.audio = audio
        self.ctl = {s: (C.c_float * 1)(v) for s, v in defaults(name).items()}
        for s, i in self.idx.items():
            if s in audio:
                continue
            if s not in self.ctl:
                self.ctl[s] = (C.c_float * 1)(0.0)
            self.d.connect_port(self.h, i, C.cast(self.ctl[s], C.c_void_p))
        self.d.activate(self.h)

    def set(self, sym, v):
        self.ctl[sym][0] = float(v)

    def read(self, sym):
        return float(self.ctl[sym][0])

    def process(self, x, block=512, on_block=None):
        """x: (n, 2) float array. Returns (n, 2) float32. on_block(i, start) is called before each block."""
        x = np.ascontiguousarray(x, dtype=np.float32)
        n = len(x)
        out = np.zeros_like(x)
        il, ir = np.zeros(block, np.float32), np.zeros(block, np.float32)
        ol, orr = np.zeros(block, np.float32), np.zeros(block, np.float32)
        for buf, s in ((il, "in_l"), (ir, "in_r"), (ol, "out_l"), (orr, "out_r")):
            self.d.connect_port(self.h, self.idx[s], buf.ctypes.data_as(C.c_void_p))
        for b, st in enumerate(range(0, n, block)):
            m = min(block, n - st)
            if on_block:
                on_block(b, st)
            il[:m], ir[:m] = x[st:st + m, 0], x[st:st + m, 1]
            self.d.run(self.h, m)
            out[st:st + m, 0], out[st:st + m, 1] = ol[:m], orr[:m]
        return out

    def close(self):
        if self.h:
            self.d.cleanup(self.h)
            self.h = None

    def __del__(self):
        try:
            self.close()
        except Exception:
            pass
