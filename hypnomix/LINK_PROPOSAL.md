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

- **`libs/ardour/ardour/types.h` (lines 657–668):** `enum SyncSource` currently defines `JACK/Engine`, `MTC`, `MIDIClock`, `LTC`, `WallClock`. We would add `Link` (and `TRS_Link` in `enum TransportRequestSource`, lines 670–678), plus a `REGISTER_ENUM (Link)` next to the existing `SyncSource` entries in `libs/ardour/enums.cc` (line 467) so sessions and preferences can save the new name.
- **`libs/ardour/ardour/transport_master.h` (lines 146, 701–776):** `TransportMaster` is the base class, and `MIDIClock_TransportMaster` is the closest template (beat/tempo-based rather than SMPTE timecode-based). We would declare a `Link_TransportMaster : public TransportMaster` in `libs/ardour/ardour/transport_master.h` and implement it in its own file (e.g. `libs/ardour/link_transport.cc`), the way each existing master has one (`midi_clock_slave.cc`, `mtc_slave.cc`, `ltc_slave.cc`, `wallclock_transport.cc`). It is created by `TransportMaster::factory (SyncSource, ...)` (`libs/ardour/transport_master.cc:368`) and registered in `TransportMasterManager` (`libs/ardour/ardour/transport_master_manager.h`: `add (SyncSource, name)`, `set_current (SyncSource)`; the built-in masters are added in `libs/ardour/transport_master_manager.cc`, e.g. MIDI Clock at line 87).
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
- **MIDI Clock Follow:** `MIDIClock_TransportMaster` (`libs/ardour/ardour/transport_master.h:701`, implemented in `libs/ardour/midi_clock_slave.cc`; signal hookup at lines 107–111, DLL at line 182) already parses (via the MIDI parser's `timing`/`start`/`contineu`/`stop`/`position` signals) 24 PPQN MIDI Clock (`0xF8`), Start (`0xFA`), Continue (`0xFB`), Stop (`0xFC`), and Song Position Pointer (`0xF2`) through a dedicated MIDI input port, tracking tempo via a DLL (`_bpm`, `_speed`, `_running`). Whether the followed clock also rewrites the tempo map is the `midi_clock_sets_tempo` config variable (`rc_configuration_vars.inc.h:61`, default on).
- **MIDI Clock Send:** `Session::midi_clock_output_port()` (`libs/ardour/session_midi.cc:725`, the `MIDI Clock out` port registered in `libs/ardour/midiport_manager.cc:84`), the `send_midi_clock` config variable (`libs/ardour/ardour/rc_configuration_vars.inc.h:69`, default off) and the clock ticker `MidiClockTicker` (`libs/ardour/ticker.cc`, created in `session_state.cc:272`) already exist in `libardour` to emit 24 PPQN clock + Start/Stop/SPP on the MIDI clock output port.

### MCP Tools Needed
Neither MIDI clock send nor transport sync source selection is currently exposed over MCP. We would add:
1. `transport_set_sync_source {source: "internal" | "midi_clock" | "mtc" | "ltc" | "link", enabled?: bool}` and include `syncSource` / `externalSync` in `transport_get_state`.
2. `midi_clock_send {enabled: bool, port?: string}` (toggles `Config->set_send_midi_clock(enabled)` and optionally connects the `MIDI Clock out` port to a target MIDI port). `send_midi_clock` is an app preference (RC config), not session state, so this tool changes no session and needs no undo step; the tool description must say so.

### Test Plans (about 30 lines in all)
Every test runs on the Dummy backend with `8 in, 8 out, Loopback` MIDI, on its own port, in a new session "Demo" in a scratch folder, and is wired into `hypnomix/tests/run_all.sh` with one line. The Dummy MIDI ports are `system:midi_capture_dummy_1..8` and `system:midi_playback_dummy_1..8` (`libs/backends/dummy/dummy_audiobackend.cc:691`, `717`); in Loopback mode what is played out on playback N comes back on capture N one cycle later.

**A. MIDI clock send (`midi_clock_send`)**
1. Start the engine, create "Demo", `tempo_set_points` to a single 120 BPM tempo.
2. Call `midi_clock_send {enabled: true, port: "system:midi_playback_dummy_1"}`; check the reply says enabled and connected.
3. Add a MIDI track recording from `system:midi_capture_dummy_1` (or read that port with a small capture helper).
4. `transport_play`, wait 1.0 s of engine time, `transport_stop`.
5. Check exactly one `0xFA` (Start) before the first `0xF8`, and one `0xFC` (Stop) after the last.
6. Check 48 ± 2 `0xF8` ticks (24 PPQN × 2 beats) and tick spacing of 20.8 ms ± 1 cycle.
7. Locate to bar 3, play again: check a Song Position Pointer (`0xF2`) of 32 sixteenths and `0xFB` (Continue) as the ticker sends them.
8. `midi_clock_send {enabled: false}`, play 1 s: check no `0xF8` arrives.
9. Refusals: `enabled` missing or not a boolean, and an unknown `port`, each give one plain sentence and change nothing.
10. Check the session undo history is unchanged (the tool edits a preference, not the session).

**B. MIDI clock follow (`transport_set_sync_source`)**
1. In "Demo", connect `system:midi_playback_dummy_2` → the MIDI Clock master's input port (loopback via capture 2).
2. `transport_set_sync_source {source: "midi_clock", enabled: true}`; `transport_get_state` reports `syncSource: "midi_clock"`, `externalSync: true`.
3. From a test helper port, send `0xFA` then 24 PPQN `0xF8` at 100 BPM for 4 s.
4. Check `transport_get_state` reports rolling and locked within 1 s, and BPM 100 ± 0.5.
5. Change the helper to 110 BPM: check BPM follows within 1 s (and the tempo map changes only if `midi_clock_sets_tempo` is on).
6. Send `0xFC`: check the transport stops within 2 cycles.
7. Send SPP 16 sixteenths then `0xFB`: check the playhead resumes at bar 2 beat 1.
8. `transport_set_sync_source {source: "internal"}`: check `externalSync: false` and local play works.
9. Refusals: `source: "smpte"` (unknown), `source: "link"` before Link exists, each a plain sentence; state unchanged.
10. Save, close, reopen "Demo": check the chosen sync source round-trips.

**C. Link (only after the owner approves the download)**
1. Two engine instances on two ports (or one engine plus a headless Link peer helper) on loopback.
2. `transport_set_sync_source {source: "link", enabled: true}` on both; check each sees 1 peer within 2 s.
3. Set 132 BPM on A: check B reports 132 ± 0.1 BPM within 500 ms; set 90 on B, check A follows.
4. Start/Stop Sync off (default): play on A, check B does not start.
5. Start/Stop Sync on: play on A, check B starts and both report the same bar phase (quantum 4) within 2 ms.
6. Change the meter to 3/4: check the quantum becomes 3 and downbeats still line up.
7. Disable Link on B: check A sees 0 peers and keeps its tempo; also run upstream Link's own manual test plan (the repo ships one, unverified) before any release.

## 4. Scope, Risks, and Owner Decision Required

| Part | Size | Main Risks |
|---|---|---|
| MIDI Clock MCP tools (`transport_set_sync_source`, `midi_clock_send`) + Dummy loopback test | **S** (~250 lines) | Minimal; uses existing `MIDIClock_TransportMaster` and `Session::midi_clock_output_port`. |
| Vendor Ableton Link + Asio headers into `libs/` and wire into `wscript` | **M** (~300 lines + vendored headers) | C++11/17 header conflicts with Boost/Glibmm on macOS; macOS Local Network permission prompt when multicast sockets open. |
| `Link_TransportMaster` + tempo-map / start-stop / latency sync + MCP tools | **L** (~700–900 lines) | Tempo-map interaction when a session has tempo ramps; phase-lock smoothing without audio glitches; testing two-peer sync deterministically in CI. |

### Question for the Owner Before Any Download
> **Do you approve downloading/vendoring the open-source `ableton/link` (GPLv2+) and its `asio-standalone` (BSL-1.0) headers into the engine repo, and do you want us to implement MIDI Clock MCP tools first (S, zero downloads) before adding Ableton Link (M+L)?**
