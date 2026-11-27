/*
 * HypnoMix: a MIDI track's MPE mode (MIDI Polyphonic Expression, MMA/AMEI RP-053 v1.0).
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <algorithm>

#include "pbd/xml++.h"

#include "evoral/Parameter.h"

#include "ardour/midi_model.h"
#include "ardour/midi_source.h"
#include "ardour/midi_track.h"
#include "ardour/mpe.h"
#include "ardour/types_convert.h"

#include "pbd/i18n.h"

using namespace ARDOUR;

bool
MPEConfig::valid (std::string* why) const
{
	if (zone != Off && zone != Lower && zone != Upper) {
		if (why) { *why = "zone must be off, lower or upper"; }
		return false;
	}
	if (members < 1 || members > 15) {
		if (why) { *why = "members must be 1 to 15"; }
		return false;
	}
	if (member_range > 96) {
		if (why) { *why = "member_bend_range must be 0 to 96 semitones"; }
		return false;
	}
	if (global_range > 96) {
		if (why) { *why = "global_bend_range must be 0 to 96 semitones"; }
		return false;
	}
	return true;
}

uint32_t
MPEConfig::pack () const
{
	if (!on ()) {
		return 0;
	}
	return 0x80000000u | ((uint32_t)zone << 24) | ((uint32_t)(members & 0x0f) << 16) | ((uint32_t)(member_range & 0x7f) << 8) | (uint32_t)(global_range & 0x7f);
}

MPEConfig
MPEConfig::unpack (uint32_t p)
{
	MPEConfig c;
	if (!(p & 0x80000000u)) {
		return c;
	}
	const uint32_t z = (p >> 24) & 0x3;
	c.zone         = z == 2 ? Upper : (z == 1 ? Lower : Off);
	c.members      = (p >> 16) & 0x0f;
	c.member_range = (p >> 8) & 0x7f;
	c.global_range = p & 0x7f;
	return c;
}

const char*
MPEConfig::zone_name (Zone z)
{
	switch (z) {
	case Lower:
		return "lower";
	case Upper:
		return "upper";
	default:
		return "off";
	}
}

bool
MPEConfig::zone_from_name (std::string const& s, Zone& z)
{
	if (s == "off") {
		z = Off;
	} else if (s == "lower") {
		z = Lower;
	} else if (s == "upper") {
		z = Upper;
	} else {
		return false;
	}
	return true;
}

static inline void
put (uint8_t (*out)[3], size_t& n, uint8_t ch, uint8_t cc, uint8_t v)
{
	out[n][0] = 0xB0 | (ch & 0x0f);
	out[n][1] = cc & 0x7f;
	out[n][2] = v & 0x7f;
	++n;
}

size_t
MPEConfig::setup_messages (uint8_t (*out)[3]) const
{
	if (!on () || !valid ()) {
		return 0;
	}
	size_t        n = 0;
	const uint8_t g = global_channel ();

	put (out, n, g, 121, 0);                /* reset all controllers */
	put (out, n, g, 101, 0);                /* MPE Configuration Message: RPN 6 = members */
	put (out, n, g, 100, 6);
	put (out, n, g, 6, members);

	put (out, n, g, 101, 0);                /* RPN 0 (bend range) on the global channel */
	put (out, n, g, 100, 0);
	put (out, n, g, 6, global_range);
	put (out, n, g, 38, 0);

	for (int i = 0; i < members; ++i) {     /* then on every member channel */
		const uint8_t ch = member_channel (i);
		put (out, n, ch, 101, 0);
		put (out, n, ch, 100, 0);
		put (out, n, ch, 6, member_range);
		put (out, n, ch, 38, 0);
	}
	return n;
}

size_t
MPEConfig::off_messages (Zone z, uint8_t (*out)[3])
{
	if (z == Off) {
		return 0;
	}
	size_t        n = 0;
	const uint8_t g = z == Upper ? 15 : 0;
	put (out, n, g, 101, 0);
	put (out, n, g, 100, 6);
	put (out, n, g, 6, 0);
	return n;
}

bool
MPEConfig::is_setup_cc (uint8_t cc)
{
	return cc == 6 || cc == 38 || (cc >= 96 && cc <= 101) || cc == 121;
}

bool
MPEConfig::is_setup_message (const uint8_t* buf, size_t len)
{
	return len >= 3 && (buf[0] & 0xF0) == 0xB0 && is_setup_cc (buf[1]);
}

XMLNode&
MPEConfig::get_state () const
{
	XMLNode* node = new XMLNode (X_("MPE"));
	node->set_property (X_("zone"), std::string (zone_name (zone)));
	node->set_property (X_("members"), (uint32_t)members);
	node->set_property (X_("member-bend-range"), (uint32_t)member_range);
	node->set_property (X_("global-bend-range"), (uint32_t)global_range);
	return *node;
}

