/*
 * Copyright (C) 2006-2016 David Robillard <d@drobilla.net>
 * Copyright (C) 2007-2017 Paul Davis <paul@linuxaudiosystems.com>
 * Copyright (C) 2008 Hans Baier <hansfbaier@googlemail.com>
 * Copyright (C) 2009-2012 Carl Hetherington <carl@carlh.net>
 * Copyright (C) 2012-2015 Tim Mayberry <mojofunk@gmail.com>
 * Copyright (C) 2016-2017 Nick Mainsbridge <mainsbridge@gmail.com>
 * Copyright (C) 2016-2017 Robin Gareus <robin@gareus.org>
 * Copyright (C) 2016 Julien "_FrnchFrgg_" RIVAUD <frnchfrgg@free.fr>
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

#include <cmath>
#include <climits>
#include <cfloat>
#include <cstring>
#include <algorithm>

#include <set>

#include <glibmm/fileutils.h>
#include <glibmm/miscutils.h>

#include "temporal/beats.h"

#include "pbd/xml++.h"
#include "pbd/basename.h"
#include "pbd/types_convert.h"

#include "ardour/file_source.h"
#include "ardour/automation_control.h"
#include "ardour/midi_channel_filter.h"
#include "ardour/midi_cursor.h"
#include "ardour/midi_model.h"
#include "ardour/midi_region.h"
#include "ardour/midi_ring_buffer.h"
#include "ardour/midi_source.h"
#include "ardour/playlist.h"
#include "ardour/region_factory.h"
#include "ardour/session.h"
#include "ardour/source_factory.h"
#include "ardour/tempo.h"
#include "ardour/thawlist.h"
#include "ardour/types.h"
#include "ardour/evoral_types_convert.h"

#include "pbd/i18n.h"
#include <locale.h>

using namespace std;
using namespace ARDOUR;
using namespace PBD;

namespace PBD {
  DEFINE_ENUM_CONVERT(ARDOUR::Source::Flag);
}

namespace {

inline uint64_t
hx_splitmix64 (uint64_t x)
{
	x += 0x9e3779b97f4a7c15ULL;
	x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
	x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
	return x ^ (x >> 31);
}

class NoteChanceSink : public Evoral::EventSink<samplepos_t>
{
public:
	NoteChanceSink (Evoral::EventSink<samplepos_t>& dst,
	                std::shared_ptr<std::vector<MidiRegion::NoteMeta> const> meta,
	                Temporal::Beats source_origin_beats,
	                uint64_t seed,
	                uint64_t* suppressed_lo,
	                uint64_t* suppressed_hi,
	                std::atomic<uint64_t>& counter)
		: _dst (dst)
		, _meta (std::move (meta))
		, _origin_beats (source_origin_beats)
		, _seed (seed)
		, _sup_lo (suppressed_lo)
		, _sup_hi (suppressed_hi)
		, _counter (counter)
	{}

	uint32_t write (samplepos_t time, Evoral::EventType type, uint32_t size, const uint8_t* buf) override
	{
		if (!_meta || _meta->empty () || type != Evoral::MIDI_EVENT || size < 3 || !buf) {
			return _dst.write (time, type, size, buf);
		}
		const uint8_t st    = buf[0] & 0xF0;
		const uint8_t ch    = buf[0] & 0x0F;
		const uint8_t pitch = buf[1] & 0x7F;
		const uint8_t vel   = buf[2] & 0x7F;

		auto is_sup = [&] () -> bool {
			return (pitch < 64) ? ((_sup_lo[ch] & (1ULL << pitch)) != 0)
			                    : ((_sup_hi[ch] & (1ULL << (pitch - 64))) != 0);
		};
		auto set_sup = [&] (bool on) {
			if (pitch < 64) {
				if (on) _sup_lo[ch] |= (1ULL << pitch);
				else    _sup_lo[ch] &= ~(1ULL << pitch);
			} else {
				const uint64_t bit = 1ULL << (pitch - 64);
				if (on) _sup_hi[ch] |= bit;
				else    _sup_hi[ch] &= ~bit;
			}
		};

		if (st == MIDI_CMD_NOTE_ON && vel > 0) {
			const Temporal::Beats src_b = timepos_t (time).beats () - _origin_beats;
			const int64_t ticks = src_b.to_ticks ();
			const MidiRegion::NoteMeta* best = nullptr;
			int64_t best_dist = 49;
			for (auto const& m : *_meta) {
				if (m.channel == ch && m.pitch == pitch) {
					const int64_t d = std::llabs (m.beat_ticks - ticks);
					if (d < best_dist) {
						best_dist = d;
						best = &m;
					}
				}
			}
			if (best) {
				const uint64_t seq = _counter.fetch_add (1, std::memory_order_relaxed);
				const uint64_t h1 = hx_splitmix64 (_seed ^ ((uint64_t)time * 0x9e3779b97f4a7c15ULL) ^ ((uint64_t)ch << 8) ^ pitch ^ (seq * 0x517cc1b727220a95ULL));
				const double u = static_cast<double> (h1 >> 11) * (1.0 / 9007199254740992.0);
				if (best->probability <= 0.0f || (best->probability < 1.0f && u >= static_cast<double> (best->probability))) {
					set_sup (true);
					return size;
				}
				set_sup (false);
				if (best->vel_range != 0) {
					const uint64_t h2 = hx_splitmix64 (h1 ^ 0x2545f4914f6cdd1dULL);
					const double v = static_cast<double> (h2 >> 11) * (1.0 / 9007199254740992.0);
					const int dv = static_cast<int> (std::llround (v * static_cast<double> (best->vel_range)));
					const int nv = std::max (1, std::min (127, static_cast<int> (vel) + dv));
					uint8_t mod[3] = { buf[0], buf[1], static_cast<uint8_t> (nv) };
					return _dst.write (time, type, size, mod);
				}
			} else {
				set_sup (false);
			}
		} else if (st == MIDI_CMD_NOTE_OFF || (st == MIDI_CMD_NOTE_ON && vel == 0)) {
			if (is_sup ()) {
				set_sup (false);
				return size;
			}
		}

		return _dst.write (time, type, size, buf);
	}

private:
	Evoral::EventSink<samplepos_t>&                          _dst;
	std::shared_ptr<std::vector<MidiRegion::NoteMeta> const> _meta;
	Temporal::Beats                                          _origin_beats;
	uint64_t                                                 _seed;
	uint64_t*                                                _sup_lo;
	uint64_t*                                                _sup_hi;
	std::atomic<uint64_t>&                                   _counter;
};

} // anonymous namespace

/* Basic MidiRegion constructor (many channels) */
MidiRegion::MidiRegion (const SourceList& srcs)
	: Region (srcs)
	, _ignore_shift (false)
	, _note_meta (new NoteMetaList ())
	, _has_note_meta (false)
	, _note_rng_counter (1)
{
	std::memset (_suppressed_lo, 0, sizeof (_suppressed_lo));
	std::memset (_suppressed_hi, 0, sizeof (_suppressed_hi));
	/* by default MIDI regions are transparent,
	 * this should probably be set depending on use-case,
	 * (eg. loop recording, vs copy/edit/paste)
	 */
	override_opaqueness (false);

	midi_source(0)->ModelChanged.connect_same_thread (_source_connection, std::bind (&MidiRegion::model_changed, this));
	model_changed ();
	assert(_name.val().find("/") == string::npos);
	assert(_type == DataType::MIDI);
}

