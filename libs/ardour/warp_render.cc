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

/* Hypnomix warp maps, phase B: the render core, the unit cache and the live reader
 * (see ardour/warp_render.h and hypnomix/WARP.md). */

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>

#ifdef __APPLE__
#include <pthread.h>
#include <sys/qos.h>
#endif

#include <rubberband/RubberBandStretcher.h>

#include "pbd/compose.h"
#include "pbd/error.h"

#include "temporal/tempo.h"

#include "ardour/audiosource.h"
#include "ardour/warp_render.h"

using namespace ARDOUR;
using std::string;
using std::vector;

namespace {

const samplepos_t far_left  = std::numeric_limits<samplepos_t>::min () / 4;
const samplepos_t far_right = std::numeric_limits<samplepos_t>::max () / 4;

struct Fnv {
	uint64_t h;
	Fnv () : h (1469598103934665603ULL) {}
	void bytes (void const* p, size_t n)
	{
		unsigned char const* c = (unsigned char const*)p;
		for (size_t i = 0; i < n; ++i) {
			h ^= c[i];
			h *= 1099511628211ULL;
		}
	}
	void i64 (int64_t v) { bytes (&v, sizeof (v)); }
	void str (string const& s)
	{
		bytes (s.data (), s.size ());
		i64 ((int64_t)s.size ());
	}
};

} // namespace

int
ARDOUR::warp_rubberband_options (WarpMode m, double formants)
{
	using RubberBand::RubberBandStretcher;
	/* Smooth is phase A's word exactly (its renders must not change) */
	int opt = RubberBandStretcher::OptionProcessOffline | RubberBandStretcher::OptionChannelsTogether;
#ifdef HAVE_RUBBERBAND_3_0_0
	opt |= RubberBandStretcher::OptionEngineFiner;
#endif
	switch (m) {
		case WarpSmooth:
			break;
		case WarpMixed:
		case WarpCrisp:
			opt |= RubberBandStretcher::OptionWindowShort;
			break;
		case WarpBeats:
			opt |= RubberBandStretcher::OptionWindowShort | RubberBandStretcher::OptionTransientsCrisp;
			break;
		case WarpTones:
			opt |= RubberBandStretcher::OptionWindowLong | RubberBandStretcher::OptionTransientsSmooth
			       | RubberBandStretcher::OptionPhaseLaminar | RubberBandStretcher::OptionPitchHighConsistency;
			break;
		case WarpTexture:
			opt |= RubberBandStretcher::OptionWindowLong | RubberBandStretcher::OptionTransientsSmooth
			       | RubberBandStretcher::OptionPhaseIndependent;
			break;
		case WarpComplex:
			opt |= RubberBandStretcher::OptionWindowStandard | RubberBandStretcher::OptionPitchHighQuality;
			break;
		case WarpComplexPro:
			opt |= RubberBandStretcher::OptionWindowStandard | RubberBandStretcher::OptionPitchHighQuality;
			if (formants > 0.0) {
				opt |= RubberBandStretcher::OptionFormantPreserved;
			}
			break;
		case WarpRepitch: /* not stretched: warp_render_unit resamples */
			break;
	}
	return opt;
}

/* ---- WarpPlan ------------------------------------------------------------ */

bool
WarpPlan::has_pitch () const
{
	return std::fabs (semitones) > 1e-6 || std::fabs (cents) > 1e-6;
}

double
WarpPlan::map (double x) const
{
	if (anchors.empty ()) {
		return x;
	}
	if (x <= anchors.front ().natural) {
		return x + (double)(anchors.front ().source - anchors.front ().natural);
	}
	if (x >= anchors.back ().natural) {
		return x + (double)(anchors.back ().source - anchors.back ().natural);
	}
	vector<WarpAnchor>::const_iterator i = std::upper_bound (anchors.begin (), anchors.end (), (samplepos_t)std::floor (x),
	                                                         [] (samplepos_t v, WarpAnchor const& a) { return v < a.natural; });
	if (i == anchors.begin ()) {
		i = anchors.begin () + 1;
	}
	WarpAnchor const& b = *i;
	WarpAnchor const& a = *(i - 1);
	return a.source + (x - a.natural) * (double)(b.source - a.source) / (double)(b.natural - a.natural);
}

double
WarpPlan::inverse_map (double s) const
{
	if (anchors.empty ()) {
		return s;
	}
	if (s <= anchors.front ().source) {
		return s + (double)(anchors.front ().natural - anchors.front ().source);
	}
	if (s >= anchors.back ().source) {
		return s + (double)(anchors.back ().natural - anchors.back ().source);
	}
	vector<WarpAnchor>::const_iterator i = std::upper_bound (anchors.begin (), anchors.end (), (samplepos_t)std::floor (s),
	                                                         [] (samplepos_t v, WarpAnchor const& a) { return v < a.source; });
	if (i == anchors.begin ()) {
		i = anchors.begin () + 1;
	}
	WarpAnchor const& b = *i;
	WarpAnchor const& a = *(i - 1);
	return a.natural + (s - a.source) * (double)(b.natural - a.natural) / (double)(b.source - a.source);
}

samplecnt_t
WarpPlan::stretched_samples () const
{
	samplecnt_t n = 0;
	for (vector<WarpUnit>::const_iterator u = units.begin (); u != units.end (); ++u) {
		n += u->x1 - u->x0;
	}
	return n;
}

void
WarpPlan::speed_range (double& lo, double& hi) const
{
	lo = hi = 1.0;
	bool first = true;
	for (size_t i = 0; i + 1 < anchors.size (); ++i) {
		const samplecnt_t dn = anchors[i + 1].natural - anchors[i].natural;
		const samplecnt_t ds = anchors[i + 1].source - anchors[i].source;
		if (dn <= 0 || dn == ds) {
			continue;
		}
		const double sp = (double)ds / (double)dn;
		if (first) {
			lo = hi = sp;
			first = false;
		} else {
			lo = std::min (lo, sp);
			hi = std::max (hi, sp);
		}
	}
}

