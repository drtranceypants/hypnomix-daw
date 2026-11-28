# Remote Control and Timecode Sync in the HypnoMix Studio Engine

This document audits what the headless engine (`hypnomix-engine`, `hypnomix/engine/hypnomix_engine.cc`) can already do for **remote control surfaces** and **timecode / clock sync**, what still requires the old desktop screens, what is missing, and the smallest set of MCP tools needed to expose these controls on the HypnoMix Studio Setup page.

A draft user-facing wiki article (**Remote control and timecode**) is included at the end of this file.

---

## How the Headless Engine Handles Surfaces and Sync

When `hypnomix-engine` starts (`hypnomix/engine/hypnomix_engine.cc:789-886`):

1. `ARDOUR::init()` (`hypnomix/engine/hypnomix_engine.cc:789`) discovers all built control protocol modules (`libs/ardour/globals.cc:738`) and loads global `<ControlProtocols>` state from the user's `config` file (`libs/ardour/globals.cc:825`).
2. Constructing `Session` (`hypnomix/engine/hypnomix_engine.cc:842,844`) loads session-specific `<ControlProtocols>` state (`libs/ardour/session_state.cc:2754`) and calls `ControlProtocolManager::set_session(this)` (`libs/ardour/session_state.cc:342`), which activates every surface marked `active="1"` in global or session config (`libs/ardour/control_protocol_manager.cc:165-169`). RC config `auto-enable-surfaces` (default `true`, `libs/ardour/ardour/rc_configuration_vars.inc.h:95`) also turns on, with no config entry, any surface whose descriptor has a MIDI port probe as soon as its ports appear (`libs/ardour/session.cc:953-961`, `libs/ardour/control_protocol_manager.cc:643-686`).
3. `hypnomix-engine` then explicitly (re)activates `MCP HTTP Server (Experimental)` on `--port` (default `4820`) and, unless `--no-websockets` is passed, `WebSockets Server (Experimental)` on port `3818` (`hypnomix/engine/hypnomix_engine.cc:92-93,875-886`).
4. `TransportMasterManager` is initialized and driven inside `AudioEngine::process_callback()` before `Session::process()` (`libs/ardour/transport_master_manager.cc:83-87,100-196`), with no dependency on GTK. LTC output (`LTC-Out`), MTC output, MMC input/output, and MIDI Clock output are all registered and processed in `Session` (`libs/ardour/session.cc:981`, `libs/ardour/session_ltc.cc:165-190`, `libs/ardour/session_midi.cc:99-733`).
5. **Current MCP surface (`libs/surfaces/mcp_http/tools_json.inc`, 152 tools at `3a091272ac`; the task note said 188):** There are **no** MCP tools for listing/toggling control surfaces, configuring OSC/MCU/Generic MIDI/the USB pad controller, or reading/setting sync and timecode options (`external-sync`, `timecode-format`, `send-ltc`, `send-mtc`, `send-mmc`, `send-midi-clock`, `mmc-control`, or `TransportMasterManager` source selection). MIDI port listing and flag configuration exist (`midi_ports_list`, `midi_port_set_flags`, `midi_track_connect_input`, `midi_track_disconnect_input`).

---

## 1. Feature Matrix

### 1.1 Remote Control Surfaces

