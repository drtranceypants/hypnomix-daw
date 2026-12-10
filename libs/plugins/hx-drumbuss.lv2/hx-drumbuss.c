/*
 * HypnoMix Drum Buss: Drive, Crunch, Damp, Transient Shaper, Resonant Boom, Compress LV2.
 * Plain C99, 100% RT-safe, zero heap allocations in run().
 *
 * Copyright (C) 2026 HypnoMix Contributors
 * GPL v2+
 */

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

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define HXDB_URI "urn:hypnomix:drumbuss"

typedef enum {
	HXDB_DRIVE_TYPE = 0,
	HXDB_DRIVE,
	HXDB_CRUNCH,
	HXDB_DAMP,
	HXDB_TRANSIENTS,
	HXDB_BOOM_FREQ,
	HXDB_BOOM_AMT,
	HXDB_BOOM_DECAY,
	HXDB_COMPRESS,
	HXDB_OUT_GAIN,
	HXDB_MIX,
	HXDB_ENABLE,
	HXDB_IN_L,
	HXDB_IN_R,
	HXDB_OUT_L,
	HXDB_OUT_R,
	HXDB_N_PORTS
} PortIndex;

enum {
	DB_DRV_SOFT   = 0,
	DB_DRV_MEDIUM = 1,
	DB_DRV_HARD   = 2
};

typedef struct {
	double b0, b1, b2, a1, a2;
	double z1, z2;
} Biquad;

typedef struct {
	float* port[HXDB_N_PORTS];
	double sr;

	/* Crunch HPF (> 600 Hz) */
	Biquad crunch_hpf[2];
	/* Damp LPF */
	Biquad damp_lpf[2];
	float  last_damp;

	/* Boom resonant sub filter (mono-summed low-end resonator) */
	Biquad boom_pre_lpf;
	Biquad boom_res;
	float  last_boom_freq;
	float  last_boom_decay;

	/* Transient shaper dual envelopes */
	double env_fast;
	double env_slow;

	/* Bus compressor envelope */
	double comp_gr;

	float  mix_s;
	bool   initialized;
} HxDrumBuss;

