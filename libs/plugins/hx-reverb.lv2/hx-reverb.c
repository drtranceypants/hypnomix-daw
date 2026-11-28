/*
 * Hypnomix Reverb: 8-line FDN algorithmic stereo reverb.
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
 * Signal flow (zero latency):
 * 1. Input 12 dB/oct Butterworth low-cut and high-cut biquads (wet path only).
 * 2. Stereo pre-delay (0..250 ms) on the wet path.
 * 3. Early reflections: 6 stereo taps per channel from the pre-delayed signal.
 * 4. Input diffusion: 4 cascaded Schroeder all-pass filters per channel.
 * 5. 8-line FDN with normalized 8x8 Hadamard matrix, per-line frequency-dependent
 *    decay (mid RT60 = Decay Time, high damping filter, optional low damping ratio),
 *    and subtle per-line LFO delay modulation.
 * 6. Freeze mutes new FDN input, holds integer delay lengths, and sets unity feedback
 *    so the orthogonal Hadamard network preserves energy without growth.
 * 7. Stereo width (M/S) on the wet signal, then Dry/Wet mix (0% is bit-for-bit dry).
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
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

#define HXR_URI "urn:hypnomix:reverb"

#define NUM_LINES     8
#define NUM_AP        4
#define NUM_ER_TAPS   6
#define MAX_PREDELAY_MS 250.0
#define MAX_SIZE      2.0
#define MOD_DEPTH_MS  0.6
#define HADAMARD_NORM 0.35355339059327376f /* 1 / sqrt(8) */
#define DENORM_EPS    1e-25f

typedef enum {
	HXR_PREDELAY = 0,
	HXR_SIZE,
	HXR_DECAY,
	HXR_LOW_CUT,
	HXR_HIGH_CUT,
	HXR_HIGH_DAMP_FREQ,
	HXR_HIGH_DAMP_RATIO,
	HXR_LOW_DAMP_RATIO,
	HXR_DIFFUSION,
	HXR_ER_LEVEL,
	HXR_WIDTH,
	HXR_FREEZE,
	HXR_MIX,
	HXR_ENABLE,
	HXR_INL,
	HXR_INR,
	HXR_OUTL,
	HXR_OUTR,
} PortIndex;

/* 2nd-order Butterworth biquad (Direct Form II Transposed, double precision) */
typedef struct {
	double b0, b1, b2, a1, a2;
	double z1, z2;
} Biquad;

/* Circular delay line with power-of-two mask */
typedef struct {
	float*   buf;
	uint32_t mask;
	uint32_t w;
} DelayLine;

typedef struct {
	double sr;

	/* Ports */
	const float* p_predelay;
	const float* p_size;
	const float* p_decay;
	const float* p_low_cut;
	const float* p_high_cut;
	const float* p_high_damp_freq;
	const float* p_high_damp_ratio;
	const float* p_low_damp_ratio;
	const float* p_diffusion;
	const float* p_er_level;
	const float* p_width;
	const float* p_freeze;
	const float* p_mix;
	const float* p_enable;
	const float* in_l;
	const float* in_r;
	float*       out_l;
	float*       out_r;

	/* Input filters */
	Biquad hpf[2];
	Biquad lpf[2];
	float  last_low_cut;
	float  last_high_cut;
	bool   lpf_active;

	/* Pre-delay */
	DelayLine predelay[2];

	/* Early reflections */
	DelayLine er_delay[2];

	/* Input diffusion all-passes (4 per channel) */
	DelayLine ap[2][NUM_AP];
	uint32_t  ap_len[2][NUM_AP];

	/* 8-line FDN */
	DelayLine fdn[NUM_LINES];
	float     fdn_lp[NUM_LINES];
	float     fdn_low_lp[NUM_LINES];
	double    lfo_phase[NUM_LINES];
	double    lfo_inc[NUM_LINES];

	/* Smoothed controls */
	float s_mix;
	float s_width;
	float s_er;
	double s_predelay;
	float s_freeze_in;
	float smooth_coeff;
	/* Size and per-line loop gains are smoothed too, so Size, Decay, damping and Freeze moves do not click.
	 * Gains are kept as mid (g), high (gh) and low (gl) loop gains: each stays below 1 while it glides. */
	double s_size;
	float  s_g[NUM_LINES];
	float  s_gh[NUM_LINES];
	float  s_gl[NUM_LINES];
	float  size_coeff;
	bool  first_run;
} HxReverb;

