/*
 * HypnoMix Multiband: 3-band upward/downward dynamics processor.
 * Two Linkwitz-Riley 24 dB/oct crossovers with all-pass compensation so bands sum flat
 * (magnitude flat, pure all-pass phase). Zero latency, smoothed controls.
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
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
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

#define HXM_URI "urn:hypnomix:multiband"

typedef enum {
	HXM_XOVER_LOW = 0,
	HXM_XOVER_HIGH,
	HXM_AMOUNT,
	HXM_TIME_SCALE,
	HXM_OUTPUT,
	HXM_RMS_MODE,
	HXM_ENABLE,

	HXM_LOW_ABOVE_THRESH,
	HXM_LOW_ABOVE_RATIO,
	HXM_LOW_BELOW_THRESH,
	HXM_LOW_BELOW_RATIO,
	HXM_LOW_ATTACK,
	HXM_LOW_RELEASE,
	HXM_LOW_GAIN,
	HXM_LOW_SOLO,
	HXM_LOW_BYPASS,

	HXM_MID_ABOVE_THRESH,
	HXM_MID_ABOVE_RATIO,
	HXM_MID_BELOW_THRESH,
	HXM_MID_BELOW_RATIO,
	HXM_MID_ATTACK,
	HXM_MID_RELEASE,
	HXM_MID_GAIN,
	HXM_MID_SOLO,
	HXM_MID_BYPASS,

	HXM_HIGH_ABOVE_THRESH,
	HXM_HIGH_ABOVE_RATIO,
	HXM_HIGH_BELOW_THRESH,
	HXM_HIGH_BELOW_RATIO,
	HXM_HIGH_ATTACK,
	HXM_HIGH_RELEASE,
	HXM_HIGH_GAIN,
	HXM_HIGH_SOLO,
	HXM_HIGH_BYPASS,

	HXM_LOW_GR,
	HXM_MID_GR,
	HXM_HIGH_GR,

	HXM_IN_L,
	HXM_IN_R,
	HXM_OUT_L,
	HXM_OUT_R,
	HXM_NUM_PORTS
} PortIndex;

/* Transposed direct form II biquad, double precision */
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
	f->z1 = f->z2 = 0.0;
}

static void
bq_protect (Biquad* f)
{
	if (!isfinite (f->z1) || !isfinite (f->z2)) {
		bq_reset (f);
		return;
	}
	/* flush denormals left by silence */
	if (fabs (f->z1) < 1e-30) f->z1 = 0.0;
	if (fabs (f->z2) < 1e-30) f->z2 = 0.0;
}

static void
bq_copy_coeffs (Biquad* dst, const Biquad* src)
{
	dst->b0 = src->b0;
	dst->b1 = src->b1;
	dst->b2 = src->b2;
	dst->a1 = src->a1;
	dst->a2 = src->a2;
}

/* RBJ cookbook, Q = 1/sqrt(2): Butterworth LP2 and matching AP2.
 * LP2^2 + HP2^2 == AP2 holds exactly in the digital domain. */
static void
bq_lowpass (Biquad* f, double fc, double rate)
{
	const double w0    = 2.0 * M_PI * fc / rate;
	const double alpha = sin (w0) / (2.0 * M_SQRT1_2);
	const double c     = cos (w0);
	const double a0    = 1.0 + alpha;
	f->b0 = (1.0 - c) / 2.0 / a0;
	f->b1 = (1.0 - c) / a0;
	f->b2 = f->b0;
	f->a1 = -2.0 * c / a0;
	f->a2 = (1.0 - alpha) / a0;
}

static void
bq_allpass (Biquad* f, double fc, double rate)
{
	const double w0    = 2.0 * M_PI * fc / rate;
	const double alpha = sin (w0) / (2.0 * M_SQRT1_2);
	const double c     = cos (w0);
	const double a0    = 1.0 + alpha;
	f->b0 = (1.0 - alpha) / a0;
	f->b1 = -2.0 * c / a0;
	f->b2 = 1.0;
	f->a1 = f->b1;
	f->a2 = f->b0;
}

/* 3-band LR4 crossover for one channel:
 *   low_raw = LP4(f1, x)
 *   hi1     = AP2(f1, x) - low_raw
 *   mid     = LP4(f2, hi1)
 *   high    = AP2(f2, hi1) - mid
 *   low     = AP2(f2, low_raw)
 * Sum: low + mid + high == AP2(f2, AP2(f1, x)) (flat magnitude, all-pass phase).
 */
typedef struct {
	Biquad lp1a, lp1b, ap1;
	Biquad lp2a, lp2b, ap2_hi, ap2_lo;
} XoverChan;