std::shared_ptr<WarpPlan>
WarpPlan::build (vector<WarpAnchor> const& in, vector<string> const& source_ids, samplecnt_t src_len, samplecnt_t rate, uint32_t nch, WarpMode mode,
                 samplecnt_t unit_max, std::function<double (samplepos_t)> const& energy,
                 double semitones, double cents, double formants,
                 string const& preserve, double transient_envelope, string const& transient_loop)
{
	std::shared_ptr<WarpPlan> p (new WarpPlan);
	p->source_ids         = source_ids;
	p->src_len            = src_len;
	p->rate               = rate;
	p->nch                = nch;
	p->mode               = mode;
	p->semitones          = semitones;
	p->cents              = cents;
	p->formants           = formants;
	p->preserve           = preserve.empty () ? "transients" : preserve;
	p->transient_envelope = transient_envelope;
	p->transient_loop     = transient_loop.empty () ? "off" : transient_loop;

	const bool pitched = p->has_pitch ();
	vector<WarpAnchor> eff_in = in;
	if (eff_in.empty ()) {
		if (!pitched || src_len <= 1) {
			WarpPiece c = { far_left, far_right, WarpPiece::Copy, 0, 0 };
			p->pieces.push_back (c);
			return p;
		}
		/* Pitch-shifted clip with no time-warp anchors: synthesize an identity span across the source */
		eff_in.push_back (WarpAnchor (0, 0));
		eff_in.push_back (WarpAnchor (src_len, src_len));
	}

	/* clusters of consecutive stretched (or pitch-shifted) segments: [a, b] anchor indices */
	auto clusters_of = [pitched] (vector<WarpAnchor> const& an) {
		vector<std::pair<size_t, size_t> > cl;
		for (size_t i = 0; i + 1 < an.size (); ++i) {
			const bool unity = (!pitched) && ((an[i + 1].natural - an[i].natural) == (an[i + 1].source - an[i].source));
			if (unity) {
				continue;
			}
			if (!cl.empty () && cl.back ().second == i) {
				cl.back ().second = i + 1;
			} else {
				cl.push_back (std::make_pair (i, i + 1));
			}
		}
		return cl;
	};

	/* long clusters: add interpolated anchors (every second) inside long segments so the
	 * cluster can be cut into units; the mapping moves by at most half a sample */
	vector<WarpAnchor> an = eff_in;
	{
		vector<std::pair<size_t, size_t> > cl = clusters_of (an);
		vector<bool>                       longseg (an.size (), false);
		for (size_t c = 0; c < cl.size (); ++c) {
			if (an[cl[c].second].natural - an[cl[c].first].natural > unit_max) {
				for (size_t k = cl[c].first; k < cl[c].second; ++k) {
					longseg[k] = true;
				}
			}
		}
		vector<WarpAnchor> out;
		for (size_t i = 0; i < an.size (); ++i) {
			out.push_back (an[i]);
			if (i + 1 < an.size () && longseg[i]) {
				const samplecnt_t dn   = an[i + 1].natural - an[i].natural;
				const double      sp   = (double)(an[i + 1].source - an[i].source) / (double)dn;
				const samplecnt_t step = rate;
				for (samplecnt_t d = step; d + step / 2 < dn; d += step) {
					WarpAnchor x (an[i].natural + d, an[i].source + (samplepos_t)llround (d * sp));
					if (x.source > out.back ().source && x.natural > out.back ().natural) {
						out.push_back (x);
					}
				}
			}
		}
		an.swap (out);
	}
	p->anchors = an;

	const samplecnt_t xf_copy = std::max<samplecnt_t> (2, rate / 250); /* 4 ms = RegionWarp::crossfade_length */
	vector<std::pair<size_t, size_t> > cl = clusters_of (an);

	auto add_copy = [&] (samplepos_t x0, samplepos_t x1, samplepos_t off) {
		if (x1 <= x0) {
			return;
		}
		if (!p->pieces.empty () && p->pieces.back ().kind == WarpPiece::Copy && p->pieces.back ().off == off && p->pieces.back ().x1 == x0) {
			p->pieces.back ().x1 = x1;
			return;
		}
		WarpPiece c = { x0, x1, WarpPiece::Copy, off, 0 };
		p->pieces.push_back (c);
	};

	auto unit_key = [&] (WarpUnit const& u) {
		Fnv f;
		f.i64 (HX_WARP_RENDERER_VERSION);
		f.i64 ((int64_t)mode);
		f.i64 (rate);
		f.i64 (nch);
		f.i64 (src_len);
		f.i64 ((int64_t)llround (p->semitones * 1000.0));
		f.i64 ((int64_t)llround (p->cents * 1000.0));
		f.i64 ((int64_t)llround (p->formants * 1000.0));
		f.str (p->preserve);
		f.i64 ((int64_t)llround (p->transient_envelope * 1000.0));
		f.str (p->transient_loop);
		for (size_t i = 0; i < source_ids.size (); ++i) {
			f.str (source_ids[i]);
		}
		const samplepos_t base = an[u.ra].natural;
		for (size_t k = u.ra; k <= u.rb; ++k) {
			f.i64 (an[k].natural - base);
			f.i64 (an[k].source);
		}
		f.i64 (u.x0 - base);
		f.i64 (u.x1 - base);
		f.i64 (u.w0 - base);
		f.i64 (u.w1 - base);
		f.i64 (u.copy_head ? 1 : 0);
		f.i64 (u.copy_tail ? 1 : 0);
		return f.h;
	};

	samplepos_t pos = far_left;
	samplepos_t off = an.front ().source - an.front ().natural;
	size_t      seg = 0; /* next anchor segment not yet placed */

	for (size_t c = 0; c < cl.size (); ++c) {
		const size_t a = cl[c].first;
		const size_t b = cl[c].second;
		/* copies up to the cluster */
		for (; seg < a; ++seg) {
			add_copy (pos, an[seg + 1].natural, off);
			pos = an[seg + 1].natural;
			off = an[seg + 1].source - an[seg + 1].natural;
		}
		if (pos < an[a].natural) {
			add_copy (pos, an[a].natural, an[a].source - an[a].natural);
			pos = an[a].natural;
		}

		vector<size_t> bounds;
		bounds.push_back (a);
		if (an[b].natural - an[a].natural > unit_max) {
			const samplecnt_t lo = 2 * rate, hi = 8 * rate;
			size_t            cur = a;
			while (an[b].natural - an[cur].natural > hi) {
				size_t best  = 0;
				double beste = std::numeric_limits<double>::max ();
				for (size_t k = cur + 1; k < b; ++k) {
					const samplecnt_t d = an[k].natural - an[cur].natural;
					if (d < lo) {
						continue;
					}
					if (d > hi || an[b].natural - an[k].natural < rate) {
						break;
					}
					double e = energy ? energy (an[k].source) : (double)std::abs (d - 6 * rate);
					if (e < 0) {
						e = (double)std::abs (d - 6 * rate);
					}
					if (e < beste) {
						beste = e;
						best  = k;
					}
				}
				if (!best) {
					for (size_t k = cur + 1; k < b; ++k) {
						if (an[k].natural - an[cur].natural >= lo) {
							best = k;
							break;
						}
					}
				}
				if (!best || an[b].natural - an[best].natural < rate) {
					break;
				}
				bounds.push_back (best);
				cur = best;
			}
		}
		bounds.push_back (b);

		/* join half-lengths at the internal cuts: 2 ms where the original is quiet (or Crisp), else 10 ms */
		vector<samplecnt_t> half (bounds.size (), 0);
		for (size_t j = 1; j + 1 < bounds.size (); ++j) {
			bool quiet = mode == WarpCrisp;
			if (!quiet && energy) {
				const double e = energy (an[bounds[j]].source);
				quiet          = e >= 0 && e < 0.00316; /* -50 dBFS */
			}
			half[j] = quiet ? std::max<samplecnt_t> (1, rate / 500) : std::max<samplecnt_t> (1, rate / 100);
		}

		const size_t first_unit = p->units.size ();
		for (size_t j = 0; j + 1 < bounds.size (); ++j) {
			WarpUnit u;
			u.x0        = an[bounds[j]].natural;
			u.x1        = an[bounds[j + 1]].natural;
			u.copy_head = (j == 0);
			u.copy_tail = (j + 2 == bounds.size ());
			u.w0        = u.x0 - half[j];
			u.w1        = u.x1 + half[j + 1];
			u.ra        = u.copy_head ? bounds[j] : bounds[j] - 1;
			u.rb        = u.copy_tail ? bounds[j + 1] : bounds[j + 1] + 1;
			u.key       = unit_key (u);
			p->units.push_back (u);
		}
		for (size_t j = 0; j + 1 < bounds.size (); ++j) {
			WarpUnit const& u   = p->units[first_unit + j];
			WarpPiece       up  = { u.x0 + half[j], u.x1 - half[j + 1], WarpPiece::Unit, 0, first_unit + j };
			p->pieces.push_back (up);
			if (j + 2 < bounds.size ()) {
				WarpPiece xp = { u.x1 - half[j + 1], u.x1 + half[j + 1], WarpPiece::Xfade, 0, first_unit + j };
				p->pieces.push_back (xp);
			}
		}
		(void)xf_copy;
		pos = an[b].natural;
		off = an[b].source - an[b].natural;
		seg = b;
	}
	for (; seg + 1 < an.size (); ++seg) {
		add_copy (pos, an[seg + 1].natural, off);
		pos = an[seg + 1].natural;
		off = an[seg + 1].source - an[seg + 1].natural;
	}
	add_copy (pos, far_right, an.back ().source - an.back ().natural);
	return p;
}