MidiRegion::MidiRegion (std::shared_ptr<const MidiRegion> other)
	: Region (other)
	, _ignore_shift (false)
	, _note_meta (new NoteMetaList (*other->_note_meta.reader ()))
	, _has_note_meta (other->_has_note_meta.load (std::memory_order_relaxed))
	, _note_rng_counter (1)
{
	std::memset (_suppressed_lo, 0, sizeof (_suppressed_lo));
	std::memset (_suppressed_hi, 0, sizeof (_suppressed_hi));
	assert(_name.val().find("/") == string::npos);
	midi_source(0)->ModelChanged.connect_same_thread (_source_connection, std::bind (&MidiRegion::model_changed, this));
	model_changed ();
}

/** Create a new MidiRegion that is part of an existing one */
MidiRegion::MidiRegion (std::shared_ptr<const MidiRegion> other, timecnt_t const & offset)
	: Region (other, offset)
	, _ignore_shift (false)
	, _note_meta (new NoteMetaList (*other->_note_meta.reader ()))
	, _has_note_meta (other->_has_note_meta.load (std::memory_order_relaxed))
	, _note_rng_counter (1)
{
	std::memset (_suppressed_lo, 0, sizeof (_suppressed_lo));
	std::memset (_suppressed_hi, 0, sizeof (_suppressed_hi));
	assert(_name.val().find("/") == string::npos);
	midi_source(0)->ModelChanged.connect_same_thread (_source_connection, std::bind (&MidiRegion::model_changed, this));
	model_changed ();
}

MidiRegion::~MidiRegion ()
{
}

/** Export the MIDI data of the MidiRegion to a new MIDI file (SMF).
 */
