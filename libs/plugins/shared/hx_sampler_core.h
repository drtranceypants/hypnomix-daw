/*
 * Shared real-time-safe C99 DSP core for HypnoMix Simpler and HypnoMix Sampler.
 * Zero heap allocations and zero file I/O in audio-thread functions.
 *
 * Copyright (C) 2026 HypnoMix Contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef HX_SAMPLER_CORE_H
#define HX_SAMPLER_CORE_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sndfile.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define HX_CORE_MAX_PATH      1024
#define HX_CORE_MAX_VOICES    16
#define HX_CORE_LOOP_XFADE    64
#define HX_CHORUS_BUF_SIZE    4096
#define HX_DELAY_BUF_SIZE     131072 /* ~2.7s at 48kHz, power of 2 */

static inline float hx_clampf(float x, float lo, float hi)
{
	return x < lo ? lo : (x > hi ? hi : x);
}

static inline double hx_clampd(double x, double lo, double hi)
{
	return x < lo ? lo : (x > hi ? hi : x);
}

static inline float hx_db_to_lin(float db)
{
	return powf(10.0f, db * 0.05f);
}

/* ------------------------------------------------------------------ */
/* Sample buffer (decoded on worker thread only, never in run())      */
/* ------------------------------------------------------------------ */

typedef struct {
	float*   l;
	float*   r;
	uint32_t frames;
	double   sr;
	char     path[HX_CORE_MAX_PATH];
} HxSampleBuf;

static inline void hx_sample_free(HxSampleBuf* b)
{
	if (!b) return;
	free(b->l);
	free(b->r);
	free(b);
}

static inline HxSampleBuf* hx_sample_load(const char* path)
{
	if (!path || !path[0]) return NULL;

	SF_INFO info;
	memset(&info, 0, sizeof(info));
	SNDFILE* sf = sf_open(path, SFM_READ, &info);
	if (!sf) return NULL;
	if (info.frames <= 0 || info.channels <= 0 || info.frames > (sf_count_t)(1u << 27)) {
		sf_close(sf);
		return NULL;
	}

	uint32_t frames = (uint32_t)info.frames;
	int ch = info.channels;

	float* interleaved = (float*)malloc((size_t)frames * (size_t)ch * sizeof(float));
	float* l = (float*)malloc((size_t)frames * sizeof(float));
	float* r = (float*)malloc((size_t)frames * sizeof(float));
	HxSampleBuf* buf = (HxSampleBuf*)calloc(1, sizeof(HxSampleBuf));
	if (!interleaved || !l || !r || !buf) {
		free(interleaved);
		free(l);
		free(r);
		free(buf);
		sf_close(sf);
		return NULL;
	}

	sf_count_t got = sf_readf_float(sf, interleaved, (sf_count_t)frames);
	sf_close(sf);
	if (got <= 0) {
		free(interleaved);
		free(l);
		free(r);
		free(buf);
		return NULL;
	}

	uint32_t n = (uint32_t)got;
	for (uint32_t i = 0; i < n; ++i) {
		float s0 = interleaved[(size_t)i * (size_t)ch];
		float s1 = (ch >= 2) ? interleaved[(size_t)i * (size_t)ch + 1] : s0;
		l[i] = s0;
		r[i] = s1;
	}
	free(interleaved);

	buf->l = l;
	buf->r = r;
	buf->frames = n;
	buf->sr = info.samplerate > 0 ? (double)info.samplerate : 48000.0;
	strncpy(buf->path, path, HX_CORE_MAX_PATH - 1);
	buf->path[HX_CORE_MAX_PATH - 1] = '\0';
	return buf;
}

/* 4-point Catmull-Rom / Hermite cubic interpolation (audio-thread safe) */
static inline float hx_cubic_read(const float* data, uint32_t total, double pos)
{
	if (!data || total == 0) return 0.0f;
	if (pos <= 0.0) return data[0];
	if (pos >= (double)(total - 1)) return data[total - 1];

	uint32_t i1 = (uint32_t)pos;
	float t = (float)(pos - (double)i1);
	if (t < 1e-7f) return data[i1]; /* bit-exact at integer positions */

	uint32_t i0 = (i1 > 0) ? (i1 - 1) : 0;
	uint32_t i2 = (i1 + 1 < total) ? (i1 + 1) : (total - 1);
	uint32_t i3 = (i1 + 2 < total) ? (i1 + 2) : (total - 1);

	float y0 = data[i0];
	float y1 = data[i1];
	float y2 = data[i2];
	float y3 = data[i3];

	float c0 = y1;
	float c1 = 0.5f * (y2 - y0);
	float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
	float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
	return ((c3 * t + c2) * t + c1) * t + c0;
}

