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


def compile_source(src, tag, flags=None, libs=None):
    """cc-compile one plug-in C file to <tmp>/<tag>.so (cached per tag)."""
    out = _tmp() / f"{tag}.so"
    if not out.exists():
        inc = ["-I/opt/homebrew/include"] if Path("/opt/homebrew/include").exists() else []
        libdirs = ["-L/opt/homebrew/lib"] if Path("/opt/homebrew/lib").exists() else []
        inc += ["-I" + str(TREE / "libs" / "plugins" / "shared")]
        subprocess.run(["cc", *(flags or ["-O2", "-std=c99", "-shared", "-fPIC"]), *inc, *libdirs, "-o", str(out), str(src),
                        "-lm", *(libs or [])], check=True)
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


# ---------------------------------------------------------------------------
# Minimal LV2 URID + Worker + Atom Sequence + State host for instrument tests
# ---------------------------------------------------------------------------

class _LV2Feature(C.Structure):
    _fields_ = [("URI", C.c_char_p), ("data", C.c_void_p)]


_URID_MAP_FN = C.CFUNCTYPE(C.c_uint32, C.c_void_p, C.c_char_p)
_WORK_SCHED_FN = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_uint32, C.c_void_p)
_WORK_RESP_FN = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_uint32, C.c_void_p)
_WORK_FN = C.CFUNCTYPE(C.c_int, _Handle, _WORK_RESP_FN, C.c_void_p, C.c_uint32, C.c_void_p)
_WORK_RESPONSE_FN = C.CFUNCTYPE(C.c_int, _Handle, C.c_uint32, C.c_void_p)
_STATE_STORE_FN = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_uint32, C.c_void_p, C.c_size_t, C.c_uint32, C.c_uint32)
_STATE_RETRIEVE_FN = C.CFUNCTYPE(C.c_void_p, C.c_void_p, C.c_uint32, C.POINTER(C.c_size_t),
                                 C.POINTER(C.c_uint32), C.POINTER(C.c_uint32))
_STATE_SAVE_FN = C.CFUNCTYPE(C.c_int, _Handle, _STATE_STORE_FN, C.c_void_p, C.c_uint32, C.POINTER(C.c_void_p))
_STATE_RESTORE_FN = C.CFUNCTYPE(C.c_int, _Handle, _STATE_RETRIEVE_FN, C.c_void_p, C.c_uint32, C.POINTER(C.c_void_p))


class _URIDMap(C.Structure):
    _fields_ = [("handle", C.c_void_p), ("map", _URID_MAP_FN)]


class _WorkerSchedule(C.Structure):
    _fields_ = [("handle", C.c_void_p), ("schedule_work", _WORK_SCHED_FN)]


class _WorkerInterface(C.Structure):
    _fields_ = [("work", _WORK_FN), ("work_response", _WORK_RESPONSE_FN), ("end_run", C.c_void_p)]


class _StateInterface(C.Structure):
    _fields_ = [("save", _STATE_SAVE_FN), ("restore", _STATE_RESTORE_FN)]


def _pad8(n):
    return (n + 7) & ~7


