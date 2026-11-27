/* Set or print an audio device's nominal sample rate, as another program would:
 *   set_rate "DEVICE NAME"          print the rate
 *   set_rate "DEVICE NAME" 48000    set it
 * Used by rate_change_test.py. cc set_rate.c -framework CoreAudio -framework CoreFoundation -o set_rate */
#include <CoreAudio/CoreAudio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main (int argc, char** argv)
{
	if (argc < 2) { fprintf (stderr, "usage: set_rate NAME [RATE]\n"); return 2; }
	AudioObjectPropertyAddress a = { kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
	UInt32 size = 0;
	if (AudioObjectGetPropertyDataSize (kAudioObjectSystemObject, &a, 0, NULL, &size)) return 1;
	int n = size / sizeof (AudioDeviceID);
	AudioDeviceID* ids = malloc (size);
	if (AudioObjectGetPropertyData (kAudioObjectSystemObject, &a, 0, NULL, &size, ids)) return 1;
	for (int i = 0; i < n; ++i) {
		CFStringRef name = NULL; UInt32 s = sizeof (name);
		AudioObjectPropertyAddress na = { kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
		if (AudioObjectGetPropertyData (ids[i], &na, 0, NULL, &s, &name) || !name) continue;
		char buf[256] = ""; CFStringGetCString (name, buf, sizeof (buf), kCFStringEncodingUTF8); CFRelease (name);
		if (strcmp (buf, argv[1])) continue;
		AudioObjectPropertyAddress ra = { kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
		Float64 rate = 0; s = sizeof (rate);
		if (argc > 2) {
			rate = atof (argv[2]);
			if (AudioObjectSetPropertyData (ids[i], &ra, 0, NULL, sizeof (rate), &rate)) { fprintf (stderr, "cannot set the rate\n"); return 1; }
			usleep (100000);
		}
		s = sizeof (rate);
		if (AudioObjectGetPropertyData (ids[i], &ra, 0, NULL, &s, &rate)) return 1;
		printf ("%.0f\n", rate);
		return 0;
	}
	fprintf (stderr, "no device named %s\n", argv[1]);
	return 1;
}
