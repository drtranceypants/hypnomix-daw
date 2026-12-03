#!/usr/bin/env python3
"""When the engine ends by itself, unsaved work is kept: end-to-end through hypnomix-engine + MCP (Dummy backend).

  engine_recovery_test.py [--engine hypnomix/engine/engine-dev] [--port 5197] --scratch DIR

Each case starts the engine on a session in DIR, makes an edit that is NOT saved (adds a track), then makes the
engine end by itself. The engine must write Ardour's pending state (<snapshot>.pending, never the session file),
exit with the code for that cause and log one line saying why and where the copy is:

  3   audio device lost / backend halted   (HYPNOMIX_ENGINE_TEST_TRIGGER "halt <reason>": the backend's halted
  4   the device's sample rate changed      callback, as CoreAudio calls it)
  70  an uncaught exception, on the main loop ("throw") or another thread ("throw-thread")
  75  the plug-in watchdog (a plug-in hung the audio thread; HYPNOMIX_PLUGIN_WATCHDOG_TEST_* make a-delay hang)

The next start of the session must load the copy; a save must remove it; SIGTERM must still exit 0 and write
no copy. SIGSEGV/SIGABRT must print one crash line and kill the engine by that signal.
Exit status = number of failed checks.
"""
import argparse, json, os, shutil, signal, socket, subprocess, sys, time, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))

ap = argparse.ArgumentParser()
ap.add_argument("--engine", default=os.path.join(TOP, "hypnomix", "engine", "engine-dev"))
ap.add_argument("--port", type=int, default=5197)
ap.add_argument("--scratch", required=True)
a = ap.parse_args()

FAILS = []
PASSES = []


def check(what, ok, detail=""):
    (PASSES if ok else FAILS).append(what)
    print(("ok   - " if ok else "FAIL - ") + what + ("" if ok or not detail else f"  ({str(detail)[:600]})"), flush=True)
    return ok


scratch = os.path.abspath(a.scratch)
shutil.rmtree(scratch, ignore_errors=True)
os.makedirs(scratch)
home = os.path.join(scratch, "home")
os.makedirs(home)
trigger = os.path.join(scratch, "trigger")

ENV = dict(os.environ)
ENV.update({
    "HOME": home,
    "HYPNOMIX_HOME": os.path.join(scratch, "hm"),
    "HYPNOMIX_APP_HOME": os.path.join(scratch, "app"),
    "HYPNOMIX_DISKCARE": "off",
    "HYPNOMIX_ENGINE_TEST_TRIGGER": trigger,
    "HYPNOMIX_RECOVERY_TIMEOUT_MS": "8000",
    "LV2_PATH": os.path.join(TOP, "build", "libs", "LV2"),
})


def wait_port_free(port, timeout=45):
    t0 = time.time()
    while time.time() - t0 < timeout:
        s = socket.socket()
        try:
            s.bind(("127.0.0.1", port))
            return True
        except OSError:
            time.sleep(0.3)
        finally:
            s.close()
    return False


