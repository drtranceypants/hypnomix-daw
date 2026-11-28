/*
 * Hypnomix Redux: bit-depth reduction (with optional TPDF dither and DC shift),
 * sample-rate downsampling (Hard sample-and-hold or Soft held + 2-pole LPF),
 * and pre/post 2-pole low-pass filters.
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
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE /* M_PI */
#endif

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef HAVE_LV2_1_18_6
#include <lv2/core/lv2.h>
#else
#include <lv2/lv2plug.in/ns/lv2core/lv2.h>
#endif

#define HXR_URI "urn:hypnomix:redux"

typedef enum {
	HXR_BIT_DEPTH = 0,
	HXR_DITHER,
	HXR_DC_SHIFT,
	HXR_DOWNSAMPLE,
	HXR_MODE,
	HXR_PRE_FILTER,
	HXR_POST_FILTER,
	HXR_MIX,
	HXR_ENABLE,
	HXR_INL,
	HXR_INR,
	HXR_OUTL,
	HXR_OUTR,
} PortIndex;

typedef enum {
	MODE_HARD = 0,
	MODE_SOFT = 1,
} DownsampleMode;

/* 2-pole Butterworth low-pass (trapezoidal SVF) */
typedef struct {
	double ic1eq;
	double ic2eq;
} Svf2;

typedef struct {
	Svf2     pre;
	Svf2     soft_lp;
	Svf2     post;
	float    hold;
	double   phase;
	uint32_t rng;
} Channel;

typedef struct {
	float*  port[HXR_OUTR + 1];
	double  rate;
	float   a_smooth;
	float   mix;
	bool    initialized;
	Channel ch[2];
} HxRedux;

