#!/usr/bin/env python3
"""Plug-in control metadata and inline display over MCP, on the Dummy backend.

  plugin_controls_test.py [--engine hypnomix/engine/engine-dev] [--port 5072] --scratch DIR [--keep]

A new session "Demo" with an audio track "Lead". Checks:
  eq_desc      ACE EQ parameter descriptions include default, unit (Hz for frequency, dB for gain),
               step, stepKind, and group; toggle/enum controls carry step info.
  comp_desc    ACE Compressor parameter descriptions include default, unit (dB / ms / %),
               step, stepKind, and group; toggle controls carry stepKind == "toggle".
  inline_ok    plugin_inline_display returns a valid PNG (8-byte PNG signature + positive width/height)
               for ACE EQ (and ACE Compressor).
  inline_none  plugin_inline_display refuses with a clear message for a plug-in with no inline display
               (ACE Amplifier).
  inline_lua   a Lua plug-in's render_inline script (ACE Inline Scope) is drawn into a valid PNG, and so is one
               that draws text with Cairo.PangoLayout (ACE DTMF Phone).
  rate_limit   more than 10 rapid calls/s to plugin_inline_display on one plug-in are rate-limited.
Exit status: number of failed checks.
"""
import argparse, base64, json, os, shutil, signal, struct, subprocess, sys, time, urllib.request
from pathlib import Path

TOP = Path(__file__).resolve().parents[2]
PNG_SIG = b"\x89PNG\r\n\x1a\n"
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


def start(engine, args, port, log):
    eng = subprocess.Popen([engine, "--backend", "None (Dummy)", "--port", str(port), "--no-websockets",
                            "--parent-pid", str(os.getpid())] + args,
                           stdout=subprocess.PIPE, stderr=open(log, "a"), text=True)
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


def png_size(b):
    """(width, height) from a PNG's IHDR chunk, or None."""
    if len(b) < 24 or not b.startswith(PNG_SIG) or b[12:16] != b"IHDR":
        return None
    return struct.unpack(">II", b[16:24])


