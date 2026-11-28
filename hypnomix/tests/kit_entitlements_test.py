#!/usr/bin/env python3
"""Tests for macOS engine kit hardened runtime + disable-library-validation entitlement
(r24-eng-mac-plugin-entitlement).

Stages the engine and three scanner helpers into a scratch kit folder, ad-hoc signs them
via fix_bundle.sign_kit() with --options runtime --entitlements hypnomix/engine/kit.entitlements,
verifies via codesign -dv and codesign -d --entitlements :- that runtime is enabled and
ONLY com.apple.security.cs.disable-library-validation is present, then starts the signed
engine isolated on port 5161 and runs plugin_rescan.
"""
import argparse
import json
import os
import plistlib
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOP = HERE.parent.parent
sys.path.insert(0, str(TOP / "hypnomix"))
import fix_bundle  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("--port", type=int, default=5161)
ap.add_argument("--scratch", default=None)
ap.add_argument("--build-dir", default=None, help="Path to build/ dir containing hypnomix-engine and scanners")
a = ap.parse_args()

FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


EXPECTED_ENTITLEMENT = "com.apple.security.cs.disable-library-validation"
BINARIES = ["hypnomix-engine", "ardour-vst3-scanner", "ardour-vst-scanner", "ardour-au-scanner"]

# 1. Verify kit.entitlements file itself
ent_path = TOP / "hypnomix" / "engine" / "kit.entitlements"
check("kit.entitlements exists", ent_path.is_file(), str(ent_path))
if ent_path.is_file():
    ent_data = plistlib.loads(ent_path.read_bytes())
    check("kit.entitlements has ONLY com.apple.security.cs.disable-library-validation=true",
          ent_data == {EXPECTED_ENTITLEMENT: True},
          repr(ent_data))

# Locate built binaries (this tree's build/ or --build-dir)
build_dir = Path(a.build_dir).resolve() if a.build_dir else (TOP / "build")
eng_bin_src = build_dir / "hypnomix" / "engine" / "hypnomix-engine"
if not eng_bin_src.is_file():
    check("built hypnomix-engine found", False, f"missing {eng_bin_src}")
    sys.exit(1)

scratch = Path(os.path.abspath(a.scratch or tempfile.mkdtemp(prefix="kit-ent-")))
scratch.mkdir(parents=True, exist_ok=True)
kit_dir = scratch / "kit"
kit_lib = kit_dir / "lib"
if kit_dir.exists():
    shutil.rmtree(kit_dir)
kit_lib.mkdir(parents=True, exist_ok=True)

# Stage hypnomix-engine and the three scanner helpers into scratch kit/lib
scanner_sources = {
    "hypnomix-engine": eng_bin_src,
    "ardour-vst3-scanner": build_dir / "hypnomix" / "engine" / "ardour-vst3-scanner",
    "ardour-vst-scanner": build_dir / "hypnomix" / "engine" / "ardour-vst-scanner",
    "ardour-au-scanner": build_dir / "hypnomix" / "engine" / "ardour-au-scanner",
}
fallback_sources = {
    "ardour-vst3-scanner": build_dir / "libs" / "fst" / "ardour-vst3-scanner",
    "ardour-vst-scanner": build_dir / "libs" / "fst" / "ardour-vst-scanner",
    "ardour-au-scanner": build_dir / "libs" / "auscan" / "ardour-au-scanner",
}
for name in BINARIES:
    src = scanner_sources[name]
    if not src.is_file() and name in fallback_sources:
        src = fallback_sources[name]
    check(f"source binary {name} exists", src.is_file(), str(src))
    if src.is_file():
        dst = kit_lib / name
        shutil.copy2(src, dst)
        dst.chmod(0o755)

# 2. Sign the scratch kit with fix_bundle.sign_kit (ad-hoc -s -, hardened runtime + kit.entitlements)
signed_count = fix_bundle.sign_kit(kit_dir, identity="-")
check("fix_bundle.sign_kit signed all 4 binaries", signed_count == len(BINARIES), f"signed={signed_count}")

