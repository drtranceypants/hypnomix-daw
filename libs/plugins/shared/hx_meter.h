/*
 * HypnoMix shared meter core (header-only, plain C99).
 *
 * Copyright (C) 2026 HypnoMix contributors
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
 * Measures 100 ms blocks of stereo audio:
 * - BS.1770 K-weighted loudness: Momentary (400 ms), Short-term (3 s), Integrated (-70 abs / -10 rel gated)
 * - Sample peak, estimated true peak (2nd-order Thiran all-pass at 1/4, 1/2, 3/4 sample), max true peak
 * - 3 s RMS, crest factor, L/R correlation, <120 Hz correlation, side vs mid, 8 mid bands (3rd-order Butterworth)
 * - 20 raw block values (kL kR pL pR rL rR mid side lr lowL lowR lowLR b0..b7)
 *
 * No heap allocation in run(); allocate HxMeter inside instantiate() (e.g. via calloc).
 */

#ifndef HX_METER_H
#define HX_METER_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <math.h>
#include <stdint.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define HX_METER_RING   30    /* 3 s of 100 ms blocks */
#define HX_METER_HBINS  800   /* 0.1 LU bins from -70 LUFS to +10 LUFS */
#define HX_METER_NRAW   20
#define HX_METER_NBANDS 8
#define HX_METER_CHUNK  256

typedef struct {
	double b0, b1, b2, a1, a2;
	double x1, x2, y1, y2;
} HxBiquad;

typedef struct {
	HxBiquad op, lo, hi;
} HxCrossover;

typedef struct {
	float block;
	float momentary;
	float short_term;
	float integrated;
	float peak;
	float true_peak;
	float max_true_peak;
	float rms;
	float crest;
	float correlation;
	float low_correlation;
	float side_vs_mid;
	float bands[HX_METER_NBANDS];
	float raw[HX_METER_NRAW];
} HxMeterReadings;

typedef struct {
	double   sr;
	uint32_t blocklen;
	uint32_t fill;

	HxBiquad    k1[2], k2[2];
	HxCrossover low[2];
	HxCrossover band[7];
	HxBiquad    th[2][3];

	double acc[HX_METER_NRAW];
	double pk[2];
	double tp;

	double   ring[HX_METER_NRAW][HX_METER_RING];
	uint32_t rpos;
	uint32_t rcount;
	uint32_t blocks;

	uint32_t hist_n[HX_METER_HBINS];
	double   hist_e[HX_METER_HBINS];
	int      hist_lo;
	int      hist_hi;
	uint32_t int_warmup;
	uint32_t mtp_skip;
	double   max_tp;

	HxMeterReadings out;
} HxMeter;

static inline void
hx_bq_clear (HxBiquad* b)
{
	b->x1 = b->x2 = b->y1 = b->y2 = 0.0;
}

static inline void
hx_bq_set (HxBiquad* b, double a1, double a2, double b0, double b1, double b2)
{
	b->a1 = a1; b->a2 = a2; b->b0 = b0; b->b1 = b1; b->b2 = b2;
	hx_bq_clear (b);
}

static inline void
hx_bq_flush (HxBiquad* b)
{
	if (fabs (b->x1) < 1e-30) b->x1 = 0.0;
	if (fabs (b->x2) < 1e-30) b->x2 = 0.0;
	if (fabs (b->y1) < 1e-30) b->y1 = 0.0;
	if (fabs (b->y2) < 1e-30) b->y2 = 0.0;
}

static inline double
hx_bq_tick (HxBiquad* b, double x)
{
	const double y = b->b0 * x + b->b1 * b->x1 + b->b2 * b->x2 - b->a1 * b->y1 - b->a2 * b->y2;
	b->x2 = b->x1; b->x1 = x;
	b->y2 = b->y1; b->y1 = y;
	return y;
}

static inline void
hx_xo_set (HxCrossover* xo, double f, double sr)
{
	const double fc = (f < sr * 0.45) ? f : (sr * 0.45);
	const double w  = tan (M_PI * fc / sr);
	const double p  = (w - 1.0) / (w + 1.0);
	const double g  = w / (1.0 + w);
	const double K  = w;
	const double a0 = 1.0 + K + K * K;
	const double a1 = 2.0 * (K * K - 1.0) / a0;
	const double a2 = (1.0 - K + K * K) / a0;
	const double lb = K * K / a0;
	hx_bq_set (&xo->op, p, 0.0, g, g, 0.0);
	hx_bq_set (&xo->lo, a1, a2, lb, 2.0 * lb, lb);
	hx_bq_set (&xo->hi, a1, a2, 1.0 / a0, -2.0 / a0, 1.0 / a0);
}

