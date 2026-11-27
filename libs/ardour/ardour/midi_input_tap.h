/*
 * Hypnomix: a lock-free tap on a MIDI input port, for the per-note (MPE) monitor.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef __ardour_midi_input_tap_h__
#define __ardour_midi_input_tap_h__

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <thread>

#include "ardour/libardour_visibility.h"

namespace ARDOUR {

/** What a MIDI input port received, kept for a reader on another thread.
 *
 * The process thread is the only writer (MidiPort::get_midi_buffer calls write ()
 * for every event it hands to the track). It never allocates and never locks:
 *
 *  - recent events go into a fixed ring that the writer overwrites; the reader
 *    copies a range and drops slots that were overwritten while it copied;
 *  - per-channel state (active notes, bend, pressure, CC 74, RPN, counters and
 *    flags) is a plain struct guarded by a sequence counter (a seqlock): the
 *    writer makes it odd while it updates and even when done, the reader retries
 *    a copy that overlapped an update.
 *
 * The reader (an MCP tool on its own thread) decodes and formats. Attaching and
 * detaching is done by the owner under the engine's process lock (see
 * MidiPort::set_input_tap), so the writer never sees a freed tap.
 */
class LIBARDOUR_API MidiInputTap
{
public:
	enum { RingSize = 4096, MaxNotes = 8, Centre = 8192 };

	struct Event {
		int64_t  time;    /* engine sample time */
		uint8_t  size;    /* the message's size (only the first 3 bytes are kept) */
		uint8_t  data[3];
		uint8_t  after_on; /* 1: bend/pressure/CC 74 at the same sample as, and after, a note-on on its channel */
	};

	struct Note {
		uint8_t key;
		uint8_t vel;
		int64_t on_time;
	};

	struct Rpn {
		uint16_t param;   /* (CC 101 << 7) | CC 100 */
		uint8_t  msb;     /* CC 6 */
		uint8_t  lsb;     /* CC 38, 0 if none yet */
		int64_t  time;
		uint8_t  valid;
	};

	struct Channel {
		Note     notes[MaxNotes];
		uint8_t  n_notes;
		uint16_t bend;            /* 14 bit, Centre until a bend arrives */
		uint8_t  bend_seen;
		uint8_t  pressure;
		uint8_t  pressure_seen;
		uint8_t  cc74;
		uint8_t  cc74_seen;
		uint8_t  rpn_msb, rpn_lsb; /* the selected RPN (127/127: none; also set to none by an NRPN select) */
		Rpn      last_rpn;
		uint8_t  range_semis;     /* RPN 0 as last seen: semitones (msb) */
		uint8_t  range_cents;     /* and cents (lsb) */
		uint8_t  range_seen;
		int64_t  range_time;      /* when RPN 0 was last seen here */
		int64_t  last_on_time;    /* -1: none */
		int64_t  last_off_time;   /* -1: none */
		int64_t  last_bend_time;  /* -1: none */
		int64_t  last_time;       /* -1: none */
		uint64_t events, note_ons, note_offs, bends, pressures, cc74s, other_ccs, poly_pressures, programs;
		uint64_t expr_after_on;        /* bend/pressure/CC 74 at a note-on's sample but after it */
		uint64_t expr_before_on;       /* note-ons with initial values (bend/pressure/CC 74) at their own sample before them */
		uint64_t off_centre_at_off;    /* note-offs that left the channel silent with its bend not centred */
		uint64_t stale_bend_at_on;     /* note-ons whose channel bend was not centred and not sent since the last note-off */
		uint64_t reuse;                /* note-ons on a channel that already had a sounding note */
		uint64_t lost_notes;           /* note-ons not kept: MaxNotes already sounding */
		uint64_t window_events;        /* events in the current one-second window */
		uint64_t last_window_events;   /* events in the last full window */
		uint8_t  pre_on_expr;          /* bend/pressure/CC 74 seen at last_time, before any note-on there */
	};

