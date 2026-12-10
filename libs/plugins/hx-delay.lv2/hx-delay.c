/*
 * HypnoMix Delay: Stereo / Ping-Pong / Echo Delay LV2 plugin.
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
#include <lv2/atom/atom.h>
#include <lv2/atom/util.h>
#include <lv2/core/lv2.h>
#include <lv2/time/time.h>
#include <lv2/urid/urid.h>
#else
#include <lv2/lv2plug.in/ns/ext/atom/atom.h>
#include <lv2/lv2plug.in/ns/ext/atom/util.h>
#include <lv2/lv2plug.in/ns/ext/time/time.h>
#include <lv2/lv2plug.in/ns/ext/urid/urid.h>
#include <lv2/lv2plug.in/ns/lv2core/lv2.h>
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define HXD_URI         "urn:hypnomix:delay"
#define HXD_DEFAULT_BPM 120.0
#define HXD_MAX_SEC     5.0

typedef enum {
	HXD_SYNC = 0,
	HXD_LINK,
	HXD_TIME_L,
	HXD_TIME_R,
	HXD_DIV_L,
	HXD_DIV_R,
	HXD_OFFSET,
	HXD_PINGPONG,
	HXD_DELAY_MODE,
	HXD_FEEDBACK,
	HXD_FREEZE,
	HXD_HPF,
	HXD_LPF,
	HXD_MOD_RATE,
	HXD_MOD_DEPTH,
	HXD_DUCK,
	HXD_MIX,
	HXD_ENABLE,
	HXD_BPM_IN,
	HXD_IN_L,
	HXD_IN_R,
	HXD_OUT_L,
	HXD_OUT_R,
	HXD_N_PORTS
} PortIndex;

enum {
	HXD_MODE_REPITCH = 0,
	HXD_MODE_FADE    = 1,
	HXD_MODE_JUMP    = 2
};

static const double hxd_div_beats[] = {
	0.125,     /* 0: 1/32 */
	0.25,      /* 1: 1/16 */
	1.0 / 3.0, /* 2: 1/8T */
	0.5,       /* 3: 1/8  */
	0.75,      /* 4: 1/8D */
	2.0 / 3.0, /* 5: 1/4T */
	1.0,       /* 6: 1/4  */
	1.5,       /* 7: 1/4D */
	2.0,       /* 8: 1/2  */
	3.0,       /* 9: 1/2D */
	4.0,       /* 10: 1/1 */
	8.0        /* 11: 2/1 */
};
#define HXD_N_DIVS ((int)(sizeof(hxd_div_beats) / sizeof(hxd_div_beats[0])))

typedef struct {
	LV2_URID atom_Blank;
	LV2_URID atom_Object;
	LV2_URID atom_Float;
	LV2_URID atom_Double;
	LV2_URID time_Position;
	LV2_URID time_beatsPerMinute;
} DelayURIs;

typedef struct {
	double b0, b1, b2, a1, a2;
	double z1, z2;
} Biquad;

typedef struct {
	float*                   port[HXD_N_PORTS];
	const LV2_Atom_Sequence* bpm_in;
	LV2_URID_Map*            map;
	DelayURIs                uris;

	double   sr;
	double   bpm;
	float*   buf[2];
	uint32_t buf_size;
	uint32_t buf_mask;
	uint32_t wr;

	/* Delay time state per channel */
	double cur_d[2];      /* current read delay in samples (Repitch/Jump) */
	double fade_from[2];  /* old delay in samples (Fade mode) */
	double fade_to[2];    /* new delay in samples (Fade mode) */
	int    fade_left[2];
	int    fade_len;

	/* Feedback filters */
	Biquad hpf[2];
	Biquad lpf[2];
	float  last_hpf;
	float  last_lpf;

	/* LFO & Ducking & smoothing */
	double lfo_phase;
	double duck_env;
	float  mix_s;
	bool   initialized;
} HxDelay;