/* Mutually coprime base delay lengths (ms) at size = 1.0 */
static const double FDN_BASE_MS[NUM_LINES] = {
	29.3, 34.7, 41.1, 47.9, 53.3, 61.7, 67.3, 73.9
};

/* Slow LFO rates (Hz) for subtle density modulation */
static const double LFO_RATES[NUM_LINES] = {
	0.17, 0.23, 0.29, 0.34, 0.39, 0.43, 0.49, 0.53
};

/* Input diffusion all-pass lengths (ms) */
static const double AP_MS[2][NUM_AP] = {
	{ 2.96, 4.40, 7.90, 10.85 },
	{ 3.27, 4.77, 8.27, 11.40 }
};

/* Early reflection tap times (ms) and gains */
static const double ER_MS[2][NUM_ER_TAPS] = {
	{ 0.0, 4.3, 9.7, 15.1, 21.8, 29.3 },
	{ 0.0, 5.1, 10.9, 16.7, 23.5, 31.1 }
};
static const float ER_GAINS[NUM_ER_TAPS] = {
	0.32f, -0.26f, 0.21f, -0.17f, 0.13f, -0.10f
};

static inline float clampf(float x, float lo, float hi)
{
	/* NaN-safe: a NaN control value maps to lo instead of poisoning the feedback loop */
	return x > lo ? (x < hi ? x : hi) : lo;
}

/* One-pole glide toward t; lands exactly on t once a step no longer moves it (no stuck denormals) */
static inline float glide(float s, float t, float c)
{
	float ns = s + c * (t - s);
	return (ns == s || fabsf(t - ns) < 1e-20f) ? t : ns;
}

static inline double glide_d(double s, double t, double c)
{
	double ns = s + c * (t - s);
	return (ns == s || fabs(t - ns) < 1e-20) ? t : ns;
}

static inline float flush_denorm(float x)
{
	return (fabsf(x) < DENORM_EPS) ? 0.0f : x;
}

static uint32_t next_pow2(uint32_t n)
{
	uint32_t p = 1;
	while (p < n) {
		p <<= 1;
	}
	return p;
}

static bool delay_init(DelayLine* d, uint32_t min_len)
{
	uint32_t sz = next_pow2(min_len + 8);
	d->buf = (float*)calloc(sz, sizeof(float));
	if (!d->buf) {
		return false;
	}
	d->mask = sz - 1;
	d->w = 0;
	return true;
}

static void delay_free(DelayLine* d)
{
	free(d->buf);
	d->buf = NULL;
	d->mask = 0;
	d->w = 0;
}

static void delay_clear(DelayLine* d)
{
	if (d->buf) {
		memset(d->buf, 0, (size_t)(d->mask + 1) * sizeof(float));
	}
	d->w = 0;
}

static inline void delay_write(DelayLine* d, float x)
{
	d->buf[d->w] = x;
	d->w = (d->w + 1) & d->mask;
}

static inline float delay_read_int(const DelayLine* d, uint32_t delay_samples)
{
	/* w points to next write slot, so w - 1 is the most recently written sample (delay = 0) */
	return d->buf[(d->w - 1 - delay_samples) & d->mask];
}

static inline float delay_read_frac(const DelayLine* d, float delay_samples)
{
	if (delay_samples < 0.0f) {
		delay_samples = 0.0f;
	}
	uint32_t di = (uint32_t)delay_samples;
	float    f  = delay_samples - (float)di;
	uint32_t i0 = (d->w - 1 - di) & d->mask;
	uint32_t i1 = (i0 - 1) & d->mask;
	return d->buf[i0] + f * (d->buf[i1] - d->buf[i0]);
}

static void biquad_set_hpf(Biquad* b, double fc, double sr)
{
	double f = fc;
	if (f < 10.0) f = 10.0;
	if (f > 0.45 * sr) f = 0.45 * sr;
	double w0 = 2.0 * M_PI * f / sr;
	double c  = cos(w0);
	double s  = sin(w0);
	double al = s / sqrt(2.0); /* Butterworth Q = 1/sqrt(2) */
	double a0 = 1.0 + al;
	b->b0 = ((1.0 + c) * 0.5) / a0;
	b->b1 = -(1.0 + c) / a0;
	b->b2 = ((1.0 + c) * 0.5) / a0;
	b->a1 = (-2.0 * c) / a0;
	b->a2 = (1.0 - al) / a0;
}

