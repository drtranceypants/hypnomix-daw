/*
 * HypnoMix Simpler: fast single-sample LV2 instrument (Classic, One-Shot, Slice).
 * Plain C99, zero allocations and zero file I/O in run().
 *
 * Copyright (C) 2026 HypnoMix Contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#ifdef HAVE_LV2_1_18_6
#include <lv2/atom/atom.h>
#include <lv2/atom/forge.h>
#include <lv2/atom/util.h>
#include <lv2/core/lv2.h>
#include <lv2/midi/midi.h>
#include <lv2/patch/patch.h>
#include <lv2/state/state.h>
#include <lv2/urid/urid.h>
#include <lv2/worker/worker.h>
#else
#include <lv2/lv2plug.in/ns/ext/atom/atom.h>
#include <lv2/lv2plug.in/ns/ext/atom/forge.h>
#include <lv2/lv2plug.in/ns/ext/atom/util.h>
#include <lv2/lv2plug.in/ns/ext/midi/midi.h>
#include <lv2/lv2plug.in/ns/ext/patch/patch.h>
#include <lv2/lv2plug.in/ns/ext/state/state.h>
#include <lv2/lv2plug.in/ns/ext/urid/urid.h>
#include <lv2/lv2plug.in/ns/ext/worker/worker.h>
#include <lv2/lv2plug.in/ns/lv2core/lv2.h>
#endif

#include "hx_sampler_core.h"

#define HX_SIMPLER_URI        "urn:hypnomix:simpler"
#define HX_SIMPLER_SAMPLE_URI "urn:hypnomix:simpler:sample"
#define HX_SIMPLER_SLICES_URI "urn:hypnomix:simpler:slices"
#define HX_SIMPLER_MAX_SLICES 64

enum {
	SIMP_MODE_CLASSIC  = 0,
	SIMP_MODE_ONE_SHOT = 1,
	SIMP_MODE_SLICE    = 2
};

enum {
	PORT_CONTROL = 0,
	PORT_NOTIFY,
	PORT_OUT_L,
	PORT_OUT_R,
	PORT_MODE,          /* 0=Classic, 1=One-Shot, 2=Slice */
	PORT_ROOT_NOTE,     /* 0..127, default 60 */
	PORT_START,         /* 0..1 */
	PORT_END,           /* 0..1 */
	PORT_LOOP,          /* 0/1 */
	PORT_ATTACK,        /* 0..10 s */
	PORT_DECAY,         /* 0..10 s */
	PORT_SUSTAIN,       /* 0..1 */
	PORT_RELEASE,       /* 0..10 s */
	PORT_FILTER_TYPE,   /* 0..5 */
	PORT_FILTER_CUTOFF, /* 20..20000 Hz */
	PORT_FILTER_RES,    /* 0..0.96 */
	PORT_GLIDE,         /* 0..2 s */
	PORT_VOICES,        /* 1..16 */
	PORT_SLICE_COUNT,   /* 2..64 */
	PORT_SLICE_BASE,    /* 0..127, default 36 (C1) */
	PORT_GAIN,          /* -60..+24 dB */
	PORT_MPE_BEND_RANGE,/* 1..96 st, default 48 */
	/* v0.6.0 appended backward-compatible ports (22..33) */
	PORT_TRANSPOSE,     /* -48..+48 st */
	PORT_DETUNE,        /* -50..+50 cents */
	PORT_VEL_VOL,       /* 0..100 % */
	PORT_FILTER_DRIVE,  /* 0..24 dB */
	PORT_LFO_RATE,      /* 0.05..30 Hz */
	PORT_LFO_DEPTH,     /* 0..1 */
	PORT_LFO_TARGET,    /* 0=Pitch, 1=Filter, 2=Volume, 3=Pan */
	PORT_PITCH_ENV_AMT, /* -48..+48 st */
	PORT_PITCH_ENV_DECAY,/* 0.005..5.0 s */
	PORT_ONESHOT_FADE_IN,/* 0..5.0 s */
	PORT_ONESHOT_FADE_OUT,/* 0..5.0 s */
	PORT_SNAP,          /* 0/1 zero-cross snap */
	PORT_COUNT
};

enum {
	SIMP_LFO_PITCH  = 0,
	SIMP_LFO_FILTER = 1,
	SIMP_LFO_VOL    = 2,
	SIMP_LFO_PAN    = 3
};

enum {
	CMD_LOAD = 1,
	CMD_FREE = 2
};

typedef struct {
	int          type;
	char         path[HX_CORE_MAX_PATH];
	HxSampleBuf* buf;
} SimplerWorkMsg;

