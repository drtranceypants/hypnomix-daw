/*
 * Hypnomix Chorus (urn:hypnomix:chorus)
 * Plain-C LV2 stereo chorus / ensemble / vibrato.
 * Zero latency, smoothed controls, cubic fractional delay, tempo sync via time:Position.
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

#define HX_CHORUS_URI "urn:hypnomix:chorus"
#define BUF_SIZE      16384
#define BUF_MASK      (BUF_SIZE - 1)

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef enum {
	PORT_MODE = 0,
	PORT_DELAY,
	PORT_RATE,
	PORT_SYNC,
	PORT_DIV,
	PORT_AMOUNT,
	PORT_FEEDBACK,
	PORT_WIDTH,
	PORT_WARMTH,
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
} ChorusURIs;

typedef struct {
	const float* mode;
	const float* delay;
	const float* rate;
	const float* sync;
	const float* div;
	const float* amount;
	const float* feedback;
	const float* width;
	const float* warmth;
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
	float delay_ms_s;
	float amount_s;
	float fb_s;
	float width_s;
	float warmth_s;
	float mix_s;
	float enable_s;
	bool primed;

	/* Mode change: crossfade from prev_mode to cur_mode (mode_x 0 -> 1) so a switch never clicks */
	int cur_mode;
	int prev_mode;
	float mode_x;
	float mode_inc;

	/* LFO phase [0, 1) */
	double lfo_phase;

	/* Delay lines */
	float buf_l[BUF_SIZE];
	float buf_r[BUF_SIZE];
	uint32_t write_pos;

	/* Feedback & warmth one-pole states */
	float fb_l;
	float fb_r;
	float lp_l;
	float lp_r;

	ChorusURIs uris;
	LV2_URID_Map* map;
} HxChorus;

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
	if (delay_samples > (float)(BUF_SIZE - 4)) {
		delay_samples = (float)(BUF_SIZE - 4);
	}
	int id = (int)floorf(delay_samples);
	float t = delay_samples - (float)id;

	uint32_t i_m1 = (wpos - (uint32_t)(id - 1)) & BUF_MASK;
	uint32_t i_0  = (wpos - (uint32_t)id) & BUF_MASK;
	uint32_t i_1  = (wpos - (uint32_t)(id + 1)) & BUF_MASK;
	uint32_t i_2  = (wpos - (uint32_t)(id + 2)) & BUF_MASK;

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

/* The wet signal of one Mode's voices (Chorus 2, Ensemble 3, Vibrato 1 per side) */
static inline void
chorus_wet(const HxChorus* self, int mode, uint32_t wp, float base_ms, float depth_ms, double ph, float sr_ms,
           float* wet_l, float* wet_r)
{
	const float* buf_l = self->buf_l;
	const float* buf_r = self->buf_r;
	if (mode == 0) {
		/* Chorus: 2 modulated delay voices */
		float m0 = sinf((float)ph);
		float m1 = sinf((float)(ph + M_PI));
		float d0_l = (base_ms + depth_ms * m0) * sr_ms;
		float d1_l = (base_ms + depth_ms * m1) * sr_ms;
		float d0_r = (base_ms - depth_ms * m0) * sr_ms;
		float d1_r = (base_ms - depth_ms * m1) * sr_ms;
		*wet_l = 0.5f * (delay_read_cubic(buf_l, wp, d0_l) +
		                delay_read_cubic(buf_l, wp, d1_l));
		*wet_r = 0.5f * (delay_read_cubic(buf_r, wp, d0_r) +
		                delay_read_cubic(buf_r, wp, d1_r));
	} else if (mode == 1) {
		/* Ensemble: 3 modulated delay voices (120 deg apart) */
		const double s120 = 2.0 * M_PI / 3.0;
		float m0 = sinf((float)ph);
		float m1 = sinf((float)(ph + s120));
		float m2 = sinf((float)(ph + 2.0 * s120));
		float d0_l = (base_ms + depth_ms * m0) * sr_ms;
		float d1_l = (base_ms + depth_ms * m1) * sr_ms;
		float d2_l = (base_ms + depth_ms * m2) * sr_ms;
		float d0_r = (base_ms - depth_ms * m0) * sr_ms;
		float d1_r = (base_ms - depth_ms * m1) * sr_ms;
		float d2_r = (base_ms - depth_ms * m2) * sr_ms;
		*wet_l = (1.0f / 3.0f) * (delay_read_cubic(buf_l, wp, d0_l) +
		                         delay_read_cubic(buf_l, wp, d1_l) +
		                         delay_read_cubic(buf_l, wp, d2_l));
		*wet_r = (1.0f / 3.0f) * (delay_read_cubic(buf_r, wp, d0_r) +
		                         delay_read_cubic(buf_r, wp, d1_r) +
		                         delay_read_cubic(buf_r, wp, d2_r));
	} else {
		/* Vibrato: wet only, single modulated delay voice per side */
		float m0 = sinf((float)ph);
		float d_l = (base_ms + depth_ms * m0) * sr_ms;
		float d_r = (base_ms - depth_ms * m0) * sr_ms;
		*wet_l = delay_read_cubic(buf_l, wp, d_l);
		*wet_r = delay_read_cubic(buf_r, wp, d_r);
	}
}

