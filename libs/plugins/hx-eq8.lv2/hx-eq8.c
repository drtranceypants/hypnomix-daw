/*
 * HypnoMix EQ8: True Stereo / L-R / M-S 8-Band Parametric EQ LV2 plugin.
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

#define HXEQ_URI         "urn:hypnomix:eq8"
#define HXEQ_N_BANDS     8
#define HXEQ_BAND_BASE   7
#define HXEQ_BAND_STRIDE 6
#define HXEQ_IN_L        55
#define HXEQ_IN_R        56
#define HXEQ_OUT_L       57
#define HXEQ_OUT_R       58
#define HXEQ_N_PORTS     59

enum {
	HXEQ_CHAN_MODE = 0,
	HXEQ_SCALE,
	HXEQ_ADAPTIVE_Q,
	HXEQ_SOLO_BAND,
	HXEQ_OVERSAMPLE,
	HXEQ_OUT_GAIN,
	HXEQ_ENABLE
};

enum {
	EQ_CH_STEREO = 0,
	EQ_CH_LR     = 1,
	EQ_CH_MS     = 2
};

enum {
	EQ_TYPE_HP12 = 0,
	EQ_TYPE_HP48,
	EQ_TYPE_LOSHELF,
	EQ_TYPE_BELL,
	EQ_TYPE_NOTCH,
	EQ_TYPE_HISHELF,
	EQ_TYPE_LP12,
	EQ_TYPE_LP48
};

enum {
	EQ_ASSIGN_BOTH   = 0,
	EQ_ASSIGN_L_MID  = 1,
	EQ_ASSIGN_R_SIDE = 2
};

/* 8th-order Butterworth cascaded section Qs */
static const double bw8_q[4] = {
	0.5097955791041592,
	0.6013448869350453,
	0.8999762231364157,
	2.5629154477415060
};

/* 4th-order Butterworth anti-imaging/anti-aliasing Qs for 2x oversampling */
static const double bw4_q[2] = {
	0.5411961001461970,
	1.3065629648763766
};

static const float default_band_freqs[HXEQ_N_BANDS] = {
	30.0f, 100.0f, 350.0f, 1000.0f, 3000.0f, 8000.0f, 12000.0f, 18000.0f
};

typedef struct {
	double b0, b1, b2, a1, a2;
	double z1, z2;
} Biquad;

typedef struct {
	Biquad sec[2][4]; /* [channel 0..1][stage 0..3] */
	int    n_stages;
	bool   active;
	int    ch_assign;
	/* Cache */
	int    last_type;
	double last_freq;
	double last_gain;
	double last_q;
	double last_sr;
} EqBand;

typedef struct {
	float* port[HXEQ_N_PORTS];
	double sr;

	EqBand bands[HXEQ_N_BANDS];
	Biquad solo_bp[2];
	double last_solo_freq;
	double last_solo_q;
	double last_solo_sr;

	/* 2x oversampling anti-imaging / anti-aliasing filters */
	Biquad os_up[2][2];
	Biquad os_dn[2][2];
	bool   last_os;

	float  out_gain_s;
	bool   initialized;
} HxEq8;

