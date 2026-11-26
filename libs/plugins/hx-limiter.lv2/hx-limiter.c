/*
 * Hypnomix Limiter: a look-ahead brickwall limiter that holds a TRUE-PEAK ceiling.
 *
 * Copyright (C) 2026 Hypnomix contributors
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
 * How it works (stereo-linked, one gain for both channels):
 *
 * 1. Detection. The input (after Gain) is upsampled 4x with a polyphase windowed-sinc interpolator
 *    (81 taps, Kaiser beta 5: the same design scipy's resample_poly(.., 4, 1) uses, which is how hypnomix
 *    measures dBTP). Every sample k gets the peak P[k] = max over both channels of |x[k]| and the three
 *    interpolated values on each side of it, so an inter-sample peak constrains the gain on both samples
 *    around it. The interpolator is centred: P[k] is known DET = 10 samples after x[k] arrived.
 * 2. Required gain  g[k] = min(1, ceiling / P[k]).
 * 3. Hold: h[k] = min(g[k-L+1 .. k])  (L = lookahead in samples, running minimum with a monotonic queue).
 * 4. Release: e[k] = h[k] if h[k] < e[k-1] (instant), else e[k-1] + c * (h[k] - e[k-1])   (so e <= h).
 * 5. Attack: s[k] = mean(e[k-L+1 .. k])  (a box filter: a smooth L-sample ramp into every peak).
 *    For a peak at sample m, every e in the window of s[m+L-1] is <= h <= g[m], so s[m+L-1] <= g[m]:
 *    applying s[k] to x[k-L+1] guarantees |out| <= ceiling at every sample and every 4x point.
 * 6. Output: x delayed by DET + L - 1 samples, times s. Latency = DET + L - 1 (reported to the host).
 *
 * The ceiling is aimed at 0.05 dB under the setting so the gain changing within the interpolator's span
 * cannot push a reconstructed peak over it. Gain and ceiling are smoothed (no zipper noise).
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE // M_PI
#endif

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#ifdef HAVE_LV2_1_18_6
#include <lv2/core/lv2.h>
#else
#include <lv2/lv2plug.in/ns/lv2core/lv2.h>
#endif

#define HXL_URI "urn:hypnomix:limiter"

#define OS      4                 /* oversampling factor */
#define NTAP    20                /* taps per phase */
#define DET     (NTAP / 2)        /* detection delay: x[k] is centred at the interpolator's middle */
#define MAX_LA_MS 10.0
#define MARGIN_DB 0.05

typedef enum {
	HXL_GAIN = 0,
	HXL_CEILING,
	HXL_RELEASE,
	HXL_LOOKAHEAD,
	HXL_TRUEPEAK,
	HXL_ENABLE,
	HXL_GR,
	HXL_LATENCY,
	HXL_INL,
	HXL_INR,
	HXL_OUTL,
	HXL_OUTR,
} PortIndex;

typedef struct {
	float* port[HXL_OUTR + 1];

	double rate;
	double a_smooth;

	float coef[OS][NTAP];   /* phase p, tap i applies to x[n - i]; phase 0 unused (it is the sample itself) */

	/* input history for the interpolator (per channel), power-of-two ring */
	float*   hist[2];
	uint32_t hmask;
	uint32_t hpos;

	/* inter-sample peak of the segment that ended one sample ago */
	float seg_prev;

	/* lookahead state */
	uint32_t la;            /* L in samples */
	uint32_t la_max;
	/* running min of g over L: monotonic queue of (value, index) */
	float*    q_val;
	uint32_t* q_idx;
	uint32_t  q_head, q_tail, q_cap; /* ring indices, q_cap is a power of two */
	uint32_t  k;            /* sample counter for the queue */
	/* release follower */
	double env;
	double rel_coef;
	float  rel_ms;
	/* box filter of the envelope */
	double*  box;
	uint32_t box_pos;
	double   box_sum;

	/* smoothed controls */
	double gain, ceil, en;
	bool   initialized;

	uint32_t latency;
} HxLimiter;

static inline float
clampf (float v, float lo, float hi)
{
	if (!(v >= lo)) return lo;
	return v > hi ? hi : v;
}

static double
bessel_i0 (double x)
{
	double sum = 1.0, term = 1.0;
	for (int k = 1; k < 50; ++k) {
		term *= (x / (2.0 * k)) * (x / (2.0 * k));
		sum += term;
		if (term < 1e-12 * sum) break;
	}
	return sum;
}

