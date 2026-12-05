# The hypnomix devices in Hypnomix (Ardour)

hypnomix's Max for Live devices (and their REAPER ports) and what replaces each in this fork.

| Live (M4L) | REAPER port | Hypnomix (this fork) | state |
|---|---|---|---|
| HypnomixProbe (`hypnomix/app/probe.py`) | `jsfx/hypnomix_probe.jsfx` | **Hypnomix Probe**, Lua DSP `share/scripts/hypnomix_probe.lua` | done, tested |
| HypnomixProbe (`hypnomix/app/probe.py`) | `jsfx/hypnomix_probe.jsfx` | **Hypnomix Probe (LV2)** `urn:hypnomix:probe` (`libs/plugins/hx-probe.lv2`) | done, tested offline |
| HypnomixMain: song card + meter | `jsfx/hypnomix_main.jsfx` | **Hypnomix Main**, Lua DSP `share/scripts/hypnomix_main.lua` | done, tested |
| HypnomixMain: Build chain | `masterchain.lua` Build | Lua action **Hypnomix: Build mastering chain** (`hypnomix_master_chain.lua`), or `hypnomix/tools/hypnomix_devices_mcp.py build` over MCP | done (headless test); the MCP script's `build` is run against the engine by `devices3_engine_test.py` |
| HypnomixMain: Match target | `masterchain.lua` Match | Lua action **Hypnomix: Match target (one round)** (`hypnomix_match_target.lua`), or `hypnomix_devices_mcp.py match` (automatic rounds) | Lua action done, tested; the MCP script not run live |
| Utility "Bass Mono" stage | JS M/S + ReaEQ | **Hypnomix Utility** LV2 (`libs/plugins/hx-utility.lv2`), else Lua `hypnomix_bass_mono.lua` | done, tested offline |
| Live's Utility (gain, width, mono, bass mono, polarity, DC, balance, mute) | JS: Stereo Field Manipulator etc. | **Hypnomix Utility** LV2 `urn:hypnomix:utility` | done, tested offline |
| Live's Limiter (true peak) | ReaLimit (sample peak) | **Hypnomix Limiter** LV2 `urn:hypnomix:limiter` (`libs/plugins/hx-limiter.lv2`) | done, tested offline |
| Live's EQ Eight low cut / high cut (12, 48 dB/oct) | ReaEQ high/low pass | **ACE EQ** (`libs/plugins/a-eq.lv2`): High Pass and Low Pass bands, 12 / 24 / 48 dB/oct, appended ports | done, tested offline and in the engine |
| Live's Glue Compressor (Range, release Auto, Dry/Wet) | ReaComp | **ACE Compressor** (`libs/plugins/a-comp.lv2`, mono and stereo): Range, Auto Release, Mix, appended ports | done, tested offline and in the engine |
| Live's Saturator (Soft Sine, Analog Clip, Hard Clip, Dry/Wet) | JS saturation | **Hypnomix Saturator** LV2 `urn:hypnomix:saturator` (`libs/plugins/hx-saturator.lv2`), 4x oversampled | done, tested offline and in the engine |
| Live's Auto Filter (LP/HP/BP/Notch, 12/24 dB/oct, Drive, LFO, Envelope) | ReaEQ / JS filter | **Hypnomix Filter** LV2 `urn:hypnomix:filter` (`libs/plugins/hx-filter.lv2`), trapezoidal SVF | done, tested offline |
| Live's Chorus-Ensemble | — | **Hypnomix Chorus** LV2 `urn:hypnomix:chorus` (`libs/plugins/hx-chorus.lv2`), 2/3-voice cubic delay | done, tested offline |
| Live's Phaser-Flanger | — | **Hypnomix Phaser** LV2 `urn:hypnomix:phaser` (`libs/plugins/hx-phaser.lv2`), 2-12 all-pass stages + flanger | done, tested offline |
| Live's Multiband Dynamics (3-band upward/downward) | JS / ReaXcomp | **HypnoMix Multiband** LV2 `urn:hypnomix:multiband` (`libs/plugins/hx-multiband.lv2`), 3-band LR4 | done, tested offline |
| Live's Redux (bit depth, downsample, soft/hard, pre/post filter) | JS bitcrusher | **Hypnomix Redux** LV2 `urn:hypnomix:redux` (`libs/plugins/hx-redux.lv2`), zero latency | done, tested offline |
| Live's Overdrive / Pedal / Erosion-style grit | JS overdrive/distortion | **Hypnomix Drive** LV2 `urn:hypnomix:drive` (`libs/plugins/hx-drive.lv2`), 4x oversampled | done, tested offline |
| Live's Reverb (pre-delay, size, decay, cuts, damping, diffusion, ER, width, freeze, dry/wet) | — | **Hypnomix Reverb** LV2 `urn:hypnomix:reverb` (`libs/plugins/hx-reverb.lv2`), 8-line FDN, zero latency | done, tested offline |
| Live's Reverb | ReaVerbate / Dragonfly | **Dragonfly Reverb** LV2 (Hall, Room, Plate, Early Reflections), headless DSP-only bundle (`hypnomix/build_dragonfly.sh`) | done, tested in the engine |
| Live's Chord, Scale, Arpeggiator | MIDI JSFX | **HypnoMix Chord** (`share/scripts/hx_chord.lua`), **HypnoMix Scale** (`share/scripts/hx_scale.lua`), and shipped Lua arpeggiators (`simple_arp.lua`, `barlow_arp.lua`, `raptor_arp.lua`) | done, tested |
| De-essing (split-band sibilance control) | JS de-esser | **HypnoMix De-esser** LV2 `urn:hypnomix:deess` (`libs/plugins/hx-deess.lv2`), zero-latency split-band | done, tested offline and in the engine |
| Live's Simpler (classic / one-shot / slice) | ReaSamplOmatic5000 | **HypnoMix Simpler** LV2 `urn:hypnomix:simpler` (`libs/plugins/hx-simpler.lv2`, shared core `libs/plugins/shared/hx_sampler_core.h`): Classic, One-Shot and Slice modes, start/end, crossfaded loop, ADSR, LP/HP/BP filter, glide, up to 16 voices, slice count + base note; sample `urn:hypnomix:simpler:sample` via `patch:Set` / MCP `plugin_set_file` (confirmed through the notify port) | done, tested offline and in the engine (`hypnomix/tests/test_hx_simpler.py`). Not covered: Simpler's own warp (the clip-tempo stretch inside the device) |
| Live's Sampler (multi-sample, MPE) | ReaSamplOmatic5000 | **HypnoMix Sampler** LV2 `urn:hypnomix:sampler` (`libs/plugins/hx-sampler.lv2`): one sample or a zone map (`urn:hypnomix:sampler:zones`), amp + mod envelopes, filter with drive, LFO, MPE pitch bend / slide / pressure, chorus and space FX | done, tested offline and in the engine (`hypnomix/tests/test_hx_sampler.py`) |
| Live's Simpler / Sampler (SFZ sample playback) | (none) | **HypnoMix Studio: sfizz** LV2 (`http://sfztools.github.io/sfizz`, pinned submodule `third_party/sfizz-ui` `1.2.3`, with LV2 editor UI) | built & tested on macOS arm64 |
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
| Glue | Glue Compressor 2:1, 30 ms, release Auto, -12 dB, Range 3 dB | ACE Compressor (stereo) 2:1, 30 ms (10 loud), Auto Release, -12 dB, knee 2, Range 3 dB, Mix 100 % (an older ACE Compressor without them: release 150 ms, no Range; the action notes it) |
| Tame | Multiband Dynamics (off) | **HypnoMix Multiband** LV2 (`urn:hypnomix:multiband`) is now built so Tame can be added (wiring it into `hypnomix_master_chain.lua` is a follow-up) |
| Warmth | Saturator, Soft Sine (off) | **Hypnomix Saturator**: Soft Sine, Drive 0 dB, Mix 100 %, added switched off (left out when a build lacks it) |
| Width | Utility bass mono 120 Hz | Hypnomix Utility (bass mono 120 Hz, width 100 %); else Hypnomix Bass Mono (Lua) |
| Drive | (Limiter's gain) | ACE Amplifier: what Match target turns |
| Limiter | Limiter, true-peak ceiling | **Hypnomix Limiter**: ceiling = the card's Ceiling dBTP, release from the character, look-ahead 1.5 ms, True Peak on. Fallbacks when a build lacks it: x42-limiter (dpl) when installed (untested), else ACE Compressor 20:1 (not a brickwall) |

The low cut stays the separate ACE High/Low Pass Filter (so older builds build the same chain); ACE EQ's own High
Pass band now does the same job when one device per stage is wanted, as EQ Eight's band 1 does in Live.

## ACE EQ cuts, ACE Compressor Range / Auto Release / Mix, Hypnomix Saturator

**Old sessions sound the same.** The new controls of ACE EQ and ACE Compressor are appended after every original
port (ACE EQ 26-31; ACE Compressor 14-16 mono, 16-18 stereo), so every original port keeps its index, its
parameter number (`set_processor_param` counts control ports in index order) and its saved value; a session saved
before has no values for the new ones and gets their defaults, which run the original code path. The offline test
compares the output with the plug-in as it was before (commit c05b888357), bit for bit, for several settings while
gains, threshold, makeup and Enable move, mono and stereo, sidechain on and off. Same URIs, minor version 3.

**ACE EQ** (`urn:ardour:a-eq`): High Pass and Low Pass (off), High Pass Frequency (10 Hz-20 kHz, default 30), Low
Pass Frequency (default 18 kHz), High Pass Slope and Low Pass Slope (12, 24 or 48 dB/oct, default 12). Butterworth
cascades of the EQ's own trapezoidal SVF (2, 4 or 8 poles; Q from the Butterworth angles), -3 dB at the set
frequency for every slope, after the shelves and bells, before Master Gain. Switching a band on or off crossfades
over the EQ's usual 25 Hz glide; a slope change fades the band out, switches, and fades it back in; the frequency
glides in the log domain; a band that is off and faded out is not run. Enable off fades both out with the rest.
The inline display draws both bands.

**ACE Compressor** (`urn:ardour:a-comp`, `urn:ardour:a-comp#stereo`): Range (0-60 dB; 60 is "Off"): the most gain
reduction applied, a cap on the gain computer's target before attack/release, so the reduction never passes it
and the inline curve flattens there. Auto Release (off): program-dependent release, the classic two-envelope design:
a fast envelope (the Attack setting, 50 ms release) and a slow one (350 ms attack, 1 s release), the larger wins;
a 30 ms peak recovers 75 % in about 70 ms, two seconds of reduction in about 1.3 s (the Release setting is ignored
while it is on). Mix (0-100 %, default 100): dry/wet with the compressed signal after Makeup, in phase (no
latency); Mix 0 % is the input bit for bit; smoothed (25 Hz, like Makeup). Sidechain and latency unchanged.

**Hypnomix Saturator** (`urn:hypnomix:saturator`, GPLv2+ like its neighbours). Controls: Drive (-12..+36 dB),
Curve (Soft Sine, Analog Clip, Hard Clip), Output (-36..+12 dB), Mix (0-100 %), Enable; output Signal Latency.
Stereo. 4x oversampling: a 193-tap linear-phase Kaiser FIR (beta 7.5) cut at the original Nyquist, polyphase in
and out (every 4th tap from the centre is zero, so 145 multiplies each way); the curves run at the 4x rate and
saturate at -1.5 dBFS with unity small-signal gain (C sin(u/C), C tanh(u/C), clamp to C), so the ringing a
band-limited clip makes stays under 0 dBFS, and a safety knee above -0.92 dBFS backs that up. A 3 Hz DC blocker on
the wet signal; Mix against the dry input delayed by the same 48 samples (reported latency, at every rate), then
Output. Mix 0 % or Enable off is the input delayed by 48 samples, bit for bit. Drive, Output, Mix smoothed (20 ms),
a curve change crossfades over 10 ms. Aliasing against the same curve without oversampling (2.3 kHz sine, 48 kHz):
Hard Clip +12 dB -62 dB vs -37 dB, +24 dB -48 vs -21; Analog Clip +24 dB -62 vs -24. Under 1 % of one core at 48
kHz stereo (0.4-0.8 % measured through the Python host on a busy machine).

**Hypnomix Filter** (`urn:hypnomix:filter`, GPLv2+, `libs/plugins/hx-filter.lv2`). Stereo Auto Filter with zero
latency. Controls: Mode (Low Pass, High Pass, Band Pass, Notch), Slope (12 / 24 dB/oct), Frequency (20 Hz-20 kHz,
log glide), Resonance (Q 0.5-10, self-oscillation capped), Drive (0-24 dB, soft clip before the filter), LFO
Amount (0-4 octaves), LFO Rate (0.05-30 Hz), LFO Sync (off/on, reads host BPM via `time:Position` atom input,
default 120 BPM), LFO Division (4/1..1/32, triplets, dotted), LFO Shape (Sine, Triangle, Square smoothed, Saw),
LFO Stereo Phase (0-180 deg), Envelope Amount (-4..+4 octaves), Envelope Attack (0.5-500 ms), Envelope Release
(5-2000 ms), Mix (0-100 %), Enable. Topology: zero-delay-feedback trapezoidal SVF; 24 dB/oct cascades two sections
with Butterworth-ratio Qs so Q 0.707 sits at -3 dB at the set frequency and -24 dB one octave out. Coefficients
update every 16-sample sub-block, zipper-free; a Mode or Slope change crossfades over 10 ms (no click), and a
change during that crossfade waits for it to end; a NaN or Inf input sample does not leave the filter stuck. Mix
0 % is the input bit for bit. Tested offline by
`hypnomix/tests/test_filter_plugin.py` (run_all `filter_plugin`).

Tested offline by `hypnomix/tests/test_eq_comp_saturator.py` (run_all `eq_comp_saturator`): the bit-identical
old-session checks above; slopes at -3.01 dB at the frequency and within 0.05 dB of the exact bilinear Butterworth
response one octave out (about -12 / -24 / -48 dB), pass band untouched; switches and slope changes without
clicks; Range caps the reduction (1-12 dB, also with Auto Release and the sidechain); Mix 0 % is dry bit for bit and
Mix 50 % is half and half; Auto Release recovers faster after a short peak than after a long passage (manual
release: the same either way); no latency; saturator THD rising with Drive on every curve, the output under 0 dBFS
for every curve at 0 / 12 / 36 dB of drive at 44.1, 48 and 96 kHz (sines from 60 Hz to 17 kHz, loud noise), DC
removed from a clipped asymmetric wave, no zipper, block size does not change a sample, CPU; and the chain's labels
exist with the original controls at their old numbers. In the engine by `hypnomix/tests/devices3_engine_test.py`
(run_all `devices3_engine`): the catalog lists the three plug-ins with the new controls at their defaults, the
saturator reports 48 samples, `hypnomix_devices_mcp.py build` builds the chain (Glue with Range 3 dB and Auto
Release, Warmth switched off), it all comes back after a reopen, and a session file without the new controls
(as one saved before) loads with them at their defaults.

## Hypnomix Redux and Hypnomix Drive (LV2, `libs/plugins/hx-redux.lv2`, `libs/plugins/hx-drive.lv2`)

Plain C, no GUI, no libraries beyond LV2; built and installed via the top `wscript`.

**Hypnomix Redux** (`urn:hypnomix:redux`, zero latency, GPLv2+). Controls: Bit Depth (1–16 bits, default 16), Dither
(TPDF on/off), DC Shift (half-LSB mid-riser shift on/off), Downsample (factor 1–200, default 1), Mode (Hard =
sample-and-hold, Soft = sample-and-hold followed by a 2-pole Butterworth low-pass at 0.45 * rate / factor), Pre
Filter (20–20000 Hz 2-pole LPF), Post Filter (20–20000 Hz 2-pole LPF), Dry/Wet (0–100 %), Enable. Dry/Wet 0 % or
Enable off passes the input through bit for bit.

**Hypnomix Drive** (`urn:hypnomix:drive`, 4x oversampled, 48 samples reported latency, GPLv2+). Controls: Drive
(0–48 dB), Tone (-12..+12 dB tilt around 1 kHz), Band Low (20–2000 Hz input HPF), Band High (500–20000 Hz input LPF),
Type (Overdrive, Distortion, Fuzz — three asymmetric waveshapers that produce even and odd harmonics), Dynamics
(0–100 % post-shaper 4:1 compression), Output (-36..+12 dB), Dry/Wet (0–100 %), Enable; output Signal Latency.
Reuses the 193-tap linear-phase Kaiser (beta 7.5) polyphase FIR 4x oversampler, 3 Hz DC blocker, and safety knee from
Hypnomix Saturator so output stays under 0 dBFS at max drive and Dry/Wet 0 % equals the delayed input bit for bit.

A filter that is off (Pre/Post Filter at 20000 Hz, Band High at 20000 Hz) keeps the state it would settle to, so
switching it on mid-signal does not click.

Tested offline by `hypnomix/tests/test_redux_drive_plugins.py` (run_all `redux_drive_plugins`).

**Hypnomix Reverb** (`urn:hypnomix:reverb`, `libs/plugins/hx-reverb.lv2`, plain C, GPLv2+). An 8-line Feedback Delay
Network with a normalized 8x8 Hadamard feedback matrix, 4-stage input diffusion all-passes per channel, 6-tap stereo
early reflections, per-line frequency-dependent decay (exact mid-band RT60 with high damping frequency/ratio and low
damping ratio), subtle LFO delay modulation, 12 dB/oct Butterworth input low/high cuts, 0-250 ms pre-delay on the wet
path, stereo width, lossless Freeze, Dry/Wet (0 % is dry bit for bit), and Enable. Zero latency. Control moves glide
(Size over about 80 ms, the rest over about 15 ms), so moving Size, Decay, damping or Freeze does not click. Tested offline by
`hypnomix/tests/test_reverb_plugin.py` (run_all `reverb_plugin`).

## Hypnomix Utility and Hypnomix Limiter (LV2, `libs/plugins/hx-*.lv2`)

Plain C, no GUI, no libraries beyond LV2; built and installed like the ACE plug-ins (top `wscript` children list).

**Hypnomix Utility** `urn:hypnomix:utility`, latency 0. Controls: Gain (-70..+35 dB), Width (0-200 %), Mono, Bass
Mono, Bass Mono Frequency (20-500 Hz, default 120), Phase Invert L / R, DC Filter (5 Hz), Mute, Balance, Enable.
Flow: polarity → DC → mid/side → bass mono (side through a Linkwitz-Riley 24 dB/oct high-pass, mid through the
matching 2nd-order all-pass, so LP4 + HP4 = AP2 and above the crossover mid and side share the same phase: the
highs keep their image and their magnitude, one all-pass common to L and R) → width → balance → gain → mute. Every
control is smoothed (10 ms one-pole that lands exactly on its target: width 0 gives L == R bit for bit), switches
crossfade, the crossover glides in the log domain.

**Hypnomix Limiter** `urn:hypnomix:limiter`. Controls: Gain (-12..+24 dB into the limiter), Ceiling (-12..0 dBTP),
Release (5-1000 ms), Lookahead (0.5-10 ms, default 1.5), True Peak (on), Enable; outputs Gain Reduction and the
latency (10 + lookahead samples - 1, reported to Ardour). Stereo-linked. Detection: 4x polyphase windowed-sinc
(81 taps, Kaiser 5, the filter `resample_poly(.., 4, 1)` uses, which is how hypnomix measures dBTP); each sample's
peak includes the inter-sample points on both sides; required gain → running minimum over the lookahead →
release follower → box filter over the lookahead. The box of a held minimum can never exceed the gain the peak
needs, so the ceiling holds by construction (aimed 0.05 dB under the setting for the gain moving inside the
interpolator's span). Bypass keeps the latency.

**HypnoMix Multiband** `urn:hypnomix:multiband` (`libs/plugins/hx-multiband.lv2`), latency 0. Stereo 3-band
upward/downward dynamics processor. Two Linkwitz-Riley 24 dB/oct crossovers (`xover_low` 20-4000 Hz, default 120;
`xover_high` 100-18000 Hz, default 2500) using RBJ Butterworth LP2 cascades with matching 2nd-order all-pass
compensation (`LP4 + HP4 = AP2`, and Low passed through `AP2(f2)`) so all bands sum with flat magnitude and pure
all-pass phase. Per band (Low, Mid, High): Above Threshold (-60..0 dB) + Above Ratio (1..100:1 downward
compression), Below Threshold (-80..0 dB, held at or under Above Threshold as in Live) + Below Ratio
(0.1..10:1; > 1 upward compression, < 1 downward expansion), Attack (0.1-200 ms), Release (10-2000 ms), Gain (-36..+36 dB),
Solo, Bypass. Crossover moves glide over about 30 ms, stepped every 16 samples, so they do not ring at any block
size. Global: Amount (0-100 %,
scales every ratio toward 1), Time Scale (10-1000 %), Output (-36..+36 dB), RMS/Peak detection, Enable; output
control ports for per-band Gain Reduction (`low_gr`, `mid_gr`, `high_gr`). Tested offline by
`hypnomix/tests/test_multiband_plugin.py` (run_all `multiband_plugin`).

Why not x42-limiter (dpl, GPLv2+, license-compatible): vendoring it means downloading and carrying its source and
its C++ resampler, which was not approved for this branch; the ACE-style limiter is ~400 lines of C in the tree's
own style, with the ports the toolkit needs, measured against the toolkit's own true-peak meter. x42 stays the
action's fallback when a user has it installed.

Tested offline (`hypnomix/tests/test_mastering_plugins.py`, the binaries through `hypnomix/tests/lv2host.py`, the
same run() calls Ardour makes): Utility default transparent (< 1e-6), width 0 exact mono, width 200 doubles the
side, bass mono on the Hollow stems (side under 60 Hz -20 dB or more, output above 1 kHz equal to the shared
all-pass of the input within -60 dB, per-channel level above 1 kHz within 0.01 dB, side/mid ratio unchanged),
crossover moves, polarity/gain/balance/mute/DC, no zipper on jumps, CPU. Limiter: latency reported and equal to the
output delay, true peak <= ceiling + 0.1 dB on hard sines (fs/4 at 45 degrees, 7.35, 15, 19 kHz) with +12 dB of
gain, on clicks + noise at every lookahead, while every control moves, on the Hollow stems summed (+6 dB into
-1 dBTP: -1.044 dBTP) and on the Hollow remix master (+4 / +8 dB into -1 dBTP: -1.044; into -2: -2.044), measured
with hypnomix's `dsp.true_peak`; identical output for 1- and 1024-sample blocks; a click already inside the look-ahead when Lookahead changes (longer or shorter) stays under the ceiling (the samples still waiting are re-detected; the change itself skips or repeats a few samples as the latency moves). In Ardour: `HM_LUA=build
test_lua_meters.py` builds the chain in this build's luasession and gets Hypnomix Utility and Hypnomix Limiter
(Match target still lands on -14 LUFS through them); lilv's `lv2info` / `lv2_validate` read both bundles cleanly.

AAC (memory: masters clipped after AAC): the limiter holds the FILE's true peak; encoding still adds overs. Hollow
remix master limited to -1 dBTP: -0.44 dBTP after AAC 256 (afconvert); to -2 dBTP: -1.59. So a -1 dBTP ceiling
alone is not codec-safe on these masters: keep `translate --preview` / master's codec check, or use -2.

Match target (Lua action): one round per press while the loudest part plays: Main's short-term loudness plus the
master fader against Target LUFS; Drive moves by the difference (at most 6 dB), on target within 0.4 LU; it refuses
a second press within 3 s of a change. Tested headless: -18.3 → -14.0 LUFS in one move. The MCP script does the
REAPER-style automatic version (plays, 8 s gated per round, 4 rounds).

## Hypnomix Chorus and Hypnomix Phaser (LV2, `libs/plugins/hx-chorus.lv2`, `libs/plugins/hx-phaser.lv2`)

Plain C, stereo, zero latency, smoothed controls, tempo sync from `time:Position` (as `a-delay.c` reads it); built and
installed via the top `wscript`.

**Hypnomix Chorus** `urn:hypnomix:chorus`: Mode (Chorus = 2 modulated delay voices, Ensemble = 3 voices 120° apart,
Vibrato = single voice wet only), Delay (1–30 ms, 4-point Catmull-Rom cubic fractional interpolation), Rate (0–20 Hz)
or Sync BPM with Sync Division (1/1 to 1/32), Amount (0–100 %), Feedback (-95..+95 % with polarity and soft limiting),
Width (0–200 % on the wet signal), Warmth (0–100 % one-pole low-pass on the wet signal), Dry/Wet (0–100 %, 0 %
bit-identical dry in Chorus/Ensemble), Enable.

**Hypnomix Phaser** `urn:hypnomix:phaser`: Mode (Phaser or Flanger). Phaser mode cascades 2–12 first-order all-pass
stages (even counts) around Center Frequency (20–10000 Hz) with Spread (0–100 %), Feedback (-95..+95 % with soft
limiting), LFO Rate / Sync BPM / Sync Division, LFO Amount (0–100 %), Stereo Offset (0–180°). Flanger mode uses a
cubic-interpolated short delay (0.1–10 ms) with Feedback (-95..+95 %). Dry/Wet (0–100 %, 0 % bit-identical), Enable.

Changing Mode (either plug-in) crossfades over 10 ms, and changing Stages briefly dips the phaser's wet signal (5 ms
out, 5 ms in), so neither switch clicks.

Tested offline (`hypnomix/tests/test_modulation_plugins.py`, run_all `modulation_plugins`): chorus impulse response taps
at set delay (within 1 sample at rate 0) and LFO sweep at set rate/amount; vibrato wet-only; phaser N/2 notches near
expected all-pass frequencies with feedback deepening peak-to-notch contrast; flanger comb spacing = 1/delay; synced
LFO period matches 120 and 90 BPM divisions; Dry/Wet 0 % bit-identical; stable at max feedback; no click on a
Mode or Stages change; no subnormal tail after max feedback; CPU bound.

## MIDI Effects (HypnoMix Chord, HypnoMix Scale, Arpeggiators)

Lua DSP MIDI processors (`category: "midi_effect"` in MCP `plugin_list_available`) that can be inserted pre-instrument on any MIDI track (`plugin_add_by_plugin_id` with `position: 0`):

- **HypnoMix Chord** (`share/scripts/hx_chord.lua`): adds up to 6 semitone intervals (`Shift 1`..`Shift 6`, -36..+36, 0 = off), each with a velocity scale (`Vel 1`..`Vel 6`, 0..2), plus `Bypass`. Uses per-channel reference-counted note-off tracking so overlapping input notes and mid-note parameter changes never leave hanging notes.
- **HypnoMix Scale** (`share/scripts/hx_scale.lua`): snaps incoming MIDI notes to `Root` (C..B) and `Scale` (Chromatic/Off, Major, Minor, Dorian, Phrygian, Lydian, Mixolydian, Locrian, Harmonic Minor, Major Pentatonic, Minor Pentatonic) with `Direction` (Nearest, Down, Up) and `Bypass`. Tracks each active input note's mapped output note with reference counting so note-offs always match even if the scale changes mid-note.
- **Arpeggiators**: the shipped Lua DSP arpeggiators (`simple_arp.lua`, `barlow_arp.lua`, `raptor_arp.lua`) are also surfaced with `category: "midi_effect"` in `plugin_list_available`.

## HypnoMix De-esser (LV2, `libs/plugins/hx-deess.lv2`)

**HypnoMix De-esser** `urn:hypnomix:deess`, latency 0. Controls: Frequency (4-10 kHz, default 6.5 kHz), Threshold
(-60..0 dB, default -30), Range (0-24 dB, default 8), Release (20-200 ms, default 60), Wide (off), Listen (off),
Enable (on); output Gain Reduction (dB). Stereo-linked.

Flow: detector band-pass (0.8x to 1.6x Frequency, clamped below 0.45x sample rate; 4th-order Butterworth TPT SVF
high-pass + 2nd-order low-pass) → stereo-linked peak follower (1 ms attack, adjustable release) → 4:1 gain computer
above Threshold, capped at Range. In split-band mode two cascaded 2nd-order Cytomic Butterworth TPT SVF dynamic
high-shelves (each at half the dB, `sqrt(g)`, with `gs = tan(pi * fc / fs) * sqrt(A)` at `0.65x Frequency`) attenuate
the sibilant band cleanly without sliding the corner down into the vocal body (bit-exact passthrough when no reduction
is active; a shelf replaces `x + (g - 1) * HP` because a 2nd-order HP in that formula boosts up to ~+1.8 dB near the
corner, while the shelf never boosts). Wide applies `g` to the full signal; Listen solos the detector band. Frequency
(log domain) and Threshold smooth over 20 ms; Enable, Wide and Listen crossfade over 10 ms. Mapping the app's `deess`
device or fix chain onto it is a follow-up.

Tested offline (`hypnomix/tests/test_deess_plugin.py`, run_all `deess_plugin`): bit-exact bypass and below-threshold
passthrough, >= 4 dB sibilance reduction on 7 kHz bursts capped within Range + 0.5 dB while a 1 kHz tone moves
< 0.2 dB (< 1 dB at Range 24 with Frequency 4 or 6.5 kHz; 2 kHz drops < 2 dB at 6.5 kHz / Range 24), Wide attenuates the full signal, Listen isolates the detector band (> 30 dB attenuation below 2 kHz),
Gain Reduction meter within 1 dB of measured band drop, zero latency, bit-identical 1- vs 1024-sample blocks,
60 s noise stability at 44.1 / 48 / 96 kHz, CPU well under real time; optional `--engine` smoke checks catalog
discovery and insertion on an audio track.

## Hypnomix Probe (LV2, `libs/plugins/hx-probe.lv2`)

Plain-C LV2 stereo track analyser (`urn:hypnomix:probe`, GPLv2+, zero latency, bit-exact pass-through), built on the
shared header-only meter core (`libs/plugins/shared/hx_meter.h`). Both the Lua DSP **Hypnomix Probe** and the LV2
**Hypnomix Probe (LV2)** exist side by side; the LV2 device lets session writers insert a plain LV2 processor without
Lua session-file wiring.

- **Name**: `doap:name "Hypnomix Probe (LV2)"` keeps the engine's case-sensitive `"Hypnomix "` prefix so the meter
  stream (`libs/surfaces/mcp_http/hx_meters.cc`) discovers it automatically without clashing with the Lua device.
- **Controls** (inputs): `What it is` (0-19, the 20 track roles), `Priority` (0-2: normal, focus, background),
  `Protect` (toggle), `Enable` (`lv2:enabled`, default 1; off stops measuring while audio still passes bit-exact),
  `Reset` (toggle; rising edge restarts Integrated LUFS and Max true peak).
- **Readings** (output control ports, in order): `Block` (100 ms block counter), `Momentary LUFS` (400 ms),
  `Short-term LUFS` (3 s), `Integrated LUFS` (BS.1770 gated -70 abs / -10 rel, 0.1 LU histogram), `Peak dBFS`,
  `True peak dBTP` (sample peak + 3 fractional-delay 2nd-order Thiran all-pass phases), `Max true peak dBTP`,
  `RMS dBFS` (3 s), `Crest dB` (3 s), `Correlation` (3 s), `Low correlation` (<120 Hz, 3 s), `Side vs mid dB` (3 s),
  the 8 mid-band levels (`Sub dB` … `Air dB`, 3rd-order Butterworth crossovers at 60/120/250/500/2k/4k/8k Hz, 3 s),
  and the 20 raw block values (`raw kL` … `raw b7`, skipped by the meter stream).
- **Left out**: `Playing` and `Position s` (LV2 `run()` has no transport; the meter stream already carries the
  playhead) and UDP OSC (no network I/O in `run()`; MCP `plugin_get_description` and the meter stream read the
  output control ports directly).
- **Tested** (`hypnomix/tests/test_probe_plugin.py`, wired into `run_all.sh` as `probe_plugin`): bit-exact
  pass-through (noise, silence, full scale, Enable off), 1 kHz -20 dBFS loudness within 0.1 LU and sample peak within
  0.05 dB, 12 kHz true peak within 0.3 dB, all 20 raw values within 1e-3 relative of a numpy reference on pink-ish
  noise and mono-in-both-channels, hard-left correlation ~0, 40 Hz in-phase / inverted low correlation (+1 / -1),
  each of the 8 bands peaking for an in-band tone, 100 ms block rate at 44.1/48/96 kHz, identical outputs across
  1/64/1024-sample blocks, Reset restarting Integrated LUFS, 60 s stability at all three rates, and CPU under 0.5 %
  of one core at 48 kHz / 512-sample blocks (~0.24 % measured). Optional `--engine` smoke checks catalog discovery,
  `plugin_get_description`, and `meters_stream_info`.

## Dragonfly Reverb (LV2, bundled via `hypnomix/build_dragonfly.sh`)

The stock ACE Reverb has only two controls (Blend, Room Size). The engine kit bundles **Dragonfly Reverb** `3.2.10`
(GPL-3.0, built from source with DPF) as four headless macOS arm64 LV2 DSP-only bundles (no UI binary, no other
formats): **Dragonfly Hall Reverb**, **Dragonfly Room Reverb**, **Dragonfly Plate Reverb**, and **Dragonfly Early
Reflections**. `hypnomix/build_dragonfly.sh <kit>` builds them with `-ffile-prefix-map` and installs the `.lv2`
bundles plus `DRAGONFLY-LICENSE.txt` into `<kit>/lib/LV2/`; `hypnomix/fix_bundle.py` packages and signs them with the
kit's hardened runtime. For packaging, build into the staging folder first (`hypnomix/build_dragonfly.sh --lv2-dir build/libs/LV2`):
`make_kit` copies from `build/libs/LV2`, and the test is skipped when that folder lacks the bundles. See `hypnomix/THIRD_PARTY.md` for licence and source-offer details, and
`hypnomix/tests/dragonfly_test.py` for the engine smoke test (list, load, controls, click-to-tail bounce).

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

## sfizz (SFZ sample player)

HypnoMix Studio bundles **sfizz** as an LV2 plug-in with its LV2 editor window (`sfizz.lv2`, `PLUGIN_LV2=ON`, `PLUGIN_LV2_UI=ON`) built from the pinned upstream git submodule (`third_party/sfizz-ui` at tag `1.2.3`, wrapping `library/` at `sfztools/sfizz` `1.2.3`) via `hypnomix/build_sfizz.sh` and installed into the engine kit's `lib/LV2/`. No sample libraries or SFZ files are bundled; users point it at their own SFZ folders.

- **Licence check:** `hypnomix/build_sfizz.sh` runs `hypnomix/check_sfizz_licences.py` before building, checking all licence files, licence headers, and Faust-derived code against the permissive allow-list and stopping the build if any non-permissive or unreadable licence is found. Third-party notices live in `hypnomix/THIRD_PARTY.md`.
- **Controls & SFZ file chooser:** Controls are exposed as LV2 control ports via HypnoMix Studio's generic parameter panel (`plugin_get_description`, `plugin_set_parameter_by_index_value`). Setting the SFZ file path (an LV2 patch property) and the in-app SFZ file chooser are follow-ups (the file-property MCP tool is owned by `r16-eng-instrument-track`).
- **Test:** `hypnomix/tests/sfizz_plugin_test.py` (wired into `hypnomix/tests/run_all.sh`, skipped when `sfizz.lv2` is not built) generates a tiny sine WAV + SFZ in a scratch folder, loads `sfizz.lv2` on a MIDI track in session `Demo`, checks its control ports, and verifies silent bounce without an SFZ.

## Tests

`hypnomix/tests/test_lua_meters.py` runs `hypnomix/tests/meters_test.lua` in Ardour's Lua interpreter on the Dummy
backend (sine inputs) and checks the readings against a numpy port of the hypnomix meter, the chain order, the
rebuild, Match target, Bass Mono and the true peak, and reports the CPU:

```
~/hypnomix/.venv/bin/python hypnomix/tests/test_lua_meters.py              # dist bundle's interpreter
HM_LUA=build ~/hypnomix/.venv/bin/python hypnomix/tests/test_lua_meters.py # this tree's build
```

With this tree's build the chain has the Warmth stage (Hypnomix Saturator, checked to be switched off) and the
glue's Range and Auto Release are set (no "older build" notes); with the dist bundle's interpreter (older plug-ins)
Warmth is left out and the action notes the glue controls it could not set. The devices themselves:

```
~/hypnomix/.venv/bin/python hypnomix/tests/test_eq_comp_saturator.py      # offline, the LV2 binaries
HM_OLD_LV2=<older build>/libs/LV2 ~/hypnomix/.venv/bin/python hypnomix/tests/test_eq_comp_saturator.py
~/hypnomix/.venv/bin/python hypnomix/tests/devices3_engine_test.py --scratch /tmp/d3   # in the engine
```
