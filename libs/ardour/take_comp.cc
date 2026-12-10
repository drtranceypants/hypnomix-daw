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

#include <algorithm>
#include <cstdlib>

#include "pbd/command.h"
#include "pbd/compose.h"
#include "pbd/memento_command.h"
#include "pbd/xml++.h"

#include "ardour/audioplaylist.h"
#include "ardour/audioregion.h"
#include "ardour/automation_list.h"
#include "ardour/midi_playlist.h"
#include "ardour/midi_region.h"
#include "ardour/playlist.h"
#include "ardour/playlist_factory.h"
#include "ardour/region.h"
#include "ardour/region_factory.h"
#include "ardour/session.h"
#include "ardour/session_playlists.h"
#include "ardour/take_comp.h"
#include "ardour/track.h"

using namespace ARDOUR;
using namespace Temporal;

namespace {

samplecnt_t const short_fade = 64; /* Ardour's default region fade */

static const char take_tag[] = ".take ";

struct LayerOrder {
	bool operator() (std::shared_ptr<Region> const& a, std::shared_ptr<Region> const& b) const
	{
		return a->layering_index () < b->layering_index ();
	}
};

/* set a fade on an audio region that is already on a playlist, recording a memento for undo */
static void
set_fade_undoable (Session& session, std::shared_ptr<AudioRegion> const& ar, bool in, samplecnt_t len)
{
	std::shared_ptr<AutomationList> al = in ? ar->fade_in () : ar->fade_out ();
	XMLNode&                        before = al->get_state ();
	len = std::max<samplecnt_t> (1, std::min<samplecnt_t> (len, ar->length_samples ()));
	if (in) {
		ar->set_fade_in_length (len);
	} else {
		ar->set_fade_out_length (len);
	}
	std::shared_ptr<AutomationList> nl = in ? ar->fade_in () : ar->fade_out ();
	XMLNode&                        after = nl->get_state ();
	session.add_command (new MementoCommand<AutomationList> (*nl.get (), &before, &after));
}

struct TakeRecordCommand : public PBD::Command {
	Session&                                 session;
	std::weak_ptr<Track>                     track;
	std::vector<std::shared_ptr<Playlist> >  takes;
	std::shared_ptr<Playlist>                prev_playlist;
	std::shared_ptr<Playlist>                active_take;

	TakeRecordCommand (Session& s, std::shared_ptr<Track> const& tr,
	                   std::vector<std::shared_ptr<Playlist> > const& t,
	                   std::shared_ptr<Playlist> const& prev,
	                   std::shared_ptr<Playlist> const& active)
		: session (s)
		, track (tr)
		, takes (t)
		, prev_playlist (prev)
		, active_take (active)
	{
		set_name ("record takes");
	}

	void operator() ()
	{
		for (auto const& pl : takes) {
			if (pl) {
				session.add_playlist (pl);
			}
		}
		if (std::shared_ptr<Track> tr = track.lock ()) {
			if (active_take) {
				tr->use_playlist (tr->data_type (), active_take);
			}
		}
	}

	void undo ()
	{
		if (std::shared_ptr<Track> tr = track.lock ()) {
			if (prev_playlist && tr->playlist () != prev_playlist) {
				tr->use_playlist (tr->data_type (), prev_playlist);
			}
		}
		for (auto const& pl : takes) {
			if (pl) {
				pl->drop_references ();
			}
		}
	}

	XMLNode& get_state () const
	{
		return *(new XMLNode ("TakeRecordCommand"));
	}
};

} // namespace

bool
TakeComp::is_take_name (std::string const& name, int* number)
{
	const std::string::size_type p = name.rfind (take_tag);
	if (p == std::string::npos || p == 0) {
		return false;
	}
	const std::string digits = name.substr (p + sizeof (take_tag) - 1);
	if (digits.empty () || digits.size () > 6 || digits.find_first_not_of ("0123456789") != std::string::npos) {
		return false;
	}
	const int n = atoi (digits.c_str ());
	if (n < 1) {
		return false;
	}
	if (number) {
		*number = n;
	}
	return true;
}

bool
TakeComp::is_take (std::shared_ptr<Playlist> const& pl, int* number)
{
	return pl && is_take_name (pl->name (), number);
}

