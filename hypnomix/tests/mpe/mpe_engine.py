"""Drive hypnomix-engine for the MPE loopback test: a two-track session (Src plays a MIDI file into Rec,
port to port inside the engine, on the silent Dummy backend), record, and find what was recorded.

The session is written by hand (the engine has no MCP tool that imports a MIDI file with its controller
data): the base session is made by the engine itself (two MIDI tracks, saved), then for each scenario a copy
gets one Source and one Region on Src's playlist, and Src's MIDI output is connected to Rec's input.
Interpolation styles can be set to Discrete per source, as plan step A2 will write them.
"""
import json, os, re, shutil, signal, socket, subprocess, sys, time, urllib.request
import xml.etree.ElementTree as ET

NAME = "Mpe"
SRC_ID, REG_ID = 990001, 990002          # ids for the injected source and region (id-counter is raised above them)


class EngineError(RuntimeError):
    pass


class Engine:
    def __init__(self, exe, port, home, log):
        self.exe, self.port, self.home, self.log = exe, int(port), home, log
        self.proc, self.n = None, 0

    def start(self, args, timeout=120):
        for i in range(60):
            s = socket.socket()
            s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            try:
                s.bind(("127.0.0.1", self.port))
                break
            except OSError:
                if i == 59:
                    raise EngineError(f"port {self.port} is in use: pick another with --port")
                time.sleep(0.5)
            finally:
                s.close()
        os.makedirs(self.home, exist_ok=True)
        env = dict(os.environ, HOME=self.home, XDG_CONFIG_HOME=os.path.join(self.home, ".config"))
        with open(self.log, "a") as f:
            f.write("\n--- start " + " ".join(args) + "\n")
        self.proc = subprocess.Popen([self.exe, "--backend", "None (Dummy)", "--port", str(self.port), "--no-websockets",
                                      "--parent-pid", str(os.getpid())] + args,
                                     stdout=open(self.log, "a"), stderr=subprocess.STDOUT, env=env)
        t0 = time.time()
        while time.time() - t0 < timeout:
            txt = open(self.log).read().split("--- start")[-1]
            if "HYPNOMIX-ENGINE READY" in txt:
                return
            if "HYPNOMIX-ENGINE ERROR" in txt or self.proc.poll() is not None:
                self.stop()
                raise EngineError("engine did not start: " + txt[-600:])
            time.sleep(0.2)
        self.stop()
        raise EngineError("engine did not get ready in %d s" % timeout)

    def stop(self):
        if self.proc and self.proc.poll() is None:
            self.proc.send_signal(signal.SIGTERM)
            try:
                self.proc.wait(60)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
        self.proc = None

    def call(self, name, args=None, timeout=60):
        self.n += 1
        body = json.dumps({"jsonrpc": "2.0", "id": self.n, "method": "tools/call",
                           "params": {"name": name, "arguments": args or {}}}).encode()
        req = urllib.request.Request(f"http://127.0.0.1:{self.port}/mcp", data=body,
                                     headers={"Content-Type": "application/json",
                                              "Accept": "application/json, text/event-stream"})
        r = json.loads(urllib.request.urlopen(req, timeout=timeout).read())
        if "error" in r:
            raise EngineError(f"{name}: {r['error']}")
        res = r.get("result", {})
        if res.get("isError"):
            raise EngineError(f"{name}: {json.dumps(res)[:400]}")
        return res.get("structuredContent", res)


def tracks(engine):
    tl = engine.call("tracks_list")
    return {t["name"]: t["id"] for t in tl.get("tracks", tl)}


def make_base(engine, base):
    """A new session with two MIDI tracks, Src and Rec, saved and closed. The folder's name must be NAME: the
    engine names the session's interchange folder after it, and every scenario copy keeps that name."""
    if os.path.basename(base) != NAME:
        raise EngineError("the session folder must be called " + NAME)
    if os.path.exists(base):
        shutil.rmtree(base)
    os.makedirs(os.path.dirname(base), exist_ok=True)
    engine.start(["--new", "--rate", "48000", base, NAME])
    try:
        engine.call("tracks_add", {"type": "midi", "name": "Src", "count": 1})
        engine.call("tracks_add", {"type": "midi", "name": "Rec", "count": 1})
        ids = tracks(engine)
        if "Src" not in ids or "Rec" not in ids:
            raise EngineError("tracks_add did not make Src and Rec: %r" % ids)
        engine.call("session_save")
    finally:
        engine.stop()
    return os.path.join(base, NAME + ".ardour")


def _route_id(root, name):
    for r in root.iter("Route"):
        if r.get("name") == name:
            return r.get("id")
    raise EngineError("no route named " + name)


INTERP_KINDS = ("midi-pitch-bender", "midi-channel-pressure")


