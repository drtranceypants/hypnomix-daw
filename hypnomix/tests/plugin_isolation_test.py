#!/usr/bin/env python3
"""Tests for plug-in host isolation (r24-eng-plugin-host-isolation):
- Out-of-process scan failure blocks plugin_add with a one-line reason.
- Crash-on-load marker ("loading <id>") blocklists plug-in on next start.
- plugin_blocklist (list/remove) round-trips.
- Session reopen with a blocklisted plug-in loads cleanly with it bypassed.
- plugin_scan_status reports watchdog bypassed list; the bypass is a host bypass and survives a restart.
- A call that never returns (env hook, and a deliberately hanging scratch LV2 plug-in) ends the engine
  with exit 75 and blocklists the plug-in.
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

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=5160)
ap.add_argument("--scratch", default=None)
a = ap.parse_args()
a.engine = os.path.abspath(a.engine)  # the engine runs with cwd=scratch (run_all.sh passes a relative path)

FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


scratch = os.path.abspath(a.scratch or tempfile.mkdtemp(prefix="plugin-isolation-"))
os.makedirs(scratch, exist_ok=True)
home_dir = os.path.join(scratch, "home")
hx_home = os.path.join(scratch, "hx_home")
hx_app = os.path.join(scratch, "hx_app")
vst3_dir = os.path.join(scratch, "vst3")
vst2_dir = os.path.join(scratch, "vst2")
session_dir = os.path.join(scratch, "IsoDemo")
for d in (home_dir, hx_home, hx_app, vst3_dir, vst2_dir):
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d, exist_ok=True)
shutil.rmtree(session_dir, ignore_errors=True)

# Deliberately broken fake VST3 bundle in scratch folder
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

HANG_LV2_C = r"""
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>
typedef void* LV2_Handle;
typedef struct { const char* URI; void* data; } LV2_Feature;
typedef struct _LV2_Descriptor {
  const char* URI;
  LV2_Handle (*instantiate)(const struct _LV2_Descriptor*, double, const char*, const LV2_Feature* const*);
  void (*connect_port)(LV2_Handle, uint32_t, void*);
  void (*activate)(LV2_Handle);
  void (*run)(LV2_Handle, uint32_t);
  void (*deactivate)(LV2_Handle);
  void (*cleanup)(LV2_Handle);
  const void* (*extension_data)(const char*);
} LV2_Descriptor;
static LV2_Handle inst(const LV2_Descriptor* d, double r, const char* p, const LV2_Feature* const* f) { return calloc(1, 16); }
static void conn(LV2_Handle h, uint32_t port, void* data) { }
static void run(LV2_Handle h, uint32_t n) { for (;;) { usleep(100000); } }
static void cleanup(LV2_Handle h) { free(h); }
static const void* ext(const char* u) { return 0; }
static const LV2_Descriptor desc = { "urn:hypnomix:test:hangtest", inst, conn, 0, run, 0, cleanup, ext };
__attribute__((visibility("default"))) const LV2_Descriptor* lv2_descriptor(uint32_t i) { return i == 0 ? &desc : 0; }
"""
HANG_LV2_MANIFEST = """@prefix lv2: <http://lv2plug.in/ns/lv2core#> .
@prefix rdfs: <http://www.w3.org/2000/01/rdf-schema#> .
<urn:hypnomix:test:hangtest> a lv2:Plugin ; lv2:binary <hangtest.dylib> ; rdfs:seeAlso <hangtest.ttl> .
"""
HANG_LV2_TTL = """@prefix lv2: <http://lv2plug.in/ns/lv2core#> .
@prefix doap: <http://usefulinc.com/ns/doap#> .
<urn:hypnomix:test:hangtest> a lv2:Plugin, lv2:UtilityPlugin ;
  doap:name "HangTest" ;
  lv2:port [ a lv2:AudioPort, lv2:InputPort ; lv2:index 0 ; lv2:symbol "in" ; lv2:name "In" ] ,
           [ a lv2:AudioPort, lv2:OutputPort ; lv2:index 1 ; lv2:symbol "out" ; lv2:name "Out" ] .