| Feature | Status in HypnoMix Studio (headless) | How it is turned on today | Evidence (`file:line`) |
|---|---|---|---|
| **MCP HTTP Server** (app / Assistant control) | **Works now** (always started by `hypnomix-engine`) | Started automatically on `--port` (default `4820`, loopback `127.0.0.1`) | `hypnomix/engine/hypnomix_engine.cc:92,395,876-878`; `libs/surfaces/mcp_http/interface.cc:48-60` |
| **WebSockets Server** (browser / remote UI) | **Works now** (started unless `--no-websockets`) | Enabled by default on port `3818`, loopback `127.0.0.1` only (no authentication, so it never listens on the network); disable with `--no-websockets`. `hypnomix/engine/README.md:87` still says "all interfaces", which is out of date | `hypnomix/engine/hypnomix_engine.cc:93,396,879-886`; `libs/surfaces/websockets/interface.cc:50-62`; `libs/surfaces/websockets/server.cc:102-104`; `libs/surfaces/websockets/server.h:40` |
| **OSC** (Open Sound Control) | **Works now** (headless engine supports it, no Setup UI/MCP toggle yet) | Add `<Protocol name="Open Sound Control (OSC)" active="1"/>` under `<ControlProtocols>` in user `config` (or session XML); port via RC config `osc-port` (default `3819`); extra options (`remote-port`, `banksize`, `feedback`, `gainmode`, etc.) on the `<Protocol>` node. Listens on all network interfaces with no authentication (`lo_server_new`), so anyone on the same network can drive it | `libs/surfaces/osc/osc.cc:194`; `libs/surfaces/osc/interface.cc:28-59`; `libs/surfaces/osc/osc.cc:6177-6216`; `libs/ardour/ardour/rc_configuration_vars.inc.h:112`; `libs/ardour/control_protocol_manager.cc:165-169` |
| **Mackie Control (MCU / HUI / ipMIDI)** | **Works now** (headless engine supports it; port wiring & device profile need config XML or old screens) | Add `<Protocol name="Mackie" active="1" config="..."/>` under `<ControlProtocols>` in user `config` or session XML; MIDI port connections saved in `<Port>` child nodes or wired via MIDI ports; `ipmidi` supported | `libs/surfaces/mackie/interface.cc:38-84`; `libs/surfaces/mackie/mackie_control_protocol.cc:138-139,782-921`; `libs/surfaces/wscript:19,76` |
| **Generic MIDI** (fixed `.map` bindings) | **Works now** (headless engine supports it; the map to load is named in the `config` attribute, or in `binding`) | Add `<Protocol name="Generic MIDI" active="1" config="<map name>"/>` under `<ControlProtocols>` in user `config` or session XML; loads `.map` files from system/user `midi_maps` directories | `libs/surfaces/generic_midi/interface.cc:28-74`; `libs/surfaces/generic_midi/generic_midi_control_protocol.cc:190-210,335` |
| **Generic MIDI Learn** (interactive Ctrl+middle-click learn) | **Works only with the old engine screens** | Engine listens to `Controllable::StartLearning` / `StopLearning`, which are emitted by the old GTK control widgets; no MCP tool triggers learn mode | `libs/surfaces/generic_midi/generic_midi_control_protocol.cc:132-133,411-487` |
| **USB pad controller surface** (USB display + pads/encoders, 2nd generation) | **Works now** (conditional on `HAVE_USB` / `libusb-1.0` at build time; no Setup UI/MCP toggle yet) | Built when `HAVE_USB` is defined; detected by its MIDI port names (the USB-ID hotplug match is commented out in the descriptor); with `auto-enable-surfaces` on (default) it turns itself on when its ports appear, or enable it via an `active="1"` `<Protocol>` entry for the surface in `config` (name as listed by `ControlProtocolManager`). The USB ID pair (`0x2982` / `0x1967`) is used to open the display | `libs/surfaces/wscript:34-35,84-85`; `libs/surfaces/push2/interface.cc:64-87`; `libs/surfaces/push2/push2.cc:79-80,100-135`; `libs/ardour/control_protocol_manager.cc:643-686` |
| **USB pad controller, 3rd generation** | **Missing** | Not implemented in `libs/surfaces/push2/` (only the one USB ID pair and the 2nd-generation MIDI port names are matched) | `libs/surfaces/push2/push2.cc:79-80,110-135` |

### 1.2 Timecode and Clock Sync