static inline double clampd(double v, double lo, double hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static inline float clampf(float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static inline float sanitizef(float v)
{
	if (!(v == v) || !isfinite(v) || fabsf(v) < 1e-25f) return 0.0f;
	return v;
}

static void biquad_set_hpf(Biquad* b, double fc, double sr)
{
	double f = clampd(fc, 10.0, 0.45 * sr);
	double w0 = 2.0 * M_PI * f / sr;
	double cw = cos(w0);
	double alpha = sin(w0) / 1.4142135623730951;
	double a0 = 1.0 + alpha;
	b->b0 = (1.0 + cw) * 0.5 / a0;
	b->b1 = -(1.0 + cw) / a0;
	b->b2 = (1.0 + cw) * 0.5 / a0;
	b->a1 = (-2.0 * cw) / a0;
	b->a2 = (1.0 - alpha) / a0;
}

static void biquad_set_lpf(Biquad* b, double fc, double sr)
{
	double f = clampd(fc, 10.0, 0.45 * sr);
	double w0 = 2.0 * M_PI * f / sr;
	double cw = cos(w0);
	double alpha = sin(w0) / 1.4142135623730951;
	double a0 = 1.0 + alpha;
	b->b0 = (1.0 - cw) * 0.5 / a0;
	b->b1 = (1.0 - cw) / a0;
	b->b2 = (1.0 - cw) * 0.5 / a0;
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
	b->z1 = z1;
	b->z2 = z2;
	return (float)y;
}

static inline float read_cubic(const float* buf, uint32_t mask, uint32_t wr, double delay_samp)
{
	if (delay_samp < 1.0) delay_samp = 1.0;
	double max_d = (double)(mask - 4);
	if (delay_samp > max_d) delay_samp = max_d;

	uint32_t id = (uint32_t)delay_samp;
	float frac = (float)(delay_samp - (double)id);

	uint32_t i1 = (wr - id) & mask;
	uint32_t i0 = (i1 + 1) & mask; /* earlier in delay = wr - (id - 1) */
	uint32_t i2 = (i1 - 1) & mask; /* later in delay = wr - (id + 1) */
	uint32_t i3 = (i1 - 2) & mask;

	float y0 = buf[i0];
	float y1 = buf[i1];
	float y2 = buf[i2];
	float y3 = buf[i3];

	float c0 = y1;
	float c1 = 0.5f * (y2 - y0);
	float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
	float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
	return ((c3 * frac + c2) * frac + c1) * frac + c0;
}

static void update_bpm(HxDelay* self)
{
	if (!self->bpm_in || !self->map) return;
	const DelayURIs* u = &self->uris;
	LV2_ATOM_SEQUENCE_FOREACH(self->bpm_in, ev) {
		if (ev->body.type == u->atom_Object || ev->body.type == u->atom_Blank) {
			const LV2_Atom_Object* obj = (const LV2_Atom_Object*)&ev->body;
			if (obj->body.otype == u->time_Position) {
				const LV2_Atom* bpm_atom = NULL;
				lv2_atom_object_get(obj, u->time_beatsPerMinute, &bpm_atom, 0);
				if (bpm_atom) {
					double b = 0.0;
					if (bpm_atom->type == u->atom_Float)
						b = (double)((const LV2_Atom_Float*)bpm_atom)->body;
					else if (bpm_atom->type == u->atom_Double)
						b = ((const LV2_Atom_Double*)bpm_atom)->body;
					if (b >= 10.0 && b <= 999.0) self->bpm = b;
				}
			}
		}
	}
}

static LV2_Handle instantiate(const LV2_Descriptor* desc, double rate,
                              const char* bundle_path, const LV2_Feature* const* features)
{
	(void)desc;
	(void)bundle_path;
	HxDelay* self = (HxDelay*)calloc(1, sizeof(HxDelay));
	if (!self) return NULL;

	self->sr = rate > 0.0 ? rate : 48000.0;
	self->bpm = HXD_DEFAULT_BPM;

	uint32_t need = (uint32_t)(self->sr * HXD_MAX_SEC) + 16;
	uint32_t sz = 1024;
	while (sz < need) sz <<= 1;
	self->buf_size = sz;
	self->buf_mask = sz - 1;
	self->buf[0] = (float*)calloc(sz, sizeof(float));
	self->buf[1] = (float*)calloc(sz, sizeof(float));
	if (!self->buf[0] || !self->buf[1]) {
		free(self->buf[0]);
		free(self->buf[1]);
		free(self);
		return NULL;
	}
	self->fade_len = (int)(0.015 * self->sr);
	if (self->fade_len < 64) self->fade_len = 64;

	for (int i = 0; features && features[i]; ++i) {
		if (!strcmp(features[i]->URI, LV2_URID__map)) {
			self->map = (LV2_URID_Map*)features[i]->data;
		}
	}
	if (self->map) {
		LV2_URID_Map* m = self->map;
		self->uris.atom_Blank          = m->map(m->handle, LV2_ATOM__Blank);
		self->uris.atom_Object         = m->map(m->handle, LV2_ATOM__Object);
		self->uris.atom_Float          = m->map(m->handle, LV2_ATOM__Float);
		self->uris.atom_Double         = m->map(m->handle, LV2_ATOM__Double);
		self->uris.time_Position       = m->map(m->handle, LV2_TIME__Position);
		self->uris.time_beatsPerMinute = m->map(m->handle, LV2_TIME__beatsPerMinute);
	}
	return (LV2_Handle)self;
}

static void connect_port(LV2_Handle instance, uint32_t port, void* data)
{
	HxDelay* self = (HxDelay*)instance;
	if (port == HXD_BPM_IN) {
		self->bpm_in = (const LV2_Atom_Sequence*)data;
	} else if (port < HXD_N_PORTS) {
		self->port[port] = (float*)data;
	}
}

static void activate(LV2_Handle instance)
{
	HxDelay* self = (HxDelay*)instance;
	memset(self->buf[0], 0, self->buf_size * sizeof(float));
	memset(self->buf[1], 0, self->buf_size * sizeof(float));
	self->wr = 0;
	for (int c = 0; c < 2; ++c) {
		self->hpf[c].z1 = self->hpf[c].z2 = 0.0;
		self->lpf[c].z1 = self->lpf[c].z2 = 0.0;
		self->fade_left[c] = 0;
	}
	self->last_hpf = 0.0f;
	self->last_lpf = 0.0f;
	self->lfo_phase = 0.0;
	self->duck_env = 0.0;
	self->initialized = false;
}

static void run(LV2_Handle instance, uint32_t n_samples)
{
	HxDelay* self = (HxDelay*)instance;
	float* const* P = self->port;
	const float* in_l = P[HXD_IN_L];
	const float* in_r = P[HXD_IN_R];
	float* out_l = P[HXD_OUT_L];
	float* out_r = P[HXD_OUT_R];
	if (!in_l || !in_r || !out_l || !out_r) return;

	update_bpm(self);

	const bool enabled  = !P[HXD_ENABLE] || (*P[HXD_ENABLE] > 0.5f);
	const bool sync     = P[HXD_SYNC] && (*P[HXD_SYNC] > 0.5f);
	const bool link     = !P[HXD_LINK] || (*P[HXD_LINK] > 0.5f);
	const bool pingpong = P[HXD_PINGPONG] && (*P[HXD_PINGPONG] > 0.5f);
	const bool freeze   = P[HXD_FREEZE] && (*P[HXD_FREEZE] > 0.5f);
	const int  dmode    = P[HXD_DELAY_MODE] ? (int)lrintf(clampf(*P[HXD_DELAY_MODE], 0.f, 2.f)) : HXD_MODE_REPITCH;

	double ms_l, ms_r;
	if (sync) {
		int dl = P[HXD_DIV_L] ? (int)lrintf(clampf(*P[HXD_DIV_L], 0.f, (float)(HXD_N_DIVS - 1))) : 6;
		int dr = link ? dl : (P[HXD_DIV_R] ? (int)lrintf(clampf(*P[HXD_DIV_R], 0.f, (float)(HXD_N_DIVS - 1))) : 6);
		double beat_ms = 60000.0 / self->bpm;
		ms_l = clampd(hxd_div_beats[dl] * beat_ms, 1.0, 4000.0);
		ms_r = clampd(hxd_div_beats[dr] * beat_ms, 1.0, 4000.0);
	} else {
		ms_l = clampd(P[HXD_TIME_L] ? (double)*P[HXD_TIME_L] : 250.0, 1.0, 4000.0);
		ms_r = link ? ms_l : clampd(P[HXD_TIME_R] ? (double)*P[HXD_TIME_R] : 250.0, 1.0, 4000.0);
	}

	double offset_pct = P[HXD_OFFSET] ? clampd((double)*P[HXD_OFFSET], -33.0, 33.0) : 0.0;
	if (offset_pct > 0.0) {
		ms_r *= (1.0 + offset_pct * 0.01);
	} else if (offset_pct < 0.0) {
		ms_l *= (1.0 - offset_pct * 0.01);
	}
	ms_l = clampd(ms_l, 1.0, 4500.0);
	ms_r = clampd(ms_r, 1.0, 4500.0);

	double target_d[2] = { ms_l * 0.001 * self->sr, ms_r * 0.001 * self->sr };
	float fb = P[HXD_FEEDBACK] ? clampf(*P[HXD_FEEDBACK] * 0.01f, 0.0f, 1.10f) : 0.35f;
	float hpf_hz = P[HXD_HPF] ? clampf(*P[HXD_HPF], 20.0f, 4000.0f) : 80.0f;
	float lpf_hz = P[HXD_LPF] ? clampf(*P[HXD_LPF], 500.0f, 20000.0f) : 12000.0f;
	double mod_rate = P[HXD_MOD_RATE] ? clampd((double)*P[HXD_MOD_RATE], 0.05, 10.0) : 0.5;
	double mod_depth_s = P[HXD_MOD_DEPTH] ? clampd((double)*P[HXD_MOD_DEPTH], 0.0, 10.0) * 0.001 * self->sr : 0.0;
	float duck_amt = P[HXD_DUCK] ? clampf(*P[HXD_DUCK] * 0.01f, 0.0f, 1.0f) : 0.0f;
	float mix_t = enabled ? (P[HXD_MIX] ? clampf(*P[HXD_MIX] * 0.01f, 0.0f, 1.0f) : 0.35f) : 0.0f;

	const bool use_hpf = hpf_hz > 20.5f;
	const bool use_lpf = lpf_hz < 19950.0f;
	if (hpf_hz != self->last_hpf) {
		biquad_set_hpf(&self->hpf[0], (double)hpf_hz, self->sr);
		biquad_set_hpf(&self->hpf[1], (double)hpf_hz, self->sr);
		self->last_hpf = hpf_hz;
	}
	if (lpf_hz != self->last_lpf) {
		biquad_set_lpf(&self->lpf[0], (double)lpf_hz, self->sr);
		biquad_set_lpf(&self->lpf[1], (double)lpf_hz, self->sr);
		self->last_lpf = lpf_hz;
	}

	if (!self->initialized) {
		self->cur_d[0] = self->fade_from[0] = self->fade_to[0] = target_d[0];
		self->cur_d[1] = self->fade_from[1] = self->fade_to[1] = target_d[1];
		self->mix_s = mix_t;
		self->initialized = true;
	}

	const double slew_a = 1.0 - exp(-1.0 / (0.040 * self->sr));
	const float  mix_a  = (float)(1.0 - exp(-1.0 / (0.015 * self->sr)));
	const double duck_att = 1.0 - exp(-1.0 / (0.005 * self->sr));
	const double duck_rel = 1.0 - exp(-1.0 / (0.150 * self->sr));
	const double lfo_inc  = mod_rate / self->sr;

	for (uint32_t i = 0; i < n_samples; ++i) {
		float xl = sanitizef(in_l[i]);
		float xr = sanitizef(in_r[i]);

		self->mix_s += mix_a * (mix_t - self->mix_s);
		if (fabsf(self->mix_s - mix_t) < 1e-5f) self->mix_s = mix_t;

		/* Stereo ducking envelope follower */
		double pk = (double)(fabsf(xl) > fabsf(xr) ? fabsf(xl) : fabsf(xr));
		double da = pk > self->duck_env ? duck_att : duck_rel;
		self->duck_env += da * (pk - self->duck_env);
		if (self->duck_env < 1e-25) self->duck_env = 0.0;

		/* Quadrature wobble LFO */
		double lfo_l = sin(2.0 * M_PI * self->lfo_phase);
		double lfo_r = cos(2.0 * M_PI * self->lfo_phase);
		self->lfo_phase += lfo_inc;
		if (self->lfo_phase >= 1.0) self->lfo_phase -= 1.0;

		double mod[2] = { lfo_l * mod_depth_s, lfo_r * mod_depth_s };
		float dl_out[2];

		for (int c = 0; c < 2; ++c) {
			if (dmode == HXD_MODE_JUMP) {
				self->cur_d[c] = target_d[c];
				self->fade_left[c] = 0;
				dl_out[c] = read_cubic(self->buf[c], self->buf_mask, self->wr,
				                       self->cur_d[c] + mod[c]);
			} else if (dmode == HXD_MODE_FADE) {
				if (self->fade_left[c] == 0 && fabs(target_d[c] - self->cur_d[c]) > 1.0) {
					self->fade_from[c] = self->cur_d[c];
					self->fade_to[c] = target_d[c];
					self->fade_left[c] = self->fade_len;
				}
				if (self->fade_left[c] > 0) {
					float t = 1.0f - (float)self->fade_left[c] / (float)self->fade_len;
					float a = read_cubic(self->buf[c], self->buf_mask, self->wr, self->fade_from[c] + mod[c]);
					float b = read_cubic(self->buf[c], self->buf_mask, self->wr, self->fade_to[c] + mod[c]);
					dl_out[c] = a * (1.0f - t) + b * t;
					if (--self->fade_left[c] == 0) {
						self->cur_d[c] = self->fade_to[c];
					}
				} else {
					dl_out[c] = read_cubic(self->buf[c], self->buf_mask, self->wr,
					                       self->cur_d[c] + mod[c]);
				}
			} else { /* HXD_MODE_REPITCH */
				self->cur_d[c] += slew_a * (target_d[c] - self->cur_d[c]);
				self->fade_left[c] = 0;
				dl_out[c] = read_cubic(self->buf[c], self->buf_mask, self->wr,
				                       self->cur_d[c] + mod[c]);
			}
			dl_out[c] = sanitizef(dl_out[c]);
		}

		float wr_l, wr_r;
		if (freeze) {
			/* Lossless buffer circulation */
			wr_l = dl_out[0];
			wr_r = dl_out[1];
		} else {
			float flt_l = dl_out[0];
			float flt_r = dl_out[1];
			if (use_hpf) {
				flt_l = biquad_tick(&self->hpf[0], flt_l);
				flt_r = biquad_tick(&self->hpf[1], flt_r);
			}
			if (use_lpf) {
				flt_l = biquad_tick(&self->lpf[0], flt_l);
				flt_r = biquad_tick(&self->lpf[1], flt_r);
			}
			/* Soft-clip feedback path so 100-110% self-oscillates cleanly */
			float fb_l = 1.5f * tanhf((flt_l * fb) / 1.5f);
			float fb_r = 1.5f * tanhf((flt_r * fb) / 1.5f);

			if (pingpong) {
				float mono_in = 0.5f * (xl + xr);
				wr_l = mono_in + fb_r;
				wr_r = fb_l;
			} else {
				wr_l = xl + fb_l;
				wr_r = xr + fb_r;
			}
		}

		self->buf[0][self->wr] = sanitizef(wr_l);
		self->buf[1][self->wr] = sanitizef(wr_r);
		self->wr = (self->wr + 1) & self->buf_mask;

		float duck_gain = (duck_amt > 1e-4f) ? (1.0f / (1.0f + duck_amt * 12.0f * (float)self->duck_env)) : 1.0f;
		float wl = dl_out[0] * duck_gain;
		float wr_wet = dl_out[1] * duck_gain;

		float m = self->mix_s;
		out_l[i] = sanitizef(xl * (1.0f - m) + wl * m);
		out_r[i] = sanitizef(xr * (1.0f - m) + wr_wet * m);
	}
}

static void cleanup(LV2_Handle instance)
{
	HxDelay* self = (HxDelay*)instance;
	if (self) {
		free(self->buf[0]);
		free(self->buf[1]);
		free(self);
	}
}

static const void* extension_data(const char* uri)
{
	(void)uri;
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

LV2_SYMBOL_EXPORT const LV2_Descriptor* lv2_descriptor(uint32_t index)
{
	return index == 0 ? &descriptor : NULL;
}
