/*
 * HypnoMix Looper: Track-Insert Stereo Audio Looper LV2 plugin.
 * Preallocated 30s stereo ring + O(1) generation-tagged Undo buffer in instantiate().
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
#include <lv2/core/lv2.h>
#else
#include <lv2/lv2plug.in/ns/lv2core/lv2.h>
#endif

#define HXL_URI     "urn:hypnomix:looper"
#define HXL_MAX_SEC 30.0

typedef enum {
	HXL_STATE = 0,
	HXL_REVERSE,
	HXL_SPEED,
	HXL_FEEDBACK,
	HXL_MIX,
	HXL_ENABLE,
	HXL_LOOP_SEC,
	HXL_PHASE,
	HXL_STATE_OUT,
	HXL_IN_L,
	HXL_IN_R,
	HXL_OUT_L,
	HXL_OUT_R,
	HXL_N_PORTS
} PortIndex;

enum {
	LP_STOP    = 0,
	LP_RECORD  = 1,
	LP_PLAY    = 2,
	LP_OVERDUB = 3,
	LP_CLEAR   = 4,
	LP_UNDO    = 5
};

typedef struct {
	float*    port[HXL_N_PORTS];
	double    sr;
	uint32_t  max_frames;

	/* Preallocated in instantiate() — zero RT malloc */
	float*    buf[2];
	float*    undo_buf[2];
	uint32_t* od_gen;

	int       cur_state;
	int       last_req;
	uint32_t  loop_len;
	double    play_pos;

	uint32_t  cur_gen;
	bool      has_undo;
	bool      undone;
} HxLooper;

