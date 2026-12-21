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
- **Region reverse & slip** (MCP `region_reverse`, `region_slip`): built in `libs/surfaces/mcp_http/mcp_http_server.cc` (one undo step each; slip refused on warped regions; `hypnomix/tests/region_edits_test.py`).
- **Warp maps, phase B** (branch `warp-rt`, round 4, `hypnomix/WARP.md`): the live warp, now the default: the
  region keeps its files and id and is stretched in its read path from RubberBand offline-mode units rendered
  ahead of the playhead into a RAM cache (`libs/ardour/warp_render.cc`, shared with phase A, so both give the same
  samples); warp modes smooth / mixed / crisp; regions that follow the tempo map; MCP `region_set_follow_tempo`,
  `region_set_warp_mode`, `region_bake_warp`, `warp_status`, `warp_set_options`. Test
  `hypnomix/tests/warp/warp_rt_test.py` (in `run_all.sh`).

- **Takes and comping** (branch `takes`, LIVE_GAPS.md step 3): one playlist per take (`<track>.take N`), each
  recording pass also kept as a new take (session option `hx-record-takes`), `comp_range` copies a range from a take
  onto the comp with crossfades centred on the joins as one undo step (`libs/ardour/take_comp.cc`), MCP
  `playlist_list` / `playlist_new` / `playlist_select` / `take_list` / `comp_range`; test `hypnomix/tests/takes/`.

- **Sidechains and group tracks** (branch `groups`): MCP `plugin_set_sidechain` / `plugin_get_sidechain` and
  `group_create` / `group_add` / `group_remove` / `group_delete` / `group_set` / `group_list` (a Live group track =
  a RouteGroup plus its subgroup bus, made together); test `hypnomix/tests/groups_test.py`.

- **Cues and A/B playlists** (branch `cues`, LIVE_GAPS step 10): MCP `cue_list`, `cue_set_clip`, `cue_set_props`,
  `cue_launch`, `cue_stop`, `scene_launch` over Ardour's TriggerBox (the Session view of the web UI), and `ab_list` /
  `ab_use_playlist` (switching a track between its playlists: the B versions hypnomix `abset` writes for an Ardour
  session). Test: `hypnomix/tests/cues_test.py` (launch, switch and stop on the bar line, save/reopen, A/B switch).