/* ------------------------------------------------------------------ */
/* Per-voice TPT State-Variable Filter (LP12/LP24/BP12/HP12/Notch)    */
/* ------------------------------------------------------------------ */

enum {
	HX_FLT_OFF   = 0,
	HX_FLT_LP12  = 1,
	HX_FLT_LP24  = 2,
	HX_FLT_BP12  = 3,
	HX_FLT_HP12  = 4,
	HX_FLT_NOTCH = 5
};

typedef struct {
	float ic1_l, ic2_l;
	float ic1_r, ic2_r;
	float ic1_l2, ic2_l2;
	float ic1_r2, ic2_r2;
} HxSvf;

static inline void hx_svf_reset(HxSvf* f)
{
	memset(f, 0, sizeof(*f));
}

static inline float hx_svf_tick_ch(float v0, float g, float k, int mode, float* ic1, float* ic2)
{
	float a1 = 1.0f / (1.0f + g * (g + k));
	float a2 = g * a1;
	float a3 = g * a2;
	float v3 = v0 - *ic2;
	float v1 = a1 * (*ic1) + a2 * v3;
	float v2 = *ic2 + a2 * (*ic1) + a3 * v3;
	*ic1 = 2.0f * v1 - *ic1;
	*ic2 = 2.0f * v2 - *ic2;

	switch (mode) {
	case HX_FLT_LP12:
	case HX_FLT_LP24:  return v2;
	case HX_FLT_BP12:  return v1;
	case HX_FLT_HP12:  return v0 - k * v1 - v2;
	case HX_FLT_NOTCH: return v0 - k * v1;
	default:           return v0;
	}
}

static inline void hx_svf_process(HxSvf* f, int mode, float cutoff_hz, float res_0_1,
                                  double sr, float* l, float* r)
{
	if (mode == HX_FLT_OFF) return;
	float fc = hx_clampf(cutoff_hz, 20.0f, (float)(sr * 0.45));
	float g = tanf((float)M_PI * fc / (float)sr);
	float q = 0.5f + hx_clampf(res_0_1, 0.0f, 0.96f) * 9.5f;
	float k = 1.0f / q;

	*l = hx_svf_tick_ch(*l, g, k, mode, &f->ic1_l, &f->ic2_l);
	*r = hx_svf_tick_ch(*r, g, k, mode, &f->ic1_r, &f->ic2_r);
	if (mode == HX_FLT_LP24) {
		*l = hx_svf_tick_ch(*l, g, k, HX_FLT_LP12, &f->ic1_l2, &f->ic2_l2);
		*r = hx_svf_tick_ch(*r, g, k, HX_FLT_LP12, &f->ic1_r2, &f->ic2_r2);
	}
}

/* Per-voice multi-mode distortion (Warm Tape, Tube, Wavefold, Bitcrush) */
enum {
	HX_DIST_TAPE     = 0,
	HX_DIST_TUBE     = 1,
	HX_DIST_WAVEFOLD = 2,
	HX_DIST_BITCRUSH = 3
};

static inline float hx_distort_sample(float x, float drive_0_1, int mode)
{
	float d = hx_clampf(drive_0_1, 0.0f, 1.0f);
	if (d < 1e-4f) return x;
	switch (mode) {
	case HX_DIST_TUBE: {
		/* Asymmetric even-harmonic triode warmth */
		float g = 1.0f + d * 10.0f;
		float u = x * g + 0.15f * d;
		float y = (u >= 0.0f) ? tanhf(u) : (tanhf(u * 0.75f) / 0.75f);
		return (y - tanhf(0.15f * d)) / tanhf(g);
	}
	case HX_DIST_WAVEFOLD: {
		/* Smooth sine wavefolder (expressive under MPE Pressure/Slide) */
		float g = 1.0f + d * 5.0f;
		return sinf(x * g * (float)(M_PI * 0.5)) * (1.0f - 0.25f * d);
	}
	case HX_DIST_BITCRUSH: {
		/* Continuous bit-depth reduction (16-bit down to ~3-bit) */
		float steps = powf(2.0f, 12.0f - d * 9.5f);
		return floorf(x * steps + 0.5f) / steps;
	}
	default: { /* HX_DIST_TAPE */
		float g = 1.0f + d * 11.0f;
		return tanhf(x * g) / tanhf(g);
	}
	}
}

