/*
 * Hypnomix Phaser (urn:hypnomix:phaser)
 * Plain-C LV2 stereo phaser (2-12 first-order all-pass stages) and flanger (0.1-10 ms modulated delay).
 * Zero latency, smoothed controls, tempo sync via time:Position.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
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
#include <lv2/lv2plug.in/ns/lv2core/lv2.h>
#include <lv2/lv2plug.in/ns/ext/atom/atom.h>
#include <lv2/lv2plug.in/ns/ext/atom/util.h>
#include <lv2/lv2plug.in/ns/ext/time/time.h>
#include <lv2/lv2plug.in/ns/ext/urid/urid.h>
#endif

#define HX_PHASER_URI "urn:hypnomix:phaser"
#define MAX_STAGES    12
#define FLANGE_BUF    4096
#define FLANGE_MASK   (FLANGE_BUF - 1)

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef enum {
	PORT_MODE = 0,
	PORT_STAGES,
	PORT_CENTER,
	PORT_SPREAD,
	PORT_DELAY,
	PORT_FEEDBACK,
	PORT_RATE,
	PORT_SYNC,
	PORT_DIV,
	PORT_AMOUNT,
	PORT_STEREO,
	PORT_MIX,
	PORT_ENABLE,
	PORT_BPM_IN,
	PORT_IN_L,
	PORT_IN_R,
	PORT_OUT_L,
	PORT_OUT_R
} PortIndex;

typedef struct {
	LV2_URID atom_Blank;
	LV2_URID atom_Object;
	LV2_URID atom_Float;
	LV2_URID atom_Double;
	LV2_URID time_beatsPerMinute;
	LV2_URID time_Position;
} PhaserURIs;

typedef struct {
	const float* mode;
	const float* stages;
	const float* center;
	const float* spread;
	const float* delay;
	const float* feedback;
	const float* rate;
	const float* sync;
	const float* div;
	const float* amount;
	const float* stereo;
	const float* mix;
	const float* enable;
	const LV2_Atom_Sequence* bpm_in;
	const float* in_l;
	const float* in_r;
	float* out_l;
	float* out_r;

	double srate;
	float bpm;
	float smooth_a;

	/* Smoothed parameters */
	float center_s;
	float spread_s;
	float delay_ms_s;
	float fb_s;
	float amount_s;
	float stereo_s;
	float mix_s;
	float enable_s;
	bool primed;

	/* Mode change: crossfade prev_mode -> cur_mode (mode_x 0 -> 1); both modes always run, so either is warm.
	 * Stages change: duck the phaser's wet to 0, switch with cleared states, then bring it back. No clicks. */
	int cur_mode;
	int prev_mode;
	float mode_x;
	int cur_stages;
	float duck;
	float fade_inc;
	uint32_t coef_ctr;

	/* LFO phase [0, 1) */
	double lfo_phase;

	/* All-pass states */
	float ap_xl[MAX_STAGES];
	float ap_yl[MAX_STAGES];
	float ap_xr[MAX_STAGES];
	float ap_yr[MAX_STAGES];
	float ap_fb_l;
	float ap_fb_r;
	float ap_al[MAX_STAGES];
	float ap_ar[MAX_STAGES];

	/* Flanger delay lines */
	float buf_l[FLANGE_BUF];
	float buf_r[FLANGE_BUF];
	uint32_t write_pos;
	float fl_fb_l;
	float fl_fb_r;

	PhaserURIs uris;
	LV2_URID_Map* map;
} HxPhaser;