static void
design_interpolator (HxLimiter* self)
{
	/* h[j], j = 0 .. OS*NTAP, centred at c = OS*NTAP/2, cutoff at the original Nyquist */
	const int    len  = OS * NTAP + 1;
	const double c    = (len - 1) / 2.0;
	const double beta = 5.0;
	const double i0b  = bessel_i0 (beta);
	for (int p = 1; p < OS; ++p) {
		double sum = 0;
		for (int i = 0; i < NTAP; ++i) {
			const int    j = OS * i + p;
			const double t = (j - c) / OS;
			const double s = fabs (t) < 1e-12 ? 1.0 : sin (M_PI * t) / (M_PI * t);
			const double r = (j - c) / c;
			const double w = bessel_i0 (beta * sqrt (fmax (0.0, 1.0 - r * r))) / i0b;
			/* x[n - i] is at time offset -(i) relative to n; the j-th tap of h multiplies x[m-i] for output 4m+p */
			self->coef[p][i] = (float)(s * w);
			sum += s * w;
		}
		for (int i = 0; i < NTAP; ++i) {
			self->coef[p][i] = (float)(self->coef[p][i] / sum);
		}
	}
}

static uint32_t
next_pow2 (uint32_t v)
{
	uint32_t p = 1;
	while (p < v) p <<= 1;
	return p;
}

static inline float segment_peak (const HxLimiter* self, const float* h, uint32_t pos);

static void
reset_envelope (HxLimiter* self, double g)
{
	self->q_head = self->q_tail = 0;
	self->k = 0;
	self->env = g;
	for (uint32_t i = 0; i < self->la; ++i) {
		self->box[i] = g;
	}
	self->box_sum = g * self->la;
	self->box_pos = 0;
}

static void
set_lookahead (HxLimiter* self, float ms, bool tp)
{
	uint32_t la = (uint32_t)lrint (ms * 1e-3 * self->rate);
	if (la < 1) la = 1;
	if (la > self->la_max) la = self->la_max;
	if (la == self->la) {
		return;
	}
	/* keep the current gain so changing the lookahead never jumps the gain up */
	double g = self->la ? self->box_sum / self->la : 1.0;
	if (g > 1.0) g = 1.0;
	self->la = la;
	self->latency = DET + la - 1;
	if (!self->initialized) {
		reset_envelope (self, g);
		return;
	}
	/* The L-1 samples already detected but not yet output under the new delay lost their place in the old
	 * envelope (the delay changed under them). Re-detect them: the box is filled with the lowest gain any of
	 * them needs, and their required gains go back into the running-minimum queue, so the hold keeps
	 * covering them as new samples arrive. This keeps the ceiling across a lookahead change. */
	reset_envelope (self, g);
	const uint32_t mask = self->hmask;
	const uint32_t qm   = self->q_cap - 1;
	const uint32_t npipe = la - 1;
	double g0 = g;
	for (uint32_t t = 0; t < npipe; ++t) {
		const uint32_t j = (self->hpos - DET - (npipe - 1 - t)) & mask; /* oldest first */
		float pk = fmaxf (fabsf (self->hist[0][j]), fabsf (self->hist[1][j]));
		if (tp) {
			const uint32_t a = (j + DET) & mask;      /* segment after j */
			const uint32_t b = (j + DET - 1) & mask;  /* segment before j */
			pk = fmaxf (pk, fmaxf (segment_peak (self, self->hist[0], a), segment_peak (self, self->hist[1], a)));
			pk = fmaxf (pk, fmaxf (segment_peak (self, self->hist[0], b), segment_peak (self, self->hist[1], b)));
		}
		const float gt = pk > self->ceil ? (float)(self->ceil / pk) : 1.f;
		while (self->q_tail != self->q_head && self->q_val[(self->q_tail - 1) & qm] >= gt) {
			--self->q_tail;
		}
		self->q_val[self->q_tail & qm] = gt;
		self->q_idx[self->q_tail & qm] = self->k;
		++self->q_tail;
		++self->k;
		if (gt < g0) g0 = gt;
	}
	if (g0 < g) {
		for (uint32_t i = 0; i < la; ++i) {
			self->box[i] = g0;
		}
		self->box_sum = g0 * la;
		self->env = g0;
	}
}