bool
MidiRegion::do_export (string const& path) const
{
	std::shared_ptr<MidiSource> newsrc;

	/* caller must check for pre-existing file */
	assert (!path.empty());
	assert (!Glib::file_test (path, Glib::FILE_TEST_EXISTS));
	newsrc = std::dynamic_pointer_cast<MidiSource> (SourceFactory::createWritable (DataType::MIDI, _session, path, _session.sample_rate (), false, true));

	{
		/* Lock our source since we'll be reading from it.  write_to() will
		 * take a lock on newsrc.
		 */
		Source::ReaderLock lm (midi_source(0)->mutex());
		if (midi_source(0)->export_write_to (lm, newsrc, _start.val().beats(), _start.val().beats() + _length.val().beats())) {
			return false;
		}
	}

	return true;
}


/** Create a new MidiRegion that has its own version of some/all of the Source used by another.
 */
std::shared_ptr<MidiRegion>
MidiRegion::clone (string path) const
{
	std::shared_ptr<MidiSource> newsrc;

	/* caller must check for pre-existing file */
	assert (!path.empty());
	assert (!Glib::file_test (path, Glib::FILE_TEST_EXISTS));
	newsrc = std::dynamic_pointer_cast<MidiSource>(
		SourceFactory::createWritable(DataType::MIDI, _session, path, _session.sample_rate()));
	return clone (newsrc);
}

std::shared_ptr<MidiRegion>
MidiRegion::clone (std::shared_ptr<MidiSource> newsrc, ThawList* tl) const
{
	{
		std::shared_ptr<MidiSource> ms = midi_source(0);

		/* copy source state (cue markers, captured_for, CC/param interpolation */
		XMLNode& node (ms->get_state());
		/* these must be set, otherwise Source::set_state() returns early */
		node.set_property (X_("id"), newsrc->id());
		node.set_property (X_("name"), newsrc->name());
		node.set_property (X_("flags"), newsrc->flags ());
		node.set_property (X_("take-id"), newsrc->take_id());

		/* Lock our source since we'll be reading from it.  write_to() will
		   take a lock on newsrc.
		*/

		Source::ReaderLock lm (ms->mutex());
		if (ms->write_to (lm, newsrc, Temporal::Beats(), std::numeric_limits<Temporal::Beats>::max())) {
			delete &node;
			return std::shared_ptr<MidiRegion> ();
		}

		/* compare to SMFSource::set_state */
		newsrc->MidiSource::set_state (node, Stateful::current_state_version);
		newsrc->Source::set_state (node, Stateful::current_state_version);
		delete &node;
	}

	PropertyList plist (derive_properties ());

	plist.add (Properties::name, PBD::basename_nosuffix (newsrc->name()));
	plist.add (Properties::whole_file, true);
	plist.add (Properties::external, false);
	plist.add (Properties::import, false);
	plist.add (Properties::layer, 0);

	std::shared_ptr<MidiRegion> ret (std::dynamic_pointer_cast<MidiRegion> (RegionFactory::create (newsrc, plist, true, tl)));
	if (ret && _has_note_meta.load (std::memory_order_relaxed)) {
		RCUWriter<NoteMetaList> w (ret->_note_meta);
		std::shared_ptr<NoteMetaList> copy = w.get_copy ();
		*copy = *_note_meta.reader ();
		ret->_has_note_meta.store (!copy->empty (), std::memory_order_relaxed);
	}

	return ret;
}

timecnt_t
MidiRegion::read_at (Evoral::EventSink<samplepos_t>& out,
                     timepos_t const &               position,
                     timecnt_t const &               dur,
                     Temporal::Range*                loop_range,
                     MidiCursor&                     cursor,
                     uint32_t                        chan_n,
                     NoteMode                        mode,
                     MidiNoteTracker*               tracker,
                     MidiChannelFilter*              filter) const
{
	return _read_at (_sources, out, position, dur, loop_range, cursor, chan_n, mode, tracker, filter);
}

timecnt_t
MidiRegion::master_read_at (MidiRingBuffer<samplepos_t>& out,
                            timepos_t const &            position,
                            timecnt_t const &            dur,
                            Temporal::Range*             loop_range,
                            MidiCursor&                  cursor,
                            uint32_t                     chan_n,
                            NoteMode                     mode) const
{
	return _read_at (_master_sources, out, position, dur, loop_range, cursor, chan_n, mode); /* no tracker */
}