typedef struct {
	int      active;
	int      released;
	int      note;
	int      ch;
	float    vel;
	double   pos;
	double   slice_start;
	double   slice_end;
	double   pitch_st;
	double   target_pitch_st;
	HxAdsr   amp_env;
	HxSvf    svf;
	HxLfo    lfo;
	float    pitch_env_val;
	uint64_t age;
} SimplerVoice;

typedef struct {
	const LV2_Atom_Sequence* control;
	LV2_Atom_Sequence*       notify;
	float*                   out_l;
	float*                   out_r;
	const float*             p_mode;
	const float*             p_root_note;
	const float*             p_start;
	const float*             p_end;
	const float*             p_loop;
	const float*             p_attack;
	const float*             p_decay;
	const float*             p_sustain;
	const float*             p_release;
	const float*             p_filter_type;
	const float*             p_filter_cutoff;
	const float*             p_filter_res;
	const float*             p_glide;
	const float*             p_voices;
	const float*             p_slice_count;
	const float*             p_slice_base;
	const float*             p_gain;
	const float*             p_mpe_bend_range;
	const float*             p_transpose;
	const float*             p_detune;
	const float*             p_vel_vol;
	const float*             p_filter_drive;
	const float*             p_lfo_rate;
	const float*             p_lfo_depth;
	const float*             p_lfo_target;
	const float*             p_pitch_env_amt;
	const float*             p_pitch_env_decay;
	const float*             p_oneshot_fade_in;
	const float*             p_oneshot_fade_out;
	const float*             p_snap;

	LV2_URID_Map*        map;
	LV2_Worker_Schedule* schedule;
	LV2_Atom_Forge       forge;

	LV2_URID u_midi_event;
	LV2_URID u_patch_set;
	LV2_URID u_patch_get;
	LV2_URID u_patch_property;
	LV2_URID u_patch_value;
	LV2_URID u_atom_path;
	LV2_URID u_atom_string;
	LV2_URID u_atom_urid;
	LV2_URID u_sample;
	LV2_URID u_slices;

	double       sr;
	HxSampleBuf* sample;
	char         pending_path[HX_CORE_MAX_PATH];
	char         loaded_path[HX_CORE_MAX_PATH]; /* the file now playing, sent back on notify */
	int          inform;                        /* send loaded_path on the next run (load done, or patch:Get) */
	char         slices_str[HX_CORE_MAX_PATH];
	float        custom_slices[HX_SIMPLER_MAX_SLICES];
	int          custom_slice_count;

	SimplerVoice voices[HX_CORE_MAX_VOICES];
	HxMpeState   mpe;
	double       last_pitch_st;
	int          has_last_pitch;
	uint64_t     age_counter;
} HxSimpler;

static void parse_slices(HxSimpler* self, const char* str)
{
	self->custom_slice_count = 0;
	if (!str || !str[0]) return;
	const char* p = str;
	while (*p && self->custom_slice_count < HX_SIMPLER_MAX_SLICES) {
		char* endp = NULL;
		float v = strtof(p, &endp);
		if (endp == p) {
			++p;
			continue;
		}
		self->custom_slices[self->custom_slice_count++] = hx_clampf(v, 0.0f, 1.0f);
		p = endp;
		while (*p == ',' || *p == ' ' || *p == ';') ++p;
	}
}

static double snap_to_zero_crossing(const HxSampleBuf* s, double pos)
{
	if (!s || s->frames < 4) return pos;
	int64_t center = (int64_t)llround(pos);
	if (center < 1) center = 1;
	if (center >= (int64_t)s->frames - 1) center = (int64_t)s->frames - 2;
	int64_t best = center;
	float best_abs = fabsf(s->l[center]);
	for (int64_t d = 0; d <= 256; ++d) {
		for (int dir = -1; dir <= 1; dir += 2) {
			if (d == 0 && dir == 1) continue;
			int64_t idx = center + dir * d;
			if (idx < 1 || idx >= (int64_t)s->frames - 1) continue;
			float a = s->l[idx - 1];
			float b = s->l[idx];
			if ((a <= 0.0f && b >= 0.0f) || (a >= 0.0f && b <= 0.0f)) {
				return (double)idx;
			}
			float ab = fabsf(b);
			if (ab < best_abs) {
				best_abs = ab;
				best = idx;
			}
		}
	}
	return (double)best;
}

static void kill_all_voices(HxSimpler* self)
{
	for (int i = 0; i < HX_CORE_MAX_VOICES; ++i) {
		self->voices[i].active = 0;
	}
}