static inline float hx_drive_sample(float x, float drive_0_1)
{
	return hx_distort_sample(x, drive_0_1, HX_DIST_TAPE);
}

/* Push 3 / MPE per-axis response curve shaper (deadzone + exp/log curve) */
static inline float hx_mpe_shape(float x_0_1, float deadzone, float curve_m1_p1)
{
	float dz = hx_clampf(deadzone, 0.0f, 0.25f);
	float u = hx_clampf(x_0_1, 0.0f, 1.0f);
	if (u <= dz) return 0.0f;
	u = (u - dz) / (1.0f - dz);
	float c = hx_clampf(curve_m1_p1, -1.0f, 1.0f);
	if (fabsf(c) < 1e-4f) return u;
	return powf(u, powf(3.0f, -c));
}

/* ------------------------------------------------------------------ */
/* Per-voice ADSR Envelope                                            */
/* ------------------------------------------------------------------ */

enum {
	HX_ENV_IDLE    = 0,
	HX_ENV_ATTACK  = 1,
	HX_ENV_DECAY   = 2,
	HX_ENV_SUSTAIN = 3,
	HX_ENV_RELEASE = 4
};

typedef struct {
	int   stage;
	float val;
} HxAdsr;

static inline void hx_adsr_trigger(HxAdsr* e, float attack_s)
{
	if (attack_s <= 0.0001f) {
		e->val = 1.0f;
		e->stage = HX_ENV_DECAY;
	} else {
		e->val = 0.0f;
		e->stage = HX_ENV_ATTACK;
	}
}

static inline void hx_adsr_release(HxAdsr* e)
{
	if (e->stage != HX_ENV_IDLE) {
		e->stage = HX_ENV_RELEASE;
	}
}

static inline float hx_adsr_tick(HxAdsr* e, float atk_s, float dec_s, float sus, float rel_s, double sr)
{
	sus = hx_clampf(sus, 0.0f, 1.0f);
	switch (e->stage) {
	case HX_ENV_ATTACK: {
		if (atk_s <= 0.0001f) {
			e->val = 1.0f;
			e->stage = HX_ENV_DECAY;
		} else {
			e->val += (float)(1.0 / (atk_s * sr));
			if (e->val >= 1.0f) {
				e->val = 1.0f;
				e->stage = HX_ENV_DECAY;
			}
		}
		break;
	}
	case HX_ENV_DECAY: {
		if (dec_s <= 0.0001f || e->val <= sus) {
			e->val = sus;
			e->stage = HX_ENV_SUSTAIN;
		} else {
			e->val -= (float)((1.0f - sus) / (dec_s * sr));
			if (e->val <= sus) {
				e->val = sus;
				e->stage = HX_ENV_SUSTAIN;
			}
		}
		break;
	}
	case HX_ENV_SUSTAIN:
		e->val = sus;
		break;
	case HX_ENV_RELEASE: {
		if (rel_s <= 0.0001f) {
			e->val = 0.0f;
			e->stage = HX_ENV_IDLE;
		} else {
			e->val -= (float)(1.0 / (rel_s * sr));
			if (e->val <= 0.0f) {
				e->val = 0.0f;
				e->stage = HX_ENV_IDLE;
			}
		}
		break;
	}
	default:
		e->val = 0.0f;
		break;
	}
	return e->val;
}

/* ------------------------------------------------------------------ */
/* Per-voice LFO                                                      */
/* ------------------------------------------------------------------ */

enum {
	HX_LFO_SINE = 0,
	HX_LFO_TRI  = 1,
	HX_LFO_SAW  = 2,
	HX_LFO_SQR  = 3
};

typedef struct {
	double phase;
} HxLfo;

