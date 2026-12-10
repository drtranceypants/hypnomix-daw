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
#ifdef HAVE_AUBIO4
#include <aubio/aubio.h>
#endif

#include "pbd/basename.h"
#include "pbd/error.h"
#include "pbd/memento_command.h"
#include "pbd/stateful_diff_command.h"
#include "pbd/xml++.h"

#include "ardour/audiofilesource.h"
#include "ardour/audioregion.h"
#include "ardour/audiosource.h"
#include "ardour/automation_list.h"
#include "ardour/playlist.h"
#include "ardour/region_factory.h"
#include "ardour/region_warp.h"
#include "ardour/session.h"
#include "ardour/session_directory.h"
#include "ardour/source_factory.h"
#include "ardour/utils.h"
#include "ardour/warp_render.h"

#include "temporal/tempo.h"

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

/* every unit of @p plan rendered on this thread (through the unit cache, so a live region
 * baked or re-rendered reuses what playback already rendered) */
bool
render_units (AudioSources const& orig, samplecnt_t len, WarpPlan const& plan, vector<WarpUnitData>& units, string& err)
{
	WarpReadFn rd = warp_source_reader (orig, len);
	units.clear ();
	for (size_t u = 0; u < plan.units.size (); ++u) {
		WarpPlan const* pp = &plan;
		WarpUnitData    d  = WarpCache::instance ().get_or_render (
		    plan.units[u].key, [rd, pp, u] (std::function<bool ()> const& cancelled, string& e) { return warp_render_unit (rd, *pp, u, cancelled, e); }, false);
		if (!d) {
			err = "a stretched part could not be rendered";
			return false;
		}
		units.push_back (d);
	}
	return true;
}

