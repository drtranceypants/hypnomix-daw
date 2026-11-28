// Checks the same-timestamp MIDI order (MPE plan B4(c)): a channel's initial pitch bend, channel pressure and
// CC 74 reach the instrument before its note-on, a reused channel's note-off still comes first, and note
// (poly) pressure stays after the note-on. Two rules are checked, which must agree:
//   - BackendMIDIEvent::operator< (port_engine_shared.cc): every backend's input sort (CoreMIDI, Dummy, ...),
//     used through std::stable_sort exactly as the backends do;
//   - MidiBuffer::second_simultaneous_midi_byte_is_first (midi_buffer.cc): insert_event, merge_from and the
//     playlist's same-time sort.
// Built and run by same_time_order_check.sh against the built libraries; exit status = number of failures.
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>
#include "evoral/Control.h"
#include "evoral/ControlList.h"
#include "evoral/Event.h"
#include "evoral/Sequence.h"
#include "evoral/midi_events.h"
#include "ardour/event_type_map.h"
#include "ardour/midi_buffer.h"
#include "ardour/port_engine_shared.h"

struct Ev : public ARDOUR::BackendMIDIEvent {
	std::vector<uint8_t> d;
	ARDOUR::pframes_t    t;
	Ev (ARDOUR::pframes_t tt, std::vector<uint8_t> dd) : d (dd), t (tt) {}
	size_t size () const { return d.size (); }
	ARDOUR::pframes_t timestamp () const { return t; }
	const uint8_t* data () const { return d.data (); }
};

static int fails = 0;
static void check (bool ok, const char* what, std::string const& detail = "")
{
	printf ("%s %s%s%s\n", ok ? "ok  " : "FAIL", what, detail.empty () ? "" : ": ", detail.c_str ());
	if (!ok) ++fails;
}

static std::string kind (std::vector<uint8_t> const& m)
{
	char buf[32];
	const int ch = (m[0] & 0x0f) + 1;
	switch (m[0] & 0xf0) {
	case 0x80: snprintf (buf, sizeof buf, "off%d", ch); break;
	case 0x90: snprintf (buf, sizeof buf, "on%d", ch); break;
	case 0xA0: snprintf (buf, sizeof buf, "poly%d", ch); break;
	case 0xB0: snprintf (buf, sizeof buf, "cc%d.%d", m[1], ch); break;
	case 0xC0: snprintf (buf, sizeof buf, "pc%d", ch); break;
	case 0xD0: snprintf (buf, sizeof buf, "pres%d", ch); break;
	case 0xE0: snprintf (buf, sizeof buf, "bend%d", ch); break;
	default: snprintf (buf, sizeof buf, "sys"); break;
	}
	return buf;
}

static std::string join (std::vector<std::string> const& v)
{
	std::string s;
	for (auto const& k : v) s += (s.empty () ? "" : " ") + k;
	return s;
}

static int pos (std::vector<std::string> const& v, std::string const& k)
{
	auto i = std::find (v.begin (), v.end (), k);
	return i == v.end () ? -1 : (int)(i - v.begin ());
}

/* what a controller sends for one MPE note on member channel CH (0-based): bend, CC 74, pressure, then the
 * note-on, all with one timestamp */
static void mpe_note (std::vector<std::vector<uint8_t> >& out, uint8_t ch, uint8_t key)
{
	out.push_back ({ (uint8_t)(0xE0 | ch), 0x00, 0x30 });
	out.push_back ({ (uint8_t)(0xB0 | ch), 74, 0x40 });
	out.push_back ({ (uint8_t)(0xD0 | ch), 0x22 });
	out.push_back ({ (uint8_t)(0x90 | ch), key, 0x64 });
}

static std::vector<std::string> backend_sort (std::vector<std::vector<uint8_t> > const& in, ARDOUR::pframes_t t = 100)
{
	std::vector<Ev> v;
	for (auto const& m : in) v.push_back (Ev (t, m));
	std::stable_sort (v.begin (), v.end (), [] (Ev const& a, Ev const& b) { return a < b; });
	std::vector<std::string> r;
	for (auto const& e : v) r.push_back (kind (e.d));
	return r;
}

