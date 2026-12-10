/*
 * Copyright (C) 2026 Hypnomix
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
 */

/* Hypnomix warp maps, phase B (hypnomix/WARP.md, hypnomix/LIVE_GAPS.md #1/#2).
 *
 * The shared warp render core and the live read path:
 *  - WarpPlan: a map's anchors cut into pieces (speed-1 copies of the original,
 *    stretched units, unit-to-unit crossfades);
 *  - warp_render_unit: one stretched unit rendered with RubberBand OFFLINE mode
 *    (study + keyframe map), a pure function of (audio, plan, unit): the same
 *    samples whichever thread renders it and however often;
 *  - WarpCache: the process-wide RAM cache of rendered units (LRU, in-flight table,
 *    two low-priority prefetch threads);
 *  - WarpReader: what AudioRegion::read_from_sources asks for natural frames of a
 *    live-warped region. Copies read the original file (bit-exact), units come from
 *    the cache. Never used on the process thread (the disk reader's butler / I/O
 *    tasks, bounces and analysis call it).
 *
 * Phase A (RegionWarp::apply, engine "render") renders the same units with the same
 * core into files, so the two engines give the same samples.
 */

#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "ardour/libardour_visibility.h"
#include "ardour/region_warp.h"
#include "ardour/types.h"

namespace Temporal {
class TempoMap;
}

namespace ARDOUR {

class AudioSource;

/** bump when the renderer's output changes for the same inputs (part of every cache key) */
#define HX_WARP_RENDERER_VERSION 2

LIBARDOUR_API int warp_rubberband_options (WarpMode, double formants = 100.0);

struct LIBARDOUR_API WarpPiece {
	enum Kind { Copy, Unit, Xfade };
	samplepos_t x0, x1; /* natural frames [x0, x1) */
	Kind        kind;
	samplepos_t off;    /* Copy: output[x] = original[x + off] */
	size_t      unit;   /* Unit: units[unit]; Xfade: units[unit] -> units[unit + 1] */
};

struct LIBARDOUR_API WarpUnit {
	size_t      ra, rb;    /* anchors given to RubberBand as keyframes (render range) */
	samplepos_t x0, x1;    /* the unit's own span (natural frames) */
	samplepos_t w0, w1;    /* output window kept: [x0 - join, x1 + join) */
	bool        copy_head; /* 4 ms crossfade from the speed-1 copy before (phase A cluster start) */
	bool        copy_tail; /* 4 ms crossfade into the speed-1 copy after (phase A cluster end) */
	uint64_t    key;       /* cache key (content hash, independent of where the region sits) */
};

class LIBARDOUR_API WarpPlan
{
public:
	std::vector<WarpAnchor>  anchors; /* (natural, source), strictly increasing */
	std::vector<WarpPiece>   pieces;  /* sorted, contiguous; the first and last are copies to +-infinity */
	std::vector<WarpUnit>    units;
	std::vector<std::string> source_ids;
	samplecnt_t              src_len; /* shortest original channel */
	samplecnt_t              rate;
	uint32_t                 nch;
	WarpMode                 mode;
	double                   semitones;
	double                   cents;
	double                   formants;
	std::string              preserve;
	double                   transient_envelope;
	std::string              transient_loop;
	bool                     out_of_range; /* a following region needed a speed outside 0.25 .. 4 (clamped) */

	WarpPlan ()
		: src_len (0)
		, rate (48000)
		, nch (1)
		, mode (WarpSmooth)
		, semitones (0.0)
		, cents (0.0)
		, formants (100.0)
		, preserve ("transients")
		, transient_envelope (100.0)
		, transient_loop ("off")
		, out_of_range (false)
	{}

	bool        has_pitch () const;
	/** the original frame that plays at natural frame x (piecewise linear through the anchors) */
	double      map (double x) const;
	/** inverse of map: natural frame where original source frame s plays */
	double      inverse_map (double s) const;
	samplecnt_t stretched_samples () const;
	/** the speed range (source frames per natural frame) over the stretched segments */
	void        speed_range (double& lo, double& hi) const;

