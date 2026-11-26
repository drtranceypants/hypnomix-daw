#!/usr/bin/env python3
"""The meter stream, track_bounce and the song card, on the Hypnomix engine (Dummy backend).

  python3 hypnomix/tests/meters_test.py [--engine hypnomix/engine/engine-dev] [--port 4935] [--scratch DIR]
                                        [--session DIR_OF_A_REAL_SESSION_TO_COPY] [--seconds 6]

A new session with two known test tones (1 kHz at -20 dBFS with L = R, and 100 Hz at -12 dBFS with R = -L) on
two tracks: MCP meters_stream_info gives the WebSocket; a small WebSocket client (below, stdlib only) checks the
hello / layout / meters messages, the frame rate (and the per-client rate command), the values against the tones
(peak, RMS, momentary / short-term / integrated LUFS, true peak, correlation, the band the tone is in, silence when
stopped), the playhead (sample and rolling), the Hypnomix Probe's readings in the stream, the refusals (a foreign
Origin, a wrong token, plain HTTP), the analysis thread's CPU, track_bounce (a WAV of one track at the tone's
level), and the song card (set, read, kept by session_save across a restart, strict arguments).
With --session it also copies that session and reports the stream's CPU cost on it (all its routes measured).
Everything is written under --scratch (a temp folder by default) and removed at the end unless --keep.
Prints one line per check and "N passed, M failed"; exits 1 on any failure.
"""
import argparse, base64, hashlib, json, math, os, shutil, socket, struct, subprocess, sys, tempfile, time, urllib.request, wave
from pathlib import Path

TOP = Path(__file__).resolve().parents[2]
ok = fail = 0


def check(name, cond, detail=""):
    global ok, fail
    if cond:
        ok += 1
        print(f"ok   - {name}")
    else:
        fail += 1
        print(f"FAIL - {name} {detail}")
    return cond


def near(v, want, tol):
    return v is not None and abs(v - want) <= tol