| Feature | Status in HypnoMix Studio (headless) | How it is turned on today | Evidence (`file:line`) |
|---|---|---|---|
| **Timecode frame rate & offsets** (23.976, 24, 25, 29.97, 30, drop/non-drop) | **Works now** (config/session XML only; no MCP tool) | Session config keys: `timecode-format` (default `timecode_30`), `timecode-offset`, `timecode-offset-negative`, `slave-timecode-offset`, `timecode-generator-offset` | `libs/ardour/ardour/session_configuration_vars.inc.h:48,61-64` |
| **LTC send** (Linear Timecode audio output) | **Works now** (config XML + audio port routing; no MCP tool) | RC config `send-ltc` (`true`), `ltc-send-continuously` (`true`), `ltc-output-volume` (default `0.125893`); routes out of audio port `LTC-Out` | `libs/ardour/ardour/rc_configuration_vars.inc.h:88-90`; `libs/ardour/session.cc:981-1000`; `libs/ardour/session_ltc.cc:165-190` |
| **LTC receive / chase** (external sync to LTC) | **Works now** (config/session XML + audio port routing; no MCP tool) | Session config `external-sync` (`true`); select `LTC` master in `<TransportMasters>` (`SyncSource::LTC`); connect audio input to the LTC transport master's input port | `libs/ardour/ardour/session_configuration_vars.inc.h:59`; `libs/ardour/transport_master_manager.cc:86,127,190-196,550-585` |
| **MTC send** (MIDI Timecode output) | **Works now** (config XML + MIDI port routing; no MCP tool) | RC config `send-mtc` (`true`); routes out of `mtc_output_port` | `libs/ardour/ardour/rc_configuration_vars.inc.h:67`; `libs/ardour/session_midi.cc:414,437,498,600,731-733`; `libs/ardour/session_process.cc:482,492` |
| **MTC receive / chase** (external sync to MTC) | **Works now** (config/session XML + MIDI port routing; no MCP tool) | Session config `external-sync` (`true`), RC config `mtc-qf-speed-tolerance` (default `5`), `timecode-sync-frame-rate` (`true`); select `MTC` master in `<TransportMasters>` (`SyncSource::MTC`) | `libs/ardour/ardour/session_configuration_vars.inc.h:59`; `libs/ardour/ardour/rc_configuration_vars.inc.h:86-87`; `libs/ardour/transport_master_manager.cc:85,127,190-196` |
| **MMC receive** (MIDI Machine Control transport commands) | **Works now** (enabled by default in RC config; needs MIDI port wired to `mmc_input_port`) | RC config `mmc-control` (default `true`), `mmc-receive-device-id` (default `0x7f` = all), `mmc-fast-wind-op` | `libs/ardour/ardour/rc_configuration_vars.inc.h:71,73,184`; `libs/ardour/session_midi.cc:99-393,695-697` |
| **MMC send** (MIDI Machine Control output) | **Works now** (config XML + MIDI port routing; no MCP tool) | RC config `send-mmc` (`true`), `mmc-send-device-id` (default `0`); routes out of `mmc_output_port` | `libs/ardour/ardour/rc_configuration_vars.inc.h:68,74`; `libs/ardour/session_midi.cc:689-691` |
| **MIDI Clock send** (24 PPQN beat clock output) | **Works now** (config XML + MIDI port routing; no MCP tool) | RC config `send-midi-clock` (`true`); routes out of `midi_clock_output_port` | `libs/ardour/ardour/rc_configuration_vars.inc.h:69`; `libs/ardour/session_midi.cc:725-727` |
| **MIDI Clock receive / chase** (external sync to MIDI Clock) | **Works now** (config/session XML + MIDI port routing; no MCP tool) | Session config `external-sync` (`true`), RC config `midi-clock-sets-tempo` (default `true`), `midi-clock-resolution` (default `1.0` BPM); select `MIDI Clock` master in `<TransportMasters>` (`SyncSource::MIDIClock`) | `libs/ardour/ardour/session_configuration_vars.inc.h:59`; `libs/ardour/ardour/rc_configuration_vars.inc.h:61,70`; `libs/ardour/transport_master_manager.cc:87,127,190-196` |
| **Sync loss / chase behavior** | **Works now** (config XML only; no MCP tool) | RC config `transport-masters-just-roll-when-sync-lost` (`false`), `locate-while-waiting-for-sync` (`false`) | `libs/ardour/ardour/rc_configuration_vars.inc.h:60,185` |

---

## 2. Smallest MCP Tools Needed for the Setup Page (Ranked)

Ranked by user value on the Setup page divided by implementation size. None of these are built yet.

### 1. `surface_list`
List all discovered control surfaces, their active state, and key settings so the Setup page can render a simple on/off list.
- **Inputs:** `{}` (none)
- **Outputs:** `{ surfaces: [{ name, id, active, available, config, options }] }`
  - `options` includes protocol-specific fields when relevant (e.g., OSC `port`, `remotePort`, `feedback`; Mackie `deviceName`; Generic MIDI `map`).

### 2. `surface_set_active`
Turn a control surface on or off (and optionally set its device/port config) via `ControlProtocolManager::activate()` / `deactivate()`.
- **Inputs:** `{ name: string, active: boolean, config?: string, options?: object }`
  - Refuses to deactivate `MCP HTTP Server (Experimental)` so the app cannot lock itself out.
  - The Setup page should warn before turning on OSC, which listens on the network with no password.
- **Outputs:** `{ name, active, options }`

### 3. `sync_get_config`
Read all timecode and clock sync settings and live lock status so Setup can show the current state.
- **Inputs:** `{}` (none)
- **Outputs:**
  ```json
  {
    "externalSync": false,
    "syncSource": "MTC | LTC | MIDI Clock | Engine",
    "syncLocked": false,
    "timecodeFormat": "24 | 25 | 29.97df | 30 | ...",
    "sendLtc": false,
    "ltcSendContinuously": true,
    "sendMtc": false,
    "sendMmc": false,
    "mmcControl": true,
    "sendMidiClock": false,
    "midiClockSetsTempo": true
  }
  ```

