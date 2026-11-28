# Per-note expression into plug-ins: reading map (step B6)

Reading map for step B6 in `hypnomix/MPE.md`. No engine code is changed here. Every `file:line` reference below is verified at engine base `3a091272ac`. Corrections to the earlier task notes: `evoral_to_vst3` ends at `459` (not `461`, a macro line); the dropped channel pressure and bend returns are at `442` and `448` (not `439` and `445`); `add_event` ends at `2320`; the AU MIDI loop is `audio_unit.cc:1501-1516` and the MPE hint `2712-2727`; `vst3_to_midi_buffers` ends at `553`.

The engine already passes 16-channel MPE MIDI cleanly through LV2, Audio Unit, VST2 and Lua DSP instruments. VST3 is the gap: its host drops unmapped channel controllers and sends every note with `noteId = -1`. CLAP is not hosted at all.

## What each format gets today

Built-in formats in `libs/ardour/wscript`: LV2, Audio Unit (`AUDIOUNIT_SUPPORT`, `audio_unit.cc`), VST2 (`vst_plugin.cc` plus `lxvst_plugin.cc`, `mac_vst_plugin.cc`, `windows_vst_plugin.cc`), VST3 (`VST3_SUPPORT`, `wscript:898-899`, `1390-1392`, `libs/ardour/wscript:476-478`), LADSPA and Lua DSP (`luaproc.cc`).

| Format | How MIDI enters (`file:line`) | Per-channel bend, pressure, CC 74 arrive? | Per-note id or per-note value? |
|---|---|---|---|
| **LV2** | Raw MIDI bytes written to the plug-in's atom event buffer via `lv2_evbuf_write` (`libs/ardour/lv2_plugin.cc:3048-3058`). | Yes, all 16 channels verbatim. | No separate note id; per-channel MPE and poly pressure arrive as raw MIDI. |
| **Audio Unit** | Raw channel messages sent via `unit->MIDIEvent` (`libs/ardour/audio_unit.cc:1501-1516`; SysEx is not sent, see the `XXX` comment at `1513`). MPE hint queried via `kAudioUnitProperty_SupportsMPE` (`audio_unit.cc:2714-2727`, `ardour/audio_unit.h:66-67`). | Yes, all 16 channels verbatim. | No separate note id; per-channel MPE and poly pressure arrive as raw MIDI. |
| **VST2** | Raw MIDI events dispatched via `effProcessEvents` (`libs/ardour/vst_plugin.cc:759`). | Yes, all 16 channels verbatim. | No separate note id; per-channel MPE and poly pressure arrive as raw MIDI. |
| **Lua DSP** | Raw MIDI events copied from `MidiBuffer` into the script's MIDI table (`libs/ardour/luaproc.cc:833-845`). | Yes, all 16 channels verbatim. | No separate note id; raw MIDI only (used by the `mpe_track_test.py` tap). |
| **LADSPA** | Audio and control ports only; no MIDI input. | No. | No. |
| **VST3** | `VST3Plugin::connect_and_run` (`libs/ardour/vst3_plugin.cc:714`) loops the MIDI buffer and calls `VST3PI::add_event` (`833`, defined at `2310-2320`), which calls `VST3PI::evoral_to_vst3` (`379-459`). | **Only if mapped.** CC, channel pressure and pitch bend are converted to parameter changes only when `IMidiMapping` maps that bus, channel and controller (`vst3_plugin.cc:2293-2300`, `ardour/vst3_plugin.h:263`); otherwise they are dropped (`return false` at `432`, `442`, `448`). | **No.** Note on (`409-417`), note off (`401-408`) and poly pressure (`418-424`) all set `noteId = -1` and `tuning = 0.f`. No `kNoteExpressionValueEvent` is ever sent. |
| **CLAP** | Not hosted. No CLAP source files, headers, or `wscript` options exist anywhere in the tree. | No. | No. |

## VST3: where per-note data would enter

### Current path (`vst3_plugin.cc`)

- **Input:** `VST3Plugin::connect_and_run` (`libs/ardour/vst3_plugin.cc:714-856`) feeds each `Evoral::Event` to `VST3PI::add_event` (`833`, defined at `2310-2320`), which fills a `Vst::Event` via `VST3PI::evoral_to_vst3` (`379-459`) and appends it to `_input_events`.
  - Note off (`401-408`), note on (`409-417`) and poly pressure (`418-424`) become VST3 events with `noteId = -1` and `tuning = 0.f`.
  - Control change (`425-432`), channel pressure (`437-442`) and pitch bend (`443-448`) are never added to `_input_events`. Each asks `VST3PI::midi_controller` (`2293-2300`) whether the plug-in's `IMidiMapping` maps that `(bus, channel, ctrl)` to a `ParamID`. If so, it calls `set_parameter_by_id`; if not, it returns `false` and drops the message. Per-channel bend, pressure and CC 74 on MPE member channels therefore reach a VST3 instrument only if the instrument explicitly maps all 16 channels via `IMidiMapping`.
  - Program change (`433-436`) calls `set_program` and returns `false`.
  - SysEx (`450-457`) becomes `kDataEvent` (`kMidiSysEx`).