static inline float clampf(float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static inline float sanitizef(float v)
{
	if (!(v == v) || !isfinite(v) || fabsf(v) < 1e-25f) return 0.0f;
	return v;
}

static inline float active_sample(const HxLooper* self, int ch, uint32_t idx)
{
	if (self->undone && self->cur_gen > 0 && self->od_gen[idx] == self->cur_gen) {
		return self->undo_buf[ch][idx];
	}
	return self->buf[ch][idx];
}

static inline float read_loop_interp(const HxLooper* self, int ch, double pos)
{
	if (self->loop_len == 0) return 0.0f;
	double len = (double)self->loop_len;
	pos = fmod(pos, len);
	if (pos < 0.0) pos += len;

	uint32_t i0 = (uint32_t)pos;
	if (i0 >= self->loop_len) i0 = 0;
	float frac = (float)(pos - (double)i0);
	if (frac < 1e-6f) return active_sample(self, ch, i0);

	uint32_t i1 = (i0 + 1 < self->loop_len) ? (i0 + 1) : 0;
	float s0 = active_sample(self, ch, i0);
	float s1 = active_sample(self, ch, i1);
	return s0 + frac * (s1 - s0);
}

static LV2_Handle instantiate(const LV2_Descriptor* desc, double rate,
                              const char* bundle_path, const LV2_Feature* const* features)
{
	(void)desc; (void)bundle_path; (void)features;
	HxLooper* self = (HxLooper*)calloc(1, sizeof(HxLooper));
	if (!self) return NULL;
	self->sr = rate > 0.0 ? rate : 48000.0;
	self->max_frames = (uint32_t)(HXL_MAX_SEC * self->sr);
	if (self->max_frames < 4096) self->max_frames = 4096;

	self->buf[0]      = (float*)calloc(self->max_frames, sizeof(float));
	self->buf[1]      = (float*)calloc(self->max_frames, sizeof(float));
	self->undo_buf[0] = (float*)calloc(self->max_frames, sizeof(float));
	self->undo_buf[1] = (float*)calloc(self->max_frames, sizeof(float));
	self->od_gen      = (uint32_t*)calloc(self->max_frames, sizeof(uint32_t));
	if (!self->buf[0] || !self->buf[1] || !self->undo_buf[0] || !self->undo_buf[1] || !self->od_gen) {
		free(self->buf[0]); free(self->buf[1]);
		free(self->undo_buf[0]); free(self->undo_buf[1]);
		free(self->od_gen);
		free(self);
		return NULL;
	}
	self->cur_state = LP_STOP;
	self->last_req  = LP_STOP;
	return (LV2_Handle)self;
}

static void connect_port(LV2_Handle instance, uint32_t port, void* data)
{
	HxLooper* self = (HxLooper*)instance;
	if (port < HXL_N_PORTS) self->port[port] = (float*)data;
}

static void activate(LV2_Handle instance)
{
	HxLooper* self = (HxLooper*)instance;
	self->cur_state = LP_STOP;
	self->last_req  = LP_STOP;
	self->loop_len  = 0;
	self->play_pos  = 0.0;
	self->cur_gen   = 0;
	self->has_undo  = false;
	self->undone    = false;
}

static void handle_state_change(HxLooper* self, int req)
{
	if (req == self->last_req) return;
	self->last_req = req;

	switch (req) {
	case LP_STOP:
		self->cur_state = LP_STOP;
		break;
	case LP_RECORD:
		self->loop_len  = 0;
		self->play_pos  = 0.0;
		self->has_undo  = false;
		self->undone    = false;
		self->cur_state = LP_RECORD;
		break;
	case LP_PLAY:
		if (self->cur_state == LP_RECORD && self->loop_len > 0) {
			/* Apply subtle 32-sample loop boundary crossfade to eliminate wrap click */
			uint32_t xf = self->loop_len > 128 ? 32 : (self->loop_len / 4);
			for (uint32_t k = 0; k < xf; ++k) {
				float a = (float)k / (float)xf;
				self->buf[0][k] *= a;
				self->buf[1][k] *= a;
				uint32_t tail = self->loop_len - 1 - k;
				self->buf[0][tail] *= a;
				self->buf[1][tail] *= a;
			}
			self->play_pos = 0.0;
		}
		self->cur_state = (self->loop_len > 0) ? LP_PLAY : LP_STOP;
		break;
	case LP_OVERDUB:
		if (self->loop_len > 0) {
			if (self->undone && self->cur_gen > 0) {
				/* Materialize undone samples before starting a new overdub layer */
				for (uint32_t i = 0; i < self->loop_len; ++i) {
					if (self->od_gen[i] == self->cur_gen) {
						self->buf[0][i] = self->undo_buf[0][i];
						self->buf[1][i] = self->undo_buf[1][i];
					}
				}
				self->undone = false;
			}
			self->cur_gen++;
			if (self->cur_gen == 0) {
				memset(self->od_gen, 0, self->loop_len * sizeof(uint32_t));
				self->cur_gen = 1;
			}
			self->has_undo = true;
			self->cur_state = LP_OVERDUB;
		} else {
			/* Overdub on empty loop acts as Record */
			self->loop_len  = 0;
			self->play_pos  = 0.0;
			self->has_undo  = false;
			self->undone    = false;
			self->cur_state = LP_RECORD;
		}
		break;
	case LP_CLEAR:
		self->loop_len  = 0;
		self->play_pos  = 0.0;
		self->has_undo  = false;
		self->undone    = false;
		self->cur_state = LP_STOP;
		break;
	case LP_UNDO:
		if (self->has_undo && self->loop_len > 0) {
			self->undone = !self->undone;
		}
		self->cur_state = (self->loop_len > 0) ? LP_PLAY : LP_STOP;
		break;
	default:
		break;
	}
}

static void run(LV2_Handle instance, uint32_t n_samples)
{
	HxLooper* self = (HxLooper*)instance;
	float* const* P = self->port;
	const float* in_l = P[HXL_IN_L];
	const float* in_r = P[HXL_IN_R];
	float* out_l = P[HXL_OUT_L];
	float* out_r = P[HXL_OUT_R];
	if (!in_l || !in_r || !out_l || !out_r) return;

	const bool enabled = !P[HXL_ENABLE] || (*P[HXL_ENABLE] > 0.5f);
	if (!enabled) {
		if (out_l != in_l) memcpy(out_l, in_l, n_samples * sizeof(float));
		if (out_r != in_r) memcpy(out_r, in_r, n_samples * sizeof(float));
		return;
	}

	const int req = P[HXL_STATE] ? (int)lrintf(clampf(*P[HXL_STATE], 0.f, 5.f)) : LP_STOP;
	handle_state_change(self, req);

	const bool  rev      = P[HXL_REVERSE] && (*P[HXL_REVERSE] > 0.5f);
	const int   spd_idx  = P[HXL_SPEED] ? (int)lrintf(clampf(*P[HXL_SPEED], 0.f, 2.f)) : 1;
	const double spd     = (spd_idx == 0) ? 0.5 : (spd_idx == 2 ? 2.0 : 1.0);
	const float fb       = P[HXL_FEEDBACK] ? clampf(*P[HXL_FEEDBACK] * 0.01f, 0.0f, 1.0f) : 1.0f;
	const float mix      = P[HXL_MIX] ? clampf(*P[HXL_MIX] * 0.01f, 0.0f, 1.0f) : 1.0f;

	for (uint32_t i = 0; i < n_samples; ++i) {
		float xl = sanitizef(in_l[i]);
		float xr = sanitizef(in_r[i]);

		if (self->cur_state == LP_RECORD) {
			if (self->loop_len < self->max_frames) {
				uint32_t idx = self->loop_len++;
				self->buf[0][idx] = xl;
				self->buf[1][idx] = xr;
				self->od_gen[idx] = 0;
				self->play_pos = (double)self->loop_len;
			} else {
				/* Max 30s reached: switch seamlessly to Play */
				self->play_pos = 0.0;
				self->cur_state = LP_PLAY;
			}
			out_l[i] = xl;
			out_r[i] = xr;
		} else if ((self->cur_state == LP_PLAY || self->cur_state == LP_OVERDUB) && self->loop_len > 0) {
			float ll = read_loop_interp(self, 0, self->play_pos);
			float lr = read_loop_interp(self, 1, self->play_pos);

			if (self->cur_state == LP_OVERDUB) {
				uint32_t wi = (uint32_t)self->play_pos;
				if (wi >= self->loop_len) wi = 0;
				if (self->od_gen[wi] != self->cur_gen) {
					self->undo_buf[0][wi] = self->buf[0][wi];
					self->undo_buf[1][wi] = self->buf[1][wi];
					self->od_gen[wi] = self->cur_gen;
				}
				float nl = sanitizef(self->buf[0][wi] * fb + xl);
				float nr = sanitizef(self->buf[1][wi] * fb + xr);
				/* Soft guard against runaway overdub buildup */
				if (fabsf(nl) > 1.5f) nl = 1.5f * tanhf(nl / 1.5f);
				if (fabsf(nr) > 1.5f) nr = 1.5f * tanhf(nr / 1.5f);
				self->buf[0][wi] = nl;
				self->buf[1][wi] = nr;
				ll = nl;
				lr = nr;
			}

			out_l[i] = sanitizef(xl * (1.0f - mix) + ll * mix);
			out_r[i] = sanitizef(xr * (1.0f - mix) + lr * mix);

			self->play_pos += rev ? -spd : spd;
			double len = (double)self->loop_len;
			while (self->play_pos >= len) self->play_pos -= len;
			while (self->play_pos < 0.0)  self->play_pos += len;
		} else {
			/* Stop / Empty: transparent pass-through */
			out_l[i] = xl;
			out_r[i] = xr;
		}
	}

	if (P[HXL_LOOP_SEC])  *P[HXL_LOOP_SEC]  = (float)((double)self->loop_len / self->sr);
	if (P[HXL_PHASE])     *P[HXL_PHASE]     = (self->loop_len > 0) ? clampf((float)(self->play_pos / (double)self->loop_len), 0.0f, 1.0f) : 0.0f;
	if (P[HXL_STATE_OUT]) *P[HXL_STATE_OUT] = (float)self->cur_state;
}

static void cleanup(LV2_Handle instance)
{
	HxLooper* self = (HxLooper*)instance;
	if (!self) return;
	free(self->buf[0]);
	free(self->buf[1]);
	free(self->undo_buf[0]);
	free(self->undo_buf[1]);
	free(self->od_gen);
	free(self);
}

static const void* extension_data(const char* uri)
{
	(void)uri;
	return NULL;
}

static const LV2_Descriptor descriptor = {
	HXL_URI,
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
