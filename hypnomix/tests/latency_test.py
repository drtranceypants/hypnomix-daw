#!/usr/bin/env python3
"""Latency and buffer info over MCP: engine_get_latency, track_get_latency, session_get_info.buffer_size.

  latency_test.py [--engine hypnomix/engine/engine-dev] [--port 5027] [--scratch DIR] [--keep]

A new session "Demo" on the Dummy backend with a known buffer size (512). Checks:
  session_info   session_get_info includes buffer_size == 512
  engine_lat     engine_get_latency matches sample_rate, buffer_size (samples & ms), system & worst latencies
  track_empty    new track "Lead" reports 0 route latency
  track_plugin   adding Hypnomix Saturator (48 samples latency) shows 48 samples per processor, in the route total
                 and in the playback latency; a lone track has no alignment (compensation) delay
  errors         unknown args and bad/missing track_id are refused
  readonly       the latency tools leave a saved session clean and add no undo steps
Exit status: number of failed checks.
"""
import argparse
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

TOP = Path(__file__).resolve().parents[2]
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


def approx(a, b, tol=0.05):
    return abs(float(a) - float(b)) <= tol


class MCP:
    def __init__(self, port):
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.n = 0

    def raw(self, name, args=None, timeout=60):
        self.n += 1
        body = json.dumps({
            "jsonrpc": "2.0",
            "id": self.n,
            "method": "tools/call",
            "params": {"name": name, "arguments": args or {}},
        }).encode()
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