std::vector<std::shared_ptr<Playlist> >
TakeComp::playlists_for_track (Session& session, std::shared_ptr<Track> const& track)
{
	std::vector<std::shared_ptr<Playlist> > all;
	if (!track || !session.playlists ()) {
		return all;
	}
	all = session.playlists ()->playlists_for_track (track);
	std::shared_ptr<Playlist> active = track->playlist ();
	/* only the track's own data type */
	all.erase (std::remove_if (all.begin (), all.end (), [&] (std::shared_ptr<Playlist> const& p) { return !p || p->data_type () != track->data_type (); }), all.end ());
	std::stable_sort (all.begin (), all.end (), [&] (std::shared_ptr<Playlist> const& a, std::shared_ptr<Playlist> const& b) {
		if ((a == active) != (b == active)) {
			return a == active;
		}
		return a->name () < b->name ();
	});
	return all;
}

std::vector<std::shared_ptr<Playlist> >
TakeComp::takes_for_track (Session& session, std::shared_ptr<Track> const& track)
{
	std::vector<std::pair<int, std::shared_ptr<Playlist> > > t;
	for (auto const& p : playlists_for_track (session, track)) {
		int n = 0;
		if (is_take (p, &n)) {
			t.push_back (std::make_pair (n, p));
		}
	}
	std::stable_sort (t.begin (), t.end (), [] (std::pair<int, std::shared_ptr<Playlist> > const& a, std::pair<int, std::shared_ptr<Playlist> > const& b) { return a.first < b.first; });
	std::vector<std::shared_ptr<Playlist> > out;
	for (auto const& i : t) {
		out.push_back (i.second);
	}
	return out;
}

std::shared_ptr<Playlist>
TakeComp::new_take (Session& session, std::shared_ptr<Track> const& track, std::string& err)
{
	if (!track || (track->data_type () != DataType::AUDIO && track->data_type () != DataType::MIDI)) {
		err = "Takes need an audio or MIDI track";
		return std::shared_ptr<Playlist> ();
	}
	int next = 1;
	for (auto const& p : takes_for_track (session, track)) {
		int n = 0;
		is_take (p, &n);
		next = std::max (next, n + 1);
	}
	std::string name;
	for (;; ++next) {
		name = string_compose ("%1%2%3", track->name (), take_tag, next);
		if (!session.playlists ()->by_name (name)) {
			break;
		}
	}
	std::shared_ptr<Playlist> pl = PlaylistFactory::create (track->data_type (), session, name, false);
	if (!pl) {
		err = "Could not create the take playlist";
		return pl;
	}
	pl->set_orig_track_id (track->id ());
	if (track->playlist () && !track->playlist ()->pgroup_id ().empty ()) {
		pl->set_pgroup_id (track->playlist ()->pgroup_id ());
	}
	track->PlaylistAdded (); /* EMIT SIGNAL */
	return pl;
}

std::shared_ptr<Playlist>
TakeComp::record_take (Session& session, std::shared_ptr<Track> const& track, std::vector<std::shared_ptr<Region> > const& regions)
{
	if (!track || regions.empty () || !session.config.get_hx_record_takes ()) {
		return std::shared_ptr<Playlist> ();
	}
	if (is_take (track->playlist ())) {
		/* recording straight into a take that is being auditioned: it already holds the pass */
		return std::shared_ptr<Playlist> ();
	}
	std::string               err;
	std::shared_ptr<Playlist> take = new_take (session, track, err);
	if (!take) {
		return take;
	}
	take->freeze ();
	for (auto const& r : regions) {
		std::shared_ptr<Region> c = RegionFactory::create (r, true);
		take->add_region (c, r->position (), 1, false);
	}
	take->thaw ();
	return take;
}

