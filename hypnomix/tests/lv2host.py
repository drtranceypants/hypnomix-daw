#!/usr/bin/env python3
"""A tiny offline LV2 host (ctypes) for the Hypnomix and ACE plug-ins: no lilv, no GUI, no audio device.

It loads the plug-in binary, reads the port indices from the bundle's .ttl, and runs numpy buffers through it in
blocks, the way Ardour calls run(). Used by test_mastering_plugins.py and test_devices3_plugins.py.

  binary(name)  the built bundle's binary in build/libs/LV2/<name>.lv2/ (after ./waf), else compiles
                libs/plugins/<name>.lv2/<name>.c with cc into a temp dir (the same file waf builds)
  compile_source(src, tag, flags)   compiles one C file with cc (CC_FLAGS: the flags of waf's --optimize build)
  git_source(rev, name)             a plug-in's C source as it was at a git revision ("old sessions sound the same")

A plug-in with several descriptors (ACE Compressor: mono and stereo) is opened with variant="a-comp#stereo" (the
.ttl stem) and index=1 (the descriptor). Audio ports are read from the .ttl: process() takes one column per main
input and returns one per output; a sidechain input (lv2:isSideChain) is fed from process(..., sc=...).
"""
import ctypes as C
import os, re, subprocess, tempfile
from pathlib import Path

import numpy as np

TREE = Path(os.environ.get("HM_TREE", Path(__file__).resolve().parents[2]))
_TMP = None
# the flags of waf's --optimize build ('full-optimization' in compiler_flags_dict), so a cc build behaves the same
CC_FLAGS = ["-O3", "-ffast-math", "-fno-finite-math-only", "-std=c99", "-shared", "-fPIC"]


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


def _tmp():
    global _TMP
    if _TMP is None:
        _TMP = tempfile.mkdtemp(prefix="hx-lv2-")
    return Path(_TMP)


def compile_source(src, tag, flags=None):
    """cc-compile one plug-in C file to <tmp>/<tag>.so (cached per tag)."""
    out = _tmp() / f"{tag}.so"
    if not out.exists():
        inc = ["-I/opt/homebrew/include"] if Path("/opt/homebrew/include").exists() else []
        inc += ["-I" + str(TREE / "libs" / "plugins" / "shared")]
        subprocess.run(["cc", *(flags or ["-O2", "-std=c99", "-shared", "-fPIC"]), *inc, "-o", str(out), str(src),
                        "-lm"], check=True)
    return out


def git_source(rev, name):
    """libs/plugins/<name>.lv2/<name>.c at git revision rev, written to a temp file (None when git cannot)."""
    try:
        txt = subprocess.run(["git", "-C", str(TREE), "show", f"{rev}:libs/plugins/{name}.lv2/{name}.c"],
                             check=True, capture_output=True).stdout
    except Exception:
        return None
    d = _tmp() / f"src-{rev}"
    d.mkdir(exist_ok=True)
    p = d / f"{name}.c"
    p.write_bytes(txt)
    return p


def binary(name):
    """Path to the plug-in binary: this tree's build if there is one, else a fresh cc build of the same source."""
    if os.environ.get("HM_LV2_CC") != "1":
        p = built_binary(name)
        if p:
            return p
    return compile_source(TREE / "libs" / "plugins" / f"{name}.lv2" / f"{name}.c", name)


def built_binary(name, lv2dir=None):
    """The waf-built binary in lv2dir (default this tree's build/libs/LV2), or None."""
    d = Path(lv2dir) if lv2dir else TREE / "build" / "libs" / "LV2"
    for ext in (".dylib", ".so", ".dll"):
        p = d / f"{name}.lv2" / f"{name}{ext}"
        if p.exists():
            return p
    return None


def _ttl(name, variant=None):
    return (TREE / "libs" / "plugins" / f"{name}.lv2" / f"{variant or name}.ttl.in").read_text()


def ports(name, variant=None):
    """{symbol: index} from the bundle's .ttl.in."""
    out = {}
    for blk in _ttl(name, variant).split("lv2:index ")[1:]:
        out[re.search(r'lv2:symbol "([^"]+)"', blk).group(1)] = int(re.match(r"(\d+)", blk).group(1))
    return out


def defaults(name, variant=None):
    out = {}
    for blk in _ttl(name, variant).split("lv2:index ")[1:]:
        sym = re.search(r'lv2:symbol "([^"]+)"', blk).group(1)
        d = re.search(r"lv2:default ([-\d.]+)", blk.split("]", 1)[0])
        if d:
            out[sym] = float(d.group(1))
    return out


