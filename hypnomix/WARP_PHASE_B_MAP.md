# Warp Maps, Phase B: Real-Time Warping Map

Architecture map for adding real-time audio warping and tempo-following regions to the HypnoMix Studio engine. The file:line references were checked against the tree. The design advice in sections 2, 3 and 7 is a proposal: none of it has been measured yet.

---

## 1. Current Audio Read Path (`DiskReader` to `AudioRegion::read_at`)

Playback audio flows in two halves: non-real-time refill on the butler / I/O worker threads, and lock-free consumption on the real-time audio process thread.

### A. Real-time consumption (process thread)

1. `AudioEngine::process_callback` sets the global port varispeed ratio (`Port::set_varispeed_ratio`, `libs/ardour/audioengine.cc:503`) and runs the session cycle.
2. `Session::process_routes` (`libs/ardour/session_process.cc:240-294`) runs each route via `_process_graph->process_routes(...)` (`line 262`) or directly via `Route::roll` (`line 278`).
3. `Route::roll` (`libs/ardour/route.cc:4399-4423`) calls `Route::run_route` (`line 4417`) -> `Route::process_output_buffers` (`libs/ardour/route.cc:391-600`).
4. `Route::process_output_buffers` advances `start_sample` / `end_sample` by `_signal_latency + _output_latency` (`libs/ardour/route.cc:421, 462-463`) and invokes each processor, including `_disk_reader->run(...)` (`libs/ardour/route.cc:539-593`).
5. `DiskReader::run` (`libs/ardour/disk_reader.cc:316-572`, **process thread**) enforces `speed` in `{-1, 0, 1}` (`line 373`). For each channel, it reads `disk_samples_to_consume` (0 or `nframes`) from the per-channel ring buffer `chaninfo->rbuf->read(...)` (`line 458`), applies `_declick_amp` (`line 494`), and updates `playback_sample` (`lines 527-537`).
6. At the end of `DiskReader::run` (`lines 541-567`), if `rbuf->write_space() >= _chunk_samples` (default 65,536 samples, `disk_reader.cc:151-154`; or half buffer when slaved), it sets `_need_butler = true`.
7. `Route::roll` (`libs/ardour/route.cc:4419-4421`) propagates `_disk_reader->need_butler()` to `need_butler`, and `Session::process_with_events` / `Session::process_without_events` calls `_butler->summon()` (`libs/ardour/session_process.cc:658, 745, 791`).

### B. Asynchronous refill (butler and I/O worker threads)

1. `Butler::thread_work` (`libs/ardour/butler.cc:187-367`, **butler thread**) wakes on `_xthread.receive(...)` (`line 208`) and refreshes its thread-local tempo map via `Temporal::TempoMap::fetch()` (`line 233`).
2. If transport work (locate, overwrite, stop) is pending, it runs `Session::butler_transport_work()` (`libs/ardour/butler.cc:241-244` -> `libs/ardour/session_transport.cc:1188-1277`).
3. For normal refill, `Butler::thread_work` queues `tr->do_refill()` for every active track into `_session.io_tasklist()` and calls `tl->process()` (`libs/ardour/butler.cc:280-317`).
4. `IOTaskList::process` (`libs/ardour/io_tasklist.cc:110-129`) runs tasks in parallel across `_workers` (**I/O worker threads**, `lines 132-186`) when `_n_threads > 1 && _tasks.size() > 2`, or directly on the **butler thread** otherwise. Each worker thread allocates its own `DiskReader` working buffers (`line 144`) and calls `Temporal::TempoMap::fetch()` before each batch (`line 171`).
5. `Track::do_refill` (`libs/ardour/track.cc:633-636`) calls `DiskReader::do_refill` (`libs/ardour/disk_reader.cc:1165-1169`) -> `DiskReader::refill` (`line 1191`) -> `DiskReader::refill_audio` (`libs/ardour/disk_reader.cc:1218-1411`).
6. `DiskReader::refill_audio` computes a chunk size (256 KB to 4 MB, rounded to 16 KB, `lines 1327-1338`). It loops **channel by channel** (`for chan_n = 0..c->size()`, `line 1349`), resetting `file_sample_tmp = fsa` on each channel (`line 1357`), calling `DiskReader::audio_read(..., file_sample_tmp, to_read, rci, chan_n, reversed)` (`line 1374`), and writing the returned samples into `chan->rbuf->write(...)` (`line 1380`).
7. `DiskReader::audio_read` (`libs/ardour/disk_reader.cc:1048-1162`) handles loop boundaries (`lines 1075-1107`) and reverse playback (`lines 1083-1086, 1141-1143`). In a `while (cnt)` loop, it calls `audio_playlist()->read(sum_buffer, mixdown_buffer, gain_buffer, timepos_t(start), timecnt_t::from_samples(this_read), channel)` (`line 1113`), then optionally applies loop declick or loop crossfade (`lines 1118-1139`).
8. `AudioPlaylist::read` (`libs/ardour/audio_playlist.cc:176-315`) zeroes `buf` (`line 203`), locks the playlist (`line 209`), gathers all regions overlapping `[start, start + cnt)` sorted by descending layer (`lines 214-215`), subtracts opaque region bodies into `done` (`lines 227-273`), and iterates `to_do` **backwards** (bottom layer to top layer, `line 277`), calling `i->region->read_at(buf + soffset, mixdown_buffer, gain_buffer, read_pos, read_cnt, chan_n)` (`line 293`).
9. `AudioRegion::read_at` (`libs/ardour/audioregion.cc:658-1149`) acquires `_read_lock` and `_cache_lock` (`lines 805-807`):
   - **No region FX fast path (`lines 833-857`):** skips `_readcache`, calls `read_from_sources(_sources, lsamples, mixdown_buffer, pos, n_read, chan_n)` (`line 835` -> `libs/ardour/audioregion.cc:1164-1215` -> `AudioSource::read` at `line 1186`), applies `_envelope` and `_scale_amplitude` (`lines 840-854`), and jumps to `endread`.
   - **Region FX / multi-channel cache path (`lines 818-822, 859-1018`):** on a cache miss, reads **all channels** (`for chn = 0..n_chn`, `line 903`) into `_readcache` (`BufferSet`), applies gain/envelope/pre-FX fades, runs `apply_region_fx(_readcache, ...)` (`line 987` -> `libs/ardour/audioregion.cc:2786-2852`) across all channels together, caches `[_cache_start, _cache_end)`, and copies `chan_n` into `mixdown_buffer`. Subsequent channels hit the cache at `lines 818-822`.
   - **Fades and mixdown (`lines 1028-1148`):** applies inverse fade-in/fade-out to lower-layer audio already in `buf`, mixes or copies `mixdown_buffer` into `buf`, and adds any FX tail (`lines 1137-1146`).

