"""Shared helpers for the live warp tests (warp_rt_test.py): the engine on the Dummy backend over MCP,
and the synthetic clips the tests warp. No real recordings: every clip is generated here."""
import json
import os
import signal
import socket
import subprocess
import sys
import time
import urllib.request

import numpy as np
import soundfile as sf

SR = 44100


def make_clip(path, seconds, bpm=120.0, seed=7):
    """A stereo test clip: a decaying burst on every beat at `bpm` (accent each bar), a quiet sustained
    two-note pad between bursts, low noise. Sharp onsets measure timing; the pad shows joins and phasing."""
    n = int(seconds * SR)
    t = np.arange(n) / SR
    rng = np.random.default_rng(seed)
    x = np.zeros((n, 2), np.float64)
    x[:, 0] += 0.05 * np.sin(2 * np.pi * 220.0 * t)
    x[:, 1] += 0.05 * np.sin(2 * np.pi * 277.18 * t + 0.3)
    spb = 60.0 / bpm
    tb = np.arange(int(0.09 * SR)) / SR
    env = np.exp(-tb * 35.0)
    k = 0
    while k * spb < seconds - 0.1:
        i = int(round((k * spb + 0.25) * SR))
        f = 880.0 if k % 4 == 0 else 440.0
        b = (0.45 if k % 4 == 0 else 0.3) * np.sin(2 * np.pi * f * tb) * env
        m = min(len(b), n - i)
        if m > 0:
            x[i:i + m, 0] += b[:m]
            x[i:i + m, 1] += 0.8 * b[:m]
        k += 1
    x += rng.normal(0, 0.0005, x.shape)
    sf.write(path, x.astype(np.float32), SR, subtype="FLOAT")
    return x.astype(np.float32)


def burst_times(seconds, bpm=120.0):
    spb = 60.0 / bpm
    out, k = [], 0
    while k * spb < seconds - 0.1:
        out.append(k * spb + 0.25)
        k += 1
    return np.array(out)


def first_cross(y, t, thr=0.08, win=0.1):
    """time of the first sample above thr in [t - win/2, t + win/2) (channel 0)"""
    a = max(0, int(round((t - win / 2) * SR)))
    seg = np.abs(y[a:a + int(win * SR), 0]) > thr
    if not seg.any():
        return None
    return (a + int(np.argmax(seg))) / SR


class Engine:
    def __init__(self, engine, port, logdir, device=None):
        self.engine, self.port, self.logdir, self.device = engine, port, logdir, device
        self.proc = None
        self.n = 0

    def start(self, session, new):
        s = socket.socket()
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            s.bind(("127.0.0.1", self.port))
        except OSError:
            sys.exit(f"port {self.port} is in use: pick another with --port")
        finally:
            s.close()
        args = [self.engine, "--backend", "None (Dummy)", "--port", str(self.port), "--no-websockets", "--rate", str(SR)]
        if self.device:
            args += ["--device", self.device]
        if new:
            args.append("--new")
        args.append(session)
        self.log = os.path.join(self.logdir, "engine.out")
        open(self.log, "a").write("\n==== start %s\n" % session)
        self.proc = subprocess.Popen(args, stdout=open(self.log, "a"), stderr=subprocess.STDOUT)
        t0 = time.time()
        while time.time() - t0 < 120:
            txt = open(self.log).read().split("==== start")[-1]
            if "HYPNOMIX-ENGINE READY" in txt:
                return
            if self.proc.poll() is not None:
                sys.exit("engine exited: " + txt[-800:])
            time.sleep(0.2)
        sys.exit("engine did not get ready")

    def stop(self):
        if self.proc and self.proc.poll() is None:
            self.proc.send_signal(signal.SIGTERM)
            try:
                self.proc.wait(60)
            except subprocess.TimeoutExpired:
                self.proc.kill()
        self.proc = None

    def tool(self, name, args=None, timeout=600):
        self.n += 1
        body = json.dumps({"jsonrpc": "2.0", "id": self.n, "method": "tools/call",
                           "params": {"name": name, "arguments": args or {}}}).encode()
        req = urllib.request.Request(f"http://127.0.0.1:{self.port}/mcp", data=body,
                                     headers={"Content-Type": "application/json", "Accept": "application/json, text/event-stream"})
        r = json.loads(urllib.request.urlopen(req, timeout=timeout).read())
        if "error" in r:
            return None, r["error"].get("message", str(r["error"]))
        res = r.get("result", {})
        if res.get("isError"):
            return None, json.dumps(res)[:600]
        return res.get("structuredContent", res), None

    def must(self, name, args=None, timeout=600):
        r, e = self.tool(name, args, timeout)
        if e:
            self.stop()
            sys.exit(f"{name} failed: {e}")
        return r

    def regions(self, track):
        r = self.must("track_get_regions", {"id": track})
        return r.get("regions", r)

    def bounce(self, track, path, s0, s1, realtime=False):
        args = {"track_id": track, "path": path, "start_samples": int(s0), "end_samples": int(s1), "bit_depth": 32, "wait_ms": 600000}
        if realtime:
            args["realtime"] = True
        b = self.must("track_bounce", args, 700)
        if b.get("state") not in (None, "done") or not os.path.exists(path):
            sys.exit(f"bounce failed: {json.dumps(b)[:400]}")
        return sf.read(path, dtype="float32", always_2d=True)[0]
