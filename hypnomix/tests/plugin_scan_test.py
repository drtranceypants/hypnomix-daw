#!/usr/bin/env python3
"""Tests for out-of-process plug-in scanner helpers, plugin_rescan / plugin_scan_status,
and LV2 plug-in categories.

Never scans or loads the user's real ~/Library or /Library plug-in folders:
uses isolated HOME / HYPNOMIX_HOME / HYPNOMIX_APP_HOME and HYPNOMIX_VST3_PATH / HYPNOMIX_VST2_PATH
pointing at scratch directories.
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

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(TOP, "hypnomix"))
import fix_bundle  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=5071)
ap.add_argument("--scratch", default=None)
a = ap.parse_args()
a.engine = os.path.abspath(a.engine)  # the engine runs with cwd=scratch (run_all.sh passes a relative path)

FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


# 1. Scanner helpers in build output and engine kit packaging list
eng_dir = os.path.join(TOP, "build", "hypnomix", "engine")
expected_scanners = ["ardour-vst3-scanner", "ardour-vst-scanner", "ardour-au-scanner"]
missing_build = [n for n in expected_scanners if not os.path.isfile(os.path.join(eng_dir, n))]
check("scanner helpers exist next to hypnomix-engine in build output", not missing_build,
      f"missing: {missing_build}" if missing_build else ", ".join(expected_scanners))

missing_kit_cfg = [n for n in expected_scanners if n not in fix_bundle.KIT_EXTRA_LIBS]
check("fix_bundle.py KIT_EXTRA_LIBS includes all scanner helpers", not missing_kit_cfg,
      f"missing: {missing_kit_cfg}" if missing_kit_cfg else "all present")

kit_dir = os.path.join(TOP, "tools", "osx_packaging", "HypnomixEngine", "lib")
if os.path.isdir(kit_dir):
    missing_kit = [n for n in expected_scanners if not os.path.isfile(os.path.join(kit_dir, n))]
    check("scanner helpers exist in packaged HypnomixEngine/lib", not missing_kit,
          f"missing: {missing_kit}" if missing_kit else "all present")

# 2. Isolated scratch environment
scratch = os.path.abspath(a.scratch or tempfile.mkdtemp(prefix="plugin-scan-"))
os.makedirs(scratch, exist_ok=True)
home_dir = os.path.join(scratch, "home")
hx_home = os.path.join(scratch, "hx_home")
hx_app = os.path.join(scratch, "hx_app")
vst3_dir = os.path.join(scratch, "vst3")
vst2_dir = os.path.join(scratch, "vst2")
session_dir = os.path.join(scratch, "Demo")
for d in (home_dir, hx_home, hx_app, vst3_dir, vst2_dir):
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d, exist_ok=True)
shutil.rmtree(session_dir, ignore_errors=True)

env = dict(os.environ)
env.update({
    "HOME": home_dir,
    "HYPNOMIX_HOME": hx_home,
    "HYPNOMIX_APP_HOME": hx_app,
    "HYPNOMIX_DISKCARE": "off",
    "HYPNOMIX_VST3_PATH": vst3_dir,
    "HYPNOMIX_VST2_PATH": vst2_dir,
    "LV2_PATH": os.path.join(TOP, "build", "libs", "LV2"),
})

out_path = os.path.join(scratch, "engine.out")
err_path = os.path.join(scratch, "engine.err")
cmd = [a.engine, "--new", "--backend", "None (Dummy)", "--port", str(a.port), "--no-websockets", session_dir, "Demo"]
proc = subprocess.Popen(cmd, env=env, cwd=scratch, stdout=open(out_path, "w"), stderr=open(err_path, "w"))

N = [0]


def tool(name, arguments=None, timeout=60):
    N[0] += 1
    body = json.dumps({
        "jsonrpc": "2.0",
        "id": N[0],
        "method": "tools/call",
        "params": {"name": name, "arguments": arguments or {}},
    }).encode()
    req = urllib.request.Request(
        f"http://127.0.0.1:{a.port}/mcp",
        data=body,
        headers={"Content-Type": "application/json", "Accept": "application/json, text/event-stream"},
    )
    r = json.loads(urllib.request.urlopen(req, timeout=timeout).read())
    if "error" in r:
        return None, r["error"].get("message", str(r["error"]))
    res = r.get("result", {})
    if res.get("isError"):
        return None, json.dumps(res)[:400]
    return res.get("structuredContent", res), None


def wait_ready():
    t0 = time.time()
    while time.time() - t0 < 120:
        if os.path.exists(out_path) and "HYPNOMIX-ENGINE READY" in open(out_path).read():
            return True
        if proc.poll() is not None:
            return False
        time.sleep(0.2)
    return False


try:
    ready = wait_ready()
    check("engine starts with isolated scratch environment", ready,
          (open(out_path).read() + open(err_path).read())[-400:] if not ready else "")

    if ready:
        # 3. plugin_scan_status reports idle and scanners available
        st, err = tool("plugin_scan_status")
        check("plugin_scan_status reports idle and scanners available",
              err is None and st and st.get("scanning") is False and st.get("scanners", {}).get("vst3") is True,
              err or json.dumps(st))

        # 3b. Invalid timeoutSec rejected with error
        _, err_bad_to = tool("plugin_rescan", {"formats": ["vst3"], "timeoutSec": 0})
        check("plugin_rescan rejects timeoutSec <= 0", err_bad_to is not None, str(err_bad_to))
        _, err_bad_to2 = tool("plugin_rescan", {"formats": ["vst3"], "timeoutSec": "abc"})
        check("plugin_rescan rejects non-integer timeoutSec", err_bad_to2 is not None, str(err_bad_to2))

        def run_rescan_and_poll(args, max_wait=30.0):
            start_res, start_err = tool("plugin_rescan", args)
            if start_err is not None or not start_res or not start_res.get("started"):
                return None, start_err or json.dumps(start_res), 0
            polls = 0
            deadline = time.time() + max_wait
            while time.time() < deadline:
                cur, cur_err = tool("plugin_scan_status")
                polls += 1
                if cur_err is not None:
                    return None, cur_err, polls
                if not cur.get("scanning"):
                    return cur, None, polls
                time.sleep(0.05)
            return None, "timed out waiting for scan", polls

        # 4. plugin_rescan on empty VST3 folder starts async and finishes with 0 count quickly
        t0 = time.time()
        res, err, polls = run_rescan_and_poll({"formats": ["vst3"], "force": True})
        dt = time.time() - t0
        check("plugin_rescan on empty VST3 folder completes async with 0 count",
              err is None and res and res.get("ok") is True and res.get("counts", {}).get("vst3") == 0
              and len(res.get("failed", [])) == 0 and polls >= 1 and dt < 15.0,
              err or f"dt={dt:.2f}s polls={polls} res={json.dumps(res)}")

        # 5. Deliberately broken fake VST3 bundle in scratch folder: scan fails, engine stays up
        broken_bundle = os.path.join(vst3_dir, "BrokenDemo.vst3")
        macos_dir = os.path.join(broken_bundle, "Contents", "MacOS")
        os.makedirs(macos_dir, exist_ok=True)
        with open(os.path.join(broken_bundle, "Contents", "Info.plist"), "w") as f:
            f.write('<?xml version="1.0" encoding="UTF-8"?>\n'
                    '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" '
                    '"http://www.apple.com/DTDs/PropertyList-1.0.dtd">\n'
                    '<plist version="1.0"><dict>'
                    '<key>CFBundleExecutable</key><string>BrokenDemo</string>'
                    '<key>CFBundleIdentifier</key><string>org.hypnomix.test.brokendemo</string>'
                    '<key>CFBundleName</key><string>BrokenDemo</string>'
                    '<key>CFBundlePackageType</key><string>BNDL</string>'
                    '</dict></plist>\n')
        broken_bin = os.path.join(macos_dir, "BrokenDemo")
        with open(broken_bin, "wb") as f:
            f.write(b"NOT_A_VALID_MACHO_BINARY_FOR_TEST\x00" * 16)
        os.chmod(broken_bin, 0o755)

        res2, err2, _ = run_rescan_and_poll({"formats": ["vst3"], "force": True})
        failed_list = (res2 or {}).get("failed", [])
        matched = [x for x in failed_list if "BrokenDemo.vst3" in x.get("path", "") and x.get("reason")]
        reason_ok = bool(matched) and not matched[0]["reason"].startswith("VST3 module-path")
        check("broken fake VST3 bundle reported with real error reason (not module-path header)",
              err2 is None and res2 and res2.get("ok") is True and reason_ok,
              err2 or json.dumps(res2))

        # 5b. Remove broken bundle and rescan: stale entry must no longer appear
        shutil.rmtree(broken_bundle, ignore_errors=True)
        res3, err3, _ = run_rescan_and_poll({"formats": ["vst3"], "force": True})
        stale = [x for x in (res3 or {}).get("failed", []) if "BrokenDemo.vst3" in x.get("path", "")]
        check("removed broken VST3 bundle no longer appears after rescan",
              err3 is None and res3 and res3.get("ok") is True and len(stale) == 0,
              err3 or json.dumps(res3))

        info, err_info = tool("session_get_info")
        check("engine stays up after broken VST3 scan", err_info is None and info is not None, err_info or "")

        # 6. LV2 categories for ACE / HypnoMix LV2s are not empty, not "Plugin", and normalized (no "Plugin" suffix)
        lv2_res, lv2_err = tool("plugin_list_available", {"type": "lv2"})
        lv2s = (lv2_res or {}).get("plugins", [])
        targets = {}
        for p in lv2s:
            uid = p.get("uniqueId", "")
            if uid in ("urn:ardour:a-reverb", "urn:ardour:a-delay", "urn:ardour:a-comp",
                       "urn:ardour:a-eq", "urn:hypnomix:limiter", "urn:hypnomix:utility"):
                targets[uid] = p.get("category", "")
        bad = {k: v for k, v in targets.items() if not v or v == "Plugin" or v.endswith("Plugin")}
        check("ACE and HypnoMix LV2 categories are non-empty, specific, and normalized",
              lv2_err is None and len(targets) >= 4 and not bad,
              lv2_err or f"found={targets}")

        # 7. A fake VST3 bundle that hangs while loading: the per-plug-in timeout ends the scan, list/add
        #    calls are refused while it runs, and the persistent scan timeout is put back afterwards.
        clang = shutil.which("clang")
        if clang:
            hang_src = os.path.join(scratch, "hang.c")
            with open(hang_src, "w") as f:
                f.write("#include <unistd.h>\n"
                        "__attribute__((constructor)) static void hang(void) { sleep(60); }\n"
                        "void* GetPluginFactory(void) { return 0; }\n")
            hang_bundle = os.path.join(vst3_dir, "HangDemo.vst3")
            os.makedirs(os.path.join(hang_bundle, "Contents", "MacOS"), exist_ok=True)
            with open(os.path.join(hang_bundle, "Contents", "Info.plist"), "w") as f:
                f.write('<?xml version="1.0" encoding="UTF-8"?>\n<plist version="1.0"><dict>'
                        '<key>CFBundleExecutable</key><string>HangDemo</string>'
                        '<key>CFBundleIdentifier</key><string>org.hypnomix.test.hangdemo</string>'
                        '<key>CFBundlePackageType</key><string>BNDL</string></dict></plist>\n')
            built = subprocess.run([clang, "-bundle", "-o", os.path.join(hang_bundle, "Contents", "MacOS", "HangDemo"),
                                    hang_src], capture_output=True).returncode == 0
            if check("hanging fake VST3 bundle builds", built):
                start, serr = tool("plugin_rescan", {"formats": ["vst3"], "force": True, "timeoutSec": 1})
                refused = None
                t0, final = time.time(), None
                while time.time() - t0 < 20:
                    cur, cerr = tool("plugin_scan_status")
                    if cerr is not None:
                        break
                    if cur.get("scanning"):
                        if refused is None:
                            _, lerr = tool("plugin_list_available", {"type": "lv2"})
                            _, aerr = tool("plugin_add_by_plugin_id", {"id": "1", "pluginId": "lv2:urn:ardour:a-comp"})
                            refused = (lerr or "") + " | " + (aerr or "")
                    else:
                        final = cur
                        break
                    time.sleep(0.2)
                dt = time.time() - t0
                check("plugin_list_available and plugin_add refused while a scan runs",
                      refused is not None and refused.count("Plug-in scan in progress") == 2, str(refused))
                timed = [x for x in (final or {}).get("failed", []) if "HangDemo.vst3" in x.get("path", "")]
                check("hanging VST3 bundle ends the scan through the per-plug-in timeout",
                      serr is None and final is not None and dt < 15.0 and bool(timed)
                      and timed[0].get("status") == "timeout",
                      serr or f"dt={dt:.1f}s final={json.dumps(final)[:400]}")
                cfg = os.path.join(home_dir, "Library", "Preferences", "Hypnomix9", "config")
                saved = [ln.strip() for ln in open(cfg)] if os.path.exists(cfg) else []
                saved = [ln for ln in saved if '"plugin-scan-timeout"' in ln]
                # restored to the default, the option is simply not written; the temporary values must not stay
                check("persistent plugin-scan-timeout is restored after rescans (not 10 or 300)",
                      os.path.exists(cfg) and not any('value="10"' in ln or 'value="300"' in ln for ln in saved),
                      str(saved) or "default (not written)")
                shutil.rmtree(hang_bundle, ignore_errors=True)
finally:
    if proc.poll() is None:
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(30)
        except subprocess.TimeoutExpired:
            proc.kill()

print(f"\n{len(PASSES)} passed, {len(FAILS)} failed  (scratch {scratch})")
sys.exit(len(FAILS))