static void trigger_note(HxSimpler* self, int ch, int note, float vel)
{
	if (!self->sample || self->sample->frames == 0) return;

	int mode = self->p_mode ? (int)lrintf(*self->p_mode) : SIMP_MODE_CLASSIC;
	int max_v = self->p_voices ? (int)lrintf(*self->p_voices) : 8;
	if (max_v < 1) max_v = 1;
	if (max_v > HX_CORE_MAX_VOICES) max_v = HX_CORE_MAX_VOICES;

	float root = self->p_root_note ? *self->p_root_note : 60.0f;
	float start_f = self->p_start ? hx_clampf(*self->p_start, 0.0f, 1.0f) : 0.0f;
	float end_f = self->p_end ? hx_clampf(*self->p_end, 0.0f, 1.0f) : 1.0f;
	if (end_f <= start_f) end_f = 1.0f;

	double region_start = (double)start_f * (double)(self->sample->frames - 1);
	double region_end = (double)end_f * (double)self->sample->frames;
	if (region_end <= region_start + 1.0) region_end = (double)self->sample->frames;

	double s_start = region_start;
	double s_end = region_end;
	double target_st = (double)note - (double)root;

	if (mode == SIMP_MODE_SLICE) {
		int base = self->p_slice_base ? (int)lrintf(*self->p_slice_base) : 36;
		int idx = note - base;
		if (idx < 0) return;
		if (self->custom_slice_count >= 2) {
			if (idx >= self->custom_slice_count) return;
			float a = self->custom_slices[idx];
			float b = (idx + 1 < self->custom_slice_count) ? self->custom_slices[idx + 1] : end_f;
			s_start = (double)a * (double)(self->sample->frames - 1);
			s_end = (double)b * (double)self->sample->frames;
		} else {
			int sc = self->p_slice_count ? (int)lrintf(*self->p_slice_count) : 8;
			if (sc < 2) sc = 2;
			if (sc > HX_SIMPLER_MAX_SLICES) sc = HX_SIMPLER_MAX_SLICES;
			if (idx >= sc) return;
			double span = (region_end - region_start) / (double)sc;
			s_start = region_start + span * (double)idx;
			s_end = region_start + span * (double)(idx + 1);
		}
		target_st = 0.0; /* slices play at original pitch */
	}

	if (self->p_snap && (*self->p_snap >= 0.5f)) {
		s_start = snap_to_zero_crossing(self->sample, s_start);
		s_end   = snap_to_zero_crossing(self->sample, s_end);
		if (s_end <= s_start + 2.0) {
			s_end = region_end;
		}
	}

	int slot = -1;
	uint64_t oldest = UINT64_MAX;
	for (int i = 0; i < max_v; ++i) {
		if (!self->voices[i].active) {
			slot = i;
			break;
		}
		if (self->voices[i].age < oldest) {
			oldest = self->voices[i].age;
			slot = i;
		}
	}
	if (slot < 0) slot = 0;

	SimplerVoice* v = &self->voices[slot];
	memset(v, 0, sizeof(*v));
	v->active = 1;
	v->released = 0;
	v->note = note;
	v->ch = ch;
	v->vel = vel;
	v->pos = s_start;
	v->slice_start = s_start;
	v->slice_end = s_end;
	v->target_pitch_st = target_st;
	float glide = self->p_glide ? hx_clampf(*self->p_glide, 0.0f, 2.0f) : 0.0f;
	v->pitch_st = (glide > 0.001f && self->has_last_pitch) ? self->last_pitch_st : target_st;
	self->last_pitch_st = target_st;
	self->has_last_pitch = 1;

	float atk = self->p_attack ? hx_clampf(*self->p_attack, 0.0f, 10.0f) : 0.0f;
	hx_adsr_trigger(&v->amp_env, atk);
	hx_svf_reset(&v->svf);
	v->lfo.phase = 0.0;
	v->pitch_env_val = 1.0f;
	v->age = ++self->age_counter;
}

static void release_note(HxSimpler* self, int ch, int note)
{
	int mode = self->p_mode ? (int)lrintf(*self->p_mode) : SIMP_MODE_CLASSIC;
	if (mode == SIMP_MODE_ONE_SHOT) return;
	for (int i = 0; i < HX_CORE_MAX_VOICES; ++i) {
		SimplerVoice* v = &self->voices[i];
		if (v->active && !v->released && v->note == note && v->ch == ch) {
			v->released = 1;
			hx_adsr_release(&v->amp_env);
		}
	}
}

