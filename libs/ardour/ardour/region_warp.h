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

#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "pbd/id.h"

#include "ardour/libardour_visibility.h"
#include "ardour/types.h"

class XMLNode;

namespace ARDOUR {

class AudioRegion;
class Session;

/** One warp anchor (Live: a warp marker).
 *
 * Both values are sample frames of the region's ORIGINAL source(s):
 *  - natural: where the anchor sits on the region as if it were not warped
 *    (timeline sample = region position + natural - region start);
 *  - source:  the frame of the original audio that plays there.
 *
 * Storing the natural position in source frames (not timeline samples) keeps the map
 * valid when the region is moved or trimmed: both keep (position - start) or the
 * source coordinates as they were.
 */
struct LIBARDOUR_API WarpAnchor {
	WarpAnchor () : natural (0), source (0) {}
	WarpAnchor (samplepos_t n, samplepos_t s) : natural (n), source (s) {}
	samplepos_t natural;
	samplepos_t source;
	bool operator== (WarpAnchor const& o) const { return natural == o.natural && source == o.source; }
};

/** A region's warp map: piecewise-linear natural -> source mapping through the anchors.
 * Before the first and after the last anchor the mapping keeps slope 1 (constant offset),
 * so with unmoved outer anchors everything outside them plays exactly as recorded.
 */
class LIBARDOUR_API WarpMap
{
public:
	WarpMap () {}

	bool empty () const { return _anchors.empty (); }
	std::vector<WarpAnchor> const& anchors () const { return _anchors; }
	std::vector<PBD::ID> const& original_sources () const { return _original; }

	void set (std::vector<WarpAnchor> const& a, std::vector<PBD::ID> const& orig) { _anchors = a; _original = orig; }
	void clear () { _anchors.clear (); _original.clear (); }

	/** the original-source frame that plays at natural frame @p x */
	double map (double x) const;

	/** checks anchors: strictly increasing in both coordinates, each segment's speed
	 * within [1/4, 4], sources inside [0, source_length]. @return empty on success */
	static std::string validate (std::vector<WarpAnchor> const&, samplecnt_t source_length);

	XMLNode& get_state () const;
	int set_state (XMLNode const&);

	bool operator== (WarpMap const& o) const { return _anchors == o._anchors && _original == o._original; }

private:
	std::vector<WarpAnchor> _anchors;
	std::vector<PBD::ID>    _original;
};

/** How a live warp stretches (hypnomix/WARP.md "Modes"). Supports legacy cue names plus all 6 Live 12 warp modes. */
enum WarpMode {
	WarpSmooth     = 0, /* RubberBand R3 (finer), standard window: vocals, pads, mixes (phase A's word) */
	WarpMixed      = 1, /* R3, short window: guitars, keys, bass; lighter CPU */
	WarpCrisp      = 2, /* drums: R3 short window with short joins */
	WarpRepitch    = 3, /* varispeed (Live's Re-Pitch): no stretcher, pitch follows speed like tape */
	WarpBeats      = 4, /* Live Beats: transient-preserving percussion mode */
	WarpTones      = 5, /* Live Tones: monophonic/harmonic pitch-consistent mode */
	WarpTexture    = 6, /* Live Texture: ambient/granular independent-phase mode */
	WarpComplex    = 7, /* Live Complex: full-mix polyphonic R3 Finer without formant preservation */
	WarpComplexPro = 8  /* Live Complex Pro: full-mix polyphonic R3 Finer with formant preservation */
};

LIBARDOUR_API std::string warp_mode_name (WarpMode);
LIBARDOUR_API bool        warp_mode_from_name (std::string const&, WarpMode&);

/** a clip beat anchor of a region that follows the tempo map: clip beat -> original frame */
struct LIBARDOUR_API WarpBeatAnchor {
	WarpBeatAnchor () : beat (0), source (0) {}
	WarpBeatAnchor (double b, double s) : beat (b), source (s) {}
	double beat;
	double source;
	bool operator== (WarpBeatAnchor const& o) const { return beat == o.beat && source == o.source; }
};

/** A LIVE warp (phase B): the region keeps its original files and plays them through the
 * warp read path (ARDOUR::WarpReader). Saved as the region property "warp" (a string; empty =
 * no live warp), so it is undoable in place and saved for every region, in a playlist or not.
 *
 * Not following: anchors (natural, source) exactly as WarpMap (phase A).
 * Following the tempo map: the clip's own beat map C(beat) -> original frame: through the beat
 * anchors when there are any, else sref + beat * (rate * 60 / bpm); clip beat 0 sits at the
 * timeline quarter qref. The tempo map then says where every clip beat plays. */
struct LIBARDOUR_API WarpSpec {
	WarpSpec ()
		: mode (WarpSmooth)
		, follow (false)
		, bpm (120)
		, qref (0)
		, sref (0)
		, semitones (0.0)
		, cents (0.0)
		, formants (100.0)
		, preserve ("transients")
		, transient_envelope (100.0)
		, transient_loop ("off")
	{}

