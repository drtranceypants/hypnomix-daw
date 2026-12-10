/*
 * HypnoMix AutoPan: Stereo Auto-Pan / Tremolo LV2 plugin.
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

#define HXA_URI         "urn:hypnomix:autopan"
#define HXA_DEFAULT_BPM 120.0

typedef enum {
	HXA_AMOUNT = 0,
	HXA_SYNC,
	HXA_RATE,
	HXA_DIV,
	HXA_PHASE,
	HXA_SHAPE,
	HXA_MORPH,
	HXA_INVERT,
	HXA_OFFSET,
	HXA_ENABLE,
	HXA_BPM_IN,
	HXA_IN_L,
	HXA_IN_R,
	HXA_OUT_L,
	HXA_OUT_R,
	HXA_N_PORTS
} PortIndex;

enum {
	AP_SINE = 0,
	AP_TRI,
	AP_SAW,
	AP_RANDOM
};

static const double hxa_div_beats[] = {
	16.0, 8.0, 4.0, 2.0, 1.0, 0.5, 0.25, 0.125,
	2.0 / 3.0, 1.0 / 3.0, 1.5, 0.75
};
#define HXA_N_DIVS ((int)(sizeof(hxa_div_beats) / sizeof(hxa_div_beats[0])))

typedef struct {
	LV2_URID atom_Blank;
	LV2_URID atom_Object;
	LV2_URID atom_Float;
	LV2_URID atom_Double;
	LV2_URID time_Position;
	LV2_URID time_beatsPerMinute;
} ApURIs;

typedef struct {
	float*                   port[HXA_N_PORTS];
	const LV2_Atom_Sequence* bpm_in;
	LV2_URID_Map*            map;
	ApURIs                   uris;

	double   sr;
	double   bpm;
	double   lfo_phase;
	double   last_ph[2];
	float    rand_val[2];
	float    rand_smooth[2];
	uint32_t rng[2];
	float    amt_s;
	bool     initialized;
} HxAutoPan;

static inline float clampf(float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static inline double clampd(double v, double lo, double hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static inline float next_rand(uint32_t* st)
{
	*st = (*st) * 1664525u + 1013904223u;
	return ((float)((*st) >> 8) * (1.0f / 8388608.0f)) - 1.0f;
}

static void update_bpm(HxAutoPan* self)
{
	if (!self->bpm_in || !self->map) return;
	const ApURIs* u = &self->uris;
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
	(void)desc; (void)bundle_path;
	HxAutoPan* self = (HxAutoPan*)calloc(1, sizeof(HxAutoPan));
	if (!self) return NULL;
	self->sr = rate > 0.0 ? rate : 48000.0;
	self->bpm = HXA_DEFAULT_BPM;
	self->rng[0] = 0x13579BDFu;
	self->rng[1] = 0x2468ACE1u;

	for (int i = 0; features && features[i]; ++i) {
		if (!strcmp(features[i]->URI, LV2_URID__map))
			self->map = (LV2_URID_Map*)features[i]->data;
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
	HxAutoPan* self = (HxAutoPan*)instance;
	if (port == HXA_BPM_IN) self->bpm_in = (const LV2_Atom_Sequence*)data;
	else if (port < HXA_N_PORTS) self->port[port] = (float*)data;
}

static void activate(LV2_Handle instance)
{
	HxAutoPan* self = (HxAutoPan*)instance;
	self->lfo_phase = 0.0;
	self->last_ph[0] = self->last_ph[1] = 0.0;
	self->rand_val[0] = self->rand_val[1] = 0.0f;
	self->rand_smooth[0] = self->rand_smooth[1] = 0.0f;
	self->rng[0] = 0x13579BDFu;
	self->rng[1] = 0x2468ACE1u;
	self->initialized = false;
}

static inline float eval_wave(HxAutoPan* self, int ch, int shape, double ph, float morph, float inv_sign, float sh_a)
{
	ph -= floor(ph);
	float w = 0.0f;
	switch (shape) {
	case AP_TRI:
		w = (float)(1.0 - 4.0 * fabs(ph - 0.5));
		break;
	case AP_SAW:
		w = (float)(2.0 * ph - 1.0);
		break;
	case AP_RANDOM:
		if (ph < self->last_ph[ch]) {
			self->rand_val[ch] = next_rand(&self->rng[ch]);
		}
		self->last_ph[ch] = ph;
		self->rand_smooth[ch] += sh_a * (self->rand_val[ch] - self->rand_smooth[ch]);
		w = self->rand_smooth[ch];
		break;
	default: /* AP_SINE */
		w = sinf((float)(2.0 * M_PI * ph));
		break;
	}
	w *= inv_sign;
	if (morph > 1e-4f) {
		float steep = 1.0f + morph * 14.0f;
		w = tanhf(w * steep) / tanhf(steep);
	}
	return w;
}

