# Live features this user relies on, what Ardour 9.9 has, and how Hypnomix closes each gap

Research only (2026-11-26). Nothing here is built yet. Evidence comes from reading code, not memory:

- **How the user works**: the hypnomix toolkit (`~/hypnomix`, origin/main `fdf669e`):
  `AGENTS.md`, `docs/LIVE.md`, `docs/ALIGN.md`, `docs/TEMPO.md`, `docs/LESSONS.md`, `docs/WORKFLOW.md`, the
  `hypnomix/session/*` and `hypnomix/engineer/*` docstrings, plus the user's standing rules (native comps, gentle
  tuning, stack alignment by warp markers, smooth automation, always group, human feel).
  How often the toolkit names each Live device (grep over `hypnomix/`): Limiter 64, EQ Eight 46, Utility 35,
  Glue Compressor 49 (both spellings), WarpMarker 25, Saturator 20, Reverb 19, SideChain 18, ClipSlot 17,
  DrumGroupDevice 13, Compressor2 13, Complex Pro 9, TakeLane 7, Audio Effect Rack/AudioEffectGroupDevice 10.
- **What Ardour 9.9 has**: this tree at base `a8f9995d13`. Paths below are relative to it.

Size: S = days, M = 1-2 weeks, L = several weeks. Priority: P0 = blocks moving this user's songs off Live,
P1 = they use it on every song, P2 = they use it sometimes, P3 = nice to have.

## The table

