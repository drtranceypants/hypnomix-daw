/*
 * HypnoMix Sampler: flagship multi-sample MPE LV2 instrument.
 * Plain C99, zero allocations and zero file I/O in run().
 * Up to 64 key/velocity/round-robin zones, 16 MPE voices, per-voice SVF filter,
 * per-voice drive, Amp + Mod ADSRs, per-voice LFO, per-voice send into built-in
 * Stereo Chorus + Damped Space/Delay, and a dedicated 5-dimension MPE matrix.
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

#define HX_SAMPLER_URI        "urn:hypnomix:sampler"
#define HX_SAMPLER_SAMPLE_URI "urn:hypnomix:sampler:sample"
#define HX_SAMPLER_ZONES_URI  "urn:hypnomix:sampler:zones"
#define HX_MAX_ZONES          64
/* 64 zones x the 2047-byte line limit in load_zones_bank, plus the NUL: a full zone table always fits.
 * Keep the control port's rsz:minimumSize (hx-sampler.ttl.in) above this so a patch:Set carrying it fits. */
#define HX_ZONES_STR_MAX      (HX_MAX_ZONES * 2048 + 1)

/* Port indices 0..11 are preserved identically for backward compatibility */
enum {
	PORT_CONTROL = 0,
	PORT_NOTIFY,
	PORT_OUT_L,
	PORT_OUT_R,
	PORT_ROOT_NOTE,
	PORT_START,
	PORT_END,
	PORT_LOOP,
	PORT_ATTACK,
	PORT_RELEASE,
	PORT_GAIN,
	PORT_ONE_SHOT,
	/* Appended flagship ports (12..53) */
	PORT_DECAY,
	PORT_SUSTAIN,
	PORT_MOD_ATTACK,
	PORT_MOD_DECAY,
	PORT_MOD_SUSTAIN,
	PORT_MOD_RELEASE,
	PORT_MOD_TO_CUTOFF,
	PORT_MOD_TO_PITCH,
	PORT_FILTER_TYPE,
	PORT_FILTER_CUTOFF,
	PORT_FILTER_RES,
	PORT_DRIVE,
	PORT_GLIDE,
	PORT_VOICES,
	PORT_LFO_SHAPE,
	PORT_LFO_RATE,
	PORT_LFO_TO_PITCH,
	PORT_LFO_TO_CUTOFF,
	PORT_LFO_TO_PAN,
	PORT_LFO_TO_VOL,
	PORT_CHORUS_RATE,
	PORT_CHORUS_DEPTH,
	PORT_CHORUS_MIX,
	PORT_SPACE_TIME,
	PORT_SPACE_FB,
	PORT_SPACE_DAMP,
	PORT_SPACE_MIX,
	PORT_FX_SEND,
	/* Dedicated MPE Expression section (40..57) */
	PORT_MPE_ENABLE,
	PORT_MPE_BEND_RANGE,
	PORT_MPE_PRESS_CUTOFF,
	PORT_MPE_PRESS_DRIVE,
	PORT_MPE_PRESS_VOL,
	PORT_MPE_PRESS_LFO,
	PORT_MPE_PRESS_FX,
	PORT_MPE_SLIDE_CUTOFF,
	PORT_MPE_SLIDE_RES,
	PORT_MPE_SLIDE_DRIVE,
	PORT_MPE_SLIDE_START,
	PORT_MPE_SLIDE_FX,
	PORT_MPE_SLIDE_LFO,
	PORT_MPE_STRIKE_VOL,
	PORT_MPE_STRIKE_CUTOFF,
	PORT_MPE_STRIKE_ATTACK,
	PORT_MPE_LIFT_RELEASE,
	PORT_MPE_LIFT_FX,
	/* Push 3 / MPE curve shapers + multi-mode per-voice distortion (58..61) */
	PORT_DISTORT_MODE,
	PORT_MPE_PRESS_CURVE,
	PORT_MPE_SLIDE_CURVE,
	PORT_MPE_DEADZONE,
	PORT_COUNT
};

enum {
	CMD_LOAD_SINGLE = 1,
	CMD_LOAD_ZONES  = 2,
	CMD_FREE_BANK   = 3
};

typedef struct {
	HxSampleBuf* buf;
	int   lo_key;
	int   hi_key;
	int   root_key;
	int   lo_vel;
	int   hi_vel;
	int   rr_group;
	int   rr_idx;
	float gain_lin;
	float pan;       /* -1..+1 */
	float tune_st;   /* semitones */
	float start;     /* 0..1 */
	float end;       /* 0..1 */
	int   loop;      /* -1 = use global, 0 = off, 1 = on */
} HxZone;

typedef struct {
	HxZone zones[HX_MAX_ZONES];
	int    count;
	int    is_single;
	char   single_path[HX_CORE_MAX_PATH];
} HxZoneBank;