### C. Locate, overwrite, and offline bounce paths

- **Locate (`butler` / `IOTaskList` threads):** `Session::butler_transport_work` -> `Session::non_realtime_locate` (`libs/ardour/session_transport.cc:1300-1390`) -> `IOTaskList` -> `Route::non_realtime_locate` (`libs/ardour/route.cc:6176-6198`) -> `DiskIOProcessor::non_realtime_locate` (`libs/ardour/disk_io.cc:208-213`) -> `DiskReader::seek` (`libs/ardour/disk_reader.cc:878-983`). `DiskIOProcessor::non_realtime_locate` always passes `complete_refill = true` (`disk_io.cc:212`), so a locate never takes the in-buffer shortcut (`internal_playback_seek`, `lines 918-921`); that shortcut is used for small seeks on the process thread (`disk_reader.cc:446-447`). A locate resets `rbuf`, shifts back by `reservation_size()` (`lines 935-947`), calls `do_refill_with_alloc`, and advances `read_ptr` by `shift` (`lines 977-979`).
- **Live edit overwrite (`process` sets flag, `butler` refills):** `AudioRegion::send_change` -> `Playlist::region_changed` (`libs/ardour/playlist.cc:1689-1745`) -> `Track` -> `DiskReader::playlist_modified` (`libs/ardour/disk_reader.cc:286-289`) -> `Session::request_overwrite_buffer`. On the process thread, `DiskReader::set_pending_overwrite` (`disk_reader.cc:604-672`) snapshots `overwrite_offset` and `overwrite_sample`. On the butler thread, `Session::non_realtime_overwrite` (`session_transport.cc:1280-1297`) calls `DiskReader::overwrite_existing_buffers` -> `overwrite_existing_audio` (`disk_reader.cc:675-822`), which re-reads from `audio_read()` directly into `rbuf->buffer()`.
- **Track bounce (`calling thread`, non-RT):** `Track::bounce_range` (`libs/ardour/track.cc:1034-1051`) -> `Session::write_one_track` (`libs/ardour/session.cc:6423-6670`) -> `AudioTrack::export_stuff` (`libs/ardour/audio_track.cc:206-244`), which calls `AudioPlaylist::read` channel-by-channel (`lines 221, 231`), bypassing `DiskReader`.

---

## 2. Where a Per-Region Real-Time Stretcher Should Sit

### Option A (Recommended): Inside `AudioRegion::read_at` (butler / I/O worker threads)

Place a lazy per-region `RegionWarpState` (holding a `RubberBandStretcher`, input cursor, and output FIFO) inside `AudioRegion::read_at`, reusing the multi-channel `_readcache` pattern already built for Region FX (`libs/ardour/audioregion.cc:805-1018`).

### Option B: Process thread (`DiskReader::run` or a new track `Processor`)

Run `RubberBandStretcher` on the audio callback thread after `DiskReader` or inside a custom playlist reader on the process thread.

### Trade-off Comparison

