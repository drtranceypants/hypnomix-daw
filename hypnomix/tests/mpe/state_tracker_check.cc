// Checks that MidiStateTracker::resolve_diff and flush_non_notes write valid channel messages (MPE plan B4(d)).
// Built and run by state_tracker_check.sh against the built libraries.
#include <cstdio>
#include <vector>
#include "evoral/EventSink.h"
#include "evoral/midi_events.h"
#include "ardour/midi_buffer.h"
#include "ardour/midi_state_tracker.h"

struct Sink : public Evoral::EventSink<ARDOUR::samplepos_t> {
	std::vector<std::vector<uint8_t> > ev;
	uint32_t write (ARDOUR::samplepos_t, Evoral::EventType, uint32_t size, const uint8_t* buf) {
		ev.push_back (std::vector<uint8_t> (buf, buf + size));
		return size;
	}
};

static int fails = 0;
static void check (bool ok, const char* what) { printf ("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++fails; }

int main ()
{
	using namespace ARDOUR;
	/* resolve_diff: we (the receiver) have bend and pressure on channel 3; the new state has another bend
	 * on channel 3, none on channel 4 (where we have a bend) and pressure 0x55 on channel 3 */
	MidiStateTracker ours, other;
	const uint8_t b3[] = { MIDI_CMD_BENDER | 2, 0x00, 0x50 };
	const uint8_t b4[] = { MIDI_CMD_BENDER | 3, 0x10, 0x30 };
	const uint8_t p3[] = { MIDI_CMD_CHANNEL_PRESSURE | 2, 0x20 };
	ours.track (b3); ours.track (b4); ours.track (p3);
	const uint8_t ob3[] = { MIDI_CMD_BENDER | 2, 0x7f, 0x01 };     /* 0x00ff */
	const uint8_t op3[] = { MIDI_CMD_CHANNEL_PRESSURE | 2, 0x55 };
	other.track (ob3); other.track (op3);
	Sink s;
	ours.resolve_diff (other, s, 0, false);
	bool bend3 = false, bend4 = false, pres3 = false, bad = false;
	for (auto const& e : s.ev) {
		printf ("     ");
		for (auto b : e) printf (" %02x", b);
		printf ("\n");
		const uint8_t st = e[0] & 0xf0, ch = e[0] & 0x0f;
		if (e.size () != (size_t) Evoral::midi_event_size (e[0])) bad = true;
		for (size_t i = 1; i < e.size (); ++i) if (e[i] & 0x80) bad = true;
		if (st == MIDI_CMD_BENDER && ch == 2 && e.size () == 3 && e[1] == 0x7f && e[2] == 0x01) bend3 = true;
		if (st == MIDI_CMD_BENDER && ch == 3 && e.size () == 3 && e[1] == 0x00 && e[2] == 0x40) bend4 = true;
		if (st == MIDI_CMD_CHANNEL_PRESSURE && ch == 2 && e.size () == 2 && e[1] == 0x55) pres3 = true;
	}
	check (!bad, "resolve_diff: every message has its size and 7-bit data bytes");
	check (bend3, "resolve_diff: bend on channel 3 as a 3-byte message with the new value");
	check (bend4, "resolve_diff: channel 4 (no bend in the new state) back to centre");
	check (pres3, "resolve_diff: pressure on channel 3");
	check (s.ev.size () == 3, "resolve_diff: only the three differences (no stray controller from past the arrays)");

	/* flush_non_notes: pressure on channel 6 must carry its channel */
	MidiStateTracker t;
	const uint8_t p6[] = { MIDI_CMD_CHANNEL_PRESSURE | 5, 0x33 };
	t.track (p6);
	MidiBuffer mb (1024);
	t.flush_non_notes (mb, 0, true);
	bool p6ok = false;
	for (MidiBuffer::iterator i = mb.begin (); i != mb.end (); ++i) {
		const uint8_t* d = (*i).buffer ();
		printf ("      %02x %02x\n", d[0], d[1]);
		if (d[0] == (MIDI_CMD_CHANNEL_PRESSURE | 5) && d[1] == 0x33) p6ok = true;
	}
	check (p6ok, "flush_non_notes: channel pressure keeps its channel (D5 33)");
	return fails;
}
