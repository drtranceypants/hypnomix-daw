/*
 * Hypnomix Drive: 4x oversampled asymmetric waveshaper (Overdrive, Distortion, Fuzz)
 * with input band-pass, 1 kHz tilt tone, post-shaper dynamics compression, DC blocker,
 * safety knee, and phase-aligned Dry/Wet mix.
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
#include <stdlib.h>
#include <string.h>

#ifdef HAVE_LV2_1_18_6
#include <lv2/core/lv2.h>
#else
#include <lv2/lv2plug.in/ns/lv2core/lv2.h>
#endif

#define HXD_URI "urn:hypnomix:drive"

#define OS          4
#define NTAPS       193
#define CENTER      ((NTAPS - 1) / 2)   /* 96 */
#define NB          ((NTAPS - 1) / OS)  /* 48 */
#define LATENCY     NB                  /* 48 base-rate samples */
#define QL          (NB + 1)
#define KAISER_BETA 7.5
#define XFADE_MS    10.0
#define DC_HZ       3.0
#define TILT_HZ     1000.0
#define CLIP        0.8413951f          /* -1.5 dBFS */
#define KNEE        0.9f                /* -0.92 dBFS safety knee */
#define COMP_THRESH 0.1258925f          /* -18 dBFS */

typedef enum {
	HXD_DRIVE = 0,
	HXD_TONE,
	HXD_BAND_LOW,
	HXD_BAND_HIGH,
	HXD_TYPE,
	HXD_DYNAMICS,
	HXD_OUTPUT,
	HXD_MIX,
	HXD_ENABLE,
	HXD_LATENCY,
	HXD_INL,
	HXD_INR,
	HXD_OUTL,
	HXD_OUTR,
} PortIndex;

typedef enum {
	TYPE_OVERDRIVE = 0,
	TYPE_DISTORTION,
	TYPE_FUZZ,
} DriveType;

typedef struct {
	double ic1eq;
	double ic2eq;
} Svf2;

typedef struct {
	/* input band-pass filters */
	Svf2   hp;
	Svf2   lp;
	/* 4x oversampler rings */
	float  xin[2 * NB];
	int    xpos;
	float  q[OS][2 * QL];
	int    qpos;
	/* dry delay line */
	float  dry[LATENCY];
	int    dpos;
	/* DC blocker */
	double dc_x1, dc_y1;
	/* 1st-order tilt filter state */
	double tilt_lp;
	/* post-shaper dynamics envelope */
	float  env;
} Channel;

typedef struct {
	float* port[HXD_OUTR + 1];

	double rate;
	float  a_smooth;
	double dc_r;
	double tilt_a;
	float  comp_att;
	float  comp_rel;

	float  up0;
	float  up[OS][NB];
	float  down0;
	float  down[OS][NB];

	Channel ch[2];

	float  drive, tone, dyn, out, mix;
	int    type, prev_type;
	int    xfade, xfade_len;
	bool   initialized;
} HxDrive;

static double
bessel_i0 (double x)
{
	double sum = 1.0, term = 1.0;
	for (int k = 1; k < 60; ++k) {
		term *= (x / (2.0 * k)) * (x / (2.0 * k));
		sum += term;
		if (term < 1e-14 * sum) break;
	}
	return sum;
}

static void
design_filter (HxDrive* self)
{
	double h[NTAPS];
	const double fc  = 0.5 / OS;
	const double i0b = bessel_i0 (KAISER_BETA);
	double sum = 0.0;
	for (int k = 0; k < NTAPS; ++k) {
		const int    m = k - CENTER;
		const double t = m;
		double s;
		if (m == 0) {
			s = 2.0 * fc;
		} else if (m % OS == 0) {
			s = 0.0;
		} else {
			s = sin (2.0 * M_PI * fc * t) / (M_PI * t);
		}
		const double r = t / CENTER;
		const double w = bessel_i0 (KAISER_BETA * sqrt (fmax (0.0, 1.0 - r * r))) / i0b;
		h[k] = s * w;
		sum += h[k];
	}
	for (int k = 0; k < NTAPS; ++k) {
		h[k] /= sum;
	}
	self->up0   = (float)(OS * h[CENTER]);
	self->down0 = (float)h[CENTER];
	for (int p = 0; p < OS; ++p) {
		for (int j = 0; j < NB; ++j) {
			const int k = OS * j + p;
			self->up[p][j]   = (p > 0) ? (float)(OS * h[k]) : 0.f;
			self->down[p][j] = (p > 0) ? (float)h[k] : 0.f;
		}
	}
}