| Concern | Option A: `AudioRegion::read_at` (butler / I/O threads) | Option B: Process thread (`DiskReader::run` / processor) |
|---|---|---|
| **Real-time safety & CPU** | Runs off the audio thread. `IOTaskList` (`libs/ardour/io_tasklist.cc:113-186`) spreads tracks across CPU cores automatically. Large chunks (65,536+ samples) amortize RubberBand overhead and never cause audio dropouts on a seek or ratio jump. | RubberBand R3 `OptionEngineFiner` is heavy and allocates on reset/reconfigure. Pumping lookahead silence on a region start can spike a single audio cycle and cause xruns. |
| **Multi-channel phase coherence** | `read_at` already locks `_read_lock` and reads all channels together into `_readcache` on channel 0 (`audioregion.cc:903-1017`). One `RubberBandStretcher` with `OptionChannelsTogether` serves all channels cleanly. | `DiskReader::run` receives all channels in one call, so multi-channel is easy, **but** only if warping sits at the track level (which breaks per-region maps). |
| **Seeking & locate** | Handled naturally. When `read_at` sees a non-contiguous `internal_offset != _warp_pos`, it resets the stretcher, seeks source input back by `getPreferredStartPad()` / pre-roll context, pumps/discards `getStartDelay()`, and resumes (the exact pattern `_fx_pos` / `_fx_latent_read` uses at `audioregion.cc:868-878, 2811-2845`). Small in-buffer seeks (`disk_reader.cc:446-447`) need nothing, because the ring buffer already holds stretched audio; a real locate always refills (`disk_io.cc:212`), so it always re-primes. | Requires extra `realtime_locate()` plumbing to every active region, plus either pre-loading entire regions in RAM (costly for long stems) or stalling waiting for disk I/O. |
| **Loop ranges** | `DiskReader::audio_read` splits reads at `loop_end` and jumps back to `loop_start` (`disk_reader.cc:1094-1152`), and `setup_preloop_buffer` (`disk_reader.cc:2032-2064`) reads pre-loop audio once. In `read_at`, the loop wrap looks like a normal discontinuity and primes cleanly. One caveat: `setup_preloop_buffer` reads at `loop_start - loop_fade_length`, which jumps `_warp_pos` once when the loop starts; keeping a small read cache or allowing re-prime handles it. | Must track loop wrap inside the process thread and maintain a second stretcher (or pre-loop cache) for `XFadeLoop` crossfades. |
| **Varispeed** | Works with zero changes. `DiskReader::run` always runs at `speed` in `{-1, 0, 1}` (`disk_reader.cc:373`). Varispeed resampling happens at the `AudioPort` boundary (`Port::set_varispeed_ratio`, `audioengine.cc:503`). At >2x transport speed, `refill_audio` refills more eagerly (`disk_reader.cc:1272`), which simply calls `read_at` more often. | Same port varispeed behavior, but high varispeed increases process-thread DSP load on top of stretch load. |
| **Latency reporting** | **Zero route latency.** Like Region FX (`audioregion.cc:868-878, 2831-2845`), the butler has full random access to the source file and compensates RubberBand's `getStartDelay()` internally by reading ahead and discarding initial delay samples. No PDC graph recalculation is needed when adding, editing, or toggling warp on a region. | Cannot read ahead of disk synchronously without either buffering whole regions in RAM or reporting RubberBand's start delay as route latency (causing PDC jumps whenever a warped region starts or stops). |
| **Memory per region** | Lazy allocation: only regions with an active warp map or tempo-follow flag allocate a stretcher, and only while being read (evict on transport stop or LRU). An R3 stereo stretcher + `_readcache` (65,536 frames stereo float = 512 KB) is ~2-4 MB per **currently playing** warped region; idle regions hold 0 bytes of stretcher state. | To avoid disk I/O on the process thread, each region would need its audio pre-loaded in RAM (like `AudioTrigger::data`), which does not scale to full-song multitracks (100+ MB per stem). |
| **Many regions on one track** | Only regions overlapping the current refill window (`AudioPlaylist::read`, `audio_playlist.cc:214`) are touched. Non-overlapping regions can even share a small pool or release their stretcher after leaving the play window. | Track-level processor would need to juggle a list of active regions, their boundaries, and multiple stretchers during overlap. |
| **Crossfades (warped + unwarped)** | **Works automatically.** `AudioPlaylist::read` reads each region independently bottom-to-top (`audio_playlist.cc:277-293`), and `AudioRegion::read_at` applies fades and inverse fades into `buf` (`audioregion.cc:1030-1135`) *after* filling `mixdown_buffer`. Whether the lower or upper region is warped, unwarped, or both, the fade math operates on already-aligned timeline samples. | A track-level stretcher after playlist mixdown cannot stretch one region without stretching the unwarped region underneath it during a crossfade. |
| **Offline bounce (`Track::bounce_range`)** | **Works automatically.** `AudioTrack::export_stuff` (`audio_track.cc:206-244`) calls `AudioPlaylist::read` -> `AudioRegion::read_at` directly. | Bypassed unless duplicated into `AudioTrack::export_stuff`. |

**Conclusion:** Option A (`AudioRegion::read_at`, backed by `_readcache`) is the only architecture that fits HypnoMix Studio's butler/ring-buffer engine without breaking crossfades, PDC, RAM limits, or bounces.

**Open question before choosing Option A as written:** a streaming real-time stretcher's output depends on where it was started. After a locate, a loop wrap or a bounce, the same span can sound slightly different from a play-through, so "playback = bounce" is not guaranteed. Real-time mode also takes no keyframe map (only `setTimeRatio`), so anchor accuracy depends on the ratio steering in section 5. An alternative with the same hook point: render each stretched span with offline mode (`study()` + `setKeyFrameMap()`, as `region_warp.cc:197-223` does) on the disk threads when it is first read, and keep it in a RAM cache. That output depends only on the audio and the map. Measure both before step 2.

**One detail to watch in Option A (reverse playback):** `DiskReader::audio_read` reads chunks backwards when `reversed == true` and reverses samples with `swap_by_ptr` (`libs/ardour/disk_reader.cc:1083-1086, 1141-1143`). Every reverse chunk jumps `pos` backwards. That will trigger a stretcher re-prime per chunk unless reverse playback either accepts the per-chunk prime (acceptable for scrub/rewind) or falls back to linear interpolation when `reversed`.

---

## 3. How `AudioTrigger` Already Does Real-Time Stretching

`AudioTrigger` (`libs/ardour/ardour/triggerbox.h:524-650`, `libs/ardour/triggerbox.cc:1496-2425`) runs a real-time `RubberBandStretcher` on cue slots.

### Exact call sequence