static LV2_Handle instantiate(const LV2_Descriptor* desc, double rate,
                              const char* bundle_path, const LV2_Feature* const* features)
{
	(void)desc;
	(void)bundle_path;
	HxSimpler* self = (HxSimpler*)calloc(1, sizeof(HxSimpler));
	if (!self) return NULL;
	self->sr = rate > 0.0 ? rate : 48000.0;
	hx_mpe_reset(&self->mpe);

	for (int i = 0; features && features[i]; ++i) {
		if (!strcmp(features[i]->URI, LV2_URID__map)) {
			self->map = (LV2_URID_Map*)features[i]->data;
		} else if (!strcmp(features[i]->URI, LV2_WORKER__schedule)) {
			self->schedule = (LV2_Worker_Schedule*)features[i]->data;
		}
	}
	if (!self->map) {
		free(self);
		return NULL;
	}

	self->u_midi_event     = self->map->map(self->map->handle, LV2_MIDI__MidiEvent);
	self->u_patch_set      = self->map->map(self->map->handle, LV2_PATCH__Set);
	self->u_patch_get      = self->map->map(self->map->handle, LV2_PATCH__Get);
	self->u_patch_property = self->map->map(self->map->handle, LV2_PATCH__property);
	self->u_patch_value    = self->map->map(self->map->handle, LV2_PATCH__value);
	self->u_atom_path      = self->map->map(self->map->handle, LV2_ATOM__Path);
	self->u_atom_string    = self->map->map(self->map->handle, LV2_ATOM__String);
	self->u_atom_urid      = self->map->map(self->map->handle, LV2_ATOM__URID);
	self->u_sample         = self->map->map(self->map->handle, HX_SIMPLER_SAMPLE_URI);
	self->u_slices         = self->map->map(self->map->handle, HX_SIMPLER_SLICES_URI);
	lv2_atom_forge_init(&self->forge, self->map);
	return (LV2_Handle)self;
}

static void connect_port(LV2_Handle instance, uint32_t port, void* data)
{
	HxSimpler* self = (HxSimpler*)instance;
	switch (port) {
	case PORT_CONTROL:        self->control          = (const LV2_Atom_Sequence*)data; break;
	case PORT_NOTIFY:         self->notify           = (LV2_Atom_Sequence*)data; break;
	case PORT_OUT_L:          self->out_l            = (float*)data; break;
	case PORT_OUT_R:          self->out_r            = (float*)data; break;
	case PORT_MODE:           self->p_mode           = (const float*)data; break;
	case PORT_ROOT_NOTE:      self->p_root_note      = (const float*)data; break;
	case PORT_START:          self->p_start          = (const float*)data; break;
	case PORT_END:            self->p_end            = (const float*)data; break;
	case PORT_LOOP:           self->p_loop           = (const float*)data; break;
	case PORT_ATTACK:         self->p_attack         = (const float*)data; break;
	case PORT_DECAY:          self->p_decay          = (const float*)data; break;
	case PORT_SUSTAIN:        self->p_sustain        = (const float*)data; break;
	case PORT_RELEASE:        self->p_release        = (const float*)data; break;
	case PORT_FILTER_TYPE:    self->p_filter_type    = (const float*)data; break;
	case PORT_FILTER_CUTOFF:  self->p_filter_cutoff  = (const float*)data; break;
	case PORT_FILTER_RES:     self->p_filter_res     = (const float*)data; break;
	case PORT_GLIDE:          self->p_glide          = (const float*)data; break;
	case PORT_VOICES:         self->p_voices         = (const float*)data; break;
	case PORT_SLICE_COUNT:    self->p_slice_count    = (const float*)data; break;
	case PORT_SLICE_BASE:     self->p_slice_base     = (const float*)data; break;
	case PORT_GAIN:           self->p_gain             = (const float*)data; break;
	case PORT_MPE_BEND_RANGE: self->p_mpe_bend_range   = (const float*)data; break;
	case PORT_TRANSPOSE:      self->p_transpose        = (const float*)data; break;
	case PORT_DETUNE:         self->p_detune           = (const float*)data; break;
	case PORT_VEL_VOL:        self->p_vel_vol          = (const float*)data; break;
	case PORT_FILTER_DRIVE:   self->p_filter_drive     = (const float*)data; break;
	case PORT_LFO_RATE:       self->p_lfo_rate         = (const float*)data; break;
	case PORT_LFO_DEPTH:      self->p_lfo_depth        = (const float*)data; break;
	case PORT_LFO_TARGET:     self->p_lfo_target       = (const float*)data; break;
	case PORT_PITCH_ENV_AMT:  self->p_pitch_env_amt    = (const float*)data; break;
	case PORT_PITCH_ENV_DECAY:self->p_pitch_env_decay  = (const float*)data; break;
	case PORT_ONESHOT_FADE_IN:self->p_oneshot_fade_in  = (const float*)data; break;
	case PORT_ONESHOT_FADE_OUT:self->p_oneshot_fade_out= (const float*)data; break;
	case PORT_SNAP:           self->p_snap             = (const float*)data; break;
	default: break;
	}
}

static void activate(LV2_Handle instance)
{
	HxSimpler* self = (HxSimpler*)instance;
	kill_all_voices(self);
	hx_mpe_reset(&self->mpe);
	self->has_last_pitch = 0;
}