static LV2_Handle
instantiate (const LV2_Descriptor*     descriptor,
             double                    rate,
             const char*               bundle_path,
             const LV2_Feature* const* features)
{
	HxLimiter* self = (HxLimiter*)calloc (1, sizeof (HxLimiter));
	if (!self) {
		return NULL;
	}
	self->rate     = rate;
	self->a_smooth = 1.0 - exp (-1.0 / (0.020 * rate));
	self->la_max   = (uint32_t)ceil (MAX_LA_MS * 1e-3 * rate) + 1;

	const uint32_t hlen = next_pow2 (self->la_max + NTAP + 2);
	self->hmask  = hlen - 1;
	self->hist[0] = (float*)calloc (hlen, sizeof (float));
	self->hist[1] = (float*)calloc (hlen, sizeof (float));
	self->q_cap  = next_pow2 (self->la_max + 2);
	self->q_val  = (float*)calloc (self->q_cap, sizeof (float));
	self->q_idx  = (uint32_t*)calloc (self->q_cap, sizeof (uint32_t));
	self->box    = (double*)calloc (self->la_max, sizeof (double));
	if (!self->hist[0] || !self->hist[1] || !self->q_val || !self->q_idx || !self->box) {
		free (self->hist[0]); free (self->hist[1]); free (self->q_val); free (self->q_idx); free (self->box);
		free (self);
		return NULL;
	}
	design_interpolator (self);
	self->la = 0;
	set_lookahead (self, 1.5f, true);
	self->rel_ms = -1;
	return (LV2_Handle)self;
}

static void
connect_port (LV2_Handle instance, uint32_t port, void* data)
{
	HxLimiter* self = (HxLimiter*)instance;
	if (port <= HXL_OUTR) {
		self->port[port] = (float*)data;
	}
}

static void
activate (LV2_Handle instance)
{
	HxLimiter* self = (HxLimiter*)instance;
	memset (self->hist[0], 0, (self->hmask + 1) * sizeof (float));
	memset (self->hist[1], 0, (self->hmask + 1) * sizeof (float));
	self->hpos = 0;
	self->seg_prev = 0;
	reset_envelope (self, 1.0);
	self->initialized = false;
}

static inline double
approach (double cur, double target, double a)
{
	const double d = target - cur;
	return fabs (d) < 1e-9 ? target : cur + a * d;
}

/* peak of the 3 interpolated points between x[n-DET] and x[n-DET+1] ... computed from the last NTAP inputs */
static inline float
segment_peak (const HxLimiter* self, const float* h, uint32_t pos)
{
	float pk = 0;
	for (int p = 1; p < OS; ++p) {
		const float* c = self->coef[p];
		float acc = 0;
		for (int i = 0; i < NTAP; ++i) {
			acc += c[i] * h[(pos - i) & self->hmask];
		}
		acc = fabsf (acc);
		if (acc > pk) pk = acc;
	}
	return pk;
}

