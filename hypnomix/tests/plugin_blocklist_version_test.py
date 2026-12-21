#!/usr/bin/env python3
"""Plug-in blocklist hygiene (fix/engine-stubs-sampler-state):
- Automatic entries (hang / crash reasons) carry the engine build that added them; another build drops
  them on start, manual entries stay.
- A load marker left by a dead engine blocklists only when the crash handler confirmed a crash
  ("crashed <sig>"); an unconfirmed marker (killed from outside) is forgiven once, blocklisted the
  second time, and a later clean load of the plug-in clears the count.
- SIGTERM while a plug-in is loading (before the session is up) leaves no marker behind; a real crash
  signal (SIGSEGV) is confirmed by the shared crash handler the HypnoDAW app installs too.
- The build stamp starts with the engine version (--version).
- A whole-process stall (SIGSTOP) while a plug-in call is in flight is not blamed on the plug-in,
  while a call that really never returns still ends the engine (exit 75) and blocklists it.
Runs on the Dummy backend with HOME, HYPNOMIX_HOME and HYPNOMIX_APP_HOME inside the scratch folder.
- The slow-call rule (plug-in calls over the watchdog limit -> bypass) does not count a whole-process stall
  (SIGSTOP) as the plug-in's time, while a plug-in that really is slow is still bypassed.
--only stall / --only slowcall run just that check (used as a control against an older engine).
"""
import argparse
import glob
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
ap.add_argument("--port", type=int, default=5170)
ap.add_argument("--scratch", default=None)
ap.add_argument("--only", choices=["all", "stall", "slowcall"], default="all")
a = ap.parse_args()
a.engine = os.path.abspath(a.engine)

FAILS, PASSES = [], []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + (f"  ({detail})" if detail else ""), flush=True)
    return ok


class _Abort(Exception):
    pass


scratch = os.path.abspath(a.scratch or tempfile.mkdtemp(prefix="plugin-blocklist-version-"))
os.makedirs(scratch, exist_ok=True)
home_dir = os.path.join(scratch, "home")
hx_home = os.path.join(scratch, "hx_home")
hx_app = os.path.join(scratch, "hx_app")
session_dir = os.path.join(scratch, "BlDemo")
for d in (home_dir, hx_home, hx_app):
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d, exist_ok=True)
shutil.rmtree(session_dir, ignore_errors=True)
cfg_dir = os.path.join(home_dir, "Library", "Preferences", "Hypnomix9")
os.makedirs(cfg_dir, exist_ok=True)
bl_txt = os.path.join(cfg_dir, "plugin_blocklist.txt")
sus_txt = os.path.join(cfg_dir, "plugin_load_suspects.txt")

env = dict(os.environ)
env.update({
    "HOME": home_dir,
    "HYPNOMIX_HOME": hx_home,
    "HYPNOMIX_APP_HOME": hx_app,
    "HYPNOMIX_DISKCARE": "off",
    "HYPNOMIX_VST3_PATH": os.path.join(scratch, "novst3"),
    "HYPNOMIX_VST2_PATH": os.path.join(scratch, "novst2"),
})
if a.engine.startswith(TOP + os.sep) and os.path.isdir(os.path.join(TOP, "build", "libs", "LV2")):
    env["LV2_PATH"] = os.path.join(TOP, "build", "libs", "LV2")

N = [0]


def tool(name, arguments=None, timeout=60):
    N[0] += 1
    body = json.dumps({"jsonrpc": "2.0", "id": N[0], "method": "tools/call",
                       "params": {"name": name, "arguments": arguments or {}}}).encode()
    req = urllib.request.Request(f"http://127.0.0.1:{a.port}/mcp", data=body,
                                 headers={"Content-Type": "application/json",
                                          "Accept": "application/json, text/event-stream"})
    r = json.loads(urllib.request.urlopen(req, timeout=timeout).read())
    if "error" in r:
        return None, r["error"].get("message", str(r["error"]))
    res = r.get("result", {})
    if res.get("isError"):
        return None, json.dumps(res)[:400]
    return res.get("structuredContent", res), None


RUN = [0]


