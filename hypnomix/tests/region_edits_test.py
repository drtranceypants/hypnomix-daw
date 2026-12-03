#!/usr/bin/env python3
"""Region reverse and slip over MCP (LIVE_GAPS section 2): region_reverse, region_slip, on the Dummy backend.

  region_edits_test.py [--engine hypnomix/engine/engine-dev] [--port 5019] [--scratch DIR] [--keep]

A new session "Demo" with a generated 1 s mono ramp WAV. Checks, each printed:
  reverse        region_reverse produces sample-reversed audio in a bounce; original file untouched
  undo_reverse   one session_undo restores the original audio
  slip           region_slip(+4000) shifts bounced audio by +4000 samples inside the same clip boundaries;
                 negative slip and one-step undo work
  refuse_ends    region_slip refuses moves past start (< 0) and past end of source
  refuse_warped  region_slip refuses a warped region (region_set_warp)
  persist        save, stop, reopen: slipped audio persists
Exit status: number of failed checks.
"""
import argparse, hashlib, json, os, shutil, signal, struct, subprocess, sys, tempfile, time, urllib.request
from pathlib import Path

TOP = Path(__file__).resolve().parents[2]
SR = 48000
ok = fail = 0


def check(name, cond, detail=""):
    global ok, fail
    if cond:
        ok += 1
        print(f"ok   - {name}", flush=True)
    else:
        fail += 1
        print(f"FAIL - {name} {str(detail)[:700]}", flush=True)
    return cond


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
            raise RuntimeError(f"{name}: {res['error'].get('message')}")
        r = res["result"]
        if r.get("isError"):
            raise RuntimeError(f"{name}: {r.get('content')}")
        return r.get("structuredContent", r)

    def error(self, name, args=None):
        res = self.raw(name, args)
        if "error" in res:
            return res["error"].get("message", "error")
        return json.dumps(res["result"].get("content")) if res["result"].get("isError") else ""


def write_f32_wav(path, samples, sr=SR):
    n = len(samples)
    data = struct.pack(f"<{n}f", *samples)
    with open(path, "wb") as f:
        f.write(b"RIFF")
        f.write(struct.pack("<I", 36 + len(data)))
        f.write(b"WAVE")
        f.write(b"fmt ")
        f.write(struct.pack("<IHHIIHH", 16, 3, 1, sr, sr * 4, 4, 32))
        f.write(b"data")
        f.write(struct.pack("<I", len(data)))
        f.write(data)


def read_wav_mono(path):
    with open(path, "rb") as f:
        raw = f.read()
    pos = 12
    fmt = channels = bits = None
    data = None
    while pos + 8 <= len(raw):
        cid = raw[pos:pos + 4]
        csz = struct.unpack("<I", raw[pos + 4:pos + 8])[0]
        body = raw[pos + 8:pos + 8 + csz]
        pos += 8 + csz + (csz & 1)
        if cid == b"fmt ":
            fmt, channels, _, _, _, bits = struct.unpack("<HHIIHH", body[:16])
        elif cid == b"data":
            data = body
            break
    if data is None or fmt is None:
        raise RuntimeError(f"Unreadable WAV: {path}")
    if fmt == 3 and bits == 32:
        n = len(data) // 4
        vals = struct.unpack(f"<{n}f", data[:n * 4])
    elif fmt == 1 and bits == 16:
        n = len(data) // 2
        vals = [v / 32768.0 for v in struct.unpack(f"<{n}h", data[:n * 2])]
    else:
        raise RuntimeError(f"Unsupported WAV format={fmt} bits={bits}")
    return list(vals[::channels])


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def max_diff(a, b):
    n = min(len(a), len(b))
    if n == 0:
        return 999.0
    return max(abs(a[i] - b[i]) for i in range(n))