static void handle_patch_set(HxSimpler* self, const LV2_Atom_Object* obj)
{
	const LV2_Atom* prop = NULL;
	const LV2_Atom* val  = NULL;
	lv2_atom_object_get(obj, self->u_patch_property, &prop, self->u_patch_value, &val, 0);
	if (!prop || prop->type != self->u_atom_urid || !val) return;
	LV2_URID p = ((const LV2_Atom_URID*)prop)->body;
	if (p == self->u_sample && (val->type == self->u_atom_path || val->type == self->u_atom_string)) {
		const char* path = (const char*)LV2_ATOM_BODY_CONST(val);
		if (path && path[0]) {
			strncpy(self->pending_path, path, HX_CORE_MAX_PATH - 1);
			self->pending_path[HX_CORE_MAX_PATH - 1] = '\0';
			if (self->schedule) {
				SimplerWorkMsg msg;
				memset(&msg, 0, sizeof(msg));
				msg.type = CMD_LOAD;
				strncpy(msg.path, path, HX_CORE_MAX_PATH - 1);
				self->schedule->schedule_work(self->schedule->handle, sizeof(msg), &msg);
			}
		}
	} else if (p == self->u_slices && val->type == self->u_atom_string) {
		const char* s = (const char*)LV2_ATOM_BODY_CONST(val);
		if (s) {
			strncpy(self->slices_str, s, HX_CORE_MAX_PATH - 1);
			self->slices_str[HX_CORE_MAX_PATH - 1] = '\0';
			parse_slices(self, self->slices_str);
		}
	}
}