def prepare(base, dest, mid_path, length_ticks, region_at_ticks=0, discrete=False):
    """Copy the base session to DEST and put MID_PATH on Src as one region at REGION_AT_TICKS (beats, PPQ 1920),
    LENGTH_TICKS long, with Src's MIDI output connected to Rec's input. DISCRETE: write Discrete interpolation for
    bend, channel pressure and CC 74 on all 16 channels of the source (what plan step A2 will do); "all": for every
    controller too (Linear controller lists emit an extrapolated value at the region start)."""
    if os.path.basename(dest) != NAME:
        raise EngineError("the session folder must be called " + NAME)
    if os.path.exists(dest):
        shutil.rmtree(dest)
    shutil.copytree(base, dest)
    snap = os.path.join(dest, NAME + ".ardour")
    x = open(snap).read()
    root = ET.fromstring(x)
    src_route = _route_id(root, "Src")
    pl = [p for p in root.iter("Playlist") if p.get("orig-track-id") == src_route]
    if not pl:
        raise EngineError("no playlist for Src")
    pl_id = pl[0].get("id")
    fn = "mpe-input.mid"
    mdir = os.path.join(dest, "interchange", NAME, "midifiles")
    os.makedirs(mdir, exist_ok=True)
    shutil.copy(mid_path, os.path.join(mdir, fn))
    styles = ""
    if discrete:
        styles = "".join(f'<InterpolationStyle parameter="{k}-{c}" style="Discrete"/>'
                         for c in range(16) for k in INTERP_KINDS)
        ccs = range(128) if discrete == "all" else (74,)
        styles += "".join(f'<InterpolationStyle parameter="midicc-{c}-{n}" style="Discrete"/>'
                          for c in range(16) for n in ccs)
    src_xml = (f'<Source name="{fn}" take_id="" type="midi" flags="Writable,CanRename" id="{SRC_ID}" origin=""'
               + (f'>{styles}</Source>' if styles else '/>'))
    if "<Sources/>" in x:
        x = x.replace("<Sources/>", f"<Sources>{src_xml}</Sources>")
    elif "<Sources>" in x:
        x = x.replace("<Sources>", f"<Sources>{src_xml}", 1)
    else:
        raise EngineError("no Sources element")
    pos = int(region_at_ticks)
    reg = (f'<Region name="mpe" muted="0" opaque="1" locked="0" video-locked="0" automatic="0" whole-file="0" external="0" '
           f'sync-marked="0" left-of-split="0" right-of-split="0" hidden="0" position-locked="0" valid-transients="0" '
           f'start="b0" length="b{int(length_ticks)}@b{pos}" sync-position="b0" ancestral-start="b0" ancestral-length="b0@b0" '
           f'stretch="1" shift="1" layering-index="0" tags="" contents="0" rgroup="0" id="{REG_ID}" type="midi" '
           f'first-edit="nothing" source-0="{SRC_ID}" master-source-0="{SRC_ID}"/>')
    m = re.search(r'<Playlist id="%s"[^>]*?(/>|>)' % re.escape(pl_id), x)
    if not m:
        raise EngineError("cannot find Src playlist element")
    if m.group(1) == "/>":
        x = x[:m.start()] + m.group(0)[:-2] + ">" + reg + "</Playlist>" + x[m.end():]
    else:
        x = x[:m.end()] + reg + x[m.end():]
    # Src MIDI out -> Rec MIDI in (replace whatever Src's output had)
    x, k = re.subn(r'<Port name="Src/midi_out 1" type="midi" direction="Output"(?:/>|>.*?</Port>)',
                   '<Port name="Src/midi_out 1" type="midi" direction="Output"><Connection other="Rec/midi_in 1"/></Port>',
                   x, flags=re.S)
    if k != 1:
        raise EngineError("cannot find Src/midi_out 1")
    x = re.sub(r'(<Session [^>]*?id-counter=")(\d+)"',
               lambda mm: mm.group(1) + str(max(int(mm.group(2)), REG_ID + 10)) + '"', x, count=1)
    open(snap, "w").write(x)
    return snap


def midifiles(dest):
    d = os.path.join(dest, "interchange", NAME, "midifiles")
    return {f: os.path.getmtime(os.path.join(d, f)) for f in os.listdir(d) if f.lower().endswith(".mid")} if os.path.isdir(d) else {}


def record(engine, dest, seconds):
    """Load DEST, arm Rec, record from sample 0 for SECONDS, save, close. Returns (path of the recorded file or
    None, path of the injected source as the engine left it, info dict)."""
    before = midifiles(dest)
    engine.start([os.path.join(dest, NAME + ".ardour")])
    info = {}
    try:
        ids = tracks(engine)
        engine.call("track_set_rec_enable", {"id": ids["Rec"], "value": True})
        engine.call("transport_locate_sample", {"sample": 0})
        engine.call("transport_set_record_enable", {"enabled": True})
        time.sleep(0.5)
        engine.call("transport_play")
        time.sleep(seconds)
        engine.call("transport_stop")
        engine.call("transport_set_record_enable", {"enabled": False})
        time.sleep(0.5)
        engine.call("session_save")
        info["rec_regions"] = engine.call("track_get_regions", {"id": ids["Rec"]})
    finally:
        engine.stop()
    after = midifiles(dest)
    new = [f for f in after if f not in before and f != "mpe-input.mid"]
    new.sort(key=lambda f: after[f])
    d = os.path.join(dest, "interchange", NAME, "midifiles")
    return (os.path.join(d, new[-1]) if new else None), os.path.join(d, "mpe-input.mid"), info
