#!/usr/bin/env python3
"""The engine kit (tools/osx_packaging/HypnomixEngine, made by osx_build --hypnomix / fix_bundle.py --engine-kit)
runs on its own, copied anywhere, with no Homebrew and no build tree.

  engine_kit_test.py KIT [--scratch DIR] [--port 4931] [--stem Vocals.wav] [--websockets]

1. Copies KIT to SCRATCH/App.app/Contents/Resources/engine (as the unified app embeds it); nothing else is moved.
2. Static: every Mach-O load command and LC_RPATH in the copy stays inside it (or the system), every file is signed.
3. Runs the copy's bin/hypnomix-engine with --new --backend "None (Dummy)" on a new session under sandbox-exec, with
   a clean environment (no DYLD_*, no ARDOUR_* paths) and file reads of /opt/homebrew, /usr/local and this source
   tree denied: imports a stem over MCP, lists the ACE and Hypnomix (hx) LV2 plug-ins and adds both to the track,
   gets the region's peaks, exports the mix, stops it with SIGTERM (STOPPED, status 0).
4. Runs the copied engine binary again (directly, so dyld sees DYLD_PRINT_LIBRARIES) and checks that every image
   it loaded, the surfaces, panners and backend included, comes from the copy or the system.
Exit status = number of failed checks.
"""
import argparse, json, os, re, shutil, signal, socket, subprocess, sys, tempfile, time, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(TOP, "hypnomix"))
import fix_bundle  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("kit")
ap.add_argument("--scratch", default=None)
ap.add_argument("--port", type=int, default=4931)
ap.add_argument("--stem", default=os.path.expanduser("~/ai-producer/stems/Hollow/Vocals.wav"))
ap.add_argument("--websockets", action="store_true", help="also start the WebSockets surface (fixed port 3818)")
a = ap.parse_args()

FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


scratch = os.path.abspath(a.scratch or tempfile.mkdtemp(prefix="engine-kit-"))
os.makedirs(scratch, exist_ok=True)
app = os.path.join(scratch, "App.app")
kit = os.path.join(app, "Contents", "Resources", "engine")
shutil.rmtree(app, ignore_errors=True)
shutil.copytree(os.path.abspath(a.kit), kit, symlinks=True)
home = os.path.join(scratch, "home")
shutil.rmtree(home, ignore_errors=True)
os.makedirs(home)
session = os.path.join(scratch, "session")
shutil.rmtree(session, ignore_errors=True)
print(f"kit copied to {kit}")

# 2. static
problems = fix_bundle.check_kit(fix_bundle.Path(kit), quiet=True)
check("every load command and rpath stays in the kit or the system; every file signed", not problems, "; ".join(problems[:5]))
brew_refs = []
for f in fix_bundle.machos(fix_bundle.Path(kit)):
    out = fix_bundle.run("otool", "-l", str(f)).stdout
    if "/opt/homebrew" in out or "/usr/local/" in out or TOP in out:
        brew_refs.append(str(f))
check("no load command mentions /opt/homebrew, /usr/local or the build tree", not brew_refs, ", ".join(brew_refs[:3]))


# 3. sandboxed run over MCP
def port_free(p):
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        s.bind(("127.0.0.1", p))
        return True
    except OSError:
        return False
    finally:
        s.close()


if not port_free(a.port):
    sys.exit(f"port {a.port} is in use: pick another with --port")
if a.websockets and not port_free(3818):
    sys.exit("port 3818 (WebSockets) is in use: run without --websockets")

clean_env = {"HOME": home, "PATH": "/usr/bin:/bin:/usr/sbin:/sbin", "TMPDIR": scratch + "/", "LANG": "en_US.UTF-8"}
denied = ["/opt/homebrew", "/usr/local", TOP]
profile = "(version 1)(allow default)" + "".join(f'(deny file-read* (subpath "{d}"))' for d in denied)
args = [os.path.join(kit, "bin", "hypnomix-engine"), "--new", "--backend", "None (Dummy)", "--port", str(a.port)]
if not a.websockets:
    args.append("--no-websockets")
args += [session, "Kit"]
out_path, err_path = os.path.join(scratch, "engine.out"), os.path.join(scratch, "engine.err")
proc = subprocess.Popen(["/usr/bin/sandbox-exec", "-p", profile] + args, env=clean_env, cwd=scratch,
                        stdout=open(out_path, "w"), stderr=open(err_path, "w"))


def wait_ready(path, p):
    t0 = time.time()
    while time.time() - t0 < 120:
        txt = open(path).read()
        if "HYPNOMIX-ENGINE READY" in txt:
            return txt
        if p.poll() is not None:
            return None
        time.sleep(0.2)
    return None


ready = wait_ready(out_path, proc)
check("the copied kit's engine starts (sandboxed: no Homebrew, no build tree, clean environment)", ready is not None,
      (open(out_path).read() + open(err_path).read())[-600:] if ready is None else ready.strip())
N = [0]


def tool(name, args=None, timeout=600):
    N[0] += 1
    body = json.dumps({"jsonrpc": "2.0", "id": N[0], "method": "tools/call",
                       "params": {"name": name, "arguments": args or {}}}).encode()
    req = urllib.request.Request(f"http://127.0.0.1:{a.port}/mcp", data=body,
                                 headers={"Content-Type": "application/json", "Accept": "application/json, text/event-stream"})
    r = json.loads(urllib.request.urlopen(req, timeout=timeout).read())
    if "error" in r:
        return None, r["error"].get("message", str(r["error"]))
    res = r.get("result", {})
    if res.get("isError"):
        return None, json.dumps(res)[:400]
    return res.get("structuredContent", res), None