static inline float hx_lfo_tick(HxLfo* lfo, float rate_hz, int shape, double sr)
{
	double p = lfo->phase;
	lfo->phase += (double)hx_clampf(rate_hz, 0.05f, 25.0f) / sr;
	if (lfo->phase >= 1.0) lfo->phase -= 1.0;

	switch (shape) {
	case HX_LFO_TRI:
		return (p < 0.5) ? (float)(4.0 * p - 1.0) : (float)(3.0 - 4.0 * p);
	case HX_LFO_SAW:
		return (float)(2.0 * p - 1.0);
	case HX_LFO_SQR:
		return (p < 0.5) ? 1.0f : -1.0f;
	default: /* SINE */
		return sinf((float)(2.0 * M_PI * p));
	}
}

/* ------------------------------------------------------------------ */
/* 16-Channel MPE MIDI State                                          */
/* ------------------------------------------------------------------ */

typedef struct {
	float bend_norm[16];     /* -1..+1 per MIDI channel */
	float pressure[16];      /* 0..1 per MIDI channel (channel aftertouch) */
	float slide[16];         /* 0..1 per MIDI channel (CC 74, centered at 0.5) */
	float modwheel;          /* CC 1 global */
	uint8_t rpn_msb[16];
	uint8_t rpn_lsb[16];
	float rpn_bend_range[16]; /* 0 = use plugin parameter default */
} HxMpeState;

static inline void hx_mpe_reset(HxMpeState* m)
{
	memset(m, 0, sizeof(*m));
	for (int c = 0; c < 16; ++c) {
		m->slide[c] = 0.5f;
		m->rpn_msb[c] = 127;
		m->rpn_lsb[c] = 127;
	}
}

static inline void hx_mpe_handle_cc(HxMpeState* m, int ch, uint8_t cc, uint8_t val)
{
	if (ch < 0 || ch >= 16) return;
	switch (cc) {
	case 1:
		m->modwheel = (float)val / 127.0f;
		break;
	case 74: /* MPE Slide (Timbre) */
		m->slide[ch] = (float)val / 127.0f;
		break;
	case 101:
		m->rpn_msb[ch] = val;
		break;
	case 100:
		m->rpn_lsb[ch] = val;
		break;
	case 6: /* RPN Data Entry MSB */
		if (m->rpn_msb[ch] == 0 && m->rpn_lsb[ch] == 0 && val > 0) {
			m->rpn_bend_range[ch] = (float)val;
		}
		break;
	default:
		break;
	}
}

static inline void hx_mpe_handle_bend(HxMpeState* m, int ch, uint8_t lsb, uint8_t msb)
{
	if (ch < 0 || ch >= 16) return;
	int raw = ((int)msb << 7) | (int)lsb;
	m->bend_norm[ch] = (float)(raw - 8192) / 8192.0f;
}

static inline void hx_mpe_handle_pressure(HxMpeState* m, int ch, uint8_t val)
{
	if (ch < 0 || ch >= 16) return;
	m->pressure[ch] = (float)val / 127.0f;
}

/* ------------------------------------------------------------------ */
/* Built-in Stereo FX Bus: Quadrature Chorus + Damped Space/Delay     */
/* ------------------------------------------------------------------ */

typedef struct {
	float chorus_l[HX_CHORUS_BUF_SIZE];
	float chorus_r[HX_CHORUS_BUF_SIZE];
	uint32_t chorus_idx;
	double chorus_phase;

	float delay_l[HX_DELAY_BUF_SIZE];
	float delay_r[HX_DELAY_BUF_SIZE];
	uint32_t delay_idx;
	float damp_l;
	float damp_r;
} HxStereoFx;

static inline void hx_fx_reset(HxStereoFx* fx)
{
	memset(fx, 0, sizeof(*fx));
}

