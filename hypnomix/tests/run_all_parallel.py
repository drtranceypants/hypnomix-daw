#!/usr/bin/env python3
"""Parallel runner for the HypnoMix Studio engine tests (a faster `run_all.sh`).

  python3 hypnomix/tests/run_all_parallel.py [--jobs N] [--timeout SEC] [--work DIR]
                                             [--only SUBSTR...] [--rerun-failed] [--list]

The test list comes from `run_all.sh` itself (every `run NAME CMD...` line, with its `if test ...` guards
evaluated the same way), so a test added there is picked up here with no change. Each test gets its own
free engine port, its own scratch HOME / HYPNOMIX_HOME / HYPNOMIX_APP_HOME / TMPDIR and its own scratch
folders under --work. Tests that cannot share the machine (they assert on CPU load or wall-clock timing, or
use a fixed machine-wide resource) are in SERIAL and run one at a time after the parallel batch.

Standard library only. Every process started here lives in its own process group and is killed at the end
(also on Ctrl-C / SIGTERM); nothing else is ever signalled.
Exit status: 0 when no suite failed, else the number of failed suites (max 255).
"""
import argparse, json, os, re, shlex, shutil, signal, socket, subprocess, sys, tempfile, threading, time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOP = HERE.parents[1]
RUN_ALL = HERE / "run_all.sh"
REAL_HOME = Path(os.environ.get("HOME", "~")).expanduser()

# Suites that run one at a time, after the parallel batch, when the machine is quiet.  name -> reason.
SERIAL = {
    # assert on CPU load or wall-clock time
    "device_taps": "asserts the CPU cost of watching devices (delta < 1 % of a core)",
    "meters": "asserts the meter analysis thread uses < 5 % of a core",
    "mcp_fuzz": "asserts every fuzzed call answers within 2 s",
    "plugin_file": "asserts plugin_set_file times out within timeoutMs + 1 s",
    "latency": "reads engine latency/DSP-load figures",
    "engine_tools": "reads dsp_load / xruns",
    "mastering_plugins": "asserts plug-in processing time per block",
    "modulation_plugins": "asserts CPU < 15 % of real time",
    "reverb_plugin": "asserts processing time < 1.5 s",
    "multiband_plugin": "asserts < 5 % of real time",
    "filter_plugin": "asserts CPU < 1 % of a core",
    "probe_plugin": "asserts CPU < 0.5 % of a core",
    "deess_plugin": "asserts processing time",
    "eq_comp_saturator": "asserts processing time per block",
    "lua_meters": "reports/asserts the CPU of each processor",
    "lua_meters_build": "reports/asserts the CPU of each processor",
    # fixed machine-wide resources
    "link": "Ableton Link discovers peers over one fixed multicast port",
}
# Offline tests that read fixed files under the real home (no option to point them elsewhere): keep the real HOME.
REAL_HOME_TESTS = {"mastering_plugins"}

LOCK = threading.Lock()
LIVE = {}            # name -> Popen of running tests (process-group leaders)
USED_PORTS = set()
STOP = threading.Event()