timecnt_t
MidiRegion::_read_at (const SourceList&              /*srcs*/,
                      Evoral::EventSink<samplepos_t>& dst,
                      timepos_t const &               pos,
                      timecnt_t const &               xdur,
                      Temporal::Range*                loop_range,
                      MidiCursor&                     cursor,
                      uint32_t                        chan_n,
                      NoteMode                        mode,
                      MidiNoteTracker*               tracker,
                      MidiChannelFilter*              filter) const
{
	timecnt_t dur (xdur);
	timecnt_t internal_offset;
	timecnt_t to_read;

	/* precondition: caller has verified that we cover the desired section */

	assert(chan_n == 0);

	if (_session.exporting() && transient()) {
		/* pretend we read it */
		return to_read;
	}

	if (muted()) {
		return timecnt_t(); /* read nothing */
	}

	if (pos < position()) {
		/* we are starting the read from before the start of the region */
		internal_offset = timecnt_t (Temporal::BeatTime);;
		dur -= pos.distance (position());
	} else {
		/* we are starting the read from after the start of the region */
		internal_offset = position().distance (pos);
	}

	if (internal_offset >= _length) {
		return timecnt_t(); /* read nothing */
	}

	if ((to_read = min (dur, _length - internal_offset)) == 0) {
		return timecnt_t(); /* read nothing */
	}

	std::shared_ptr<MidiSource> src = midi_source(chan_n);

	Source::ReaderLock lm (src->mutex());

#if 0
	cerr << "MR " << name () << " read @ " << pos << " + " << to_read
	     << " dur was " << dur
	     << " len " << _length
	     << " l-io " << (_length - internal_offset)
	     << " position = " << position()
	     << " _start = " << _start
	     << " intoffset = " << internal_offset
	     << " quarter_note = " << quarter_note()
	     << " start_beat = " << _start_beats
	     << endl;
#endif

	/* This call reads events from a source and writes them to `dst' timed in session samples */

	const timepos_t src_origin = position().earlier (_start.val());
	if (_has_note_meta.load (std::memory_order_relaxed)) {
		NoteChanceSink sink (dst, _note_meta.reader (), src_origin.beats (), id ().counter (),
		                     _suppressed_lo, _suppressed_hi, _note_rng_counter);
		if (src->midi_read (
			    lm,
			    sink,
			    src_origin,
			    _start.val() + internal_offset,
			    to_read,
			    loop_range,
			    cursor,
			    tracker,
			    filter,
			    _filtered_parameters
			    ) != to_read) {
			return timecnt_t(); /* "read nothing" */
		}
		return to_read;
	}

	if (src->midi_read (
		    lm, // source lock
		    dst, // destination buffer
		    src_origin, // start position of the source on timeline
		    _start.val() + internal_offset, // where to start reading in the source
		    to_read, // read duration in samples
		    loop_range,
		    cursor,
		    tracker,
		    filter,
		    _filtered_parameters
		    ) != to_read) {
		return timecnt_t(); /* "read nothing" */
	}

	return to_read;
}

int
MidiRegion::render (Evoral::EventSink<samplepos_t>& dst,
                    uint32_t                        chan_n,
                    NoteMode                        mode,
                    MidiChannelFilter*              filter) const
{
	return render_range (dst, chan_n, mode, this->start(), _length, filter);
}

/* HypnoMix MPE: emit the controller values in force at read_start for
 * Discrete CC, pitch bend, and channel pressure lists that have a point
 * strictly before read_start and no point at read_start.  Linear lists
 * already emit an interpolated value at read_start via Sequence's
 * iterator; Discrete lists only start at the first point >= read_start,
 * leaving a split or front-trimmed region unbent / at default pressure
 * and slide until the next point.
 *
 * Program change, poly pressure, and patch changes are intentionally
 * left alone (program/patch changes are discrete state transitions that
 * should not re-fire on a split, and poly pressure addresses a specific
 * sounding note).  Data increment / decrement (CC 96, 97) and the channel
 * mode messages (CC 120-127: all sound off, reset all controllers, all
 * notes off, local, omni, mono, poly) are Discrete by default too, but
 * they are actions rather than state, so they are never re-sent either.
 */
