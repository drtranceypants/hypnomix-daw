// Does RubberBand's keyframe map (what LuaAPI::Rubberband::set_mapping feeds it) leave
// unmoved audio bit-identical? Mirrors LuaAPI::Rubberband::process (libs/ardour/lua_api.cc):
// study the whole input, setKeyFrameMap, process in 256-sample blocks, ratio 1.
//
//   setmapping_check IN.wav OUT.wav ENGINE DRAIN [in out]...
//     ENGINE: 0 = DefaultOptions (R2), 1 = PercussiveOptions (R2; what LuaAPI gives for percussive=false),
//             2 = DefaultOptions | OptionEngineFiner (R3)
//     DRAIN:  lua  = stop when available() returns 0 (LuaAPI::Rubberband::retrieve)
//             full = wait until available() returns -1
// Build: c++ -std=c++17 -O2 setmapping_check.cc -I/opt/homebrew/include -L/opt/homebrew/lib -lrubberband -lsndfile
#include <rubberband/RubberBandStretcher.h>
#include <sndfile.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>
using namespace RubberBand;
int main (int argc, char** argv)
{
	if (argc < 5) { fprintf (stderr, "usage: %s IN OUT ENGINE DRAIN [in out]...\n", argv[0]); return 2; }
	SF_INFO si = {};
	SNDFILE* f = sf_open (argv[1], SFM_READ, &si);
	if (!f) { fprintf (stderr, "cannot read %s\n", argv[1]); return 1; }
	std::vector<float> il (si.frames * si.channels);
	sf_readf_float (f, il.data (), si.frames);
	sf_close (f);
	const int  ch = si.channels;
	const long n  = si.frames;
	const int  o  = atoi (argv[3]);
	const bool full = !strcmp (argv[4], "full");
	RubberBandStretcher::Options opt = o == 0 ? RubberBandStretcher::DefaultOptions
	                                 : o == 1 ? RubberBandStretcher::PercussiveOptions
	                                          : (RubberBandStretcher::DefaultOptions | RubberBandStretcher::OptionEngineFiner);
	RubberBandStretcher rbs (si.samplerate, ch, opt, 1.0, 1.0);
	std::map<size_t, size_t> m;
	for (int i = 5; i + 1 < argc; i += 2) m[atol (argv[i])] = atol (argv[i + 1]);
	rbs.setTimeRatio (1.0);
	rbs.setPitchScale (1.0);
	rbs.setExpectedInputDuration (n);
	const long bs = 256;
	std::vector<std::vector<float>> buf (ch, std::vector<float> (bs));
	std::vector<float*> bp (ch);
	for (int c = 0; c < ch; ++c) bp[c] = buf[c].data ();
	for (long p = 0; p < n; p += bs) {
		long k = std::min (bs, n - p);
		for (int c = 0; c < ch; ++c) for (long i = 0; i < k; ++i) buf[c][i] = il[(p + i) * ch + c];
		rbs.study (bp.data (), k, p + k == n);
	}
	if (!m.empty ()) rbs.setKeyFrameMap (m);
	std::vector<float> out;
	auto drain = [&] () {
		int a;
		while ((a = rbs.available ()) > 0) {
			int k = std::min<long> (bs, a);
			rbs.retrieve (bp.data (), k);
			for (int i = 0; i < k; ++i) for (int c = 0; c < ch; ++c) out.push_back (buf[c][i]);
		}
	};
	for (long p = 0; p < n; p += bs) {
		long k = std::min (bs, n - p);
		for (int c = 0; c < ch; ++c) for (long i = 0; i < k; ++i) buf[c][i] = il[(p + i) * ch + c];
		rbs.process (bp.data (), k, p + k == n);
		drain ();
	}
	if (full) {
		for (;;) { int a = rbs.available (); if (a < 0) break; if (a == 0) { usleep (1000); continue; } drain (); }
	} else {
		drain ();
	}
	SF_INFO so = si;
	so.format = SF_FORMAT_WAV | SF_FORMAT_FLOAT;
	SNDFILE* g = sf_open (argv[2], SFM_WRITE, &so);
	sf_writef_float (g, out.data (), out.size () / ch);
	sf_close (g);
	printf ("in %ld out %ld\n", n, (long)out.size () / ch);
	return 0;
}