/* ---- rendering ------------------------------------------------------------ */

WarpReadFn
ARDOUR::warp_source_reader (vector<std::shared_ptr<AudioSource> > const& srcs, samplecnt_t len)
{
	vector<std::weak_ptr<AudioSource> > w (srcs.begin (), srcs.end ());
	return [w, len] (uint32_t chan, Sample* dst, samplepos_t pos, samplecnt_t cnt) -> bool {
		std::fill (dst, dst + cnt, 0.f);
		if (chan >= w.size ()) {
			return false;
		}
		std::shared_ptr<AudioSource> src = w[chan].lock ();
		if (!src) {
			return false;
		}
		samplepos_t a = std::max<samplepos_t> (pos, 0);
		samplepos_t b = std::min<samplepos_t> (pos + cnt, len);
		if (b > a) {
			src->read (dst + (a - pos), a, b - a);
		}
		return true;
	};
}

WarpUnitData
ARDOUR::warp_render_unit (WarpReadFn const& read, WarpPlan const& plan, size_t ui, std::function<bool ()> const& cancelled, string& err)
{
	using RubberBand::RubberBandStretcher;

	WarpUnit const&           u    = plan.units[ui];
	vector<WarpAnchor> const& an   = plan.anchors;
	const uint32_t            nch  = plan.nch;
	const samplecnt_t         rate = plan.rate;
	const samplecnt_t         pad  = rate / 2; /* context on both sides, played at speed 1 */
	const samplepos_t         in0  = an[u.ra].source - pad;
	const samplepos_t         in1  = an[u.rb].source + pad;
	const samplepos_t         o0   = an[u.ra].natural - pad;
	const samplecnt_t         inl  = in1 - in0;
	const samplecnt_t         outl = (an[u.rb].natural + pad) - o0;

	const double pitch_scale = std::pow (2.0, (plan.semitones + plan.cents / 100.0) / 12.0);
	const bool   pitched     = plan.has_pitch ();

	if (plan.mode == WarpRepitch) {
		/* varispeed: output frame x plays the original at plan.map (x) scaled by pitch_scale,
		 * 4-point cubic (Catmull-Rom) interpolation. */
		const samplecnt_t want = u.w1 - u.w0;
		const double      base = an.empty () ? 0.0 : (double)an.front ().source;
		auto              src_at = [&] (double nat) -> double {
			return base + (plan.map (nat) - base) * pitch_scale;
		};
		const double      s0   = std::min (src_at ((double)u.w0), src_at ((double)u.w1));
		const double      s1   = std::max (src_at ((double)u.w0), src_at ((double)u.w1));
		const samplepos_t b0   = (samplepos_t)std::floor (s0) - 2;
		const samplecnt_t bl   = (samplepos_t)std::ceil (s1) + 3 - b0;
		std::shared_ptr<WarpUnitAudio> res (new WarpUnitAudio (nch, vector<float> (want, 0.f)));
		vector<float>                  src (bl);
		for (uint32_t ch = 0; ch < nch; ++ch) {
			if (cancelled && cancelled ()) {
				return WarpUnitData ();
			}
			if (!read (ch, &src[0], b0, bl)) {
				err = "the original audio is gone";
				return WarpUnitData ();
			}
			vector<float>& c = (*res)[ch];
			for (samplecnt_t i = 0; i < want; ++i) {
				const double      x  = src_at ((double)(u.w0 + i)) - (double)b0;
				const samplepos_t k  = (samplepos_t)std::floor (x);
				const float       t  = (float)(x - (double)k);
				if (k < 1 || k + 2 >= bl) {
					continue;
				}
				const float y0 = src[k - 1], y1 = src[k], y2 = src[k + 1], y3 = src[k + 2];
				c[i] = y1 + 0.5f * t * (y2 - y0 + t * (2.f * y0 - 5.f * y1 + 4.f * y2 - y3 + t * (3.f * (y1 - y2) + y3 - y0)));
			}
		}
		return res;
	}

	RubberBandStretcher rbs (rate, nch, warp_rubberband_options (plan.mode, plan.formants), (double)outl / (double)inl, pitch_scale);
	rbs.setPitchScale (pitch_scale);
	rbs.setExpectedInputDuration (inl);

	const samplecnt_t      bs = 4096;
	vector<vector<float> > ibuf (nch, vector<float> (bs));
	vector<float*>         ip (nch);
	for (uint32_t ch = 0; ch < nch; ++ch) {
		ip[ch] = &ibuf[ch][0];
	}

	for (samplepos_t p = 0; p < inl; p += bs) {
		if (cancelled && cancelled ()) {
			return WarpUnitData ();
		}
		const samplecnt_t n = std::min (bs, inl - p);
		for (uint32_t ch = 0; ch < nch; ++ch) {
			if (!read (ch, ip[ch], in0 + p, n)) {
				err = "the original audio is gone";
				return WarpUnitData ();
			}
		}
		rbs.study (&ip[0], n, p + n >= inl);
	}

	std::map<size_t, size_t> kf;
	for (size_t k = u.ra; k <= u.rb; ++k) {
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
		if (cancelled && cancelled ()) {
			return WarpUnitData ();
		}
		const samplecnt_t n = std::min (bs, inl - p);
		for (uint32_t ch = 0; ch < nch; ++ch) {
			read (ch, ip[ch], in0 + p, n);
		}
		rbs.process (&ip[0], n, p + n >= inl);
		drain ();
	}
	/* drain until RubberBand says it is finished (-1): a premature 0 would drop the tail */
	for (int guard = 0; guard < 20000; ++guard) {
		const int av = rbs.available ();
		if (av < 0) {
			break;
		}
		if (av == 0) {
			std::this_thread::sleep_for (std::chrono::microseconds (500));
			continue;
		}
		drain ();
	}

	const samplecnt_t want = u.w1 - u.w0;
	const samplecnt_t at   = u.w0 - o0; /* = pad for a phase A cluster */
	std::shared_ptr<WarpUnitAudio> res (new WarpUnitAudio (nch, vector<float> (want, 0.f)));
	WarpUnitAudio&                 c = *res;
	for (uint32_t ch = 0; ch < nch; ++ch) {
		const samplecnt_t have = (samplecnt_t)out[ch].size ();
		if (have < at + want / 2) {
			err = string_compose ("RubberBand returned %1 of %2 samples", have, outl);
			return WarpUnitData ();
		}
		for (samplecnt_t i = 0; i < want && at + i < have; ++i) {
			c[ch][i] = out[ch][at + i];
		}
	}

	/* crossfade into / out of the speed-1 copies on both sides, inside the stretched span
	 * (phase A's joins, unchanged; skipped when pitch-shifted because copies are unpitched) */
	const samplecnt_t xf = std::min<samplecnt_t> (std::max<samplecnt_t> (2, rate / 250), (u.x1 - u.x0) / 4);
	if (!pitched && xf > 1 && (u.copy_head || u.copy_tail)) {
		vector<float> tmp (xf);
		for (uint32_t ch = 0; ch < nch; ++ch) {
			if (u.copy_head) {
				const samplepos_t xa = an[u.ra].natural, offa = an[u.ra].source - an[u.ra].natural;
				const samplecnt_t h  = u.x0 - u.w0;
				read (ch, &tmp[0], xa + offa, xf);
				for (samplecnt_t i = 0; i < xf; ++i) {
					const float g  = (float)i / (float)xf;
					c[ch][h + i] = tmp[i] * (1.f - g) + c[ch][h + i] * g;
				}
			}
			if (u.copy_tail) {
				const samplepos_t xb = an[u.rb].natural, offb = an[u.rb].source - an[u.rb].natural;
				const samplecnt_t e  = u.x1 - u.w0;
				read (ch, &tmp[0], xb - xf + offb, xf);
				for (samplecnt_t i = 0; i < xf; ++i) {
					const float g = (float)(i + 1) / (float)xf;
					float&      s = c[ch][e - xf + i];
					s             = s * (1.f - g) + tmp[i] * g;
				}
			}
		}
	}
	return res;
}