	struct State {
		Channel  ch[16];
		int64_t  first_time;      /* -1: nothing yet */
		int64_t  last_time;
		int64_t  window_start;    /* -1: not started */
		uint64_t window_events, last_window_events;
		uint64_t events;          /* every event the port delivered (also the ring's write count) */
		uint64_t sysex, realtime, other;
		uint64_t cycles_with_events;
		int8_t   lower_members;   /* -1: no MPE Configuration Message on channel 1 seen */
		int8_t   upper_members;   /* -1: none on channel 16 */
		int64_t  lower_cfg_time, upper_cfg_time;
		/* RPN 0 last seen on a channel other than 1 and 16: MPE applies a member channel's bend range to
		 * every member of its zone (controllers often send it on one member only) */
		uint8_t  member_range_semis, member_range_cents, member_range_seen, member_range_ch;
		int64_t  member_range_time;
	};

	MidiInputTap (uint32_t sample_rate)
		: _rate (sample_rate ? sample_rate : 48000)
		, _seq (0)
		, _count (0)
	{
		reset_unlocked ();
	}

	/* ---- writer: the process thread ---- */

	void begin_write () { _seq.fetch_add (1, std::memory_order_acq_rel); std::atomic_thread_fence (std::memory_order_release); }
	void end_write () { std::atomic_thread_fence (std::memory_order_release); _seq.fetch_add (1, std::memory_order_release); }

	/** One event at engine sample time @a t. Call between begin_write () and end_write (). */
	void write (int64_t t, uint8_t const* buf, size_t size)
	{
		if (size == 0) {
			return;
		}
		if (_reset_req.exchange (false, std::memory_order_acq_rel)) {
			reset_unlocked ();
		}
		State& s = _state;
		if (s.first_time < 0) {
			s.first_time = t;
		}
		roll_window (s, t);
		s.last_time = t;
		++s.window_events;

		Event ev;
		ev.time     = t;
		ev.size     = (uint8_t)(size > 255 ? 255 : size);
		ev.data[0]  = buf[0];
		ev.data[1]  = size > 1 ? buf[1] : 0;
		ev.data[2]  = size > 2 ? buf[2] : 0;
		ev.after_on = 0;

		const uint8_t st = buf[0];
		if (st >= 0xf0) {
			if (st == 0xf0) {
				++s.sysex;
			} else if (st >= 0xf8) {
				++s.realtime;
			} else {
				++s.other;
			}
		} else {
			channel_event (s, t, buf, size, ev);
		}

		const uint64_t n = s.events;
		_ring[n % RingSize] = ev;
		s.events = n + 1;
		_count.store (n + 1, std::memory_order_release);
	}

	void cycle_had_events () { ++_state.cycles_with_events; }

	/* ---- reader: any other thread ---- */

	/** Copy the state. Returns false only if the writer kept it busy (very unlikely). */
	bool read_state (State& out) const
	{
		/* the reader is never the process thread: it yields between tries so a writer that was preempted
		 * mid-cycle (seq odd) can finish */
		for (int tries = 0; tries < 20000; ++tries) {
			const uint32_t s1 = _seq.load (std::memory_order_acquire);
			if (s1 & 1) {
				std::this_thread::yield ();
				continue;
			}
			std::memcpy (&out, &_state, sizeof (State));
			std::atomic_thread_fence (std::memory_order_acquire);
			if (_seq.load (std::memory_order_relaxed) == s1) {
				return true;
			}
			std::this_thread::yield ();
		}
		return false;
	}

	/** Copy events with write index >= @a since (at most @a max, the newest ones) into @a out.
	 * Returns how many were copied; @a first gets the index of out[0], @a total the write count.
	 * A @a since beyond the write count means the monitor was reset since: it reads from 0.
	 *
	 * The copy is retried while the writer is inside begin_write ()/end_write () (the sequence counter is
	 * odd or changed), so no slot can be torn or replaced under the reader. Only if the writer kept it busy
	 * for every try does it fall back to dropping the slots the writer may have reached. */
	size_t read_events (uint64_t since, Event* out, size_t max, uint64_t& first, uint64_t& total) const
	{
		for (int tries = 0;; ++tries) {
			const bool     last = tries >= 20000;
			const uint32_t s1   = _seq.load (std::memory_order_acquire);
			if ((s1 & 1) && !last) {
				std::this_thread::yield ();
				continue;
			}
			const uint64_t c1  = _count.load (std::memory_order_acquire);
			uint64_t       beg = since > c1 ? 0 : since;
			if (c1 > RingSize && beg < c1 - RingSize) {
				beg = c1 - RingSize;
			}
			if (c1 > max && beg < c1 - max) {
				beg = c1 - max;
			}
			size_t n = 0;
			for (uint64_t i = beg; i < c1; ++i) {
				out[n++] = _ring[i % RingSize];
			}
			std::atomic_thread_fence (std::memory_order_acquire);
			if (!(s1 & 1) && _seq.load (std::memory_order_relaxed) == s1) {
				first = beg;
				total = c1;
				return n;
			}
			if (!last) {
				std::this_thread::yield ();
				continue;
			}
			/* fallback: the writer may be writing index c2 (its slot is that of c2 - RingSize) and may already
			 * have stored the next ones of this cycle: drop a margin of slots, not just those below c2 - RingSize */
			const uint64_t c2   = _count.load (std::memory_order_relaxed) + 256;
			size_t         drop = 0;
			if (c2 > RingSize && beg < c2 - RingSize) {
				drop = (size_t)std::min<uint64_t> (n, (c2 - RingSize) - beg);
			}
			if (drop) {
				std::memmove (out, out + drop, (n - drop) * sizeof (Event));
				n -= drop;
				beg += drop;
			}
			first = beg;
			total = c1;
			return n;
		}
	}