static inline float
clampf(float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static inline float
smooth_step(float cur, float target, float a)
{
	float next = cur + a * (target - cur);
	if (fabsf(target - next) < 1e-6f) {
		return target;
	}
	return next;
}

/* S-curve for crossfades: no kink at either end */
static inline float
ease(float x)
{
	return x * x * (3.0f - 2.0f * x);
}

static inline float
flush_denorm(float x)
{
	return fabsf(x) < 1e-20f ? 0.0f : x;
}

static inline float
soft_limit_fb(float x)
{
	if (!isfinite(x)) {
		return 0.0f;
	}
	if (x > 1.0f) {
		return 1.0f + tanhf(x - 1.0f);
	}
	if (x < -1.0f) {
		return -1.0f + tanhf(x + 1.0f);
	}
	return x;
}

/* 4-point Catmull-Rom cubic fractional delay read */
static inline float
delay_read_cubic(const float* buf, uint32_t wpos, float delay_samples)
{
	if (delay_samples < 1.0f) {
		delay_samples = 1.0f;
	}
	if (delay_samples > (float)(FLANGE_BUF - 4)) {
		delay_samples = (float)(FLANGE_BUF - 4);
	}
	int id = (int)floorf(delay_samples);
	float t = delay_samples - (float)id;

	uint32_t i_m1 = (wpos - (uint32_t)(id - 1)) & FLANGE_MASK;
	uint32_t i_0  = (wpos - (uint32_t)id) & FLANGE_MASK;
	uint32_t i_1  = (wpos - (uint32_t)(id + 1)) & FLANGE_MASK;
	uint32_t i_2  = (wpos - (uint32_t)(id + 2)) & FLANGE_MASK;

	float ym1 = buf[i_m1];
	float y0  = buf[i_0];
	float y1  = buf[i_1];
	float y2  = buf[i_2];

	float c0 = y0;
	float c1 = 0.5f * (y1 - ym1);
	float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
	float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);

	return ((c3 * t + c2) * t + c1) * t + c0;
}

static void
update_bpm(HxPhaser* self, const LV2_Atom_Object* obj)
{
	const LV2_Atom* bpm = NULL;
	lv2_atom_object_get(obj, self->uris.time_beatsPerMinute, &bpm, NULL);
	if (bpm) {
		if (bpm->type == self->uris.atom_Float) {
			float b = ((const LV2_Atom_Float*)bpm)->body;
			if (b > 1.0f && b < 1000.0f) {
				self->bpm = b;
			}
		} else if (bpm->type == self->uris.atom_Double) {
			double b = ((const LV2_Atom_Double*)bpm)->body;
			if (b > 1.0 && b < 1000.0) {
				self->bpm = (float)b;
			}
		}
	}
}

static LV2_Handle
instantiate(const LV2_Descriptor* descriptor,
            double rate,
            const char* bundle_path,
            const LV2_Feature* const* features)
{
	(void)descriptor;
	(void)bundle_path;

	HxPhaser* self = (HxPhaser*)calloc(1, sizeof(HxPhaser));
	if (!self) {
		return NULL;
	}

	if (features) {
		for (int i = 0; features[i]; ++i) {
			if (!strcmp(features[i]->URI, LV2_URID__map)) {
				self->map = (LV2_URID_Map*)features[i]->data;
			}
		}
	}

	if (self->map) {
		self->uris.atom_Blank          = self->map->map(self->map->handle, LV2_ATOM__Blank);
		self->uris.atom_Object         = self->map->map(self->map->handle, LV2_ATOM__Object);
		self->uris.atom_Float          = self->map->map(self->map->handle, LV2_ATOM__Float);
		self->uris.atom_Double         = self->map->map(self->map->handle, LV2_ATOM__Double);
		self->uris.time_beatsPerMinute = self->map->map(self->map->handle, LV2_TIME__beatsPerMinute);
		self->uris.time_Position       = self->map->map(self->map->handle, LV2_TIME__Position);
	}

	self->srate = rate > 0.0 ? rate : 48000.0;
	self->bpm = 120.0f;
	self->smooth_a = (float)(1.0 - exp(-1.0 / (0.010 * self->srate)));
	/* 10 ms Mode crossfade, 5 ms each way for the Stages duck */
	self->fade_inc = (float)(1.0 / (0.005 * self->srate));

	return (LV2_Handle)self;
}