static void
run (LV2_Handle instance, uint32_t n_samples)
{
	HxLimiter* self = (HxLimiter*)instance;
	float* const* port = self->port;

	const float* const in_l  = port[HXL_INL];
	const float* const in_r  = port[HXL_INR];
	float* const       out_l = port[HXL_OUTL];
	float* const       out_r = port[HXL_OUTR];

	const double t_gain = pow (10.0, 0.05 * clampf (*port[HXL_GAIN], -12.f, 24.f));
	const double t_ceil = pow (10.0, 0.05 * (clampf (*port[HXL_CEILING], -12.f, 0.f) - MARGIN_DB));
	const double t_en   = *port[HXL_ENABLE] > 0.5f ? 1.0 : 0.0;
	const bool   tp     = *port[HXL_TRUEPEAK] > 0.5f;
	const float  rel    = clampf (*port[HXL_RELEASE], 5.f, 1000.f);

	set_lookahead (self, clampf (*port[HXL_LOOKAHEAD], 0.5f, (float)MAX_LA_MS), tp);
	if (rel != self->rel_ms) {
		self->rel_ms   = rel;
		self->rel_coef = 1.0 - exp (-1.0 / (rel * 1e-3 * self->rate));
	}
	if (!self->initialized) {
		self->gain = t_gain; self->ceil = t_ceil; self->en = t_en;
		self->initialized = true;
	}

	const uint32_t la    = self->la;
	const uint32_t delay = DET + la - 1;
	const uint32_t mask  = self->hmask;
	const double   a     = self->a_smooth;
	float min_gain = 1.f;

	for (uint32_t n = 0; n < n_samples; ++n) {
		self->gain = approach (self->gain, t_gain, a);
		self->ceil = approach (self->ceil, t_ceil, a);
		self->en   = approach (self->en, t_en, a);

		const float xl = in_l[n];
		const float xr = in_r[n];
		const uint32_t pos = (self->hpos + 1) & mask;
		self->hpos = pos;
		self->hist[0][pos] = (float)(xl * self->gain);
		self->hist[1][pos] = (float)(xr * self->gain);

		/* 1. peak at sample k = n - DET: the sample itself and the segments on both sides of it */
		const uint32_t kpos = (pos - DET) & mask;
		float pk = fmaxf (fabsf (self->hist[0][kpos]), fabsf (self->hist[1][kpos]));
		if (tp) {
			/* segment between x[k-1] and x[k]: centred on the interpolator written one sample later */
			const float seg = fmaxf (segment_peak (self, self->hist[0], pos), segment_peak (self, self->hist[1], pos));
			/* `seg` lies between x[pos-DET] and x[pos-DET+1] ... see design: tap i multiplies x[n-i], centre
			 * at i = DET, so phases p/4 land between x[n-DET+1] and x[n-DET]: the segment after k */
			pk = fmaxf (pk, fmaxf (seg, self->seg_prev));
			self->seg_prev = seg;
		}

		/* 2. required gain */
		const float g = pk > self->ceil ? (float)(self->ceil / pk) : 1.f;

		/* 3. running minimum over the last L values */
		const uint32_t qm = self->q_cap - 1;
		while (self->q_tail != self->q_head && self->q_val[(self->q_tail - 1) & qm] >= g) {
			--self->q_tail;
		}
		self->q_val[self->q_tail & qm] = g;
		self->q_idx[self->q_tail & qm] = self->k;
		++self->q_tail;
		while (self->k - self->q_idx[self->q_head & qm] >= la) {
			++self->q_head;
		}
		const double h = self->q_val[self->q_head & qm];
		++self->k;

		/* 4. release */
		if (h < self->env) {
			self->env = h;
		} else {
			self->env += self->rel_coef * (h - self->env);
		}

		/* 5. box filter over L */
		self->box_sum += self->env - self->box[self->box_pos];
		self->box[self->box_pos] = self->env;
		if (++self->box_pos >= la) {
			self->box_pos = 0;
			double s = 0; /* re-sum once per lap: no drift */
			for (uint32_t i = 0; i < la; ++i) s += self->box[i];
			self->box_sum = s;
		}
		double gain = self->box_sum / la;
		if (gain > 1.0) gain = 1.0;

		/* 6. output: the sample L-1 before k */
		const uint32_t opos = (pos - delay) & mask;
		double ol = self->hist[0][opos] * gain;
		double orr = self->hist[1][opos] * gain;
		if (self->en != 1.0) {
			/* bypass keeps the latency: the dry path is the delayed (un-gained) input */
			const double dg = self->gain > 0 ? 1.0 / self->gain : 1.0;
			ol  = self->hist[0][opos] * dg + self->en * (ol - self->hist[0][opos] * dg);
			orr = self->hist[1][opos] * dg + self->en * (orr - self->hist[1][opos] * dg);
		}
		out_l[n] = (float)ol;
		out_r[n] = (float)orr;
		if (gain < min_gain) min_gain = (float)gain;
	}

	if (!isfinite (self->env) || !isfinite (self->box_sum)) {
		reset_envelope (self, 1.0);
	}
	if (port[HXL_GR]) {
		*port[HXL_GR] = min_gain < 1.f ? -20.f * log10f (min_gain) : 0.f;
	}
	if (port[HXL_LATENCY]) {
		*port[HXL_LATENCY] = (float)self->latency;
	}
}

static void
cleanup (LV2_Handle instance)
{
	HxLimiter* self = (HxLimiter*)instance;
	free (self->hist[0]);
	free (self->hist[1]);
	free (self->q_val);
	free (self->q_idx);
	free (self->box);
	free (self);
}

static const void*
extension_data (const char* uri)
{
	return NULL;
}

static const LV2_Descriptor descriptor = {
	HXL_URI,
	instantiate,
	connect_port,
	activate,
	run,
	NULL,
	cleanup,
	extension_data
};

LV2_SYMBOL_EXPORT
const LV2_Descriptor*
lv2_descriptor (uint32_t index)
{
	return index == 0 ? &descriptor : NULL;
}