1. **Load entire region into RAM (worker thread):** `TriggerBoxThread` calls `AudioTrigger::set_region_in_worker_thread_internal` (`triggerbox.cc:1761-1833`) -> `AudioTrigger::load_data` (`triggerbox.cc:1960-1986`), which copies the full region into `AudioData data`.
2. **Estimate clip tempo (worker thread):** `AudioTrigger::estimate_tempo` (`triggerbox.cc:1836-1841`) -> `AudioTrigger::set_segment_tempo` (`triggerbox.cc:1528-1569`), storing `_segment_tempo` and `_beatcnt`.
3. **Create stretcher (worker thread / UI property update):** `AudioTrigger::setup_stretcher` (`triggerbox.cc:1901-1906`) calls `AudioTrigger::alloc_stretcher` (`triggerbox.cc:1878-1898`):
   - Maps `Trigger::StretchMode` (`Crisp`, `Mixed`, `Smooth`, `triggerbox.h:136-140`) to `OptionTransientsCrisp`, `OptionTransientsMixed`, `OptionTransientsSmooth` (`triggerbox.cc:1890-1894`).
   - Constructs `new RubberBandStretcher(sample_rate, nchans, OptionProcessRealTime | ro, 1.0, 1.0)` (`lines 1896-1897`).
   - Calls `_stretcher->setMaxProcessSize(rb_blocksize)` where `rb_blocksize = 1024` (`lines 1866, 1905`).
4. **Reset on trigger start/loop (process thread):** `AudioTrigger::retrigger` (`triggerbox.cc:1989-2001`) calls `AudioTrigger::reset_stretcher` (`triggerbox.cc:1869-1875`), which calls `_stretcher->reset()` and clears `got_stretcher_padding`, `to_pad`, `to_drop`.
5. **Compute session BPM (process thread):** `TriggerBox::run_cycle` (`triggerbox.cc:5397-5408`) grabs `TempoMap::use()`, evaluates `bpm = tmap->quarters_per_minute_at(timepos_t(start_beats))`, and passes `bpm` into `_currently_playing->run(...)` (`line 5540`) -> `AudioTrigger::audio_run<true>` (`triggerbox.cc:2005-2345`).
6. **Set ratio and prime start delay (process thread, `audio_run`):**
   - Sets `_stretcher->setTimeRatio(_segment_tempo / bpm)` (`lines 2069-2070`).
   - On the first call after reset (`!got_stretcher_padding`, `lines 2095-2106`), queries:
     - Under `HAVE_RUBBERBAND_3_0_0`: `to_pad = _stretcher->getPreferredStartPad()` and `to_drop = _stretcher->getStartDelay()` (`lines 2097-2098`).
     - Older RubberBand: `to_pad = to_drop = _stretcher->getLatency()` (`lines 2101-2102`).
   - Feeds `to_pad` samples of silence via `_stretcher->process(&bufp[0], limit, false)` (`lines 2108-2127`).
7. **Feed and drain loop (process thread, `audio_run`):**
   - While `_stretcher->available() < nframes`, feeds `rb_blocksize` (1024) samples from `audio_data(chn) + read_index` via `_stretcher->process(in, to_stretcher, at_end)` (`lines 2141-2169`).
   - Drops initial delay output: `if (to_drop && avail)` retrieves `min(avail, to_drop, scratch_cap)` into scratch and discards it (`lines 2173-2178`).
   - Retrieves `from_stretcher` output samples via `_stretcher->retrieve(&bufp[0], from_stretcher)` (`line 2199`) and accumulates them into `bufs` (`lines 2247-2266`).

### What can be reused vs. what must change for Phase B

- **Reuse:**
  - The `Trigger::StretchMode` (`Crisp`, `Mixed`, `Smooth`) names. Not the mapping itself: `OptionTransients*` (`triggerbox.cc:1890-1894`) is read only by the R2 engine, and R3 (`OptionEngineFiner`) ignores it, so under R3 the modes need their own option word (for example `OptionWindowShort` for crisp, `OptionFormantPreserved` for vocals).
  - The RubberBand v3 priming pattern: `reset()` -> `setTimeRatio(...)` -> feed `getPreferredStartPad()` -> pump source chunks -> discard `getStartDelay()` output samples.
  - The block-feeding loop (`rb_blocksize = 1024`, feeding until `available() >= needed`).
- **Must NOT reuse as-is:**
  - **Engine flags:** `AudioTrigger::alloc_stretcher` (`triggerbox.cc:1896`) omits `OptionEngineFiner` (R3) and `OptionChannelsTogether`. Phase B must enable both (matching `region_warp.cc:197-200`) so timing accuracy stays within 1.5 ms and stereo phase stays locked.
  - **Silence vs. real pre-roll padding:** `AudioTrigger` pads with silence because cue slots start at sample 0. When seeking into the middle of a region (or entering a stretched span after a speed-1 span), Phase B can feed **actual preceding source audio** (`in_pos - pad`) instead of silence, avoiding fade-in transients mid-phrase.
  - **Partial drop in `AudioTrigger` (possible, not tested):** `triggerbox.cc:2173-2178` drops at most one scratch buffer (`capacity()`, about one process block) per `process()` call. If the stretcher already holds `nframes` after that, the feed loop ends with `to_drop > 0` and the rest of the start delay is played. Phase B should drain `to_drop` in a loop before emitting output.
  - **Single constant ratio:** `AudioTrigger` uses one ratio per cycle (`_segment_tempo / bpm`) without anchor phase correction. Phase B must track cumulative `(timeline_pos, source_pos)` error against the warp map and nudge `setTimeRatio()` so anchors never drift.
  - **RAM pre-loading:** `AudioTrigger::load_data` loads whole regions into RAM. Phase B must stream chunks from `_master_sources` via `read_from_sources`.

