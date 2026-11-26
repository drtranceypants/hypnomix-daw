# Warp maps, phase A: Live's warp markers in Hypnomix

Branch `warp` (from `mcp-tools`). Build-plan step 2 of `LIVE_GAPS.md` (gap #1, the largest): an editable,
non-destructive warp map on an audio region, rendered offline. Phase B (real-time warp in
`AudioRegion::read_at`, regions that follow tempo) is not built.

## What a warp map is

A list of anchors on a region, like Live's warp markers. Each anchor says: the original audio recorded at
`source_time` plays at session time `timeline_time`.

- Between two anchors the audio is stretched (or squeezed) evenly.
- Before the first and after the last anchor it plays at normal speed, with the nearest anchor's offset. So an
  unmoved anchor on each side of a move keeps everything outside it exactly as recorded (Live's guard markers;
  `alignset` already writes them one beat outside the clip).
- Speeds are limited to 0.25x .. 4x per segment, and both times must increase (audio never plays backwards).

Stored in the region's XML, in frames of the ORIGINAL source (so moving, trimming, splitting and copying the
region keep it valid):

```xml
<Region ... master-source-0="315" master-source-1="316">
  ...
  <WarpMap original-sources="315 316">
    <Anchor natural="485100" source="485100"/>
    <Anchor natural="534933" source="533610"/>
    <Anchor natural="732060" source="732060"/>
  </WarpMap>
</Region>
```

`natural` is where the anchor sits on the region as if it were not warped (timeline sample = region position +
natural - region start); `source` is the original frame that plays there.

## How it plays (phase A)

`ARDOUR::RegionWarp::apply` (`libs/ardour/region_warp.cc`):

1. Finds the ORIGINAL sources (the map's `original-sources`, which are also the region's master sources), never
   an earlier render. Every change re-renders from the original take, as the user's "always start from scratch"
   rule asks.
2. Splits the map into speed-1 spans (unmoved, or shifted by a whole number of samples) and stretched clusters.
3. Copies every speed-1 span sample for sample from the original (a whole-sample shift is a copy too, so a
   moved phrase that is only shifted is bit-identical to the original, just later).
4. Renders each stretched cluster with RubberBand (R3 "finer" engine, offline, channels together, the keyframe
   map from the anchors, 0.5 s of context on each side), and joins it to the copies with 4 ms linear crossfades
   placed inside the stretched span.
5. Writes a full-length file per channel to `interchange/<session>/audiofiles/warped/<name>.warpN.wav` (the same
   length as the original, so region start/length stay valid), and replaces the region in its playlist by a copy
   that plays the render: position, start, length, gain, envelope, fades and region FX unchanged; the map and the
   original sources (master sources) go with it. One undo step ("warp region").
6. An empty map (or `RegionWarp::clear`) puts a region on the original sources back: the original audio, sample for
   sample. One undo step ("clear region warp").

The session's audio search path now includes `audiofiles/warped/` so renders are found on reload.

## Why the copy stitch (the "Not verified" question in LIVE_GAPS.md)

Confirmed by test, `hypnomix/tests/warp/setmapping_check.py` (the same calls as `LuaAPI::Rubberband::set_mapping`
/ `process`, Homebrew RubberBand 4.0.0, 10 s of the Hollow vocal, a phrase moved 30 ms, ratio 1):
**RubberBand re-synthesises every sample, moved or not.** In the unmoved head and tail 0.0% of samples are
identical, for every engine, even with an identity-only map:

| engine | max diff, unmoved head | max diff, unmoved tail | moved phrase lag (target 30 ms) |
|---|---|---|---|
| R2 default | 4.7e-2 | 8.4e-1 | 33.24 ms |
| R2 percussive (what LuaAPI gives for `percussive=false`: the flag is inverted) | 2.6e-2 | 7.6e-1 | 32.63 ms |
| R3 finer | 1.1e-2 | 2.2e-1 (identity map: 8.2e-6) | 30.07 ms |

So the original must be stitched back outside the stretched spans (done), and R3 is the engine to use (R2 lands
2.5-3 ms late). Also found: `LuaAPI::Rubberband::retrieve` stops when `available()` returns 0; with R2 that
drops the tail (437165 of 441000 samples here). The warp render drains until `available()` returns -1.

## MCP tools

`region_get_warp {region_id}`, `region_set_warp {region_id, anchors:[{source_time, timeline_time}]}`,
`region_clear_warp {region_id}` (schemas in `libs/surfaces/mcp_http/tools_json.inc`, table in its `README.md`).
Setting or clearing returns the NEW region id (the region is replaced) with `previousRegionId`.

## Test

`hypnomix/tests/warp/warp_test.py` (needs the engine built with `hypnomix/engine`; default port 4893):
a new 44.1 kHz session with the Hollow vocal stem, then

- a phrase moved 30 ms later: 0-11.0 s and 16.6 s-end bit-identical to the original, the moved span the
  original shifted by exactly 1323 samples, word onsets 0.00 ms off target;
- one undo step back to the original region, redo;
- re-warp of the warped region (a stretch): rendered from the original, unmoved spans bit-identical;
- a synthetic burst track stretched and squeezed: 55 bursts, median 0.34 ms, worst 1.50 ms from where the map
  puts them (the `docs/ALIGN.md` measure: within 1.5 ms median);
- no clicks at the joins, split keeps the map on both halves, bad maps refused;
- save, quit, reopen: the map, the render and the original sources persist; a bounce of the warped track is the
  render sample for sample;
- clear: the region plays the original files again (a bounce is the original sample for sample), undo/redo.

Result 2026-11-26: 47 passed, 0 failed.

## Not done / known limits

- Phase A only: offline renders, no real-time stretch, no "follows tempo" (#2), no warp handles in any UI.
- hypnomix (Python) does not write Ardour warp maps yet (`alignset`, `tighten`, `tempomap --conform`).
- Each render is a full-length copy of the original (a 7.6 min stereo stem: about 160 MB as float); old renders
  are never deleted (Session > Clean-up does not look in `warped/`).
- The original must be at the session's sample rate.
- Warping replaces the region (new id), like Ardour's own Time-FX; anything holding the old id must re-read it.
- On a stretched vocal the cross-correlation onset measure is noisy (phase-vocoder smearing); the accuracy of
  stretched spans is checked on the burst track instead.
- Not opened in the GTK GUI: tested headless through `hypnomix-engine` only.
- Accuracy is measured for mild stretches only (about +-1.5 %, as alignment needs). At the extremes the
  validation allows (checked 2026-11-26 on a burst track): a 4x squeeze puts bursts 9-16 ms late, and a 0.25x
  stretch smears the transient at the next anchor backwards (up to 0.43 peak in the 50 ms before it).
- `region_set_warp` refuses a non-array `anchors` (it used to clear the map), anchor times beyond +-1e7 s
  (or +-1e12 samples), and a region that is no longer on a track before rendering anything.
