/*
 * Hypnomix Utility: gain, width, mono, bass mono, polarity, DC filter, balance, mute.
 * Like Live's Utility. Zero latency, every control smoothed (no zipper noise).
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
 * Signal flow, per sample:
 *   polarity L/R -> DC filter (5 Hz, 1st order) -> mid/side
 *   -> bass mono: side through a Linkwitz-Riley 4th-order high-pass at the crossover, mid through the
 *      matching 2nd-order all-pass (LP4 + HP4 = AP2), so above the crossover mid and side get the SAME
 *      phase shift: the stereo image of the highs is untouched (magnitude exactly flat, phase = one all-pass
 *      shared by L and R); below it the side is removed (24 dB/oct)
 *   -> width (side x 0..2; Mono = width 0, which gives L == R exactly)
 *   -> balance -> gain -> mute
 * Switches (mono, bass mono, DC, polarity, mute, enable) crossfade over ~10 ms instead of jumping.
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

#define HXU_URI "urn:hypnomix:utility"

typedef enum {
	HXU_GAIN = 0,
	HXU_WIDTH,
	HXU_MONO,
	HXU_BASSMONO,
	HXU_BASSFREQ,
	HXU_PHASEL,
	HXU_PHASER,
	HXU_DC,
	HXU_MUTE,
	HXU_BALANCE,
	HXU_ENABLE,
	HXU_INL,
	HXU_INR,
	HXU_OUTL,
	HXU_OUTR,
} PortIndex;

/* transposed direct form II biquad, double precision */
typedef struct {
	double b0, b1, b2, a1, a2;
	double z1, z2;
} Biquad;

static inline double
bq_run (Biquad* f, const double x)
{
	const double y = f->b0 * x + f->z1;
	f->z1 = f->b1 * x - f->a1 * y + f->z2;
	f->z2 = f->b2 * x - f->a2 * y;
	return y;
}

static void
bq_reset (Biquad* f)
{
	f->z1 = f->z2 = 0;
}

static void
bq_protect (Biquad* f)
{
	if (!isfinite (f->z1) || !isfinite (f->z2)) {
		bq_reset (f);
	}
}

/* RBJ cookbook, Q = 1/sqrt(2): Butterworth low-pass and the matching all-pass.
 * Both come from the same bilinear transform, so LP^2 + HP^2 == AP holds exactly in the digital domain. */
static void
bq_lowpass (Biquad* f, double fc, double rate)
{
	const double w0 = 2.0 * M_PI * fc / rate;
	const double alpha = sin (w0) / (2.0 * M_SQRT1_2);
	const double c = cos (w0);
	const double a0 = 1.0 + alpha;
	f->b0 = (1.0 - c) / 2.0 / a0;
	f->b1 = (1.0 - c) / a0;
	f->b2 = f->b0;
	f->a1 = -2.0 * c / a0;
	f->a2 = (1.0 - alpha) / a0;
}

static void
bq_allpass (Biquad* f, double fc, double rate)
{
	const double w0 = 2.0 * M_PI * fc / rate;
	const double alpha = sin (w0) / (2.0 * M_SQRT1_2);
	const double c = cos (w0);
	const double a0 = 1.0 + alpha;
	f->b0 = (1.0 - alpha) / a0;
	f->b1 = -2.0 * c / a0;
	f->b2 = 1.0;
	f->a1 = f->b1;
	f->a2 = f->b0;
}

typedef struct {
	float* port[HXU_OUTR + 1];

	double rate;
	double a_smooth; /* one-pole smoothing coefficient, ~10 ms */

	/* smoothed values */
	double g_l, g_r;   /* gain * balance * mute */
	double pol_l, pol_r;
	double side;       /* width factor 0..2 */
	double bm;         /* bass mono mix 0..1 */
	double dc;         /* DC filter mix 0..1 */
	double en;         /* enable mix 0..1 */
	double fc;         /* crossover, smoothed per block (log domain) */
	double fc_set;     /* crossover the filters are designed for */

	/* DC blockers */
	double dc_r;
	double dcx[2], dcy[2];

	/* bass mono filters */
	Biquad lp1, lp2; /* side LP4 = two Butterworth LP2 */
	Biquad ap_s;     /* side all-pass */
	Biquad ap_m;     /* mid all-pass */
} HxUtility;

