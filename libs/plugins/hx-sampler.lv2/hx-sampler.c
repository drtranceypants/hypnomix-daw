/*
 * HypnoMix Sampler: a simple one-sample LV2 instrument (one-shot and classic modes).
 * Plain C99, zero allocations and zero file I/O in run(). Sample decoding runs on
 * the LV2 worker thread via libsndfile.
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

#include <sndfile.h>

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

#define HX_SAMPLER_URI        "urn:hypnomix:sampler"
#define HX_SAMPLER_SAMPLE_URI "urn:hypnomix:sampler:sample"
#define HX_MAX_VOICES         8
#define HX_MAX_PATH           1024
#define HX_LOOP_XFADE_MAX     64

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
	PORT_COUNT
};

enum {
	CMD_LOAD = 1,
	CMD_FREE = 2
};

enum {
	ENV_ATTACK  = 0,
	ENV_SUSTAIN = 1,
	ENV_RELEASE = 2
};

typedef struct {
	float*   l;
	float*   r;
	uint32_t frames;
	double   sr;
	char     path[HX_MAX_PATH];
} SampleBuf;

typedef struct {
	int      type;
	char     path[HX_MAX_PATH];
	SampleBuf* buf;
} WorkMsg;

typedef struct {
	int      active;
	int      released;
	int      note;
	float    vel;
	double   pos;
	float    env;
	int      env_stage;
	uint64_t age;
} Voice;

typedef struct {
	/* ports */
	const LV2_Atom_Sequence* control;
	LV2_Atom_Sequence*       notify;
	float*                   out_l;
	float*                   out_r;
	const float*             p_root_note;
	const float*             p_start;
	const float*             p_end;
	const float*             p_loop;
	const float*             p_attack;
	const float*             p_release;
	const float*             p_gain;
	const float*             p_one_shot;

	/* host features */
	LV2_URID_Map*        map;
	LV2_Worker_Schedule* schedule;
	LV2_Atom_Forge       forge;

	/* URIDs */
	LV2_URID atom_Blank;
	LV2_URID atom_Object;
	LV2_URID atom_Path;
	LV2_URID atom_String;
	LV2_URID atom_URID;
	LV2_URID midi_MidiEvent;
	LV2_URID patch_Get;
	LV2_URID patch_Set;
	LV2_URID patch_property;
	LV2_URID patch_value;
	LV2_URID hx_sample;

	/* audio state */
	double     sr;
	SampleBuf* sample;
	char       current_path[HX_MAX_PATH];
	int        inform_ui;
	Voice      voices[HX_MAX_VOICES];
	uint64_t   voice_counter;
} HxSampler;

/* --------------------------------------------------------------------------
 * Worker / non-RT sample decoding
 * -------------------------------------------------------------------------- */

static void
free_sample_buf (SampleBuf* buf)
{
	if (!buf) {
		return;
	}
	free (buf->l);
	free (buf->r);
	free (buf);
}

static SampleBuf*
load_sample_file (const char* path)
{
	if (!path || !path[0]) {
		return NULL;
	}

	SF_INFO info;
	memset (&info, 0, sizeof (info));
	SNDFILE* sf = sf_open (path, SFM_READ, &info);
	if (!sf) {
		return NULL;
	}

	if (info.frames <= 0 || info.channels <= 0) {
		sf_close (sf);
		return NULL;
	}

	uint32_t frames = (uint32_t)info.frames;
	int      ch     = info.channels;

	float* interleaved = (float*)malloc ((size_t)frames * (size_t)ch * sizeof (float));
	float* l           = (float*)malloc ((size_t)frames * sizeof (float));
	float* r           = (float*)malloc ((size_t)frames * sizeof (float));
	SampleBuf* buf     = (SampleBuf*)calloc (1, sizeof (SampleBuf));

	if (!interleaved || !l || !r || !buf) {
		free (interleaved);
		free (l);
		free (r);
		free (buf);
		sf_close (sf);
		return NULL;
	}

	sf_count_t got = sf_readf_float (sf, interleaved, (sf_count_t)frames);
	sf_close (sf);

	if (got <= 0) {
		free (interleaved);
		free (l);
		free (r);
		free (buf);
		return NULL;
	}

	uint32_t n = (uint32_t)got;
	if (ch == 1) {
		for (uint32_t i = 0; i < n; ++i) {
			l[i] = interleaved[i];
			r[i] = interleaved[i];
		}
	} else {
		for (uint32_t i = 0; i < n; ++i) {
			l[i] = interleaved[i * ch];
			r[i] = interleaved[i * ch + 1];
		}
	}

	free (interleaved);

	buf->l      = l;
	buf->r      = r;
	buf->frames = n;
	buf->sr     = (info.samplerate > 0) ? (double)info.samplerate : 48000.0;
	strncpy (buf->path, path, HX_MAX_PATH - 1);
	buf->path[HX_MAX_PATH - 1] = '\0';
	return buf;
}

