/*
 * HypnoMix Conv: Zero-Latency Hybrid Convolution Reverb LV2 plugin.
 * Uniform Partitioned Overlap-Save (UPOLS) FFT convolution + direct partition-0 head
 * + built-in synthetic Room/Hall/Plate/Spring IRs + LV2 Worker WAV IR loader
 * + Hybrid 4-line Hadamard FDN algorithmic reverb blend.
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
#include <sndfile.h>

#ifdef HAVE_LV2_1_18_6
#include <lv2/atom/atom.h>
#include <lv2/atom/forge.h>
#include <lv2/atom/util.h>
#include <lv2/core/lv2.h>
#include <lv2/patch/patch.h>
#include <lv2/state/state.h>
#include <lv2/urid/urid.h>
#include <lv2/worker/worker.h>
#else
#include <lv2/lv2plug.in/ns/ext/atom/atom.h>
#include <lv2/lv2plug.in/ns/ext/atom/forge.h>
#include <lv2/lv2plug.in/ns/ext/atom/util.h>
#include <lv2/lv2plug.in/ns/ext/patch/patch.h>
#include <lv2/lv2plug.in/ns/ext/state/state.h>
#include <lv2/lv2plug.in/ns/ext/urid/urid.h>
#include <lv2/lv2plug.in/ns/ext/worker/worker.h>
#include <lv2/lv2plug.in/ns/lv2core/lv2.h>
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define HXC_URI        "urn:hypnomix:conv"
#define HXC_IR_URI     "urn:hypnomix:conv:ir"
#define HXC_MAX_PATH   1024

#define HXC_BLK        256
#define HXC_FFT_N      512
#define HXC_BINS       (HXC_FFT_N / 2 + 1) /* 257 */
#define HXC_MAX_PARTS  384                 /* ~2.05 s @ 48 kHz */
#define HXC_NUM_SYNTH  4

typedef enum {
	HXC_CONTROL = 0,
	HXC_NOTIFY,
	HXC_IR_TYPE,
	HXC_PREDELAY,
	HXC_DECAY,
	HXC_LOW_CUT,
	HXC_HIGH_CUT,
	HXC_WIDTH,
	HXC_ALGO_BLEND,
	HXC_MIX,
	HXC_ENABLE,
	HXC_IN_L,
	HXC_IN_R,
	HXC_OUT_L,
	HXC_OUT_R,
	HXC_N_PORTS
} PortIndex;

enum {
	HXC_IR_ROOM   = 0,
	HXC_IR_HALL   = 1,
	HXC_IR_PLATE  = 2,
	HXC_IR_SPRING = 3,
	HXC_IR_CUSTOM = 4
};

enum {
	HXC_CMD_LOAD = 1,
	HXC_CMD_FREE = 2
};

typedef struct {
	float head[2][HXC_BLK];                  /* partition 0 direct FIR taps */
	float* spec_re[2];                       /* [num_tail_parts * HXC_BINS] */
	float* spec_im[2];
	int    num_tail_parts;                   /* partitions 1..num_tail_parts */
	char   path[HXC_MAX_PATH];
} HxConvIr;

typedef struct {
	int       type;
	char      path[HXC_MAX_PATH];
	HxConvIr* ir;
} ConvWorkMsg;

typedef struct {
	double b0, b1, b2, a1, a2;
	double z1, z2;
} Biquad;

typedef struct {
	float*   buf;
	uint32_t mask;
	uint32_t wr;
} RingBuf;

typedef struct {
	const LV2_Atom_Sequence* control;
	LV2_Atom_Sequence*       notify;
	float*                   port[HXC_N_PORTS];

	LV2_URID_Map*        map;
	LV2_Worker_Schedule* schedule;
	LV2_Atom_Forge       forge;
	LV2_URID u_patch_set;
	LV2_URID u_patch_get;
	LV2_URID u_patch_property;
	LV2_URID u_patch_value;
	LV2_URID u_atom_path;
	LV2_URID u_atom_string;
	LV2_URID u_atom_urid;
	LV2_URID u_ir;

	double sr;

	/* Precomputed synthetic IRs + optional custom IR */
	HxConvIr* synth_ir[HXC_NUM_SYNTH];
	HxConvIr* custom_ir;
	char      pending_path[HXC_MAX_PATH];
	char      loaded_path[HXC_MAX_PATH];
	int       inform;

	/* Zero-latency UPOLS runtime state (allocated in instantiate) */
	float    td_ring[2][HXC_BLK];
	uint32_t td_wr;
	float    in_prev[2][HXC_BLK];
	float    in_cur[2][HXC_BLK];
	float    tail_out[2][HXC_BLK];
	uint32_t blk_pos;

	float*   fdl_re[2]; /* [HXC_MAX_PARTS * HXC_BINS] */
	float*   fdl_im[2];
	int      fdl_pos;

	/* FFT scratch (no RT malloc) */
	float    fft_re[HXC_FFT_N];
	float    fft_im[HXC_FFT_N];
	float    acc_re[HXC_BINS];
	float    acc_im[HXC_BINS];

	/* Pre-delay */
	RingBuf  predelay[2];

	/* Wet filters */
	Biquad   hpf[2];
	Biquad   lpf[2];
	float    last_hpf;
	float    last_lpf;

	/* Hybrid 4-line Hadamard FDN */
	RingBuf  fdn[4];
	uint32_t fdn_len[4];
	float    fdn_damp[4];

	float    mix_s;
	bool     initialized;
} HxConv;

