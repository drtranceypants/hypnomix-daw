#!/usr/bin/env python3
"""LV2 plug-in file-path properties over MCP (plugin_get_files, plugin_set_file), Dummy backend.

  plugin_file_test.py [--engine hypnomix/engine/engine-dev] [--port 5126] --scratch DIR [--sf2 PATH] [--keep]

Part A (in-tree ACE Fluid Synth, a-fluidsynth.lv2):
  - plugin_get_files lists urn:ardour:a-fluidsynth:sf2file as writable with value null
  - plugin_set_file rejects missing file, relative path, wrong property URI, too-long path (no crash/hang)
  - plugin_set_file with an existing non-SF2 file returns -32001 timeout within timeoutMs + 1 s
  - optional --sf2 PATH: verifies confirmed load and plugin_get_files read-back

Part B (minimal test LV2 hypnomix/tests/lv2/hx-pathtest.lv2 compiled into scratch LV2_PATH):
  - plugin_get_files lists urn:hypnomix:pathtest:file as writable with value null
  - plugin_set_file confirms immediately, plugin_get_files returns the path
  - second path replaces it
  - 20 quick set calls in a row all confirm while transport_get_state stays responsive

Exit status: number of failed checks. No audio device.
"""
import argparse, json, os, platform, shutil, subprocess, sys, time, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(HERE, "mpe"))
from mpe_engine import Engine, EngineError  # noqa: E402

NAME = "Demo"


class Checks:
    def __init__(self):
        self.n_fail, self.n_ok = 0, 0

    def ok(self, cond, what, detail=""):
        if cond:
            self.n_ok += 1
        else:
            self.n_fail += 1
        print("   " + ("ok    " if cond else "FAIL  ") + what + (("  [" + str(detail)[:400] + "]") if detail else ""),
              flush=True)
        return cond


def raw_call(eng, name, args=None, timeout=60):
    eng.n += 1
    body = json.dumps({"jsonrpc": "2.0", "id": eng.n, "method": "tools/call",
                       "params": {"name": name, "arguments": args or {}}}).encode()
    req = urllib.request.Request(f"http://127.0.0.1:{eng.port}/mcp", data=body,
                                 headers={"Content-Type": "application/json",
                                          "Accept": "application/json, text/event-stream"})
    return json.loads(urllib.request.urlopen(req, timeout=timeout).read())


def find_plugin_id(eng, search, exact_name):
    lst = eng.call("plugin_list_available", {"search": search})
    items = lst.get("plugins", lst) if isinstance(lst, dict) else lst
    for p in items:
        if p.get("name") == exact_name:
            return p.get("pluginId") or f"{p.get('type')}:{p.get('uniqueId')}"
    return None