static void biquad_set_lpf(Biquad* b, double fc, double sr)
{
	double f = fc;
	if (f < 20.0) f = 20.0;
	if (f > 0.45 * sr) f = 0.45 * sr;
	double w0 = 2.0 * M_PI * f / sr;
	double c  = cos(w0);
	double s  = sin(w0);
	double al = s / sqrt(2.0);
	double a0 = 1.0 + al;
	b->b0 = ((1.0 - c) * 0.5) / a0;
	b->b1 = (1.0 - c) / a0;
	b->b2 = ((1.0 - c) * 0.5) / a0;
	b->a1 = (-2.0 * c) / a0;
	b->a2 = (1.0 - al) / a0;
}

static inline float biquad_process(Biquad* b, float in)
{
	double x = (double)in;
	double y = b->b0 * x + b->z1;
	b->z1    = b->b1 * x - b->a1 * y + b->z2;
	b->z2    = b->b2 * x - b->a2 * y;
	return flush_denorm((float)y);
}

/* Fast normalized 8x8 Hadamard transform (orthogonal: H^T H = I) */
static inline void hadamard8(float v[NUM_LINES])
{
	float a, b;
	/* Stage 1: stride 1 */
	a = v[0]; b = v[1]; v[0] = a + b; v[1] = a - b;
	a = v[2]; b = v[3]; v[2] = a + b; v[3] = a - b;
	a = v[4]; b = v[5]; v[4] = a + b; v[5] = a - b;
	a = v[6]; b = v[7]; v[6] = a + b; v[7] = a - b;
	/* Stage 2: stride 2 */
	a = v[0]; b = v[2]; v[0] = a + b; v[2] = a - b;
	a = v[1]; b = v[3]; v[1] = a + b; v[3] = a - b;
	a = v[4]; b = v[6]; v[4] = a + b; v[6] = a - b;
	a = v[5]; b = v[7]; v[5] = a + b; v[7] = a - b;
	/* Stage 3: stride 4 */
	a = v[0]; b = v[4]; v[0] = (a + b) * HADAMARD_NORM; v[4] = (a - b) * HADAMARD_NORM;
	a = v[1]; b = v[5]; v[1] = (a + b) * HADAMARD_NORM; v[5] = (a - b) * HADAMARD_NORM;
	a = v[2]; b = v[6]; v[2] = (a + b) * HADAMARD_NORM; v[6] = (a - b) * HADAMARD_NORM;
	a = v[3]; b = v[7]; v[3] = (a + b) * HADAMARD_NORM; v[7] = (a - b) * HADAMARD_NORM;
}

static void cleanup(LV2_Handle instance);

static LV2_Handle
instantiate(const LV2_Descriptor*     descriptor,
            double                    rate,
            const char*               bundle_path,
            const LV2_Feature* const* features)
{
	(void)descriptor;
	(void)bundle_path;
	(void)features;

	HxReverb* self = (HxReverb*)calloc(1, sizeof(HxReverb));
	if (!self) {
		return NULL;
	}
	self->sr = rate > 0.0 ? rate : 48000.0;
	self->smooth_coeff = (float)(1.0 - exp(-1.0 / (0.015 * self->sr)));
	self->size_coeff   = (float)(1.0 - exp(-1.0 / (0.08 * self->sr)));

	uint32_t pre_max = (uint32_t)ceil(MAX_PREDELAY_MS * 0.001 * self->sr) + 16;
	uint32_t er_max  = (uint32_t)ceil(35.0 * MAX_SIZE * 0.001 * self->sr) + 16;

	for (int c = 0; c < 2; ++c) {
		if (!delay_init(&self->predelay[c], pre_max)) {
			cleanup(self);
			return NULL;
		}
		if (!delay_init(&self->er_delay[c], er_max)) {
			cleanup(self);
			return NULL;
		}
		for (int k = 0; k < NUM_AP; ++k) {
			uint32_t len = (uint32_t)lround(AP_MS[c][k] * 0.001 * self->sr);
			if (len < 1) len = 1;
			self->ap_len[c][k] = len;
			if (!delay_init(&self->ap[c][k], len + 4)) {
				cleanup(self);
				return NULL;
			}
		}
	}

	for (int i = 0; i < NUM_LINES; ++i) {
		double max_ms = FDN_BASE_MS[i] * MAX_SIZE + MOD_DEPTH_MS + 4.0;
		uint32_t max_samp = (uint32_t)ceil(max_ms * 0.001 * self->sr) + 16;
		if (!delay_init(&self->fdn[i], max_samp)) {
			cleanup(self);
			return NULL;
		}
		self->lfo_phase[i] = (double)i * (2.0 * M_PI / (double)NUM_LINES);
		self->lfo_inc[i]   = 2.0 * M_PI * LFO_RATES[i] / self->sr;
	}

	self->last_low_cut  = -1.0f;
	self->last_high_cut = -1.0f;
	self->first_run     = true;
	return (LV2_Handle)self;
}

