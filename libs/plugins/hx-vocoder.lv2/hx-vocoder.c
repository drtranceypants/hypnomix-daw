/*
 * HypnoMix Vocoder: 20-Band Stereo Channel Vocoder LV2 plugin.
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

#define HXV_URI       "urn:hypnomix:vocoder"
#define HXV_MAX_BANDS 20

typedef enum {
	HXV_CARRIER_MODE = 0,
	HXV_CARRIER_PITCH,
	HXV_BANDS,
	HXV_FORMANT,
	HXV_DEPTH,
	HXV_RELEASE,
	HXV_UNVOICED,
	HXV_MIX,
	HXV_ENABLE,
	HXV_IN_L,
	HXV_IN_R,
	HXV_SC_L,
	HXV_SC_R,
	HXV_OUT_L,
	HXV_OUT_R,
	HXV_N_PORTS
} PortIndex;

enum {
	VOC_CAR_NOISE    = 0,
	VOC_CAR_SAW      = 1,
	VOC_CAR_EXTERNAL = 2
};

typedef struct {
	double b0, b1, b2, a1, a2;
	double z1, z2;
} Biquad;

typedef struct {
	Biquad ana[2];    /* 4th-order analysis BP */
	Biquad syn[2][2]; /* [ch 0..1][stage 0..1] 4th-order synthesis BP */
	double env;
} VocBand;

typedef struct {
	float*   port[HXV_N_PORTS];
	double   sr;

	VocBand  band[HXV_MAX_BANDS];
	int      last_bands;
	float    last_formant;

	/* Unvoiced sibilance detector (> 4500 Hz) */
	Biquad   sib_hpf;
	Biquad   sib_noise_hpf[2];
	double   sib_env;
	double   full_env;

	/* Internal Saw & Noise carriers */
	double   saw_ph[2];
	uint32_t rng[2];

	float    mix_s;
	bool     initialized;
} HxVocoder;