def build_pathtest_bundle(scr):
    lv2_root = os.path.join(scr, "lv2")
    bundle = os.path.join(lv2_root, "hx-pathtest.lv2")
    os.makedirs(bundle, exist_ok=True)
    src_dir = os.path.join(HERE, "lv2", "hx-pathtest.lv2")
    ext = ".dylib" if platform.system() == "Darwin" else ".so"
    bin_name = "hx-pathtest" + ext
    out_bin = os.path.join(bundle, bin_name)

    inc = []
    for d in ("/opt/homebrew/include", "/usr/local/include", "/usr/include"):
        if os.path.isdir(d):
            inc.append("-I" + d)
    cmd = ["cc", "-O2", "-std=c99", "-shared", "-fPIC", *inc,
           "-o", out_bin, os.path.join(src_dir, "hx-pathtest.c")]
    subprocess.run(cmd, check=True)

    manifest = open(os.path.join(src_dir, "manifest.ttl")).read().replace("hx-pathtest.dylib", bin_name)
    with open(os.path.join(bundle, "manifest.ttl"), "w") as f:
        f.write(manifest)
    shutil.copyfile(os.path.join(src_dir, "hx-pathtest.ttl"), os.path.join(bundle, "hx-pathtest.ttl"))
    return lv2_root


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
    ap.add_argument("--port", type=int, default=5126)
    ap.add_argument("--scratch", required=True)
    ap.add_argument("--sf2", default=None, help="Optional path to an SF2 file for Part A confirmation test")
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()

    scr = os.path.abspath(a.scratch)
    if os.path.exists(scr):
        shutil.rmtree(scr)
    os.makedirs(scr)

    lv2_root = build_pathtest_bundle(scr)
    built_lv2 = os.path.join(TOP, "build", "libs", "LV2")
    lv2_parts = [lv2_root]
    if os.path.isdir(built_lv2):
        lv2_parts.append(built_lv2)
    if os.environ.get("LV2_PATH"):
        lv2_parts.append(os.environ["LV2_PATH"])
    os.environ["LV2_PATH"] = os.pathsep.join(lv2_parts)

    sess = os.path.join(scr, NAME)
    eng = Engine(a.engine, a.port, os.path.join(scr, "home"), os.path.join(scr, "engine.log"))
    c = Checks()

    eng.start(["--new", "--rate", "48000", sess, NAME])
    try:
        # ---- Part A: ACE Fluid Synth ----
        print("== Part A: ACE Fluid Synth (a-fluidsynth.lv2)", flush=True)
        eng.call("tracks_add", {"type": "midi", "name": "Keys", "count": 1})
        tl = eng.call("tracks_list", {"includeHidden": True})
        keys_id = next(t["id"] for t in tl.get("tracks", tl) if t.get("name") == "Keys")

        fs_id = find_plugin_id(eng, "Fluid", "ACE Fluid Synth")
        c.ok(fs_id is not None, "ACE Fluid Synth found in catalog", fs_id)
        if fs_id:
            eng.call("plugin_add_by_plugin_id", {"id": keys_id, "pluginId": fs_id})
            gf = eng.call("plugin_get_files", {"id": keys_id, "pluginIndex": 0, "timeoutMs": 300})
            files = gf.get("files", [])
            c.ok(len(files) == 1 and files[0].get("uri") == "urn:ardour:a-fluidsynth:sf2file"
                 and files[0].get("writable") is True and files[0].get("value") is None,
                 "plugin_get_files lists sf2file writable with value null", files)

            # Error cases
            r_missing = raw_call(eng, "plugin_set_file", {
                "id": keys_id, "pluginIndex": 0,
                "property": "urn:ardour:a-fluidsynth:sf2file",
                "path": os.path.join(scr, "does-not-exist.sf2"),
            })
            c.ok("error" in r_missing and r_missing["error"].get("code") == -32602,
                 "missing file returns -32602", r_missing)

            r_rel = raw_call(eng, "plugin_set_file", {
                "id": keys_id, "pluginIndex": 0,
                "property": "urn:ardour:a-fluidsynth:sf2file",
                "path": "relative/file.sf2",
            })
            c.ok("error" in r_rel and r_rel["error"].get("code") == -32602,
                 "relative path returns -32602", r_rel)

            bad_file = os.path.join(scr, "not_an_sf2.bin")
            with open(bad_file, "wb") as f:
                f.write(b"not a soundfont\n")

            r_wrong_prop = raw_call(eng, "plugin_set_file", {
                "id": keys_id, "pluginIndex": 0,
                "property": "urn:hypnomix:wrong",
                "path": bad_file,
            })
            c.ok("error" in r_wrong_prop and r_wrong_prop["error"].get("code") == -32602
                 and "urn:ardour:a-fluidsynth:sf2file" in r_wrong_prop["error"].get("message", ""),
                 "wrong property URI returns -32602 with available URIs", r_wrong_prop)

            r_long = raw_call(eng, "plugin_set_file", {
                "id": keys_id, "pluginIndex": 0,
                "property": "urn:ardour:a-fluidsynth:sf2file",
                "path": "/" + ("a" * 5000),
            })
            c.ok("error" in r_long and r_long["error"].get("code") == -32602,
                 "too-long path returns -32602", r_long)

            desc = eng.call("plugin_get_description", {"id": keys_id, "pluginIndex": 0})
            c.ok("plugin" in desc, "engine still answers plugin_get_description after error cases")

            # Existing non-SF2 file -> -32001 timeout within timeoutMs + 1 s
            t0 = time.monotonic()
            r_to = raw_call(eng, "plugin_set_file", {
                "id": keys_id, "pluginIndex": 0,
                "property": "urn:ardour:a-fluidsynth:sf2file",
                "path": bad_file,
                "timeoutMs": 600,
            })
            elapsed = time.monotonic() - t0
            c.ok("error" in r_to and r_to["error"].get("code") == -32001 and elapsed <= 1.6,
                 f"non-SF2 file returns -32001 within timeoutMs+1s ({elapsed:.2f}s)", r_to)

            desc2 = eng.call("plugin_get_description", {"id": keys_id, "pluginIndex": 0})
            c.ok("plugin" in desc2, "engine still alive after -32001 timeout")

            if a.sf2:
                sf2_abs = os.path.abspath(a.sf2)
                res = eng.call("plugin_set_file", {
                    "id": keys_id, "pluginIndex": 0,
                    "property": "urn:ardour:a-fluidsynth:sf2file",
                    "path": sf2_abs,
                })
                c.ok(res.get("confirmed") is True and res.get("value") == sf2_abs,
                     "SF2 load confirmed", res)
                gf2 = eng.call("plugin_get_files", {"id": keys_id, "pluginIndex": 0})
                c.ok(gf2["files"][0].get("value") == sf2_abs, "plugin_get_files read-back matches SF2", gf2)

        # ---- Part B: hx-pathtest.lv2 ----
        print("== Part B: HypnoMix PathTest (hx-pathtest.lv2)", flush=True)
        eng.call("tracks_add", {"type": "audio", "name": "Lead", "count": 1})
        tl = eng.call("tracks_list", {"includeHidden": True})
        lead_id = next(t["id"] for t in tl.get("tracks", tl) if t.get("name") == "Lead")

        pt_id = find_plugin_id(eng, "PathTest", "HypnoMix PathTest")
        c.ok(pt_id is not None, "HypnoMix PathTest found via LV2_PATH", pt_id)
        if pt_id:
            eng.call("plugin_add_by_plugin_id", {"id": lead_id, "pluginId": pt_id})
            gf = eng.call("plugin_get_files", {"id": lead_id, "pluginIndex": 0, "timeoutMs": 200})
            files = gf.get("files", [])
            c.ok(len(files) == 1 and files[0].get("uri") == "urn:hypnomix:pathtest:file"
                 and files[0].get("writable") is True and files[0].get("value") is None,
                 "pathtest plugin_get_files lists property with value null", files)

            f1 = os.path.join(scr, "sample_a.wav")
            f2 = os.path.join(scr, "sample_b.wav")
            open(f1, "wb").write(b"a")
            open(f2, "wb").write(b"b")

            res1 = eng.call("plugin_set_file", {
                "id": lead_id, "pluginIndex": 0,
                "property": "urn:hypnomix:pathtest:file",
                "path": f1,
                "timeoutMs": 2000,
            })
            c.ok(res1.get("confirmed") is True and res1.get("value") == f1
                 and isinstance(res1.get("waitedMs"), int) and res1["waitedMs"] < 1000,
                 "pathtest first set confirms quickly", res1)

            gf1 = eng.call("plugin_get_files", {"id": lead_id, "pluginIndex": 0, "timeoutMs": 500})
            c.ok(gf1["files"][0].get("value") == f1, "pathtest get_files returns first path", gf1)

            res2 = eng.call("plugin_set_file", {
                "id": lead_id, "pluginIndex": 0,
                "property": "urn:hypnomix:pathtest:file",
                "path": f2,
                "timeoutMs": 2000,
            })
            c.ok(res2.get("confirmed") is True and res2.get("value") == f2,
                 "pathtest second path replaces first", res2)

            # 20 quick set calls in a row with transport_get_state between them
            batch_ok = True
            for i in range(20):
                fp = os.path.join(scr, f"burst_{i}.wav")
                open(fp, "wb").write(b"x")
                r = eng.call("plugin_set_file", {
                    "id": lead_id, "pluginIndex": 0,
                    "property": "urn:hypnomix:pathtest:file",
                    "path": fp,
                    "timeoutMs": 2000,
                })
                ts = eng.call("transport_get_state")
                if not (r.get("confirmed") is True and r.get("value") == fp and isinstance(ts, dict)):
                    batch_ok = False
                    break
            c.ok(batch_ok, "20 consecutive plugin_set_file calls confirm with transport responsive")
    finally:
        eng.stop()
        if not a.keep and c.n_fail == 0:
            shutil.rmtree(scr, ignore_errors=True)

    print(f"# {c.n_ok} ok, {c.n_fail} failed", flush=True)
    return c.n_fail


if __name__ == "__main__":
    sys.exit(main())