static void
update_bpm(HxChorus* self, const LV2_Atom_Object* obj)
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

	HxChorus* self = (HxChorus*)calloc(1, sizeof(HxChorus));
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
	/* 10 ms one-pole smoothing */
	self->smooth_a = (float)(1.0 - exp(-1.0 / (0.010 * self->srate)));
	/* 10 ms linear crossfade on a Mode change */
	self->mode_inc = (float)(1.0 / (0.010 * self->srate));

	return (LV2_Handle)self;
}

static void
connect_port(LV2_Handle instance, uint32_t port, void* data)
{
	HxChorus* self = (HxChorus*)instance;
	switch ((PortIndex)port) {
	case PORT_MODE:     self->mode     = (const float*)data; break;
	case PORT_DELAY:    self->delay    = (const float*)data; break;
	case PORT_RATE:     self->rate     = (const float*)data; break;
	case PORT_SYNC:     self->sync     = (const float*)data; break;
	case PORT_DIV:      self->div      = (const float*)data; break;
	case PORT_AMOUNT:   self->amount   = (const float*)data; break;
	case PORT_FEEDBACK: self->feedback = (const float*)data; break;
	case PORT_WIDTH:    self->width    = (const float*)data; break;
	case PORT_WARMTH:   self->warmth   = (const float*)data; break;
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
	HxChorus* self = (HxChorus*)instance;
	memset(self->buf_l, 0, sizeof(self->buf_l));
	memset(self->buf_r, 0, sizeof(self->buf_r));
	self->write_pos = 0;
	self->lfo_phase = 0.0;
	self->fb_l = 0.0f;
	self->fb_r = 0.0f;
	self->lp_l = 0.0f;
	self->lp_r = 0.0f;
	self->primed = false;
}

static void
run(LV2_Handle instance, uint32_t n_samples)
{
	HxChorus* self = (HxChorus*)instance;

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

	const int mode = (int)lroundf(clampf(*self->mode, 0.0f, 2.0f));
	const float delay_t  = clampf(*self->delay, 1.0f, 30.0f);
	const float rate_hz  = clampf(*self->rate, 0.0f, 20.0f);
	const bool sync_on   = (*self->sync >= 0.5f);
	const float div_val  = clampf(*self->div, 1.0f, 32.0f);
	const float amount_t = clampf(*self->amount, 0.0f, 100.0f) * 0.01f;
	const float fb_t     = clampf(*self->feedback, -95.0f, 95.0f) * 0.01f;
	const float width_t  = clampf(*self->width, 0.0f, 200.0f) * 0.01f;
	const float warmth_t = clampf(*self->warmth, 0.0f, 100.0f) * 0.01f;
	const float mix_t    = clampf(*self->mix, 0.0f, 100.0f) * 0.01f;
	const float enable_t = (*self->enable >= 0.5f) ? 1.0f : 0.0f;

	if (!self->primed) {
		self->delay_ms_s = delay_t;
		self->amount_s   = amount_t;
		self->fb_s       = fb_t;
		self->width_s    = width_t;
		self->warmth_s   = warmth_t;
		self->mix_s      = mix_t;
		self->enable_s   = enable_t;
		self->cur_mode   = mode;
		self->prev_mode  = mode;
		self->mode_x     = 1.0f;
		self->primed     = true;
	}

	double lfo_hz = (double)rate_hz;
	if (sync_on) {
		/* div=4 -> 1/4 note -> bpm/60 Hz; div=1 -> whole note -> bpm/240 Hz */
		lfo_hz = ((double)self->bpm / 60.0) * ((double)div_val / 4.0);
	}
	const double phase_inc = lfo_hz / self->srate;
	const float sr_ms = (float)(self->srate * 0.001);
	const float a = self->smooth_a;

	const float* in_l = self->in_l;
	const float* in_r = self->in_r;
	float* out_l = self->out_l;
	float* out_r = self->out_r;

	for (uint32_t n = 0; n < n_samples; ++n) {
		self->delay_ms_s = smooth_step(self->delay_ms_s, delay_t, a);
		self->amount_s   = smooth_step(self->amount_s, amount_t, a);
		self->fb_s       = smooth_step(self->fb_s, fb_t, a);
		self->width_s    = smooth_step(self->width_s, width_t, a);
		self->warmth_s   = smooth_step(self->warmth_s, warmth_t, a);
		self->mix_s      = smooth_step(self->mix_s, mix_t, a);
		self->enable_s   = smooth_step(self->enable_s, enable_t, a);

		if (self->mode_x >= 1.0f && mode != self->cur_mode) {
			self->prev_mode = self->cur_mode;
			self->cur_mode  = mode;
			self->mode_x    = 0.0f;
		}

		const float dry_l = in_l[n];
		const float dry_r = in_r[n];

		/* Write input + feedback into delay lines */
		const uint32_t wp = self->write_pos;
		self->buf_l[wp] = flush_denorm(soft_limit_fb(dry_l + self->fb_s * self->fb_l));
		self->buf_r[wp] = flush_denorm(soft_limit_fb(dry_r + self->fb_s * self->fb_r));

		/* Modulation depth in ms: up to 50% of delay_ms */
		const float base_ms = self->delay_ms_s;
		const float depth_ms = self->amount_s * base_ms * 0.5f;

		const double ph = self->lfo_phase * 2.0 * M_PI;
		float wet_l = 0.0f;
		float wet_r = 0.0f;

		chorus_wet(self, self->cur_mode, wp, base_ms, depth_ms, ph, sr_ms, &wet_l, &wet_r);
		if (self->mode_x < 1.0f) {
			float old_l, old_r;
			chorus_wet(self, self->prev_mode, wp, base_ms, depth_ms, ph, sr_ms, &old_l, &old_r);
			const float x = ease(self->mode_x);
			wet_l = old_l + x * (wet_l - old_l);
			wet_r = old_r + x * (wet_r - old_r);
		}

		/* Warmth: one-pole low-pass on the wet signal */
		if (self->warmth_s > 0.0f) {
			float fc = 20000.0f * powf(800.0f / 20000.0f, self->warmth_s);
			float lp_a = 1.0f - expf(-2.0f * (float)M_PI * fc / (float)self->srate);
			self->lp_l = flush_denorm(self->lp_l + lp_a * (wet_l - self->lp_l));
			self->lp_r = flush_denorm(self->lp_r + lp_a * (wet_r - self->lp_r));
			wet_l = self->lp_l;
			wet_r = self->lp_r;
		} else {
			self->lp_l = wet_l;
			self->lp_r = wet_r;
		}

		/* Feedback state */
		self->fb_l = wet_l;
		self->fb_r = wet_r;

		/* Stereo width on the wet signal */
		float mid  = 0.5f * (wet_l + wet_r);
		float side = 0.5f * (wet_l - wet_r) * self->width_s;
		wet_l = mid + side;
		wet_r = mid - side;

		/* Advance write pointer and LFO */
		self->write_pos = (wp + 1) & BUF_MASK;
		self->lfo_phase += phase_inc;
		if (self->lfo_phase >= 1.0) {
			self->lfo_phase -= floor(self->lfo_phase);
		}

		/* Mix & Enable: exact bit-identical dry when bypassed or mix == 0 (in non-vibrato modes) */
		const bool fading = self->mode_x < 1.0f;
		const bool vib_on = self->cur_mode == 2 || (fading && self->prev_mode == 2);
		if (self->enable_s == 0.0f || (!vib_on && self->mix_s == 0.0f)) {
			out_l[n] = dry_l;
			out_r[n] = dry_r;
		} else {
			/* Vibrato = wet only; the other modes mix dry and wet */
			const float wm  = self->mix_s;
			const float w_new = (self->cur_mode == 2) ? 1.0f : wm;
			const float w_old = (self->prev_mode == 2) ? 1.0f : wm;
			const float wgt = fading ? w_old + ease(self->mode_x) * (w_new - w_old) : w_new;
			float proc_l = wet_l;
			float proc_r = wet_r;
			if (wgt != 1.0f) {
				proc_l = (1.0f - wgt) * dry_l + wgt * wet_l;
				proc_r = (1.0f - wgt) * dry_r + wgt * wet_r;
			}
			if (self->enable_s == 1.0f) {
				out_l[n] = proc_l;
				out_r[n] = proc_r;
			} else {
				float en = self->enable_s;
				out_l[n] = (1.0f - en) * dry_l + en * proc_l;
				out_r[n] = (1.0f - en) * dry_r + en * proc_r;
			}
		}

		if (fading) {
			self->mode_x += self->mode_inc;
			if (self->mode_x > 1.0f) {
				self->mode_x = 1.0f;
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
	HX_CHORUS_URI,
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