static void
connect_port(LV2_Handle instance, uint32_t port, void* data)
{
	HxReverb* self = (HxReverb*)instance;
	switch ((PortIndex)port) {
	case HXR_PREDELAY:        self->p_predelay        = (const float*)data; break;
	case HXR_SIZE:            self->p_size            = (const float*)data; break;
	case HXR_DECAY:           self->p_decay           = (const float*)data; break;
	case HXR_LOW_CUT:         self->p_low_cut         = (const float*)data; break;
	case HXR_HIGH_CUT:        self->p_high_cut        = (const float*)data; break;
	case HXR_HIGH_DAMP_FREQ:  self->p_high_damp_freq  = (const float*)data; break;
	case HXR_HIGH_DAMP_RATIO: self->p_high_damp_ratio = (const float*)data; break;
	case HXR_LOW_DAMP_RATIO:  self->p_low_damp_ratio  = (const float*)data; break;
	case HXR_DIFFUSION:       self->p_diffusion       = (const float*)data; break;
	case HXR_ER_LEVEL:        self->p_er_level        = (const float*)data; break;
	case HXR_WIDTH:           self->p_width           = (const float*)data; break;
	case HXR_FREEZE:          self->p_freeze          = (const float*)data; break;
	case HXR_MIX:             self->p_mix             = (const float*)data; break;
	case HXR_ENABLE:          self->p_enable          = (const float*)data; break;
	case HXR_INL:             self->in_l              = (const float*)data; break;
	case HXR_INR:             self->in_r              = (const float*)data; break;
	case HXR_OUTL:            self->out_l             = (float*)data;       break;
	case HXR_OUTR:            self->out_r             = (float*)data;       break;
	}
}

static void
activate(LV2_Handle instance)
{
	HxReverb* self = (HxReverb*)instance;
	for (int c = 0; c < 2; ++c) {
		self->hpf[c].z1 = self->hpf[c].z2 = 0.0;
		self->lpf[c].z1 = self->lpf[c].z2 = 0.0;
		delay_clear(&self->predelay[c]);
		delay_clear(&self->er_delay[c]);
		for (int k = 0; k < NUM_AP; ++k) {
			delay_clear(&self->ap[c][k]);
		}
	}
	for (int i = 0; i < NUM_LINES; ++i) {
		delay_clear(&self->fdn[i]);
		self->fdn_lp[i]     = 0.0f;
		self->fdn_low_lp[i] = 0.0f;
		self->lfo_phase[i]  = (double)i * (2.0 * M_PI / (double)NUM_LINES);
	}
	self->last_low_cut  = -1.0f;
	self->last_high_cut = -1.0f;
	self->first_run     = true;
}