static inline void
hx_xo_clear (HxCrossover* xo)
{
	hx_bq_clear (&xo->op);
	hx_bq_clear (&xo->lo);
	hx_bq_clear (&xo->hi);
}

static inline void
hx_xo_flush (HxCrossover* xo)
{
	hx_bq_flush (&xo->op);
	hx_bq_flush (&xo->lo);
	hx_bq_flush (&xo->hi);
}

static inline double
hx_meter_db (double x)
{
	if (x > 0.0) {
		const double d = 20.0 * log10 (x);
		return d > -120.0 ? d : -120.0;
	}
	return -120.0;
}

static inline double
hx_meter_lk (double ms)
{
	if (ms > 0.0) {
		const double l = -0.691 + 10.0 * log10 (ms);
		return l > -120.0 ? l : -120.0;
	}
	return -120.0;
}

static inline void
hx_meter_reset_integrated (HxMeter* m)
{
	if (m->hist_hi >= m->hist_lo) {
		for (int i = m->hist_lo; i <= m->hist_hi; ++i) {
			m->hist_n[i] = 0;
			m->hist_e[i] = 0.0;
		}
	}
	m->hist_lo    = HX_METER_HBINS;
	m->hist_hi    = -1;
	m->int_warmup = 3;
	m->max_tp     = 0.0;
	/* the block in progress began before the reset: its peaks stay in this block's raw values
	 * (as the Live probe reports them) but not in the new max true peak */
	m->mtp_skip   = m->fill > 0 ? 1 : 0;
	m->out.integrated    = -120.f;
	m->out.max_true_peak = -120.f;
}

static inline void
hx_meter_reset (HxMeter* m)
{
	for (int c = 0; c < 2; ++c) {
		hx_bq_clear (&m->k1[c]);
		hx_bq_clear (&m->k2[c]);
		hx_xo_clear (&m->low[c]);
		for (int k = 0; k < 3; ++k) {
			hx_bq_clear (&m->th[c][k]);
		}
	}
	for (int s = 0; s < 7; ++s) {
		hx_xo_clear (&m->band[s]);
	}
	memset (m->acc, 0, sizeof (m->acc));
	memset (m->ring, 0, sizeof (m->ring));
	memset (m->hist_n, 0, sizeof (m->hist_n));
	memset (m->hist_e, 0, sizeof (m->hist_e));
	m->pk[0] = m->pk[1] = m->tp = 0.0;
	m->fill   = 0;
	m->rpos   = 0;
	m->rcount = 0;
	m->blocks = 0;
	m->hist_lo    = HX_METER_HBINS;
	m->hist_hi    = -1;
	m->int_warmup = 3;
	m->mtp_skip   = 0;
	m->max_tp     = 0.0;

	m->out.block           = 0.f;
	m->out.momentary       = -120.f;
	m->out.short_term      = -120.f;
	m->out.integrated      = -120.f;
	m->out.peak            = -120.f;
	m->out.true_peak       = -120.f;
	m->out.max_true_peak   = -120.f;
	m->out.rms             = -120.f;
	m->out.crest           = 0.f;
	m->out.correlation     = 0.f;
	m->out.low_correlation = 0.f;
	m->out.side_vs_mid     = -120.f;
	for (int b = 0; b < HX_METER_NBANDS; ++b) {
		m->out.bands[b] = -120.f;
	}
	for (int q = 0; q < HX_METER_NRAW; ++q) {
		m->out.raw[q] = 0.f;
	}
}