def find_plugin(avail, needle):
    for p in avail:
        if needle.lower() in p.get("name", "").lower():
            return p
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=str(TOP / "hypnomix/engine/engine-dev"))
    ap.add_argument("--port", type=int, default=5072)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    scr = Path(a.scratch)
    if scr.exists():
        shutil.rmtree(scr)
    scr.mkdir(parents=True)
    sess = scr / "Demo"
    log = scr / "engine.log"

    eng = start(a.engine, ["--new", str(sess), "Demo"], a.port, log)
    if not check("engine_start", eng is not None, f"see {log}"):
        sys.exit(1)

    try:
        mcp = MCP(a.port)
        mcp.call("tracks_add", {"type": "audio", "name": "Lead", "count": 1, "inputChannels": 2, "outputChannels": 2})
        tracks = mcp.call("tracks_list", {})["tracks"]
        tid = next(t["id"] for t in tracks if t.get("name") == "Lead")

        avail = mcp.call("plugin_list_available", {})["plugins"]
        eq_p = find_plugin(avail, "ACE EQ")
        comp_p = find_plugin(avail, "ACE Compressor (stereo)") or find_plugin(avail, "ACE Compressor")
        amp_p = find_plugin(avail, "ACE Amplifier")
        check("stock_plugins_found", bool(eq_p and comp_p and amp_p),
              f"eq={bool(eq_p)} comp={bool(comp_p)} amp={bool(amp_p)}")

        mcp.call("plugin_add_by_plugin_id", {"id": tid, "pluginId": eq_p.get("pluginId") or eq_p["uniqueId"]})
        mcp.call("plugin_add_by_plugin_id", {"id": tid, "pluginId": comp_p.get("pluginId") or comp_p["uniqueId"]})
        mcp.call("plugin_add_by_plugin_id", {"id": tid, "pluginId": amp_p.get("pluginId") or amp_p["uniqueId"]})

        # 1. ACE EQ control metadata
        eq_desc = mcp.call("plugin_get_description", {"id": tid, "pluginIndex": 0})
        eq_params = eq_desc["parameters"]
        required_keys = {"default", "unit", "step", "stepKind", "group"}
        check("eq_has_new_fields",
              len(eq_params) > 0 and all(required_keys.issubset(p.keys()) for p in eq_params),
              eq_params[0] if eq_params else "empty")

        hz_params = [p for p in eq_params if p["unit"] == "Hz"]
        db_params = [p for p in eq_params if p["unit"] == "dB"]
        check("eq_units_hz_db", len(hz_params) >= 4 and len(db_params) >= 4,
              f"hz={len(hz_params)} db={len(db_params)}")

        discrete_eq = [p for p in eq_params if p["stepKind"] in ("toggle", "enum", "integer")]
        check("eq_discrete_step_info",
              len(discrete_eq) >= 1 and all(p["step"] >= 1.0 for p in discrete_eq),
              discrete_eq[:3])

        # 2. ACE Compressor control metadata
        comp_desc = mcp.call("plugin_get_description", {"id": tid, "pluginIndex": 1})
        comp_params = comp_desc["parameters"]
        check("comp_has_new_fields",
              len(comp_params) > 0 and all(required_keys.issubset(p.keys()) for p in comp_params),
              comp_params[0] if comp_params else "empty")
        comp_units = {p["unit"] for p in comp_params}
        comp_by = {p.get("label"): p for p in comp_params}
        check("comp_units_sensible",
              "dB" in comp_units
              and all(comp_by.get(n, {}).get("unit") == "ms" for n in ("Attack", "Release"))
              and comp_by.get("Mix", {}).get("unit") == "%",
              f"units={sorted(comp_units)} " + str({n: comp_by.get(n, {}).get("unit") for n in ("Attack", "Release", "Mix")}))
        comp_toggles = [p for p in comp_params if p["stepKind"] == "toggle"]
        check("comp_toggle_step_info",
              len(comp_toggles) >= 1 and all(p["step"] == 1.0 for p in comp_toggles),
              comp_toggles[:3])

        # 3. Inline display on ACE EQ (index 0) and ACE Compressor (index 1)
        eq_img = mcp.call("plugin_inline_display", {
            "track_id": tid, "processor_id": "0", "width": 240, "height": 120
        })
        eq_bytes = base64.b64decode(eq_img["pngBase64"])
        check("inline_display_eq_png",
              eq_img["mimeType"] == "image/png"
              and eq_img["width"] > 0 and eq_img["height"] > 0
              and eq_bytes.startswith(PNG_SIG)
              and png_size(eq_bytes) == (eq_img["width"], eq_img["height"]),
              f"w={eq_img.get('width')} h={eq_img.get('height')} sig={eq_bytes[:8]!r}")

        comp_img = mcp.call("plugin_inline_display", {
            "track_id": tid, "processor_id": "1", "width": 200, "height": 100
        })
        comp_bytes = base64.b64decode(comp_img["pngBase64"])
        check("inline_display_comp_png",
              comp_img["mimeType"] == "image/png"
              and comp_img["width"] > 0 and comp_img["height"] > 0
              and comp_bytes.startswith(PNG_SIG)
              and png_size(comp_bytes) == (comp_img["width"], comp_img["height"]),
              f"w={comp_img.get('width')} h={comp_img.get('height')} sig={comp_bytes[:8]!r}")

        # 4. Refusal on a plug-in with no inline display (ACE Amplifier, index 2)
        err = mcp.error("plugin_inline_display", {
            "track_id": tid, "processor_id": "2", "width": 200, "height": 100
        })
        check("inline_display_refuse_none",
              bool(err) and "inline display" in err.lower(),
              f"err={err!r}")

        # 4b. A Lua plug-in with an inline display (ACE Inline Scope) renders a valid PNG
        scope_p = find_plugin(avail, "ACE Inline Scope")
        if check("lua_scope_found", bool(scope_p)):
            mcp.call("plugin_add_by_plugin_id", {"id": tid, "pluginId": scope_p.get("pluginId") or scope_p["uniqueId"]})
            lua_img = mcp.call("plugin_inline_display", {
                "track_id": tid, "processor_id": "3", "width": 200, "height": 100
            })
            lua_bytes = base64.b64decode(lua_img["pngBase64"])
            check("inline_display_lua_png",
                  lua_img["mimeType"] == "image/png"
                  and lua_img["width"] > 0 and lua_img["height"] > 0
                  and lua_bytes.startswith(PNG_SIG)
                  and png_size(lua_bytes) == (lua_img["width"], lua_img["height"]),
                  f"w={lua_img.get('width')} h={lua_img.get('height')} sig={lua_bytes[:8]!r}")

        # 4c. A Lua inline display that draws text (Cairo.PangoLayout: ACE DTMF Phone) renders too
        dtmf_p = find_plugin(avail, "ACE DTMF Phone")
        if check("lua_dtmf_found", bool(dtmf_p)):
            mcp.call("plugin_add_by_plugin_id", {"id": tid, "pluginId": dtmf_p.get("pluginId") or dtmf_p["uniqueId"]})
            try:
                txt_img = mcp.call("plugin_inline_display", {
                    "track_id": tid, "processor_id": "4", "width": 200, "height": 100
                })
                txt_bytes = base64.b64decode(txt_img["pngBase64"])
                txt_ok = txt_bytes.startswith(PNG_SIG) and png_size(txt_bytes) == (txt_img["width"], txt_img["height"])
            except Exception as e:  # the engine going away here was a Pango crash
                txt_ok, txt_img = False, {"error": str(e)}
            check("inline_display_lua_pango_png", txt_ok, f"{str(txt_img)[:200]}")

        # 5. Rate limit: >10 calls/s on ACE EQ is refused
        rate_err = ""
        for _ in range(15):
            e = mcp.error("plugin_inline_display", {
                "track_id": tid, "processor_id": "0", "width": 160, "height": 80
            })
            if e:
                rate_err = e
                break
        check("inline_display_rate_limit",
              bool(rate_err) and "rate limit" in rate_err.lower(),
              f"rate_err={rate_err!r}")
    finally:
        stop(eng)
        if not a.keep and fail == 0:
            shutil.rmtree(scr, ignore_errors=True)

    print(f"# {ok} passed, {fail} failed")
    sys.exit(fail)


if __name__ == "__main__":
    main()