typedef struct {
	int         type;
	char        path[HX_CORE_MAX_PATH];
	HxZoneBank* bank;
	char*       zones_text; /* owned by worker message */
} SamplerWorkMsg;

typedef struct {
	int      active;
	int      released;
	int      note;
	int      ch;
	int      zone_idx;
	float    strike;      /* 0..1 note-on velocity */
	float    lift;        /* 0..1 note-off velocity */
	float    sm_press;    /* smoothed per-voice pressure */
	float    sm_slide;    /* smoothed per-voice slide (-1..+1) */
	float    poly_press;  /* poly aftertouch override if received */
	int      has_poly;
	double   pos;
	double   pitch_st;
	double   target_pitch_st;
	HxAdsr   amp_env;
	HxAdsr   mod_env;
	HxSvf    svf;
	HxLfo    lfo;
	uint64_t age;
} SamplerVoice;

typedef struct {
	const LV2_Atom_Sequence* control;
	LV2_Atom_Sequence*       notify;
	float*                   out_l;
	float*                   out_r;
	const float*             p[PORT_COUNT];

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
	LV2_URID u_zones;

	double       sr;
	HxZoneBank*  bank;
	char         pending_path[HX_CORE_MAX_PATH];
	int          inform; /* send the playing file on the next run (a single-sample load finished, or patch:Get) */
	char         zones_str[HX_ZONES_STR_MAX];
	int          rr_counter[16];

	SamplerVoice voices[HX_CORE_MAX_VOICES];
	HxMpeState   mpe;
	HxStereoFx*  fx;
	double       last_pitch_st;
	int          has_last_pitch;
	uint64_t     age_counter;
} HxSampler;

static inline float pval(const HxSampler* self, int idx, float def)
{
	return (idx >= 0 && idx < PORT_COUNT && self->p[idx]) ? *self->p[idx] : def;
}

static void free_zone_bank(HxZoneBank* b)
{
	if (!b) return;
	for (int i = 0; i < b->count; ++i) {
		hx_sample_free(b->zones[i].buf);
	}
	free(b);
}

static HxZoneBank* load_single_bank(const char* path)
{
	HxSampleBuf* buf = hx_sample_load(path);
	if (!buf) return NULL;
	HxZoneBank* bank = (HxZoneBank*)calloc(1, sizeof(HxZoneBank));
	if (!bank) {
		hx_sample_free(buf);
		return NULL;
	}
	bank->count = 1;
	bank->is_single = 1;
	strncpy(bank->single_path, path, HX_CORE_MAX_PATH - 1);
	HxZone* z = &bank->zones[0];
	z->buf      = buf;
	z->lo_key   = 0;
	z->hi_key   = 127;
	z->root_key = -1; /* use PORT_ROOT_NOTE */
	z->lo_vel   = 0;
	z->hi_vel   = 127;
	z->rr_group = 0;
	z->rr_idx   = 0;
	z->gain_lin = 1.0f;
	z->pan      = 0.0f;
	z->tune_st  = 0.0f;
	z->start    = 0.0f;
	z->end      = 1.0f;
	z->loop     = -1;
	return bank;
}

/* Parse newline-delimited zone table on worker thread:
 * path|lo_key|hi_key|root_key|lo_vel|hi_vel|rr_group|rr_idx|gain_db|pan|tune_cents|start|end|loop
 */
static HxZoneBank* load_zones_bank(const char* text)
{
	if (!text || !text[0]) return NULL;
	HxZoneBank* bank = (HxZoneBank*)calloc(1, sizeof(HxZoneBank));
	if (!bank) return NULL;

	const char* p = text;
	while (*p && bank->count < HX_MAX_ZONES) {
		const char* nl = strchr(p, '\n');
		size_t len = nl ? (size_t)(nl - p) : strlen(p);
		if (len > 0 && len < 2048) {
			char line[2048];
			memcpy(line, p, len);
			line[len] = '\0';
			if (len > 0 && line[len - 1] == '\r') line[len - 1] = '\0';

			char* fields[14];
			int nf = 0;
			char* cur = line;
			while (nf < 14) {
				fields[nf++] = cur;
				char* bar = strchr(cur, '|');
				if (!bar) break;
				*bar = '\0';
				cur = bar + 1;
			}
			if (nf >= 1 && fields[0][0]) {
				HxSampleBuf* buf = hx_sample_load(fields[0]);
				if (buf) {
					HxZone* z = &bank->zones[bank->count++];
					z->buf      = buf;
					z->lo_key   = (nf > 1)  ? atoi(fields[1]) : 0;
					z->hi_key   = (nf > 2)  ? atoi(fields[2]) : 127;
					z->root_key = (nf > 3)  ? atoi(fields[3]) : 60;
					z->lo_vel   = (nf > 4)  ? atoi(fields[4]) : 0;
					z->hi_vel   = (nf > 5)  ? atoi(fields[5]) : 127;
					z->rr_group = (nf > 6)  ? atoi(fields[6]) : 0;
					z->rr_idx   = (nf > 7)  ? atoi(fields[7]) : 0;
					z->gain_lin = (nf > 8)  ? hx_db_to_lin((float)atof(fields[8])) : 1.0f;
					z->pan      = (nf > 9)  ? hx_clampf((float)atof(fields[9]), -1.0f, 1.0f) : 0.0f;
					z->tune_st  = (nf > 10) ? ((float)atof(fields[10]) * 0.01f) : 0.0f;
					z->start    = (nf > 11) ? hx_clampf((float)atof(fields[11]), 0.0f, 1.0f) : 0.0f;
					z->end      = (nf > 12) ? hx_clampf((float)atof(fields[12]), 0.0f, 1.0f) : 1.0f;
					z->loop     = (nf > 13) ? atoi(fields[13]) : -1;
					if (z->end <= z->start) z->end = 1.0f;
				}
			}
		}
		if (!nl) break;
		p = nl + 1;
	}
	if (bank->count == 0) {
		free(bank);
		return NULL;
	}
	return bank;
}

