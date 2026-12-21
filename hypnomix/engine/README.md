# hypnomix-engine

Ardour's engine with no GTK GUI, driven over MCP. The unified Hypnomix app runs it as its
audio engine (see `hypnomix/PLAN.md`, stage 2). It replaces `headless/hardour` (Ardour's test
harness: JACK only, no session creation, no surfaces, rolls on load).

```
hypnomix-engine [OPTIONS] SESSION_DIR [SNAPSHOT]
hypnomix-engine [OPTIONS] SESSION_DIR/SNAPSHOT.ardour

  -b, --backend <name>        "CoreAudio" (default on macOS), "None (Dummy)" for tests
  -d, --device <name>         audio device (--input-device / --output-device for one side)
      --midi <option>         the backend's MIDI option: CoreAudio "CoreMidi" (default) or "None"; Dummy e.g.
                              "8 in, 8 out, Loopback" (system:midi_playback_dummy_N comes back one cycle later
                              on system:midi_capture_dummy_N: MIDI input tests, see hypnomix/MPE.md)
  -r, --rate <hz>             sample rate for a new session (default 48000; a saved session keeps its own)
  -B, --buffer <frames>       buffer size
  -n, --new                   create the session if it does not exist
  -t, --template <path|name>  session template for --new (a path, or a name in the user's templates)
  -p, --port <n>              MCP HTTP port (default 4820)
      --no-websockets         do not start the WebSockets surface (fixed port 3818)
      --save-on-exit          save when stopped by SIGTERM/SIGINT/SIGHUP
  -V, --verbose               Ardour's info messages to stderr
  -v, --version               print the engine's version (and the Ardour it is built on)
```

The engine's own version (the HypnoMix engine the app names in its `engine_addon.json`) is
`HYPNOMIX_ENGINE_VERSION` in `libs/ardour/ardour/hypnomix_version.h`: `hypnomix-engine --version` prints
`hypnomix-engine 0.6.2 (Ardour 9.9.359, engine <git describe>)`, and the plug-in blocklist stamps its automatic
entries with `0.6.2 (<git describe>)` (MCP `plugin_blocklist` reports it as `engineBuild`). Bump it there with
every engine release.

What it does:

- starts the backend, then loads the session (or creates it with `--new`). On CoreAudio, with no device
  given, it plays on the system's default output (System Settings -> Sound) and opens no input (an input
  makes macOS hold the start until someone answers the microphone question; give `--input-device` to
  record). The GUI's Audio/MIDI setup starts from the same choice. A device that does not answer fails
  the start cleanly with `HYPNOMIX-ENGINE ERROR cannot start the audio engine ...` instead of hanging:
  CoreAudio gives up after `HYPNOMIX_COREAUDIO_START_TIMEOUT` seconds (default 20), and the engine itself
  after `HYPNOMIX_ENGINE_START_TIMEOUT` (default 45) wherever else a start blocks.
  (`HYPNOMIX_COREAUDIO_SIMULATE_HANG=1` makes the CoreAudio start block, for tests.) A device name the
  backend does not list fails at once with `HYPNOMIX-ENGINE ERROR no output device named ... (available: ...)`;
- (re)starts the MCP HTTP surface on `--port`, and the WebSockets surface, whatever the user's
  config or the session's saved surface state said; other surfaces follow the user's config as in the GUI;
- runs a main-thread event loop, so surfaces can queue work on it (MCP builds plug-ins there on macOS);
- never rolls on load and saves nothing unless asked (MCP `session_save`, or `--save-on-exit`).
  A new session's first state file is written when it is created, as in the GUI.