static void run(LV2_Handle instance, uint32_t n_samples)
{
	HxAutoPan* self = (HxAutoPan*)instance;
	float* const* P = self->port;
	const float* in_l = P[HXA_IN_L];
	const float* in_r = P[HXA_IN_R];
	float* out_l = P[HXA_OUT_L];
	float* out_r = P[HXA_OUT_R];
	if (!in_l || !in_r || !out_l || !out_r) return;

	update_bpm(self);

	const bool enabled  = !P[HXA_ENABLE] || (*P[HXA_ENABLE] > 0.5f);
	const float amt_t   = enabled ? (P[HXA_AMOUNT] ? clampf(*P[HXA_AMOUNT] * 0.01f, 0.0f, 1.0f) : 0.5f) : 0.0f;
	const bool sync     = P[HXA_SYNC] && (*P[HXA_SYNC] > 0.5f);
	const int div_idx   = P[HXA_DIV] ? (int)lrintf(clampf(*P[HXA_DIV], 0.f, (float)(HXA_N_DIVS - 1))) : 4;
	const double hz     = sync ? ((self->bpm / 60.0) / hxa_div_beats[div_idx])
	                           : clampd(P[HXA_RATE] ? (double)*P[HXA_RATE] : 2.0, 0.05, 30.0);
	const double phase  = P[HXA_PHASE] ? clampd((double)*P[HXA_PHASE], 0.0, 360.0) / 360.0 : 0.5;
	const int shape     = P[HXA_SHAPE] ? (int)lrintf(clampf(*P[HXA_SHAPE], 0.f, 3.f)) : AP_SINE;
	const float morph   = P[HXA_MORPH] ? clampf(*P[HXA_MORPH] * 0.01f, 0.0f, 1.0f) : 0.0f;
	const float inv_s   = (P[HXA_INVERT] && (*P[HXA_INVERT] > 0.5f)) ? -1.0f : 1.0f;
	const double offset = P[HXA_OFFSET] ? clampd((double)*P[HXA_OFFSET], 0.0, 360.0) / 360.0 : 0.0;

	if (!self->initialized) {
		self->amt_s = amt_t;
		self->initialized = true;
	}

	const float amt_a = (float)(1.0 - exp(-1.0 / (0.012 * self->sr)));
	const float sh_a  = (float)(1.0 - exp(-1.0 / (0.008 * self->sr)));
	const double inc  = hz / self->sr;

	for (uint32_t i = 0; i < n_samples; ++i) {
		self->amt_s += amt_a * (amt_t - self->amt_s);
		double ph_l = self->lfo_phase + offset;
		double ph_r = ph_l + phase;

		float wl = eval_wave(self, 0, shape, ph_l, morph, inv_s, sh_a);
		float wr = (shape == AP_RANDOM && fabs(phase) < 1e-4)
		           ? wl
		           : eval_wave(self, 1, shape, ph_r, morph, inv_s, sh_a);

		float gl = 1.0f - self->amt_s * 0.5f * (1.0f - wl);
		float gr = 1.0f - self->amt_s * 0.5f * (1.0f - wr);

		float xl = isfinite(in_l[i]) ? in_l[i] : 0.0f;
		float xr = isfinite(in_r[i]) ? in_r[i] : 0.0f;
		out_l[i] = xl * gl;
		out_r[i] = xr * gr;

		self->lfo_phase += inc;
		if (self->lfo_phase >= 1.0) self->lfo_phase -= floor(self->lfo_phase);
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
	HXA_URI,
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
