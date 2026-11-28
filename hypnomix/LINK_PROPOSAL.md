# Proposal: Ableton Link and MIDI Clock Sync for HypnoMix Studio

> **Status:** Research proposal only (no downloads, no code changes).
> **Target:** macOS engine (`libardour` + `mcp_http`).

## 1. What Ableton Link Needs

- **Library & Licence:** Ableton Link (`ableton/link` on GitHub) is a C++11 header-only library (with Asio standalone headers bundled in its `modules/asio-standalone` submodule) dual-licensed under **GPLv2+** and a commercial proprietary licence *(unverified: confirm exact GPLv2+ header text and Asio BSL-1.0 licence in the upstream repo before vendoring)*.
  - **GPL compatibility:** Because HypnoMix Studio's engine is GPLv2+, using Link under GPLv2+ is licence-compatible with no commercial fee, provided we preserve Link's copyright/licence notices and keep our engine source GPLv2+.
- **Build Size & Dependencies:** Header-only C++11 (a few hundred KB of Link headers plus the standalone Asio headers, unverified; tests and examples would be excluded). On macOS it uses standard POSIX/BSD sockets (UDP multicast for peer discovery) and `mach_absolute_time` for its monotonic clock—no extra system frameworks beyond what the engine already links *(unverified: verify exact macOS SDK headers required by the current Link release)*.
- **Threads:** Link spawns its own background network I/O thread (via Asio `io_context`) for peer discovery and timeline/session-state synchronization. It never blocks the audio thread.
- **Audio-Thread Contract:** Each process cycle, the host calls `link.captureAudioSessionState()` (lock-free, realtime-safe) with the audio callback's host output time (`std::chrono::microseconds` from `link.clock().micros()` + output latency), reads:
  - `state.tempo()` (BPM),
  - `state.beatAtTime(hostTime, quantum)` and `state.phaseAtTime(hostTime, quantum)` (beat & bar phase),
  - `state.isPlaying()` (when Start/Stop Sync is enabled).
  To push local tempo or start/stop edits back to peers, the host modifies the captured state and calls `link.commitAudioSessionState(state)` (or `captureAppSessionState()` / `commitAppSessionState()` from the UI/MCP thread).

## 2. Where Link Plugs Into the Engine

The engine already has a clean external-sync abstraction:

- **`libs/ardour/ardour/types.h` (lines 657–668):** `enum SyncSource` currently defines `JACK/Engine`, `MTC`, `MIDIClock`, `LTC`, `WallClock`. We would add `Link` (and `TRS_Link` in `enum TransportRequestSource`, lines 670–675).
- **`libs/ardour/ardour/transport_master.h` (lines 146, 701–776):** `TransportMaster` is the base class, and `MIDIClock_TransportMaster` is the closest template (beat/tempo-based rather than SMPTE timecode-based). We would add a `Link_TransportMaster : public TransportMaster` in `libs/ardour/ardour/transport_master.h` and `libs/ardour/transport_master.cc`, registered in `TransportMasterManager` (`libs/ardour/ardour/transport_master_manager.h`, `libs/ardour/transport_master_manager.cc`).
- **`pre_process(pframes_t nframes, samplepos_t now, std::optional<samplepos_t>)`:** Called once per audio cycle. `Link_TransportMaster` would:
  1. Capture the Link audio session state at `now_micros + output_latency_micros`.
  2. Read Link's BPM and beat/phase for the current bar quantum (`meter.divisions_per_bar()`, typically 4.0).
  3. Compute the target sample position / speed ratio (`SafeTime::update`) to lock the engine's transport to Link's phase without harsh discontinuities.
- **Tempo Map Following:** When Link tempo changes from a peer, post a non-RT update to the UI/session thread to update the session's `Temporal::TempoMap` (or override the single-tempo constant when no tempo ramp is active). Conversely, when the user changes tempo in HypnoMix Studio, commit the new BPM to Link via `commitAppSessionState`.
- **Start/Stop Sync:** Optional toggle (`link_start_stop_sync`, default off like Live). When enabled, Link's `isPlaying()` transitions emit transport play/stop requests via `TransportRequestSource::TRS_Link`, and local play/stop commits `state.setIsPlaying(..., hostTime)`.
- **Quantum & Latency Compensation:**
  - **Quantum:** Derived from the active meter at the playhead (`4.0` for 4/4, `3.0` for 3/4, etc.).
  - **Latency compensation:** Pass `link.clock().micros() + audio_output_latency_us` into `beatAtTime` / `phaseAtTime` so audible downbeats align with other Link peers on the same machine or LAN.