stdout carries only these lines (Ardour's log goes to stderr):

```
HYPNOMIX-ENGINE READY port=4820 ws=1 backend="CoreAudio" rate=48000 session="/abs/dir" snapshot="Song" new=0 pid=123
HYPNOMIX-ENGINE ERROR <message>          (then exit status 1, or 2 for bad arguments)
HYPNOMIX-ENGINE SAVED snapshot="Song"    (--save-on-exit)
HYPNOMIX-ENGINE STOPPED                  (clean exit, status 0; 3 or 4 if the audio engine halted, see below)
```

When the engine ends by itself it first writes a recovery copy of the session, Ardour's pending state
`SESSION_DIR/<snapshot>.pending` (never the `.ardour` file; at most `HYPNOMIX_RECOVERY_TIMEOUT_MS`, default
10000, so a hung plug-in cannot block the exit), logs one line on stderr
(`[ERROR]: hypnomix-engine exiting with code N: <why>; unsaved work kept in "<path>" ...`) and exits with a
code per cause: 3 audio device lost / backend halted, 4 the device's sample rate changed, 9 a fatal log
message, 70 an uncaught exception (main loop or any thread), 75 a plug-in hung the audio thread (watchdog).
The next start of the same session loads the `.pending` copy (no one is asked, headless); a save removes it.
SIGSEGV/SIGBUS/SIGABRT/SIGILL/SIGFPE print `[FATAL]: hypnomix-engine crashed: signal N` on stderr and the
engine dies by that signal (no copy). SIGTERM/SIGINT still exit 0 and write no copy.

READY is printed once MCP accepts connections. If the MCP port is already taken (the GUI, another
engine) the engine refuses with `ERROR MCP port N is already in use` before touching the session.

Run it from the build tree with `hypnomix/engine/engine-dev`; in the app bundle it is
`Contents/MacOS/hypnomix-engine` (a small script that sets the bundle paths and execs `Contents/lib/hypnomix-engine`).

The engine kit, for an app that embeds the engine: `osx_build --hypnomix` (via `hypnomix/fix_bundle.py
--engine-kit`) writes `tools/osx_packaging/HypnomixEngine/`:

```
HypnomixEngine/bin/hypnomix-engine   launcher: sets ARDOUR_DATA/CONFIG/DLL_PATH to the kit, clears ARDOUR_*_PATH
                                     and DYLD_* overrides, execs lib/hypnomix-engine (same pid)
HypnomixEngine/lib/                  the engine and every library it loads, surfaces/ (mcp_http, websockets, ...),
                                     panners/, backends/ (Dummy, CoreAudio), LV2/ (ACE, hx-limiter, hx-utility, hx-saturator, specs)
HypnomixEngine/share/                system_config, export formats, templates, Lua scripts, MIDNAM files, web surfaces
```

Copy the folder to `Contents/Resources/engine/` and run `Contents/Resources/engine/bin/hypnomix-engine` with the
options above. It keeps the bundle's `lib/` layout, so its `@executable_path/../lib/NAME` references resolve
in place; nothing in it points at Homebrew or the build tree (`fix_bundle.py --check-kit DIR`). An app that
signs itself must re-sign the kit's Mach-O files with its own identity. Test:
`hypnomix/tests/engine_kit_test.py tools/osx_packaging/HypnomixEngine` (copied to a temp app, run sandboxed with
Homebrew unreadable, MCP import, plug-ins, peaks, export, stop; DYLD_PRINT_LIBRARIES check).

Test: `hypnomix/tests/engine_smoke.sh` (Dummy backend: create, MCP calls with curl, save, SIGTERM,
reopen, persistence, no save unless asked, `--save-on-exit`, SIGINT, SIGTERM while plug-in adds are
in flight, bad numeric options, error lines).

Notes:

- Saving writes the surfaces' state into the session, so a session saved by the engine on `--port 4891`
  remembers port 4891 when it is later opened in the GUI.
- On activation the MCP surface briefly tries the default port 4820 before moving to `--port`
  (upstream `new_mcp_http_protocol` starts the server before its state is set); it logs an error
  to stderr when 4820 is taken, and is harmless otherwise.
- Both the WebSockets surface (fixed port 3818) and the MCP HTTP surface (default port 4820, `--port <n>`)
  listen on `127.0.0.1` only, so other computers on the network cannot reach them. Neither surface has a
  setting to change the bind address. Use `--no-websockets` to disable the WebSockets surface.
- `session_export_mix` first lets the process thread run everything queued before it (mutes, faders, plug-in
  parameters, a playlist change's buffer refill) and then >= 100 ms of audio, so their declick ramps are not
  in the bounce.
- Nothing stops two engines (or the GUI and an engine) from opening the same session at once; the
  supervisor must make sure only one process owns a session.
- The engine does not watch its parent: if the supervisor dies without signalling it, the engine
  keeps running. A SIGTERM that arrives while the session is still loading (before READY) kills it
  with the default action (status 143, no STOPPED line).

## MIDI Clock and Ableton Link Sync

The MCP HTTP surface exposes MIDI clock and Ableton Link sync tools:

- **`midi_clock_send {enabled, port?}`**: toggles 24 PPQN MIDI clock output (Start `0xFA`, Continue `0xFB`,
  Stop `0xFC`, Song Position Pointer `0xF2`, Clock `0xF8`) and optionally connects `MIDI Clock out` to a
  target MIDI output port. This edits an app preference (`send_midi_clock` in RC config), not session state,
  and adds no undo step.
- **`transport_set_sync_source {source, enabled?, port?}`**: selects `"internal"`, `"midi_clock"`, `"mtc"`,
  `"ltc"`, or `"link"`, enables/disables external sync, and optionally connects a MIDI input port for MIDI
  clock follow. `transport_get_state` reports `syncSource`, `externalSync`, `locked`, `bpm`, and
  `midiClockSend`.
- **Ableton Link — tempo and start/stop follow** (vendored `Ableton/link` `Link-4.1.1` GPLv2+ and standalone
  `chriskohlhoff/asio` `asio-1-30-2` BSL-1.0 under `libs/third-party/`, documented in `LICENSES/THIRD-PARTY.md`):
  - `link_get_state`: returns `enabled`, `startStopSync`, `numPeers`, `tempo`, `beat`, `phase`, `quantum`,
    and `isPlaying`.
  - `link_set_enabled {enabled}`: enables or disables Link peer discovery and tempo/start-stop follow.
  - `link_set_tempo {bpm}`: commits a new tempo (20–999 BPM) to the Link session and local single-tempo map.
  - `link_set_start_stop_sync {enabled}`: enables or disables Link Start/Stop Sync (default off).
  - Notes: Link currently provides bidirectional **tempo and start/stop follow** (wired to
    `Session::TransportStateChange` and `Temporal::TempoMap::MapChanged`), not audio-thread sample-accurate
    phase chasing (`transport_get_state` reports `locked: false` while on Link). Peer tempo updates are skipped
    when the session's tempo map has more than one tempo point. Link state is process-wide and is not saved in
    the session file (it is off again after reopening).

Tests: `hypnomix/tests/midi_clock_test.py` (port 5172, Dummy Loopback MIDI) and `hypnomix/tests/link_test.py`
(two engine instances on ports 5173/5174), both wired into `hypnomix/tests/run_all.sh`.

## Running the engine tests in parallel

`hypnomix/tests/run_all.sh` runs every engine test one after another (20-40 minutes). `hypnomix/tests/run_all_parallel.py`
runs the same list several at a time (Python 3 standard library only):

```
python3 hypnomix/tests/run_all_parallel.py                      # half the CPU count, at most 6, at once
python3 hypnomix/tests/run_all_parallel.py --jobs 4 --timeout 900 --work /tmp/hx-run
python3 hypnomix/tests/run_all_parallel.py --only mpe_ click    # tests whose name contains one of these
python3 hypnomix/tests/run_all_parallel.py --rerun-failed       # re-run failures once, alone: pass = "flaky"
python3 hypnomix/tests/run_all_parallel.py --list               # what it would run (parallel / serial / skipped)
```

- The test list is read from `run_all.sh`, so a line added there is picked up with no change here (same `if test`
  skips). The runner replaces each `--port` / `--port-a` / `--port-b` / `PORT=` with a free port (never reused in a run)
  and gives each test its own HOME, `HYPNOMIX_HOME`, `HYPNOMIX_APP_HOME`, `TMPDIR` and scratch folders under `--work`.
  Tests only ever use the Dummy backend; `--stem` / `--stems` are filled in for tests that default to a path in `~`.
- `SERIAL` (top of the script) lists the tests that run alone, after the parallel batch: ones that assert on CPU load or
  wall-clock time (a loaded machine fails them) and ones using a fixed machine-wide resource (Ableton Link's multicast
  port). Add a test there with a one-line reason if it is load-sensitive.
- Output: one status line per finished test, then PASS / FAIL / SKIP lines as in `run_all.sh`, the 10 slowest tests and the
  wall time. Logs are `--work/logs/<test>.log`. Exit status is the number of failed suites (0 = all passed; a test that
  failed in the parallel run but passed alone under `--rerun-failed` is reported as FLAKY and does not count).
- Every test runs in its own process group with a timeout (default 10 minutes); at the end, on Ctrl-C and on SIGTERM
  the runner kills the process trees it started, and nothing else.
