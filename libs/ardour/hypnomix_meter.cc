/*
 * Copyright (C) 2026 hypnomix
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
#include <cmath>

#include "ardour/hypnomix_meter.h"

using namespace ARDOUR::DSP;

static const double splits[7] = { 60, 120, 250, 500, 2000, 4000, 8000 };

void
HypnomixMeter::BQ::set (double a1_, double a2_, double b0_, double b1_, double b2_)
{
	a1 = a1_; a2 = a2_; b0 = b0_; b1 = b1_; b2 = b2_;
	clear ();
}

void
HypnomixMeter::BQ::flush ()
{
	/* no denormals in the state: silence after a signal decays into them */
	if (std::fabs (x1) < 1e-30) x1 = 0;
	if (std::fabs (x2) < 1e-30) x2 = 0;
	if (std::fabs (y1) < 1e-30) y1 = 0;
	if (std::fabs (y2) < 1e-30) y2 = 0;
}

void
HypnomixMeter::XO::set (double f, double sr)
{
	/* the REAPER probe's xo_set (and Max's cross~): 3rd-order Butterworth */
	const double w  = tan (M_PI * std::min (f, sr * 0.45) / sr);
	const double p  = (w - 1) / (w + 1);
	const double g  = w / (1 + w);
	const double K  = w;
	const double a0 = 1 + K + K * K;
	const double a1 = 2 * (K * K - 1) / a0;
	const double a2 = (1 - K + K * K) / a0;
	const double lb = K * K / a0;
	op.set (p, 0, g, g, 0);
	lo.set (a1, a2, lb, 2 * lb, lb);
	hi.set (a1, a2, 1 / a0, -2 / a0, 1 / a0);
}

HypnomixMeter::HypnomixMeter (double sr)
	: _sr (sr)
{
	/* BS.1770 K-weighting at this rate (the same coefficients as the Live and REAPER probes) */
	double K  = tan (M_PI * 1681.974450955533 / sr);
	double Q  = 0.7071752369554196;
	double Vh = pow (10, 3.999843853973347 / 20);
	double Vb = pow (Vh, 0.4996667741545416);
	double a0 = 1 + K / Q + K * K;
	for (int c = 0; c < 2; ++c) {
		_k1[c].set (2 * (K * K - 1) / a0, (1 - K / Q + K * K) / a0,
		            (Vh + Vb * K / Q + K * K) / a0, 2 * (K * K - Vh) / a0, (Vh - Vb * K / Q + K * K) / a0);
	}
	K  = tan (M_PI * 38.13547087602444 / sr);
	Q  = 0.5003270373238773;
	a0 = 1 + K / Q + K * K;
	for (int c = 0; c < 2; ++c) {
		_k2[c].set (2 * (K * K - 1) / a0, (1 - K / Q + K * K) / a0, 1, -2, 1);
		_low[c].set (120, sr);
	}
	for (int s = 0; s < 7; ++s) {
		_band[s].set (splits[s], sr);
	}
	const double D[3] = { 2.25, 2.5, 2.75 };
	for (int c = 0; c < 2; ++c) {
		for (int k = 0; k < 3; ++k) {
			const double ta1 = -2 * (D[k] - 2) / (D[k] + 1);
			const double ta2 = (D[k] - 1) * (D[k] - 2) / ((D[k] + 1) * (D[k] + 2));
			_th[c][k].set (ta1, ta2, ta2, ta1, 1);
		}
	}
	reset ();
}

void
HypnomixMeter::reset ()
{
	for (int c = 0; c < 2; ++c) {
		_k1[c].clear (); _k2[c].clear (); _low[c].clear ();
		for (int k = 0; k < 3; ++k) { _th[c][k].clear (); }
	}
	for (int s = 0; s < 7; ++s) { _band[s].clear (); }
	std::fill (_acc, _acc + 20, 0.0);
	std::fill (_val, _val + N_VALUES, 0.f);
	_pk[0] = _pk[1] = _tp = 0;
	_fill = 0;
}