static LV2_Worker_Status
work (LV2_Handle                  instance,
      LV2_Worker_Respond_Function respond,
      LV2_Worker_Respond_Handle   handle,
      uint32_t                    size,
      const void*                 data)
{
	(void)instance;
	if (size != sizeof (WorkMsg)) {
		return LV2_WORKER_ERR_UNKNOWN;
	}

	const WorkMsg* msg = (const WorkMsg*)data;
	if (msg->type == CMD_FREE) {
		free_sample_buf (msg->buf);
		return LV2_WORKER_SUCCESS;
	}

	if (msg->type == CMD_LOAD) {
		WorkMsg resp;
		memset (&resp, 0, sizeof (resp));
		resp.type = CMD_LOAD;
		strncpy (resp.path, msg->path, HX_MAX_PATH - 1);
		resp.buf = load_sample_file (msg->path);
		respond (handle, sizeof (resp), &resp);
		return LV2_WORKER_SUCCESS;
	}

	return LV2_WORKER_ERR_UNKNOWN;
}

static LV2_Worker_Status
work_response (LV2_Handle  instance,
               uint32_t    size,
               const void* data)
{
	HxSampler* self = (HxSampler*)instance;
	if (size != sizeof (WorkMsg)) {
		return LV2_WORKER_ERR_UNKNOWN;
	}

	const WorkMsg* resp = (const WorkMsg*)data;
	if (resp->type == CMD_LOAD && resp->buf) {
		SampleBuf* old = self->sample;
		self->sample   = resp->buf;
		strncpy (self->current_path, resp->buf->path, HX_MAX_PATH - 1);
		self->current_path[HX_MAX_PATH - 1] = '\0';
		self->inform_ui = 1;

		/* stop active voices so none reference the old buffer */
		for (int i = 0; i < HX_MAX_VOICES; ++i) {
			self->voices[i].active = 0;
		}

		if (old && self->schedule) {
			WorkMsg free_msg;
			memset (&free_msg, 0, sizeof (free_msg));
			free_msg.type = CMD_FREE;
			free_msg.buf  = old;
			self->schedule->schedule_work (self->schedule->handle, sizeof (free_msg), &free_msg);
		}
	}

	return LV2_WORKER_SUCCESS;
}

/* --------------------------------------------------------------------------
 * LV2 State interface
 * -------------------------------------------------------------------------- */

static LV2_State_Status
state_save (LV2_Handle                instance,
            LV2_State_Store_Function  store,
            LV2_State_Handle          handle,
            uint32_t                  flags,
            const LV2_Feature* const* features)
{
	HxSampler* self = (HxSampler*)instance;
	(void)flags;

	if (!self->current_path[0]) {
		return LV2_STATE_SUCCESS;
	}

	LV2_State_Map_Path* map_path = NULL;
	if (features) {
		for (int i = 0; features[i]; ++i) {
			if (!strcmp (features[i]->URI, LV2_STATE__mapPath)) {
				map_path = (LV2_State_Map_Path*)features[i]->data;
				break;
			}
		}
	}

	char*       apath = map_path ? map_path->abstract_path (map_path->handle, self->current_path) : NULL;
	const char* path  = apath ? apath : self->current_path;

	store (handle,
	       self->hx_sample,
	       path,
	       strlen (path) + 1,
	       self->atom_Path,
	       LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE);

	if (apath) {
		free (apath);
	}
	return LV2_STATE_SUCCESS;
}