static void run(LV2_Handle instance, uint32_t nframes)
{
	HxSimpler* self = (HxSimpler*)instance;
	if (!self->out_l || !self->out_r) return;
	memset(self->out_l, 0, nframes * sizeof(float));
	memset(self->out_r, 0, nframes * sizeof(float));

	LV2_Atom_Forge_Frame notify_frame;
	int                  has_notify = 0;
	if (self->notify) {
		uint32_t cap = self->notify->atom.size;
		lv2_atom_forge_set_buffer(&self->forge, (uint8_t*)self->notify, cap);
		has_notify = lv2_atom_forge_sequence_head(&self->forge, &notify_frame, 0) != 0;
	}

	int mode       = self->p_mode ? (int)lrintf(*self->p_mode) : SIMP_MODE_CLASSIC;
	int loop_on    = (mode == SIMP_MODE_CLASSIC) && self->p_loop && (*self->p_loop >= 0.5f);
	float atk      = self->p_attack ? hx_clampf(*self->p_attack, 0.0f, 10.0f) : 0.0f;
	float dec      = self->p_decay ? hx_clampf(*self->p_decay, 0.0f, 10.0f) : 0.0f;
	float sus      = self->p_sustain ? hx_clampf(*self->p_sustain, 0.0f, 1.0f) : 1.0f;
	float rel      = self->p_release ? hx_clampf(*self->p_release, 0.0f, 10.0f) : 0.05f;
	int flt_type   = self->p_filter_type ? (int)lrintf(*self->p_filter_type) : HX_FLT_OFF;
	float flt_cut  = self->p_filter_cutoff ? *self->p_filter_cutoff : 18000.0f;
	float flt_res  = self->p_filter_res ? *self->p_filter_res : 0.0f;
	float glide    = self->p_glide ? hx_clampf(*self->p_glide, 0.0f, 2.0f) : 0.0f;
	float gain_lin = self->p_gain ? hx_db_to_lin(*self->p_gain) : 1.0f;
	float bend_rng = self->p_mpe_bend_range ? hx_clampf(*self->p_mpe_bend_range, 1.0f, 96.0f) : 48.0f;

	double transpose_st = self->p_transpose ? (double)hx_clampf(*self->p_transpose, -48.0f, 48.0f) : 0.0;
	double detune_st    = self->p_detune ? (double)hx_clampf(*self->p_detune, -50.0f, 50.0f) * 0.01 : 0.0;
	float vel_vol       = self->p_vel_vol ? hx_clampf(*self->p_vel_vol, 0.0f, 100.0f) * 0.01f : 1.0f;
	float flt_drive_db  = self->p_filter_drive ? hx_clampf(*self->p_filter_drive, 0.0f, 24.0f) : 0.0f;
	float flt_drive_g   = (flt_drive_db > 0.01f) ? hx_db_to_lin(flt_drive_db) : 1.0f;
	float flt_drive_inv = (flt_drive_db > 0.01f) ? (1.0f / tanhf(flt_drive_g)) : 1.0f;
	float lfo_rate      = self->p_lfo_rate ? hx_clampf(*self->p_lfo_rate, 0.05f, 30.0f) : 2.0f;
	float lfo_depth     = self->p_lfo_depth ? hx_clampf(*self->p_lfo_depth, 0.0f, 1.0f) : 0.0f;
	int lfo_target      = self->p_lfo_target ? (int)lrintf(hx_clampf(*self->p_lfo_target, 0.0f, 3.0f)) : SIMP_LFO_PITCH;
	float penv_amt      = self->p_pitch_env_amt ? hx_clampf(*self->p_pitch_env_amt, -48.0f, 48.0f) : 0.0f;
	float penv_dec      = self->p_pitch_env_decay ? hx_clampf(*self->p_pitch_env_decay, 0.005f, 5.0f) : 0.15f;
	float penv_coeff    = expf(-1.0f / (penv_dec * (float)self->sr));
	double os_fade_in   = self->p_oneshot_fade_in ? (double)hx_clampf(*self->p_oneshot_fade_in, 0.0f, 5.0f) * self->sr : 0.0;
	double os_fade_out  = self->p_oneshot_fade_out ? (double)hx_clampf(*self->p_oneshot_fade_out, 0.0f, 5.0f) * self->sr : 0.0;

	double glide_coeff = (glide > 0.001f) ? (1.0 - exp(-1.0 / (glide * self->sr))) : 1.0;

	const LV2_Atom_Event* ev = self->control ? lv2_atom_sequence_begin(&self->control->body) : NULL;
	uint32_t pos = 0;

	while (pos < nframes) {
		uint32_t next_ev = nframes;
		while (ev && !lv2_atom_sequence_is_end(&self->control->body, self->control->atom.size, ev)) {
			uint32_t t = (ev->time.frames < 0) ? 0 : (uint32_t)ev->time.frames;
			if (t > pos) {
				next_ev = t < nframes ? t : nframes;
				break;
			}
			if (ev->body.type == self->u_midi_event && ev->body.size >= 2) {
				const uint8_t* m = (const uint8_t*)(ev + 1);
				uint8_t st = m[0] & 0xF0;
				int ch = m[0] & 0x0F;
				if (st == 0x90 && ev->body.size >= 3) {
					if (m[2] > 0) trigger_note(self, ch, m[1], (float)m[2] / 127.0f);
					else          release_note(self, ch, m[1]);
				} else if (st == 0x80 && ev->body.size >= 3) {
					release_note(self, ch, m[1]);
				} else if (st == 0xB0 && ev->body.size >= 3) {
					if (m[1] == 120 || m[1] == 123) kill_all_voices(self);
					else hx_mpe_handle_cc(&self->mpe, ch, m[1], m[2]);
				} else if (st == 0xE0 && ev->body.size >= 3) {
					hx_mpe_handle_bend(&self->mpe, ch, m[1], m[2]);
				} else if (st == 0xD0 && ev->body.size >= 2) {
					hx_mpe_handle_pressure(&self->mpe, ch, m[1]);
				}
			} else if (lv2_atom_forge_is_object_type(&self->forge, ev->body.type)) {
				const LV2_Atom_Object* obj = (const LV2_Atom_Object*)&ev->body;
				if (obj->body.otype == self->u_patch_set) {
					handle_patch_set(self, obj);
				} else if (obj->body.otype == self->u_patch_get) {
					self->inform = 1;
				}
			}
			ev = lv2_atom_sequence_next(ev);
		}

		HxSampleBuf* s = self->sample;
		for (uint32_t f = pos; f < next_ev; ++f) {
			if (!s || s->frames == 0) continue;
			float sum_l = 0.0f, sum_r = 0.0f;

			for (int vi = 0; vi < HX_CORE_MAX_VOICES; ++vi) {
				SimplerVoice* v = &self->voices[vi];
				if (!v->active) continue;

				v->pitch_st += (v->target_pitch_st - v->pitch_st) * glide_coeff;
				float lfo_val = (lfo_depth > 1e-5f) ? hx_lfo_tick(&v->lfo, lfo_rate, HX_LFO_SINE, self->sr) : 0.0f;
				double penv_st = 0.0;
				if (fabsf(penv_amt) > 1e-4f && v->pitch_env_val > 1e-5f) {
					penv_st = (double)(penv_amt * v->pitch_env_val);
					v->pitch_env_val *= penv_coeff;
					if (v->pitch_env_val < 1e-6f) v->pitch_env_val = 0.0f;
				}
				float ch_rng = self->mpe.rpn_bend_range[v->ch] > 0.0f ? self->mpe.rpn_bend_range[v->ch] : bend_rng;
				double total_st = v->pitch_st + transpose_st + detune_st + penv_st
				                  + (double)(self->mpe.bend_norm[v->ch] * ch_rng);
				if (lfo_depth > 1e-5f && lfo_target == SIMP_LFO_PITCH) {
					total_st += (double)(lfo_val * lfo_depth * 2.0f);
				}
				if (v->ch != 0) total_st += (double)(self->mpe.bend_norm[0] * 2.0f);
				double step = (s->sr / self->sr) * pow(2.0, total_st / 12.0);

				double s_start = v->slice_start;
				double s_end   = v->slice_end;
				double s_len   = s_end - s_start;

				double xf_len = (double)HX_CORE_LOOP_XFADE;
				if (xf_len > s_len * 0.25) xf_len = s_len * 0.25;
				if (v->pos >= s_end) {
					if (loop_on && !v->released && s_len > 2.0) {
						double body = s_len - xf_len;
						if (body < 1.0) body = s_len;
						v->pos = s_start + xf_len + fmod(v->pos - s_end, body);
					} else {
						v->active = 0;
						continue;
					}
				}

				float sl = hx_cubic_read(s->l, s->frames, v->pos);
				float sr_val = hx_cubic_read(s->r, s->frames, v->pos);

				if (loop_on && !v->released && s_len > 4.0 && xf_len > 0.5) {
					double dist = s_end - v->pos;
					if (dist < xf_len) {
						float a = (float)((xf_len - dist) / xf_len);
						double wrap_pos = s_start + (xf_len - dist);
						float wl = hx_cubic_read(s->l, s->frames, wrap_pos);
						float wr = hx_cubic_read(s->r, s->frames, wrap_pos);
						sl = sl * (1.0f - a) + wl * a;
						sr_val = sr_val * (1.0f - a) + wr * a;
					}
				}

				float env = hx_adsr_tick(&v->amp_env, atk, dec, sus, rel, self->sr);
				if (v->amp_env.stage == HX_ENV_IDLE) {
					v->active = 0;
					continue;
				}

				if (mode == SIMP_MODE_ONE_SHOT) {
					if (os_fade_in > 1.0) {
						double rel_in = v->pos - s_start;
						if (rel_in < os_fade_in) {
							float fi = (float)(rel_in / os_fade_in);
							if (fi < 0.0f) fi = 0.0f;
							env *= fi;
						}
					}
					if (os_fade_out > 1.0) {
						double rem_out = s_end - v->pos;
						if (rem_out < os_fade_out) {
							float fo = (float)(rem_out / os_fade_out);
							if (fo < 0.0f) fo = 0.0f;
							env *= fo;
						}
					}
				}

				if (flt_drive_db > 0.01f) {
					sl     = tanhf(sl * flt_drive_g) * flt_drive_inv;
					sr_val = tanhf(sr_val * flt_drive_g) * flt_drive_inv;
				}

				float eff_cut = flt_cut;
				if (lfo_depth > 1e-5f && lfo_target == SIMP_LFO_FILTER) {
					eff_cut = hx_clampf(flt_cut * powf(2.0f, lfo_val * lfo_depth * 3.0f), 20.0f, 20000.0f);
				}
				hx_svf_process(&v->svf, flt_type, eff_cut, flt_res, self->sr, &sl, &sr_val);

				float vel_g = (vel_vol >= 0.9999f) ? v->vel : ((1.0f - vel_vol) + vel_vol * v->vel);
				float g = env * vel_g * gain_lin;
				if (lfo_depth > 1e-5f && lfo_target == SIMP_LFO_VOL) {
					g *= hx_clampf(1.0f - 0.5f * lfo_depth * (1.0f - lfo_val), 0.0f, 1.5f);
				}
				float pan_l = 1.0f, pan_r = 1.0f;
				if (lfo_depth > 1e-5f && lfo_target == SIMP_LFO_PAN) {
					float p = 0.5f * (lfo_val * lfo_depth + 1.0f);
					pan_l = cosf(p * (float)(M_PI * 0.5)) * 1.41421356f;
					pan_r = sinf(p * (float)(M_PI * 0.5)) * 1.41421356f;
				}
				sum_l += sl * g * pan_l;
				sum_r += sr_val * g * pan_r;
				v->pos += step;
			}

			self->out_l[f] = sum_l;
			self->out_r[f] = sum_r;
		}
		pos = next_ev;
	}

	if (has_notify) {
		/* tell the host which file plays (plugin_set_file waits for this; a patch:Get asks for it) */
		if (self->inform && self->loaded_path[0]) {
			LV2_Atom_Forge_Frame obj_frame;
			lv2_atom_forge_frame_time(&self->forge, 0);
			lv2_atom_forge_object(&self->forge, &obj_frame, 0, self->u_patch_set);
			lv2_atom_forge_key(&self->forge, self->u_patch_property);
			lv2_atom_forge_urid(&self->forge, self->u_sample);
			lv2_atom_forge_key(&self->forge, self->u_patch_value);
			lv2_atom_forge_path(&self->forge, self->loaded_path, (uint32_t)strlen(self->loaded_path));
			lv2_atom_forge_pop(&self->forge, &obj_frame);
			self->inform = 0;
		}
		lv2_atom_forge_pop(&self->forge, &notify_frame);
	}
}