static inline float clampf(float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static inline float sanitizef(float v)
{
	if (!(v == v) || !isfinite(v) || fabsf(v) < 1e-25f) return 0.0f;
	return v;
}

static void biquad_bp(Biquad* b, double fc, double q, double sr)
{
	double f = fc < 35.0 ? 35.0 : (fc > 0.44 * sr ? 0.44 * sr : fc);
	double w0 = 2.0 * M_PI * f / sr;
	double cw = cos(w0), alpha = sin(w0) / (2.0 * q), a0 = 1.0 + alpha;
	b->b0 = alpha / a0;
	b->b1 = 0.0;
	b->b2 = -alpha / a0;
	b->a1 = (-2.0 * cw) / a0;
	b->a2 = (1.0 - alpha) / a0;
}

static void biquad_hpf(Biquad* b, double fc, double sr)
{
	double f = fc < 20.0 ? 20.0 : (fc > 0.44 * sr ? 0.44 * sr : fc);
	double w0 = 2.0 * M_PI * f / sr;
	double cw = cos(w0), alpha = sin(w0) / 1.4142135623730951, a0 = 1.0 + alpha;
	b->b0 = (1.0 + cw) * 0.5 / a0;
	b->b1 = -(1.0 + cw) / a0;
	b->b2 = (1.0 + cw) * 0.5 / a0;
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

static inline float polyblep(double t, double dt)
{
	if (dt <= 0.0) return 0.0f;
	if (t < dt) { double x = t / dt; return (float)(x + x - x * x - 1.0); }
	if (t > 1.0 - dt) { double x = (t - 1.0) / dt; return (float)(x * x + x + x + 1.0); }
	return 0.0f;
}

static inline float next_noise(uint32_t* st)
{
	*st = (*st) * 1664525u + 1013904223u;
	return ((float)((*st) >> 8) * (1.0f / 8388608.0f)) - 1.0f;
}

static void update_filterbank(HxVocoder* self, int n_bands, float formant_st)
{
	const double f_lo = 80.0;
	const double f_hi = 10000.0;
	const double ratio = pow(f_hi / f_lo, 1.0 / (double)(n_bands > 1 ? n_bands - 1 : 1));
	const double q = 1.4 / (ratio - 1.0 / ratio);
	const double q_clamped = q < 1.2 ? 1.2 : (q > 10.0 ? 10.0 : q);
	const double fmt_mul = pow(2.0, (double)formant_st / 12.0);

	for (int b = 0; b < n_bands; ++b) {
		double fc = f_lo * pow(ratio, (double)b);
		double fsyn = fc * fmt_mul;
		for (int s = 0; s < 2; ++s) {
			biquad_bp(&self->band[b].ana[s], fc, q_clamped, self->sr);
			biquad_bp(&self->band[b].syn[0][s], fsyn, q_clamped, self->sr);
			biquad_bp(&self->band[b].syn[1][s], fsyn, q_clamped, self->sr);
		}
	}
	self->last_bands = n_bands;
	self->last_formant = formant_st;
}

static LV2_Handle instantiate(const LV2_Descriptor* desc, double rate,
                              const char* bundle_path, const LV2_Feature* const* features)
{
	(void)desc; (void)bundle_path; (void)features;
	HxVocoder* self = (HxVocoder*)calloc(1, sizeof(HxVocoder));
	if (!self) return NULL;
	self->sr = rate > 0.0 ? rate : 48000.0;
	self->rng[0] = 0xCAFEBABEu;
	self->rng[1] = 0xDEADBEEFu;
	biquad_hpf(&self->sib_hpf, 4500.0, self->sr);
	biquad_hpf(&self->sib_noise_hpf[0], 4500.0, self->sr);
	biquad_hpf(&self->sib_noise_hpf[1], 4500.0, self->sr);
	update_filterbank(self, 16, 0.0f);
	return (LV2_Handle)self;
}

static void connect_port(LV2_Handle instance, uint32_t port, void* data)
{
	HxVocoder* self = (HxVocoder*)instance;
	if (port < HXV_N_PORTS) self->port[port] = (float*)data;
}

static void activate(LV2_Handle instance)
{
	HxVocoder* self = (HxVocoder*)instance;
	for (int b = 0; b < HXV_MAX_BANDS; ++b) {
		for (int s = 0; s < 2; ++s) {
			self->band[b].ana[s].z1 = self->band[b].ana[s].z2 = 0.0;
			self->band[b].syn[0][s].z1 = self->band[b].syn[0][s].z2 = 0.0;
			self->band[b].syn[1][s].z1 = self->band[b].syn[1][s].z2 = 0.0;
		}
		self->band[b].env = 0.0;
	}
	self->sib_hpf.z1 = self->sib_hpf.z2 = 0.0;
	self->sib_noise_hpf[0].z1 = self->sib_noise_hpf[0].z2 = 0.0;
	self->sib_noise_hpf[1].z1 = self->sib_noise_hpf[1].z2 = 0.0;
	self->sib_env = 0.0;
	self->full_env = 0.0;
	self->saw_ph[0] = 0.0;
	self->saw_ph[1] = 0.37;
	self->rng[0] = 0xCAFEBABEu;
	self->rng[1] = 0xDEADBEEFu;
	self->initialized = false;
}

static void run(LV2_Handle instance, uint32_t n_samples)
{
	HxVocoder* self = (HxVocoder*)instance;
	float* const* P = self->port;
	const float* in_l = P[HXV_IN_L];
	const float* in_r = P[HXV_IN_R];
	const float* sc_l = P[HXV_SC_L];
	const float* sc_r = P[HXV_SC_R];
	float* out_l = P[HXV_OUT_L];
	float* out_r = P[HXV_OUT_R];
	if (!in_l || !in_r || !out_l || !out_r) return;

	const bool  enabled = !P[HXV_ENABLE] || (*P[HXV_ENABLE] > 0.5f);
	const int   cmode   = P[HXV_CARRIER_MODE] ? (int)lrintf(clampf(*P[HXV_CARRIER_MODE], 0.f, 2.f)) : VOC_CAR_SAW;
	const float cpitch  = P[HXV_CARRIER_PITCH] ? clampf(*P[HXV_CARRIER_PITCH], 30.0f, 1000.0f) : 110.0f;
	const int   n_bands = P[HXV_BANDS] ? (int)lrintf(clampf(*P[HXV_BANDS], 4.f, (float)HXV_MAX_BANDS)) : 16;
	const float formant = P[HXV_FORMANT] ? clampf(*P[HXV_FORMANT], -12.0f, 12.0f) : 0.0f;
	const float depth   = P[HXV_DEPTH] ? clampf(*P[HXV_DEPTH] * 0.01f, 0.0f, 2.0f) : 1.0f;
	const float rel_ms  = P[HXV_RELEASE] ? clampf(*P[HXV_RELEASE], 5.0f, 500.0f) : 40.0f;
	const float unv     = P[HXV_UNVOICED] ? clampf(*P[HXV_UNVOICED] * 0.01f, 0.0f, 1.0f) : 0.25f;
	const float mix_t   = enabled ? (P[HXV_MIX] ? clampf(*P[HXV_MIX] * 0.01f, 0.0f, 1.0f) : 1.0f) : 0.0f;

	if (n_bands != self->last_bands || formant != self->last_formant) {
		update_filterbank(self, n_bands, formant);
	}
	if (!self->initialized) {
		self->mix_s = mix_t;
		self->initialized = true;
	}

	const float  mix_a = (float)(1.0 - exp(-1.0 / (0.012 * self->sr)));
	const double att_a = 1.0 - exp(-1.0 / (0.003 * self->sr));
	const double rel_a = 1.0 - exp(-1.0 / ((double)rel_ms * 0.001 * self->sr));
	const double dt_l  = (double)cpitch / self->sr;
	const double dt_r  = (double)(cpitch * 1.004f) / self->sr; /* gentle stereo detune on Saw */
	const float  band_gain = 3.2f * depth * sqrtf(16.0f / (float)n_bands);

	for (uint32_t i = 0; i < n_samples; ++i) {
		float ml = sanitizef(in_l[i]);
		float mr = sanitizef(in_r[i]);
		float mod_m = 0.5f * (ml + mr);
		self->mix_s += mix_a * (mix_t - self->mix_s);

		/* Generate or read stereo carrier */
		float nl = next_noise(&self->rng[0]);
		float nr = next_noise(&self->rng[1]);
		float car_l = 0.0f, car_r = 0.0f;

		if (cmode == VOC_CAR_NOISE) {
			car_l = nl;
			car_r = nr;
		} else if (cmode == VOC_CAR_SAW) {
			car_l = (float)(2.0 * self->saw_ph[0] - 1.0) - polyblep(self->saw_ph[0], dt_l);
			car_r = (float)(2.0 * self->saw_ph[1] - 1.0) - polyblep(self->saw_ph[1], dt_r);
			self->saw_ph[0] += dt_l; if (self->saw_ph[0] >= 1.0) self->saw_ph[0] -= 1.0;
			self->saw_ph[1] += dt_r; if (self->saw_ph[1] >= 1.0) self->saw_ph[1] -= 1.0;
		} else { /* VOC_CAR_EXTERNAL */
			car_l = sc_l ? sanitizef(sc_l[i]) : 0.0f;
			car_r = sc_r ? sanitizef(sc_r[i]) : car_l;
		}

		/* Unvoiced sibilance injection */
		float sib = biquad_tick(&self->sib_hpf, mod_m);
		double asib = (double)fabsf(sib);
		double afull = (double)fabsf(mod_m);
		self->sib_env  += (asib > self->sib_env ? att_a : rel_a) * (asib - self->sib_env);
		self->full_env += (afull > self->full_env ? att_a : rel_a) * (afull - self->full_env);
		if (self->sib_env < 1e-25) self->sib_env = 0.0;
		if (self->full_env < 1e-25) self->full_env = 0.0;

		float unv_l = 0.0f, unv_r = 0.0f;
		if (unv > 1e-4f && self->full_env > 1e-5) {
			float ratio = clampf((float)(self->sib_env / (self->full_env + 1e-5)), 0.0f, 1.0f);
			if (ratio > 0.25f) {
				float amt = (ratio - 0.25f) * 1.33f * unv * (float)self->sib_env * 2.5f;
				unv_l = biquad_tick(&self->sib_noise_hpf[0], nl) * amt;
				unv_r = biquad_tick(&self->sib_noise_hpf[1], nr) * amt;
			}
		}

		/* 20-band analysis / synthesis filterbank */
		float wet_l = unv_l;
		float wet_r = unv_r;
		for (int b = 0; b < n_bands; ++b) {
			VocBand* vb = &self->band[b];
			float a = biquad_tick(&vb->ana[0], mod_m);
			a = biquad_tick(&vb->ana[1], a);
			double lv = (double)fabsf(a);
			vb->env += (lv > vb->env ? att_a : rel_a) * (lv - vb->env);
			if (vb->env < 1e-25) vb->env = 0.0;

			float cl = biquad_tick(&vb->syn[0][0], car_l);
			cl = biquad_tick(&vb->syn[0][1], cl);
			float cr = biquad_tick(&vb->syn[1][0], car_r);
			cr = biquad_tick(&vb->syn[1][1], cr);

			float g = (float)vb->env * band_gain;
			wet_l += cl * g;
			wet_r += cr * g;
		}

		/* Soft headroom protection */
		wet_l = 1.5f * tanhf(wet_l / 1.5f);
		wet_r = 1.5f * tanhf(wet_r / 1.5f);

		float m = self->mix_s;
		out_l[i] = sanitizef(ml * (1.0f - m) + wet_l * m);
		out_r[i] = sanitizef(mr * (1.0f - m) + wet_r * m);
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
	HXV_URI,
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