class MCP:
    def __init__(self, port):
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.n = 0

    def raw(self, name, args=None, timeout=60):
        self.n += 1
        body = json.dumps({"jsonrpc": "2.0", "id": self.n, "method": "tools/call",
                           "params": {"name": name, "arguments": args or {}}}).encode()
        req = urllib.request.Request(self.url, body, {"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return json.loads(r.read())

    def call(self, name, args=None, timeout=60):
        res = self.raw(name, args, timeout)
        if "error" in res:
            raise RuntimeError(f"{name}: {res['error']}")
        r = res["result"]
        if r.get("isError"):
            raise RuntimeError(f"{name}: {r.get('content')}")
        return r.get("structuredContent", r)

    def tools(self):
        body = json.dumps({"jsonrpc": "2.0", "id": 0, "method": "tools/list"}).encode()
        req = urllib.request.Request(self.url, body, {"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=30) as r:
            return json.loads(r.read())["result"]["tools"]


# ---------------------------------------------------------------- a minimal WebSocket client (RFC 6455, no extensions)
GUID = b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11"


class WS:
    def __init__(self, port, path, origin=None, timeout=5.0):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=timeout)
        key = base64.b64encode(os.urandom(16)).decode()
        extra = f"Origin: {origin}\r\n" if origin else ""
        self.sock.sendall((f"GET {path} HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                           f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n{extra}\r\n").encode())
        buf = b""
        while b"\r\n\r\n" not in buf:
            c = self.sock.recv(4096)
            if not c:
                break
            buf += c
        head, _, self.buf = buf.partition(b"\r\n\r\n")
        head = head.decode("latin-1")
        self.status = int(head.split(" ", 2)[1]) if head.startswith("HTTP/") else 0
        want = base64.b64encode(hashlib.sha1(key.encode() + GUID).digest()).decode()
        self.accepted = self.status == 101 and want in head

    def _need(self, n):
        while len(self.buf) < n:
            c = self.sock.recv(1 << 16)
            if not c:
                raise EOFError("closed")
            self.buf += c
        out, self.buf = self.buf[:n], self.buf[n:]
        return out

    def recv(self):
        while True:
            b0, b1 = self._need(2)
            op, n = b0 & 15, b1 & 127
            if n == 126:
                n = int.from_bytes(self._need(2), "big")
            elif n == 127:
                n = int.from_bytes(self._need(8), "big")
            data = self._need(n)
            if op == 8:
                return None
            if op == 9:
                self.send_raw(10, data)
                continue
            if op in (1, 2):
                return json.loads(data)

    def send_raw(self, op, data):
        mask = os.urandom(4)
        n = len(data)
        head = bytes([0x80 | op]) + (bytes([0x80 | n]) if n < 126 else bytes([0x80 | 126]) + n.to_bytes(2, "big"))
        self.sock.sendall(head + mask + bytes(c ^ mask[i % 4] for i, c in enumerate(data)))

    def send(self, obj):
        self.send_raw(1, json.dumps(obj).encode())

    def frames(self, seconds):
        """The meters frames that arrive in `seconds` (other messages kept in self.other)."""
        out, self.other = [], getattr(self, "other", [])
        end = time.time() + seconds
        while time.time() < end:
            self.sock.settimeout(max(0.05, end - time.time()))
            try:
                m = self.recv()
            except (socket.timeout, TimeoutError):
                break
            if m is None:
                break
            (out if m.get("type") == "meters" else self.other).append(m)
        self.sock.settimeout(5)
        return out

    def close(self):
        try:
            self.send_raw(8, b"")
        except OSError:
            pass
        self.sock.close()


# ---------------------------------------------------------------- test tones
def write_tone(path, sr, secs, freq, dbfs, invert_right=False):
    a = 10 ** (dbfs / 20) * 8388607
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(3)
        w.setframerate(sr)
        frames = bytearray()
        for i in range(int(sr * secs)):
            v = int(round(a * math.sin(2 * math.pi * freq * i / sr)))
            r = -v if invert_right else v
            frames += struct.pack("<i", v)[:3] + struct.pack("<i", r)[:3]
        w.writeframes(bytes(frames))


def wav_peak_db(path):
    with wave.open(str(path), "rb") as w:
        n, ch, sw = w.getnframes(), w.getnchannels(), w.getsampwidth()
        data = w.readframes(n)
    if sw == 3:
        vals = (int.from_bytes(data[i:i + 3], "little", signed=True) / 8388608 for i in range(0, len(data), 3))
    elif sw == 2:
        vals = (v / 32768 for v in struct.unpack(f"<{len(data) // 2}h", data))
    else:
        vals = struct.unpack(f"<{len(data) // 4}f", data)
    pk = max((abs(v) for v in vals), default=0)
    return (20 * math.log10(pk) if pk > 0 else -200), n, ch


# ---------------------------------------------------------------- the engine
def start_engine(engine, port, args, log, env=None):
    p = subprocess.Popen([engine, "--backend", "None (Dummy)", "--port", str(port), "--no-websockets",
                          "--parent-pid", str(os.getpid())] + args,
                         stdout=subprocess.PIPE, stderr=open(log, "a"), text=True, env=env)
    t0 = time.time()
    while time.time() - t0 < 120:
        line = p.stdout.readline()
        if not line:
            break
        if line.startswith("HYPNOMIX-ENGINE READY"):
            rate = int(line.split("rate=")[1].split()[0])
            return p, rate
        if line.startswith("HYPNOMIX-ENGINE ERROR"):
            print(line.strip())
            break
    p.kill()
    return None, 0


def stop_engine(p):
    if p and p.poll() is None:
        p.terminate()
        try:
            p.wait(15)
        except subprocess.TimeoutExpired:
            p.kill()


def proc_cpu(pid, seconds):
    """The process's CPU over `seconds`, % of one core (from ps cputime)."""
    def cpu():
        out = subprocess.run(["ps", "-o", "cputime=", "-p", str(pid)], capture_output=True, text=True).stdout.strip()
        parts = [float(x) for x in out.replace("-", ":").split(":")] if out else [0]
        s = 0.0
        for x in parts:
            s = s * 60 + x
        return s
    c0, t0 = cpu(), time.time()
    time.sleep(seconds)
    return 100 * (cpu() - c0) / (time.time() - t0)


def frame_rate(frames):
    """Frames a second by the frames' own timestamps (a backlog queued in the socket does not inflate it)."""
    if len(frames) < 3:
        return 0.0
    secs = (frames[-1]["timeMs"] - frames[0]["timeMs"]) / 1000
    return (len(frames) - 1) / secs if secs > 0 else 0.0


def by_name(frame, name):
    for r in frame.get("routes", []):
        if r.get("name", "").startswith(name):
            return r
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=str(TOP / "hypnomix" / "engine" / "engine-dev"))
    ap.add_argument("--port", type=int, default=4935)
    ap.add_argument("--scratch", default=None)
    ap.add_argument("--session", default=None, help="a real session folder to copy for the CPU check (optional)")
    ap.add_argument("--seconds", type=float, default=6.0)
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    scratch = Path(a.scratch) if a.scratch else Path(tempfile.mkdtemp(prefix="hx-meters-"))
    work = scratch / "meters-test"
    if work.exists():
        shutil.rmtree(work)
    work.mkdir(parents=True)
    log = work / "engine.log"
    sess = work / "Tones"
    eng, sr = start_engine(a.engine, a.port, ["--new", str(sess), "Tones"], log)
    if not check("engine READY", eng is not None):
        return 1
    m = MCP(a.port)
    try:
        names = {t["name"]: t for t in m.tools()}
        for n in ("meters_stream_info", "track_bounce", "session_get_card", "session_set_card"):
            check(f"tools/list has {n}", n in names)
            if n in names:
                check(f"{n}: strict input schema", names[n]["inputSchema"].get("additionalProperties") is False)

        info = m.call("meters_stream_info")
        check("meters_stream_info: running, a loopback ws url with a token",
              info.get("running") and str(info.get("url", "")).startswith("ws://127.0.0.1:") and len(info.get("token") or "") >= 32,
              json.dumps(info))
        wport, tok = info["port"], info["token"]

        # refusals
        w = WS(wport, f"/meters?token={'0' * len(tok)}")
        check("a wrong token is refused", not w.accepted, str(w.status))
        w.sock.close()
        w = WS(wport, f"/meters?token={tok}", origin="http://example.com")
        check("a foreign Origin is refused", not w.accepted, str(w.status))
        w.sock.close()
        w = WS(wport, f"/meters?token={tok}", origin=f"http://127.0.0.1:{a.port + 1}")
        check("a loopback Origin is accepted", w.accepted, str(w.status))
        w.close()
        try:
            urllib.request.urlopen(f"http://127.0.0.1:{wport}/meters?token={tok}", timeout=5)
            check("plain HTTP on the stream port is refused", False)
        except urllib.error.HTTPError as e:
            check("plain HTTP on the stream port is refused", e.code in (400, 403, 404), str(e.code))

        # two tones on two tracks
        t1, t2 = work / "tone-1k-m20.wav", work / "tone-100-m12-anti.wav"
        write_tone(t1, sr, 12, 1000, -20.0)
        write_tone(t2, sr, 12, 100, -12.0, invert_right=True)
        m.call("session_import_audio", {"paths": [str(t1), str(t2)], "mode": "new_tracks"}, timeout=300)
        tl = m.call("tracks_list")
        tl = tl.get("tracks", tl if isinstance(tl, list) else [])
        tr1 = next((t for t in tl if str(t.get("name", "")).startswith("tone-1k")), None)
        tr2 = next((t for t in tl if str(t.get("name", "")).startswith("tone-100")), None)
        check("two tone tracks", tr1 is not None and tr2 is not None, json.dumps(tl)[:300])
        # a Hypnomix Probe on the 1 kHz track (its readings travel in the stream)
        probe_id = None
        try:
            pl = m.call("plugin_list_available", {"search": "Hypnomix Probe"})
            for p in pl.get("plugins", pl if isinstance(pl, list) else []):
                if "Hypnomix Probe" in str(p.get("name", "")):
                    probe_id = p.get("id") or p.get("pluginId")
            if probe_id:
                m.call("plugin_add_by_plugin_id", {"id": str(tr1["id"]), "pluginId": probe_id})
        except RuntimeError as e:
            print("   (probe:", e, ")")
        check("Hypnomix Probe added", probe_id is not None)

        w = WS(wport, f"/meters?token={tok}")
        check("connected", w.accepted, str(w.status))
        hello = w.recv()
        check("hello first: rate, block, bands", hello.get("type") == "hello" and hello.get("rateHz") == 20 and len(hello.get("bandNames", [])) == 8,
              json.dumps(hello)[:300])
        time.sleep(1.5)                     # the next reconcile (once a second) sees the tracks and the probe
        stopped = w.frames(1.0)
        lay = [x for x in w.other if x.get("type") == "layout"]
        check("layout message names the routes", lay and any(r["name"].startswith("tone-1k") for r in lay[-1]["routes"]),
              json.dumps(lay[-1] if lay else None)[:300])
        dev_layout = None
        if lay:
            for r in lay[-1]["routes"]:
                for d in r.get("devices", []):
                    if d["name"].startswith("Hypnomix Probe"):
                        dev_layout = d
        check("layout lists the Probe's readings (no raw sums)", dev_layout is not None and len(dev_layout["outputs"]) >= 10
              and not any(o["label"].lower().startswith("raw") for o in dev_layout["outputs"]),
              json.dumps(dev_layout)[:300] if dev_layout else "")
        check("stopped: rolling false", stopped and not stopped[-1]["rolling"])

        # play from the start
        m.call("transport_goto_start")
        m.call("transport_play")
        time.sleep(0.5)
        t0 = time.time()
        fr = w.frames(a.seconds)
        dt = time.time() - t0
        m.call("transport_stop")
        rate = frame_rate(fr)
        check("about 20 frames a second", 17 <= rate <= 21, f"{rate:.1f} Hz ({len(fr)} in {dt:.1f} s)")
        seqs = [f["seq"] for f in fr]
        check("seq increases", all(b > a_ for a_, b in zip(seqs, seqs[1:])))
        roll = [f for f in fr if f["rolling"]]
        check("rolling while playing", len(roll) >= 0.9 * len(fr), f"{len(roll)}/{len(fr)}")
        if len(roll) > 10:
            s0, s1 = roll[2]["sample"], roll[-1]["sample"]
            secs = (roll[-1]["timeMs"] - roll[2]["timeMs"]) / 1000
            speed = (s1 - s0) / sr / secs if secs > 0 else 0
            # the Dummy backend runs slower than the wall clock on a busy machine, so the check is that the
            # playhead moves and agrees with the engine's own position (the speed against the wall clock is printed)
            print(f"   playhead: {speed:.3f} x the wall clock while rolling")
            check("playhead advances while rolling", s1 > s0 and speed > 0.3, f"{speed:.3f}")
        st = m.call("transport_get_state")
        pos = st.get("sample", st.get("positionSamples", st.get("position_samples")))
        after_stop = w.frames(0.6)
        if pos is not None and after_stop:
            check("stopped: the stream's playhead is the engine's", abs(after_stop[-1]["sample"] - int(pos)) <= sr // 10,
                  f"{after_stop[-1]['sample']} vs {pos}")
        else:
            check("stopped: the stream's playhead is the engine's", False, json.dumps(st)[:300])
        last = fr[-1]
        r1, r2, ms = by_name(last, "tone-1k"), by_name(last, "tone-100"), last.get("master")
        print("   1 kHz track:", json.dumps({k: r1.get(k) for k in ("peakDb", "rmsDb", "momentaryLufs", "shortTermLufs", "integratedLufs", "truePeakDb", "correlation", "bandsDb")}) if r1 else None)
        print("   100 Hz track:", json.dumps({k: r2.get(k) for k in ("peakDb", "rmsDb", "momentaryLufs", "correlation", "bandsDb")}) if r2 else None)
        if check("both tracks and the master in the frame", r1 and r2 and ms):
            check("1 kHz: peak -20.0 dBFS (both channels)", all(near(v, -20.0, 0.2) for v in r1["peakDb"]), str(r1["peakDb"]))
            check("1 kHz: RMS -23.0 dBFS", all(near(v, -23.01, 0.2) for v in r1["rmsDb"]), str(r1["rmsDb"]))
            check("1 kHz: momentary -20.0 LUFS", near(r1["momentaryLufs"], -20.0, 0.3), str(r1["momentaryLufs"]))
            check("1 kHz: short-term -20.0 LUFS", near(r1["shortTermLufs"], -20.0, 0.3), str(r1["shortTermLufs"]))
            check("1 kHz: integrated -20.0 LUFS", near(r1["integratedLufs"], -20.0, 0.3), str(r1["integratedLufs"]))
            check("1 kHz: true peak about -20 dBTP", near(r1["truePeakDb"], -20.0, 0.5), str(r1["truePeakDb"]))
            check("1 kHz: correlation +1", near(r1["correlation"], 1.0, 0.02), str(r1["correlation"]))
            b = r1["bandsDb"]
            check("1 kHz: loudest band is 500 Hz-2 kHz", b and b.index(max(x for x in b if x is not None)) == 4, str(b))
            check("100 Hz: peak -12.0 dBFS", all(near(v, -12.0, 0.2) for v in r2["peakDb"]), str(r2["peakDb"]))
            check("100 Hz anti-phase: correlation -1", near(r2["correlation"], -1.0, 0.02), str(r2["correlation"]))
            check("100 Hz anti-phase: bands of the mid are silent", all(x is None or x < -80 for x in r2["bandsDb"]), str(r2["bandsDb"]))
            check("master: louder than either tone alone", ms["momentaryLufs"] is not None and ms["momentaryLufs"] > -20,
                  str(ms["momentaryLufs"]))
        probe_vals = [d for f in fr for r in f.get("routes", []) for d in r.get("devices", []) if d["name"].startswith("Hypnomix Probe")]
        check("the Probe's readings arrive in the stream", len(probe_vals) >= 3, str(len(probe_vals)))
        if probe_vals and dev_layout:
            lab = {str(o["index"]): o["label"] for o in dev_layout["outputs"]}
            mom = [v for k, v in probe_vals[-1]["values"].items() if "momentary" in lab.get(k, "").lower()]
            check("the Probe's momentary reading: -20 LUFS", mom and near(mom[0], -20.0, 0.5), str(mom))

        # stopped: silence (the meters fall), rolling false
        time.sleep(1.0)
        after = w.frames(1.0)
        r1s = by_name(after[-1], "tone-1k") if after else None
        check("stopped: rolling false and the tone's peak gone", after and not after[-1]["rolling"] and r1s
              and all(v is None or v < -60 for v in r1s["peakDb"]), json.dumps(r1s)[:200] if r1s else "")

        # the per-client rate
        w.send({"rate": 5})
        time.sleep(0.3)
        slow = w.frames(3.0)
        check("{rate:5} gives about 5 frames a second", 3.5 <= frame_rate(slow) <= 6.5, f"{frame_rate(slow):.1f} Hz")
        w2 = WS(wport, f"/meters?token={tok}")
        w2.recv()
        fast = w2.frames(2.0)
        check("another client still gets 20 Hz", 16 <= frame_rate(fast) <= 21, f"{frame_rate(fast):.1f} Hz")
        w2.close()
        w.close()

        info = m.call("meters_stream_info")
        print(f"   stream analysis thread: {info.get('cpuPercent')} % of one core, {info.get('tickMs')} ms per frame, "
              f"{info.get('routesMeasured')} routes, dropped {info.get('droppedFrames')}")
        check("analysis CPU under 5 % of a core (3 routes)", 0 <= info.get("cpuPercent", 99) < 5, str(info.get("cpuPercent")))
        check("no audio dropped by the taps", info.get("droppedFrames") == 0, str(info.get("droppedFrames")))

        # track_bounce: the 1 kHz track, 8 s (the export analysis gives no integrated loudness for a range of a few seconds,
        # like session_export_mix: Ardour's EBU R128 analysis)
        out = work / "bounce-1k.wav"
        try:
            b = m.call("track_bounce", {"track_id": str(tr1["id"]), "path": str(out), "start_samples": 0,
                                        "end_samples": 8 * sr, "wait_ms": 120000}, timeout=180)
            check("track_bounce finished", b.get("state") == "done", json.dumps(b)[:300])
            if out.exists():
                pk, n, ch = wav_peak_db(out)
                check("bounce: stereo, 8 s, peak -20 dBFS", ch == 2 and abs(n - 8 * sr) <= 2 and near(pk, -20.0, 0.2), f"{ch} ch, {n}, {pk:.2f}")
            check("bounce: the analysis says -20 LUFS", near((b.get("analysis") or {}).get("integratedLufs"), -20.0, 0.5),
                  json.dumps(b.get("analysis")))
        except RuntimeError as e:
            check("track_bounce finished", False, str(e))
        r = m.raw("track_bounce", {"track_id": str(tr1["id"]), "path": str(out), "loud": True})
        check("track_bounce: an unknown argument is refused", "error" in r, json.dumps(r)[:200])
        r = m.raw("track_bounce", {"track_id": "999999999", "path": str(out)})
        check("track_bounce: an unknown track is refused", "error" in r)
        for name, end in (("a huge end_samples is refused (no endless bounce)", 1e300), ("a range over 2 hours is refused", sr * 3600 * 3)):
            r = m.raw("track_bounce", {"track_id": str(tr1["id"]), "path": str(out), "start_samples": 0, "end_samples": end})
            if not check("track_bounce: " + name, "error" in r, json.dumps(r)[:200]):
                eng.kill()   # it started a bounce that would fill the disk: stop the engine (the checks after this fail)
                break
        # another track soloed: this one bounces silent, and the reply says why
        try:
            m.call("track_set_solo", {"id": str(tr2["id"]), "value": True})
            time.sleep(0.5)
            b = m.call("track_bounce", {"track_id": str(tr1["id"]), "path": str(work / "bounce-solo.wav"), "start_samples": 0,
                                        "end_samples": sr, "wait_ms": 120000}, timeout=180)
            check("track_bounce: silenced by another track's solo is reported", b.get("silencedBySolo") is True and b.get("muted") is False,
                  json.dumps(b)[:300])
            m.call("track_set_solo", {"id": str(tr2["id"]), "value": False})
            time.sleep(0.5)
        except RuntimeError as e:
            check("track_bounce: silenced by another track's solo is reported", False, str(e))

        # the song card
        c = m.call("session_get_card")
        check("no card at first", c.get("card") is None, json.dumps(c))
        c = m.call("session_set_card", {"key": "A minor", "tempo": 92, "notes": "Hollow: vocal up 1 dB in the chorus\n\"quotes\" ok"})
        check("set_card", (c.get("card") or {}).get("key") == "A minor" and (c.get("card") or {}).get("tempo") == 92, json.dumps(c))
        c = m.call("session_set_card", {"target_lufs": -14, "key": None})
        check("set_card merges, null removes", "key" not in c["card"] and c["card"].get("targetLufs") == -14 and c["card"].get("tempo") == 92, json.dumps(c))
        for bad in ({"tempo": 5}, {"colour": "red"}, {"key": 5 * "x" * 20}, {}):
            r = m.raw("session_set_card", bad)
            check(f"set_card refuses {json.dumps(bad)[:40]}", "error" in r, json.dumps(r)[:200])
        m.call("session_set_card", {"key": "C major"})
        m.call("session_save")
    finally:
        stop_engine(eng)

    # the card survives a restart
    eng, _ = start_engine(a.engine, a.port, [str(sess), "Tones"], log)
    if check("engine READY (reopened)", eng is not None):
        try:
            c = MCP(a.port).call("session_get_card")
            card = c.get("card") or {}
            check("the card is kept in the session file", card.get("key") == "C major" and card.get("tempo") == 92
                  and "vocal up" in card.get("notes", ""), json.dumps(c))
        finally:
            stop_engine(eng)

    # with the stream off, the engine says so
    env = dict(os.environ, HYPNOMIX_METERS="off")
    eng, _ = start_engine(a.engine, a.port, [str(sess), "Tones"], log, env=env)
    if eng:
        try:
            i = MCP(a.port).call("meters_stream_info")
            check("HYPNOMIX_METERS=off: not running, url null", i.get("running") is False and i.get("url") is None, json.dumps(i))
        finally:
            stop_engine(eng)

    # the cost on a real session (all its routes), stream on and off
    if a.session:
        src = Path(a.session).expanduser()
        dst = work / "real"
        shutil.copytree(src, dst, symlinks=True)
        snaps = sorted(dst.glob("*.ardour"))
        snap = snaps[0].stem if snaps else dst.name
        res = {}
        for label, env in (("on", dict(os.environ)), ("off", dict(os.environ, HYPNOMIX_METERS="off"))):
            eng, _ = start_engine(a.engine, a.port, [str(dst), snap], log, env=env)
            if not eng:
                check(f"real session READY (stream {label})", False)
                continue
            try:
                mm = MCP(a.port)
                ws = None
                if label == "on":
                    i = mm.call("meters_stream_info")
                    ws = WS(i["port"], f"/meters?token={i['token']}")
                    ws.recv()
                mm.call("transport_play")
                time.sleep(2)
                if ws:
                    got = ws.frames(4.0)
                    res["rate"] = frame_rate(got)
                    res["routes"] = len(got[-1]["routes"]) if got else 0
                    res["bytes"] = sum(len(json.dumps(g)) for g in got) / max(1, len(got))
                res[label] = proc_cpu(eng.pid, 8.0)
                if label == "on":
                    i = mm.call("meters_stream_info")
                    res["analysis"] = i.get("cpuPercent")
                    res["dropped"] = i.get("droppedFrames")
                mm.call("transport_stop")
                if ws:
                    ws.close()
            finally:
                stop_engine(eng)
        print(f"   real session: {res.get('routes')} routes at {res.get('rate')} Hz, ~{res.get('bytes', 0):.0f} bytes a frame; "
              f"engine CPU {res.get('on', 0):.1f} % with the stream (analysis thread {res.get('analysis')} %), "
              f"{res.get('off', 0):.1f} % without; dropped {res.get('dropped')}")
        check("real session: about 20 Hz with every route", res.get("rate", 0) >= 17 and res.get("routes", 0) >= 2, json.dumps(res))
        check("real session: no audio dropped", res.get("dropped") == 0, json.dumps(res))

    if not a.keep:
        shutil.rmtree(work, ignore_errors=True)
        if not a.scratch:
            shutil.rmtree(scratch, ignore_errors=True)
    print(f"{ok} passed, {fail} failed")
    return 1 if fail else 0


if __name__ == "__main__":
    sys.exit(main())