static void
emit_discrete_region_start_controls (Evoral::EventSink<samplepos_t>&    dst,
                                     std::shared_ptr<MidiSource> const& src,
                                     timepos_t const&                   source_pos,
                                     timepos_t const&                   read_start,
                                     MidiChannelFilter*                 filter,
                                     std::set<Evoral::Parameter> const& filtered_parameters)
{
	std::shared_ptr<const MidiModel> m = src->model ();
	if (!m) {
		return;
	}

	const Temporal::Beats start_beats = read_start.beats ();
	const timepos_t start_pos (start_beats);
	const samplepos_t start_sample = timepos_t (source_pos.beats () + start_beats).samples ();

	Evoral::Sequence<Temporal::Beats>::ReadLock mlock (m->read_lock ());
	const Evoral::TypeMap& type_map = m->type_map ();

	for (Evoral::ControlSet::Controls::const_iterator ci = m->controls ().begin ();
	     ci != m->controls ().end (); ++ci) {
		const Evoral::Parameter& param = ci->first;
		if (filtered_parameters.find (param) != filtered_parameters.end ()) {
			continue;
		}

		const uint8_t midi_type = type_map.parameter_midi_type (param);
		if (midi_type != MIDI_CMD_CONTROL &&
		    midi_type != MIDI_CMD_BENDER &&
		    midi_type != MIDI_CMD_CHANNEL_PRESSURE) {
			continue;
		}

		std::shared_ptr<const Evoral::ControlList> list = ci->second->list ();
		if (!list || list->interpolation () != Evoral::ControlList::Discrete) {
			continue;
		}

		double val = 0.0;
		{
			PBD::RWLock::ReaderLock ll (list->lock ());
			if (list->empty () || list->front ()->when >= start_pos) {
				continue;
			}
			timepos_t earliest_x (Temporal::BeatTime);
			double earliest_y = 0.0;
			if (list->rt_safe_earliest_event_discrete_unlocked (start_pos, earliest_x, earliest_y, true) &&
			    earliest_x == start_pos) {
				continue;
			}
			val = list->unlocked_eval (start_pos);
		}

		const Evoral::ParameterDescriptor& desc = type_map.descriptor (param);
		if (val < desc.lower || val > desc.upper) {
			continue;
		}

		const uint8_t ch = param.channel ();
		if (ch >= 16) {
			continue;
		}

		uint8_t buf[3];
		uint32_t size = 0;
		switch (midi_type) {
		case MIDI_CMD_CONTROL:
			if (param.id () > INT8_MAX || val > INT8_MAX) {
				continue;
			}
			if (param.id () == MIDI_CTL_DATA_INCREMENT || param.id () == MIDI_CTL_DATA_DECREMENT ||
			    param.id () >= MIDI_CTL_ALL_SOUNDS_OFF) {
				continue;
			}
			buf[0] = MIDI_CMD_CONTROL + ch;
			buf[1] = (uint8_t) param.id ();
			buf[2] = (uint8_t) val;
			size = 3;
			break;
		case MIDI_CMD_BENDER:
			if (val >= (1 << 14)) {
				continue;
			}
			buf[0] = MIDI_CMD_BENDER + ch;
			buf[1] = uint16_t (val) & 0x7F;
			buf[2] = (uint16_t (val) >> 7) & 0x7F;
			size = 3;
			break;
		case MIDI_CMD_CHANNEL_PRESSURE:
			if (val > INT8_MAX) {
				continue;
			}
			buf[0] = MIDI_CMD_CHANNEL_PRESSURE + ch;
			buf[1] = (uint8_t) val;
			size = 2;
			break;
		default:
			continue;
		}

		if (filter) {
			if (!filter->filter (buf, size)) {
				dst.write (start_sample, Evoral::MIDI_EVENT, size, buf);
			}
		} else {
			dst.write (start_sample, Evoral::MIDI_EVENT, size, buf);
		}
	}
}

int
MidiRegion::render_range (Evoral::EventSink<samplepos_t>& dst,
                          uint32_t                        chan_n,
                          NoteMode                        mode,
                          timepos_t const &               read_start,
                          timecnt_t const &               read_length,
                          MidiChannelFilter*              filter) const
{
	/* precondition: caller has verified that we cover the desired section */

	assert(chan_n == 0);

	if (_session.exporting() && transient()) {
		return 0; /* read nothing */;
	}

	if (muted()) {
		return 0; /* read nothing */
	}

	std::shared_ptr<MidiSource> src = midi_source(chan_n);


#if 0
	cerr << "MR " << name () << " render "
	     << " _position = " << position ()
	     << " _start = " << _start
	     << " _length = " << _length
	     << " read_start = " << read_start
	     << " read_length = " << read_length
	     << endl;
#endif

	MidiCursor cursor;
	MidiNoteTracker tracker;

	/* This call reads events from a source and writes them to `dst' timed in session samples */

	Source::ReaderLock lm (src->mutex());

	emit_discrete_region_start_controls (dst, src, source_position (), read_start, filter, _filtered_parameters);

	if (_has_note_meta.load (std::memory_order_relaxed)) {
		uint64_t r_sup_lo[16] = {0};
		uint64_t r_sup_hi[16] = {0};
		std::atomic<uint64_t> r_cnt (1);
		NoteChanceSink sink (dst, _note_meta.reader (), source_position ().beats (), id ().counter (),
		                     r_sup_lo, r_sup_hi, r_cnt);
		src->midi_read (
			lm,
			sink,
			source_position (),
			read_start,
			read_length,
			0,
			cursor,
			&tracker,
			filter,
			_filtered_parameters);
	} else {
		src->midi_read (
			lm, // source lock
			dst, // destination buffer
			source_position(), // start position of the source in session samples
			read_start,
			read_length,
			0,
			cursor,
			&tracker,
			filter,
			_filtered_parameters);
	}

	/* resolve any notes that were "cut off" by the end of the region. The
	 * Note-Off's get inserted at the end of the region
	 */

	const timepos_t end = source_position() + read_start + read_length;
	tracker.resolve_notes (dst, end.samples());

	return 0;
}