class Engine:
    def __init__(self, session, new=False, env=None, tag="run"):
        if not wait_port_free(a.port):
            raise RuntimeError(f"port {a.port} still in use")
        self.log = os.path.join(scratch, f"{tag}.log")
        e = dict(ENV)
        e.update(env or {})
        args = [a.engine, "--backend", "None (Dummy)", "--port", str(a.port), "--no-websockets",
                "--parent-pid", str(os.getpid())] + (["--new"] if new else []) + [session]
        self.p = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=open(self.log, "w"), text=True, env=e)
        self.ready = False
        self.n = 0
        t0 = time.time()
        while time.time() - t0 < 120:
            line = self.p.stdout.readline()
            if not line:
                break
            if line.startswith("HYPNOMIX-ENGINE READY"):
                self.ready = True
                break
            if line.startswith("HYPNOMIX-ENGINE ERROR"):
                print(line.strip(), flush=True)
                break

    def call(self, name, args=None, timeout=60):
        self.n += 1
        body = json.dumps({"jsonrpc": "2.0", "id": self.n, "method": "tools/call",
                           "params": {"name": name, "arguments": args or {}}}).encode()
        req = urllib.request.Request(f"http://127.0.0.1:{a.port}/mcp", body, {"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=timeout) as r:
            res = json.loads(r.read())
        if "error" in res:
            raise RuntimeError(f"{name}: {res['error'].get('message')}")
        r = res["result"]
        if r.get("isError"):
            raise RuntimeError(f"{name}: {r.get('content')}")
        return r.get("structuredContent", r)

    def track_names(self):
        return [t["name"] for t in self.call("tracks_list", {"includeHidden": True})["tracks"]]

    def wait(self, timeout=60):
        try:
            rc = self.p.wait(timeout)
        except subprocess.TimeoutExpired:
            self.p.kill()
            rc = None
        for _ in self.p.stdout:
            pass
        return rc

    def stop(self):
        if self.p.poll() is None:
            self.p.send_signal(signal.SIGTERM)
        return self.wait()

    def logtext(self):
        return open(self.log, errors="replace").read()


def read(path):
    return open(path, errors="replace").read() if os.path.exists(path) else ""


def trip(engine, line):
    with open(trigger + ".tmp", "w") as f:
        f.write(line + "\n")
    os.rename(trigger + ".tmp", trigger)


def self_exit_case(tag, session, track, code, why, how):
    """start, add `track` (unsaved), end the engine by `how`; check code, log line, recovery copy, reopen"""
    snap = os.path.join(session, os.path.basename(session) + ".ardour")
    pending = os.path.join(session, os.path.basename(session) + ".pending")
    eng = Engine(session, new=not os.path.exists(snap), env=how.get("env"), tag=tag)
    if not check(f"{tag}: engine ready", eng.ready, eng.logtext()[-1500:]):
        eng.wait(5)
        return
    try:
        eng.call("tracks_add", {"type": "audio", "count": 1, "name": track, "inputChannels": 2, "outputChannels": 2})
        if how.get("plugin"):
            tid = [t["id"] for t in eng.call("tracks_list", {"includeHidden": True})["tracks"] if t["name"] == track][0]
            try:
                eng.call("plugin_add", {"id": tid, "uniqueId": how["plugin"]}, timeout=20)
            except Exception:
                pass                                   # the engine may end before it answers
    except Exception as ex:
        check(f"{tag}: the edit is made", False, ex)
    if how.get("trigger"):
        trip(eng, how["trigger"])
    rc = eng.wait(60)
    log = eng.logtext()
    check(f"{tag}: exits with code {code} ({why})", rc == code, f"rc={rc}\n{log[-1500:]}")
    lines = [l for l in log.splitlines() if l.startswith(f"[ERROR]: hypnomix-engine exiting with code {code}:")]
    check(f"{tag}: one log line says why and where the recovery copy is",
          len(lines) == 1 and why in lines[0] and f'unsaved work kept in "{pending}"' in lines[0], "\n".join(lines) or log[-1500:])
    check(f"{tag}: the recovery copy holds the unsaved edit", f'name="{track}"' in read(pending), pending)
    check(f"{tag}: the session file itself was not written", f'name="{track}"' not in read(snap))
    # the next start loads the copy
    eng = Engine(session, tag=tag + "-reopen")
    if check(f"{tag}: engine restarts on the session", eng.ready, eng.logtext()[-1500:]):
        names = eng.track_names()
        check(f"{tag}: the restarted engine has the unsaved edit back", track in names, names)
        eng.call("session_save")
        check(f"{tag}: a save writes the session file and removes the recovery copy",
              f'name="{track}"' in read(snap) and not os.path.exists(pending))
    check(f"{tag}: SIGTERM still exits 0", eng.stop() == 0)


sess = os.path.join(scratch, "Rec")

try:
    # SIGTERM after an unsaved edit: exit 0 and no recovery copy (unchanged behaviour)
    eng = Engine(sess, new=True, tag="sigterm")
    if check("sigterm: engine ready (new session)", eng.ready, eng.logtext()[-1500:]):
        eng.call("tracks_add", {"type": "audio", "count": 1, "name": "NotKept", "inputChannels": 2, "outputChannels": 2})
        rc = eng.stop()
        check("sigterm: exit 0", rc == 0, f"rc={rc}")
        check("sigterm: no recovery copy is written", not os.path.exists(os.path.join(sess, "Rec.pending")))
        check("sigterm: no self-exit log line", "hypnomix-engine exiting with code" not in eng.logtext())

    # fatal signals: one line on stderr, then death by the signal (no recovery copy)
    for sig, num in ((signal.SIGSEGV, 11), (signal.SIGABRT, 6)):
        eng = Engine(sess, tag=f"signal-{num}")
        if check(f"signal {num}: engine ready", eng.ready, eng.logtext()[-1500:]):
            eng.p.send_signal(sig)
            rc = eng.wait(30)
            check(f"signal {num}: the engine dies by the signal (not a clean exit)", rc == -num, f"rc={rc}")
            check(f"signal {num}: one crash line on stderr",
                  eng.logtext().count(f"[FATAL]: hypnomix-engine crashed: signal {num}\n") == 1, eng.logtext()[-800:])

    self_exit_case("device-lost", sess, "KeepAfterUnplug", 3, "the audio device was lost",
                   {"trigger": "halt Audio device was disconnected or shut down."})
    self_exit_case("rate-change", sess, "KeepAfterRate", 4, "sample rate changed",
                   {"trigger": "halt Sample Rate Changed."})
    self_exit_case("exception-main-loop", sess, "KeepAfterThrow", 70, "uncaught exception on the main loop",
                   {"trigger": "throw"})
    self_exit_case("exception-thread", sess, "KeepAfterThreadThrow", 70, "uncaught exception on a worker thread",
                   {"trigger": "throw-thread"})
    self_exit_case("plugin-hang", sess, "KeepAfterHang", 75, "a plug-in hung the audio thread",
                   {"plugin": "urn:ardour:a-delay",
                    "env": {"HYPNOMIX_PLUGIN_WATCHDOG_MS": "60000", "HYPNOMIX_PLUGIN_HANG_MS": "800",
                            "HYPNOMIX_PLUGIN_WATCHDOG_TEST_SLEEP_MS": "60000",
                            "HYPNOMIX_PLUGIN_WATCHDOG_TEST_PLUGIN": "urn:ardour:a-delay"}})
finally:
    pass

print(f"# engine_recovery_test: {len(PASSES)} passed, {len(FAILS)} failed", flush=True)
sys.exit(len(FAILS))
