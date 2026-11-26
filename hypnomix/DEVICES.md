# The hypnomix devices in Hypnomix (Ardour)

hypnomix's Max for Live devices (and their REAPER ports) and what replaces each in this fork.

| Live (M4L) | REAPER port | Hypnomix (this fork) | state |
|---|---|---|---|
| HypnomixProbe (`hypnomix/app/probe.py`) | `jsfx/hypnomix_probe.jsfx` | **Hypnomix Probe**, Lua DSP `share/scripts/hypnomix_probe.lua` | done, tested |
| HypnomixMain: song card + meter | `jsfx/hypnomix_main.jsfx` | **Hypnomix Main**, Lua DSP `share/scripts/hypnomix_main.lua` | done, tested |
| HypnomixMain: Build chain | `masterchain.lua` Build | Lua action **Hypnomix: Build mastering chain** (`hypnomix_master_chain.lua`), or `hypnomix/tools/hypnomix_devices_mcp.py build` over MCP | done (headless test); the MCP script is not run against a live session yet |
| HypnomixMain: Match target | `masterchain.lua` Match | Lua action **Hypnomix: Match target (one round)** (`hypnomix_match_target.lua`), or `hypnomix_devices_mcp.py match` (automatic rounds) | Lua action done, tested; the MCP script not run live |
| Utility "Bass Mono" stage | JS M/S + ReaEQ | **Hypnomix Bass Mono**, Lua DSP `hypnomix_bass_mono.lua` | done, tested |
| HypnomixMain: Save chain | FXChains/hypnomix | (not yet) | see below |
| HypnomixMain: Record and review before export | bridge records + renders | (not yet) | see below |
| Hypnomix (Review device, `app/device.py`) | `review.py` + A/B panel | the Hypnomix panel (`gtk2_ardour/hypnomix_panel.cc`) and the stage-2 web UI's Review view | partly: see below |
| Hypnomix Align (`app/aligndevice.py`) | Align panel (`reaper/align.py`) | the web UI / panel (not yet) | see below |

## Hypnomix Probe and Hypnomix Main