static inline double clampd(double v, double lo, double hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static inline float clampf(float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static inline double biquad_tick(Biquad* b, double x)
{
	double y  = b->b0 * x + b->z1;
	double z1 = b->b1 * x - b->a1 * y + b->z2;
	double z2 = b->b2 * x - b->a2 * y;
	if (!(fabs(z1) >= 1e-30) || !isfinite(z1)) z1 = 0.0;
	if (!(fabs(z2) >= 1e-30) || !isfinite(z2)) z2 = 0.0;
	if (!isfinite(y)) { y = 0.0; z1 = 0.0; z2 = 0.0; }
	b->z1 = z1;
	b->z2 = z2;
	return y;
}

static void biquad_set_unity(Biquad* b)
{
	b->b0 = 1.0; b->b1 = 0.0; b->b2 = 0.0; b->a1 = 0.0; b->a2 = 0.0;
}

static void biquad_calc(Biquad* b, int type, double fc, double gain_db, double q, double sr)
{
	double f  = clampd(fc, 10.0, 0.48 * sr);
	double qv = clampd(q, 0.1, 18.0);
	double w0 = 2.0 * M_PI * f / sr;
	double cw = cos(w0);
	double sw = sin(w0);
	double alpha = sw / (2.0 * qv);
	double A = pow(10.0, gain_db / 40.0);
	double b0 = 1.0, b1 = 0.0, b2 = 0.0, a0 = 1.0, a1 = 0.0, a2 = 0.0;

	switch (type) {
	case EQ_TYPE_HP12:
	case EQ_TYPE_HP48:
		b0 = (1.0 + cw) * 0.5;
		b1 = -(1.0 + cw);
		b2 = (1.0 + cw) * 0.5;
		a0 = 1.0 + alpha;
		a1 = -2.0 * cw;
		a2 = 1.0 - alpha;
		break;
	case EQ_TYPE_LP12:
	case EQ_TYPE_LP48:
		b0 = (1.0 - cw) * 0.5;
		b1 = 1.0 - cw;
		b2 = (1.0 - cw) * 0.5;
		a0 = 1.0 + alpha;
		a1 = -2.0 * cw;
		a2 = 1.0 - alpha;
		break;
	case EQ_TYPE_NOTCH:
		b0 = 1.0;
		b1 = -2.0 * cw;
		b2 = 1.0;
		a0 = 1.0 + alpha;
		a1 = -2.0 * cw;
		a2 = 1.0 - alpha;
		break;
	case EQ_TYPE_LOSHELF: {
		double s_alpha = sw * 0.5 * sqrt((A + 1.0 / A) * (1.0 / clampd(qv, 0.25, 2.0) - 1.0) + 2.0);
		double two_sqA_al = 2.0 * sqrt(A) * s_alpha;
		b0 = A * ((A + 1.0) - (A - 1.0) * cw + two_sqA_al);
		b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cw);
		b2 = A * ((A + 1.0) - (A - 1.0) * cw - two_sqA_al);
		a0 = (A + 1.0) + (A - 1.0) * cw + two_sqA_al;
		a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cw);
		a2 = (A + 1.0) + (A - 1.0) * cw - two_sqA_al;
		break;
	}
	case EQ_TYPE_HISHELF: {
		double s_alpha = sw * 0.5 * sqrt((A + 1.0 / A) * (1.0 / clampd(qv, 0.25, 2.0) - 1.0) + 2.0);
		double two_sqA_al = 2.0 * sqrt(A) * s_alpha;
		b0 = A * ((A + 1.0) + (A - 1.0) * cw + two_sqA_al);
		b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cw);
		b2 = A * ((A + 1.0) + (A - 1.0) * cw - two_sqA_al);
		a0 = (A + 1.0) - (A - 1.0) * cw + two_sqA_al;
		a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cw);
		a2 = (A + 1.0) - (A - 1.0) * cw - two_sqA_al;
		break;
	}
	default: /* EQ_TYPE_BELL */
		if (fabs(gain_db) < 1e-4) {
			biquad_set_unity(b);
			return;
		}
		b0 = 1.0 + alpha * A;
		b1 = -2.0 * cw;
		b2 = 1.0 - alpha * A;
		a0 = 1.0 + alpha / A;
		a1 = -2.0 * cw;
		a2 = 1.0 - alpha / A;
		break;
	}

	double inv_a0 = 1.0 / a0;
	b->b0 = b0 * inv_a0;
	b->b1 = b1 * inv_a0;
	b->b2 = b2 * inv_a0;
	b->a1 = a1 * inv_a0;
	b->a2 = a2 * inv_a0;
}

static void biquad_calc_bp(Biquad* b, double fc, double q, double sr)
{
	double f  = clampd(fc, 20.0, 0.46 * sr);
	double qv = clampd(q, 0.5, 18.0);
	double w0 = 2.0 * M_PI * f / sr;
	double cw = cos(w0);
	double sw = sin(w0);
	double alpha = sw / (2.0 * qv);
	double a0 = 1.0 + alpha;
	b->b0 = alpha / a0;
	b->b1 = 0.0;
	b->b2 = -alpha / a0;
	b->a1 = (-2.0 * cw) / a0;
	b->a2 = (1.0 - alpha) / a0;
}