static void kill_all_voices(HxSampler* self)
{
	for (int i = 0; i < HX_CORE_MAX_VOICES; ++i) {
		self->voices[i].active = 0;
	}
}

static void trigger_note(HxSampler* self, int ch, int note, int vel_midi)
{
	if (!self->bank || self->bank->count <= 0) return;

	int max_v = (int)lrintf(pval(self, PORT_VOICES, 16.0f));
	if (max_v < 1) max_v = 1;
	if (max_v > HX_CORE_MAX_VOICES) max_v = HX_CORE_MAX_VOICES;

	float strike = (float)vel_midi / 127.0f;
	float global_root = pval(self, PORT_ROOT_NOTE, 60.0f);
	float g_start = hx_clampf(pval(self, PORT_START, 0.0f), 0.0f, 1.0f);
	float g_end   = hx_clampf(pval(self, PORT_END, 1.0f), 0.0f, 1.0f);
	if (g_end <= g_start) g_end = 1.0f;

	float atk = hx_clampf(pval(self, PORT_ATTACK, 0.0f), 0.0f, 10.0f);
	float mpe_on = pval(self, PORT_MPE_ENABLE, 1.0f);
	if (mpe_on >= 0.5f) {
		float sa = pval(self, PORT_MPE_STRIKE_ATTACK, 0.0f);
		atk = hx_clampf(atk * powf(2.0f, sa * (strike - 0.5f) * 4.0f), 0.0f, 10.0f);
	}
	float mod_atk = hx_clampf(pval(self, PORT_MOD_ATTACK, 0.005f), 0.0f, 10.0f);
	float glide = hx_clampf(pval(self, PORT_GLIDE, 0.0f), 0.0f, 2.0f);

	/* Advance round-robin counter for any matching rr_group */
	int matched_any = 0;
	for (int zi = 0; zi < self->bank->count; ++zi) {
		HxZone* z = &self->bank->zones[zi];
		if (!z->buf || z->buf->frames == 0) continue;
		if (note < z->lo_key || note > z->hi_key) continue;
		if (vel_midi < z->lo_vel || vel_midi > z->hi_vel) continue;

		if (z->rr_group > 0 && z->rr_group < 16) {
			/* Count how many zones share this rr_group for this note/vel */
			int rr_total = 0;
			for (int k = 0; k < self->bank->count; ++k) {
				HxZone* zk = &self->bank->zones[k];
				if (zk->rr_group == z->rr_group &&
				    note >= zk->lo_key && note <= zk->hi_key &&
				    vel_midi >= zk->lo_vel && vel_midi <= zk->hi_vel) {
					++rr_total;
				}
			}
			if (rr_total > 1) {
				int want = self->rr_counter[z->rr_group] % rr_total;
				if (z->rr_idx != want) continue;
			}
		}

		matched_any = 1;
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

		SamplerVoice* v = &self->voices[slot];
		memset(v, 0, sizeof(*v));
		v->active = 1;
		v->released = 0;
		v->note = note;
		v->ch = ch;
		v->zone_idx = zi;
		v->strike = strike;
		v->lift = 0.0f;
		v->sm_press = self->mpe.pressure[ch];
		v->sm_slide = (self->mpe.slide[ch] - 0.5f) * 2.0f;

		float zs = self->bank->is_single ? g_start : z->start;
		float slide_start_amt = (mpe_on >= 0.5f) ? pval(self, PORT_MPE_SLIDE_START, 0.0f) : 0.0f;
		float start_norm = hx_clampf(zs + slide_start_amt * hx_clampf(self->mpe.slide[ch], 0.0f, 1.0f) * 0.5f, 0.0f, 0.99f);
		v->pos = (double)start_norm * (double)(z->buf->frames - 1);

		double root = (z->root_key >= 0) ? (double)z->root_key : (double)global_root;
		v->target_pitch_st = (double)note - root + (double)z->tune_st;
		v->pitch_st = (glide > 0.001f && self->has_last_pitch) ? self->last_pitch_st : v->target_pitch_st;
		self->last_pitch_st = v->target_pitch_st;
		self->has_last_pitch = 1;

		hx_adsr_trigger(&v->amp_env, atk);
		hx_adsr_trigger(&v->mod_env, mod_atk);
		hx_svf_reset(&v->svf);
		v->lfo.phase = 0.0;
		v->age = ++self->age_counter;
	}

	if (matched_any) {
		for (int g = 1; g < 16; ++g) self->rr_counter[g]++;
	}
}