| # | Live feature | How the user uses it (evidence) | Ardour 9.9 today (evidence) | Gap | How Hypnomix replaces it | Size | Priority |
|---|---|---|---|---|---|---|---|
| 1 | **Warp markers** (many per clip, non-destructive, real-time) | The heart of their timing work: `alignset --apply` writes stack timing as "warp markers on the part's own clips" (`docs/ALIGN.md`); `tempomap --conform`, `tighten`, `timing` all write warp markers (`docs/TEMPO.md`, `session/tighten.py`, `session/timing.py`); `session/beats.py` `straight_warp()`; `unroll.py` copies them. Memory: stack alignment word by word, unmoved audio bit-identical. | No real-time stretch in the region read path: `libs/ardour/audioregion.cc`, `audio_playlist.cc`, `disk_reader.cc` have zero RubberBand/stretch code. `Region::_stretch` (`libs/ardour/ardour/region.h:667`) is ancestral metadata only. Offline Time-FX writes a new file: `gtk2_ardour/editor_timefx.cc` → `RBStretch`/`SPStretch`/`STStretch` (`libs/ardour/ardour/stretch.h:34-59`). Multi-point maps exist offline only: `LuaAPI::Rubberband::set_mapping` (`libs/ardour/ardour/lua_api.h:384`), used by `share/scripts/rubberband_swing.lua:121`. Rhythm Ferret (`gtk2_ardour/rhythm_ferret.cc`) splits at onsets. | **Largest gap.** No editable, non-destructive warp map on a region. | Phase A (M): a `WarpMap` stored on the region (source-time → region-time pairs in the region's XML) and a "warped source" rendered from the ORIGINAL take through `LuaAPI::Rubberband` with `set_mapping`, cached in `interchange/<s>/audiofiles/warped/`, region repointed (exactly the `session/sources.py` pattern the user already accepted for tuning: region edges, fades, gain untouched). Re-warping always re-renders from the original. Unwarped spans copied sample for sample. Phase B (L): engine C++ real-time warp in `AudioRegion::read_at` (RubberBand R3 real-time, per-region stretcher + lookahead, like `AudioTrigger::_stretcher` in `triggerbox.h:630`). MCP tools `region_get_warp`/`region_set_warp`; hypnomix `project/ardour_edit.py` writes warp maps; `alignset`/`tighten`/`tempomap` gain an Ardour writer. Web UI: warp handles on the waveform. **Built**: phase A (branch `warp`) and phase B (branch `warp-rt`, round 4): the live warp is the default engine; the region keeps its files and id, stretched spans come from RubberBand OFFLINE-mode units rendered ahead of the playhead on background threads into a RAM cache and read in `AudioRegion::read_from_sources` (never on the process thread; not RubberBand's real-time mode, whose output depends on where playback started), the same samples as a phase A render; unmoved spans bit-identical (`hypnomix/WARP.md`). Still open: the hypnomix writers and the web UI handles. | L | **P0** |
| 2 | **Warp modes + clips following tempo** (Complex Pro, Beats; warped clips follow tempo automation) | `alignset` switches unwarped clips to Complex Pro "playing exactly as before"; `tempomap --follow` and `breathe` write tempo automation that "every warped clip follows" (`docs/TEMPO.md`). | Audio regions can be in music time (position follows the map) but their audio is never stretched with it (no stretcher in `audioregion.cc`). Only cue slots stretch to tempo: `Trigger::StretchMode {Crisp, Mixed, Smooth}` (`libs/ardour/ardour/triggerbox.h:136`). Tempo estimation exists: `AudioSource::estimate_tempo` (`libs/ardour/audiosource.cc:136`, MiniBPM). | Arrangement audio can't follow a tempo map. | Same engine work as #1: a region flag "follows tempo" turns the tempo map into a warp map at render (phase A: re-render on tempo change, debounced) and real time later (phase B). Modes map to RubberBand options (Crisp = percussive/transients, Smooth = Complex-Pro-like with formant preservation). **Built (round 4, branch `warp-rt`)**: `region_set_follow_tempo` (clip tempo, clip beats pinned to session quarters; re-placed and re-stretched on every tempo map change with no re-render command, exact on undo; a span at the clip tempo stays a bit-identical copy) and the modes smooth / mixed / crisp, all R3 (R3 ignores the transient options; crisp = short window and short joins). Still open: `breathe` / `tempomap --follow` writing engine tempo maps (app side). | L (with #1) | P1 |
| 3 | **Take lanes and comping** | Vocals are always the user's own comp, edited natively (memory `vocals-native-comp-rule`); `edges.py` checks consonants across comp switches; `order.py`/`tidy.py`/`borrow.py`/`motion.py`/`workflow/taste.py` all look for `TakeLanes//AudioClip` and refuse to move comped clips. | No take lanes. What exists: `RecordMode {RecLayered, RecNonLayered, RecSoundOnSound}` (`libs/ardour/ardour/types.h:271`), layered regions with `LayerDisplay::Stacked` (`gtk2_ardour/enums.h:37`), per-track playlists and `gtk2_ardour/playlist_selector.cc`, `region_layering_order_editor.cc`, scripts `collapse_playlists.lua`, `new_clean_playlists.lua`, `_new_playlist.lua`. | No lanes view, no "swipe a range from a take into the comp". | Model: one playlist per take (named `<track>.take N`) + the track's active playlist is the comp. Engine/Lua: `comp_from_take(track, take_playlist, start, end)` copies that range into the comp with short crossfades (an EditorAction Lua + the same in C++ for MCP). MCP tools: `playlist_list`, `playlist_new_for_take`, `comp_range`. hypnomix reads takes as `Take`s in `project/model.py`. Web UI: lanes under the track, drag to comp. Recording: each pass into a new take playlist (`RecNonLayered` + auto new playlist). | M-L | **P0** |
| 4 | **Clip gain and clip volume envelopes** | Clip gain is a main fix tool (`cliplevel.py`, `smooth.py`, `edges.py`, `vocallevel.py`); LESSONS 9 (clip gain lifts noise). | Has it: `AudioRegion::set_scale_amplitude` (`audioregion.h:84`), gain envelope with `envelope_active` (`audioregion.h:101`), region FX automation (`libs/ardour/ardour/region_fx_plugin.h`). MCP: `region_set_gain_db`/`region_set_gain_linear` only (`libs/surfaces/mcp_http/tools_json.inc`). | Envelope not reachable over MCP. hypnomix Ardour writer exists but is unmerged (`review/ardour-write` 347a01c: region gain, envelope dips, fades). | Merge 347a01c into hypnomix main. Add MCP `region_get_envelope`/`region_set_envelope` (points in seconds, dB). | S | P1 |
| 5 | **Clip fades, crossfades** | `edges.py` shortens fades that eat a consonant, moves comp switches; `smooth.py` adds click fades; `unroll.py` keeps seams fade-free. | Has it: region FadeIn/FadeOut curves and xfades (read by hypnomix `project/ardour.py`), `share/scripts/s_set_region_fades.lua`, `x-fade.lua`. No MCP tool. | MCP only. | MCP `region_set_fades(in_ms, out_ms, shape)`; `edges` and `smooth` emit Ardour fixes through `ardour_edit.py`. | S | P1 |
| 6 | **Utility** (gain, width, bass mono, mono, polarity, DC filter) | Mastering chain stage "Width: Utility, bass mono below 120 Hz, width 100 %, DC filter" (`docs/LIVE.md` §5, `engineer/chain.py`); 35 references. | Pieces only: trim, `polarity_processor.h`, panner width (`pan-width`), `share/scripts/a_stereo_routing.lua`, `mono_to_stereo_pan.lua`, `HiAndLowPass.lua`. No bass mono, no DC filter, no one device. | One device missing. | New ACE LV2 **"Hypnomix Utility"** in `libs/plugins/` (gain, width, mono, bass-mono with crossover Hz, L/R polarity, DC filter), modelled on `a-eq.lv2`'s build. hypnomix `chain` maps Utility → it. | S | P1 |
| 7 | **Glue Compressor** (and Compressor with sidechain) | Mastering "Glue: 2:1, attack 30 ms, release Auto, Range 3 dB" (`docs/LIVE.md` §5); `engineer/sidechain.py`, `duck.py`, `devices.py` simulate Compressor/Glue. | ACE Compressor (`libs/plugins/a-comp.lv2`): ports `att rel kn rat thr mak sidech sidechain_in gr`. No auto release, no Range, no dry/wet, no soft clip. | Bus-glue character and Range missing. | Extend a-comp (or a new "ACE Glue" variant in the same plugin): Range (max gain reduction), auto release (program dependent), Mix, optional soft clip. Port `sidechain.py`/`duck.py`/`devices.py` simulation to its maths. **Built (branch `devices3`):** Range, Auto Release and Mix on a-comp (mono and stereo, appended ports, old sessions bit-identical); the chain's Glue uses Range 3 dB and Auto Release. Soft clip and the hypnomix-side simulations not done. | M | P1 |
| 8 | **EQ Eight** | Tone stage "low cut 12 dB/oct at 25 Hz; low shelf, bells, high shelf" (`docs/LIVE.md` §5); `audit.py` rules (big moves, odd shelves, HPF on vocals); 46 references. | ACE EQ (`libs/plugins/a-eq.lv2/a-eq.ttl.in`): low shelf, 4 bells, high shelf (`freql/g1..g4/freqh`). No HP/LP filters or slopes. HP/LP exist separately as Lua DSP `share/scripts/HiAndLowPass.lua`. | No high/low cut in the EQ. | Add HP and LP bands with 12/24/48 dB/oct to a-eq (keeps one device per stage, like EQ Eight). `audit.py` and `chain` learn a-eq's ports. **Built (branch `devices3`):** High Pass / Low Pass bands on a-eq (12/24/48 dB/oct Butterworth, appended ports, both off, old sessions bit-identical). The hypnomix side (`audit.py`, `chain`) not done. | M | P1 |
| 9 | **Limiter** | On every master: ceiling from the song card, lookahead/release per character, "Match target" turns its Gain (`docs/LIVE.md` §5, `engineer/master.py`); 64 references; memory `masters-aac-clip`. | **None stock.** `libs/plugins/` has no limiter. | Missing. | Bundle x42-limiter (dpl, GPLv2, LV2; true-peak mode) with the app, or write an ACE Limiter (lookahead, ceiling, release, true-peak oversampling). Bundling is faster; ties into the requested free-plug-in store. | S (bundle) / M | **P0** for mastering |
| 10 | **Saturator, Multiband Dynamics** | Mastering "Warmth: Saturator, Soft Sine", "Tame: Multiband Dynamics" (both start off); `distortion.py` reads Saturator drive. | None stock (ACE set: Compressor, Delay, EQ, Expander, Fluid Synth, Reverb, Vapor, Reasonable Synth). | Missing. | Saturator: a small ACE soft-clip LV2 (S). Multiband: bundle LSP or x42 (via the plug-in store), don't write one. **Saturator built (branch `devices3`):** Hypnomix Saturator `urn:hypnomix:saturator` (Soft Sine / Analog Clip / Hard Clip, 4x oversampled, 48 samples reported latency), the chain's Warmth stage (added switched off). **Modulation built (branch `neon/r16-hx-modulation`):** Hypnomix Chorus (`urn:hypnomix:chorus`) and Hypnomix Phaser (`urn:hypnomix:phaser`) for Chorus-Ensemble and Phaser-Flanger. **Multiband built (branch `neon/r16-hx-multiband`):** HypnoMix Multiband `urn:hypnomix:multiband` (3-band LR4 with all-pass compensation, upward/downward dynamics, zero latency; wiring Tame into `hypnomix_master_chain.lua` is a follow-up). **Redux and Drive built offline** (`r16-hx-redux-drive`): Hypnomix Redux and Hypnomix Drive LV2s for bit-crush, downsample and overdrive-style grit. **Reverb built (branch `neon/r16-hx-reverb`):** Hypnomix Reverb `urn:hypnomix:reverb` (8-line Hadamard FDN, pre-delay, size, decay, cuts, damping, diffusion, ER, width, freeze, zero latency). **De-esser built (branch `neon/r19-hx-deesser`):** HypnoMix De-esser `urn:hypnomix:deess` (`libs/plugins/hx-deess.lv2`, split-band). | S / S | P2 |
| 11 | **Sidechain routing** | `engineer/sidechain.py` (kick → bass), `duck.py` (vocal → reverb/delay returns); memory `hypnomix-toolkit` (sidechain tool done). | Has it: `SideChain` processor (`libs/ardour/ardour/sidechain.h`), `PluginInsert::sidechain_input_pins` (`plugin_insert.h:151`), a-comp `sidechain_in` + `sidech` switch. No MCP tool; hypnomix `project/ardour.py` does not read sidechain feeds. | Not scriptable from outside. | MCP `plugin_set_sidechain(track, plugin, source_route)`; `ardour.py` reads the SideChain IO connections so `sidechain`/`duck` scan Ardour sessions. | S-M | P1 |
| 12 | **Group tracks** (bus + fold) | Rule: similar instruments always grouped (memory `cleanup-consolidate-group-rule`); `tidy.py`: "a new Old takes GROUP is not built here: a group needs Live"; `order.py` moves groups as blocks; `smooth-automation-rule` (never automate a mixed group). | `RouteGroup` with `subgroup_bus()` / `can_subgroup` (`libs/ardour/ardour/route_group.h:92-131`), group tabs, VCA (`vca.h`, `vca_manager.h`). No folder track that holds and folds its children; group and bus are two objects. | No single "group track". | Treat "group track" = RouteGroup + its subgroup bus, created and kept together by one MCP tool `group_create(name, tracks)` (and `group_add`/`group_remove`); web UI shows the bus as the fold header. hypnomix `tidy`/`order` gain Ardour writers (so the grouping step finally needs no person). **VCA faders built (branch `neon/r12-vca`):** MCP `vca_list`, `vca_create`, `vca_remove`, `vca_assign`, `vca_unassign`, `vca_set_gain_db`, `vca_set_mute`, `vca_set_solo`. | M | P1 |
| 13 | **Automation (arrangement + clip)** | `vocallevel.py` smooth S-curves, `motion.py` sweeps/throws, `automation.py` list/offset, LESSONS 1-2 (restore wiped a fade). | Full automation in the engine; scripts `s_fader_automation.lua`, `s_plugin_automation.lua`, `s_thin_automation.lua`, `lfo_automation.lua`. MCP has **no** automation tools (`tools_json.inc`). | Not reachable over MCP. | MCP `automation_list(track)`, `automation_get`, `automation_write(points, curve)` (one undo step), with a server-side slope check (memory `smooth-automation-rule`: steepest move < 7 dB/s). | M | P1 |
| 14 | **Session view clip grid** | `loops.py` adds looping clips to empty Session slots; `variations.py`/`borrow.py` offer parts; `tidy.py` checks Session clips. Used sometimes, not live performance. | Has it: Cue page (`gtk2_ardour/trigger_page.cc`, `cuebox_ui.cc`), `TriggerBox`/`AudioTrigger`/`MIDITrigger` (`libs/ardour/ardour/triggerbox.h:87-865`) with launch styles, follow actions, quantization, RubberBand stretch; cue markers (`Location::IsCueMarker`, `location.h:68`); `clip_library.h`. No MCP tools. | MCP + web UI only. | MCP `cue_list`, `cue_set_slot(track, slot, region)`, `cue_launch/stop`, `cue_set_props`; `loops.py` writes into cue slots of an Ardour session. Web UI clip grid in stage 2. **Built (branch `neon/r12-cue-capture`):** MCP `cue_record_arm`, `cue_record_stop`, `session_set_cue_record`, `cue_capture_to_arrangement` (record into Session slot, record cue launches to timeline markers, capture slot clip to Arrangement in one undo step). **Built (`neon/r12-scene-tools`):** `scene_list` and `scene_rename` (one undo step, persisted in session XML, cue marker positions; per-scene tempo/meter omitted since TriggerBox has none). | M | P2 |
| 15 | **Tempo map / tempo automation** | `tempomap --follow` (one tempo per bar), `breathe` (section tempos with glides) (`docs/TEMPO.md`). | Strong: `Temporal::TempoMap` ramps `set_ramped`, `constant_twist_tempi`/`ramped_twist_tempi`, `stretch_tempo`, `MusicTimePoint` BBT markers (`libs/temporal/temporal/tempo.h:520-866`), `gtk2_ardour/tempo_dialog.cc`, `s_tempo_map.lua`. No MCP tools; hypnomix reads ramps "as their start tempo, with a warning" (`project/ardour.py`). | MCP + full read; audio following tempo is #2. | MCP `tempo_get_map`, `tempo_set_points(points[])` (one undo); hypnomix reads ramps exactly and `tempomap`/`breathe` write Ardour tempo maps. | S-M | P2 |
| 16 | **Max for Live: HypnomixProbe, HypnomixMain, Hypnomix (review), Hypnomix Align** | `docs/LIVE.md` (probes on every track, song card, Record and review before export, A/B/Blind); `docs/ALIGN.md` (Align device). Tested in Live 12 on 2026-11-25. | Equivalents in parts: Lua DSP (`share/scripts/*.lua` type "dsp", e.g. `_correlation_meter.lua`, `spectrogram.lua`), meters, `ebur128_analysis.h`, `loudness_dialog.cc`; the hypnomix sidebar panel in this fork (`gtk2_ardour/hypnomix_panel.cc`); `libs/surfaces/websockets`. | Probe/live measurement and song card not ported. | Probe: engine meters (K-weighted LUFS, peak, 8 bands, correlation) streamed by a small Hypnomix WebSocket surface (PLAN.md stage 2 already foresees it), not a per-track plug-in. Song card: session metadata (`Session` extra XML) edited in the panel/web UI. Align: a panel in the web UI that calls `alignset` for Ardour (needs #1). Review device: already the Hypnomix panel. | M | P1 |
| 17 | **A/B sets** | `hypnomix abset` writes `Song (A-B).als` with B copies switched off; A/B/Blind with loudness match (`docs/LIVE.md` §4). | `share/scripts/ab_switch.lua` ("ACE A/B Switch" DSP), mixer scenes (`libs/ardour/ardour/mixer_scene.h`, MCP `session_store_mixer_scene`/`recall`), plug-in `set_enabled` over MCP, snapshots. | No one-click A/B of a finding. | `abset` for Ardour writes B as inactive processors / muted duplicate playlists; the panel's A/B/Blind flips them over MCP (`plugin_set_enabled`, `track_set_mute`) with gain matching from the meter surface. | M | P2 |
| 18 | **Racks, macros, parallel chains** (Audio Effect Rack, Instrument/Drum Rack) | Mastering chain lives in an Audio Effect Rack "Hypnomix Master"; templates saved from it (`docs/LIVE.md` §5); `motion.py` moves "filter and reverb macros of your racks". | Serial processor box only. No macro controls, no parallel chains (only sends to buses). `__plugin_modulation.lua` is an example session script. Route templates exist. | No rack container or macros. | Phase 1: a "device chain" = a named run of processors saved/loaded as a template (hypnomix `chain` templates in `~/.hypnomix/master-chains/` become Ardour processor lists). Macros: **built** — `MacroBankProcessor` / `MacroControl` / `MacroBankCommand` (8 normalized macros per track, `linear`/`log`/`exp` curves, inverted ranges, `macro:<n>` automation, `macro_list`/`macro_set`/`macro_map`/`macro_unmap` over MCP, `hypnomix/tests/macros_test.py`). Parallel chains: auto-created bus with sends (UI hides it). Drum Rack: see #20. **Built (serial racks, branch `neon/r16-racks-serial`):** `<HypnomixRacks>` in route extra XML and MCP `rack_create`/`rack_list`/`rack_set`/`rack_delete` with `RackMetaCommand` undo and reorder/remove reconciliation (`hypnomix/tests/racks_serial_test.py`). | L | P2 **Plug-in presets built (branch `neon/r10-plugin-presets`):** `plugin_list_presets`, `plugin_load_preset`, `plugin_save_preset` over MCP (`hypnomix/tests/plugin_presets_test.py`). |
| 19 | **Unroll looped clips** | `hypnomix unroll` before alignset/timing ("Looped clips are skipped, unroll them first"). | Regions don't loop internally (no loop property on `Region`; repeats are copies, `duplicate_to_grid.lua`). | None in Ardour itself. | Only the .als importer (#21) must unroll looped clips while converting (reuse `session/unroll.py`). | S | P3 |
| 20 | **Instruments: Simpler/Sampler/Drum Rack** | `DrumGroupDevice` 13 refs (track naming, roles), `borrow.py` MIDI riffs; mostly recorded audio, little programming. | ACE Fluid Synth (SF2), ACE Reasonable Synth, `avldrums_midimap.lua`, `create_drum_tracks.lua`, `_fan_out_instrument.lua`. No sampler/drum rack. | No sampler. | Don't write one: the requested in-app free plug-in/pack store installs open-source samplers and drum machines (e.g. sfizz, Drumrooms/AVL kits, DrMr), and Fluid Synth covers SF2 packs; a plug-in's file property can now be set over MCP (`plugin_get_files` / `plugin_set_file`), for the sampler. A region's source file and section (`sourceFiles`, `sourceStartSamples`, `sourceLengthSamples`) are now readable over MCP (`region_get_info`, `track_get_regions`) for the sampler. **Built (branch `neon/r16-eng-instrument-track`):** MCP `track_add_midi`, `instrument_set`, and `sf2_load` (loads `.sf2`/`.sf3` into ACE Fluid Synth via LV2 `patch:Set` and reports banks/presets); test `hypnomix/tests/instrument_track_test.py`. **Built (`hx-simpler.lv2`, `hx-sampler.lv2`):** **HypnoMix Simpler** (`urn:hypnomix:simpler`: Live's Simpler basics, classic / one-shot / slice, start/end, crossfaded loop, ADSR, filter, glide; no in-device warp) and **HypnoMix Sampler** (`urn:hypnomix:sampler`: one sample or a zone map, MPE bend/slide/pressure, mod envelope, LFO, chorus, space), samples worker-decoded via `patch:Set` and MCP `plugin_get_files`/`plugin_set_file` or `plugin_set_property`. **Built & tested on macOS arm64 (branch `neon/r19-eng-sfizz-player`):** `third_party/sfizz-ui` (`1.2.3`) verified (2754 allowed, 0 blocked with owner-approved named exceptions), `sfizz.lv2` + LV2 editor UI built via `hypnomix/build_sfizz.sh`, and `hypnomix/tests/sfizz_plugin_test.py` passes live against `engine-dev`. | M (store) | P2 |
| 21 | **The .als itself** (every song lives in Live sets) | Every tool reads `.als`; the user's catalogue is in Live. hypnomix `project/als.py` reads sets into the shared model. | No Live import in Ardour. | Songs can't move into Hypnomix. | hypnomix `als2ardour`: model from `project/als.py` → new Ardour session (tracks, groups as #12, clips as regions with gain/fades/envelopes, warp markers as #1 maps, take lanes as #3 playlists, tempo map, sends/returns, stock devices mapped to ACE/Hypnomix equivalents, unknown plug-ins listed). Writes a new session folder, never touches the set. | L | **P0** |
| 22 | **Export / Record and review before export** | Final mixes are exported then `qc`, `translate`, `master --plan` (`docs/LIVE.md` §6; memory `final-mix-publish-rule`). | Export engine + `loudness_dialog.cc`, `export_analysis.h`; `Track::bounce` (`libs/ardour/ardour/track.h:102`). No MCP export. | Not scriptable. | MCP `session_export(range, format, path)` and `track_bounce`; then "review before export" runs offline (faster than Live's real-time record). **Built:** `stems_export` batch MCP tool (`dry`, `pre_fader`, `post_fader`, `via_master` taps, SRC, dither, tail, per-stem `export_status`). | S-M | P1 |
| 23 | **Freeze / flatten / consolidate** | Rare (1 reference each). | `Track::freeze_me`/`unfreeze` (`track.h:83`), `bounce_replace.lua`. | MCP only. | MCP `track_freeze` (built: `track_freeze_state`, `track_freeze`, `track_unfreeze`). | S | P3 |
| 24 | **MIDI tools, groove** | Timing covers MIDI notes gently (memory `vocal-stack-alignment-rule`: drums, then bass); `rubberband_swing`-like groove rarely. | `Quantize` with strength and swing (`libs/ardour/ardour/quantize.h:32`), `Strum`, `Transform`, `MidiStretch`, transpose dialog, piano roll (`gtk2_ardour/pianoroll.cc`), MCP `midi_note_*`. | Essentially none. | Use `Quantize` strength (< 1, human feel) for MIDI nudges from `timing`. Built: mid-note MIDI chase flushes chased bend, channel pressure and controllers ahead of chased note-ons. **Built (MPE):** split / front-trimmed MIDI regions with Discrete lists now start with in-force CC, pitch bend and channel pressure values (`MidiRegion::render_range`). | S | P3 |
| 25 | **Driving the open DAW** (AbletonOSC) | `hypnomix live`, `loop`, `probe listen --play` (`live/osc.py`, `live/loop.py`). | MCP HTTP surface (`libs/surfaces/mcp_http`, ~90 tools), OSC surface (`libs/surfaces/osc`). | Small. | `live/loop.py` grows an Ardour backend over MCP (`transport_locate_bbt`, `transport_play`, loop range). **Built (`neon/r12-latency-info`):** read-only latency and buffer info over MCP (`engine_get_latency`, `track_get_latency`, `session_get_info.buffer_size`). | S | P2 |
| 26 | **Tempo sync: Link and MIDI clock** (send/follow tempo, beat and start/stop with other apps and devices) | No hypnomix tool reads or sets Live's Link or MIDI clock settings; it is an everyday Live feature, not one this user's songs depend on. | MIDI clock follow `MIDIClock_TransportMaster` (`libs/ardour/midi_clock_slave.cc`) and send `MidiClockTicker` (`libs/ardour/ticker.cc`, `send_midi_clock` preference); MTC/LTC masters; no Link. No MCP tool selects the sync source or turns clock send on. | No Link; sync not reachable over MCP. | Research only, see `hypnomix/LINK_PROPOSAL.md`: MCP `transport_set_sync_source` and `midi_clock_send` first (no download), then a `Link_TransportMaster` once the owner approves vendoring the GPLv2+ Link library. | S (MIDI clock) / M+L (Link) | P3 |

## Ordered build plan: the top 10

The order follows what blocks this user from moving a song off Live, then what they touch on every song.
Every step lands with its MCP tools (`libs/surfaces/mcp_http`, documented in `tools_json.inc` and `README.md`),
its hypnomix reader/writer, and a test on a copy of the Hollow stems session under
`~/hypnomix-daw/test-sessions/`.

1. **Merge the Ardour writer and add the missing basic MCP tools** (#4, #5, #13, S-M). Merge hypnomix
   `review/ardour-write` (347a01c). Add MCP `region_set_envelope`, `region_set_fades`, `automation_list/get/write`
   (with the smooth-curve slope check). This makes every existing clip fix (`smooth`, `edges`, `cliplevel`,
   `vocallevel`) work on Ardour sessions and in the open app. Files: `libs/surfaces/mcp_http/*.cc`,
   `tools_json.inc`; hypnomix `project/ardour_edit.py`, `workflow/fix_ardour.py`.
2. **Warp maps, phase A** (#1, M). Region property `warp-map` (XML), `LuaAPI::Rubberband::set_mapping`-based
   render from the original source into `audiofiles/warped/`, region repointed, unmoved spans sample-exact,
   one undo step. MCP `region_get_warp`/`region_set_warp`. hypnomix: `alignset`, `tighten`, `tempomap --conform`
   write Ardour warp maps. Verify with the same "within 1.5 ms of the checked preview" measure as `docs/ALIGN.md`.
3. **Take playlists and comping** (#3, M-L). One playlist per take, `comp_range` (copy range + crossfades) in C++
   and as an EditorAction Lua, record passes into new take playlists, MCP `playlist_*`/`comp_range`, hypnomix
   model reads takes. Keeps the native-comp rule: fixes stay clip edits on the comp regions.
   *Built on branch `takes` (C++ `ARDOUR::TakeComp` + MCP; no EditorAction Lua yet); hypnomix `daw-takes` reads
   take playlists as `Track.take_lanes` and the DAW view has take lanes with drag-to-comp.*
4. **.als → Hypnomix session importer** (#21, #19, L). hypnomix `als2ardour` on top of `project/als.py` and steps
   1-3 (gain, fades, envelopes, warp markers, take lanes, groups, tempo, sends). Unknown devices listed, never
   guessed. Test on Hollow and one more real set; compare a render of both.
5. **Mastering devices** (#9, #6, S). Bundle x42-limiter (true peak) and write the ACE "Hypnomix Utility"
   (width, bass mono, DC, polarity) in `libs/plugins/`. hypnomix `chain` gets an Ardour mapping
   (`engineer/chain_ardour.py`, like `chain_reaper.py`).
6. **EQ and glue** (#8, #7, M). HP/LP bands with slopes in `a-eq.lv2`; Range, auto release and Mix in
   `a-comp.lv2`. `audit.py`, `devices.py`, `sidechain.py`, `duck.py` learn the ACE port names.
   **Fork side built (branch `devices3`, 2026-11-27):** the a-eq and a-comp ports (appended; old sessions
   bit-identical to the previous plug-in), Hypnomix Saturator (#10's saturator half), the mastering chain's Glue
   (Range 3 dB, Auto Release) and Warmth stages. Tests: `hypnomix/tests/test_eq_comp_saturator.py` (offline) and
   `devices3_engine_test.py` (engine, MCP chain build, old session). See `hypnomix/DEVICES.md`. The hypnomix side
   (`audit.py`, `devices.py`, `sidechain.py`, `duck.py`) is still to do.
7. **Sidechain and group tracks over MCP** (#11, #12, M). `plugin_set_sidechain`; `group_create/add/remove`
   (RouteGroup + subgroup bus as one object); `ardour.py` reads sidechain feeds. `tidy` and `order` write
   Ardour groups directly (closes the "a group needs Live" gap in `session/tidy.py`).
   **Done (branch `groups`, 2026-11-26):** MCP `plugin_set_sidechain` / `plugin_get_sidechain` and `group_create`,
   `group_add`, `group_remove`, `group_delete`, `group_set`, `group_list` (`libs/surfaces/mcp_http`, its own block),
   tested by `hypnomix/tests/groups_test.py` on a copy of the Hollow session (ACE Compressor on Bass keyed from Drums:
   0 dB gain reduction with a silent key, several dB keyed; group bus metered; save/reopen). Not in Ardour's undo
   history (routing and route groups never are): each reply says so and the opposite call puts it back. hypnomix side:
   branch `daw-groups` (reader, sidechain/duck on Ardour, tidy/order write groups over MCP, DAW view).
8. **Meter surface and song card** (#16, M). A small WebSocket surface streaming per-route LUFS/peak/bands/
   correlation at 10 Hz with the song position (replaces HypnomixProbe/HypnomixMain), song card in session
   extra XML, and MCP `session_export` / `track_bounce` (#22) for review before export.
   **Built (branch `meters`, 2026-11-26)**: the stream is a WebSocket inside the mcp_http surface on its own
   loopback port and thread (`libs/surfaces/mcp_http/hx_meters.cc`, MCP `meters_stream_info`), 20 Hz, fed by a
   copy-only tap on every route's PeakMeter (`libs/ardour/hx_meter_tap.cc`) and measured off the audio thread with
   the Probe's core; plus MCP `track_bounce`, `session_get_card` / `session_set_card`. Test:
   `hypnomix/tests/meters_test.py`. The app side (relay, DAW view) is hypnomix branch `daw-meters`.
9. **Warp maps, phase B + tempo following** (#1, #2, #15, L). Real-time RubberBand in `AudioRegion::read_at`
   for warped regions (drop the rendered cache), "follows tempo" regions, MCP `tempo_get_map`/`tempo_set_points`;
   `breathe` and `tempomap --follow` write Ardour tempo maps.
   **Built (branch `warp-rt`, round 4)**, fork side: the live warp (region property `warp`, `WarpReader` in
   `AudioRegion::read_from_sources`, `WarpCache` with two prefetch threads, `libs/ardour/warp_render.cc` shared with
   phase A), regions following the tempo, modes, MCP `region_set_follow_tempo`, `region_set_warp_mode`,
   `region_bake_warp`, `warp_status`, `warp_set_options`, `engine`/`mode` on `region_set_warp`, `realtime` on
   `track_bounce`, `followRegions` in `tempo_set_points` replies (`tempo_get_map` / `tempo_set_points` were built
   with #15). "Real-time" means on the fly in the read path with no files; every unit is rendered with RubberBand's
   offline mode (study + keyframes), because real-time mode gives different samples after a locate. Test
   `hypnomix/tests/warp/warp_rt_test.py` (live == render with tolerance 0, real-time bounce, locate, loop, follow
   across a ramp, undo, save/reopen, CPU budget). Still open: the gain envelope and peaks are not remapped through
   the warp; `breathe` / `tempomap --follow` / `alignset` writers (hypnomix side).
10. **Cues and A/B** (#14, #17, M). MCP cue tools so `loops`/`variations` can fill cue slots; Ardour `abset`
    with A/B/Blind flipping over MCP and loudness matching from the meter surface. Racks/macros (#18) and the
    plug-in store for samplers (#20) follow after the unified app runs (as the user asked for the store).

## Built since

- Step 10 (cues and A/B, branch `cues`): the MCP cue and A/B playlist tools (`libs/surfaces/mcp_http/README.md`,
  "Hypnomix cues"), tested by `hypnomix/tests/cues_test.py` on a copy of Hollow. hypnomix (branch `daw-cues`): the
  DAW view's Session view on the engine, `loops`/`variations --cues`, and `abset` for Ardour sessions switched by the
  Review view. Loudness matching uses hypnomix's own rough-mix render, not the meter surface (step 8 was built in
  parallel on branch `meters`; the two are not wired together yet).

- #13 automation (branch `automation`): built. MCP `automation_list` (every automatable control: fader, trim, pan,
  width, mute, each send, each plug-in parameter, with state and point count; plus whether the route is a bus, its
  group's members and its feeders, so the app enforces "no automation on a mixed bus"), `automation_get`,
  `automation_write` (replace-range with guard points or replace-all; `s_curve` cosine moves; one undo step via the
  AutomationList memento; gain-like moves over 7 dB/s refused unless `force`, steepest move in every reply),
  `automation_clear` (one undo step), `automation_set_state` (not an undo step; returns the previous state; live
  `write`/`touch`/`latch` recording over MCP built, tested in `hypnomix/tests/automation_write_test.py`). Test
  `hypnomix/tests/automation_test.py` (playback followed: meters while rolling and a bounce within 0.5 dB; an ACE
  Amplifier parameter; save/reopen). Clip (region) automation beyond the gain envelope is not covered.

- Plug-in control metadata and inline displays (branch `neon/r16-eng-plugin-controls`): built. `plugin_get_description`
  now includes `default`, `unit`, `step`, `stepKind`, and `group`; new `plugin_inline_display` returns a base64 PNG
  off the audio thread (rate-limited to 10 calls/s per plug-in). Test: `hypnomix/tests/plugin_controls_test.py`.
- Plug-in editor windows (branch `neon/r24-eng-plugin-editor-windows`): built for VST3 and AU on macOS
  (`plugin_editor_open` / `close` / `state`). Not yet checked on a real plug-in in a GUI session (drawing, clicks,
  resize, title-bar close). The test scans only Apple's own AUs (`HYPNOMIX_AU_MANU_FILTER=appl`, a test-only
  setting) and opens, closes and tears down a real system AU's window headless.
- #15 tempo map (branch `automation`): built (MCP side). `tempo_get_map` (tempo points with BBT, bpm and bpmEnd,
  ramps, note type; meters; BBT markers), `tempo_set_points` (by bar/beat or seconds, ramps, replace-range or
  replace-all, 20-400 BPM, one undo step through `TempoMap::write_copy`/`update` and a `TempoCommand`),
  `tempo_set_meter`. Test `hypnomix/tests/tempo_test.py`. Still open: hypnomix reading ramps exactly and
  `tempomap`/`breathe` writing engine tempo maps (app side), and audio following the map (#2).
- Solo / cue (gap survey section 6, branch `neon/r12-solo-modes`): built (MCP side). `track_set_solo_isolate`,
  `track_set_solo_safe`, `track_set_listen`, `session_set_solo_mode` (`in_place` / `after_fader` / `pre_fader`),
  `session_clear_solos`, and `session_set_monitor_section`, plus `soloIsolate`/`soloSafe`/`listen` in track info.
  Test `hypnomix/tests/solo_modes_test.py`.
- Save and reopen (round 3, `hypnomix/tests/save_reopen_test.py`): everything the MCP tools can set survives two
  save/reopen cycles field for field. Gaps: VCAs and solo isolate/safe have no MCP tools, so they are not covered.
- Third-party plug-in scanning & LV2 categories (branch `neon/r16-eng-plugin-scan`): built. Scanner helpers shipped
  next to `hypnomix-engine` in build and engine kit, MCP `plugin_rescan` / `plugin_scan_status`, and specific LV2
  categories (`hypnomix/tests/plugin_scan_test.py`).
- Plug-in host isolation (branch `neon/r24-eng-plugin-host-isolation`): in review. Scan-failed and blocklisted
  plug-ins are refused by `plugin_add`; a plug-in that crashed the engine while loading is blocklisted at the next start
  (MCP `plugin_blocklist`) and sessions holding it open with it bypassed; slow process calls are bypassed and listed
  under `bypassed` in `plugin_scan_status` (kept across restarts); a process call that never returns makes a
  monitor thread blocklist the plug-in and end the engine with exit code 75, so the next start skips it
  (`hypnomix/tests/plugin_isolation_test.py`, with a deliberately hanging scratch LV2 plug-in). Still open: the
  app must restart the engine on exit 75 and show the blocklist and `bypassed` list.
- Metronome click and count-in (branch `neon/r11-metronome-countin`): built (MCP side). `transport_set_click`
  (`enabled`, `gain_db` -40..+6, `record_only`, `emphasis`), `transport_set_count_in` (`bars` 0/1/2/4, saved per
  session), and click/count-in fields on `transport_get_state`. Test `hypnomix/tests/click_test.py`.
- Session Save As and templates (branch `neon/r11-session-templates`): built (MCP side). `session_save_as`,
  `session_save_template`, `session_list_templates` (relative paths only), plus verified `--new --template <name>`
  session creation in `hypnomix-engine`. Test `hypnomix/tests/session_files_test.py`.

## Status after round 2 (branch `round2`, 2026-11-26)

The fork side of steps 3, 7, 8 and 10 is merged on branch `round2` (with the `audio` engine fixes) and passes
`run_all.sh` together: takes 52/0, groups 47/0, meters 64/0, cues 38/0, warp 48/0, engine_smoke 42/0,
e2e_hollow 10/0, mcp_tools 0 failed.

| step | fork side | still open |
|---|---|---|
| 3. Takes and comping | done | the EditorAction Lua for comping |
| 7. Sidechain and group tracks | done | undo (routing is outside Ardour's undo history) |
| 8. Meter stream and song card | done | `session_export` per #22 is `session_export_mix` + `track_bounce`; the app relay is hypnomix `daw-meters` |
| 10. Cues and A/B | done | A/B loudness matching from the meter stream (uses hypnomix's render now); racks/macros, plug-in store |
| Capture MIDI (retroactive) | built | Per-MIDI-track lock-free capture ring + MCP `midi_capture_status`, `midi_capture`, `midi_capture_clear` (`capture_midi_test.py`) |
| Control truth (mixer & plug-in enable) | built | `plugin/set_enabled` uses `PluginInsert::enable`, automation-guarded setters error in Play/Touch/Latch, `track/get_info` exposes `{automation, has_events}` |
| — | `plugin_remove` main-thread teardown | built (`hx_run_on_ui` in `mcp_http_server.cc`, `hypnomix/tests/plugin_remove_test.py`) |
| Section 2: Region reverse & slip | built | MCP `region_reverse` (non-destructive copy, one undo step) and `region_slip` (source offset shift, refuses past source ends and on warped regions; `hypnomix/tests/region_edits_test.py`) |

Steps 1, 2, 4, 5, 6 and 9 were not part of round 2 (steps 2 and 5 are on `hypnomix` already: warp phase A and the
devices; see `hypnomix/PLAN.md`, where merging `review/ardour-write` from step 1 is still listed as to do).

The hypnomix side of each step (`daw-takes`, `daw-groups`, `daw-meters`, `daw-cues`) is in the hypnomix repo and
was not part of this merge.

- **MIDI effects (Chord, Scale, Arpeggiators)** (`neon/r16-midi-effects`): built — `share/scripts/hx_chord.lua`
  (**HypnoMix Chord**), `share/scripts/hx_scale.lua` (**HypnoMix Scale**), and the shipped Lua arpeggiators are
  surfaced with `category: "midi_effect"` in `plugin_list_available` and can be added pre-instrument via
  `plugin_add_by_plugin_id`. Tested by `hypnomix/tests/midi_effects_test.py`.

## Not verified

This was first a reading of code and docs (steps 1-3, 7, 8 and 10 have since been built and tested, above). Two claims to confirm by test before
building on them: that `LuaAPI::Rubberband::set_mapping` keeps unmoved spans close enough to bit-identical
(it re-synthesises the whole region, so step 2 must stitch the original back outside moved spans, as `tune`
does), and that a-comp's sidechain port is reachable through `PluginInsert`'s sidechain pins for every plug-in
format the user's free plug-ins come in.

## Checker notes (2026-11-26)

- `LuaAPI::Rubberband`'s `percussive` flag is inverted upstream (Crisp/Smooth swapped): step 2 must swap it or use
  its own C++ stretcher.
- `LuaAPI::Rubberband::process()` crashes from C++ without a Lua callback: step 2/3 need a C++-native mapping API
  (`std::map<size_t,size_t>` plus an optional progress functor, guarded `if (_cb && ...)`).
- A `set_mapping` render does not remap the gain envelope or fades and covers only the region's extent: remap both
  through the warp map and render from a whole-file region of the master source.
- Consolidate (`r22-eng-consolidate`): `region_consolidate` (`render` / `combine`) and `region_unconsolidate` over MCP,
  one undo step.
- Computer MIDI keyboard (`r22-eng-virtual-keys`): `midi_virtual_note`, `midi_virtual_panic`, `midi_virtual_route`
  over MCP, feeding `Session::vkbd_output_port()` with low latency and disconnect panic.
- MIDI Map / Learn (`r22-eng-midi-learn`): exposed over MCP (`midi_map_learn_start`, `midi_map_learn_cancel`,
  `midi_map_list`, `midi_map_set`, `midi_map_remove`, `midi_map_clear`) via the Generic MIDI surface with pick-up
  takeover, min/max scaling, transport actions, and session persistence.
- Loop recording & record mode (`r22-eng-loop-record-takes`): `transport_get_record_mode`, `transport_set_record_mode`,
  `transport_set_punch`, and `recordMode`/`punchIn`/`punchOut` in `transport_get_state`. Loop captures (detected via
  per-capture `CaptureInfo::looped`/`loop_offset`, so non-loop multi-punch recordings are untouched) split passes into
  separate take playlists on both audio and MIDI tracks, trimmed to `[loop_start, loop_end]`; a partial final pass
  shorter than half the loop length is dropped; the newest full pass becomes the active take (a later loop recording
  adds new takes and leaves the earlier ones as they were); and one `session_undo`
  removes both the comp regions and the created take playlists. Comping (`comp_range`) remains audio-only.
- **Delete time / Insert time** (gap survey §3): built (`session_insert_time`, `session_delete_time` in `Hypnomix time` block, `hypnomix/tests/ripple_time_test.py`).