static inline float clampf(float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static inline float sanitizef(float v)
{
	if (!(v == v) || !isfinite(v) || fabsf(v) < 1e-25f) return 0.0f;
	return v;
}

/* Radix-2 in-place Cooley-Tukey FFT (N = HXC_FFT_N = 512) */
static void fft_512(float* re, float* im, int inverse)
{
	const int N = HXC_FFT_N;
	for (int i = 1, j = 0; i < N; ++i) {
		int bit = N >> 1;
		for (; j & bit; bit >>= 1) j ^= bit;
		j ^= bit;
		if (i < j) {
			float tr = re[i]; re[i] = re[j]; re[j] = tr;
			float ti = im[i]; im[i] = im[j]; im[j] = ti;
		}
	}
	for (int len = 2; len <= N; len <<= 1) {
		double ang = (inverse ? 2.0 : -2.0) * M_PI / (double)len;
		float wlen_r = (float)cos(ang);
		float wlen_i = (float)sin(ang);
		int half = len >> 1;
		for (int i = 0; i < N; i += len) {
			float wr = 1.0f, wi = 0.0f;
			for (int j = 0; j < half; ++j) {
				int u = i + j;
				int v = u + half;
				float vr = re[v] * wr - im[v] * wi;
				float vi = re[v] * wi + im[v] * wr;
				re[v] = re[u] - vr;
				im[v] = im[u] - vi;
				re[u] += vr;
				im[u] += vi;
				float nwr = wr * wlen_r - wi * wlen_i;
				wi = wr * wlen_i + wi * wlen_r;
				wr = nwr;
			}
		}
	}
	if (inverse) {
		float inv_n = 1.0f / (float)N;
		for (int i = 0; i < N; ++i) {
			re[i] *= inv_n;
			im[i] *= inv_n;
		}
	}
}

static void ir_free(HxConvIr* ir)
{
	if (!ir) return;
	free(ir->spec_re[0]);
	free(ir->spec_re[1]);
	free(ir->spec_im[0]);
	free(ir->spec_im[1]);
	free(ir);
}

/* Build partitioned HxConvIr from stereo float time-domain IR (called off audio thread only) */
static HxConvIr* ir_build_from_pcm(const float* l, const float* r, uint32_t frames, const char* path)
{
	if (!l || !r || frames == 0) return NULL;
	uint32_t max_frames = (uint32_t)(HXC_MAX_PARTS * HXC_BLK);
	if (frames > max_frames) frames = max_frames;

	int total_parts = (int)((frames + HXC_BLK - 1) / HXC_BLK);
	if (total_parts < 1) total_parts = 1;
	if (total_parts > HXC_MAX_PARTS) total_parts = HXC_MAX_PARTS;
	int tail_parts = total_parts - 1;

	HxConvIr* ir = (HxConvIr*)calloc(1, sizeof(HxConvIr));
	if (!ir) return NULL;
	ir->num_tail_parts = tail_parts;
	if (path) {
		strncpy(ir->path, path, HXC_MAX_PATH - 1);
		ir->path[HXC_MAX_PATH - 1] = '\0';
	}

	/* Normalize IR energy so wet output stays musically balanced */
	double energy = 0.0;
	for (uint32_t i = 0; i < frames; ++i) {
		energy += 0.5 * ((double)l[i] * (double)l[i] + (double)r[i] * (double)r[i]);
	}
	float norm = (energy > 1e-9) ? (float)(0.65 / sqrt(energy)) : 1.0f;
	if (norm > 4.0f) norm = 4.0f;

	for (uint32_t i = 0; i < HXC_BLK; ++i) {
		ir->head[0][i] = (i < frames) ? (l[i] * norm) : 0.0f;
		ir->head[1][i] = (i < frames) ? (r[i] * norm) : 0.0f;
	}

	if (tail_parts > 0) {
		size_t sz = (size_t)tail_parts * HXC_BINS;
		for (int c = 0; c < 2; ++c) {
			ir->spec_re[c] = (float*)calloc(sz, sizeof(float));
			ir->spec_im[c] = (float*)calloc(sz, sizeof(float));
			if (!ir->spec_re[c] || !ir->spec_im[c]) {
				ir_free(ir);
				return NULL;
			}
		}

		float tre[HXC_FFT_N];
		float tim[HXC_FFT_N];
		const float* src[2] = { l, r };
		for (int p = 0; p < tail_parts; ++p) {
			uint32_t offset = (uint32_t)(p + 1) * HXC_BLK;
			for (int c = 0; c < 2; ++c) {
				memset(tre, 0, sizeof(tre));
				memset(tim, 0, sizeof(tim));
				for (uint32_t i = 0; i < HXC_BLK; ++i) {
					uint32_t idx = offset + i;
					if (idx < frames) {
						float fade = 1.0f;
						if (frames == max_frames && idx + 512 > frames) {
							fade = (float)(frames - idx) / 512.0f;
						}
						tre[i] = src[c][idx] * norm * fade;
					}
				}
				fft_512(tre, tim, 0);
				memcpy(&ir->spec_re[c][(size_t)p * HXC_BINS], tre, HXC_BINS * sizeof(float));
				memcpy(&ir->spec_im[c][(size_t)p * HXC_BINS], tim, HXC_BINS * sizeof(float));
			}
		}
	}
	return ir;
}

static inline float prng_uni(uint32_t* s)
{
	*s = (*s) * 1664525u + 1013904223u;
	return ((float)((*s) >> 8) * (1.0f / 8388608.0f)) - 1.0f;
}

static HxConvIr* ir_generate_synth(int ir_type, double sr)
{
	double dur_s = 0.6;
	double rt60_s = 0.55;
	float lp_alpha = 0.25f;
	switch (ir_type) {
	case HXC_IR_ROOM:   dur_s = 0.65; rt60_s = 0.55; lp_alpha = 0.30f; break;
	case HXC_IR_HALL:   dur_s = 1.95; rt60_s = 1.85; lp_alpha = 0.20f; break;
	case HXC_IR_PLATE:  dur_s = 1.45; rt60_s = 1.35; lp_alpha = 0.55f; break;
	case HXC_IR_SPRING: dur_s = 1.05; rt60_s = 0.95; lp_alpha = 0.38f; break;
	default: break;
	}

	uint32_t frames = (uint32_t)(dur_s * sr);
	uint32_t max_frames = (uint32_t)(HXC_MAX_PARTS * HXC_BLK);
	if (frames > max_frames) frames = max_frames;
	if (frames < HXC_BLK) frames = HXC_BLK;

	float* l = (float*)calloc(frames, sizeof(float));
	float* r = (float*)calloc(frames, sizeof(float));
	if (!l || !r) {
		free(l); free(r);
		return NULL;
	}

	uint32_t seed_l = 0x12345678u + (uint32_t)ir_type * 9973u;
	uint32_t seed_r = 0x87654321u + (uint32_t)ir_type * 13109u;
	float lp_l = 0.0f, lp_r = 0.0f;
	double decay_k = -6.907755278982137 / (rt60_s * sr); /* ln(1e-3) */

	for (uint32_t i = 0; i < frames; ++i) {
		double t = (double)i / sr;
		float env = (float)exp(decay_k * (double)i);
		/* Smooth attack envelope for Hall/Room, instant for Plate */
		if (ir_type == HXC_IR_HALL && t < 0.018) env *= (float)(t / 0.018);
		else if (ir_type == HXC_IR_ROOM && t < 0.004) env *= (float)(t / 0.004);

		float nl = prng_uni(&seed_l);
		float nr = prng_uni(&seed_r);

		/* Progressive damping with time */
		float a = clampf(lp_alpha * (1.0f - 0.6f * (float)(i) / (float)frames), 0.04f, 0.95f);
		lp_l += a * (nl - lp_l);
		lp_r += a * (nr - lp_r);

		if (ir_type == HXC_IR_SPRING) {
			/* Dispersive resonant spring bounce */
			float mod = 0.6f + 0.4f * sinf((float)(2.0 * M_PI * (340.0 * t + 140.0 * t * t)));
			l[i] = lp_l * env * mod;
			r[i] = lp_r * env * mod;
		} else {
			l[i] = lp_l * env;
			r[i] = lp_r * env;
		}
	}

	/* Early reflection taps for Room/Hall */
	if (ir_type == HXC_IR_ROOM || ir_type == HXC_IR_HALL) {
		const double er_ms[6] = { 4.3, 9.7, 15.1, 22.8, 31.4, 41.2 };
		const float  er_g[6]  = { 0.85f, -0.68f, 0.54f, -0.45f, 0.36f, -0.28f };
		double scale = (ir_type == HXC_IR_HALL) ? 1.5 : 0.7;
		for (int k = 0; k < 6; ++k) {
			uint32_t idx_l = (uint32_t)(er_ms[k] * scale * 0.001 * sr);
			uint32_t idx_r = (uint32_t)((er_ms[k] * scale + 1.3) * 0.001 * sr);
			if (idx_l < frames) l[idx_l] += er_g[k];
			if (idx_r < frames) r[idx_r] += er_g[k] * ((k & 1) ? -1.0f : 1.0f);
		}
	} else if (ir_type == HXC_IR_PLATE) {
		l[0] += 0.35f;
		r[1] += 0.35f;
	}

	HxConvIr* ir = ir_build_from_pcm(l, r, frames, "");
	free(l);
	free(r);
	return ir;
}

static HxConvIr* ir_load_wav(const char* path, double target_sr)
{
	if (!path || !path[0]) return NULL;
	SF_INFO info;
	memset(&info, 0, sizeof(info));
	SNDFILE* sf = sf_open(path, SFM_READ, &info);
	if (!sf) return NULL;
	if (info.frames <= 0 || info.channels <= 0 || info.frames > (sf_count_t)(1u << 24)) {
		sf_close(sf);
		return NULL;
	}
	uint32_t src_frames = (uint32_t)info.frames;
	int ch = info.channels;
	float* interleaved = (float*)malloc((size_t)src_frames * (size_t)ch * sizeof(float));
	if (!interleaved) { sf_close(sf); return NULL; }
	sf_count_t got = sf_readf_float(sf, interleaved, (sf_count_t)src_frames);
	sf_close(sf);
	if (got <= 0) { free(interleaved); return NULL; }
	src_frames = (uint32_t)got;

	double src_sr = info.samplerate > 0 ? (double)info.samplerate : target_sr;
	uint32_t dst_frames = (uint32_t)llround((double)src_frames * (target_sr / src_sr));
	uint32_t max_frames = (uint32_t)(HXC_MAX_PARTS * HXC_BLK);
	if (dst_frames < 1) dst_frames = 1;
	if (dst_frames > max_frames) dst_frames = max_frames;

	float* l = (float*)calloc(dst_frames, sizeof(float));
	float* r = (float*)calloc(dst_frames, sizeof(float));
	if (!l || !r) { free(interleaved); free(l); free(r); return NULL; }

	double step = src_sr / target_sr;
	for (uint32_t i = 0; i < dst_frames; ++i) {
		double p = (double)i * step;
		uint32_t i0 = (uint32_t)p;
		if (i0 >= src_frames) i0 = src_frames - 1;
		uint32_t i1 = (i0 + 1 < src_frames) ? (i0 + 1) : i0;
		float f = (float)(p - (double)i0);
		float l0 = interleaved[(size_t)i0 * (size_t)ch];
		float l1 = interleaved[(size_t)i1 * (size_t)ch];
		float r0 = (ch >= 2) ? interleaved[(size_t)i0 * (size_t)ch + 1] : l0;
		float r1 = (ch >= 2) ? interleaved[(size_t)i1 * (size_t)ch + 1] : l1;
		l[i] = l0 + f * (l1 - l0);
		r[i] = r0 + f * (r1 - r0);
	}
	free(interleaved);
	HxConvIr* ir = ir_build_from_pcm(l, r, dst_frames, path);
	free(l);
	free(r);
	return ir;
}

static void biquad_set_hpf(Biquad* b, double fc, double sr)
{
	double f = fc < 10.0 ? 10.0 : (fc > 0.45 * sr ? 0.45 * sr : fc);
	double w0 = 2.0 * M_PI * f / sr;
	double cw = cos(w0), alpha = sin(w0) / 1.4142135623730951, a0 = 1.0 + alpha;
	b->b0 = (1.0 + cw) * 0.5 / a0;
	b->b1 = -(1.0 + cw) / a0;
	b->b2 = (1.0 + cw) * 0.5 / a0;
	b->a1 = (-2.0 * cw) / a0;
	b->a2 = (1.0 - alpha) / a0;
}

static void biquad_set_lpf(Biquad* b, double fc, double sr)
{
	double f = fc < 10.0 ? 10.0 : (fc > 0.45 * sr ? 0.45 * sr : fc);
	double w0 = 2.0 * M_PI * f / sr;
	double cw = cos(w0), alpha = sin(w0) / 1.4142135623730951, a0 = 1.0 + alpha;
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
	b->z1 = z1; b->z2 = z2;
	return (float)y;
}

static bool ring_alloc(RingBuf* rb, uint32_t min_len)
{
	uint32_t sz = 64;
	while (sz < min_len) sz <<= 1;
	rb->buf = (float*)calloc(sz, sizeof(float));
	if (!rb->buf) return false;
	rb->mask = sz - 1;
	rb->wr = 0;
	return true;
}

static LV2_Handle instantiate(const LV2_Descriptor* desc, double rate,
                              const char* bundle_path, const LV2_Feature* const* features)
{
	(void)desc; (void)bundle_path;
	HxConv* self = (HxConv*)calloc(1, sizeof(HxConv));
	if (!self) return NULL;
	self->sr = rate > 0.0 ? rate : 48000.0;

	for (int i = 0; features && features[i]; ++i) {
		if (!strcmp(features[i]->URI, LV2_URID__map))
			self->map = (LV2_URID_Map*)features[i]->data;
		else if (!strcmp(features[i]->URI, LV2_WORKER__schedule))
			self->schedule = (LV2_Worker_Schedule*)features[i]->data;
	}
	if (self->map) {
		self->u_patch_set      = self->map->map(self->map->handle, LV2_PATCH__Set);
		self->u_patch_get      = self->map->map(self->map->handle, LV2_PATCH__Get);
		self->u_patch_property = self->map->map(self->map->handle, LV2_PATCH__property);
		self->u_patch_value    = self->map->map(self->map->handle, LV2_PATCH__value);
		self->u_atom_path      = self->map->map(self->map->handle, LV2_ATOM__Path);
		self->u_atom_string    = self->map->map(self->map->handle, LV2_ATOM__String);
		self->u_atom_urid      = self->map->map(self->map->handle, LV2_ATOM__URID);
		self->u_ir             = self->map->map(self->map->handle, HXC_IR_URI);
		lv2_atom_forge_init(&self->forge, self->map);
	}

	size_t fdl_sz = (size_t)HXC_MAX_PARTS * HXC_BINS;
	for (int c = 0; c < 2; ++c) {
		self->fdl_re[c] = (float*)calloc(fdl_sz, sizeof(float));
		self->fdl_im[c] = (float*)calloc(fdl_sz, sizeof(float));
		if (!self->fdl_re[c] || !self->fdl_im[c] ||
		    !ring_alloc(&self->predelay[c], (uint32_t)(0.30 * self->sr) + 16)) {
			goto fail;
		}
	}

	/* 4 mutually-prime FDN delay lengths (~31, 43, 59, 73 ms) */
	const double fdn_ms[4] = { 31.1, 43.7, 58.9, 73.3 };
	for (int k = 0; k < 4; ++k) {
		uint32_t len = (uint32_t)(fdn_ms[k] * 0.001 * self->sr);
		if (len < 32) len = 32;
		self->fdn_len[k] = len;
		if (!ring_alloc(&self->fdn[k], len + 16)) goto fail;
	}

	/* Precompute all 4 synthetic IRs so switching is 100% zero-malloc in run() */
	for (int i = 0; i < HXC_NUM_SYNTH; ++i) {
		self->synth_ir[i] = ir_generate_synth(i, self->sr);
		if (!self->synth_ir[i]) goto fail;
	}
	return (LV2_Handle)self;

fail:
	for (int i = 0; i < HXC_NUM_SYNTH; ++i) ir_free(self->synth_ir[i]);
	for (int c = 0; c < 2; ++c) {
		free(self->fdl_re[c]); free(self->fdl_im[c]); free(self->predelay[c].buf);
	}
	for (int k = 0; k < 4; ++k) free(self->fdn[k].buf);
	free(self);
	return NULL;
}

static void connect_port(LV2_Handle instance, uint32_t port, void* data)
{
	HxConv* self = (HxConv*)instance;
	if (port == HXC_CONTROL)      self->control = (const LV2_Atom_Sequence*)data;
	else if (port == HXC_NOTIFY)  self->notify  = (LV2_Atom_Sequence*)data;
	else if (port < HXC_N_PORTS)  self->port[port] = (float*)data;
}

static void activate(LV2_Handle instance)
{
	HxConv* self = (HxConv*)instance;
	memset(self->td_ring, 0, sizeof(self->td_ring));
	memset(self->in_prev, 0, sizeof(self->in_prev));
	memset(self->in_cur, 0, sizeof(self->in_cur));
	memset(self->tail_out, 0, sizeof(self->tail_out));
	self->td_wr = 0;
	self->blk_pos = 0;
	self->fdl_pos = 0;
	size_t fdl_sz = (size_t)HXC_MAX_PARTS * HXC_BINS;
	for (int c = 0; c < 2; ++c) {
		memset(self->fdl_re[c], 0, fdl_sz * sizeof(float));
		memset(self->fdl_im[c], 0, fdl_sz * sizeof(float));
		memset(self->predelay[c].buf, 0, (self->predelay[c].mask + 1) * sizeof(float));
		self->predelay[c].wr = 0;
		self->hpf[c].z1 = self->hpf[c].z2 = 0.0;
		self->lpf[c].z1 = self->lpf[c].z2 = 0.0;
	}
	for (int k = 0; k < 4; ++k) {
		memset(self->fdn[k].buf, 0, (self->fdn[k].mask + 1) * sizeof(float));
		self->fdn[k].wr = 0;
		self->fdn_damp[k] = 0.0f;
	}
	self->last_hpf = 0.0f;
	self->last_lpf = 0.0f;
	self->initialized = false;
}

static void handle_patch_set(HxConv* self, const LV2_Atom_Object* obj)
{
	const LV2_Atom* prop = NULL;
	const LV2_Atom* val  = NULL;
	lv2_atom_object_get(obj, self->u_patch_property, &prop, self->u_patch_value, &val, 0);
	if (!prop || prop->type != self->u_atom_urid || !val) return;
	LV2_URID p = ((const LV2_Atom_URID*)prop)->body;
	if (p == self->u_ir && (val->type == self->u_atom_path || val->type == self->u_atom_string)) {
		const char* path = (const char*)LV2_ATOM_BODY_CONST(val);
		if (path && path[0]) {
			strncpy(self->pending_path, path, HXC_MAX_PATH - 1);
			self->pending_path[HXC_MAX_PATH - 1] = '\0';
			if (self->schedule) {
				ConvWorkMsg msg;
				memset(&msg, 0, sizeof(msg));
				msg.type = HXC_CMD_LOAD;
				strncpy(msg.path, path, HXC_MAX_PATH - 1);
				self->schedule->schedule_work(self->schedule->handle, sizeof(msg), &msg);
			}
		}
	}
}

static void process_fft_block(HxConv* self, const HxConvIr* ir, float decay_norm)
{
	int cur_slot = self->fdl_pos;
	for (int c = 0; c < 2; ++c) {
		/* Overlap-save input frame: [in_prev, in_cur] */
		memcpy(self->fft_re, self->in_prev[c], HXC_BLK * sizeof(float));
		memcpy(self->fft_re + HXC_BLK, self->in_cur[c], HXC_BLK * sizeof(float));
		memset(self->fft_im, 0, HXC_FFT_N * sizeof(float));
		fft_512(self->fft_re, self->fft_im, 0);

		float* dst_re = &self->fdl_re[c][(size_t)cur_slot * HXC_BINS];
		float* dst_im = &self->fdl_im[c][(size_t)cur_slot * HXC_BINS];
		memcpy(dst_re, self->fft_re, HXC_BINS * sizeof(float));
		memcpy(dst_im, self->fft_im, HXC_BINS * sizeof(float));

		/* Accumulate partitions 1..num_tail_parts */
		memset(self->acc_re, 0, sizeof(self->acc_re));
		memset(self->acc_im, 0, sizeof(self->acc_im));

		int n_tail = ir->num_tail_parts;
		float p_gain = 1.0f;
		float p_step = (decay_norm < 0.999f) ? powf(decay_norm, 0.25f) : 1.0f;
		for (int q = 0; q < n_tail; ++q) {
			p_gain *= p_step;
			if (p_gain < 1e-4f) break;
			int fdl_idx = cur_slot - q;
			if (fdl_idx < 0) fdl_idx += HXC_MAX_PARTS;
			const float* xr = &self->fdl_re[c][(size_t)fdl_idx * HXC_BINS];
			const float* xi = &self->fdl_im[c][(size_t)fdl_idx * HXC_BINS];
			const float* hr = &ir->spec_re[c][(size_t)q * HXC_BINS];
			const float* hi = &ir->spec_im[c][(size_t)q * HXC_BINS];
			for (int k = 0; k < HXC_BINS; ++k) {
				float re = xr[k] * hr[k] - xi[k] * hi[k];
				float im = xr[k] * hi[k] + xi[k] * hr[k];
				self->acc_re[k] += re * p_gain;
				self->acc_im[k] += im * p_gain;
			}
		}

		/* Reconstruct conjugate-symmetric spectrum for IFFT */
		for (int k = 0; k < HXC_BINS; ++k) {
			self->fft_re[k] = self->acc_re[k];
			self->fft_im[k] = self->acc_im[k];
		}
		for (int k = 1; k < HXC_FFT_N / 2; ++k) {
			self->fft_re[HXC_FFT_N - k] = self->acc_re[k];
			self->fft_im[HXC_FFT_N - k] = -self->acc_im[k];
		}
		fft_512(self->fft_re, self->fft_im, 1);

		/* Valid overlap-save output is the second half [HXC_BLK .. HXC_FFT_N-1] */
		for (int i = 0; i < HXC_BLK; ++i) {
			self->tail_out[c][i] = sanitizef(self->fft_re[HXC_BLK + i]);
		}
		memcpy(self->in_prev[c], self->in_cur[c], HXC_BLK * sizeof(float));
	}
	self->fdl_pos = (self->fdl_pos + 1) % HXC_MAX_PARTS;
}

static void run(LV2_Handle instance, uint32_t n_samples)
{
	HxConv* self = (HxConv*)instance;
	float* const* P = self->port;
	const float* in_l = P[HXC_IN_L];
	const float* in_r = P[HXC_IN_R];
	float* out_l = P[HXC_OUT_L];
	float* out_r = P[HXC_OUT_R];
	if (!in_l || !in_r || !out_l || !out_r) return;

	LV2_Atom_Forge_Frame notify_frame;
	int has_notify = 0;
	if (self->notify && self->map) {
		lv2_atom_forge_set_buffer(&self->forge, (uint8_t*)self->notify, self->notify->atom.size);
		has_notify = lv2_atom_forge_sequence_head(&self->forge, &notify_frame, 0) != 0;
	}
	if (self->control && self->map) {
		LV2_ATOM_SEQUENCE_FOREACH(self->control, ev) {
			if (lv2_atom_forge_is_object_type(&self->forge, ev->body.type)) {
				const LV2_Atom_Object* obj = (const LV2_Atom_Object*)&ev->body;
				if (obj->body.otype == self->u_patch_set) handle_patch_set(self, obj);
				else if (obj->body.otype == self->u_patch_get) self->inform = 1;
			}
		}
	}

	const bool enabled   = !P[HXC_ENABLE] || (*P[HXC_ENABLE] > 0.5f);
	const int  ir_type   = P[HXC_IR_TYPE] ? (int)lrintf(clampf(*P[HXC_IR_TYPE], 0.f, 4.f)) : 0;
	const float pred_ms  = P[HXC_PREDELAY] ? clampf(*P[HXC_PREDELAY], 0.0f, 250.0f) : 0.0f;
	const float decay    = P[HXC_DECAY] ? clampf(*P[HXC_DECAY] * 0.01f, 0.10f, 1.0f) : 1.0f;
	const float low_cut  = P[HXC_LOW_CUT] ? clampf(*P[HXC_LOW_CUT], 20.0f, 2000.0f) : 20.0f;
	const float high_cut = P[HXC_HIGH_CUT] ? clampf(*P[HXC_HIGH_CUT], 1000.0f, 20000.0f) : 20000.0f;
	const float width    = P[HXC_WIDTH] ? clampf(*P[HXC_WIDTH] * 0.01f, 0.0f, 2.0f) : 1.0f;
	const float algo_bl  = P[HXC_ALGO_BLEND] ? clampf(*P[HXC_ALGO_BLEND] * 0.01f, 0.0f, 1.0f) : 0.0f;
	const float mix_t    = enabled ? (P[HXC_MIX] ? clampf(*P[HXC_MIX] * 0.01f, 0.0f, 1.0f) : 0.35f) : 0.0f;

	const HxConvIr* ir = (ir_type == HXC_IR_CUSTOM && self->custom_ir)
	                     ? self->custom_ir
	                     : self->synth_ir[ir_type < HXC_NUM_SYNTH ? ir_type : 0];

	const bool use_hpf = low_cut > 20.5f;
	const bool use_lpf = high_cut < 19950.0f;
	if (low_cut != self->last_hpf) {
		biquad_set_hpf(&self->hpf[0], (double)low_cut, self->sr);
		biquad_set_hpf(&self->hpf[1], (double)low_cut, self->sr);
		self->last_hpf = low_cut;
	}
	if (high_cut != self->last_lpf) {
		biquad_set_lpf(&self->lpf[0], (double)high_cut, self->sr);
		biquad_set_lpf(&self->lpf[1], (double)high_cut, self->sr);
		self->last_lpf = high_cut;
	}

	if (!self->initialized) {
		self->mix_s = mix_t;
		self->initialized = true;
	}

	uint32_t pred_samp = (uint32_t)(pred_ms * 0.001 * self->sr);
	if (pred_samp > self->predelay[0].mask - 2) pred_samp = self->predelay[0].mask - 2;
	const float mix_a = (float)(1.0 - exp(-1.0 / (0.015 * self->sr)));
	const float fdn_fb = 0.55f + 0.36f * decay;

	for (uint32_t i = 0; i < n_samples; ++i) {
		float xl = sanitizef(in_l[i]);
		float xr = sanitizef(in_r[i]);
		self->mix_s += mix_a * (mix_t - self->mix_s);

		/* Pre-delay + input wet conditioning */
		self->predelay[0].buf[self->predelay[0].wr] = xl;
		self->predelay[1].buf[self->predelay[1].wr] = xr;
		float wl_in = self->predelay[0].buf[(self->predelay[0].wr - pred_samp) & self->predelay[0].mask];
		float wr_in = self->predelay[1].buf[(self->predelay[1].wr - pred_samp) & self->predelay[1].mask];
		self->predelay[0].wr = (self->predelay[0].wr + 1) & self->predelay[0].mask;
		self->predelay[1].wr = (self->predelay[1].wr + 1) & self->predelay[1].mask;

		if (use_hpf) {
			wl_in = biquad_tick(&self->hpf[0], wl_in);
			wr_in = biquad_tick(&self->hpf[1], wr_in);
		}
		if (use_lpf) {
			wl_in = biquad_tick(&self->lpf[0], wl_in);
			wr_in = biquad_tick(&self->lpf[1], wr_in);
		}

		/* Partition-0 zero-latency direct FIR */
		self->td_ring[0][self->td_wr] = wl_in;
		self->td_ring[1][self->td_wr] = wr_in;
		float head_l = 0.0f, head_r = 0.0f;
		const float* hl = ir->head[0];
		const float* hr = ir->head[1];
		uint32_t ridx = self->td_wr;
		for (uint32_t k = 0; k < HXC_BLK; ++k) {
			head_l += self->td_ring[0][ridx] * hl[k];
			head_r += self->td_ring[1][ridx] * hr[k];
			ridx = (ridx - 1) & (HXC_BLK - 1);
		}
		self->td_wr = (self->td_wr + 1) & (HXC_BLK - 1);

		float conv_l = head_l + self->tail_out[0][self->blk_pos];
		float conv_r = head_r + self->tail_out[1][self->blk_pos];

		self->in_cur[0][self->blk_pos] = wl_in;
		self->in_cur[1][self->blk_pos] = wr_in;
		if (++self->blk_pos >= HXC_BLK) {
			self->blk_pos = 0;
			process_fft_block(self, ir, decay);
		}

		/* Hybrid 4-line Hadamard FDN tail */
		float d[4];
		for (int k = 0; k < 4; ++k) {
			float s = self->fdn[k].buf[(self->fdn[k].wr - self->fdn_len[k]) & self->fdn[k].mask];
			self->fdn_damp[k] = sanitizef(self->fdn_damp[k] + 0.35f * (s - self->fdn_damp[k]));
			d[k] = self->fdn_damp[k] * fdn_fb;
		}
		float h0 = 0.5f * (d[0] + d[1] + d[2] + d[3]);
		float h1 = 0.5f * (d[0] - d[1] + d[2] - d[3]);
		float h2 = 0.5f * (d[0] + d[1] - d[2] - d[3]);
		float h3 = 0.5f * (d[0] - d[1] - d[2] + d[3]);
		self->fdn[0].buf[self->fdn[0].wr] = sanitizef(h0 + wl_in * 0.5f);
		self->fdn[1].buf[self->fdn[1].wr] = sanitizef(h1 + wr_in * 0.5f);
		self->fdn[2].buf[self->fdn[2].wr] = sanitizef(h2 + wl_in * 0.5f);
		self->fdn[3].buf[self->fdn[3].wr] = sanitizef(h3 - wr_in * 0.5f);
		for (int k = 0; k < 4; ++k) {
			self->fdn[k].wr = (self->fdn[k].wr + 1) & self->fdn[k].mask;
		}
		float fdn_l = 0.5f * (d[0] + d[2]);
		float fdn_r = 0.5f * (d[1] - d[3]);

		float wet_l = conv_l * (1.0f - algo_bl) + fdn_l * algo_bl;
		float wet_r = conv_r * (1.0f - algo_bl) + fdn_r * algo_bl;

		/* Stereo Width (M/S) */
		float mid  = 0.5f * (wet_l + wet_r);
		float side = 0.5f * (wet_l - wet_r) * width;
		wet_l = mid + side;
		wet_r = mid - side;

		float m = self->mix_s;
		out_l[i] = sanitizef(xl * (1.0f - m) + wet_l * m);
		out_r[i] = sanitizef(xr * (1.0f - m) + wet_r * m);
	}

	if (has_notify) {
		if (self->inform && self->loaded_path[0]) {
			LV2_Atom_Forge_Frame obj_frame;
			lv2_atom_forge_frame_time(&self->forge, 0);
			lv2_atom_forge_object(&self->forge, &obj_frame, 0, self->u_patch_set);
			lv2_atom_forge_key(&self->forge, self->u_patch_property);
			lv2_atom_forge_urid(&self->forge, self->u_ir);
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
	HxConv* self = (HxConv*)instance;
	if (size != sizeof(ConvWorkMsg)) return LV2_WORKER_ERR_UNKNOWN;
	const ConvWorkMsg* msg = (const ConvWorkMsg*)data;
	if (msg->type == HXC_CMD_LOAD) {
		ConvWorkMsg resp;
		memset(&resp, 0, sizeof(resp));
		resp.type = HXC_CMD_LOAD;
		strncpy(resp.path, msg->path, HXC_MAX_PATH - 1);
		resp.ir = ir_load_wav(msg->path, self->sr);
		respond(handle, sizeof(resp), &resp);
	} else if (msg->type == HXC_CMD_FREE) {
		ir_free(msg->ir);
	}
	return LV2_WORKER_SUCCESS;
}

static LV2_Worker_Status work_response(LV2_Handle instance, uint32_t size, const void* data)
{
	HxConv* self = (HxConv*)instance;
	if (size != sizeof(ConvWorkMsg)) return LV2_WORKER_ERR_UNKNOWN;
	const ConvWorkMsg* resp = (const ConvWorkMsg*)data;
	if (resp->type == HXC_CMD_LOAD && resp->ir) {
		HxConvIr* old = self->custom_ir;
		self->custom_ir = resp->ir;
		strncpy(self->loaded_path, resp->path, HXC_MAX_PATH - 1);
		self->loaded_path[HXC_MAX_PATH - 1] = '\0';
		self->inform = 1;
		if (old && self->schedule) {
			ConvWorkMsg fmsg;
			memset(&fmsg, 0, sizeof(fmsg));
			fmsg.type = HXC_CMD_FREE;
			fmsg.ir = old;
			self->schedule->schedule_work(self->schedule->handle, sizeof(fmsg), &fmsg);
		}
	}
	return LV2_WORKER_SUCCESS;
}

static LV2_State_Status save(LV2_Handle instance, LV2_State_Store_Function store,
                             LV2_State_Handle handle, uint32_t flags,
                             const LV2_Feature* const* features)
{
	(void)flags; (void)features;
	HxConv* self = (HxConv*)instance;
	if (!self->map) return LV2_STATE_SUCCESS;
	const char* path = self->custom_ir ? self->custom_ir->path : self->pending_path;
	if (path && path[0]) {
		store(handle, self->u_ir, path, strlen(path) + 1, self->u_atom_path,
		      LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE);
	}
	return LV2_STATE_SUCCESS;
}

static LV2_State_Status restore(LV2_Handle instance, LV2_State_Retrieve_Function retrieve,
                                LV2_State_Handle handle, uint32_t flags,
                                const LV2_Feature* const* features)
{
	(void)flags; (void)features;
	HxConv* self = (HxConv*)instance;
	if (!self->map) return LV2_STATE_SUCCESS;
	size_t size = 0; uint32_t type = 0, valflags = 0;
	const void* val = retrieve(handle, self->u_ir, &size, &type, &valflags);
	if (val && size > 0) {
		const char* path = (const char*)val;
		strncpy(self->pending_path, path, HXC_MAX_PATH - 1);
		self->pending_path[HXC_MAX_PATH - 1] = '\0';
		if (self->schedule) {
			ConvWorkMsg msg;
			memset(&msg, 0, sizeof(msg));
			msg.type = HXC_CMD_LOAD;
			strncpy(msg.path, path, HXC_MAX_PATH - 1);
			self->schedule->schedule_work(self->schedule->handle, sizeof(msg), &msg);
		}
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
	HxConv* self = (HxConv*)instance;
	if (!self) return;
	for (int i = 0; i < HXC_NUM_SYNTH; ++i) ir_free(self->synth_ir[i]);
	ir_free(self->custom_ir);
	for (int c = 0; c < 2; ++c) {
		free(self->fdl_re[c]);
		free(self->fdl_im[c]);
		free(self->predelay[c].buf);
	}
	for (int k = 0; k < 4; ++k) free(self->fdn[k].buf);
	free(self);
}

static const LV2_Descriptor descriptor = {
	HXC_URI,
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
