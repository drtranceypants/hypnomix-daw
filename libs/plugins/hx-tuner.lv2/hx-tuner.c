/*
 * HypnoMix Tuner: RT-safe YIN autocorrelation pitch tracker LV2 plugin.
 * Plain C99, zero allocations in run(), zero-latency bit-exact pass-through.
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

#define HXT_URI       "urn:hypnomix:tuner"
#define HXT_RING_SIZE 4096
#define HXT_RING_MASK (HXT_RING_SIZE - 1)
#define HXT_WIN       1024
#define HXT_MAX_TAU   1600
#define HXT_HOP       512

typedef enum {
	HXT_A4_REF = 0,
	HXT_ENABLE,
	HXT_FREQ_HZ,
	HXT_MIDI_NOTE,
	HXT_CENTS,
	HXT_CONFIDENCE,
	HXT_IN_L,
	HXT_IN_R,
	HXT_OUT_L,
	HXT_OUT_R,
	HXT_N_PORTS
} PortIndex;

typedef struct {
	float*   port[HXT_N_PORTS];
	double   sr;
	float    ring[HXT_RING_SIZE];
	float    win[HXT_WIN + HXT_MAX_TAU + 2];
	float    cmndf[HXT_MAX_TAU + 2];
	uint32_t wr;
	uint32_t filled;
	uint32_t hop_cnt;

	float    out_freq;
	float    out_midi;
	float    out_cents;
	float    out_conf;
} HxTuner;

static inline float clampf(float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static void analyze_yin(HxTuner* self, float a4_ref)
{
	int tau_min = (int)(self->sr / 2500.0);
	if (tau_min < 8) tau_min = 8;
	int tau_max = (int)(self->sr / 30.0);
	if (tau_max > HXT_MAX_TAU) tau_max = HXT_MAX_TAU;
	if (tau_max <= tau_min + 2) return;

	int total = HXT_WIN + tau_max;
	if ((int)self->filled < total) return;

	/* Copy newest `total` samples in chronological order */
	uint32_t start = (self->wr - (uint32_t)total) & HXT_RING_MASK;
	double energy = 0.0;
	for (int i = 0; i < total; ++i) {
		float s = self->ring[(start + (uint32_t)i) & HXT_RING_MASK];
		if (!isfinite(s)) s = 0.0f;
		self->win[i] = s;
		if (i < HXT_WIN) energy += (double)s * (double)s;
	}

	double rms = sqrt(energy / (double)HXT_WIN);
	if (rms < 1e-4) {
		self->out_freq  = 0.0f;
		self->out_midi  = -1.0f;
		self->out_cents = 0.0f;
		self->out_conf  = 0.0f;
		return;
	}

	/* YIN difference function + cumulative mean normalized difference */
	self->cmndf[0] = 1.0f;
	double running_sum = 0.0;
	for (int tau = 1; tau <= tau_max; ++tau) {
		double diff_sum = 0.0;
		for (int j = 0; j < HXT_WIN; ++j) {
			double d = (double)self->win[j] - (double)self->win[j + tau];
			diff_sum += d * d;
		}
		running_sum += diff_sum;
		if (running_sum > 1e-18) {
			self->cmndf[tau] = (float)(diff_sum * (double)tau / running_sum);
		} else {
			self->cmndf[tau] = 1.0f;
		}
	}

	/* Absolute threshold search (0.15) with local minimum descent */
	int tau_best = -1;
	for (int tau = tau_min; tau < tau_max; ++tau) {
		if (self->cmndf[tau] < 0.15f) {
			while (tau + 1 < tau_max && self->cmndf[tau + 1] < self->cmndf[tau]) {
				++tau;
			}
			tau_best = tau;
			break;
		}
	}

	/* Fallback to global minimum if no valley crossed 0.15 */
	if (tau_best < 0) {
		float min_v = 1e9f;
		for (int tau = tau_min; tau < tau_max; ++tau) {
			if (self->cmndf[tau] < min_v) {
				min_v = self->cmndf[tau];
				tau_best = tau;
			}
		}
		if (min_v > 0.5f) {
			self->out_freq  = 0.0f;
			self->out_midi  = -1.0f;
			self->out_cents = 0.0f;
			self->out_conf  = clampf(1.0f - min_v, 0.0f, 1.0f);
			return;
		}
	}

	/* Parabolic interpolation for sub-sample period accuracy */
	double tau_interp = (double)tau_best;
	if (tau_best > 1 && tau_best < tau_max) {
		double s0 = (double)self->cmndf[tau_best - 1];
		double s1 = (double)self->cmndf[tau_best];
		double s2 = (double)self->cmndf[tau_best + 1];
		double denom = 2.0 * (s0 - 2.0 * s1 + s2);
		if (fabs(denom) > 1e-12) {
			double delta = (s0 - s2) / denom;
			if (delta > -1.0 && delta < 1.0) {
				tau_interp += delta;
			}
		}
	}

	double freq = self->sr / tau_interp;
	float conf = clampf(1.0f - self->cmndf[tau_best], 0.0f, 1.0f);
	if (freq < 20.0 || freq > 4000.0 || !isfinite(freq)) {
		self->out_freq  = 0.0f;
		self->out_midi  = -1.0f;
		self->out_cents = 0.0f;
		self->out_conf  = 0.0f;
		return;
	}

	double midi_f = 69.0 + 12.0 * log2(freq / (double)a4_ref);
	double midi_n = floor(midi_f + 0.5);
	double cents  = (midi_f - midi_n) * 100.0;

	self->out_freq  = (float)freq;
	self->out_midi  = clampf((float)midi_n, 0.0f, 127.0f);
	self->out_cents = clampf((float)cents, -50.0f, 50.0f);
	self->out_conf  = conf;
}