---

## 4. Phase A Rendered Cache vs. Phase B Real-Time Playback

### How Phase A chooses the warped audio today

`AudioRegion::read_at` has **zero warp-aware code** today. It simply reads `this->_sources` (`libs/ardour/audioregion.cc:835, 910`).

Phase A (`libs/ardour/region_warp.cc`) makes warped audio play by swapping the region's sources offline:

1. `RegionWarp::apply` (`region_warp.cc:544-598`) resolves the original take via `RegionWarp::original_sources` (`region_warp.cc:516-541`), reading `_warp_map.original_sources()` if already warped or `region->audio_source(c)` otherwise.
2. `render()` (`region_warp.cc:334-464`) splits the anchors into speed-1 copy spans and stretched clusters (`lines 344-390`). Each cluster is rendered offline with RubberBand R3 (`OptionProcessOffline | OptionChannelsTogether | OptionEngineFiner`, `lines 197-201`), `study()` + `setKeyFrameMap()` (`lines 211-223`), 0.5 s context on each side (`line 190`), drained until `available() < 0` (`lines 254-264`), and crossfaded into speed-1 copies over 4 ms (`lines 280-298`, `crossfade_length` at `line 510`).
3. The full-length rendered files are written to `interchange/<session>/audiofiles/warped/<name>.warpN.wav` (`lines 399-462`). Session reload finds them because `Session::search_path_for` appends `audiofiles/warped` (`libs/ardour/session.cc:7223-7235`) and `Session::construct_peak_filepath` locates peak files using `/interchange/` (`libs/ardour/session.cc:5276-5290`).
4. `replace_in_playlist()` (`region_warp.cc:467-505`) creates a new `AudioRegion` whose `_sources` are the rendered `.warpN.wav` files, sets `_master_sources` to the original files (`line 494`), copies `_warp_map` onto it (`line 495`), and calls `pl->replace_region(region, nr, region->position())` (`line 501`) inside one undo step.
5. `AudioRegion::state()` (`libs/ardour/audioregion.cc:1280-1282`) writes `<WarpMap original-sources="..."><Anchor .../></WarpMap>` into the region XML, and `AudioRegion::_set_state()` (`libs/ardour/audioregion.cc:1317, 1327-1329`) restores it.

### What Phase B replaces vs. keeps

- **Replaces (default interactive playback):**
  - Editing warp anchors or tempo-follow updates `_warp_map` **in place** on the existing `AudioRegion` (no new region ID, no `.warpN.wav` disk render, no 160 MB file per edit).
  - The region keeps `_sources == _master_sources` (the original take).
  - `AudioRegion::read_at` inspects `_warp_map` (and tempo-follow state): speed-1 spans copy directly from `_sources` (preserving bit-identical unmoved audio); stretched spans stream through the per-region real-time RubberBand R3 stretcher with 4 ms crossfades at speed-1 boundaries.
  - Editing the map invalidates `_readcache`, emits a region change so `Playlist::region_changed` -> `DiskReader::playlist_modified()` overwrites playback buffers immediately.
- **Keeps:**
  - **Backward compatibility for Phase A sessions:** If a loaded region has `_warp_map` and `_sources != original_sources` (i.e. it points at a Phase A `.warpN.wav`), either keep playing its rendered `_sources` directly (skipping real-time warp to avoid double-warping!) or offer an upgrade path that repoints `_sources` back to `original_sources` when real-time warp is active. Checking `sources_match_original()` makes old sessions load safely.
  - **Offline render fallback (`RegionWarp::render`):** Keep the offline two-pass R3 `study()` + `setKeyFrameMap()` renderer as an optional "freeze/bake warp" or high-quality export mode, because offline two-pass analysis with global keyframe mapping is slightly cleaner at extreme stretch ratios than causal real-time stretching.

---

## 5. What "Region Follows Tempo" Needs

### Where the tempo map is read

`Temporal::TempoMap` uses thread-local RCU pointers (`libs/temporal/temporal/tempo.h:752-797`):

- The **butler thread** refreshes its snapshot at the top of every loop (`Temporal::TempoMap::fetch()`, `libs/ardour/butler.cc:233`).
- Every **`IOTaskList` worker thread** refreshes its snapshot before draining tasks (`Temporal::TempoMap::fetch()`, `libs/ardour/io_tasklist.cc:171`).
- Inside `AudioRegion::read_at`, calling `Temporal::TempoMap::use()` (`tempo.h:773`) is lock-free, allocation-free, and guaranteed consistent for the whole refill call.
- Key query methods on `TempoMap` (`libs/temporal/temporal/tempo.h:973-1050`):
  - `quarters_per_minute_at(timepos_t)` (`line 984`)
  - `quarters_at_sample(samplepos_t)` (`line 1048`)
  - `sample_at(Beats const&)` (`line 1004`)
  - `tempo_at(superclock_t)` (`line 974`) and `TempoMetric::superclocks_per_note_type_at_superclock(superclock_t)` (`lines 489-494`, which handles exponential ramps via `exp(-omega * (sc - sclock))`).

### How a music-time region follows tempo today

Today, a music-time `AudioRegion` moves its **start position** when tempo changes, but **never stretches its audio or duration**:

