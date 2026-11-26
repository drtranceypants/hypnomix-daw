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

/* Hypnomix warp maps, phase A (hypnomix/LIVE_GAPS.md #1, build-plan step 2).
 *
 * A region's warp map is rendered offline from the ORIGINAL source(s) into new files
 * under interchange/<session>/audiofiles/warped/ and the region is replaced in its
 * playlist by a copy that plays the render. Measured before building this
 * (hypnomix/tests/warp/setmapping_check.cc): RubberBand re-synthesises every sample it is
 * given, even where its keyframe map does not move anything (max difference 1e-2 .. 0.8
 * against the input in unmoved spans, R2 and R3), so the render here only takes the
 * stretched segments from RubberBand and copies every speed-1 span from the original.
 */

#include <algorithm>
#include <cmath>
#include <ctime>
#include <map>
#include <sstream>

#include <glibmm.h>
#include <glib/gstdio.h>

#include <rubberband/RubberBandStretcher.h>

#include "pbd/basename.h"
#include "pbd/error.h"
#include "pbd/stateful_diff_command.h"
#include "pbd/xml++.h"

#include "ardour/audiofilesource.h"
#include "ardour/audioregion.h"
#include "ardour/audiosource.h"
#include "ardour/playlist.h"
#include "ardour/region_factory.h"
#include "ardour/region_warp.h"
#include "ardour/session.h"
#include "ardour/session_directory.h"
#include "ardour/source_factory.h"
#include "ardour/utils.h"

#include "pbd/i18n.h"

using namespace ARDOUR;
using namespace PBD;
using std::string;
using std::vector;

/* ---- WarpMap ------------------------------------------------------------ */

double
WarpMap::map (double x) const
{
	if (_anchors.empty ()) {
		return x;
	}
	if (x <= _anchors.front ().natural) {
		return x + (double)(_anchors.front ().source - _anchors.front ().natural);
	}
	if (x >= _anchors.back ().natural) {
		return x + (double)(_anchors.back ().source - _anchors.back ().natural);
	}
	for (size_t i = 0; i + 1 < _anchors.size (); ++i) {
		WarpAnchor const& a = _anchors[i];
		WarpAnchor const& b = _anchors[i + 1];
		if (x <= b.natural) {
			return a.source + (x - a.natural) * (double)(b.source - a.source) / (double)(b.natural - a.natural);
		}
	}
	return x;
}

string
WarpMap::validate (vector<WarpAnchor> const& a, samplecnt_t source_length)
{
	for (size_t i = 0; i < a.size (); ++i) {
		if (a[i].source < 0 || a[i].source > source_length) {
			return string_compose ("anchor %1: source frame %2 is outside the original audio (0 .. %3)", i, a[i].source, source_length);
		}
		if (i == 0) {
			continue;
		}
		const samplecnt_t dn = a[i].natural - a[i - 1].natural;
		const samplecnt_t ds = a[i].source - a[i - 1].source;
		if (dn <= 0 || ds <= 0) {
			return string_compose ("anchors %1 and %2: both times must increase from one anchor to the next (audio never plays backwards)", i - 1, i);
		}
		const double speed = (double)ds / (double)dn;
		if (speed < 0.25 || speed > 4.0) {
			return string_compose ("anchors %1 and %2: the audio between them would play at %3x speed (allowed 0.25 .. 4)", i - 1, i, speed);
		}
	}
	return string ();
}

XMLNode&
WarpMap::get_state () const
{
	XMLNode* node = new XMLNode (X_("WarpMap"));
	std::stringstream ss;
	for (size_t i = 0; i < _original.size (); ++i) {
		ss << (i ? " " : "") << _original[i].to_s ();
	}
	node->set_property (X_("original-sources"), ss.str ());
	for (vector<WarpAnchor>::const_iterator i = _anchors.begin (); i != _anchors.end (); ++i) {
		XMLNode* c = node->add_child (X_("Anchor"));
		c->set_property (X_("natural"), (int64_t)i->natural);
		c->set_property (X_("source"), (int64_t)i->source);
	}
	return *node;
}

int
WarpMap::set_state (XMLNode const& node)
{
	clear ();
	string orig;
	if (node.get_property (X_("original-sources"), orig)) {
		std::stringstream ss (orig);
		string id;
		while (ss >> id) {
			_original.push_back (PBD::ID (id));
		}
	}
	for (XMLNodeConstIterator i = node.children ().begin (); i != node.children ().end (); ++i) {
		if ((*i)->name () != X_("Anchor")) {
			continue;
		}
		int64_t n, s;
		if ((*i)->get_property (X_("natural"), n) && (*i)->get_property (X_("source"), s)) {
			_anchors.push_back (WarpAnchor (n, s));
		}
	}
	return 0;
}