static void
run(LV2_Handle instance, uint32_t n_samples)
{
	HxReverb* self = (HxReverb*)instance;
	const float* in_l  = self->in_l;
	const float* in_r  = self->in_r;
	float*       out_l = self->out_l;
	float*       out_r = self->out_r;

	const bool  enabled    = !self->p_enable || (*self->p_enable >= 0.5f);
	const float predelay_ms = self->p_predelay ? clampf(*self->p_predelay, 0.0f, 250.0f) : 10.0f;
	const float size       = self->p_size ? clampf(*self->p_size, 0.25f, 2.0f) : 1.0f;
	const float decay      = self->p_decay ? clampf(*self->p_decay, 0.2f, 30.0f) : 2.0f;
	const float low_cut    = self->p_low_cut ? clampf(*self->p_low_cut, 20.0f, 2000.0f) : 20.0f;
	const float high_cut   = self->p_high_cut ? clampf(*self->p_high_cut, 1000.0f, 20000.0f) : 20000.0f;
	const float hd_freq    = self->p_high_damp_freq ? clampf(*self->p_high_damp_freq, 500.0f, 16000.0f) : 4500.0f;
	const float hd_ratio   = self->p_high_damp_ratio ? clampf(*self->p_high_damp_ratio, 0.1f, 1.0f) : 0.5f;
	const float ld_ratio   = self->p_low_damp_ratio ? clampf(*self->p_low_damp_ratio, 0.2f, 2.0f) : 1.0f;
	const float diff_g     = (self->p_diffusion ? clampf(*self->p_diffusion, 0.0f, 100.0f) : 75.0f) * 0.0065f;
	const float er_target  = (self->p_er_level ? clampf(*self->p_er_level, 0.0f, 100.0f) : 35.0f) * 0.01f;
	const float width_t    = (self->p_width ? clampf(*self->p_width, 0.0f, 100.0f) : 100.0f) * 0.01f;
	const bool  freeze     = self->p_freeze && (*self->p_freeze >= 0.5f);
	const float mix_target = enabled ? ((self->p_mix ? clampf(*self->p_mix, 0.0f, 100.0f) : 30.0f) * 0.01f) : 0.0f;

	const double predelay_t = (double)predelay_ms * 0.001 * self->sr;
	const float freeze_in_t = freeze ? 0.0f : 1.0f;

	/* Target per-line loop gains for the target Size: mid (sets the RT60), high and low (damping ratios).
	 * Freeze: unity, so the orthogonal network holds its energy. */
	float t_g[NUM_LINES];
	float t_gh[NUM_LINES];
	float t_gl[NUM_LINES];
	for (int i = 0; i < NUM_LINES; ++i) {
		if (freeze) {
			t_g[i] = t_gh[i] = t_gl[i] = 1.0f;
			continue;
		}
		double t_sec = FDN_BASE_MS[i] * (double)size * 0.001;
		double gm = pow(10.0, -3.0 * t_sec / (double)decay);
		double gh = pow(10.0, -3.0 * t_sec / ((double)decay * (double)hd_ratio));
		double gl = gm;
		if (gm > 0.9999) gm = 0.9999;
		if (gh > gm)     gh = gm;
		if (gh < 0.001 * gm) gh = 0.001 * gm;
		if (fabsf(ld_ratio - 1.0f) > 1e-3f) {
			gl = pow(10.0, -3.0 * t_sec / ((double)decay * (double)ld_ratio));
			if (gl > 0.9998) gl = 0.9998;
		} else {
			gl = gm;
		}
		t_g[i]  = (float)gm;
		t_gh[i] = (float)gh;
		t_gl[i] = (float)gl;
	}

	if (self->first_run) {
		self->s_mix       = mix_target;
		self->s_width     = width_t;
		self->s_er        = er_target;
		self->s_predelay  = predelay_t;
		self->s_freeze_in = freeze_in_t;
		self->s_size      = (double)size;
		for (int i = 0; i < NUM_LINES; ++i) {
			self->s_g[i]  = t_g[i];
			self->s_gh[i] = t_gh[i];
			self->s_gl[i] = t_gl[i];
		}
		self->first_run   = false;
	}

	/* Fast path: completely dry / bypassed, bit for bit */
	if (mix_target == 0.0f && self->s_mix < 1e-6f) {
		self->s_mix = 0.0f;
		if (out_l != in_l) {
			memcpy(out_l, in_l, n_samples * sizeof(float));
		}
		if (out_r != in_r) {
			memcpy(out_r, in_r, n_samples * sizeof(float));
		}
		return;
	}

	/* Update input filter coefficients if changed */
	if (low_cut != self->last_low_cut) {
		biquad_set_hpf(&self->hpf[0], (double)low_cut, self->sr);
		biquad_set_hpf(&self->hpf[1], (double)low_cut, self->sr);
		self->last_low_cut = low_cut;
	}
	if (high_cut != self->last_high_cut) {
		self->lpf_active = (high_cut < 19950.0f) && ((double)high_cut < 0.45 * self->sr);
		if (self->lpf_active) {
			biquad_set_lpf(&self->lpf[0], (double)high_cut, self->sr);
			biquad_set_lpf(&self->lpf[1], (double)high_cut, self->sr);
		}
		self->last_high_cut = high_cut;
	}

	const float mod_depth_samp = (float)(MOD_DEPTH_MS * 0.001 * self->sr);
	const float lp_a = (float)exp(-2.0 * M_PI * (double)hd_freq / self->sr);
	const float lp_b = 1.0f - lp_a;
	const float low_a = (float)exp(-2.0 * M_PI * 250.0 / self->sr);
	const float low_b = 1.0f - low_a;

	const float sc = self->smooth_coeff;

	for (uint32_t n = 0; n < n_samples; ++n) {
		const float dry_l = in_l[n];
		const float dry_r = in_r[n];

		self->s_mix       = glide(self->s_mix, mix_target, sc);
		self->s_width     = glide(self->s_width, width_t, sc);
		self->s_er        = glide(self->s_er, er_target, sc);
		self->s_predelay  = glide_d(self->s_predelay, predelay_t, (double)sc);
		self->s_freeze_in = glide(self->s_freeze_in, freeze_in_t, sc);
		self->s_size      = glide_d(self->s_size, (double)size, (double)self->size_coeff);
		/* samples per ms at the current (gliding) Size */
		const float ssr   = (float)(self->s_size * 0.001 * self->sr);
		/* 1 when Freeze has fully engaged: integer reads, unity gains, lossless */
		const bool  frozen = self->s_freeze_in == 0.0f;

		/* 1. Input filters (12 dB/oct Butterworth HPF + LPF) */
		/* A NaN/Inf or huge input sample must never enter the feedback loop (it would ring forever) */
		float xl = biquad_process(&self->hpf[0], fabsf(dry_l) < 1e6f ? dry_l : 0.0f);
		float xr = biquad_process(&self->hpf[1], fabsf(dry_r) < 1e6f ? dry_r : 0.0f);
		if (self->lpf_active) {
			xl = biquad_process(&self->lpf[0], xl);
			xr = biquad_process(&self->lpf[1], xr);
		}

		/* 2. Pre-delay */
		delay_write(&self->predelay[0], xl);
		delay_write(&self->predelay[1], xr);
		float pl = delay_read_frac(&self->predelay[0], (float)self->s_predelay);
		float pr = delay_read_frac(&self->predelay[1], (float)self->s_predelay);

		/* 3. Early reflections */
		delay_write(&self->er_delay[0], pl);
		delay_write(&self->er_delay[1], pr);
		float erl = 0.0f;
		float err = 0.0f;
		if (self->s_er > 1e-5f) {
			for (int t = 0; t < NUM_ER_TAPS; ++t) {
				/* tap 0 sits at the exact pre-delay; the others follow the gliding Size */
				erl += ER_GAINS[t] * delay_read_frac(&self->er_delay[0], (float)ER_MS[0][t] * ssr);
				err += ER_GAINS[t] * delay_read_frac(&self->er_delay[1], (float)ER_MS[1][t] * ssr);
			}
			erl *= self->s_er;
			err *= self->s_er;
		}

		/* 4. Input diffusion all-passes */
		float dl = pl;
		float dr = pr;
		if (diff_g > 1e-5f) {
			for (int k = 0; k < NUM_AP; ++k) {
				float d_out = delay_read_int(&self->ap[0][k], self->ap_len[0][k] - 1);
				float v     = dl - diff_g * d_out;
				delay_write(&self->ap[0][k], flush_denorm(v));
				dl = diff_g * v + d_out;

				d_out = delay_read_int(&self->ap[1][k], self->ap_len[1][k] - 1);
				v     = dr - diff_g * d_out;
				delay_write(&self->ap[1][k], flush_denorm(v));
				dr = diff_g * v + d_out;
			}
		}

		/* 5. Read 8 FDN lines */
		float tap[NUM_LINES];
		for (int i = 0; i < NUM_LINES; ++i) {
			float base = (float)FDN_BASE_MS[i] * ssr;
			if (base < 16.0f) {
				base = 16.0f;
			}
			if (frozen) {
				/* Integer read during Freeze for lossless energy preservation */
				tap[i] = delay_read_int(&self->fdn[i], (uint32_t)base);
			} else {
				/* the modulation fades out (and the read slides onto the integer length) as Freeze engages */
				const float fz = 1.0f - self->s_freeze_in;
				float mod = (float)sin(self->lfo_phase[i]) * mod_depth_samp;
				self->lfo_phase[i] += self->lfo_inc[i];
				if (self->lfo_phase[i] >= 2.0 * M_PI) {
					self->lfo_phase[i] -= 2.0 * M_PI;
				}
				tap[i] = delay_read_frac(&self->fdn[i], (1.0f - fz) * (base + mod) + fz * floorf(base));
			}
		}

		/* Tap stereo wet output before feedback matrix */
		float fdn_l = 0.5f * (tap[0] - tap[2] + tap[4] - tap[6]);
		float fdn_r = 0.5f * (tap[1] - tap[3] + tap[5] - tap[7]);

		/* 6. Per-line frequency-dependent decay */
		for (int i = 0; i < NUM_LINES; ++i) {
			float x = tap[i];
			self->s_g[i]  = glide(self->s_g[i], t_g[i], sc);
			self->s_gh[i] = glide(self->s_gh[i], t_gh[i], sc);
			self->s_gl[i] = glide(self->s_gl[i], t_gl[i], sc);
			const float g    = self->s_g[i];
			const float k_hi = g > 1e-9f ? clampf(1.0f - self->s_gh[i] / g, 0.0f, 0.999f) : 0.0f;
			const float k_lo = g > 1e-9f ? self->s_gl[i] / g - 1.0f : 0.0f;

			/* High damping: 1-pole LP blend (unity at DC, (1 - k_hi) at Nyquist) */
			float lp = lp_b * x + lp_a * self->fdn_lp[i];
			self->fdn_lp[i] = flush_denorm(lp);
			x = x - k_hi * (x - lp);

			/* Low damping ratio (1-pole low-shelf at 250 Hz; k_lo is 0 at ratio 1 and in Freeze) */
			float llp = low_b * x + low_a * self->fdn_low_lp[i];
			self->fdn_low_lp[i] = flush_denorm(llp);
			x = x + k_lo * llp;
			x *= g;
			tap[i] = flush_denorm(x);
		}

		/* 7. Orthogonal 8x8 Hadamard feedback matrix */
		hadamard8(tap);

		/* Inject diffused stereo input (muted when Freeze is on) */
		const float fin = self->s_freeze_in * 0.5f;
		const float il  = dl * fin;
		const float ir  = dr * fin;
		delay_write(&self->fdn[0], flush_denorm(tap[0] + il));
		delay_write(&self->fdn[1], flush_denorm(tap[1] + ir));
		delay_write(&self->fdn[2], flush_denorm(tap[2] - il));
		delay_write(&self->fdn[3], flush_denorm(tap[3] - ir));
		delay_write(&self->fdn[4], flush_denorm(tap[4] + il));
		delay_write(&self->fdn[5], flush_denorm(tap[5] + ir));
		delay_write(&self->fdn[6], flush_denorm(tap[6] - il));
		delay_write(&self->fdn[7], flush_denorm(tap[7] - ir));

		/* 8. Combine ER + FDN and apply Stereo Width */
		float wl = fdn_l + erl;
		float wr = fdn_r + err;
		float mid  = 0.5f * (wl + wr);
		float side = 0.5f * (wl - wr) * self->s_width;
		wl = mid + side;
		wr = mid - side;

		/* 9. Dry/Wet mix */
		float m = self->s_mix;
		out_l[n] = (1.0f - m) * dry_l + m * wl;
		out_r[n] = (1.0f - m) * dry_r + m * wr;
	}
}

static void
cleanup(LV2_Handle instance)
{
	HxReverb* self = (HxReverb*)instance;
	if (!self) {
		return;
	}
	for (int c = 0; c < 2; ++c) {
		delay_free(&self->predelay[c]);
		delay_free(&self->er_delay[c]);
		for (int k = 0; k < NUM_AP; ++k) {
			delay_free(&self->ap[c][k]);
		}
	}
	for (int i = 0; i < NUM_LINES; ++i) {
		delay_free(&self->fdn[i]);
	}
	free(self);
}

static const LV2_Descriptor descriptor = {
	HXR_URI,
	instantiate,
	connect_port,
	activate,
	run,
	NULL,
	cleanup,
	NULL
};

LV2_SYMBOL_EXPORT
const LV2_Descriptor*
lv2_descriptor(uint32_t index)
{
	return index == 0 ? &descriptor : NULL;
}
