/*
 * Hypnomix Saturator: drive into a soft-sine, analog-style or hard clipping curve, 4x oversampled.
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
 * How it works (per channel):
 *
 * 1. Upsample 4x: zero stuffing and a linear-phase low-pass FIR (NTAPS = 193 taps at the 4x rate, a Kaiser
 *    windowed sinc, beta 7.5, cut-off at the original Nyquist), run as four polyphase branches. The cut-off is
 *    exactly a quarter of the 4x band, so every 4th tap from the centre is zero: branch 0 is the centre tap
 *    alone and branches 1-3 have 48 taps each.
 * 2. Drive (dB) and the curve at the 4x rate, where the harmonics the curve makes up to 4x Nyquist have room
 *    (C = -1.5 dBFS, the level the curves saturate at):
 *      Soft Sine    y = C sin(u / C) for |u| < C pi/2, else +-C (smooth, rounded; the gentlest)
 *      Analog Clip  y = C tanh(u / C)
 *      Hard Clip    y = clamp(u, -C, C)
 *    All three have unity gain for small signals.
 * 3. The same FIR again, and every 4th sample kept (decimation, polyphase too): harmonics above the original
 *    Nyquist are removed before they can fold back (alias) into the audio band.
 * 4. A 3 Hz DC blocker on the saturated (wet) signal: clipping an asymmetric waveform shifts its mean.
 * 5. Band-limiting a clipped wave makes its peaks ring over the clip level (Gibbs: up to about +1.4 dB for a
 *    fully squared sine), which is why C sits 1.5 dB under full scale. A safety knee backs that up: above
 *    0.9 (-0.92 dBFS) the wet signal bends smoothly toward 0 dBFS and never reaches it; below, it is untouched.
 * 6. Mix: wet against the dry input delayed by the same latency (so they add in phase), then Output gain.
 *
 * Latency: (NTAPS - 1) / 4 = 48 samples at every sample rate, reported to the host. Mix 0 % with Output 0 dB
 * is the input delayed by exactly 48 samples, bit for bit. Drive, Output and Mix are smoothed (20 ms); a curve
 * change crossfades over 10 ms. With Mix 100 % and Output 0 dB the output stays under 0 dBFS at any Drive.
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

#define HXS_URI "urn:hypnomix:saturator"

#define OS      4                    /* oversampling factor */
#define NTAPS   193                  /* FIR length at the 4x rate */
#define CENTER  ((NTAPS - 1) / 2)    /* 96: the FIR's centre tap, OS * 24 */
#define NB      ((NTAPS - 1) / OS)   /* 48 taps in each of branches 1-3 */
#define LATENCY NB                   /* 48 base-rate samples: 2 * 96 at the 4x rate */
#define QL      (NB + 1)             /* per-phase history of the 4x signal (base-rate steps n .. n-48) */
#define KAISER_BETA 7.5
#define XFADE_MS 10.0
#define DC_HZ    3.0
#define CLIP     0.8413951f          /* -1.5 dBFS: where the curves saturate */
#define KNEE     0.9f                /* the safety knee starts here (-0.92 dBFS) */

typedef enum {
	HXS_DRIVE = 0,
	HXS_CURVE,
	HXS_OUTPUT,
	HXS_MIX,
	HXS_ENABLE,
	HXS_LATENCY,
	HXS_INL,
	HXS_INR,
	HXS_OUTL,
	HXS_OUTR,
} PortIndex;

typedef enum {
	CURVE_SOFT_SINE = 0,
	CURVE_ANALOG,
	CURVE_HARD,
} Curve;

typedef struct {
	/* input history (base rate), newest first, doubled ring so a window is always contiguous */
	float  xin[2 * NB];
	int    xpos;
	/* the saturated 4x signal, one ring per phase (base-rate steps, newest first), doubled */
	float  q[OS][2 * QL];
	int    qpos;
	/* the dry input delayed by LATENCY */
	float  dry[LATENCY];
	int    dpos;
	/* DC blocker */
	double dc_x1, dc_y1;
} Channel;