def launch(new_session=False, extra_env=None):
    RUN[0] += 1
    tag = f"run{RUN[0]}"
    out_path = os.path.join(scratch, f"engine-{tag}.out")
    err_path = os.path.join(scratch, f"engine-{tag}.err")
    cmd = [a.engine] + (["--new"] if new_session else [])
    cmd += ["--backend", "None (Dummy)", "--port", str(a.port), "--no-websockets", session_dir, "BlDemo"]
    run_env = dict(env)
    run_env.update(extra_env or {})
    proc = subprocess.Popen(cmd, env=run_env, cwd=scratch, stdout=open(out_path, "w"), stderr=open(err_path, "w"))
    proc.out_path, proc.err_path = out_path, err_path
    return proc


def wait_ready(proc, limit=120):
    t0 = time.time()
    while time.time() - t0 < limit:
        if "HYPNOMIX-ENGINE READY" in open(proc.out_path).read():
            return True, ""
        if proc.poll() is not None:
            return False, (open(proc.out_path).read() + open(proc.err_path).read())[-400:]
        time.sleep(0.2)
    return False, "timed out"


def start(new_session=False, extra_env=None):
    proc = launch(new_session, extra_env)
    ok, detail = wait_ready(proc)
    return proc, ok, detail


def stop(proc):
    if proc and proc.poll() is None:
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(30)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(10)


def stderr_of(proc):
    return open(proc.err_path).read() + open(proc.out_path).read()


def blocklist():
    bl, err = tool("plugin_blocklist", {"action": "list"})
    return bl or {}, err


def plugin_names(track_id):
    info, err = tool("track_get_info", {"id": track_id})
    return [p.get("name", "") for p in (info or {}).get("plugins", [])], err


def markers():
    return sorted(glob.glob(os.path.join(cfg_dir, "plugin_loading.*.marker")))


def read(path):
    return open(path).read() if os.path.exists(path) else ""


def make_session():
    """New session with one audio track holding ACE EQ and ACE Reverb; returns the track id."""
    proc, ok, detail = start(new_session=True)
    if not check("engine starts on a new session", ok, detail):
        stop(proc)
        raise _Abort
    try:
        tool("tracks_add", {"type": "audio", "name": "BlTrack", "count": 1, "inputChannels": 2, "outputChannels": 2})
        tl, _ = tool("tracks_list", {"includeHidden": True})
        track_id = next((t.get("id", "") for t in (tl or {}).get("tracks", []) if t.get("name") == "BlTrack"), "")
        _, e1 = tool("plugin_add", {"id": track_id, "uniqueId": "urn:ardour:a-eq"})
        _, e2 = tool("plugin_add", {"id": track_id, "uniqueId": "urn:ardour:a-reverb"})
        names, _ = plugin_names(track_id)
        check("session has ACE EQ and ACE Reverb on a track",
              bool(track_id) and e1 is None and e2 is None and "ACE EQ" in names and "ACE Reverb" in names,
              f"{e1} {e2} {names}")
        bl, _ = blocklist()
        build = bl.get("engineBuild", "")
        check("plugin_blocklist reports the engine build", bool(build), json.dumps(bl))
        ver = subprocess.run([a.engine, "--version"], env=env, capture_output=True, text=True, encoding="utf-8",
                             timeout=60).stdout.split()
        ver = ver[1] if len(ver) > 1 and ver[0] == "hypnomix-engine" else ""
        check("the build stamp starts with the engine version that --version prints",
              bool(ver) and build.startswith(ver + " ("), f"--version {ver!r}, engineBuild {build!r}")
        _, se = tool("session_save")
        check("session_save", se is None, str(se or ""))
        return track_id, build
    finally:
        stop(proc)


