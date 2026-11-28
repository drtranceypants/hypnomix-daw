/*
 * HypnoMix De-esser: causal, zero-latency split-band de-esser with threshold, range, wide and listen.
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
 * How it works:
 *
 * 1. Detector: stereo-linked band-pass covering 0.8x to 1.6x Frequency (clamped below 0.45 * rate), built from a
 *    4th-order Butterworth TPT SVF high-pass and a 2nd-order Butterworth TPT SVF low-pass per channel. The max of
 *    |L| and |R| drives a peak follower (1 ms attack, 20-200 ms release).
 * 2. Gain computer: above Threshold (-60..0 dB), gain reduction grows at 4:1 (0.75 dB per dB over) and is capped
 *    at Range (0..24 dB). When no reduction is active, g == 1.0 exactly.
 * 3. Split-band: two cascaded 2nd-order Cytomic TPT SVF high-shelves per channel, each at half the dB (sqrt(g)),
 *    with gs = tan(pi * fc / fs) * sqrt(A) at 0.65x Frequency. The shelves keep the 1-2 kHz body intact even at
 *    extreme Range and reach full depth by 6-9 kHz. A shelf replaces out = x + (g - 1) * HP, because a 2nd-order
 *    HP in that formula boosts up to about +1.8 dB near its corner, while the shelf never boosts. With g == 1 the
 *    output is bit-for-bit identical to the input. Wide applies g to the full signal; Listen outputs the
 *    detector band alone.
 * 4. Smoothing: Frequency (log domain) and Threshold smooth with a 20 ms one-pole; Enable, Wide and Listen
 *    crossfade over 10 ms and land exactly on 0 or 1. Latency is 0 samples.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE /* M_PI */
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

#define HXD_URI "urn:hypnomix:deess"

#define ATTACK_MS  1.0
#define SMOOTH_MS  20.0
#define XFADE_MS   10.0

/* Butterworth damping factors k = 1 / Q */
#define BW2_K      1.4142135623730951
#define BW4_K1     0.7653668647301795
#define BW4_K2     1.8477590650225735

typedef enum {
	HXD_FREQ = 0,
	HXD_THRESHOLD,
	HXD_RANGE,
	HXD_RELEASE,
	HXD_WIDE,
	HXD_LISTEN,
	HXD_ENABLE,
	HXD_GR,
	HXD_INL,
	HXD_INR,
	HXD_OUTL,
	HXD_OUTR,
} PortIndex;

typedef struct {
	double a1, a2, a3, k;
} SvfCoeff;

typedef struct {
	double ic1eq, ic2eq;
} SvfState;

typedef struct {
	SvfState det_hp1;
	SvfState det_hp2;
	SvfState det_lp;
	SvfState split_hp;
	SvfState split_hp2;
} Channel;

typedef struct {
	float* port[HXD_OUTR + 1];

	double rate;
	double a_att;
	double a_smooth;
	double a_xfade;

	/* smoothed parameters */
	double freq_log;
	double thresh;
	double range;
	double wide_w;
	double listen_w;
	double en_w;

	/* cached filter coefficients (updated when freq changes) */
	double   last_freq;
	double   split_tan;
	SvfCoeff c_det_hp1;
	SvfCoeff c_det_hp2;
	SvfCoeff c_det_lp;

	double  env;
	Channel ch[2];
	bool    initialized;
} HxDeess;