	/** Ask the writer to clear everything before its next event. */
	void request_reset () { _reset_req.store (true, std::memory_order_release); }

	uint32_t sample_rate () const { return _rate; }

private:
	void reset_unlocked ()
	{
		std::memset (&_state, 0, sizeof (State));
		State& s       = _state;
		s.first_time   = -1;
		s.last_time    = -1;
		s.window_start = -1;
		s.lower_members = s.upper_members = -1;
		s.lower_cfg_time = s.upper_cfg_time = -1;
		s.member_range_time = -1;
		for (int c = 0; c < 16; ++c) {
			Channel& ch      = s.ch[c];
			ch.bend          = Centre;
			ch.cc74          = 64;
			ch.rpn_msb       = 127;
			ch.rpn_lsb       = 127;
			ch.last_on_time  = -1;
			ch.last_off_time = -1;
			ch.last_bend_time = -1;
			ch.last_time     = -1;
		}
		_count.store (0, std::memory_order_release);
	}

	void roll_window (State& s, int64_t t)
	{
		if (s.window_start < 0) {
			s.window_start = t;
			return;
		}
		if (t - s.window_start < (int64_t)_rate) {
			return;
		}
		const bool adjacent = t - s.window_start < 2 * (int64_t)_rate;
		s.last_window_events = adjacent ? s.window_events : 0;
		s.window_events      = 0;
		for (int c = 0; c < 16; ++c) {
			s.ch[c].last_window_events = adjacent ? s.ch[c].window_events : 0;
			s.ch[c].window_events      = 0;
		}
		s.window_start = t - ((t - s.window_start) % (int64_t)_rate);
	}

	void expression (Channel& ch, int64_t t, Event& ev)
	{
		if (ch.last_on_time == t) {
			++ch.expr_after_on;
			ev.after_on = 1;
		} else {
			ch.pre_on_expr = 1;
		}
	}

	void channel_event (State& s, int64_t t, uint8_t const* buf, size_t size, Event& ev)
	{
		Channel&      ch  = s.ch[buf[0] & 0x0f];
		const uint8_t cmd = buf[0] & 0xf0;
		if (ch.last_time != t) {
			ch.pre_on_expr = 0;
		}
		ch.last_time = t;
		++ch.events;
		++ch.window_events;
		const uint8_t d1 = size > 1 ? buf[1] : 0;
		const uint8_t d2 = size > 2 ? buf[2] : 0;

		switch (cmd) {
			case 0x90:
				if (d2 != 0) {
					note_on (ch, t, d1, d2);
					break;
				}
				/* fall through: velocity 0 is a note-off */
			case 0x80:
				note_off (ch, t, d1);
				break;
			case 0xe0:
				++ch.bends;
				ch.bend           = (uint16_t)((d1 & 0x7f) | ((d2 & 0x7f) << 7));
				ch.bend_seen      = 1;
				ch.last_bend_time = t;
				expression (ch, t, ev);
				break;
			case 0xd0:
				++ch.pressures;
				ch.pressure      = d1;
				ch.pressure_seen = 1;
				expression (ch, t, ev);
				break;
			case 0xa0:
				++ch.poly_pressures;
				break;
			case 0xc0:
				++ch.programs;
				break;
			case 0xb0:
				control (s, ch, buf[0] & 0x0f, t, d1, d2, ev);
				break;
			default:
				break;
		}
	}