static inline void hx_fx_process(HxStereoFx* fx, double sr,
                                 float chorus_rate, float chorus_depth, float chorus_mix,
                                 float space_time_s, float space_fb, float space_damp, float space_mix,
                                 float send_l, float send_r,
                                 float* out_l, float* out_r)
{
	float wet_l = send_l;
	float wet_r = send_r;

	/* 1. Quadrature Stereo Chorus */
	if (chorus_mix > 0.0005f) {
		fx->chorus_l[fx->chorus_idx] = wet_l;
		fx->chorus_r[fx->chorus_idx] = wet_r;

		float base_ms = 7.0f;
		float mod_ms = hx_clampf(chorus_depth, 0.0f, 1.0f) * 5.0f;
		float s1 = sinf((float)(2.0 * M_PI * fx->chorus_phase));
		float s2 = cosf((float)(2.0 * M_PI * fx->chorus_phase));
		fx->chorus_phase += (double)hx_clampf(chorus_rate, 0.05f, 8.0f) / sr;
		if (fx->chorus_phase >= 1.0) fx->chorus_phase -= 1.0;

		float d_l = (base_ms + mod_ms * s1) * 0.001f * (float)sr;
		float d_r = (base_ms + mod_ms * s2) * 0.001f * (float)sr;
		uint32_t mask = HX_CHORUS_BUF_SIZE - 1;

		double rp_l = (double)fx->chorus_idx - (double)d_l;
		while (rp_l < 0.0) rp_l += (double)HX_CHORUS_BUF_SIZE;
		uint32_t i0_l = ((uint32_t)rp_l) & mask;
		uint32_t i1_l = (i0_l + 1) & mask;
		float f_l = (float)(rp_l - floor(rp_l));
		float cl = fx->chorus_l[i0_l] + f_l * (fx->chorus_l[i1_l] - fx->chorus_l[i0_l]);

		double rp_r = (double)fx->chorus_idx - (double)d_r;
		while (rp_r < 0.0) rp_r += (double)HX_CHORUS_BUF_SIZE;
		uint32_t i0_r = ((uint32_t)rp_r) & mask;
		uint32_t i1_r = (i0_r + 1) & mask;
		float f_r = (float)(rp_r - floor(rp_r));
		float cr = fx->chorus_r[i0_r] + f_r * (fx->chorus_r[i1_r] - fx->chorus_r[i0_r]);

		fx->chorus_idx = (fx->chorus_idx + 1) & mask;
		float cm = hx_clampf(chorus_mix, 0.0f, 1.0f);
		wet_l = wet_l * (1.0f - cm) + cl * cm;
		wet_r = wet_r * (1.0f - cm) + cr * cm;
	}

	/* 2. Stereo Damped Space / Delay */
	if (space_mix > 0.0005f) {
		uint32_t dmask = HX_DELAY_BUF_SIZE - 1;
		float t_s = hx_clampf(space_time_s, 0.02f, 2.0f);
		uint32_t ds_l = (uint32_t)(t_s * (float)sr);
		uint32_t ds_r = (uint32_t)(t_s * 1.13f * (float)sr); /* stereo offset for width */
		if (ds_l >= HX_DELAY_BUF_SIZE - 2) ds_l = HX_DELAY_BUF_SIZE - 2;
		if (ds_r >= HX_DELAY_BUF_SIZE - 2) ds_r = HX_DELAY_BUF_SIZE - 2;

		float dl = fx->delay_l[(fx->delay_idx - ds_l) & dmask];
		float dr = fx->delay_r[(fx->delay_idx - ds_r) & dmask];

		float damp = hx_clampf(space_damp, 0.0f, 0.92f);
		fx->damp_l = dl * (1.0f - damp) + fx->damp_l * damp;
		fx->damp_r = dr * (1.0f - damp) + fx->damp_r * damp;

		float fb = hx_clampf(space_fb, 0.0f, 0.88f);
		/* Gentle ping-pong / cross-feed smear for lush space */
		fx->delay_l[fx->delay_idx] = wet_l + (fx->damp_l * 0.75f + fx->damp_r * 0.25f) * fb;
		fx->delay_r[fx->delay_idx] = wet_r + (fx->damp_r * 0.75f + fx->damp_l * 0.25f) * fb;
		fx->delay_idx = (fx->delay_idx + 1) & dmask;

		float sm = hx_clampf(space_mix, 0.0f, 1.0f);
		*out_l += fx->damp_l * sm;
		*out_r += fx->damp_r * sm;
	}

	if (chorus_mix > 0.0005f) {
		float cm = hx_clampf(chorus_mix, 0.0f, 1.0f);
		*out_l += (wet_l - send_l) * cm;
		*out_r += (wet_r - send_r) * cm;
	}
}

#endif /* HX_SAMPLER_CORE_H */