- **Output:** `VST3PI::vst3_to_midi_buffers` (`464-553`; line `461` is the `vst_to_midi` macro) converts `_output_events` back to `MidiBuffer`. `kNoteExpressionValueEvent` (`544`) and `kNoteExpressionTextEvent` (`545`) fall into `/* unsupported, unhandled event */` and are silently dropped.
- **Vendored SDK headers:** already in the tree, no download needed:
  - `libs/vst3/pluginterfaces/vst/ivstnoteexpression.h`: `NoteExpressionTypeIDs` (`37-54`: `kVolumeTypeID`, `kPanTypeID`, `kTuningTypeID`, `kVibratoTypeID`, `kExpressionTypeID`, `kBrightnessTypeID`, `kCustomStart..kCustomEnd`), `NoteExpressionValueEvent` (`85-91`), `NoteExpressionTypeInfo` (`120-138`), and `INoteExpressionController` (`160-177`).
  - `libs/vst3/pluginterfaces/vst/ivstevents.h`: `kNoteExpressionValueEvent = 4` (`136`) and `NoteExpressionValueEvent noteExpressionValue` in `Vst::Event` (`150`).

### Stable `noteId` per sounding note

VST3 note expression targets a single playing note by its `int32 noteId` (`ivstnoteexpression.h:77-80`). Sending `noteId = -1` disables per-note addressing.