static std::vector<std::string> buffer_insert (std::vector<std::vector<uint8_t> > const& in)
{
	ARDOUR::MidiBuffer mb (4096);
	for (auto const& m : in) {
		Evoral::Event<ARDOUR::MidiBuffer::TimeType> ev (Evoral::MIDI_EVENT, 100, m.size (), const_cast<uint8_t*> (m.data ()), false);
		mb.insert_event (ev);
	}
	std::vector<std::string> r;
	for (ARDOUR::MidiBuffer::iterator i = mb.begin (); i != mb.end (); ++i) {
		const uint8_t* d = (*i).buffer ();
		r.push_back (kind (std::vector<uint8_t> (d, d + (*i).size ())));
	}
	return r;
}

/* the rule every per-channel order must satisfy: note-off, then bend / pressure / CC 74, then note-on, then poly */
static bool channel_order_ok (std::vector<std::string> const& v, int ch, bool with_off, bool with_poly)
{
	const std::string c = std::to_string (ch);
	const int off = pos (v, "off" + c), on = pos (v, "on" + c), bend = pos (v, "bend" + c), pres = pos (v, "pres" + c),
	          cc = pos (v, "cc74." + c), poly = pos (v, "poly" + c);
	if (on < 0 || bend < 0 || pres < 0 || cc < 0) return false;
	if (!(bend < on && pres < on && cc < on)) return false;
	if (with_off && !(off >= 0 && off < cc && off < bend && off < pres)) return false;
	if (with_poly && !(poly > on)) return false;
	return true;
}