void
ARDOUR::warp_fill (WarpPlan const& plan, WarpPiece const& p, WarpReadFn const& read, uint32_t chan, Sample* dst, samplepos_t n, samplecnt_t cnt, WarpUnitAudio const* ua, WarpUnitAudio const* ub)
{
	switch (p.kind) {
		case WarpPiece::Copy:
			read (chan, dst, n + p.off, cnt);
			return;
		case WarpPiece::Unit: {
			WarpUnit const& u = plan.units[p.unit];
			if (!ua || chan >= ua->size ()) {
				std::fill (dst, dst + cnt, 0.f);
				return;
			}
			vector<float> const& v = (*ua)[chan];
			for (samplecnt_t i = 0; i < cnt; ++i) {
				const samplepos_t k = n + i - u.w0;
				dst[i]              = (k >= 0 && k < (samplepos_t)v.size ()) ? v[k] : 0.f;
			}
			return;
		}
		case WarpPiece::Xfade: {
			WarpUnit const& u0 = plan.units[p.unit];
			WarpUnit const& u1 = plan.units[p.unit + 1];
			const double    len = (double)(p.x1 - p.x0);
			for (samplecnt_t i = 0; i < cnt; ++i) {
				const samplepos_t x = n + i;
				float             a = 0.f, b = 0.f;
				if (ua && chan < ua->size ()) {
					const samplepos_t k = x - u0.w0;
					if (k >= 0 && k < (samplepos_t)(*ua)[chan].size ()) {
						a = (*ua)[chan][k];
					}
				}
				if (ub && chan < ub->size ()) {
					const samplepos_t k = x - u1.w0;
					if (k >= 0 && k < (samplepos_t)(*ub)[chan].size ()) {
						b = (*ub)[chan][k];
					}
				}
				const float g = (float)(((double)(x - p.x0) + 0.5) / len);
				dst[i]        = a * (1.f - g) + b * g;
			}
			return;
		}
	}
}