def start(engine, args, port, buf_size, log):
    eng = subprocess.Popen(
        [
            engine,
            "--backend", "None (Dummy)",
            "--buffer", str(buf_size),
            "--port", str(port),
            "--no-websockets",
            "--parent-pid", str(os.getpid()),
        ] + args,
        stdout=subprocess.PIPE,
        stderr=open(log, "a"),
        text=True,
    )
    t0 = time.time()
    while time.time() - t0 < 180:
        line = eng.stdout.readline()
        if not line:
            break
        if line.startswith("HYPNOMIX-ENGINE READY"):
            return eng
        if line.startswith("HYPNOMIX-ENGINE ERROR"):
            print(line.strip(), flush=True)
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


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=str(TOP / "hypnomix/engine/engine-dev"))
    ap.add_argument("--port", type=int, default=5027)
    ap.add_argument("--buffer", type=int, default=512)
    ap.add_argument("--scratch", default="")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    own_scratch = not args.scratch
    scratch = Path(args.scratch) if args.scratch else Path(tempfile.mkdtemp(prefix="hx-latency-"))
    scratch.mkdir(parents=True, exist_ok=True)
    sess_dir = scratch / "Demo"
    if sess_dir.exists():
        shutil.rmtree(sess_dir)
    log = scratch / "engine.log"

    eng = start(args.engine, ["--new", str(sess_dir), "Demo"], args.port, args.buffer, log)
    if not check("engine_start", eng is not None, f"see {log}"):
        return 1

    try:
        mcp = MCP(args.port)

        # 1. session_get_info has buffer_size
        info = mcp.call("session_get_info")
        sr = info.get("sampleRate", 0)
        check("session_info_buffer_size", info.get("buffer_size") == args.buffer, info)
        check("session_info_sample_rate", sr > 0, info)

        # 2. engine_get_latency
        elat = mcp.call("engine_get_latency")
        expected_buf_ms = args.buffer * 1000.0 / sr
        check("engine_lat_sample_rate", elat.get("sample_rate") == sr, elat)
        check("engine_lat_buffer_size", elat.get("buffer_size") == args.buffer, elat)
        check("engine_lat_buffer_ms", approx(elat.get("buffer_size_ms", -1), expected_buf_ms), elat)
        for prefix in (
            "system_input_latency",
            "system_output_latency",
            "worst_playback_latency",
            "worst_capture_latency",
            "worst_route_latency",
            "io_latency",
        ):
            s_val = elat.get(f"{prefix}_samples")
            ms_val = elat.get(f"{prefix}_ms")
            check(
                f"engine_lat_{prefix}",
                isinstance(s_val, int) and s_val >= 0 and approx(ms_val, s_val * 1000.0 / sr),
                {prefix: (s_val, ms_val)},
            )

        # 3. Add a track and check its baseline latency
        tr = mcp.call("tracks_add", {"name": "Lead", "type": "audio", "channels": 2})
        tracks = mcp.call("tracks_list").get("tracks", [])
        lead = next((t for t in tracks if t.get("name") == "Lead"), None)
        if not check("track_created", lead is not None, tracks):
            return fail
        tid = lead["id"]

        tlat0 = mcp.call("track_get_latency", {"track_id": tid})
        check("track_empty_id", tlat0.get("track_id") == tid and tlat0.get("name") == "Lead", tlat0)
        check("track_empty_latency_zero", tlat0.get("route_latency_samples") == 0, tlat0)
        check("track_empty_ms_zero", approx(tlat0.get("route_latency_ms", -1), 0.0), tlat0)
        check("track_empty_has_processors", isinstance(tlat0.get("processors"), list), tlat0)

        # 4. Add Hypnomix Saturator (48 samples reported latency)
        # Pick the bundled HypnoMix Saturator by its URI: another installed plug-in with "Saturator" in its
        # name (MPolySaturator, a VST3/AU Saturator) has a different latency and must not be chosen.
        avail = mcp.call("plugin_list_available", {"search": "Saturator"}).get("plugins", [])
        sat_ids = [p.get("pluginId", "") for p in avail if p.get("pluginId", "").endswith("urn:hypnomix:saturator")]
        check("hx_saturator_available", bool(sat_ids), [p.get("pluginId") for p in avail])
        sat_id = sat_ids[0] if sat_ids else "lv2:urn:hypnomix:saturator"
        mcp.call("plugin_add_by_plugin_id", {"id": tid, "pluginId": sat_id})
        time.sleep(0.2)

        tlat1 = mcp.call("track_get_latency", {"track_id": tid})
        procs = tlat1.get("processors", [])
        sat_procs = [p for p in procs if p.get("is_plugin") and p.get("latency_samples", 0) >= 48]
        check("track_plugin_reported", len(sat_procs) >= 1, procs)
        if sat_procs:
            sp = sat_procs[0]
            check(
                "track_plugin_latency_48",
                sp["latency_samples"] == 48 and approx(sp["latency_ms"], 48 * 1000.0 / sr),
                sp,
            )
        check(
            "track_route_total_latency",
            tlat1.get("route_latency_samples", 0) >= 48
            and approx(tlat1.get("route_latency_ms", -1), tlat1["route_latency_samples"] * 1000.0 / sr),
            tlat1,
        )
        # a lone track lines up by reading ahead from disk, so it adds no compensation delay
        check("track_alignment_zero", tlat1.get("alignment_offset_samples") == 0, tlat1)
        check(
            "track_playback_includes_plugin",
            tlat1.get("playback_latency_samples", 0) >= 48,
            tlat1,
        )
        check(
            "track_alignment_fields",
            isinstance(tlat1.get("alignment_offset_samples"), int)
            and isinstance(tlat1.get("playback_latency_samples"), int)
            and approx(
                tlat1.get("alignment_offset_ms", -1),
                tlat1["alignment_offset_samples"] * 1000.0 / sr,
            ),
            tlat1,
        )

        elat1 = mcp.call("engine_get_latency")
        check("engine_worst_route_updated", elat1.get("worst_route_latency_samples", 0) >= 48, elat1)

        # 5. Error handling
        check("err_engine_unknown_arg", bool(mcp.error("engine_get_latency", {"bogus": 1})))
        check("err_track_missing_id", bool(mcp.error("track_get_latency", {})))
        check("err_track_bad_id", bool(mcp.error("track_get_latency", {"track_id": "999999999"})))

        # 6. Read-only: calling latency tools does not mutate session or add undo steps
        mcp.call("session_save")
        check("readonly_clean_after_save", mcp.call("session_list_snapshots").get("dirty") is False)
        mcp.call("engine_get_latency")
        mcp.call("track_get_latency", {"track_id": tid})
        mcp.call("session_get_info")
        check("readonly_session_stays_clean", mcp.call("session_list_snapshots").get("dirty") is False)
        u_before = mcp.call("session_undo", {"count": 1})
        # Undo the plugin_add, then redo it to establish a known undo depth
        mcp.call("session_redo", {"count": 1})
        u_mid = mcp.call("session_undo", {"count": 1})
        depth_before = u_mid["undoDepthAfter"]
        mcp.call("engine_get_latency")
        mcp.call("track_get_latency", {"track_id": tid})
        # Re-read undo depth by redoing and checking undoDepthBefore
        u_after = mcp.call("session_redo", {"count": 1})
        check("readonly_no_undo_step", u_after["undoDepthBefore"] == depth_before, (depth_before, u_after))

    finally:
        stop(eng)
        if own_scratch and not args.keep:
            shutil.rmtree(scratch, ignore_errors=True)

    print(f"# {ok} passed, {fail} failed", flush=True)
    return fail


if __name__ == "__main__":
    sys.exit(main())