def start(engine, args, port, log, env):
    eng = subprocess.Popen([engine, "--backend", "None (Dummy)", "--port", str(port), "--no-websockets",
                            "--parent-pid", str(os.getpid())] + args,
                           stdout=subprocess.PIPE, stderr=open(log, "a"), text=True, env=env)
    t0 = time.time()
    while time.time() - t0 < 180:
        line = eng.stdout.readline()
        if not line:
            break
        if line.startswith("HYPNOMIX-ENGINE READY"):
            return eng
        if line.startswith("HYPNOMIX-ENGINE ERROR"):
            print(line.strip())
            break
    eng.kill()
    return None


def stop(eng):
    if eng and eng.poll() is None:
        eng.send_signal(signal.SIGTERM)
        try:
            eng.wait(60)
        except subprocess.TimeoutExpired:
            eng.kill()


def bounce(mcp, path, start_samples, end_samples):
    mcp.call("session_export_mix", {
        "path": str(path),
        "start_samples": start_samples,
        "end_samples": end_samples,
        "bit_depth": 32,
        "wait_ms": 60000,
    }, timeout=90)
    return read_wav_mono(path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scratch", default="")
    ap.add_argument("--port", type=int, default=5019)
    ap.add_argument("--engine", default=str(TOP / "hypnomix" / "engine" / "engine-dev"))
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    owned_scratch = not a.scratch
    scr = Path(a.scratch) if a.scratch else Path(tempfile.mkdtemp(prefix="hx-region-edits-"))
    scr.mkdir(parents=True, exist_ok=True)
    sess_dir = scr / "Demo"
    log = scr / "engine.log"

    env = os.environ.copy()
    env["HOME"] = str(scr / "home")
    env["HYPNOMIX_HOME"] = str(scr / "hm_home")
    env["HYPNOMIX_APP_HOME"] = str(scr / "hm_app")
    env["HYPNOMIX_DISKCARE"] = "off"
    for d in (env["HOME"], env["HYPNOMIX_HOME"], env["HYPNOMIX_APP_HOME"]):
        Path(d).mkdir(parents=True, exist_ok=True)

    # Generate a 1-second linear ramp from -0.5 to +0.5
    n_samples = SR
    ramp = [-0.5 + (i / (n_samples - 1)) for i in range(n_samples)]
    ramp_wav = scr / "ramp.wav"
    write_f32_wav(ramp_wav, ramp, SR)
    orig_hash = sha256(ramp_wav)

    eng = start(a.engine, ["--new", str(sess_dir), "Demo"], a.port, log, env)
    if not check("engine starts", eng is not None, f"see {log}"):
        return 1

    try:
        mcp = MCP(a.port)
        imp = mcp.call("session_import_audio", {"paths": [str(ramp_wav)], "names": ["Lead"]})
        track_id = imp["imported"][0]["trackId"]
        r0 = imp["imported"][0]["regionId"]
        check("imported ramp region", bool(track_id) and bool(r0), imp)

        orig_bounce = bounce(mcp, scr / "orig.wav", 0, n_samples)
        # Interior slice avoids any short default region fade at edges; mono-to-stereo pan law scales by ~1/sqrt(2)
        margin = 512
        scale = orig_bounce[-margin - 1] / ramp[-margin - 1]
        d_orig = max_diff(orig_bounce[margin:-margin], [v * scale for v in ramp[margin:-margin]])
        check("original bounce matches ramp", 0.5 < scale < 1.1 and d_orig < 0.01, f"scale={scale:.4f} max_diff={d_orig}")

        # 1. Reverse
        rev_res = mcp.call("region_reverse", {"region_id": r0})
        r_rev = rev_res["regionId"]
        check("region_reverse returns new region id", r_rev != r0 and rev_res["previousRegionId"] == r0 and rev_res["undoable"] is True, rev_res)
        check("original audio file untouched", sha256(ramp_wav) == orig_hash)

        rev_bounce = bounce(mcp, scr / "rev.wav", 0, n_samples)
        expected_rev = list(reversed(orig_bounce))
        d_rev = max_diff(rev_bounce[margin:-margin], expected_rev[margin:-margin])
        check("reversed bounce is sample-reversed", d_rev < 0.01, f"max_diff={d_rev}")

        # 2. Undo reverse (one undo step)
        mcp.call("session_undo")
        undo_bounce = bounce(mcp, scr / "undo_rev.wav", 0, n_samples)
        d_undo = max_diff(undo_bounce[margin:-margin], orig_bounce[margin:-margin])
        check("undo restores original audio in one step", d_undo < 0.01, f"max_diff={d_undo}")

        # 3. Slip: split at 24000 so the first clip has 24000 samples of room to slip forward
        half = n_samples // 2
        mcp.call("region_split", {"regionId": r0, "sample": half})
        regs = mcp.call("track_get_regions", {"id": track_id})["regions"]
        r_left_obj = min(regs, key=lambda r: r.get("positionSamples", r.get("position", 0)))
        r_left = r_left_obj.get("regionId") or r_left_obj["id"]

        delta = 4000
        slip_res = mcp.call("region_slip", {"region_id": r_left, "delta_samples": delta})
        check("region_slip updates start, keeps position and length",
              slip_res["startSamples"] == delta and slip_res["positionSamples"] == 0 and slip_res["lengthSamples"] == half and slip_res["undoable"] is True,
              slip_res)

        slipped_bounce = bounce(mcp, scr / "slipped.wav", 0, half)
        d_slip = max_diff(slipped_bounce[margin:half - margin], orig_bounce[delta + margin:delta + half - margin])
        check("slipped bounce shifts audio by +4000 inside same clip boundaries", d_slip < 0.01, f"max_diff={d_slip}")

        # Negative slip + undo
        slip_back = mcp.call("region_slip", {"region_id": r_left, "delta_samples": -1000})
        check("negative slip works", slip_back["startSamples"] == delta - 1000, slip_back)
        mcp.call("session_undo")
        slipped_undo = bounce(mcp, scr / "slipped_undo.wav", 0, half)
        d_slip_undo = max_diff(slipped_undo[margin:half - margin], orig_bounce[delta + margin:delta + half - margin])
        check("undo restores previous slip in one step", d_slip_undo < 0.01, f"max_diff={d_slip_undo}")

        # 4. Refusals at source ends
        err_start = mcp.error("region_slip", {"region_id": r_left, "delta_samples": -(delta + 1)})
        check("refuses slip past start of source", "start of the source" in err_start, err_start)
        err_end = mcp.error("region_slip", {"region_id": r_left, "delta_samples": half - delta + 1})
        check("refuses slip past end of source", "end of the source" in err_end, err_end)
        err_huge = mcp.error("region_slip", {"region_id": r_left, "delta_samples": 2 ** 62})
        check("refuses a huge slip past end of source", "end of the source" in err_huge, err_huge)

        # 5. Refusal on a warped region
        w_res = mcp.call("region_set_warp", {
            "region_id": r_left,
            "anchors": [
                {"source_time": 0.1, "timeline_time": 0.1},
                {"source_time": 0.3, "timeline_time": 0.32},
            ],
        })
        r_warped = w_res["regionId"]
        err_warp = mcp.error("region_slip", {"region_id": r_warped, "delta_samples": 100})
        check("refuses slip on a warped region", "warp" in err_warp.lower(), err_warp)

        # Undo warp so we save the slipped region
        mcp.call("session_undo")

        # 6. Save and reopen
        mcp.call("session_save")
        stop(eng)
        eng = start(a.engine, [str(sess_dir), "Demo"], a.port, log, env)
        if check("engine reopens saved session", eng is not None, f"see {log}"):
            mcp = MCP(a.port)
            reopen_bounce = bounce(mcp, scr / "reopen.wav", 0, half)
            d_reopen = max_diff(reopen_bounce[margin:half - margin], orig_bounce[delta + margin:delta + half - margin])
            check("slipped audio persists after save/reopen", d_reopen < 0.01, f"max_diff={d_reopen}")
    finally:
        stop(eng)
        if owned_scratch and not a.keep and fail == 0:
            shutil.rmtree(scr, ignore_errors=True)

    print(f"# {ok} passed, {fail} failed", flush=True)
    return fail


if __name__ == "__main__":
    sys.exit(main())
