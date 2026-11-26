# Hypnomix DAW: the plan

Hypnomix becomes a DAW with the engineer built in, in two stages, on Ardour 9.9's engine (GPLv2+).
This tree is a fork of Ardour on branch `hypnomix`. "Ardour" is a trademark: everything a person sees says
Hypnomix (`--program-name=Hypnomix`), with credit to Ardour in About and the docs.

## Stage 1: the fork, with the first pass built in (now)

- Builds on macOS from Homebrew: `source hypnomix/env.sh`, then
  `./waf configure --program-name=Hypnomix --boost-include=/opt/homebrew/include --with-backends=coreaudio --no-phone-home --optimize`
  and `./waf -j10`. Run it from the tree with `gtk2_ardour/ardev`.
- **Hypnomix panel**: the first tab of the editor's sidebar (`gtk2_ardour/hypnomix_panel.cc`).
  Scan (saves first, after asking) → the findings list (selecting one moves the playhead there) → Approve / Skip /
  Undecide with a note → Apply approved writes ONE new snapshot beside the original and offers to open it.
  It runs `share/hypnomix/hypnomix-bridge.sh`, which runs the hypnomix CLI: the panel holds no audio logic, and
  hypnomix (MIT) stays a separate program.
- **MCP**: Ardour 9.9's MCP HTTP surface (`libs/surfaces/mcp_http`, Preferences → Control Surfaces → MCPHttp,
  `http://127.0.0.1:4820/mcp`) lets Claude or the app's Assistant drive transport, tracks, regions, plug-ins,
  sends and markers.
- **Warp maps, phase A** (branch `warp`, `hypnomix/WARP.md`): Live's warp markers on audio regions, rendered
  offline from the original take (`libs/ardour/region_warp.cc`), MCP `region_get_warp` / `region_set_warp` /
  `region_clear_warp`.

- **Cues and A/B playlists** (branch `cues`, LIVE_GAPS step 10): MCP `cue_list`, `cue_set_clip`, `cue_set_props`,
  `cue_launch`, `cue_stop`, `scene_launch` over Ardour's TriggerBox (the Session view of the web UI), and `ab_list` /
  `ab_use_playlist` (switching a track between its playlists: the B versions hypnomix `abset` writes for an Ardour
  session). Test: `hypnomix/tests/cues_test.py` (launch, switch and stop on the bar line, save/reopen, A/B switch).

- **Devices**: Hypnomix Probe, Hypnomix Main, Hypnomix Bass Mono (Lua DSP) and the mastering-chain actions replace
  hypnomix's Max for Live devices: see `hypnomix/DEVICES.md` (what each replaces, and what is not covered yet).

Still to do in stage 1: an app bundle and icon (`tools/osx_packaging`), Hypnomix colours and splash, the About
credits, the MCPHttp surface on by default, and merging hypnomix's `review/ardour-write` (Ardour fixes) into main.

## Stage 2: one app, an Ableton-like interface with the Assistant built in

The hypnomix web app becomes the whole interface, and Ardour's engine runs underneath it with no GTK windows.

```
 Hypnomix.app ─ web UI (Arrangement, Session clips, Mixer, Devices, Browser, Assistant chat, Review)
      │  WebSocket / MCP over HTTP (localhost only)
 Ardour engine, headless (libardour: audio, plug-ins, sessions, export) + the mcp_http and websockets surfaces
      │
 hypnomix toolkit (scan, fix, ears, engineer) and the Assistant's model
```

- **Look and feel**: Ableton's working model (Arrangement and a clip grid, one device chain along the
  bottom, a browser on the left), done more calmly: one quiet palette, real type, no clutter, everything scaling.
- **The Assistant**: the chat panel is part of the window. It sees the session through MCP and acts through
  it, with the same rules as now: it asks before a change, and every change can be undone or goes into a new snapshot.