static void release_note(HxSampler* self, int ch, int note, int lift_midi)
{
	if (pval(self, PORT_ONE_SHOT, 0.0f) >= 0.5f) return;
	float lift = (float)lift_midi / 127.0f;
	for (int i = 0; i < HX_CORE_MAX_VOICES; ++i) {
		SamplerVoice* v = &self->voices[i];
		if (v->active && !v->released && v->note == note && v->ch == ch) {
			v->released = 1;
			v->lift = lift;
			hx_adsr_release(&v->amp_env);
			hx_adsr_release(&v->mod_env);
		}
	}
}

static LV2_Handle instantiate(const LV2_Descriptor* desc, double rate,
                              const char* bundle_path, const LV2_Feature* const* features)
{
	(void)desc;
	(void)bundle_path;
	HxSampler* self = (HxSampler*)calloc(1, sizeof(HxSampler));
	if (!self) return NULL;
	self->fx = (HxStereoFx*)calloc(1, sizeof(HxStereoFx));
	if (!self->fx) {
		free(self);
		return NULL;
	}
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
		free(self->fx);
		free(self);
		return NULL;
	}

	self->u_midi_event     = self->map->map(self->map->handle, LV2_MIDI__MidiEvent);
	self->u_patch_set      = self->map->map(self->map->handle, LV2_PATCH__Set);
	self->u_patch_property = self->map->map(self->map->handle, LV2_PATCH__property);
	self->u_patch_get      = self->map->map(self->map->handle, LV2_PATCH__Get);
	self->u_patch_value    = self->map->map(self->map->handle, LV2_PATCH__value);
	self->u_atom_path      = self->map->map(self->map->handle, LV2_ATOM__Path);
	self->u_atom_string    = self->map->map(self->map->handle, LV2_ATOM__String);
	self->u_atom_urid      = self->map->map(self->map->handle, LV2_ATOM__URID);
	self->u_sample         = self->map->map(self->map->handle, HX_SAMPLER_SAMPLE_URI);
	self->u_zones          = self->map->map(self->map->handle, HX_SAMPLER_ZONES_URI);
	lv2_atom_forge_init(&self->forge, self->map);
	return (LV2_Handle)self;
}

static void connect_port(LV2_Handle instance, uint32_t port, void* data)
{
	HxSampler* self = (HxSampler*)instance;
	if (port == PORT_CONTROL) {
		self->control = (const LV2_Atom_Sequence*)data;
	} else if (port == PORT_NOTIFY) {
		self->notify = (LV2_Atom_Sequence*)data;
	} else if (port == PORT_OUT_L) {
		self->out_l = (float*)data;
	} else if (port == PORT_OUT_R) {
		self->out_r = (float*)data;
	} else if (port < PORT_COUNT) {
		self->p[port] = (const float*)data;
	}
}

static void activate(LV2_Handle instance)
{
	HxSampler* self = (HxSampler*)instance;
	kill_all_voices(self);
	hx_mpe_reset(&self->mpe);
	hx_fx_reset(self->fx);
	self->has_last_pitch = 0;
}

static void schedule_single_load(HxSampler* self, const char* path)
{
	if (!path || !path[0] || !self->schedule) return;
	strncpy(self->pending_path, path, HX_CORE_MAX_PATH - 1);
	self->pending_path[HX_CORE_MAX_PATH - 1] = '\0';
	SamplerWorkMsg msg;
	memset(&msg, 0, sizeof(msg));
	msg.type = CMD_LOAD_SINGLE;
	strncpy(msg.path, path, HX_CORE_MAX_PATH - 1);
	self->schedule->schedule_work(self->schedule->handle, sizeof(msg), &msg);
}

