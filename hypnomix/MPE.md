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
  emit a value at the region start. A Linear controller list (every CC but 74 in the harness) with two points
  emits an extrapolated value at the region start too, e.g. a stray CC 6 (data entry) before the setup: A2 should
  write Discrete for every controller, not only bend, pressure and CC 74 (found with `setup_spaced`).
- **Setup order (fixed by B4(a)).** Same-tick controllers came out sorted by controller number (CC 6 and 38 before
  CC 100 and 101), both on playback and in the file the engine writes back on save, so the configuration message
  and RPN 0 arrived in the wrong order. They now keep the order they were written in.
- **Collapsed setup (new finding).** A controller keeps one value per tick per channel. The global channel's
  configuration message (CC 101 0, CC 100 6, CC 6 members) and its own RPN 0 at the same tick share CC 100, 101
  and 6, so the configuration message is lost: only the RPN 0 values survive. A clip cannot carry its own MPE
  setup in one burst; the engine has to send it (B3).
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

Missing: no per-note data or note editor; CLAP not hosted; VST3 note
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
  the burst (its reset all controllers would otherwise clear the global channel's). Turning MPE off, or moving to the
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
no burst (only real locates do); at session start the burst is sent more than once (restore, the initial locate),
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
recording another track cannot show the order of a one-cycle burst, because a recorded clip keeps one value per
controller per tick and sorts same-tick controllers (B4), and the engine refuses a locate while recording.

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
one tick, told apart from a lost one).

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
| setup_order | setup burst at tick 240, then a note; Discrete | XFAIL collapsed (order, file_order absent) | collapsed needs a model that keeps same-tick values; on an MPE track (B3) the clip's setup is filtered and the engine sends its own |
| setup_spaced | the same, configuration message one tick before the RPN 0s; Discrete for every controller | pass | B4(a) |
| setup_tick0 | the same setup at tick 0, region one bar in; Discrete | XFAIL collapsed, file_collapsed (file_tick0_lost, tick0_lost, order, file_order absent) | collapsed needs B3 |
| dense16 | 16 channels, 48 points per curve, about 2400 events; Linear | XFAIL glide (truncated absent) | A2 / B3 |
| dense16_discrete | the same with Discrete | pass | (control for A2) |
| dense16_long | 16 channels, 150 points per curve, about 7300 events in 2 s; Discrete | pass | B4(e) |
| record_start_chord | chord at tick 5, region at 0, recorded from 0; 4 takes | pass | B4(b) record-start window |

`record_start_chord` depends on timing: a take with no capture latency has an empty window and passes either
way. The summary line says how many takes had latency; if none did, the window policy was not exercised in that
run (it could not be forced on the Dummy backend).

## B4: keeping MPE data in order (branch `mpe-order`)

Small engine fixes, each its own commit, each worth sending upstream (none is MPE-specific). Verified with the
loopback harness on the Dummy backend; (c), the live-input sorter, waits for B1's CoreMIDI order test.

**(a) Same-tick controllers keep their order** (`libs/evoral/Sequence.{h,cc}`). The model keeps each controller in
its own list, and the iterator merged the lists by time only, so same-time controllers came out in `Parameter`
order (type, channel, number): CC 6 and 38 before CC 100 and 101, every channel's RPN before the global
channel's reset. `Sequence` now remembers, for each time at which more than one controller was appended, the order
they were (last) appended in, and the iterator breaks ties by it. It applies to playback (the playlist render)
and to every rewrite of the file (save, `write_to`, `write_section_to`). Only times with a tie are stored; a
controller repeated at one time counts where it was last (its list keeps that value). Edits that move points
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
Harness: `setup_tick0` keeps its tick-0 setup in the file (`file_tick0_lost` absent); only the collapsed
configuration message is left (`file_collapsed`, B3).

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
recorded one are not captured at all). Harness: `record_start_chord` now expects pass; the Dummy backend showed no
capture latency in these runs, so the window was not exercised (see results).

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

## Build plan status (engine steps)

| Step | What | Status |
|---|---|---|
| A1 | This loopback harness | done (branch `mpe-harness`) |
| B1 | MIDI input: list ports, flag an MPE controller, connect it to a track; CoreMIDI virtual-source test | engine side done (branch `mpe-input`); the page's MIDI inputs panel and the Python fallback wait for the package |
| B2 | Per-note monitor (input tap, MCP read-out, page panel) | tap and MCP tool done (branch `mpe-input`); the page panel waits for the package |
| B3 | Track MPE mode: zone and ranges saved per track; Discrete lists on capture; the engine sends the setup in order | done (branch `mpe-track`; `mpe_track_test.py`) |
| B4 | Small ordering fixes: (a) same-tick ties by original order, (b) tick-0 loss and record-start policy, (c) live-input sorter (B1's test: needed, see "Live input order"), (d) two state-tracker bugs, (e) truncation with Linear lists | (a), (b), (d), (e) done (branch `mpe-order`); (c) to do |

The Python-side steps (A2 to A8: Discrete fix command, scan checks, presets, docs, import, generated parts,
instrument matrix) live in the HypnoMix package, not in this fork.

What only the owner can check, with the real controllers: that both appear and play (needs B1), what each one
really sends (channels, bend range, slide start, pressure release, configuration message, latency; needs B2),
that the controller and the instrument agree on zone and range with no drift after a save and reopen (B3 is in: set
the track's zone and ranges to the controller's, and check by ear that the instrument switches into MPE from the
engine's setup alone, the Audio Unit hint on a real AU instrument, and that nothing sticks after a locate),
and how each instrument sounds and feels.