typedef struct {
	float* port[HXS_OUTR + 1];

	double rate;
	float  a_smooth;        /* one-pole coefficient for 20 ms */
	double dc_r;            /* DC blocker pole */

	float  up0;             /* branch 0 of the interpolator: the centre tap (times OS for the zero stuffing) */
	float  up[OS][NB];      /* branches 1-3: up[p][j] = OS h[OS j + p] applies to x[n - j] */
	float  down0;           /* the decimator's centre tap h[CENTER], on phase 0 of step n - 24 */
	float  down[OS][NB];    /* down[p][j] = h[OS j + p] applies to phase OS - p of step n - 1 - j */

	Channel ch[2];

	float  drive, out, mix; /* smoothed linear gains, mix 0..1 */
	int    curve, prev_curve;
	int    xfade, xfade_len; /* curve crossfade countdown (base-rate samples) */
	bool   initialized;
} HxSaturator;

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
design_filter (HxSaturator* self)
{
	/* low-pass at the base-rate Nyquist: cut-off 1/(2 OS) cycles per 4x sample, unity DC gain */
	double h[NTAPS];
	const double fc  = 0.5 / OS;
	const double i0b = bessel_i0 (KAISER_BETA);
	double sum = 0;
	for (int k = 0; k < NTAPS; ++k) {
		const int    m = k - CENTER;
		const double t = m;
		double s;
		if (m == 0) {
			s = 2.0 * fc;
		} else if (m % OS == 0) {
			s = 0.0;                     /* sin (pi m / OS) = 0 exactly: the zeros the polyphase form skips */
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

static LV2_Handle
instantiate (const LV2_Descriptor*     descriptor,
             double                    rate,
             const char*               bundle_path,
             const LV2_Feature* const* features)
{
	HxSaturator* self = (HxSaturator*)calloc (1, sizeof (HxSaturator));
	if (!self) {
		return NULL;
	}
	self->rate     = rate;
	self->a_smooth = (float)(1.0 - exp (-1.0 / (0.020 * rate)));
	self->dc_r     = 1.0 - 2.0 * M_PI * DC_HZ / rate;
	self->xfade_len = (int)(XFADE_MS * 1e-3 * rate);
	if (self->xfade_len < 1) self->xfade_len = 1;
	design_filter (self);
	return (LV2_Handle)self;
}

static void
connect_port (LV2_Handle instance, uint32_t port, void* data)
{
	HxSaturator* self = (HxSaturator*)instance;
	if (port <= HXS_OUTR) {
		self->port[port] = (float*)data;
	}
}

static void
activate (LV2_Handle instance)
{
	HxSaturator* self = (HxSaturator*)instance;
	memset (self->ch, 0, sizeof (self->ch));
	self->initialized = false;
	if (self->port[HXS_LATENCY]) {
		*self->port[HXS_LATENCY] = LATENCY;
	}
}

static inline float
shape (int curve, float u)
{
	switch (curve) {
	case CURVE_ANALOG:
		return CLIP * tanhf (u * (1.f / CLIP));
	case CURVE_HARD:
		return u > CLIP ? CLIP : (u < -CLIP ? -CLIP : u);
	default:
		if (u >= CLIP * (float)M_PI_2) return CLIP;
		if (u <= -CLIP * (float)M_PI_2) return -CLIP;
		return CLIP * sinf (u * (1.f / CLIP));
	}
}

/* the wet signal's safety knee: unchanged up to KNEE, then a tanh bend that approaches 1 and never reaches it */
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
curve_of (float v)
{
	const int c = (int)lrintf (v);
	return c < CURVE_SOFT_SINE ? CURVE_SOFT_SINE : (c > CURVE_HARD ? CURVE_HARD : c);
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

static inline float
dot (const float* a, const float* b)
{
	/* four partial sums: vectorises without -ffast-math */
	float s0 = 0.f, s1 = 0.f, s2 = 0.f, s3 = 0.f;
	for (int j = 0; j < NB; j += 4) {
		s0 += a[j] * b[j];
		s1 += a[j + 1] * b[j + 1];
		s2 += a[j + 2] * b[j + 2];
		s3 += a[j + 3] * b[j + 3];
	}
	return (s0 + s1) + (s2 + s3);
}

/* one base-rate sample through upsampler, curve (crossfaded toward curve2 by w2 > 0) and decimator */
static inline float
oversample (HxSaturator* self, Channel* c, float x, float drive, int curve, int curve2, float w2)
{
	c->xpos = (c->xpos == 0) ? NB - 1 : c->xpos - 1;
	c->xin[c->xpos] = x;
	c->xin[c->xpos + NB] = x;
	const float* xw = &c->xin[c->xpos];      /* xw[j] = x[n - j] */

	c->qpos = (c->qpos == 0) ? QL - 1 : c->qpos - 1;
	for (int p = 0; p < OS; ++p) {
		const float v = (p == 0) ? self->up0 * xw[NB / 2] : dot (self->up[p], xw);
		const float u = v * drive;
		float y = shape (curve, u);
		if (w2 > 0.f) {
			y += w2 * (shape (curve2, u) - y);
		}
		c->q[p][c->qpos] = y;
		c->q[p][c->qpos + QL] = y;
	}
	/* y[n] = sum_k h[k] s[4n - k]: k = 4j is phase 0 of step n - j (only the centre, j = 24, is not zero);
	 * k = 4j + p (p = 1..3) is phase 4 - p of step n - 1 - j */
	float acc = self->down0 * c->q[0][c->qpos + NB / 2];
	for (int p = 1; p < OS; ++p) {
		acc += dot (self->down[p], &c->q[OS - p][c->qpos + 1]);
	}
	return acc;
}

static void
run (LV2_Handle instance, uint32_t n_samples)
{
	HxSaturator* self = (HxSaturator*)instance;
	float* const* P = self->port;

	const bool  enabled = *P[HXS_ENABLE] > 0.f;
	const float drive_t = db_to_gain (*P[HXS_DRIVE]);
	const float out_t   = enabled ? db_to_gain (*P[HXS_OUTPUT]) : 1.f;
	float mix_t = enabled ? *P[HXS_MIX] * 0.01f : 0.f;
	mix_t = mix_t < 0.f ? 0.f : (mix_t > 1.f ? 1.f : mix_t);
	const int curve_t = curve_of (*P[HXS_CURVE]);

	if (!self->initialized) {
		self->drive = drive_t;
		self->out   = out_t;
		self->mix   = mix_t;
		self->curve = self->prev_curve = curve_t;
		self->xfade = 0;
		self->initialized = true;
	}
	if (curve_t != self->curve && self->xfade == 0) {
		self->prev_curve = self->curve;
		self->curve = curve_t;
		self->xfade = self->xfade_len;
	}

	const float a = self->a_smooth;
	const float* in[2]  = { P[HXS_INL], P[HXS_INR] };
	float*       out[2] = { P[HXS_OUTL], P[HXS_OUTR] };

	for (uint32_t i = 0; i < n_samples; ++i) {
		self->drive = smooth_to (self->drive, drive_t, a);
		self->out   = smooth_to (self->out, out_t, a);
		self->mix   = smooth_to (self->mix, mix_t, a);
		/* during a curve change: from the previous curve (weight 1 - w) to the new one */
		int   c1 = self->curve, c2 = self->curve;
		float w2 = 0.f;
		if (self->xfade > 0) {
			c1 = self->prev_curve;
			w2 = 1.f - (float)self->xfade / (float)self->xfade_len;
			--self->xfade;
		}
		const float drive = self->drive, og = self->out, mix = self->mix;

		for (int c = 0; c < 2; ++c) {
			Channel*    ch = &self->ch[c];
			const float x  = in[c][i];
			/* the dry signal, delayed to line up with the oversampled path */
			const float d  = ch->dry[ch->dpos];
			ch->dry[ch->dpos] = x;
			ch->dpos = (ch->dpos + 1 == LATENCY) ? 0 : ch->dpos + 1;

			float y;
			if (mix > 0.f) {
				const float w = oversample (self, ch, x, drive, c1, c2, w2);
				/* DC blocker: y[n] = w[n] - w[n-1] + R y[n-1] */
				double yd = (double)w - ch->dc_x1 + self->dc_r * ch->dc_y1;
				if (fabs (yd) < 1e-30) yd = 0.0;
				ch->dc_x1 = w;
				ch->dc_y1 = yd;
				const float wet = safety ((float)yd);
				y = (mix >= 1.f) ? wet : d + mix * (wet - d);
			} else {
				/* fully dry: keep the oversampler's history current so turning Mix up is seamless */
				(void) oversample (self, ch, x, drive, c1, c2, w2);
				ch->dc_x1 = 0.0;
				ch->dc_y1 = 0.0;
				y = d;
			}
			out[c][i] = (og == 1.f) ? y : y * og;
		}
	}
	*P[HXS_LATENCY] = LATENCY;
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
	HXS_URI,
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