static LV2_State_Status
state_restore (LV2_Handle                  instance,
               LV2_State_Retrieve_Function retrieve,
               LV2_State_Handle            handle,
               uint32_t                    flags,
               const LV2_Feature* const*   features)
{
	HxSampler* self = (HxSampler*)instance;
	(void)flags;

	size_t   size     = 0;
	uint32_t type     = 0;
	uint32_t valflags = 0;
	const void* val   = retrieve (handle, self->hx_sample, &size, &type, &valflags);
	if (!val || (type != self->atom_Path && type != self->atom_String)) {
		return LV2_STATE_SUCCESS;
	}

	LV2_State_Map_Path* map_path = NULL;
	if (features) {
		for (int i = 0; features[i]; ++i) {
			if (!strcmp (features[i]->URI, LV2_STATE__mapPath)) {
				map_path = (LV2_State_Map_Path*)features[i]->data;
				break;
			}
		}
	}

	const char* raw   = (const char*)val;
	char*       apath = map_path ? map_path->absolute_path (map_path->handle, raw) : NULL;
	const char* path  = apath ? apath : raw;

	/* restore() is non-RT per LV2 spec: decode directly so sample is ready immediately */
	SampleBuf* buf = load_sample_file (path);
	if (buf) {
		SampleBuf* old = self->sample;
		self->sample   = buf;
		strncpy (self->current_path, buf->path, HX_MAX_PATH - 1);
		self->current_path[HX_MAX_PATH - 1] = '\0';
		self->inform_ui = 1;
		for (int i = 0; i < HX_MAX_VOICES; ++i) {
			self->voices[i].active = 0;
		}
		free_sample_buf (old);
	}

	if (apath) {
		free (apath);
	}
	return LV2_STATE_SUCCESS;
}

static const LV2_Worker_Interface worker_iface = {
	work,
	work_response,
	NULL
};

static const LV2_State_Interface state_iface = {
	state_save,
	state_restore
};

/* --------------------------------------------------------------------------
 * Audio thread helpers (strictly RT-safe: no allocations, no I/O)
 * -------------------------------------------------------------------------- */

static inline float
sample_interp (const float* data, uint32_t frames, double pos)
{
	if (pos <= 0.0) {
		return data[0];
	}
	uint32_t idx = (uint32_t)pos;
	if (idx >= frames - 1) {
		return data[frames - 1];
	}
	double frac = pos - (double)idx;
	if (frac == 0.0) {
		return data[idx];
	}
	return data[idx] + (float)frac * (data[idx + 1] - data[idx]);
}

static void
trigger_note_on (HxSampler* self, int note, int velocity, uint32_t start_f, float attack_ms)
{
	int      slot       = -1;
	uint64_t oldest_age = UINT64_MAX;
	int      oldest_idx = 0;

	for (int i = 0; i < HX_MAX_VOICES; ++i) {
		if (!self->voices[i].active) {
			slot = i;
			break;
		}
		if (self->voices[i].age < oldest_age) {
			oldest_age = self->voices[i].age;
			oldest_idx = i;
		}
	}
	if (slot < 0) {
		slot = oldest_idx;
	}

	Voice* v    = &self->voices[slot];
	v->active   = 1;
	v->released = 0;
	v->note     = note;
	v->vel      = (velocity >= 127) ? 1.0f : ((float)velocity / 127.0f);
	v->pos      = (double)start_f;
	v->age      = ++self->voice_counter;

	if (attack_ms <= 0.0f) {
		v->env       = 1.0f;
		v->env_stage = ENV_SUSTAIN;
	} else {
		v->env       = 0.0f;
		v->env_stage = ENV_ATTACK;
	}
}

static void
trigger_note_off (HxSampler* self, int note, int one_shot)
{
	if (one_shot) {
		return;
	}
	for (int i = 0; i < HX_MAX_VOICES; ++i) {
		if (self->voices[i].active && !self->voices[i].released && self->voices[i].note == note) {
			self->voices[i].released  = 1;
			self->voices[i].env_stage = ENV_RELEASE;
		}
	}
}