/* ---- tempo ------------------------------------------------------------------ */

namespace {

double
beats_double (Temporal::Beats const& b)
{
	return (double)b.to_ticks () / (double)Temporal::Beats::PPQN;
}

Temporal::TempoPoint const*
tempo_point_at_sc (Temporal::TempoMap const& tm, double sc)
{
	Temporal::TempoPoint const* tp = 0;
	for (auto i = tm.tempos ().begin (); i != tm.tempos ().end (); ++i) {
		if (!tp || (double)i->sclock () <= sc) {
			tp = &*i;
		} else {
			break;
		}
	}
	return tp;
}

Temporal::TempoPoint const*
tempo_point_at_q (Temporal::TempoMap const& tm, double q)
{
	Temporal::TempoPoint const* tp = 0;
	for (auto i = tm.tempos ().begin (); i != tm.tempos ().end (); ++i) {
		if (!tp || beats_double (i->beats ()) <= q) {
			tp = &*i;
		} else {
			break;
		}
	}
	return tp;
}

} // namespace

double
ARDOUR::warp_quarters_at (Temporal::TempoMap const& tm, double t, samplecnt_t rate)
{
	const double                scps = (double)Temporal::superclock_ticks_per_second ();
	const double                sc   = t * scps / (double)rate;
	Temporal::TempoPoint const* tp   = tempo_point_at_sc (tm, sc);
	if (tp && !tp->actually_ramped ()) {
		return beats_double (tp->beats ()) + (sc - (double)tp->sclock ()) / (double)tp->superclocks_per_quarter_note ();
	}
	return beats_double (tm.quarters_at_superclock ((Temporal::superclock_t)llround (std::max (0.0, sc))));
}

double
ARDOUR::warp_sample_at (Temporal::TempoMap const& tm, double q, samplecnt_t rate)
{
	const double                scps = (double)Temporal::superclock_ticks_per_second ();
	Temporal::TempoPoint const* tp   = tempo_point_at_q (tm, q);
	double                      sc;
	if (tp && !tp->actually_ramped ()) {
		sc = (double)tp->sclock () + (q - beats_double (tp->beats ())) * (double)tp->superclocks_per_quarter_note ();
	} else {
		sc = (double)tm.superclock_at (Temporal::Beats::from_double (std::max (0.0, q)));
	}
	return sc * (double)rate / scps;
}

bool
ARDOUR::warp_tempo_constant (Temporal::TempoMap const& tm, samplepos_t a, samplepos_t b, samplecnt_t rate)
{
	const double                scps = (double)Temporal::superclock_ticks_per_second ();
	const double                sa = (double)a * scps / (double)rate, sb = (double)b * scps / (double)rate;
	Temporal::TempoPoint const* tp = tempo_point_at_sc (tm, sa);
	if (!tp || tp->actually_ramped ()) {
		return false;
	}
	for (auto i = tm.tempos ().begin (); i != tm.tempos ().end (); ++i) {
		if ((double)i->sclock () > sa && (double)i->sclock () <= sb) {
			if (i->superclocks_per_quarter_note () != tp->superclocks_per_quarter_note () || i->actually_ramped ()) {
				return false;
			}
		}
	}
	return true;
}