static inline float
clampf (float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static inline float
smooth_to (float v, float target, float a)
{
	v += a * (target - v);
	return fabsf (v - target) <= 1e-6f * (fabsf (target) > 1e-3f ? fabsf (target) : 1e-3f) ? target : v;
}

static inline void
svf_coeffs (double fc, double rate, double* a1, double* a2, double* a3)
{
	if (fc < 20.0) fc = 20.0;
	if (fc > 0.45 * rate) fc = 0.45 * rate;
	const double g = tan (M_PI * fc / rate);
	const double k = M_SQRT2; /* Butterworth Q = 1/sqrt(2), k = 1/Q = sqrt(2) */
	*a1 = 1.0 / (1.0 + g * (g + k));
	*a2 = g * (*a1);
	*a3 = g * (*a2);
}

static inline float
svf_lp (Svf2* s, float x, double a1, double a2, double a3)
{
	const double v0 = (double)x;
	const double v3 = v0 - s->ic2eq;
	const double v1 = a1 * s->ic1eq + a2 * v3;
	const double v2 = s->ic2eq + a2 * s->ic1eq + a3 * v3;
	s->ic1eq = 2.0 * v1 - s->ic1eq;
	s->ic2eq = 2.0 * v2 - s->ic2eq;
	if (fabs (s->ic1eq) < 1e-30) s->ic1eq = 0.0;
	if (fabs (s->ic2eq) < 1e-30) s->ic2eq = 0.0;
	return (float)v2;
}

/* Steady state of the low-pass for a constant input x: a filter switched in later starts from the signal (no click) */
static inline void
svf_track (Svf2* s, float x)
{
	s->ic1eq = 0.0;
	s->ic2eq = (double)x;
}

/* Fast deterministic uniform random in [0, 1) */
static inline float
rng_uniform (uint32_t* state)
{
	uint32_t x = *state;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	*state = x;
	return (float)(x >> 8) * (1.0f / 16777216.0f);
}

static inline float
quantize (float x, float bits, bool dither, bool dc_shift, uint32_t* rng)
{
	const double levels = pow (2.0, (double)bits);
	const double half   = 0.5 * levels;
	const double step   = 2.0 / levels;
	double v = (double)x;
	if (dither) {
		const double tpdf = ((double)rng_uniform (rng) - (double)rng_uniform (rng)) * step;
		v += tpdf;
	}
	double idx;
	if (dc_shift) {
		idx = floor (v / step);
	} else {
		idx = floor (v / step + 0.5);
	}
	const double lo = -half;
	const double hi = half - 1.0;
	if (idx < lo) idx = lo;
	if (idx > hi) idx = hi;
	if (dc_shift) {
		return (float)((idx + 0.5) * step);
	}
	return (float)(idx * step);
}

static LV2_Handle
instantiate (const LV2_Descriptor*     descriptor,
             double                    rate,
             const char*               bundle_path,
             const LV2_Feature* const* features)
{
	HxRedux* self = (HxRedux*)calloc (1, sizeof (HxRedux));
	if (!self) {
		return NULL;
	}
	self->rate     = rate;
	self->a_smooth = (float)(1.0 - exp (-1.0 / (0.015 * rate)));
	return (LV2_Handle)self;
}

static void
connect_port (LV2_Handle instance, uint32_t port, void* data)
{
	HxRedux* self = (HxRedux*)instance;
	if (port <= HXR_OUTR) {
		self->port[port] = (float*)data;
	}
}

static void
activate (LV2_Handle instance)
{
	HxRedux* self = (HxRedux*)instance;
	memset (self->ch, 0, sizeof (self->ch));
	self->ch[0].rng = 0x12345678u;
	self->ch[1].rng = 0x9abcdef1u;
	self->initialized = false;
}

static void
run (LV2_Handle instance, uint32_t n_samples)
{
	HxRedux* self = (HxRedux*)instance;
	float* const* P = self->port;

	const bool  enabled    = *P[HXR_ENABLE] > 0.f;
	const float bits       = clampf (*P[HXR_BIT_DEPTH], 1.f, 16.f);
	const bool  dither     = *P[HXR_DITHER] > 0.5f;
	const bool  dc_shift   = *P[HXR_DC_SHIFT] > 0.5f;
	const float factor     = clampf (*P[HXR_DOWNSAMPLE], 1.f, 200.f);
	const int   mode       = (*P[HXR_MODE] > 0.5f) ? MODE_SOFT : MODE_HARD;
	const float pre_hz     = clampf (*P[HXR_PRE_FILTER], 20.f, 20000.f);
	const float post_hz    = clampf (*P[HXR_POST_FILTER], 20.f, 20000.f);
	const float mix_t      = enabled ? clampf (*P[HXR_MIX] * 0.01f, 0.f, 1.f) : 0.f;

	if (!self->initialized) {
		self->mix = mix_t;
		self->initialized = true;
	}

	const bool use_pre  = pre_hz < 19990.f;
	const bool use_post = post_hz < 19990.f;
	const bool use_ds   = factor > 1.0001f;
	const bool use_soft = use_ds && (mode == MODE_SOFT);

	double pre_a1 = 0, pre_a2 = 0, pre_a3 = 0;
	double soft_a1 = 0, soft_a2 = 0, soft_a3 = 0;
	double post_a1 = 0, post_a2 = 0, post_a3 = 0;

	if (use_pre) {
		svf_coeffs ((double)pre_hz, self->rate, &pre_a1, &pre_a2, &pre_a3);
	}
	if (use_soft) {
		/* 2-pole Butterworth low-pass at 0.45 * new Nyquist-double = 0.45 * rate / factor */
		const double soft_fc = 0.45 * self->rate / (double)factor;
		svf_coeffs (soft_fc, self->rate, &soft_a1, &soft_a2, &soft_a3);
	}
	if (use_post) {
		svf_coeffs ((double)post_hz, self->rate, &post_a1, &post_a2, &post_a3);
	}

	const float a = self->a_smooth;
	const float* in[2]  = { P[HXR_INL], P[HXR_INR] };
	float*       out[2] = { P[HXR_OUTL], P[HXR_OUTR] };

	for (uint32_t i = 0; i < n_samples; ++i) {
		self->mix = smooth_to (self->mix, mix_t, a);
		const float mix = self->mix;

		for (int c = 0; c < 2; ++c) {
			Channel* ch = &self->ch[c];
			const float dry = in[c][i];

			if (mix <= 0.f) {
				out[c][i] = dry;
				svf_track (&ch->pre, dry);
				svf_track (&ch->soft_lp, dry);
				svf_track (&ch->post, dry);
				ch->hold  = dry;
				ch->phase = 0.0;
				continue;
			}

			float y = dry;

			if (use_pre) {
				y = svf_lp (&ch->pre, y, pre_a1, pre_a2, pre_a3);
			} else {
				svf_track (&ch->pre, y);
			}

			if (use_ds) {
				if (ch->phase <= 0.0) {
					ch->hold = y;
					ch->phase += (double)factor;
				}
				ch->phase -= 1.0;
				y = ch->hold;
				if (use_soft) {
					y = svf_lp (&ch->soft_lp, y, soft_a1, soft_a2, soft_a3);
				} else {
					svf_track (&ch->soft_lp, y);
				}
			} else {
				ch->phase = 0.0;
				ch->hold = y;
				svf_track (&ch->soft_lp, y);
			}

			y = quantize (y, bits, dither, dc_shift, &ch->rng);

			if (use_post) {
				y = svf_lp (&ch->post, y, post_a1, post_a2, post_a3);
			} else {
				svf_track (&ch->post, y);
			}

			out[c][i] = (mix >= 1.f) ? y : dry + mix * (y - dry);
		}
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
	HXR_URI,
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