static inline double
db_to_coeff (double db)
{
	return db <= -70.0 ? 0.0 : pow (10.0, 0.05 * db);
}

static inline float
clampf (float v, float lo, float hi)
{
	if (!(v >= lo)) return lo; /* also catches NaN */
	return v > hi ? hi : v;
}

static void
design (HxUtility* self, double fc)
{
	bq_lowpass (&self->lp1, fc, self->rate);
	self->lp2.b0 = self->lp1.b0; self->lp2.b1 = self->lp1.b1; self->lp2.b2 = self->lp1.b2;
	self->lp2.a1 = self->lp1.a1; self->lp2.a2 = self->lp1.a2;
	bq_allpass (&self->ap_s, fc, self->rate);
	self->ap_m.b0 = self->ap_s.b0; self->ap_m.b1 = self->ap_s.b1; self->ap_m.b2 = self->ap_s.b2;
	self->ap_m.a1 = self->ap_s.a1; self->ap_m.a2 = self->ap_s.a2;
	self->fc_set = fc;
}

/* targets from the control ports */
typedef struct {
	double g_l, g_r, pol_l, pol_r, side, bm, dc, en, fc;
} Targets;

static void
targets (HxUtility* self, Targets* t)
{
	float* const* p = self->port;
	const double gain  = db_to_coeff (clampf (*p[HXU_GAIN], -70.f, 35.f));
	const double bal   = clampf (*p[HXU_BALANCE], -100.f, 100.f) / 100.0;
	const double mute  = *p[HXU_MUTE] > 0.5f ? 0.0 : 1.0;
	t->g_l   = gain * mute * (bal > 0 ? 1.0 - bal : 1.0);
	t->g_r   = gain * mute * (bal < 0 ? 1.0 + bal : 1.0);
	t->pol_l = *p[HXU_PHASEL] > 0.5f ? -1.0 : 1.0;
	t->pol_r = *p[HXU_PHASER] > 0.5f ? -1.0 : 1.0;
	t->side  = *p[HXU_MONO] > 0.5f ? 0.0 : clampf (*p[HXU_WIDTH], 0.f, 200.f) / 100.0;
	t->bm    = *p[HXU_BASSMONO] > 0.5f ? 1.0 : 0.0;
	t->dc    = *p[HXU_DC] > 0.5f ? 1.0 : 0.0;
	t->en    = *p[HXU_ENABLE] > 0.5f ? 1.0 : 0.0;
	t->fc    = clampf (*p[HXU_BASSFREQ], 20.f, 500.f);
}

static void
snap (HxUtility* self, const Targets* t)
{
	self->g_l = t->g_l; self->g_r = t->g_r;
	self->pol_l = t->pol_l; self->pol_r = t->pol_r;
	self->side = t->side; self->bm = t->bm; self->dc = t->dc; self->en = t->en;
	self->fc = t->fc;
}

static LV2_Handle
instantiate (const LV2_Descriptor*     descriptor,
             double                    rate,
             const char*               bundle_path,
             const LV2_Feature* const* features)
{
	HxUtility* self = (HxUtility*)calloc (1, sizeof (HxUtility));
	if (!self) {
		return NULL;
	}
	self->rate     = rate;
	self->a_smooth = 1.0 - exp (-1.0 / (0.010 * rate));
	self->dc_r     = exp (-2.0 * M_PI * 5.0 / rate);
	self->fc       = 120.0;
	design (self, 120.0);
	self->en       = -1; /* not yet initialised: the first run() snaps to the controls */
	return (LV2_Handle)self;
}

static void
connect_port (LV2_Handle instance, uint32_t port, void* data)
{
	HxUtility* self = (HxUtility*)instance;
	if (port <= HXU_OUTR) {
		self->port[port] = (float*)data;
	}
}

