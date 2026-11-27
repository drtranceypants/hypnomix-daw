# MPE in HypnoMix: what the engine does today, the loopback harness, the build plan

MPE (MIDI Polyphonic Expression, MMA/AMEI RP-053) gives every sounding note its own MIDI channel, so each note has
its own pitch bend, channel pressure and CC 74 ("slide"). A zone is one global channel plus up to 15 member
channels (lower zone: global 1, members 2 up). A receiver is told with the MPE Configuration Message (RPN 6) and
the bend range with RPN 0 on the global and every member channel; initial bend, CC 74 and pressure are sent
before each note-on.

The full plan (research, instruments, owner questions) lives outside this repository, in the research folder
`mpe-plan.md`. This file is the engine side: what it does now, how it is tested, and which steps are done.

## What the engine does for MPE today

Measured by `hypnomix/tests/mpe_loopback.py` on the silent Dummy backend (results below), plus code reading.

Fine:

- All 16 channels are recorded into one region and passed on unchanged; the default track setting keeps all
  channels. The same pitch on two channels is two notes.
- With **Discrete** interpolation on the source's bend, pressure and CC 74 lists, a chord with per-note curves and
  a dense 16-channel stream (2368 events) play back 1:1, on time.
- Stop sends all-notes-off and re-centres bend on every channel.

Damaging (each is an expected failure in the harness):

- **Glide.** Bend, channel pressure and CC 74 are Linear lists by default. A held note with one initial bend and
  the reset after its note-off plays back as a ramp: 2 bend points became about 170 events. Linear lists also
  emit a value at the region start.
- **Setup order.** Same-tick controllers come out sorted by controller number (CC 6 and 38 before CC 100 and 101),
  both on playback and in the file the engine writes back on save, so the configuration message and RPN 0 arrive
  in the wrong order.
- **Collapsed setup (new finding).** A controller keeps one value per tick per channel. The global channel's
  configuration message (CC 101 0, CC 100 6, CC 6 members) and its own RPN 0 at the same tick share CC 100, 101
  and 6, so the configuration message is lost: only the RPN 0 values survive. A clip cannot carry its own MPE
  setup in one burst; the engine has to send it (B3).
- **Tick-0 loss in the rewritten file.** Controllers at exactly tick 0 still play the first time, but the file the
  engine writes back on save loses them (68 of 75 events gone in the harness), so the next load plays the clip
  without its setup.
- **Dense playback with Linear lists.** A dense 16-channel stream stops arriving part way: hundreds of written
  events are missing, a whole note can be lost, the other note-offs arrive only at stop, and with Linear lists a
  note-on can come before its own initial bend. With Discrete lists the same stream plays whole.
- **Record start.** Events within the capture-latency window of the record start are skipped by design
  (`disk_writer.cc`, the `_first_recordable_sample` check). On the Dummy backend the measured capture offset is
  usually 0 (the window is then empty and nothing is lost); it was 22 ticks (about 5.7 ms) in some runs, which is
  when a chord at the very start loses its initial values.
- A repeated value is not an event: the engine keeps one point per value change, so a curve that repeats a value
  plays it once. Harmless for MPE; the harness writes curves without repeats.

- **Live input order (measured, B1).** At one timestamp the backend's sort (`BackendMIDIEvent::operator<` in
  `libs/ardour/port_engine_shared.cc`, used by `CoreMidiPort::get_buffer` and the Dummy's ports) ranks controllers
  first, then note-off, note-on, poly pressure, channel pressure, pitch bend. A controller sends a note's initial
  bend, CC 74 and pressure before its note-on with one timestamp; the track receives **CC 74, note-on, pressure,
  bend**: the initial pressure and bend arrive after the note-on. Seen on every note-on, on live CoreMIDI input
  (a virtual source, one packet per message and all in one packet) and through the Dummy's MIDI loopback; the
  monitor counts it as `expressionAfterNoteOn` (2 per note). An instrument can therefore start each note with the
  channel's previous bend and pressure for an instant (a flick at note start when the channel was last left bent;
  not yet heard, only measured). The recorded file is in the right order (the engine's MIDI model writes controllers before the note at one
  tick), so it is live play and input monitoring that suffer. **B4(c) is needed.** The A1 harness did not show it
  because it goes port to port inside the engine and compares the recorded file.