### 4. `sync_set_config`
Update one or more timecode / clock sync settings on `SessionConfiguration`, `RCConfiguration`, and `TransportMasterManager::set_current()`.
- **Inputs:** Partial object with any subset of the writable fields from `sync_get_config` (`externalSync`, `syncSource`, `timecodeFormat`, `sendLtc`, `ltcSendContinuously`, `sendMtc`, `sendMmc`, `mmcControl`, `sendMidiClock`, `midiClockSetsTempo`).
- **Outputs:** The updated full sync config object (same shape as `sync_get_config`).

### 5. `sync_ports_list` / `sync_port_connect`
List and connect the dedicated sync ports (`LTC-Out`, `MTC`, `MMC`, `MIDI Clock` input/output ports) to hardware audio/MIDI ports, reusing the same pattern as `midi_ports_list` and `midi_track_connect_input`.
- **Inputs (`sync_ports_list`):** `{}`
- **Outputs (`sync_ports_list`):** `{ ports: [{ role, name, type, direction, connectedTo: [string] }] }`
- **Inputs (`sync_port_connect`):** `{ role: "ltc_out" | "ltc_in" | "mtc_out" | "mtc_in" | "mmc_in" | "mmc_out" | "midi_clock_out" | "midi_clock_in", targetPort: string, connect: boolean }`
- **Outputs (`sync_port_connect`):** `{ role, connectedTo: [string] }`

---

## 3. Draft Wiki Article

> **Note for wiki integration:** The section below is ready to be moved into the HypnoMix Studio app wiki as `Remote control and timecode`.

---

# Remote control and timecode

HypnoMix Studio's audio engine supports hardware control surfaces, network remote control, and external timecode or clock sync.

## Remote control surfaces

You can drive transport, faders, mutes, solos, and pans from external hardware or tablet apps:

- **OSC (Open Sound Control):** Listen for UDP messages from phone/tablet controllers or custom scripts. Default receive port is `3819`. OSC has no password: anyone on the same network can control your session while it is on, so only turn it on when you trust everyone on that network.
- **MCU-compatible control surfaces:** Motorized fader banks and transport controllers that speak the standard 8-channel control protocol (over USB MIDI or ipMIDI).
- **Generic MIDI controllers:** Bind knobs, faders, and buttons from any standard MIDI controller using a MIDI map file.
- **USB pad/encoder controllers:** Supported controllers turn on by themselves when you plug them in.
- **WebSockets remote:** Browser-based control on port `3818`, on this computer only (disabled when running with `--no-websockets`).

### Turning a control surface on today

Setup page switches for control surfaces are planned. Until they arrive, surfaces are enabled in your engine configuration file under `<ControlProtocols>` (for example, setting `active="1"` on the OSC, MCU, or Generic MIDI protocol entry) and are loaded automatically the next time HypnoMix Studio opens a session.

## Timecode and clock sync

HypnoMix Studio can either **send** timing to external gear or **chase** an external clock:

- **LTC (Linear Timecode):** Audio-rate timecode sent out of the dedicated `LTC-Out` audio port, or received on an audio input to chase video/broadcast gear.
- **MTC (MIDI Timecode):** Timecode over MIDI for syncing with external sequencers, lighting desks, or another recorder.
- **MMC (MIDI Machine Control):** Remote Play, Stop, Record, and Locate commands over MIDI. Receiving MMC is enabled by default once a MIDI input is routed to the MMC input port; sending MMC can be turned on in config.
- **MIDI Clock:** 24-PPQN beat clock over MIDI to keep drum machines, synths, and arpeggiators locked to your session tempo (send or chase, with optional tempo following).
- **Timecode frame rate:** Sessions support standard film, broadcast, and drop-frame rates (23.976, 24, 25, 29.97, and 30 fps) plus custom start offsets.

### Turning sync on today

Setup page switches for timecode and clock sync are planned. Until they arrive:

1. **Choose your frame rate** in the session's `timecode-format` setting (default is 30 fps).
2. **To send sync**, enable `send-ltc`, `send-mtc`, `send-mmc`, or `send-midi-clock` in the engine config and route the corresponding output port (`LTC-Out`, MTC out, MMC out, or MIDI Clock out) to your audio or MIDI interface.
3. **To chase external sync**, enable `external-sync` in the session config, select `LTC`, `MTC`, or `MIDI Clock` as the active sync source, and route your incoming audio or MIDI port to that sync input.