static void
activate (LV2_Handle instance)
{
	HxUtility* self = (HxUtility*)instance;
	bq_reset (&self->lp1); bq_reset (&self->lp2); bq_reset (&self->ap_s); bq_reset (&self->ap_m);
	self->dcx[0] = self->dcx[1] = self->dcy[0] = self->dcy[1] = 0;
	self->en = -1;
}

/* one-pole step that lands exactly on the target (so width 0 is exact mono, gain 0 dB exact unity) */
static inline double
approach (double cur, double target, double a)
{
	const double d = target - cur;
	if (fabs (d) < 1e-7) {
		return target;
	}
	return cur + a * d;
}

static void
run (LV2_Handle instance, uint32_t n_samples)
{
	HxUtility* self = (HxUtility*)instance;
	float* const* p = self->port;

	const float* const in_l  = p[HXU_INL];
	const float* const in_r  = p[HXU_INR];
	float* const       out_l = p[HXU_OUTL];
	float* const       out_r = p[HXU_OUTR];

	Targets t;
	targets (self, &t);
	if (self->en < 0) {
		snap (self, &t);
		design (self, self->fc);
	}

	/* crossover: glide in the log domain once per block, redesign when it moved */
	if (self->fc != t.fc) {
		const double k = 1.0 - exp (-(double)n_samples / (0.030 * self->rate));
		double lf = log (self->fc) + k * (log (t.fc) - log (self->fc));
		self->fc = fabs (lf - log (t.fc)) < 1e-4 ? t.fc : exp (lf);
	}
	if (self->fc != self->fc_set) {
		design (self, self->fc);
	}

	const double a = self->a_smooth;
	const double r = self->dc_r;

	for (uint32_t i = 0; i < n_samples; ++i) {
		self->g_l   = approach (self->g_l, t.g_l, a);
		self->g_r   = approach (self->g_r, t.g_r, a);
		self->pol_l = approach (self->pol_l, t.pol_l, a);
		self->pol_r = approach (self->pol_r, t.pol_r, a);
		self->side  = approach (self->side, t.side, a);
		self->bm    = approach (self->bm, t.bm, a);
		self->dc    = approach (self->dc, t.dc, a);
		self->en    = approach (self->en, t.en, a);

		const double xl = in_l[i];
		const double xr = in_r[i];

		double l = xl * self->pol_l;
		double rr = xr * self->pol_r;

		/* DC blocker, always running so switching it on is seamless */
		const double yl = l - self->dcx[0] + r * self->dcy[0];
		const double yr = rr - self->dcx[1] + r * self->dcy[1];
		self->dcx[0] = l;  self->dcy[0] = yl;
		self->dcx[1] = rr; self->dcy[1] = yr;
		l  += self->dc * (yl - l);
		rr += self->dc * (yr - rr);

		double mid  = 0.5 * (l + rr);
		double side = 0.5 * (l - rr);

		/* bass mono: LR4 high-pass on the side, matching all-pass on the mid */
		const double lp4   = bq_run (&self->lp2, bq_run (&self->lp1, side));
		const double s_ap  = bq_run (&self->ap_s, side);
		const double m_ap  = bq_run (&self->ap_m, mid);
		mid  += self->bm * (m_ap - mid);
		side += self->bm * ((s_ap - lp4) - side);

		side *= self->side;

		double ol = (mid + side) * self->g_l;
		double orr = (mid - side) * self->g_r;

		/* enable: crossfade to the untouched input */
		if (self->en != 1.0) {
			ol  = xl + self->en * (ol - xl);
			orr = xr + self->en * (orr - xr);
		}

		out_l[i] = (float)ol;
		out_r[i] = (float)orr;
	}

	bq_protect (&self->lp1); bq_protect (&self->lp2); bq_protect (&self->ap_s); bq_protect (&self->ap_m);
	if (!isfinite (self->dcy[0]) || !isfinite (self->dcy[1])) {
		self->dcx[0] = self->dcx[1] = self->dcy[0] = self->dcy[1] = 0;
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
	HXU_URI,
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
