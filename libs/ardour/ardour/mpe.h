/*
 * HypnoMix: a MIDI track's MPE mode (MIDI Polyphonic Expression, MMA/AMEI RP-053 v1.0).
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "pbd/command.h"

#include "ardour/libardour_visibility.h"
#include "ardour/types.h"

class XMLNode;

namespace ARDOUR {

class MidiSource;
class MidiTrack;

/** One zone of MPE on a track: off, or a lower zone (global channel 1, members 2 up) or an upper zone
 *  (global channel 16, members 15 down), the number of member channels and the bend ranges (RPN 0,
 *  whole semitones) of the members and of the global channel.
 *
 *  The setup a receiver needs, in the order the engine sends it (one burst, one cycle):
 *    on the global channel: reset all controllers (CC 121 0);
 *    the MPE Configuration Message (RPN 6: CC 101 0, CC 100 6, CC 6 members);
 *    RPN 0 on the global channel, then on every member channel (CC 101 0, CC 100 0, CC 6 range, CC 38 0).
 *  Channels are 0..15 here (the bytes); players and the specification count 1..16.
 */
struct LIBARDOUR_API MPEConfig {
	enum Zone { Off = 0, Lower = 1, Upper = 2 };

	Zone    zone;
	uint8_t members;      ///< member channels, 1..15
	uint8_t member_range; ///< member bend range in semitones, 0..96 (default 48)
	uint8_t global_range; ///< global channel bend range in semitones, 0..96 (default 2)

	MPEConfig () : zone (Off), members (15), member_range (48), global_range (2) {}

	bool    on () const { return zone != Off; }
	uint8_t global_channel () const { return zone == Upper ? 15 : 0; }
	/** member channel @a i (0 .. members-1), 0-based */
	uint8_t member_channel (int i) const { return zone == Upper ? (uint8_t)(14 - i) : (uint8_t)(1 + i); }

	bool operator== (MPEConfig const& o) const {
		return zone == o.zone && members == o.members && member_range == o.member_range && global_range == o.global_range;
	}
	bool operator!= (MPEConfig const& o) const { return !(*this == o); }

	/** false, with the reason in @a why, if a value is out of range */
	bool valid (std::string* why = 0) const;

	/** 0 when off; otherwise bit 31 set and the fields packed (for the process thread) */
	uint32_t pack () const;
	static MPEConfig unpack (uint32_t);

	static const char* zone_name (Zone);
	static bool        zone_from_name (std::string const&, Zone&);

	static const size_t max_setup_messages = 3 + 1 + 16 * 4;

	/** The setup burst, in order, as 3-byte channel messages into @a out (room for max_setup_messages).
	 *  Returns the number of messages (0 when off). */
	size_t setup_messages (uint8_t (*out)[3]) const;

	/** The Configuration Message that closes @a zone (RPN 6 with 0 members) into @a out (room for 3). */
	static size_t off_messages (Zone zone, uint8_t (*out)[3]);

	/** true for what the setup and the RPN/NRPN machinery are made of: CC 6, 38 (data entry), 96, 97
	 *  (increment, decrement), 98 to 101 (parameter numbers) and 121 (reset all controllers), any channel.
	 *  An MPE track keeps recorded ones out of what reaches the instrument; the engine sends its own. */
	static bool is_setup_message (const uint8_t* buf, size_t len);
	static bool is_setup_cc (uint8_t cc);

	XMLNode& get_state () const;
	int      set_state (XMLNode const&);
};

/** Make @a src play bend, channel pressure and CC 74 back as written (Discrete, not Linear) on all 16
 *  channels, and any per-note pressure lists it already holds. Nothing in the data changes. */
LIBARDOUR_API void mpe_make_source_discrete (std::shared_ptr<MidiSource> src);

/** Undo record for MidiTrack::set_mpe: the track's MPE setting before and after, and, when turning MPE on
 *  had to clear a channel filter or force mode, the channel modes and masks to put back on undo. */
class LIBARDOUR_API MidiTrackMpeCommand : public PBD::Command
{
public:
	struct Modes {
		ChannelMode playback_mode;
		uint16_t    playback_mask;
		ChannelMode capture_mode;
		uint16_t    capture_mask;
		Modes () : playback_mode (AllChannels), playback_mask (0xffff), capture_mode (AllChannels), capture_mask (0xffff) {}
	};

	MidiTrackMpeCommand (std::shared_ptr<MidiTrack>, MPEConfig const& before, MPEConfig const& after, Modes const& modes_before, bool restore_modes);
	MidiTrackMpeCommand (std::shared_ptr<MidiTrack>, XMLNode const&);
	~MidiTrackMpeCommand ();

	void operator() ();
	void undo ();

	XMLNode& get_state () const;

private:
	std::weak_ptr<MidiTrack> _track;
	MPEConfig                _before;
	MPEConfig                _after;
	Modes                    _modes;
	bool                     _restore_modes;
};

} // namespace ARDOUR
