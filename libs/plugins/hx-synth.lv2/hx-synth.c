/*
 * HypnoMix Synth: 16-Voice Polyphonic MPE VA / Wavetable / 2-op FM Synthesizer LV2.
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
#include <lv2/midi/midi.h>
#include <lv2/urid/urid.h>
#else
#include <lv2/lv2plug.in/ns/ext/atom/atom.h>
#include <lv2/lv2plug.in/ns/ext/atom/util.h>
#include <lv2/lv2plug.in/ns/ext/midi/midi.h>
#include <lv2/lv2plug.in/ns/ext/urid/urid.h>
#include <lv2/lv2plug.in/ns/lv2core/lv2.h>
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define HXSY_URI        "urn:hypnomix:synth"
#define HXSY_MAX_VOICES 16
#define HXSY_CHORUS_SZ  4096
#define HXSY_CHORUS_MSK (HXSY_CHORUS_SZ - 1)
#define HXSY_DELAY_SZ   131072
#define HXSY_DELAY_MSK  (HXSY_DELAY_SZ - 1)

typedef enum {
	P_MIDI_IN = 0,
	P_OUT_L,
	P_OUT_R,
	P_OSC1_WAVE,
	P_OSC1_PW,
	P_OSC2_WAVE,
	P_OSC2_PW,
	P_OSC2_SEMI,
	P_OSC2_DETUNE,
	P_OSC_MIX,
	P_SUB_LEVEL,
	P_NOISE_LEVEL,
	P_FM_RATIO,
	P_FLT_TYPE,
	P_FLT_CUTOFF,
	P_FLT_RES,
	P_FLT_DRIVE,
	P_FLT_ENV_AMT,
	P_FLT_KEYTRACK,
	P_AMP_A,
	P_AMP_D,
	P_AMP_S,
	P_AMP_R,
	P_MOD_A,
	P_MOD_D,
	P_MOD_S,
	P_MOD_R,
	P_LFO1_RATE,
	P_LFO1_PITCH,
	P_LFO1_CUTOFF,
	P_LFO2_RATE,
	P_LFO2_SHAPE,
	P_LFO2_PAN,
	P_GLIDE,
	P_VOICES,
	P_CHORUS_MIX,
	P_CHORUS_RATE,
	P_DELAY_MIX,
	P_DELAY_TIME,
	P_DELAY_FB,
	P_MPE_BEND_RANGE,
	P_MPE_SLIDE_CUTOFF,
	P_MPE_SLIDE_SHAPE,
	P_MPE_PRESS_CUTOFF,
	P_MPE_PRESS_VOL,
	P_VEL_SENS,
	P_OUT_GAIN,
	P_N_PORTS
} PortIndex;

enum {
	WAVE_SINE     = 0,
	WAVE_TRI      = 1,
	WAVE_SAW      = 2,
	WAVE_SQR      = 3,
	WAVE_SUPERSAW = 4,
	WAVE_MORPHWT  = 5,
	WAVE_FM2OP    = 6
};

enum {
	FLT_OFF   = 0,
	FLT_LP12  = 1,
	FLT_LP24  = 2,
	FLT_BP12  = 3,
	FLT_HP12  = 4,
	FLT_NOTCH = 5
};

enum {
	ENV_IDLE = 0,
	ENV_ATK,
	ENV_DEC,
	ENV_SUS,
	ENV_REL
};

typedef struct {
	int   stage;
	float val;
} Adsr;

typedef struct {
	float ic1_l, ic2_l;
	float ic1_r, ic2_r;
	float ic1_l2, ic2_l2;
	float ic1_r2, ic2_r2;
} ZdfSvf;

typedef struct {
	int      active;
	int      released;
	int      note;
	int      ch;
	float    vel;
	float    lift_vel;
	double   pitch_note;
	double   target_note;
	double   ph1;
	double   ph2;
	double   ph_sub;
	double   ss_ph[5]; /* 5-voice SuperSaw phases */
	double   lfo1_ph;
	double   lfo2_ph;
	Adsr     amp_env;
	Adsr     mod_env;
	ZdfSvf   svf;
	uint64_t age;
} SynthVoice;

typedef struct {
	float   bend[16];
	float   press[16];
	float   slide[16];
	uint8_t rpn_msb[16];
	uint8_t rpn_lsb[16];
	float   rpn_range[16];
} MpeState;