# --------------------------------------------------------------------------- parsing run_all.sh
def parse_run_all(real_home):
    """Return [(name, argv_template, skip_reason)] following run_all.sh's order and its `if test` guards."""
    env = {"PY": os.environ.get("PY", str(real_home / "hypnomix/.venv/bin/python")), "HOME": str(real_home),
           "TOP": str(TOP), "SCR": "@SCR@"}
    gsrc = os.environ.get("GROUPS_SOURCE", str(real_home / "hypnomix-daw/test-sessions/e2e/Demo"))
    env["GSRC"] = gsrc
    env["RHOME"] = str(real_home)   # run_all.sh: the real user's home (installed plug-ins), not the test HOME

    def expand(s):
        s = re.sub(r"\$\(basename \"?\$GSRC\"?\)", os.path.basename(gsrc), s)
        for k, v in env.items():
            s = s.replace("${%s}" % k, v).replace("$%s" % k, v)
        return s

    def cond(text):
        # `test -x P || test -d Q` style, as used in run_all.sh
        res = False
        for part in text.split("||"):
            t = shlex.split(expand(part.strip()))
            assert t[0] == "test" and len(t) == 3, "unsupported condition: " + text
            p = Path(t[2] if os.path.isabs(t[2]) else TOP / t[2])
            res = res or {"-x": os.access(p, os.X_OK) and p.is_file(), "-d": p.is_dir(), "-f": p.is_file()}[t[1]]
        return res

    out, stack = [], []          # stack of (branch_active, parent_active)
    lines = RUN_ALL.read_text().splitlines()
    i = 0
    active = lambda: all(a for a, _ in stack)
    while i < len(lines):
        raw = lines[i].strip(); i += 1
        while raw.endswith("\\") and i < len(lines):  # a line continued with a backslash
            raw = raw[:-1].rstrip() + " " + lines[i].strip(); i += 1
        if not raw or raw.startswith("#"):
            continue
        if re.match(r"\w+ \(\) \{", raw):                # a shell function (run, mcp_tools): skip to its closing brace
            while lines[i] != "}":
                i += 1
            i += 1
            continue
        m = re.match(r"if (test .*); then$", raw)
        if m:
            stack.append((cond(m.group(1)), True)); continue
        if raw == "else":
            a, p = stack.pop(); stack.append((not a, p)); continue
        if raw == "fi":
            stack.pop(); continue
        if not active():
            continue
        m = re.match(r'summary\+=\("SKIP (\S+) \((.*)\)"\)$', raw)
        if m:
            out.append((m.group(1), None, m.group(2))); continue
        m = re.match(r"GSRC=", raw)
        if m or raw.startswith(("RHOME=",)):
            continue
        if m or raw.startswith(("fails=", "summary=", "set ", "cd ", "TOP=", "PY=", "SCR=", "mkdir ", "echo", "printf", "exit")):
            continue
        m = re.match(r"run (\S+) (.*)$", raw)
        if m:
            name, rest = m.group(1), m.group(2)
            if name == "mcp_tools":
                out.append((name, ["@MCP_TOOLS@"], None)); continue
            out.append((name, shlex.split(expand(rest)), None))
    return out


# --------------------------------------------------------------------------- ports and processes
def free_port():
    with LOCK:
        for _ in range(500):
            p = 41000 + int.from_bytes(os.urandom(2), "big") % 6000
            if p in USED_PORTS:
                continue
            s = socket.socket()
            try:
                s.bind(("127.0.0.1", p))
            except OSError:
                continue
            finally:
                s.close()
            USED_PORTS.add(p)
            return p
    raise RuntimeError("no free port")


def descendants(root):
    try:
        ps = subprocess.run(["ps", "-axo", "pid=,ppid="], capture_output=True, text=True).stdout.split()
    except Exception:
        return []
    kids = {}
    for a, b in zip(ps[0::2], ps[1::2]):
        kids.setdefault(int(b), []).append(int(a))
    seen, todo = [], [root]
    while todo:
        for c in kids.get(todo.pop(), []):
            seen.append(c); todo.append(c)
    return seen


def kill_group(proc):
    """Kill one test we started: its process tree (even children that left the group) and its group."""
    pids = descendants(proc.pid)
    for sig in (signal.SIGTERM, signal.SIGKILL):
        try:
            os.killpg(proc.pid, sig)
        except (ProcessLookupError, PermissionError):
            pass
        for p in pids:
            try:
                os.kill(p, sig)
            except (ProcessLookupError, PermissionError):
                pass
        if sig == signal.SIGTERM:
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                pass


def kill_all():
    STOP.set()
    with LOCK:
        procs = list(LIVE.values())
    for p in procs:
        kill_group(p)


# --------------------------------------------------------------------------- one test
def build_cmd(name, tmpl, scr, home_for_test, a):
    """Fill the placeholders: the scratch dir, per-test ports; inject --stem(s) for tests that default to ~."""
    ports = []

    def sub(tok):
        tok = tok.replace("@SCR@", str(scr))
        return tok

    argv = [sub(t) for t in tmpl]
    i = 0
    while i < len(argv):
        t = argv[i]
        if t in ("--port", "--port-a", "--port-b") and i + 1 < len(argv):
            argv[i + 1] = str(free_port()); ports.append(argv[i + 1]); i += 2; continue
        m = re.fullmatch(r"PORT=\d+", t)
        if m:
            argv[i] = "PORT=%d" % free_port(); ports.append(argv[i]); i += 1; continue
        i += 1
    script = next((t for t in argv if t.endswith(".py")), None)
    if script:
        sp = TOP / script if not os.path.isabs(script) else Path(script)
        src = sp.read_text() if sp.exists() else ""
        hollow = REAL_HOME / "ai-producer/stems/Hollow"
        if '"--stem"' in src and "--stem" not in argv:
            argv += ["--stem", str(hollow / "Vocals.wav")]
        if '"--stems"' in src and "--stems" not in argv:
            argv += ["--stems", str(hollow)]
    return argv, ports


