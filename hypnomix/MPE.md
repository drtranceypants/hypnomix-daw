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

Missing: no MIDI input path for a controller (no
port list, no flags, no track connection over MCP); no per-note data or note editor; CLAP not hosted; VST3 note
expression not implemented; the AU host never asks an instrument whether it supports MPE.

Not shown by the harness (it goes port to port inside the engine, with no CoreMIDI and no real timing): whether
the backend's same-timestamp sorter puts a note-on ahead of its own bend on live input (B1's CoreMIDI test), the
controller replay on locate, and anything about the two controllers themselves.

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
the rewritten file `file_order`, `file_tick0_lost`.

Each scenario has an expected verdict. A known defect is an expected failure (XFAIL): the scenario must fail and
its failure must include the named tags. When a fix lands the scenario passes, the harness reports XPASS (a
mismatch, non-zero exit) naming the step, and the fix's commit flips `expect` to `pass`. Exit status 0 means
every scenario matched its expectation.

| Scenario | What | Expected today | Flips with |
|---|---|---|---|
| clean_chord | 4-note chord, 10 points of each curve per note, Discrete | pass | (control) |
| glide | one held note, one initial bend, reset after; Linear | XFAIL glide | A2 for this file (new takes already play 1:1: `mpe_track_test.py` glide_take) |
| glide_discrete | the same with Discrete | pass | (control for A2) |
| setup_order | setup burst at tick 240, then a note; Discrete | XFAIL order, collapsed, file_order | B4(a) for order; on an MPE track (B3) the clip's setup is filtered and the engine sends its own |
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
| B1 | MIDI input: list ports, flag an MPE controller, connect it to a track; CoreMIDI virtual-source test | not started |
| B2 | Per-note monitor (input tap, MCP read-out, page panel) | not started |
| B3 | Track MPE mode: zone and ranges saved per track; Discrete lists on capture; the engine sends the setup in order | done (branch `mpe-track`; `mpe_track_test.py`) |
| B4 | Small ordering fixes: (a) same-tick ties by original order, (b) tick-0 loss and record-start policy, (c) live-input sorter (only after B1's test), (d) two state-tracker bugs, (e) truncation with Linear lists | not started |

The Python-side steps (A2 to A8: Discrete fix command, scan checks, presets, docs, import, generated parts,
instrument matrix) live in the HypnoMix package, not in this fork.

What only the owner can check, with the real controllers: that both appear and play (needs B1), what each one
really sends (channels, bend range, slide start, pressure release, configuration message, latency; needs B2),
that the controller and the instrument agree on zone and range with no drift after a save and reopen (B3 is in: set
the track's zone and ranges to the controller's, and check by ear that the instrument switches into MPE from the
engine's setup alone, the Audio Unit hint on a real AU instrument, and that nothing sticks after a locate),
and how each instrument sounds and feels.