1. `Region::set_position_time_domain(Temporal::BeatTime)` (`libs/ardour/region.cc:686-731`) converts only the region's `position` to `BeatTime`, while explicitly preserving `length().distance()` in `AudioTime` (samples). The comment at `region.cc:698-707` notes this is intentional until disk-reader time-stretching exists.
2. `AudioRegion::ensure_length_sanity()` (`libs/ardour/audioregion.cc:2855-2867`) forces `_length` to an integer sample count in `AudioTime`.
3. `Region::_set_state` (`libs/ardour/region.cc:1559-1583`) clamps an `AudioTime` region's length to `_sources.front()->length()`.
4. When the tempo map changes, `TempoMap::MapChanged` fires `Session::tempo_map_changed()` (`libs/ardour/session.cc:552, 6094-6104`) -> `_playlists->update_after_tempo_map_change()` (`line 6101`) -> `Playlist::update_after_tempo_map_change()` (`libs/ardour/playlist.cc:3083-3092`) -> `Region::update_after_tempo_map_change()` (`libs/ardour/region.cc:742-782`).
5. For any region not purely `AudioTime`, `Region::update_after_tempo_map_change()` calls `send_change(Properties::start | Properties::length)` (`region.cc:774-781`), which flows into `Playlist::region_changed` (`libs/ardour/playlist.cc:1711-1740`) -> `notify_contents_changed()` -> `DiskReader::playlist_modified()` -> `DiskReader::overwrite_existing_buffers()`.

### What must change and how to derive the stretch ratio per sample position

1. **Region properties (persisted in XML):**
   - `follow-tempo` (`bool`, default `false`).
   - `stretch-mode` (`Crisp` / `Mixed` / `Smooth`, matching `Trigger::StretchMode` plus formant option).
   - Native tempo / beat reference: either a constant `source-bpm` (or `SegmentDescriptor` from `Region::tempo()`, `libs/ardour/region.cc:2608-2615`, estimated via `AudioSource::estimate_tempo` when unset), OR beat-domain anchors (`beat` -> `source_sample`) in `WarpMap`.
   - Allow a tempo-following `AudioRegion` to store its duration in `Temporal::BeatTime` (relaxing `ensure_length_sanity()` at `audioregion.cc:2855-2867` and the source-length clamp at `region.cc:1567` when `follow_tempo` is true, because a region slowed to 0.5x has timeline length `2 * source_length`).
2. **Mapping timeline sample `t` to source sample `s(t)`:**
   - Let `tmap = Temporal::TempoMap::use()`.
   - Convert the region's timeline anchor `pos_beats = tmap->quarters_at_sample(position_sample())` (or directly `position().beats()` when in `BeatTime`).
   - For any timeline sample `t` inside the region, its musical offset from region start is:
     `b(t) = (tmap->quarters_at_sample(t) - pos_beats).to_double()` (in quarter notes).
   - **Case 1 — tempo-follow only (no custom warp anchors):** with native clip tempo `bpm_src` and sample rate `sr`, the source frame is `s(t) = start_sample() + b(t) * (60.0 / bpm_src) * sr`.
   - **Case 2 — tempo-follow + warp anchors:** store anchors as `(beat_offset, source_frame)` (or convert existing `natural` frames to `beat_offset = (natural - start) * bpm_src / (60 * sr)` when enabling tempo-follow). Evaluate piecewise-linear `s(b(t))` across anchors.
3. **Deriving RubberBand's `timeRatio` per block `[t0, t1)`:**
   - RubberBand defines `timeRatio = output_samples / input_samples` (values > 1 stretch slower; values < 1 squeeze faster).
   - Over a processing sub-block `[t0, t1)` (e.g., 256–1024 output samples, small enough to track ramped tempos cleanly):
     - Ideal input span: `ds_ideal = s(t1) - s(t0)`.
     - Actual remaining source distance from the stretcher's current input cursor `s_cur`: `ds_target = s(t1) - s_cur`.
     - Ratio for this sub-block: `ratio = (t1 - t0) / ds_target` (clamped to `[0.25, 4.0]`).
   - Using `s(t1) - s_cur` instead of instantaneous `bpm_src / session_bpm` automatically integrates exponential tempo ramps (`TempoPoint::actually_ramped()`) and acts as a phase-locked loop so RubberBand's internal rounding never lets audio drift away from the beat grid or warp anchors.
   - If `|ratio - 1.0| < 1e-6` and `|s_cur - round(s(t0))| < 0.5` across the whole span (and no active ramp), take the bit-identical speed-1 copy path.

---

## 6. Known Traps Verified in Code

### A. Confirmed traps from `hypnomix/LIVE_GAPS.md`

1. **`LuaAPI::Rubberband` `percussive` flag inversion — CONFIRMED (`libs/ardour/lua_api.cc:1191-1195`):**
   ```cpp
   percussive ? RubberBand::RubberBandStretcher::DefaultOptions : RubberBand::RubberBandStretcher::PercussiveOptions
   ```
   True gives `DefaultOptions`; false gives `PercussiveOptions`. Phase A avoided this by calling `RubberBandStretcher` directly (`libs/ardour/region_warp.cc:197-201`); Phase B must do the same.
2. **`LuaAPI::Rubberband::process()` crashes from C++ without a Lua callback — CONFIRMED (`libs/ardour/lua_api.cc:1282-1283, 1337-1339`):**
   `process()` only allocates `_cb` if `cb.type() == LUA_TFUNCTION`. Otherwise `_cb` remains `0`, and `read_region()` unconditionally dereferences `(*_cb)(NULL, ...)` at `line 1283` (segfault). Additionally, `LuaAPI::Rubberband::retrieve()` (`lua_api.cc:1320`) exits when `available() == 0` instead of `< 0`, dropping the tail on R2. Do not use `LuaAPI::Rubberband` in C++.
