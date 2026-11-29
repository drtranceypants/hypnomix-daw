/*
 * Hypnomix: take playlists and comping (Live-like take lanes on Ardour playlists).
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
 */

#ifndef __ardour_take_comp_h__
#define __ardour_take_comp_h__

#include <memory>
#include <string>
#include <vector>

#include "ardour/libardour_visibility.h"
#include "ardour/types.h"

namespace ARDOUR {

class Playlist;
class Region;
class Session;
class Track;

/* The model: a track's takes are its playlists named "<anything>.take N" (N >= 1) that belong to
 * the track (orig track id). The comp is the playlist the track plays (its active playlist), which
 * is never a take. Recording passes land on the comp, as in Ardour, and a copy of each pass goes into
 * a new take playlist (session option "hx-record-takes", on by default). comp_range copies a time
 * range from a take onto the comp with crossfades at both joins, as one undo step.
 */
namespace TakeComp {

/* true if the playlist's name marks it as a take; *number gets N */
LIBARDOUR_API bool is_take_name (std::string const& name, int* number = 0);
LIBARDOUR_API bool is_take (std::shared_ptr<Playlist> const&, int* number = 0);

/* every playlist of the track (active one included), sorted: the active one first, then by name */
LIBARDOUR_API std::vector<std::shared_ptr<Playlist> > playlists_for_track (Session&, std::shared_ptr<Track> const&);

/* the track's take playlists, sorted by take number */
LIBARDOUR_API std::vector<std::shared_ptr<Playlist> > takes_for_track (Session&, std::shared_ptr<Track> const&);

/* a new, empty take playlist "<track>.take N" (next free N) for the track; it does not become active */
LIBARDOUR_API std::shared_ptr<Playlist> new_take (Session&, std::shared_ptr<Track> const&, std::string& err);

/* called after a recording pass added `regions` to the track's active playlist: copies them into a new
 * take playlist (if the option is on and the active playlist is not itself a take). Returns the take or null. */
LIBARDOUR_API std::shared_ptr<Playlist> record_take (Session&, std::shared_ptr<Track> const&, std::vector<std::shared_ptr<Region> > const& regions);

/* called after a loop recording added one region per pass: creates one take playlist per pass, activates the
 * newest take on `track`, and attaches an undo command so one undo removes all takes and restores the comp. */
LIBARDOUR_API std::vector<std::shared_ptr<Playlist> > record_loop_takes (Session&, std::shared_ptr<Track> const&, std::vector<std::shared_ptr<Region> > const& passes);

struct LIBARDOUR_API CompResult {
	std::vector<std::shared_ptr<Region> > added;   /* regions now on the comp from the take */
	std::vector<std::string>              removed; /* ids of comp regions removed (they were inside the range) */
	std::vector<std::string>              trimmed; /* ids of comp regions trimmed or split at a join */
	samplepos_t                           start;
	samplepos_t                           end;
	samplecnt_t                           xfade; /* crossfade length, centred on start and on end */
};

/* Copy [start, end) of `take` onto `comp` (both playlists of `track`). The take's audio plays alone on
 * [start + xfade/2, end - xfade/2); the comp is unchanged before start - xfade/2 and from end + xfade/2;
 * the joins are `xfade`-long crossfades of `shape` centred on start and end. One undo step. */
LIBARDOUR_API bool comp_range (Session&, std::shared_ptr<Track> const& track, std::shared_ptr<Playlist> const& take,
                               std::shared_ptr<Playlist> const& comp, samplepos_t start, samplepos_t end, samplecnt_t xfade,
                               FadeShape shape, CompResult& result, std::string& err);

} // namespace TakeComp
} // namespace ARDOUR

#endif
