#!/usr/bin/env python3
"""Track macro controls (LIVE_GAPS #18): macro_list, macro_set, macro_map, macro_unmap,
automation_write on macro:<n>, undo/redo, plug-in removal pruning, and session persistence.

  macros_test.py [--engine hypnomix/engine/engine-dev] [--port 5041] --scratch DIR

Uses the Dummy backend on a new session named "Demo" in a scratch folder.
"""
import argparse
import json
import math
import os
import shutil
import subprocess
import sys
import time
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))


class Engine:
    def __init__(self, engine_bin, port):
        self.engine_bin = engine_bin
        self.port = port
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.proc = None
        self.req_id = 0

    def start(self, session_dir, session_name, is_new=True, log_path=None):
        cmd = [
            self.engine_bin,
            "--backend", "None (Dummy)",
            "--port", str(self.port),
            "--no-websockets",
            "--parent-pid", str(os.getpid()),
        ]
        if is_new:
            cmd.append("--new")
        cmd.extend([session_dir, session_name])
        self.log_f = open(log_path, "w") if log_path else subprocess.PIPE
        self.proc = subprocess.Popen(cmd, stdout=self.log_f, stderr=subprocess.STDOUT)
        deadline = time.time() + 45
        while time.time() < deadline:
            if self.proc.poll() is not None:
                raise RuntimeError(f"Engine exited early with {self.proc.returncode}")
            try:
                self.call("session_get_info", {})
                return
            except Exception:
                time.sleep(0.25)
        raise RuntimeError("Engine did not become ready on MCP port")

    def stop(self):
        if self.proc is not None:
            try:
                self.proc.terminate()
                self.proc.wait(timeout=10)
            except Exception:
                self.proc.kill()
            self.proc = None
        if hasattr(self, "log_f") and self.log_f not in (None, subprocess.PIPE):
            self.log_f.close()
            self.log_f = None

    def call(self, tool, args=None):
        self.req_id += 1
        payload = json.dumps({
            "jsonrpc": "2.0",
            "id": self.req_id,
            "method": "tools/call",
            "params": {"name": tool, "arguments": args or {}},
        }).encode("utf-8")
        req = urllib.request.Request(
            self.url,
            data=payload,
            headers={"Content-Type": "application/json"},
            method="POST",
        )
        with urllib.request.urlopen(req, timeout=15) as resp:
            body = json.loads(resp.read().decode("utf-8"))
        if "error" in body:
            raise RuntimeError(f"MCP error for {tool}: {body['error']}")
        res = body.get("result", {})
        if "structuredContent" in res:
            return res["structuredContent"]
        for item in res.get("content", []):
            if item.get("type") == "text":
                try:
                    return json.loads(item["text"])
                except Exception:
                    return {"text": item["text"]}
        return res


def find_plugin_uri(eng, keyword):
    res = eng.call("plugin_list_available", {"search": keyword})
    plugins = res.get("plugins", res if isinstance(res, list) else [])
    for p in plugins:
        name = (p.get("name") or "").lower()
        if keyword.lower() in name:
            return p.get("pluginId") or p.get("uniqueId") or p.get("unique_id") or p.get("uri") or p.get("id")
    raise RuntimeError(f"Plugin matching {keyword!r} not found in {plugins[:5]}")


def find_param(desc, *substrings):
    params = desc.get("parameters", [])
    for idx, p in enumerate(params):
        label = (p.get("label") or p.get("name") or "").lower()
        if all(s.lower() in label for s in substrings):
            p_idx = p.get("index", idx)
            return p_idx, p
    raise RuntimeError(f"Parameter matching {substrings} not found in {[p.get('label') for p in params]}")