static void
connect_port(LV2_Handle instance, uint32_t port, void* data)
{
	HxPhaser* self = (HxPhaser*)instance;
	switch ((PortIndex)port) {
	case PORT_MODE:     self->mode     = (const float*)data; break;
	case PORT_STAGES:   self->stages   = (const float*)data; break;
	case PORT_CENTER:   self->center   = (const float*)data; break;
	case PORT_SPREAD:   self->spread   = (const float*)data; break;
	case PORT_DELAY:    self->delay    = (const float*)data; break;
	case PORT_FEEDBACK: self->feedback = (const float*)data; break;
	case PORT_RATE:     self->rate     = (const float*)data; break;
	case PORT_SYNC:     self->sync     = (const float*)data; break;
	case PORT_DIV:      self->div      = (const float*)data; break;
	case PORT_AMOUNT:   self->amount   = (const float*)data; break;
	case PORT_STEREO:   self->stereo   = (const float*)data; break;
	case PORT_MIX:      self->mix      = (const float*)data; break;
	case PORT_ENABLE:   self->enable   = (const float*)data; break;
	case PORT_BPM_IN:   self->bpm_in   = (const LV2_Atom_Sequence*)data; break;
	case PORT_IN_L:     self->in_l     = (const float*)data; break;
	case PORT_IN_R:     self->in_r     = (const float*)data; break;
	case PORT_OUT_L:    self->out_l    = (float*)data; break;
	case PORT_OUT_R:    self->out_r    = (float*)data; break;
	}
}

static void
activate(LV2_Handle instance)
{
	HxPhaser* self = (HxPhaser*)instance;
	memset(self->ap_xl, 0, sizeof(self->ap_xl));
	memset(self->ap_yl, 0, sizeof(self->ap_yl));
	memset(self->ap_xr, 0, sizeof(self->ap_xr));
	memset(self->ap_yr, 0, sizeof(self->ap_yr));
	self->ap_fb_l = 0.0f;
	self->ap_fb_r = 0.0f;

	memset(self->buf_l, 0, sizeof(self->buf_l));
	memset(self->buf_r, 0, sizeof(self->buf_r));
	self->write_pos = 0;
	self->fl_fb_l = 0.0f;
	self->fl_fb_r = 0.0f;

	self->lfo_phase = 0.0;
	self->coef_ctr = 0;
	self->primed = false;
}

static void
clear_allpass(HxPhaser* self)
{
	memset(self->ap_xl, 0, sizeof(self->ap_xl));
	memset(self->ap_yl, 0, sizeof(self->ap_yl));
	memset(self->ap_xr, 0, sizeof(self->ap_xr));
	memset(self->ap_yr, 0, sizeof(self->ap_yr));
	self->ap_fb_l = 0.0f;
	self->ap_fb_r = 0.0f;
}

