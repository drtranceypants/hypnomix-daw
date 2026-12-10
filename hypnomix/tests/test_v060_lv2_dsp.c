/*
 * Standalone C99 DSP Test Harness for HypnoMix Studio Engine 0.6.0 LV2 Plugins:
 *   10 new bundled LV2s (hx-delay, hx-eq8, hx-tuner, hx-conv, hx-shifter,
 *                        hx-autopan, hx-drumbuss, hx-looper, hx-synth, hx-vocoder)
 *   + 2 backward-compatible upgraded LV2s (a-comp, hx-simpler).
 *
 * Build & Run (example on macOS with Homebrew LV2 + libsndfile):
 *   See compile commands in test report; each plugin .c is compiled strictly as C99
 *   with -Dlv2_descriptor=hx_desc_<name> and linked with this harness.
 *
 * Copyright (C) 2026 HypnoMix Contributors
 * GPL v2+
 */

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sndfile.h>

#ifdef HAVE_LV2_1_18_6
#include <lv2/atom/atom.h>
#include <lv2/atom/forge.h>
#include <lv2/core/lv2.h>
#include <lv2/midi/midi.h>
#include <lv2/patch/patch.h>
#include <lv2/time/time.h>
#include <lv2/urid/urid.h>
#include <lv2/worker/worker.h>
#else
#include <lv2/lv2plug.in/ns/ext/atom/atom.h>
#include <lv2/lv2plug.in/ns/ext/atom/forge.h>
#include <lv2/lv2plug.in/ns/ext/midi/midi.h>
#include <lv2/lv2plug.in/ns/ext/patch/patch.h>
#include <lv2/lv2plug.in/ns/ext/time/time.h>
#include <lv2/lv2plug.in/ns/ext/urid/urid.h>
#include <lv2/lv2plug.in/ns/ext/worker/worker.h>
#include <lv2/lv2plug.in/ns/lv2core/lv2.h>
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