typedef struct {
	const LV2_Atom_Sequence* midi_in;
	float*                   port[P_N_PORTS];
	LV2_URID_Map*            map;
	LV2_URID                 u_midi_event;

	double     sr;
	SynthVoice voices[HXSY_MAX_VOICES];
	MpeState   mpe;
	double     last_note;
	int        has_last_note;
	uint64_t   age_counter;
	uint32_t   rng;

	/* Stereo Chorus + Delay (allocated in instantiate) */
	float*   chorus_l;
	float*   chorus_r;
	uint32_t chorus_wr;
	double   chorus_ph;

	float*   delay_l;
	float*   delay_r;
	uint32_t delay_wr;
	float    delay_damp_l;
	float    delay_damp_r;
} HxSynth;

static inline float clampf(float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static inline float sanitizef(float v)
{
	if (!(v == v) || !isfinite(v) || fabsf(v) < 1e-25f) return 0.0f;
	return v;
}

static inline float polyblep(double t, double dt)
{
	if (dt <= 0.0) return 0.0f;
	if (t < dt) {
		double x = t / dt;
		return (float)(x + x - x * x - 1.0);
	}
	if (t > 1.0 - dt) {
		double x = (t - 1.0) / dt;
		return (float)(x * x + x + x + 1.0);
	}
	return 0.0f;
}

static inline float adsr_tick(Adsr* e, float a, float d, float s, float r, double sr)
{
	s = clampf(s, 0.0f, 1.0f);
	switch (e->stage) {
	case ENV_ATK:
		if (a <= 0.0005f) { e->val = 1.0f; e->stage = ENV_DEC; }
		else {
			e->val += (float)(1.0 / (a * sr));
			if (e->val >= 1.0f) { e->val = 1.0f; e->stage = ENV_DEC; }
		}
		break;
	case ENV_DEC:
		if (d <= 0.0005f || e->val <= s) { e->val = s; e->stage = ENV_SUS; }
		else {
			e->val -= (float)((1.0f - s) / (d * sr));
			if (e->val <= s) { e->val = s; e->stage = ENV_SUS; }
		}
		break;
	case ENV_SUS:
		e->val = s;
		break;
	case ENV_REL:
		if (r <= 0.0005f) { e->val = 0.0f; e->stage = ENV_IDLE; }
		else {
			e->val -= (float)(1.0 / (r * sr));
			if (e->val <= 0.0f) { e->val = 0.0f; e->stage = ENV_IDLE; }
		}
		break;
	default:
		e->val = 0.0f;
		break;
	}
	return e->val;
}

static inline float svf_step(float v0, float g, float k, int mode, float* ic1, float* ic2)
{
	float a1 = 1.0f / (1.0f + g * (g + k));
	float a2 = g * a1;
	float a3 = g * a2;
	float v3 = v0 - *ic2;
	float v1 = a1 * (*ic1) + a2 * v3;
	float v2 = *ic2 + a2 * (*ic1) + a3 * v3;
	*ic1 = sanitizef(2.0f * v1 - *ic1);
	*ic2 = sanitizef(2.0f * v2 - *ic2);
	if (*ic1 > 16.0f) *ic1 = 16.0f; else if (*ic1 < -16.0f) *ic1 = -16.0f;
	if (*ic2 > 16.0f) *ic2 = 16.0f; else if (*ic2 < -16.0f) *ic2 = -16.0f;
	switch (mode) {
	case FLT_LP12:
	case FLT_LP24:  return v2;
	case FLT_BP12:  return v1;
	case FLT_HP12:  return v0 - k * v1 - v2;
	case FLT_NOTCH: return v0 - k * v1;
	default:        return v0;
	}
}

static inline void eval_osc(int wave, double* ph, double* ss_ph, double dt, float shape,
                            float fm_ratio, float* out_l, float* out_r)
{
	double p = *ph;
	*ph += dt;
	if (*ph >= 1.0) *ph -= floor(*ph);

	float s = 0.0f;
	switch (wave) {
	case WAVE_SINE:
		s = sinf((float)(2.0 * M_PI * p));
		*out_l = s; *out_r = s;
		return;
	case WAVE_TRI: {
		float tri = (p < 0.5) ? (float)(4.0 * p - 1.0) : (float)(3.0 - 4.0 * p);
		/* Shape bends triangle symmetry smoothly */
		float fold = 1.0f + (shape - 0.5f) * 1.4f;
		s = sinf(tri * fold * (float)(M_PI * 0.5));
		*out_l = s; *out_r = s;
		return;
	}
	case WAVE_SAW:
		s = (float)(2.0 * p - 1.0) - polyblep(p, dt);
		*out_l = s; *out_r = s;
		return;
	case WAVE_SQR: {
		double pw = clampf(shape, 0.05f, 0.95f);
		s = (p < pw ? 1.0f : -1.0f) + polyblep(p, dt) - polyblep(fmod(p + 1.0 - pw, 1.0), dt);
		*out_l = s * 0.85f; *out_r = s * 0.85f;
		return;
	}
	case WAVE_SUPERSAW: {
		static const double det[5] = { -1.0, -0.45, 0.0, 0.45, 1.0 };
		static const float  pan_l[5] = { 0.85f, 0.65f, 0.50f, 0.35f, 0.15f };
		float spread = 0.004f + shape * 0.028f;
		float sl = 0.0f, sr = 0.0f;
		for (int k = 0; k < 5; ++k) {
			double dtk = dt * (1.0 + det[k] * (double)spread);
			double pk = ss_ph[k];
			ss_ph[k] += dtk;
			if (ss_ph[k] >= 1.0) ss_ph[k] -= floor(ss_ph[k]);
			float v = (float)(2.0 * pk - 1.0) - polyblep(pk, dtk);
			sl += v * pan_l[k];
			sr += v * (1.0f - pan_l[k]);
		}
		*out_l = sl * 0.42f;
		*out_r = sr * 0.42f;
		return;
	}
	case WAVE_MORPHWT: {
		/* 4-frame continuous harmonic wavetable morph */
		float t = clampf((shape - 0.05f) / 0.90f, 0.0f, 1.0f) * 3.0f;
		float th = (float)(2.0 * M_PI * p);
		float f0 = sinf(th);
		float f1 = 0.7f * sinf(th) + 0.35f * sinf(2.0f * th) + 0.18f * sinf(3.0f * th);
		float f2 = 0.55f * sinf(th) - 0.35f * sinf(3.0f * th) + 0.25f * sinf(5.0f * th) - 0.15f * sinf(7.0f * th);
		float f3 = (float)(2.0 * p - 1.0) - polyblep(p, dt);
		if (t < 1.0f)      s = f0 + t * (f1 - f0);
		else if (t < 2.0f) s = f1 + (t - 1.0f) * (f2 - f1);
		else               s = f2 + (t - 2.0f) * (f3 - f2);
		*out_l = s * 0.85f; *out_r = s * 0.85f;
		return;
	}
	default: { /* WAVE_FM2OP */
		float mod_idx = shape * 5.0f;
		float th = (float)(2.0 * M_PI * p);
		s = sinf(th + mod_idx * sinf(th * fm_ratio));
		*out_l = s; *out_r = s;
		return;
	}
	}
}

static void mpe_reset(MpeState* m)
{
	memset(m, 0, sizeof(*m));
	for (int c = 0; c < 16; ++c) {
		m->slide[c] = 0.5f;
		m->rpn_msb[c] = 127;
		m->rpn_lsb[c] = 127;
	}
}

static void kill_voices(HxSynth* self)
{
	for (int i = 0; i < HXSY_MAX_VOICES; ++i) self->voices[i].active = 0;
}

static void trigger_voice(HxSynth* self, int ch, int note, float vel)
{
	int max_v = self->port[P_VOICES] ? (int)lrintf(clampf(*self->port[P_VOICES], 1.f, 16.f)) : 16;
	int slot = -1;
	uint64_t oldest_rel = UINT64_MAX;
	uint64_t oldest_any = UINT64_MAX;
	int slot_rel = -1, slot_any = 0;

	for (int i = 0; i < max_v; ++i) {
		if (!self->voices[i].active) { slot = i; break; }
		if (self->voices[i].released && self->voices[i].age < oldest_rel) {
			oldest_rel = self->voices[i].age; slot_rel = i;
		}
		if (self->voices[i].age < oldest_any) {
			oldest_any = self->voices[i].age; slot_any = i;
		}
	}
	if (slot < 0) slot = (slot_rel >= 0) ? slot_rel : slot_any;

	SynthVoice* v = &self->voices[slot];
	memset(v, 0, sizeof(*v));
	v->active = 1;
	v->released = 0;
	v->note = note;
	v->ch = ch;
	v->vel = vel;
	v->lift_vel = 0.5f;
	v->target_note = (double)note;
	float glide = self->port[P_GLIDE] ? clampf(*self->port[P_GLIDE], 0.0f, 2.0f) : 0.0f;
	v->pitch_note = (glide > 0.001f && self->has_last_note) ? self->last_note : (double)note;
	self->last_note = (double)note;
	self->has_last_note = 1;
	for (int k = 0; k < 5; ++k) v->ss_ph[k] = 0.19 * (double)k;

	v->amp_env.stage = ENV_ATK; v->amp_env.val = 0.0f;
	v->mod_env.stage = ENV_ATK; v->mod_env.val = 0.0f;
	v->age = ++self->age_counter;
}

static void release_voice(HxSynth* self, int ch, int note, float lift)
{
	for (int i = 0; i < HXSY_MAX_VOICES; ++i) {
		SynthVoice* v = &self->voices[i];
		if (v->active && !v->released && v->note == note && v->ch == ch) {
			v->released = 1;
			v->lift_vel = lift;
			if (v->amp_env.stage != ENV_IDLE) v->amp_env.stage = ENV_REL;
			if (v->mod_env.stage != ENV_IDLE) v->mod_env.stage = ENV_REL;
		}
	}
}

static LV2_Handle instantiate(const LV2_Descriptor* desc, double rate,
                              const char* bundle_path, const LV2_Feature* const* features)
{
	(void)desc; (void)bundle_path;
	HxSynth* self = (HxSynth*)calloc(1, sizeof(HxSynth));
	if (!self) return NULL;
	self->sr = rate > 0.0 ? rate : 48000.0;
	self->rng = 0x9E3779B9u;
	mpe_reset(&self->mpe);

	for (int i = 0; features && features[i]; ++i) {
		if (!strcmp(features[i]->URI, LV2_URID__map))
			self->map = (LV2_URID_Map*)features[i]->data;
	}
	if (!self->map) {
		free(self);
		return NULL;
	}
	self->u_midi_event = self->map->map(self->map->handle, LV2_MIDI__MidiEvent);

	self->chorus_l = (float*)calloc(HXSY_CHORUS_SZ, sizeof(float));
	self->chorus_r = (float*)calloc(HXSY_CHORUS_SZ, sizeof(float));
	self->delay_l  = (float*)calloc(HXSY_DELAY_SZ, sizeof(float));
	self->delay_r  = (float*)calloc(HXSY_DELAY_SZ, sizeof(float));
	if (!self->chorus_l || !self->chorus_r || !self->delay_l || !self->delay_r) {
		free(self->chorus_l); free(self->chorus_r);
		free(self->delay_l);  free(self->delay_r);
		free(self);
		return NULL;
	}
	return (LV2_Handle)self;
}

static void connect_port(LV2_Handle instance, uint32_t port, void* data)
{
	HxSynth* self = (HxSynth*)instance;
	if (port == P_MIDI_IN) self->midi_in = (const LV2_Atom_Sequence*)data;
	else if (port < P_N_PORTS) self->port[port] = (float*)data;
}

static void activate(LV2_Handle instance)
{
	HxSynth* self = (HxSynth*)instance;
	kill_voices(self);
	mpe_reset(&self->mpe);
	self->has_last_note = 0;
	memset(self->chorus_l, 0, HXSY_CHORUS_SZ * sizeof(float));
	memset(self->chorus_r, 0, HXSY_CHORUS_SZ * sizeof(float));
	memset(self->delay_l, 0, HXSY_DELAY_SZ * sizeof(float));
	memset(self->delay_r, 0, HXSY_DELAY_SZ * sizeof(float));
	self->chorus_wr = 0;
	self->chorus_ph = 0.0;
	self->delay_wr = 0;
	self->delay_damp_l = 0.0f;
	self->delay_damp_r = 0.0f;
	self->rng = 0x9E3779B9u;
}

static void run(LV2_Handle instance, uint32_t n_samples)
{
	HxSynth* self = (HxSynth*)instance;
	float* const* P = self->port;
	float* out_l = P[P_OUT_L];
	float* out_r = P[P_OUT_R];
	if (!out_l || !out_r) return;

	const int   o1_w    = P[P_OSC1_WAVE] ? (int)lrintf(clampf(*P[P_OSC1_WAVE], 0.f, 6.f)) : WAVE_SAW;
	const float o1_pw   = P[P_OSC1_PW] ? clampf(*P[P_OSC1_PW], 0.05f, 0.95f) : 0.5f;
	const int   o2_w    = P[P_OSC2_WAVE] ? (int)lrintf(clampf(*P[P_OSC2_WAVE], 0.f, 6.f)) : WAVE_SAW;
	const float o2_pw   = P[P_OSC2_PW] ? clampf(*P[P_OSC2_PW], 0.05f, 0.95f) : 0.5f;
	const double o2_st  = (P[P_OSC2_SEMI] ? (double)clampf(*P[P_OSC2_SEMI], -24.f, 24.f) : 0.0)
	                    + (P[P_OSC2_DETUNE] ? (double)clampf(*P[P_OSC2_DETUNE], -50.f, 50.f) * 0.01 : 0.07);
	const float o_mix   = P[P_OSC_MIX] ? clampf(*P[P_OSC_MIX] * 0.01f, 0.0f, 1.0f) : 0.5f;
	const float sub_lv  = P[P_SUB_LEVEL] ? clampf(*P[P_SUB_LEVEL] * 0.01f, 0.0f, 1.0f) : 0.0f;
	const float nse_lv  = P[P_NOISE_LEVEL] ? clampf(*P[P_NOISE_LEVEL] * 0.01f, 0.0f, 1.0f) : 0.0f;
	const float fm_rat  = P[P_FM_RATIO] ? clampf(*P[P_FM_RATIO], 0.5f, 8.0f) : 2.0f;

	const int   f_type  = P[P_FLT_TYPE] ? (int)lrintf(clampf(*P[P_FLT_TYPE], 0.f, 5.f)) : FLT_LP24;
	const float f_cut   = P[P_FLT_CUTOFF] ? clampf(*P[P_FLT_CUTOFF], 20.0f, 20000.0f) : 4000.0f;
	const float f_res   = P[P_FLT_RES] ? clampf(*P[P_FLT_RES], 0.0f, 0.96f) : 0.15f;
	const float f_drvdb = P[P_FLT_DRIVE] ? clampf(*P[P_FLT_DRIVE], 0.0f, 24.0f) : 0.0f;
	const float f_drvg  = (f_drvdb > 0.01f) ? powf(10.0f, f_drvdb * 0.05f) : 1.0f;
	const float f_drvi  = (f_drvdb > 0.01f) ? (1.0f / tanhf(f_drvg)) : 1.0f;
	const float f_env   = P[P_FLT_ENV_AMT] ? clampf(*P[P_FLT_ENV_AMT], -6.0f, 6.0f) : 2.0f;
	const float f_key   = P[P_FLT_KEYTRACK] ? clampf(*P[P_FLT_KEYTRACK] * 0.01f, 0.0f, 1.0f) : 0.5f;

	const float amp_a   = P[P_AMP_A] ? clampf(*P[P_AMP_A], 0.001f, 10.0f) : 0.005f;
	const float amp_d   = P[P_AMP_D] ? clampf(*P[P_AMP_D], 0.001f, 10.0f) : 0.25f;
	const float amp_s   = P[P_AMP_S] ? clampf(*P[P_AMP_S], 0.0f, 1.0f) : 0.8f;
	const float amp_r   = P[P_AMP_R] ? clampf(*P[P_AMP_R], 0.001f, 10.0f) : 0.25f;

	const float mod_a   = P[P_MOD_A] ? clampf(*P[P_MOD_A], 0.001f, 10.0f) : 0.005f;
	const float mod_d   = P[P_MOD_D] ? clampf(*P[P_MOD_D], 0.001f, 10.0f) : 0.35f;
	const float mod_s   = P[P_MOD_S] ? clampf(*P[P_MOD_S], 0.0f, 1.0f) : 0.2f;
	const float mod_r   = P[P_MOD_R] ? clampf(*P[P_MOD_R], 0.001f, 10.0f) : 0.3f;

	const double lfo1_inc = (P[P_LFO1_RATE] ? (double)clampf(*P[P_LFO1_RATE], 0.05f, 25.0f) : 3.0) / self->sr;
	const float lfo1_pit  = P[P_LFO1_PITCH] ? clampf(*P[P_LFO1_PITCH], 0.0f, 12.0f) : 0.0f;
	const float lfo1_cut  = P[P_LFO1_CUTOFF] ? clampf(*P[P_LFO1_CUTOFF], 0.0f, 4.0f) : 0.0f;
	const double lfo2_inc = (P[P_LFO2_RATE] ? (double)clampf(*P[P_LFO2_RATE], 0.05f, 25.0f) : 0.5) / self->sr;
	const float lfo2_shp  = P[P_LFO2_SHAPE] ? clampf(*P[P_LFO2_SHAPE], 0.0f, 1.0f) : 0.0f;
	const float lfo2_pan  = P[P_LFO2_PAN] ? clampf(*P[P_LFO2_PAN], 0.0f, 1.0f) : 0.0f;

	const float glide    = P[P_GLIDE] ? clampf(*P[P_GLIDE], 0.0f, 2.0f) : 0.0f;
	const double gl_c    = (glide > 0.001f) ? (1.0 - exp(-1.0 / (glide * self->sr))) : 1.0;

	const float ch_mix   = P[P_CHORUS_MIX] ? clampf(*P[P_CHORUS_MIX] * 0.01f, 0.0f, 1.0f) : 0.0f;
	const double ch_rate = P[P_CHORUS_RATE] ? (double)clampf(*P[P_CHORUS_RATE], 0.1f, 5.0f) : 0.6;
	const float dl_mix   = P[P_DELAY_MIX] ? clampf(*P[P_DELAY_MIX] * 0.01f, 0.0f, 1.0f) : 0.0f;
	const float dl_time  = P[P_DELAY_TIME] ? clampf(*P[P_DELAY_TIME], 0.02f, 1.5f) : 0.35f;
	const float dl_fb    = P[P_DELAY_FB] ? clampf(*P[P_DELAY_FB] * 0.01f, 0.0f, 0.85f) : 0.35f;

	const float bend_rng = P[P_MPE_BEND_RANGE] ? clampf(*P[P_MPE_BEND_RANGE], 1.0f, 96.0f) : 48.0f;
	const float sl_cut   = P[P_MPE_SLIDE_CUTOFF] ? clampf(*P[P_MPE_SLIDE_CUTOFF], -4.0f, 4.0f) : 2.0f;
	const float sl_shp   = P[P_MPE_SLIDE_SHAPE] ? clampf(*P[P_MPE_SLIDE_SHAPE], -1.0f, 1.0f) : 0.3f;
	const float pr_cut   = P[P_MPE_PRESS_CUTOFF] ? clampf(*P[P_MPE_PRESS_CUTOFF], -4.0f, 4.0f) : 1.5f;
	const float pr_vol   = P[P_MPE_PRESS_VOL] ? clampf(*P[P_MPE_PRESS_VOL], 0.0f, 1.0f) : 0.25f;
	const float vel_sens = P[P_VEL_SENS] ? clampf(*P[P_VEL_SENS] * 0.01f, 0.0f, 1.0f) : 0.8f;
	const float out_lin  = P[P_OUT_GAIN] ? powf(10.0f, clampf(*P[P_OUT_GAIN], -36.f, 12.f) * 0.05f) : 0.5f;

	const float svf_k = 1.0f / (0.5f + f_res * 9.5f);
	const LV2_Atom_Event* ev = self->midi_in ? lv2_atom_sequence_begin(&self->midi_in->body) : NULL;
	uint32_t pos = 0;

	while (pos < n_samples) {
		uint32_t next_ev = n_samples;
		while (ev && !lv2_atom_sequence_is_end(&self->midi_in->body, self->midi_in->atom.size, ev)) {
			uint32_t t = (ev->time.frames < 0) ? 0 : (uint32_t)ev->time.frames;
			if (t > pos) {
				next_ev = t < n_samples ? t : n_samples;
				break;
			}
			if (ev->body.type == self->u_midi_event && ev->body.size >= 2) {
				const uint8_t* m = (const uint8_t*)(ev + 1);
				uint8_t st = m[0] & 0xF0;
				int ch = m[0] & 0x0F;
				if (st == 0x90 && ev->body.size >= 3) {
					if (m[2] > 0) trigger_voice(self, ch, m[1], (float)m[2] / 127.0f);
					else          release_voice(self, ch, m[1], 0.5f);
				} else if (st == 0x80 && ev->body.size >= 3) {
					release_voice(self, ch, m[1], (float)m[2] / 127.0f);
				} else if (st == 0xE0 && ev->body.size >= 3) {
					int raw = ((int)m[2] << 7) | (int)m[1];
					self->mpe.bend[ch] = (float)(raw - 8192) / 8192.0f;
				} else if (st == 0xD0 && ev->body.size >= 2) {
					self->mpe.press[ch] = (float)m[1] / 127.0f;
				} else if (st == 0xB0 && ev->body.size >= 3) {
					uint8_t cc = m[1], val = m[2];
					if (cc == 120 || cc == 123) kill_voices(self);
					else if (cc == 74) self->mpe.slide[ch] = (float)val / 127.0f;
					else if (cc == 101) self->mpe.rpn_msb[ch] = val;
					else if (cc == 100) self->mpe.rpn_lsb[ch] = val;
					else if (cc == 6 && self->mpe.rpn_msb[ch] == 0 && self->mpe.rpn_lsb[ch] == 0 && val > 0) {
						self->mpe.rpn_range[ch] = (float)val;
					}
				}
			}
			ev = lv2_atom_sequence_next(ev);
		}

		for (uint32_t f = pos; f < next_ev; ++f) {
			float sum_l = 0.0f, sum_r = 0.0f;

			for (int vi = 0; vi < HXSY_MAX_VOICES; ++vi) {
				SynthVoice* v = &self->voices[vi];
				if (!v->active) continue;

				v->pitch_note += (v->target_note - v->pitch_note) * gl_c;
				float lfo1 = sinf((float)(2.0 * M_PI * v->lfo1_ph));
				float lfo2 = sinf((float)(2.0 * M_PI * v->lfo2_ph));
				v->lfo1_ph += lfo1_inc; if (v->lfo1_ph >= 1.0) v->lfo1_ph -= 1.0;
				v->lfo2_ph += lfo2_inc; if (v->lfo2_ph >= 1.0) v->lfo2_ph -= 1.0;

				float ch_rng = (self->mpe.rpn_range[v->ch] > 0.0f) ? self->mpe.rpn_range[v->ch] : bend_rng;
				double note_f = v->pitch_note
				              + (double)(self->mpe.bend[v->ch] * ch_rng)
				              + (double)(lfo1 * lfo1_pit);
				if (v->ch != 0) note_f += (double)(self->mpe.bend[0] * 2.0f);

				double hz1 = 440.0 * pow(2.0, (note_f - 69.0) / 12.0);
				double hz2 = 440.0 * pow(2.0, (note_f + o2_st - 69.0) / 12.0);
				double dt1 = hz1 / self->sr;
				double dt2 = hz2 / self->sr;
				if (dt1 > 0.45) dt1 = 0.45;
				if (dt2 > 0.45) dt2 = 0.45;

				float slide_bi = (self->mpe.slide[v->ch] - 0.5f) * 2.0f;
				float press    = self->mpe.press[v->ch];
				float eff_sh1  = clampf(o1_pw + lfo2 * lfo2_shp * 0.4f + slide_bi * sl_shp * 0.4f, 0.05f, 0.95f);
				float eff_sh2  = clampf(o2_pw + lfo2 * lfo2_shp * 0.4f + slide_bi * sl_shp * 0.4f, 0.05f, 0.95f);

				float o1l, o1r, o2l, o2r;
				eval_osc(o1_w, &v->ph1, v->ss_ph, dt1, eff_sh1, fm_rat, &o1l, &o1r);
				eval_osc(o2_w, &v->ph2, v->ss_ph, dt2, eff_sh2, fm_rat, &o2l, &o2r);

				float sl = o1l * (1.0f - o_mix) + o2l * o_mix;
				float sr = o1r * (1.0f - o_mix) + o2r * o_mix;

				if (sub_lv > 1e-4f) {
					double dts = 0.5 * dt1;
					float sub = sinf((float)(2.0 * M_PI * v->ph_sub));
					v->ph_sub += dts; if (v->ph_sub >= 1.0) v->ph_sub -= 1.0;
					sl += sub * sub_lv * 0.7f;
					sr += sub * sub_lv * 0.7f;
				}
				if (nse_lv > 1e-4f) {
					self->rng = self->rng * 1664525u + 1013904223u;
					float n = ((float)(self->rng >> 8) * (1.0f / 8388608.0f)) - 1.0f;
					sl += n * nse_lv * 0.4f;
					sr += n * nse_lv * 0.4f;
				}

				/* Mod & Amp ADSR (Lift velocity scales release slightly for 5D MPE) */
				float lift_scale = 1.35f - 0.7f * v->lift_vel;
				float aenv = adsr_tick(&v->amp_env, amp_a, amp_d, amp_s, amp_r * lift_scale, self->sr);
				if (v->amp_env.stage == ENV_IDLE) {
					v->active = 0;
					continue;
				}
				float menv = adsr_tick(&v->mod_env, mod_a, mod_d, mod_s, mod_r * lift_scale, self->sr);

				if (f_drvdb > 0.01f) {
					sl = tanhf(sl * f_drvg) * f_drvi;
					sr = tanhf(sr * f_drvg) * f_drvi;
				}

				if (f_type != FLT_OFF) {
					float key_oct = ((float)v->note - 60.0f) / 12.0f * f_key;
					float mod_oct = menv * f_env + lfo1 * lfo1_cut + slide_bi * sl_cut + press * pr_cut + key_oct;
					float fc = clampf(f_cut * powf(2.0f, mod_oct), 20.0f, (float)(self->sr * 0.45));
					float g = tanf((float)M_PI * fc / (float)self->sr);
					sl = svf_step(sl, g, svf_k, f_type, &v->svf.ic1_l, &v->svf.ic2_l);
					sr = svf_step(sr, g, svf_k, f_type, &v->svf.ic1_r, &v->svf.ic2_r);
					if (f_type == FLT_LP24) {
						sl = svf_step(sl, g, svf_k, FLT_LP12, &v->svf.ic1_l2, &v->svf.ic2_l2);
						sr = svf_step(sr, g, svf_k, FLT_LP12, &v->svf.ic1_r2, &v->svf.ic2_r2);
					}
				}

				float vel_g = (1.0f - vel_sens) + vel_sens * v->vel;
				float pr_g  = 1.0f + press * pr_vol;
				float vg    = aenv * vel_g * pr_g * 0.35f;

				float pan = clampf(0.5f + 0.5f * lfo2 * lfo2_pan, 0.0f, 1.0f);
				float pl  = cosf(pan * (float)(M_PI * 0.5)) * 1.41421356f;
				float pr  = sinf(pan * (float)(M_PI * 0.5)) * 1.41421356f;

				sum_l += sl * vg * pl;
				sum_r += sr * vg * pr;
			}

			/* Master Stereo Chorus */
			if (ch_mix > 0.0005f) {
				self->chorus_l[self->chorus_wr] = sum_l;
				self->chorus_r[self->chorus_wr] = sum_r;
				float s1 = sinf((float)(2.0 * M_PI * self->chorus_ph));
				float s2 = cosf((float)(2.0 * M_PI * self->chorus_ph));
				self->chorus_ph += ch_rate / self->sr;
				if (self->chorus_ph >= 1.0) self->chorus_ph -= 1.0;

				float dl = (7.5f + 3.5f * s1) * 0.001f * (float)self->sr;
				float dr = (7.5f + 3.5f * s2) * 0.001f * (float)self->sr;
				uint32_t i0l = (self->chorus_wr - (uint32_t)dl) & HXSY_CHORUS_MSK;
				uint32_t i1l = (i0l - 1) & HXSY_CHORUS_MSK;
				float fl = dl - floorf(dl);
				float cl = self->chorus_l[i0l] + fl * (self->chorus_l[i1l] - self->chorus_l[i0l]);
				uint32_t i0r = (self->chorus_wr - (uint32_t)dr) & HXSY_CHORUS_MSK;
				uint32_t i1r = (i0r - 1) & HXSY_CHORUS_MSK;
				float fr = dr - floorf(dr);
				float cr = self->chorus_r[i0r] + fr * (self->chorus_r[i1r] - self->chorus_r[i0r]);
				self->chorus_wr = (self->chorus_wr + 1) & HXSY_CHORUS_MSK;
				sum_l = sum_l * (1.0f - ch_mix) + cl * ch_mix;
				sum_r = sum_r * (1.0f - ch_mix) + cr * ch_mix;
			}

			/* Master Stereo Delay */
			if (dl_mix > 0.0005f) {
				uint32_t dsl = (uint32_t)(dl_time * (float)self->sr);
				uint32_t dsr = (uint32_t)(dl_time * 1.17f * (float)self->sr);
				if (dsl >= HXSY_DELAY_SZ - 2) dsl = HXSY_DELAY_SZ - 2;
				if (dsr >= HXSY_DELAY_SZ - 2) dsr = HXSY_DELAY_SZ - 2;
				float dtl = self->delay_l[(self->delay_wr - dsl) & HXSY_DELAY_MSK];
				float dtr = self->delay_r[(self->delay_wr - dsr) & HXSY_DELAY_MSK];
				self->delay_damp_l = sanitizef(self->delay_damp_l + 0.45f * (dtl - self->delay_damp_l));
				self->delay_damp_r = sanitizef(self->delay_damp_r + 0.45f * (dtr - self->delay_damp_r));
				self->delay_l[self->delay_wr] = sanitizef(sum_l + (0.7f * self->delay_damp_l + 0.3f * self->delay_damp_r) * dl_fb);
				self->delay_r[self->delay_wr] = sanitizef(sum_r + (0.7f * self->delay_damp_r + 0.3f * self->delay_damp_l) * dl_fb);
				self->delay_wr = (self->delay_wr + 1) & HXSY_DELAY_MSK;
				sum_l += self->delay_damp_l * dl_mix;
				sum_r += self->delay_damp_r * dl_mix;
			}

			out_l[f] = sanitizef(sum_l * out_lin);
			out_r[f] = sanitizef(sum_r * out_lin);
		}
		pos = next_ev;
	}
}

static void cleanup(LV2_Handle instance)
{
	HxSynth* self = (HxSynth*)instance;
	if (!self) return;
	free(self->chorus_l);
	free(self->chorus_r);
	free(self->delay_l);
	free(self->delay_r);
	free(self);
}

static const void* extension_data(const char* uri)
{
	(void)uri;
	return NULL;
}

static const LV2_Descriptor descriptor = {
	HXSY_URI,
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