def test_env(name, work, real):
    h = work / "home" / name
    for d in (h, h / "hm", h / "app", work / "tmp" / name):
        d.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ)
    env.update(HOME=str(REAL_HOME if real else h), HYPNOMIX_HOME=str(h / "hm"), HYPNOMIX_APP_HOME=str(h / "app"),
               HYPNOMIX_DISKCARE="off", NUMBA_CACHE_DIR=str(work / "numba"), TMPDIR=str(work / "tmp" / name) + "/",
               HM_HYPNOMIX=os.environ.get("HM_HYPNOMIX", str(REAL_HOME / "hypnomix")),
               HM_BUNDLE=os.environ.get("HM_BUNDLE", str(REAL_HOME / "hypnomix-daw/dist/Hypnomix.app/Contents")))
    env.pop("PORT", None)
    return env


def run_mcp_tools(scr, env, log, timeout, port):
    """run_all.sh's mcp_tools function: an engine on a throwaway session, then mcp_tools_smoke.sh against it."""
    s = scr / "mcp"; shutil.rmtree(s, ignore_errors=True)
    (scr / "mcp-out").mkdir(parents=True, exist_ok=True)
    eng_out = scr / "mcp-engine.out"
    with open(eng_out, "w") as eo, open(log, "w") as lg:
        eng = subprocess.Popen([str(TOP / "hypnomix/engine/engine-dev"), "--new", "--backend", "None (Dummy)", "--port",
                                str(port), "--no-websockets", "--parent-pid", str(os.getpid()), str(s), "Smoke"],
                               stdout=eo, stderr=subprocess.STDOUT, cwd=TOP, env=env, start_new_session=True)
        try:
            for _ in range(240):
                if "HYPNOMIX-ENGINE READY" in eng_out.read_text(errors="replace") or eng.poll() is not None:
                    break
                time.sleep(0.5)
            env2 = dict(env, MCP_URL="http://127.0.0.1:%d/mcp" % port)
            p = subprocess.Popen(["bash", "hypnomix/tests/mcp_tools_smoke.sh", str(REAL_HOME / "ai-producer/stems/Hollow"),
                                  str(scr / "mcp-out")], stdout=lg, stderr=subprocess.STDOUT, cwd=TOP, env=env2,
                                 start_new_session=True)
            with LOCK:
                LIVE["mcp_tools"] = p
            try:
                return p.wait(timeout=timeout)
            except subprocess.TimeoutExpired:
                kill_group(p); lg.write("\nTIMEOUT after %ds\n" % timeout); return 124
        finally:
            kill_group(eng)


def run_one(name, tmpl, work, a, rerun=False):
    """rerun: fresh scratch folders and a separate log, so a leftover session cannot fool the second try."""
    log = work / "logs" / (name + (".rerun.log" if rerun else ".log"))
    scr = work / ("scratch-rerun" if rerun else "scratch")
    scr.mkdir(parents=True, exist_ok=True)
    if rerun:
        shutil.rmtree(scr / name, ignore_errors=True)
        shutil.rmtree(work / "home" / name, ignore_errors=True)
    real = name in REAL_HOME_TESTS
    env = test_env(name, work, real)
    t0 = time.time()
    if STOP.is_set():
        return name, "FAIL", "interrupted", 0.0, log
    try:
        if tmpl == ["@MCP_TOOLS@"]:
            rc = run_mcp_tools(scr, env, log, a.timeout, free_port())
        else:
            argv, _ports = build_cmd(name, tmpl, scr, env["HOME"], a)
            with open(log, "w") as lg:
                lg.write("$ %s\n" % " ".join(shlex.quote(x) for x in argv)); lg.flush()
                p = subprocess.Popen(argv, stdout=lg, stderr=subprocess.STDOUT, cwd=TOP, env=env, start_new_session=True)
                with LOCK:
                    LIVE[name] = p
                try:
                    rc = p.wait(timeout=a.timeout)
                except subprocess.TimeoutExpired:
                    lg.write("\nTIMEOUT after %ds (killed)\n" % a.timeout); lg.flush()
                    rc = 124
                finally:
                    kill_group(p)       # also removes engines the test left behind
                    with LOCK:
                        LIVE.pop(name, None)
    except Exception as e:             # noqa: BLE001
        log.write_text("runner error: %r\n" % e); rc = 125
    with LOCK:
        LIVE.pop(name, None)
    dt = time.time() - t0
    return name, ("PASS" if rc == 0 else "FAIL"), ("" if rc == 0 else "exit %d" % rc), dt, log


def load():
    try:
        return os.getloadavg()[0]
    except OSError:
        return -1


def report(r, done, total):
    name, st, why, dt, log = r
    tail = "" if st == "PASS" else "  (%s, see %s)" % (why, log)
    print("[%2d/%d] %-4s %-26s %6.1fs  load %.1f%s" % (done, total, st, name, dt, load(), tail), flush=True)