- **Order of work**: a transport bar and mixer on MCP first (no timeline), then the arrangement (waveforms from
  Ardour's peak files, regions, fades, automation), devices and plug-in windows, then clips. The GTK windows go
  once the web UI does all of it.
- **Engine**: `hypnomix-engine` (`hypnomix/engine/`, in the bundle as `Contents/MacOS/hypnomix-engine`):
  Ardour's engine with no GUI, MCP and WebSockets surfaces on, a READY/ERROR line protocol for the app's
  supervisor; tested by `hypnomix/tests/engine_smoke.sh` (Dummy backend). If MCP latency hurts meters
  and waveforms, add a small dedicated WebSocket surface for meters and the playhead.
- **Engine kit** (for the unified app): `cd tools/osx_packaging && ./osx_build --hypnomix --stack /opt/homebrew
  --no-nls [--nodmg]` now also runs `hypnomix/fix_bundle.py` on the bundle and writes
  `tools/osx_packaging/HypnomixEngine/` (untracked): `bin/hypnomix-engine` (launcher), `lib/` (the engine, the
  libraries it loads, surfaces incl. mcp_http and websockets, panners, backends, LV2 ACE + hx plug-ins and the LV2
  specs), `share/` (config, export formats, templates, Lua scripts, MIDNAM files, web surfaces). The app copies it
  to `Contents/Resources/engine/` and runs `engine/bin/hypnomix-engine`. It needs no Homebrew:
  `hypnomix/tests/engine_kit_test.py KIT` copies it to a temp app, runs it under `sandbox-exec` with
  /opt/homebrew, /usr/local and the source tree unreadable and a clean environment (import a stem over MCP, add
  ACE + hx plug-ins, peaks, export, SIGTERM), and checks with `DYLD_PRINT_LIBRARIES` that every image it loads is
  the kit's or the system's. About 100 MB (128 Mach-O files). `--nodmg` stops before the video tools, signing and
  the DMG (the DMG step drives Finder with AppleScript).

## Two downloads

On the website's /download/ page and in Setup, people choose:

| download | for | contains |
|---|---|---|
| **Hypnomix** (full) | a DAW with the engineer and Assistant built in | the DAW (this fork) + the app + hypnomix |
| **Hypnomix Assistant** | people who keep their own DAW (Live, REAPER, Ardour) | today's app + hypnomix |

The Assistant installer can add the DAW later (Setup → Extras); the full one includes everything. Both use
the same updater and the same virus-scanned release process. The full download carries GPL source and a link to it.

## Known issues (2026-11-26)

- Fixed (2026-11-26): the warp bounce race. `warp_test.py` "bounce after clear is the original" failed 1-3 times in
  12 runs under load (correlation 0.33, lag 0). It was not the warp render or the disk readers: the bounce was the
  original vocal PLUS the bursts track, i.e. the `track_set_mute` sent just before the export never applied.
  `track_set_mute` queues a realtime event; one arriving while the butler is still busy (the playlist overwrite
  after `region_clear_warp`/undo/redo) is postponed into `immediate_events`, which only `process_with_events()`
  runs, and an export never calls it, so the mute applied after the bounce. Fixes: `Session::process_export_fw`
  runs postponed control changes and buffer overwrites (holding the export until it can), and
  `session_export_mix` first waits for everything queued to run plus >= 100 ms of audio (declick ramps, which
  otherwise faded the muted track out over the bounce's first 50 ms). Proved under load (8-12 CPU hogs, 3-4 tests
  in parallel, load average 8-76): that check passed in all of ~150 runs since (it failed in 4 of 24 before), including the last 12 in a row
  with 8 CPU hogs (`test-sessions/engine-fork/proof10/`).
  Found on the way: under load the reopened engine sometimes crashed (heap corruption: several
  PeakFileBuilder threads logging "cannot open _peakpath" at once). Warp renders live in `audiofiles/warped/`, and
  `Session::construct_peak_filepath` went up a fixed four folders, so their peak files were looked for in
  `SESSION/interchange/peaks` (missing): never built, and the errors raced on the (not thread-safe) error stream.
  It now takes everything before the last `/interchange/`.
- Not fixed: in a NEW session's first engine run every bounce comes out 1040 samples off (Dummy backend, buffer
  1024; a reopened session's bounces are sample-exact). `warp_test.py` therefore compares bounces within one run,
  and that is still racy under load: 6 of ~100 runs at load average 37-76, and 1 of 12 with one test and 8 CPU
  hogs, failed "bounce of the warped track ... aligned like an unwarped bounce in the same run" because the run's
  FIRST bounce came out at 0 and the later ones at 1040 (the offset sets in a moment after the import; a bounce
  that runs before that is at 0, like a reopened session's). Ruled out: input auto-connect (off in the user config: still 1040),
  waiting/sleeping between bounces or save before them (still 1040), refreshing latencies
  (`AudioEngine::update_latencies`) before the export, and waiting for the imported track's output to be
  auto-connected (both tried, no change, reverted). Leading suspect: the export's master-bus alignment
  (`ExportGraphBuilder::add_config`: `_master_align` from the master's `connected_latency`, and the port
  delay lines in `PortExportChannel::prepare_export`), which reads the Dummy backend's systemic output latency
  (3/4 of a cycle on physical outputs) once the master is connected after the import, while the session's
  first latency pass ran before. Reproduce: `test-sessions/engine-fork/lagprobe.py DIR PORT a b` (prints each
  bounce's lag; always -1040 in a fresh session), and `test-sessions/engine-fork/loadloop.sh RUNS PARALLEL HOGS
  LABEL` (warp_test under CPU hogs; logs in `test-sessions/engine-fork/LABEL/`; kept: proof10, final4).
- Before the fork is ever published: commit a8f9995d13 carries a 58 MB DMG (untracked since); purge it from
  history (git filter-repo) first. No home paths or paid product names in our own files (checked with hypnomix's
  `banned_in`); upstream Ardour lines are left as they are.