static void schedule_zones_load(HxSampler* self, const char* text)
{
	if (!text || !text[0] || !self->schedule) return;
	strncpy(self->zones_str, text, HX_ZONES_STR_MAX - 1);
	self->zones_str[HX_ZONES_STR_MAX - 1] = '\0';
	SamplerWorkMsg msg;
	memset(&msg, 0, sizeof(msg));
	msg.type = CMD_LOAD_ZONES;
	msg.zones_text = self->zones_str;
	self->schedule->schedule_work(self->schedule->handle, sizeof(msg), &msg);
}

static void handle_patch_set(HxSampler* self, const LV2_Atom_Object* obj)
{
	const LV2_Atom* prop = NULL;
	const LV2_Atom* val  = NULL;
	lv2_atom_object_get(obj, self->u_patch_property, &prop, self->u_patch_value, &val, 0);
	if (!prop || prop->type != self->u_atom_urid || !val) return;
	LV2_URID p = ((const LV2_Atom_URID*)prop)->body;
	if (p == self->u_sample && (val->type == self->u_atom_path || val->type == self->u_atom_string)) {
		schedule_single_load(self, (const char*)LV2_ATOM_BODY_CONST(val));
	} else if (p == self->u_zones && val->type == self->u_atom_string) {
		schedule_zones_load(self, (const char*)LV2_ATOM_BODY_CONST(val));
	}
}