def stall_section(track_id):
    """SIGSTOP the engine while ACE EQ is in a (40 ms) call: the hang monitor must not blame it.
    Then a call that never returns must still end the engine with exit 75."""
    stall_env = {
        "HYPNOMIX_PLUGIN_HANG_MS": "1500",
        "HYPNOMIX_PLUGIN_WATCHDOG_MS": "60000",
        "HYPNOMIX_PLUGIN_WATCHDOG_TEST_SLEEP_MS": "40",
        "HYPNOMIX_PLUGIN_WATCHDOG_TEST_PLUGIN": "urn:ardour:a-eq",
    }
    proc, ok, detail = start(extra_env=stall_env)
    if not check("engine starts with ACE EQ taking 40 ms per call", ok, detail):
        stop(proc)
        return
    alive = True
    stalls = 0
    for _ in range(3):
        time.sleep(1.0)
        os.kill(proc.pid, signal.SIGSTOP)
        time.sleep(4.0)
        os.kill(proc.pid, signal.SIGCONT)
        stalls += 1
        time.sleep(1.5)
        if proc.poll() is not None:
            alive = False
            break
    rc = proc.poll()
    bl_body = read(bl_txt)
    check(f"three 4 s whole-process stalls (SIGSTOP) with a 1.5 s hang limit do not end the engine",
          alive and rc is None, f"stalls={stalls} rc={rc}")
    check("the stalls do not blocklist ACE EQ", "urn:ardour:a-eq" not in bl_body, bl_body.strip())
    if rc is None:
        names, _ = plugin_names(track_id)
        check("ACE EQ is still loaded after the stalls", "ACE EQ" in names, str(names))
    stop(proc)
    if a.only == "stall":
        return

    hang_env = dict(stall_env, HYPNOMIX_PLUGIN_WATCHDOG_TEST_SLEEP_MS="60000")
    t0 = time.time()
    proc = launch(extra_env=hang_env)
    try:
        rc = proc.wait(60)
    except subprocess.TimeoutExpired:
        rc = None
    took = time.time() - t0
    check("a call that really never returns still ends the engine (exit 75)", rc == 75, f"rc={rc} after {took:.1f} s")
    stop(proc)
    proc, ok, detail = start()
    try:
        if check("engine restarts after the real hang", ok, detail):
            bl, _ = blocklist()
            ent = [e for e in bl.get("entries", []) if e.get("id") == "urn:ardour:a-eq"]
            check("the really hung plug-in is blocklisted, stamped with this build",
                  len(ent) == 1 and ent[0].get("reason", "").startswith("Hung")
                  and ent[0].get("engineBuild") == bl.get("engineBuild"), json.dumps(bl))
            tool("plugin_blocklist", {"action": "remove", "id": "urn:ardour:a-eq"})
    finally:
        stop(proc)


def bypassed_ids():
    st, _ = tool("plugin_scan_status")
    return [b.get("id") for b in (st or {}).get("bypassed", [])], st


def eq_state(track_id):
    info, _ = tool("track_get_info", {"id": track_id})
    eq = [p for p in (info or {}).get("plugins", []) if p.get("name") == "ACE EQ"]
    return (eq[0].get("enabled"), eq[0].get("active")) if eq else (None, None)


def slowcall_section(track_id):
    """The slow-call rule bypasses a plug-in whose process calls take longer than the watchdog limit. A
    whole-process stall (SIGSTOP here; swap or a starved machine in the field) inside a 40 ms ACE EQ call
    must not count as ACE EQ's time. One strike is enough here, so a single misjudged stall shows.
    Control: ACE EQ really taking 700 ms per call is still bypassed."""
    slow_env = {
        "HYPNOMIX_PLUGIN_HANG_MS": "60000",
        "HYPNOMIX_PLUGIN_WATCHDOG_MS": "500",
        "HYPNOMIX_PLUGIN_WATCHDOG_STRIKES": "1",
        "HYPNOMIX_PLUGIN_WATCHDOG_TEST_SLEEP_MS": "40",
        "HYPNOMIX_PLUGIN_WATCHDOG_TEST_PLUGIN": "urn:ardour:a-eq",
    }
    proc, ok, detail = start(extra_env=slow_env)
    if not check("engine starts with ACE EQ taking 40 ms per call and a 500 ms slow-call limit", ok, detail):
        stop(proc)
        return
    try:
        ids, _ = bypassed_ids()
        check("ACE EQ is not bypassed before the stalls", "urn:ardour:a-eq" not in ids, str(ids))
        for _ in range(3):
            time.sleep(1.0)
            os.kill(proc.pid, signal.SIGSTOP)
            time.sleep(1.2)
            os.kill(proc.pid, signal.SIGCONT)
        time.sleep(1.5)
        ids, st = bypassed_ids()
        check("three 1.2 s whole-process stalls (SIGSTOP) do not bypass ACE EQ as a slow plug-in",
              proc.poll() is None and "urn:ardour:a-eq" not in ids, json.dumps((st or {}).get("bypassed")))
        en, act = eq_state(track_id)
        check("ACE EQ is still on after the stalls", en is True and act is True, f"enabled={en} active={act}")
        check("the stall is logged as a whole-process stall", "whole process stalled" in stderr_of(proc),
              stderr_of(proc)[-300:])
    finally:
        tool("plugin_blocklist", {"action": "clear_bypassed"})
        stop(proc)

    proc, ok, detail = start(extra_env=dict(slow_env, HYPNOMIX_PLUGIN_WATCHDOG_TEST_SLEEP_MS="700"))
    if not check("engine starts with ACE EQ taking 700 ms per call", ok, detail):
        stop(proc)
        return
    try:
        found, ids = False, []
        deadline = time.time() + 15
        while time.time() < deadline and not found:
            ids, _ = bypassed_ids()
            found = "urn:ardour:a-eq" in ids
            time.sleep(0.2)
        en, act = eq_state(track_id)
        check("a really slow ACE EQ (700 ms calls) is still bypassed and turned off",
              found and en is False and act is False, f"bypassed={ids} enabled={en} active={act}")
    finally:
        tool("plugin_blocklist", {"action": "clear_bypassed"})
        stop(proc)


