# Warp maps: Live's warp markers in Hypnomix

Build-plan step 2 (phase A, offline renders) and step 9 (phase B, live warp and regions that follow the tempo) of
`LIVE_GAPS.md`, gaps #1 and #2: an editable, non-destructive warp map on an audio region, with warp modes and audio
that follows the tempo map.

"Live" here means what the plan asked for: the region is stretched **in its read path, on the fly, with no files**;
an edit is heard within a second, a tempo change needs no re-render command. It does not mean RubberBand's
real-time mode: every stretched piece is rendered with RubberBand's OFFLINE mode (study pass + keyframe map, the
accurate one) on background threads and kept in RAM. The process (audio) thread never stretches anything.

## What a warp map is

A list of anchors on a region, like Live's warp markers. Each anchor says: the original audio recorded at
`source_time` plays at session time `timeline_time`.

- Between two anchors the audio is stretched (or squeezed) evenly.
- Before the first and after the last anchor it plays at normal speed, with the nearest anchor's offset. So an
  unmoved anchor on each side of a move keeps everything outside it exactly as recorded (Live's guard markers;
  `alignset` already writes them one beat outside the clip).
- Speeds are limited to 0.25x .. 4x per segment, and both times must increase (audio never plays backwards).

Anchors are kept in frames of the ORIGINAL source: `natural` is where the anchor sits on the region as if it were
not warped (timeline sample = region position + natural - region start), `source` is the original frame that plays
there. So moving, trimming, splitting and copying the region keep the map valid.

## Two engines

| | live (default) | render (phase A) |
|---|---|---|
| what plays | the region's own original files, stretched in the read path | full-length files in `interchange/<session>/audiofiles/warped/` |
| region id | unchanged (edited in place) | a new region replaces the old one |
| saved as | the region property `warp="v=2;mode=...;follow=...;a=natural:source,..."` | `<WarpMap original-sources="..."><Anchor natural source/>` |
| modes | smooth, mixed, crisp, repitch | smooth |
| follows the tempo | yes (`region_set_follow_tempo`) | no |
| disk | nothing | a copy of the original per warp |

Both engines cut the map into the same pieces and render each stretched piece with the same code
(`libs/ardour/warp_render.cc`), so **a live warp and a render of the same anchors are the same samples**
(`warp_rt_test.py` checks it with tolerance 0). `region_bake_warp` turns a live warp into files when wanted (to
send a session elsewhere, say); `warp_set_options default_engine` picks the engine new warps use.

Sessions saved before phase B load as before: a `<WarpMap>` region still plays its render, an unwarped region has
no `warp` attribute at all and reads exactly as before (no warp code runs for it).

## How it plays

`WarpPlan::build` cuts the anchors into pieces:

1. **Copies**: every speed-1 span (unmoved, or moved by a whole number of samples) is read straight from the
   original file, sample for sample. A phrase that is only shifted is bit-identical to the original, just later.
2. **Units**: a run of consecutive stretched segments (a phase A "cluster") is one unit when it spans at most 30 s.
   A longer run is cut into 2-8 s units at its quietest anchors (anchors are added every second inside long
   segments to give it cut points; the mapping moves by at most half a sample). Each unit is rendered with
   RubberBand (R3 "finer", offline, channels together, keyframes from the anchors, 0.5 s of speed-1 context on
   each side) and joined to the copies with 4 ms linear crossfades inside the stretched span, as in phase A.
3. **Joins** between two units of a long run: a short crossfade between the two renders (both include the overlap),
   10 ms, or 2 ms where the original is quiet (below -50 dBFS) and always 2 ms in crisp mode.

A unit is a pure function of (original audio, the anchors it uses, mode): its cache key is a hash of those, not of
where the region sits, so a moved region, a copy of the region, undo and redo all find units already rendered.

**Read path.** `AudioRegion::read_from_sources` (the one place every read meets: disk reader refills, loops,
bounces, exports, analysis) asks the region's `WarpReader` for natural frames instead of the raw files when the
region has a live warp: copies come from the file, units from the cache (`WarpCache`, 256 MB by default,
least-recently-used units dropped first). These reads run on the butler and the session's I/O worker threads, never
on the process thread.