static void
render_span (HxSampler* self,
             uint32_t   from,
             uint32_t   to,
             int        root_note,
             uint32_t   start_f,
             uint32_t   end_f,
             int        loop_on,
             int        one_shot,
             float      attack_ms,
             float      release_ms,
             float      lin_gain)
{
	SampleBuf* s = self->sample;
	if (!s || s->frames == 0 || end_f <= start_f || to <= from) {
		return;
	}

	uint32_t loop_len = end_f - start_f;
	uint32_t xfade    = loop_len / 4;
	if (xfade > HX_LOOP_XFADE_MAX) {
		xfade = HX_LOOP_XFADE_MAX;
	}

	float attack_inc  = (attack_ms > 0.0f) ? (float)(1000.0 / ((double)attack_ms * self->sr)) : 1.0f;
	float release_dec = (release_ms > 0.0f) ? (float)(1000.0 / ((double)release_ms * self->sr)) : 1.0f;

	for (int vi = 0; vi < HX_MAX_VOICES; ++vi) {
		Voice* v = &self->voices[vi];
		if (!v->active) {
			continue;
		}

		double step;
		if (v->note == root_note && fabs (s->sr - self->sr) < 1e-6) {
			step = 1.0;
		} else {
			step = (s->sr / self->sr) * pow (2.0, (double)(v->note - root_note) / 12.0);
		}

		for (uint32_t f = from; f < to; ++f) {
			if (!v->active) {
				break;
			}

			/* envelope */
			if (v->env_stage == ENV_ATTACK) {
				v->env += attack_inc;
				if (v->env >= 1.0f) {
					v->env       = 1.0f;
					v->env_stage = ENV_SUSTAIN;
				}
			} else if (v->env_stage == ENV_RELEASE) {
				if (release_ms <= 0.0f) {
					v->active = 0;
					break;
				}
				v->env -= release_dec;
				if (v->env <= 0.0f) {
					v->env    = 0.0f;
					v->active = 0;
					break;
				}
			}

			if (v->pos >= (double)end_f) {
				v->active = 0;
				break;
			}

			float sl, sr_val;
			int   do_loop = (!one_shot && loop_on && !v->released && xfade > 0 && loop_len > xfade);

			if (do_loop && v->pos >= (double)(end_f - xfade)) {
				double rel      = v->pos - (double)(end_f - xfade);
				float  u        = (float)(rel / (double)xfade);
				double head_pos = (double)start_f + rel;
				float  tl       = sample_interp (s->l, s->frames, v->pos);
				float  tr       = sample_interp (s->r, s->frames, v->pos);
				float  hl       = sample_interp (s->l, s->frames, head_pos);
				float  hr       = sample_interp (s->r, s->frames, head_pos);
				sl              = (1.0f - u) * tl + u * hl;
				sr_val          = (1.0f - u) * tr + u * hr;
			} else {
				sl     = sample_interp (s->l, s->frames, v->pos);
				sr_val = sample_interp (s->r, s->frames, v->pos);
			}

			float amp = v->vel * v->env * lin_gain;
			if (amp == 1.0f) {
				self->out_l[f] += sl;
				self->out_r[f] += sr_val;
			} else {
				self->out_l[f] += sl * amp;
				self->out_r[f] += sr_val * amp;
			}

			v->pos += step;
			if (v->pos >= (double)end_f) {
				if (!one_shot && loop_on && !v->released && loop_len > xfade) {
					double wrap_len = (double)(loop_len - xfade);
					double over     = v->pos - (double)end_f;
					if (wrap_len > 0.0) {
						over = fmod (over, wrap_len);
					}
					v->pos = (double)(start_f + xfade) + over;
				} else {
					v->active = 0;
				}
			}
		}
	}
}

/* --------------------------------------------------------------------------
 * LV2 callbacks
 * -------------------------------------------------------------------------- */

static LV2_Handle
instantiate (const LV2_Descriptor*     descriptor,
             double                    rate,
             const char*               bundle_path,
             const LV2_Feature* const* features)
{
	(void)descriptor;
	(void)bundle_path;

	HxSampler* self = (HxSampler*)calloc (1, sizeof (HxSampler));
	if (!self) {
		return NULL;
	}

	self->sr = (rate > 0.0) ? rate : 48000.0;

	if (features) {
		for (int i = 0; features[i]; ++i) {
			if (!strcmp (features[i]->URI, LV2_URID__map)) {
				self->map = (LV2_URID_Map*)features[i]->data;
			} else if (!strcmp (features[i]->URI, LV2_WORKER__schedule)) {
				self->schedule = (LV2_Worker_Schedule*)features[i]->data;
			}
		}
	}

	if (!self->map || !self->schedule) {
		free (self);
		return NULL;
	}

	lv2_atom_forge_init (&self->forge, self->map);

	self->atom_Blank     = self->map->map (self->map->handle, LV2_ATOM__Blank);
	self->atom_Object    = self->map->map (self->map->handle, LV2_ATOM__Object);
	self->atom_Path      = self->map->map (self->map->handle, LV2_ATOM__Path);
	self->atom_String    = self->map->map (self->map->handle, LV2_ATOM__String);
	self->atom_URID      = self->map->map (self->map->handle, LV2_ATOM__URID);
	self->midi_MidiEvent = self->map->map (self->map->handle, LV2_MIDI__MidiEvent);
	self->patch_Get      = self->map->map (self->map->handle, LV2_PATCH__Get);
	self->patch_Set      = self->map->map (self->map->handle, LV2_PATCH__Set);
	self->patch_property = self->map->map (self->map->handle, LV2_PATCH__property);
	self->patch_value    = self->map->map (self->map->handle, LV2_PATCH__value);
	self->hx_sample      = self->map->map (self->map->handle, HX_SAMPLER_SAMPLE_URI);

	return (LV2_Handle)self;
}