static inline float clampf(float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static inline float sanitizef(float v)
{
	if (!(v == v) || !isfinite(v) || fabsf(v) < 1e-25f) return 0.0f;
	return v;
}

static void biquad_lpf(Biquad* b, double fc, double q, double sr)
{
	double f = fc < 15.0 ? 15.0 : (fc > 0.45 * sr ? 0.45 * sr : fc);
	double w0 = 2.0 * M_PI * f / sr;
	double cw = cos(w0), alpha = sin(w0) / (2.0 * q), a0 = 1.0 + alpha;
	b->b0 = (1.0 - cw) * 0.5 / a0;
	b->b1 = (1.0 - cw) / a0;
	b->b2 = (1.0 - cw) * 0.5 / a0;
	b->a1 = (-2.0 * cw) / a0;
	b->a2 = (1.0 - alpha) / a0;
}

static void biquad_hpf(Biquad* b, double fc, double q, double sr)
{
	double f = fc < 15.0 ? 15.0 : (fc > 0.45 * sr ? 0.45 * sr : fc);
	double w0 = 2.0 * M_PI * f / sr;
	double cw = cos(w0), alpha = sin(w0) / (2.0 * q), a0 = 1.0 + alpha;
	b->b0 = (1.0 + cw) * 0.5 / a0;
	b->b1 = -(1.0 + cw) / a0;
	b->b2 = (1.0 + cw) * 0.5 / a0;
	b->a1 = (-2.0 * cw) / a0;
	b->a2 = (1.0 - alpha) / a0;
}

/* Constant-0dB peak resonant bandpass for Boom sub-enhancer */
static void biquad_boom_bp(Biquad* b, double fc, double q, double sr)
{
	double f = fc < 25.0 ? 25.0 : (fc > 120.0 ? 120.0 : fc);
	double w0 = 2.0 * M_PI * f / sr;
	double cw = cos(w0), alpha = sin(w0) / (2.0 * q), a0 = 1.0 + alpha;
	b->b0 = alpha / a0;
	b->b1 = 0.0;
	b->b2 = -alpha / a0;
	b->a1 = (-2.0 * cw) / a0;
	b->a2 = (1.0 - alpha) / a0;
}

static inline float biquad_tick(Biquad* b, float x)
{
	double y = b->b0 * (double)x + b->z1;
	double z1 = b->b1 * (double)x - b->a1 * y + b->z2;
	double z2 = b->b2 * (double)x - b->a2 * y;
	if (!(fabs(z1) >= 1e-30) || !isfinite(z1)) z1 = 0.0;
	if (!(fabs(z2) >= 1e-30) || !isfinite(z2)) z2 = 0.0;
	if (!isfinite(y)) { y = 0.0; z1 = 0.0; z2 = 0.0; }
	b->z1 = z1; b->z2 = z2;
	return (float)y;
}

static inline float apply_drive(float x, float amt, int type)
{
	if (amt <= 1e-4f) return x;
	switch (type) {
	case DB_DRV_MEDIUM: {
		float g = 1.0f + amt * 7.0f;
		float bias = 0.12f * amt;
		float u = x * g + bias;
		float y = (u >= 0.0f) ? tanhf(u) : (tanhf(u * 0.8f) / 0.8f);
		return (y - tanhf(bias)) / tanhf(g);
	}
	case DB_DRV_HARD: {
		float g = 1.0f + amt * 10.0f;
		float u = x * g;
		float a = fabsf(u);
		float y;
		if (a <= 0.6f) y = u;
		else y = (u > 0.0f ? 1.0f : -1.0f) * (0.6f + 0.4f * tanhf((a - 0.6f) * 3.0f));
		return y / (0.6f + 0.4f * tanhf((g - 0.6f) * 3.0f));
	}
	default: { /* DB_DRV_SOFT */
		float g = 1.0f + amt * 5.0f;
		return tanhf(x * g) / tanhf(g);
	}
	}
}

static LV2_Handle instantiate(const LV2_Descriptor* desc, double rate,
                              const char* bundle_path, const LV2_Feature* const* features)
{
	(void)desc; (void)bundle_path; (void)features;
	HxDrumBuss* self = (HxDrumBuss*)calloc(1, sizeof(HxDrumBuss));
	if (!self) return NULL;
	self->sr = rate > 0.0 ? rate : 48000.0;
	biquad_hpf(&self->crunch_hpf[0], 650.0, 0.7071, self->sr);
	biquad_hpf(&self->crunch_hpf[1], 650.0, 0.7071, self->sr);
	biquad_lpf(&self->boom_pre_lpf, 160.0, 0.7071, self->sr);
	return (LV2_Handle)self;
}

static void connect_port(LV2_Handle instance, uint32_t port, void* data)
{
	HxDrumBuss* self = (HxDrumBuss*)instance;
	if (port < HXDB_N_PORTS) self->port[port] = (float*)data;
}

static void activate(LV2_Handle instance)
{
	HxDrumBuss* self = (HxDrumBuss*)instance;
	for (int c = 0; c < 2; ++c) {
		self->crunch_hpf[c].z1 = self->crunch_hpf[c].z2 = 0.0;
		self->damp_lpf[c].z1 = self->damp_lpf[c].z2 = 0.0;
	}
	self->boom_pre_lpf.z1 = self->boom_pre_lpf.z2 = 0.0;
	self->boom_res.z1 = self->boom_res.z2 = 0.0;
	self->last_damp = 0.0f;
	self->last_boom_freq = 0.0f;
	self->last_boom_decay = 0.0f;
	self->env_fast = 0.0;
	self->env_slow = 0.0;
	self->comp_gr = 0.0;
	self->initialized = false;
}

static void run(LV2_Handle instance, uint32_t n_samples)
{
	HxDrumBuss* self = (HxDrumBuss*)instance;
	float* const* P = self->port;
	const float* in_l = P[HXDB_IN_L];
	const float* in_r = P[HXDB_IN_R];
	float* out_l = P[HXDB_OUT_L];
	float* out_r = P[HXDB_OUT_R];
	if (!in_l || !in_r || !out_l || !out_r) return;

	const bool  enabled    = !P[HXDB_ENABLE] || (*P[HXDB_ENABLE] > 0.5f);
	const int   drv_type   = P[HXDB_DRIVE_TYPE] ? (int)lrintf(clampf(*P[HXDB_DRIVE_TYPE], 0.f, 2.f)) : DB_DRV_SOFT;
	const float drive      = P[HXDB_DRIVE] ? clampf(*P[HXDB_DRIVE] * 0.01f, 0.0f, 1.0f) : 0.2f;
	const float crunch     = P[HXDB_CRUNCH] ? clampf(*P[HXDB_CRUNCH] * 0.01f, 0.0f, 1.0f) : 0.0f;
	const float damp_hz    = P[HXDB_DAMP] ? clampf(*P[HXDB_DAMP], 500.0f, 20000.0f) : 18000.0f;
	const float trans      = P[HXDB_TRANSIENTS] ? clampf(*P[HXDB_TRANSIENTS] * 0.01f, -1.0f, 1.0f) : 0.0f;
	const float boom_freq  = P[HXDB_BOOM_FREQ] ? clampf(*P[HXDB_BOOM_FREQ], 30.0f, 90.0f) : 50.0f;
	const float boom_amt   = P[HXDB_BOOM_AMT] ? clampf(*P[HXDB_BOOM_AMT] * 0.01f, 0.0f, 1.0f) : 0.0f;
	const float boom_decay = P[HXDB_BOOM_DECAY] ? clampf(*P[HXDB_BOOM_DECAY] * 0.01f, 0.1f, 1.0f) : 0.5f;
	const bool  compress   = P[HXDB_COMPRESS] && (*P[HXDB_COMPRESS] > 0.5f);
	const float out_lin    = P[HXDB_OUT_GAIN] ? powf(10.0f, clampf(*P[HXDB_OUT_GAIN], -24.f, 12.f) * 0.05f) : 1.0f;
	const float mix_t      = enabled ? (P[HXDB_MIX] ? clampf(*P[HXDB_MIX] * 0.01f, 0.0f, 1.0f) : 1.0f) : 0.0f;

	const bool use_damp = damp_hz < 19900.0f;
	if (damp_hz != self->last_damp) {
		biquad_lpf(&self->damp_lpf[0], (double)damp_hz, 0.7071, self->sr);
		biquad_lpf(&self->damp_lpf[1], (double)damp_hz, 0.7071, self->sr);
		self->last_damp = damp_hz;
	}
	if (boom_freq != self->last_boom_freq || boom_decay != self->last_boom_decay) {
		double q = 3.0 + (double)boom_decay * 22.0;
		biquad_boom_bp(&self->boom_res, (double)boom_freq, q, self->sr);
		self->last_boom_freq = boom_freq;
		self->last_boom_decay = boom_decay;
	}

	if (!self->initialized) {
		self->mix_s = mix_t;
		self->initialized = true;
	}

	const float  mix_a     = (float)(1.0 - exp(-1.0 / (0.012 * self->sr)));
	const double fast_att  = 1.0 - exp(-1.0 / (0.001 * self->sr));
	const double fast_rel  = 1.0 - exp(-1.0 / (0.025 * self->sr));
	const double slow_att  = 1.0 - exp(-1.0 / (0.035 * self->sr));
	const double slow_rel  = 1.0 - exp(-1.0 / (0.180 * self->sr));
	const double comp_att  = exp(-1.0 / (0.010 * self->sr));
	const double comp_rel  = exp(-1.0 / (0.060 * self->sr));

	for (uint32_t i = 0; i < n_samples; ++i) {
		float xl = sanitizef(in_l[i]);
		float xr = sanitizef(in_r[i]);
		self->mix_s += mix_a * (mix_t - self->mix_s);

		float wl = xl;
		float wr = xr;

		/* 1. Optional punchy drum bus compressor (pre-drive glue) */
		if (compress) {
			double pk = (double)(fabsf(wl) > fabsf(wr) ? fabsf(wl) : fabsf(wr));
			double db = (pk > 1e-8) ? 20.0 * log10(pk) : -160.0;
			double target_gr = (db > -18.0) ? ((db + 18.0) * 0.75) : 0.0; /* 4:1 ratio */
			double c = (target_gr > self->comp_gr) ? comp_att : comp_rel;
			self->comp_gr = c * self->comp_gr + (1.0 - c) * target_gr;
			if (self->comp_gr < 1e-12) self->comp_gr = 0.0;
			float cg = (float)pow(10.0, (-self->comp_gr + 3.0) * 0.05); /* +3 dB punch makeup */
			wl *= cg;
			wr *= cg;
		}

		/* 2. Drive saturation */
		wl = apply_drive(wl, drive, drv_type);
		wr = apply_drive(wr, drive, drv_type);

		/* 3. Mid-high Crunch harmonic saturation */
		if (crunch > 1e-4f) {
			float hl = biquad_tick(&self->crunch_hpf[0], wl);
			float hr = biquad_tick(&self->crunch_hpf[1], wr);
			float cg = 1.0f + crunch * 9.0f;
			wl += (tanhf(hl * cg) - hl) * crunch * 0.65f;
			wr += (tanhf(hr * cg) - hr) * crunch * 0.65f;
		}

		/* 4. Transient Shaper (-100..+100%) */
		double pk = (double)(fabsf(wl) > fabsf(wr) ? fabsf(wl) : fabsf(wr));
		self->env_fast += (pk > self->env_fast ? fast_att : fast_rel) * (pk - self->env_fast);
		self->env_slow += (pk > self->env_slow ? slow_att : slow_rel) * (pk - self->env_slow);
		if (self->env_fast < 1e-25) self->env_fast = 0.0;
		if (self->env_slow < 1e-25) self->env_slow = 0.0;

		if (fabsf(trans) > 1e-4f) {
			double diff = self->env_fast - self->env_slow;
			float tg = 1.0f;
			if (trans > 0.0f) {
				/* Positive: accentuate attack transients */
				double boost = (diff > 0.0) ? (diff / (self->env_slow + 0.05)) : 0.0;
				tg = 1.0f + trans * clampf((float)boost * 2.5f, 0.0f, 3.0f);
			} else {
				/* Negative: tighten sustain tail & soften initial spike */
				double sust = (diff < 0.0) ? (-diff / (self->env_slow + 0.05)) : 0.0;
				double atk  = (diff > 0.0) ? (diff / (self->env_slow + 0.05)) : 0.0;
				float atten = clampf(1.0f + trans * clampf((float)(sust * 1.4 + atk * 0.5), 0.0f, 0.85f), 0.15f, 1.0f);
				tg = atten;
			}
			wl *= tg;
			wr *= tg;
		}

		/* 5. Resonant Boom sub-enhancer */
		float mono_low = biquad_tick(&self->boom_pre_lpf, 0.5f * (wl + wr));
		float boom_sig = biquad_tick(&self->boom_res, mono_low);
		if (boom_amt > 1e-4f) {
			float sub = tanhf(boom_sig * (2.5f + 4.0f * boom_decay)) * boom_amt * 0.9f;
			wl += sub;
			wr += sub;
		}

		/* 6. Damp LPF */
		if (use_damp) {
			wl = biquad_tick(&self->damp_lpf[0], wl);
			wr = biquad_tick(&self->damp_lpf[1], wr);
		}

		wl *= out_lin;
		wr *= out_lin;

		float m = self->mix_s;
		out_l[i] = sanitizef(xl * (1.0f - m) + wl * m);
		out_r[i] = sanitizef(xr * (1.0f - m) + wr * m);
	}
}

static void cleanup(LV2_Handle instance)
{
	free(instance);
}

static const void* extension_data(const char* uri)
{
	(void)uri;
	return NULL;
}

static const LV2_Descriptor descriptor = {
	HXDB_URI,
	instantiate,
	connect_port,
	activate,
	run,
	NULL,
	cleanup,
	extension_data
};

LV2_SYMBOL_EXPORT const LV2_Descriptor* lv2_descriptor(uint32_t index)
{
	return index == 0 ? &descriptor : NULL;
}