/* ---- rendering ---------------------------------------------------------- */

namespace {

typedef vector<std::shared_ptr<AudioSource> > AudioSources;

/* read [pos, pos + cnt) of the original, zeros outside it */
void
read_orig (std::shared_ptr<AudioSource> const& src, samplecnt_t len, Sample* dst, samplepos_t pos, samplecnt_t cnt)
{
	std::fill (dst, dst + cnt, 0.f);
	samplepos_t a = std::max<samplepos_t> (pos, 0);
	samplepos_t b = std::min<samplepos_t> (pos + cnt, len);
	if (b > a) {
		src->read (dst + (a - pos), a, b - a);
	}
}

/* One piece of the output: [x0, x1) natural frames, either a copy of the original at
 * offset off (output[x] = orig[x + off]) or the RubberBand render of a cluster. */
struct Piece {
	samplepos_t x0, x1;
	bool        copy;
	samplepos_t off;     /* copy */
	size_t      cluster; /* !copy */
};

struct Cluster {
	size_t                 a, b; /* anchor indices: segments a .. b-1 */
	vector<vector<float> > out;  /* per channel, x_a .. x_b */
};

bool
render_cluster (AudioSources const& orig, samplecnt_t len, samplecnt_t rate, vector<WarpAnchor> const& an, Cluster& c, string& err)
{
	using RubberBand::RubberBandStretcher;

	const uint32_t    nch = orig.size ();
	const samplecnt_t pad = rate / 2; /* context on both sides, played at speed 1 */
	const samplepos_t in0 = an[c.a].source - pad;
	const samplepos_t in1 = an[c.b].source + pad;
	const samplepos_t o0  = an[c.a].natural - pad;
	const samplecnt_t inl = in1 - in0;
	const samplecnt_t outl = (an[c.b].natural + pad) - o0;

	RubberBandStretcher::Options opt = RubberBandStretcher::OptionProcessOffline | RubberBandStretcher::OptionChannelsTogether;
#ifdef HAVE_RUBBERBAND_3_0_0
	opt |= RubberBandStretcher::OptionEngineFiner;
#endif
	RubberBandStretcher rbs (rate, nch, opt, (double)outl / (double)inl, 1.0);
	rbs.setExpectedInputDuration (inl);

	const samplecnt_t      bs = 4096;
	vector<vector<float> > ibuf (nch, vector<float> (bs));
	vector<float*>         ip (nch);
	for (uint32_t ch = 0; ch < nch; ++ch) {
		ip[ch] = &ibuf[ch][0];
	}

	for (samplepos_t p = 0; p < inl; p += bs) {
		const samplecnt_t n = std::min (bs, inl - p);
		for (uint32_t ch = 0; ch < nch; ++ch) {
			read_orig (orig[ch], len, ip[ch], in0 + p, n);
		}
		rbs.study (&ip[0], n, p + n >= inl);
	}

	std::map<size_t, size_t> kf;
	for (size_t k = c.a; k <= c.b; ++k) {
		kf[(size_t)(an[k].source - in0)] = (size_t)(an[k].natural - o0);
	}
	rbs.setKeyFrameMap (kf);

	vector<vector<float> > out (nch);
	for (uint32_t ch = 0; ch < nch; ++ch) {
		out[ch].reserve (outl + bs);
	}
	vector<vector<float> > obuf (nch, vector<float> (bs));
	vector<float*>         op (nch);
	for (uint32_t ch = 0; ch < nch; ++ch) {
		op[ch] = &obuf[ch][0];
	}
	auto drain = [&] () {
		int av;
		while ((av = rbs.available ()) > 0) {
			const size_t n = rbs.retrieve (&op[0], std::min<size_t> (bs, av));
			for (uint32_t ch = 0; ch < nch; ++ch) {
				out[ch].insert (out[ch].end (), op[ch], op[ch] + n);
			}
		}
	};

	for (samplepos_t p = 0; p < inl; p += bs) {
		const samplecnt_t n = std::min (bs, inl - p);
		for (uint32_t ch = 0; ch < nch; ++ch) {
			read_orig (orig[ch], len, ip[ch], in0 + p, n);
		}
		rbs.process (&ip[0], n, p + n >= inl);
		drain ();
	}
	/* drain until RubberBand says it is finished (-1): with a threaded engine a
	 * premature 0 would drop the tail (LuaAPI::Rubberband::retrieve stops at 0) */
	for (int guard = 0; guard < 20000; ++guard) {
		const int av = rbs.available ();
		if (av < 0) {
			break;
		}
		if (av == 0) {
			Glib::usleep (500);
			continue;
		}
		drain ();
	}

	const samplecnt_t want = an[c.b].natural - an[c.a].natural;
	c.out.assign (nch, vector<float> (want, 0.f));
	for (uint32_t ch = 0; ch < nch; ++ch) {
		const samplecnt_t have = (samplecnt_t)out[ch].size ();
		if (have < pad + want / 2) {
			err = string_compose ("RubberBand returned %1 of %2 samples", have, outl);
			return false;
		}
		for (samplecnt_t i = 0; i < want && pad + i < have; ++i) {
			c.out[ch][i] = out[ch][pad + i];
		}
	}

	/* crossfade into / out of the speed-1 copies on both sides, inside the stretched span */
	const samplecnt_t xf = std::min<samplecnt_t> (RegionWarp::crossfade_length (rate), want / 4);
	if (xf > 1) {
		const samplepos_t xa = an[c.a].natural, offa = an[c.a].source - an[c.a].natural;
		const samplepos_t xb = an[c.b].natural, offb = an[c.b].source - an[c.b].natural;
		vector<float>     tmp (xf);
		for (uint32_t ch = 0; ch < nch; ++ch) {
			read_orig (orig[ch], len, &tmp[0], xa + offa, xf);
			for (samplecnt_t i = 0; i < xf; ++i) {
				const float g = (float)i / (float)xf;
				c.out[ch][i] = tmp[i] * (1.f - g) + c.out[ch][i] * g;
			}
			read_orig (orig[ch], len, &tmp[0], xb - xf + offb, xf);
			for (samplecnt_t i = 0; i < xf; ++i) {
				const float g = (float)(i + 1) / (float)xf;
				float&      s = c.out[ch][want - xf + i];
				s             = s * (1.f - g) + tmp[i] * g;
			}
		}
	}
	return true;
}

string
unique_warp_basename (Session& s, string const& dir, AudioSources const& orig)
{
	const string ext  = native_header_format_extension (s.config.get_native_file_header_format (), DataType::AUDIO);
	string       base = PBD::basename_nosuffix (orig.front ()->name ());
	/* drop an earlier ".warpN" so names do not grow */
	string::size_type w = base.rfind (".warp");
	if (w != string::npos && w > 0) {
		base = base.substr (0, w);
	}
	for (uint32_t n = 1; n < 100000; ++n) {
		bool free = true;
		for (size_t ch = 0; ch < orig.size () && free; ++ch) {
			const string b = PBD::basename_nosuffix (orig[ch]->name ());
			string       cb = b;
			string::size_type ww = cb.rfind (".warp");
			if (ww != string::npos && ww > 0) {
				cb = cb.substr (0, ww);
			}
			const string path = Glib::build_filename (dir, string_compose ("%1.warp%2%3", cb, n, ext));
			if (Glib::file_test (path, Glib::FILE_TEST_EXISTS)) {
				free = false;
			}
		}
		if (free) {
			return string_compose ("%1", n);
		}
	}
	return string ();
}

bool
render (Session& s, AudioSources const& orig, vector<WarpAnchor> const& an, SourceList& nsrcs, string& err)
{
	const uint32_t    nch  = orig.size ();
	const samplecnt_t rate = (samplecnt_t)llrint (orig.front ()->sample_rate ());
	samplecnt_t       len  = orig.front ()->length ().samples ();
	for (uint32_t ch = 1; ch < nch; ++ch) {
		len = std::min<samplecnt_t> (len, orig[ch]->length ().samples ());
	}

	/* pieces and clusters */
	vector<Piece>   pieces;
	vector<Cluster> clusters;
	{
		Piece p;
		p.x0   = 0;
		p.x1   = std::min<samplepos_t> (an.front ().natural, len);
		p.copy = true;
		p.off  = an.front ().source - an.front ().natural;
		p.cluster = 0;
		pieces.push_back (p);
	}
	for (size_t i = 0; i + 1 < an.size (); ++i) {
		const bool unity = (an[i + 1].natural - an[i].natural) == (an[i + 1].source - an[i].source);
		if (unity) {
			Piece p;
			p.x0 = an[i].natural;
			p.x1 = an[i + 1].natural;
			p.copy = true;
			p.off = an[i].source - an[i].natural;
			p.cluster = 0;
			pieces.push_back (p);
		} else if (!pieces.empty () && !pieces.back ().copy && clusters[pieces.back ().cluster].b == i) {
			clusters.back ().b = i + 1;
			pieces.back ().x1  = an[i + 1].natural;
		} else {
			Cluster c;
			c.a = i;
			c.b = i + 1;
			clusters.push_back (c);
			Piece p;
			p.x0 = an[i].natural;
			p.x1 = an[i + 1].natural;
			p.copy = false;
			p.off = 0;
			p.cluster = clusters.size () - 1;
			pieces.push_back (p);
		}
	}
	{
		Piece p;
		p.x0   = std::max<samplepos_t> (an.back ().natural, 0);
		p.x1   = len;
		p.copy = true;
		p.off  = an.back ().source - an.back ().natural;
		p.cluster = 0;
		pieces.push_back (p);
	}

	for (vector<Cluster>::iterator c = clusters.begin (); c != clusters.end (); ++c) {
		if (!render_cluster (orig, len, rate, an, *c, err)) {
			return false;
		}
	}

	/* files */
	const string dir = Glib::build_filename (s.session_directory ().sound_path (), X_("warped"));
	if (g_mkdir_with_parents (dir.c_str (), 0755) != 0) {
		err = string_compose ("cannot create %1", dir);
		return false;
	}
	const string n   = unique_warp_basename (s, dir, orig);
	const string ext = native_header_format_extension (s.config.get_native_file_header_format (), DataType::AUDIO);
	for (uint32_t ch = 0; ch < nch; ++ch) {
		string b = PBD::basename_nosuffix (orig[ch]->name ());
		string::size_type ww = b.rfind (".warp");
		if (ww != string::npos && ww > 0) {
			b = b.substr (0, ww);
		}
		const string path = Glib::build_filename (dir, string_compose ("%1.warp%2%3", b, n, ext));
		try {
			nsrcs.push_back (SourceFactory::createWritable (DataType::AUDIO, s, path, rate));
		} catch (failed_constructor&) {
			err = string_compose ("cannot create %1", path);
			for (SourceList::iterator i = nsrcs.begin (); i != nsrcs.end (); ++i) {
				(*i)->mark_for_remove ();
			}
			nsrcs.clear ();
			return false;
		}
	}

	const samplecnt_t bs = 65536;
	vector<float>     buf (bs);
	for (uint32_t ch = 0; ch < nch; ++ch) {
		std::shared_ptr<AudioSource> dst = std::dynamic_pointer_cast<AudioSource> (nsrcs[ch]);
		for (vector<Piece>::const_iterator p = pieces.begin (); p != pieces.end (); ++p) {
			const samplepos_t x0 = std::max<samplepos_t> (p->x0, 0);
			const samplepos_t x1 = std::min<samplepos_t> (p->x1, len);
			for (samplepos_t x = x0; x < x1; x += bs) {
				const samplecnt_t k = std::min<samplecnt_t> (bs, x1 - x);
				if (p->copy) {
					read_orig (orig[ch], len, &buf[0], x + p->off, k);
				} else {
					Cluster const&    c   = clusters[p->cluster];
					const samplepos_t rel = x - an[c.a].natural;
					std::copy (c.out[ch].begin () + rel, c.out[ch].begin () + rel + k, buf.begin ());
				}
				if (dst->write (&buf[0], k) != k) {
					err = "write failed";
					for (SourceList::iterator i = nsrcs.begin (); i != nsrcs.end (); ++i) {
						(*i)->mark_for_remove ();
					}
					nsrcs.clear ();
					return false;
				}
			}
		}
	}

	time_t     xnow = time (NULL);
	struct tm* now  = localtime (&xnow);
	for (SourceList::iterator i = nsrcs.begin (); i != nsrcs.end (); ++i) {
		std::shared_ptr<AudioFileSource> afs = std::dynamic_pointer_cast<AudioFileSource> (*i);
		if (afs) {
			afs->done_with_peakfile_writes ();
			afs->update_header (0, *now, xnow);
			afs->mark_immutable ();
		}
	}
	return true;
}

std::shared_ptr<AudioRegion>
replace_in_playlist (std::shared_ptr<AudioRegion> region, SourceList const& srcs, SourceList const& master, WarpMap const& map, string const& what, string& err)
{
	std::shared_ptr<Playlist> pl = region->playlist ();
	if (!pl) {
		err = "the region is not on a track (no playlist)";
		return std::shared_ptr<AudioRegion> ();
	}
	Session& s = region->session ();

	/* a whole-file region for the new sources, as Filter::finish does, so they show in
	 * the source list and stay in the session's state */
	if (srcs != region->sources ()) {
		PropertyList wl;
		wl.add (Properties::start, timepos_t (0));
		wl.add (Properties::length, timecnt_t (srcs.front ()->length ().samples ()));
		wl.add (Properties::name, PBD::basename_nosuffix (srcs.front ()->name ()));
		wl.add (Properties::whole_file, true);
		RegionFactory::create (srcs, wl, true);
	}

	PropertyList                 plist;
	std::shared_ptr<Region>      r  = RegionFactory::create (region, srcs, plist, true);
	std::shared_ptr<AudioRegion> nr = std::dynamic_pointer_cast<AudioRegion> (r);
	if (!nr) {
		err = "could not create the new region";
		return nr;
	}
	nr->set_master_sources (master);
	nr->set_warp_map (map);
	nr->set_whole_file (false);

	s.begin_reversible_command (what);
	pl->clear_changes ();
	pl->clear_owned_changes ();
	pl->replace_region (region, nr, region->position ());
	s.add_command (new StatefulDiffCommand (pl));
	s.commit_reversible_command ();
	return nr;
}

} // namespace