XMLNode&
MidiRegion::state () const
{
	XMLNode& node (Region::state ());
	std::shared_ptr<NoteMetaList const> metas = _note_meta.reader ();
	if (metas && !metas->empty ()) {
		XMLNode* list_node = node.add_child (X_("NoteMetaList"));
		for (auto const& m : *metas) {
			XMLNode* mn = list_node->add_child (X_("NoteMeta"));
			mn->set_property (X_("ticks"), m.beat_ticks);
			mn->set_property (X_("pitch"), (unsigned int)m.pitch);
			mn->set_property (X_("channel"), (unsigned int)m.channel);
			mn->set_property (X_("probability"), m.probability);
			mn->set_property (X_("vel-range"), (int)m.vel_range);
		}
	}
	return node;
}

int
MidiRegion::set_state (const XMLNode& node, int version)
{
	int ret = Region::set_state (node, version);

	if (version < 7001) {
		/* previous sessions had uncontionally transparent MIDI regions */
		override_opaqueness (false);
	}

	{
		RCUWriter<NoteMetaList> w (_note_meta);
		std::shared_ptr<NoteMetaList> list = w.get_copy ();
		list->clear ();
		if (XMLNode const* lnode = node.child (X_("NoteMetaList"))) {
			for (auto const* mn : lnode->children ()) {
				if (mn->name () != X_("NoteMeta")) {
					continue;
				}
				NoteMeta m;
				unsigned int pitch = 60, ch = 0;
				int vr = 0;
				mn->get_property (X_("ticks"), m.beat_ticks);
				mn->get_property (X_("pitch"), pitch);
				mn->get_property (X_("channel"), ch);
				mn->get_property (X_("probability"), m.probability);
				mn->get_property (X_("vel-range"), vr);
				m.pitch       = static_cast<uint8_t> (std::min (127u, pitch));
				m.channel     = static_cast<uint8_t> (std::min (15u, ch));
				m.probability = std::max (0.0f, std::min (1.0f, m.probability));
				m.vel_range   = static_cast<int8_t> (std::max (-127, std::min (127, vr)));
				list->push_back (m);
			}
		}
		_has_note_meta.store (!list->empty (), std::memory_order_relaxed);
	}

	return ret;
}

void
MidiRegion::set_note_meta (int64_t beat_ticks, uint8_t pitch, uint8_t channel, float probability, int8_t vel_range)
{
	probability = std::max (0.0f, std::min (1.0f, probability));
	const int vr = std::max (-127, std::min (127, (int)vel_range));
	const bool is_default = (std::fabs (probability - 1.0f) < 1e-5f && vr == 0);
	{
		RCUWriter<NoteMetaList> w (_note_meta);
		std::shared_ptr<NoteMetaList> list = w.get_copy ();
		auto it = std::find_if (list->begin (), list->end (), [&] (NoteMeta const& m) {
			return m.channel == channel && m.pitch == pitch && std::llabs (m.beat_ticks - beat_ticks) <= 4;
		});
		if (is_default) {
			if (it != list->end ()) {
				list->erase (it);
			}
		} else if (it != list->end ()) {
			it->beat_ticks  = beat_ticks;
			it->probability = probability;
			it->vel_range   = static_cast<int8_t> (vr);
		} else {
			NoteMeta m;
			m.beat_ticks  = beat_ticks;
			m.pitch       = pitch;
			m.channel     = channel;
			m.probability = probability;
			m.vel_range   = static_cast<int8_t> (vr);
			list->push_back (m);
		}
		_has_note_meta.store (!list->empty (), std::memory_order_relaxed);
	}
	_session.set_dirty ();
}