bool
render (Session& s, AudioSources const& orig, WarpPlan const& plan, samplecnt_t out_len, SourceList& nsrcs, string& err)
{
	const uint32_t    nch  = orig.size ();
	const samplecnt_t rate = plan.rate;
	const samplecnt_t len  = plan.src_len;

	vector<WarpUnitData> units;
	if (!render_units (orig, len, plan, units, err)) {
		return false;
	}
	WarpReadFn rd = warp_source_reader (orig, len);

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
		for (vector<WarpPiece>::const_iterator p = plan.pieces.begin (); p != plan.pieces.end (); ++p) {
			const samplepos_t x0 = std::max<samplepos_t> (p->x0, 0);
			const samplepos_t x1 = std::min<samplepos_t> (p->x1, out_len);
			for (samplepos_t x = x0; x < x1; x += bs) {
				const samplecnt_t k = std::min<samplecnt_t> (bs, x1 - x);
				WarpUnitAudio const* ua = p->kind != WarpPiece::Copy ? units[p->unit].get () : 0;
				WarpUnitAudio const* ub = p->kind == WarpPiece::Xfade ? units[p->unit + 1].get () : 0;
				warp_fill (plan, *p, rd, ch, &buf[0], x, k, ua, ub);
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
replace_in_playlist (std::shared_ptr<AudioRegion> region, SourceList const& srcs, SourceList const& master, WarpMap const& map, string const& what, string& err, WarpSpec const* live = 0)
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
	nr->set_live_warp (live, false);
	nr->clear_changes ();

	s.begin_reversible_command (what);
	pl->clear_changes ();
	pl->clear_owned_changes ();
	pl->replace_region (region, nr, region->position ());
	s.add_command (new StatefulDiffCommand (pl));
	s.commit_reversible_command ();
	return nr;
}

} // namespace

vector<string>
RegionWarp::source_id_strings (vector<std::shared_ptr<AudioSource> > const& orig)
{
	vector<string> ids;
	for (size_t c = 0; c < orig.size (); ++c) {
		ids.push_back (orig[c]->id ().to_s ());
	}
	return ids;
}

samplecnt_t
RegionWarp::unit_max (samplecnt_t rate)
{
	return 30 * rate;
}

std::function<double (samplepos_t)>
RegionWarp::energy_fn (vector<std::shared_ptr<AudioSource> > const& orig, samplecnt_t len)
{
	WarpReadFn rd = warp_source_reader (orig, len);
	const uint32_t nch = orig.size ();
	return [rd, nch] (samplepos_t at) -> double {
		const samplecnt_t n = 2048;
		vector<float>     b (n);
		double            sum = 0;
		for (uint32_t c = 0; c < nch; ++c) {
			if (!rd (c, &b[0], at - n / 2, n)) {
				return -1;
			}
			for (samplecnt_t i = 0; i < n; ++i) {
				sum += (double)b[i] * b[i];
			}
		}
		return std::sqrt (sum / (double)(n * std::max<uint32_t> (nch, 1)));
	};
}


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

	vector<PBD::ID> ids;
	for (size_t c = 0; c < orig.size (); ++c) {
		ids.push_back (orig[c]->id ());
	}

	std::shared_ptr<WarpPlan> plan = WarpPlan::build (anchors, source_id_strings (orig), len, rate, orig.size (), WarpSmooth, unit_max (rate), energy_fn (orig, len));
	SourceList                nsrcs;
	if (!render (s, orig, *plan, len, nsrcs, err)) {
		return std::shared_ptr<AudioRegion> ();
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

/* ---- live warp (phase B) ------------------------------------------------------ */

string
ARDOUR::warp_mode_name (WarpMode m)
{
	switch (m) {
		case WarpMixed:
			return "mixed";
		case WarpCrisp:
			return "crisp";
		case WarpRepitch:
			return "repitch";
		case WarpBeats:
			return "beats";
		case WarpTones:
			return "tones";
		case WarpTexture:
			return "texture";
		case WarpComplex:
			return "complex";
		case WarpComplexPro:
			return "complex_pro";
		default:
			return "smooth";
	}
}

bool
ARDOUR::warp_mode_from_name (string const& n, WarpMode& m)
{
	string l = n;
	std::transform (l.begin (), l.end (), l.begin (), ::tolower);
	if (l == "smooth") {
		m = WarpSmooth;
	} else if (l == "mixed") {
		m = WarpMixed;
	} else if (l == "crisp") {
		m = WarpCrisp;
	} else if (l == "repitch" || l == "re-pitch") {
		m = WarpRepitch;
	} else if (l == "beats") {
		m = WarpBeats;
	} else if (l == "tones") {
		m = WarpTones;
	} else if (l == "texture") {
		m = WarpTexture;
	} else if (l == "complex") {
		m = WarpComplex;
	} else if (l == "complex_pro" || l == "complexpro" || l == "complex pro") {
		m = WarpComplexPro;
	} else {
		return false;
	}
	return true;
}

namespace {

string
fmt_double (double v)
{
	std::ostringstream o;
	o.imbue (std::locale::classic ());
	o.precision (17);
	o << v;
	return o.str ();
}

bool
parse_double (string const& t, double& v)
{
	std::istringstream i (t);
	i.imbue (std::locale::classic ());
	i >> v;
	return !i.fail ();
}

bool
parse_i64 (string const& t, int64_t& v)
{
	std::istringstream i (t);
	i.imbue (std::locale::classic ());
	i >> v;
	return !i.fail ();
}

vector<string>
split (string const& s, char sep)
{
	vector<string> out;
	string         cur;
	for (size_t i = 0; i < s.size (); ++i) {
		if (s[i] == sep) {
			out.push_back (cur);
			cur.clear ();
		} else {
			cur += s[i];
		}
	}
	out.push_back (cur);
	return out;
}

std::atomic<bool> s_default_live (true);

} // namespace

double
WarpSpec::clip_source (double b, double rate) const
{
	const double spb = rate * 60.0 / bpm;
	if (beats.empty ()) {
		return sref + b * spb;
	}
	if (beats.size () == 1 || b <= beats.front ().beat) {
		return beats.front ().source + (b - beats.front ().beat) * spb;
	}
	if (b >= beats.back ().beat) {
		return beats.back ().source + (b - beats.back ().beat) * spb;
	}
	vector<WarpBeatAnchor>::const_iterator i = std::upper_bound (beats.begin (), beats.end (), b, [] (double v, WarpBeatAnchor const& a) { return v < a.beat; });
	WarpBeatAnchor const& y = *i;
	WarpBeatAnchor const& x = *(i - 1);
	return x.source + (b - x.beat) * (y.source - x.source) / (y.beat - x.beat);
}

double
WarpSpec::clip_beat (double s, double rate) const
{
	const double spb = rate * 60.0 / bpm;
	if (beats.empty ()) {
		return (s - sref) / spb;
	}
	if (beats.size () == 1 || s <= beats.front ().source) {
		return beats.front ().beat + (s - beats.front ().source) / spb;
	}
	if (s >= beats.back ().source) {
		return beats.back ().beat + (s - beats.back ().source) / spb;
	}
	vector<WarpBeatAnchor>::const_iterator i = std::upper_bound (beats.begin (), beats.end (), s, [] (double v, WarpBeatAnchor const& a) { return v < a.source; });
	WarpBeatAnchor const& y = *i;
	WarpBeatAnchor const& x = *(i - 1);
	return x.beat + (s - x.source) * (y.beat - x.beat) / (y.source - x.source);
}

bool
WarpSpec::has_pitch () const
{
	return std::fabs (semitones) > 1e-6 || std::fabs (cents) > 1e-6;
}

bool
WarpSpec::is_empty () const
{
	return anchors.empty () && !follow && !has_pitch ();
}

string
WarpSpec::to_string () const
{
	if (is_empty ()) {
		return string ();
	}
	std::ostringstream o;
	o.imbue (std::locale::classic ());
	o << "v=2;mode=" << warp_mode_name (mode) << ";follow=" << (follow ? 1 : 0);
	if (follow) {
		o << ";bpm=" << fmt_double (bpm) << ";qref=" << fmt_double (qref) << ";sref=" << fmt_double (sref);
		if (!beats.empty ()) {
			o << ";b=";
			for (size_t i = 0; i < beats.size (); ++i) {
				o << (i ? "," : "") << fmt_double (beats[i].beat) << ":" << fmt_double (beats[i].source);
			}
		}
	}
	if (!anchors.empty ()) {
		o << ";a=";
		for (size_t i = 0; i < anchors.size (); ++i) {
			o << (i ? "," : "") << anchors[i].natural << ":" << anchors[i].source;
		}
	}
	if (std::fabs (semitones) > 1e-6) {
		o << ";semi=" << fmt_double (semitones);
	}
	if (std::fabs (cents) > 1e-6) {
		o << ";cents=" << fmt_double (cents);
	}
	if (std::fabs (formants - 100.0) > 1e-6) {
		o << ";formants=" << fmt_double (formants);
	}
	if (!preserve.empty () && preserve != "transients") {
		o << ";preserve=" << preserve;
	}
	if (std::fabs (transient_envelope - 100.0) > 1e-6) {
		o << ";tenv=" << fmt_double (transient_envelope);
	}
	if (!transient_loop.empty () && transient_loop != "off") {
		o << ";tloop=" << transient_loop;
	}
	return o.str ();
}

bool
WarpSpec::parse (string const& str, WarpSpec& out)
{
	out = WarpSpec ();
	if (str.empty ()) {
		return false;
	}
	vector<string> f = split (str, ';');
	for (size_t i = 0; i < f.size (); ++i) {
		const string::size_type e = f[i].find ('=');
		if (e == string::npos) {
			continue;
		}
		const string k = f[i].substr (0, e);
		const string v = f[i].substr (e + 1);
		if (k == "mode") {
			if (!warp_mode_from_name (v, out.mode)) {
				return false;
			}
		} else if (k == "follow") {
			out.follow = v == "1";
		} else if (k == "bpm") {
			if (!parse_double (v, out.bpm)) {
				return false;
			}
		} else if (k == "qref") {
			if (!parse_double (v, out.qref)) {
				return false;
			}
		} else if (k == "sref") {
			if (!parse_double (v, out.sref)) {
				return false;
			}
		} else if (k == "semi") {
			if (!parse_double (v, out.semitones)) {
				return false;
			}
		} else if (k == "cents") {
			if (!parse_double (v, out.cents)) {
				return false;
			}
		} else if (k == "formants") {
			if (!parse_double (v, out.formants)) {
				return false;
			}
		} else if (k == "preserve") {
			out.preserve = v;
		} else if (k == "tenv") {
			if (!parse_double (v, out.transient_envelope)) {
				return false;
			}
		} else if (k == "tloop") {
			out.transient_loop = v;
		} else if (k == "a" || k == "b") {
			vector<string> pts = split (v, ',');
			for (size_t j = 0; j < pts.size (); ++j) {
				vector<string> xy = split (pts[j], ':');
				if (xy.size () != 2) {
					return false;
				}
				if (k == "a") {
					int64_t n, s;
					if (!parse_i64 (xy[0], n) || !parse_i64 (xy[1], s)) {
						return false;
					}
					out.anchors.push_back (WarpAnchor (n, s));
				} else {
					double b, s;
					if (!parse_double (xy[0], b) || !parse_double (xy[1], s)) {
						return false;
					}
					out.beats.push_back (WarpBeatAnchor (b, s));
				}
			}
		}
	}
	if (!(out.bpm > 0)) {
		return false;
	}
	return !out.is_empty ();
}

bool
WarpSpec::operator== (WarpSpec const& o) const
{
	return mode == o.mode && anchors == o.anchors && follow == o.follow && bpm == o.bpm && qref == o.qref && sref == o.sref && beats == o.beats &&
	       std::fabs (semitones - o.semitones) <= 1e-6 && std::fabs (cents - o.cents) <= 1e-6 &&
	       std::fabs (formants - o.formants) <= 1e-6 && preserve == o.preserve &&
	       std::fabs (transient_envelope - o.transient_envelope) <= 1e-6 && transient_loop == o.transient_loop;
}

bool
RegionWarp::default_live ()
{
	return s_default_live.load ();
}

void
RegionWarp::set_default_live (bool yn)
{
	s_default_live.store (yn);
}

std::shared_ptr<AudioRegion>
RegionWarp::set_live (std::shared_ptr<AudioRegion> region, WarpSpec const& spec, string const& what, string& err)
{
	if (!region) {
		err = "no region";
		return region;
	}
	vector<std::shared_ptr<AudioSource> > orig;
	if (!original_sources (region, orig, err)) {
		return std::shared_ptr<AudioRegion> ();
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

	const bool empty = spec.is_empty ();
	if (!empty) {
		if (spec.semitones < -48.0 || spec.semitones > 48.0 || !std::isfinite (spec.semitones)) {
			err = "semitones must be between -48 and +48";
			return std::shared_ptr<AudioRegion> ();
		}
		if (spec.cents < -50.0 || spec.cents > 50.0 || !std::isfinite (spec.cents)) {
			err = "cents must be between -50 and +50";
			return std::shared_ptr<AudioRegion> ();
		}
		if (spec.formants < 0.0 || spec.formants > 100.0 || !std::isfinite (spec.formants)) {
			err = "formants must be between 0 and 100";
			return std::shared_ptr<AudioRegion> ();
		}
		if (spec.transient_envelope < 0.0 || spec.transient_envelope > 100.0 || !std::isfinite (spec.transient_envelope)) {
			err = "transient_envelope must be between 0 and 100";
			return std::shared_ptr<AudioRegion> ();
		}
		if (!spec.anchors.empty ()) {
			err = WarpMap::validate (spec.anchors, len);
			if (!err.empty ()) {
				return std::shared_ptr<AudioRegion> ();
			}
		}
		if (spec.follow) {
			if (!(spec.bpm >= 20 && spec.bpm <= 999)) {
				err = string_compose ("clip tempo %1 BPM is outside 20 .. 999", spec.bpm);
				return std::shared_ptr<AudioRegion> ();
			}
			for (size_t i = 1; i < spec.beats.size (); ++i) {
				if (!(spec.beats[i].beat > spec.beats[i - 1].beat) || !(spec.beats[i].source > spec.beats[i - 1].source)) {
					err = "clip beat anchors must increase";
					return std::shared_ptr<AudioRegion> ();
				}
			}
		}
	}

	if (region->has_warp_map ()) {
		/* plays a phase A render: replace it by a region on the original files */
		if (empty) {
			err = "the region has a rendered warp: clear it with region_clear_warp";
			return std::shared_ptr<AudioRegion> ();
		}
		if (!region->playlist ()) {
			err = "the region is not on a track (no playlist)";
			return std::shared_ptr<AudioRegion> ();
		}
		SourceList osl (orig.begin (), orig.end ());
		return replace_in_playlist (region, osl, osl, WarpMap (), what, err, &spec);
	}
	if (empty && !region->has_live_warp ()) {
		err = "the region has no warp";
		return std::shared_ptr<AudioRegion> ();
	}

	/* Snapshot old anchors for envelope remapping if the region has an active gain envelope */
	bool               old_oor = false;
	vector<WarpAnchor> old_anchors;
	if (region->envelope_active () && region->envelope () && !region->envelope ()->empty ()) {
		old_anchors = region->effective_warp_anchors (old_oor);
	}

	s.begin_reversible_command (what);
	region->clear_changes ();
	XMLNode* env_before = nullptr;
	if (region->envelope_active () && region->envelope () && !region->envelope ()->empty ()) {
		env_before = &region->envelope ()->get_state ();
	}
	region->set_live_warp (empty ? 0 : &spec, true);

	if (env_before && region->envelope ()) {
		bool               new_oor = false;
		vector<WarpAnchor> new_anchors = region->effective_warp_anchors (new_oor);
		if (old_anchors != new_anchors) {
			WarpPlan old_p, new_p;
			old_p.anchors = old_anchors;
			new_p.anchors = new_anchors;
			const samplepos_t reg_start = region->start_sample ();
			const samplecnt_t reg_len   = region->length_samples ();
			std::shared_ptr<AutomationList> env = region->envelope ();
			std::vector<std::pair<samplepos_t, double>> remapped;
			for (auto const* ev : *env) {
				if (!ev) {
					continue;
				}
				const double old_nat = (double)reg_start + (double)ev->when.samples ();
				const double src_pos = old_p.map (old_nat);
				const double new_nat = new_p.inverse_map (src_pos);
				const samplepos_t new_off = std::max<samplepos_t> (0, std::min<samplepos_t> (reg_len, (samplepos_t)llround (new_nat - (double)reg_start)));
				remapped.push_back (std::make_pair (new_off, ev->value));
			}
			std::stable_sort (remapped.begin (), remapped.end (), [] (auto const& a, auto const& b) { return a.first < b.first; });
			env->freeze ();
			env->clear ();
			for (auto const& pt : remapped) {
				env->fast_simple_add (Temporal::timepos_t (pt.first), pt.second);
			}
			env->thaw ();
			XMLNode& env_after = env->get_state ();
			s.add_command (new MementoCommand<AutomationList> (*env.get (), env_before, &env_after));
		} else {
			delete env_before;
		}
	}

	s.add_command (new StatefulDiffCommand (region));
	s.commit_reversible_command ();
	return region;
}

bool
RegionWarp::follow_spec (std::shared_ptr<AudioRegion> region, bool on, double clip_bpm, WarpSpec& out, string& err)
{
	std::shared_ptr<WarpSpec const> cur = region->live_warp ();
	out                                  = cur ? *cur : WarpSpec ();
	if (!cur && region->has_warp_map ()) {
		/* a rendered warp: follow from what it plays now (set_live then swaps it for a region on
		 * the original files in one undo step) */
		out.anchors = region->warp_map ().anchors ();
	}
	Temporal::TempoMap::SharedPtr tm     = Temporal::TempoMap::fetch ();
	const samplecnt_t             rate   = region->session ().sample_rate ();
	const samplepos_t             P      = region->position_sample ();
	const samplepos_t             S      = region->start_sample ();
	const samplecnt_t             L      = region->length_samples ();

	if (!on) {
		if (!out.follow) {
			err = "the region does not follow the tempo";
			return false;
		}
		/* keep what plays now as a fixed warp */
		bool                     oor = false;
		vector<WarpAnchor>       an  = region->effective_warp_anchors (oor);
		vector<WarpAnchor>       keep;
		samplecnt_t              len = region->source_length (0).samples ();
		for (uint32_t c = 1; c < region->n_channels (); ++c) {
			len = std::min<samplecnt_t> (len, region->source_length (c).samples ());
		}
		for (size_t i = 0; i < an.size (); ++i) {
			if (an[i].source >= 0 && an[i].source <= len && an[i].natural >= 0) {
				keep.push_back (an[i]);
			}
		}
		bool identity = true;
		for (size_t i = 0; i < keep.size (); ++i) {
			identity = identity && keep[i].natural == keep[i].source;
		}
		out.follow = false;
		out.beats.clear ();
		out.anchors = identity ? vector<WarpAnchor> () : keep;
		if (!out.anchors.empty () && !WarpMap::validate (out.anchors, len).empty ()) {
			out.anchors.clear ();
		}
		return true;
	}

	if (out.follow && clip_bpm <= 0) {
		err = "the region already follows the tempo";
		return false;
	}
	const double q0 = warp_quarters_at (*tm, (double)P, rate);
	out.qref        = std::floor (q0 + 1e-9);
	const double t0 = warp_sample_at (*tm, out.qref, rate);
	out.beats.clear ();
	const bool constant = warp_tempo_constant (*tm, std::max<samplepos_t> (0, (samplepos_t)std::floor (t0)), P + L + rate, rate);
	if (clip_bpm > 0) {
		out.bpm = clip_bpm;
	} else {
		out.bpm = tm->tempo_at (timepos_t (P)).quarter_notes_per_minute ();
	}
	/* the original frame that plays now at timeline sample t */
	WarpPlan wp;
	wp.anchors = out.anchors;
	auto src_at = [&] (double t) { return wp.map ((double)S + (t - (double)P)); };
	if (clip_bpm > 0) {
		/* the clip's own tempo: beat 0 stays where it plays now, then clip_bpm */
		out.sref = src_at (t0);
	} else if (constant && out.anchors.empty ()) {
		out.sref = src_at (t0);
	} else {
		const double q1 = warp_quarters_at (*tm, (double)(P + L), rate);
		for (double q = out.qref - 1; q <= std::ceil (q1) + 1; q += 1) {
			if (q < 0) {
				continue;
			}
			out.beats.push_back (WarpBeatAnchor (q - out.qref, src_at (warp_sample_at (*tm, q, rate))));
		}
		out.sref = out.beats.empty () ? src_at (t0) : out.beats.front ().source;
	}
	out.follow = true;
	out.anchors.clear ();
	return true;
}

std::shared_ptr<AudioRegion>
RegionWarp::bake (std::shared_ptr<AudioRegion> region, string& err)
{
	if (!region || !region->has_live_warp ()) {
		err = "the region has no live warp";
		return std::shared_ptr<AudioRegion> ();
	}
	if (!region->playlist ()) {
		err = "the region is not on a track (no playlist)";
		return std::shared_ptr<AudioRegion> ();
	}
	vector<std::shared_ptr<AudioSource> > orig;
	if (!original_sources (region, orig, err)) {
		return std::shared_ptr<AudioRegion> ();
	}
	std::shared_ptr<WarpPlan const> plan = region->warp_plan ();
	if (!plan) {
		err = "no warp plan";
		return std::shared_ptr<AudioRegion> ();
	}
	const samplecnt_t out_len = std::max<samplecnt_t> (plan->src_len, region->start_sample () + region->length_samples ());
	SourceList        nsrcs;
	if (!render (region->session (), orig, *plan, out_len, nsrcs, err)) {
		return std::shared_ptr<AudioRegion> ();
	}
	bool               oor = false;
	vector<WarpAnchor> an  = region->effective_warp_anchors (oor);
	vector<PBD::ID>    ids;
	for (size_t c = 0; c < orig.size (); ++c) {
		ids.push_back (orig[c]->id ());
	}
	WarpMap m;
	m.set (an, ids);
	SourceList osl (orig.begin (), orig.end ());
	return replace_in_playlist (region, nsrcs, osl, m, _("bake region warp"), err, 0);
}

bool
RegionWarp::detect_transients (std::shared_ptr<AudioRegion> region,
                               vector<samplepos_t>&         out_offsets,
                               vector<float>&               out_strengths,
                               double                       sensitivity,
                               double                       min_interval_ms,
                               string&                      err)
{
	out_offsets.clear ();
	out_strengths.clear ();
	if (!region) {
		err = "no region";
		return false;
	}
	vector<std::shared_ptr<AudioSource> > orig;
	if (!original_sources (region, orig, err)) {
		return false;
	}
	const samplecnt_t rate = (samplecnt_t)llround (region->session ().sample_rate ());
	if (rate <= 0) {
		err = "invalid session sample rate";
		return false;
	}
	const samplepos_t reg_start = region->start_sample ();
	const samplecnt_t reg_len   = region->length_samples ();
	if (reg_len <= 0) {
		return true;
	}
	sensitivity     = std::max (0.0, std::min (1.0, sensitivity));
	min_interval_ms = std::max (5.0, std::min (2000.0, min_interval_ms));

	const uint32_t    nch      = orig.size ();
	const samplecnt_t hop      = 256;
	const samplecnt_t win      = 1024;
	const samplecnt_t min_gap  = (samplecnt_t)llround (min_interval_ms * (double)rate / 1000.0);
	vector<float>     chbuf (hop, 0.f);
	vector<float>     mono (hop, 0.f);

#ifdef HAVE_AUBIO4
	aubio_onset_t* onset = new_aubio_onset ("default", (uint_t)win, (uint_t)hop, (uint_t)rate);
	if (onset) {
		/* Map sensitivity [0..1] -> aubio threshold [0.85..0.05] (lower = more sensitive) */
		const smpl_t thresh = (smpl_t)(0.85 - 0.80 * sensitivity);
		aubio_onset_set_threshold (onset, thresh);
		aubio_onset_set_silence (onset, (smpl_t)(-50.0 - 20.0 * sensitivity));
		aubio_onset_set_minioi_ms (onset, (smpl_t)min_interval_ms);

		fvec_t* in_vec  = new_fvec ((uint_t)hop);
		fvec_t* out_vec = new_fvec (1);

		samplepos_t last_hit = -min_gap - 1;
		for (samplecnt_t off = 0; off < reg_len; off += hop) {
			const samplecnt_t n = std::min (hop, reg_len - off);
			std::fill (mono.begin (), mono.end (), 0.f);
			for (uint32_t c = 0; c < nch; ++c) {
				std::fill (chbuf.begin (), chbuf.end (), 0.f);
				const samplecnt_t got = orig[c]->read (&chbuf[0], reg_start + off, n);
				for (samplecnt_t i = 0; i < got; ++i) {
					mono[i] += chbuf[i];
				}
			}
			const float inv_ch = 1.f / (float)std::max<uint32_t> (1, nch);
			float       peak   = 0.f;
			for (samplecnt_t i = 0; i < hop; ++i) {
				const float v = mono[i] * inv_ch;
				in_vec->data[i] = v;
				const float av  = std::fabs (v);
				if (av > peak) {
					peak = av;
				}
			}
			aubio_onset_do (onset, in_vec, out_vec);
			if (out_vec->data[0] > 0.f) {
				const samplepos_t pos = std::max<samplepos_t> (0, std::min<samplepos_t> (reg_len - 1, (samplepos_t)aubio_onset_get_last (onset)));
				if (pos - last_hit >= min_gap) {
					out_offsets.push_back (pos);
					out_strengths.push_back (std::min (1.f, std::max (0.05f, peak)));
					last_hit = pos;
				}
			}
		}

		del_fvec (in_vec);
		del_fvec (out_vec);
		del_aubio_onset (onset);
	}
#endif

	/* Fallback / reinforcement when aubio is unavailable or found 0 onsets on sharp synthetic clicks */
	if (out_offsets.empty ()) {
		const size_t nframes = (size_t)((reg_len + hop - 1) / hop);
		vector<float> energy (nframes, 0.f);
		for (size_t f = 0; f < nframes; ++f) {
			const samplecnt_t off = (samplecnt_t)f * hop;
			const samplecnt_t n   = std::min (hop, reg_len - off);
			std::fill (mono.begin (), mono.end (), 0.f);
			for (uint32_t c = 0; c < nch; ++c) {
				std::fill (chbuf.begin (), chbuf.end (), 0.f);
				const samplecnt_t got = orig[c]->read (&chbuf[0], reg_start + off, n);
				for (samplecnt_t i = 0; i < got; ++i) {
					mono[i] += chbuf[i];
				}
			}
			const float inv_ch = 1.f / (float)std::max<uint32_t> (1, nch);
			double      sum2   = 0.0;
			for (samplecnt_t i = 0; i < n; ++i) {
				const double v = (double)mono[i] * inv_ch;
				sum2 += v * v;
			}
			energy[f] = (float)std::sqrt (sum2 / (double)std::max<samplecnt_t> (1, n));
		}
		vector<float> flux (nframes, 0.f);
		float         max_flux = 0.f;
		for (size_t f = 0; f < nframes; ++f) {
			const float prev = (f > 0) ? energy[f - 1] : 0.f;
			const float d    = std::max (0.f, energy[f] - prev);
			flux[f]          = d;
			if (d > max_flux) {
				max_flux = d;
			}
		}
		if (max_flux > 1e-4f) {
			const float thresh   = max_flux * (float)(0.45 - 0.35 * sensitivity);
			samplepos_t last_hit = -min_gap - 1;
			for (size_t f = 0; f < nframes; ++f) {
				const float prev = (f > 0) ? flux[f - 1] : 0.f;
				const float next = (f + 1 < nframes) ? flux[f + 1] : 0.f;
				if (flux[f] >= thresh && flux[f] >= prev && flux[f] >= next) {
					const samplepos_t pos = (samplepos_t)f * hop;
					if (pos - last_hit >= min_gap) {
						out_offsets.push_back (pos);
						out_strengths.push_back (std::min (1.f, flux[f] / max_flux));
						last_hit = pos;
					}
				}
			}
		}
	}
	return true;
}
