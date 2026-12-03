# MPE in HypnoMix: what the engine does, the tools, the tests, the build plan

MPE (MIDI Polyphonic Expression, MMA/AMEI RP-053) gives every sounding note its own MIDI channel, so each note has
its own pitch bend, channel pressure and CC 74 ("slide"). A zone is one global channel plus up to 15 member
channels (lower zone: global 1, members 2 up). A receiver is told with the MPE Configuration Message (RPN 6) and
the bend range with RPN 0 on the global and every member channel; initial bend, CC 74 and pressure are sent
before each note-on.

The full plan (research, instruments, owner questions) lives outside this repository, in the research folder
`mpe-plan.md`. This file is the engine side: what it does now, the tools, how it is tested, which steps are done,
and what only the owner can check.

## The MCP tools and how to use them

Full argument and result lists: `libs/surfaces/mcp_http/README.md` ("Hypnomix MIDI inputs and the per-note (MPE)
monitor" and "Hypnomix: track MPE mode"). Every tool refuses unknown arguments and answers bad input with a
JSON-RPC error, never a crash.

| Tool | What it is for | Read only? | Undo |
|---|---|---|---|
| `midi_ports_list {direction?}` | the MIDI ports a controller shows up as, with flags and connected tracks | yes | - |
| `midi_port_set_flags {port, music?, control?, selection?, mpe?}` | mark a port (kept in the user's `port_metadata` file) | no | returns `previous` to restore |
| `midi_track_connect_input {track_id, port, exclusive?}` | connect a MIDI track's input to a controller | no | returns `previous` (connections are not undo steps in Ardour) |
| `midi_track_disconnect_input {track_id, port?}` | disconnect it from one port or all | no | returns `previous` |
| `midi_monitor_get {track_id, since?, max_events?, all_channels?, reset?}` | the per-note monitor: per channel notes, bend (raw and semitones), pressure, slide, RPN, flags; the zone; recent events | yes (the first call attaches a tap; nothing in the session or heard changes) | - |
| `midi_monitor_stop {track_id?}` | detach the tap | changes nothing in the session | - |
| `track_get_mpe {track_id}` | a track's MPE setting, channel modes, setups sent, instrument hint | yes | - |
| `track_set_mpe {track_id, zone, members?, member_bend_range?, global_bend_range?, clear_channel_filter?, resend?}` | turn a track's MPE mode on (lower or upper zone) or off | no | one undo step (`session_undo`) |

To play an MPE controller into an instrument:

1. `midi_ports_list` and find the controller's input port by its pretty name.
2. `midi_port_set_flags {port, music: true, mpe: true}` (`music` keeps new tracks auto-connecting to it; `mpe`
   alone does not, see "Open problems").
3. Make or pick a MIDI track with an MPE instrument and `midi_track_connect_input {track_id, port, exclusive: true}`.
4. `track_set_mpe {track_id, zone: "lower", members: 15, member_bend_range: 48, global_bend_range: 2}` with the
   controller's own zone and ranges (add `clear_channel_filter: true` if the track filters channels). The engine
   then sends the instrument the setup itself, in order, and new takes are recorded with Discrete lists.
5. Play, and poll `midi_monitor_get {track_id, since}` 20 to 30 times a second with the last `nextSince` to see
   what arrives; `midi_monitor_stop` when done.

## What the engine does for MPE today

Measured by `hypnomix/tests/mpe_loopback.py` on the silent Dummy backend (results below), plus code reading.

Fine:

- All 16 channels are recorded into one region and passed on unchanged; the default track setting keeps all
  channels. The same pitch on two channels is two notes.
- With **Discrete** interpolation on the source's bend, pressure and CC 74 lists, a chord with per-note curves and
  a dense 16-channel stream (2368 events) play back 1:1, on time.
- Stop sends all-notes-off and sustain off on every channel; on an MPE track it also re-centres pitch bend, resets
  channel pressure to 0 and sets CC 74 to 64 on the zone's channels.
- With the Generic MIDI control surface active and its `MIDI Control In` port fed from the same MIDI input as the
  track, pitch bend, channel pressure and CC 74 on every channel (global 1 and members 2-16) still reach the track
  unchanged: 496 of 496 events match 1:1 in the monitor ring and in the recording, the same as with the surface off
  (`hypnomix/tests/mpe_surface_test.py`). A surface binding on one of those messages also moves its control: with
  CC 74 on channel 2 bound to a track's gain, the gain moved from 0 dB to about -16 dB during the stream. With the
  surface's default pickup (not motorized), the control moves only once the incoming values reach its current
  position.

Damaging (each is an expected failure in the harness):

- **Glide.** Bend, channel pressure and CC 74 are Linear lists by default. A held note with one initial bend and
  the reset after its note-off plays back as a ramp: 2 bend points became about 170 events. Linear lists also
  emit a value at the region start. A Linear controller list (every CC but 74 in the harness) with two points
  emits an extrapolated value at the region start too, e.g. a stray CC 6 (data entry) before the setup: A2 should
  write Discrete for every controller, not only bend, pressure and CC 74 (found with `setup_spaced`).
- **Region start under Discrete lists (fixed).** With Discrete lists, `MidiRegion::render_range` previously emitted
  nothing for controllers whose last point fell before the region start, so the right half of a split (or a
  front-trimmed region) started unbent, at no pressure and at the default CC 74 until the next point.
  `MidiRegion::render_range` now emits the in-force value at `read_start` for Discrete CC, pitch bend and channel
  pressure lists that have a point strictly before `read_start` and no point at `read_start` (leaving program
  change, poly pressure, patch changes and Linear lists untouched, and never re-sending data increment / decrement or
  the channel mode messages CC 120-127, which are actions, not state; tested by
  `hypnomix/tests/mpe_region_start_test.py`, split and front trim).
- **Setup order (fixed by B4(a)).** Same-tick controllers came out sorted by controller number (CC 6 and 38 before
  CC 100 and 101), both on playback and in the file the engine writes back on save, so the configuration message
  and RPN 0 arrived in the wrong order. They now keep the order they were written in.
- **Collapsed setup (fixed).** A `ControlList` keeps one value per tick per controller, so the global channel's
  configuration message (CC 101 0, CC 100 6, CC 6 members) and its own RPN 0 at the same tick used to overwrite
  CC 100, 101 and 6 and lose the configuration message. `Sequence::_control_ties` now keeps displaced same-time
  values in append order and emits them in place during iteration, so playback and re-save keep the full burst.
- **Tick-0 loss in the rewritten file (fixed by B4(b)).** Controllers at exactly tick 0 played the first time, but
  the file the engine writes back on save lost them (68 of 75 events gone in the harness), and so did a second
  play from the region start.
- **Dense takes cut short (fixed by B4(e)).** A dense 16-channel stream stopped arriving part way: hundreds of
  events missing, a whole note lost, the other note-offs only at stop. It was the recorder, not playback: its MIDI
  ring holds about 2500 events and was written out only every write chunk (about 3 s). Linear lists made it
  likely (they play about 6500 events for 2368 written); Discrete lists only fitted under the limit.
- **Record start (policy changed by B4(b)).** Events within the capture-latency window of the record start were
  skipped (`disk_writer.cc`, the `_first_recordable_sample` check), so a chord at the very start could lose its
  initial values. They are now kept at the take's first sample (see below). On the Dummy backend the measured
  capture offset is usually 0 (the window is then empty); it was 22 ticks (about 5.7 ms) in some runs.
- A repeated value is not an event: the engine keeps one point per value change, so a curve that repeats a value
  plays it once. Harmless for MPE; the harness writes curves without repeats.

- **Live input order (measured by B1, fixed by B4(c)).** At one timestamp the backends' sort
  (`BackendMIDIEvent::operator<` in `libs/ardour/port_engine_shared.cc`, used by `CoreMidiPort::get_buffer`, the
  Dummy's ports and the other backends) ranked controllers first, then note-off, note-on, poly pressure, channel
  pressure, pitch bend. A controller sends a note's initial bend, CC 74 and pressure before its note-on with one
  timestamp; the track received **CC 74, note-on, pressure, bend**, so the initial pressure and bend arrived after
  the note-on. Seen on every note-on, on live CoreMIDI input (a virtual source, one packet per message and all in
  one packet) and through the Dummy's MIDI loopback; the monitor counted it as `expressionAfterNoteOn` (2 per
  note). An instrument could start each note with the channel's previous bend and pressure for an instant. The
  recorded file was already in the right order, so it was live play and input monitoring that suffered. Fixed
  (see B4(c) below): note-off now ranks first, followed by controllers (CC 74) and program change, then channel
  pressure and pitch bend, all before the note-on.

Missing: no per-note data or note editor (B5); CLAP not hosted; VST3 note expression not implemented. The AU host
now asks an Audio Unit whether it supports MPE, but only as a hint in `track_get_mpe` (B3; never run on a real AU).

Not shown by the loopback harness (it goes port to port inside the engine, with no CoreMIDI and no real timing):
the live-input order (measured by `mpe_input_test.py`, on the Dummy loopback and with `--coremidi` on live
CoreMIDI), and anything about the two controllers themselves.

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
the zone and every RPN 0, and the recording holds all 266 events including the global channel's same-tick setup
(tightened when the sequence began keeping displaced same-tick values; not yet re-run with `--coremidi`, which
needs CoreAudio).

## Track MPE mode (step B3)

A per-track setting saved in the session (`<MPE zone="lower" members="15" member-bend-range="48"
global-bend-range="2"/>` under the MIDI track's route; nothing is written while off): off, or a lower zone (global
channel 1, members 2 up) or an upper zone (global 16, members 15 down), the member count (1 to 15) and the member and
global bend ranges (0 to 96 semitones). MCP: `track_get_mpe` (read only) and `track_set_mpe` (one undo step; see
`libs/surfaces/mcp_http/README.md`). Engine: `ardour/mpe.h`, `MidiTrack::set_mpe`.

While it is on:

- **Channel modes.** The playback and capture channel filter and force modes are refused (a warning, nothing
  changes). `track_set_mpe` refuses a track that has one unless `clear_channel_filter`, which puts both back to all
  channels, masks included (the playback mask is also the mute mask: muting sends sustain off and all-notes-off
  only to the channels in it); undo puts the modes and masks back. A session file with both is loaded with the modes cleared.
- **Discrete lists.** Every source the track captures, and every MIDI region made on it over MCP, gets Discrete
  interpolation for bend, channel pressure and CC 74 on all 16 channels (and per-note pressure lists it holds).
  Note: the engine already made a capture's *recorded* lists Discrete at the end of a take (upstream Ardour), so a
  new take played back 1:1 before B3 too (checked: the same take on a track without MPE also passes `glide_take`,
  with 3 of the 48 lists Discrete); B3 adds the other 45, so data added to that source later does not glide.
  Existing clips are not changed (A2 does that); undo does not turn sources back to Linear.
- **The setup.** The engine sends the instrument, through the track's immediate-event path, one burst in one cycle
  in specification order: reset all controllers (CC 121 0) on the global channel, the MPE Configuration Message
  (RPN 6), then RPN 0 on the global channel and on every member channel. It is sent on every change, at session start
  (after the restored controllers), after any change of the plug-in chain (add, remove, replace), on transport start,
  and after every locate (rolling or stopped). The locate's controller replay (`MidiTrack::non_realtime_locate`) is
  reconciled: it skips the setup controllers, goes first, and the controllers it replayed are sent once more after
  the burst (its reset all controllers would otherwise clear the global channel's). On a rolling start inside a held
  note, `DiskReader::midi_chase` now tracks 2-byte channel messages (channel pressure, program change) alongside
  3-byte messages, and `DiskReader::get_midi_playback` flushes the tracked controllers, program, bend and channel
  pressure at time `-1` ahead of the chased note-ons so each held note starts at its chased state. Turning MPE off, or moving to the
  other zone, sends the Configuration Message with 0 members for the old zone. The track's own recording never
  captures the burst (the disk writer skips immediate events). The burst is written by the process thread (or, for a
  locate, by the butler after the replay) with a small writer guard, all or nothing.
- **Recorded setup kept out of playback.** The track's playback filter drops CC 6, 38, 96 to 101 and 121 on every
  channel from what its clips play (nothing is deleted; the clip keeps them). This also hides recorded NRPN data
  from the instrument while MPE is on.
- **Audio Unit hint.** `track_get_mpe` names the first instrument plug-in and, for an Audio Unit, asks it
  `kAudioUnitProperty_SupportsMPE` (`supportsMpe` true / false, null when it does not answer or for other formats).
  It is a hint: an instrument may still need its own MPE switch.

Not covered: clips launched from cue slots (the trigger box) do not go through the playback filter; loop wraps send
no MPE setup burst (only real locates do; a wrap sends its own reset, see "Loop wraps"); at session start the burst is sent more than once (restore, the initial locate),
which is harmless.

Known problem (found by the independent check, not fixed): the transport-start burst is sent by the process thread
in the first rolling cycle, and the engine puts immediate events at the last sample of a cycle, so it reaches the
instrument after whatever the clip plays in that cycle. Its reset all controllers then clears the global channel's
values: a sustain pedal (CC 64) on the global channel at the very start is released when play starts (seen with the
tap); one restored by the locate replay is probably released the same way (not tested). The setup is already sent
after every locate and every stop, so the transport-start burst could be dropped, or sent ahead of the cycle's
events; that is a design choice left open.

Tested by `hypnomix/tests/mpe_track_test.py` (port 4946, in `run_all.sh`, about 45 s). Its tap is a test-only Lua DSP
plug-in in the place of the instrument that prints every MIDI event it receives (the engine runs with `--verbose`):
recording another track cannot show the order of a one-cycle burst, because a recorded clip's list keeps one value per
controller per tick (the displaced same-tick values live beside it in the sequence), and the engine refuses a locate while recording.
Two of its checks used to fail now and then; both were the test, not the engine (fixed 2026-11-27). "tap: the
clip's note still plays" waited 3.1 s of wall clock for a note at 2.5 s, and the Dummy backend was measured running
at about 0.75x real time on a loaded machine (about 36 000 samples a second in a 48 kHz session), so the note had not
played yet; the check now waits for the transport position. "glide_take" took the setup bursts out before the stop
messages, but a burst the engine sends at a stop shares one buffer with the stop's CC 64 / CC 123 and arrives
interleaved with them channel by channel, so it was not found whole and counted as 68 extra events; the stop
messages now go first. On an MPE track that includes the stop's bend centre, pressure 0 and CC 74 64, taken out
only when they arrive at the same transport position as the stop's CC 123s, never elsewhere in the take.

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
the rewritten file `file_order`, `file_tick0_lost`, `file_collapsed` (a tick-0 controller's second value at
one tick, told apart from a lost one); `collapsed` and `file_collapsed` no longer appear in any scenario now that
the sequence keeps displaced same-tick values.

Since B4(b) the diff expects an event due in the record-start window before the take's first event at that
first event (where the engine now keeps it), and measures the capture offset from note-ons and note-offs, leaving
out notes kept at the take start.

Each scenario has an expected verdict. A known defect is an expected failure (XFAIL): the scenario must fail and
its failure must include the named tags and none of its `absent` tags (defects a landed step fixed: they
must not come back). When a fix lands the scenario passes, the harness reports XPASS (a
mismatch, non-zero exit) naming the step, and the fix's commit flips `expect` to `pass`. Exit status 0 means
every scenario matched its expectation.

| Scenario | What | Expected today | Flips with |
|---|---|---|---|
| clean_chord | 4-note chord, 10 points of each curve per note, Discrete | pass | (control) |
| glide | one held note, one initial bend, reset after; Linear | XFAIL glide | A2 for this file (new takes already play 1:1: `mpe_track_test.py` glide_take) |
| glide_discrete | the same with Discrete | pass | (control for A2) |
| setup_order | setup burst at tick 240, then a note; Discrete | pass | B4(a) + displaced same-time values |
| setup_spaced | the same, configuration message one tick before the RPN 0s; Discrete for every controller | pass | B4(a) |
| setup_tick0 | the same setup at tick 0, region one bar in; Discrete | pass | B4(b) + B4(a) displaced same-time values |
| dense16 | 16 channels, 48 points per curve, about 2400 events; Linear | XFAIL glide (truncated absent) | A2 / B3 |
| dense16_discrete | the same with Discrete | pass | (control for A2) |
| dense16_long | 16 channels, 150 points per curve, about 7300 events in 2 s; Discrete | pass | B4(e) |
| record_start_chord | chord at tick 5, region at 0, recorded from 0; 4 takes | pass | B4(b) record-start window |

`record_start_chord` depends on timing: a take with no capture latency has an empty window and passes either
way. The summary line says how many takes had latency; if none did, the window policy was not exercised in that
run (it could not be forced on the Dummy backend).

## B4: keeping MPE data in order (branch `mpe-order`; (c) on `mpe`)

Small engine fixes, each its own commit, each worth sending upstream (none is MPE-specific). Verified with the
loopback harness on the Dummy backend; (c), the live-input sorter, was built after B1's CoreMIDI order test showed
the problem was real.

**(a) Same-tick controllers keep their order** (`libs/evoral/Sequence.{h,cc}`). The model keeps each controller in
its own list, and the iterator merged the lists by time only, so same-time controllers came out in `Parameter`
order (type, channel, number): CC 6 and 38 before CC 100 and 101, every channel's RPN before the global
channel's reset. `Sequence` now remembers, for each time at which more than one controller was appended, the order
they were (last) appended in, and the iterator breaks ties by it. It applies to playback (the playlist render)
and to every rewrite of the file (save, `write_to`, `write_section_to`). Only times with a tie are stored; a
controller repeated at one time keeps its surviving value in the list, and its earlier values are kept in the tie
record as displaced entries that the iterator emits first, in written order (an edit that removes or moves the
surviving point drops that time's displaced values). Edits that move points
keep working: a time with no recorded tie falls back to the old order. `Sequence::shift` (the model's
`ShiftCommand`, used when a trim drag inserts silence at a region's start, and its undo) moves the recorded ties
with the controllers; without that a shifted clip lost its order again (found by the independent check). Harness: `setup_order` no longer shows
`order` or `file_order`; the new `setup_spaced` (configuration message one tick before the RPN 0s, so nothing
collapses) passes whole.

**(b) Tick 0 kept in a rewrite** (`libs/evoral/ControlList.cc`). Cause: the control list's search cache. A
search that returns the point at time T steps the cache past it and sets `left = T`; the cache is only re-searched
when `left > start`. So an *inclusive* search starting at exactly T (a new iterator at the start of the list)
skipped the point at T. Playing the clip left every list's cache at its tick-0 point, and the save's iterator
(from tick 0, inclusive) then lost those points: 68 of 75 in the harness (and a second play from the region start
lost them too). An inclusive search at `left == start` now re-searches; a non-inclusive search steps past a point
at exactly `start` instead of reporting the list as ended (which a cache re-searched by another reader did).
Harness: `setup_tick0` keeps its tick-0 setup in the file (`file_tick0_lost` absent); the configuration
message is kept too (displaced same-tick values), so `setup_tick0` passes whole.

**(b) Record-start window** (`libs/ardour/disk_writer.{h,cc}`). Before, an event whose (latency-compensated) time
fell before the take's first recordable sample was skipped. The choice: keep a bounded pre-roll rather than
special-case "setup" events. In the first recorded cycle, events up to one cycle plus the capture latency before
the first sample are kept and moved to that first sample, in arrival order, if the take starts with them:
controllers, pitch bend, channel and poly pressure, program changes and SysEx (an MPE configuration message, RPN
0, a note's initial bend, slide and pressure, sent just before its note-on), and notes struck in the window, with
their note-offs when those also fall in the window. A note-off whose note-on was before the window is still
dropped. Why: the MPE values are only meaningful with their note, and a chord played on the record start
(latency-compensated to just before it) should be in the take, not half in it; a note struck there sounds at the
take start, which is what the player meant. The window is bounded, so a punch-in only gains what was played in the
last few milliseconds before it. Not covered: a capture latency longer than one cycle (the cycles before the first
recorded one are not captured at all). Harness: `record_start_chord` now expects pass. The window is exercised
only by chance: capture latency appeared in 1 to 3 of 4 takes in some of the builder's runs (every such take
passed, and removing the kept events makes the diff report `start_lost`), but in none of 24 takes of the
independent check or of the runs on `mpe`. It cannot be forced on the Dummy backend; a latent plug-in or a
systemic input latency would make it testable every run.

**(d) State-tracker messages** (`libs/ardour/midi_state_tracker.cc`). `flush_non_notes` wrote channel pressure
without its channel (always channel 1); `resolve_diff` (used when a cue clip is edited while it plays) wrote pitch
bend as a 2-byte message holding only the low byte of the 14-bit value. Bend is now 3 bytes (LSB, MSB), "no bend in
the new state" sends the centre, and channel or poly pressure with no value in the new state sends 0 instead of the
invalid data byte 0x80. Found by the check: the controller and poly-pressure arrays had 127 entries, so CC 127 and
key 127 were written past them, and `resolve_diff` compared controller 127 against the next row (on channel 16,
past the object), sending a stray CC 127 (Poly Mode On, a channel mode message) with a garbage value. They now
have 128. Checked by `hypnomix/tests/mpe/state_tracker_check.sh` (builds a small program against the
built libraries).

**(e) Dense takes recorded whole** (`libs/ardour/disk_writer.cc`). Not the control-list pointer the plan
suspected: `rt_safe_earliest_event_linear_unlocked` does dereference the search cache before its end check, but it
only reads a value it then ignores, and an offline run of the model's iterator over the `dense16` file (Linear,
6528 events) delivered everything, all 16 note-offs included. The loss was in the recorder: a MIDI track's capture
ring is `midi-track-buffer-seconds` (1 s) times the rate in bytes, about 2500 three-byte events at 48 kHz, and
`DiskWriter::do_flush` wrote MIDI only once a whole write chunk was pending (131072 samples, about 2.7 s, with the
default buffering). `run()` already asked for the butler when the ring was half full, but `do_flush` then did
nothing, so a denser take overflowed and `run()` silently dropped what did not fit: events missing in stretches,
then the note-offs came only from the stuck-note resolution at stop. `do_flush` now writes everything pending once
the ring is half full. A real MPE take (several voices of continuous bend, pressure and slide) easily passes 1000
events a second, so this mattered for every long expressive take, Discrete lists or not. Harness: `dense16` no
longer shows `truncated` (it still glides: A2 / B3), and the new `dense16_long` (about 7300 events in 2 s,
Discrete) passes; on the engine before the fix it lost 2924 events and all 16 note-offs.

**(c) Same-timestamp order: a note's initial values before its note-on** (`libs/ardour/port_engine_shared.cc`,
`libs/ardour/midi_buffer.cc`). Built because B1's order test showed a real problem (see "Live input order"
above): on live CoreMIDI input and through the Dummy loopback every note-on arrived ahead of its own initial
pressure and bend (`cc74 on pressure bend`, 6 of 6 note-ons per send mode, 4 of 4 and 16 of 16 on the loopback).
The plan's condition for building (c) was met.

- `BackendMIDIEvent::operator<`, the sort every backend applies to a cycle's input with `std::stable_sort`
  (CoreMIDI, Dummy, ALSA, PortAudio, PulseAudio), ranks same-timestamp events: **note-off**, controllers (CC 74,
  bank select, sustain), program change, **channel pressure, pitch bend**, note-on, note (poly) pressure, then
  system messages. Upstream had pressure and bend after the note-on, and controllers / program change before
  note-off. Ranking note-off first ensures a reused member channel releases its old note before the new note's
  CC 74, pressure and bend are applied; poly pressure stays after the note-on because it addresses a sounding
  key. The sort is stable, so events of one type keep their
  arrival order (note-ons in the order played). The sort orders by type across channels, so one channel's
  order is right but events on different channels are grouped by type (all note-offs, then all CC 74, all
  pressure, all bend, then the note-ons): harmless, they are separate notes.
- `MidiBuffer::second_simultaneous_midi_byte_is_first` (one channel's same-time rule, used by `insert_event`,
  `merge_from` and the playlist's same-time sort) now has the same ranking, written as a rank table. Upstream bug
  found by the new check: `insert_event` passed `ev.type ()`, the status byte with its channel stripped, so the rule
  saw a different channel and appended the event after every same-time event unless the existing one was on
  channel 1. It now passes the full status byte. `insert_event` is used by Lua DSP MIDI output, the MIDI delay
  lines, the cue (trigger) box and `MidiBuffer::write` (the state tracker's resolve and flush).
- `Evoral::Sequence`'s iterator already played a model's controllers (bend and pressure are controllers there)
  before a same-time note-on, which is why recorded files were in the right order all along.

Tests:

- `hypnomix/tests/mpe/same_time_order_check.{cc,sh}` (in `run_all.sh` as `mpe_same_time_order`): builds a small
  program against the built libraries. It feeds one MPE note as a controller sends it (bend, CC 74, pressure,
  note-on at one timestamp), the same reversed, a 4-note chord plus a reused channel with its old note-off and a
  poly pressure, a sustain and a clock, through the backend sort exactly as the backends call it, and the same
  through `MidiBuffer::insert_event`; checks back-to-back notes on one member channel (old note-off before new
  CC 74, pressure, bend, note-on) and cross-channel sustain; and checks every pair of message types gives the
  same order in both rules. 17 checks pass; against the libraries built before (c) (the `mpe-input` build) 8 of
  the original 13 fail.
- `hypnomix/tests/mpe_input_test.py`: the order is now a check, not only a report: on the Dummy loopback (in
  `run_all.sh`) for the chord and the dense 16-channel stream, and with `--coremidi` on live CoreMIDI input in both
  send modes, every note-on must arrive after its own bend, pressure and CC 74 and the monitor's
  `expressionAfterNoteOn` must be 0. All pass (0 of 4, 0 of 16, 0 of 6 and 0 of 6 note-ons with values after).

## Build plan status (engine steps)

| Step | What | Status |
|---|---|---|
| A1 | This loopback harness | done (branch `mpe-harness`) |
| B1 | MIDI input: list ports, flag an MPE controller, connect it to a track; CoreMIDI virtual-source test | engine side done (branch `mpe-input`); the page's MIDI inputs panel and the Python fallback wait for the package |
| B2 | Per-note monitor (input tap, MCP read-out, page panel) | tap and MCP tool done (branch `mpe-input`); the page panel waits for the package |
| B3 | Track MPE mode: zone and ranges saved per track; Discrete lists on capture; the engine sends the setup in order | done (branch `mpe-track`); the page's MPE button and preset menu wait for the package |
| B4 | Small ordering fixes: (a) same-tick ties by original order, (b) tick-0 loss and record-start policy, (c) live-input sorter, (d) two state-tracker bugs, (e) truncation | done: (a), (b), (d), (e) on `mpe-order`, (c) on `mpe` |
| B5 | Note editor with per-note lanes | not started |
| B6 | Plug-in format details (VST3 note expression, CLAP) | not started; only if the instrument matrix (A8) needs it (reading map: `hypnomix/PLUGIN_EXPRESSION.md`) |

All of A1 and B1 to B4 are merged on branch `mpe` (from `mpe-harness`: `mpe-order`, then `mpe-track`, then
`mpe-input`, then B4(c)). Not pushed.

The Python-side steps (A2 to A8: Discrete fix command, scan checks, presets, docs, import, generated parts,
instrument matrix) live in the HypnoMix package, not in this fork.

## Loop wraps (branch `neon/r26-eng-mpe-loop-wrap`, landed on `claude/eng-040-mpe-loop-wrap`)

At each loop wrap the disk reader (`DiskReader::emit_loop_wrap`, process thread) ends the clip's sounding notes,
sends sustain off and all notes off per channel (when `midi-panic-when-looping` is on) and then restores the
controller state in force at loop start (CCs except channel-mode and RPN/NRPN machinery, program, channel pressure,
bend); on an MPE track the zone's channels start every pass at bend 8192, pressure 0, CC 74 64 unless the clip set
them before loop start, and bend or pressure the pass moves on a channel with no earlier value go back to neutral.

- **No work on the process thread beyond a fixed copy.** The butler builds the loop-start snapshot
  (`update_loop_start_state`, on seek and on every buffer overwrite, including the one a loop range change
  queues) and publishes it under a sequence lock: it makes the counter odd, copies, makes it even. The process
  thread copies the snapshot to the stack, then re-reads the counter: if it was odd or changed, the copy is
  dropped (no restore this wrap, notes are still ended), so a half-written snapshot is never sent. The snapshot
  carries its loop start and end; if they no longer match the loop (the butler has not rebuilt it yet) it is not
  used either. One writer (the butler; an export's start runs while the butler is idle).
- **Bounded per cycle.** The session splits a cycle at each loop end (its AutoLoop event), so the disk reader
  usually sees its read end exactly at loop end and sends the wrap at the start of the next piece (the
  "deferred" wrap). Notes are ended at every wrap; the burst and the restore go out at most once per engine
  cycle (a loop shorter than a cycle would otherwise send them several times per cycle).
- **Live input.** On a track monitoring its input (input, or record-armed in auto while rolling: disk and
  input), the disk reader counts notes held on the input, per channel, every cycle. A wrap leaves a channel
  that holds a live note alone: no all notes off (it would cut the note) and no controller restore (it would
  overwrite the player's bend, pressure and slide). The clip's own notes on that channel are still ended
  (note-offs for exactly those notes). Upstream's locate panic (MidiPort: sustain off and all notes off on
  every channel at a real locate, for example when the loop is moved away from the playhead) still cuts live
  notes; only wraps are covered.
- **Looping turned off** right after a wrap that fell on a cycle boundary still ends the ending pass's notes.

Tests: `hypnomix/tests/mpe_loop_wrap_test.py` (burst order, restore, stale expression, export chase),
`mpe_loop_edit_test.py` (the loop edited while rolling on an MPE and a plain MIDI track: end earlier before and
after the playhead, start later, shorter than a cycle, looping off mid-pass; live input from the Dummy MIDI
generator held across wraps, steady and with the loop end moved), `mpe_synth_wrap_test.py` (Surge XT, else Vital,
else Equator2, as a VST3 on an MPE track: sound while the note plays, silence after each wrap and after stop,
offline bounce; only that bundle is scanned, through `HYPNOMIX_VST3_PATH`). Not covered by a test: a wrap in the
middle of a disk read (only when the disk reader reads ahead of the session, with playback latency); Surge XT's
own MPE switch (the engine sends the MPE Configuration Message; Surge shows no MPE parameter to read back).

### Checking with a real MPE controller (about five minutes)

Nothing here was tested with hardware. A controller's CoreMIDI port appears as a backend MIDI input port;
`midi_track_connect_input` connects the track to it, the per-note monitor taps that port, and on a track that
monitors its input the notes reach the instrument in the same cycle as the clip.

1. Plug in the controller, start HypnoMix Studio, and connect a new MIDI track's input to it
   (`midi_ports_list`, `midi_track_connect_input`). Turn on MPE for the track with the controller's zone and bend
   range (`track_set_mpe`) and load Surge XT or Vital. Play a few notes: each finger bends on its own.
2. Record two bars: hold one note across the bar line at the end of bar 2 and bend it. Stop.
3. Loop those two bars so the loop ends while that note sounds, and play. At every loop end the held note
   stops, nothing hangs, and each pass starts at the same pitch and brightness (no bend left over).
4. While it loops, drag the loop end earlier, then later, then move the loop start. No note hangs, no note
   sounds twice, and the first pass after each change starts clean.
5. Arm the track (auto monitoring), let the loop run, and hold a key on the controller across a loop end
   while pressing and bending it. The live note keeps sounding through the wrap and its bend and pressure do not
   jump back.
6. Turn the loop off while it plays, then stop. Everything falls silent within a second, and
   `midi_monitor_get` shows no active notes on the track's input after you let go.

## Open problems (known, not fixed)

- **Transport-start burst after the clip's first events.** In the first rolling cycle the setup burst reaches
  the instrument after the clip's events of that cycle (immediate events go at the cycle's last sample), and its
  reset all controllers (CC 121) clears global-channel values the clip just set, such as a sustain pedal at the
  very start (see "Track MPE mode"). Options: drop the transport-start burst (the setup is already sent after
  every locate and stop), or write it ahead of the cycle's events.
- **Undo history after reopen.** `track_set_mpe` is one undo step while the session is open, but the headless
  engine never restores a session's undo history on load (for any command), so its restore code is unrun.
- **The `mpe` port flag alone stops auto-connect.** Auto-connect asks for `music`; a port flagged only `mpe` is
  skipped. Flag an MPE controller `music` too, or connect the track with `midi_track_connect_input`.
- **Monitor attach and stop take the engine's process lock** (a cycle can be skipped, an xrun). Fine for one
  attach; a page must not toggle monitors repeatedly.
- **Immediate-event queue writers.** The burst writer guard does not cover other threads' `write_immediate_event`
  calls (upstream's single-writer assumption, now with one more writer). Not seen to corrupt anything.
- **Looser argument checks than the schemas.** The server's JSON parser keeps every value as a string, so a
  number given as a string ("5") or a boolean as "true" is accepted by `track_set_mpe` (and by other tools).
- **Not covered:** cue-slot clips bypass the playback filter; a capture latency longer
  than one cycle; punch and loop recording with the record-start window; the record-start window was not
  exercised on the Dummy backend in these runs (no capture latency appeared).
- **Linear lists** still glide (A2 fixes existing clips; new takes are Discrete). With Linear lists `dense16`
  also shows `order` (a bend or pressure at a note's tick recorded after its note-on): it goes with the glide
  (`dense16_discrete` passes), and it is not among that scenario's expected tags.
- **Locate inside a region** under Discrete lists is still handled by the mid-note chase branch (region start on
  split / front trim is fixed in `MidiRegion::render_range`).

## What only the owner can verify, with the two controllers (plan steps C1 to C4)

The loopback and the virtual CoreMIDI source have no real controller behaviour and no real timing. With the pad
controller and the keyboard:

1. **C1, plug in both and see them.** `midi_ports_list` shows both ports by name; flag each `music` (and `mpe`),
   connect a track with `midi_track_connect_input`, and the track sounds when played.
2. **C2, capture what each one sends.** With `midi_monitor_get` attached, play one note, a chord, a full slide, a
   pressure press and release, and five or more notes at once. Note per controller: the channels used, the bend
   range it really sends (and whether it sends RPN 0, on which channels), whether slide starts at 64 or at the
   finger, whether pressure returns to 0, whether it sends the configuration message (at power-on or on a mode
   change, on which port), and the latency. These fill the presets file (A4).
3. **C3, agree the zone and range.** Set the track with `track_set_mpe` to the controller's zone, members and
   ranges. Check by ear that an instrument which follows the configuration message
   switches into MPE from the engine's setup alone; play four fingers, record, play back, save, close and reopen,
   and listen for drift, flicks at note starts (B4(c) should have removed them on live input), stuck notes after a
   locate, and a sustain pedal held at the very start of play (the open transport-start problem). On a real
   Audio Unit instrument, read the `supportsMpe` hint.
4. **C4, listen to each instrument** from the install list with each controller: per-note bend, pressure and
   slide do what the maker says, and how it feels.

C5 (the feel of the note editor) waits for B5.
