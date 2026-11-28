#!/usr/bin/env python3
"""Live device taps (spectrum, dynamics, frequency response) over the meter stream (port 5170).

  python3 hypnomix/tests/device_taps_test.py [--engine hypnomix/engine/engine-dev] [--port 5170] [--scratch DIR]

Tests:
  (a) 1 kHz sine through ACE EQ with -12 dB cut at 1 kHz: post bin nearest 1 kHz is 9..15 dB below pre bin.
  (b) Loud signal into ACE Compressor: reported gr matches the plug-in's gain-reduction output port within 1 dB.
  (c) device_response for that EQ shows the -12 dB cut within 1 dB at 1 kHz; 'no response' for ACE Compressor.
  (d) Watching 4 devices while playing adds under 1% CPU over not watching (measured and printed).
  Plus: no 'devices' key when unwatched, cap at 8 watched devices, unwatch removes tap.
"""
import argparse, base64, hashlib, json, math, os, shutil, socket, subprocess, sys, tempfile, time, urllib.request, wave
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


class MCP:
    def __init__(self, port):
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.n = 0

    def raw(self, name, args=None, timeout=60):
        self.n += 1
        body = json.dumps({
            "jsonrpc": "2.0", "id": self.n, "method": "tools/call",
            "params": {"name": name, "arguments": args or {}}
        }).encode()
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


GUID = b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11"


class WS:
    def __init__(self, port, path, timeout=5.0):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=timeout)
        key = base64.b64encode(os.urandom(16)).decode()
        self.sock.sendall((
            f"GET {path} HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\nUpgrade: websocket\r\n"
            f"Connection: Upgrade\r\nSec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n"
        ).encode())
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

    def frames(self, seconds):
        out = []
        end = time.time() + seconds
        while time.time() < end:
            self.sock.settimeout(max(0.05, end - time.time()))
            try:
                m = self.recv()
            except (socket.timeout, TimeoutError):
                break
            if m is None:
                break
            if m.get("type") == "meters":
                out.append(m)
        self.sock.settimeout(5)
        return out

    def close(self):
        try:
            self.send_raw(8, b"")
        except OSError:
            pass
        self.sock.close()


def write_tone(path, sr, secs, freq, dbfs):
    a = 10 ** (dbfs / 20.0) * 8388607.0
    n = int(sr * secs)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(3)
        w.setframerate(sr)
        frames = bytearray(n * 6)
        for i in range(n):
            v = int(round(a * math.sin(2.0 * math.pi * freq * i / sr)))
            b = v.to_bytes(3, "little", signed=True)
            off = i * 6
            frames[off:off + 3] = b
            frames[off + 3:off + 6] = b
        w.writeframes(bytes(frames))