	/** cut @p anchors into pieces and units. A cluster of consecutive stretched segments of
	 * at most @p unit_max natural frames is ONE unit (= phase A's cluster, the same samples);
	 * longer clusters are cut into 2-8 s units at their quietest anchors.
	 * @p energy: RMS (linear) of the original around a source frame (only for long clusters). */
	static std::shared_ptr<WarpPlan> build (std::vector<WarpAnchor> const& anchors, std::vector<std::string> const& source_ids,
	                                        samplecnt_t src_len, samplecnt_t rate, uint32_t nch, WarpMode mode,
	                                        samplecnt_t unit_max, std::function<double (samplepos_t)> const& energy,
	                                        double semitones = 0.0, double cents = 0.0, double formants = 100.0,
	                                        std::string const& preserve = "transients", double transient_envelope = 100.0,
	                                        std::string const& transient_loop = "off");
};

typedef std::vector<std::vector<float> >     WarpUnitAudio; /* per channel, w1 - w0 samples */
typedef std::shared_ptr<WarpUnitAudio const> WarpUnitData;
typedef std::function<bool (uint32_t chan, Sample* dst, samplepos_t pos, samplecnt_t cnt)> WarpReadFn; /* zeros outside; false: sources gone */

/** render unit @p u of @p plan: RubberBand offline mode, keyframes ra..rb, 0.5 s
 * speed-1 context on both sides, copy crossfades at the cluster ends.
 * @p cancelled is only called when set. @return null on failure (err set) or when cancelled */
LIBARDOUR_API WarpUnitData warp_render_unit (WarpReadFn const& read, WarpPlan const& plan, size_t u, std::function<bool ()> const& cancelled, std::string& err);

/** read the original source(s) into a WarpReadFn (zeros outside the files); holds weak references */
LIBARDOUR_API WarpReadFn warp_source_reader (std::vector<std::shared_ptr<AudioSource> > const& srcs, samplecnt_t len);

/** natural frames [n, n + cnt) of piece @p p, channel @p chan, into @p dst, given the
 * rendered unit(s) it needs (@p ua; and @p ub for a crossfade) */
LIBARDOUR_API void warp_fill (WarpPlan const& plan, WarpPiece const& p, WarpReadFn const& read, uint32_t chan, Sample* dst, samplepos_t n, samplecnt_t cnt, WarpUnitAudio const* ua, WarpUnitAudio const* ub);

/** the anchors (natural, source) a following region plays with under tempo map @p tm:
 * natural frame n plays at timeline frame position + n - start; @p length its length.
 * A span where the clip tempo equals the session tempo is a copy (bit-identical). */
LIBARDOUR_API std::vector<WarpAnchor> warp_follow_anchors (WarpSpec const& spec, Temporal::TempoMap const& tm, samplepos_t position, samplepos_t start, samplecnt_t length, samplecnt_t rate, bool& out_of_range);

/** precise quarters (double) at timeline sample @p t; exact on constant-tempo sections */
LIBARDOUR_API double warp_quarters_at (Temporal::TempoMap const& tm, double t, samplecnt_t rate);
/** precise timeline sample (double) of quarter @p q; exact on constant-tempo sections */
LIBARDOUR_API double warp_sample_at (Temporal::TempoMap const& tm, double q, samplecnt_t rate);
/** true when the tempo is constant over timeline samples [a, b] */
LIBARDOUR_API bool warp_tempo_constant (Temporal::TempoMap const& tm, samplepos_t a, samplepos_t b, samplecnt_t rate);
/** a hash of the tempo map's tempo points (to recognise a map seen before, e.g. after undo) */
LIBARDOUR_API uint64_t warp_tempo_signature (Temporal::TempoMap const& tm);

class LIBARDOUR_API WarpCache
{
public:
	static WarpCache& instance ();

	struct Stats {
		size_t   bytes;
		size_t   budget;
		size_t   units;
		uint64_t renders;
		uint64_t prefetch_renders;
		uint64_t inline_renders;
		uint64_t inline_renders_rolling;
		uint64_t waits_rolling; /* reads that waited for a unit another thread was rendering, while rolling */
		uint64_t hits;
		uint64_t misses;
		uint64_t evictions;
		uint64_t cancelled;
		uint64_t failures;
		double   render_seconds;
		double   worst_render_ms;
		size_t   queued;
		size_t   in_flight;
	};