static inline void
hx_meter_init (HxMeter* m, double sr)
{
	static const double splits[7] = { 60.0, 120.0, 250.0, 500.0, 2000.0, 4000.0, 8000.0 };
	static const double D[3]      = { 2.25, 2.5, 2.75 };

	memset (m, 0, sizeof (*m));
	m->sr       = sr > 0.0 ? sr : 48000.0;
	m->blocklen = (uint32_t)(0.1 * m->sr + 0.5);
	if (m->blocklen < 1) {
		m->blocklen = 1;
	}

	/* BS.1770 K-weighting */
	double K  = tan (M_PI * 1681.974450955533 / m->sr);
	double Q  = 0.7071752369554196;
	double Vh = pow (10.0, 3.999843853973347 / 20.0);
	double Vb = pow (Vh, 0.4996667741545416);
	double a0 = 1.0 + K / Q + K * K;
	for (int c = 0; c < 2; ++c) {
		hx_bq_set (&m->k1[c],
		           2.0 * (K * K - 1.0) / a0,
		           (1.0 - K / Q + K * K) / a0,
		           (Vh + Vb * K / Q + K * K) / a0,
		           2.0 * (K * K - Vh) / a0,
		           (Vh - Vb * K / Q + K * K) / a0);
	}
	K  = tan (M_PI * 38.13547087602444 / m->sr);
	Q  = 0.5003270373238773;
	a0 = 1.0 + K / Q + K * K;
	for (int c = 0; c < 2; ++c) {
		hx_bq_set (&m->k2[c],
		           2.0 * (K * K - 1.0) / a0,
		           (1.0 - K / Q + K * K) / a0,
		           1.0, -2.0, 1.0);
		hx_xo_set (&m->low[c], 120.0, m->sr);
	}
	for (int s = 0; s < 7; ++s) {
		hx_xo_set (&m->band[s], splits[s], m->sr);
	}
	for (int c = 0; c < 2; ++c) {
		for (int k = 0; k < 3; ++k) {
			const double ta1 = -2.0 * (D[k] - 2.0) / (D[k] + 1.0);
			const double ta2 = (D[k] - 1.0) * (D[k] - 2.0) / ((D[k] + 1.0) * (D[k] + 2.0));
			hx_bq_set (&m->th[c][k], ta1, ta2, ta2, ta1, 1.0);
		}
	}
	hx_meter_reset (m);
}

static inline double
hx_meter_window (const HxMeter* m, uint32_t k)
{
	if (m->rcount == 0) return 0.0;
	if (k > m->rcount) k = m->rcount;
	double   s = 0.0;
	uint32_t i = m->rpos;
	for (uint32_t n = 0; n < k; ++n) {
		const double v0 = m->ring[0][i];
		const double v1 = m->ring[1][i];
		s += v0 * v0 + v1 * v1;
		i = (i == 0) ? (HX_METER_RING - 1) : (i - 1);
	}
	return s / (double)k;
}

static inline double
hx_meter_integrated (const HxMeter* m)
{
	if (m->hist_hi < m->hist_lo) return -120.0;
	uint64_t n = 0;
	double   e = 0.0;
	for (int i = m->hist_lo; i <= m->hist_hi; ++i) {
		n += m->hist_n[i];
		e += m->hist_e[i];
	}
	if (n == 0) return -120.0;
	const double rel = hx_meter_lk (e / (double)n) - 10.0;
	int          b0  = (int)floor ((rel + 70.0) * 10.0);
	if (b0 < m->hist_lo) b0 = m->hist_lo;
	n = 0;
	e = 0.0;
	for (int i = b0; i <= m->hist_hi; ++i) {
		n += m->hist_n[i];
		e += m->hist_e[i];
	}
	if (n == 0) return -120.0;
	return hx_meter_lk (e / (double)n);
}