3. **Gain envelope and fades not remapped — CONFIRMED in two places:**
   - `LuaAPI::Rubberband::finalize()` (`libs/ardour/lua_api.cc:1428-1431`) has a literal `// TODO: apply mapping` comment, only scales `_envelope` by uniform `_stretch_ratio` (ignoring `_mapping`), and does not touch fades.
   - Phase A `RegionWarp::apply()` -> `replace_in_playlist()` (`libs/ardour/region_warp.cc:488-496`) calls `RegionFactory::create(region, srcs, plist, true)` -> `AudioRegion(other, srcs)` (`libs/ardour/audioregion.cc:404-431`), which copies `_envelope`, `_fade_in`, `_fade_out`, and `_plugins` automation verbatim at their original region-relative sample offsets.
   - **Clarification for Phase B:** Keeping `_fade_in` and `_fade_out` anchored to region edges is desired when region length does not change. However, interior gain-envelope dips (and Region FX automation) stay at unwarped timeline times unless explicitly remapped through the warp map, and when `follow-tempo` changes a region's sample length, `_envelope` truncation (`AudioRegion::post_set`, `audioregion.cc:485`, `recompute_at_end`, `audioregion.cc:1763`) will clip envelope points unless envelope/automation time coordinates adapt.

### B. Additional engine traps found while reading

4. **`AudioRegion::read_at` cache guards assume `have_fx` (`libs/ardour/audioregion.cc:808, 818, 833, 977, 1000`):**
   - `line 833` bypasses `_readcache` whenever `!have_fx`.
   - `line 818` only reads `_readcache` when `n_chn > 1`.
   - `line 808` only clears `_cache_start/_cache_end` when `chan_n == 0`.
   - Phase B must generalize the condition from `have_fx` to `have_fx || needs_realtime_warp()` and handle `chan_n == 0` / mono regions cleanly, while running warp **before** gain envelope, fades, and `apply_region_fx`.
5. **`AudioRegion::_warp_map` is not a `PBD::Property` (`libs/ardour/ardour/audioregion.h:293`):**
   - Today, Phase A gets undo and `DiskReader` refresh only because `replace_in_playlist()` replaces the region in the playlist (`region_warp.cc:498-503`).
   - In Phase B, mutating `_warp_map` in place requires: (a) a `PropertyDescriptor` (e.g. `Properties::warp_map` / `follow_tempo` / `stretch_mode`) or `StatefulDiffCommand` support for undo, (b) adding it to `AudioRegion::send_change` (`audioregion.cc:262-281`) to set `_invalidated = true`, and (c) adding it to `AudioPlaylist::region_changed` (`audio_playlist.cc:390-419`) so `notify_contents_changed()` triggers `DiskReader::overwrite_existing_buffers()`.
6. **Unattached regions omit `<WarpMap>` on save (`libs/ardour/session_state.cc:2063-2069`):**
   - Playlist regions serialize with `AudioRegion::state()` (`audioregion.cc:1280-1282`, which writes `<WarpMap>`). Regions not in a playlist serialize with `AudioRegion::get_basic_state()` (`audioregion.cc:1218-1225`), which does **not** write `<WarpMap>`. Cue/trigger or region-list audio regions would lose their warp map on reload unless `get_basic_state()` or `Region::state()` saves it.
7. **`AudioRegion::ensure_length_sanity()` and `Region::_set_state()` clamp length (`libs/ardour/audioregion.cc:2855-2867`, `libs/ardour/region.cc:1559-1583`):**
   - `ensure_length_sanity()` forces `_length` into `AudioTime` samples, and `Region::_set_state()` truncates audio-time regions longer than `_sources.front()->length()`. Both must permit tempo-following regions whose stretched length exceeds the raw source length.
8. **RubberBand re-synthesises speed-1 spans (`libs/ardour/region_warp.cc:24-27`, `hypnomix/WARP.md:59-70`):**
   - Even at ratio 1.0, RubberBand R3 modifies every sample (`max diff ~1.1e-2` to `2.2e-1`). Real-time warp must still bypass the stretcher on speed-1 spans and crossfade (4 ms) across speed-1 / stretched joins to preserve bit-identical unmoved audio.
9. **Per-region waveform peaks (`AudioRegion::read_peaks`, `libs/ardour/audioregion.cc:587-611`):**
   - `read_peaks` reads directly from `audio_source(chan_n)->read_peaks(...)`. With Phase B playing `_master_sources` instead of a `.warpN.wav` render, UI waveform drawing will show unwarped peaks unless `read_peaks` maps sample offsets through `_warp_map` (and tempo map).
10. **Concurrent reads on shared playlists (`libs/ardour/audioregion.cc:788-805`):**
    - `AudioRegion::read_at` holds `_read_lock`, so two tracks sharing one playlist will not race inside the stretcher, **but** their `DiskReader` read cursors can be at different timeline positions, causing constant stretcher resets if a single stretcher lives on the `AudioRegion`. Rare in practice, but worth noting if shared playlists are used.

---

## 7. Suggested Order of Small, Testable Steps

All engine tests live in `hypnomix/tests/` and are executed by `hypnomix/tests/run_all.sh`.