uint64_t
ARDOUR::warp_tempo_signature (Temporal::TempoMap const& tm)
{
	Fnv f;
	for (auto i = tm.tempos ().begin (); i != tm.tempos ().end (); ++i) {
		f.i64 (i->sclock ());
		f.i64 (i->superclocks_per_note_type ());
		f.i64 (i->end_superclocks_per_note_type ());
		f.i64 (i->note_type ());
		f.i64 (i->beats ().to_ticks ());
		f.i64 (i->actually_ramped () ? 1 : 0);
	}
	return f.h;
}

vector<WarpAnchor>
ARDOUR::warp_follow_anchors (WarpSpec const& spec, Temporal::TempoMap const& tm, samplepos_t P, samplepos_t S, samplecnt_t L, samplecnt_t rate, bool& oor)
{
	oor = false;
	const samplepos_t t0 = std::max<samplepos_t> (0, P - rate);
	const samplepos_t t1 = P + L + rate;
	const double      q0 = warp_quarters_at (tm, (double)t0, rate);
	const double      q1 = warp_quarters_at (tm, (double)t1, rate);

	struct Pt {
		double n, s;
	};
	vector<double> qs;
	for (double q = std::ceil (q0 * 4.0) / 4.0; q < q1; q += 0.25) {
		if (q > q0) {
			qs.push_back (q);
		}
	}
	for (size_t i = 0; i < spec.beats.size (); ++i) {
		const double q = spec.qref + spec.beats[i].beat;
		if (q > q0 && q < q1) {
			qs.push_back (q);
		}
	}
	std::sort (qs.begin (), qs.end ());
	qs.erase (std::unique (qs.begin (), qs.end ()), qs.end ());

	vector<Pt> pts;
	pts.push_back (Pt { (double)(S + (t0 - P)), spec.clip_source (q0 - spec.qref, rate) });
	for (size_t i = 0; i < qs.size (); ++i) {
		const double t = warp_sample_at (tm, qs[i], rate);
		pts.push_back (Pt { (double)S + (t - (double)P), spec.clip_source (qs[i] - spec.qref, rate) });
	}
	pts.push_back (Pt { (double)(S + (t1 - P)), spec.clip_source (q1 - spec.qref, rate) });

	/* merge collinear runs (within a quarter sample) */
	vector<Pt> m;
	m.push_back (pts[0]);
	size_t i = 0;
	while (i + 1 < pts.size ()) {
		size_t j = i + 1;
		while (j + 1 < pts.size ()) {
			Pt const& a  = pts[i];
			Pt const& b  = pts[j + 1];
			bool      ok = b.n > a.n;
			for (size_t k = i + 1; ok && k <= j; ++k) {
				const double ex = a.s + (pts[k].n - a.n) * (b.s - a.s) / (b.n - a.n);
				ok              = std::fabs (ex - pts[k].s) <= 0.25;
			}
			if (!ok) {
				break;
			}
			++j;
		}
		m.push_back (pts[j]);
		i = j;
	}

	/* integer anchors; spans played at speed 1 (within a sample) become exact copies */
	vector<WarpAnchor> an;
	vector<double>     d; /* source - natural, unrounded */
	for (size_t k = 0; k < m.size (); ++k) {
		an.push_back (WarpAnchor ((samplepos_t)llround (m[k].n), (samplepos_t)llround (m[k].s)));
		d.push_back (m[k].s - m[k].n);
	}
	vector<bool> copyseg (an.size (), false);
	for (size_t k = 0; k + 1 < an.size (); ++k) {
		const double dn = m[k + 1].n - m[k].n;
		const double ds = m[k + 1].s - m[k].s;
		copyseg[k]      = std::fabs (ds - dn) <= 1.0;
	}
	for (size_t k = 0; k + 1 < an.size ();) {
		if (!copyseg[k]) {
			++k;
			continue;
		}
		size_t e   = k;
		double sum = 0;
		while (e + 1 < an.size () && copyseg[e]) {
			++e;
		}
		for (size_t q = k; q <= e; ++q) {
			sum += d[q];
		}
		const samplepos_t off = (samplepos_t)llround (sum / (double)(e - k + 1));
		for (size_t q = k; q <= e; ++q) {
			an[q].source = an[q].natural + off;
		}
		k = e;
	}
	/* clamp speeds to 0.25 .. 4, keep both coordinates strictly increasing */
	vector<WarpAnchor> out;
	for (size_t k = 0; k < an.size (); ++k) {
		if (out.empty ()) {
			out.push_back (an[k]);
			continue;
		}
		WarpAnchor        x  = an[k];
		const samplecnt_t dn = x.natural - out.back ().natural;
		if (dn <= 0) {
			continue;
		}
		samplecnt_t ds = x.source - out.back ().source;
		if (ds < (dn + 3) / 4 || ds > dn * 4) {
			oor = true;
			ds  = std::max<samplecnt_t> ((dn + 3) / 4, std::min<samplecnt_t> (ds, dn * 4));
			x.source = out.back ().source + ds;
		}
		if (ds <= 0) {
			continue;
		}
		out.push_back (x);
	}
	return out;
}

/* ---- WarpCache ---------------------------------------------------------------- */

WarpCache&
WarpCache::instance ()
{
	static WarpCache c;
	return c;
}

WarpCache::WarpCache ()
	: _quit (false)
	, _bytes (0)
	, _budget ((size_t)256 << 20)
	, _prefetch_seconds (10.0)
{
	reset_stats ();
}