try:
    if ready:
        imp, e = tool("session_import_audio", {"paths": [a.stem], "names": ["Vocals"]})
        check("session_import_audio", e is None and imp["imported"], e or "")
        track, region = (imp["imported"][0]["trackId"], imp["imported"][0]["regionId"]) if imp else (None, None)

        av, e = tool("plugin_list_available")
        flat = json.dumps(av or {})
        check("plug-in list has the ACE and Hypnomix LV2 plug-ins",
              all(u in flat for u in ("urn:ardour:a-comp", "urn:ardour:a-eq", "urn:hypnomix:limiter", "urn:hypnomix:utility")), e or "")
        for uri in ("lv2:urn:ardour:a-comp", "lv2:urn:hypnomix:limiter"):
            r, e = tool("plugin_add_by_plugin_id", {"id": track, "pluginId": uri})
            check(f"plugin_add_by_plugin_id {uri}", e is None, e or "")

        pk, e = None, None
        for _ in range(120):
            pk, e = tool("region_get_peaks", {"region_id": region, "width_px": 400})
            if e is None or "-32002" not in e and "not ready" not in e.lower():
                break
            time.sleep(0.25)
        vals = [abs(float(v)) for v in re.findall(r"-?\d+\.\d+(?:e-?\d+)?", json.dumps(pk or {}))]
        check("region_get_peaks: a waveform with signal", e is None and pk is not None and max(vals or [0]) > 0.01, e or "")

        wav = os.path.join(scratch, "mix.wav")
        x, e = tool("session_export_mix", {"path": wav, "start_samples": 0, "end_samples": 48000 * 20, "wait_ms": 300000}, 400)
        ok = e is None and x.get("state") == "done" and os.path.getsize(wav) > 48000 * 20 * 2 * 3
        check("session_export_mix: a 20 s bounce with analysis", ok and x.get("analysis") is not None,
              e or json.dumps({k: x.get(k) for k in ("state", "analysis", "error")}))
finally:
    if proc.poll() is None:
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(60)
        except subprocess.TimeoutExpired:
            proc.kill()
check("SIGTERM: STOPPED, exit status 0", proc.returncode == 0 and "HYPNOMIX-ENGINE STOPPED" in open(out_path).read(),
      f"status {proc.returncode}")
err = open(err_path).read()
check("nothing denied by the sandbox was needed (no 'Operation not permitted' / dlopen errors)",
      "Operation not permitted" not in err and "dlopen" not in err.lower() and "image not found" not in err.lower(),
      [l for l in err.splitlines() if "permitted" in l or "dlopen" in l.lower()][:3])

# 4. what dyld loads: the binary itself (the launcher is a /bin/sh script, and SIP drops DYLD_* for it)
env = dict(clean_env)
env.update({"ARDOUR_DATA_PATH": kit + "/share", "ARDOUR_CONFIG_PATH": kit + "/share", "ARDOUR_INSTANT_XML_PATH": kit + "/share",
            "ARDOUR_DLL_PATH": kit + "/lib", "VAMP_PATH": kit + "/lib", "DYLD_PRINT_LIBRARIES": "1"})
shutil.rmtree(session, ignore_errors=True)
# A kit signed with the hardened runtime makes dyld ignore DYLD_* (no allow-dyld-environment-variables entitlement,
# on purpose). Re-sign only this scratch copy's binary ad hoc, without the runtime flag, so the probe can see the loads.
_eng = os.path.join(kit, "lib", "hypnomix-engine")
if "runtime" in subprocess.run(["codesign", "-dv", _eng], capture_output=True, text=True).stderr:
    subprocess.run(["codesign", "--force", "--sign", "-", _eng], capture_output=True)
out2, err2 = os.path.join(scratch, "engine2.out"), os.path.join(scratch, "engine2.err")
p2 = subprocess.Popen([os.path.join(kit, "lib", "hypnomix-engine")] + args[1:], env=env, cwd=scratch,
                      stdout=open(out2, "w"), stderr=open(err2, "w"))
r2 = wait_ready(out2, p2)
if r2:
    tool("session_import_audio", {"paths": [a.stem], "names": ["Vocals"]})
    p2.send_signal(signal.SIGTERM)
try:
    p2.wait(60)
except subprocess.TimeoutExpired:
    p2.kill()
loaded = []
for l in open(err2, errors="replace"):          # "dyld[123]: <UUID> /path" (older systems: "dyld: loaded: /path")
    m = re.match(r"^dyld[^:]*:(?: loaded:)?\s+(?:<[^>]*>\s+)?(/.*)$", l.rstrip("\n"))
    if m:
        loaded.append(m.group(1))
real_kit = os.path.realpath(kit)
outside = sorted({l for l in loaded if not (l.startswith(kit) or l.startswith(real_kit) or l.startswith("/usr/lib/")
                                             or l.startswith("/System/"))})
mods = [l for l in loaded if "/lib/surfaces/" in l or "/lib/backends/" in l or "/lib/panners/" in l]
check("DYLD_PRINT_LIBRARIES: every loaded image is the kit's or the system's (none from /opt/homebrew)",
      r2 is not None and len(loaded) > 50 and not outside, f"{len(loaded)} images, outside: {outside[:5]}")
check("the surfaces, panners and the Dummy backend were loaded from the kit",
      any("libardour_mcp_http" in m for m in mods) and any("dummy" in m for m in mods) and any("/panners/" in m for m in mods),
      f"{len(mods)} modules")

print(f"\n{len(PASSES)} passed, {len(FAILS)} failed  (scratch {scratch})")
sys.exit(len(FAILS))