- **Cue recording and capture to Arrangement** (branch `neon/r12-cue-capture`, LIVE_GAPS #14): MCP `cue_record_arm`,
  `cue_record_stop`, `session_set_cue_record`, `cue_capture_to_arrangement`. Test: `hypnomix/tests/cue_capture_test.py`.
  **Scene naming (built, branch `neon/r12-scene-tools`):** MCP `scene_list` and `scene_rename` (one undo step,
  saved in session extra XML, returns cue marker positions; per-scene tempo/meter omitted because TriggerBox has none).
  Test: `hypnomix/tests/scene_tools_test.py`.

- **Meter stream, track bounce and the song card** (branch `meters`, LIVE_GAPS.md step 8): a WebSocket on its own
  loopback port and thread inside the mcp_http surface (`libs/surfaces/mcp_http/hx_meters.cc`), fed by a copy-only
  tap on every route's PeakMeter (`libs/ardour/hx_meter_tap.cc`); MCP `meters_stream_info`, `track_bounce`,
  `session_get_card` / `session_set_card`; test `hypnomix/tests/meters_test.py`.

- **Batch stems export** (branch `neon/r16-engine-stems-export`, LIVE_GAPS.md #22): MCP `stems_export` with `dry`,
  `pre_fader` (extended `Route::add_export_point(bool pre_fader)`), `post_fader`, and `via_master` (with solo-state
  restore and `include_master_chain`) taps, `sample_rate` SRC, `bit_depth` (16/24/32), `dither`, `tail_seconds`,
  no-overwrite refusals, and per-stem progress/analysis in `export_status`; test `hypnomix/tests/stems_test.py`.

- **Round 2 integration** (branch `round2`, 2026-11-26): `audio`, `takes`, `groups`, `meters` and `cues` merged in
  that order on top of `hypnomix` (not merged into `hypnomix` yet). 25 new MCP tools (136 in all, no duplicate
  names): takes `playlist_list`, `playlist_new`, `playlist_select`, `take_list`, `comp_range`; groups
  `plugin_set_sidechain`, `plugin_get_sidechain`, `group_create`, `group_add`, `group_remove`, `group_delete`,
  `group_set`, `group_list`; meters `meters_stream_info`, `track_bounce`, `session_get_card`, `session_set_card`
  (and a new `meters_get` description); cues `cue_list`, `cue_set_clip`, `cue_set_props`, `cue_launch`,
  `cue_stop`, `scene_launch`, `ab_list`, `ab_use_playlist`. The audio branch adds no tools: CoreAudio default
  output / no input, start timeouts, sample-exact bounces in new sessions, a clear error for an unknown device
  name. Each branch's tools stay in their own block of `mcp_http_server.cc` with their own dispatcher.
  `run_all.sh` on round2: every suite passes (engine_kit skipped, the kit is not built).

- **Automation and the tempo map over MCP** (branch `automation`, LIVE_GAPS #13 and #15): `automation_list`,
  `automation_get`, `automation_write` (replace a range with guards or everything; linear or cosine S-curves; one undo
  step; gain, trim and send moves steeper than 7 dB/s refused unless `force`), `automation_clear`,
  `automation_set_state` for the fader, trim, pan, width, mute, sends and plug-in parameters (with bus, group and
  feeder facts so the app can keep automation off a mixed bus; live `write`/`touch`/`latch` recording over MCP via
  `AutomationWatch` and touch timeouts, thinned on stop); `tempo_get_map`, `tempo_set_points` (ramps, one undo
  step), `tempo_set_meter`. Tests `hypnomix/tests/automation_test.py`, `automation_write_test.py`, `tempo_test.py`; `libs/surfaces/mcp_http/README.md`.

- **Richer plug-in control descriptions and inline displays** (branch `neon/r16-eng-plugin-controls`):
  `plugin_get_description` adds `default`, `unit`, `step`, `stepKind`, and `group` (LV2 port group / Lua parameter
  group) to each parameter; new `plugin_inline_display` renders a plug-in's inline display off the audio thread as a
  base64 PNG (rate-limited to 10 calls/s per plug-in). Test: `hypnomix/tests/plugin_controls_test.py`.

- **Instrument tracks and SF2 loading over MCP** (branch `neon/r16-eng-instrument-track`, LIVE_GAPS #20): `track_add_midi`
  (creates a MIDI track with an optional instrument plug-in as its first processor), `instrument_set` (adds, swaps, or
  removes the instrument on a MIDI track), and `sf2_load` (loads an `.sf2`/`.sf3` file into an SF2 player such as ACE
  Fluid Synth via LV2 `patch:Set` and reports its banks/presets). Test: `hypnomix/tests/instrument_track_test.py`.

- **Modulation LV2 plug-ins** (branch `neon/r16-hx-modulation`, `hypnomix/DEVICES.md`): **Hypnomix Chorus**
  (`urn:hypnomix:chorus`, `libs/plugins/hx-chorus.lv2`: Chorus/Ensemble/Vibrato, 2/3 cubic-interpolated voices,
  feedback with polarity, width, warmth, tempo sync) and **Hypnomix Phaser** (`urn:hypnomix:phaser`,
  `libs/plugins/hx-phaser.lv2`: 2–12 all-pass stage phaser + 0.1–10 ms flanger, stereo offset, tempo sync). Zero
  latency, smoothed controls; offline test `hypnomix/tests/test_modulation_plugins.py`.

- **Metronome click and count-in over MCP** (branch `neon/r11-metronome-countin`): `transport_set_click` (`enabled`,
  `gain_db` -40..+6, `record_only`, `emphasis`), `transport_set_count_in` (`bars` 0/1/2/4, saved per session via
  `count-in-bars`), and `clickEnabled` / `clickGainDb` / `clickRecordOnly` / `clickEmphasis` / `countInBars` on
  `transport_get_state`. Test `hypnomix/tests/click_test.py`.

- **MIDI CC, pitch bend and pressure over MCP** (branch `neon/r11-midi-cc`): `midi_cc_list`, `midi_cc_write`
  (`replace-range` / `replace-all`, optional `discrete`, natural units 0..127 and bend -8192..8191, one undo step via
  `MidiAutomationListBinder`, leaves other channels / MPE member channels untouched), `midi_cc_clear` (one undo step).
  Test `hypnomix/tests/midi_cc_test.py`; `libs/surfaces/mcp_http/README.md`.

- **Session Save As and templates over MCP** (branch `neon/r11-session-templates`): `session_save_as`,
  `session_save_template`, `session_list_templates` (with relative template paths only), and documented
  `hypnomix-engine --new --template <name|path>` session creation from a saved template. Test
  `hypnomix/tests/session_files_test.py`.

- **Named serial racks** (branch `neon/r16-racks-serial`, LIVE_GAPS #18 / RACKS_MAP step 2): `<HypnomixRacks>` in
  route extra XML; MCP `rack_create` (contiguous plug-ins only), `rack_list` (reconciles member order after
  `plugin_reorder`/`plugin_remove`), `rack_set` (rename, collapse, bypass all members as one undo step via
  `RackMetaCommand`), `rack_delete` (`keep_plugins` default true). Test `hypnomix/tests/racks_serial_test.py`.

- **Plug-in editor windows** (branch `neon/r24-eng-plugin-editor-windows`, macOS): `plugin_editor_open`,
  `plugin_editor_close`, `plugin_editor_state` (track, plug-in index) open a VST3 or AU plug-in's own view in a
  floating window owned by the engine, titled "<track> - <plug-in>", on the main thread, with a 16 ms Cocoa event
  pump while a window is open (skipped when GTK runs the loop). Windows close on plug-in removal, track delete,
  session close or the title bar. LV2 and Lua plug-ins refuse: "this plug-in has no window; use its controls".
  Test: `hypnomix/tests/plugin_editor_test.py` (the AU part skips without an Apple AU in the scan).

- **Devices**: Hypnomix Probe, Hypnomix Main, Hypnomix Bass Mono (Lua DSP), **HypnoMix Simpler** (`libs/plugins/hx-simpler.lv2`, `urn:hypnomix:simpler`: classic / one-shot / slice, start/end, loop, ADSR, filter) and **HypnoMix Sampler** (`libs/plugins/hx-sampler.lv2`, `urn:hypnomix:sampler`: zones, MPE, mod envelope, LFO, chorus, space), both loaded via `patch:Set` / MCP `plugin_get_files` + `plugin_set_file`, or `plugin_set_property` and the mastering-chain actions replace
  hypnomix's Max for Live devices: see `hypnomix/DEVICES.md` (what each replaces, and what is not covered yet).
  **Hypnomix Probe (LV2)** (`urn:hypnomix:probe`, `libs/plugins/hx-probe.lv2`, shared `libs/plugins/shared/hx_meter.h`):
  built, offline-tested (`test_probe_plugin.py`), reporting the same readings through LV2 output control ports.

- **sfizz SFZ sampler LV2** (branch `neon/r19-eng-sfizz-player`, LIVE_GAPS #20): pinned `third_party/sfizz-ui`
  (`1.2.3`), macOS arm64 / Windows LV2 + LV2 UI build script (`hypnomix/build_sfizz.sh`), licence checker with
  self-test and owner-approved named exceptions (`hypnomix/check_sfizz_licences.py`, passes with 2754 allowed /
  0 blocked), third-party notices (`hypnomix/THIRD_PARTY.md`), and engine test (`hypnomix/tests/sfizz_plugin_test.py`,
  wired into `run_all.sh`); built and verified on macOS arm64 (`sfizz.lv2` + `sfizz_ui.so`, 13 input control ports,
  silent bounce pass).

- **Tone, glue and warmth devices** (branch `devices3`, 2026-11-27; LIVE_GAPS #8, #7 and the saturator half of
  #10): ACE EQ gains High Pass / Low Pass bands (12/24/48 dB/oct), ACE Compressor gains Range, Auto Release and
  Mix (mono and stereo), both as appended ports whose defaults run the original code (old sessions bit-identical,
  tested against the previous plug-in); new LV2 **Hypnomix Saturator** `urn:hypnomix:saturator`
  (`libs/plugins/hx-saturator.lv2`: Soft Sine / Analog Clip / Hard Clip, 4x oversampled, 48 samples reported
  latency). The mastering chain's Glue uses Range 3 dB and Auto Release, and its Warmth stage is the saturator,
  added switched off, as in Live. No new MCP tools (the plug-ins are driven by the existing `plugin_*` tools).
  Tests: `test_eq_comp_saturator.py`, `devices3_engine_test.py`, and `lua_meters_build` (the chain in this
  tree's luasession), all in `run_all.sh`. Found on the way and fixed: MCP `plugin_add` (macOS path) notified its
  waiter after releasing the lock, so the waiter could destroy the condition variable first; the engine crashed
  (SIGBUS in `pthread_cond_signal`) in 2 of the first 5 runs of `devices3_engine_test.py`, 0 of 8 after the fix.
  Full `run_all.sh` on `devices3`: every suite passes (engine_kit skipped).
  Plug-in file properties **built** (`plugin_get_files`, `plugin_set_file` over MCP for LV2 `atom:Path` properties,
  tested in `hypnomix/tests/plugin_file_test.py`).

- **Solo modes and listen over MCP** (branch `neon/r12-solo-modes`, gap survey section 6): `track_set_solo_isolate`,
  `track_set_solo_safe`, `track_set_listen`, `session_set_solo_mode` (`in_place` / `after_fader` / `pre_fader`),
  `session_clear_solos`, and `session_set_monitor_section`, plus `soloIsolate`, `soloSafe`, and `listen` on
  `track_get_info` (`soloMode` and `monitorSection` on `session_get_info`). Test `hypnomix/tests/solo_modes_test.py`.

- **Multiband dynamics device** (branch `neon/r16-hx-multiband`, LIVE_GAPS #10): new LV2 **HypnoMix Multiband**
  `urn:hypnomix:multiband` (`libs/plugins/hx-multiband.lv2`: 3-band Linkwitz-Riley 24 dB/oct crossovers with
  all-pass compensation, per-band upward/downward dynamics, zero latency). Offline test
  `hypnomix/tests/test_multiband_plugin.py` wired into `run_all.sh`. Wiring Tame into `hypnomix_master_chain.lua`
  is a follow-up.

- **Redux and Drive plug-ins** (branch `r16-hx-redux-drive`, 2026-11-28): new LV2s **Hypnomix Redux**
  `urn:hypnomix:redux` (bit depth, TPDF dither, DC shift, downsample Hard/Soft, pre/post filter; zero latency) and
  **Hypnomix Drive** `urn:hypnomix:drive` (Overdrive / Distortion / Fuzz, tone, band, dynamics; 4x oversampled,
  48 samples latency). Tested offline by `test_redux_drive_plugins.py`; not yet loaded in the engine. A target
  sample rate for Redux is not built; carriers are a follow-up.

- **Hypnomix Reverb** (branch `neon/r16-hx-reverb`, 2026-11-28): new LV2 `urn:hypnomix:reverb`
  (`libs/plugins/hx-reverb.lv2`, plain C, GPLv2+): 8-line Hadamard FDN with input diffusion all-passes, early
  reflections, per-line frequency-dependent decay, subtle delay modulation, 12 dB/oct input low/high cuts, 0-250 ms
  pre-delay, stereo width, lossless Freeze, Dry/Wet, Enable, zero latency. Tested offline by
  `hypnomix/tests/test_reverb_plugin.py` (`run_all.sh` entry `reverb_plugin`).

- **Region source paths over MCP** (built): `region_get_info` and `track_get_regions` now include `sourceFiles`, `sourceStartSamples`, `sourceLengthSamples`, `sourceChannels`, and `sourceFileLengthSamples` (session-rate samples) for audio regions so the sampler can load the exact section. Test: `hypnomix/tests/region_source_test.py`.
- **De-esser** (branch `neon/r19-hx-deesser`): new LV2 **HypnoMix De-esser** `urn:hypnomix:deess`
  (`libs/plugins/hx-deess.lv2`: zero-latency split-band de-esser with Frequency, Threshold, Range, Release, Wide,
  Listen, Enable and Gain Reduction meter). Tested offline and in the engine by `hypnomix/tests/test_deess_plugin.py`
  (wired into `run_all.sh`).

- **Audio I/O routing and monitoring over MCP** (built, branch `neon/r20-eng-io-routing`): `io_list_hardware`,
  `track_get_io`, `track_connect_input` / `track_disconnect_input`, `route_connect_output` / `route_disconnect_output`,
  `route_set_output_auto`, `tracks_from_inputs` (1:1 hardware inputs in one undo step), `track_set_monitoring`
  (`auto`/`input`/`disk`, also in `track_get_info`). Test: `hypnomix/tests/io_engine_test.py` (in `run_all.sh`).

- **Tempo sync proposal** (research only, r22; LIVE_GAPS #26): `hypnomix/LINK_PROPOSAL.md` covers Link (licence,
  threads, where a `Link_TransportMaster` plugs in) and MIDI clock send/follow over MCP, with test plans and sizes.
  Nothing is built or downloaded; the owner's question at the end of that file comes first.

- **MIDI note add + preview over MCP** (branch `neon/r11-midi-note-add`): `midi_note_edit` gains an optional
  `add` list applied in the same `NoteDiffCommand` / undo step as `edits` (returning the new `addedIds` /
  `addedNoteIds`), and `midi_note_preview` auditions a note immediately on a MIDI track's instrument without
  dirtying the session. Test: `hypnomix/tests/midi_note_add_test.py`.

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

- Fixed (2026-11-27): `plugin_remove` crash on LV2 plug-ins with main-thread/AppKit resources (e.g. Cardinal FX).
  `plugin/remove` ran on the HTTP worker thread, so dropping the last `Processor` `shared_ptr` ran
  `LV2Plugin::~LV2Plugin` off the main thread. `plugin/remove` now hops to the session's UI/event-loop thread
  via `hx_run_on_ui`, deactivates the processor, removes it under the process lock, and drops the reference on
  the main thread (`hypnomix/tests/plugin_remove_test.py`).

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
- Fixed (2026-11-26): the 1040-sample bounce offset. In a NEW session's first engine run every bounce came out
  one cycle plus 16 samples late (1040 at buffer 1024, 528 at 512; reopened sessions were exact). It was not the
  export's master alignment (`_master_align` and the port delay lines were the same in good and bad runs), nor
  the disk readers, latency compensation or the graph order. The master's inputs were counted as *externally*
  connected: the backend reports connections asynchronously (Dummy and CoreAudio queue them until the next
  cycle) under the names the ports had when they were connected, and `session_import_audio` creates the track
  as "Audio 1", auto-connects it to the master and then renames it, so `PortManager::connect_callback` could not
  find the track's port and counted the master's side as an external connection. An externally connected input
  is read (and resampled, 16 samples of latency) at cycle start, before the tracks feeding it have run, so the
  master heard everything one cycle late. A bounce made before the queued callbacks ran was still exact (the
  race seen in `warp_test.py`). Fix: `Port::recount_connections` counts a port's connections from the
  backend's actual connections, and `connect_callback` and `Port::set_name` use it instead of incrementing by
  name (upstream's internal count also incremented port A twice and never port B). Proved: `test-sessions/audio/
  probe.py` (new session, 1 or 3 imports, buffer 1024 and 512, before and after save, reopened: all lag 0, max
  diff 0), `warp_test.py` now requires every bounce to be sample-exact (first bounce of a new session too) and
  passed under load (`test-sessions/audio/loadloop.sh 4 3 6`: 12 runs, 3 in parallel with 6 CPU hogs, load
  average 24-34, all 48 checks each), and on CoreAudio (`test-sessions/audio/
  ca_test.py`: new and reopened, lag 0, gain 0.01 at the master's -40 dB, max diff 1e-7).
- Fixed (2026-11-26): CoreAudio device choice and start hangs. The backend took the first device in its list
  (a loopback driver on this Mac) and the first input; it now defaults to the system's default output and no
  input (engine and GUI), and `pcm_start` runs on a helper thread with a timeout
  (`HYPNOMIX_COREAUDIO_START_TIMEOUT`, 20 s; the engine has its own watchdog, `HYPNOMIX_ENGINE_START_TIMEOUT`,
  45 s), so a device that does not answer ends in `HYPNOMIX-ENGINE ERROR cannot start the audio engine ...`.
  The app's workaround (passing `--output-device` and `--input-device None`) is no longer needed, though
  harmless. A stale notification of the engine's own rate change no longer halts it.
  Checked 2026-11-26: a device name the backend does not list now fails at once (`no output device named
  ... (available: ...)`) instead of later as "cannot set sample rate"; `engine_smoke.sh` checks it.
- Fixed (2026-11-26): `connect_callback` (now reading the ports' backend connection sets for
  `Port::recount_connections`) ran in the process thread outside the process lock, while those sets change
  under it (`BackendPort::store_connection`). `process_connection_queue_locked` now try-locks the process
  lock and leaves the queue for the next cycle when it is held.
- Not fixed: on CoreAudio, when another program holds the device at a different rate (this Mac's speakers
  went back to 48 kHz after the engine set 44.1 kHz for a 44.1 kHz session), the engine halts with "Sample Rate
  Changed" (or refuses the session: "sample rate does not match"), as Ardour does. Seen in about 1 run in 3 when
  a 48 kHz client had just used the device.
- Round 2 (branch `round2`), known issues:
  - Fixed (2026-11-26): `transport_stop` only requested the stop, and a locate or `cue_launch` sent right after
    it was lost. The locate: Ardour's TransportFSM treated a Locate in `DeclickToStop` as a bad transition and
    dropped it; it is now deferred and runs once the stop is done (the editor benefits too). The launch: the
    stop's butler half (`TriggerBox::non_realtime_transport_stop`) shut the queued slot down again.
    `transport_stop` now answers once the transport has stopped and the butler work is done (up to 2 s, else an
    error), `transport_locate_*` once the playhead is there (up to 2 s), and `cue_launch` waits for a stop under
    way and launches once more if a stop landing just after it took the clip. Checked also with the stop wait
    switched off (as a stop from the editor would be): 50/50 locates and launches kept; with the old FSM rule
    50/50 locates were lost. `hypnomix/tests/transport_stop_test.py`: 50x play, stop, locate and 50x play, stop, launch.
    Checker follow-up: a stop sent 0-80 ms after a play read "stopped" at once (the play was still queued), so the
    stop landed after the next `cue_launch` and took the clip (3+/40 lost); `transport_stop` now waits two process
    cycles before it checks (40/40 kept; test step 3).
  - Fixed (2026-11-26): `cue_set_clip {clear:true}` on a stopped clip left the track's Arrangement silent until
    the session was reopened (the clear went round `TriggerBox::maybe_swap_pending`, so `_active_slots` kept
    counting the slot). The box now recounts its playable slots at its next cycle and emits
    `EmptyStatusChanged`; `cues_test.py` proves it with Drums bounces (sound, silent with a clip, sound again
    after the clear, sample for sample). Slot changes are not undo steps (as in Ardour).
  - By design for now: the MCP server answers one request at a time, so `cue_set_clip` (which waits until the clip
    is in the slot, up to 60 s) holds other calls meanwhile; files no reader opens are refused at once.
  - Takes: an empty take is saved only while its track still plays one of its own playlists; a track playing
    another track's playlist loses its empty takes on save.
  - Groups and sidechains are not in Ardour's undo history (routing never is): the opposite call undoes them.
  - The test ports are fixed (4921-4943 in `run_all.sh`; meters moved to 4935 in the merge, it shared 4931 with
    takes), so two `run_all.sh` runs at once on one machine clash (EADDRINUSE). Run one at a time.
  - Not checked on round2: CoreAudio (`test-sessions/audio/ca_test.py`), the packaged engine kit
    (`engine_kit` skipped), `lua_meters` (skipped without an Ardour Lua interpreter), and the GUI.
- MPE (branch `mpe`, merging `mpe-harness`, `mpe-order`, `mpe-track` and `mpe-input`, plus B4(c); not pushed;
  see `hypnomix/MPE.md` for the tools, the tests, the open problems and what only the owner can check with the
  two controllers). Engine steps A1 and B1 to B4 are done; the page panels, the Python fallback and A2 to A8 wait
  for the HypnoMix package. New MCP tools: `midi_ports_list`, `midi_monitor_get`, `track_get_mpe` (read only);
  `midi_port_set_flags`, `midi_track_connect_input`, `midi_track_disconnect_input`, `midi_monitor_stop`,
  `track_set_mpe` (only `track_set_mpe` is an undo step; the others return `previous`). Transport stop on an MPE
  track also re-centres pitch bend and resets channel pressure (0) and CC 74 (64) on the zone's channels. Open: the
  transport-start
  setup burst lands after the clip's first events and its reset can release a sustain held at the very start;
  undo history is not restored by the headless engine on reopen; an `mpe`-only port flag stops auto-connect. Built:
  mid-note chase (`DiskReader::midi_chase` tracks 2-byte pressure/program messages and `get_midi_playback` flushes
  chased bend, pressure and controllers ahead of chased note-ons; tested in `mpe_track_test.py` `midnote_chase`).
- Generic MIDI surface vs MPE (verified, no C++ fix needed): `hypnomix/tests/mpe_surface_test.py` confirms that with
  the Generic MIDI surface active and connected to the same loopback input port, pitch bend, channel pressure and CC 74
  on global channel 1 and member channels 2-16 still reach the track 1:1 (monitor ring and recording match the baseline).
  Plug-in per-note expression reading map (B6: VST3 note expression, CLAP): `hypnomix/PLUGIN_EXPRESSION.md`.
- MPE ordering fixes (plan step B4; upstreamable, see `hypnomix/MPE.md`; (a), (b), (d), (e) on `mpe-order`,
  (c) on `mpe`):
  - Fixed (c): at one timestamp, every backend's input sort (`BackendMIDIEvent::operator<`) put a note-on ahead of
    its channel's pressure and bend, so live input arrived as CC 74, note-on, pressure, bend (measured on live
    CoreMIDI and the Dummy loopback), and put controllers / program change ahead of note-off, so a reused member
    channel got the next note's CC 74 before the previous note's note-off. Note-off now ranks first, then
    controllers / program change, channel pressure and pitch bend, all before the note-on;
    `MidiBuffer`'s same-time rule matches, and `MidiBuffer::insert_event` now passes the full status byte (it
    passed the status with its channel stripped, so it ordered only against channel-1 events)
    (`hypnomix/tests/mpe/same_time_order_check.sh`, `mpe_input_test.py`).
  - Fixed: same-time controllers came out of the model in `Parameter` order (type, channel, number), on playback
    and in every rewrite of the file, so an RPN or MPE configuration message (CC 101, 100, 6, 38) was reversed,
    and a controller written twice at one tick (e.g. the global channel's MCM + RPN 0 sharing CC 101, 100, 6)
    dropped the earlier value. `_control_ties` now keeps both order and displaced same-time values across
    iteration, copy and shift (`mpe_loopback.py` `setup_order` and `setup_tick0` now pass).
    `Evoral::Sequence` remembers the order controllers were appended at one time and the iterator breaks ties by
    it (`setup_order`, `setup_spaced`).
  - Fixed: controllers at exactly tick 0 were lost when the model was written back (save) after a play, and on a
    second play from the region start: `ControlList`'s search cache had stepped past the point at `left == start`
    and an inclusive search did not re-search (`setup_tick0`).
  - Changed: MIDI events in the record-start window (the first recorded cycle plus the capture latency) were
    skipped; channel state, SysEx and notes struck there (with their note-offs) are now kept at the take's first
    sample. Exercised only by chance on the Dummy backend (capture latency appeared in 1 to 3 of 4 takes in the
    builder's runs, in none of 24 takes of the later check or of the `mpe` runs; it cannot be forced); a latency
    longer than one cycle is not covered.
  - Fixed: `MidiStateTracker::flush_non_notes` wrote channel pressure on channel 1 only; `resolve_diff` (cue clip
    edited while playing) wrote pitch bend as 2 bytes with only the low byte, and 0x80 data bytes for pressure
    the new state has not seen; its controller and poly-pressure arrays had 127 entries, so CC 127 and key 127
    overran them and `resolve_diff` sent a stray CC 127 (`hypnomix/tests/mpe/state_tracker_check.sh`).
  - Fixed: dense MIDI takes lost events: the capture ring (about 2500 events at 48 kHz) was written out only
    every write chunk (about 2.7 s), though `run()` asked for the butler at half full; `do_flush` now writes then
    (`dense16`, `dense16_long`).
- Latency and buffer info (branch `neon/r12-latency-info`): read-only MCP tools `engine_get_latency` and
  `track_get_latency` (samples and ms), plus `buffer_size` on `session_get_info`, tested by
  `hypnomix/tests/latency_test.py` on the Dummy backend.
- VCA faders over MCP (branch `neon/r12-vca`): `vca_list`, `vca_create`, `vca_remove`, `vca_assign`,
  `vca_unassign`, `vca_set_gain_db`, `vca_set_mute`, `vca_set_solo` (`libs/surfaces/mcp_http/mcp_http_server.cc`,
  `tools_json.inc`, `README.md`; `hypnomix/tests/vca_test.py`). Uses `VCAManager` and `Slavable::assign` /
  `unassign`; `vca_create` and `vca_remove` are not undo steps in the engine (`undoable: false`); VCA gain is
  left out of `automation_list` (it addresses controls by track id and a VCA is not a track); `vca_list` reports
  `assignedTrackIds`.
- Retroactive Capture MIDI (built): per-MIDI-track lock-free ring (`libs/ardour/ardour/midi_capture_ring.h`,
  65536 events, 5 min window) filled on the audio thread from `MidiPort::get_midi_buffer` while armed or
  monitoring input; MCP tools `midi_capture_status`, `midi_capture`, `midi_capture_clear`
  (`hypnomix/tests/capture_midi_test.py`).
- Control truth over MCP (`hypnomix/tests/control_truth_test.py`):
  - `plugin/set_enabled` now calls `PluginInsert::enable(bool)` (driving `_bypass_port` when present) and reads back `enabled()`.
  - `track/set_fader`, `track/set_pan`, `track/set_mute`, and `track/set_send_level` return an error (-32010) when the control is following automation (`Play`, or `Touch`/`Latch` while rolling and not touched).
  - `track/get_info`, `track/get_fader`, and send/plugin JSON now report `{automation, has_events}` per control.
- Track macro controls (LIVE_GAPS #18): `MacroBankProcessor`, `MacroControl`, and `MacroBankCommand` in `libs/ardour/ardour/macro_bank.h` and `libs/ardour/macro_bank.cc` provide 8 normalized (`0..1`) macro knobs per track with `linear`/`log`/`exp` curves, inverted ranges, `MacroAutomation` (`macro:<n>`) playback, automatic pruning on plug-in removal, and one-step undo/redo via MCP `macro_list`, `macro_set`, `macro_map`, and `macro_unmap` (`hypnomix/tests/macros_test.py`).
- **MIDI effects** (`neon/r16-midi-effects`): built — `share/scripts/hx_chord.lua` (**HypnoMix Chord**),
  `share/scripts/hx_scale.lua` (**HypnoMix Scale**), and shipped Lua arpeggiators surfaced with
  `category: "midi_effect"` in `plugin_list_available`, addable pre-instrument on MIDI tracks.
  - Fixed: a MIDI region with Discrete control lists (e.g. the right half of a split or a front-trimmed region) now
    starts with the CC, pitch bend and channel pressure values in force at `read_start` (`MidiRegion::render_range`,
    `hypnomix/tests/mpe_region_start_test.py`).
- Save and reopen (round 3 bug hunt, branch `r23-engine-save-reopen`): `hypnomix/tests/save_reopen_test.py`
  builds one session over MCP (track and bus kinds, group with its bus, send, sidechain, plug-ins with changed
  parameters and bypass, every automation lane kind, clip gain, fades, envelope, warp map, takes and a comp, MIDI
  notes with velocity and MPE, cues and a mixer scene, markers, loop and punch, tempo ramps and a meter change,
  solo/mute/rec states, colours and names), reads it all back, then saves and reopens twice and diffs every field.
  Fixed: `ab_list` listed a track's playlists in a different order after each reopen (now active first, then by
  name); an automated fader read its stored value, not its automation, for about 0.1 s after READY (the engine
  now lets a few process cycles run first). Not saved by design: a cue slot's `estimatedTempo` (the loader's
  guess). Not covered: VCAs and solo isolate/safe have no MCP tools yet.
- **Plug-in scanning & LV2 categories** (branch `neon/r16-eng-plugin-scan`): built. Out-of-process scanner helpers
  (`ardour-vst3-scanner`, `ardour-vst-scanner`, `ardour-au-scanner`) are placed next to `hypnomix-engine` in the build
  output and engine kit (`hypnomix/fix_bundle.py`), and `PluginManager` searches next to the running binary; MCP
  `plugin_rescan` and `plugin_scan_status` run scans off the GUI/audio threads with per-plug-in timeouts and failure
  reporting; LV2 plug-ins report their specific `lv2:*Plugin` class as `category`. Test: `hypnomix/tests/plugin_scan_test.py`.
- **Plug-in host isolation** (branch `neon/r24-eng-plugin-host-isolation`): in review. `plugin_add` refuses a
  plug-in the last scan marked failed or timed out, or one on the blocklist, with a one-line reason. A `loading <id>`
  marker in the engine config folder is written before a plug-in is created and cleared after (SIGINT/SIGTERM during
  startup clear it too). The fatal-signal handler (`PluginManager::install_crash_marker_handlers`, installed by both
  hypnomix-engine and the HypnoDAW app, then handing the signal on to the host's own handler) appends `crashed <sig>`; a marker with that line at the next start
  puts the plug-in on `plugin_blocklist.txt` (MCP `plugin_blocklist`, list/remove). A marker without it (killed from
  outside) is forgiven once and counted in `plugin_load_suspects.txt`; a second one in a row blocklists it, a clean
  load clears the count. Automatic entries carry the engine build (`id<TAB>reason<TAB>build`, `engineBuild` in MCP)
  and a different build drops them on start; manual entries stay. The build is `HYPNOMIX_ENGINE_VERSION`
  (`libs/ardour/ardour/hypnomix_version.h`, also printed by `--version`) plus the git describe, e.g. `0.6.2 (9.9-457-g…)`. A blocklisted (or missing) plug-in in a session being opened
  becomes an UnknownProcessor placeholder that does nothing and is not in `track_get_info`'s `plugins`; it is listed
  under `missingPlugins` (`position`, `name`, `type`, `uniqueId`, `blocklisted`, `reason`) so a render can name it. A session that
  holds a blocklisted plug-in still opens, with a placeholder that keeps its settings. Two process calls in a row
  that return later than `HYPNOMIX_PLUGIN_WATCHDOG_MS` (500 ms) deactivate the plug-in, which is listed under
  `bypassed` in `plugin_scan_status` (kept in `plugin_watchdog_bypassed.txt` until it is re-enabled or cleared with
  `plugin_blocklist` `clear_bypassed`). A call still running after `HYPNOMIX_PLUGIN_HANG_MS` (3 s) makes a non-RT
  monitor thread blocklist the plug-in and end the engine with exit code 75; the next start skips it. The monitor counts
  at most 250 ms per 50 ms tick, so a whole-process stall (sleep, swap, SIGSTOP) is not blamed on the plug-in in flight.
  The slow-call rule tells a stall apart the same way: the monitor adds the time it woke up late (more than one
  50 ms period) to a stall total, and a call's time minus the stall seen during it (including a stall the monitor
  has not woken up from yet) is what is compared with the limit. Stalls of 250 ms or more are logged
  (`HYPNOMIX WATCHDOG: whole process stalled for N ms`).
  The audio thread only claims a preallocated slot (no locks, no allocation). Tests:
  `hypnomix/tests/plugin_isolation_test.py`, `hypnomix/tests/plugin_blocklist_version_test.py`.
- Track freeze over MCP (`LIVE_GAPS` #23): `track_freeze_state`, `track_freeze`, `track_unfreeze` (`hypnomix/tests/freeze_test.py`).
- Plug-in presets (branch `neon/r10-plugin-presets`): added `plugin_list_presets`, `plugin_load_preset`, and
  `plugin_save_preset` in a new `Hypnomix presets` block (`libs/surfaces/mcp_http/mcp_http_server.cc`,
  `tools_json.inc`, `README.md`), using `ARDOUR::Plugin`'s preset API (`get_presets`, `preset_by_uri`,
  `preset_by_label`, `save_preset`) and `PluginInsert::load_preset`. Preset loads are not recorded as undo steps
  by the engine. Test: `hypnomix/tests/plugin_presets_test.py` (port 5001, wired into `run_all.sh`).
- Before the fork is ever published: commit a8f9995d13 carries a 58 MB DMG (untracked since); purge it from
  history (git filter-repo) first. No home paths or paid product names in our own files (checked with hypnomix's
  `banned_in`); upstream Ardour lines are left as they are.
- **Region effects over MCP (built)**: `region_fx_list`, `region_fx_add`, `region_fx_remove`, `region_fx_set_enabled`, `region_fx_get_description`, `region_fx_set_parameter`, plus `fx_count` on `region_get_info`, with undo and session persistence (`hypnomix/tests/region_fx_engine_test.py`).
- Consolidate over MCP (`r22-eng-consolidate`): `region_consolidate` (`render` via `Track::bounce_range` or `combine`
  via `Playlist::combine`) and `region_unconsolidate`, each one undo step (`hypnomix/tests/consolidate_test.py`).
- Virtual keyboard over MCP (`r22-eng-virtual-keys`): `midi_virtual_note`, `midi_virtual_panic`, `midi_virtual_route`
  writing directly to `Session::vkbd_output_port()` with client-disconnect panic (`hypnomix/tests/virtual_keys_test.py`).
- MIDI Map / Learn over MCP (`r22-eng-midi-learn`): `midi_map_learn_start`, `midi_map_learn_cancel`, `midi_map_list`,
  `midi_map_set`, `midi_map_remove`, `midi_map_clear` wired to the Generic MIDI surface with min/max range scaling,
  pick-up takeover mode, transport bindings, and session XML persistence (`hypnomix/tests/midi_map_test.py`).
- Loop recording & record mode over MCP (`r22-eng-loop-record-takes`): `transport_get_record_mode`,
  `transport_set_record_mode`, and `recordMode` in `transport_get_state` (`hypnomix/tests/loop_record_test.py`).
- Region extras (`neon/r10-region-tools`): built MCP `region/rename`, `region/consolidate`, and `track/set_delay`
  (`-1000..1000 ms`, persisted on `Route` and reported as `delayMs` in `track/get_info`), tested by
  `hypnomix/tests/region_tools_test.py`.
- Ripple time (`neon/r11-ripple-time`): `session_insert_time` and `session_delete_time` in their own `Hypnomix time`
  block (`dispatch_hx_time_tool_call`), shifting regions (with optional split), automation, unlocked markers/ranges,
  and tempo map as one undo step, with optional `tracks` subset (`hypnomix/tests/ripple_time_test.py`).