static void
connect_port (LV2_Handle instance, uint32_t port, void* data)
{
	HxSampler* self = (HxSampler*)instance;
	switch (port) {
	case PORT_CONTROL:   self->control     = (const LV2_Atom_Sequence*)data; break;
	case PORT_NOTIFY:    self->notify      = (LV2_Atom_Sequence*)data; break;
	case PORT_OUT_L:     self->out_l       = (float*)data; break;
	case PORT_OUT_R:     self->out_r       = (float*)data; break;
	case PORT_ROOT_NOTE: self->p_root_note = (const float*)data; break;
	case PORT_START:     self->p_start     = (const float*)data; break;
	case PORT_END:       self->p_end       = (const float*)data; break;
	case PORT_LOOP:      self->p_loop      = (const float*)data; break;
	case PORT_ATTACK:    self->p_attack    = (const float*)data; break;
	case PORT_RELEASE:   self->p_release   = (const float*)data; break;
	case PORT_GAIN:      self->p_gain      = (const float*)data; break;
	case PORT_ONE_SHOT:  self->p_one_shot  = (const float*)data; break;
	default: break;
	}
}

static void
activate (LV2_Handle instance)
{
	HxSampler* self = (HxSampler*)instance;
	for (int i = 0; i < HX_MAX_VOICES; ++i) {
		self->voices[i].active = 0;
	}
}