### Step 1: Extract a standalone real-time `WarpStream` helper (no engine read-path changes yet)

- **Scope:** Add a self-contained C++ class (e.g. `libs/ardour/warp_stream.{h,cc}`) wrapping RubberBand R3 (`OptionProcessRealTime | OptionChannelsTogether | OptionEngineFiner`) with: speed-1 bypass + 4 ms crossfade joins, pre-roll priming using real source audio (`getPreferredStartPad()` / `getStartDelay()`), phase-locked ratio control against `WarpMap`, and `reset()` on seek.
- **Test:** Small C++ unit check (following the pattern of `hypnomix/tests/mpe/state_tracker_check.sh` and `hypnomix/tests/warp/setmapping_check.cc`) comparing `WarpStream` output on a synthetic burst signal and shifted phrase: speed-1 spans bit-identical, stretched bursts within 1.5 ms median, seeking to arbitrary offsets produces click-free aligned audio. Register in `hypnomix/tests/run_all.sh`.

### Step 2: Wire real-time `WarpStream` into `AudioRegion::read_at` (behind a flag / for matching sources)

- **Scope:** Generalize the `_readcache` path in `AudioRegion::read_at` (`libs/ardour/audioregion.cc:805-1018`) to run `WarpStream` before gain/envelope/fades/Region FX whenever `has_warp_map()` and `_sources` are the original sources (so Phase A rendered regions do not double-warp). Wire `Properties::warp_map` into `AudioRegion::send_change` and `AudioPlaylist::region_changed` so edits invalidate `_readcache` and trigger `DiskReader::overwrite_existing_buffers()`.
- **Test:** Extend `hypnomix/tests/warp/warp_test.py` (or add `hypnomix/tests/warp/warp_rt_test.py` in `run_all.sh`) to verify via `track_bounce` and headless playback:
  - unmoved spans bit-identical, shifted phrase sample-exact, stretched bursts within 1.5 ms median;
  - no `.warpN.wav` files created under `audiofiles/warped/`;
  - region ID stays unchanged on `region_set_warp`, undo/redo works, save/reopen reproduces identical bounce;
  - crossfade between a warped region and an unwarped region on the same track has no clicks and preserves the unwarped region's samples;
  - Phase A sessions with pre-rendered `.warpN.wav` still load and play without double-warping.

### Step 3: Verify locate, loop ranges, and live edit during playback

- **Scope:** Ensure `WarpStream` handles `DiskReader::seek` discontinuities, loop wraps (`DiskReader::audio_read` + `setup_preloop_buffer`), reverse playback fallback, and `DiskReader::overwrite_existing_buffers` cleanly without underruns or clicks.
- **Test:** Add playback-loop and mid-playback edit cases in `hypnomix/tests/warp/warp_rt_test.py`: start transport with Dummy backend, loop across a stretched span, locate into the middle of a stretched cluster, edit anchors while rolling, verify zero `DiskReader::Underrun` errors and clean meter/bounce output.

### Step 4: Add MCP tempo map tools (`tempo_get_map`, `tempo_set_points`)

- **Scope:** Expose `Temporal::TempoMap` read/write (constant and ramped tempo points, one undo step via `Temporal::TempoCommand`) in `libs/surfaces/mcp_http/` (`tools_json.inc`, `mcp_http_server.cc`, `README.md`).
- **Test:** New `hypnomix/tests/tempo_test.py` (added to `run_all.sh`) that writes constant and ramped tempo maps over MCP, reads them back, tests undo/redo and save/reopen, and confirms `AudioRegion` music-time positions move as expected.

### Step 5: Add `follow_tempo` and `stretch_mode` to `AudioRegion` + XML persistence

- **Scope:** Add `follow-tempo`, `stretch-mode`, and native `source-bpm` (or beat-anchored `WarpMap`) properties to `AudioRegion`. Relax `AudioRegion::ensure_length_sanity()` (`audioregion.cc:2855-2867`) and `Region::_set_state()` length clamping (`region.cc:1567`) for tempo-following regions. Feed `Temporal::TempoMap::use()` into `WarpStream` inside `AudioRegion::read_at` using phase-locked sub-blocks (`s(t1) - s_cur`). Ensure `Region::update_after_tempo_map_change()` invalidates `_readcache` and triggers `DiskReader` overwrite. Expose via MCP `region_set_warp` (and `region_get_warp`).
- **Test:** Extend `hypnomix/tests/warp/warp_rt_test.py`:
  - import a synthetic 120 BPM burst loop, enable `follow_tempo`;
  - change session tempo to 100 BPM (stretch) and 140 BPM (squeeze), bounce, verify every burst lands within 1.5 ms of the new beat grid;
  - add a ramped tempo glide (110 -> 130 BPM), bounce, verify bursts track the ramp without cumulative drift;
  - combine custom warp anchors + `follow_tempo`, verify both stay locked after a tempo change and after save/reopen.

### Step 6: Optional offline bake fallback, envelope remapping, and waveform peaks

- **Scope:** Keep `RegionWarp::render` callable as an explicit offline "bake/freeze warp" option (for archival/extreme-ratio quality); add an optional helper to remap interior `_envelope` points when applying a warp map; update `AudioRegion::read_peaks` so UI waveforms reflect the live warp map.
- **Test:** Add checks in `hypnomix/tests/warp/warp_rt_test.py` verifying that an envelope dip tracks a warped phrase when remapping is enabled, and that offline bake matches real-time bounce within tolerance while `hypnomix/tests/run_all.sh` passes all suites.