	typedef std::function<WarpUnitData (std::function<bool ()> const& cancelled, std::string& err)> RenderFn;

	/** the unit for @p key: from the cache, or waits for a render already running, or
	 * renders it on this thread. @p rolling: the transport rolls (counted for warp_status) */
	WarpUnitData get_or_render (uint64_t key, RenderFn const& render, bool rolling);
	bool         cached (uint64_t key) const;
	/** queue a render on the prefetch threads unless cached, running or queued (lower priority first) */
	void prefetch (uint64_t key, RenderFn const& render, double priority);

	void   set_budget_mb (uint32_t mb);
	size_t budget_mb () const;
	void   set_prefetch_seconds (double s) { _prefetch_seconds = s; }
	double prefetch_seconds () const { return _prefetch_seconds; }
	Stats  stats () const;
	void   reset_stats ();

	/** session teardown: cancel renders, drop the queue and every unit */
	void clear ();
	/** wait until nothing is queued or rendering, at most @p ms; true when idle */
	bool wait_idle (int ms);

	~WarpCache ();

private:
	WarpCache ();

	struct Entry {
		WarpUnitData                  data;
		size_t                        bytes;
		std::list<uint64_t>::iterator lru;
	};
	struct Job {
		uint64_t key;
		RenderFn render;
		double   priority;
	};

	WarpUnitData run_render (uint64_t key, RenderFn const& render, bool prefetch, bool rolling, std::unique_lock<std::mutex>& lm);
	void         insert (uint64_t key, WarpUnitData const& d);
	void         worker ();

	mutable std::mutex        _lock;
	std::condition_variable   _cond; /* a render finished */
	std::condition_variable   _work; /* prefetch queue */
	std::map<uint64_t, Entry> _entries;
	std::list<uint64_t>       _lru; /* front: most recent */
	std::set<uint64_t>        _in_flight;
	std::deque<Job>           _queue;
	std::vector<std::thread>  _threads;
	std::atomic<bool>         _quit;
	size_t                    _bytes;
	size_t                    _budget;
	std::atomic<double>       _prefetch_seconds;
	Stats                     _stats;
};

class LIBARDOUR_API WarpReader
{
public:
	WarpReader (std::vector<std::shared_ptr<AudioSource> > const& srcs);

	void                            set_plan (std::shared_ptr<WarpPlan const> p);
	std::shared_ptr<WarpPlan const> plan () const { return std::atomic_load (&_plan); }

	/** natural frames [n, n + cnt) of channel @p chan into @p buf (zeros outside the original).
	 * @p rolling: the transport rolls (statistics). Not for the process thread. */
	samplecnt_t read (std::shared_ptr<WarpPlan const> const& plan, Sample* buf, uint32_t chan, samplepos_t n, samplecnt_t cnt, bool rolling) const;

	/** queue units of @p plan for prefetch: those overlapping natural [near_pos - behind, near_pos + ahead),
	 * nearest first (ahead < 0: every unit) */
	void   prefetch (std::shared_ptr<WarpPlan const> const& plan, samplepos_t near_pos, samplecnt_t behind, samplecnt_t ahead) const;
	size_t cached_units (std::shared_ptr<WarpPlan const> const& plan) const;
	/** render every unit of @p plan on this thread (bake, tests); false on failure */
	bool   render_all (std::shared_ptr<WarpPlan const> const& plan, std::string& err) const;

	WarpUnitData      unit_data (std::shared_ptr<WarpPlan const> const& p, size_t u, bool rolling) const;
	WarpReadFn const& source_read () const { return _read; }

private:
	WarpCache::RenderFn render_fn (std::shared_ptr<WarpPlan const> const& p, size_t u) const;

	WarpReadFn                      _read;
	std::shared_ptr<WarpPlan const> _plan;
};

} // namespace ARDOUR