WarpCache::~WarpCache ()
{
	clear ();
}

void
WarpCache::reset_stats ()
{
	std::lock_guard<std::mutex> lm (_lock);
	Stats z = {};
	_stats  = z;
}

WarpCache::Stats
WarpCache::stats () const
{
	std::lock_guard<std::mutex> lm (_lock);
	Stats                       s = _stats;
	s.bytes                       = _bytes;
	s.budget                      = _budget;
	s.units                       = _entries.size ();
	s.queued                      = _queue.size ();
	s.in_flight                   = _in_flight.size ();
	return s;
}

void
WarpCache::set_budget_mb (uint32_t mb)
{
	std::lock_guard<std::mutex> lm (_lock);
	_budget = (size_t)std::max<uint32_t> (mb, 8) << 20;
	while (_bytes > _budget && !_lru.empty ()) {
		const uint64_t k = _lru.back ();
		_lru.pop_back ();
		std::map<uint64_t, Entry>::iterator e = _entries.find (k);
		if (e != _entries.end ()) {
			_bytes -= e->second.bytes;
			_entries.erase (e);
			++_stats.evictions;
		}
	}
}

size_t
WarpCache::budget_mb () const
{
	std::lock_guard<std::mutex> lm (_lock);
	return _budget >> 20;
}

bool
WarpCache::cached (uint64_t key) const
{
	std::lock_guard<std::mutex> lm (_lock);
	return _entries.find (key) != _entries.end ();
}

void
WarpCache::insert (uint64_t key, WarpUnitData const& d)
{
	/* _lock held */
	size_t b = 0;
	for (size_t c = 0; c < d->size (); ++c) {
		b += (*d)[c].size () * sizeof (float);
	}
	_lru.push_front (key);
	Entry e;
	e.data  = d;
	e.bytes = b;
	e.lru   = _lru.begin ();
	_entries[key] = e;
	_bytes += b;
	while (_bytes > _budget && _lru.size () > 1) {
		const uint64_t k = _lru.back ();
		_lru.pop_back ();
		std::map<uint64_t, Entry>::iterator x = _entries.find (k);
		if (x != _entries.end ()) {
			_bytes -= x->second.bytes;
			_entries.erase (x);
			++_stats.evictions;
		}
	}
}

WarpUnitData
WarpCache::run_render (uint64_t key, RenderFn const& render, bool prefetch, bool rolling, std::unique_lock<std::mutex>& lm)
{
	/* lm held, key not cached and not in flight */
	_in_flight.insert (key);
	lm.unlock ();
	string                                            err;
	const std::chrono::steady_clock::time_point       t0 = std::chrono::steady_clock::now ();
	std::atomic<bool> const*                          q  = &_quit;
	WarpUnitData                                      d  = render ([q] () { return q->load (); }, err);
	const double                                      ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now () - t0).count ();
	lm.lock ();
	_in_flight.erase (key);
	if (d) {
		insert (key, d);
		++_stats.renders;
		if (prefetch) {
			++_stats.prefetch_renders;
		} else {
			++_stats.inline_renders;
			if (rolling) {
				++_stats.inline_renders_rolling;
			}
		}
		_stats.render_seconds += ms / 1000.0;
		_stats.worst_render_ms = std::max (_stats.worst_render_ms, ms);
	} else if (_quit) {
		++_stats.cancelled;
	} else {
		++_stats.failures;
		PBD::error << string_compose ("warp: a stretched unit could not be rendered: %1", err) << endmsg;
	}
	_cond.notify_all ();
	return d;
}

WarpUnitData
WarpCache::get_or_render (uint64_t key, RenderFn const& render, bool rolling)
{
	std::unique_lock<std::mutex> lm (_lock);
	bool                         waited = false;
	for (;;) {
		std::map<uint64_t, Entry>::iterator e = _entries.find (key);
		if (e != _entries.end ()) {
			_lru.splice (_lru.begin (), _lru, e->second.lru);
			++_stats.hits;
			return e->second.data;
		}
		if (_in_flight.find (key) == _in_flight.end ()) {
			break;
		}
		if (!waited && rolling) {
			/* the disk thread waits for a prefetch that has not finished: as late as an inline render */
			++_stats.waits_rolling;
		}
		waited = true;
		_cond.wait (lm);
	}
	++_stats.misses;
	return run_render (key, render, false, rolling, lm);
}

void
WarpCache::prefetch (uint64_t key, RenderFn const& render, double priority)
{
	std::lock_guard<std::mutex> lm (_lock);
	if (_quit || _entries.find (key) != _entries.end () || _in_flight.find (key) != _in_flight.end ()) {
		return;
	}
	for (std::deque<Job>::iterator j = _queue.begin (); j != _queue.end (); ++j) {
		if (j->key == key) {
			j->priority = std::min (j->priority, priority);
			return;
		}
	}
	Job j;
	j.key      = key;
	j.render   = render;
	j.priority = priority;
	_queue.push_back (j);
	if (_threads.empty ()) {
		for (int i = 0; i < 2; ++i) {
			_threads.push_back (std::thread (&WarpCache::worker, this));
		}
	}
	_work.notify_one ();
}

void
WarpCache::worker ()
{
#ifdef __APPLE__
	/* below the audio threads (real-time) and the GUI, but not UTILITY: on a busy machine
	 * UTILITY work is parked on the efficiency cores and the prefetch falls behind playback */
	pthread_set_qos_class_self_np (QOS_CLASS_DEFAULT, 0);
#endif
	std::unique_lock<std::mutex> lm (_lock);
	while (!_quit) {
		if (_queue.empty ()) {
			_work.wait (lm);
			continue;
		}
		std::deque<Job>::iterator best = _queue.begin ();
		for (std::deque<Job>::iterator j = _queue.begin (); j != _queue.end (); ++j) {
			if (j->priority < best->priority) {
				best = j;
			}
		}
		Job job = *best;
		_queue.erase (best);
		if (_entries.find (job.key) != _entries.end () || _in_flight.find (job.key) != _in_flight.end ()) {
			continue;
		}
		run_render (job.key, job.render, true, false, lm);
	}
}