samplecnt_t
RegionWarp::crossfade_length (samplecnt_t rate)
{
	return std::max<samplecnt_t> (2, rate / 250); /* 4 ms */
}

bool
RegionWarp::original_sources (std::shared_ptr<AudioRegion> region, vector<std::shared_ptr<AudioSource> >& out, string& err)
{
	out.clear ();
	if (region->has_warp_map ()) {
		vector<PBD::ID> const& ids = region->warp_map ().original_sources ();
		for (vector<PBD::ID>::const_iterator i = ids.begin (); i != ids.end (); ++i) {
			std::shared_ptr<AudioSource> as = std::dynamic_pointer_cast<AudioSource> (region->session ().source_by_id (*i));
			if (!as) {
				err = string_compose ("the region's original source %1 is missing from the session", i->to_s ());
				out.clear ();
				return false;
			}
			out.push_back (as);
		}
		if (out.size () != region->n_channels ()) {
			err = "the warp map's original sources do not match the region's channels";
			out.clear ();
			return false;
		}
		return true;
	}
	for (uint32_t c = 0; c < region->n_channels (); ++c) {
		out.push_back (region->audio_source (c));
	}
	return true;
}

std::shared_ptr<AudioRegion>
RegionWarp::apply (std::shared_ptr<AudioRegion> region, vector<WarpAnchor> const& anchors, string& err)
{
	if (!region) {
		err = "no region";
		return region;
	}
	vector<std::shared_ptr<AudioSource> > orig;
	if (!original_sources (region, orig, err)) {
		return std::shared_ptr<AudioRegion> ();
	}
	SourceList osl (orig.begin (), orig.end ());

	/* refuse before rendering: a region that is no longer in a playlist (e.g. a stale id, or
	 * replaced by an earlier warp) would otherwise leave orphan renders in warped/ */
	if (!region->playlist ()) {
		err = "the region is not on a track (no playlist)";
		return std::shared_ptr<AudioRegion> ();
	}

	if (anchors.empty ()) {
		if (!region->has_warp_map ()) {
			err = "the region has no warp map";
			return std::shared_ptr<AudioRegion> ();
		}
		return replace_in_playlist (region, osl, osl, WarpMap (), _("clear region warp"), err);
	}

	Session&          s    = region->session ();
	const samplecnt_t rate = (samplecnt_t)llrint (orig.front ()->sample_rate ());
	if (rate != s.sample_rate ()) {
		err = string_compose ("the original audio is at %1 Hz and the session at %2 Hz: warp needs them equal", rate, s.sample_rate ());
		return std::shared_ptr<AudioRegion> ();
	}
	samplecnt_t len = orig.front ()->length ().samples ();
	for (size_t c = 1; c < orig.size (); ++c) {
		len = std::min<samplecnt_t> (len, orig[c]->length ().samples ());
	}
	err = WarpMap::validate (anchors, len);
	if (!err.empty ()) {
		return std::shared_ptr<AudioRegion> ();
	}

	SourceList nsrcs;
	if (!render (s, orig, anchors, nsrcs, err)) {
		return std::shared_ptr<AudioRegion> ();
	}

	vector<PBD::ID> ids;
	for (size_t c = 0; c < orig.size (); ++c) {
		ids.push_back (orig[c]->id ());
	}
	WarpMap m;
	m.set (anchors, ids);
	return replace_in_playlist (region, nsrcs, osl, m, _("warp region"), err);
}

std::shared_ptr<AudioRegion>
RegionWarp::clear (std::shared_ptr<AudioRegion> region, string& err)
{
	return apply (region, vector<WarpAnchor> (), err);
}
