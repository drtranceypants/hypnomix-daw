/*
 * HypnoMix Shifter: Pitch Shifter / Hilbert SSB Frequency Shifter / Ring Modulator LV2.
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

#define HXS_URI        "urn:hypnomix:shifter"
#define HXS_GRAIN_BUF  16384 /* power of 2, > 340 ms @ 48 kHz */
#define HXS_GRAIN_MASK (HXS_GRAIN_BUF - 1)

typedef enum {
	HXS_MODE = 0,
	HXS_COARSE,
	HXS_FINE,
	HXS_FREQ_SHIFT,
	HXS_SPREAD,
	HXS_DELAY_MS,
	HXS_FEEDBACK,
	HXS_TONE,
	HXS_LFO_RATE,
	HXS_LFO_DEPTH,
	HXS_MIX,
	HXS_ENABLE,
	HXS_IN_L,
	HXS_IN_R,
	HXS_OUT_L,
	HXS_OUT_R,
	HXS_N_PORTS
} PortIndex;

enum {
	SHIFTER_PITCH   = 0,
	SHIFTER_FREQ    = 1,
	SHIFTER_RINGMOD = 2
};

/* Olli Niemitalo 12th-order IIR allpass Hilbert transformer (2 branches x 4 stages, <0.7 deg error 15 Hz..20 kHz) */
static const double hilb_a[4] = {
	0.6923878,
	0.9360654322959,
	0.9882295226860,
	0.9987488452737
};
static const double hilb_b[4] = {
	0.4021921162426,
	0.8561710882420,
	0.9722909545651,
	0.9952884791278
};

typedef struct {
	double x1, x2, y1, y2;
} Allpass2;

typedef struct {
	Allpass2 ap_a[4];
	Allpass2 ap_b[4];
	double   delay1; /* 1-sample delay on branch B for exact 90-deg quadrature */
} HilbertState;

typedef struct {
	float*   port[HXS_N_PORTS];
	double   sr;

	/* Pitch shifter grain ring buffers */
	float    grain_buf[2][HXS_GRAIN_BUF];
	uint32_t grain_wr;
	double   grain_phase[2];
	double   grain_len;

	/* Hilbert SSB state */
	HilbertState hilb[2];
	double       osc_phase[2];

	/* Feedback delay line (allocated in instantiate) */
	float*   fb_buf[2];
	uint32_t fb_size;
	uint32_t fb_mask;
	uint32_t fb_wr;
	float    fb_prev[2];

	/* Tone 1-pole LPF */
	float    tone_z[2];

	/* LFO */
	double   lfo_phase;
	float    mix_s;
	bool     initialized;
} HxShifter;