void
WarpCache::clear ()
{
	std::vector<std::thread> th;
	{
		std::unique_lock<std::mutex> lm (_lock);
		_quit = true;
		_queue.clear ();
		_work.notify_all ();
		th.swap (_threads);
	}
	for (size_t i = 0; i < th.size (); ++i) {
		if (th[i].joinable ()) {
			th[i].join ();
		}
	}
	std::unique_lock<std::mutex> lm (_lock);
	while (!_in_flight.empty ()) {
		_cond.wait_for (lm, std::chrono::milliseconds (50));
	}
	_entries.clear ();
	_lru.clear ();
	_bytes = 0;
	_quit  = false;
}

bool
WarpCache::wait_idle (int ms)
{
	const std::chrono::steady_clock::time_point end = std::chrono::steady_clock::now () + std::chrono::milliseconds (ms);
	std::unique_lock<std::mutex>                lm (_lock);
	while (!_queue.empty () || !_in_flight.empty ()) {
		if (_cond.wait_until (lm, end) == std::cv_status::timeout) {
			return _queue.empty () && _in_flight.empty ();
		}
	}
	return true;
}

/* ---- WarpReader ------------------------------------------------------------------ */

WarpReader::WarpReader (vector<std::shared_ptr<AudioSource> > const& srcs)
{
	samplecnt_t len = srcs.empty () ? 0 : srcs.front ()->length ().samples ();
	for (size_t c = 1; c < srcs.size (); ++c) {
		len = std::min<samplecnt_t> (len, srcs[c]->length ().samples ());
	}
	_read = warp_source_reader (srcs, len);
}

void
WarpReader::set_plan (std::shared_ptr<WarpPlan const> p)
{
	std::atomic_store (&_plan, p);
}

WarpCache::RenderFn
WarpReader::render_fn (std::shared_ptr<WarpPlan const> const& p, size_t u) const
{
	WarpReadFn rd = _read;
	return [rd, p, u] (std::function<bool ()> const& cancelled, string& err) -> WarpUnitData {
		return warp_render_unit (rd, *p, u, cancelled, err);
	};
}

WarpUnitData
WarpReader::unit_data (std::shared_ptr<WarpPlan const> const& p, size_t u, bool rolling) const
{
	return WarpCache::instance ().get_or_render (p->units[u].key, render_fn (p, u), rolling);
}

samplecnt_t
WarpReader::read (std::shared_ptr<WarpPlan const> const& p, Sample* buf, uint32_t chan, samplepos_t n, samplecnt_t cnt, bool rolling) const
{
	if (!p || p->pieces.empty ()) {
		_read (chan, buf, n, cnt);
		return cnt;
	}
	vector<WarpPiece>::const_iterator i = std::upper_bound (p->pieces.begin (), p->pieces.end (), n,
	                                                        [] (samplepos_t v, WarpPiece const& x) { return v < x.x1; });
	samplepos_t x = n;
	const samplepos_t end = n + cnt;
	for (; i != p->pieces.end () && x < end; ++i) {
		if (i->x1 <= x) {
			continue;
		}
		const samplepos_t a = std::max (x, i->x0);
		const samplepos_t b = std::min (end, i->x1);
		if (a > x) {
			std::fill (buf + (x - n), buf + (a - n), 0.f);
		}
		if (b <= a) {
			continue;
		}
		WarpUnitData ua, ub;
		if (i->kind != WarpPiece::Copy) {
			ua = unit_data (p, i->unit, rolling);
		}
		if (i->kind == WarpPiece::Xfade) {
			ub = unit_data (p, i->unit + 1, rolling);
		}
		warp_fill (*p, *i, _read, chan, buf + (a - n), a, b - a, ua.get (), ub.get ());
		x = b;
	}
	if (x < end) {
		std::fill (buf + (x - n), buf + cnt, 0.f);
	}
	return cnt;
}

void
WarpReader::prefetch (std::shared_ptr<WarpPlan const> const& p, samplepos_t near_pos, samplecnt_t behind, samplecnt_t ahead) const
{
	if (!p) {
		return;
	}
	WarpCache& c = WarpCache::instance ();
	for (size_t u = 0; u < p->units.size (); ++u) {
		WarpUnit const& wu = p->units[u];
		if (ahead >= 0 && (wu.w1 <= near_pos - behind || wu.w0 >= near_pos + ahead)) {
			continue;
		}
		const double dist = wu.w1 <= near_pos ? (double)(near_pos - wu.w1) * 2.0 : std::max (0.0, (double)(wu.w0 - near_pos));
		c.prefetch (wu.key, render_fn (p, u), dist);
	}
}

size_t
WarpReader::cached_units (std::shared_ptr<WarpPlan const> const& p) const
{
	size_t n = 0;
	if (p) {
		for (size_t u = 0; u < p->units.size (); ++u) {
			if (WarpCache::instance ().cached (p->units[u].key)) {
				++n;
			}
		}
	}
	return n;
}

bool
WarpReader::render_all (std::shared_ptr<WarpPlan const> const& p, string& err) const
{
	if (!p) {
		return true;
	}
	for (size_t u = 0; u < p->units.size (); ++u) {
		if (!unit_data (p, u, false)) {
			err = "a stretched unit could not be rendered";
			return false;
		}
	}
	return true;
}