std::vector<std::shared_ptr<Playlist> >
TakeComp::record_loop_takes (Session& session, std::shared_ptr<Track> const& track, std::vector<std::shared_ptr<Region> > const& passes)
{
	std::vector<std::shared_ptr<Playlist> > created;
	if (!track || passes.empty () || !session.config.get_hx_record_takes ()) {
		return created;
	}
	/* prev may itself be a take (the newest take of an earlier loop recording is active): the new passes
	 * still become new takes, and undo goes back to it */
	std::shared_ptr<Playlist> prev = track->playlist ();
	for (auto const& r : passes) {
		if (!r) {
			continue;
		}
		std::string               err;
		std::shared_ptr<Playlist> take = new_take (session, track, err);
		if (!take) {
			continue;
		}
		take->freeze ();
		take->add_region (RegionFactory::create (r, true), r->position (), 1, false);
		take->thaw ();
		created.push_back (take);
	}
	if (!created.empty ()) {
		std::shared_ptr<Playlist> newest = created.back ();
		track->use_playlist (track->data_type (), newest);
		session.add_command (new TakeRecordCommand (session, track, created, prev, newest));
	}
	return created;
}

bool
TakeComp::comp_range (Session& session, std::shared_ptr<Track> const& track, std::shared_ptr<Playlist> const& take,
                      std::shared_ptr<Playlist> const& comp, samplepos_t s, samplepos_t e, samplecnt_t xfade,
                      FadeShape shape, CompResult& res, std::string& err)
{
	const bool is_audio = track && (track->data_type () == DataType::AUDIO);
	const bool is_midi  = track && (track->data_type () == DataType::MIDI);
	if (!is_audio && !is_midi) {
		err = "comp_range needs an audio or MIDI track";
		return false;
	}
	if (!take || !comp) {
		err = "Missing take or comp playlist";
		return false;
	}
	if (is_audio && (!std::dynamic_pointer_cast<AudioPlaylist> (take) || !std::dynamic_pointer_cast<AudioPlaylist> (comp))) {
		err = "Missing take or comp playlist (both must be audio playlists)";
		return false;
	}
	if (is_midi && (!std::dynamic_pointer_cast<MidiPlaylist> (take) || !std::dynamic_pointer_cast<MidiPlaylist> (comp))) {
		err = "Missing take or comp playlist (both must be MIDI playlists)";
		return false;
	}
	if (take == comp) {
		err = "The take and the comp are the same playlist";
		return false;
	}
	if (is_take (comp)) {
		err = string_compose ("The comp playlist \"%1\" is a take; select the comp (playlist_select) or pass comp_playlist_id", comp->name ());
		return false;
	}
	bool take_ok = false, comp_ok = false;
	for (auto const& p : playlists_for_track (session, track)) {
		take_ok = take_ok || p == take;
		comp_ok = comp_ok || p == comp;
	}
	if (!take_ok || !comp_ok) {
		err = "The take and the comp must both be playlists of this track";
		return false;
	}
	if (xfade < 0 || s < 0 || e <= s) {
		err = "Need 0 <= start < end and xfade >= 0";
		return false;
	}
	const samplecnt_t eff_short = is_midi ? 0 : short_fade;
	const samplecnt_t h         = is_midi ? 0 : (xfade / 2);
	const samplecnt_t x         = 2 * h;
	if (e - s < x) {
		err = "The range must be at least as long as the crossfade";
		return false;
	}

	const samplepos_t zl = std::max<samplepos_t> (0, s - h); /* left join zone [zl, s + h) */
	const samplepos_t zr = e + h;                             /* right join zone [e - h, zr) */

	res = CompResult ();
	res.start = s;
	res.end   = e;
	res.xfade = x;

	RegionList comp_regions = comp->region_list_property ().rlist ();
	RegionList take_regions = take->region_list_property ().rlist ();
	comp_regions.sort (LayerOrder ());
	take_regions.sort (LayerOrder ());

	session.begin_reversible_command ("comp range");
	comp->clear_changes ();
	comp->clear_owned_changes ();

	/* 1. make room on the comp: regions inside the range (joins included) go, regions across a join are trimmed
	 * so they run on to the far side of the join's crossfade (their audio keeps playing under the take's fade) */
	for (auto const& r : comp_regions) {
		const samplepos_t p = r->position_sample ();
		const samplepos_t q = p + r->length_samples ();
		if (q <= s || p >= e) {
			continue;
		}
		/* a region that starts (ends) within eff_short of the join is not kept on that side: it is what an
		 * earlier comp left under its own join, and keeping it would leave a sliver under the take */
		const bool keep_l = p + eff_short < zl;
		const bool keep_r = q - eff_short > zr;
		std::shared_ptr<AudioRegion> ar = std::dynamic_pointer_cast<AudioRegion> (r);
		if (!keep_l && !keep_r) {
			res.removed.push_back (r->id ().to_s ());
			comp->remove_region (r);
			continue;
		}
		res.trimmed.push_back (r->id ().to_s ());
		if (keep_l && keep_r) {
			/* split: the right part is a new region at the same layer */
			const samplepos_t rp = std::max<samplepos_t> (p + 1, e - h - eff_short);
			PBD::PropertyList plist;
			std::string       nm;
			RegionFactory::region_name (nm, r->name (), false);
			plist.add (Properties::length, timecnt_t (q - rp, timepos_t (rp)));
			plist.add (Properties::name, nm);
			std::shared_ptr<Region> right = RegionFactory::create (r, timecnt_t (rp - p, timepos_t (p)), plist);
			if (std::shared_ptr<AudioRegion> rar = std::dynamic_pointer_cast<AudioRegion> (right)) {
				rar->set_fade_in_length (std::min<samplecnt_t> (short_fade, q - rp));
				rar->set_fade_in_active (true);
			}
			comp->add_region (right, timepos_t (rp), 1, false);
			comp->set_layer (right, r->layer ());
		}
		/* the kept part ends (or starts) just past the far side of the join's crossfade, with a short fade that
		 * sits where the take already plays at full level: then the crossfade is exactly the take's fade over this
		 * region (a region that ends inside the join, e.g. a piece of an earlier comp, is lengthened when its
		 * file allows, and a long fade of its own there is made short, or the join would dip) */
		if (keep_l) {
			const samplepos_t want = s + h + eff_short;
			if (q != want) {
				r->trim_to (timepos_t (p), timecnt_t (want - p, timepos_t (p))); /* no change if the file is too short */
			}
			const bool moved = r->position_sample () + r->length_samples () != q;
			if (ar && (moved || ar->fade_out_length ().samples () > short_fade)) {
				set_fade_undoable (session, ar, false, short_fade);
			}
		} else {
			const samplepos_t want = std::max<samplepos_t> (0, e - h - eff_short);
			if (p != want) {
				r->trim_to (timepos_t (want), timecnt_t (q - want, timepos_t (want)));
			}
			const bool moved = r->position_sample () != p;
			if (ar && (moved || ar->fade_in_length ().samples () > short_fade)) {
				set_fade_undoable (session, ar, true, short_fade);
			}
		}
	}

	/* 2. the take's audio/MIDI over [s - h, e + h), on top, in the take's own layer order */
	for (auto const& t : take_regions) {
		const samplepos_t tp = t->position_sample ();
		const samplepos_t tq = tp + t->length_samples ();
		const samplepos_t a  = std::max (tp, zl);
		const samplepos_t b  = std::min (tq, zr);
		if (b <= a) {
			continue;
		}
		PBD::PropertyList plist;
		std::string       nm;
		RegionFactory::region_name (nm, t->name (), false);
		plist.add (Properties::length, timecnt_t (b - a, timepos_t (a)));
		plist.add (Properties::name, nm);
		std::shared_ptr<Region> piece = RegionFactory::create (t, timecnt_t (a - tp, timepos_t (tp)), plist);
		if (!piece) {
			continue;
		}
		if (std::shared_ptr<AudioRegion> par = std::dynamic_pointer_cast<AudioRegion> (piece)) {
			const samplecnt_t len = b - a;
			/* a piece that reaches a join gets that join's crossfade (a take region that starts or ends inside
			 * the range keeps its own fade there) */
			const samplecnt_t jf = std::max<samplecnt_t> (1, std::min<samplecnt_t> (std::max<samplecnt_t> (x, 1), len));
			if (a == zl) {
				par->set_fade_in (shape, jf);
				par->set_fade_in_active (true);
			}
			if (b == zr) {
				par->set_fade_out (shape, jf);
				par->set_fade_out_active (true);
			}
		}
		comp->add_region (piece, timepos_t (a), 1, false);
		res.added.push_back (piece);
	}

	comp->rdiff_and_add_command (&session);
	session.commit_reversible_command ();
	return true;
}
