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

} // namespace RegionWarp

} // namespace ARDOUR