static inline float clampf(float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static inline double clampd(double v, double lo, double hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static inline float sanitizef(float v)
{
	if (!(v == v) || !isfinite(v) || fabsf(v) < 1e-25f) return 0.0f;
	return v;
}

/* 2nd-order allpass H(z) = (a^2 - z^-2) / (1 - a^2 z^-2) */
static inline double ap2_tick(Allpass2* s, double a2, double x)
{
	double y = a2 * (x + s->y2) - s->x2;
	if (!(fabs(y) >= 1e-30) || !isfinite(y)) y = 0.0;
	s->x2 = s->x1;
	s->x1 = x;
	s->y2 = s->y1;
	s->y1 = y;
	return y;
}

static inline void hilbert_process(HilbertState* h, double x, double* out_i, double* out_q)
{
	double a = x;
	double b = x;
	for (int k = 0; k < 4; ++k) {
		a = ap2_tick(&h->ap_a[k], hilb_a[k] * hilb_a[k], a);
		b = ap2_tick(&h->ap_b[k], hilb_b[k] * hilb_b[k], b);
	}
	/* Branch B leads Branch A*z^-1 by +90 deg -> I = b (cos), Q = delay(a) (sin) */
	*out_i = b;
	*out_q = h->delay1;
	h->delay1 = a;
}

static inline float ring_read_cubic(const float* buf, uint32_t mask, uint32_t wr, double d)
{
	if (d < 1.0) d = 1.0;
	double max_d = (double)(mask - 4);
	if (d > max_d) d = max_d;
	uint32_t id = (uint32_t)d;
	float frac = (float)(d - (double)id);
	uint32_t i1 = (wr - id) & mask;
	uint32_t i0 = (i1 + 1) & mask;
	uint32_t i2 = (i1 - 1) & mask;
	uint32_t i3 = (i1 - 2) & mask;
	float y0 = buf[i0], y1 = buf[i1], y2 = buf[i2], y3 = buf[i3];
	float c0 = y1;
	float c1 = 0.5f * (y2 - y0);
	float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
	float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
	return ((c3 * frac + c2) * frac + c1) * frac + c0;
}

static LV2_Handle instantiate(const LV2_Descriptor* desc, double rate,
                              const char* bundle_path, const LV2_Feature* const* features)
{
	(void)desc; (void)bundle_path; (void)features;
	HxShifter* self = (HxShifter*)calloc(1, sizeof(HxShifter));
	if (!self) return NULL;
	self->sr = rate > 0.0 ? rate : 48000.0;
	self->grain_len = 0.045 * self->sr; /* 45 ms Hann grain */
	if (self->grain_len < 256.0) self->grain_len = 256.0;
	if (self->grain_len > (double)(HXS_GRAIN_BUF - 32)) self->grain_len = (double)(HXS_GRAIN_BUF - 32);

	uint32_t need = (uint32_t)(2.2 * self->sr) + 32;
	uint32_t sz = 1024;
	while (sz < need) sz <<= 1;
	self->fb_size = sz;
	self->fb_mask = sz - 1;
	self->fb_buf[0] = (float*)calloc(sz, sizeof(float));
	self->fb_buf[1] = (float*)calloc(sz, sizeof(float));
	if (!self->fb_buf[0] || !self->fb_buf[1]) {
		free(self->fb_buf[0]);
		free(self->fb_buf[1]);
		free(self);
		return NULL;
	}
	return (LV2_Handle)self;
}

static void connect_port(LV2_Handle instance, uint32_t port, void* data)
{
	HxShifter* self = (HxShifter*)instance;
	if (port < HXS_N_PORTS) self->port[port] = (float*)data;
}

static void activate(LV2_Handle instance)
{
	HxShifter* self = (HxShifter*)instance;
	memset(self->grain_buf, 0, sizeof(self->grain_buf));
	memset(self->hilb, 0, sizeof(self->hilb));
	memset(self->fb_buf[0], 0, self->fb_size * sizeof(float));
	memset(self->fb_buf[1], 0, self->fb_size * sizeof(float));
	self->grain_wr = 0;
	self->grain_phase[0] = 0.0;
	self->grain_phase[1] = 0.0;
	self->osc_phase[0] = 0.0;
	self->osc_phase[1] = 0.0;
	self->fb_wr = 0;
	self->fb_prev[0] = self->fb_prev[1] = 0.0f;
	self->tone_z[0] = self->tone_z[1] = 0.0f;
	self->lfo_phase = 0.0;
	self->initialized = false;
}

static void run(LV2_Handle instance, uint32_t n_samples)
{
	HxShifter* self = (HxShifter*)instance;
	float* const* P = self->port;
	const float* in_l = P[HXS_IN_L];
	const float* in_r = P[HXS_IN_R];
	float* out_l = P[HXS_OUT_L];
	float* out_r = P[HXS_OUT_R];
	if (!in_l || !in_r || !out_l || !out_r) return;

	const bool   enabled    = !P[HXS_ENABLE] || (*P[HXS_ENABLE] > 0.5f);
	const int    mode       = P[HXS_MODE] ? (int)lrintf(clampf(*P[HXS_MODE], 0.f, 2.f)) : SHIFTER_PITCH;
	const double coarse     = P[HXS_COARSE] ? clampd((double)*P[HXS_COARSE], -24.0, 24.0) : 0.0;
	const double fine       = P[HXS_FINE] ? clampd((double)*P[HXS_FINE], -50.0, 50.0) : 0.0;
	const double freq_shift = P[HXS_FREQ_SHIFT] ? clampd((double)*P[HXS_FREQ_SHIFT], -5000.0, 5000.0) : 0.0;
	const double spread     = P[HXS_SPREAD] ? clampd((double)*P[HXS_SPREAD], -100.0, 100.0) * 0.01 : 0.0;
	const double delay_ms   = P[HXS_DELAY_MS] ? clampd((double)*P[HXS_DELAY_MS], 0.0, 2000.0) : 0.0;
	const float  fb         = P[HXS_FEEDBACK] ? clampf(*P[HXS_FEEDBACK] * 0.01f, 0.0f, 0.95f) : 0.0f;
	const double tone_hz    = P[HXS_TONE] ? clampd((double)*P[HXS_TONE], 500.0, 20000.0) : 16000.0;
	const double lfo_rate   = P[HXS_LFO_RATE] ? clampd((double)*P[HXS_LFO_RATE], 0.05, 20.0) : 1.0;
	const double lfo_depth  = P[HXS_LFO_DEPTH] ? clampd((double)*P[HXS_LFO_DEPTH] * 0.01, 0.0, 1.0) : 0.0;
	const float  mix_t      = enabled ? (P[HXS_MIX] ? clampf(*P[HXS_MIX] * 0.01f, 0.0f, 1.0f) : 1.0f) : 0.0f;

	if (!self->initialized) {
		self->mix_s = mix_t;
		self->initialized = true;
	}

	const float  mix_a    = (float)(1.0 - exp(-1.0 / (0.015 * self->sr)));
	const float  tone_a   = (tone_hz >= 19900.0) ? 1.0f : (float)(1.0 - exp(-2.0 * M_PI * tone_hz / self->sr));
	const double lfo_inc  = lfo_rate / self->sr;
	const double fb_dsamp = delay_ms * 0.001 * self->sr;

	for (uint32_t i = 0; i < n_samples; ++i) {
		float xl = sanitizef(in_l[i]);
		float xr = sanitizef(in_r[i]);
		self->mix_s += mix_a * (mix_t - self->mix_s);

		double lfo = sin(2.0 * M_PI * self->lfo_phase);
		self->lfo_phase += lfo_inc;
		if (self->lfo_phase >= 1.0) self->lfo_phase -= 1.0;

		float src[2] = {
			xl + self->fb_prev[0] * fb,
			xr + self->fb_prev[1] * fb
		};
		float wet[2] = { 0.0f, 0.0f };

		/* Always write pitch grain buffer to avoid clicks on mode switch */
		self->grain_buf[0][self->grain_wr] = src[0];
		self->grain_buf[1][self->grain_wr] = src[1];

		if (mode == SHIFTER_PITCH) {
			double st_base = coarse + fine * 0.01 + lfo * lfo_depth * 2.0;
			double st_ch[2] = { st_base + spread * 0.5, st_base - spread * 0.5 };
			for (int c = 0; c < 2; ++c) {
				double ratio = pow(2.0, st_ch[c] / 12.0);
				double ph_inc = (1.0 - ratio) / self->grain_len;
				self->grain_phase[c] += ph_inc;
				self->grain_phase[c] -= floor(self->grain_phase[c]);

				double p0 = self->grain_phase[c];
				double p1 = p0 + 0.5;
				if (p1 >= 1.0) p1 -= 1.0;

				float w0 = 0.5f * (1.0f - cosf((float)(2.0 * M_PI * p0)));
				float w1 = 0.5f * (1.0f - cosf((float)(2.0 * M_PI * p1)));

				float s0 = ring_read_cubic(self->grain_buf[c], HXS_GRAIN_MASK, self->grain_wr, 2.0 + p0 * self->grain_len);
				float s1 = ring_read_cubic(self->grain_buf[c], HXS_GRAIN_MASK, self->grain_wr, 2.0 + p1 * self->grain_len);
				wet[c] = s0 * w0 + s1 * w1;
			}
		} else if (mode == SHIFTER_FREQ) {
			double f_mod = freq_shift + lfo * lfo_depth * 500.0;
			double spread_hz = spread * (fabs(f_mod) > 1.0 ? fabs(f_mod) * 0.5 : 50.0);
			double f_ch[2] = { f_mod + spread_hz, f_mod - spread_hz };
			for (int c = 0; c < 2; ++c) {
				double hi, hq;
				hilbert_process(&self->hilb[c], (double)src[c], &hi, &hq);
				double th = 2.0 * M_PI * self->osc_phase[c];
				wet[c] = (float)(hi * cos(th) - hq * sin(th));
				self->osc_phase[c] += f_ch[c] / self->sr;
				self->osc_phase[c] -= floor(self->osc_phase[c]);
			}
		} else { /* SHIFTER_RINGMOD */
			double f_mod = freq_shift + lfo * lfo_depth * 500.0;
			double spread_hz = spread * (fabs(f_mod) > 1.0 ? fabs(f_mod) * 0.5 : 50.0);
			double f_ch[2] = { f_mod + spread_hz, f_mod - spread_hz };
			for (int c = 0; c < 2; ++c) {
				double th = 2.0 * M_PI * self->osc_phase[c];
				wet[c] = (float)((double)src[c] * cos(th));
				self->osc_phase[c] += f_ch[c] / self->sr;
				self->osc_phase[c] -= floor(self->osc_phase[c]);
			}
		}
		self->grain_wr = (self->grain_wr + 1) & HXS_GRAIN_MASK;

		/* Tone LPF + Feedback Delay */
		for (int c = 0; c < 2; ++c) {
			self->tone_z[c] = sanitizef(self->tone_z[c] + tone_a * (wet[c] - self->tone_z[c]));
			float y = self->tone_z[c];
			self->fb_buf[c][self->fb_wr] = 1.5f * tanhf(y / 1.5f);
			if (fb_dsamp >= 1.0) {
				float del = ring_read_cubic(self->fb_buf[c], self->fb_mask, self->fb_wr, fb_dsamp);
				self->fb_prev[c] = sanitizef(del);
				wet[c] = del;
			} else {
				self->fb_prev[c] = sanitizef(1.5f * tanhf(y / 1.5f));
				wet[c] = y;
			}
		}
		self->fb_wr = (self->fb_wr + 1) & self->fb_mask;

		float m = self->mix_s;
		out_l[i] = sanitizef(xl * (1.0f - m) + wet[0] * m);
		out_r[i] = sanitizef(xr * (1.0f - m) + wet[1] * m);
	}
}

static void cleanup(LV2_Handle instance)
{
	HxShifter* self = (HxShifter*)instance;
	if (self) {
		free(self->fb_buf[0]);
		free(self->fb_buf[1]);
		free(self);
	}
}

static const void* extension_data(const char* uri)
{
	(void)uri;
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

LV2_SYMBOL_EXPORT const LV2_Descriptor* lv2_descriptor(uint32_t index)
{
	return index == 0 ? &descriptor : NULL;
}