def get_param_val(eng, track_id, plugin_index, param_index):
    desc = eng.call("plugin_get_description", {"id": track_id, "pluginIndex": plugin_index})
    for idx, p in enumerate(desc.get("parameters", [])):
        if p.get("index", idx) == param_index:
            return float(p.get("currentValue", p.get("value")))
    raise RuntimeError(f"Parameter index {param_index} not found")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=5041)
    ap.add_argument("--scratch", required=True)
    args = ap.parse_args()

    os.makedirs(args.scratch, exist_ok=True)
    session_dir = os.path.join(args.scratch, "Demo")
    if os.path.exists(session_dir):
        shutil.rmtree(session_dir)

    eng = Engine(args.engine, args.port)
    fails = 0

    def check(cond, msg):
        nonlocal fails
        if cond:
            print(f"PASS: {msg}", flush=True)
        else:
            print(f"FAIL: {msg}", flush=True)
            fails += 1

    try:
        eng.start(session_dir, "Demo", is_new=True, log_path=os.path.join(args.scratch, "engine1.log"))

        # 1. Create audio track and add ACE EQ + ACE Compressor
        t_res = eng.call("tracks_add", {"type": "audio", "name": "Lead", "count": 1})
        tracks = eng.call("tracks_list", {})
        lead = next(t for t in tracks.get("tracks", []) if t.get("name") == "Lead")
        tid = str(lead["id"])

        eq_uri = find_plugin_uri(eng, "ACE EQ")
        comp_uri = find_plugin_uri(eng, "ACE Compressor")
        eng.call("plugin_add_by_plugin_id", {"id": tid, "pluginId": eq_uri})
        eng.call("plugin_add_by_plugin_id", {"id": tid, "pluginId": comp_uri})

        eq_desc = eng.call("plugin_get_description", {"id": tid, "pluginIndex": 0})
        comp_desc = eng.call("plugin_get_description", {"id": tid, "pluginIndex": 1})

        eq_gain_idx, _ = find_param(eq_desc, "gain")
        eq_freq_idx, _ = find_param(eq_desc, "freq")
        comp_thresh_idx, _ = find_param(comp_desc, "threshold")

        # 2. Map macro 0 to EQ gain (-6..+6 dB, linear), compressor threshold (inverted -6..-24), EQ frequency (200..4000, log)
        m_gain = eng.call("macro_map", {
            "track_id": tid, "macro_index": 0, "plugin_index": 0,
            "parameter_index": eq_gain_idx, "min": -6.0, "max": 6.0, "curve": "linear",
        })
        m_thresh = eng.call("macro_map", {
            "track_id": tid, "macro_index": 0, "plugin_index": 1,
            "parameter_index": comp_thresh_idx, "min": -6.0, "max": -24.0, "curve": "linear",
        })
        m_freq = eng.call("macro_map", {
            "track_id": tid, "macro_index": 0, "plugin_index": 0,
            "parameter_index": eq_freq_idx, "min": 200.0, "max": 4000.0, "curve": "log",
        })
        check(bool(m_gain.get("mappingId")) and bool(m_thresh.get("mappingId")) and bool(m_freq.get("mappingId")),
              "macro_map returned mappingIds for all 3 targets")

        # 3. Verify macro_set at 0.0, 0.5, 1.0
        for x, exp_gain, exp_thresh, exp_freq in [
            (0.0, -6.0, -6.0, 200.0),
            (0.5, 0.0, -15.0, math.sqrt(200.0 * 4000.0)),
            (1.0, 6.0, -24.0, 4000.0),
        ]:
            eng.call("macro_set", {"track_id": tid, "macro_index": 0, "value": x, "name": "Tone"})
            g = get_param_val(eng, tid, 0, eq_gain_idx)
            th = get_param_val(eng, tid, 1, comp_thresh_idx)
            fr = get_param_val(eng, tid, 0, eq_freq_idx)
            check(abs(g - exp_gain) < 0.05, f"x={x}: EQ gain {g:.3f} ~= {exp_gain:.3f}")
            check(abs(th - exp_thresh) < 0.05, f"x={x}: Comp threshold {th:.3f} ~= {exp_thresh:.3f}")
            check(abs(fr - exp_freq) / exp_freq < 0.01, f"x={x}: EQ freq {fr:.2f} ~= {exp_freq:.2f}")

        # 4. Undo and redo for set, unmap, and map
        eng.call("macro_set", {"track_id": tid, "macro_index": 0, "value": 0.25})
        g_25 = get_param_val(eng, tid, 0, eq_gain_idx)
        check(abs(g_25 - (-3.0)) < 0.05, f"macro_set 0.25 -> gain {g_25:.3f}")
        eng.call("session_undo", {})
        g_undo = get_param_val(eng, tid, 0, eq_gain_idx)
        check(abs(g_undo - 6.0) < 0.05, f"undo macro_set -> gain {g_undo:.3f} ~= 6.0")
        eng.call("session_redo", {})
        g_redo = get_param_val(eng, tid, 0, eq_gain_idx)
        check(abs(g_redo - (-3.0)) < 0.05, f"redo macro_set -> gain {g_redo:.3f} ~= -3.0")

        eng.call("macro_unmap", {"track_id": tid, "macro_index": 0, "mapping_id": m_gain["mappingId"]})
        ml = eng.call("macro_list", {"track_id": tid})
        check(len(ml["macros"][0]["targets"]) == 2, "macro_unmap reduced targets to 2")
        eng.call("session_undo", {})
        ml = eng.call("macro_list", {"track_id": tid})
        check(len(ml["macros"][0]["targets"]) == 3, "undo macro_unmap restored targets to 3")
        eng.call("session_redo", {})
        ml = eng.call("macro_list", {"track_id": tid})
        check(len(ml["macros"][0]["targets"]) == 2, "redo macro_unmap removed target again")
        eng.call("session_undo", {})  # keep all 3 mapped for next tests

        # Undo of macro_map removes the mapping and puts back the value it overwrote; redo re-applies it
        eq_q_idx, _ = find_param(eq_desc, "bandwidth")
        q_before = get_param_val(eng, tid, 0, eq_q_idx)
        m_q = eng.call("macro_map", {
            "track_id": tid, "macro_index": 0, "plugin_index": 0,
            "parameter_index": eq_q_idx, "min": 2.0, "max": 3.0,
        })
        q_mapped = get_param_val(eng, tid, 0, eq_q_idx)
        eng.call("session_undo", {})
        ml = eng.call("macro_list", {"track_id": tid})
        q_undo = get_param_val(eng, tid, 0, eq_q_idx)
        check(len(ml["macros"][0]["targets"]) == 3 and abs(q_undo - q_before) < 0.01 and abs(q_mapped - q_before) > 0.1,
              f"undo macro_map removed mapping and restored value ({q_before:.3f} -> {q_mapped:.3f} -> {q_undo:.3f})")
        eng.call("session_redo", {})
        ml = eng.call("macro_list", {"track_id": tid})
        q_redo = get_param_val(eng, tid, 0, eq_q_idx)
        check(len(ml["macros"][0]["targets"]) == 4 and abs(q_redo - q_mapped) < 0.01,
              f"redo macro_map re-applied mapping ({q_redo:.3f})")
        eng.call("session_undo", {})  # back to the 3 mappings

        # 5. Automation write ramp on macro:0 moves targets while Dummy transport rolls
        al = eng.call("automation_list", {"track_id": tid})
        auto_ids = [c.get("control") for c in al.get("controls", [])]
        check("macro:0" in auto_ids, "automation_list exposes macro:0")

        eng.call("automation_write", {
            "track_id": tid,
            "control": "macro:0",
            "points": [[0.0, 0.0], [1.0, 1.0]],
            "state": "play",
        })
        eng.call("transport_locate", {"sample": 0})
        eng.call("transport_play", {})
        time.sleep(0.6)
        eng.call("transport_stop", {})
        g_played = get_param_val(eng, tid, 0, eq_gain_idx)
        check(g_played > -5.5, f"automation_write ramp moved EQ gain during playback ({g_played:.3f} dB)")

        # 6. Save, stop, and reopen keep mappings, value, and curve
        eng.call("automation_set_state", {"track_id": tid, "control": "macro:0", "state": "off"})
        eng.call("macro_set", {"track_id": tid, "macro_index": 0, "value": 0.5})
        eng.call("session_save", {})
        eng.stop()

        eng.start(session_dir, "Demo", is_new=False, log_path=os.path.join(args.scratch, "engine2.log"))
        ml2 = eng.call("macro_list", {"track_id": tid})
        m0 = ml2["macros"][0]
        check(abs(float(m0["value"]) - 0.5) < 0.01, f"reopen kept macro 0 value ({m0['value']})")
        check(m0["name"] == "Tone", f"reopen kept macro 0 name ({m0['name']})")
        check(len(m0["targets"]) == 3, f"reopen kept 3 mappings ({len(m0['targets'])})")
        curves = sorted(t["curve"] for t in m0["targets"])
        check(curves == ["linear", "linear", "log"], f"reopen kept curves ({curves})")

        # 7. plugin_remove prunes the mapping without a crash
        eng.call("plugin_remove", {"id": tid, "pluginIndex": 1})
        eng.call("macro_set", {"track_id": tid, "macro_index": 0, "value": 0.8})
        ml3 = eng.call("macro_list", {"track_id": tid})
        check(len(ml3["macros"][0]["targets"]) == 2, f"plugin_remove pruned compressor mapping ({len(ml3['macros'][0]['targets'])} left)")

    finally:
        eng.stop()

    print(f"\nmacros_test: {fails} failure(s)", flush=True)
    sys.exit(fails)


if __name__ == "__main__":
    main()