Missing: no concept of MPE (zone, configuration message, bend range); no per-note data or note editor; CLAP not hosted; VST3 note
expression not implemented; the AU host never asks an instrument whether it supports MPE.

Not shown by the harness (it goes port to port inside the engine, with no CoreMIDI and no real timing): the
controller replay on locate, and anything about the two controllers themselves. The live-input order is measured
by `mpe_input_test.py --coremidi` (above).

## MIDI inputs and the per-note monitor (B1, B2)

MCP tools (`libs/surfaces/mcp_http/README.md`, "Hypnomix MIDI inputs and the per-note (MPE) monitor"):
`midi_ports_list`, `midi_port_set_flags` (music, control, selection, and the new `mpe` flag, `MidiPortMPE`, kept
in the user's `port_metadata` file), `midi_track_connect_input`, `midi_track_disconnect_input`, `midi_monitor_get`
(read only: per channel active notes, bend raw and in semitones, pressure, slide, last RPN, counts, events per
second, flags; the zone from a configuration message; a ring of decoded recent events), `midi_monitor_stop`.
The tap is `libs/ardour/ardour/midi_input_tap.h`, called from `MidiPort::get_midi_buffer`: fixed buffers, a
sequence counter for the state, no allocation or lock on the process thread.

Engine option for tests: `--midi "8 in, 8 out, Loopback"` on the Dummy backend (what goes out on
`system:midi_playback_dummy_N` comes back one cycle later on `system:midi_capture_dummy_N`); `--midi` takes any of
the backend's MIDI options and refuses an unknown one with the list.

Auto-connect, as measured: a new MIDI track connects its input to the first physical MIDI input port that is
flagged `music` or has no flags at all (Ardour's rule); a `control` port is skipped. Measured on the Dummy (a control-flagged first
port was skipped, the music-flagged second taken). By that rule an unflagged controller's port is a candidate too,
and only the first candidate is used, so with two controllers a new track gets one of them:
`midi_track_connect_input` picks the right one.

```
hypnomix/tests/mpe_input_test.py --scratch DIR [--port 4947] [--coremidi [--coremidi-port 4949]] [--skip-dummy]
```

The Dummy part is in `run_all.sh` (port 4947, about a minute): ports, flags (saved, kept after a restart),
auto-connect, connect and disconnect, strict refusals, then the harness's chord (148 events) and dense 16-channel
stream (2368 events) played out of a track into the loopback and recorded on a track connected to its other end
with the monitor attached and polled 20 times a second: the monitor's per-channel state and its event ring match
the file exactly, and the recording matches it (mpe_diff). The CoreMIDI part (`--coremidi`, not in `run_all.sh`:
it makes a virtual source every app on the Mac can see for a few seconds, and runs the engine on CoreAudio at the
default output's own rate, no input device, nothing audible) builds `hypnomix/tests/mpe/coremidi_vsource.c` with
clang, sends a setup burst, a 4-note chord with curves and two reused channels in real time, and checks that the
engine lists the source by name, the track connects to it by its pretty name, the monitor shows all 266 events with
the zone and every RPN 0, and the recording holds all but the global channel's collapsed setup (the known A1
defect).

## The loopback harness

```
hypnomix/tests/mpe_loopback.py --scratch DIR [--port 4945] [--only NAME,...] [--keep] [--json OUT] [--list]
```

Part of `hypnomix/tests/run_all.sh` (port 4945). Standard library Python plus the built engine; no audio device,
no MIDI device. About 90 s.

For each scenario it:

1. builds an MPE MIDI file from a small spec (`hypnomix/tests/mpe/mpe_smf.py`): zone, member channels, notes with
   bend, pressure and slide curves; the setup in specification order (reset all controllers, configuration
   message RPN 6, RPN 0 on the global and each member channel); initial bend, CC 74 and pressure before each
   note-on; bend and pressure back to neutral after each note-off;
2. makes a two-track session (`hypnomix/tests/mpe/mpe_engine.py`): the engine creates it with MIDI tracks Src and
   Rec, then the file goes onto Src as one region (Linear lists, or Discrete as step A2 will write them) and Src's
   MIDI output is connected to Rec's input;
3. records Rec from sample 0 on the Dummy backend, saves, and closes;
4. diffs the recording against the file by channel and kind (`hypnomix/tests/mpe/mpe_diff.py`), measuring the
   constant capture offset from the note-ons and subtracting it, and also checks the source file the engine
   rewrote on save.

Defect tags: `glide`, `truncated`, `collapsed`, `order`, `tick0_lost`, `start_lost`, `missing`, `extra`, and from
the rewritten file `file_order`, `file_tick0_lost`.

Each scenario has an expected verdict. A known defect is an expected failure (XFAIL): the scenario must fail and
its failure must include the named tags. When a fix lands the scenario passes, the harness reports XPASS (a
mismatch, non-zero exit) naming the step, and the fix's commit flips `expect` to `pass`. Exit status 0 means
every scenario matched its expectation.

| Scenario | What | Expected today | Flips with |
|---|---|---|---|
| clean_chord | 4-note chord, 10 points of each curve per note, Discrete | pass | (control) |
| glide | one held note, one initial bend, reset after; Linear | XFAIL glide | A2 for this file, B3 for new takes |
| glide_discrete | the same with Discrete | pass | (control for A2) |
| setup_order | setup burst at tick 240, then a note; Discrete | XFAIL order, collapsed, file_order | B4(a) for order; collapsed needs B3 |
| setup_tick0 | the same setup at tick 0, region one bar in; Discrete | XFAIL file_tick0_lost | B4(b) |
| dense16 | 16 channels, 48 points per curve, about 2400 events; Linear | XFAIL truncated | B4(e); A2 avoids it |
| dense16_discrete | the same with Discrete | pass | (control for A2) |
| record_start_chord | chord at tick 5, region at 0, recorded from 0; 4 takes | XFAIL start_lost in a take with capture latency, else pass | B4(b) record-start policy |

`record_start_chord` depends on timing: a take with no capture latency has an empty window and passes. If no
take shows latency, the defect was not exercised in that run: the summary line says how many takes had it.

## Build plan status (engine steps)

| Step | What | Status |
|---|---|---|
| A1 | This loopback harness | done (branch `mpe-harness`) |
| B1 | MIDI input: list ports, flag an MPE controller, connect it to a track; CoreMIDI virtual-source test | engine side done (branch `mpe-input`); the page's MIDI inputs panel and the Python fallback wait for the package |
| B2 | Per-note monitor (input tap, MCP read-out, page panel) | tap and MCP tool done (branch `mpe-input`); the page panel waits for the package |
| B3 | Track MPE mode: zone and ranges saved per track; Discrete lists on capture; the engine sends the setup in order | not started |
| B4 | Small ordering fixes: (a) same-tick ties by original order, (b) tick-0 loss and record-start policy, (c) live-input sorter (B1's test: needed, see "Live input order"), (d) two state-tracker bugs, (e) truncation with Linear lists | not started |

The Python-side steps (A2 to A8: Discrete fix command, scan checks, presets, docs, import, generated parts,
instrument matrix) live in the HypnoMix package, not in this fork.

What only the owner can check, with the real controllers: that both appear and play (needs B1), what each one
really sends (channels, bend range, slide start, pressure release, configuration message, latency; needs B2),
that the controller and the instrument agree on zone and range with no drift after a save and reopen (needs B3),
and how each instrument sounds and feels.