"""

class _Abort(Exception):
    """Stop the remaining steps after a failed prerequisite check (already counted as FAIL)."""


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


def start_engine(new_session=True, tag="run1", extra_env=None):
    out_path = os.path.join(scratch, f"engine-{tag}.out")
    err_path = os.path.join(scratch, f"engine-{tag}.err")
    cmd = [a.engine]
    if new_session:
        cmd.append("--new")
    cmd += ["--backend", "None (Dummy)", "--port", str(a.port), "--no-websockets", session_dir, "IsoDemo"]
    run_env = dict(env)
    if extra_env:
        run_env.update(extra_env)
    proc = subprocess.Popen(cmd, env=run_env, cwd=scratch, stdout=open(out_path, "w"), stderr=open(err_path, "w"))
    t0 = time.time()
    while time.time() - t0 < 120:
        if os.path.exists(out_path) and "HYPNOMIX-ENGINE READY" in open(out_path).read():
            return proc, True, ""
        if proc.poll() is not None:
            return proc, False, (open(out_path).read() + open(err_path).read())[-400:]
        time.sleep(0.2)
    return proc, False, "timed out"


def stop_engine(proc):
    if proc and proc.poll() is None:
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(30)
        except subprocess.TimeoutExpired:
            proc.kill()


def run_rescan(args, max_wait=30.0):
    res, err = tool("plugin_rescan", args)
    if err or not res or not res.get("started"):
        return None, err or json.dumps(res)
    deadline = time.time() + max_wait
    while time.time() < deadline:
        st, st_err = tool("plugin_scan_status")
        if st_err:
            return None, st_err
        if not st.get("scanning"):
            return st, None
        time.sleep(0.05)
    return None, "scan timed out"


proc = None
try:
    proc, ready, detail = start_engine(new_session=True, tag="run1")
    check("engine starts in isolated scratch environment", ready, detail)

    if ready:
        # 1. Scan broken VST3 bundle, verify plugin_add refuses it with one-line reason
        st, err = run_rescan({"formats": ["vst3"], "force": True})
        check("rescan reports broken VST3 bundle and bypassed list",
              err is None and st and st.get("failedCount", 0) >= 1 and isinstance(st.get("bypassed"), list),
              err or json.dumps(st))

        _, tr_err = tool("tracks_add", {"type": "audio", "name": "IsoTrack", "count": 1, "inputChannels": 2, "outputChannels": 2})
        tl, tl_err = tool("tracks_list", {"includeHidden": True})
        tracks = (tl or {}).get("tracks", [])
        track_id = next((t.get("id", "") for t in tracks if t.get("name") == "IsoTrack"), "")
        check("created audio track for isolation tests", tr_err is None and tl_err is None and bool(track_id), tr_err or tl_err or json.dumps(tl))

        _, add_err = tool("plugin_add", {"id": track_id, "uniqueId": "BrokenDemo.vst3"})
        check("plugin_add refuses scan-failed bundle with one-line reason",
              add_err is not None and "failed" in add_err.lower() and "\n" not in add_err,
              str(add_err))

        # 2. Add a real LV2 plug-in (a-delay) and save session
        add_ok, add_ok_err = tool("plugin_add", {"id": track_id, "uniqueId": "urn:ardour:a-delay"})
        check("plugin_add succeeds for valid LV2 plug-in", add_ok_err is None and add_ok is not None, add_ok_err or "")
        info1, info1_err = tool("track_get_info", {"id": track_id})
        names1 = [p.get("name", "") for p in (info1 or {}).get("plugins", [])]
        check("track lists the added delay plug-in", info1_err is None and any("delay" in n.lower() for n in names1),
              info1_err or json.dumps(info1))
        _, save_err = tool("session_save")
        check("session_save succeeds", save_err is None, str(save_err or ""))

        stop_engine(proc)
        proc = None

        # 3. Simulate crash-on-load with per-process markers:
        #    - alive PID marker must be ignored (not blocklisted)
        #    - dead PID marker the crash handler confirmed ("crashed <sig>") must be blocklisted and cleaned up
        #      (an unconfirmed one is forgiven once: see plugin_blocklist_version_test.py)
        cfg_dir = os.path.join(home_dir, "Library", "Preferences", "Hypnomix9")
        os.makedirs(cfg_dir, exist_ok=True)
        alive_marker = os.path.join(cfg_dir, f"plugin_loading.{os.getpid()}.marker")
        with open(alive_marker, "w") as f:
            f.write("loading urn:ardour:alive-other-process\n")
        with open(os.path.join(cfg_dir, "plugin_loading.999999.marker"), "w") as f:
            f.write("loading urn:ardour:a-delay\ncrashed 11\n")

        # 4. Reopen session: engine must survive, blocklist urn:ardour:a-delay, and load session with it bypassed
        proc, ready2, detail2 = start_engine(new_session=False, tag="run2")
        check("session reopens cleanly with blocklisted plug-in bypassed", ready2, detail2)

        if ready2:
            info2, info2_err = tool("track_get_info", {"id": track_id})
            names2 = [p.get("name", "") for p in (info2 or {}).get("plugins", [])]
            check("reopened track is intact and the blocklisted plug-in is not instantiated",
                  info2_err is None and (info2 or {}).get("name") == "IsoTrack"
                  and not any("delay" in n.lower() for n in names2),
                  info2_err or json.dumps(info2))

            bl, bl_err = tool("plugin_blocklist", {"action": "list"})
            ids = [e.get("id") for e in (bl or {}).get("entries", [])]
            check("plugin_blocklist lists crashed plug-in after restart and ignores alive PID marker",
                  bl_err is None and "urn:ardour:a-delay" in ids and "urn:ardour:alive-other-process" not in ids,
                  bl_err or json.dumps(bl))
            if os.path.exists(alive_marker):
                os.unlink(alive_marker)

            _, add_bl_err = tool("plugin_add", {"id": track_id, "uniqueId": "urn:ardour:a-delay"})
            check("plugin_add refuses blocklisted plug-in",
                  add_bl_err is not None and "blocklist" in add_bl_err.lower(),
                  str(add_bl_err))

            rm, rm_err = tool("plugin_blocklist", {"action": "remove", "id": "urn:ardour:a-delay"})
            rm_ids = [e.get("id") for e in (rm or {}).get("entries", [])]
            check("plugin_blocklist remove clears entry",
                  rm_err is None and rm and rm.get("removed") is True and "urn:ardour:a-delay" not in rm_ids,
                  rm_err or json.dumps(rm))

            # 5. The skipped plug-in was kept as a placeholder, not dropped: save while it is
            #    still bypassed, reopen after unblocking, and it must come back.
            _, save2_err = tool("session_save")
            check("session_save succeeds with the bypassed placeholder", save2_err is None, str(save2_err or ""))
            stop_engine(proc)
            proc = None
            proc, ready3, detail3 = start_engine(new_session=False, tag="run3")
            check("session reopens after unblocking", ready3, detail3)
            if ready3:
                info3, info3_err = tool("track_get_info", {"id": track_id})
                names3 = [p.get("name", "") for p in (info3 or {}).get("plugins", [])]
                check("unblocked plug-in is restored from the placeholder on reopen",
                      info3_err is None and any("delay" in n.lower() for n in names3),
                      info3_err or json.dumps(info3))
                bl3, bl3_err = tool("plugin_blocklist", {"action": "list"})
                check("blocklist removal persists across restart",
                      bl3_err is None and (bl3 or {}).get("count") == 0,
                      bl3_err or json.dumps(bl3))

                # 6. Watchdog bypass test: restart with tiny watchdog limit and test sleep hook
                stop_engine(proc)
                proc = None
                proc, ready4, detail4 = start_engine(
                    new_session=False,
                    tag="run4",
                    extra_env={
                        "HYPNOMIX_PLUGIN_WATCHDOG_MS": "20",
                        "HYPNOMIX_PLUGIN_WATCHDOG_STRIKES": "2",
                        "HYPNOMIX_PLUGIN_WATCHDOG_TEST_SLEEP_MS": "40",
                        "HYPNOMIX_PLUGIN_WATCHDOG_TEST_PLUGIN": "urn:ardour:a-delay",
                    },
                )
                check("engine starts with watchdog test hook", ready4, detail4)
                if ready4:
                    bypassed_found = False
                    st4 = None
                    deadline = time.time() + 10.0
                    while time.time() < deadline:
                        st4, _ = tool("plugin_scan_status")
                        byp = (st4 or {}).get("bypassed", [])
                        if any(b.get("id") == "urn:ardour:a-delay" for b in byp):
                            bypassed_found = True
                            break
                        time.sleep(0.1)
                    check("watchdog bypasses stalling plug-in and reports it in plugin_scan_status",
                          bypassed_found, json.dumps(st4))
                    info4, info4_err = tool("track_get_info", {"id": track_id})
                    delay_plugs = [p for p in (info4 or {}).get("plugins", []) if "delay" in p.get("name", "").lower()]
                    # a-delay has an lv2:enabled bypass port: the watchdog must host-bypass it (active=False),
                    # not only flip that port, or its stalling run() keeps being called
                    check("watchdog turns the stalling plug-in off (enabled=False, active=False) while the track stays",
                          info4_err is None and len(delay_plugs) == 1 and delay_plugs[0].get("enabled") is False
                          and delay_plugs[0].get("active") is False,
                          info4_err or json.dumps(info4))
                    delay_index = delay_plugs[0].get("index", 0) if delay_plugs else 0
                    _, clr_other_err = tool("plugin_blocklist", {"action": "clear_bypassed", "id": "urn:hypnomix:not-this-one"})
                    st4o, _ = tool("plugin_scan_status")
                    check("clear_bypassed for another id leaves the entry",
                          clr_other_err is None and any(b.get("id") == "urn:ardour:a-delay" for b in (st4o or {}).get("bypassed", [])),
                          clr_other_err or json.dumps(st4o))
                    _, save4_err = tool("session_save")
                    check("session_save succeeds after the watchdog bypass", save4_err is None, str(save4_err or ""))

                    # 6b. The bypass is saved with the session, so the report must survive a restart too.
                    stop_engine(proc)
                    proc = None
                    proc, ready4b, detail4b = start_engine(new_session=False, tag="run4b")
                    check("engine restarts after the watchdog bypass", ready4b, detail4b)
                    if not ready4b:
                        raise _Abort
                    st4b, _ = tool("plugin_scan_status")
                    info4b, _ = tool("track_get_info", {"id": track_id})
                    delay4b = [p for p in (info4b or {}).get("plugins", []) if "delay" in p.get("name", "").lower()]
                    check("bypassed entry and the plug-in's off state survive a restart",
                          any(b.get("id") == "urn:ardour:a-delay" for b in (st4b or {}).get("bypassed", []))
                          and len(delay4b) == 1 and delay4b[0].get("active") is False,
                          json.dumps(st4b.get("bypassed") if st4b else None) + " " + json.dumps(delay4b))
                    _, en_err = tool("plugin_set_enabled", {"id": track_id, "pluginIndex": delay_index, "enabled": True})
                    st4c, _ = tool("plugin_scan_status")
                    info4c, _ = tool("track_get_info", {"id": track_id})
                    delay4c = [p for p in (info4c or {}).get("plugins", []) if "delay" in p.get("name", "").lower()]
                    check("re-enabling the plug-in clears its bypassed entry",
                          en_err is None and not any(b.get("id") == "urn:ardour:a-delay" for b in (st4c or {}).get("bypassed", []))
                          and len(delay4c) == 1 and delay4c[0].get("active") is True,
                          en_err or json.dumps(st4c) + " " + json.dumps(delay4c))
                    _, save4c_err = tool("session_save")
                    check("session_save succeeds after re-enabling", save4c_err is None, str(save4c_err or ""))

                    # 7. Hang test: the plug-in call never returns in time. The non-RT monitor must
                    #    blocklist it and end the engine on purpose (exit 75), and the next start
                    #    must load the session with the plug-in skipped.
                    stop_engine(proc)
                    proc = None
                    proc, ready5, detail5 = start_engine(
                        new_session=False,
                        tag="run5",
                        extra_env={
                            "HYPNOMIX_PLUGIN_WATCHDOG_MS": "60000",
                            "HYPNOMIX_PLUGIN_HANG_MS": "600",
                            "HYPNOMIX_PLUGIN_WATCHDOG_TEST_SLEEP_MS": "60000",
                            "HYPNOMIX_PLUGIN_WATCHDOG_TEST_PLUGIN": "urn:ardour:a-delay",
                        },
                    )
                    # The engine may exit before it ever prints READY once the hang trips.
                    try:
                        rc = proc.wait(30)
                    except subprocess.TimeoutExpired:
                        rc = None
                    check("hung plug-in ends the engine on purpose (exit 75)", rc == 75, f"rc={rc} ready={ready5}")
                    proc = None
                    proc, ready6, detail6 = start_engine(new_session=False, tag="run6")
                    check("engine restarts after the hang with the plug-in skipped", ready6, detail6)
                    if ready6:
                        bl6, bl6_err = tool("plugin_blocklist", {"action": "list"})
                        ents = [e for e in (bl6 or {}).get("entries", []) if e.get("id") == "urn:ardour:a-delay"]
                        check("hung plug-in is on the blocklist with a reason",
                              bl6_err is None and len(ents) == 1, bl6_err or json.dumps(bl6))
                        info6, info6_err = tool("track_get_info", {"id": track_id})
                        names6 = [p.get("name", "") for p in (info6 or {}).get("plugins", [])]
                        check("track is intact and the hung plug-in is not instantiated",
                              info6_err is None and (info6 or {}).get("name") == "IsoTrack"
                              and not any("delay" in n.lower() for n in names6),
                              info6_err or json.dumps(info6))

                        # 8. A real plug-in whose run() never returns: a scratch LV2 built here, default
                        #    hang limit. The engine must blocklist it and exit 75 instead of freezing.
                        cc = shutil.which("cc")
                        if not check("C compiler available for the hanging scratch LV2 plug-in", bool(cc)):
                            raise _Abort
                        hang_lv2 = os.path.join(scratch, "lv2-hang", "hx-hangtest.lv2")
                        shutil.rmtree(os.path.dirname(hang_lv2), ignore_errors=True)
                        os.makedirs(hang_lv2)
                        with open(os.path.join(scratch, "hangtest.c"), "w") as f:
                            f.write(HANG_LV2_C)
                        cc_rc = subprocess.call([cc, "-O1", "-dynamiclib", "-o", os.path.join(hang_lv2, "hangtest.dylib"),
                                                 os.path.join(scratch, "hangtest.c")])
                        with open(os.path.join(hang_lv2, "manifest.ttl"), "w") as f:
                            f.write(HANG_LV2_MANIFEST)
                        with open(os.path.join(hang_lv2, "hangtest.ttl"), "w") as f:
                            f.write(HANG_LV2_TTL)
                        check("built the hanging scratch LV2 plug-in", cc_rc == 0, f"cc rc={cc_rc}")
                        stop_engine(proc)
                        proc = None
                        proc, ready7, detail7 = start_engine(
                            new_session=False, tag="run7",
                            extra_env={"LV2_PATH": os.path.dirname(hang_lv2) + os.pathsep + env["LV2_PATH"]})
                        check("engine starts with the hanging scratch plug-in on LV2_PATH", ready7, detail7)
                        if ready7:
                            t_add = time.time()
                            try:
                                tool("plugin_add", {"id": track_id, "uniqueId": "urn:hypnomix:test:hangtest"}, timeout=20)
                            except Exception:
                                pass  # the engine may exit before it answers
                            try:
                                rc7 = proc.wait(30)
                            except subprocess.TimeoutExpired:
                                rc7 = None
                            check("a plug-in whose run() never returns ends the engine with exit 75 (no freeze)",
                                  rc7 == 75, f"rc={rc7} after {time.time() - t_add:.1f} s")
                            proc = None
                            bl_txt = os.path.join(cfg_dir, "plugin_blocklist.txt")
                            bl_body = open(bl_txt).read() if os.path.exists(bl_txt) else ""
                            check("the hanging plug-in is written to the blocklist",
                                  "urn:hypnomix:test:hangtest\t" in bl_body, bl_body)
except _Abort:
    pass
finally:
    stop_engine(proc)

print(f"\n{len(PASSES)} passed, {len(FAILS)} failed  (scratch {scratch})")
sys.exit(len(FAILS))
