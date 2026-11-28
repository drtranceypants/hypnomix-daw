/*
 * Hypnomix Filter: stereo Auto Filter with trapezoidal SVF (LP/HP/BP/Notch, 12/24 dB/oct),
 * pre-filter soft-clip drive, tempo-syncable LFO with stereo phase, and envelope follower.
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

#define HXF_URI      "urn:hypnomix:filter"
#define SUBBLOCK     16
#define DEFAULT_BPM  120.0
#define SMOOTH_MS    15.0

/* 4th-order Butterworth section Q values: 1 / (2 cos(pi/8)) and 1 / (2 cos(3*pi/8)) */
#define BW4_Q1       0.5411961001461970
#define BW4_Q2       1.3065629648763766
#define INV_SQRT2    0.7071067811865475
#define XFADE_LEN    480   /* mode / slope change crossfade, samples (10 ms at 48 kHz) */

typedef enum {
	HXF_MODE = 0,
	HXF_SLOPE,
	HXF_FREQ,
	HXF_Q,
	HXF_DRIVE,
	HXF_LFO_AMOUNT,
	HXF_LFO_RATE,
	HXF_LFO_SYNC,
	HXF_LFO_DIV,
	HXF_LFO_SHAPE,
	HXF_LFO_PHASE,
	HXF_ENV_AMOUNT,
	HXF_ENV_ATTACK,
	HXF_ENV_RELEASE,
	HXF_MIX,
	HXF_ENABLE,
	HXF_BPM_IN,
	HXF_INL,
	HXF_INR,
	HXF_OUTL,
	HXF_OUTR,
	HXF_N_PORTS
} PortIndex;

typedef enum {
	MODE_LP = 0,
	MODE_HP,
	MODE_BP,
	MODE_NOTCH
} FilterMode;

typedef enum {
	LFO_SINE = 0,
	LFO_TRI,
	LFO_SQUARE,
	LFO_SAW
} LfoShape;

/* Beats per LFO cycle for each tempo-synced division */
static const double div_beats[] = {
	16.0,          /* 0: 4/1 */
	8.0,           /* 1: 2/1 */
	4.0,           /* 2: 1/1 */
	2.0,           /* 3: 1/2 */
	1.0,           /* 4: 1/4 */
	0.5,           /* 5: 1/8 */
	0.25,          /* 6: 1/16 */
	0.125,         /* 7: 1/32 */
	2.0 / 3.0,     /* 8: 1/4T */
	1.0 / 3.0,     /* 9: 1/8T */
	1.5,           /* 10: 1/4D */
	0.75           /* 11: 1/8D */
};
#define N_DIVS ((int)(sizeof (div_beats) / sizeof (div_beats[0])))

typedef struct {
	LV2_URID atom_Blank;
	LV2_URID atom_Object;
	LV2_URID atom_Float;
	LV2_URID atom_Double;
	LV2_URID time_Position;
	LV2_URID time_beatsPerMinute;
} FilterURIs;

typedef struct {
	double ic1eq;
	double ic2eq;
	double a1, a2, a3, k;
} SvfSection;

typedef struct {
	SvfSection sec[2];
} Channel;

typedef struct {
	float*                   port[HXF_N_PORTS];
	const LV2_Atom_Sequence* bpm_in;
	LV2_URID_Map*            map;
	FilterURIs               uris;

	double rate;
	double bpm;

	/* Smoothed parameters (updated per sub-block) */
	double a_sub;           /* one-pole coeff for SUBBLOCK samples */
	double a_sample;        /* one-pole coeff for 1 sample (mix) */
	double log_freq;        /* log2(freq) */
	double q;
	double drive_db;
	double lfo_amt;
	double env_amt;
	float  mix;

	double lfo_phase;       /* 0..1 */
	double env_level;       /* 0..inf */

	Channel ch[2];
	Channel old_ch[2];      /* previous mode / slope, faded out after a change */
	int     cur_mode;
	int     cur_slope;
	int     old_mode;
	int     old_slope;
	int     xf_left;        /* samples left in the crossfade (0 = none) */
	bool    initialized;
} HxFilter;