bool
MidiRegion::get_note_meta (int64_t beat_ticks, uint8_t pitch, uint8_t channel, float& probability, int8_t& vel_range) const
{
	std::shared_ptr<NoteMetaList const> list = _note_meta.reader ();
	if (!list || list->empty ()) {
		probability = 1.0f;
		vel_range   = 0;
		return false;
	}
	for (auto const& m : *list) {
		if (m.channel == channel && m.pitch == pitch && std::llabs (m.beat_ticks - beat_ticks) <= 4) {
			probability = m.probability;
			vel_range   = m.vel_range;
			return true;
		}
	}
	probability = 1.0f;
	vel_range   = 0;
	return false;
}

void
MidiRegion::clear_note_meta (int64_t beat_ticks, uint8_t pitch, uint8_t channel)
{
	set_note_meta (beat_ticks, pitch, channel, 1.0f, 0);
}

std::vector<MidiRegion::NoteMeta>
MidiRegion::note_metas () const
{
	std::shared_ptr<NoteMetaList const> list = _note_meta.reader ();
	return list ? *list : std::vector<NoteMeta> ();
}

void
MidiRegion::recompute_at_end ()
{
	/* our length has changed
	 * so what? stuck notes are dealt with via a note state tracker
	 */
}

void
MidiRegion::recompute_at_start ()
{
	/* as above, but the shift was from the front
	 * maybe bump currently active note's note-ons up so they sound here?
	 * that could be undesireable in certain situations though.. maybe
	 * remove the note entirely, including it's note off?  something needs to
	 * be done to keep the played MIDI sane to avoid messing up voices of
	 * polyhonic things etc........
	 */
}

int
MidiRegion::separate_by_channel (vector< std::shared_ptr<Region> >&) const
{
	// TODO
	return -1;
}

std::shared_ptr<Evoral::Control>
MidiRegion::control (const Evoral::Parameter& id, bool create)
{
	return model()->control(id, create);
}

std::shared_ptr<const Evoral::Control>
MidiRegion::control (const Evoral::Parameter& id) const
{
	return model()->control(id);
}

std::shared_ptr<MidiModel>
MidiRegion::model()
{
	return midi_source()->model();
}

std::shared_ptr<const MidiModel>
MidiRegion::model() const
{
	return midi_source()->model();
}

std::shared_ptr<MidiSource>
MidiRegion::midi_source (uint32_t n) const
{
	// Guaranteed to succeed (use a static cast?)
	return std::dynamic_pointer_cast<MidiSource>(source(n));
}

void
MidiRegion::model_changed ()
{
	if (!model()) {
		return;
	}

	/* build list of filtered Parameters, being those whose automation state is not `Play' */

	_filtered_parameters.clear ();

	Automatable::Controls const & c = model()->controls();

	for (Automatable::Controls::const_iterator i = c.begin(); i != c.end(); ++i) {
		std::shared_ptr<AutomationControl> ac = std::dynamic_pointer_cast<AutomationControl> (i->second);
		assert (ac);
		if (ac->alist()->automation_state() != Play) {
			_filtered_parameters.insert (ac->parameter ());
		}
	}

	/* watch for changes to controls' AutoState */
	midi_source()->AutomationStateChanged.connect_same_thread (
		_model_connection, std::bind (&MidiRegion::model_automation_state_changed, this, _1)
		);

	model()->ContentsShifted.connect_same_thread (_model_shift_connection, std::bind (&MidiRegion::model_shifted, this, _1));
	model()->ContentsChanged.connect_same_thread (_model_changed_connection, std::bind (&MidiRegion::model_contents_changed, this));
}

void
MidiRegion::model_contents_changed ()
{
	send_change (Properties::contents);
}

void
MidiRegion::model_shifted (timecnt_t distance)
{
	if (!model()) {
		return;
	}

	if (!_ignore_shift) {
		PropertyChange what_changed;
		/* _length is a Property, so we cannot call timepos_t methods on
		   it directly. ::val() only provides a const, so use
		   operator+() rather than operator+=()
		*/
		_length = _length.val() + distance;
		if (!_start.val().is_zero()) {
			_length = _length.val() + _start.val();
			_start = timepos_t::zero (_start.val().time_domain());
			what_changed.add (Properties::start);
		}
		what_changed.add (Properties::contents);
		what_changed.add (Properties::length);
		send_change (what_changed);
	} else {
		_ignore_shift = false;
	}
}