int main ()
{
	/* 1. one MPE note as a controller sends it (bend, CC 74, pressure, note-on at one time) */
	std::vector<std::vector<uint8_t> > one;
	mpe_note (one, 1, 60);
	std::vector<std::string> b = backend_sort (one);
	check (channel_order_ok (b, 2, false, false), "backend sort: one note's bend, CC 74 and pressure stay before its note-on", join (b));
	check (join (b) == "cc74.2 pres2 bend2 on2", "backend sort: the exact order is CC 74, pressure, bend, note-on", join (b));

	/* 2. the worst arrival order: note-on first, then its initial values (a sender that gets it wrong, or
	 * events merged from two sources) */
	std::vector<std::vector<uint8_t> > rev (one.rbegin (), one.rend ());
	b = backend_sort (rev);
	check (channel_order_ok (b, 2, false, false), "backend sort: initial values moved ahead of a note-on that arrived first", join (b));

	/* 3. a 4-note chord on channels 2-5, all at one time, plus a reused channel 6: its old note's off arrives
	 * after the new note's values, and a poly pressure for the new key */
	std::vector<std::vector<uint8_t> > chord;
	for (uint8_t c = 1; c <= 4; ++c) mpe_note (chord, c, 60 + 4 * c);
	mpe_note (chord, 5, 70);
	chord.push_back ({ 0x85, 50, 0x40 });          /* note-off of channel 6's previous note */
	chord.push_back ({ 0xA5, 70, 0x11 });          /* poly pressure for the new key */
	chord.push_back ({ 0xB0, 64, 0x7f });          /* sustain on the global channel */
	chord.push_back ({ 0xF8 });                    /* clock */
	b = backend_sort (chord);
	bool all = true;
	for (int c = 2; c <= 5; ++c) all = all && channel_order_ok (b, c, false, false);
	check (all, "backend sort: every chord note keeps its initial values before its note-on", join (b));
	check (channel_order_ok (b, 6, true, true), "backend sort: a reused channel releases its old note first, poly pressure after the note-on", join (b));
	/* same-type events keep their arrival order (stable sort): note-ons in channel order 2..6 */
	std::vector<std::string> ons;
	for (auto const& k : b) if (k.rfind ("on", 0) == 0) ons.push_back (k);
	check (join (ons) == "on2 on3 on4 on5 on6", "backend sort: note-ons keep their arrival order", join (ons));
	check (b.back () == "sys", "backend sort: a system message stays last", join (b));
	check (pos (b, "cc64.1") < pos (b, "on2"), "backend sort: a controller still comes before the note-ons (bank/patch, sustain)", join (b));

	/* 4. different timestamps are never reordered */
	{
		std::vector<Ev> v;
		v.push_back (Ev (10, { 0x91, 60, 0x64 }));
		v.push_back (Ev (11, { 0xE1, 0x00, 0x30 }));
		std::stable_sort (v.begin (), v.end (), [] (Ev const& a, Ev const& b) { return a < b; });
		check (v[0].t == 10 && v[1].t == 11, "backend sort: an event one sample later stays later");
	}

	/* 5. MidiBuffer::insert_event with the note-on inserted first */
	std::vector<std::string> m = buffer_insert (rev);
	check (channel_order_ok (m, 2, false, false), "MidiBuffer insert_event: bend, pressure and CC 74 inserted after a same-time note-on go ahead of it", join (m));
	std::vector<std::vector<uint8_t> > reuse = { { 0x92, 61, 0x64 }, { 0xE2, 0x00, 0x30 }, { 0xD2, 0x22 }, { 0xB2, 74, 0x40 }, { 0x82, 50, 0x40 }, { 0xA2, 61, 0x11 } };
	m = buffer_insert (reuse);
	check (channel_order_ok (m, 3, true, true), "MidiBuffer insert_event: note-off, then initial values, then note-on, then poly pressure", join (m));
	/* other channels at the same time keep their order (the rule only orders one channel) */
	std::vector<std::vector<uint8_t> > two = { { 0x93, 62, 0x64 }, { 0xE4, 0x00, 0x30 } };
	m = buffer_insert (two);
	check (join (m) == "on4 bend5", "MidiBuffer insert_event: different channels keep their order", join (m));

	/* 6. MidiBuffer::second_simultaneous_midi_byte_is_first agrees with the backend sort on one channel */
	const uint8_t types[] = { 0xB0, 0xC0, 0x80, 0xD0, 0xE0, 0x90, 0xA0 };
	bool agree = true;
	std::string bad;
	for (uint8_t x : types) {
		for (uint8_t y : types) {
			std::vector<std::vector<uint8_t> > p;
			auto msg = [] (uint8_t s) { return (s == 0xC0 || s == 0xD0) ? std::vector<uint8_t>{ (uint8_t)(s | 1), 1 } : std::vector<uint8_t>{ (uint8_t)(s | 1), 1, 1 }; };
			p.push_back (msg (x));
			p.push_back (msg (y));
			std::vector<std::string> bs = backend_sort (p), ms = buffer_insert (p);
			if (bs != ms) { agree = false; bad += "[" + join (bs) + " | " + join (ms) + "] "; }
		}
	}
	check (agree, "MidiBuffer's same-time rule and the backend sort give the same order for every pair of types", bad);

	/* 7. Evoral::Sequence keeps same-time repeated controllers (MCM + RPN 0 on the global channel) in order,
	 * including after copy and shift */
	{
		struct TestSeq : public Evoral::Sequence<Temporal::Beats> {
			TestSeq () : Evoral::Sequence<Temporal::Beats> (ARDOUR::EventTypeMap::instance ()) {}
			TestSeq (TestSeq const& o) : Evoral::ControlSet (o), Evoral::Sequence<Temporal::Beats> (o) {
				for (auto const& kv : o.controls ()) {
					auto c = control_factory (kv.first);
					*c->list () = *kv.second->list ();
					add_control (c);
				}
			}
			std::shared_ptr<Evoral::Control> control_factory (const Evoral::Parameter& p) override {
				const Evoral::ParameterDescriptor d = ARDOUR::EventTypeMap::instance ().descriptor (p);
				Temporal::TimeDomainProvider tdp (Temporal::BeatTime);
				auto list = std::make_shared<Evoral::ControlList> (p, d, tdp);
				list->set_interpolation (Evoral::ControlList::Discrete);
				return std::make_shared<Evoral::Control> (p, d, list);
			}
		};

		TestSeq seq;
		const Temporal::Beats t0 = Temporal::Beats::ticks (240);
		std::vector<std::vector<uint8_t> > burst = {
			{ 0xB0, 121, 0 },  /* reset all controllers */
			{ 0xB0, 101, 0 },  /* MCM: RPN MSB 0 */
			{ 0xB0, 100, 6 },  /* MCM: RPN LSB 6 */
			{ 0xB0, 6, 15 },   /* MCM: 15 members */
			{ 0xB0, 101, 0 },  /* RPN 0: RPN MSB 0 */
			{ 0xB0, 100, 0 },  /* RPN 0: RPN LSB 0 */
			{ 0xB0, 6, 2 },    /* RPN 0: 2 semitones */
			{ 0xB0, 38, 0 },   /* RPN 0: 0 cents */
		};
		seq.start_write ();
		for (size_t i = 0; i < burst.size (); ++i) {
			Evoral::Event<Temporal::Beats> ev (Evoral::MIDI_EVENT, t0, burst[i].size (), burst[i].data (), false);
			seq.append (ev, (Evoral::event_id_t)(i + 1));
		}
		seq.end_write (TestSeq::Relax);

		auto dump_ccs = [] (TestSeq const& s, Temporal::Beats expected_t) {
			std::vector<std::string> out;
			for (auto it = s.begin (Temporal::Beats (), true); it != s.end (); ++it) {
				if (it->is_cc ()) {
					char buf[32];
					snprintf (buf, sizeof buf, "%d:%d@%lld", (int)it->cc_number (), (int)it->cc_value (),
					          (long long)(it->time ().to_ticks () - expected_t.to_ticks ()));
					out.push_back (buf);
				}
			}
			return join (out);
		};

		const std::string want = "121:0@0 101:0@0 100:6@0 6:15@0 101:0@0 100:0@0 6:2@0 38:0@0";
		std::string got = dump_ccs (seq, t0);
		check (got == want, "Sequence: same-time MCM + RPN 0 burst iterates back in exact order", got);

		TestSeq copy (seq);
		got = dump_ccs (copy, t0);
		check (got == want, "Sequence: copy constructor keeps same-time MCM + RPN 0 burst", got);

		const Temporal::Beats delta = Temporal::Beats::ticks (480);
		seq.shift (delta);
		got = dump_ccs (seq, t0 + delta);
		check (got == want, "Sequence: shift moves same-time MCM + RPN 0 burst", got);
	}

	/* 7. back-to-back notes on one member channel: old note-off and new note's CC 74, pressure, bend, note-on
	 * at one timestamp, arriving in the worst order (CC 74 first, note-off last) */
	std::vector<std::vector<uint8_t> > b2b = {
		{ 0xB1, 74, 0x55 },       /* new note CC 74 first */
		{ 0x91, 64, 0x64 },       /* new note-on */
		{ 0xE1, 0x00, 0x50 },     /* new note bend */
		{ 0xD1, 0x33 },           /* new note pressure */
		{ 0x81, 60, 0x40 }        /* old note-off last */
	};
	b = backend_sort (b2b);
	check (channel_order_ok (b, 2, true, false) && join (b) == "off2 cc74.2 pres2 bend2 on2",
	       "backend sort: back-to-back on one channel puts old note-off before new CC 74, pressure, bend, note-on", join (b));
	m = buffer_insert (b2b);
	check (channel_order_ok (m, 2, true, false) && join (m) == "off2 cc74.2 pres2 bend2 on2",
	       "MidiBuffer insert_event: back-to-back on one channel puts old note-off before new CC 74, pressure, bend, note-on", join (m));
	/* a controller on a different channel (sustain on channel 1) is still ordered as before */
	std::vector<std::vector<uint8_t> > diff_ch = { { 0xB0, 64, 0x7f }, { 0x81, 60, 0x40 }, { 0x91, 64, 0x64 } };
	b = backend_sort (diff_ch);
	check (pos (b, "cc64.1") < pos (b, "on2"), "backend sort: sustain on channel 1 still comes before channel 2's note-on", join (b));
	m = buffer_insert (diff_ch);
	check (join (m) == "cc64.1 off2 on2", "MidiBuffer insert_event: sustain on channel 1 keeps its arrival order against channel 2", join (m));

	printf ("%d failed\n", fails);
	return fails;
}