static LV2_Handle instantiate(const LV2_Descriptor* desc, double rate,
                              const char* bundle_path, const LV2_Feature* const* features)
{
	(void)desc; (void)bundle_path; (void)features;
	HxTuner* self = (HxTuner*)calloc(1, sizeof(HxTuner));
	if (!self) return NULL;
	self->sr = rate > 0.0 ? rate : 48000.0;
	self->out_midi = -1.0f;
	return (LV2_Handle)self;
}

static void connect_port(LV2_Handle instance, uint32_t port, void* data)
{
	HxTuner* self = (HxTuner*)instance;
	if (port < HXT_N_PORTS) self->port[port] = (float*)data;
}

static void activate(LV2_Handle instance)
{
	HxTuner* self = (HxTuner*)instance;
	memset(self->ring, 0, sizeof(self->ring));
	self->wr = 0;
	self->filled = 0;
	self->hop_cnt = 0;
	self->out_freq = 0.0f;
	self->out_midi = -1.0f;
	self->out_cents = 0.0f;
	self->out_conf = 0.0f;
}

static void run(LV2_Handle instance, uint32_t n_samples)
{
	HxTuner* self = (HxTuner*)instance;
	float* const* P = self->port;
	const float* in_l = P[HXT_IN_L];
	const float* in_r = P[HXT_IN_R];
	float* out_l = P[HXT_OUT_L];
	float* out_r = P[HXT_OUT_R];
	if (!in_l || !in_r || !out_l || !out_r) return;

	/* Zero-latency bit-exact stereo pass-through */
	if (out_l != in_l) memcpy(out_l, in_l, n_samples * sizeof(float));
	if (out_r != in_r) memcpy(out_r, in_r, n_samples * sizeof(float));

	const bool enabled = !P[HXT_ENABLE] || (*P[HXT_ENABLE] > 0.5f);
	const float a4_ref = P[HXT_A4_REF] ? clampf(*P[HXT_A4_REF], 415.0f, 465.0f) : 440.0f;

	if (enabled) {
		for (uint32_t i = 0; i < n_samples; ++i) {
			float xl = isfinite(in_l[i]) ? in_l[i] : 0.0f;
			float xr = isfinite(in_r[i]) ? in_r[i] : 0.0f;
			self->ring[self->wr] = 0.5f * (xl + xr);
			self->wr = (self->wr + 1) & HXT_RING_MASK;
			if (self->filled < HXT_RING_SIZE) self->filled++;
			if (++self->hop_cnt >= HXT_HOP) {
				self->hop_cnt = 0;
				analyze_yin(self, a4_ref);
			}
		}
	}

	if (P[HXT_FREQ_HZ])    *P[HXT_FREQ_HZ]    = self->out_freq;
	if (P[HXT_MIDI_NOTE])  *P[HXT_MIDI_NOTE]  = self->out_midi;
	if (P[HXT_CENTS])      *P[HXT_CENTS]      = self->out_cents;
	if (P[HXT_CONFIDENCE]) *P[HXT_CONFIDENCE] = self->out_conf;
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
	HXT_URI,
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