static inline void
hx_meter_block_done (HxMeter* m)
{
	const double f = m->fill > 0 ? (double)m->fill : 1.0;
	double       v[HX_METER_NRAW];

	v[0]  = sqrt (m->acc[0] / f);
	v[1]  = sqrt (m->acc[1] / f);
	v[2]  = m->pk[0];
	v[3]  = m->pk[1];
	v[4]  = sqrt (m->acc[4] / f);
	v[5]  = sqrt (m->acc[5] / f);
	v[6]  = sqrt (0.25 * m->acc[6] / f);
	v[7]  = sqrt (0.25 * m->acc[7] / f);
	v[8]  = m->acc[8] / f;
	v[9]  = sqrt (m->acc[9] / f);
	v[10] = sqrt (m->acc[10] / f);
	v[11] = m->acc[11] / f;
	for (int b = 12; b < 20; ++b) {
		v[b] = sqrt (0.25 * m->acc[b] / f);
	}
	double tpk = m->tp;
	if (v[2] > tpk) tpk = v[2];
	if (v[3] > tpk) tpk = v[3];

	m->rpos = (m->rpos + 1) % HX_METER_RING;
	if (m->rcount < HX_METER_RING) {
		++m->rcount;
	}
	for (int q = 0; q < HX_METER_NRAW; ++q) {
		m->ring[q][m->rpos] = v[q];
	}
	++m->blocks;

	if (m->mtp_skip > 0) {
		--m->mtp_skip;
	} else if (tpk > m->max_tp) {
		m->max_tp = tpk;
	}

	const double mom = hx_meter_window (m, 4);
	if (m->int_warmup > 0) {
		--m->int_warmup;
	} else if (m->rcount >= 4) {
		const double ml = hx_meter_lk (mom);
		if (ml > -70.0) {
			int bin = (int)floor ((ml + 70.0) * 10.0);
			if (bin < 0) bin = 0;
			if (bin >= HX_METER_HBINS) bin = HX_METER_HBINS - 1;
			m->hist_n[bin] += 1;
			m->hist_e[bin] += mom;
			if (bin < m->hist_lo) m->hist_lo = bin;
			if (bin > m->hist_hi) m->hist_hi = bin;
		}
	}

	double   means[HX_METER_NRAW];
	double   pmax = 0.0;
	memset (means, 0, sizeof (means));
	for (uint32_t i = 0; i < m->rcount; ++i) {
		const uint32_t idx = (m->rpos + HX_METER_RING - i) % HX_METER_RING;
		for (int q = 4; q < HX_METER_NRAW; ++q) {
			const double rv = m->ring[q][idx];
			if (q == 8 || q == 11) {
				means[q] += rv;
			} else {
				means[q] += rv * rv;
			}
		}
		if (m->ring[2][idx] > pmax) pmax = m->ring[2][idx];
		if (m->ring[3][idx] > pmax) pmax = m->ring[3][idx];
	}
	const double rc = (double)m->rcount;
	for (int q = 4; q < HX_METER_NRAW; ++q) {
		means[q] /= rc;
	}

	m->out.block         = (float)(m->blocks % 16777216u);
	m->out.momentary     = (float)hx_meter_lk (mom);
	m->out.short_term    = (float)hx_meter_lk (hx_meter_window (m, HX_METER_RING));
	m->out.integrated    = (float)hx_meter_integrated (m);
	m->out.peak          = (float)hx_meter_db (v[2] > v[3] ? v[2] : v[3]);
	m->out.true_peak     = (float)hx_meter_db (tpk);
	m->out.max_true_peak = (float)hx_meter_db (m->max_tp);

	const double ms = 0.5 * (means[4] + means[5]);
	double rms_db   = -120.0;
	if (ms > 0.0) {
		rms_db = 10.0 * log10 (ms);
		if (rms_db < -120.0) rms_db = -120.0;
	}
	m->out.rms = (float)rms_db;

	double crest = 0.0;
	if (pmax > 0.0 && ms > 0.0) {
		crest = hx_meter_db (pmax) - 10.0 * log10 (ms);
		if (crest < 0.0) crest = 0.0;
		if (crest > 60.0) crest = 60.0;
	}
	m->out.crest = (float)crest;

	double den = sqrt (means[4] * means[5]);
	double c   = (den > 1e-12) ? (means[8] / den) : 0.0;
	if (c < -1.0) c = -1.0;
	if (c > 1.0) c = 1.0;
	m->out.correlation = (float)c;

	den = sqrt (means[9] * means[10]);
	c   = (den > 1e-12) ? (means[11] / den) : 0.0;
	if (c < -1.0) c = -1.0;
	if (c > 1.0) c = 1.0;
	m->out.low_correlation = (float)c;

	double svm = -120.0;
	if (means[6] > 0.0 && means[7] > 0.0) {
		svm = 10.0 * log10 (means[7] / means[6]);
		if (svm < -120.0) svm = -120.0;
		if (svm > 40.0) svm = 40.0;
	}
	m->out.side_vs_mid = (float)svm;

	for (int b = 0; b < HX_METER_NBANDS; ++b) {
		double bdb = -120.0;
		if (means[12 + b] > 0.0) {
			bdb = 10.0 * log10 (means[12 + b]);
			if (bdb < -120.0) bdb = -120.0;
		}
		m->out.bands[b] = (float)bdb;
	}
	for (int q = 0; q < HX_METER_NRAW; ++q) {
		double rv = v[q];
		if (rv < -4.0) rv = -4.0;
		if (rv > 4.0) rv = 4.0;
		m->out.raw[q] = (float)rv;
	}

	memset (m->acc, 0, sizeof (m->acc));
	m->pk[0] = m->pk[1] = m->tp = 0.0;
	m->fill = 0;

	/* flush denormals once per block (block-size invariant) */
	for (int ch = 0; ch < 2; ++ch) {
		hx_bq_flush (&m->k1[ch]);
		hx_bq_flush (&m->k2[ch]);
		hx_xo_flush (&m->low[ch]);
		for (int k = 0; k < 3; ++k) {
			hx_bq_flush (&m->th[ch][k]);
		}
	}
	for (int s = 0; s < 7; ++s) {
		hx_xo_flush (&m->band[s]);
	}
}