	WarpMode                    mode;
	std::vector<WarpAnchor>     anchors;
	bool                        follow;
	double                      bpm;
	double                      qref;
	double                      sref;
	std::vector<WarpBeatAnchor> beats;
	double                      semitones;          /* -48 .. +48 */
	double                      cents;              /* -50 .. +50 */
	double                      formants;           /* 0 .. 100 (Complex Pro) */
	std::string                 preserve;           /* transients, 1/4, 1/8, 1/16, 1/32 (Beats) */
	double                      transient_envelope; /* 0 .. 100 (Beats) */
	std::string                 transient_loop;     /* off, forward, pingpong (Beats) */

	bool has_pitch () const;
	bool is_empty () const;

	/** the original frame of clip beat @p b (following) */
	double clip_source (double b, double rate) const;
	/** the clip beat of original frame @p s (following; inverse of clip_source) */
	double clip_beat (double s, double rate) const;

	std::string to_string () const;
	static bool parse (std::string const&, WarpSpec&);

	bool operator== (WarpSpec const& o) const;
};

namespace RegionWarp {

/** Render @p anchors for @p region from its ORIGINAL source(s) (never from an earlier
 * render) into new files under interchange/<session>/audiofiles/warped/, and replace the
 * region in its playlist by a copy that plays the render and carries the map
 * (position, start, length, gain, envelope, fades and region FX unchanged).
 *
 * Spans whose segment speed is exactly 1 (unmoved, or moved by a whole number of samples)
 * are copied sample for sample from the original; only stretched segments come from
 * RubberBand (R3, offline, keyframe map), joined to the copies with short crossfades
 * inside the stretched segment. An empty @p anchors restores the original sources.
 *
 * One undo step ("warp region" / "clear region warp"). Must run on the thread that
 * edits the session (GUI thread / engine main loop).
 *
 * @return the region now in the playlist (a new region: new id), or null with @p err set.
 */
LIBARDOUR_API std::shared_ptr<AudioRegion> apply (std::shared_ptr<AudioRegion> region, std::vector<WarpAnchor> const& anchors, std::string& err);

/** same as apply (region, {}, err) */
LIBARDOUR_API std::shared_ptr<AudioRegion> clear (std::shared_ptr<AudioRegion> region, std::string& err);

/** the original sources of @p region: the map's, or the region's own when it has no map */
LIBARDOUR_API bool original_sources (std::shared_ptr<AudioRegion> region, std::vector<std::shared_ptr<class AudioSource> >& out, std::string& err);

/** crossfade length used at the joins (samples at @p rate) */
LIBARDOUR_API samplecnt_t crossfade_length (samplecnt_t rate);

/** Live warp (phase B): give @p region the live warp @p spec (anchors in natural/source
 * frames of its original audio). Validates first. A region without a phase A render is
 * changed in place (same id, one undo step @p what); a region that plays a phase A render is
 * replaced by a copy that plays the original files with the live warp (new id, one undo
 * step). An empty spec (no anchors, not following) removes the live warp.
 * @return the region that now carries the warp, or null with @p err set. */
LIBARDOUR_API std::shared_ptr<AudioRegion> set_live (std::shared_ptr<AudioRegion> region, WarpSpec const& spec, std::string const& what, std::string& err);

/** the spec @p region gets when following the tempo is switched @p on (or off): on keeps what
 * plays now (clip tempo = the session tempo at the region, or @p clip_bpm when > 0, which then
 * changes the speed); off keeps what plays now as fixed anchors. false with @p err set. */
LIBARDOUR_API bool follow_spec (std::shared_ptr<AudioRegion> region, bool on, double clip_bpm, WarpSpec& out, std::string& err);

/** Bake a live warp into files (phase A style, the same samples): new region, one undo step. */
LIBARDOUR_API std::shared_ptr<AudioRegion> bake (std::shared_ptr<AudioRegion> region, std::string& err);

/** the original sources' ids as strings (unit cache keys) */
LIBARDOUR_API std::vector<std::string> source_id_strings (std::vector<std::shared_ptr<class AudioSource> > const&);
/** longest cluster of stretched segments rendered as one unit (30 s): longer ones are cut */
LIBARDOUR_API samplecnt_t unit_max (samplecnt_t rate);
/** RMS (linear) of the original around a frame, for choosing quiet cut points; -1 when unreadable */
LIBARDOUR_API std::function<double (samplepos_t)> energy_fn (std::vector<std::shared_ptr<class AudioSource> > const&, samplecnt_t len);

/** the engine new warps use: "live" (default) or "render" (phase A files) */
LIBARDOUR_API bool default_live ();
LIBARDOUR_API void set_default_live (bool);

/** Detect audio transients (onsets) inside @p region.
 * @p out_offsets receives sample offsets relative to the region's start (0 .. length_samples).
 * @p out_strengths receives normalized onset strength (0..1) per detected transient.
 * @p sensitivity in [0, 1] (default 0.5; higher = more sensitive).
 * @p min_interval_ms minimum gap between consecutive transients in milliseconds (default 30 ms). */
LIBARDOUR_API bool detect_transients (std::shared_ptr<AudioRegion> region,
                                      std::vector<samplepos_t>&    out_offsets,
                                      std::vector<float>&          out_strengths,
                                      double                       sensitivity,
                                      double                       min_interval_ms,
                                      std::string&                 err);

} // namespace RegionWarp

} // namespace ARDOUR
