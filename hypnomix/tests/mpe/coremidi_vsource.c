/* A virtual CoreMIDI source for the MPE input test (macOS only, no driver, nothing installed).
 *
 *   coremidi_vsource NAME EVENTS_FILE MODE
 *
 * Creates a CoreMIDI virtual source called NAME (visible to every app on this Mac while it runs), prints
 * "READY" and waits for one line on stdin: "GO" sends the events, anything else (or end of input) quits.
 * EVENTS_FILE has one event group per line: "<nanoseconds from the start> <hex bytes> [<hex bytes> ...]"
 * (every message on a line shares that time). The groups are sent in real time, as a controller would:
 * the program sleeps until each group's time, then sends it with that time as its CoreMIDI timestamp.
 *
 * MODE "packets": one MIDIPacket per message (all with the same timestamp) in one packet list.
 * MODE "packed":  all of a group's messages in one MIDIPacket (as a USB controller's driver often delivers them).
 *
 * Prints "SENT <groups> <messages>" when done, then waits for another line on stdin before it disposes of the
 * source (so the receiver can finish reading). Build: clang -O2 -o coremidi_vsource coremidi_vsource.c
 * -framework CoreMIDI -framework CoreFoundation
 */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreMIDI/CoreMIDI.h>
#include <mach/mach_time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_MSG 256

typedef struct {
	uint64_t ns;
	int      n;
	uint8_t  len[MAX_MSG];
	uint8_t  b[MAX_MSG][3];
} Group;

static uint64_t
ns_to_host (uint64_t ns, mach_timebase_info_data_t tb)
{
	return ns * tb.denom / tb.numer;
}

static int
read_line (char* buf, size_t n)
{
	if (!fgets (buf, (int)n, stdin)) {
		return 0;
	}
	return 1;
}

int
main (int argc, char** argv)
{
	if (argc != 4) {
		fprintf (stderr, "usage: %s NAME EVENTS_FILE packets|packed\n", argv[0]);
		return 2;
	}
	const int packed = strcmp (argv[3], "packed") == 0;
	if (!packed && strcmp (argv[3], "packets") != 0) {
		fprintf (stderr, "MODE must be packets or packed\n");
		return 2;
	}
	FILE* f = fopen (argv[2], "r");
	if (!f) {
		perror (argv[2]);
		return 2;
	}
	size_t cap = 1024, ng = 0;
	Group* g   = malloc (cap * sizeof (Group));
	char   line[4096];
	while (fgets (line, sizeof (line), f)) {
		char* p = line;
		char* end;
		unsigned long long ns = strtoull (p, &end, 10);
		if (end == p) {
			continue;
		}
		p = end;
		if (ng == cap) {
			cap *= 2;
			g = realloc (g, cap * sizeof (Group));
		}
		Group* gr = &g[ng];
		memset (gr, 0, sizeof (*gr));
		gr->ns = ns;
		/* messages: hex bytes separated by spaces; a status byte starts a new message */
		for (;;) {
			while (*p == ' ' || *p == '\t') {
				++p;
			}
			if (!*p || *p == '\n') {
				break;
			}
			unsigned v = (unsigned)strtoul (p, &end, 16);
			if (end == p) {
				break;
			}
			p = end;
			if (v & 0x80) {
				if (gr->n == MAX_MSG) {
					fprintf (stderr, "too many messages on one line\n");
					return 2;
				}
				gr->n++;
			}
			if (gr->n == 0 || gr->len[gr->n - 1] >= 3) {
				fprintf (stderr, "bad event line: %s", line);
				return 2;
			}
			gr->b[gr->n - 1][gr->len[gr->n - 1]++] = (uint8_t)v;
		}
		if (gr->n) {
			++ng;
		}
	}
	fclose (f);

	MIDIClientRef   client = 0;
	MIDIEndpointRef src    = 0;
	CFStringRef     name   = CFStringCreateWithCString (NULL, argv[1], kCFStringEncodingUTF8);
	OSStatus        err    = MIDIClientCreate (CFSTR ("HypnoMix MPE test"), NULL, NULL, &client);
	if (err) {
		fprintf (stderr, "MIDIClientCreate failed: %d\n", (int)err);
		return 1;
	}
	err = MIDISourceCreate (client, name, &src);
	if (err) {
		fprintf (stderr, "MIDISourceCreate failed: %d\n", (int)err);
		return 1;
	}
	printf ("READY\n");
	fflush (stdout);

	if (!read_line (line, sizeof (line)) || strncmp (line, "GO", 2) != 0) {
		MIDIEndpointDispose (src);
		MIDIClientDispose (client);
		return 0;
	}

	mach_timebase_info_data_t tb;
	mach_timebase_info (&tb);
	const uint64_t t0   = mach_absolute_time () + ns_to_host (200000000ull, tb); /* start 200 ms from now */
	size_t         msgs = 0;
	Byte           buf[16384];
	for (size_t i = 0; i < ng; ++i) {
		const uint64_t when = t0 + ns_to_host (g[i].ns, tb);
		mach_wait_until (when);
		MIDIPacketList* pl = (MIDIPacketList*)buf;
		MIDIPacket*     pk = MIDIPacketListInit (pl);
		if (packed) {
			Byte data[MAX_MSG * 3];
			int  k = 0;
			for (int m = 0; m < g[i].n; ++m) {
				memcpy (data + k, g[i].b[m], g[i].len[m]);
				k += g[i].len[m];
			}
			pk = MIDIPacketListAdd (pl, sizeof (buf), pk, when, k, data);
		} else {
			for (int m = 0; m < g[i].n && pk; ++m) {
				pk = MIDIPacketListAdd (pl, sizeof (buf), pk, when, g[i].len[m], g[i].b[m]);
			}
		}
		if (!pk) {
			fprintf (stderr, "packet list full at group %zu\n", i);
			return 1;
		}
		err = MIDIReceived (src, pl);
		if (err) {
			fprintf (stderr, "MIDIReceived failed: %d\n", (int)err);
			return 1;
		}
		msgs += g[i].n;
	}
	printf ("SENT %zu %zu\n", ng, msgs);
	fflush (stdout);
	read_line (line, sizeof (line));
	MIDIEndpointDispose (src);
	MIDIClientDispose (client);
	return 0;
}
