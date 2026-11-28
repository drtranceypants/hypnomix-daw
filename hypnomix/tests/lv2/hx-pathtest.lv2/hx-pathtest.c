/*
 * Copyright (C) 2026 HypnoMix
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
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
 */

#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <lv2/atom/atom.h>
#include <lv2/atom/forge.h>
#include <lv2/atom/util.h>
#include <lv2/core/lv2.h>
#include <lv2/patch/patch.h>
#include <lv2/urid/urid.h>

#define PATHTEST_URI      "urn:hypnomix:pathtest"
#define PATHTEST_FILE_URI "urn:hypnomix:pathtest:file"

enum {
	PORT_CONTROL = 0,
	PORT_NOTIFY  = 1,
	PORT_IN_L    = 2,
	PORT_IN_R    = 3,
	PORT_OUT_L   = 4,
	PORT_OUT_R   = 5
};

typedef struct {
	const LV2_Atom_Sequence* control;
	LV2_Atom_Sequence*       notify;
	const float*             in_l;
	const float*             in_r;
	float*                   out_l;
	float*                   out_r;

	LV2_URID_Map*  map;
	LV2_Atom_Forge forge;

	LV2_URID atom_Path;
	LV2_URID atom_URID;
	LV2_URID patch_Get;
	LV2_URID patch_Set;
	LV2_URID patch_property;
	LV2_URID patch_value;
	LV2_URID prop_file;

	char current_path[PATH_MAX];
} PathTest;

static LV2_Handle
instantiate (const LV2_Descriptor*     descriptor,
             double                    rate,
             const char*               bundle_path,
             const LV2_Feature* const* features)
{
	(void)descriptor;
	(void)rate;
	(void)bundle_path;

	LV2_URID_Map* map = NULL;
	for (int i = 0; features[i]; ++i) {
		if (!strcmp (features[i]->URI, LV2_URID__map)) {
			map = (LV2_URID_Map*)features[i]->data;
		}
	}
	if (!map) {
		return NULL;
	}

	PathTest* self = (PathTest*)calloc (1, sizeof (PathTest));
	if (!self) {
		return NULL;
	}

	self->map            = map;
	self->atom_Path      = map->map (map->handle, LV2_ATOM__Path);
	self->atom_URID      = map->map (map->handle, LV2_ATOM__URID);
	self->patch_Get      = map->map (map->handle, LV2_PATCH__Get);
	self->patch_Set      = map->map (map->handle, LV2_PATCH__Set);
	self->patch_property = map->map (map->handle, LV2_PATCH__property);
	self->patch_value    = map->map (map->handle, LV2_PATCH__value);
	self->prop_file      = map->map (map->handle, PATHTEST_FILE_URI);
	lv2_atom_forge_init (&self->forge, map);

	return (LV2_Handle)self;
}

static void
connect_port (LV2_Handle instance, uint32_t port, void* data)
{
	PathTest* self = (PathTest*)instance;
	switch (port) {
		case PORT_CONTROL: self->control = (const LV2_Atom_Sequence*)data; break;
		case PORT_NOTIFY:  self->notify  = (LV2_Atom_Sequence*)data; break;
		case PORT_IN_L:    self->in_l    = (const float*)data; break;
		case PORT_IN_R:    self->in_r    = (const float*)data; break;
		case PORT_OUT_L:   self->out_l   = (float*)data; break;
		case PORT_OUT_R:   self->out_r   = (float*)data; break;
		default: break;
	}
}

static void
emit_current_path (PathTest* self, int64_t frame_time)
{
	size_t len = strlen (self->current_path);
	if (len == 0) {
		return;
	}
	LV2_Atom_Forge_Frame frame;
	lv2_atom_forge_frame_time (&self->forge, frame_time);
	lv2_atom_forge_object (&self->forge, &frame, 0, self->patch_Set);
	lv2_atom_forge_key (&self->forge, self->patch_property);
	lv2_atom_forge_urid (&self->forge, self->prop_file);
	lv2_atom_forge_key (&self->forge, self->patch_value);
	lv2_atom_forge_path (&self->forge, self->current_path, (uint32_t)len);
	lv2_atom_forge_pop (&self->forge, &frame);
}

static void
run (LV2_Handle instance, uint32_t n_samples)
{
	PathTest* self = (PathTest*)instance;

	if (self->in_l && self->out_l && self->in_l != self->out_l) {
		memcpy (self->out_l, self->in_l, n_samples * sizeof (float));
	}
	if (self->in_r && self->out_r && self->in_r != self->out_r) {
		memcpy (self->out_r, self->in_r, n_samples * sizeof (float));
	}

	if (!self->notify) {
		return;
	}

	const uint32_t out_capacity = self->notify->atom.size;
	lv2_atom_forge_set_buffer (&self->forge, (uint8_t*)self->notify, out_capacity);
	LV2_Atom_Forge_Frame notify_frame;
	lv2_atom_forge_sequence_head (&self->forge, &notify_frame, 0);

	if (self->control) {
		LV2_ATOM_SEQUENCE_FOREACH (self->control, ev) {
			if (!lv2_atom_forge_is_object_type (&self->forge, ev->body.type)) {
				continue;
			}
			const LV2_Atom_Object* obj = (const LV2_Atom_Object*)&ev->body;
			if (obj->body.otype == self->patch_Get) {
				emit_current_path (self, ev->time.frames);
			} else if (obj->body.otype == self->patch_Set) {
				const LV2_Atom* prop = NULL;
				const LV2_Atom* val  = NULL;
				lv2_atom_object_get (obj,
				                     self->patch_property, &prop,
				                     self->patch_value, &val,
				                     0);
				if (prop && prop->type == self->atom_URID &&
				    ((const LV2_Atom_URID*)prop)->body == self->prop_file &&
				    val && val->type == self->atom_Path) {
					const char* p   = (const char*)LV2_ATOM_BODY_CONST (val);
					size_t      len = strnlen (p, PATH_MAX - 1);
					memcpy (self->current_path, p, len);
					self->current_path[len] = '\0';
					emit_current_path (self, ev->time.frames);
				}
			}
		}
	}

	lv2_atom_forge_pop (&self->forge, &notify_frame);
}

static void
cleanup (LV2_Handle instance)
{
	free (instance);
}

static const LV2_Descriptor descriptor = {
	PATHTEST_URI,
	instantiate,
	connect_port,
	NULL,
	run,
	NULL,
	cleanup,
	NULL
};

LV2_SYMBOL_EXPORT
const LV2_Descriptor*
lv2_descriptor (uint32_t index)
{
	return (index == 0) ? &descriptor : NULL;
}