static void
xover_reset (XoverChan* x)
{
	bq_reset (&x->lp1a);
	bq_reset (&x->lp1b);
	bq_reset (&x->ap1);
	bq_reset (&x->lp2a);
	bq_reset (&x->lp2b);
	bq_reset (&x->ap2_hi);
	bq_reset (&x->ap2_lo);
}

static void
xover_protect (XoverChan* x)
{
	bq_protect (&x->lp1a);
	bq_protect (&x->lp1b);
	bq_protect (&x->ap1);
	bq_protect (&x->lp2a);
	bq_protect (&x->lp2b);
	bq_protect (&x->ap2_hi);
	bq_protect (&x->ap2_lo);
}

typedef struct {
	double pk;       /* peak detector (linear) */
	double ms;       /* RMS mean-square detector (linear^2) */
	double gr_db;    /* smoothed gain change in dB */
	double gain;     /* smoothed band makeup gain (linear) */
	double active;   /* smoothed solo/mute weight 0..1 */
	double bypass;   /* smoothed bypass mix 0..1 */
} BandState;

typedef struct {
	float* port[HXM_NUM_PORTS];

	double rate;
	double a_smooth; /* ~10 ms control smoothing */
	double a_rms;    /* ~10 ms RMS window */

	double f1, f2;
	double f1_set, f2_set;
	uint32_t xov_count; /* samples since the last crossover glide step */
	double amount;   /* 0..1 */
	double out_gain; /* linear */
	double en;       /* 0..1, <0 means uninitialized */

	XoverChan xov[2];
	BandState band[3];
} HxMultiband;

static inline float
clampf (float v, float lo, float hi)
{
	if (!(v >= lo)) return lo;
	return v > hi ? hi : v;
}

static inline double
db_to_lin (double db)
{
	return exp2 (db * 0.16609640474436812); /* db / (20 * log10(2)) */
}

static inline double
lin_to_db (double x)
{
	return x <= 1e-6 ? -120.0 : log2 (x) * 6.020599913279624;
}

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
design_xover (HxMultiband* self, double f1, double f2)
{
	Biquad lp1, ap1, lp2, ap2;
	bq_lowpass (&lp1, f1, self->rate);
	bq_allpass (&ap1, f1, self->rate);
	bq_lowpass (&lp2, f2, self->rate);
	bq_allpass (&ap2, f2, self->rate);

	for (int c = 0; c < 2; ++c) {
		bq_copy_coeffs (&self->xov[c].lp1a, &lp1);
		bq_copy_coeffs (&self->xov[c].lp1b, &lp1);
		bq_copy_coeffs (&self->xov[c].ap1, &ap1);
		bq_copy_coeffs (&self->xov[c].lp2a, &lp2);
		bq_copy_coeffs (&self->xov[c].lp2b, &lp2);
		bq_copy_coeffs (&self->xov[c].ap2_hi, &ap2);
		bq_copy_coeffs (&self->xov[c].ap2_lo, &ap2);
	}
	self->f1_set = f1;
	self->f2_set = f2;
}

#define HXM_XOVER_STEP 16

static void
glide_xover (HxMultiband* self, double t_f1, double t_f2, double k)
{
	if (self->f1 != t_f1) {
		double lf = log (self->f1) + k * (log (t_f1) - log (self->f1));
		self->f1  = fabs (lf - log (t_f1)) < 1e-4 ? t_f1 : exp (lf);
	}
	if (self->f2 != t_f2) {
		double lf = log (self->f2) + k * (log (t_f2) - log (self->f2));
		self->f2  = fabs (lf - log (t_f2)) < 1e-4 ? t_f2 : exp (lf);
	}
	design_xover (self, self->f1, self->f2);
}

static LV2_Handle
instantiate (const LV2_Descriptor*     descriptor,
             double                    rate,
             const char*               bundle_path,
             const LV2_Feature* const* features)
{
	HxMultiband* self = (HxMultiband*)calloc (1, sizeof (HxMultiband));
	if (!self) {
		return NULL;
	}
	self->rate     = rate;
	self->a_smooth = 1.0 - exp (-1.0 / (0.010 * rate));
	self->a_rms    = 1.0 - exp (-1.0 / (0.010 * rate));
	self->f1       = 120.0;
	self->f2       = 2500.0;
	design_xover (self, self->f1, self->f2);
	self->en = -1.0;
	return (LV2_Handle)self;
}

static void
connect_port (LV2_Handle instance, uint32_t port, void* data)
{
	HxMultiband* self = (HxMultiband*)instance;
	if (port < HXM_NUM_PORTS) {
		self->port[port] = (float*)data;
	}
}

static void
activate (LV2_Handle instance)
{
	HxMultiband* self = (HxMultiband*)instance;
	xover_reset (&self->xov[0]);
	xover_reset (&self->xov[1]);
	memset (self->band, 0, sizeof (self->band));
	self->en = -1.0;
}