static void
run (LV2_Handle instance, uint32_t n_samples)
{
	HxSampler* self = (HxSampler*)instance;

	if (!self->out_l || !self->out_r) {
		return;
	}

	memset (self->out_l, 0, n_samples * sizeof (float));
	memset (self->out_r, 0, n_samples * sizeof (float));

	int   root_note  = self->p_root_note ? (int)lrintf (*self->p_root_note) : 60;
	float start_norm = self->p_start     ? *self->p_start : 0.0f;
	float end_norm   = self->p_end       ? *self->p_end : 1.0f;
	int   loop_on    = (self->p_loop     && *self->p_loop >= 0.5f) ? 1 : 0;
	float attack_ms  = self->p_attack    ? *self->p_attack : 0.0f;
	float release_ms = self->p_release   ? *self->p_release : 0.0f;
	float gain_db    = self->p_gain      ? *self->p_gain : 0.0f;
	int   one_shot   = (self->p_one_shot && *self->p_one_shot >= 0.5f) ? 1 : 0;

	if (start_norm < 0.0f) start_norm = 0.0f;
	if (start_norm > 1.0f) start_norm = 1.0f;
	if (end_norm < 0.0f)   end_norm   = 0.0f;
	if (end_norm > 1.0f)   end_norm   = 1.0f;
	if (attack_ms < 0.0f)  attack_ms  = 0.0f;
	if (release_ms < 0.0f) release_ms = 0.0f;

	float lin_gain;
	if (gain_db == 0.0f) {
		lin_gain = 1.0f;
	} else if (gain_db <= -70.0f) {
		lin_gain = 0.0f;
	} else {
		lin_gain = powf (10.0f, gain_db / 20.0f);
	}

	uint32_t start_f = 0;
	uint32_t end_f   = 0;
	if (self->sample && self->sample->frames > 0) {
		start_f = (uint32_t)floor ((double)start_norm * (double)self->sample->frames);
		end_f   = (uint32_t)floor ((double)end_norm * (double)self->sample->frames);
		if (end_f > self->sample->frames) {
			end_f = self->sample->frames;
		}
	}

	/* prepare notify output sequence */
	LV2_Atom_Forge_Frame notify_frame;
	int                  has_notify = 0;
	if (self->notify) {
		const uint32_t cap = self->notify->atom.size;
		if (cap >= sizeof (LV2_Atom_Sequence)) {
			lv2_atom_forge_set_buffer (&self->forge, (uint8_t*)self->notify, cap);
			lv2_atom_forge_sequence_head (&self->forge, &notify_frame, 0);
			has_notify = 1;
		}
	}

	uint32_t frame_idx = 0;

	if (self->control) {
		LV2_ATOM_SEQUENCE_FOREACH (self->control, ev) {
			uint32_t ev_frame = (ev->time.frames < 0) ? 0 : (uint32_t)ev->time.frames;
			if (ev_frame > n_samples) {
				ev_frame = n_samples;
			}

			if (ev_frame > frame_idx) {
				render_span (self, frame_idx, ev_frame, root_note, start_f, end_f,
				             loop_on, one_shot, attack_ms, release_ms, lin_gain);
				frame_idx = ev_frame;
			}

			if (ev->body.type == self->midi_MidiEvent) {
				const uint8_t* msg = (const uint8_t*)(ev + 1);
				if (ev->body.size >= 3) {
					uint8_t status = msg[0] & 0xF0;
					if (status == 0x90 && msg[2] > 0) {
						trigger_note_on (self, msg[1] & 0x7F, msg[2] & 0x7F, start_f, attack_ms);
					} else if (status == 0x80 || (status == 0x90 && msg[2] == 0)) {
						trigger_note_off (self, msg[1] & 0x7F, one_shot);
					} else if (status == 0xB0 && (msg[1] == 120 || msg[1] == 123)) {
						for (int i = 0; i < HX_MAX_VOICES; ++i) {
							self->voices[i].active = 0;
						}
					}
				}
			} else if (ev->body.type == self->atom_Object || ev->body.type == self->atom_Blank) {
				const LV2_Atom_Object* obj = (const LV2_Atom_Object*)&ev->body;
				if (obj->body.otype == self->patch_Set) {
					const LV2_Atom* prop = NULL;
					const LV2_Atom* val  = NULL;
					lv2_atom_object_get (obj,
					                     self->patch_property, &prop,
					                     self->patch_value, &val,
					                     0);
					if (prop && prop->type == self->atom_URID &&
					    ((const LV2_Atom_URID*)prop)->body == self->hx_sample &&
					    val && (val->type == self->atom_Path || val->type == self->atom_String)) {
						const char* path = (const char*)LV2_ATOM_BODY_CONST (val);
						WorkMsg     wmsg;
						memset (&wmsg, 0, sizeof (wmsg));
						wmsg.type = CMD_LOAD;
						strncpy (wmsg.path, path, HX_MAX_PATH - 1);
						self->schedule->schedule_work (self->schedule->handle, sizeof (wmsg), &wmsg);
					}
				} else if (obj->body.otype == self->patch_Get) {
					self->inform_ui = 1;
				}
			}
		}
	}

	if (frame_idx < n_samples) {
		render_span (self, frame_idx, n_samples, root_note, start_f, end_f,
		             loop_on, one_shot, attack_ms, release_ms, lin_gain);
	}

	if (has_notify) {
		if (self->inform_ui && self->current_path[0]) {
			LV2_Atom_Forge_Frame obj_frame;
			lv2_atom_forge_frame_time (&self->forge, 0);
			lv2_atom_forge_object (&self->forge, &obj_frame, 0, self->patch_Set);
			lv2_atom_forge_key (&self->forge, self->patch_property);
			lv2_atom_forge_urid (&self->forge, self->hx_sample);
			lv2_atom_forge_key (&self->forge, self->patch_value);
			lv2_atom_forge_path (&self->forge, self->current_path, (uint32_t)strlen (self->current_path));
			lv2_atom_forge_pop (&self->forge, &obj_frame);
			self->inform_ui = 0;
		}
		lv2_atom_forge_pop (&self->forge, &notify_frame);
	}
}

static void
deactivate (LV2_Handle instance)
{
	(void)instance;
}

static void
cleanup (LV2_Handle instance)
{
	HxSampler* self = (HxSampler*)instance;
	free_sample_buf (self->sample);
	free (self);
}

static const void*
extension_data (const char* uri)
{
	if (!strcmp (uri, LV2_WORKER__interface)) {
		return &worker_iface;
	}
	if (!strcmp (uri, LV2_STATE__interface)) {
		return &state_iface;
	}
	return NULL;
}

static const LV2_Descriptor descriptor = {
	HX_SAMPLER_URI,
	instantiate,
	connect_port,
	activate,
	run,
	deactivate,
	cleanup,
	extension_data
};

LV2_SYMBOL_EXPORT
const LV2_Descriptor*
lv2_descriptor (uint32_t index)
{
	return (index == 0) ? &descriptor : NULL;
}