static inline float
clampf (float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static inline float
db_to_gain (float db)
{
	return powf (10.f, 0.05f * db);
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
	const double k = M_SQRT2;
	*a1 = 1.0 / (1.0 + g * (g + k));
	*a2 = g * (*a1);
	*a3 = g * (*a2);
}

static inline float
svf_hp (Svf2* s, float x, double a1, double a2, double a3)
{
	const double v0 = (double)x;
	const double v3 = v0 - s->ic2eq;
	const double v1 = a1 * s->ic1eq + a2 * v3;
	const double v2 = s->ic2eq + a2 * s->ic1eq + a3 * v3;
	s->ic1eq = 2.0 * v1 - s->ic1eq;
	s->ic2eq = 2.0 * v2 - s->ic2eq;
	if (fabs (s->ic1eq) < 1e-30) s->ic1eq = 0.0;
	if (fabs (s->ic2eq) < 1e-30) s->ic2eq = 0.0;
	return (float)(v0 - M_SQRT2 * v1 - v2);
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

/* Three asymmetric waveshapers (all C1-smooth at 0, bounded by +-CLIP) */
static inline float
shape (int type, float u)
{
	switch (type) {
	case TYPE_DISTORTION: {
		/* Asymmetric steeper knee (diode-style) */
		const float pos_c = CLIP;
		const float neg_c = 0.62f * CLIP;
		if (u >= 0.f) {
			return pos_c * tanhf (1.8f * u / pos_c);
		}
		return neg_c * tanhf (1.8f * u / neg_c);
	}
	case TYPE_FUZZ: {
		/* Smooth asymmetric rectified bias + high-gain asymmetric saturation */
		const float bias = 0.35f * (sqrtf (u * u + 0.02f) - 0.14142136f);
		const float b = u + bias;
		const float pos_c = CLIP;
		const float neg_c = 0.50f * CLIP;
		if (b >= 0.f) {
			return pos_c * tanhf (2.8f * b / pos_c);
		}
		return neg_c * tanhf (2.8f * b / neg_c);
	}
	default: {
		/* Overdrive: warm tube-style asymmetric soft clip */
		const float pos_c = CLIP;
		const float neg_c = 0.72f * CLIP;
		if (u >= 0.f) {
			return pos_c * tanhf (u / pos_c);
		}
		return neg_c * tanhf (u / neg_c);
	}
	}
}

static inline float
safety (float y)
{
	const float a = fabsf (y);
	if (a <= KNEE) {
		return y;
	}
	const float b = KNEE + 0.999f * (1.f - KNEE) * tanhf ((a - KNEE) / (1.f - KNEE));
	return y < 0.f ? -b : b;
}

static inline int
type_of (float v)
{
	const int t = (int)lrintf (v);
	return t < TYPE_OVERDRIVE ? TYPE_OVERDRIVE : (t > TYPE_FUZZ ? TYPE_FUZZ : t);
}

static inline float
dot (const float* a, const float* b)
{
	float s0 = 0.f, s1 = 0.f, s2 = 0.f, s3 = 0.f;
	for (int j = 0; j < NB; j += 4) {
		s0 += a[j] * b[j];
		s1 += a[j + 1] * b[j + 1];
		s2 += a[j + 2] * b[j + 2];
		s3 += a[j + 3] * b[j + 3];
	}
	return (s0 + s1) + (s2 + s3);
}

static inline float
oversample (HxDrive* self, Channel* c, float x, float drive, int t1, int t2, float w2)
{
	c->xpos = (c->xpos == 0) ? NB - 1 : c->xpos - 1;
	c->xin[c->xpos] = x;
	c->xin[c->xpos + NB] = x;
	const float* xw = &c->xin[c->xpos];

	c->qpos = (c->qpos == 0) ? QL - 1 : c->qpos - 1;
	for (int p = 0; p < OS; ++p) {
		const float v = (p == 0) ? self->up0 * xw[NB / 2] : dot (self->up[p], xw);
		const float u = v * drive;
		float y = shape (t1, u);
		if (w2 > 0.f) {
			y += w2 * (shape (t2, u) - y);
		}
		c->q[p][c->qpos] = y;
		c->q[p][c->qpos + QL] = y;
	}
	float acc = self->down0 * c->q[0][c->qpos + NB / 2];
	for (int p = 1; p < OS; ++p) {
		acc += dot (self->down[p], &c->q[OS - p][c->qpos + 1]);
	}
	return acc;
}

static LV2_Handle
instantiate (const LV2_Descriptor*     descriptor,
             double                    rate,
             const char*               bundle_path,
             const LV2_Feature* const* features)
{
	HxDrive* self = (HxDrive*)calloc (1, sizeof (HxDrive));
	if (!self) {
		return NULL;
	}
	self->rate      = rate;
	self->a_smooth  = (float)(1.0 - exp (-1.0 / (0.020 * rate)));
	self->dc_r      = 1.0 - 2.0 * M_PI * DC_HZ / rate;
	self->tilt_a    = 1.0 - exp (-2.0 * M_PI * TILT_HZ / rate);
	self->comp_att  = (float)(1.0 - exp (-1.0 / (0.005 * rate)));
	self->comp_rel  = (float)(1.0 - exp (-1.0 / (0.080 * rate)));
	self->xfade_len = (int)(XFADE_MS * 1e-3 * rate);
	if (self->xfade_len < 1) self->xfade_len = 1;
	design_filter (self);
	return (LV2_Handle)self;
}

static void
connect_port (LV2_Handle instance, uint32_t port, void* data)
{
	HxDrive* self = (HxDrive*)instance;
	if (port <= HXD_OUTR) {
		self->port[port] = (float*)data;
	}
}

static void
activate (LV2_Handle instance)
{
	HxDrive* self = (HxDrive*)instance;
	memset (self->ch, 0, sizeof (self->ch));
	self->initialized = false;
	if (self->port[HXD_LATENCY]) {
		*self->port[HXD_LATENCY] = LATENCY;
	}
}

static void
run (LV2_Handle instance, uint32_t n_samples)
{
	HxDrive* self = (HxDrive*)instance;
	float* const* P = self->port;

	const bool  enabled = *P[HXD_ENABLE] > 0.f;
	const float drive_t = db_to_gain (clampf (*P[HXD_DRIVE], 0.f, 48.f));
	const float tone_t  = clampf (*P[HXD_TONE], -12.f, 12.f);
	const float band_lo = clampf (*P[HXD_BAND_LOW], 20.f, 2000.f);
	const float band_hi = clampf (*P[HXD_BAND_HIGH], 500.f, 20000.f);
	const int   type_t  = type_of (*P[HXD_TYPE]);
	const float dyn_t   = clampf (*P[HXD_DYNAMICS] * 0.01f, 0.f, 1.f);
	const float out_t   = enabled ? db_to_gain (clampf (*P[HXD_OUTPUT], -36.f, 12.f)) : 1.f;
	const float mix_t   = enabled ? clampf (*P[HXD_MIX] * 0.01f, 0.f, 1.f) : 0.f;

	if (!self->initialized) {
		self->drive = drive_t;
		self->tone  = tone_t;
		self->dyn   = dyn_t;
		self->out   = out_t;
		self->mix   = mix_t;
		self->type  = self->prev_type = type_t;
		self->xfade = 0;
		self->initialized = true;
	}
	if (type_t != self->type && self->xfade == 0) {
		self->prev_type = self->type;
		self->type = type_t;
		self->xfade = self->xfade_len;
	}

	const bool use_hp = band_lo > 20.5f;
	const bool use_lp = band_hi < 19990.f;
	double hp_a1 = 0, hp_a2 = 0, hp_a3 = 0;
	double lp_a1 = 0, lp_a2 = 0, lp_a3 = 0;
	if (use_hp) {
		svf_coeffs ((double)band_lo, self->rate, &hp_a1, &hp_a2, &hp_a3);
	}
	if (use_lp) {
		svf_coeffs ((double)band_hi, self->rate, &lp_a1, &lp_a2, &lp_a3);
	}

	const float a = self->a_smooth;
	const float* in[2]  = { P[HXD_INL], P[HXD_INR] };
	float*       out[2] = { P[HXD_OUTL], P[HXD_OUTR] };

	for (uint32_t i = 0; i < n_samples; ++i) {
		self->drive = smooth_to (self->drive, drive_t, a);
		self->tone  = smooth_to (self->tone, tone_t, a);
		self->dyn   = smooth_to (self->dyn, dyn_t, a);
		self->out   = smooth_to (self->out, out_t, a);
		self->mix   = smooth_to (self->mix, mix_t, a);

		int   t1 = self->type, t2 = self->type;
		float w2 = 0.f;
		if (self->xfade > 0) {
			t1 = self->prev_type;
			w2 = 1.f - (float)self->xfade / (float)self->xfade_len;
			--self->xfade;
		}

		const float drive = self->drive;
		const float tone  = self->tone;
		const float dyn   = self->dyn;
		const float og    = self->out;
		const float mix   = self->mix;

		const double g_hi = (tone == 0.f) ? 1.0 : pow (10.0, (double)tone / 40.0);
		const double g_lo = (tone == 0.f) ? 1.0 : pow (10.0, -(double)tone / 40.0);

		for (int c = 0; c < 2; ++c) {
			Channel*    ch = &self->ch[c];
			const float x  = in[c][i];
			const float d  = ch->dry[ch->dpos];
			ch->dry[ch->dpos] = x;
			ch->dpos = (ch->dpos + 1 == LATENCY) ? 0 : ch->dpos + 1;

			float bp = x;
			/* a band filter that is off keeps the state it would settle to, so switching it on does not click */
			if (use_hp) {
				bp = svf_hp (&ch->hp, bp, hp_a1, hp_a2, hp_a3);
			} else {
				ch->hp.ic1eq = 0.0;
				ch->hp.ic2eq = 0.0;
			}
			if (use_lp) {
				bp = svf_lp (&ch->lp, bp, lp_a1, lp_a2, lp_a3);
			} else {
				ch->lp.ic1eq = 0.0;
				ch->lp.ic2eq = (double)bp;
			}

			if (mix > 0.f) {
				const float w = oversample (self, ch, bp, drive, t1, t2, w2);
				/* DC blocker */
				double yd = (double)w - ch->dc_x1 + self->dc_r * ch->dc_y1;
				if (fabs (yd) < 1e-30) yd = 0.0;
				ch->dc_x1 = w;
				ch->dc_y1 = yd;

				/* 1 kHz tilt tone */
				ch->tilt_lp += self->tilt_a * (yd - ch->tilt_lp);
				if (fabs (ch->tilt_lp) < 1e-30) ch->tilt_lp = 0.0;
				const double tilt_hp = yd - ch->tilt_lp;
				float wet = (tone == 0.f) ? (float)yd : (float)(ch->tilt_lp * g_lo + tilt_hp * g_hi);

				/* Post-shaper dynamics (4:1 feed-forward compression scaled by dyn) */
				if (dyn > 0.f) {
					const float level = fabsf (wet);
					const float ca = (level > ch->env) ? self->comp_att : self->comp_rel;
					ch->env += ca * (level - ch->env);
					if (ch->env < 1e-15f) ch->env = 0.f; /* no denormals after silence */
					if (ch->env > COMP_THRESH) {
						const float over = ch->env / COMP_THRESH;
						const float gr = powf (over, -0.75f * dyn);
						wet *= gr;
					}
				} else {
					ch->env = 0.f;
				}

				wet = safety (wet);
				const float y = (mix >= 1.f) ? wet : d + mix * (wet - d);
				out[c][i] = (og == 1.f) ? y : y * og;
			} else {
				(void) oversample (self, ch, bp, drive, t1, t2, w2);
				ch->dc_x1 = 0.0;
				ch->dc_y1 = 0.0;
				ch->tilt_lp = 0.0;
				ch->env = 0.f;
				out[c][i] = (og == 1.f) ? d : d * og;
			}
		}
	}
	*P[HXD_LATENCY] = LATENCY;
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