static void
run (LV2_Handle instance, uint32_t n_samples)
{
	HxMultiband* self = (HxMultiband*)instance;
	float* const* p   = self->port;

	const float* const in_l  = p[HXM_IN_L];
	const float* const in_r  = p[HXM_IN_R];
	float* const       out_l = p[HXM_OUT_L];
	float* const       out_r = p[HXM_OUT_R];

	const double nyq_lim = 0.45 * self->rate;
	double t_f1 = clampf (*p[HXM_XOVER_LOW], 20.f, (float)(nyq_lim / 1.1 < 4000.0 ? nyq_lim / 1.1 : 4000.0));
	double t_f2 = clampf (*p[HXM_XOVER_HIGH], 100.f, (float)(nyq_lim < 18000.0 ? nyq_lim : 18000.0));
	if (t_f2 < t_f1 * 1.1) {
		t_f2 = t_f1 * 1.1;
		if (t_f2 > nyq_lim) t_f2 = nyq_lim;
	}

	const double t_amount   = clampf (*p[HXM_AMOUNT], 0.f, 100.f) / 100.0;
	const double time_scale = clampf (*p[HXM_TIME_SCALE], 10.f, 1000.f) / 100.0;
	const double t_out_gain = db_to_lin (clampf (*p[HXM_OUTPUT], -36.f, 36.f));
	const bool   rms_mode   = *p[HXM_RMS_MODE] > 0.5f;
	const double t_en       = *p[HXM_ENABLE] > 0.5f ? 1.0 : 0.0;

	static const int base_port[3] = {
		HXM_LOW_ABOVE_THRESH,
		HXM_MID_ABOVE_THRESH,
		HXM_HIGH_ABOVE_THRESH
	};

	double above_th[3], above_slope[3];
	double below_th[3], below_slope[3];
	double a_att[3], a_rel[3], pk_rel[3];
	double t_gain[3], t_active[3], t_bypass[3];
	bool any_solo = false;

	for (int b = 0; b < 3; ++b) {
		const int bp = base_port[b];
		if (*p[bp + 7] > 0.5f) {
			any_solo = true;
		}
	}

	for (int b = 0; b < 3; ++b) {
		const int bp = base_port[b];
		above_th[b]    = clampf (*p[bp + 0], -60.f, 0.f);
		double a_rat   = clampf (*p[bp + 1], 1.f, 100.f);
		above_slope[b] = 1.0 - 1.0 / a_rat;

		below_th[b]    = clampf (*p[bp + 2], -80.f, 0.f);
		if (below_th[b] > above_th[b]) below_th[b] = above_th[b]; /* as Live: Below never crosses Above */
		double b_rat   = clampf (*p[bp + 3], 0.1f, 10.f);
		below_slope[b] = 1.0 - 1.0 / b_rat;

		double att_s = clampf (*p[bp + 4], 0.1f, 200.f) * 0.001 * time_scale;
		double rel_s = clampf (*p[bp + 5], 10.f, 2000.f) * 0.001 * time_scale;
		if (att_s < 1e-4) att_s = 1e-4;
		if (rel_s < 1e-3) rel_s = 1e-3;

		a_att[b]  = 1.0 - exp (-1.0 / (att_s * self->rate));
		a_rel[b]  = 1.0 - exp (-1.0 / (rel_s * self->rate));
		pk_rel[b] = exp (-1.0 / (0.005 * self->rate));

		t_gain[b]   = db_to_lin (clampf (*p[bp + 6], -36.f, 36.f));
		bool solo   = *p[bp + 7] > 0.5f;
		t_active[b] = any_solo ? (solo ? 1.0 : 0.0) : 1.0;
		t_bypass[b] = *p[bp + 8] > 0.5f ? 1.0 : 0.0;
	}

	if (self->en < 0.0) {
		self->f1       = t_f1;
		self->f2       = t_f2;
		self->amount   = t_amount;
		self->out_gain = t_out_gain;
		self->en       = t_en;
		for (int b = 0; b < 3; ++b) {
			self->band[b].gain   = t_gain[b];
			self->band[b].active = t_active[b];
			self->band[b].bypass = t_bypass[b];
		}
		design_xover (self, self->f1, self->f2);
	}

	/* Glide crossovers in log domain every HXM_XOVER_STEP samples, counted across blocks
	 * (not once per block: a big block would jump the coefficients and the filters would ring) */
	const double k_xov = 1.0 - exp (-(double)HXM_XOVER_STEP / (0.030 * self->rate));
	const double a_sm  = self->a_smooth;
	const double a_rms = self->a_rms;

	for (uint32_t i = 0; i < n_samples; ++i) {
		if (self->xov_count == 0 && (self->f1 != t_f1 || self->f2 != t_f2)) {
			glide_xover (self, t_f1, t_f2, k_xov);
		}
		if (++self->xov_count >= HXM_XOVER_STEP) {
			self->xov_count = 0;
		}

		self->amount   = approach (self->amount, t_amount, a_sm);
		self->out_gain = approach (self->out_gain, t_out_gain, a_sm);
		self->en       = approach (self->en, t_en, a_sm);

		const double xl = in_l[i];
		const double xr = in_r[i];

		/* Split stereo into 3 phase-coherent bands */
		double bl[3], br[3];
		for (int c = 0; c < 2; ++c) {
			const double x = c == 0 ? xl : xr;
			XoverChan* xov = &self->xov[c];
			const double low_raw = bq_run (&xov->lp1b, bq_run (&xov->lp1a, x));
			const double hi1     = bq_run (&xov->ap1, x) - low_raw;
			const double mid     = bq_run (&xov->lp2b, bq_run (&xov->lp2a, hi1));
			const double high    = bq_run (&xov->ap2_hi, hi1) - mid;
			const double low     = bq_run (&xov->ap2_lo, low_raw);
			if (c == 0) {
				bl[0] = low;  bl[1] = mid;  bl[2] = high;
			} else {
				br[0] = low;  br[1] = mid;  br[2] = high;
			}
		}

		double sum_l = 0.0;
		double sum_r = 0.0;

		for (int b = 0; b < 3; ++b) {
			BandState* bs = &self->band[b];
			bs->gain   = approach (bs->gain, t_gain[b], a_sm);
			bs->active = approach (bs->active, t_active[b], a_sm);
			bs->bypass = approach (bs->bypass, t_bypass[b], a_sm);

			/* Detection */
			double det_db;
			if (rms_mode) {
				const double sq = 0.5 * (bl[b] * bl[b] + br[b] * br[b]);
				bs->ms += a_rms * (sq - bs->ms);
				if (bs->ms < 1e-20) bs->ms = 0.0; /* no denormals */
				det_db = bs->ms <= 1e-12 ? -120.0 : log2 (bs->ms) * 3.010299956639812;
			} else {
				const double p_inst = fmax (fabs (bl[b]), fabs (br[b]));
				if (p_inst > bs->pk) {
					bs->pk = p_inst;
				} else {
					bs->pk = bs->pk * pk_rel[b] + 1e-30;
				}
				det_db = lin_to_db (bs->pk);
			}

			/* Gain computer */
			double target_gr = 0.0;
			if (det_db > above_th[b] && above_slope[b] > 0.0) {
				target_gr = (above_th[b] - det_db) * above_slope[b];
			} else if (det_db < below_th[b] && det_db > -96.0 && below_slope[b] != 0.0) {
				target_gr = (below_th[b] - det_db) * below_slope[b];
				if (target_gr > 30.0) target_gr = 30.0;
				if (target_gr < -60.0) target_gr = -60.0;
			}
			target_gr *= self->amount;

			/* Envelope follower on gain change */
			if (fabs (target_gr) > fabs (bs->gr_db)) {
				bs->gr_db += a_att[b] * (target_gr - bs->gr_db);
			} else {
				bs->gr_db += a_rel[b] * (target_gr - bs->gr_db);
			}
			if (fabs (bs->gr_db) < 1e-9 && target_gr == 0.0) bs->gr_db = 0.0; /* no denormals */

			const double gr_lin = fabs (bs->gr_db) < 1e-6 ? 1.0 : db_to_lin (bs->gr_db);
			const double dyn_g  = gr_lin * bs->gain;
			const double eff_g = dyn_g + bs->bypass * (1.0 - dyn_g);
			const double w     = eff_g * bs->active;

			sum_l += bl[b] * w;
			sum_r += br[b] * w;
		}

		double ol = sum_l * self->out_gain;
		double orr = sum_r * self->out_gain;

		if (self->en != 1.0) {
			ol  = xl + self->en * (ol - xl);
			orr = xr + self->en * (orr - xr);
		}

		out_l[i] = (float)ol;
		out_r[i] = (float)orr;
	}

	/* Output gain reduction meters */
	if (p[HXM_LOW_GR])  *p[HXM_LOW_GR]  = (float)self->band[0].gr_db;
	if (p[HXM_MID_GR])  *p[HXM_MID_GR]  = (float)self->band[1].gr_db;
	if (p[HXM_HIGH_GR]) *p[HXM_HIGH_GR] = (float)self->band[2].gr_db;

	xover_protect (&self->xov[0]);
	xover_protect (&self->xov[1]);
	for (int b = 0; b < 3; ++b) {
		if (!isfinite (self->band[b].pk))    self->band[b].pk    = 0.0;
		if (!isfinite (self->band[b].ms))    self->band[b].ms    = 0.0;
		if (!isfinite (self->band[b].gr_db)) self->band[b].gr_db = 0.0;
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
	HXM_URI,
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