static LV2_Worker_Status work(LV2_Handle instance, LV2_Worker_Respond_Function respond,
                              LV2_Worker_Respond_Handle handle, uint32_t size, const void* data)
{
	(void)instance;
	if (size != sizeof(SimplerWorkMsg)) return LV2_WORKER_ERR_UNKNOWN;
	const SimplerWorkMsg* msg = (const SimplerWorkMsg*)data;
	if (msg->type == CMD_LOAD) {
		SimplerWorkMsg resp;
		memset(&resp, 0, sizeof(resp));
		resp.type = CMD_LOAD;
		strncpy(resp.path, msg->path, HX_CORE_MAX_PATH - 1);
		resp.buf = hx_sample_load(msg->path);
		respond(handle, sizeof(resp), &resp);
	} else if (msg->type == CMD_FREE) {
		hx_sample_free(msg->buf);
	}
	return LV2_WORKER_SUCCESS;
}

static LV2_Worker_Status work_response(LV2_Handle instance, uint32_t size, const void* data)
{
	HxSimpler* self = (HxSimpler*)instance;
	if (size != sizeof(SimplerWorkMsg)) return LV2_WORKER_ERR_UNKNOWN;
	const SimplerWorkMsg* resp = (const SimplerWorkMsg*)data;
	if (resp->type == CMD_LOAD && resp->buf) {
		HxSampleBuf* old = self->sample;
		kill_all_voices(self);
		self->sample = resp->buf;
		strncpy(self->loaded_path, resp->path, HX_CORE_MAX_PATH - 1);
		self->loaded_path[HX_CORE_MAX_PATH - 1] = '\0';
		self->inform = 1;
		if (old && self->schedule) {
			SimplerWorkMsg fmsg;
			memset(&fmsg, 0, sizeof(fmsg));
			fmsg.type = CMD_FREE;
			fmsg.buf = old;
			self->schedule->schedule_work(self->schedule->handle, sizeof(fmsg), &fmsg);
		}
	}
	return LV2_WORKER_SUCCESS;
}