Lua DSP processors, so they appear in the plug-in list as "Hypnomix Probe" and "Hypnomix Main" (category
Analyser) and their settings are saved in the session. Audio passes through untouched (Main applies "Match gain
dB" after measuring, for A/B; leave it at 0).

- **Put them** last on a track / the master, before the fader (MCP `plugin_add_by_plugin_id` with no position
  does exactly that). Like the Live probe they hear the track after its plug-ins and before the fader and pan:
  readers add the fader (`track_get_fader`).
- **Inputs** (saved in the session): Probe: What it is (20 roles), Priority, Protect; Main: Genre, Key, Scale,
  Limiter (clean/punch/loud), Target LUFS, Ceiling dBTP, Amount %, Match gain dB. The same menus as Live/REAPER.
- **Readings** (output controls, refreshed every 100 ms block): Block (a counter: a new value means a new block),
  Playing, Position s, Momentary / Short-term / Integrated LUFS (BS.1770 K-weighting; integrated is gated, -70
  absolute / -10 relative, from a 0.1 LU histogram, since the transport last started), Peak dBFS (sample),
  True peak dBTP (estimated: the sample peak and three fractional-delay phases, 2nd-order Thiran all-passes; within
  0.3 dB on a 12 kHz worst case), Max true peak dBTP (since start), RMS dBFS, Crest dB, Correlation, Low
  correlation (<120 Hz), Side vs mid dB, Sub … Air dB (8 bands of the mid; these seven are over the last 3 s),
  then **raw kL … b7**: the 20 values of the last block, exactly what the Live and REAPER probes send (same
  K-weighting coefficients, same 3rd-order crossovers at 60 120 250 500 2k 4k 8k Hz), and Native meter.
  Main adds "Short-term vs target LU" and "Max true peak vs ceiling dB".
- **Reading them**: MCP `plugin_get_description {id, pluginIndex}`: parameters with `isOutput: true`, value in
  `currentValue` (this branch fixes `mcp_http_server.cc`, which reported 0 for every output port). In Lua:
  `proc:to_insert():plugin(0):get_parameter(i)`.
- **Mono tracks** are measured as both channels (as Live plays a mono clip), so loudness matches the other probes.
- **CPU**: the measuring is `ARDOUR::DSP::HypnomixMeter` (`libs/ardour/hypnomix_meter.cc`, bound to Lua): 0.4 %
  of one M1 Max core per instance at 1024/48k (85 us per period, LuaProc's own overhead included; the C++ alone is
  ~37 us). On an Ardour without that class (the current dist bundle, stock Ardour) the same scripts fall back to
  Ardour's general helpers and give the same numbers (checked against each other to 0.1 %) at ~5.5 % per instance:
  fine for Main, too much for a probe on every track. Ship the fork's libardour with the scripts.

## The mastering chain

Ardour's own plug-ins before Hypnomix Main on the master, every gain at 0 dB, following the card's ceiling and
limiter character at build time:

| stage | Live | Ardour |
|---|---|---|
| Low cut 25 Hz | EQ Eight band 1 | ACE High/Low Pass Filter (12 dB/oct) |
| Tone | EQ Eight (shelves 90 Hz / 10 kHz, bells 300 Hz / 3 kHz) | ACE EQ, the same, bands 3 and 4 off |
| Glue | Glue Compressor 2:1, 30 ms, -12 dB, Range 3 dB | ACE Compressor (stereo) 2:1, 30 ms (10 loud), 150 ms, -12 dB, knee 2; **no Range** |
| Tame | Multiband Dynamics (off) | **left out**: Ardour ships no multiband |
| Warmth | Saturator (off) | **left out**: Ardour ships no saturator |
| Width | Utility bass mono 120 Hz | Hypnomix Bass Mono (LR4 side high-pass + matching mid all-pass) |
| Drive | (Limiter's gain) | ACE Amplifier: what Match target turns |
| Limiter | Limiter, true-peak ceiling | x42-limiter (dpl) when installed (untested: not installed here; its control labels are guessed and a mismatch is reported, not set), else ACE Compressor 20:1, 0.1 ms, threshold = ceiling: **not a brickwall**; Main's "Max true peak vs ceiling dB" shows any overs |

Match target (Lua action): one round per press while the loudest part plays: Main's short-term loudness plus the
master fader against Target LUFS; Drive moves by the difference (at most 6 dB), on target within 0.4 LU; it refuses
a second press within 3 s of a change. Tested headless: -18.3 → -14.0 LUFS in one move. The MCP script does the
REAPER-style automatic version (plays, 8 s gated per round, 4 rounds).

## Not covered yet, and where it belongs

**Review device (`app/device.py`)** vs the Hypnomix panel:

1. Jump: the panel only moves the playhead. Missing: select the finding's track, put the loop range around the
   spot (without switching looping on), and select the region under it. Belongs in
   `HypnomixPanel::selection_changed` (Editor selection + `Session::locations()->auto_loop_location`), and for the
   web UI as MCP calls (`track_select`, `markers_set_auto_loop_samples`, `transport_locate_sample`).
2. Prev / Next / Next open and the "Brace on/off" toggle: buttons in the panel (the list selection covers Prev/Next).
3. "Show in Live" from the web app (the app moves the DAW): the app's Review view through MCP, as in 1.
4. Before / after players and the "App" button: the panel has no audio players; the web UI's Review view does.
5. The A/B row (abset): A · now / B · fix switching of the finding's plug-ins or tracks while playing, Blind X/Y
   with the choice recorded (blind.json), and Match on/off. Needs an Ardour abset in the hypnomix toolkit (a
   snapshot with both versions, switched with `plugin_set_enabled` / `track_set_mute` over MCP); Match is in place:
   Hypnomix Main's "Match gain dB".
6. Float window: not needed in the sidebar (the panel could become a detachable tab).

**HypnomixMain buttons**:

7. Record and review before export: record the master in real time while every probe listens, then the review
   (loudness/true peak vs the card, live findings, qc, translate, master --plan). Belongs in the web UI (a Record
   button) with an Ardour side that captures the master (a hidden track fed from the master, or a range export)
   and a hypnomix reader that polls the probes over MCP (below).
8. Save chain / chain templates (`~/.hypnomix/master-chains`): Ardour can save the master's plug-ins as a route
   template; a Lua action "Hypnomix: Save mastering chain" or the MCP script should write the chain JSON.
9. Following the card after the build (ceiling → limiter, character → release / attack when the card changes):
   now only at build time. A Lua session script, or the app watching Main over MCP.

**The hypnomix toolkit side (not in this fork)**:

10. `hypnomix probe status/listen` for Ardour: an `hypnomix/ardour/probes.py` like `reaper/probes.py` that polls
    every Probe/Main's raw values over MCP at 10 Hz (`Block` says which are new) and feeds the same Hub, adding
    the fader and pan. Polling can miss a block at 10 Hz; a meter WebSocket (PLAN.md stage 2) would not.
11. `scan` reading the cards from the `.ardour` file: the Lua processors' input values are in the session XML
    (the Processor's Parameter nodes); the Ardour reader should read them as `probe.read_cards` does for Live.
12. `probe insert` for Ardour: `hypnomix_devices_mcp.py probes` does it live; an offline .ardour writer does not exist.

**Align device (`app/aligndevice.py`)**: none of it yet. Guide / parts from the selected tracks, range from the
loop range, protect spans and sync points from the playhead, the dials (Tight, Pitch, Vibrato, Formant), presets,
Align (runs `hypnomix alignset` through the app), Write set (timing as region edits in a new snapshot: needs an
Ardour writer for alignset's result in the toolkit, where Live gets warp markers), Open set, and Place (rendered
pitch/formant files on new tracks under the originals, originals muted: MCP has the region and track tools but
no import tool on this branch). Belongs in the web UI's Align view, with the panel as the in-Ardour surface.

## Tests

`hypnomix/tests/test_lua_meters.py` runs `hypnomix/tests/meters_test.lua` in Ardour's Lua interpreter on the Dummy
backend (sine inputs) and checks the readings against a numpy port of the hypnomix meter, the chain order, the
rebuild, Match target, Bass Mono and the true peak, and reports the CPU:

```
/Users/nicholasbradfield/hypnomix/.venv/bin/python hypnomix/tests/test_lua_meters.py              # dist bundle's interpreter
HM_LUA=build /Users/nicholasbradfield/hypnomix/.venv/bin/python hypnomix/tests/test_lua_meters.py # this tree's build
```