void
HypnomixMeter::process (float const* L, float const* R, uint32_t n)
{
	/* In chunks, and stage by stage over each chunk: the band chain is serial within one sample (each split takes
	 * the previous split's high), so running it split by split over the chunk lets the CPU overlap samples */
	const uint32_t CH = 256;
	double         m2[CH];
	double         a[20];
	std::copy (_acc, _acc + 20, a);
	double pk0 = _pk[0], pk1 = _pk[1], tp = _tp;

	for (uint32_t off = 0; off < n; off += CH) {
		const uint32_t nn = std::min (CH, n - off);
		float const*   l_ = L + off;
		float const*   r_ = R + off;

		for (uint32_t i = 0; i < nn; ++i) {
			const double l = l_[i];
			const double r = r_[i];

			pk0 = std::max (pk0, std::fabs (l));
			pk1 = std::max (pk1, std::fabs (r));

			const double kl = _k2[0].tick (_k1[0].tick (l));
			const double kr = _k2[1].tick (_k1[1].tick (r));
			a[0] += kl * kl;
			a[1] += kr * kr;

			a[4] += l * l;
			a[5] += r * r;
			const double s2 = l - r; /* 2 x side */
			m2[i]           = l + r; /* 2 x mid */
			a[6] += m2[i] * m2[i];
			a[7] += s2 * s2;
			a[8] += l * r;

			const double ll = _low[0].lo.tick (_low[0].op.tick (l));
			const double lr = _low[1].lo.tick (_low[1].op.tick (r));
			a[9] += ll * ll;
			a[10] += lr * lr;
			a[11] += ll * lr;

			for (int k = 0; k < 3; ++k) {
				tp = std::max (tp, std::fabs (_th[0][k].tick (l)));
				tp = std::max (tp, std::fabs (_th[1][k].tick (r)));
			}
		}

		for (int s = 0; s < 7; ++s) {
			XO&    xo = _band[s];
			double e  = 0;
			for (uint32_t i = 0; i < nn; ++i) {
				const double lo1 = xo.op.tick (m2[i]);
				const double v   = xo.lo.tick (lo1);
				e += v * v;
				m2[i] = xo.hi.tick (m2[i] - lo1);
			}
			a[12 + s] += e;
		}
		double e = 0;
		for (uint32_t i = 0; i < nn; ++i) {
			e += m2[i] * m2[i];
		}
		a[19] += e;
	}

	std::copy (a, a + 20, _acc);
	_pk[0] = pk0; _pk[1] = pk1; _tp = tp;
	_fill += n;

	for (int c = 0; c < 2; ++c) {
		_k1[c].flush (); _k2[c].flush (); _low[c].flush ();
		for (int k = 0; k < 3; ++k) { _th[c][k].flush (); }
	}
	for (int s = 0; s < 7; ++s) { _band[s].flush (); }
}

void
HypnomixMeter::finish ()
{
	const double f = _fill > 0 ? _fill : 1;
	_val[0]  = sqrt (_acc[0] / f);
	_val[1]  = sqrt (_acc[1] / f);
	_val[2]  = _pk[0];
	_val[3]  = _pk[1];
	_val[4]  = sqrt (_acc[4] / f);
	_val[5]  = sqrt (_acc[5] / f);
	_val[6]  = sqrt (0.25 * _acc[6] / f);
	_val[7]  = sqrt (0.25 * _acc[7] / f);
	_val[8]  = _acc[8] / f;
	_val[9]  = sqrt (_acc[9] / f);
	_val[10] = sqrt (_acc[10] / f);
	_val[11] = _acc[11] / f;
	for (int b = 12; b < 20; ++b) {
		_val[b] = sqrt (0.25 * _acc[b] / f);
	}
	_val[20] = std::max (_tp, std::max (_pk[0], _pk[1]));

	std::fill (_acc, _acc + 20, 0.0);
	_pk[0] = _pk[1] = _tp = 0;
	_fill = 0;
}

float
HypnomixMeter::read (uint32_t which) const
{
	return which < N_VALUES ? _val[which] : 0.f;
}