static LV2_State_Status save(LV2_Handle instance, LV2_State_Store_Function store,
                             LV2_State_Handle handle, uint32_t flags,
                             const LV2_Feature* const* features)
{
	(void)flags;
	(void)features;
	HxSimpler* self = (HxSimpler*)instance;
	const char* path = self->sample ? self->sample->path : self->pending_path;
	if (path && path[0]) {
		store(handle, self->u_sample, path, strlen(path) + 1, self->u_atom_path,
		      LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE);
	}
	if (self->slices_str[0]) {
		store(handle, self->u_slices, self->slices_str, strlen(self->slices_str) + 1,
		      self->u_atom_string, LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE);
	}
	return LV2_STATE_SUCCESS;
}

static LV2_State_Status restore(LV2_Handle instance, LV2_State_Retrieve_Function retrieve,
                                LV2_State_Handle handle, uint32_t flags,
                                const LV2_Feature* const* features)
{
	(void)flags;
	(void)features;
	HxSimpler* self = (HxSimpler*)instance;
	size_t size = 0;
	uint32_t type = 0, valflags = 0;
	const void* val = retrieve(handle, self->u_sample, &size, &type, &valflags);
	if (val && size > 0) {
		const char* path = (const char*)val;
		strncpy(self->pending_path, path, HX_CORE_MAX_PATH - 1);
		self->pending_path[HX_CORE_MAX_PATH - 1] = '\0';
		if (self->schedule) {
			SimplerWorkMsg msg;
			memset(&msg, 0, sizeof(msg));
			msg.type = CMD_LOAD;
			strncpy(msg.path, path, HX_CORE_MAX_PATH - 1);
			self->schedule->schedule_work(self->schedule->handle, sizeof(msg), &msg);
		}
	}
	val = retrieve(handle, self->u_slices, &size, &type, &valflags);
	if (val && size > 0) {
		strncpy(self->slices_str, (const char*)val, HX_CORE_MAX_PATH - 1);
		self->slices_str[HX_CORE_MAX_PATH - 1] = '\0';
		parse_slices(self, self->slices_str);
	}
	return LV2_STATE_SUCCESS;
}

static const void* extension_data(const char* uri)
{
	static const LV2_Worker_Interface worker_iface = { work, work_response, NULL };
	static const LV2_State_Interface  state_iface  = { save, restore };
	if (!strcmp(uri, LV2_WORKER__interface)) return &worker_iface;
	if (!strcmp(uri, LV2_STATE__interface))  return &state_iface;
	return NULL;
}

static void cleanup(LV2_Handle instance)
{
	HxSimpler* self = (HxSimpler*)instance;
	hx_sample_free(self->sample);
	free(self);
}

static const LV2_Descriptor descriptor = {
	HX_SIMPLER_URI,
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