static inline double
clamp_d (double v, double lo, double hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static inline double
smooth_to (double v, double target, double a)
{
	v += a * (target - v);
	const double scale = fabs (target) > 1e-3 ? fabs (target) : 1e-3;
	return fabs (v - target) <= 1e-6 * scale ? target : v;
}

static inline void
svf_set (SvfCoeff* c, double fc, double rate, double k)
{
	const double g = tan (M_PI * clamp_d (fc, 10.0, 0.45 * rate) / rate);
	c->k  = k;
	c->a1 = 1.0 / (1.0 + g * (g + k));
	c->a2 = g * c->a1;
	c->a3 = g * c->a2;
}

static inline double
svf_hp (SvfState* s, const SvfCoeff* c, double x)
{
	const double v3 = x - s->ic2eq;
	const double v1 = c->a1 * s->ic1eq + c->a2 * v3;
	const double v2 = s->ic2eq + c->a2 * s->ic1eq + c->a3 * v3;
	s->ic1eq = 2.0 * v1 - s->ic1eq;
	s->ic2eq = 2.0 * v2 - s->ic2eq;
	if (fabs (s->ic1eq) < 1e-30) s->ic1eq = 0.0;
	if (fabs (s->ic2eq) < 1e-30) s->ic2eq = 0.0;
	return x - c->k * v1 - v2;
}

static inline double
svf_lp (SvfState* s, const SvfCoeff* c, double x)
{
	const double v3 = x - s->ic2eq;
	const double v1 = c->a1 * s->ic1eq + c->a2 * v3;
	const double v2 = s->ic2eq + c->a2 * s->ic1eq + c->a3 * v3;
	s->ic1eq = 2.0 * v1 - s->ic1eq;
	s->ic2eq = 2.0 * v2 - s->ic2eq;
	if (fabs (s->ic1eq) < 1e-30) s->ic1eq = 0.0;
	if (fabs (s->ic2eq) < 1e-30) s->ic2eq = 0.0;
	return v2;
}

static inline double
svf_hshelf (SvfState* s, double g_tan, double gain, double x)
{
	/* Cytomic 2nd-order Butterworth high-shelf: unity at DC, `gain` at Nyquist, bit-exact when gain == 1.
	 * Uses gs = g_tan * sqrt(A) (A = sqrt(gain)) so the shelf midpoint stays anchored to the corner frequency
	 * as gain reduction increases, with no boost anywhere. */
	const double A  = sqrt (gain);
	const double gs = g_tan * sqrt (A);
	const double a1 = 1.0 / (1.0 + gs * (gs + BW2_K));
	const double a2 = gs * a1;
	const double a3 = gs * a2;
	const double v3 = x - s->ic2eq;
	const double v1 = a1 * s->ic1eq + a2 * v3;
	const double v2 = s->ic2eq + a2 * s->ic1eq + a3 * v3;
	s->ic1eq = 2.0 * v1 - s->ic1eq;
	s->ic2eq = 2.0 * v2 - s->ic2eq;
	if (fabs (s->ic1eq) < 1e-30) s->ic1eq = 0.0;
	if (fabs (s->ic2eq) < 1e-30) s->ic2eq = 0.0;
	if (gain == 1.0) {
		return x;
	}
	return gain * x + BW2_K * (1.0 - A) * A * v1 + (1.0 - gain) * v2;
}

static void
update_filters (HxDeess* self, double freq)
{
	const double rate  = self->rate;
	const double f_max = 0.45 * rate;
	const double f_lo  = clamp_d (0.8 * freq, 20.0, f_max * 0.9);
	const double f_hi  = clamp_d (1.6 * freq, f_lo * 1.1, f_max);
	const double f_sp  = clamp_d (0.65 * freq, 20.0, f_max);

	svf_set (&self->c_det_hp1, f_lo, rate, BW4_K1);
	svf_set (&self->c_det_hp2, f_lo, rate, BW4_K2);
	svf_set (&self->c_det_lp,  f_hi, rate, BW2_K);
	self->split_tan = tan (M_PI * f_sp / rate);
	self->last_freq = freq;
}

static LV2_Handle
instantiate (const LV2_Descriptor*     descriptor,
             double                    rate,
             const char*               bundle_path,
             const LV2_Feature* const* features)
{
	HxDeess* self = (HxDeess*)calloc (1, sizeof (HxDeess));
	if (!self) {
		return NULL;
	}
	self->rate     = rate > 0.0 ? rate : 48000.0;
	self->a_att    = 1.0 - exp (-1.0 / (ATTACK_MS * 1e-3 * self->rate));
	self->a_smooth = 1.0 - exp (-1.0 / (SMOOTH_MS * 1e-3 * self->rate));
	self->a_xfade  = 1.0 - exp (-1.0 / (XFADE_MS  * 1e-3 * self->rate));
	update_filters (self, 6500.0);
	return (LV2_Handle)self;
}

static void
connect_port (LV2_Handle instance, uint32_t port, void* data)
{
	HxDeess* self = (HxDeess*)instance;
	if (port <= HXD_OUTR) {
		self->port[port] = (float*)data;
	}
}

static void
activate (LV2_Handle instance)
{
	HxDeess* self = (HxDeess*)instance;
	memset (self->ch, 0, sizeof (self->ch));
	self->env         = 0.0;
	self->initialized = false;
	if (self->port[HXD_GR]) {
		*self->port[HXD_GR] = 0.f;
	}
}

static void
run (LV2_Handle instance, uint32_t n_samples)
{
	HxDeess* self = (HxDeess*)instance;
	float* const* P = self->port;

	const double freq_t   = clamp_d ((double)*P[HXD_FREQ], 4000.0, 10000.0);
	const double freq_lt  = log (freq_t);
	const double thresh_t = clamp_d ((double)*P[HXD_THRESHOLD], -60.0, 0.0);
	const double range_t  = clamp_d ((double)*P[HXD_RANGE], 0.0, 24.0);
	const double rel_ms   = clamp_d ((double)*P[HXD_RELEASE], 20.0, 200.0);
	const double wide_t   = (*P[HXD_WIDE]   > 0.5f) ? 1.0 : 0.0;
	const double listen_t = (*P[HXD_LISTEN] > 0.5f) ? 1.0 : 0.0;
	const double en_t     = (*P[HXD_ENABLE] > 0.f)  ? 1.0 : 0.0;

	const double a_rel = 1.0 - exp (-1.0 / (rel_ms * 1e-3 * self->rate));

	if (!self->initialized) {
		self->freq_log    = freq_lt;
		self->thresh      = thresh_t;
		self->range       = range_t;
		self->wide_w      = wide_t;
		self->listen_w    = listen_t;
		self->en_w        = en_t;
		self->initialized = true;
		update_filters (self, freq_t);
	}

	const double a_att = self->a_att;
	const double a_sm  = self->a_smooth;
	const double a_xf  = self->a_xfade;

	const float* in[2]  = { P[HXD_INL], P[HXD_INR] };
	float*       out[2] = { P[HXD_OUTL], P[HXD_OUTR] };

	double max_gr = 0.0;

	for (uint32_t i = 0; i < n_samples; ++i) {
		self->freq_log = smooth_to (self->freq_log, freq_lt,  a_sm);
		self->thresh   = smooth_to (self->thresh,   thresh_t, a_sm);
		self->range    = smooth_to (self->range,    range_t,  a_sm);
		self->wide_w   = smooth_to (self->wide_w,   wide_t,   a_xf);
		self->listen_w = smooth_to (self->listen_w, listen_t, a_xf);
		self->en_w     = smooth_to (self->en_w,     en_t,     a_xf);

		const double freq = exp (self->freq_log);
		if (fabs (freq - self->last_freq) > 1e-3) {
			update_filters (self, freq);
		}

		const float x0 = in[0][i];
		const float x1 = in[1][i];

		/* Detector band-pass (4th-order HP + 2nd-order LP) */
		double d0 = svf_hp (&self->ch[0].det_hp1, &self->c_det_hp1, (double)x0);
		d0        = svf_hp (&self->ch[0].det_hp2, &self->c_det_hp2, d0);
		d0        = svf_lp (&self->ch[0].det_lp,  &self->c_det_lp,  d0);

		double d1 = svf_hp (&self->ch[1].det_hp1, &self->c_det_hp1, (double)x1);
		d1        = svf_hp (&self->ch[1].det_hp2, &self->c_det_hp2, d1);
		d1        = svf_lp (&self->ch[1].det_lp,  &self->c_det_lp,  d1);

		/* Stereo-linked peak follower */
		const double det = fabs (d0) > fabs (d1) ? fabs (d0) : fabs (d1);
		if (det > self->env) {
			self->env += a_att * (det - self->env);
		} else {
			self->env += a_rel * (det - self->env);
		}
		if (self->env < 1e-30) {
			self->env = 0.0;
		}

		/* Gain computer: 4:1 above threshold, capped at range */
		double gr_db = 0.0;
		if (self->env > 1e-12 && self->range > 0.0) {
			const double over = 20.0 * log10 (self->env) - self->thresh;
			if (over > 0.0) {
				gr_db = 0.75 * over;
				if (gr_db > self->range) {
					gr_db = self->range;
				}
			}
		}
		const double g = (gr_db > 0.0) ? pow (10.0, -0.05 * gr_db) : 1.0;

		const double eff_gr = gr_db * self->en_w;
		if (eff_gr > max_gr) {
			max_gr = eff_gr;
		}

		/* Split-band dynamic high-shelf: two cascaded Cytomic shelves (each at sqrt(g)) at 0.65x Frequency */
		const double g_stage = (g == 1.0) ? 1.0 : sqrt (g);
		const double s0a = svf_hshelf (&self->ch[0].split_hp, self->split_tan, g_stage, (double)x0);
		const double s0  = svf_hshelf (&self->ch[0].split_hp2, self->split_tan, g_stage, s0a);
		const double s1a = svf_hshelf (&self->ch[1].split_hp, self->split_tan, g_stage, (double)x1);
		const double s1  = svf_hshelf (&self->ch[1].split_hp2, self->split_tan, g_stage, s1a);

		const double en = self->en_w;
		if (en <= 0.0) {
			out[0][i] = x0;
			out[1][i] = x1;
			continue;
		}

		const double ww = self->wide_w;
		const double lw = self->listen_w;

		const float  xs[2] = { x0, x1 };
		const double ss[2] = { s0, s1 };
		const double ds[2] = { d0, d1 };

		for (int c = 0; c < 2; ++c) {
			const float x = xs[c];
			double y;
			if (g == 1.0 && lw <= 0.0) {
				out[c][i] = x;
				continue;
			}
			const double y_split = ss[c];
			if (ww <= 0.0) {
				y = y_split;
			} else if (ww >= 1.0) {
				y = (double)x * g;
			} else {
				y = y_split + ww * ((double)x * g - y_split);
			}
			if (lw > 0.0) {
				y = (lw >= 1.0) ? ds[c] : (y + lw * (ds[c] - y));
			}
			out[c][i] = (en >= 1.0) ? (float)y : (float)((double)x + en * (y - (double)x));
		}
	}

	if (P[HXD_GR]) {
		*P[HXD_GR] = (float)max_gr;
	}
}

static void
cleanup (LV2_Handle instance)
{
	free (instance);
}

static const void*
extension_data (const char* uri)
{
	return NULL;
}

static const LV2_Descriptor descriptor = {
	HXD_URI,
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
