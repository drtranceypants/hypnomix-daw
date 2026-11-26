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
- `meters/get` (Hypnomix)
- `meters/stream_info` (Hypnomix: the meter stream's WebSocket)
- `track/bounce` (Hypnomix)

## Sends and Routing
- `track/add_send`
- `track/set_send_level`
- `track/set_send_position`
- `track/remove_send`

## Plugins
- `plugin/list_available`
- `plugin/add`
- `plugin/remove`
- `plugin/reorder`
- `plugin/set_position`
- `plugin/get_description`
- `plugin/set_enabled`
- `plugin/set_parameter`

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
- `region/resize`
- `region/split`
- `region/set_gain`
- `region/normalize`
- `region/get_peaks`, `region/set_fades`, `region/set_envelope`, `region/mute`, `region/remove` (Hypnomix)
- `region/get_warp`, `region/set_warp`, `region/clear_warp` (Hypnomix warp maps)

## MIDI Regions and Notes
- `midi_region/add`
- `midi_note/add`
- `midi_note/list`
- `midi_note/edit`
- `midi_note/get_json`
- `midi_note/import_json`

## Hypnomix tools (web UI and Assistant)

Added in the Hypnomix fork for a full web UI and the app's Assistant. Arguments use snake_case
(`region_id`, `track_id`, ...); the camelCase spellings (`regionId`, `trackId`) are accepted too. Every tool
returns `structuredContent` (mirrored as JSON text) or a JSON-RPC error; none throws.

| tool | what it does | undo |
|---|---|---|
| `session_import_audio {paths, mode?, track_id?, position_samples?, names?}` | copies (and sample-rate converts) audio files into the session's sound folder like the editor's Import; one new track per file by default, or `mode:"to_track"` lines them up on an existing audio track | playlist edits are one undo step; new tracks stay |
| `region_get_peaks {region_id, width_px \| samples_per_pixel, channel?, start_samples?, length_samples?}` | min/max pairs (linear, region gain applied, no fades/envelope) from the peak files, per channel, at most 40000 pairs per call over all channels (larger HTTP responses get cut off); error `-32002` = peak file still building (retry) | read only |
| `meters_get {route_ids?, ensure_rms?}` | per-route and master `peakDb` (with falloff), `maxPeakDb` (held), `rmsDb` when the route's meter type computes RMS, at the route's meter point; dBFS, `null` = silence | read only |
| `region_set_fades {region_id, fade_in_samples?, fade_out_samples?, shape? \| shape_in? shape_out?}` | fade lengths (0 = off) and shapes `linear fast slow constant_power symmetric` | yes |
| `region_set_envelope {region_id, points:[[t_samples, gain], ...]}` | replaces the gain envelope (t from the region start, gain linear 0..2); `[]` resets it | yes |
| `region_get_warp {region_id}` | the region's warp map: `anchors:[{source_time, timeline_time, source_sample, timeline_sample}]`, `warped`, `playingSources` and `originalSources` (`{id, name, path}`) | read only |
| `region_set_warp {region_id, anchors:[{source_time, timeline_time}]}` | Live's warp markers: each anchor plays the ORIGINAL audio's `source_time` at session `timeline_time` (seconds; or `source_sample`/`timeline_sample`). Rendered from the original take into `audiofiles/warped/`; the region is replaced by one that plays the render (**new region id**, returned with `previousRegionId`). `[]` removes the map | one step ("warp region") |
| `region_clear_warp {region_id}` | the region plays its original audio again, sample for sample (new region id) | one step ("clear region warp") |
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
  RubberBand alone is not enough: measured on the Hollow vocal, its keyframe map re-synthesises every sample,
  moved or not (`hypnomix/tests/warp/setmapping_check.py`). Limits: speed 0.25x..4x per segment; the original
  must be at the session rate; a render is a full-length copy of the original (the same length, so start/length
  stay valid); renders are never deleted automatically. The map is saved in the region's XML
  (`<WarpMap original-sources="..."><Anchor natural="..." source="..."/>`, both in original-source frames), so
  it survives save/load, undo, moves, trims, splits and copies. Test: `hypnomix/tests/warp/warp_test.py`.
- Smoke test against a running instance with a throwaway session: `hypnomix/tests/mcp_tools_smoke.sh`.

## Hypnomix: the meter stream, track bounce and the song card

| tool | what it does | undo |
|---|---|---|
| `meters_stream_info {}` | where the meter stream is: `url` (`ws://127.0.0.1:PORT/meters?token=T`), `port`, `token`, `rateHz`, and its cost (`cpuPercent` of one core, `tickMs` per frame, `routesMeasured`, `droppedFrames`, `clients`) | read only |
| `track_bounce {track_id, path, start_samples?, end_samples?, bit_depth?, wait_ms?}` | one track or bus through its own chain to a WAV: its output ports (after its plug-ins, fader and pan; not its sends, not the master), like the export dialog's stem export with processing. Offline, shares `export_status` and the one-export-at-a-time rule with `session_export_mix`; the reply adds `trackId`, `trackName`, `muted` (a muted track bounces silent), `silencedBySolo` (another track is soloed, so this one bounces silent too), and the export analysis (`integratedLufs` is `null` for a range of only a few seconds, as with `session_export_mix`). Default range: the session range; a range longer than 2 hours is refused | n/a |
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

## Notes for Client Compatibility

- Return payloads include both:
  - `structuredContent` for clients that consume structured MCP output
  - JSON-serialized `content[].text` fallback for text-only clients
- This is intentional for broader interoperability across CLI clients.

## Known Limitations

- Tooling is currently ID-based for most edit operations.
- Selected-region targeting is not implemented yet.
- This surface is experimental and will evolve based on user feedback.

## Safety

- For destructive edits (delete, move, normalize, overwrite), test first in duplicate sessions or snapshots.
- Use `session/save` and/or `session/quick_snapshot` before large automated edits.