**Prefetch.** Two background threads (below the audio threads and the GUI in priority) render units ahead of time:
when a warp is set, every unit if they fit in half the cache, else those within `prefetch_seconds` (10 s) of the
region start, nearest the playhead first; again for every live region when a session opens and after a tempo
change moves a following region; and while playing, each read queues the units within 10 s ahead of what it read. A unit the read path
needs that is not ready yet is rendered on the reading thread (counted in `warp_status` as `inline`, and as
`inlineWhileRolling` when the transport rolls); a read that waits for a unit a prefetch thread is still rendering
is counted as `waitedWhileRolling` when the transport rolls. Both should stay 0, the tests check them.

**Locate, loop, export.** Nothing is stateful in the read path (no stretcher per region), so a locate into the
middle of a unit, a loop over a warp and an export read exactly the same samples as straight playback. The tests
check this with tolerance 0 (outside the engine's own declicks at transport start and before a loop point, which
are the same on unwarped audio).

## Following the tempo

`region_set_follow_tempo {region_id, on, clip_bpm?, mode?}` gives a region a clip tempo (default: the session tempo
at the region now, so switching on changes nothing). From then on the region's clip beats are pinned to session
quarters: clip beat 0 sits on quarter `qref`, clip beat b is original frame `sref + b * rate * 60 / bpm`.

When the tempo map changes (`tempo_set_points`, the editor, undo of either), every following region is re-placed
(its position is the sample of its first quarter, its length that of its last) and its anchors are rebuilt from the
map: one anchor per quarter, collinear ones merged, so a span where the session tempo equals the clip tempo is one
copy (bit-identical) and a constant different tempo is one stretched unit. Speeds outside 0.25x .. 4x are clamped
(`outOfRange` in the replies). Moving a following region moves it to new beats (`qref` follows the move). Undo of
a tempo change puts each following region back exactly, to the sample (a small history keyed by the tempo map
remembers where it was). A following region may be longer than its source (a slower tempo stretches it).

`tempo_set_points` replies list the regions that followed: `followRegions:[{regionId, positionSamples,
lengthSamples, outOfRange}]`.

## Modes

| mode | RubberBand | joins between units | for |
|---|---|---|---|
| smooth | R3 finer, standard window, channels together | 10 ms (2 ms where quiet) | vocals, pads, mixes (phase A's sound) |
| mixed | R3 finer, short window | 10 ms (2 ms where quiet) | guitars, keys, bass; lighter |
| crisp | R3 finer, short window | 2 ms | drums |
| repitch | none: varispeed, the original read along the warp map (4-point cubic) | none needed (the map is continuous) | Live's Re-Pitch: the pitch rises and falls with the speed, like tape |

R2 is not used: its keyframes land 2.5-3 ms late (measured in phase A), and R3 ignores the R2 transient options the
cue slots use. Spans that play at speed 1 are copies in every mode.

## Accuracy (measured)

- Speed-1 spans: bit-identical to the original in both engines (tolerance 0).
- The warp map of a following region: every clip beat on its quarter of the tempo map within 1 sample, on a
  constant tempo and across a ramp.
- Stretched audio: RubberBand R3 itself places onsets off its keyframe map by roughly `16-30 ms x (1 - speed)`
  (measured on a burst train with a stand-alone program against RubberBand 4.0.0, outside the engine: +3.2 ms at
  0.8x, -3.5 ms at 1.2x, -23 ms at 2x for smooth; short-window modes about 1.5x that). For the tempo changes music
  uses (a few percent) that is 0.5-2 ms; `warp_rt_test.py` allows median 4 ms, 90th percentile 6 ms, max 16 ms
  for a clip following 126 BPM and a 120 -> 132 BPM ramp. Smooth sometimes softens a drum attack (the worst burst,
  15 ms by the threshold measure): use crisp for drums. Phase A's mild-stretch figures (median 0.34 ms at about
  +-1.5 %) are unchanged.

## MCP tools