# 3. Verify codesign -dv (runtime flag) and codesign -d --entitlements :- (exact single key)
for name in BINARIES:
    bpath = kit_lib / name
    dv = subprocess.run(["codesign", "-dv", str(bpath)], capture_output=True, text=True)
    dv_out = dv.stdout + dv.stderr
    has_runtime = "runtime" in dv_out and dv.returncode == 0
    check(f"{name}: hardened runtime flag set", has_runtime,
          next((l.strip() for l in dv_out.splitlines() if "flags=" in l), dv_out[:200]))

    de = subprocess.run(["codesign", "-d", "--entitlements", ":-", str(bpath)], capture_output=True)
    ent_ok = False
    ent_detail = ""
    if de.returncode == 0 and de.stdout.strip():
        try:
            parsed = plistlib.loads(de.stdout)
            ent_ok = (parsed == {EXPECTED_ENTITLEMENT: True})
            ent_detail = repr(parsed)
        except Exception as e:
            ent_detail = f"plist parse error: {e}"
    else:
        ent_detail = de.stderr.decode(errors="replace").strip()
    check(f"{name}: entitlements contain ONLY {EXPECTED_ENTITLEMENT}", ent_ok, ent_detail)

# 4. Start the signed hypnomix-engine isolated on port 5161 and run plugin_rescan
home_dir = scratch / "home"
hx_home = scratch / "hx_home"
hx_app = scratch / "hx_app"
vst3_dir = scratch / "vst3"
vst2_dir = scratch / "vst2"
session_dir = scratch / "SignedDemo"
for d in (home_dir, hx_home, hx_app, vst3_dir, vst2_dir):
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True, exist_ok=True)
shutil.rmtree(session_dir, ignore_errors=True)

ardev_sh = build_dir / "gtk2_ardour" / "ardev_common_waf.sh"
out_path = scratch / "engine.out"
err_path = scratch / "engine.err"
signed_engine = kit_lib / "hypnomix-engine"

# Launch signed_engine using the same env setup as engine-dev
launch_cmd = [
    "bash", "-c",
    f'TOP="{build_dir.parent}"; . "{ardev_sh}"; '
    f'export ARDOUR_MCP_PATH="$TOP/build/libs/surfaces/mcp_http"; '
    f'export ARDOUR_DLL_PATH="$TOP/build/libs:$TOP/build/libs/surfaces:$TOP/build/libs/panners:$TOP/build/libs/backends:$TOP/build/libs/vfork"; '
    f'exec "{signed_engine}" --new --backend "None (Dummy)" --port {a.port} --no-websockets "{session_dir}" SignedDemo'
]
env = dict(os.environ)
env.update({
    "HOME": str(home_dir),
    "HYPNOMIX_HOME": str(hx_home),
    "HYPNOMIX_APP_HOME": str(hx_app),
    "HYPNOMIX_DISKCARE": "off",
    "HYPNOMIX_VST3_PATH": str(vst3_dir),
    "HYPNOMIX_VST2_PATH": str(vst2_dir),
    "LV2_PATH": str(build_dir / "libs" / "LV2"),
})

proc = subprocess.Popen(launch_cmd, env=env, cwd=str(scratch), stdout=open(out_path, "w"), stderr=open(err_path, "w"))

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


try:
    ready = False
    t0 = time.time()
    while time.time() - t0 < 120:
        if out_path.exists() and "HYPNOMIX-ENGINE READY" in out_path.read_text():
            ready = True
            break
        if proc.poll() is not None:
            break
        time.sleep(0.2)
    check("signed hypnomix-engine starts with hardened runtime", ready,
          (out_path.read_text() + err_path.read_text())[-400:] if not ready else "")

    if ready:
        res, err = tool("plugin_rescan", {"formats": ["vst3"], "force": True})
        check("plugin_rescan starts on signed engine", err is None and res and res.get("started") is True,
              err or json.dumps(res))
        deadline = time.time() + 30
        final_st = None
        while time.time() < deadline:
            st, st_err = tool("plugin_scan_status")
            if st_err:
                break
            if not st.get("scanning"):
                final_st = st
                break
            time.sleep(0.05)
        check("plugin_rescan completes cleanly on signed engine",
              final_st is not None and final_st.get("ok") is True and final_st.get("scanners", {}).get("vst3") is True,
              json.dumps(final_st))
finally:
    if proc.poll() is None:
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(30)
        except subprocess.TimeoutExpired:
            proc.kill()

print(f"\n{len(PASSES)} passed, {len(FAILS)} failed  (scratch {scratch})")
sys.exit(len(FAILS))