	void note_on (Channel& ch, int64_t t, uint8_t key, uint8_t vel)
	{
		++ch.note_ons;
		if (ch.n_notes > 0) {
			++ch.reuse;
		}
		if (ch.pre_on_expr && ch.last_time == t) {
			++ch.expr_before_on;
		}
		if (ch.bend != Centre && (ch.last_bend_time < 0 || ch.last_bend_time < ch.last_off_time) && ch.last_off_time >= 0) {
			++ch.stale_bend_at_on;
		}
		ch.last_on_time = t;
		/* the same key again replaces it */
		for (uint8_t i = 0; i < ch.n_notes; ++i) {
			if (ch.notes[i].key == key) {
				ch.notes[i].vel     = vel;
				ch.notes[i].on_time = t;
				return;
			}
		}
		if (ch.n_notes >= MaxNotes) {
			++ch.lost_notes;
			return;
		}
		ch.notes[ch.n_notes].key     = key;
		ch.notes[ch.n_notes].vel     = vel;
		ch.notes[ch.n_notes].on_time = t;
		++ch.n_notes;
	}

	void note_off (Channel& ch, int64_t t, uint8_t key)
	{
		++ch.note_offs;
		ch.last_off_time = t;
		for (uint8_t i = 0; i < ch.n_notes; ++i) {
			if (ch.notes[i].key == key) {
				for (uint8_t j = i; j + 1 < ch.n_notes; ++j) {
					ch.notes[j] = ch.notes[j + 1];
				}
				--ch.n_notes;
				break;
			}
		}
		if (ch.n_notes == 0 && ch.bend != Centre) {
			++ch.off_centre_at_off;
		}
	}

	void control (State& s, Channel& ch, int c, int64_t t, uint8_t cc, uint8_t v, Event& ev)
	{
		switch (cc) {
			case 74:
				++ch.cc74s;
				ch.cc74      = v;
				ch.cc74_seen = 1;
				expression (ch, t, ev);
				return;
			case 101:
				ch.rpn_msb = v;
				break;
			case 100:
				ch.rpn_lsb = v;
				break;
			case 99:
			case 98:
				/* an NRPN select: data entry no longer goes to an RPN */
				ch.rpn_msb = ch.rpn_lsb = 127;
				break;
			case 6:
				if (ch.rpn_msb != 127 || ch.rpn_lsb != 127) {
					ch.last_rpn.param = (uint16_t)((ch.rpn_msb << 7) | ch.rpn_lsb);
					ch.last_rpn.msb   = v;
					ch.last_rpn.lsb   = 0;
					ch.last_rpn.time  = t;
					ch.last_rpn.valid = 1;
					if (ch.last_rpn.param == 0) {
						ch.range_semis = v;
						ch.range_cents = 0;
						ch.range_seen  = 1;
						ch.range_time  = t;
						if (c != 0 && c != 15) {
							s.member_range_semis = v;
							s.member_range_cents = 0;
							s.member_range_seen  = 1;
							s.member_range_ch    = (uint8_t)c;
							s.member_range_time  = t;
						}
					} else if (ch.last_rpn.param == 6) {
						if (c == 0) {
							s.lower_members  = (int8_t)(v > 15 ? 15 : v);
							s.lower_cfg_time = t;
						} else if (c == 15) {
							s.upper_members  = (int8_t)(v > 15 ? 15 : v);
							s.upper_cfg_time = t;
						}
					}
				}
				break;
			case 38:
				if (ch.last_rpn.valid && ch.last_rpn.param == (uint16_t)((ch.rpn_msb << 7) | ch.rpn_lsb)) {
					ch.last_rpn.lsb = v;
					if (ch.last_rpn.param == 0) {
						ch.range_cents = v;
						if (c != 0 && c != 15 && s.member_range_ch == c) {
							s.member_range_cents = v;
						}
					}
				}
				break;
			default:
				break;
		}
		++ch.other_ccs;
		(void)ev;
	}

	const uint32_t        _rate;
	std::atomic<uint32_t> _seq;
	std::atomic<uint64_t> _count;
	std::atomic<bool>     _reset_req { false };
	State                 _state;
	Event                 _ring[RingSize];
};

} // namespace ARDOUR

#endif /* __ardour_midi_input_tap_h__ */