# --------------------------------------------------------------------------- main
def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--jobs", type=int, default=max(1, min(6, (os.cpu_count() or 2) // 2)))
    ap.add_argument("--timeout", type=int, default=600, help="per test, seconds")
    ap.add_argument("--work", default=None, help="work dir (logs, scratch, homes); default a new temp dir")
    ap.add_argument("--only", nargs="+", default=None, metavar="SUBSTR", help="only tests whose name contains one")
    ap.add_argument("--rerun-failed", action="store_true", help="re-run failures once, serially; pass alone = flaky")
    ap.add_argument("--list", action="store_true", help="print the parsed test list and exit")
    a = ap.parse_args()

    tests = parse_run_all(REAL_HOME)
    if a.only:
        tests = [t for t in tests if any(s in t[0] for s in a.only)]
    if a.list:
        for n, c, skip in tests:
            print("%-8s %-24s %s" % ("SKIP" if skip else ("serial" if n in SERIAL else "parallel"), n, skip or ""))
        return 0
    work = Path(a.work).resolve() if a.work else Path(tempfile.mkdtemp(prefix="hx-tests-"))
    for d in ("logs", "scratch", "home", "tmp", "numba"):
        (work / d).mkdir(parents=True, exist_ok=True)

    skips = [(n, why) for n, c, why in tests if why]
    todo = [(n, c) for n, c, why in tests if not why]
    par = [t for t in todo if t[0] not in SERIAL]
    ser = [t for t in todo if t[0] in SERIAL]
    total = len(todo)
    results, done = {}, 0
    t_start = time.time(); load0 = load()
    print("# %d tests (%d parallel on %d jobs, %d serial, %d skipped); work dir %s; load %.1f"
          % (total, len(par), a.jobs, len(ser), len(skips), work, load0), flush=True)
    for n, why in skips:
        print("SKIP %s (%s)" % (n, why), flush=True)

    def handler(sig, frm):
        print("\n# interrupted: killing every test and engine started here", flush=True)
        kill_all()
        raise KeyboardInterrupt
    signal.signal(signal.SIGTERM, handler)
    signal.signal(signal.SIGINT, handler)      # also when the shell started us with SIGINT ignored (background job)
    try:
        with ThreadPoolExecutor(max_workers=a.jobs) as ex:
            futs = [ex.submit(run_one, n, c, work, a) for n, c in par]
            for f in futs:
                r = f.result(); done += 1; results[r[0]] = r; report(r, done, total)
        if ser:
            print("# serial phase: %s" % ", ".join(n for n, _ in ser), flush=True)
        for n, c in ser:
            r = run_one(n, c, work, a); done += 1; results[r[0]] = r; report(r, done, total)
        flaky = []
        failed = [n for n, r in results.items() if r[1] == "FAIL"]
        if a.rerun_failed and failed and not STOP.is_set():
            print("# re-running %d failure(s) serially: %s" % (len(failed), ", ".join(failed)), flush=True)
            cmds = dict(todo)
            for n in failed:
                r = run_one(n, cmds[n], work, a, rerun=True)
                report(r, 0, 0)
                if r[1] == "PASS":
                    flaky.append(n); results[n] = (n, "PASS", "flaky", r[3], r[4])
    except KeyboardInterrupt:
        kill_all(); print("# interrupted", flush=True); return 130
    finally:
        kill_all()

    wall = time.time() - t_start
    order = [n for n, _, _ in tests]
    print("\n# ---- summary (same terms as run_all.sh)")
    for n, c, why in tests:
        if why:
            print("SKIP %s (%s)" % (n, why))
        else:
            r = results[n]
            print(("PASS %s" % n) + (" (FLAKY: failed in the parallel run, passed alone)" if r[2] == "flaky" else "")
                  if r[1] == "PASS" else "FAIL %s (%s, see %s)" % (n, r[2], r[4]))
    fails = [n for n, r in results.items() if r[1] == "FAIL"]
    print("\n# 10 slowest:")
    for n, r in sorted(results.items(), key=lambda kv: -kv[1][3])[:10]:
        print("   %7.1fs  %s" % (r[3], n))
    print("# %d failed suite(s), %d flaky, %d passed, %d skipped; wall %.0fs; load %.1f -> %.1f; jobs %d; logs in %s"
          % (len(fails), len(flaky), sum(1 for r in results.values() if r[1] == "PASS"), len(skips), wall, load0, load(),
             a.jobs, work / "logs"))
    return min(len(fails), 255)


if __name__ == "__main__":
    sys.exit(main())