static void
run (LV2_Handle instance, uint32_t nframes)
{
	HxSampler* self = (HxSampler*)instance;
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

	float g_start  = hx_clampf(pval(self, PORT_START, 0.0f), 0.0f, 1.0f);
	float g_end    = hx_clampf(pval(self, PORT_END, 1.0f), 0.0f, 1.0f);
	if (g_end <= g_start) g_end = 1.0f;
	int g_loop     = pval(self, PORT_LOOP, 0.0f) >= 0.5f;
	float atk      = hx_clampf(pval(self, PORT_ATTACK, 0.0f), 0.0f, 10.0f);
	float dec      = hx_clampf(pval(self, PORT_DECAY, 0.0f), 0.0f, 10.0f);
	float sus      = hx_clampf(pval(self, PORT_SUSTAIN, 1.0f), 0.0f, 1.0f);
	float rel_base = hx_clampf(pval(self, PORT_RELEASE, 0.05f), 0.0f, 10.0f);
	float gain_lin = hx_db_to_lin(pval(self, PORT_GAIN, 0.0f));

	float mod_atk  = hx_clampf(pval(self, PORT_MOD_ATTACK, 0.005f), 0.0f, 10.0f);
	float mod_dec  = hx_clampf(pval(self, PORT_MOD_DECAY, 0.25f), 0.0f, 10.0f);
	float mod_sus  = hx_clampf(pval(self, PORT_MOD_SUSTAIN, 0.0f), 0.0f, 1.0f);
	float mod_rel  = hx_clampf(pval(self, PORT_MOD_RELEASE, 0.1f), 0.0f, 10.0f);
	float mod_cut  = pval(self, PORT_MOD_TO_CUTOFF, 0.0f);
	float mod_pit  = pval(self, PORT_MOD_TO_PITCH, 0.0f);

	int flt_type   = (int)lrintf(pval(self, PORT_FILTER_TYPE, 0.0f));
	float flt_cut  = pval(self, PORT_FILTER_CUTOFF, 18000.0f);
	float flt_res  = pval(self, PORT_FILTER_RES, 0.0f);
	float drive    = hx_clampf(pval(self, PORT_DRIVE, 0.0f), 0.0f, 1.0f);
	float glide    = hx_clampf(pval(self, PORT_GLIDE, 0.0f), 0.0f, 2.0f);

	int lfo_shape  = (int)lrintf(pval(self, PORT_LFO_SHAPE, 0.0f));
	float lfo_rate = pval(self, PORT_LFO_RATE, 3.0f);
	float lfo_pit  = pval(self, PORT_LFO_TO_PITCH, 0.0f);
	float lfo_cut  = pval(self, PORT_LFO_TO_CUTOFF, 0.0f);
	float lfo_pan  = pval(self, PORT_LFO_TO_PAN, 0.0f);
	float lfo_vol  = pval(self, PORT_LFO_TO_VOL, 0.0f);

	float ch_rate  = pval(self, PORT_CHORUS_RATE, 0.6f);
	float ch_depth = pval(self, PORT_CHORUS_DEPTH, 0.35f);
	float ch_mix   = pval(self, PORT_CHORUS_MIX, 0.0f);
	float sp_time  = pval(self, PORT_SPACE_TIME, 0.32f);
	float sp_fb    = pval(self, PORT_SPACE_FB, 0.35f);
	float sp_damp  = pval(self, PORT_SPACE_DAMP, 0.35f);
	float sp_mix   = pval(self, PORT_SPACE_MIX, 0.0f);
	float fx_send  = hx_clampf(pval(self, PORT_FX_SEND, 0.5f), 0.0f, 1.0f);

	int mpe_on       = pval(self, PORT_MPE_ENABLE, 1.0f) >= 0.5f;
	float bend_rng   = hx_clampf(pval(self, PORT_MPE_BEND_RANGE, 48.0f), 1.0f, 96.0f);
	float mp_cut     = pval(self, PORT_MPE_PRESS_CUTOFF, 0.0f);
	float mp_drv     = pval(self, PORT_MPE_PRESS_DRIVE, 0.0f);
	float mp_vol     = pval(self, PORT_MPE_PRESS_VOL, 0.0f);
	float mp_lfo     = pval(self, PORT_MPE_PRESS_LFO, 0.0f);
	float mp_fx      = pval(self, PORT_MPE_PRESS_FX, 0.0f);
	float ms_cut     = pval(self, PORT_MPE_SLIDE_CUTOFF, 0.0f);
	float ms_res     = pval(self, PORT_MPE_SLIDE_RES, 0.0f);
	float ms_drv     = pval(self, PORT_MPE_SLIDE_DRIVE, 0.0f);
	float ms_fx      = pval(self, PORT_MPE_SLIDE_FX, 0.0f);
	float ms_lfo     = pval(self, PORT_MPE_SLIDE_LFO, 0.0f);
	float mstr_vol   = hx_clampf(pval(self, PORT_MPE_STRIKE_VOL, 1.0f), 0.0f, 1.0f);
	float mstr_cut   = pval(self, PORT_MPE_STRIKE_CUTOFF, 0.0f);
	float mlift_rel  = pval(self, PORT_MPE_LIFT_RELEASE, 0.0f);
	float mlift_fx   = pval(self, PORT_MPE_LIFT_FX, 0.0f);
	int dist_mode    = (int)lrintf(pval(self, PORT_DISTORT_MODE, 0.0f));
	float mp_curve   = pval(self, PORT_MPE_PRESS_CURVE, 0.0f);
	float ms_curve   = pval(self, PORT_MPE_SLIDE_CURVE, 0.0f);
	float mpe_dz     = pval(self, PORT_MPE_DEADZONE, 0.0f);

	double glide_coeff = (glide > 0.001f) ? (1.0 - exp(-1.0 / (glide * self->sr))) : 1.0;
	float sm_coeff = 1.0f - expf(-1.0f / (0.005f * (float)self->sr));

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
					if (m[2] > 0) trigger_note(self, ch, m[1], m[2]);
					else          release_note(self, ch, m[1], 64);
				} else if (st == 0x80 && ev->body.size >= 3) {
					release_note(self, ch, m[1], m[2]);
				} else if (st == 0xA0 && ev->body.size >= 3) {
					/* Poly aftertouch */
					float pval_a = (float)m[2] / 127.0f;
					for (int i = 0; i < HX_CORE_MAX_VOICES; ++i) {
						if (self->voices[i].active && self->voices[i].note == m[1]) {
							self->voices[i].poly_press = pval_a;
							self->voices[i].has_poly = 1;
						}
					}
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

		HxZoneBank* bank = self->bank;
		for (uint32_t f = pos; f < next_ev; ++f) {
			float dry_l = 0.0f, dry_r = 0.0f;
			float send_l = 0.0f, send_r = 0.0f;

			if (bank && bank->count > 0) {
				for (int vi = 0; vi < HX_CORE_MAX_VOICES; ++vi) {
					SamplerVoice* v = &self->voices[vi];
					if (!v->active || v->zone_idx < 0 || v->zone_idx >= bank->count) continue;
					HxZone* z = &bank->zones[v->zone_idx];
					HxSampleBuf* s = z->buf;
					if (!s || s->frames == 0) {
						v->active = 0;
						continue;
					}

					/* Smooth per-voice MPE expression with Push 3 curve/deadzone shapers */
					float raw_press = v->has_poly ? v->poly_press : self->mpe.pressure[v->ch];
					float target_press = hx_mpe_shape(raw_press, mpe_dz, mp_curve);
					float shaped_slide_uni = hx_mpe_shape(self->mpe.slide[v->ch], mpe_dz, ms_curve);
					float target_slide = (shaped_slide_uni - 0.5f) * 2.0f;
					v->sm_press += (target_press - v->sm_press) * sm_coeff;
					v->sm_slide += (target_slide - v->sm_slide) * sm_coeff;
					float press = mpe_on ? v->sm_press : 0.0f;
					float slide = mpe_on ? v->sm_slide : 0.0f;
					float slide_uni = mpe_on ? shaped_slide_uni : 0.0f;

					/* Envelopes & LFO */
					float rel = rel_base;
					if (mpe_on && v->released && fabsf(mlift_rel) > 1e-4f) {
						rel = hx_clampf(rel_base * powf(2.0f, mlift_rel * (v->lift - 0.5f) * 4.0f), 0.001f, 10.0f);
					}
					float env = hx_adsr_tick(&v->amp_env, atk, dec, sus, rel, self->sr);
					if (v->amp_env.stage == HX_ENV_IDLE) {
						v->active = 0;
						continue;
					}
					float menv = hx_adsr_tick(&v->mod_env, mod_atk, mod_dec, mod_sus, mod_rel, self->sr);

					float lfo_r = lfo_rate * powf(2.0f, (mp_lfo * press + ms_lfo * slide) * 2.0f);
					float lfo_val = hx_lfo_tick(&v->lfo, lfo_r, lfo_shape, self->sr);
					float lfo_depth_scale = 1.0f + mp_lfo * press + ms_lfo * slide_uni;

					/* Pitch (glide + MPE bend + Mod Env + LFO) */
					v->pitch_st += (v->target_pitch_st - v->pitch_st) * glide_coeff;
					double total_st = v->pitch_st + (double)(menv * mod_pit) + (double)(lfo_val * lfo_pit * lfo_depth_scale);
					if (mpe_on) {
						float ch_rng = self->mpe.rpn_bend_range[v->ch] > 0.0f ? self->mpe.rpn_bend_range[v->ch] : bend_rng;
						total_st += (double)(self->mpe.bend_norm[v->ch] * ch_rng);
						if (v->ch != 0) total_st += (double)(self->mpe.bend_norm[0] * 2.0f);
					} else {
						total_st += (double)(self->mpe.bend_norm[v->ch] * 2.0f);
					}
					double step = (s->sr / self->sr) * pow(2.0, total_st / 12.0);

					float zs = bank->is_single ? g_start : z->start;
					float ze = bank->is_single ? g_end   : z->end;
					int loop_on = (z->loop >= 0) ? z->loop : g_loop;
					double s_start = (double)zs * (double)(s->frames - 1);
					double s_end   = (double)ze * (double)s->frames;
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

					/* Per-voice Filter (modulated by Mod Env + LFO + MPE Pressure/Slide/Strike) */
					if (flt_type != HX_FLT_OFF) {
						float cut_oct = menv * mod_cut * 5.0f
						              + lfo_val * lfo_cut * lfo_depth_scale * 3.0f
						              + press * mp_cut * 5.0f
						              + slide * ms_cut * 5.0f
						              + (v->strike - 0.5f) * mstr_cut * 4.0f;
						float v_cut = flt_cut * powf(2.0f, cut_oct);
						float v_res = hx_clampf(flt_res + slide * ms_res * 0.6f, 0.0f, 0.96f);
						hx_svf_process(&v->svf, flt_type, v_cut, v_res, self->sr, &sl, &sr_val);
					}

					/* Per-voice Multi-Mode Distortion (Warm Tape / Tube / Wavefold / Bitcrush) */
					float v_drv = hx_clampf(drive + press * mp_drv + slide_uni * ms_drv, 0.0f, 1.0f);
					if (v_drv > 1e-4f) {
						sl = hx_distort_sample(sl, v_drv, dist_mode);
						sr_val = hx_distort_sample(sr_val, v_drv, dist_mode);
					}

					/* Per-voice Gain, Strike, Pressure swell, LFO tremolo, Pan */
					float vel_scale = (1.0f - mstr_vol) + mstr_vol * v->strike;
					float press_vol = hx_clampf(1.0f + press * mp_vol, 0.0f, 2.5f);
					float trem = hx_clampf(1.0f - 0.5f * lfo_vol * (1.0f - lfo_val), 0.0f, 1.0f);
					float g = env * vel_scale * press_vol * trem * z->gain_lin * gain_lin;

					float pan = hx_clampf(z->pan + lfo_val * lfo_pan, -1.0f, 1.0f);
					float pan_l = (pan <= 0.0f) ? 1.0f : (1.0f - pan);
					float pan_r = (pan >= 0.0f) ? 1.0f : (1.0f + pan);

					float vl = sl * g * pan_l;
					float vr = sr_val * g * pan_r;
					dry_l += vl;
					dry_r += vr;

					/* Per-voice FX Send (modulated by MPE Pressure, Slide, Lift) */
					float v_send = hx_clampf(fx_send + press * mp_fx + slide_uni * ms_fx
					                         + (v->released ? v->lift * mlift_fx : 0.0f), 0.0f, 1.5f);
					send_l += vl * v_send;
					send_r += vr * v_send;

					v->pos += step;
				}
			}

			/* Built-in Stereo Chorus + Damped Space/Delay */
			hx_fx_process(self->fx, self->sr,
			              ch_rate, ch_depth, ch_mix,
			              sp_time, sp_fb, sp_damp, sp_mix,
			              send_l, send_r,
			              &dry_l, &dry_r);

			self->out_l[f] = dry_l;
			self->out_r[f] = dry_r;
		}
		pos = next_ev;
	}

	if (has_notify) {
		/* tell the host which file plays (plugin_set_file waits for this; a patch:Get asks for it) */
		HxZoneBank* b = self->bank;
		if (self->inform && b && b->is_single && b->single_path[0]) {
			LV2_Atom_Forge_Frame obj_frame;
			lv2_atom_forge_frame_time(&self->forge, 0);
			lv2_atom_forge_object(&self->forge, &obj_frame, 0, self->u_patch_set);
			lv2_atom_forge_key(&self->forge, self->u_patch_property);
			lv2_atom_forge_urid(&self->forge, self->u_sample);
			lv2_atom_forge_key(&self->forge, self->u_patch_value);
			lv2_atom_forge_path(&self->forge, b->single_path, (uint32_t)strlen(b->single_path));
			lv2_atom_forge_pop(&self->forge, &obj_frame);
		}
		self->inform = 0;
		lv2_atom_forge_pop(&self->forge, &notify_frame);
	}
}