- `region_get_warp {region_id}`: anchors, `engine` (`live`, `render` or null), `mode`, `followTempo` (+ `clipBpm`,
  `startQuarter`, `endQuarter`, `effectiveAnchors`), `units {count, cached, stretchedSeconds, joinSamples}`,
  `speedRange`, `outOfRange`, `envelopeNotRemapped`, `playingSources`, `originalSources`.
- `region_set_warp {region_id, anchors, engine?, mode?}`: live (default) in place, or render (new region id,
  `previousRegionId`). `[]` with live clears the warp.
- `region_clear_warp {region_id}`, `region_set_warp_mode {region_id, mode}`, `region_set_follow_tempo {region_id,
  on?, clip_bpm?, mode?}`, `region_bake_warp {region_id}`: one undo step each.
- `warp_status {wait_idle_ms?, reset?}` and `warp_set_options {cache_mb?, prefetch_seconds?, default_engine?}`
  (this run of the engine only; not saved, not an undo step, the session is not marked changed).
- `track_bounce` gains `realtime` (play the range at real-time pace instead of freewheeling).
- Region listings (`track_get_regions`, ...) show `warped`, `warpEngine` and `followTempo`.

Schemas: `libs/surfaces/mcp_http/tools_json.inc`; table: its `README.md`.

## Tests

- `hypnomix/tests/warp/warp_test.py` (phase A, engine `render`; a vocal stem, port 4893): a phrase moved 30 ms
  later bit-identical outside the move, undo/redo, re-warp from the original, burst accuracy, joins, split, save
  and reopen, clear. Its render is bit-identical to round 3's after the core moved to `warp_render.cc`.
- `hypnomix/tests/warp/warp_rt_test.py` (phase B; synthetic clips only, port 4975; `--skip-cpu` leaves out the
  slow budget part):
  1. an unwarped region bounces as the original, sample for sample;
  2. a live warp is in place and writes no files; its bounce equals the phase A render of the same anchors
     (tolerance 0); unmoved and whole-sample-moved spans are the original bit for bit;
  3. a real-time bounce, and one starting (locating) inside a stretched unit, equal the offline bounce;
  4. undo/redo of the live warp, modes (crisp differs only in stretched spans; repitch keeps unmoved spans bit for
     bit and a stretched span is the original resampled along the map, within 1e-4; back to smooth gives the same
     samples), undo of a mode;
  5. follow the tempo: on changes nothing; 126 BPM and a 120 -> 132 BPM ramp keep the beats (map within 1 sample,
     audio within the tolerance above); other regions do not change; undo puts the region back exactly; a move
     moves the audio by the same samples;
  6. bake gives files with the same samples; undo returns to the live warp;
  7. save and reopen: the live warp and the following region come back and play the same; only live-warped
     regions carry a `warp` attribute;
  8. a loop over a warp, recorded through the Dummy backend's loopback: every pass equals the offline bounce;
  9. CPU: 8 stereo tracks with 58 s of stretch each (cut into units) pre-render faster than real time on the two
     prefetch threads, then 30 s of real-time playback with no xruns and no renders on the disk threads.

## Not done / known limits

- No warp handles in a UI yet; hypnomix (Python) does not write warp maps yet (`alignset`, `tighten`,
  `tempomap --conform`).
- The gain envelope and the waveform are not remapped through the warp: the envelope stays where it was on the
  timeline (`envelopeNotRemapped:true`), and peaks show the original audio, not the stretched one.
- A region whose audio is replaced by an effect that makes a new file (the editor's Time-FX, normalise to a new
  source, and so on) loses its live warp: the new region plays the processed file unwarped.
- Baking a following region gives a plain render that no longer follows the tempo.
- The cache options are per run of the engine (not saved). The cache is per process: two sessions open one after
  the other start cold.
- The original must be at the session's sample rate. Each phase A render is a full-length copy of the original and
  renders are never deleted automatically (Session > Clean-up does not look in `warped/`).
- Accuracy at the extremes (from phase A, still true): a 4x squeeze puts bursts 9-16 ms late, a 0.25x stretch
  smears the transient at the next anchor backwards.
- Not opened in the GTK GUI: tested headless through `hypnomix-engine` only.
