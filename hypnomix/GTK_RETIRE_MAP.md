# GTK Retirement Map for HypnoMix Studio

This document maps what is required to retire the engine's legacy GTK windows (`gtk2_ardour/`) so HypnoMix Studio runs solely on the web UI and the headless engine (`hypnomix/engine/hypnomix_engine.cc`, Stage 2 of `hypnomix/PLAN.md`).

Every code claim below is verified against this worktree (`neon/r7-gtk-retire-map`) and the companion web UI, which lives in the HypnoMix app repository, not in this fork (`hypnomix/app/daw/js/*.js`, `docs/APP.md` there).

---

## 1. Inventory: Jobs Still Requiring a GTK Window Today

| Job | GTK Window / Code (`file:line`) | MCP Tool Coverage | Web UI Coverage | Gap Status |
|---|---|---|---|---|
| **Audio backend, device, sample rate, buffer size, systemic latency** | Audio/MIDI Setup (`gtk2_ardour/engine_dialog.cc:81`, `set_backend` `:1039`, `set_input_device_name` `:1561`, `set_output_device_name` `:1562`, `set_device_name` `:1564`, `set_buffer_size` `:1658`, `set_sample_rate` `:2438`, `set_systemic_input_latency` `:1749`, `set_systemic_output_latency` `:1750`) | **None** (only CLI flags at engine launch: `hypnomix/engine/hypnomix_engine.cc:485-491`, `576-668`) | **None** (only raw `args` in `daw.json`; no device/rate/buffer picker in DAW view) | **Uncovered** |
| **MIDI backend option & MIDI port setup** | Audio/MIDI Setup (`gtk2_ardour/engine_dialog.cc:1707` `set_midi_option`), Preferences → MIDI (`gtk2_ardour/rc_option_editor.cc:2180-2475` port flags & pretty names) | **Partial**: `midi_ports_list`, `midi_port_set_flags`, `midi_track_connect_input`, `midi_track_disconnect_input`, `midi_monitor_get`, `midi_monitor_stop` (`libs/surfaces/mcp_http/README.md:323-328`). No MCP tool for backend MIDI option or port pretty-name | **None** (no MIDI port / MPE UI panel in `daw/js/*.js`; `grep` for `midi_ports_list` / `track_set_mpe` in `daw/js/` returned not found) | **Partial** (needs web UI + pretty-name/option) |
| **Audio & MIDI port routing / patchbay** | Audio/MIDI Connections (`gtk2_ardour/port_matrix.cc:63`) | **Partial**: `track_add_send`, `plugin_set_sidechain`, `group_create`, `midi_track_connect_input` cover common cases; **no** general audio port list/connect/disconnect for track hardware inputs/outputs | **Partial**: sends, groups, sidechains in `mixer.js`, `groups.js`, `sidechain.js`; no hardware input/output selector per track | **Partial** |
| **Plug-in scan, manager, blacklist, status** | Plug-in Manager (`gtk2_ardour/plugin_manager_ui.cc:51`, rescan `:55-57`, `:302-304`, `:722`), Scan Dialog (`gtk2_ardour/plugin_scan_dialog.cc`), Preferences → Plug-ins (`gtk2_ardour/rc_option_editor.cc:1150-1170` scan timeout) | **Partial**: `plugin_list_available` lists discovered plug-ins (`libs/surfaces/mcp_http/README.md:105`); **no** tool to trigger scan/rescan, clear blacklists, or hide/favorite plug-ins | **Partial**: `browser.js` and `devices.js` list/add plug-ins; no scan/rescan/manager UI | **Uncovered** (scan/manage) |
| **Third-party plug-in native UI windows** | Plug-in UI Window (`gtk2_ardour/plugin_ui.cc:113`, `au_pluginui.mm`, `vst3_plugin_ui.cc`, `lv2_plugin_ui.cc`) | **Parameter-only**: `plugin_get_description`, `plugin_set_parameter_*`, `plugin_set_enabled` (`libs/surfaces/mcp_http/README.md:110-112`) | **Parameter-only**: `devices.js` renders generic knobs/curves for all plug-ins; cannot open AU/VST3/LV2 vendor GUIs | **Structural gap** (headless engine has no GUI toolkit to host native AU/VST3 views) |
| **Global preferences (monitoring, click/metronome, recording, undo depth, plug-in formats)** | Preferences (`gtk2_ardour/rc_option_editor.cc:1150-2475`) | **None** (`hypnomix_engine.cc:799-804` hardcodes `history_depth >= 200`; no MCP tool reads/writes `RCConfiguration`) | **None** for the engine (web app Preferences tab covers HypnoMix CLI targets only, not engine `RCConfiguration`; `transport.js:255-257` has a browser-side WebAudio metronome blip, not the engine's click) | **Uncovered** |
| **Control surfaces management** | Preferences → Control Surfaces (`gtk2_ardour/rc_option_editor.cc:1498`) | **None** (`hypnomix_engine.cc:875-886` forces MCP HTTP and optional WebSockets on, through `activate_surface` at `:307`; no MCP tool to enable/disable other surfaces like OSC/MIDI controllers) | **None** | **Uncovered** (low priority if MCP-only, needed for hardware controllers) |
| **Session properties (timecode FPS, sync, audio file format, fades, take-recording toggle)** | Session Properties (`gtk2_ardour/session_option_editor.cc:39-175`) | **Partial**: `session_get_info` reads basic info; `session_get_card` / `session_set_card` cover song card metadata. **No** tool to read/write `SessionConfiguration` (e.g. `timecode-format`, `native-file-data-format`, `use-region-fades`, `hx-record-takes`) | **None** | **Uncovered** |
| **Export dialog (formats, stems, ranges, loudness analysis)** | Export Dialog (`gtk2_ardour/export_dialog.cc:58`, `do_export` `:350`) | **Mostly covered**: `session_export_mix`, `export_status`, `track_bounce` (`libs/surfaces/mcp_http/README.md:166-167`, `:249`) cover WAV master mix + per-track stem bounce with LUFS/true-peak analysis. Missing: multi-format (FLAC/MP3/AIFF) and multi-range batch export | **Partial**: `review.js` triggers `session_export_mix` for scans; no general user-facing Export dialog in `daw/js/` | **Partial** (needs Export modal in web UI; optional format args) |
| **Session management (Save As, templates, unused source cleanup, missing files)** | Session Dialog (`gtk2_ardour/session_dialog.cc:84`), Save As (`gtk2_ardour/save_as_dialog.cc:34`), Missing File Dialog (`gtk2_ardour/missing_file_dialog.cc`) | **Partial**: `session_save`, `session_rename`, `session_quick_snapshot`, `session_list_snapshots`; engine CLI supports `--new` and `--template` (`hypnomix_engine.cc:492-493`). **No** MCP tool for `save_as`, `save_template`, or `cleanup_sources` | **Partial**: Engine panel has New / Open / Save (`docs/APP.md:193-204`); no Save As, Save Template, or Cleanup UI | **Partial** |
| **HypnoMix Review Panel** | Editor sidebar (`gtk2_ardour/hypnomix_panel.cc:50-509`) | **Covered** (via app backend `dawreview.py` + `session_save` + `session_export_mix`) | **Covered**: `daw/js/review.js` implements scan, findings, A/B, decisions, apply, and opening the new snapshot | **Covered** |
| **Editor (Arrangement, regions, fades, warp, takes, automation, tempo, markers)** | Editor (`gtk2_ardour/editor.cc:223`) | **Covered** (regions, peaks, fades, envelope, warp, takes/comping, automation, tempo map, markers, undo/redo) | **Covered** (`arrange.js`, `regions.js`, `takes.js`, `automation.js`, `transport.js`) | **Covered** |
| **Mixer (faders, pan, mute, solo, sends, groups, meters)** | Mixer (`gtk2_ardour/mixer_ui.cc:136`) | **Covered** (`track_*`, `buses_add`, `group_*`, `meters_*`, meter stream WebSocket) | **Covered** (`mixer.js`, `groups.js`, `sidechain.js`, `live.js`) | **Covered** |
| **MIDI Piano Roll** | Piano Roll (`gtk2_ardour/pianoroll.cc:85`, class `Pianoroll`; in-arrangement MIDI editing lives in `midi_region_view.cc`) | **Covered** (`midi_region_add_*`, `midi_note_*`) | **Uncovered**: no piano roll editor in `daw/js/*.js` (`grep` for `pianoroll` returned not found) | **Uncovered** (UI only) |

---

## 2. Uncovered Jobs: Engine API, MCP Tools, and Web UI Pieces

### 2.1 Audio & MIDI Device Setup (Backend, Devices, Rate, Buffer, Latency)
- **Engine API**:
  - `AudioEngine::available_backends()`, `current_backend_name()`, `set_backend()` (`libs/ardour/ardour/audioengine.h:71-74`)
  - `AudioEngine::sample_rate()`, `samples_per_cycle()`, `set_sample_rate()`, `set_buffer_size()` (`libs/ardour/ardour/audioengine.h:95-96`, `:120-121`)
  - `AudioBackend::enumerate_devices()`, `enumerate_input_devices()`, `enumerate_output_devices()`, `available_sample_rates()`, `available_sample_rates2()`, `available_buffer_sizes()`, `available_buffer_sizes2()`, `enumerate_midi_options()`, `set_device_name()`, `set_input_device_name()`, `set_output_device_name()`, `set_midi_option()`, `set_systemic_input_latency()`, `set_systemic_output_latency()` (`libs/ardour/ardour/audio_backend.h:249-270`, `:349-393`, `:447-508`, `:573-580`)
- **MCP Tools to Add**:
  - `engine_get_audio_setup {}` → returns current backend, available backends, input/output devices, available sample rates & buffer sizes, current rate/buffer, MIDI option, systemic latencies.
  - `engine_set_audio_setup {backend?, input_device?, output_device?, device?, sample_rate?, buffer_size?, midi_option?, input_latency?, output_latency?}` → applies live where supported (e.g. buffer size) or returns `{restartRequired: true}` so the app supervisor restarts `hypnomix-engine` with the persisted flags in `daw.json`.
  - Also add a `--list-devices` CLI flag to `hypnomix-engine` so the app can enumerate devices before any session is open.
- **Web UI Piece**:
  - **Audio / MIDI Setup modal** reachable from the top-right Engine panel and Settings: dropdowns for Output Device, Input Device (with "None" default), Sample Rate, Buffer Size, MIDI Option, and latency readouts.

### 2.2 Audio & MIDI Port Routing (Hardware I/O)
- **Engine API**:
  - `PortManager::get_ports()`, `connect()`, `disconnect()` (`libs/ardour/ardour/port_manager.h:144-147`, `:183-184`)
  - `AudioEngine::set_port_pretty_name()` (called at `gtk2_ardour/rc_option_editor.cc:2475`)
- **MCP Tools to Add**:
  - `audio_ports_list {direction?: "input"|"output"|"all"}` → lists hardware and session audio ports with connections.
  - `track_set_audio_io {track_id, input_ports?: [string], output_ports?: [string]}` → connects/disconnects a track's audio inputs/outputs.
  - `midi_port_set_pretty_name {port, pretty_name}` → complements existing `midi_ports_list` / `midi_port_set_flags`.
- **Web UI Piece**:
  - Per-track **Input / Output** selector in the Mixer strip and Track header (audio and MIDI), plus a **MIDI & MPE** settings drawer using the existing `midi_ports_list`, `midi_port_set_flags`, `midi_track_connect_input`, and `track_set_mpe` tools.

### 2.3 Plug-in Scan & Manager
- **Engine API**:
  - `PluginManager::refresh(bool cache_only)`, `rescan_plugin(PluginType, path)`, `clear_vst_cache()`, `clear_vst_blacklist()`, `clear_vst3_cache()`, `clear_vst3_blacklist()`, `set_status(type, unique_id, status)`, `get_status(PluginInfoPtr)` (`libs/ardour/ardour/plugin_manager.h:86`, `:94-99`, `:114`, `:141-142`)
- **MCP Tools to Add**:
  - `plugin_scan {mode: "incremental"|"all"|"faulty", plugin_type?, path?}` → runs scan/rescan asynchronously and returns a job id (or status).
  - `plugin_scan_status {}` → returns `{running, progress, currentPlugin, faultyCount, totalCount}`.
  - `plugin_set_status {plugin_id, status: "normal"|"favorite"|"hidden"}` → hides or favorites plug-ins.
- **Web UI Piece**:
  - **Plug-in Manager** tab/modal inside Browser or Settings: "Scan for new plug-ins", "Re-scan faulty", search/filter by format, favorite/hide toggles.

### 2.4 Global Preferences (`RCConfiguration`) & Metronome
- **Engine API**:
  - `RCConfiguration` variables (`libs/ardour/ardour/rc_configuration_vars.inc.h`): `clicking` (`:157`), `monitoring_model` (`:134`), `auto_input_does_talkback` (`:146`), `midi_input_follows_selection` (`:78`), `history_depth` / `saved_history_depth` (`:210-211`), `use_audio_units` (`:249`), `use_vst3` (`:250`), `discover_plugins_on_start` (`:251`).
  - `Session::click_gain()` (metronome level).
- **MCP Tools to Add**:
  - `config_get {keys?: [string]}` and `config_set {values: {key: value}}` for a curated, validated allowlist of `RCConfiguration` keys (metronome click on/off, monitoring model, MIDI follows selection, plug-in format toggles, scan timeout).
  - `transport_set_click {enabled?, gain_db?}` for quick metronome toggling from the transport bar.
- **Web UI Piece**:
  - **Metronome button** in `transport.js` + **Engine Preferences** section in the app Settings modal.

### 2.5 Session Properties (`SessionConfiguration`) & Maintenance
- **Engine API**:
  - `SessionConfiguration` variables (`libs/ardour/ardour/session_configuration_vars.inc.h`): `use_region_fades` (`:31`), `native_file_data_format` (`:34`), `native_file_header_format` (`:35`), `timecode_format` (`:48`), `hx_record_takes` (`:69`).
  - `Session::save_as()`, `Session::save_template()`, `Session::cleanup_sources()` (`libs/ardour/ardour/session.h:610`, `:652`, `:957`).
- **MCP Tools to Add**:
  - `session_get_properties {}` and `session_set_properties {timecode_format?, native_file_data_format?, use_region_fades?, hx_record_takes?}`
  - `session_save_as {folder, name, include_media?}`
  - `session_save_template {name, description?, replace?}`
  - `session_cleanup_unused {dry_run?: true}` (returns list/size of unused files; deletes only when `dry_run: false` and confirmed).
- **Web UI Piece**:
  - **Session Properties** modal and **File menu** actions (Save As, Save as Template, Clean Up Unused Audio).

### 2.6 Export Dialog (Web UI) & MIDI Piano Roll (Web UI)
- **Export**: Engine MCP tools `session_export_mix`, `export_status`, and `track_bounce` already exist. Add a user-facing **Export Mix / Stems** modal in `daw/js/` (range, bit depth 16/24/32, normalize, destination path, live progress bar, LUFS/true-peak result).
- **MIDI Piano Roll**: Engine MCP tools `midi_region_add_*` and `midi_note_*` already exist. Add a canvas-based **Piano Roll** editor in `daw/js/` (note draw/move/resize/velocity) in the bottom clip-detail panel.
- **Third-party Plug-in Native GUIs**: Because `hypnomix-engine` is headless (no GTK/Cocoa window loop), third-party AU/VST3 custom UIs cannot be opened inside it. Two options: (a) keep generic parameter controls in `devices.js` (already works for all LV2/AU/VST3 parameters), or (b) add an optional lightweight macOS Cocoa host helper (`NSWindow` + `AUViewController` / `IPlugView`) only if vendor UIs are required, without bringing back GTK.

---

## 3. Packaging Today vs. After GTK Retirement

### What Ships Today
1. **Full macOS app bundle** (`tools/osx_packaging/osx_build --hypnomix`):
   - Ships **both** the GTK GUI binary (`Contents/MacOS/<app>` copied from `build/gtk2_ardour/ardour-*`, `osx_build:275-282`) **and** the headless engine (`Contents/lib/hypnomix-engine` + launcher `Contents/MacOS/hypnomix-engine`, `osx_build:537-555`).
   - Also bundles GTK/ytk/gtkmm2ext/pango/cairo/fontconfig libraries, `gtk2_ardour` themes, icons, cursors, fonts (`ArdourMono.ttf`, `ArdourSans.ttf`), `clearlooks.rc`, `default_ui_config`, `ardour.keys`, `ardour.menus` (`osx_build:618-640`), and `share/hypnomix/hypnomix-bridge.sh` (`osx_build:427-430`).
2. **Engine Kit** (`tools/osx_packaging/HypnomixEngine/`, built by `hypnomix/fix_bundle.py --engine-kit`, `osx_build:765-767`):
   - Ships the headless engine and no GUI program (`bin/hypnomix-engine`, `lib/hypnomix-engine`, runtime modules `surfaces/`, `panners/`, `backends/`, `LV2/`, dependency closure, and non-GUI `share/` files; `fix_bundle.py:186-267`).
   - Excludes all `GUI_ONLY` assets (`icons`, `resources`, `themes`, `locale`, `fonts.conf`, `clearlooks.rc`, `ardour.keys`, `ardour.menus`, etc., `fix_bundle.py:189-191`).
   - **It still carries GTK libraries.** The MCP surface links them: `libs/surfaces/mcp_http/wscript:25` uses `libgtkmm2ext libytkmm` (and `PANGOMM`, `:24`) because it builds a settings GUI (`mcp_http_gui.cc`, `mcp_http_gui.h:22-26` includes `ytkmm/*`); `libs/surfaces/websockets/wscript:35` uses `libgtkmm2ext`. The kit copies `surfaces/` and its dependency closure (`fix_bundle.py:186`), so ytk/gtkmm2ext and what they pull in ship in the kit today.
   - Size: **~100 MB (128 Mach-O files)** (`hypnomix/PLAN.md:112`). This is what the unified HypnoMix app downloads as its add-on (`docs/APP.md:221-236`).

### What Changes When GTK Is Retired
- **Build & Packaging**:
  - `osx_build` no longer needs to build or bundle `gtk2_ardour`, `libs/gtkmm2ext`, `libs/tk/ytk`, `libs/canvas`, or GTK/Cairo/Pango/HarfBuzz/Pixbuf dylibs.
  - `hypnomix/engine/engine-dev` (`hypnomix/engine/engine-dev:4`) and `hypnomix/tests/test_lua_meters.py:31` / `mpe_track_test.py:581` currently source `build/gtk2_ardour/ardev_common_waf.sh` for dev-tree paths; that small env script must move out of `gtk2_ardour/` (e.g. `hypnomix/engine/env_waf.sh`).
- **Size**:
  - The engine kit is ~100 MB (128 Mach-O files) with no GUI program, but with the GTK libraries the MCP and WebSockets surfaces link (see above); dropping those GUI parts is what shrinks the kit itself. Retiring the GTK bundle eliminates the duplicate GUI binary, GTK/Cairo/Pango/Fontconfig dylibs, themes, icons, and fonts from the build and release pipeline.
- **Code Signing & Notarization**:
  - Fewer Mach-O binaries to sign (`codesign`) and notarize; no GTK/Cocoa event-loop entitlement edge cases or `osx_build` GUI-only signing steps (`osx_build:1060`; the engine is signed at `:1061-1063`).
- **Crash Surface**:
  - Eliminates the GTK main-thread deadlock/blocking class (e.g. modal dialogs blocking MCP `-32001`, `libs/surfaces/mcp_http/README.md:174-175`), GTK UTF-8/Pango/Cairo crashes, and macOS Quartz/GTK2 compatibility issues.
  - All UI runs in the web view; the engine runs a minimal `Glib::MainLoop` (`hypnomix_engine.cc:197-222`) strictly for audio/MCP dispatch.

---

## 4. Small-Steps Retirement Order (with a Test for Each)

1. **Decouple dev env script from `gtk2_ardour/`**
   - Move `ardev_common_waf.sh` usage in `hypnomix/engine/engine-dev` and tests to a standalone `hypnomix/engine/engine-env.sh`.
   - *Test*: `hypnomix/tests/engine_smoke.sh` passes without `build/gtk2_ardour/` present.
2. **Add `engine_get_audio_setup` + `engine_set_audio_setup` + `--list-devices` + Audio/MIDI Setup modal**
   - Expose backend/device/rate/buffer/MIDI-option/latency enumeration and selection over MCP and CLI; wire into the web UI Engine panel.
   - *Test*: Python engine test on Dummy backend verifying `engine_get_audio_setup` lists Dummy devices/rates/buffers and `engine_set_audio_setup` changes buffer size cleanly.
3. **Add Export Mix / Stems modal in Web UI**
   - Wire existing `session_export_mix`, `export_status`, and `track_bounce` to a user-facing modal.
   - *Test*: Web UI unit/integration test verifying export request, progress polling, and LUFS/true-peak display.
4. **Add MIDI & Audio I/O selectors in Web UI + `audio_ports_list`, `track_set_audio_io`**
   - Expose hardware audio I/O routing and wire existing `midi_ports_list`, `midi_port_set_flags`, `midi_track_connect_input`, and `track_set_mpe` into track headers and a MIDI setup drawer.
   - *Test*: Engine test connecting a track input/output and toggling MIDI port flags, verified after save/reopen.
5. **Add `config_get`, `config_set`, `transport_set_click` + Metronome & Engine Preferences UI**
   - Expose curated `RCConfiguration` keys and metronome toggle/gain.
   - *Test*: Engine test toggling `clicking` and `monitoring_model` and verifying persistence.
6. **Add `session_get_properties`, `session_set_properties`, `session_save_as`, `session_save_template`, `session_cleanup_unused`**
   - Wire into Session Properties modal and File menu.
   - *Test*: Engine test changing `timecode_format` / `hx_record_takes`, saving as a new session, and dry-run cleanup.
7. **Add `plugin_scan`, `plugin_scan_status`, `plugin_set_status` + Plug-in Manager UI**
   - Allow incremental/faulty plug-in rescans and hiding/favoriting without opening GTK.
   - *Test*: Engine test triggering `plugin_scan` (incremental) and toggling `plugin_set_status` on an LV2 plug-in.
8. **Add MIDI Piano Roll in Web UI**
   - Build note editor on top of existing `midi_region_add_*` and `midi_note_*` MCP tools.
   - *Test*: Web UI test adding, moving, and deleting MIDI notes via MCP and verifying round-trip via `midi_note_list`.
9. **Take the GUI parts out of the surfaces the engine loads**
   - Build `mcp_http` without `mcp_http_gui.cc` behind a no-GUI option. `mcp_http.cc` and `mcp_http.h` must change too, or the build won't link: `mcp_http.cc:28` includes `mcp_http_gui.h`, `mcp_http.cc:84` calls `tear_down_gui()`, and `get_gui`/`tear_down_gui`/`build_gui` (declared at `mcp_http.h:65-66,91`) are defined only in `mcp_http_gui.cc:152/162/176`. Under the no-GUI option, leave out the include, the `get_gui`/`tear_down_gui` overrides and the private `build_gui` declaration (nothing else calls it), and make `has_editor ()` (inline in `mcp_http.h`, returns `true`) return `false`; `ControlProtocol` already has do-nothing defaults (`libs/ctrl-interface/control_protocol/control_protocol/control_protocol.h:147-149`), and the destructor's `tear_down_gui()` call then reaches the default. The other route is a small `mcp_http_nogui.cc` that defines `get_gui` (return null), `tear_down_gui` and `build_gui` (do nothing), chosen instead of `mcp_http_gui.cc` by `wscript`; `mcp_http.cc` still has to guard or drop its `mcp_http_gui.h` include, and `has_editor` still has to return `false`. Then drop `libgtkmm2ext libytkmm` from `libs/surfaces/mcp_http/wscript:25` (and `PANGOMM` from `:24`; no non-GUI source uses Pango) and `libgtkmm2ext` from `libs/surfaces/websockets/wscript:35` (no WebSockets source includes it, so that one is a link-line change only); leave the hardware-controller surfaces out of the kit or build their non-GUI parts only.
   - *Test*: `mcp_http` builds and links with the no-GUI option, `hypnomix/tests/engine_kit_test.py` passes both plain and with `--websockets`, and its `DYLD_PRINT_LIBRARIES` list shows no `libytk*` / `libgtkmm2ext*`.
10. **Retire GTK from the build & packaging**
   - Add a `--headless-only` waf/packaging path that builds `hypnomix-engine` + modules directly without compiling `gtk2_ardour/`.
   - *Test*: `hypnomix/tests/engine_kit_test.py` passes on a kit built with zero `gtk2_ardour` targets.