proc = None
try:
    track_id, build = make_session()

    if a.only == "stall":
        stall_section(track_id)
        raise _Abort
    if a.only == "slowcall":
        slowcall_section(track_id)
        raise _Abort

    # 1. Entries from another build: automatic ones go, the manual one stays. Markers from dead PIDs:
    #    one confirmed crash, one unconfirmed (killed) load.
    with open(bl_txt, "w") as f:
        f.write("urn:ardour:a-eq\tHung audio thread past watchdog limit\n")                      # legacy, no build
        f.write("urn:ardour:a-reverb\tCrashed engine during previous load\t9.9-1-gdeadbeef\n")    # older build
        f.write("urn:hypnomix:test:manual\tUser says no\n")                                        # manual
    with open(sus_txt, "w") as f:
        f.write("urn:ardour:a-fdelay\t1\t9.9-1-gdeadbeef\n")                                       # older build
    with open(os.path.join(cfg_dir, "plugin_loading.999991.marker"), "w") as f:
        f.write("loading urn:ardour:a-delay\ncrashed 11\n")
    with open(os.path.join(cfg_dir, "plugin_loading.999992.marker"), "w") as f:
        f.write("loading urn:ardour:a-comp\n")

    proc, ok, detail = start()
    if not check("engine reopens with the old blocklist", ok, detail):
        raise _Abort
    bl, err = blocklist()
    ents = {e["id"]: e for e in bl.get("entries", [])}
    sus = {s["id"]: s["count"] for s in bl.get("loadSuspects", [])}
    check("legacy 'Hung' ACE EQ entry (no build) is cleared", "urn:ardour:a-eq" not in ents, json.dumps(bl))
    check("'Crashed' entry from another engine build is cleared", "urn:ardour:a-reverb" not in ents, json.dumps(bl))
    check("manual entry is kept", "urn:hypnomix:test:manual" in ents, json.dumps(bl))
    check("suspect count from another build is dropped", "urn:ardour:a-fdelay" not in sus, json.dumps(bl))
    check("confirmed crash marker blocklists with this build",
          ents.get("urn:ardour:a-delay", {}).get("engineBuild") == build
          and ents.get("urn:ardour:a-delay", {}).get("reason") == "Crashed engine during previous load", json.dumps(bl))
    check("unconfirmed marker is forgiven once (suspect 1, not blocklisted)",
          "urn:ardour:a-comp" not in ents and sus.get("urn:ardour:a-comp") == 1, json.dumps(bl))
    check("the clearing is logged", "Plug-in blocklist: cleared 'urn:ardour:a-eq'" in stderr_of(proc))
    names, _ = plugin_names(track_id)
    check("ACE EQ and ACE Reverb load (no bypassed stubs)", "ACE EQ" in names and "ACE Reverb" in names, str(names))
    check("dead-PID markers are consumed", not any(m.endswith((".999991.marker", ".999992.marker")) for m in markers()),
          str(markers()))
    stop(proc)
    proc = None
    on_disk = read(bl_txt)
    check("blocklist file carries the build column for automatic entries",
          f"urn:ardour:a-delay\tCrashed engine during previous load\t{build}\n" in on_disk
          and "urn:hypnomix:test:manual\tUser says no\n" in on_disk and "urn:ardour:a-eq" not in on_disk, on_disk)

    # 2. The same plug-in dies a second time without a crash signal: blocklisted.
    with open(os.path.join(cfg_dir, "plugin_loading.999993.marker"), "w") as f:
        f.write("loading urn:ardour:a-comp\n")
    proc, ok, detail = start()
    if check("engine starts after a second unconfirmed death", ok, detail):
        bl, _ = blocklist()
        ents = {e["id"]: e for e in bl.get("entries", [])}
        check("second unconfirmed death blocklists it with its own reason, stamped with this build",
              ents.get("urn:ardour:a-comp", {}).get("reason", "").startswith("Engine died twice")
              and ents.get("urn:ardour:a-comp", {}).get("engineBuild") == build
              and not bl.get("loadSuspects"), json.dumps(bl))
    stop(proc)
    proc = None

    # 3. A suspect that then loads cleanly is cleared.
    with open(os.path.join(cfg_dir, "plugin_loading.999994.marker"), "w") as f:
        f.write("loading urn:ardour:a-eq\n")
    proc, ok, detail = start()
    if check("engine starts with ACE EQ as a load suspect", ok, detail):
        bl, _ = blocklist()
        names, _ = plugin_names(track_id)
        check("ACE EQ loads and its suspect count is cleared by the clean load",
              "ACE EQ" in names and not any(s["id"] == "urn:ardour:a-eq" for s in bl.get("loadSuspects", []))
              and not any(e["id"] == "urn:ardour:a-eq" for e in bl.get("entries", [])), json.dumps(bl) + " " + str(names))
    stop(proc)
    proc = None
    before_bl, before_sus = read(bl_txt), read(sus_txt)

    # 4. SIGTERM while a plug-in is loading during session load (each load held 4 s with the marker
    #    written): the engine must leave no marker, so the next start blames nothing.
    for delay in (0.0, 0.3, 1.5):
        proc = launch(extra_env={"HYPNOMIX_PLUGIN_LOAD_TEST_SLEEP_MS": "4000"})
        t0 = time.time()
        own = None
        while time.time() - t0 < 60 and proc.poll() is None:
            ms = [m for m in markers() if "loading urn:" in read(m)]
            if ms:
                own = ms[0]
                break
            time.sleep(0.02)
        marker_body = read(own) if own else ""
        time.sleep(delay)
        proc.send_signal(signal.SIGTERM)
        try:
            rc = proc.wait(30)
        except subprocess.TimeoutExpired:
            rc = None
            proc.kill()
            proc.wait(10)
        check(f"SIGTERM {delay:.1f} s into a plug-in load removes the load marker",
              bool(own) and rc is not None and not markers(),
              f"marker={os.path.basename(own or '-')} body={marker_body.strip()!r} rc={rc} left={markers()}")
        proc = None
    proc, ok, detail = start()
    if check("engine starts after the early SIGTERMs", ok, detail):
        check("early SIGTERMs added no blocklist entry or suspect",
              read(bl_txt) == before_bl and read(sus_txt) == before_sus,
              f"bl={read(bl_txt)!r} sus={read(sus_txt)!r}")
        names, _ = plugin_names(track_id)
        check("ACE EQ and ACE Reverb still load", "ACE EQ" in names and "ACE Reverb" in names, str(names))
    stop(proc)
    proc = None

    # 5. SIGKILL (cannot be handled) mid-load: the marker stays but is unconfirmed, so it is forgiven once.
    proc = launch(extra_env={"HYPNOMIX_PLUGIN_LOAD_TEST_SLEEP_MS": "4000"})
    t0 = time.time()
    killed_id = ""
    while time.time() - t0 < 60 and proc.poll() is None:
        ms = [m for m in markers() if "loading urn:" in read(m)]
        if ms:
            killed_id = read(ms[0]).split("\n")[0][len("loading "):]
            break
        time.sleep(0.02)
    proc.kill()
    proc.wait(10)
    proc = None
    proc, ok, detail = start()
    if check("engine starts after a SIGKILL mid-load", ok, detail):
        bl, _ = blocklist()
        check("SIGKILL mid-load is forgiven once (not blocklisted)",
              bool(killed_id) and not any(e["id"] == killed_id for e in bl.get("entries", [])),
              f"killed during {killed_id!r}: {json.dumps(bl)}")
    stop(proc)
    proc = None

    # 5b. A real crash signal mid-load (SIGSEGV) is confirmed in the marker by the shared handler
    #     (PluginManager::install_crash_marker_handlers, which the HypnoDAW app installs too) and
    #     blocklists that plug-in at once on the next start.
    proc = launch(extra_env={"HYPNOMIX_PLUGIN_LOAD_TEST_SLEEP_MS": "4000"})
    t0 = time.time()
    crashed_id, own = "", None
    while time.time() - t0 < 60 and proc.poll() is None:
        ms = [m for m in markers() if "loading urn:" in read(m)]
        if ms:
            own = ms[0]
            crashed_id = read(own).split("\n")[0][len("loading "):]
            break
        time.sleep(0.02)
    proc.send_signal(signal.SIGSEGV)
    try:
        rc = proc.wait(30)
    except subprocess.TimeoutExpired:
        rc = None
        proc.kill()
        proc.wait(10)
    body = read(own) if own else ""
    check("SIGSEGV mid-load: the engine dies by that signal and its marker says 'crashed 11'",
          bool(crashed_id) and rc == -signal.SIGSEGV and "\ncrashed 11\n" in body
          and "hypnomix-engine crashed: signal 11" in stderr_of(proc),
          f"id={crashed_id!r} rc={rc} marker={body!r}")
    proc = None
    proc, ok, detail = start()
    if check("engine starts after the SIGSEGV mid-load", ok, detail):
        bl, _ = blocklist()
        ent = [e for e in bl.get("entries", []) if e.get("id") == crashed_id]
        check("the plug-in that was loading during the crash is blocklisted at once, stamped with this build",
              len(ent) == 1 and ent[0].get("reason") == "Crashed engine during previous load"
              and ent[0].get("engineBuild") == build, f"{crashed_id!r}: {json.dumps(bl)}")
        tool("plugin_blocklist", {"action": "remove", "id": crashed_id})
    stop(proc)
    proc = None
    if crashed_id:  # even when that start failed: later steps need the plug-in off the blocklist
        with open(bl_txt, "w") as f:
            f.write("".join(l for l in read(bl_txt).splitlines(True) if not l.startswith(crashed_id + "\t")))

    # A blocklisted plug-in in a reopened session becomes a placeholder that does nothing and is not in "plugins";
    # track_get_info lists it under "missingPlugins" with its blocklist reason, so a render can say it was left out.
    saved_bl = read(bl_txt)
    with open(bl_txt, "w") as f:
        f.write("urn:ardour:a-eq\tKept out by hand\n")
    proc, ok, detail = start()
    if check("engine reopens with ACE EQ kept out by hand", ok, detail):
        info, err = tool("track_get_info", {"id": track_id})
        info = info or {}
        mp = info.get("missingPlugins")
        names = [p.get("name", "") for p in info.get("plugins", [])]
        check("the kept-out ACE EQ is not in plugins", err is None and "ACE EQ" not in names, f"{err} {names}")
        check("track_get_info lists it under missingPlugins with its reason",
              isinstance(mp, list) and any(m.get("uniqueId") == "urn:ardour:a-eq" and m.get("name") == "ACE EQ"
                                           and m.get("type") == "lv2" and m.get("blocklisted") is True
                                           and m.get("reason") == "Kept out by hand" for m in mp), json.dumps(mp))
    stop(proc)
    proc = None
    with open(bl_txt, "w") as f:
        f.write(saved_bl)

    stall_section(track_id)
    slowcall_section(track_id)
except _Abort:
    pass
finally:
    stop(proc)

print(f"\n{len(PASSES)} passed, {len(FAILS)} failed  (scratch {scratch})")
sys.exit(len(FAILS))