static inline double
clampd (double v, double lo, double hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static inline float
clampf (float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static inline double
smooth_d (double v, double target, double a)
{
	v += a * (target - v);
	if (fabs (v - target) <= 1e-7 * (fabs (target) > 1e-3 ? fabs (target) : 1e-3)) {
		return target;
	}
	return v;
}

static inline float
smooth_f (float v, float target, float a)
{
	v += a * (target - v);
	if (fabsf (v - target) <= 1e-6f * (fabsf (target) > 1e-3f ? fabsf (target) : 1e-3f)) {
		return target;
	}
	return v;
}

static inline void
svf_set (SvfSection* s, double fc, double q, double sr)
{
	const double f  = clampd (fc, 10.0, 0.49 * sr);
	const double qv = clampd (q, 0.5, 10.0);
	const double g  = tan (M_PI * f / sr);
	const double k  = 1.0 / qv;
	const double a1 = 1.0 / (1.0 + g * (g + k));
	s->k  = k;
	s->a1 = a1;
	s->a2 = g * a1;
	s->a3 = g * s->a2;
}

static inline double
fast_tanh (double x)
{
	if (x >= 3.0) return 1.0;
	if (x <= -3.0) return -1.0;
	const double x2 = x * x;
	return x * (27.0 + x2) / (27.0 + 9.0 * x2);
}

static inline double
svf_tick (SvfSection* s, double x, int mode)
{
	const double v3 = x - s->ic2eq;
	const double v1 = s->a1 * s->ic1eq + s->a2 * v3;
	const double v2 = s->ic2eq + s->a2 * s->ic1eq + s->a3 * v3;

	double n1 = 2.0 * v1 - s->ic1eq;
	double n2 = 2.0 * v2 - s->ic2eq;

	/* Flush denormals and cap extreme resonance state; a NaN (from a NaN or Inf input) resets to 0 */
	if (fabs (n1) < 1e-30) n1 = 0.0;
	if (fabs (n2) < 1e-30) n2 = 0.0;
	if (!(n1 <= 16.0 && n1 >= -16.0)) n1 = n1 > 16.0 ? 16.0 : (n1 < -16.0 ? -16.0 : 0.0);
	if (!(n2 <= 16.0 && n2 >= -16.0)) n2 = n2 > 16.0 ? 16.0 : (n2 < -16.0 ? -16.0 : 0.0);

	s->ic1eq = n1;
	s->ic2eq = n2;

	switch (mode) {
	case MODE_HP:    return x - s->k * v1 - v2;
	case MODE_BP:    return s->k * v1;
	case MODE_NOTCH: return x - s->k * v1;
	default:         return v2; /* MODE_LP */
	}
}

static inline void
slope_qs (double q, int slope24, double* q1, double* q2)
{
	*q1 = q;
	*q2 = q;
	if (slope24) {
		/* 24 dB/oct uses Butterworth-ratio cascaded sections */
		const double r = q / INV_SQRT2;
		*q1 = clampd (BW4_Q1 * r, 0.5, 10.0);
		*q2 = clampd (BW4_Q2 * r, 0.5, 10.0);
	}
}

static inline double
chan_tick (SvfSection* sec, double u, int mode, int slope24)
{
	double y = svf_tick (&sec[0], u, mode);
	if (slope24) {
		y = svf_tick (&sec[1], y, mode);
	}
	return y;
}

static inline double
lfo_eval (int shape, double ph)
{
	ph -= floor (ph);
	switch (shape) {
	case LFO_TRI:
		return 1.0 - 4.0 * fabs (ph - 0.5);
	case LFO_SQUARE:
		return tanh (6.0 * sin (2.0 * M_PI * ph));
	case LFO_SAW:
		return 2.0 * ph - 1.0;
	default: /* LFO_SINE */
		return sin (2.0 * M_PI * ph);
	}
}

static void
update_bpm_from_atoms (HxFilter* self)
{
	if (!self->bpm_in || !self->map) {
		return;
	}
	const FilterURIs* u = &self->uris;
	LV2_ATOM_SEQUENCE_FOREACH (self->bpm_in, ev) {
		if (ev->body.type == u->atom_Object || ev->body.type == u->atom_Blank) {
			const LV2_Atom_Object* obj = (const LV2_Atom_Object*)&ev->body;
			if (obj->body.otype == u->time_Position) {
				const LV2_Atom* bpm_atom = NULL;
				lv2_atom_object_get (obj, u->time_beatsPerMinute, &bpm_atom, 0);
				if (bpm_atom) {
					double b = 0.0;
					if (bpm_atom->type == u->atom_Float) {
						b = (double)((const LV2_Atom_Float*)bpm_atom)->body;
					} else if (bpm_atom->type == u->atom_Double) {
						b = ((const LV2_Atom_Double*)bpm_atom)->body;
					}
					if (b >= 10.0 && b <= 999.0) {
						self->bpm = b;
					}
				}
			}
		}
	}
}

static LV2_Handle
instantiate (const LV2_Descriptor*     descriptor,
             double                    rate,
             const char*               bundle_path,
             const LV2_Feature* const* features)
{
	(void)descriptor;
	(void)bundle_path;

	HxFilter* self = (HxFilter*)calloc (1, sizeof (HxFilter));
	if (!self) {
		return NULL;
	}
	self->rate     = rate > 0.0 ? rate : 48000.0;
	self->bpm      = DEFAULT_BPM;
	self->a_sub    = 1.0 - exp (-(double)SUBBLOCK / (SMOOTH_MS * 1e-3 * self->rate));
	self->a_sample = 1.0 - exp (-1.0 / (SMOOTH_MS * 1e-3 * self->rate));

	if (features) {
		for (int i = 0; features[i]; ++i) {
			if (!strcmp (features[i]->URI, LV2_URID__map)) {
				self->map = (LV2_URID_Map*)features[i]->data;
			}
		}
	}
	if (self->map) {
		LV2_URID_Map* m = self->map;
		self->uris.atom_Blank          = m->map (m->handle, LV2_ATOM__Blank);
		self->uris.atom_Object         = m->map (m->handle, LV2_ATOM__Object);
		self->uris.atom_Float          = m->map (m->handle, LV2_ATOM__Float);
		self->uris.atom_Double         = m->map (m->handle, LV2_ATOM__Double);
		self->uris.time_Position       = m->map (m->handle, LV2_TIME__Position);
		self->uris.time_beatsPerMinute = m->map (m->handle, LV2_TIME__beatsPerMinute);
	}
	return (LV2_Handle)self;
}

static void
connect_port (LV2_Handle instance, uint32_t port, void* data)
{
	HxFilter* self = (HxFilter*)instance;
	if (port == HXF_BPM_IN) {
		self->bpm_in = (const LV2_Atom_Sequence*)data;
	} else if (port < HXF_N_PORTS) {
		self->port[port] = (float*)data;
	}
}

static void
activate (LV2_Handle instance)
{
	HxFilter* self = (HxFilter*)instance;
	memset (self->ch, 0, sizeof (self->ch));
	self->lfo_phase   = 0.0;
	self->env_level   = 0.0;
	self->xf_left     = 0;
	self->initialized = false;
}

static void
run (LV2_Handle instance, uint32_t n_samples)
{
	HxFilter*     self = (HxFilter*)instance;
	float* const* P    = self->port;

	update_bpm_from_atoms (self);

	const bool   enabled  = !P[HXF_ENABLE] || (*P[HXF_ENABLE] > 0.f);
	const int    mode     = P[HXF_MODE] ? (int)lrintf (clampf (*P[HXF_MODE], 0.f, 3.f)) : MODE_LP;
	const int    slope24  = P[HXF_SLOPE] ? ((int)lrintf (clampf (*P[HXF_SLOPE], 0.f, 1.f)) != 0) : 0;
	const double freq_t   = clampd (P[HXF_FREQ] ? (double)*P[HXF_FREQ] : 1000.0, 20.0, 20000.0);
	const double logf_t   = log2 (freq_t);
	const double q_t      = clampd (P[HXF_Q] ? (double)*P[HXF_Q] : INV_SQRT2, 0.5, 10.0);
	const double drive_t  = clampd (P[HXF_DRIVE] ? (double)*P[HXF_DRIVE] : 0.0, 0.0, 24.0);
	const double lfo_a_t  = clampd (P[HXF_LFO_AMOUNT] ? (double)*P[HXF_LFO_AMOUNT] : 0.0, 0.0, 4.0);
	const int    lfo_sync = P[HXF_LFO_SYNC] ? ((int)lrintf (*P[HXF_LFO_SYNC]) != 0) : 0;
	const int    lfo_div  = P[HXF_LFO_DIV] ? (int)lrintf (clampf (*P[HXF_LFO_DIV], 0.f, (float)(N_DIVS - 1))) : 4;
	const int    lfo_shp  = P[HXF_LFO_SHAPE] ? (int)lrintf (clampf (*P[HXF_LFO_SHAPE], 0.f, 3.f)) : LFO_SINE;
	const double lfo_ph_o = clampd (P[HXF_LFO_PHASE] ? (double)*P[HXF_LFO_PHASE] : 0.0, 0.0, 180.0) / 360.0;
	const double env_a_t  = clampd (P[HXF_ENV_AMOUNT] ? (double)*P[HXF_ENV_AMOUNT] : 0.0, -4.0, 4.0);
	const double env_att  = clampd (P[HXF_ENV_ATTACK] ? (double)*P[HXF_ENV_ATTACK] : 10.0, 0.5, 500.0);
	const double env_rel  = clampd (P[HXF_ENV_RELEASE] ? (double)*P[HXF_ENV_RELEASE] : 100.0, 5.0, 2000.0);

	float mix_t = enabled ? (P[HXF_MIX] ? *P[HXF_MIX] * 0.01f : 1.f) : 0.f;
	mix_t = clampf (mix_t, 0.f, 1.f);

	double lfo_hz;
	if (lfo_sync) {
		lfo_hz = (self->bpm / 60.0) / div_beats[lfo_div];
	} else {
		lfo_hz = clampd (P[HXF_LFO_RATE] ? (double)*P[HXF_LFO_RATE] : 1.0, 0.05, 30.0);
	}

	if (!self->initialized) {
		self->log_freq    = logf_t;
		self->q           = q_t;
		self->drive_db    = drive_t;
		self->lfo_amt     = lfo_a_t;
		self->env_amt     = env_a_t;
		self->mix         = mix_t;
		self->cur_mode    = mode;
		self->cur_slope   = slope24;
		self->xf_left     = 0;
		self->initialized = true;
	}

	if (self->xf_left == 0 && (mode != self->cur_mode || slope24 != self->cur_slope)) {
		/* keep running the old filter and crossfade to the new one: no click on a mode or slope change.
		 * A change during a crossfade waits until it ends (cutting it short would click). */
		self->old_ch[0]   = self->ch[0];
		self->old_ch[1]   = self->ch[1];
		self->old_mode    = self->cur_mode;
		self->old_slope   = self->cur_slope;
		self->cur_mode    = mode;
		self->cur_slope   = slope24;
		self->xf_left     = XFADE_LEN;
		for (int c = 0; c < 2; ++c) {
			if (slope24 && !self->old_slope) {
				memset (&self->ch[c].sec[1], 0, sizeof (SvfSection));
			}
		}
	}

	const double a_att = 1.0 - exp (-1.0 / (env_att * 1e-3 * self->rate));
	const double a_rel = 1.0 - exp (-1.0 / (env_rel * 1e-3 * self->rate));
	const float  a_mix = (float)self->a_sample;

	const float* in[2]  = { P[HXF_INL], P[HXF_INR] };
	float*       out[2] = { P[HXF_OUTL], P[HXF_OUTR] };

	uint32_t i = 0;
	while (i < n_samples) {
		const uint32_t step = (n_samples - i < SUBBLOCK) ? (n_samples - i) : SUBBLOCK;

		/* Smooth control parameters once per 16-sample sub-block */
		self->log_freq = smooth_d (self->log_freq, logf_t, self->a_sub);
		self->q        = smooth_d (self->q, q_t, self->a_sub);
		self->drive_db = smooth_d (self->drive_db, drive_t, self->a_sub);
		self->lfo_amt  = smooth_d (self->lfo_amt, lfo_a_t, self->a_sub);
		self->env_amt  = smooth_d (self->env_amt, env_a_t, self->a_sub);

		const double base_fc = exp2 (self->log_freq);
		const double env_oct = self->env_amt * self->env_level;
		const double lfo_l   = (self->lfo_amt > 0.0) ? self->lfo_amt * lfo_eval (lfo_shp, self->lfo_phase) : 0.0;
		const double lfo_r   = (self->lfo_amt > 0.0) ? self->lfo_amt * lfo_eval (lfo_shp, self->lfo_phase + lfo_ph_o) : 0.0;

		const double fc_ch[2] = {
			clampd (base_fc * exp2 (lfo_l + env_oct), 10.0, 0.49 * self->rate),
			clampd (base_fc * exp2 (lfo_r + env_oct), 10.0, 0.49 * self->rate)
		};

		const int cmode = self->cur_mode;
		const int cslope = self->cur_slope;
		double q1, q2;
		slope_qs (self->q, cslope, &q1, &q2);

		for (int c = 0; c < 2; ++c) {
			svf_set (&self->ch[c].sec[0], fc_ch[c], q1, self->rate);
			if (cslope) {
				svf_set (&self->ch[c].sec[1], fc_ch[c], q2, self->rate);
			}
		}
		if (self->xf_left > 0) {
			double o1, o2;
			slope_qs (self->q, self->old_slope, &o1, &o2);
			for (int c = 0; c < 2; ++c) {
				svf_set (&self->old_ch[c].sec[0], fc_ch[c], o1, self->rate);
				if (self->old_slope) {
					svf_set (&self->old_ch[c].sec[1], fc_ch[c], o2, self->rate);
				}
			}
		}

		const double drive_gain = pow (10.0, 0.05 * self->drive_db);
		const double drive_blend = self->drive_db >= 0.5 ? 1.0 : (self->drive_db > 0.0 ? self->drive_db * 2.0 : 0.0);

		for (uint32_t j = 0; j < step; ++j) {
			const uint32_t idx = i + j;
			self->mix = smooth_f (self->mix, mix_t, a_mix);
			const float mix = self->mix;

			const float xl = in[0][idx];
			const float xr = in[1][idx];

			/* Stereo-linked envelope follower */
			const double peak = (double)(fabsf (xl) > fabsf (xr) ? fabsf (xl) : fabsf (xr));
			const double a_e  = (peak > self->env_level) ? a_att : a_rel;
			self->env_level  += a_e * (peak - self->env_level);
			if (!(self->env_level >= 1e-30)) self->env_level = 0.0; /* denormal or NaN */
			if (self->env_level > 16.0) self->env_level = 16.0;   /* Inf */

			if (mix <= 0.f) {
				out[0][idx] = xl;
				out[1][idx] = xr;
				continue;
			}

			const float xin[2] = { xl, xr };
			for (int c = 0; c < 2; ++c) {
				double u = (double)xin[c];
				if (drive_blend > 0.0) {
					const double sat = fast_tanh (u * drive_gain);
					u = u + drive_blend * (sat - u);
				}
				double y = chan_tick (self->ch[c].sec, u, cmode, cslope);
				if (self->xf_left > 0) {
					const double yo = chan_tick (self->old_ch[c].sec, u, self->old_mode, self->old_slope);
					y += ((double)self->xf_left / (double)XFADE_LEN) * (yo - y);
				}
				const float wet = (float)y;
				out[c][idx] = (mix >= 1.f) ? wet : xin[c] + mix * (wet - xin[c]);
			}
			if (self->xf_left > 0) {
				--self->xf_left;
			}
		}

		/* Advance LFO phase by `step` samples */
		self->lfo_phase += (lfo_hz * (double)step) / self->rate;
		self->lfo_phase -= floor (self->lfo_phase);

		i += step;
	}
}

static void
cleanup (LV2_Handle instance)
{
	free (instance);
}

static const void*
extension_data (const char* uri)
{
	(void)uri;
	return NULL;
}

static const LV2_Descriptor descriptor = {
	HXF_URI,
	instantiate,
	connect_port,
	activate,
	run,
	NULL,
	cleanup,
	extension_data
};

LV2_SYMBOL_EXPORT
const LV2_Descriptor*
lv2_descriptor (uint32_t index)
{
	return index == 0 ? &descriptor : NULL;
}