def start_engine(engine, port, session_dir, env):
    log = session_dir.parent / "engine.log"
    p = subprocess.Popen(
        [str(engine), "--new", "--backend", "None (Dummy)", "--port", str(port),
         "--parent-pid", str(os.getpid()), str(session_dir), "DeviceTaps"],
        stdout=open(log, "w"), stderr=subprocess.STDOUT, env=env
    )
    for _ in range(120):
        if log.exists() and "HYPNOMIX-ENGINE READY" in log.read_text(errors="ignore"):
            return p, log
        if p.poll() is not None:
            raise RuntimeError(f"engine exited early ({p.returncode}):\n{log.read_text(errors='ignore')[-2000:]}")
        time.sleep(0.25)
    p.kill()
    raise RuntimeError(f"engine did not become ready:\n{log.read_text(errors='ignore')[-2000:]}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=str(TOP / "hypnomix/engine/engine-dev"))
    ap.add_argument("--port", type=int, default=5170)
    ap.add_argument("--scratch", default=None)
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    scr = Path(args.scratch) if args.scratch else Path(tempfile.mkdtemp(prefix="hx-devtaps-"))
    scr.mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    env["HOME"] = str(scr / "home")
    env["HYPNOMIX_HOME"] = str(scr / "hx-home")
    env["HYPNOMIX_APP_HOME"] = str(scr / "hx-app")
    env["HYPNOMIX_DISKCARE"] = "off"
    for k in ("HOME", "HYPNOMIX_HOME", "HYPNOMIX_APP_HOME"):
        Path(env[k]).mkdir(parents=True, exist_ok=True)

    sr = 48000
    tone_eq = scr / "tone_1k_m12.wav"
    tone_comp = scr / "tone_1k_m3.wav"
    write_tone(tone_eq, sr, 20.0, 1000.0, -12.0)
    write_tone(tone_comp, sr, 20.0, 1000.0, -3.0)

    proc, log = start_engine(args.engine, args.port, scr / "session", env)
    ws = None
    try:
        mcp = MCP(args.port)
        info = mcp.call("meters_stream_info")
        check("meter stream running", info.get("running") is True, str(info))
        ws = WS(info["port"], f"/meters?token={info['token']}")
        check("websocket connected", ws.accepted)

        # Frame without watched devices has no 'devices' key
        f0 = ws.frames(0.4)
        check("no devices key when unwatched", bool(f0) and all("devices" not in f for f in f0))

        # Import 4 tracks so we can test EQ, Compressor, and 4-device CPU overhead
        tone_e1 = scr / "tone_extra1.wav"
        tone_e2 = scr / "tone_extra2.wav"
        shutil.copy(tone_eq, tone_e1)
        shutil.copy(tone_comp, tone_e2)
        mcp.call("session_import_audio",
                 {"paths": [str(tone_eq), str(tone_comp), str(tone_e1), str(tone_e2)], "mode": "new_tracks"},
                 timeout=120)
        tracks = [t for t in mcp.call("tracks_list").get("tracks", []) if not t.get("isMaster")]
        by_name = {t["name"]: str(t["id"]) for t in tracks}
        t_eq = by_name["tone_1k_m12"]
        t_comp = by_name["tone_1k_m3"]
        t_extra1 = by_name["tone_extra1"]
        t_extra2 = by_name["tone_extra2"]

        # Discover exact pluginIds for ACE EQ and ACE Compressor
        avail = mcp.call("plugin_list_available").get("plugins", [])
        def _pid(p):
            return p.get("pluginId") or p.get("id")
        pid_eq = next((_pid(p) for p in avail if p.get("name") == "ACE EQ" or "a-eq" in str(_pid(p) or "")), None)
        pid_comp = next((_pid(p) for p in avail if p.get("name") == "ACE Compressor (stereo)" or "a-comp#stereo" in str(_pid(p) or "")), None)
        if not pid_comp:
            pid_comp = next((_pid(p) for p in avail if p.get("name") == "ACE Compressor" or "a-comp" in str(_pid(p) or "")), None)
        assert pid_eq and pid_comp, f"missing ACE plugins: eq={pid_eq} comp={pid_comp} sample={avail[:3]}"

        # Add ACE EQ on t_eq with -12 dB cut at 1 kHz (band 2: freq=5, gain=6, bw=7, enable=19)
        mcp.call("plugin_add", {"id": t_eq, "pluginId": pid_eq})
        mcp.call("plugin_set_parameter", {"id": t_eq, "pluginIndex": 0, "parameterIndex": 5, "value": 1000.0})
        mcp.call("plugin_set_parameter", {"id": t_eq, "pluginIndex": 0, "parameterIndex": 6, "value": -12.0})
        mcp.call("plugin_set_parameter", {"id": t_eq, "pluginIndex": 0, "parameterIndex": 7, "value": 1.0})
        mcp.call("plugin_set_parameter", {"id": t_eq, "pluginIndex": 0, "parameterIndex": 19, "value": 1.0})

        # Add ACE Compressor on t_comp: threshold -24 dB (4), ratio 4 (3), attack 1 ms (0), release 50 ms (1)
        mcp.call("plugin_add", {"id": t_comp, "pluginId": pid_comp})
        mcp.call("plugin_set_parameter", {"id": t_comp, "pluginIndex": 0, "parameterIndex": 0, "value": 1.0})
        mcp.call("plugin_set_parameter", {"id": t_comp, "pluginIndex": 0, "parameterIndex": 1, "value": 50.0})
        mcp.call("plugin_set_parameter", {"id": t_comp, "pluginIndex": 0, "parameterIndex": 3, "value": 4.0})
        mcp.call("plugin_set_parameter", {"id": t_comp, "pluginIndex": 0, "parameterIndex": 4, "value": -24.0})

        # Add extra plugins for 4-device CPU test and 8-device cap test
        mcp.call("plugin_add", {"id": t_extra1, "pluginId": pid_eq})
        mcp.call("plugin_add", {"id": t_extra2, "pluginId": pid_comp})

        # (c) device_response for ACE EQ and refusal for ACE Compressor
        resp = mcp.call("device_response", {"route": t_eq, "device": 0})
        freqs = resp.get("freqs", [])
        dbs = resp.get("db", [])
        check("device_response returns 64 bins", len(freqs) == 64 and len(dbs) == 64, f"len={len(freqs)}/{len(dbs)}")
        idx_1k = min(range(len(freqs)), key=lambda i: abs(freqs[i] - 1000.0))
        check("(c) device_response at 1 kHz within 1 dB of -12 dB",
              abs(dbs[idx_1k] - (-12.0)) <= 1.0,
              f"f={freqs[idx_1k]:.1f} Hz db={dbs[idx_1k]:.2f}")
        comp_resp = mcp.raw("device_response", {"route": t_comp, "device": 0})
        check("(c) device_response returns 'no response' for ACE Compressor",
              "error" in comp_resp and "no response" in comp_resp["error"].get("message", "").lower(),
              str(comp_resp))

        # Baseline CPU while playing with NO watched devices (let reconcile + one 2s CPU window settle first)
        mcp.call("transport_locate", {"sample": 0})
        mcp.call("transport_play")
        time.sleep(2.2)
        time.sleep(2.2)
        cpu_base = mcp.call("meters_stream_info").get("cpuPercent", 0.0)

        # (a) Watch ACE EQ spectrum
        w_eq = mcp.call("device_watch", {"route": t_eq, "device": 0, "kinds": ["spectrum"]})
        check("device_watch EQ ok", w_eq.get("ok") is True and w_eq.get("watching") == 1, str(w_eq))

        # (b) Watch ACE Compressor dynamics
        w_comp = mcp.call("device_watch", {"route": t_comp, "device": 0, "kinds": ["dynamics"]})
        check("device_watch Comp ok", w_comp.get("ok") is True and w_comp.get("watching") == 2, str(w_comp))

        # Collect meter frames while playing
        time.sleep(0.5)
        frames = ws.frames(1.2)
        eq_key = f"{t_eq}/0"
        comp_key = f"{t_comp}/0"

        eq_diffs = []
        comp_grs = []
        for f in frames:
            devs = f.get("devices") or {}
            if eq_key in devs:
                pre = devs[eq_key].get("pre", [])
                post = devs[eq_key].get("post", [])
                if len(pre) == 64 and len(post) == 64 and pre[idx_1k] > -60.0:
                    eq_diffs.append(pre[idx_1k] - post[idx_1k])
            if comp_key in devs:
                for blk in devs[comp_key].get("blocks", []):
                    comp_grs.append(blk.get("gr", 0.0))

        # Read ACE Compressor's own Gain Reduction output port (index 6)
        comp_desc = mcp.call("plugin_get_description", {"id": t_comp, "pluginIndex": 0})
        port_gr = None
        for pinfo in (comp_desc.get("parameters") or comp_desc.get("controls") or []):
            lbl = str(pinfo.get("label") or pinfo.get("name") or "").lower()
            idx_p = pinfo.get("index", pinfo.get("parameterIndex"))
            if idx_p == 6 or "gain reduction" in lbl:
                port_gr = pinfo.get("currentValue", pinfo.get("value"))
                break

        mean_diff = sum(eq_diffs) / len(eq_diffs) if eq_diffs else None
        check("(a) 1 kHz post bin is 9..15 dB below pre bin",
              mean_diff is not None and 9.0 <= mean_diff <= 15.0,
              f"diff={mean_diff} n={len(eq_diffs)}")

        mean_gr = sum(comp_grs[-5:]) / len(comp_grs[-5:]) if comp_grs else None
        check("(b) compressor gr matches port within 1 dB",
              mean_gr is not None and port_gr is not None and port_gr > 1.0 and abs(mean_gr - port_gr) <= 1.0,
              f"stream_gr={mean_gr} port_gr={port_gr}")

        # (d) Watch 4 devices while playing and measure CPU overhead
        mcp.call("device_watch", {"route": t_extra1, "device": 0, "kinds": ["spectrum"]})
        w4 = mcp.call("device_watch", {"route": t_extra2, "device": 0, "kinds": ["dynamics"]})
        check("watching 4 devices", w4.get("watching") == 4, str(w4))
        time.sleep(2.5)
        cpu_4 = mcp.call("meters_stream_info").get("cpuPercent", 0.0)
        cpu_delta = cpu_4 - cpu_base
        print(f"# CPU baseline={cpu_base:.3f}% watching4={cpu_4:.3f}% delta={cpu_delta:.3f}%")
        check("(d) watching 4 devices adds < 1% CPU", cpu_delta < 1.0, f"delta={cpu_delta:.3f}%")

        # Cap at 8 watched devices (add 5 more plug-ins on t_extra1 so we have 9 total)
        for i in range(5):
            mcp.call("plugin_add", {"id": t_extra1, "pluginId": pid_eq})
        for idx in range(1, 5):
            w = mcp.call("device_watch", {"route": t_extra1, "device": idx, "kinds": ["spectrum"]})
            check(f"watch #{4 + idx} ok", w.get("ok") is True and w.get("watching") == 4 + idx)
        w9 = mcp.raw("device_watch", {"route": t_extra1, "device": 5, "kinds": ["spectrum"]})
        check("9th watched device refused", "error" in w9, str(w9))

        # Unwatch all 8 and verify 'devices' disappears
        for r, d in [(t_eq, 0), (t_comp, 0), (t_extra1, 0), (t_extra2, 0),
                     (t_extra1, 1), (t_extra1, 2), (t_extra1, 3), (t_extra1, 4)]:
            mcp.call("device_unwatch", {"route": r, "device": d})
        ws.frames(0.3)  # drain any frames buffered before unwatch
        f_end = ws.frames(0.4)
        check("devices key omitted after unwatching all", bool(f_end) and all("devices" not in f for f in f_end))

        mcp.call("transport_stop")
    finally:
        if ws:
            ws.close()
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
        if not args.keep and args.scratch is None:
            shutil.rmtree(scr, ignore_errors=True)

    print(f"\n{ok} passed, {fail} failed")
    sys.exit(1 if fail else 0)


if __name__ == "__main__":
    main()