static inline void
hx_meter_process_chunk (HxMeter* m, const float* L, const float* R, uint32_t n)
{
	double m2[HX_METER_CHUNK];
	double a[HX_METER_NRAW];
	memcpy (a, m->acc, sizeof (a));
	double pk0 = m->pk[0], pk1 = m->pk[1], tp = m->tp;

	for (uint32_t off = 0; off < n; off += HX_METER_CHUNK) {
		const uint32_t nn = (n - off < HX_METER_CHUNK) ? (n - off) : HX_METER_CHUNK;
		const float*   l_ = L + off;
		const float*   r_ = R + off;

		for (uint32_t i = 0; i < nn; ++i) {
			const double l  = (double)l_[i];
			const double r  = (double)r_[i];
			const double al = fabs (l);
			const double ar = fabs (r);
			if (al > pk0) pk0 = al;
			if (ar > pk1) pk1 = ar;

			const double kl = hx_bq_tick (&m->k2[0], hx_bq_tick (&m->k1[0], l));
			const double kr = hx_bq_tick (&m->k2[1], hx_bq_tick (&m->k1[1], r));
			a[0] += kl * kl;
			a[1] += kr * kr;

			a[4] += l * l;
			a[5] += r * r;
			const double s2 = l - r;
			m2[i]           = l + r;
			a[6] += m2[i] * m2[i];
			a[7] += s2 * s2;
			a[8] += l * r;

			const double ll = hx_bq_tick (&m->low[0].lo, hx_bq_tick (&m->low[0].op, l));
			const double lr = hx_bq_tick (&m->low[1].lo, hx_bq_tick (&m->low[1].op, r));
			a[9]  += ll * ll;
			a[10] += lr * lr;
			a[11] += ll * lr;

			for (int k = 0; k < 3; ++k) {
				const double tl = fabs (hx_bq_tick (&m->th[0][k], l));
				const double tr = fabs (hx_bq_tick (&m->th[1][k], r));
				if (tl > tp) tp = tl;
				if (tr > tp) tp = tr;
			}
		}

		for (int s = 0; s < 7; ++s) {
			HxCrossover* xo = &m->band[s];
			double       e  = 0.0;
			for (uint32_t i = 0; i < nn; ++i) {
				const double lo1 = hx_bq_tick (&xo->op, m2[i]);
				const double v   = hx_bq_tick (&xo->lo, lo1);
				e += v * v;
				m2[i] = hx_bq_tick (&xo->hi, m2[i] - lo1);
			}
			a[12 + s] += e;
		}
		double e = 0.0;
		for (uint32_t i = 0; i < nn; ++i) {
			e += m2[i] * m2[i];
		}
		a[19] += e;
	}

	memcpy (m->acc, a, sizeof (a));
	m->pk[0] = pk0;
	m->pk[1] = pk1;
	m->tp    = tp;
	m->fill += n;
}

/* Process n_samples of stereo audio; splits at exact 100 ms block boundaries. Returns blocks completed. */
static inline uint32_t
hx_meter_process (HxMeter* m, const float* L, const float* R, uint32_t n_samples)
{
	uint32_t done = 0;
	uint32_t off  = 0;
	while (off < n_samples) {
		uint32_t need = m->blocklen - m->fill;
		uint32_t take = n_samples - off;
		if (take > need) {
			take = need;
		}
		hx_meter_process_chunk (m, L + off, R + off, take);
		off += take;
		if (m->fill >= m->blocklen) {
			hx_meter_block_done (m);
			++done;
		}
	}
	return done;
}

#endif /* HX_METER_H */
