#!/usr/bin/env python3
"""Plug-in presets over MCP: plugin_list_presets, plugin_load_preset, plugin_save_preset, on the Dummy backend.

  plugin_presets_test.py [--engine hypnomix/engine/engine-dev] [--port 5001] [--scratch DIR] [--keep]

A new session "Demo" with an audio track "Lead" and ACE plug-ins. Checks, each printed:

  list             plugin_list_presets returns the plug-in's presets (works by processor ID and index)
  save             change a parameter, save a user preset with plugin_save_preset
  load             change parameter back, load the preset, read parameter back; loaded preset reported
  refuse_existing  saving with an existing user preset name without overwrite is refused
  overwrite        change parameter to a new value, save with overwrite=true, reload and verify new value
  refuse_unknown   unknown preset, unknown processor, unknown track, and unknown arguments are refused
  persist          save session, stop, reopen: the loaded parameter values persist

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


def start(engine, args, port, log, env):
    eng = subprocess.Popen(
        [engine, "--backend", "None (Dummy)", "--port", str(port), "--no-websockets",
         "--parent-pid", str(os.getpid())] + args,
        stdout=subprocess.PIPE,
        stderr=open(log, "a"),
        text=True,
        env=env,
    )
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


def get_param_value(mcp, track_id, plugin_index, param_index):
    desc = mcp.call("plugin_get_description", {"id": track_id, "pluginIndex": plugin_index})
    for p in desc.get("parameters", []):
        if p.get("index") == param_index:
            return p.get("currentValue")
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=str(TOP / "hypnomix/engine/engine-dev"))
    ap.add_argument("--port", type=int, default=5001)
    ap.add_argument("--scratch", default="")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()

    owns_scratch = not args.scratch
    scratch = Path(args.scratch) if args.scratch else Path(tempfile.mkdtemp(prefix="hx-presets-"))
    if scratch.exists() and not owns_scratch:
        shutil.rmtree(scratch)
    scratch.mkdir(parents=True, exist_ok=True)

    iso_home = scratch / "home"
    iso_home.mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    env["HOME"] = str(iso_home)
    env["HYPNOMIX_HOME"] = str(iso_home / ".hypnomix")
    env["HYPNOMIX_APP_HOME"] = str(iso_home / ".hypnomix-app")
    env["HYPNOMIX_DISKCARE"] = "off"

    sess_dir = scratch / "Demo"
    log = scratch / "engine.log"
    mcp = MCP(args.port)

    eng = start(args.engine, ["--new", str(sess_dir), "Demo"], args.port, log, env)
    if not check("start", eng is not None, f"engine failed to start (see {log})"):
        return 1

    try:
        # Add an audio track "Lead"
        tr = mcp.call("tracks_add", {"kind": "audio", "name": "Lead", "channels": 2})
        track_id = tr.get("id") or (tr.get("tracks") or [{}])[-1].get("id")
        if not track_id:
            tracks = mcp.call("tracks_list")
            track_id = next((t["id"] for t in tracks.get("tracks", []) if t.get("name") == "Lead"), None)
        check("track_add", bool(track_id), tr)

        # Find an ACE LV2 plug-in (prefer ACE EQ or ACE Compressor)
        avail = mcp.call("plugin_list_available", {"query": "ACE"})
        plugins = avail.get("plugins", [])
        ace = next((p for p in plugins if "EQ" in p.get("name", "") and p.get("type", "").upper() == "LV2"), None)
        if not ace:
            ace = next((p for p in plugins if p.get("type", "").upper() == "LV2"), None)
        if not check("find_ace_plugin", ace is not None, f"no ACE LV2 plugin in {len(plugins)} results"):
            return fail

        added = mcp.call("plugin_add", {
            "id": track_id,
            "uniqueId": ace.get("uniqueId"),
        })
        check("plugin_add", bool(added.get("plugins")), added)

        # Get processor ID from automation_list (or fallback to index "0")
        auto = mcp.call("automation_list", {"track_id": track_id})
        proc_id = next(
            (p.get("processorId") for p in auto.get("parameters", []) if p.get("pluginIndex") == 0 and p.get("processorId")),
            "0",
        )

        # 1. List presets (by processor ID and by index)
        listed = mcp.call("plugin_list_presets", {"track_id": track_id, "processor_id": proc_id})
        listed_by_idx = mcp.call("plugin_list_presets", {"track_id": track_id, "processor_id": "0"})
        check("list", isinstance(listed.get("presets"), list) and listed.get("processorId") == listed_by_idx.get("processorId"), listed)

        # Pick a writable float parameter with a clear range (e.g. Gain L: -20..20)
        desc = mcp.call("plugin_get_description", {"id": track_id, "pluginIndex": 0})
        param = next(
            (p for p in desc.get("parameters", [])
             if p.get("isInput") and p.get("isControl") and not p.get("isHidden")
             and (p.get("upper", 0) - p.get("lower", 0)) >= 2.0
             and (p.get("upper", 0) - p.get("lower", 0)) <= 100.0),
            None,
        )
        if not check("pick_param", param is not None, desc):
            return fail

        p_idx = param["index"]
        p_min = float(param["lower"])
        p_max = float(param["upper"])
        val_a = round(p_min + (p_max - p_min) * 0.25, 3)
        val_b = round(p_min + (p_max - p_min) * 0.75, 3)
        val_c = round(p_min + (p_max - p_min) * 0.55, 3)

        # 2. Change parameter and save user preset
        mcp.call("plugin_set_parameter", {"id": track_id, "pluginIndex": 0, "parameterIndex": p_idx, "value": val_a})
        saved = mcp.call("plugin_save_preset", {
            "track_id": track_id,
            "processor_id": proc_id,
            "name": "Demo Warm",
        })
        check("save", saved.get("saved") is True and saved.get("name") == "Demo Warm" and saved.get("user") is True and saved.get("overwritten") is False, saved)

        # 3. Change parameter back, load preset, read parameter back
        mcp.call("plugin_set_parameter", {"id": track_id, "pluginIndex": 0, "parameterIndex": p_idx, "value": val_b})
        mid_val = get_param_value(mcp, track_id, 0, p_idx)
        loaded = mcp.call("plugin_load_preset", {
            "track_id": track_id,
            "processor_id": proc_id,
            "preset": "Demo Warm",
        })
        after_val = get_param_value(mcp, track_id, 0, p_idx)
        listed_after = mcp.call("plugin_list_presets", {"track_id": track_id, "processor_id": proc_id})
        check(
            "load",
            loaded.get("loaded") is True
            and loaded.get("undoable") is False
            and abs(mid_val - val_b) < 0.05
            and abs(after_val - val_a) < 0.05
            and (listed_after.get("loaded") or {}).get("name") == "Demo Warm",
            f"mid={mid_val} after={after_val} expected={val_a} loaded={loaded} list_loaded={listed_after.get('loaded')}",
        )

        # 4. Refuse existing name without overwrite
        err_dup = mcp.error("plugin_save_preset", {
            "track_id": track_id,
            "processor_id": proc_id,
            "name": "Demo Warm",
        })
        check("refuse_existing", bool(err_dup), f"expected error, got: {err_dup!r}")

        # 5. Overwrite with a new value, change away, reload and verify
        mcp.call("plugin_set_parameter", {"id": track_id, "pluginIndex": 0, "parameterIndex": p_idx, "value": val_c})
        ov = mcp.call("plugin_save_preset", {
            "track_id": track_id,
            "processor_id": proc_id,
            "name": "Demo Warm",
            "overwrite": True,
        })
        mcp.call("plugin_set_parameter", {"id": track_id, "pluginIndex": 0, "parameterIndex": p_idx, "value": val_b})
        mcp.call("plugin_load_preset", {
            "track_id": track_id,
            "processor_id": proc_id,
            "preset": saved.get("uri") or "Demo Warm",
        })
        ov_val = get_param_value(mcp, track_id, 0, p_idx)
        check("overwrite", ov.get("saved") is True and ov.get("overwritten") is True and abs(ov_val - val_c) < 0.05, f"ov={ov} val={ov_val} expected={val_c}")

        # 6. Refusals: unknown preset, unknown processor, unknown track, unknown arg
        e_preset = mcp.error("plugin_load_preset", {"track_id": track_id, "processor_id": proc_id, "preset": "No Such Preset"})
        e_proc = mcp.error("plugin_list_presets", {"track_id": track_id, "processor_id": "999999999"})
        e_track = mcp.error("plugin_list_presets", {"track_id": "999999999", "processor_id": proc_id})
        e_arg = mcp.error("plugin_list_presets", {"track_id": track_id, "processor_id": proc_id, "bogus": 1})
        check("refuse_unknown", all([e_preset, e_proc, e_track, e_arg]), f"preset={e_preset!r} proc={e_proc!r} track={e_track!r} arg={e_arg!r}")

        # 7. Save session, stop, reopen, verify loaded values persist
        mcp.call("session_save")
        stop(eng)
        eng = start(args.engine, [str(sess_dir), "Demo"], args.port, log, env)
        if check("reopen", eng is not None, f"failed to reopen (see {log})"):
            reopened_val = get_param_value(mcp, track_id, 0, p_idx)
            check("persist", reopened_val is not None and abs(reopened_val - val_c) < 0.05, f"got={reopened_val} expected={val_c}")
    finally:
        stop(eng)
        if owns_scratch and not args.keep and fail == 0:
            shutil.rmtree(scratch, ignore_errors=True)

    print(f"Summary: {ok} passed, {fail} failed", flush=True)
    return fail


if __name__ == "__main__":
    sys.exit(main())