int
MPEConfig::set_state (XMLNode const& node)
{
	MPEConfig   c;
	std::string z;
	uint32_t    v;
	if (node.get_property (X_("zone"), z) && !zone_from_name (z, c.zone)) {
		return -1;
	}
	if (node.get_property (X_("members"), v)) {
		c.members = (uint8_t)std::min<uint32_t> (v, 255);
	}
	if (node.get_property (X_("member-bend-range"), v)) {
		c.member_range = (uint8_t)std::min<uint32_t> (v, 255);
	}
	if (node.get_property (X_("global-bend-range"), v)) {
		c.global_range = (uint8_t)std::min<uint32_t> (v, 255);
	}
	if (!c.valid ()) {
		return -1;
	}
	*this = c;
	return 0;
}

void
ARDOUR::mpe_make_source_discrete (std::shared_ptr<MidiSource> src)
{
	if (!src) {
		return;
	}
	for (uint8_t ch = 0; ch < 16; ++ch) {
		src->set_interpolation_of (Evoral::Parameter (MidiPitchBenderAutomation, ch, 0), AutomationList::Discrete);
		src->set_interpolation_of (Evoral::Parameter (MidiChannelPressureAutomation, ch, 0), AutomationList::Discrete);
		src->set_interpolation_of (Evoral::Parameter (MidiCCAutomation, ch, 74), AutomationList::Discrete);
	}
	std::shared_ptr<MidiModel> m = src->model ();
	if (m) {
		for (auto const& c : m->controls ()) {
			if (c.first.type () == MidiNotePressureAutomation) {
				src->set_interpolation_of (c.first, AutomationList::Discrete);
			}
		}
	}
}

/* ---- undo ---- */

MidiTrackMpeCommand::MidiTrackMpeCommand (std::shared_ptr<MidiTrack> t, MPEConfig const& before, MPEConfig const& after, Modes const& modes_before, bool restore_modes)
	: PBD::Command (X_("set MPE"))
	, _track (t)
	, _before (before)
	, _after (after)
	, _modes (modes_before)
	, _restore_modes (restore_modes)
{
}

MidiTrackMpeCommand::MidiTrackMpeCommand (std::shared_ptr<MidiTrack> t, XMLNode const& node)
	: PBD::Command (X_("set MPE"))
	, _track (t)
	, _restore_modes (false)
{
	for (auto const* c : node.children ()) {
		if (c->name () == X_("MPE")) {
			std::string which;
			if (c->get_property (X_("which"), which)) {
				if (which == X_("before")) {
					_before.set_state (*c);
				} else if (which == X_("after")) {
					_after.set_state (*c);
				}
			}
		}
	}
	node.get_property (X_("restore-modes"), _restore_modes);
	node.get_property (X_("playback-channel-mode"), _modes.playback_mode);
	node.get_property (X_("capture-channel-mode"), _modes.capture_mode);
	uint32_t m;
	if (node.get_property (X_("playback-channel-mask"), m)) {
		_modes.playback_mask = m & 0xffff;
	}
	if (node.get_property (X_("capture-channel-mask"), m)) {
		_modes.capture_mask = m & 0xffff;
	}
}

MidiTrackMpeCommand::~MidiTrackMpeCommand ()
{
	drop_references ();
}

void
MidiTrackMpeCommand::operator() ()
{
	std::shared_ptr<MidiTrack> t = _track.lock ();
	if (t) {
		t->set_mpe (_after, true);
	}
}

void
MidiTrackMpeCommand::undo ()
{
	std::shared_ptr<MidiTrack> t = _track.lock ();
	if (!t) {
		return;
	}
	t->set_mpe (_before, false);
	if (_restore_modes && !_before.on ()) {
		t->set_playback_channel_mode (_modes.playback_mode, _modes.playback_mask);
		t->set_capture_channel_mode (_modes.capture_mode, _modes.capture_mask);
	}
}

XMLNode&
MidiTrackMpeCommand::get_state () const
{
	XMLNode*                   node = new XMLNode (X_("MidiTrackMpeCommand"));
	std::shared_ptr<MidiTrack> t    = _track.lock ();
	if (t) {
		node->set_property (X_("route"), t->id ().to_s ());
	}
	XMLNode& b = _before.get_state ();
	b.set_property (X_("which"), std::string (X_("before")));
	node->add_child_nocopy (b);
	XMLNode& a = _after.get_state ();
	a.set_property (X_("which"), std::string (X_("after")));
	node->add_child_nocopy (a);
	node->set_property (X_("restore-modes"), _restore_modes);
	node->set_property (X_("playback-channel-mode"), _modes.playback_mode);
	node->set_property (X_("capture-channel-mode"), _modes.capture_mode);
	node->set_property (X_("playback-channel-mask"), (uint32_t)_modes.playback_mask);
	node->set_property (X_("capture-channel-mask"), (uint32_t)_modes.capture_mask);
	return *node;
}
