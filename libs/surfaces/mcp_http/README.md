# Ardour MCP HTTP Surface (Experimental)

This control surface exposes Ardour actions through an MCP server over HTTP.

The goal is practical AI-assisted workflow control inside Ardour:
- session and transport actions
- track/bus creation and control
- routing and sends
- plugin discovery and manipulation
- marker/range management
- region and MIDI editing

This is an experimental surface intended for early real-world testing and feedback.

## Quick Start

1. Build Ardour with the `mcp_http` surface enabled.
2. Start Ardour and open:
   `Edit > Preferences > Control Surfaces`
3. Enable `MCPHttp`.
4. Open the MCPHttp settings dialog and confirm:
   - listen port (default is `4820`)
   - debug level (optional)
5. Use endpoint:
   `http://127.0.0.1:<port>/mcp`

The server applies port changes immediately after committing the setting.

## Transport and Naming

- Transport is HTTP (streamable MCP endpoint), not SSE.
- MCP tool names are canonical slash form, for example:
  - `tracks/list`
  - `transport/loop_toggle`
  - `midi_note/import_json`
- Compatibility aliases are accepted for many clients:
  - underscore form: `tracks_list`
  - dotted form: `tracks.list`

## Method Overview

## Session
- `session/get_info`
- `session/save`
- `session/undo`
- `session/redo`
- `session/rename`
- `session/quick_snapshot`
- `session/store_mixer_scene`
- `session/recall_mixer_scene`
- `session/import_audio` (Hypnomix)
- `session/export_mix`, `export/status` (Hypnomix)
- `session/list_snapshots` (Hypnomix)
- `session/get_card`, `session/set_card` (Hypnomix: the song card)
- `engine/get_latency`, `track/get_latency` (Hypnomix: read-only latency and buffer info in samples and ms; `session/get_info` also includes `buffer_size`); `engine/get_latency` also reports `dsp_load` (percent of the cycle budget, 0 to 100) and `xruns` (since the engine started)
- `session/autosave {path?}` (Hypnomix: writes the session's current state to its recovery file `<snapshot>.pending` with Ardour's pending save, so the session stays unsaved, keeps its snapshot name and the main `.ardour` file is not touched; with `path` the file is also copied there. Returns `{path, pendingPath, snapshotName, dirty, wasDirty, bytes}`. Safe while playing)
- `track/set_gain {id|name, db}` (Hypnomix: the track's fader in dB, clamped to the fader's range; `clamped` says when it was)
- `session/save_as`, `session/save_template`, `session/list_templates` (Hypnomix: Save As and session templates)
- `session/get_record_format`, `session/set_record_format {file_type?, bit_depth?, create_fades?}` (Hypnomix, engine 0.5.0:
  the format of new takes. `file_type` is `wav`, `aiff` or `flac`; `bit_depth` is `16`, `24` or `32` (32 = 32-bit float;
  FLAC has no float, so FLAC with 32 records 24-bit FLAC and says so in `note`); `create_fades` gives each new take's region
  its short fades at the edges (on by default) or none. Both answer `{fileType, bitDepth, float, extension, createFades,
  dirty}`; the set also `changed`, `note` and `undoable: false`. The file type and bit depth are the session's native file
  format (kept in the session file, as Ardour's own Session Properties keep it); Create Fades is for this run of the engine
  only. It is the app's setting, sent on every open: a clean session stays clean, a dirty one stays dirty. Refused while
  recording if it would change the format, and for an unknown value or argument, or with nothing to set.)

### Session Save As and Templates (Hypnomix)

- `session_save_as(new_name, folder?, copy_media? = true, switch_to? = true)` saves a copy of the open session into `<folder>/<new_name>` (defaulting `folder` to the current session's parent directory), refusing if the target folder already exists. When `copy_media` is true, the audio inside the session folder is copied into the new folder (as the Save As dialog's default, files referenced from outside the session folder stay where they are; MIDI is always copied); when it is false, the copy uses the original session's audio in place; when `switch_to` is true, the open session switches to the new copy.
- `session_save_template(name, description?, overwrite? = false)` saves the open session as a user session template under the user template directory, refusing an existing name unless `overwrite: true`.
- Every tool that takes a new name (tracks, buses, sessions, snapshots, markers, regions, templates) refuses an empty one (where a name is required), one over 255 bytes, or one with control characters, and refuses `/` and `\` where the name becomes a file name (sessions, snapshots, templates). A tool handler that throws answers with a JSON-RPC error that names the tool; it never ends the engine.
- `session_list_templates()` lists the user's saved session templates (`name`, `description`, and `path` relative to the user template folder; full home paths are never returned).
- **Creating a new session from a template**: handled at engine launch by `hypnomix-engine` (or `hypnomix/engine/engine-dev` in a dev tree) with `--new --template <name|path>` (short flags `-n -t <name|path>`). Passing the relative template `name` (or `path` from `session_list_templates`) resolves inside the user template directory automatically, e.g.:
  ```bash
  hypnomix-engine --new --template "MyTemplate" --backend "None (Dummy)" --port 4820 /path/to/NewSession NewSession
  ```

## Transport
- `transport/get_state`
- `transport/locate`
- `transport/goto_start`
- `transport/goto_end`
- `transport/prev_marker`
- `transport/next_marker`
- `transport/loop_toggle`
- `transport/loop_location`
- `transport/set_record_enable`
- `transport/set_speed`
- `transport/play`
- `transport/stop`

`transport/stop` first lets the engine take the request (two process cycles, so a play sent just before it is
not still queued), then answers once the transport has really stopped (the declick is done and the engine's
non-realtime stop work has finished; up to 2 s, longer with stop-on-grid), with the real state; if it has not
stopped by then it answers with an error (`-32000`). `transport/locate` answers once the playhead is at the
target (up to 2 s; `landed: false` and the requested position if not). A locate sent while a stop is still
declicking (from the editor, say) is no longer dropped: the engine defers it until the stop is done. `cue_launch`
waits (up to 2 s) for a stop under way to finish before it launches, and if a stop that landed just after the
launch shut the slot down again, it launches once more (proof: `hypnomix/tests/transport_stop_test.py`).

## Tracks and Buses
- `tracks/list`
- `tracks/add`
- `buses/add`
- `track/select`
- `track/rename`
- `track/get_info`
- `track/get_fader`
- `track/set_fader`
- `track/set_pan`
- `track/set_mute`
- `track/set_solo`
- `track/set_rec_enable`
- `track/set_rec_safe`
- `track/set_color`, `track/reorder`, `track/remove` (Hypnomix)
- `track/add_midi`, `instrument/set`, `sf2/load` (Hypnomix: instrument tracks and SF2 soundfonts)
- `meters/get` (Hypnomix)
- `meters/stream_info` (Hypnomix: the meter stream's WebSocket)
- `track/bounce` (Hypnomix)

## Retroactive MIDI Capture (HypnoMix)
- `midi_capture_status`: read-only status of a MIDI track's capture ring (`events`, `noteOns`, `spanSeconds`, `capturable`, `monitoring`).
- `midi_capture`: turns the most recent MIDI phrase (split on >= 2 s gaps with no note held) into one new MIDI region (one undo step) and clears the ring. `trim_silence: false` keeps the lead-in from the start of the bar the first note was played in. Places at original timeline positions when rolling, or at the playhead snapped to the nearest bar when stopped; MPE member-channel events are preserved verbatim.
- `midi_capture_clear`: empties a MIDI track's capture ring.

## Sends and Routing
- `track/add_send`
- `track/set_send_level`
- `io_list_hardware` (Hypnomix: physical audio input/output ports)
- `track_get_io` (Hypnomix: per-channel audio input/output connections)
- `track_connect_input`, `track_disconnect_input` (Hypnomix: audio track input routing)
- `route_connect_output`, `route_disconnect_output`, `route_set_output_auto` (Hypnomix: route output routing and default restore); a connection (output or track input) that would make a route feed itself (directly or through other routes) is refused
- `tracks_from_inputs` (Hypnomix: 1:1 tracks from hardware inputs in one undo step)
- `track_set_monitoring` (Hypnomix: `auto` / `input` / `disk`; also returned in `track/get_info`)
- `track/set_send_position`
- `track/remove_send`

## Plugins
- `plugin/list_available`
- `plugin/rescan` (Hypnomix: starts an out-of-process scan for VST3, AU, VST, LV2 on a background worker with a per-plug-in timeout and returns `started:true` at once; poll `plugin/scan_status`; `plugin/list_available` and `plugin/add` answer "Plug-in scan in progress" meanwhile)
- `plugin/scan_status` (Hypnomix: live scan progress, final counts per format, failed list with reasons, watchdog-bypassed plug-ins, and scanner helper availability)
- `plugin/blocklist` (Hypnomix: list or remove plug-ins blocklisted after crashing the engine on load or hanging the audio thread; `clear_bypassed` clears watchdog-bypassed entries, all or one `id`)
- `plugin/editor_open` (Hypnomix: open a native macOS floating editor window for a VST3/AU plug-in)
- `plugin/editor_close` (Hypnomix: close an open native plug-in editor window)
- `plugin/editor_state` (Hypnomix: report whether a plug-in's native editor window is open, its title, and size)
- `plugin/add`
- `plugin/remove` (runs on the session's UI/event-loop thread: deactivates, removes under the process lock, and drops the processor reference on the main thread)
- `plugin/reorder`
- `plugin/set_position`
- `plugin/get_description` (Hypnomix: each parameter also includes `default`, `unit` (`dB`, `Hz`, `ms`, `%`, `midi_note`, or `none`; LV2 `units:ms` / `units:pc` give `ms` / `%`), `step`, `stepKind` (`continuous`, `integer`, `enum`, `toggle`), and `group`)
- `plugin/set_enabled`
- `plugin/set_parameter`
- `plugin/inline_display` (Hypnomix: renders a plug-in's inline display off the audio thread at `{width, height}` and returns `{width, height, mimeType:"image/png", pngBase64}`, or refuses if the plug-in has none; LV2 plug-ins draw their own, and Lua plug-ins' `render_inline` scripts run in a GUI-free Lua state with Cairo/Pango bindings on an image surface; rate-limited to 10 calls/s per plug-in)
- `plugin/get_files`
- `plugin/set_file`
- `device/watch`, `device/unwatch` (Hypnomix: tap a plug-in's input and output for live 64-bin spectrum and/or 50 ms dynamics blocks in the meter stream under `devices["<route_id>/<device_index>"]`; cap of 8 watched devices; unwatched on session close)
- `device/response` (Hypnomix: real 64-bin magnitude response in dB for built-in ACE EQ; `"no response"` error for other plug-ins)
- `plugin/list_presets` (Hypnomix: factory and user presets, plus which one is loaded)
- `plugin/load_preset` (Hypnomix: loads by URI/ID or name; not recorded as an undo step)
- `plugin/save_preset` (Hypnomix: saves a user preset; refuses an existing name unless `overwrite: true`)

## Markers and Ranges
- `markers/list`
- `markers/add`
- `markers/add_range`
- `markers/delete`
- `markers/rename`
- `markers/set_auto_loop`
- `markers/hide_auto_loop`
- `markers/set_auto_punch`
- `markers/hide_auto_punch`

## Regions (Audio and MIDI)
- `track/get_regions`
- `region/get_info`
- `region/move`
- `region/copy`
- `region/resize` (a MIDI region's end may go past its notes: its source grows with it, so `region_resize_samples` can make
  a MIDI clip longer, as the piano roll's whole-clip Dup does; an audio region still stops at the end of its file)
- `region/split`
- `region/set_gain`
- `region/normalize`
- `region/get_peaks`, `region/set_fades`, `region/set_envelope`, `region/mute`, `region/remove` (Hypnomix)
- `region/get_warp`, `region/set_warp`, `region/clear_warp`, `region/set_warp_mode`, `region/set_follow_tempo`,
  `region/bake_warp`, `warp/status`, `warp/set_options` (Hypnomix warp maps)
- `playlist_list`, `playlist_new`, `playlist_select`, `take_list`, `comp_range` (Hypnomix takes and comping, below)

  Audio regions in `track_get_regions` and `region_get_info` also include `sourceFiles` (absolute path per channel, falling back to the source name if not a file source), `sourceStartSamples` (offset into the source file), `sourceLengthSamples` (region length inside the source file), `sourceChannels`, and `sourceFileLengthSamples` (whole file length), all in session-rate samples. For warped regions (`region_set_warp`), `sourceFiles` points to the rendered file under `audiofiles/warped/`; use `region_get_warp` for both `originalSources` and `playingSources`.

## MIDI Regions and Notes
- `midi_region/add`
- `midi_note/add`
- `midi_note/list`
- `midi_note/edit` (supports `add: true` entries with `note`, `start`/`startBeats`, `length`/`lengthBeats`, optional `velocity`/`channel` alongside edit/delete entries in one atomic `NoteDiffCommand` undo step)
- `midi_note/get_json`
- `midi_note/import_json`

## Hypnomix tools (web UI and Assistant)

Added in the Hypnomix fork for a full web UI and the app's Assistant. Arguments use snake_case
(`region_id`, `track_id`, ...); the camelCase spellings (`regionId`, `trackId`) are accepted too. Every tool
returns `structuredContent` (mirrored as JSON text) or a JSON-RPC error; none throws.

| tool | what it does | undo |
|---|---|---|
| `session_import_audio {paths, mode?, track_id?, position_samples?, names?}` | copies (and sample-rate converts) audio files into the session's sound folder like the editor's Import; one new track per file by default, or `mode:"to_track"` lines them up on an existing audio track | playlist edits are one undo step; new tracks stay |
| `import_midi {path, track_id?, position?}` | imports a standard MIDI file (up to 16 MB, starting with `MThd`) without splitting channels; prepares Discrete interpolation for pitch bend, channel pressure, note pressure, and CC 74 on channels that have them; creates a new MIDI track when `track_id` is absent; returns the track and region ids | playlist edit is one undo step; new track stays |
| `region_get_peaks {region_id, width_px \| samples_per_pixel, channel?, start_samples?, length_samples?}` | min/max pairs (linear, region gain applied, no fades/envelope) from the peak files, per channel, at most 40000 pairs per call over all channels (larger HTTP responses get cut off); error `-32002` = peak file still building (retry) | read only |
| `meters_get {route_ids?, ensure_rms?}` | per-route and master `peakDb` (with falloff), `maxPeakDb` (held), `rmsDb` when the route's meter type computes RMS, at the route's meter point; dBFS, `null` = silence | read only |
| `region_set_fades {region_id, fade_in_samples?, fade_out_samples?, shape? \| shape_in? shape_out?}` | fade lengths (0 = off) and shapes `linear fast slow constant_power symmetric` | yes |
| `region_set_envelope {region_id, points:[[t_samples, gain], ...]}` | replaces the gain envelope (t from the region start, gain linear 0..2); `[]` resets it | yes |
| `region_get_warp {region_id}` | the region's warp map: `anchors:[{source_time, timeline_time, source_sample, timeline_sample}]`, `warped`, `engine` (`live`, `render`, `null`), `mode`, `followTempo` (with `clipBpm`, `startQuarter`, `endQuarter`, `effectiveAnchors`), `units {count, cached, stretchedSeconds, joinSamples}`, `speedRange`, `outOfRange`, `playingSources` and `originalSources` (`{id, name, path}`) | read only |
| `region_set_warp {region_id, anchors:[{source_time, timeline_time}], engine?, mode?}` | Live's warp markers: each anchor plays the ORIGINAL audio's `source_time` at session `timeline_time` (seconds; or `source_sample`/`timeline_sample`). `engine:"live"` (default, `warp_set_options`): the region keeps its id and files and is stretched as it plays, `mode` smooth/mixed/crisp. `engine:"render"`: rendered into `audiofiles/warped/` and replaced by a region that plays the render (**new region id**, returned with `previousRegionId`). `[]` removes the map. Refused on a region that follows the tempo | one step ("warp region") |
| `region_clear_warp {region_id}` | the region plays its original audio again, sample for sample (live: in place; render: new region id) | one step ("clear region warp") |
| `region_set_warp_mode {region_id, mode}` | smooth (vocals, pads, mixes), mixed (guitars, keys, bass), crisp (drums), repitch (varispeed, like Live's Re-Pitch) for a live warp's stretched spans; speed-1 spans are copies in every mode | one step |
| `region_set_follow_tempo {region_id, on?, clip_bpm?, mode?}` | the region follows the tempo map (on, default) or keeps what it plays now as fixed anchors (off). On changes nothing at first (clip tempo = the session tempo at the region, or `clip_bpm`); every later tempo change re-places and re-stretches it so each clip beat stays on its beat; `tempo_set_points` lists such regions in `followRegions` | one step |
| `region_bake_warp {region_id}` | a live warp (or what a following region plays now) rendered into files with the same samples; new region id; it no longer follows the tempo | one step ("bake region warp") |
| `warp_status {wait_idle_ms?, reset?}` | live and following regions, the unit cache (`units`, `mb`, `budgetMb`, hits, misses, evictions), renders (`total`, `prefetch`, `inline`, `inlineWhileRolling`, `waitedWhileRolling`, `failed`, `cancelled`, `renderSeconds`, `worstRenderMs`), `prefetchSeconds`, `defaultEngine`, `dspLoad`, `xruns`, `idle` | read only (`reset` clears the counters) |
| `warp_set_options {cache_mb?, prefetch_seconds?, default_engine?}` | cache 16-16384 MB (default 256), prefetch 1-120 s (default 10), the engine new warps use; this run of the engine only | not saved, no undo, the session is not marked changed |
| `region_mute {region_id, muted?}` / `region_remove {region_id}` | mute/unmute; remove from the playlist (sources stay) | yes |
| `track_set_color {track_id, color:"#rrggbb"}` | track/bus colour | no (Ardour never undoes colours) |
| `track_reorder {track_id, index}` or `{order:[ids]}` | moves a route to a 0-based position, or applies a full top-to-bottom order | no |
| `track_remove {track_id, confirm:true}` | removes a track or bus; refuses without `confirm:true` | **no**: Ardour cannot undo route removal |
| `session_export_mix {path, format:"wav", start_samples?, end_samples?, bit_depth?, normalize?, normalize_dbfs?, wait_ms?}` | bounces the master bus to a WAV (freewheel, faster than realtime) | n/a |
| `export_status {job_id?}` | `running / done / failed`, progress 0..1, and when done the bounce's peak, true peak, integrated LUFS and LRA | read only |
| `session_list_snapshots {}` | the session's `.ardour` snapshots and which is open | read only |

Notes:

- **Threading.** libwebsockets runs every request on the MCP service thread. The new tools that change the
  session hand their work to the session's UI event loop (the GTK thread in the app) and wait for it, so their
  edits, undo records and route changes happen on the same thread as the editor's. If the UI thread does not
  answer in time (a modal dialog, say) the call returns `-32001`. Reads (peaks, meters, snapshot list, export
  status) stay on the service thread, as the GUI's waveform and meter threads read the same data. With no event
  loop (headless) the work runs inline. The older upstream tools still run on the service thread.
- **Import blocks** until every file is copied (seconds for a few stems); the tracks are created afterwards on the UI thread.
- **Export is asynchronous**: `session_export_mix` returns a `jobId` with `state:"running"` straight away; poll
  `export_status` (a 0.5 s poll is plenty), or pass `wait_ms` to block up to that long (max 10 min). Once the engine has
  rendered the range, the service loop hands the export's finish step to the UI thread, the file is renamed to `path`
  if Ardour's naming differs, and the job becomes `done`. One export at a time (`-32003` if one is running). Default
  range: the session range. Default format: 24-bit WAV at the session rate (16-bit is shaped-dithered, 32 = float).
- **Meters** are cheap (no allocation beyond the JSON) and fine at 10-20 Hz. RMS needs a K-meter or "RMS + Peak"
  meter type on the route; `ensure_rms:true` switches routes that lack it to RMS + Peak (visible in the GTK mixer).
  `meters_get` has no loudness (`loudness` is `null`): live momentary / short-term / integrated LUFS, true peak,
  correlation and bands come from the meter stream (`meters_stream_info`), and a bounce's from the export analysis.
- **Snapshots.** `session_open_snapshot` is not provided: opening another snapshot closes and reloads the session,
  which destroys this server (it belongs to the session) in the middle of the request. It returns an error saying
  so. Switch snapshots from the app, or relaunch with the `.ardour` file.
- **Warp maps (phase A, offline).** A map is a list of anchors; between two anchors the audio is stretched with
  RubberBand (R3 "finer", offline, keyframe map, channels together), before the first and after the last it plays
  at normal speed with the nearest anchor's offset, so an unmoved anchor on each side of a move keeps everything
  outside it as recorded. Every render starts from the original take (the map keeps the original sources' ids,
  which are also the region's master sources), never from an earlier render. Spans that play at speed 1
  (unmoved, or moved by a whole number of samples) are copied sample for sample from the original; only
  stretched spans come from RubberBand, joined with 4 ms linear crossfades placed inside the stretched span.
  RubberBand alone is not enough: measured on a vocal stem, its keyframe map re-synthesises every sample,
  moved or not (`hypnomix/tests/warp/setmapping_check.py`). Limits: speed 0.25x..4x per segment; the original
  must be at the session rate; a render is a full-length copy of the original (the same length, so start/length
  stay valid); renders are never deleted automatically. The map is saved in the region's XML
  (`<WarpMap original-sources="..."><Anchor natural="..." source="..."/>`, both in original-source frames), so
  it survives save/load, undo, moves, trims, splits and copies. Test: `hypnomix/tests/warp/warp_test.py`.
- **Warp maps (phase B, live).** The default engine. The region keeps its original files and its id; its live warp
  is the region property `warp` (a string: mode, follow, clip tempo, anchors), so it is saved, undone and redone
  like any region property. `AudioRegion::read_from_sources` reads speed-1 spans straight from the files and
  stretched spans from a RAM cache of units rendered with the same core as phase A (RubberBand offline mode,
  keyframes), on two background prefetch threads, ahead of the playhead; never on the process thread. A live warp
  and a phase A render of the same anchors are the same samples, and a locate, a loop or an export reads the same
  samples as plain playback. Regions that follow the tempo are re-placed and re-stretched on every tempo map change,
  and put back exactly on undo. `hypnomix/WARP.md` has the design and the measured accuracy. Test:
  `hypnomix/tests/warp/warp_rt_test.py`.
- Smoke test against a running instance with a throwaway session: `hypnomix/tests/mcp_tools_smoke.sh`.

## Hypnomix takes and comping

Live-like take lanes on Ardour playlists (`libs/ardour/take_comp.cc`, `ardour/take_comp.h`). A track's takes are
its playlists named `<track>.take N` (orig track id = the track); the track plays its comp, its active playlist,
which is never a take. Each recording pass lands on the comp (as in Ardour) and a copy goes into a new take playlist
(session option `hx-record-takes`, default on; not when the track is auditioning a take).

| tool | what it does | undo |
|---|---|---|
| `playlist_list {track_id, include_regions?}` | every playlist of the track: `id`, `name`, `active`, `isTake`, `take` (N or null), `regionCount`, `startSamples`/`endSamples` (and `regions`) | read only |
| `playlist_new {track_id, name?, copy_active?, select?}` | no name: the next take `<track>.take N`; a name: a plain playlist. `copy_active` starts it as a copy of what the track plays; `select` makes it active. An empty take is saved with the session and keeps its number after a reopen; an empty plain playlist that is not active is not saved (as in Ardour) | not undoable (Ardour keeps playlists until a cleanup) |
| `playlist_select {track_id, playlist_id \| name}` | the track plays that playlist (audition a take; select the comp again). Refused while recording | not undoable |
| `take_list {track_id, include_regions? (true)}` | `comp` (the active playlist, or null while a take is auditioned), `takes` in take order, each region with `positionSamples`, `lengthSamples`, `startSamples`, `layer`, `gainDb`, fades and `sourceName`; `auditioning`, `recordTakes`, `sampleRate` | read only |
| `comp_range {track_id, take \| take_playlist_id, start_sample+end_sample \| start+end (s), xfade_ms? (10, 0..500), shape?, comp_playlist_id?}` | copies the range from the take onto the comp: the take plays alone on [start + x/2, end - x/2); the comp is untouched before start - x/2 and from end + x/2; each join is an x-long crossfade (`shape`, default linear) centred on start and on end, made by the upper take piece's fade over the comp below. Comp regions inside the range are removed, those across a join trimmed to end (or start) 64 samples past the far side of the crossfade, with a 64-sample fade there where the take already plays at full level, so the join is exactly the take's fade (a comp region that ends inside a join is lengthened when its file allows; a region across both joins is split, the right part at the same layer). Take pieces keep their gain, envelope and fades and play the take's own sources. Returns `joins`, `addedRegionIds`, `removedRegionIds`, `trimmedRegionIds`. The range must be at least x long | one step ("comp range") |

Test: `hypnomix/tests/takes/takes_test.py` (three takes of the Hollow vocal stem at 0 / -3 / -6 dB over a -12 dB comp;
regions and a bounce checked exactly, crossfades where asked, undo/redo, refusals, save and reopen with empty takes on two tracks; `--copy SESSION`
for a real session, `--record` for a recording pass on the Dummy backend).

### Sidechains and group tracks (Hypnomix)

A separate block in `mcp_http_server.cc` (`dispatch_hx_groups_tool_call`). Every change runs on the UI event
loop. None of it is in Ardour's undo history (routing, processors and route groups never are): each reply says
`undoable:false`, and the opposite call puts it back.

| tool | what it does | undo |
|---|---|---|
| `plugin_set_sidechain {track_id, plugin_index, source_track_id \| "none" \| null, tap?, set_switch?}` | keys a plug-in from another track: a sidechain send on the source (`tap` `pre_fader`, the default: after its plug-ins, before its fader, like Live's "Post FX"; or `post_fader`), connected to the plug-in's sidechain input (added if the plug-in has sidechain pins but no input yet). What fed it before is removed once the new feed is in place (`previousSources` in the reply; a refused call leaves it as it was). Source channels map onto key ports wrapping both ways (stereo into a mono key is summed). A plug-in switch labelled "Sidechain" (ACE Compressor/Expander) is switched on with a source, off with none (`set_switch:false` leaves it). Refuses feedback (the plug-in's track already feeding the source, traced through the routing as it is now), the track itself, the master | no: call again with the previous source |
| `plugin_get_sidechain {track_id?, plugin_index?}` | `sidechains:[{trackId, pluginIndex, pluginName, canSidechain, sidechainPins, hasSidechainInput, sidechainPorts, switch:{parameterIndex,label,on} \| null, sources:[{trackId, name, kind:"send"\|"direct", tap, sendName?, sendDb?}]}]` for one plug-in, one track, or every plug-in in the session that can take a key | read only |
| `group_create {name, track_ids, gain?, relative?, mute?, solo?, color?}` | a group track: a route group plus its subgroup bus, made together. The members' outputs go to the bus (named like the group, output to the master); the bus moves right above its members and they move together under it. The bus fader is the group fader; members share gain / mute / solo only when asked (default: nothing shared, like Live). Same output channel count needed; a track already in a group is refused | no: `group_delete` |
| `group_add {group_id, track_ids}` / `group_remove {group_id, track_ids, confirm?}` | join the group (routed to the bus, moved under it) / leave it (routed to the master again when it was routed to the bus; a plain route group's members keep their routing). Emptying a group removes it and its bus (`confirm:true` when the bus has plug-ins or sends) | no: the opposite call |
| `group_delete {group_id, confirm?}` | ungroup: members routed to the bus go to the master (others keep their routing), bus and route group removed (`confirm:true` when the bus has plug-ins or sends) | **no** |
| `group_set {group_id, name?, gain?, relative?, mute?, solo?, active?, folded?, color?}` | rename (group and bus), what is shared, on/off, fold (`folded` = the route group's hidden flag: Ardour hides the members' lanes), colour | no |
| `group_list {}` | `groups:[{groupId, name, busId \| null, busName, shares:{gain, relative, mute, solo, recenable, select, color}, active, folded, color, members:[{trackId, name, routedToBus}]}]` | read only |

Test: `hypnomix/tests/groups_test.py` (Dummy backend, a copy of a session; ACE Compressor on one track keyed
from another: its gain-reduction output port reads 0 dB while the key is silent and goes down while it plays).

## Hypnomix: the meter stream, track bounce and the song card

| tool | what it does | undo |
|---|---|---|
| `meters_stream_info {}` | where the meter stream is: `url` (`ws://127.0.0.1:PORT/meters?token=T`), `port`, `token`, `rateHz`, and its cost (`cpuPercent` of one core, `tickMs` per frame, `routesMeasured`, `droppedFrames`, `clients`) | read only |
| `track_bounce {track_id, path, start_samples?, end_samples?, bit_depth?, wait_ms?, realtime?}` | one track or bus through its own chain to a WAV (`realtime:true` plays the range at real-time pace instead of freewheeling; its first few thousand samples carry the transport's start declick): its output ports (after its plug-ins, fader and pan; not its sends, not the master), like the export dialog's stem export with processing. Offline, shares `export_status` and the one-export-at-a-time rule with `session_export_mix`; the reply adds `trackId`, `trackName`, `muted` (a muted track bounces silent), `silencedBySolo` (another track is soloed, so this one bounces silent too), and the export analysis (`integratedLufs` is `null` for a range of only a few seconds, as with `session_export_mix`). Default range: the session range; a range longer than 2 hours is refused | n/a |
| `session_get_card {}` | the song card: `{card: {key?, tempo?, notes?, genre?, targetLufs?, ceilingDbtp?, updated} \| null}` | read only |
| `session_set_card {key?, tempo?, notes?, genre?, target_lufs?, ceiling_dbtp?, clear?}` | sets card fields (left out: kept; `null`: removed; `clear:true`: start empty). Kept in the session file's extra XML (`<Extra><HypnomixCard key=".." tempo=".." ...><Notes>..</Notes></HypnomixCard>`) when the session is saved (`session_save`); marks the session dirty. `tempo` is the card's note, not the tempo map | no |

These four take only the arguments their schemas name (snake_case, or the camelCase spelling): anything else is
refused with `-32602`, as are out-of-range values (tempo 20-999, target LUFS -40..0, ceiling -12..0 dBTP, key 40
and notes 20000 characters).

**The meter stream** (`hx_meters.cc`). A WebSocket on its own loopback port and thread, so a slow MCP call never
holds it up; the port is free-chosen at start (`HYPNOMIX_METERS_PORT` fixes it; `HYPNOMIX_METERS=off` turns the
stream off). Connect to `/meters?token=T` with the token from `meters_stream_info`; it is refused with a wrong
token, a browser `Origin` that is not loopback (like MCP), or any other path, and plain HTTP on that port is a 404.
The token is never sent anywhere but in the MCP reply, so a web page cannot learn it (MCP refuses other origins); the
hypnomix app relays the stream to its page on its own origin with its own page token.

- **Cost on the audio thread**: a copy. Each route's PeakMeter hands its buffers to an `ARDOUR::HxMeterTap`
  (`libs/ardour/hx_meter_tap.cc`): a lookup in a small lock-free table and two lock-free ring buffers (first two
  channels; mono is written to both). No locks, no allocation; with no stream it is one atomic load per meter. A full
  ring (the analysis fell behind by ~2.7 s) drops the period and counts it (`droppedFrames`).
- **Measuring** happens on the stream's analysis thread, in 50 ms blocks, with the Hypnomix Probe's own core
  (`ARDOUR::DSP::HypnomixMeter`: BS.1770 K-weighting, sample peak, RMS, L*R, an estimated true peak from three
  fractional-delay phases, 8 bands of the mid split at 60 120 250 500 2k 4k 8k Hz).
- **Messages** (JSON text). `hello` first (`rateHz`, `blockMs`, the windows, `bandNames`, `bandEdgesHz`), then a
  `layout` whenever routes or devices change (each route's `id`, `name`, `master`, `order`, `meterPoint`, and its
  Hypnomix devices with their reading outputs: `{pluginIndex, name, outputs:[{index, label, lower, upper}]}`; the
  Probe's raw sums are left out), then `meters` frames at 20 Hz:
  `{seq, timeMs, sample, rolling, speed, exporting, sampleRate, master:{...}, routes:[{...}], stats:{dropped, cpuPercent}}`
  where each route is `{id, name, channels, peakDb:[l,r]` (since the last frame)`, rmsDb:[l,r]` (300 ms)`,
  momentaryLufs` (400 ms)`, shortTermLufs` (3 s)`, integratedLufs` (gated, since the transport last started)`,
  truePeakDb, maxTruePeakDb, correlation` (400 ms; `null` in silence)`, bandsDb:[8]` (400 ms)`, devices?}`, values
  in dB with two decimals, `null` for silence. `devices` carries a Hypnomix device's output values by parameter index
  (`{pluginIndex, name, values:{"12": -14.2, ...}}`, the same index as `plugin_get_description`) when they changed,
  and once a second regardless. Values are at the route's meter point (post-fader by default), not pre-fader like the
  Probe. A route whose meter does not run (inactive) reads silence.
- **Commands** from a client: `{"rate": N}` (1-20 frames a second for that client) and `{"reset": true}` (integrated
  loudness and max true peak start again). A client that cannot keep up misses frames; it never delays the others.
- Test: `hypnomix/tests/meters_test.py` (known tones, rates, playhead, Probe readings, refusals, CPU, bounce, card).

## Hypnomix cues (Session view clips) and A/B playlists

Ardour's cue slots (the Cue page: a TriggerBox with 16 slots on every track) as Live's Session view. Separate
block in `mcp_http_server.cc` (`dispatch_hypnomix_cue_tool_call`). Test: `hypnomix/tests/cues_test.py`.

| tool | what it does | undo |
|---|---|---|
| `cue_list {track_id?, all_slots?}` | per track: `slots` (filled ones, or all) with `name`, `regionId`, `state` (`stopped`, `waiting_to_start`, `running`, `waiting_for_retrigger`, `waiting_to_switch`, `waiting_to_stop`, `stopping`), `playing`, `activelyPlaying`, `queued` (true while waiting to start/retrigger or queued behind another clip), `queuedStop`, `launchStyle`, `legato`, `quantize`, `followAction`/`followAction2`/`followProbability`/`followCount`, `useFollowLength`/`followLength`, `gainDb`, `stretchable`, `tempo`, `estimatedTempo`, `beats`/`lengthSamples`/`lengthSeconds` (for both Audio and MIDI clips), and while playing `positionFraction`/`position`/`positionSamples`/`positionSeconds`/`remainingSeconds`; per track: `playingSlot`, `playingState`, `queuedSlot`, `queuedStop`, `leftArrangement`, `cueOverridesDisk`, `sessionDiffersFromArrangement`, `cueVisible`; top-level: `sample`, `rolling`, `globalQuantize`, `leftArrangement`, `sessionDiffersFromArrangement`, `cueRecording`, `arrangementRecording`, `writeRegions`, `writeMarkers` | read only |
| `cue_record_arm {track_id, slot, bars?, start_transport?}` | arm a Session cue slot for recording from the track's input (refused if the track is record-enabled for the Arrangement or already recording); recording starts after a two-bar count-in from the slot's quantization point (armed at bar 1, it records from bar 3); `bars` sets capture length in bars (`0` records until `cue_record_stop` or transport stop) | not in undo |
| `cue_record_stop {track_id, slot?, stop_transport?, wait?}` | disarm a cue slot (or all slots on the track) and stop cue slot recording; `stop_transport` stops playback immediately to finalize; `wait` waits for the captured clip to load | not in undo |
| `session_set_cue_record {enabled, write_regions?, write_markers?, flush?}` | enable or disable Session-to-Arrangement recording; while enabled (or while global `transport_set_record_enable` is active) and rolling, every clip/scene launch and stop writes trimmed region copies onto each track's active Arrangement playlist (and extends the session range when recording past the song end), plus optional timeline cue markers (`write_markers`, default `true`); flushed in one undo step on stop or when disabled with `flush:true` | one undo step on flush |
| `cue_capture_to_arrangement {track_id, slot, at_sample, length_samples?, clip_offset_samples?, target_track_id?}` | copy a cue slot's clip onto the track's (or `target_track_id`'s) active Arrangement playlist as a region at `at_sample`, optionally trimmed to `length_samples` from `clip_offset_samples` | one undo step |
| `cue_set_clip {track_id, slot, region_id \| file \| clear:true, ...settings}` | a copy of an Arrangement region, or an audio file (imported into the session), into the slot; waits until the engine has loaded it and swapped it in (up to 60 s), then applies the settings; shows the track on the Cue page (`show:false` not) | no (as a drag into a slot) |
| `cue_set_props {track_id, slot, launch_style?, legato?, quantize?, follow_action?, jump_targets?, follow_action2?, follow_probability?, follow_count?, follow_length_bars?, gain_db?, stretchable?, tempo?, beats?, cue_isolated?, name?}` | slot settings; `launch_style` is `oneshot` (default), `trigger`/`retrigger`, `gate`, `toggle`, `repeat`; `legato` preserves the previous clip's play position across track clips; `quantize` is `global`, `none`, `8bars`, `4bars`, `2bars`, `bar` (default), `half`, `beat`, `eighth`, `sixteenth`, `thirtysecond`; `follow_action` `again` (loop, default), `next`, `prev`, `first`, `last`, `stop`, `jump`, `none` | no |
| `cue_launch {track_id, slot, velocity?, wait?}` | a mouse-down/click on the slot: starts on its quantization (or Global Quantization when `quantize:"global"`); rolls the transport if stopped; `wait:false` returns immediately without waiting for the RT cycle | n/a |
| `cue_unbang {track_id, slot, wait?}` | mouse-up/release on a slot: stops `gate` clips immediately and stops `repeat` clips at the next quantization boundary (ignored by `oneshot`/`trigger`/`retrigger`/`toggle`) | n/a |
| `cue_set_global_quantize {quantize}` | sets Global Launch Quantization (`none`, `8bars`, `4bars`, `2bars`, `bar` default, `half`, `beat`, `eighth`, `sixteenth`, `thirtysecond`), used by clips with `quantize:"global"` and by `cue_stop` (alias: `session_set_global_quantize`) | n/a |
| `cue_stop {track_id?, now?}` | stops the track's clip (or every clip) at its quantization, or at once | n/a |
| `cue_back_to_arrangement {track_id?}` | return all tracks (or `track_id`) from Session precedence back to the Arrangement without stopping transport; stops active/queued clips on those tracks and clears `leftArrangement`/`cueOverridesDisk`/`sessionDiffersFromArrangement` (alias: `session_back_to_arrangement`) | n/a |
| `scene_launch {scene}` | every track's slot in that row starts on its quantization (an empty slot stops that track; `cue_isolated` slots ignore it); rolls the transport | n/a |
| `ab_list {track_id?}` | each track's playlists: the active one and the others (`{id, name, regions, active}`), e.g. the `B <finding>` copies of a hypnomix A/B session | read only |
| `ab_use_playlist {track_id, playlist_id \| playlist_name}` | the track plays that playlist (only its own); seamless while playing | no (as the editor's playlist button) |

Notes: unlaunched clips in cue slots leave the track's Arrangement playlist playing (Live parity via `Route::_cue_overrides_disk`). Once a Session clip takes over a track, `Route::_left_arrangement` latches true so the track stays off the Arrangement even after the clip stops until `cue_back_to_arrangement` (or clearing the last cue slot). Like dragging a clip in or out, `cue_set_clip` is not an undo step. `cue_launch`, `cue_stop` and `scene_launch` are refused with `-32003` while an export
runs. A launch while stopped starts the transport from where it is: bars are counted from the session's start, so the
first clip starts at once only on a bar line. Slot settings apply via lock-free `ui_state` immediately with no sleep, and `cue_launch` waits only for the audio cycle to consume the bang (or 0 ms with `wait:false`).
An empty plain playlist that no track plays is not saved (as in Ardour; an empty take is): switch to it before saving, or give it a region.
`cue_set_clip` answers only when the clip is in the slot, and the MCP server handles one request at a time, so other
calls wait meanwhile; a file no audio (or MIDI) reader opens is refused at once (`-32602`) instead of after the 60 s wait.
`transport_stop` answers only once the transport has stopped, so a `cue_list` or `transport_get_state` right after
reads it stopped, and a `cue_launch` right after starts the clip; a stopped transport is not restarted by `cue_stop` or
a launch that was queued before the stop.

## Hypnomix MIDI inputs and the per-note (MPE) monitor

Plan steps B1 and B2 of the MPE work (`hypnomix/MPE.md`). Separate block in `mcp_http_server.cc`
(`dispatch_hxm_tool_call`). Test: `hypnomix/tests/mpe_input_test.py`.

| tool | what it does | undo |
|---|---|---|
| `midi_ports_list {direction?}` | MIDI ports outside the session (controllers, other apps' virtual sources, the virtual keyboard, the Dummy's `midi_capture`/`midi_playback` ports): `name` (the full name the other tools take), `prettyName`, `hardwareName`, `direction` (`input`: data comes into HypnoMix, the default; `output`; or `all`), `physical`, `virtualKeyboard`, `controlOnly`, `flags {music, control, selection, virtual, mpe}`, and `tracks` connected to it | read only |
| `midi_port_set_flags {port, music?, control?, selection?, mpe?}` | sets (`true`) or clears (`false`) each flag given; `music` and `control` exclude each other. Kept in the user's `port_metadata` file (per backend), not in the session | no: `previous` holds the flags before |
| `midi_track_connect_input {track_id, port, exclusive?}` | connects the track's first MIDI input to the port (`exclusive`: drops its other connections first); saved with the session | no (connections are not undo steps in Ardour): `previous` lists the connections before |
| `midi_track_disconnect_input {track_id, port?}` | from one port, or from all | no: `previous` as above |
| `midi_monitor_get {track_id, since?, max_events?, all_channels?, reset?}` | the first call attaches a tap to the track's first MIDI input port and returns an empty state; then per channel: `role` in the zone, `activeNotes`, `bend {raw, semitones, range, rangeSource, seen}`, `pressure`, `slide` (CC 74), `lastRpn`, `counts`, `eventsPerSecond`, `flags {expressionAfterNoteOn, noteOnsWithInitialValues, bendOffCentreAtNoteOff, staleBendAtNoteOn, channelReuse, notesNotTracked}`; the zone from an MPE Configuration Message if one was seen; `recent` decoded events (`index`, engine sample `time`, `ms` since the first, `bytes`, `type`, ...) newer than `since` (a `since` beyond the event count, after a reset, reads from 0; `since` above 2^53 is refused); `nextSince`, `missed` | read only |
| `midi_monitor_stop {track_id?}` | detaches the tap from one track or all | n/a (nothing in the session changes) |

Notes:

- Flags: new MIDI tracks auto-connect their input (Ardour's `input-auto-connect`, physical) to the first port that is
  flagged `music` or has no flags at all; a `control` port is skipped. `mpe` is a HypnoMix flag
  (`MidiPortMPE`, 0x10, in `port_metadata` as `MidiPortMPE`) that nothing acts on yet: the track MPE mode (step B3)
  does not read it (set the track's zone with `track_set_mpe`). Auto-connect asks for `music`, so a port flagged
  `mpe` alone is not auto-connected: set `music` with it, or connect the track with `midi_track_connect_input`.
- The tap sits in `MidiPort::get_midi_buffer` (`libs/ardour/ardour/midi_input_tap.h`): it sees what the track
  receives, after the backend's same-timestamp sort and before the track's channel filter. The process thread writes a
  fixed 4096-event ring and a per-channel state guarded by a sequence counter: no allocation and no lock there. It is
  attached and detached under the engine's process lock, so it is never freed while a cycle runs.
- Bend in semitones uses RPN 0 when the monitor saw one on that channel, else 48 on member channels and 2 on the global
  channel (lower zone unless an upper-zone configuration message arrived); `rangeSource` says which. As MPE has it, an
  RPN 0 on one member channel sets the range of every member of its zone: a member channel uses the newer of its own
  RPN 0 and the last one seen on another member of the same zone (`rangeSource` "rpn0 (zone)"). The monitor does not
  read the track's MPE setting (`track_get_mpe`); it reports what arrived.
- `expressionAfterNoteOn` counts bend, pressure or CC 74 events that arrive at the same sample as a note-on on their
  channel but after it: the controller sent them as the note's initial values, before the note-on. Since the
  same-timestamp sort was fixed (MPE plan B4(c), `port_engine_shared.cc`) it should stay 0 for input that comes
  through a backend; a non-zero count is a regression worth reporting.
- The engine's `--midi "8 in, 8 out, Loopback"` option (Dummy backend) gives 8 MIDI loopback port pairs for tests:
  what a track sends to `system:midi_playback_dummy_N` arrives one cycle later on `system:midi_capture_dummy_N`.

## Hypnomix: track MPE mode

A MIDI track's MPE (MIDI Polyphonic Expression, MMA/AMEI RP-053) mode, saved in the session (`<MPE>` under the
route). Engine side in `ardour/mpe.h` (`MPEConfig`, `MidiTrackMpeCommand`) and `MidiTrack::set_mpe`; tools in their
own block in `mcp_http_server.cc` (`dispatch_hx_mpe_tool_call`). Test: `hypnomix/tests/mpe_track_test.py`; see
`hypnomix/MPE.md`.

| tool | what it does | undo |
|---|---|---|
| `track_get_mpe {track_id}` | `on`, `zone` (`off`, `lower`: global channel 1, members 2 up; `upper`: global 16, members 15 down), `members`, `memberBendRange`, `globalBendRange` (semitones), `globalChannel`, `memberChannels` (1..16), `playbackChannelMode`/`captureChannelMode` (`all`, `filter`, `force`), `recordedSetupFiltered`, `setupsSent` (bursts sent since the session opened), `instrument` (`{name, type, supportsMpe, hint}` for the first instrument plug-in, or null; `supportsMpe` is an Audio Unit's own answer to `kAudioUnitProperty_SupportsMPE`, null for other formats or when it does not answer) | read only |
| `track_set_mpe {track_id, zone, members?, member_bend_range?, global_bend_range?, clear_channel_filter?, resend?}` | turns MPE on (`lower`/`upper`) or `off`; fields not given keep the track's values (defaults 15 members, 48 and 2 semitones); a track with a channel filter or force mode is refused unless `clear_channel_filter` (both modes go back to all channels); `resend` sends the setup again when nothing changes. Answers with the `track_get_mpe` fields plus `changed`, `channelModesCleared`, `setupQueued`, `undoable` | yes: one undo step (`session_undo`), which also puts cleared channel modes back |

While MPE is on:

- the channel filter and force modes are refused (`set_playback_channel_mode`/`set_capture_channel_mode` log a
  warning and change nothing; a session that has both is loaded with the modes cleared);
- every source the track captures, and every MIDI region `midi_region_add_*` / `midi_note_import_json_to_new_region_*`
  creates on it, gets Discrete interpolation for bend, channel pressure and CC 74 on all 16 channels (and per-note
  pressure lists it holds), so a held value plays back as recorded with no ramp. Existing clips are not changed
  (plan step A2 does that);
- the engine sends the instrument the setup through its immediate-event path, as one burst in one cycle: reset all
  controllers (CC 121) on the global channel, the MPE Configuration Message (RPN 6), then RPN 0 on the global channel
  and every member channel (CC 101 0, CC 100 0, CC 6 range, CC 38 0), in that order. It is sent on the change, at
  session start (after the restored controllers), after a plug-in is added, removed or replaced, on transport start
  and after every locate. On a locate the engine's own controller replay goes first and skips the setup controllers;
  the controllers it replayed are sent once more after the burst (the burst's reset would otherwise clear them).
  Turning MPE off, or moving to the other zone, sends a Configuration Message with 0 members for the old zone;
- recorded setup messages (CC 6, 38, 96 to 101 and 121, every channel) are kept out of playback by the track's
  playback filter; the clip keeps them (nothing is deleted). This also hides recorded NRPN data from the instrument.

The setup goes to the track's first MIDI buffer before its plug-ins, so with no instrument it leaves on the track's MIDI
output. The track's own recording never captures it (the disk writer skips immediate events). Undo does not turn
Discrete sources back to Linear.

## Hypnomix automation

LIVE_GAPS.md #13. Own block in `mcp_http_server.cc` (`dispatch_hx_auto_tool_call`). Test:
`hypnomix/tests/automation_test.py`.

A control is named by a string `automation_list` gives: `gain` (the fader; `fader` works too), `trim`, `pan_azimuth`
(`pan`), `pan_width` (`width`, stereo panners only), `mute`, `send:<processorId>` (each send's level) and
`plugin:<processorId>:<parameterIndex>` (each plug-in input parameter; the index is the one `plugin_get_description`
and `plugin_set_parameter` use). Values are in the control's natural unit: dB for the fader, trim and sends (null is
silence), -1 (left) .. 1 (right) for pan, -1 .. 1 for width (1 = full stereo), 0 or 1 for mute, and the plug-in's own
value for a plug-in parameter. Times are seconds from the session start.

| tool | what it does | undo |
|---|---|---|
| `automation_list {track_id, only_automated?}` | every automatable control with `state` (`manual`, `play`, `write`, `touch`, `latch`), `points`, `interpolation` (`fader` = along the fader's travel, as the engine plays gain and sends; `logarithmic` for trim; `linear`, `discrete`), `min`/`max`/`normal`/`current`; for sends the target, for plug-ins `processorId`, `pluginIndex`, `parameterIndex`, `controlId`, `parameterName`. Also `isBus`, `memberOf` (the route group it is in), `busOfGroup` (when it is a group's bus: the group and its member tracks) and `feeders` (the routes that feed it directly: `via: "output"` when a route's output is wired to its input, `via: "send"` for an aux send to it or an external send wired to its input; every send counts, pre- or post-fader, switched off too; a send wired only to a plug-in's sidechain input is a key, not a feeder) | read only |
| `automation_get {track_id, control, start?, end?}` | the points (`pointList` of `{time, value}`), state, interpolation, and `steepest` (the steepest move as it plays) | read only |
| `automation_write {track_id, control, points, mode?, curve?, state?, start?, end?, guard?, force?}` | `mode` `replace-range` (default: the points from `start` to `end`, default the first to the last given point, are replaced; with `guard` (default true) the old line's value is kept as a point at both edges, so what lies outside plays as before) or `replace-all`. `curve` `s_curve` puts points between each pair so every move is a cosine S (one per 50 ms, 8 to 64 a move), `linear` (default) leaves the engine's interpolation between the given points. `state` (default `play`, or `keep`) is set in the same step | yes: one undo step (a `MementoCommand` on the AutomationList, as the editor uses) holding the points and the state |
| `automation_clear {track_id, control, start?, end?}` | removes all points, or those from `start` to `end`; the state stays | yes: one undo step |
| `automation_set_state {track_id, control, state}` | sets the state (`manual`, `play`, `write`, `touch`, `latch`); `previous` in the reply. In `write`, `touch` and `latch` modes, control moves made over MCP while rolling (fader, pan, mute, sends, plug-in parameters) are recorded via the engine's automation watch and touch path, and thinned on transport stop | no (as in the editor): set it back with the same tool |

The slope check: on the fader, trim and sends a write is refused when any segment it touches moves faster than
7 dB/s as it plays (each segment sampled 32 times along the list's own interpolation; silence counts as -90 dB;
two values at one time, or a discrete list, is a jump and always too steep). The error names the segment (times and
values), its rate and the shortest time that move needs. `force: true` writes it anyway and the reply says
`forced`. Every write reports `steepest`. A cosine S peaks at pi/2 times its average slope, so 20 dB as an S needs at
least 4.5 s. Plug-in parameters, pan and mute have no limit. The engine does not know what a track holds: rules like
"no gain automation on a bus that holds non-vocal tracks" belong to the caller, which can read `isBus`,
`busOfGroup.members` and `feeders` from `automation_list`.

## Hypnomix tempo map

LIVE_GAPS.md #15. Own block in `mcp_http_server.cc` (`dispatch_hx_tempo_tool_call`). Test:
`hypnomix/tests/tempo_test.py`.

| tool | what it does | undo |
|---|---|---|
| `tempo_get_map {}` | `tempos`: every tempo point with `time` (s), `sample`, `bbt {bar, beat, ticks}`, `quarters`, `bpm`, `bpmEnd` (what a ramp reaches at the next point; = `bpm` when constant), `ramped`, `noteType`, `quarterBpm`, `continuing`, `bbtMarker`; `meters` (`divisionsPerBar`, `noteValue`); `bbtMarkers` (`name`, `bpm`) | read only |
| `tempo_set_points {points, mode?, start?, end?, start_bar?, end_bar?}` | each point `{bar, beat?}` or `{time}` (seconds, read on the map as it was before the call and moved to the nearest beat), `bpm` (20-400, counting `note_type` notes, default 4 = quarters), optional `bpm_end` (a ramp, linear in tempo over the beats up to the next tempo point; the last point cannot ramp). `replace-range` (default) removes the tempo points from `start`..`end` (seconds) or `start_bar`..`end_bar` (default the first to the last given point) and adds the given ones; `replace-all` removes every tempo point and needs one at bar 1. BBT markers stay. Regions that follow the tempo (`region_set_follow_tempo`) are re-placed and re-stretched; the reply lists them in `followRegions:[{regionId, positionSamples, lengthSamples, outOfRange}]` | yes: one undo step (`TempoMap::write_copy` / `update` or `abort_update`, and a `Temporal::TempoCommand` with the map before and after, as the editor does) |
| `tempo_set_meter {bar, divisions_per_bar, note_value?}` or `{bar, remove: true}` | a meter from a bar line (`divisions_per_bar` 1–99, `note_value` in `{1, 2, 4, 8, 16}`, default 4), or removes a meter change (not the first) | yes: one undo step |
| `region_consolidate {track_id, start, end, mode?, name?}` | consolidates regions in `[start, end]` (samples, or `start_bar`/`end_bar` + optional `*_beat`/`*_tick`, or `start_bbt`/`end_bbt`) into one region. `render` (default) bounces without track plug-ins (preserving clip gain/fades, gaps as silence, and audio outside `[start, end]`, with no new fade at the range edges); on MIDI it merges the notes heard in the range (a note is cut at its region's or the range's end; notes trimmed off a region's start and muted regions are left out). `combine` (audio only; MIDI `combine` is treated as `render`) combines all whole touched regions into a compound region at the earliest touched region's position | yes: one undo step |
| `region_unconsolidate {region_id}` | unconsolidates an audio compound region back into its original regions (refuses plain or MIDI regions) | yes: one undo step |
| `midi_virtual_note {note, velocity?, on, channel?}` | sends a note-on/off into the virtual keyboard MIDI port (connected to the routed MIDI tracks, record-armed ones by default). A note left on is turned off when the connection that sent it closes: use one keep-alive connection | not a session edit: no undo step |
| `midi_virtual_panic {}` | note-off for every held note, then CC 123 (All Notes Off) on all 16 channels | not a session edit |
| `midi_virtual_route {track_id}` | connects the virtual keyboard port to the record-armed MIDI tracks (`"armed"`, default: checked on every note-on; a track it connected is dropped once disarmed and no note is held) or to one MIDI track and disconnects it from the others | not a session edit |
| `midi_map_learn_start {target, port?, timeout_ms?}` | starts MIDI learn for a track control, send, plug-in parameter, or transport action (enables Generic MIDI surface) | session dirty (no engine undo) |
| `midi_map_learn_cancel {}` | cancels any active MIDI learn | — |
| `midi_map_list {}` | lists all MIDI mappings (target, port, channel, CC/note, min, max, mode) and learn status | — |
| `midi_map_set {id, min?, max?, mode?}` | sets min/max range (0..1) and absolute/relative mode on a MIDI mapping | session dirty (no engine undo) |
| `midi_map_remove {id}` | removes one MIDI mapping | session dirty (no engine undo) |
| `midi_map_clear {confirm: true}` | removes all learned MIDI mappings (a loaded controller binding map stays) | session dirty (no engine undo) |
| `transport_get_record_mode {}` | returns the session's recording mode (`layered`, `non_layered`, `sound_on_sound`) | — |
| `transport_set_record_mode {mode}` | sets the session's recording mode (saved in session). Loop recording (detected per-capture via `CaptureInfo::looped` / `loop_offset`) splits passes into separate take playlists on audio and MIDI tracks, trimmed to the loop range; a partial final pass shorter than half the loop is dropped; the newest full take becomes active (a later loop recording adds new takes after the earlier ones) and one undo removes both the comp regions and take playlists | session dirty |
| `transport_set_punch {punchIn?, punchOut?}` | enables or disables auto punch-in and/or punch-out recording (`punchIn`/`punchOut` also appear in `transport_get_state`) | session dirty |

Audio regions keep their time when the tempo changes; MIDI and music-time regions follow the bars. Stretching audio to
follow the map is LIVE_GAPS #2.

## Track freeze (Hypnomix)

Freeze and unfreeze audio tracks over MCP (`LIVE_GAPS` #23):

| tool | what it does | undo |
|---|---|---|
| `track_freeze_state {track_id}` | read-only: returns `state` (`no`, `frozen`, `unfrozen`), `frozen`, `freezing`, `progress` (while freezing), and when frozen: `playlist` (frozen playlist name), `originalPlaylist`, and `processorsFrozen` (`[{id, name}]`) | read only |
| `track_freeze {track_id, wait_ms?}` | freezes an audio track by rendering it (session start to end) through its plug-ins into a frozen playlist and deactivating those plug-ins; on a track with a send, insert or sidechain it stops at the first one (`stoppedAtSend`); refuses buses, master, MIDI tracks, already-frozen tracks, empty tracks, or while recording. Waits up to `wait_ms` (default 30000) and returns `"Freeze still running (poll track_freeze_state)"` if still rendering | no (not an undo step; use `track_unfreeze` to restore) |
| `track_unfreeze {track_id}` | restores the original playlist and reactivates the frozen plug-ins; refuses tracks that are not frozen or while recording | no (not an undo step) |

## Hypnomix click and count-in

| Tool | What it does | Persistence |
|---|---|---|
| `transport_set_click {enabled?, gain_db?, record_only?, emphasis?}` | Configures the HypnoMix metronome click (`gain_db` in `-40..+6` dB). Omitted fields stay unchanged. The click output connects to the first two physical outputs by default. | Engine-wide RC config (`clicking`, `click-gain`, `click-record-only`, `use-click-emphasis`), not saved with the session, so it never marks a clean session unsaved (engine 0.5.0: turning the click on used to, which made a freshly opened, unchanged session report `dirty: true` once the app restored its click); the headless engine does not write its RC file on session save, so the app should send these again after opening a session. The click gain processor and click IO routing are written to the user config's `session_port.rc` on session save (not the session file). |
| `transport_set_count_in {bars}` | Sets recording count-in length (`0`, `1`, `2`, or `4` bars; `0` disables count-in). | Saved per session (`count-in`, `count-in-bars`). |

`transport_get_state` also includes `clickEnabled`, `clickGainDb`, `clickRecordOnly`, `clickEmphasis`, and `countInBars` alongside its existing fields.

## Hypnomix time

Gap survey section 3 (Delete time / Insert time). Own block in `mcp_http_server.cc` (`dispatch_hx_time_tool_call`). Test:
`hypnomix/tests/ripple_time_test.py`.

| tool | what it does | undo |
|---|---|---|
| `session_insert_time {at_sample \| at_bar, length_samples \| length_bars, tracks?, move_markers?, move_tempo?, move_automation?, split?}` | inserts time at the given sample or bar, optionally splitting intersected regions (`split`, default `true`), shifting regions, automation (`move_automation`, default `true`), unlocked markers/ranges (`move_markers`, default `true`), and the tempo map (`move_tempo`, default `true`); `tracks` limits region and automation shifts to a subset of track IDs or names (default all). Locked markers and regions stay put | yes: one undo step (including tempo map) |
| `session_delete_time {start \| start_sample \| start_bar, end \| end_sample \| end_bar, tracks?, move_markers?, move_tempo?, move_automation?, split?}` | removes the time range and closes the gap across regions, automation, unlocked markers/ranges, and the tempo map; same options as `session_insert_time`. Locked markers and regions stay put | yes: one undo step (including tempo map) |

## Hypnomix MIDI CC

Own block in `mcp_http_server.cc` (`dispatch_hx_midi_cc_tool_call`). Test: `hypnomix/tests/midi_cc_test.py`.

Natural units: `cc`, `pressure` (channel pressure), and `poly_pressure` use `0..127`; `bend` (pitch bend) uses
`-8192..8191` (center `0`, stored internally as `0..16383` with center `8192`). Beats are region-relative. `poly_pressure`
has no note number: the engine keys it by channel only, so it is written as note 0.

| tool | what it does | undo |
|---|---|---|
| `midi_cc_list {region_id, channels?, controllers?, include_bend?, include_pressure?, start_beats?, end_beats?}` | lists non-empty controller curves in the region's `MidiModel` (`channel`, `kind`: `cc`/`bend`/`pressure`/`poly_pressure`, `controller` for `cc`, `interpolation`: `discrete`/`linear`, `points: [{beat, value}]`) | read only |
| `midi_cc_write {region_id, channel, kind, controller?, points, mode?, start_beats?, end_beats?, discrete?}` | writes points (`replace-range` default keeps points outside `start_beats..end_beats`; `replace-all` replaces the whole list). Optional `discrete` sets interpolation (`true` = Discrete, `false` = Linear); omit to preserve existing interpolation (e.g. MPE Discrete lists). Leaves other channels untouched | yes: one undo step (`MidiAutomationListBinder` + `MementoCommand<AutomationList>`) |
| `midi_cc_clear {region_id, channel, kind, controller?, start_beats?, end_beats?}` | clears all points or points within `start_beats..end_beats` on that controller list | yes: one undo step |

## Hypnomix devices: EQ cuts, glue controls, saturator

No new tools: these plug-ins are driven with `plugin_list_available`, `plugin_add_by_plugin_id`,
`plugin_get_description` and `plugin_set_parameter_by_index_value` (the `index` from the description), and
`plugin_set_enabled` switches one on or off. See `hypnomix/DEVICES.md`.

- **ACE EQ** (`lv2:urn:ardour:a-eq`): new controls `High Pass`, `High Pass Frequency`, `High Pass Slope`
  (12, 24 or 48 dB/oct), `Low Pass`, `Low Pass Frequency`, `Low Pass Slope`; both bands start off.
- **ACE Compressor** (`lv2:urn:ardour:a-comp`, `lv2:urn:ardour:a-comp#stereo`): `Range` (dB; 60 = off),
  `Auto Release` (0/1), `Mix` (%, 100 = fully compressed). The sidechain controls are unchanged.
- **Hypnomix Saturator** (`lv2:urn:hypnomix:saturator`): `Drive` (dB), `Curve` (0 Soft Sine, 1 Analog Clip,
  2 Hard Clip), `Output` (dB), `Mix` (%), `Enable`; the output `Signal Latency` reads 48 (samples).
- **MIDI effects** (`category: "midi_effect"` in `plugin_list_available`, addable pre-instrument with
  `plugin_add_by_plugin_id` at `position: 0`): **HypnoMix Chord** (`share/scripts/hx_chord.lua`),
  **HypnoMix Scale** (`share/scripts/hx_scale.lua`), and the shipped Lua arpeggiators (`simple_arp.lua`,
  `barlow_arp.lua`, `raptor_arp.lua`).
- **HypnoMix Sampler** (`lv2:urn:hypnomix:sampler`): one-sample instrument (one-shot and classic modes, 8 fixed
  voices). Control ports: `Root Note` (0–127), `Start` (0–1), `End` (0–1), `Loop` (0/1), `Attack` (ms),
  `Release` (ms), `Gain` (dB), `One-Shot` (0/1). Load a sample with the generic plug-in file tools
  (`plugin_get_files`, then `plugin_set_file {id, pluginIndex, property: "urn:hypnomix:sampler:sample", path}`; see
  "Hypnomix: plug-in files" below), or with the older
  `plugin_set_property {id, pluginIndex, propertyUri: "urn:hypnomix:sampler:sample", value: "/path/to/file.wav", valueType: "path"}`
  (`trackId` is accepted as an alias of `id`; dispatched by `dispatch_hx_sampler_tool_call`; decodes on the LV2
  worker thread, never on the audio thread). A property the plug-in does not declare `patch:writable`, an empty
  `value` or a `valueType` other than `path`/`string` is refused with -32602.

The new EQ and compressor controls come after the original ones, so the original controls keep their parameter
indices and sessions saved before load with the new controls at defaults that sound exactly as before.
`hypnomix/tools/hypnomix_devices_mcp.py build` builds the mastering chain with them (Glue: Range 3 dB, Auto
Release; Warmth: the saturator, switched off).

## Hypnomix: plug-in files

Generic tools to list and set an LV2 plug-in's `atom:Path` properties (`patch:writable` and read-only
`patch:readable`) by URI. The HypnoMix Sampler is loaded this way, and the app's drop handoff calls both
`plugin_get_files` and `plugin_set_file`.

| tool | arguments | reply | errors |
|---|---|---|---|
| `plugin_get_files` (`plugin/get_files`) | `{id, pluginIndex, timeoutMs?}` (`timeoutMs` default 500, max 5000) | `{id, pluginIndex, files: [{uri, label, writable, value}]}` (`value` is the reported path or `null`; non-LV2 plug-ins or plug-ins without path properties return `files: []`) | `-32602` invalid/missing route or plug-in |
| `plugin_set_file` (`plugin/set_file`) | `{id, pluginIndex, property, path, timeoutMs?}` (`timeoutMs` default 10000, max 60000) | `{id, pluginIndex, property, path, confirmed: true, value, waitedMs}` | `-32602` invalid route/plug-in, unknown/read-only property (lists available URIs), relative path, path >= `PATH_MAX - 256`, or missing/unreadable file; `-32001` `"plug-in did not confirm the file in <timeoutMs> ms"` |

**Timeouts & confirmation:** `plugin_get_files` sends `patch:Get` (`announce_property_values()`) on the UI loop and
waits up to `timeoutMs` for `PropertyChanged` echoes. `plugin_set_file` validates the file on the service thread,
sends `patch:Set` (`set_property()`) on the UI loop to `PluginInsert::plugin()` (instance 0; when instance 0 echoes
`PropertyChanged`, `PluginInsert::property_changed_externally` forwards `set_property` to any slave instances), and
waits up to `timeoutMs` for a matching path echo (falling back to one `patch:Get` after 200 ms if no echo arrived).

**Audio-thread safety:** `LV2Plugin::handle_property_change` runs on the audio thread and emits
`Plugin::PropertyChanged` there. Both tools connect a `PBD::ScopedConnection` **before** sending `patch:Get` /
`patch:Set`; the slot performs only a lock-free `std::atomic<uint32_t>::fetch_add` (no mutex, no allocation, no
logging, no blocking). The service thread polls the atomic counter with 5 ms sleeps and reads `get_property_value()`
only after an echo is observed, then disconnects before returning.

## Hypnomix MIDI note add + preview

| tool | what it does | undo |
|---|---|---|
| `midi_note_edit {regionId, edits?, add?}` | extends `midi_note_edit` with an optional `add` list (`[{note, velocity?, channel?, startBeats, lengthBeats}]`, camelCase or snake_case) applied in the same `NoteDiffCommand` as `edits`; reply includes `added`, `addedIds`, `addedNoteIds`, and `summary.added` | yes: one undo step (`"edit midi notes"`) |
| `midi_note_preview {track_id, note, velocity, duration_ms?, channel?}` | plays an immediate note-on on the MIDI track's instrument and schedules the matching note-off (`duration_ms` 50..2000, default 250; `channel` 1..16, default 1) | none (does not dirty the session) |

## Bulk MIDI JSON Notes

Use the JSON tools for fast note generation and round-trip editing:

- `midi_note/import_json`: bulk insert or layer many notes in one call.
- `midi_note/get_json`: export region notes in the same JSON shape for reuse or editing.
- Event timing is region-relative:
  - `bar: 1`, `b: 1` = first beat of the region.
  - `bar` is not absolute session bar; it is relative to region start.
- Beat and tick fields:
  - `b` is beat number in the bar and may be fractional. Example: `b: 1.5` is an off-beat 8th note in 4/4.
  - `t` is additional tick offset inside the beat, using `ticks_per_quarter`.
- Note length:
  - `l` is note length in Ardour beats and may be fractional. Example: `l: 0.5` is an 8th note in 4/4.
  - For melodic MIDI, omit `l` to use a default length of 1 beat.
- Repeat bars:
  - Use `{ "bar": 2, "repeat": 1 }` to copy all notes from relative bar 1 into relative bar 2.
  - A repeat item should only include `bar` and `repeat`; do not include note fields on the same item.
- Drum mode behavior:
  - `is_drum_mode` defaults to `false`; omit it for melodic parts, bass lines, chords, and other sustained MIDI.
  - When `is_drum_mode` is omitted, `channel` defaults to `1`.
  - Set `is_drum_mode: true` for drum grooves; note items do not need `l` unless you want a visible duration.
  - When `is_drum_mode: true`, omitted `channel` defaults to `10` with one-based channel numbering.
  - Imported drum hits default to zero-length notes (note-on and note-off at the same timestamp).
- Non-drum mode behavior:
  - Use `l` for sustained notes/chords instead of separate `note_on` and `note_off` events.

## Prompt Cookbook

Use these with your MCP-capable assistant to get started quickly.

## Session and Transport
- "Show transport state and current marker list."
- "Set loop from bar 32 for 8 bars and enable loop."
- "Go to marker Verse 2 and start playback."
- "Arm global record, then go to start."

## Track Setup
- "Create tracks for a live band: lead vocal, two backing vocals, two guitars, bass, stereo drums, stereo keys."
- "Pan backing vocals left/right and center the lead vocal."
- "Create a bus called Vocal verb and route sends from lead and backing vocals to it."

## Plugin Tasks
- "List available EQ plugins and add one to Rose."
- "Disable the compressor plugin on Rose."
- "Move EQ to post-fader on Rose."
- "Add a 24 dB/oct low cut at 30 Hz with ACE EQ on Bass."
- "Set the glue compressor's Range to 3 dB and switch Auto Release on."
- "Put Hypnomix Saturator on the master, Soft Sine, 3 dB of drive, 50 % mix."
- "Set send level from Frank to Vocal verb to -12 dB."

## Marker and Arrangement Tasks
- "Add marker Frank at bar 7 beat 3.5."
- "Rename marker Frank to Verse Lead-In."
- "Add arrangement section Solo 2 at bar 40."
- "Set punch range from bar 34 for 4 bars and hide it."

## Region and MIDI Tasks
- "Create a MIDI region on MCP MIDI Test from bar 3 for 2 bars."
- "Insert a C major up/down scale using 8th notes with velocity around 80."
- "Add 4 bars of steady drum groove in the existing drum MIDI region."
- "In bar 4, add solid quarter-note chords in the key of F on each beat."
- "Transpose dot-prefixed chord markers from G to A."
- "Move region Test Part A by 2.5 beats later on the same track."
- "Copy this region four times every two bars."

## Client Configuration

Client config formats change over time. Use these as quick examples and adjust to your CLI version.

## Codex CLI

Add from terminal:

```bash
codex mcp add ardour_http --url http://127.0.0.1:4820/mcp
```

File example (equivalent): `~/.codex/config.toml`

```toml
[mcp_servers.ardour_http]
url = "http://127.0.0.1:4820/mcp"
```

## Gemini CLI

Add from terminal:

```bash
gemini mcp add ardour-http http://127.0.0.1:4820/mcp --type http
```

Project file example (equivalent):

```json
{
  "mcpServers": {
    "ardour-http": {
      "url": "http://127.0.0.1:4820/mcp",
      "type": "http"
    }
  }
}
```

## Claude Desktop

In Claude Desktop, open `Settings > Developer` and add:

```json
{
  "mcpServers": {
    "ardour-http": {
      "command": "npx",
      "args": [
        "mcp-remote@latest",
        "http://127.0.0.1:4820/mcp"
      ]
    }
  }
}
```

## Ollama (local)

See https://docs.ollama.com/linux to install ollama

```bash
ollama serve

ollama pull qwen2.5:7b
python -m venv mcp-bridge
source  mcp-bridge/bin/activate
pip install --upgrade ollmcp
ollmcp -u http://localhost:4820/mcp
```

## Copilot CLI

Copilot CLI currently uses an interactive flow.

In Copilot CLI:

1. Run:

```text
/mcp add
```

2. Fill the form with:

- name: `ardour-http`
- URL: `http://127.0.0.1:4820/mcp`
- HTTP transport (not SSE)

## Hypnomix scenes

- `scene/list` (`scene_list`): returns all 16 cue scenes (`index` 0..15), each with its display `name` (the custom name if set, otherwise `"Scene N"` matching the Session view's default label), `customName` (`null` when default), and timeline cue marker positions (`cueMarkerSamples`, `cueMarkerSeconds`, `cueMarkers`) if any cue markers point to that scene.
- `scene/rename` (`scene_rename`): sets a scene's custom name (`index` 0..15, non-empty `name`), persisted in session extra XML (`HypnomixScenes`) so save/reopen preserves it, and recorded as one undo step.
- **No per-scene tempo or meter**: the cue/trigger system has no per-scene tempo or meter storage, and launching a cue row (`scene/launch`) never changes the session's tempo map. Per-scene tempo/meter tools are therefore omitted rather than invented.

## Hypnomix macros

Eight normalized (`0..1`) macro knobs per track (`LIVE_GAPS` #18), backed by `MacroBankProcessor`, `MacroControl`, and `MacroBankCommand` (`libs/ardour/ardour/macro_bank.h`). Separate block in `mcp_http_server.cc` (`dispatch_hx_macro_tool_call`). Test: `hypnomix/tests/macros_test.py`.

| tool | what it does | undo |
|---|---|---|
| `macro_list {track_id}` | lists all 8 macros on the track (`index`, `name`, `value`, `automationControl` `macro:<n>`, `automationState`, and `targets[]`) | read only |
| `macro_set {track_id, macro_index, value?, name?}` | sets macro `0..7` normalized value (`0..1`) and/or display name, pushing mapped values to all target plug-in parameters | yes (one step: `MacroBankCommand`) |
| `macro_map {track_id, macro_index, plugin_index, parameter_index \| control_id, min?, max?, curve?, replace?}` | maps a macro to a writable plug-in input parameter with optional `[min, max]` (`min > max` inverts) and `curve` (`linear`, `log`, `exp`); disables the target parameter's own automation while mapped | yes (one step: `MacroBankCommand`; undo also puts back the value and automation state the mapping overwrote) |
| `macro_unmap {track_id, macro_index, mapping_id}` | removes a macro mapping and restores the target's prior automation state | yes (one step: `MacroBankCommand`) |

Each macro is also exposed to `automation_list` / `automation_write` / `automation_set_state` as `macro:<n>` (`0..7`), evaluated RT-safely during playback. Removing a mapped plug-in automatically prunes its mappings.

## Hypnomix racks (serial)

Named serial racks group contiguous plug-ins on a track into one container with a single bypass switch and collapse state, stored in each route's `<HypnomixRacks>` extra XML. Separate block in `mcp_http_server.cc` (`dispatch_hx_racks_tool_call`). Test: `hypnomix/tests/racks_serial_test.py`.

| tool | what it does | undo |
|---|---|---|
| `rack_create {track_id, name, plugin_indices}` | groups contiguous 0-based plug-in indices on `track_id` into a named serial rack; refuses non-contiguous indices or plug-ins already in another rack | no (`rack_delete`) |
| `rack_list {track_id?}` | lists racks on one track or across the session (`rackId`, `name`, `trackId`, `enabled`, `collapsed`, `parallel`, `memberPluginIndices`, `members`); reconciles against live plug-ins after `plugin_reorder` or `plugin_remove` (shrinking or dissolving if members leave) | read only |
| `rack_set {rack_id, name?, enabled?, collapsed?}` | renames the rack, toggles collapsed, or enables/bypasses all member plug-ins together as one undo step (`RackMetaCommand`) | **yes** |
| `rack_delete {rack_id, keep_plugins?, confirm?}` | unwraps the rack (`keep_plugins:true`, default) or deletes the rack and its plug-ins (`keep_plugins:false` requires `confirm:true`) | no |

## Notes for Client Compatibility

- Return payloads include both:
  - `structuredContent` for clients that consume structured MCP output
  - JSON-serialized `content[].text` fallback for text-only clients
- This is intentional for broader interoperability across CLI clients.

## Known Limitations

- Tooling is currently ID-based for most edit operations.
- Selected-region targeting is not implemented yet.
- This surface is experimental and will evolve based on user feedback.

## Hypnomix solo

Solo isolate, solo safe, listen (AFL/PFL through the monitor section), solo mode switching, and clearing all solos:

- `track_set_solo_isolate(track_id, on)`: keep a track or bus audible when another track is soloed.
- `track_set_solo_safe(track_id, on)`: prevent a track or bus from being soloed.
- `track_set_listen(track_id, on)`: toggle AFL/PFL listen on a track or bus (requires the monitor section and solo mode `after_fader` or `pre_fader`; the monitor bus then carries only the listened routes).
- `session_set_solo_mode(mode)`: switch solo mode between `in_place`, `after_fader`, and `pre_fader` (`after_fader`/`pre_fader` require the monitor section).
- `session_clear_solos()`: clear all active solos and listens across the session.
- `session_set_monitor_section(on)`: add or remove the session monitor section.

`track_get_info` also includes `soloIsolate`, `soloSafe`, and `listen`; `session_get_info` includes `soloMode` and `monitorSection`.

## Safety

- For destructive edits (delete, move, normalize, overwrite), test first in duplicate sessions or snapshots.
- Use `session/save` and/or `session/quick_snapshot` before large automated edits.

## HypnoMix VCA faders

- `vca_list` (`vca/list`): list all VCA faders (`id`, `number`, `name`, `gainDb`, `mute`, `solo`, `assignedTrackIds`).
- `vca_create` (`vca/create`): create a VCA fader (`name` optional). Not an undo step in the engine (`undoable: false`).
- `vca_remove` (`vca/remove`): remove a VCA fader (`vca_id`, `confirm: true`), unassigning its tracks. Not an undo step in the engine (`undoable: false`).
- `vca_assign` (`vca/assign`): assign tracks or buses (`vca_id`, `track_ids`) to a VCA fader.
- `vca_unassign` (`vca/unassign`): unassign tracks or buses (`vca_id`, `track_ids`) from a VCA fader.
- `vca_set_gain_db` (`vca/set_gain_db`): set a VCA fader's gain in dB (`vca_id`, `db`; values `<= -192` set silence).
- `vca_set_mute` (`vca/set_mute`): set a VCA fader's mute state (`vca_id`, `on`).
- `vca_set_solo` (`vca/set_solo`): set a VCA fader's solo state (`vca_id`, `on`).

`vca_assign` and `vca_unassign` are not undo steps either. Unassigning a track (or removing its VCA) keeps the VCA's gain on the track's own fader, so a track under a VCA at -6 dB stays at -6 dB afterwards, as in the mixer.

VCA gain controls are not listed in `automation_list`: that tool addresses controls by track id, and a VCA is not a track. `vca_list` reports `assignedTrackIds` so callers can see which tracks each VCA controls.

## Control Truth (Hypnomix)

- `plugin/set_enabled` uses `PluginInsert::enable(bool)` so plug-ins with an Enable/bypass port switch in sync with the editor, and reads back `enabled` from the same state.
- `track/set_fader`, `track/set_pan`, `track/set_mute`, and `track/set_send_level` return a JSON-RPC error (`-32010`) only when the target control is in `play` mode. In `touch` mode while the transport is rolling, the setters start a touch, set the value, and release the touch after about 400 ms without further writes (or when the transport stops), so the move is recorded as automation. In `latch` mode while rolling, Ardour's `AutomationControl::set_value` starts a touch on the first write and holds it until the transport stops, so the move and the value after it are recorded. In `write` mode while rolling every value is recorded. In `manual` and `off` (or with the transport stopped) the setters only set the value.
- `track/get_info` (plus `track/get_fader` and send payloads) reports `{automation, has_events}` for gain, trim, pan, mute, send levels, and any plug-in parameters that have an automation lane.

## HypnoMix Stems Export

- `stems_export`: exports multiple tracks or buses as WAV stems in one batch job (`export_status` reports per-stem progress and peak/true-peak/LUFS analysis).
- Supported `tap` values: `dry` (before plug-ins and fader), `pre_fader` (after plug-ins, before fader), `post_fader` (track output ports), and `via_master` (solos each route through the master bus with optional `include_master_chain`, restoring solo states afterward).
- Supports `folder`, `name_pattern` (`{name}`, `{index}`, `{tap}`), `bit_depth` (`16`/`24`/`32`), `sample_rate` (SRC), `dither`, `tail_seconds`, `range` (`start_samples`/`end_samples`), and `wait_ms`. Refuses to overwrite existing files and refuses while the transport is rolling.
- A MIDI track with no instrument has no audio to export: it is left out, listed in the job's `skipped` (`[{trackName, reason}]`, in the answer and in `export_status`), and the other tracks export (engine 0.5.0; before, the whole job was refused). A job whose every track is left out is refused, naming them.
- Stems are WAV. The app encodes FLAC or MP3 stems from them with ffmpeg.

## Region Effects (Clip FX)

HypnoMix Studio exposes per-region audio plug-in effects over MCP (saved with the session; add, remove, and enable/bypass are undoable via `session_undo`):

- `region_fx_list` (`{region_id}`): returns `{regionId, regionName, fx: [{index, name, plugin_id, enabled}]}`.
- `region_fx_add` (`{region_id, plugin_id, position?}`): adds a plug-in to the audio region using the same `plugin_id` forms as `plugin_add_by_plugin_id`.
- `region_fx_remove` (`{region_id, index}`): removes the region effect at `index`.
- `region_fx_set_enabled` (`{region_id, index, enabled}`): enables or bypasses the region effect at `index`.
- `region_fx_get_description` (`{region_id, index}`): returns the same `{plugin, parameters}` descriptor shape as `plugin_get_description`.
- `region_fx_set_parameter` (`{region_id, index, control, value}`): sets a parameter by control ID and raw value (matching `plugin_set_parameter_by_control_value`).
- `region_get_info` also includes `fx_count` (number of effects on the region).

## Hypnomix Region Extras

- `region/rename` (`region_id`, `name`): renames a region in one undo step.
- `region/consolidate` (`track_id`, `start_sample`, `end_sample`, optional `name`): bounces the track's regions intersecting `[start_sample, end_sample)` into one new region on the same track in one undo step, keeping the original audio files so undo restores them. Refuses an empty range.
- `track/set_delay` (`track_id`, `ms`): sets a track's playback delay offset in milliseconds (`-1000` to `1000` ms; positive plays later, negative plays earlier; persisted with the session and reported as `delayMs` in `track/get_info`).

## Region Edits (Hypnomix)

- `region_reverse` (`region/reverse`): replaces an audio region with a reversed copy in one undo step, leaving the original audio file untouched.
- `region_slip` (`region/slip`): shifts the audio inside an audio region by `delta_samples` without moving the region or changing its length (one undo step), refusing moves past either end of the source. Slip is refused on a warped region (`region_get_warp` / `region_set_warp`) for now; clear the warp map first before slipping.

## Engine 0.6.0 Live 12 Parity Tools

- **Tier 0 & Envelope Parity:** `session_insert_time` accepts `start_samples` as an alias for `at_sample`; `session_delete_time` accepts `start_samples`/`end_samples`; `track_set_delay` accepts `delay_ms` and applies delay on buses/groups too; `region_set_envelope` supports up to `4.0` linear (`+12 dB`).
- **Control Surfaces:** `surface_list`, `surface_set_active` (`name`, `active`, optional `config`), `surface_set_ports` (`name`, optional `input_port`/`output_port`).
- **Clip Pitch, 6 Live Warp Modes & Transients:** `region_set_pitch` (`region_id`, `semitones` `-48..+48`, `cents` `-50..+50`, `mode`, `formants`), `region_set_warp` (supports `beats`, `tones`, `texture`, `repitch`, `complex`, `complex_pro`, plus `semitones`, `cents`, `formants`, `preserve`, `transient_envelope`, `transient_loop`, and remaps region gain envelopes automatically), `region_detect_transients` (aubio/energy-flux onset detection returning seconds and beats).
- **16 Macros, Variations & Randomize:** `MacroBankProcessor` expanded to 16 macros (`0..15`), plus `macro_variation_list`, `macro_variation_save`, `macro_variation_recall`, `macro_variation_delete`, and `macro_randomize`.
- **Real-Time Audio-Thread Modulators:** `mod_list`, `mod_add`, `mod_set`, `mod_remove`, `mod_map`, `mod_unmap` — lock-free audio-thread `lfo`, `env_follower` (real track audio RMS/peak), and `shaper` (2–16 breakpoint MSEG) with same-track and cross-track modulation.
- **Parallel Racks:** `rack_create` (`parallel: true`), `rack_add_chain`, `rack_remove_chain`, `rack_set_chain` (`gain_db`, `pan`, `mute`, `solo`, `chain_lo`/`hi`, `fade_lo`/`hi`, `key_lo`/`hi`, `vel_lo`/`hi`), `rack_set_chain_selector` (`selector` `0..127`), `rack_save_preset`, `rack_load_preset`.
- **Mixing, Routing, Export, Freeze & Flatten:** `session_export_mix` & `stems_export` support `sample_rate`, `dither`, `mono`, `realtime`, and `normalize`; `track_set_pan_mode` (`stereo_balance`/`split_stereo`, `pan_l`, `pan_r`) & `track_set_pan_width`; `session_set_crossfader` (`position`, `curve`: `constant_power`/`linear`/`transition`/`cut`) & `track_set_crossfade_assign` (`none`/`A`/`B`); send Pre/Post toggle preserves send automation; `group_create` supports MIDI tracks and nested subgroup buses; `plugin_set_sidechain` supports `tap: "pre_fx"`; `track_freeze`/`track_unfreeze` work on MIDI tracks; `track_flatten` bounces audio/MIDI tracks in place and strips insert FX; `session_set_reduced_latency_monitoring`.
- **MIDI & Session View:** `comp_range` works on MIDI tracks; `midi_note_list`/`midi_note_edit` persist and evaluate per-note `probability` (`0..1`) and `vel_range` (`-127..+127`); `session_set_record_quantize`; 64 Session View scenes/slots; `cue_set_props` supports `follow_length_beats`, `follow_length_sixteenths`, `semitones`, `cents`, `loop_start`, `loop_end`; `scene_set_tempo` & `scene_set_follow_action`; Ableton Link persistence, multi-tempo sync, and audio-thread phase snapshot; `transport_set_click` supports `output_ports`, `sound` (`classic`/`wood`/`digital`), and `subdivision` (`1/4`/`1/8`/`1/16`).