static void init_os_filters(HxEq8* self)
{
	double sr2 = self->sr * 2.0;
	double fc = 0.43 * self->sr;
	for (int c = 0; c < 2; ++c) {
		for (int s = 0; s < 2; ++s) {
			biquad_calc(&self->os_up[c][s], EQ_TYPE_LP12, fc, 0.0, bw4_q[s], sr2);
			biquad_calc(&self->os_dn[c][s], EQ_TYPE_LP12, fc, 0.0, bw4_q[s], sr2);
			self->os_up[c][s].z1 = self->os_up[c][s].z2 = 0.0;
			self->os_dn[c][s].z1 = self->os_dn[c][s].z2 = 0.0;
		}
	}
}

static LV2_Handle instantiate(const LV2_Descriptor* desc, double rate,
                              const char* bundle_path, const LV2_Feature* const* features)
{
	(void)desc; (void)bundle_path; (void)features;
	HxEq8* self = (HxEq8*)calloc(1, sizeof(HxEq8));
	if (!self) return NULL;
	self->sr = rate > 0.0 ? rate : 48000.0;
	init_os_filters(self);
	return (LV2_Handle)self;
}

static void connect_port(LV2_Handle instance, uint32_t port, void* data)
{
	HxEq8* self = (HxEq8*)instance;
	if (port < HXEQ_N_PORTS) self->port[port] = (float*)data;
}

static void reset_states(HxEq8* self)
{
	for (int b = 0; b < HXEQ_N_BANDS; ++b) {
		for (int c = 0; c < 2; ++c) {
			for (int s = 0; s < 4; ++s) {
				self->bands[b].sec[c][s].z1 = 0.0;
				self->bands[b].sec[c][s].z2 = 0.0;
			}
		}
		self->bands[b].last_sr = 0.0;
	}
	for (int c = 0; c < 2; ++c) {
		self->solo_bp[c].z1 = self->solo_bp[c].z2 = 0.0;
		for (int s = 0; s < 2; ++s) {
			self->os_up[c][s].z1 = self->os_up[c][s].z2 = 0.0;
			self->os_dn[c][s].z1 = self->os_dn[c][s].z2 = 0.0;
		}
	}
	self->last_solo_sr = 0.0;
}

static void activate(LV2_Handle instance)
{
	HxEq8* self = (HxEq8*)instance;
	reset_states(self);
	self->initialized = false;
}

static inline void process_eq_pair(HxEq8* self, int chan_mode, int solo_band, double* s0, double* s1)
{
	double x0 = *s0;
	double x1 = *s1;

	if (chan_mode == EQ_CH_MS) {
		const double inv_sq2 = 0.7071067811865475;
		double m = (x0 + x1) * inv_sq2;
		double s = (x0 - x1) * inv_sq2;
		x0 = m;
		x1 = s;
	}

	if (solo_band >= 1 && solo_band <= HXEQ_N_BANDS) {
		int ch_a = (chan_mode == EQ_CH_STEREO) ? EQ_ASSIGN_BOTH : self->bands[solo_band - 1].ch_assign;
		double y0 = (ch_a == EQ_ASSIGN_R_SIDE) ? 0.0 : biquad_tick(&self->solo_bp[0], x0);
		double y1 = (ch_a == EQ_ASSIGN_L_MID)  ? 0.0 : biquad_tick(&self->solo_bp[1], x1);
		x0 = y0;
		x1 = y1;
	} else {
		for (int b = 0; b < HXEQ_N_BANDS; ++b) {
			EqBand* bd = &self->bands[b];
			if (!bd->active) continue;
			int ch_a = (chan_mode == EQ_CH_STEREO) ? EQ_ASSIGN_BOTH : bd->ch_assign;
			if (ch_a != EQ_ASSIGN_R_SIDE) {
				for (int s = 0; s < bd->n_stages; ++s) {
					x0 = biquad_tick(&bd->sec[0][s], x0);
				}
			}
			if (ch_a != EQ_ASSIGN_L_MID) {
				for (int s = 0; s < bd->n_stages; ++s) {
					x1 = biquad_tick(&bd->sec[1][s], x1);
				}
			}
		}
	}

	if (chan_mode == EQ_CH_MS) {
		const double inv_sq2 = 0.7071067811865475;
		*s0 = (x0 + x1) * inv_sq2;
		*s1 = (x0 - x1) * inv_sq2;
	} else {
		*s0 = x0;
		*s1 = x1;
	}
}

