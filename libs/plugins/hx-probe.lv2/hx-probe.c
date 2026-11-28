/*
 * Hypnomix Probe (LV2): bit-exact pass-through stereo track analyser.
 *
 * Copyright (C) 2026 HypnoMix contributors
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

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#ifdef HAVE_LV2_1_18_6
#include <lv2/core/lv2.h>
#else
#include <lv2/lv2plug.in/ns/lv2core/lv2.h>
#endif

#include "hx_meter.h"

#define HXP_URI "urn:hypnomix:probe"

typedef enum {
	HXP_ROLE = 0,
	HXP_PRIORITY,
	HXP_PROTECT,
	HXP_ENABLE,
	HXP_RESET,

	HXP_BLOCK,
	HXP_MOMENTARY,
	HXP_SHORT_TERM,
	HXP_INTEGRATED,
	HXP_PEAK,
	HXP_TRUE_PEAK,
	HXP_MAX_TRUE_PEAK,
	HXP_RMS,
	HXP_CREST,
	HXP_CORRELATION,
	HXP_LOW_CORRELATION,
	HXP_SIDE_VS_MID,

	HXP_BAND0, /* 17..24: Sub .. Air */
	HXP_RAW0 = HXP_BAND0 + HX_METER_NBANDS, /* 25..44: raw kL .. b7 */

	HXP_INL = HXP_RAW0 + HX_METER_NRAW, /* 45 */
	HXP_INR,                            /* 46 */
	HXP_OUTL,                           /* 47 */
	HXP_OUTR,                           /* 48 */
	HXP_NPORTS                          /* 49 */
} PortIndex;

typedef struct {
	float*  ports[HXP_NPORTS];
	HxMeter meter;
	bool    prev_reset;
} HxProbe;

static LV2_Handle
instantiate (const LV2_Descriptor*     descriptor,
             double                    rate,
             const char*               bundle_path,
             const LV2_Feature* const* features)
{
	(void)descriptor;
	(void)bundle_path;
	(void)features;

	HxProbe* self = (HxProbe*)calloc (1, sizeof (HxProbe));
	if (!self) {
		return NULL;
	}
	hx_meter_init (&self->meter, rate);
	self->prev_reset = false;
	return (LV2_Handle)self;
}

static void
connect_port (LV2_Handle instance, uint32_t port, void* data)
{
	HxProbe* self = (HxProbe*)instance;
	if (port < HXP_NPORTS) {
		self->ports[port] = (float*)data;
	}
}

static void
activate (LV2_Handle instance)
{
	HxProbe* self = (HxProbe*)instance;
	hx_meter_reset (&self->meter);
	self->prev_reset = false;
}

static inline void
write_port (float* p, float v)
{
	if (p) {
		*p = v;
	}
}

static void
run (LV2_Handle instance, uint32_t n_samples)
{
	HxProbe* self = (HxProbe*)instance;
	float**  P    = self->ports;

	const float* in_l  = P[HXP_INL];
	const float* in_r  = P[HXP_INR];
	float*       out_l = P[HXP_OUTL];
	float*       out_r = P[HXP_OUTR];

	/* Bit-exact pass-through */
	if (in_l && out_l && out_l != in_l && n_samples > 0) {
		memcpy (out_l, in_l, (size_t)n_samples * sizeof (float));
	}
	if (in_r && out_r && out_r != in_r && n_samples > 0) {
		memcpy (out_r, in_r, (size_t)n_samples * sizeof (float));
	}

	/* Reset rising edge restarts integrated loudness and max true peak */
	const bool reset_now = P[HXP_RESET] && (*P[HXP_RESET] >= 0.5f);
	if (reset_now && !self->prev_reset) {
		hx_meter_reset_integrated (&self->meter);
	}
	self->prev_reset = reset_now;

	/* Measure only when enabled */
	const bool enabled = !P[HXP_ENABLE] || (*P[HXP_ENABLE] >= 0.5f);
	if (enabled && in_l && in_r && n_samples > 0) {
		hx_meter_process (&self->meter, in_l, in_r, n_samples);
	}

	const HxMeterReadings* r = &self->meter.out;
	write_port (P[HXP_BLOCK],           r->block);
	write_port (P[HXP_MOMENTARY],       r->momentary);
	write_port (P[HXP_SHORT_TERM],      r->short_term);
	write_port (P[HXP_INTEGRATED],      r->integrated);
	write_port (P[HXP_PEAK],            r->peak);
	write_port (P[HXP_TRUE_PEAK],       r->true_peak);
	write_port (P[HXP_MAX_TRUE_PEAK],   r->max_true_peak);
	write_port (P[HXP_RMS],             r->rms);
	write_port (P[HXP_CREST],           r->crest);
	write_port (P[HXP_CORRELATION],     r->correlation);
	write_port (P[HXP_LOW_CORRELATION], r->low_correlation);
	write_port (P[HXP_SIDE_VS_MID],     r->side_vs_mid);

	for (int b = 0; b < HX_METER_NBANDS; ++b) {
		write_port (P[HXP_BAND0 + b], r->bands[b]);
	}
	for (int q = 0; q < HX_METER_NRAW; ++q) {
		write_port (P[HXP_RAW0 + q], r->raw[q]);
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
	HXP_URI,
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