def audio_ports(name, variant=None):
    """(main inputs, sidechain inputs, outputs): audio port symbols in index order. A port's type is written
    before its lv2:index, i.e. at the end of the previous split."""
    parts = _ttl(name, variant).split("lv2:index ")
    ins, sc, outs = [], [], []
    for k in range(1, len(parts)):
        head = parts[k - 1].rsplit("[", 1)[-1]
        blk = parts[k].split("]", 1)[0]
        if "AudioPort" not in head:
            continue
        sym = re.search(r'lv2:symbol "([^"]+)"', blk).group(1)
        if "OutputPort" in head:
            outs.append(sym)
        elif "isSideChain" in blk:
            sc.append(sym)
        else:
            ins.append(sym)
    return ins, sc, outs


class Plugin:
    """One instance. set(symbol, value) between process() calls; read(symbol) for output controls.

    name      the bundle (libs/plugins/<name>.lv2) and its binary's name
    variant   the .ttl stem when it is not <name> (e.g. "a-comp#stereo")
    index     the descriptor to open (lv2_descriptor(index))
    lib       a binary to load instead of binary(name) (an older build, a cc build of an older source)
    known     connect only these control symbols (an older binary that has fewer ports)
    """

    def __init__(self, name, sr, audio=None, variant=None, index=0, lib=None, known=None):
        self.lib = C.CDLL(str(lib or binary(name)))
        self.lib.lv2_descriptor.restype = C.POINTER(_Descriptor)
        self.d = self.lib.lv2_descriptor(index).contents
        self.sr = sr
        feats = (C.c_void_p * 1)(None)
        self.h = self.d.instantiate(C.pointer(self.d), sr, b"", feats)
        assert self.h, "instantiate failed"
        self.idx = ports(name, variant)
        ins, sc, outs = audio_ports(name, variant)
        if audio:                                   # the original form: (inputs..., outputs...), half each
            ins, outs = list(audio[:len(audio) // 2]), list(audio[len(audio) // 2:])
        self.ins, self.sc, self.outs = ins, sc, outs
        self.audio = tuple(ins + sc + outs)
        self.ctl = {s: (C.c_float * 1)(v) for s, v in defaults(name, variant).items()}
        for s, i in self.idx.items():
            if s in self.audio or (known is not None and s not in known):
                continue
            if s not in self.ctl:
                self.ctl[s] = (C.c_float * 1)(0.0)
            self.d.connect_port(self.h, i, C.cast(self.ctl[s], C.c_void_p))
        self.d.activate(self.h)

    def set(self, sym, v):
        self.ctl[sym][0] = float(v)

    def read(self, sym):
        return float(self.ctl[sym][0])

    def process(self, x, block=512, on_block=None, sc=None, after_block=None):
        """x: (n, inputs) float array (1-D for a mono plug-in). Returns (n, outputs) float32.
        on_block(i, start) is called before each block, after_block(i, start, m) after it (to read outputs)."""
        x = np.ascontiguousarray(x, dtype=np.float32)
        if x.ndim == 1:
            x = x[:, None]
        n = len(x)
        assert x.shape[1] == len(self.ins), f"{x.shape[1]} input columns for {len(self.ins)} inputs"
        out = np.zeros((n, len(self.outs)), np.float32)
        ib = [np.zeros(block, np.float32) for _ in self.ins]
        sb = [np.zeros(block, np.float32) for _ in self.sc]
        ob = [np.zeros(block, np.float32) for _ in self.outs]
        if sc is not None:
            sc = np.ascontiguousarray(sc, dtype=np.float32)
            if sc.ndim == 1:
                sc = sc[:, None]
        for bufs, syms in ((ib, self.ins), (sb, self.sc), (ob, self.outs)):
            for buf, s in zip(bufs, syms):
                self.d.connect_port(self.h, self.idx[s], buf.ctypes.data_as(C.c_void_p))
        for b, st in enumerate(range(0, n, block)):
            m = min(block, n - st)
            if on_block:
                on_block(b, st)
            for c, buf in enumerate(ib):
                buf[:m] = x[st:st + m, c]
            for c, buf in enumerate(sb):
                buf[:m] = sc[st:st + m, c] if sc is not None else 0.0
            self.d.run(self.h, m)
            for c, buf in enumerate(ob):
                out[st:st + m, c] = buf[:m]
            if after_block:
                after_block(b, st, m)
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