static LV2_Worker_Status work(LV2_Handle instance, LV2_Worker_Respond_Function respond,
                              LV2_Worker_Respond_Handle handle, uint32_t size, const void* data)
{
	(void)instance;
	if (size != sizeof(SamplerWorkMsg)) return LV2_WORKER_ERR_UNKNOWN;
	const SamplerWorkMsg* msg = (const SamplerWorkMsg*)data;
	if (msg->type == CMD_LOAD_SINGLE) {
		SamplerWorkMsg resp;
		memset(&resp, 0, sizeof(resp));
		resp.type = CMD_LOAD_SINGLE;
		resp.bank = load_single_bank(msg->path);
		respond(handle, sizeof(resp), &resp);
	} else if (msg->type == CMD_LOAD_ZONES) {
		SamplerWorkMsg resp;
		memset(&resp, 0, sizeof(resp));
		resp.type = CMD_LOAD_ZONES;
		resp.bank = load_zones_bank(msg->zones_text);
		respond(handle, sizeof(resp), &resp);
	} else if (msg->type == CMD_FREE_BANK) {
		free_zone_bank(msg->bank);
	}
	return LV2_WORKER_SUCCESS;
}

static LV2_Worker_Status work_response(LV2_Handle instance, uint32_t size, const void* data)
{
	HxSampler* self = (HxSampler*)instance;
	if (size != sizeof(SamplerWorkMsg)) return LV2_WORKER_ERR_UNKNOWN;
	const SamplerWorkMsg* resp = (const SamplerWorkMsg*)data;
	if ((resp->type == CMD_LOAD_SINGLE || resp->type == CMD_LOAD_ZONES) && resp->bank) {
		HxZoneBank* old = self->bank;
		kill_all_voices(self);
		self->bank = resp->bank;
		self->inform = 1;
		if (old && self->schedule) {
			SamplerWorkMsg fmsg;
			memset(&fmsg, 0, sizeof(fmsg));
			fmsg.type = CMD_FREE_BANK;
			fmsg.bank = old;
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
	HxSampler* self = (HxSampler*)instance;
	if (self->zones_str[0]) {
		store(handle, self->u_zones, self->zones_str, strlen(self->zones_str) + 1,
		      self->u_atom_string, LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE);
	}
	const char* path = (self->bank && self->bank->is_single) ? self->bank->single_path : self->pending_path;
	if (path && path[0]) {
		store(handle, self->u_sample, path, strlen(path) + 1, self->u_atom_path,
		      LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE);
	}
	return LV2_STATE_SUCCESS;
}

static LV2_State_Status restore(LV2_Handle instance, LV2_State_Retrieve_Function retrieve,
                                LV2_State_Handle handle, uint32_t flags,
                                const LV2_Feature* const* features)
{
	(void)flags;
	(void)features;
	HxSampler* self = (HxSampler*)instance;
	size_t size = 0;
	uint32_t type = 0, valflags = 0;
	const void* val = retrieve(handle, self->u_zones, &size, &type, &valflags);
	if (val && size > 0) {
		schedule_zones_load(self, (const char*)val);
		return LV2_STATE_SUCCESS;
	}
	val = retrieve(handle, self->u_sample, &size, &type, &valflags);
	if (val && size > 0) {
		schedule_single_load(self, (const char*)val);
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
	HxSampler* self = (HxSampler*)instance;
	free_zone_bank(self->bank);
	free(self->fx);
	free(self);
}

static const LV2_Descriptor descriptor = {
	HX_SAMPLER_URI,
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