static void run(LV2_Handle instance, uint32_t n_samples)
{
	HxEq8* self = (HxEq8*)instance;
	float* const* P = self->port;
	const float* in_l = P[HXEQ_IN_L];
	const float* in_r = P[HXEQ_IN_R];
	float* out_l = P[HXEQ_OUT_L];
	float* out_r = P[HXEQ_OUT_R];
	if (!in_l || !in_r || !out_l || !out_r) return;

	const bool enabled = !P[HXEQ_ENABLE] || (*P[HXEQ_ENABLE] > 0.5f);
	if (!enabled) {
		if (out_l != in_l) memcpy(out_l, in_l, n_samples * sizeof(float));
		if (out_r != in_r) memcpy(out_r, in_r, n_samples * sizeof(float));
		return;
	}

	const int    chan_mode  = P[HXEQ_CHAN_MODE] ? (int)lrintf(clampf(*P[HXEQ_CHAN_MODE], 0.f, 2.f)) : EQ_CH_STEREO;
	const double scale      = P[HXEQ_SCALE] ? clampd((double)*P[HXEQ_SCALE], 0.0, 200.0) * 0.01 : 1.0;
	const bool   adaptive_q = P[HXEQ_ADAPTIVE_Q] && (*P[HXEQ_ADAPTIVE_Q] > 0.5f);
	const int    solo_band  = P[HXEQ_SOLO_BAND] ? (int)lrintf(clampf(*P[HXEQ_SOLO_BAND], 0.f, 8.f)) : 0;
	const bool   os_on      = P[HXEQ_OVERSAMPLE] && (*P[HXEQ_OVERSAMPLE] > 0.5f);
	const float  out_gain_t = P[HXEQ_OUT_GAIN] ? powf(10.0f, clampf(*P[HXEQ_OUT_GAIN], -24.f, 24.f) * 0.05f) : 1.0f;

	if (os_on != self->last_os) {
		reset_states(self);
		self->last_os = os_on;
	}

	const double eff_sr = os_on ? (self->sr * 2.0) : self->sr;

	for (int b = 0; b < HXEQ_N_BANDS; ++b) {
		int base = HXEQ_BAND_BASE + b * HXEQ_BAND_STRIDE;
		bool on = P[base + 0] ? (*P[base + 0] > 0.5f) : false;
		int type = P[base + 1] ? (int)lrintf(clampf(*P[base + 1], 0.f, 7.f)) : EQ_TYPE_BELL;
		double freq = P[base + 2] ? clampd((double)*P[base + 2], 10.0, 22000.0) : (double)default_band_freqs[b];
		double gain = P[base + 3] ? clampd((double)*P[base + 3], -24.0, 24.0) * scale : 0.0;
		double q    = P[base + 4] ? clampd((double)*P[base + 4], 0.1, 18.0) : 0.7071;
		int ch_a    = P[base + 5] ? (int)lrintf(clampf(*P[base + 5], 0.f, 2.f)) : EQ_ASSIGN_BOTH;

		if (adaptive_q && type == EQ_TYPE_BELL) {
			q = clampd(q * (1.0 + 0.08 * fabs(gain)), 0.1, 18.0);
		}

		EqBand* bd = &self->bands[b];
		bd->active = on;
		bd->ch_assign = ch_a;
		bd->n_stages = (type == EQ_TYPE_HP48 || type == EQ_TYPE_LP48) ? 4 : 1;

		if (on && (type != bd->last_type || freq != bd->last_freq ||
		           gain != bd->last_gain || q != bd->last_q || eff_sr != bd->last_sr)) {
			if (type == EQ_TYPE_HP48 || type == EQ_TYPE_LP48) {
				for (int s = 0; s < 4; ++s) {
					double sq = bw8_q[s];
					if (s == 3) sq = clampd(sq * (q / 0.70710678), 0.5, 18.0);
					biquad_calc(&bd->sec[0][s], type, freq, 0.0, sq, eff_sr);
					bd->sec[1][s].b0 = bd->sec[0][s].b0;
					bd->sec[1][s].b1 = bd->sec[0][s].b1;
					bd->sec[1][s].b2 = bd->sec[0][s].b2;
					bd->sec[1][s].a1 = bd->sec[0][s].a1;
					bd->sec[1][s].a2 = bd->sec[0][s].a2;
				}
			} else {
				biquad_calc(&bd->sec[0][0], type, freq, gain, q, eff_sr);
				bd->sec[1][0].b0 = bd->sec[0][0].b0;
				bd->sec[1][0].b1 = bd->sec[0][0].b1;
				bd->sec[1][0].b2 = bd->sec[0][0].b2;
				bd->sec[1][0].a1 = bd->sec[0][0].a1;
				bd->sec[1][0].a2 = bd->sec[0][0].a2;
			}
			bd->last_type = type;
			bd->last_freq = freq;
			bd->last_gain = gain;
			bd->last_q    = q;
			bd->last_sr   = eff_sr;
		}
	}

	if (solo_band >= 1 && solo_band <= HXEQ_N_BANDS) {
		int base = HXEQ_BAND_BASE + (solo_band - 1) * HXEQ_BAND_STRIDE;
		double sf = P[base + 2] ? clampd((double)*P[base + 2], 20.0, 20000.0) : 1000.0;
		double sq = P[base + 4] ? clampd((double)*P[base + 4], 0.7, 12.0) : 2.0;
		if (sf != self->last_solo_freq || sq != self->last_solo_q || eff_sr != self->last_solo_sr) {
			biquad_calc_bp(&self->solo_bp[0], sf, sq, eff_sr);
			self->solo_bp[1].b0 = self->solo_bp[0].b0;
			self->solo_bp[1].b1 = self->solo_bp[0].b1;
			self->solo_bp[1].b2 = self->solo_bp[0].b2;
			self->solo_bp[1].a1 = self->solo_bp[0].a1;
			self->solo_bp[1].a2 = self->solo_bp[0].a2;
			self->last_solo_freq = sf;
			self->last_solo_q = sq;
			self->last_solo_sr = eff_sr;
		}
	}

	if (!self->initialized) {
		self->out_gain_s = out_gain_t;
		self->initialized = true;
	}
	const float ga = (float)(1.0 - exp(-1.0 / (0.010 * self->sr)));

	for (uint32_t i = 0; i < n_samples; ++i) {
		self->out_gain_s += ga * (out_gain_t - self->out_gain_s);
		double xl = isfinite(in_l[i]) ? (double)in_l[i] : 0.0;
		double xr = isfinite(in_r[i]) ? (double)in_r[i] : 0.0;

		if (os_on) {
			double yl = 0.0, yr = 0.0;
			for (int sub = 0; sub < 2; ++sub) {
				double u0 = (sub == 0) ? (2.0 * xl) : 0.0;
				double u1 = (sub == 0) ? (2.0 * xr) : 0.0;
				u0 = biquad_tick(&self->os_up[0][0], u0);
				u0 = biquad_tick(&self->os_up[0][1], u0);
				u1 = biquad_tick(&self->os_up[1][0], u1);
				u1 = biquad_tick(&self->os_up[1][1], u1);

				process_eq_pair(self, chan_mode, solo_band, &u0, &u1);

				u0 = biquad_tick(&self->os_dn[0][0], u0);
				u0 = biquad_tick(&self->os_dn[0][1], u0);
				u1 = biquad_tick(&self->os_dn[1][0], u1);
				u1 = biquad_tick(&self->os_dn[1][1], u1);
				if (sub == 1) {
					yl = u0;
					yr = u1;
				}
			}
			xl = yl;
			xr = yr;
		} else {
			process_eq_pair(self, chan_mode, solo_band, &xl, &xr);
		}

		float fl = (float)(xl * (double)self->out_gain_s);
		float fr = (float)(xr * (double)self->out_gain_s);
		out_l[i] = isfinite(fl) ? fl : 0.0f;
		out_r[i] = isfinite(fr) ? fr : 0.0f;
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
	HXEQ_URI,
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