void
MidiRegion::model_automation_state_changed (Evoral::Parameter const & p)
{
	/* Update our filtered parameters list after a change to a parameter's AutoState */

	std::shared_ptr<AutomationControl> ac = model()->automation_control (p);
	if (!ac || ac->alist()->automation_state() == Play) {
		/* It should be "impossible" for ac to be NULL, but if it is, don't
		   filter the parameter so events aren't lost. */
		_filtered_parameters.erase (p);
	} else {
		_filtered_parameters.insert (p);
	}

	/* the source will have an iterator into the model, and that iterator will have been set up
	   for a given set of filtered_parameters, so now that we've changed that list we must invalidate
	   the iterator.
	*/
	Source::WriterLock lm (midi_source(0)->mutex(), PBD::RWLock::TryLock);
	if (lm.locked()) {
		/* TODO: This is too aggressive, we need more fine-grained invalidation. */
		midi_source(0)->invalidate (lm);
	}
}

/** This is called when a trim drag has resulted in a -ve _start time for this region.
 *  Fix it up by adding some empty space to the source.
 */
void
MidiRegion::fix_negative_start (HistoryOwner& history)
{
	_ignore_shift = true;

	model()->insert_silence_at_start (-start().beats(), history);

	_start = timepos_t::zero (start().time_domain());
}

bool
MidiRegion::set_name (const std::string& str)
{
	if (_name == str) {
		return true;
	}

	if (!Session::session_name_is_legal (str).empty ()) {
		return false;
	}

	return Region::set_name (str);
}

void
MidiRegion::merge (std::shared_ptr<MidiRegion const> other_region)
{
	std::shared_ptr<MidiModel const> self  = model ();
	std::shared_ptr<MidiModel const> other = other_region->model();

	Temporal::Beats other_region_start (other_region->start().beats());
	Temporal::Beats other_region_end ((other_region->start() + other_region->length()).beats());

	Evoral::Sequence<Temporal::Beats>::const_iterator e1 = self->begin();
	Evoral::Sequence<Temporal::Beats>::const_iterator e2 = other->begin();

	Source::WriterLock sl (midi_source()->mutex ());
	midi_source ()->drop_model (sl);
	std::shared_ptr<MidiModel> new_model (new MidiModel (*midi_source()));
	new_model->start_write ();

	/* Note: merge() is called with sorted region list so that
	 * self->position <= other->position ()
	 */

	assert (position() <= other_region->position ());

	while ((e1 != self->end ()) || (e2 != other->end ())) {
		/* map time from other region to this region */
		Temporal::Beats e2t;
		if (e2 != other->end ()) {
			timepos_t abs_time (other_region->source_beats_to_absolute_time (e2->time()));
			e2t = position().distance (abs_time).beats();
		}

		if (e2 == other->end () || (e1 != self->end () && e1->time() < e2t)) {
			Evoral::Event<Temporal::Beats> ev (*e1, true);
			new_model->append (ev, Evoral::next_event_id());
			++e1;
			continue;
		}

		if (e1 == self->end () || (e2 != other->end () && e1->time() >= e2t)) {
			if (e2->time() < other_region_start) {
				++e2;
				continue;
			}
			if (e2->time() > other_region_end) {
				/* No more events form other region */
				e2 = other->end ();
				continue;
			}

			Evoral::Event<Temporal::Beats> ev (*e2, true);
			ev.set_time (e2t);
			new_model->append (ev, Evoral::next_event_id());
			++e2;
			continue;
		}

		assert (0);
		break;
	}

	new_model->end_write (Evoral::Sequence<Temporal::Beats>::ResolveStuckNotes, length().beats());
	midi_source()->set_model (sl, new_model);

	set_length (max (length(), position().distance (other_region->end_position())));
}

void
MidiRegion::start_domain_bounce (Temporal::DomainBounceInfo& cmd)
{
	/* Deal with the region position & length */

	Region::start_domain_bounce (cmd);
	if (cmd.from != Temporal::BeatTime) {
		return;
	}

	model()->start_domain_bounce (cmd);
	model()->create_mapping_stash (source_position().beats());
}

void
MidiRegion::finish_domain_bounce (Temporal::DomainBounceInfo& cmd)
{
	Region::finish_domain_bounce (cmd);

	if (cmd.from != Temporal::BeatTime) {
		return;
	}

	model()->rebuild_from_mapping_stash (source_position().beats());
	model()->finish_domain_bounce (cmd);

	_model_changed_connection.disconnect ();
	model()->ContentsChanged ();
	model()->ContentsChanged.connect_same_thread (_model_changed_connection, std::bind (&MidiRegion::model_contents_changed, this));
}