extern const LV2_Descriptor* hx_desc_delay(uint32_t index);
extern const LV2_Descriptor* hx_desc_eq8(uint32_t index);
extern const LV2_Descriptor* hx_desc_tuner(uint32_t index);
extern const LV2_Descriptor* hx_desc_conv(uint32_t index);
extern const LV2_Descriptor* hx_desc_shifter(uint32_t index);
extern const LV2_Descriptor* hx_desc_autopan(uint32_t index);
extern const LV2_Descriptor* hx_desc_drumbuss(uint32_t index);
extern const LV2_Descriptor* hx_desc_looper(uint32_t index);
extern const LV2_Descriptor* hx_desc_synth(uint32_t index);
extern const LV2_Descriptor* hx_desc_vocoder(uint32_t index);
extern const LV2_Descriptor* hx_desc_acomp(uint32_t index);
extern const LV2_Descriptor* hx_desc_simpler(uint32_t index);

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, fmt, ...) do { \
	if (cond) { \
		g_pass++; \
		printf("  [PASS] " fmt "\n", ##__VA_ARGS__); \
	} else { \
		g_fail++; \
		fprintf(stderr, "  [FAIL] " fmt " (line %d)\n", ##__VA_ARGS__, __LINE__); \
	} \
} while (0)

/* ------------------------------------------------------------------ */
/* Mock LV2 URID Map + Synchronous Worker                             */
/* ------------------------------------------------------------------ */

typedef struct {
	char     uris[64][128];
	uint32_t count;
} MockUridMap;

static LV2_URID mock_urid_map(LV2_URID_Map_Handle handle, const char* uri)
{
	MockUridMap* m = (MockUridMap*)handle;
	for (uint32_t i = 0; i < m->count; ++i) {
		if (!strcmp(m->uris[i], uri)) return i + 1;
	}
	if (m->count >= 64) return 0;
	strncpy(m->uris[m->count], uri, 127);
	m->uris[m->count][127] = '\0';
	return ++m->count;
}

typedef struct {
	const LV2_Worker_Interface* iface;
	LV2_Handle                  inst;
} SyncWorker;

static LV2_Worker_Status sync_respond(LV2_Worker_Respond_Handle handle, uint32_t size, const void* data)
{
	SyncWorker* sw = (SyncWorker*)handle;
	if (sw->iface && sw->iface->work_response && sw->inst) {
		return sw->iface->work_response(sw->inst, size, data);
	}
	return LV2_WORKER_SUCCESS;
}

static LV2_Worker_Status sync_schedule(LV2_Worker_Schedule_Handle handle, uint32_t size, const void* data)
{
	SyncWorker* sw = (SyncWorker*)handle;
	if (sw->iface && sw->iface->work && sw->inst) {
		return sw->iface->work(sw->inst, sync_respond, sw, size, data);
	}
	return LV2_WORKER_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

static bool all_finite(const float* a, const float* b, uint32_t n)
{
	for (uint32_t i = 0; i < n; ++i) {
		if (a && !isfinite(a[i])) return false;
		if (b && !isfinite(b[i])) return false;
	}
	return true;
}

static float buf_rms(const float* x, uint32_t start, uint32_t end)
{
	if (end <= start) return 0.0f;
	double s = 0.0;
	for (uint32_t i = start; i < end; ++i) s += (double)x[i] * (double)x[i];
	return (float)sqrt(s / (double)(end - start));
}

static float buf_peak(const float* x, uint32_t start, uint32_t end)
{
	float p = 0.0f;
	for (uint32_t i = start; i < end; ++i) {
		float a = fabsf(x[i]);
		if (a > p) p = a;
	}
	return p;
}

static float max_abs_diff(const float* a, const float* b, uint32_t n)
{
	float m = 0.0f;
	for (uint32_t i = 0; i < n; ++i) {
		float d = fabsf(a[i] - b[i]);
		if (d > m) m = d;
	}
	return m;
}

/* Estimate dominant frequency via positive-going zero crossings */
static float est_freq_zc(const float* x, uint32_t start, uint32_t end, double sr)
{
	int crossings = 0;
	int first = -1, last = -1;
	for (uint32_t i = start + 1; i < end; ++i) {
		if (x[i - 1] <= 0.0f && x[i] > 0.0f) {
			if (first < 0) first = (int)i;
			last = (int)i;
			crossings++;
		}
	}
	if (crossings < 2 || last <= first) return 0.0f;
	return (float)((double)(crossings - 1) * sr / (double)(last - first));
}

/* Estimate dominant frequency via DFT peak search (robust against harmonics/noise) */
static float est_freq_dft(const float* x, uint32_t start, uint32_t len, double sr, float f_lo, float f_hi, float step)
{
	float best_f = 0.0f;
	double best_mag = -1.0;
	for (float f = f_lo; f <= f_hi; f += step) {
		double re = 0.0, im = 0.0;
		double w = 2.0 * M_PI * (double)f / sr;
		for (uint32_t i = 0; i < len; ++i) {
			double win = 0.5 * (1.0 - cos(2.0 * M_PI * (double)i / (double)len));
			double v = (double)x[start + i] * win;
			re += v * cos(w * (double)i);
			im += v * sin(w * (double)i);
		}
		double mag = re * re + im * im;
		if (mag > best_mag) {
			best_mag = mag;
			best_f = f;
		}
	}
	return best_f;
}

static bool write_wav_stereo(const char* path, const float* l, const float* r, uint32_t frames, int sr)
{
	SF_INFO info;
	memset(&info, 0, sizeof(info));
	info.samplerate = sr;
	info.channels = 2;
	info.format = SF_FORMAT_WAV | SF_FORMAT_FLOAT;
	SNDFILE* sf = sf_open(path, SFM_WRITE, &info);
	if (!sf) return false;
	float* inter = (float*)malloc((size_t)frames * 2 * sizeof(float));
	for (uint32_t i = 0; i < frames; ++i) {
		inter[2 * i]     = l[i];
		inter[2 * i + 1] = r[i];
	}
	sf_writef_float(sf, inter, (sf_count_t)frames);
	sf_close(sf);
	free(inter);
	return true;
}

static void run_chunked(const LV2_Descriptor* d, LV2_Handle h,
                        uint32_t p_inl, uint32_t p_inr, uint32_t p_outl, uint32_t p_outr,
                        const float* in_l, const float* in_r, float* out_l, float* out_r,
                        uint32_t total, uint32_t blk)
{
	uint32_t pos = 0;
	while (pos < total) {
		uint32_t n = (total - pos < blk) ? (total - pos) : blk;
		d->connect_port(h, p_inl,  (void*)(in_l + pos));
		d->connect_port(h, p_inr,  (void*)(in_r + pos));
		d->connect_port(h, p_outl, (void*)(out_l + pos));
		d->connect_port(h, p_outr, (void*)(out_r + pos));
		d->run(h, n);
		pos += n;
	}
}

/* ------------------------------------------------------------------ */
/* 1. hx-delay                                                        */
/* ------------------------------------------------------------------ */
static void test_hx_delay(void)
{
	printf("\n=== 1. hx-delay (urn:hypnomix:delay) ===\n");
	const double sr = 48000.0;
	const LV2_Descriptor* d = hx_desc_delay(0);
	CHECK(d && !strcmp(d->URI, "urn:hypnomix:delay"), "descriptor URI matches");

	const uint32_t N = 24000;
	float* in_l  = (float*)calloc(N, sizeof(float));
	float* in_r  = (float*)calloc(N, sizeof(float));
	float* out_l = (float*)calloc(N, sizeof(float));
	float* out_r = (float*)calloc(N, sizeof(float));
	float* out_l2 = (float*)calloc(N, sizeof(float));
	float* out_r2 = (float*)calloc(N, sizeof(float));

	/* Ping-pong L/R independence: impulse at t=0, time_l=25ms (1200 samp), time_r=50ms (2400 samp) */
	in_l[0] = 1.0f; in_r[0] = 1.0f;

	float p[18] = {
		0.f,    /* 0: sync */
		0.f,    /* 1: link off */
		25.0f,  /* 2: time_l ms */
		50.0f,  /* 3: time_r ms */
		6.f, 6.f,
		0.f,    /* 6: offset */
		1.f,    /* 7: pingpong ON */
		2.f,    /* 8: Jump mode */
		60.f,   /* 9: feedback */
		0.f,    /* 10: freeze */
		20.f,   /* 11: hpf */
		20000.f,/* 12: lpf */
		0.5f, 0.f, 0.f,
		100.f,  /* 16: mix 100% wet */
		1.f     /* 17: enable */
	};

	LV2_Handle h = d->instantiate(d, sr, ".", NULL);
	for (uint32_t i = 0; i < 18; ++i) d->connect_port(h, i, &p[i]);
	d->connect_port(h, 18, NULL);
	d->activate(h);
	run_chunked(d, h, 19, 20, 21, 22, in_l, in_r, out_l, out_r, N, 64);

	CHECK(all_finite(out_l, out_r, N), "ping-pong output finite (0 NaN/Inf)");
	float pk_l_at_25 = buf_peak(out_l, 1190, 1210);
	float pk_r_at_25 = buf_peak(out_r, 1190, 1210);
	float pk_r_at_75 = buf_peak(out_r, 3590, 3610);
	CHECK(pk_l_at_25 > 0.7f && pk_r_at_25 < 0.01f && pk_r_at_75 > 0.35f,
	      "ping-pong L/R independence (L@25ms=%.3f, R@25ms=%.3f, R@75ms=%.3f)",
	      pk_l_at_25, pk_r_at_25, pk_r_at_75);

	/* Block-size invariance: 64 vs 441 */
	d->activate(h);
	run_chunked(d, h, 19, 20, 21, 22, in_l, in_r, out_l2, out_r2, N, 441);
	float bdiff = fmaxf(max_abs_diff(out_l, out_l2, N), max_abs_diff(out_r, out_r2, N));
	CHECK(bdiff < 1e-6f, "block-size invariance 64 vs 441 (max_diff=%g)", bdiff);

	/* 110% feedback soft-clipping boundedness (feed 15ms burst into 10ms delay) */
	memset(in_l, 0, N * sizeof(float));
	memset(in_r, 0, N * sizeof(float));
	for (uint32_t i = 0; i < 720; ++i) {
		float s = 0.5f * sinf((float)(2.0 * M_PI * 440.0 * (double)i / sr));
		in_l[i] = s; in_r[i] = s;
	}
	p[9] = 110.f; p[7] = 0.f; p[2] = 10.f; p[3] = 10.f;
	d->activate(h);
	run_chunked(d, h, 19, 20, 21, 22, in_l, in_r, out_l, out_r, N, 256);
	float pk_fb = buf_peak(out_l, 0, N);
	float rms_fb_late = buf_rms(out_l, N - 2048, N);
	CHECK(all_finite(out_l, out_r, N) && pk_fb <= 2.0f && rms_fb_late > 0.2f,
	      "110%% feedback self-oscillates safely bounded (peak=%.3f, late_rms=%.3f)", pk_fb, rms_fb_late);

	/* Freeze test: fill 20ms delay with tone burst, then freeze with silent input */
	p[9] = 80.f; p[10] = 0.f; p[2] = 20.f; p[3] = 20.f;
	d->activate(h);
	run_chunked(d, h, 19, 20, 21, 22, in_l, in_r, out_l, out_r, 1200, 256);
	p[10] = 1.f; /* freeze ON */
	memset(in_l, 0, N * sizeof(float));
	memset(in_r, 0, N * sizeof(float));
	run_chunked(d, h, 19, 20, 21, 22, in_l, in_r, out_l, out_r, N, 256);
	float rms_frz_early = buf_rms(out_l, 0, 2048);
	float rms_frz_late  = buf_rms(out_l, N - 2048, N);
	CHECK(all_finite(out_l, out_r, N) && rms_frz_late > 0.1f && fabsf(rms_frz_late - rms_frz_early) < 0.02f,
	      "freeze sustains loop energy losslessly (early=%.4f, late=%.4f)", rms_frz_early, rms_frz_late);

	/* NaN/Inf resilience */
	p[10] = 0.f; p[9] = 40.f;
	in_l[0] = (float)NAN; in_r[0] = (float)INFINITY;
	run_chunked(d, h, 19, 20, 21, 22, in_l, in_r, out_l, out_r, 1024, 64);
	CHECK(all_finite(out_l, out_r, 1024), "NaN/Inf input guarded to finite output");

	d->cleanup(h);
	free(in_l); free(in_r); free(out_l); free(out_r); free(out_l2); free(out_r2);
}

/* ------------------------------------------------------------------ */
/* 2. hx-eq8                                                          */
/* ------------------------------------------------------------------ */
static void test_hx_eq8(void)
{
	printf("\n=== 2. hx-eq8 (urn:hypnomix:eq8) ===\n");
	const double sr = 48000.0;
	const LV2_Descriptor* d = hx_desc_eq8(0);
	CHECK(d && !strcmp(d->URI, "urn:hypnomix:eq8"), "descriptor URI matches");

	const uint32_t N = 16384;
	float* in_l  = (float*)calloc(N, sizeof(float));
	float* in_r  = (float*)calloc(N, sizeof(float));
	float* out_l = (float*)calloc(N, sizeof(float));
	float* out_r = (float*)calloc(N, sizeof(float));
	float* out_l2 = (float*)calloc(N, sizeof(float));
	float* out_r2 = (float*)calloc(N, sizeof(float));

	float p[55];
	memset(p, 0, sizeof(p));
	p[0] = 0.f;   /* chan_mode Stereo */
	p[1] = 100.f; /* scale 100% */
	p[2] = 0.f;   /* adaptive_q */
	p[3] = 0.f;   /* solo_band */
	p[4] = 0.f;   /* oversample */
	p[5] = 0.f;   /* out_gain */
	p[6] = 1.f;   /* enable */
	const float bfreqs[8] = { 30.f, 100.f, 350.f, 1000.f, 3000.f, 8000.f, 12000.f, 18000.f };
	for (int b = 0; b < 8; ++b) {
		int base = 7 + b * 6;
		p[base + 0] = 0.f;       /* off initially */
		p[base + 1] = 3.f;       /* Bell */
		p[base + 2] = bfreqs[b];
		p[base + 3] = 0.f;
		p[base + 4] = 1.0f;
		p[base + 5] = 0.f;       /* Both */
	}

	LV2_Handle h = d->instantiate(d, sr, ".", NULL);
	for (uint32_t i = 0; i < 55; ++i) d->connect_port(h, i, &p[i]);

	/* L/R separation: L/R mode, band 4 @ 1kHz -18 dB on L only */
	for (uint32_t i = 0; i < N; ++i) {
		float s = 0.5f * sinf((float)(2.0 * M_PI * 1000.0 * (double)i / sr));
		in_l[i] = s; in_r[i] = s;
	}
	p[0] = 1.f; /* L/R */
	p[7 + 3 * 6 + 0] = 1.f;    /* b4 on */
	p[7 + 3 * 6 + 1] = 3.f;    /* Bell */
	p[7 + 3 * 6 + 2] = 1000.f;
	p[7 + 3 * 6 + 3] = -18.f;
	p[7 + 3 * 6 + 4] = 1.5f;
	p[7 + 3 * 6 + 5] = 1.f;    /* L / Mid only */
	d->activate(h);
	run_chunked(d, h, 55, 56, 57, 58, in_l, in_r, out_l, out_r, N, 64);
	float rms_in = buf_rms(in_l, 4096, N);
	float rms_l  = buf_rms(out_l, 4096, N);
	float rms_r  = buf_rms(out_r, 4096, N);
	float db_l = 20.f * log10f(rms_l / rms_in);
	float db_r = 20.f * log10f(rms_r / rms_in);
	CHECK(all_finite(out_l, out_r, N) && db_l < -15.f && fabsf(db_r) < 0.1f,
	      "L/R separation (L=%.2f dB, R=%.2f dB)", db_l, db_r);

	/* M/S separation: M/S mode, band 4 @ 1kHz +12 dB on Side only */
	p[0] = 2.f; /* M/S */
	p[7 + 3 * 6 + 3] = 12.f;
	p[7 + 3 * 6 + 5] = 2.f; /* R / Side only */
	d->activate(h);
	run_chunked(d, h, 55, 56, 57, 58, in_l, in_r, out_l, out_r, N, 128);
	float db_mid_unchanged = 20.f * log10f(buf_rms(out_l, 4096, N) / rms_in);
	/* Now feed pure Side (L = +s, R = -s) */
	for (uint32_t i = 0; i < N; ++i) in_r[i] = -in_l[i];
	d->activate(h);
	run_chunked(d, h, 55, 56, 57, 58, in_l, in_r, out_l, out_r, N, 128);
	float db_side_boosted = 20.f * log10f(buf_rms(out_l, 4096, N) / rms_in);
	CHECK(fabsf(db_mid_unchanged) < 0.1f && db_side_boosted > 10.5f,
	      "M/S separation (Mid=%.2f dB, Side=+%.2f dB)", db_mid_unchanged, db_side_boosted);

	/* Band Solo audition: solo band 4 @ 1000 Hz passes 1 kHz, rejects 100 Hz */
	p[0] = 0.f; p[3] = 4.f; p[7 + 3 * 6 + 5] = 0.f; p[7 + 3 * 6 + 4] = 3.0f;
	for (uint32_t i = 0; i < N; ++i) in_r[i] = in_l[i];
	d->activate(h);
	run_chunked(d, h, 55, 56, 57, 58, in_l, in_r, out_l, out_r, N, 128);
	float solo_1k = buf_rms(out_l, 4096, N);
	for (uint32_t i = 0; i < N; ++i) {
		float s = 0.5f * sinf((float)(2.0 * M_PI * 100.0 * (double)i / sr));
		in_l[i] = s; in_r[i] = s;
	}
	d->activate(h);
	run_chunked(d, h, 55, 56, 57, 58, in_l, in_r, out_l, out_r, N, 128);
	float solo_100 = buf_rms(out_l, 4096, N);
	float solo_rej = 20.f * log10f((solo_100 + 1e-9f) / (solo_1k + 1e-9f));
	CHECK(solo_1k > 0.2f && solo_rej < -18.f,
	      "Band Solo audition @ 1 kHz (1k=%.3f, 100Hz rel=%.1f dB)", solo_1k, solo_rej);

	/* 2x Oversampling + Block-size invariance (64 vs 441) */
	p[3] = 0.f; p[4] = 1.f; p[7 + 3 * 6 + 3] = 6.f;
	for (uint32_t i = 0; i < N; ++i) {
		float s = 0.3f * sinf((float)(2.0 * M_PI * 1000.0 * (double)i / sr));
		in_l[i] = s; in_r[i] = s;
	}
	d->activate(h);
	run_chunked(d, h, 55, 56, 57, 58, in_l, in_r, out_l, out_r, N, 64);
	d->activate(h);
	run_chunked(d, h, 55, 56, 57, 58, in_l, in_r, out_l2, out_r2, N, 441);
	float bdiff = fmaxf(max_abs_diff(out_l, out_l2, N), max_abs_diff(out_r, out_r2, N));
	CHECK(all_finite(out_l, out_r, N) && bdiff < 1e-6f,
	      "2x oversampling + block-size invariance 64 vs 441 (max_diff=%g)", bdiff);

	d->cleanup(h);
	free(in_l); free(in_r); free(out_l); free(out_r); free(out_l2); free(out_r2);
}

/* ------------------------------------------------------------------ */
/* 3. hx-tuner                                                        */
/* ------------------------------------------------------------------ */
static void test_hx_tuner(void)
{
	printf("\n=== 3. hx-tuner (urn:hypnomix:tuner) ===\n");
	const double sr = 48000.0;
	const LV2_Descriptor* d = hx_desc_tuner(0);
	CHECK(d && !strcmp(d->URI, "urn:hypnomix:tuner"), "descriptor URI matches");

	const uint32_t N = 8192;
	float* in_l  = (float*)calloc(N, sizeof(float));
	float* in_r  = (float*)calloc(N, sizeof(float));
	float* out_l = (float*)calloc(N, sizeof(float));
	float* out_r = (float*)calloc(N, sizeof(float));

	for (uint32_t i = 0; i < N; ++i) {
		float s = 0.5f * sinf((float)(2.0 * M_PI * 440.0 * (double)i / sr));
		in_l[i] = s; in_r[i] = s;
	}

	float a4_ref = 440.0f, enable = 1.0f;
	float freq_hz = 0.f, midi_note = -1.f, cents = 0.f, conf = 0.f;

	LV2_Handle h = d->instantiate(d, sr, ".", NULL);
	d->connect_port(h, 0, &a4_ref);
	d->connect_port(h, 1, &enable);
	d->connect_port(h, 2, &freq_hz);
	d->connect_port(h, 3, &midi_note);
	d->connect_port(h, 4, &cents);
	d->connect_port(h, 5, &conf);
	d->activate(h);
	run_chunked(d, h, 6, 7, 8, 9, in_l, in_r, out_l, out_r, N, 64);

	CHECK(max_abs_diff(in_l, out_l, N) == 0.0f && max_abs_diff(in_r, out_r, N) == 0.0f,
	      "bit-exact zero-latency stereo pass-through");
	CHECK(fabsf(freq_hz - 440.0f) < 0.25f && midi_note == 69.0f && fabsf(cents) < 1.0f && conf > 0.95f,
	      "440 Hz A4 tracking within +/-1 cent (freq=%.3f Hz, midi=%.0f, cents=%+.3f, conf=%.4f)",
	      freq_hz, midi_note, cents, conf);

	/* Block-size invariance: 441 */
	float f64 = freq_hz;
	d->activate(h);
	run_chunked(d, h, 6, 7, 8, 9, in_l, in_r, out_l, out_r, N, 441);
	CHECK(fabsf(freq_hz - f64) < 0.2f && fabsf(cents) < 1.0f,
	      "block-size invariance 64 vs 441 (f64=%.3f Hz, f441=%.3f Hz)", f64, freq_hz);

	/* Silence returns no pitch */
	memset(in_l, 0, N * sizeof(float));
	memset(in_r, 0, N * sizeof(float));
	run_chunked(d, h, 6, 7, 8, 9, in_l, in_r, out_l, out_r, N, 256);
	CHECK(freq_hz == 0.0f && midi_note == -1.0f && conf == 0.0f,
	      "silence clears pitch (freq=%.1f, midi=%.0f, conf=%.2f)", freq_hz, midi_note, conf);

	d->cleanup(h);
	free(in_l); free(in_r); free(out_l); free(out_r);
}

/* ------------------------------------------------------------------ */
/* 4. hx-conv                                                         */
/* ------------------------------------------------------------------ */
static void test_hx_conv(void)
{
	printf("\n=== 4. hx-conv (urn:hypnomix:conv) ===\n");
	const double sr = 48000.0;
	const LV2_Descriptor* d = hx_desc_conv(0);
	CHECK(d && !strcmp(d->URI, "urn:hypnomix:conv"), "descriptor URI matches");

	MockUridMap umap; memset(&umap, 0, sizeof(umap));
	LV2_URID_Map map_feat = { &umap, mock_urid_map };
	SyncWorker sw; memset(&sw, 0, sizeof(sw));
	sw.iface = (const LV2_Worker_Interface*)d->extension_data(LV2_WORKER__interface);
	LV2_Worker_Schedule sched_feat = { &sw, sync_schedule };
	LV2_Feature f1 = { LV2_URID__map, &map_feat };
	LV2_Feature f2 = { LV2_WORKER__schedule, &sched_feat };
	const LV2_Feature* feats[] = { &f1, &f2, NULL };

	LV2_Handle h = d->instantiate(d, sr, ".", feats);
	sw.inst = h;
	CHECK(h != NULL, "instantiated with URID + Worker");

	const uint32_t N = 72000; /* 1.5 s */
	float* in_l  = (float*)calloc(N, sizeof(float));
	float* in_r  = (float*)calloc(N, sizeof(float));
	float* out_l = (float*)calloc(N, sizeof(float));
	float* out_r = (float*)calloc(N, sizeof(float));
	float* out_l2 = (float*)calloc(N, sizeof(float));
	float* out_r2 = (float*)calloc(N, sizeof(float));
	in_l[0] = 1.0f; in_r[0] = 1.0f;

	float ir_type = 1.f; /* Hall */
	float predelay = 0.f, decay = 100.f, low_cut = 20.f, high_cut = 20000.f;
	float width = 100.f, algo_blend = 0.f, mix = 100.f, enable = 1.f;

	d->connect_port(h, 0, NULL);
	d->connect_port(h, 1, NULL);
	d->connect_port(h, 2, &ir_type);
	d->connect_port(h, 3, &predelay);
	d->connect_port(h, 4, &decay);
	d->connect_port(h, 5, &low_cut);
	d->connect_port(h, 6, &high_cut);
	d->connect_port(h, 7, &width);
	d->connect_port(h, 8, &algo_blend);
	d->connect_port(h, 9, &mix);
	d->connect_port(h, 10, &enable);
	d->activate(h);

	run_chunked(d, h, 11, 12, 13, 14, in_l, in_r, out_l, out_r, N, 64);
	float rms_early = buf_rms(out_l, 0, 12000);
	float rms_mid   = buf_rms(out_l, 12000, 36000);
	float rms_late  = buf_rms(out_l, 48000, 72000);
	CHECK(all_finite(out_l, out_r, N) && rms_early > rms_mid && rms_mid > rms_late && rms_mid > 1e-4f,
	      "Hall IR convolution decays monotonically (early=%.5f > mid=%.5f > late=%.5f)",
	      rms_early, rms_mid, rms_late);

	/* Block-size invariance: 64 vs 441 */
	d->activate(h);
	run_chunked(d, h, 11, 12, 13, 14, in_l, in_r, out_l2, out_r2, 24000, 441);
	float bdiff = fmaxf(max_abs_diff(out_l, out_l2, 24000), max_abs_diff(out_r, out_r2, 24000));
	CHECK(bdiff < 1e-5f, "block-size invariance 64 vs 441 (max_diff=%g)", bdiff);

	/* External WAV IR load via LV2 patch:Set */
	const char* ir_path = "/tmp/hx_test_ir_v060.wav";
	float ir_buf[2048]; memset(ir_buf, 0, sizeof(ir_buf));
	ir_buf[480] = 1.0f; /* 10 ms spike */
	CHECK(write_wav_stereo(ir_path, ir_buf, ir_buf, 2048, 48000), "wrote temp WAV IR");

	uint8_t atom_buf[1024];
	LV2_Atom_Forge forge;
	lv2_atom_forge_init(&forge, &map_feat);
	lv2_atom_forge_set_buffer(&forge, atom_buf, sizeof(atom_buf));
	LV2_Atom_Forge_Frame seq, obj;
	lv2_atom_forge_sequence_head(&forge, &seq, 0);
	lv2_atom_forge_frame_time(&forge, 0);
	lv2_atom_forge_object(&forge, &obj, 0, mock_urid_map(&umap, LV2_PATCH__Set));
	lv2_atom_forge_key(&forge, mock_urid_map(&umap, LV2_PATCH__property));
	lv2_atom_forge_urid(&forge, mock_urid_map(&umap, "urn:hypnomix:conv:ir"));
	lv2_atom_forge_key(&forge, mock_urid_map(&umap, LV2_PATCH__value));
	lv2_atom_forge_path(&forge, ir_path, (uint32_t)strlen(ir_path));
	lv2_atom_forge_pop(&forge, &obj);
	lv2_atom_forge_pop(&forge, &seq);

	ir_type = 4.f; /* Custom IR */
	d->activate(h);
	d->connect_port(h, 0, atom_buf);
	float z = 0.f, zo = 0.f;
	d->connect_port(h, 11, &z); d->connect_port(h, 12, &z);
	d->connect_port(h, 13, &zo); d->connect_port(h, 14, &zo);
	d->run(h, 1); /* triggers patch:Set -> synchronous worker loads IR */
	d->connect_port(h, 0, NULL);
	d->activate(h);
	run_chunked(d, h, 11, 12, 13, 14, in_l, in_r, out_l, out_r, 4096, 128);
	float pk_at_10ms = buf_peak(out_l, 475, 485);
	float pk_before  = buf_peak(out_l, 0, 470);
	CHECK(all_finite(out_l, out_r, 4096) && pk_at_10ms > 0.5f && pk_before < 1e-4f,
	      "patch:Set WAV IR convolution spike at 10ms (at10ms=%.3f, before=%.5f)", pk_at_10ms, pk_before);
	remove(ir_path);

	/* Hybrid Algo FDN blend */
	ir_type = 0.f; algo_blend = 50.f;
	d->activate(h);
	run_chunked(d, h, 11, 12, 13, 14, in_l, in_r, out_l, out_r, 24000, 256);
	CHECK(all_finite(out_l, out_r, 24000) && buf_rms(out_l, 4000, 20000) > 1e-4f,
	      "Hybrid FDN blend finite with tail");

	d->cleanup(h);
	free(in_l); free(in_r); free(out_l); free(out_r); free(out_l2); free(out_r2);
}

/* ------------------------------------------------------------------ */
/* 5. hx-shifter                                                      */
/* ------------------------------------------------------------------ */
static void test_hx_shifter(void)
{
	printf("\n=== 5. hx-shifter (urn:hypnomix:shifter) ===\n");
	const double sr = 48000.0;
	const LV2_Descriptor* d = hx_desc_shifter(0);
	CHECK(d && !strcmp(d->URI, "urn:hypnomix:shifter"), "descriptor URI matches");

	const uint32_t N = 24000;
	float* in_l  = (float*)calloc(N, sizeof(float));
	float* in_r  = (float*)calloc(N, sizeof(float));
	float* out_l = (float*)calloc(N, sizeof(float));
	float* out_r = (float*)calloc(N, sizeof(float));
	float* out_l2 = (float*)calloc(N, sizeof(float));
	float* out_r2 = (float*)calloc(N, sizeof(float));
	for (uint32_t i = 0; i < N; ++i) {
		float s = 0.5f * sinf((float)(2.0 * M_PI * 440.0 * (double)i / sr));
		in_l[i] = s; in_r[i] = s;
	}

	float p[12] = { 0.f, 12.f, 0.f, 0.f, 0.f, 0.f, 0.f, 20000.f, 1.f, 0.f, 100.f, 1.f };
	LV2_Handle h = d->instantiate(d, sr, ".", NULL);
	for (uint32_t i = 0; i < 12; ++i) d->connect_port(h, i, &p[i]);

	/* Pitch mode +12 st: 440 Hz -> ~880 Hz */
	d->activate(h);
	run_chunked(d, h, 12, 13, 14, 15, in_l, in_r, out_l, out_r, N, 64);
	float f_pitch = est_freq_dft(out_l, 8000, 4096, sr, 700.f, 1050.f, 2.f);
	CHECK(all_finite(out_l, out_r, N) && fabsf(f_pitch - 880.f) < 15.f,
	      "Pitch mode +12st shifts 440 Hz -> %.1f Hz", f_pitch);

	/* Freq mode (Hilbert SSB) +200 Hz: 440 Hz -> 640 Hz (not 240 Hz!) */
	p[0] = 1.f; p[3] = 200.f;
	d->activate(h);
	run_chunked(d, h, 12, 13, 14, 15, in_l, in_r, out_l, out_r, N, 64);
	float f_ssb = est_freq_dft(out_l, 8000, 4096, sr, 150.f, 800.f, 2.f);
	CHECK(all_finite(out_l, out_r, N) && fabsf(f_ssb - 640.f) < 6.f,
	      "Hilbert SSB Freq mode +200 Hz shifts 440 Hz -> %.1f Hz", f_ssb);

	/* Block-size invariance: 64 vs 441 */
	d->activate(h);
	run_chunked(d, h, 12, 13, 14, 15, in_l, in_r, out_l2, out_r2, N, 441);
	float bdiff = fmaxf(max_abs_diff(out_l, out_l2, N), max_abs_diff(out_r, out_r2, N));
	CHECK(bdiff < 1e-5f, "block-size invariance 64 vs 441 (max_diff=%g)", bdiff);

	/* RingMod mode */
	p[0] = 2.f; p[3] = 200.f;
	d->activate(h);
	run_chunked(d, h, 12, 13, 14, 15, in_l, in_r, out_l, out_r, N, 256);
	CHECK(all_finite(out_l, out_r, N) && buf_rms(out_l, 4000, N) > 0.1f,
	      "RingMod mode finite and active (rms=%.3f)", buf_rms(out_l, 4000, N));

	d->cleanup(h);
	free(in_l); free(in_r); free(out_l); free(out_r); free(out_l2); free(out_r2);
}

/* ------------------------------------------------------------------ */
/* 6. hx-autopan                                                      */
/* ------------------------------------------------------------------ */
static void test_hx_autopan(void)
{
	printf("\n=== 6. hx-autopan (urn:hypnomix:autopan) ===\n");
	const double sr = 48000.0;
	const LV2_Descriptor* d = hx_desc_autopan(0);
	CHECK(d && !strcmp(d->URI, "urn:hypnomix:autopan"), "descriptor URI matches");

	const uint32_t N = 24000;
	float* in_l  = (float*)calloc(N, sizeof(float));
	float* in_r  = (float*)calloc(N, sizeof(float));
	float* out_l = (float*)calloc(N, sizeof(float));
	float* out_r = (float*)calloc(N, sizeof(float));
	float* out_l2 = (float*)calloc(N, sizeof(float));
	float* out_r2 = (float*)calloc(N, sizeof(float));
	for (uint32_t i = 0; i < N; ++i) { in_l[i] = 1.0f; in_r[i] = 1.0f; }

	float p[10] = { 100.f, 0.f, 4.0f, 4.f, 180.f, 0.f, 0.f, 0.f, 0.f, 1.f };
	LV2_Handle h = d->instantiate(d, sr, ".", NULL);
	for (uint32_t i = 0; i < 10; ++i) d->connect_port(h, i, &p[i]);
	d->connect_port(h, 10, NULL);
	d->activate(h);
	run_chunked(d, h, 11, 12, 13, 14, in_l, in_r, out_l, out_r, N, 64);

	float min_l = 1e9f, max_l = -1e9f, max_sum_err = 0.f;
	for (uint32_t i = 0; i < N; ++i) {
		if (out_l[i] < min_l) min_l = out_l[i];
		if (out_l[i] > max_l) max_l = out_l[i];
		float err = fabsf((out_l[i] + out_r[i]) - 1.0f);
		if (err > max_sum_err) max_sum_err = err;
	}
	CHECK(all_finite(out_l, out_r, N) && min_l < 0.01f && max_l > 0.99f && max_sum_err < 1e-4f,
	      "180-deg AutoPan L/R anti-phase modulation (L=[%.3f..%.3f], |L+R-1|=%g)", min_l, max_l, max_sum_err);

	/* Block-size invariance: 64 vs 441 */
	d->activate(h);
	run_chunked(d, h, 11, 12, 13, 14, in_l, in_r, out_l2, out_r2, N, 441);
	float bdiff = fmaxf(max_abs_diff(out_l, out_l2, N), max_abs_diff(out_r, out_r2, N));
	CHECK(bdiff < 1e-6f, "block-size invariance 64 vs 441 (max_diff=%g)", bdiff);

	d->cleanup(h);
	free(in_l); free(in_r); free(out_l); free(out_r); free(out_l2); free(out_r2);
}

/* ------------------------------------------------------------------ */
/* 7. hx-drumbuss                                                     */
/* ------------------------------------------------------------------ */
static void test_hx_drumbuss(void)
{
	printf("\n=== 7. hx-drumbuss (urn:hypnomix:drumbuss) ===\n");
	const double sr = 48000.0;
	const LV2_Descriptor* d = hx_desc_drumbuss(0);
	CHECK(d && !strcmp(d->URI, "urn:hypnomix:drumbuss"), "descriptor URI matches");

	const uint32_t N = 16384;
	float* in_l  = (float*)calloc(N, sizeof(float));
	float* in_r  = (float*)calloc(N, sizeof(float));
	float* out_l = (float*)calloc(N, sizeof(float));
	float* out_r = (float*)calloc(N, sizeof(float));
	float* out_l2 = (float*)calloc(N, sizeof(float));
	float* out_r2 = (float*)calloc(N, sizeof(float));

	/* Synthetic drum hit: 5ms burst at 200Hz + 60Hz sub kick, followed by sustain */
	for (uint32_t i = 0; i < N; ++i) {
		double t = (double)i / sr;
		float env = (t < 0.008) ? 0.8f : (float)(0.25 * exp(-(t - 0.008) / 0.08));
		float s = env * (0.6f * sinf((float)(2.0 * M_PI * 55.0 * t)) + 0.4f * sinf((float)(2.0 * M_PI * 220.0 * t)));
		in_l[i] = s; in_r[i] = s;
	}

	float p[12] = { 0.f, 0.f, 0.f, 20000.f, 100.f, 55.f, 0.f, 70.f, 0.f, 0.f, 100.f, 1.f };
	LV2_Handle h = d->instantiate(d, sr, ".", NULL);
	for (uint32_t i = 0; i < 12; ++i) d->connect_port(h, i, &p[i]);

	/* Transient boost vs transient cut */
	d->activate(h);
	run_chunked(d, h, 12, 13, 14, 15, in_l, in_r, out_l, out_r, N, 64);
	float pk_boost = buf_peak(out_l, 0, 1024);

	p[4] = -100.f;
	d->activate(h);
	run_chunked(d, h, 12, 13, 14, 15, in_l, in_r, out_l2, out_r2, N, 64);
	float pk_cut = buf_peak(out_l2, 0, 1024);
	CHECK(all_finite(out_l, out_r, N) && pk_boost > pk_cut * 1.25f,
	      "Transient Shaper boosts vs cuts attack (boost=%.3f, cut=%.3f)", pk_boost, pk_cut);

	/* Boom sub-enhancer adds low-end resonant tail */
	p[4] = 0.f; p[6] = 0.f;
	d->activate(h);
	run_chunked(d, h, 12, 13, 14, 15, in_l, in_r, out_l, out_r, N, 128);
	float tail_noboom = buf_rms(out_l, 4000, 12000);

	p[6] = 100.f; p[7] = 85.f;
	d->activate(h);
	run_chunked(d, h, 12, 13, 14, 15, in_l, in_r, out_l, out_r, N, 128);
	float tail_boom = buf_rms(out_l, 4000, 12000);
	CHECK(all_finite(out_l, out_r, N) && tail_boom > tail_noboom * 1.4f,
	      "Boom sub-enhancer adds resonant tail (off=%.4f, on=%.4f)", tail_noboom, tail_boom);

	/* Block-size invariance: 64 vs 441 with full chain active */
	p[0] = 1.f; p[1] = 50.f; p[2] = 40.f; p[8] = 1.f;
	d->activate(h);
	run_chunked(d, h, 12, 13, 14, 15, in_l, in_r, out_l, out_r, N, 64);
	d->activate(h);
	run_chunked(d, h, 12, 13, 14, 15, in_l, in_r, out_l2, out_r2, N, 441);
	float bdiff = fmaxf(max_abs_diff(out_l, out_l2, N), max_abs_diff(out_r, out_r2, N));
	CHECK(all_finite(out_l, out_r, N) && bdiff < 1e-6f,
	      "full chain + block-size invariance 64 vs 441 (max_diff=%g)", bdiff);

	d->cleanup(h);
	free(in_l); free(in_r); free(out_l); free(out_r); free(out_l2); free(out_r2);
}

/* ------------------------------------------------------------------ */
/* 8. hx-looper                                                       */
/* ------------------------------------------------------------------ */
static void test_hx_looper(void)
{
	printf("\n=== 8. hx-looper (urn:hypnomix:looper) ===\n");
	const double sr = 48000.0;
	const LV2_Descriptor* d = hx_desc_looper(0);
	CHECK(d && !strcmp(d->URI, "urn:hypnomix:looper"), "descriptor URI matches");

	const uint32_t L = 12000; /* 0.25 s */
	float* in_l  = (float*)calloc(L, sizeof(float));
	float* in_r  = (float*)calloc(L, sizeof(float));
	float* zero  = (float*)calloc(L, sizeof(float));
	float* out_l = (float*)calloc(L, sizeof(float));
	float* out_r = (float*)calloc(L, sizeof(float));
	float* out_l2 = (float*)calloc(L, sizeof(float));
	float* out_r2 = (float*)calloc(L, sizeof(float));

	/* Asymmetric ramp+sine so Reverse is clearly distinguishable */
	for (uint32_t i = 0; i < L; ++i) {
		float ramp = (float)i / (float)L;
		in_l[i] = 0.4f * ramp * sinf((float)(2.0 * M_PI * 440.0 * (double)i / sr));
		in_r[i] = in_l[i];
	}

	float state = 0.f, rev = 0.f, speed = 1.f, fb = 100.f, mix = 100.f, enable = 1.f;
	float loop_sec = 0.f, phase = 0.f, state_out = 0.f;

	LV2_Handle h = d->instantiate(d, sr, ".", NULL);
	d->connect_port(h, 0, &state);
	d->connect_port(h, 1, &rev);
	d->connect_port(h, 2, &speed);
	d->connect_port(h, 3, &fb);
	d->connect_port(h, 4, &mix);
	d->connect_port(h, 5, &enable);
	d->connect_port(h, 6, &loop_sec);
	d->connect_port(h, 7, &phase);
	d->connect_port(h, 8, &state_out);
	d->activate(h);

	/* 1. Record 0.25 s */
	state = 1.f;
	run_chunked(d, h, 9, 10, 11, 12, in_l, in_r, out_l, out_r, L, 64);
	CHECK(fabsf(loop_sec - 0.25f) < 0.002f && state_out == 1.f,
	      "Record captured 0.25s loop (loop_sec=%.4f, state_out=%.0f)", loop_sec, state_out);

	/* 2. Play with silent input */
	state = 2.f;
	run_chunked(d, h, 9, 10, 11, 12, zero, zero, out_l, out_r, L, 64);
	float play_rms = buf_rms(out_l, 100, L - 100);
	float play_first_q = buf_rms(out_l, 100, L / 4);
	float play_last_q  = buf_rms(out_l, 3 * L / 4, L - 100);
	CHECK(all_finite(out_l, out_r, L) && play_rms > 0.1f && play_last_q > play_first_q * 2.0f,
	      "Play reproduces loop (rms=%.4f, first_q=%.4f < last_q=%.4f)", play_rms, play_first_q, play_last_q);

	/* 3. Overdub 880 Hz constant sine */
	float* od = (float*)calloc(L, sizeof(float));
	for (uint32_t i = 0; i < L; ++i) od[i] = 0.35f * sinf((float)(2.0 * M_PI * 880.0 * (double)i / sr));
	state = 3.f;
	run_chunked(d, h, 9, 10, 11, 12, od, od, out_l, out_r, L, 64);
	state = 2.f;
	run_chunked(d, h, 9, 10, 11, 12, zero, zero, out_l, out_r, L, 64);
	float od_rms = buf_rms(out_l, 100, L - 100);
	CHECK(od_rms > play_rms * 1.25f, "Overdub layered audio (play=%.4f -> overdub=%.4f)", play_rms, od_rms);

	/* 4. Undo reverts overdub */
	state = 5.f;
	run_chunked(d, h, 9, 10, 11, 12, zero, zero, out_l, out_r, L, 64);
	float undo_rms = buf_rms(out_l, 100, L - 100);
	CHECK(fabsf(undo_rms - play_rms) < 0.01f, "Undo restored pre-overdub layer (undo=%.4f vs orig=%.4f)", undo_rms, play_rms);

	/* 5. Reverse flips ramp envelope (now first quarter louder than last quarter!) */
	state = 2.f; rev = 1.f;
	run_chunked(d, h, 9, 10, 11, 12, zero, zero, out_l, out_r, L, 64);
	float rev_first_q = buf_rms(out_l, 100, L / 4);
	float rev_last_q  = buf_rms(out_l, 3 * L / 4, L - 100);
	CHECK(rev_first_q > rev_last_q * 2.0f, "Reverse plays backwards (first_q=%.4f > last_q=%.4f)", rev_first_q, rev_last_q);

	/* 6. Clear empties loop */
	rev = 0.f; state = 4.f;
	run_chunked(d, h, 9, 10, 11, 12, zero, zero, out_l, out_r, 512, 64);
	CHECK(loop_sec == 0.0f && state_out == 0.0f && buf_rms(out_l, 0, 512) == 0.0f,
	      "Clear resets loop (loop_sec=%.2f, state_out=%.0f)", loop_sec, state_out);

	/* 7. Block-size invariance 64 vs 441 */
	d->activate(h); state = 1.f;
	run_chunked(d, h, 9, 10, 11, 12, in_l, in_r, out_l, out_r, L, 64);
	state = 2.f;
	run_chunked(d, h, 9, 10, 11, 12, zero, zero, out_l, out_r, L, 64);

	d->activate(h); state = 1.f;
	run_chunked(d, h, 9, 10, 11, 12, in_l, in_r, out_l2, out_r2, L, 441);
	state = 2.f;
	run_chunked(d, h, 9, 10, 11, 12, zero, zero, out_l2, out_r2, L, 441);
	float bdiff = fmaxf(max_abs_diff(out_l, out_l2, L), max_abs_diff(out_r, out_r2, L));
	CHECK(bdiff < 1e-6f, "block-size invariance 64 vs 441 (max_diff=%g)", bdiff);

	d->cleanup(h);
	free(in_l); free(in_r); free(zero); free(out_l); free(out_r); free(out_l2); free(out_r2); free(od);
}

/* ------------------------------------------------------------------ */
/* 9. hx-synth                                                        */
/* ------------------------------------------------------------------ */
static void forge_midi_msg(LV2_Atom_Forge* forge, LV2_URID u_midi, int64_t t, const uint8_t* bytes, uint32_t len)
{
	lv2_atom_forge_frame_time(forge, t);
	lv2_atom_forge_atom(forge, len, u_midi);
	lv2_atom_forge_write(forge, bytes, len);
}

static void test_hx_synth(void)
{
	printf("\n=== 9. hx-synth (urn:hypnomix:synth) ===\n");
	const double sr = 48000.0;
	const LV2_Descriptor* d = hx_desc_synth(0);
	CHECK(d && !strcmp(d->URI, "urn:hypnomix:synth"), "descriptor URI matches");

	MockUridMap umap; memset(&umap, 0, sizeof(umap));
	LV2_URID_Map map_feat = { &umap, mock_urid_map };
	LV2_Feature f1 = { LV2_URID__map, &map_feat };
	const LV2_Feature* feats[] = { &f1, NULL };

	LV2_Handle h = d->instantiate(d, sr, ".", feats);
	CHECK(h != NULL, "instantiated hx-synth");

	LV2_URID u_midi = mock_urid_map(&umap, LV2_MIDI__MidiEvent);
	LV2_Atom_Forge forge;
	lv2_atom_forge_init(&forge, &map_feat);

	float p[47];
	memset(p, 0, sizeof(p));
	p[3] = 0.f;     /* osc1 Sine (clean pitch measurement) */
	p[4] = 0.5f;
	p[5] = 0.f;     /* osc2 Sine */
	p[6] = 0.5f;
	p[7] = 0.f; p[8] = 0.f; p[9] = 0.f; /* 100% Osc 1 */
	p[10] = 0.f; p[11] = 0.f; p[12] = 2.f;
	p[13] = 0.f;    /* filter Off for pure pitch test */
	p[14] = 8000.f; p[15] = 0.1f; p[16] = 0.f; p[17] = 0.f; p[18] = 0.f;
	p[19] = 0.002f; p[20] = 0.1f; p[21] = 1.0f; p[22] = 0.05f;
	p[23] = 0.002f; p[24] = 0.1f; p[25] = 0.5f; p[26] = 0.05f;
	p[27] = 3.f; p[28] = 0.f; p[29] = 0.f;
	p[30] = 0.5f; p[31] = 0.f; p[32] = 0.f;
	p[33] = 0.f; p[34] = 16.f;
	p[35] = 0.f; p[36] = 0.6f; p[37] = 0.f; p[38] = 0.35f; p[39] = 35.f;
	p[40] = 48.f;   /* MPE bend range = 48 st */
	p[41] = 2.f; p[42] = 0.3f; p[43] = 1.5f; p[44] = 0.25f; p[45] = 80.f;
	p[46] = 0.f;    /* 0 dB output */

	for (uint32_t i = 3; i < 47; ++i) d->connect_port(h, i, &p[i]);

	const uint32_t N = 8192;
	float* out_l = (float*)calloc(N, sizeof(float));
	float* out_r = (float*)calloc(N, sizeof(float));
	float* out_l2 = (float*)calloc(N, sizeof(float));
	float* out_r2 = (float*)calloc(N, sizeof(float));
	uint8_t mbuf[2048];
	uint8_t empty_buf[64];

	/* Prepare empty MIDI sequence */
	lv2_atom_forge_set_buffer(&forge, empty_buf, sizeof(empty_buf));
	LV2_Atom_Forge_Frame eseq;
	lv2_atom_forge_sequence_head(&forge, &eseq, 0);
	lv2_atom_forge_pop(&forge, &eseq);

	/* 1. MPE Pitch Bend test: Note A4 (69) on Ch 2, then bend +12 st (+0.25 of 48 st => raw 10240) */
	lv2_atom_forge_set_buffer(&forge, mbuf, sizeof(mbuf));
	LV2_Atom_Forge_Frame seq;
	lv2_atom_forge_sequence_head(&forge, &seq, 0);
	uint8_t note_on[3] = { 0x91, 69, 100 }; /* ch 1 (MIDI ch 2), A4 */
	forge_midi_msg(&forge, u_midi, 0, note_on, 3);
	lv2_atom_forge_pop(&forge, &seq);

	d->activate(h);
	d->connect_port(h, 0, mbuf);
	d->connect_port(h, 1, out_l);
	d->connect_port(h, 2, out_r);
	d->run(h, 4096);
	float f_base = est_freq_zc(out_l, 512, 4096, sr);

	/* Now send MPE pitch bend +12 semitones (+2048 from 8192 => 10240 => LSB=0, MSB=80) */
	lv2_atom_forge_set_buffer(&forge, mbuf, sizeof(mbuf));
	lv2_atom_forge_sequence_head(&forge, &seq, 0);
	uint8_t pb[3] = { 0xE1, 0, 80 }; /* raw = 80 << 7 = 10240 => (10240-8192)/8192 = +0.25 * 48 = +12 st */
	forge_midi_msg(&forge, u_midi, 0, pb, 3);
	lv2_atom_forge_pop(&forge, &seq);

	d->connect_port(h, 0, mbuf);
	d->connect_port(h, 1, out_l);
	d->connect_port(h, 2, out_r);
	d->run(h, 4096);
	float f_bent = est_freq_zc(out_l, 512, 4096, sr);
	CHECK(all_finite(out_l, out_r, 4096) && fabsf(f_base - 440.f) < 2.f && fabsf(f_bent - 880.f) < 4.f,
	      "MPE 48-st Pitch Bend shifts A4 %.1f Hz -> %.1f Hz (+12 st)", f_base, f_bent);

	/* 2. 16-voice polyphony + SuperSaw + LP24 + Chorus + Delay + Release to silence */
	p[3] = 4.f; p[5] = 6.f; p[9] = 40.f; p[13] = 2.f; p[14] = 2500.f; p[35] = 35.f; p[37] = 25.f;
	lv2_atom_forge_set_buffer(&forge, mbuf, sizeof(mbuf));
	lv2_atom_forge_sequence_head(&forge, &seq, 0);
	for (int v = 0; v < 16; ++v) {
		uint8_t on[3] = { (uint8_t)(0x90 | (v & 0x0F)), (uint8_t)(48 + v), 96 };
		forge_midi_msg(&forge, u_midi, 0, on, 3);
	}
	lv2_atom_forge_pop(&forge, &seq);

	d->activate(h);
	d->connect_port(h, 0, mbuf);
	d->connect_port(h, 1, out_l);
	d->connect_port(h, 2, out_r);
	d->run(h, 4096);
	float poly_rms = buf_rms(out_l, 512, 4096);
	CHECK(all_finite(out_l, out_r, 4096) && poly_rms > 0.1f,
	      "16-voice polyphonic SuperSaw+FM+SVF+FX active (rms=%.4f)", poly_rms);

	/* Block-size invariance: 64 vs 441 (note triggered at frame 0, followed by empty blocks) */
	p[3] = 2.f; p[5] = 3.f; p[13] = 2.f; p[35] = 20.f; p[37] = 0.f;
	lv2_atom_forge_set_buffer(&forge, mbuf, sizeof(mbuf));
	lv2_atom_forge_sequence_head(&forge, &seq, 0);
	uint8_t n60[3] = { 0x90, 60, 100 };
	forge_midi_msg(&forge, u_midi, 0, n60, 3);
	lv2_atom_forge_pop(&forge, &seq);

	for (int pass = 0; pass < 2; ++pass) {
		uint32_t blk = (pass == 0) ? 64 : 441;
		float* ol = (pass == 0) ? out_l : out_l2;
		float* orr = (pass == 0) ? out_r : out_r2;
		d->activate(h);
		uint32_t pos = 0;
		while (pos < N) {
			uint32_t n = (N - pos < blk) ? (N - pos) : blk;
			d->connect_port(h, 0, pos == 0 ? (void*)mbuf : (void*)empty_buf);
			d->connect_port(h, 1, ol + pos);
			d->connect_port(h, 2, orr + pos);
			d->run(h, n);
			pos += n;
		}
	}
	float bdiff = fmaxf(max_abs_diff(out_l, out_l2, N), max_abs_diff(out_r, out_r2, N));
	CHECK(bdiff < 1e-6f, "block-size invariance 64 vs 441 (max_diff=%g)", bdiff);

	d->cleanup(h);
	free(out_l); free(out_r); free(out_l2); free(out_r2);
}

/* ------------------------------------------------------------------ */
/* 10. hx-vocoder                                                     */
/* ------------------------------------------------------------------ */
static void test_hx_vocoder(void)
{
	printf("\n=== 10. hx-vocoder (urn:hypnomix:vocoder) ===\n");
	const double sr = 48000.0;
	const LV2_Descriptor* d = hx_desc_vocoder(0);
	CHECK(d && !strcmp(d->URI, "urn:hypnomix:vocoder"), "descriptor URI matches");

	const uint32_t N = 16384;
	float* in_l  = (float*)calloc(N, sizeof(float));
	float* in_r  = (float*)calloc(N, sizeof(float));
	float* sc_l  = (float*)calloc(N, sizeof(float));
	float* sc_r  = (float*)calloc(N, sizeof(float));
	float* out_l = (float*)calloc(N, sizeof(float));
	float* out_r = (float*)calloc(N, sizeof(float));
	float* out_l2 = (float*)calloc(N, sizeof(float));
	float* out_r2 = (float*)calloc(N, sizeof(float));

	float p[9] = { 1.f, 110.f, 16.f, 0.f, 120.f, 30.f, 25.f, 100.f, 1.f };
	LV2_Handle h = d->instantiate(d, sr, ".", NULL);
	for (uint32_t i = 0; i < 9; ++i) d->connect_port(h, i, &p[i]);
	d->connect_port(h, 11, sc_l);
	d->connect_port(h, 12, sc_r);

	/* Silent modulator -> near-silent vocoder output even with Saw carrier */
	d->activate(h);
	run_chunked(d, h, 9, 10, 13, 14, in_l, in_r, out_l, out_r, N, 64);
	float rms_sil = buf_rms(out_l, 2048, N);

	/* Voiced modulator (500 Hz + 1500 Hz) -> strong carrier-modulated output */
	for (uint32_t i = 0; i < N; ++i) {
		double t = (double)i / sr;
		float m = 0.5f * sinf((float)(2.0 * M_PI * 500.0 * t)) + 0.35f * sinf((float)(2.0 * M_PI * 1500.0 * t));
		in_l[i] = m; in_r[i] = m;
		sc_l[i] = 0.5f * sinf((float)(2.0 * M_PI * 220.0 * t));
		sc_r[i] = sc_l[i];
	}
	d->activate(h);
	run_chunked(d, h, 9, 10, 13, 14, in_l, in_r, out_l, out_r, N, 64);
	float rms_mod = buf_rms(out_l, 4096, N);
	CHECK(all_finite(out_l, out_r, N) && rms_sil < 1e-4f && rms_mod > 0.04f,
	      "Vocoder Saw carrier responds to modulator (silent=%.6f, voiced=%.4f)", rms_sil, rms_mod);

	/* Block-size invariance: 64 vs 441 */
	d->activate(h);
	run_chunked(d, h, 9, 10, 13, 14, in_l, in_r, out_l2, out_r2, N, 441);
	float bdiff = fmaxf(max_abs_diff(out_l, out_l2, N), max_abs_diff(out_r, out_r2, N));
	CHECK(bdiff < 1e-6f, "block-size invariance 64 vs 441 (max_diff=%g)", bdiff);

	/* External sidechain mode */
	p[0] = 2.f;
	d->activate(h);
	run_chunked(d, h, 9, 10, 13, 14, in_l, in_r, out_l, out_r, N, 256);
	CHECK(all_finite(out_l, out_r, N) && buf_rms(out_l, 4096, N) > 0.005f,
	      "External sidechain carrier mode active (rms=%.4f)", buf_rms(out_l, 4096, N));

	d->cleanup(h);
	free(in_l); free(in_r); free(sc_l); free(sc_r); free(out_l); free(out_r); free(out_l2); free(out_r2);
}

/* ------------------------------------------------------------------ */
/* 11. Upgraded a-comp (stereo)                                       */
/* ------------------------------------------------------------------ */
static void test_acomp_upgrade(void)
{
	printf("\n=== 11. a-comp#stereo upgrade (softclip + sc_hpf + sc_lpf) ===\n");
	const double sr = 48000.0;
	const LV2_Descriptor* d = hx_desc_acomp(1); /* stereo */
	CHECK(d && !strcmp(d->URI, "urn:ardour:a-comp#stereo"), "stereo descriptor URI matches");

	const uint32_t N = 16384;
	float* in_l  = (float*)calloc(N, sizeof(float));
	float* in_r  = (float*)calloc(N, sizeof(float));
	float* sc    = (float*)calloc(N, sizeof(float));
	float* out_l = (float*)calloc(N, sizeof(float));
	float* out_r = (float*)calloc(N, sizeof(float));
	float* out_l2 = (float*)calloc(N, sizeof(float));
	float* out_r2 = (float*)calloc(N, sizeof(float));
	for (uint32_t i = 0; i < N; ++i) {
		float s = 0.7f * sinf((float)(2.0 * M_PI * 60.0 * (double)i / sr)); /* 60 Hz sub-bass */
		in_l[i] = s; in_r[i] = s;
	}

	float att = 5.f, rel = 80.f, kn = 0.f, rat = 8.f, thr = -24.f, mak = 28.f;
	float gr = 0.f, inlvl = 0.f, outlvl = 0.f, sidech = 0.f, enable = 1.f;
	float range = 60.f, autorel = 0.f, mix = 100.f;
	float softclip = 0.f, sc_hpf = 20.f, sc_lpf = 20000.f;

	const LV2_Feature* feats[] = { NULL };
	LV2_Handle h = d->instantiate(d, sr, ".", feats);
	LV2_Handle h_new = d->instantiate(d, sr, ".", feats);

	LV2_Handle handles[2] = { h, h_new };
	for (int k = 0; k < 2; ++k) {
		d->connect_port(handles[k], 0, &att);     d->connect_port(handles[k], 1, &rel);
		d->connect_port(handles[k], 2, &kn);      d->connect_port(handles[k], 3, &rat);
		d->connect_port(handles[k], 4, &thr);     d->connect_port(handles[k], 5, &mak);
		d->connect_port(handles[k], 6, &gr);      d->connect_port(handles[k], 7, &inlvl);
		d->connect_port(handles[k], 8, &outlvl);  d->connect_port(handles[k], 9, &sidech);
		d->connect_port(handles[k], 10, &enable); d->connect_port(handles[k], 13, sc);
		d->connect_port(handles[k], 16, &range);  d->connect_port(handles[k], 17, &autorel);
		d->connect_port(handles[k], 18, &mix);
	}

	/* Backward compatibility: NULL extra ports vs default values on fresh instances => 100% bit-identical */
	d->connect_port(h, 19, NULL); d->connect_port(h, 20, NULL); d->connect_port(h, 21, NULL);
	d->activate(h);
	run_chunked(d, h, 11, 12, 14, 15, in_l, in_r, out_l, out_r, N, 256);
	float pk_noclip = buf_peak(out_l, 4096, N);
	float gr_nohpf  = gr;

	d->connect_port(h_new, 19, &softclip); d->connect_port(h_new, 20, &sc_hpf); d->connect_port(h_new, 21, &sc_lpf);
	d->activate(h_new);
	run_chunked(d, h_new, 11, 12, 14, 15, in_l, in_r, out_l2, out_r2, N, 256);
	CHECK(max_abs_diff(out_l, out_l2, N) == 0.0f && max_abs_diff(out_r, out_r2, N) == 0.0f,
	      "backward-compatible defaults are 100%% bit-identical to legacy ports");

	/* Soft Clip limits output <= 1.0 despite +28 dB makeup */
	softclip = 1.f;
	d->activate(h_new);
	run_chunked(d, h_new, 11, 12, 14, 15, in_l, in_r, out_l, out_r, N, 256);
	float pk_clip = buf_peak(out_l, 4096, N);
	CHECK(all_finite(out_l, out_r, N) && pk_noclip > 2.0f && pk_clip <= 1.0001f,
	      "softclip clamps peaks <= 1.0 (off=%.3f, on=%.4f)", pk_noclip, pk_clip);

	/* Sidechain HPF @ 1000 Hz ignores 60 Hz sub-bass */
	softclip = 0.f; sc_hpf = 1000.f; mak = 0.f;
	d->activate(h_new);
	run_chunked(d, h_new, 11, 12, 14, 15, in_l, in_r, out_l, out_r, N, 256);
	float gr_hpf = gr;
	CHECK(gr_nohpf > 10.f && gr_hpf < 1.f,
	      "sc_hpf 1000 Hz ignores 60 Hz sub-bass (GR off=%.2f dB, HPF=%.2f dB)", gr_nohpf, gr_hpf);

	/* Block-size invariance: 64 vs 441 */
	softclip = 1.f; sc_hpf = 200.f; sc_lpf = 8000.f;
	LV2_Handle h_b1 = d->instantiate(d, sr, ".", feats);
	LV2_Handle h_b2 = d->instantiate(d, sr, ".", feats);
	LV2_Handle bhandles[2] = { h_b1, h_b2 };
	float b_gr[2] = { 0.f, 0.f }, b_in[2] = { 0.f, 0.f }, b_out[2] = { 0.f, 0.f };
	for (int k = 0; k < 2; ++k) {
		d->connect_port(bhandles[k], 0, &att);      d->connect_port(bhandles[k], 1, &rel);
		d->connect_port(bhandles[k], 2, &kn);       d->connect_port(bhandles[k], 3, &rat);
		d->connect_port(bhandles[k], 4, &thr);      d->connect_port(bhandles[k], 5, &mak);
		d->connect_port(bhandles[k], 6, &b_gr[k]);  d->connect_port(bhandles[k], 7, &b_in[k]);
		d->connect_port(bhandles[k], 8, &b_out[k]); d->connect_port(bhandles[k], 9, &sidech);
		d->connect_port(bhandles[k], 10, &enable);  d->connect_port(bhandles[k], 13, sc);
		d->connect_port(bhandles[k], 16, &range);   d->connect_port(bhandles[k], 17, &autorel);
		d->connect_port(bhandles[k], 18, &mix);     d->connect_port(bhandles[k], 19, &softclip);
		d->connect_port(bhandles[k], 20, &sc_hpf);  d->connect_port(bhandles[k], 21, &sc_lpf);
		d->activate(bhandles[k]);
	}
	run_chunked(d, h_b1, 11, 12, 14, 15, in_l, in_r, out_l, out_r, N, 64);
	run_chunked(d, h_b2, 11, 12, 14, 15, in_l, in_r, out_l2, out_r2, N, 441);
	float bdiff = fmaxf(max_abs_diff(out_l, out_l2, N), max_abs_diff(out_r, out_r2, N));
	CHECK(bdiff < 1e-6f, "block-size invariance 64 vs 441 (max_diff=%g)", bdiff);

	d->cleanup(h);
	d->cleanup(h_new);
	d->cleanup(h_b1);
	d->cleanup(h_b2);
	free(in_l); free(in_r); free(sc); free(out_l); free(out_r); free(out_l2); free(out_r2);
}

/* ------------------------------------------------------------------ */
/* 12. Upgraded hx-simpler                                            */
/* ------------------------------------------------------------------ */
static void test_hx_simpler_upgrade(void)
{
	printf("\n=== 12. hx-simpler upgrade (12 appended ports) ===\n");
	const double sr = 48000.0;
	const LV2_Descriptor* d = hx_desc_simpler(0);
	CHECK(d && !strcmp(d->URI, "urn:hypnomix:simpler"), "descriptor URI matches");

	const char* wav_path = "/tmp/hx_test_simpler_v060.wav";
	const uint32_t S = 24000;
	float* smp = (float*)calloc(S, sizeof(float));
	for (uint32_t i = 0; i < S; ++i) {
		smp[i] = 0.5f * sinf((float)(2.0 * M_PI * 440.0 * (double)i / sr));
	}
	CHECK(write_wav_stereo(wav_path, smp, smp, S, 48000), "wrote temp 440 Hz sample WAV");

	MockUridMap umap; memset(&umap, 0, sizeof(umap));
	LV2_URID_Map map_feat = { &umap, mock_urid_map };
	SyncWorker sw; memset(&sw, 0, sizeof(sw));
	sw.iface = (const LV2_Worker_Interface*)d->extension_data(LV2_WORKER__interface);
	LV2_Worker_Schedule sched_feat = { &sw, sync_schedule };
	LV2_Feature f1 = { LV2_URID__map, &map_feat };
	LV2_Feature f2 = { LV2_WORKER__schedule, &sched_feat };
	const LV2_Feature* feats[] = { &f1, &f2, NULL };

	LV2_Handle h = d->instantiate(d, sr, ".", feats);
	sw.inst = h;
	CHECK(h != NULL, "instantiated hx-simpler");

	LV2_URID u_midi = mock_urid_map(&umap, LV2_MIDI__MidiEvent);
	LV2_Atom_Forge forge;
	lv2_atom_forge_init(&forge, &map_feat);

	float p[34];
	memset(p, 0, sizeof(p));
	p[4]  = 0.f;      /* mode Classic */
	p[5]  = 60.f;     /* root C4 */
	p[6]  = 0.f;      /* start */
	p[7]  = 1.f;      /* end */
	p[8]  = 1.f;      /* loop on */
	p[9]  = 0.001f;   /* attack */
	p[10] = 0.1f;     /* decay */
	p[11] = 1.f;      /* sustain */
	p[12] = 0.05f;    /* release */
	p[13] = 0.f;      /* filter Off */
	p[14] = 18000.f;  /* cutoff */
	p[15] = 0.f;      /* res */
	p[16] = 0.f;      /* glide */
	p[17] = 8.f;      /* voices */
	p[18] = 8.f;      /* slice_count */
	p[19] = 36.f;     /* slice_base */
	p[20] = 0.f;      /* gain */
	p[21] = 48.f;     /* mpe_bend_range */
	/* New appended ports 22..33 defaults */
	p[22] = 0.f;      /* transpose */
	p[23] = 0.f;      /* detune */
	p[24] = 100.f;    /* vel_vol */
	p[25] = 0.f;      /* filter_drive */
	p[26] = 2.f;      /* lfo_rate */
	p[27] = 0.f;      /* lfo_depth */
	p[28] = 0.f;      /* lfo_target */
	p[29] = 0.f;      /* pitch_env_amt */
	p[30] = 0.15f;    /* pitch_env_decay */
	p[31] = 0.f;      /* oneshot_fade_in */
	p[32] = 0.f;      /* oneshot_fade_out */
	p[33] = 0.f;      /* snap */

	for (uint32_t i = 4; i < 22; ++i) d->connect_port(h, i, &p[i]);
	for (uint32_t i = 22; i < 34; ++i) d->connect_port(h, i, NULL);
	d->connect_port(h, 1, NULL);

	/* Load WAV via patch:Set */
	uint8_t atom_buf[1024];
	lv2_atom_forge_set_buffer(&forge, atom_buf, sizeof(atom_buf));
	LV2_Atom_Forge_Frame seq, obj;
	lv2_atom_forge_sequence_head(&forge, &seq, 0);
	lv2_atom_forge_frame_time(&forge, 0);
	lv2_atom_forge_object(&forge, &obj, 0, mock_urid_map(&umap, LV2_PATCH__Set));
	lv2_atom_forge_key(&forge, mock_urid_map(&umap, LV2_PATCH__property));
	lv2_atom_forge_urid(&forge, mock_urid_map(&umap, "urn:hypnomix:simpler:sample"));
	lv2_atom_forge_key(&forge, mock_urid_map(&umap, LV2_PATCH__value));
	lv2_atom_forge_path(&forge, wav_path, (uint32_t)strlen(wav_path));
	lv2_atom_forge_pop(&forge, &obj);
	lv2_atom_forge_pop(&forge, &seq);

	float z = 0.f;
	d->connect_port(h, 0, atom_buf);
	d->connect_port(h, 2, &z); d->connect_port(h, 3, &z);
	d->run(h, 1);

	/* Trigger C4 (60) at soft velocity 32 */
	uint8_t mbuf[256], empty_buf[64];
	lv2_atom_forge_set_buffer(&forge, mbuf, sizeof(mbuf));
	lv2_atom_forge_sequence_head(&forge, &seq, 0);
	uint8_t on[3] = { 0x90, 60, 32 };
	forge_midi_msg(&forge, u_midi, 0, on, 3);
	lv2_atom_forge_pop(&forge, &seq);

	lv2_atom_forge_set_buffer(&forge, empty_buf, sizeof(empty_buf));
	lv2_atom_forge_sequence_head(&forge, &seq, 0);
	lv2_atom_forge_pop(&forge, &seq);

	const uint32_t N = 4096;
	float* out_l  = (float*)calloc(N, sizeof(float));
	float* out_r  = (float*)calloc(N, sizeof(float));
	float* out_l2 = (float*)calloc(N, sizeof(float));
	float* out_r2 = (float*)calloc(N, sizeof(float));

	/* Legacy NULL extra ports */
	d->activate(h);
	d->connect_port(h, 0, mbuf);
	d->connect_port(h, 2, out_l); d->connect_port(h, 3, out_r);
	d->run(h, N);

	/* Connected default extra ports -> 100% bit-identical */
	for (uint32_t i = 22; i < 34; ++i) d->connect_port(h, i, &p[i]);
	d->activate(h);
	d->connect_port(h, 0, mbuf);
	d->connect_port(h, 2, out_l2); d->connect_port(h, 3, out_r2);
	d->run(h, N);
	CHECK(max_abs_diff(out_l, out_l2, N) == 0.0f,
	      "hx-simpler defaults are 100%% bit-identical to legacy ports");

	/* Transpose +12 st + vel_vol=0% (full volume despite soft vel=32) */
	float rms_vel100 = buf_rms(out_l, 256, N);
	p[22] = 12.f; /* +12 st */
	p[24] = 0.f;  /* vel_vol = 0% */
	d->activate(h);
	d->connect_port(h, 0, mbuf);
	d->connect_port(h, 2, out_l); d->connect_port(h, 3, out_r);
	d->run(h, N);
	float f_tr = est_freq_zc(out_l, 256, N, sr);
	float rms_vel0 = buf_rms(out_l, 256, N);
	CHECK(all_finite(out_l, out_r, N) && fabsf(f_tr - 880.f) < 4.f && rms_vel0 > rms_vel100 * 3.0f,
	      "Transpose +12st (%.1f Hz) & Vel>Vol=0%% (rms %.4f -> %.4f)", f_tr, rms_vel100, rms_vel0);

	/* Block-size invariance: 64 vs 441 with new ports active */
	p[25] = 12.f; p[27] = 0.5f; p[29] = 12.f; p[33] = 1.f;
	for (int pass = 0; pass < 2; ++pass) {
		uint32_t blk = (pass == 0) ? 64 : 441;
		float* ol = (pass == 0) ? out_l : out_l2;
		float* orr = (pass == 0) ? out_r : out_r2;
		d->activate(h);
		uint32_t pos = 0;
		while (pos < N) {
			uint32_t n = (N - pos < blk) ? (N - pos) : blk;
			d->connect_port(h, 0, pos == 0 ? (void*)mbuf : (void*)empty_buf);
			d->connect_port(h, 2, ol + pos);
			d->connect_port(h, 3, orr + pos);
			d->run(h, n);
			pos += n;
		}
	}
	float bdiff = fmaxf(max_abs_diff(out_l, out_l2, N), max_abs_diff(out_r, out_r2, N));
	CHECK(all_finite(out_l, out_r, N) && bdiff < 1e-6f,
	      "block-size invariance 64 vs 441 (max_diff=%g)", bdiff);

	d->cleanup(h);
	remove(wav_path);
	free(smp); free(out_l); free(out_r); free(out_l2); free(out_r2);
}

int main(void)
{
	printf("HypnoMix Studio Engine 0.6.0 — C99 LV2 DSP Verification Suite\n");
	test_hx_delay();
	test_hx_eq8();
	test_hx_tuner();
	test_hx_conv();
	test_hx_shifter();
	test_hx_autopan();
	test_hx_drumbuss();
	test_hx_looper();
	test_hx_synth();
	test_hx_vocoder();
	test_acomp_upgrade();
	test_hx_simpler_upgrade();

	printf("\n============================================================\n");
	printf("TOTAL: %d passed, %d failed\n", g_pass, g_fail);
	printf("============================================================\n");
	return g_fail == 0 ? 0 : 1;
}