## 3. What Already Works for MIDI Clock (Send & Follow)

### Existing Engine Support
- **MIDI Clock Follow:** `MIDIClock_TransportMaster` (`libs/ardour/ardour/transport_master.h:701`, `libs/ardour/transport_master.cc`) already parses 24 PPQN MIDI Clock (`0xF8`), Start (`0xFA`), Continue (`0xFB`), Stop (`0xFC`), and Song Position Pointer (`0xF2`) through a dedicated MIDI input port, tracking tempo via a DLL (`_bpm`, `_speed`, `_running`).
- **MIDI Clock Send:** `Session::midi_clock_output_port()` (`libs/ardour/session_midi.cc:725`), the `send_midi_clock` config variable (`libs/ardour/ardour/rc_configuration_vars.inc.h`) and the clock ticker (`libs/ardour/ticker.cc`) already exist in `libardour` to emit 24 PPQN clock + Start/Stop/SPP on the MIDI clock output port.

### MCP Tools Needed
Neither MIDI clock send nor transport sync source selection is currently exposed over MCP. We would add:
1. `transport_set_sync_source {source: "internal" | "midi_clock" | "mtc" | "ltc" | "link", enabled?: bool}` and include `syncSource` / `externalSync` in `transport_get_state`.
2. `midi_clock_send {enabled: bool, port?: string}` (toggles `Config->set_send_midi_clock(enabled)` and optionally connects `midi_clock_out` to a target MIDI port).

### 30-Line Test Plan (MIDI Clock & Link)
1. **MIDI Clock Send (Dummy loopback):** Start engine with `--midi "8 in, 8 out, Loopback"`. Enable `midi_clock_send {enabled: true, port: "system:midi_playback_dummy_1"}`. Connect a MIDI track to `system:midi_capture_dummy_1`, set tempo to 120 BPM, play for 1 second, stop. Verify `0xFA` (Start), ~48 `0xF8` clock ticks (24 PPQN × 2 beats), and `0xFC` (Stop) arrived.
2. **MIDI Clock Follow (Dummy loopback):** Switch `transport_set_sync_source {source: "midi_clock", enabled: true}`. Drive 24 PPQN clock ticks at 100 BPM + `0xFA` into `MIDIClock_TransportMaster`'s port via loopback. Verify `transport_get_state` reports rolling, locked, and BPM ≈ 100. Send `0xFC` and verify transport stops.
3. **Refusals & Persistence:** Verify unknown sync source returns a plain refusal; save and reopen session and verify sync source and `midi_clock_send` state round-trip.
4. **Ableton Link (when vendored):** Run two local engine instances (or one engine + a small headless Link peer binary) on loopback. Enable Link on both; change BPM on peer A to 132 BPM and verify peer B's `transport_get_state` updates to 132 BPM within 500 ms. Toggle Start/Stop Sync and verify play/stop propagates.

## 4. Scope, Risks, and Owner Decision Required

| Part | Size | Main Risks |
|---|---|---|
| MIDI Clock MCP tools (`transport_set_sync_source`, `midi_clock_send`) + Dummy loopback test | **S** (~250 lines) | Minimal; uses existing `MIDIClock_TransportMaster` and `Session::midi_clock_output_port`. |
| Vendor Ableton Link + Asio headers into `libs/` and wire into `wscript` | **M** (~300 lines + vendored headers) | C++11/17 header conflicts with Boost/Glibmm on macOS; macOS Local Network permission prompt when multicast sockets open. |
| `Link_TransportMaster` + tempo-map / start-stop / latency sync + MCP tools | **L** (~700–900 lines) | Tempo-map interaction when a session has tempo ramps; phase-lock smoothing without audio glitches; testing two-peer sync deterministically in CI. |

### Question for the Owner Before Any Download
> **Do you approve downloading/vendoring the open-source `ableton/link` (GPLv2+) and its `asio-standalone` (BSL-1.0) headers into the engine repo, and do you want us to implement MIDI Clock MCP tools first (S, zero downloads) before adding Ableton Link (M+L)?**