- `VST3PI` needs a small fixed-size table (no heap allocation on the process thread) tracking active notes per `(bus, channel, pitch)`, plus a monotonic `int32` counter (starting at `1`, wrapping past `0` and avoiding `-1`).
- On `MIDI_CMD_NOTE_ON` with velocity 0, treat it as a note off (today it is sent as a note on with velocity 0). On a second note on for a `(bus, channel, pitch)` that is still sounding, send a note off for the old id first.
- On `MIDI_CMD_NOTE_ON`, allocate the next `noteId`, store it for `(bus, channel, pitch)` (and as the channel's latest active `noteId` for MPE), and put it in `e.noteOn.noteId`.
- On `MIDI_CMD_NOTE_OFF`, look up the active `noteId` for `(bus, channel, pitch)`, put it in `e.noteOff.noteId`, and clear the slot.
- On `MIDI_CMD_NOTE_PRESSURE`, look up the active `noteId` for `(bus, channel, pitch)` and put it in `e.polyPressure.noteId`.
- On transport stop / all-notes-off (`CC 123`), clear the table so stale ids are never reused.

### Mapping MPE member channels to note expression

When a track has MPE enabled (`ardour/mpe.h`), each member channel carries one sounding note's pitch bend, channel pressure and CC 74 ("slide").

- **Initial values before note-on:** in MPE, initial bend, CC 74 and pressure arrive before the note-on (the MPE rule; B4 keeps that order at one timestamp, (c) for live input). In VST3, `NoteExpressionValueEvent` for a `noteId` must occur *after* its `kNoteOnEvent` (`ivstnoteexpression.h:79`). The host therefore caches each member channel's pending bend, pressure and CC 74, emits `kNoteOnEvent` (with `noteId`, and optionally initial `tuning` in semitones), and immediately appends the initial `kNoteExpressionValueEvent`s at the same `sampleOffset` after the `kNoteOnEvent`.
- **While the note is sounding:** subsequent member-channel messages emit `kNoteExpressionValueEvent` with that channel's active `noteId`:
  - **Pitch bend** -> `kTuningTypeID` (normalized `0.5 + semitones / 240.0`, where `semitones` uses the track's member bend range; `ivstnoteexpression.h:41-43`).
  - **Channel pressure** -> `kExpressionTypeID` or `kVolumeTypeID` (or the plug-in's advertised pressure type), normalized `data1 / 127.0`.
  - **CC 74 (slide)** -> `kBrightnessTypeID` (or a plug-in-advertised custom type from `INoteExpressionController`), normalized `data2 / 127.0`.
- **When to use note expression vs `IMidiMapping`:**
  - If the plug-in implements `INoteExpressionController` and advertises the needed types on that bus/channel, prefer note expression on MPE member channels (and keep `IMidiMapping` for the global channel and non-MPE tracks).
  - If the plug-in does *not* implement `INoteExpressionController`, fall back to `IMidiMapping` as today.

### What the host must query and handle

- **On load (GUI/control thread, not the process thread):** query `FUnknownPtr<Vst::INoteExpressionController> (_controller)`. Call `getNoteExpressionCount (busIndex, channel)` and `getNoteExpressionInfo (busIndex, channel, i, info)` (`ivstnoteexpression.h:164-167`) and cache the supported `NoteExpressionTypeID`s and their `NoteExpressionValueDescription` (default, min, max, `kIsBipolar`, `kIsOneShot`).
- **On preset or state change:** `VST3PI::restartComponent` (`libs/ardour/vst3_plugin.cc:1642`) currently handles `kReloadComponent`, `kParamValuesChanged`, `kLatencyChanged`, `kIoTitlesChanged` and `kParamTitlesChanged`, but does not check `Vst::kNoteExpressionChanged`. Add a branch in `restartComponent` to refresh the cached note-expression table when `flags & Vst::kNoteExpressionChanged` (the plug-in may call it from any thread, so build the new table off the process thread and swap it in the way `kParamValuesChanged` takes `_process_lock`) (defined at `libs/vst3/pluginterfaces/vst/ivsteditcontroller.h:91`; named in `ivstnoteexpression.h:157`).
- **Output side (`544-550`):** if a VST3 MIDI effect emits `kNoteExpressionValueEvent`, converting it back to MIDI requires knowing the active channel for `noteId` (or leaving it unsupported until a MIDI-output VST3 needs it).

## CLAP

- **What is missing:** everything. There are no CLAP host files in `libs/ardour/`, no CLAP SDK headers in `libs/`, and no CLAP build option in `wscript` or `libs/ardour/wscript`.
- **What adding CLAP would mean:**
  - Vendor the MIT-licensed CLAP C headers (`clap/clap.h` and `clap/ext/note-ports.h`, `clap/ext/params.h`, etc.) under `libs/clap/` — this is a **new dependency** and requires the owner's explicit OK.
  - Build a new `CLAPPlugin` / `CLAPPluginInfo` host and scanner (module loading, audio/event process loop, parameter automation, state save/restore, GUI embedding, macOS and Windows bundle scanning), roughly on the scale of `vst3_plugin.cc` + `vst3_host.cc` + `vst3_module.cc` + `vst3_scan.cc` (several thousand lines).
  - Per-note expression in CLAP is first-class (`CLAP_EVENT_NOTE_EXPRESSION` with `note_id`, tuning, pressure, brightness, volume, pan, vibrato, plus `CLAP_EVENT_MIDI` fallback), so once a CLAP host exists, wiring MPE to it is small — the cost is the host itself.

## Order and size of work

Each step is sized for one branch and one mid-level agent. Steps 1 to 3 cover VST3 note expression; step 4 is optional output support; CLAP is separate and much larger.

1. **VST3 `noteId` tracking + `INoteExpressionController` query (~120–180 lines)**
   - Add per-`(bus, channel, pitch)` active `noteId` table in `VST3PI` (process-thread safe, no allocation).
   - Query `INoteExpressionController` on load and on `restartComponent (kNoteExpressionChanged)`.
   - Expose a read-only hint in `track_get_mpe` (like AU's `supportsMpe`) showing whether the first VST3 instrument advertises note expression types.
   - *Dummy backend test:* unit-level C++ check (like `hypnomix/tests/mpe/state_tracker_check.sh`) exercising `noteId` allocation, release, poly pressure lookup and all-notes-off reset.
2. **VST3 MPE-to-note-expression translation (~150–220 lines)**
   - Pass the track's MPE zone and member bend range to `VST3Plugin` (or read it from the owning `MidiTrack`).
   - Buffer pre-note-on member-channel bend, pressure and CC 74; emit `kNoteExpressionValueEvent`s right after `kNoteOnEvent` and on subsequent member-channel updates.
   - Keep `IMidiMapping` for global channel and non-MPE tracks.
   - *Dummy backend test:* a minimal test-only VST3 plug-in (or mock `IEventList` harness in C++, similar in spirit to the Lua tap in `hypnomix/MPE.md:186-188`) that logs every `Vst::Event` (`noteId`, `typeId`, `value`, `sampleOffset`) and verifies ordering (note-on before expression) and normalized tuning/pressure/brightness values.
3. **Real-instrument verification (no code, manual)**
   - Cannot be checked on the Dummy backend: needs a real MPE-capable VST3 instrument on a real Mac to verify by ear that per-note bend, pressure and slide respond smoothly, that `restartComponent (kNoteExpressionChanged)` refreshes on preset change, and that non-MPE tracks are unaffected.
4. **VST3 `kNoteExpressionValueEvent` output (optional, ~60–100 lines)**
   - Only needed if a VST3 MIDI effect outputs note expression. Map `noteId` back to channel bend/pressure/CC 74 in `vst3_to_midi_buffers` (`544-550`).
   - *Dummy backend test:* the same test-only plug-in as step 2, run as an effect that echoes note expression, with a Lua tap after it checking the channel bend, pressure and CC 74 that come out.
5. **CLAP host (separate project, ~3000+ lines, needs owner OK)**
   - Vendor CLAP headers, add `wscript` option, implement scanner, host, parameters, state, GUI, and `CLAP_EVENT_NOTE_EXPRESSION`. Needs real CLAP instruments on a real Mac to verify.

## Open questions

1. **Is B6 wanted for 0.4.3 at all?** `hypnomix/MPE.md:368` says "only if the instrument matrix (A8) needs it". LV2 and Audio Unit instruments already receive 16-channel MPE today.
2. **Is CLAP wanted?** Adding CLAP means a new vendored dependency and a full new plug-in host; confirm before any headers are added.
3. **VST3 note expression policy:** when a VST3 instrument implements *both* `INoteExpressionController` and 16-channel `IMidiMapping`, should the engine prefer note expression automatically on MPE tracks, or make it an opt-in switch?