static void
run(LV2_Handle instance, uint32_t n_samples)
{
	HxPhaser* self = (HxPhaser*)instance;

	if (self->map && self->bpm_in && self->bpm_in->atom.size >= sizeof(LV2_Atom_Sequence_Body)) {
		LV2_ATOM_SEQUENCE_FOREACH(self->bpm_in, ev) {
			if (ev->body.type == self->uris.atom_Blank ||
			    ev->body.type == self->uris.atom_Object) {
				const LV2_Atom_Object* obj = (const LV2_Atom_Object*)&ev->body;
				if (obj->body.otype == self->uris.time_Position) {
					update_bpm(self, obj);
				}
			}
		}
	}

	const int mode = (int)lroundf(clampf(*self->mode, 0.0f, 1.0f));
	int stages = (int)lroundf(clampf(*self->stages, 2.0f, (float)MAX_STAGES));
	stages = (stages / 2) * 2;
	if (stages < 2) stages = 2;
	if (stages > MAX_STAGES) stages = MAX_STAGES;

	const float center_t = clampf(*self->center, 20.0f, 10000.0f);
	const float spread_t = clampf(*self->spread, 0.0f, 100.0f) * 0.01f;
	const float delay_t  = clampf(*self->delay, 0.1f, 10.0f);
	const float fb_t     = clampf(*self->feedback, -95.0f, 95.0f) * 0.01f;
	const float rate_hz  = clampf(*self->rate, 0.0f, 20.0f);
	const bool sync_on   = (*self->sync >= 0.5f);
	const float div_val  = clampf(*self->div, 1.0f, 32.0f);
	const float amount_t = clampf(*self->amount, 0.0f, 100.0f) * 0.01f;
	const float stereo_t = clampf(*self->stereo, 0.0f, 180.0f) * (float)(M_PI / 180.0);
	const float mix_t    = clampf(*self->mix, 0.0f, 100.0f) * 0.01f;
	const float enable_t = (*self->enable >= 0.5f) ? 1.0f : 0.0f;

	if (!self->primed) {
		self->center_s   = center_t;
		self->spread_s   = spread_t;
		self->delay_ms_s = delay_t;
		self->fb_s       = fb_t;
		self->amount_s   = amount_t;
		self->stereo_s   = stereo_t;
		self->mix_s      = mix_t;
		self->enable_s   = enable_t;
		self->cur_mode   = mode;
		self->prev_mode  = mode;
		self->mode_x     = 1.0f;
		self->cur_stages = stages;
		self->duck       = 1.0f;
		self->coef_ctr   = 0;
		self->primed     = true;
	}

	double lfo_hz = (double)rate_hz;
	if (sync_on) {
		lfo_hz = ((double)self->bpm / 60.0) * ((double)div_val / 4.0);
	}
	const double phase_inc = lfo_hz / self->srate;
	const float sr = (float)self->srate;
	const float sr_ms = sr * 0.001f;
	const float max_fc = 0.45f * sr;
	const float pi_over_sr = (float)(M_PI / self->srate);
	const float a = self->smooth_a;

	const float* in_l = self->in_l;
	const float* in_r = self->in_r;
	float* out_l = self->out_l;
	float* out_r = self->out_r;

	float* ap_al = self->ap_al;
	float* ap_ar = self->ap_ar;

	for (uint32_t n = 0; n < n_samples; ++n) {
		self->center_s   = smooth_step(self->center_s, center_t, a);
		self->spread_s   = smooth_step(self->spread_s, spread_t, a);
		self->delay_ms_s = smooth_step(self->delay_ms_s, delay_t, a);
		self->fb_s       = smooth_step(self->fb_s, fb_t, a);
		self->amount_s   = smooth_step(self->amount_s, amount_t, a);
		self->stereo_s   = smooth_step(self->stereo_s, stereo_t, a);
		self->mix_s      = smooth_step(self->mix_s, mix_t, a);
		self->enable_s   = smooth_step(self->enable_s, enable_t, a);

		if (self->mode_x >= 1.0f && mode != self->cur_mode) {
			self->prev_mode = self->cur_mode;
			self->cur_mode  = mode;
			self->mode_x    = 0.0f;
		}
		const bool fading = self->mode_x < 1.0f;
		if (stages != self->cur_stages) {
			const bool phaser_heard = self->cur_mode == 0 || (fading && self->prev_mode == 0);
			self->duck = phaser_heard ? self->duck - self->fade_inc : 0.0f;
			if (self->duck <= 0.0f) {
				self->duck = 0.0f;
				self->cur_stages = stages;
				clear_allpass(self);
				self->coef_ctr = 0;
			}
		} else if (self->duck < 1.0f) {
			self->duck = fminf(1.0f, self->duck + self->fade_inc);
		}
		const int nst = self->cur_stages;

		const float dry_l = in_l[n];
		const float dry_r = in_r[n];

		const double ph = self->lfo_phase * 2.0 * M_PI;
		const float lfo_l = sinf((float)ph);
		const float lfo_r = sinf((float)ph + self->stereo_s);

		float wet_l = 0.0f;
		float wet_r = 0.0f;

		{
			/* Phaser: N first-order all-pass stages (update coeffs every 16 samples) */
			if (self->coef_ctr == 0u) {
				float base_l = self->center_s * powf(2.0f, self->amount_s * 2.0f * lfo_l);
				float base_r = self->center_s * powf(2.0f, self->amount_s * 2.0f * lfo_r);
				float start_mult = 1.0f;
				float step_mult = 1.0f;
				if (self->spread_s > 0.0f && nst > 1) {
					start_mult = powf(2.0f, -2.0f * self->spread_s);
					step_mult  = powf(2.0f, (4.0f * self->spread_s) / (float)(nst - 1));
				}
				float fl = base_l * start_mult;
				float fr = base_r * start_mult;
				for (int k = 0; k < nst; ++k) {
					float fcl = clampf(fl, 10.0f, max_fc);
					float gl = tanf(pi_over_sr * fcl);
					ap_al[k] = (1.0f - gl) / (1.0f + gl);

					float fcr = clampf(fr, 10.0f, max_fc);
					float gr = tanf(pi_over_sr * fcr);
					ap_ar[k] = (1.0f - gr) / (1.0f + gr);

					fl *= step_mult;
					fr *= step_mult;
				}
			}
			self->coef_ctr = (self->coef_ctr + 1u) & 15u;

			float xl = soft_limit_fb(dry_l + self->fb_s * self->ap_fb_l);
			float xr = soft_limit_fb(dry_r + self->fb_s * self->ap_fb_r);

			for (int k = 0; k < nst; ++k) {
				float al = ap_al[k];
				float yl = -al * xl + self->ap_xl[k] + al * self->ap_yl[k];
				self->ap_xl[k] = flush_denorm(xl);
				self->ap_yl[k] = flush_denorm(yl);
				xl = yl;

				float ar = ap_ar[k];
				float yr = -ar * xr + self->ap_xr[k] + ar * self->ap_yr[k];
				self->ap_xr[k] = flush_denorm(xr);
				self->ap_yr[k] = flush_denorm(yr);
				xr = yr;
			}

			self->ap_fb_l = flush_denorm(xl);
			self->ap_fb_r = flush_denorm(xr);
		}
		const float dk = ease(self->duck);
		const float ph_l = self->ap_fb_l * dk;
		const float ph_r = self->ap_fb_r * dk;

		{
			/* Flanger: modulated short delay 0.1 - 10 ms with feedback */
			const uint32_t wp = self->write_pos;
			self->buf_l[wp] = flush_denorm(soft_limit_fb(dry_l + self->fb_s * self->fl_fb_l));
			self->buf_r[wp] = flush_denorm(soft_limit_fb(dry_r + self->fb_s * self->fl_fb_r));

			const float base_ms = self->delay_ms_s;
			const float depth_ms = self->amount_s * base_ms * 0.5f;
			float dl = clampf(base_ms + depth_ms * lfo_l, 0.05f, 15.0f) * sr_ms;
			float dr = clampf(base_ms + depth_ms * lfo_r, 0.05f, 15.0f) * sr_ms;

			self->fl_fb_l = delay_read_cubic(self->buf_l, wp, dl);
			self->fl_fb_r = delay_read_cubic(self->buf_r, wp, dr);
			self->write_pos = (wp + 1) & FLANGE_MASK;
		}

		wet_l = self->cur_mode == 0 ? ph_l : self->fl_fb_l;
		wet_r = self->cur_mode == 0 ? ph_r : self->fl_fb_r;
		if (fading) {
			const float old_l = self->prev_mode == 0 ? ph_l : self->fl_fb_l;
			const float old_r = self->prev_mode == 0 ? ph_r : self->fl_fb_r;
			const float x = ease(self->mode_x);
			wet_l = old_l + x * (wet_l - old_l);
			wet_r = old_r + x * (wet_r - old_r);
			self->mode_x = fminf(1.0f, self->mode_x + 0.5f * self->fade_inc);
		}

		self->lfo_phase += phase_inc;
		if (self->lfo_phase >= 1.0) {
			self->lfo_phase -= floor(self->lfo_phase);
		}

		/* Exact bit-identical dry when bypassed or mix == 0 */
		if (self->enable_s == 0.0f || self->mix_s == 0.0f) {
			out_l[n] = dry_l;
			out_r[n] = dry_r;
		} else {
			float wm = self->mix_s;
			float dm = 1.0f - wm;
			float proc_l = dm * dry_l + wm * wet_l;
			float proc_r = dm * dry_r + wm * wet_r;
			if (self->enable_s == 1.0f) {
				out_l[n] = proc_l;
				out_r[n] = proc_r;
			} else {
				float en = self->enable_s;
				out_l[n] = (1.0f - en) * dry_l + en * proc_l;
				out_r[n] = (1.0f - en) * dry_r + en * proc_r;
			}
		}
	}
}

static void
cleanup(LV2_Handle instance)
{
	free(instance);
}

static const LV2_Descriptor descriptor = {
	HX_PHASER_URI,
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