class InstrumentPlugin:
    """Offline LV2 host with URID map, Worker schedule, Atom Sequence (MIDI + patch:Set), and State."""

    def __init__(self, name, sr=48000.0, lib=None, libs=None):
        import struct
        self._struct = struct
        if lib is None:
            p = built_binary(name) if os.environ.get("HM_LV2_CC") != "1" else None
            lib = p or compile_source(TREE / "libs" / "plugins" / f"{name}.lv2" / f"{name}.c", name, libs=libs)
        self.lib = C.CDLL(str(lib))
        self.lib.lv2_descriptor.restype = C.POINTER(_Descriptor)
        self.d = self.lib.lv2_descriptor(0).contents
        self.sr = sr

        self._uris = {}
        self._next_urid = 1
        self._work_q = []

        def _map_uri(_handle, uri_b):
            u = uri_b.decode("utf-8")
            if u not in self._uris:
                self._uris[u] = self._next_urid
                self._next_urid += 1
            return self._uris[u]

        def _sched_work(_handle, size, data):
            self._work_q.append(C.string_at(data, size))
            return 0

        self._map_cb = _URID_MAP_FN(_map_uri)
        self._sched_cb = _WORK_SCHED_FN(_sched_work)
        self._urid_map = _URIDMap(None, self._map_cb)
        self._worker_sched = _WorkerSchedule(None, self._sched_cb)

        self._f_urid = _LV2Feature(b"http://lv2plug.in/ns/ext/urid#map", C.cast(C.pointer(self._urid_map), C.c_void_p))
        self._f_work = _LV2Feature(b"http://lv2plug.in/ns/ext/worker#schedule",
                                   C.cast(C.pointer(self._worker_sched), C.c_void_p))
        feats = (C.c_void_p * 3)(C.cast(C.pointer(self._f_urid), C.c_void_p),
                                 C.cast(C.pointer(self._f_work), C.c_void_p), None)
        self.h = self.d.instantiate(C.pointer(self.d), sr, b"", feats)
        assert self.h, "instantiate failed"

        ext_fn = C.CFUNCTYPE(C.c_void_p, C.c_char_p)(self.d.extension_data)
        wptr = ext_fn(b"http://lv2plug.in/ns/ext/worker#interface")
        self._worker_iface = C.cast(wptr, C.POINTER(_WorkerInterface)).contents if wptr else None
        sptr = ext_fn(b"http://lv2plug.in/ns/ext/state#interface")
        self._state_iface = C.cast(sptr, C.POINTER(_StateInterface)).contents if sptr else None

        self.idx = ports(name)
        _, _, self.outs = audio_ports(name)
        self.ctl = {s: (C.c_float * 1)(v) for s, v in defaults(name).items()}
        for s, i in self.idx.items():
            if s in self.outs or s in ("control", "notify"):
                continue
            if s not in self.ctl:
                self.ctl[s] = (C.c_float * 1)(0.0)
            self.d.connect_port(self.h, i, C.cast(self.ctl[s], C.c_void_p))

        self._ctrl_buf = (C.c_uint8 * 8192)()
        self._notify_buf = (C.c_uint8 * 8192)()
        if "control" in self.idx:
            self.d.connect_port(self.h, self.idx["control"], C.cast(self._ctrl_buf, C.c_void_p))
        if "notify" in self.idx:
            self.d.connect_port(self.h, self.idx["notify"], C.cast(self._notify_buf, C.c_void_p))

        self.d.activate(self.h)

    def urid(self, uri):
        return self._map_cb(None, uri.encode("utf-8"))

    def set(self, sym, v):
        self.ctl[sym][0] = float(v)

    def flush_work(self):
        if not self._worker_iface:
            return
        responses = []

        def _respond(_handle, size, data):
            responses.append(C.string_at(data, size))
            return 0

        resp_cb = _WORK_RESP_FN(_respond)
        while self._work_q:
            q = self._work_q
            self._work_q = []
            for item in q:
                buf = C.create_string_buffer(item, len(item))
                self._worker_iface.work(self.h, resp_cb, None, len(item), C.cast(buf, C.c_void_p))
            for r in responses:
                rbuf = C.create_string_buffer(r, len(r))
                self._worker_iface.work_response(self.h, len(r), C.cast(rbuf, C.c_void_p))
            responses.clear()

    def _write_seq(self, events):
        """events: list of (frame, type_urid, body_bytes)"""
        st = self._struct
        body = bytearray(st.pack("<II", 0, 0))  # unit=0, pad=0
        for frame, t_urid, payload in events:
            body += st.pack("<qII", frame, len(payload), t_urid)
            body += payload
            pad = _pad8(len(payload)) - len(payload)
            if pad:
                body += b"\x00" * pad
        hdr = st.pack("<II", len(body), self.urid("http://lv2plug.in/ns/ext/atom#Sequence"))
        raw = hdr + bytes(body)
        C.memmove(self._ctrl_buf, raw, len(raw))
        # reset notify capacity
        nhdr = st.pack("<II", 8192 - 8, self.urid("http://lv2plug.in/ns/ext/atom#Chunk"))
        C.memmove(self._notify_buf, nhdr, len(nhdr))

    def patch_set_path(self, prop_uri, path):
        st = self._struct
        u_obj = self.urid("http://lv2plug.in/ns/ext/atom#Object")
        u_urid = self.urid("http://lv2plug.in/ns/ext/atom#URID")
        u_path = self.urid("http://lv2plug.in/ns/ext/atom#Path")
        u_pset = self.urid("http://lv2plug.in/ns/ext/patch#Set")
        u_pprop = self.urid("http://lv2plug.in/ns/ext/patch#property")
        u_pval = self.urid("http://lv2plug.in/ns/ext/patch#value")
        u_key = self.urid(prop_uri)

        path_b = path.encode("utf-8") + b"\x00"
        # Object body: id(0), otype(patch:Set), then 2 properties
        ob = bytearray(st.pack("<II", 0, u_pset))
        # Property 1: patch:property = URID(u_key)
        ob += st.pack("<IIII", u_pprop, 0, 4, u_urid) + st.pack("<I", u_key) + b"\x00\x00\x00\x00"
        # Property 2: patch:value = Path(path_b)
        ob += st.pack("<IIII", u_pval, 0, len(path_b), u_path) + path_b
        pad = _pad8(len(path_b)) - len(path_b)
        if pad:
            ob += b"\x00" * pad

        self._write_seq([(0, u_obj, bytes(ob))])
        obufs = [np.zeros(64, np.float32) for _ in self.outs]
        for buf, s in zip(obufs, self.outs):
            self.d.connect_port(self.h, self.idx[s], buf.ctypes.data_as(C.c_void_p))
        self.d.run(self.h, 64)
        self.flush_work()

    def run_midi(self, n_samples, events=(), block=512):
        """events: list of (abs_frame, bytes). Returns (n_samples, len(outs)) float32."""
        u_midi = self.urid("http://lv2plug.in/ns/ext/midi#MidiEvent")
        out = np.zeros((n_samples, len(self.outs)), np.float32)
        ob = [np.zeros(block, np.float32) for _ in self.outs]
        for buf, s in zip(ob, self.outs):
            self.d.connect_port(self.h, self.idx[s], buf.ctypes.data_as(C.c_void_p))
        ev_list = sorted(events, key=lambda e: e[0])
        ei = 0
        for st_f in range(0, n_samples, block):
            m = min(block, n_samples - st_f)
            blk_ev = []
            while ei < len(ev_list) and ev_list[ei][0] < st_f + m:
                blk_ev.append((ev_list[ei][0] - st_f, u_midi, ev_list[ei][1]))
                ei += 1
            self._write_seq(blk_ev)
            self.d.run(self.h, m)
            for c, buf in enumerate(ob):
                out[st_f:st_f + m, c] = buf[:m]
        return out

    def save_state(self):
        saved = {}

        def _store(_h, key, value, size, type_u, flags):
            saved[key] = (C.string_at(value, size), type_u, flags)
            return 0

        cb = _STATE_STORE_FN(_store)
        feats = (C.c_void_p * 1)(None)
        self._state_iface.save(self.h, cb, None, 0, feats)
        return saved

    def restore_state(self, saved):
        keep = []

        def _retrieve(_h, key, size_p, type_p, flags_p):
            if key not in saved:
                return None
            data, type_u, flags = saved[key]
            buf = C.create_string_buffer(data, len(data))
            keep.append(buf)
            size_p[0] = len(data)
            type_p[0] = type_u
            flags_p[0] = flags
            return C.cast(buf, C.c_void_p).value

        cb = _STATE_RETRIEVE_FN(_retrieve)
        feats = (C.c_void_p * 1)(None)
        self._state_iface.restore(self.h, cb, None, 0, feats)
        # a plug-in may hand the restore to its worker (hx-sampler does): run it like a host would
        self.flush_work()

    def close(self):
        if self.h:
            self.d.cleanup(self.h)
            self.h = None

    def __del__(self):
        try:
            self.close()
        except Exception:
            pass
