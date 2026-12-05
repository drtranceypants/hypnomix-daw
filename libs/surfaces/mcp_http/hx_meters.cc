/*
 * Copyright (C) 2026 hypnomix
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
 */

/* Hypnomix: the meter stream.
 *
 *   ws://127.0.0.1:<port>/meters?token=<token>     (port and token: MCP meters_stream_info)
 *
 * The audio thread only copies: each route's PeakMeter feeds an ARDOUR::HxMeterTap (two lock-free
 * rings). One analysis thread here reads them every frame (20 Hz), runs the Hypnomix Probe's own
 * measuring core (ARDOUR::DSP::HypnomixMeter: K-weighting, peaks, RMS, true-peak estimate, L*R,
 * 8 bands) in 50 ms blocks, and builds one JSON frame; the WebSocket thread sends the newest
 * frame to every client. A slow client misses frames, never delays the others.
 */

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>
#include <time.h>
#include <unordered_map>
#include <vector>

#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>

#include <libwebsockets.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "pbd/error.h"

#include "ardour/export_status.h"
#include "ardour/hx_device_tap.h"
#include "ardour/hx_meter_tap.h"
#include "ardour/hypnomix_meter.h"
#include "ardour/meter.h"
#include "ardour/plugin.h"
#include "ardour/plugin_insert.h"
#include "ardour/processor.h"
#include "ardour/route.h"
#include "ardour/session.h"

#include "hx_meters.h"

using namespace ArdourSurface;

namespace
{

const double   kRateHz    = 20.0;  /* frames per second */
const double   kBlockSec  = 0.05;  /* analysis block: 50 ms */
const int      kHist      = 60;    /* blocks kept: 3 s (short-term) */
const int      kMomBlocks = 8;     /* 400 ms: momentary, correlation, bands */
const int      kRmsBlocks = 6;     /* 300 ms: RMS */
const int      kHBins     = 800;   /* integrated: 0.1 LU bins from -70 to +10 LUFS */
const size_t   kRing      = 1 << 17; /* per channel: 2.7 s at 48 kHz */
const char*    kBandNames[8] = { "Sub", "Low", "Low-mid", "Mid", "Upper-mid", "Presence", "Brilliance", "Air" };
const int      kBandEdges[7] = { 60, 120, 250, 500, 2000, 4000, 8000 };

const size_t   kMaxWatchedDevices = 8;
const size_t   kFftN              = 2048;
const int      kSpecBins          = 64;
const double   kDbFloor           = -120.0;

double
clamp_db (double v)
{
	if (!std::isfinite (v) || v < kDbFloor) {
		return kDbFloor;
	}
	return v;
}

/* Precomputed Hann window, FFT bit-reversal & twiddles, and 64 log-spaced center frequencies */
struct FftTables {
	float    hann[kFftN];
	uint16_t bitrev[kFftN];
	float    tw_re[kFftN / 2];
	float    tw_im[kFftN / 2];
	double   freqs[kSpecBins];
	double   f_lo[kSpecBins];
	double   f_hi[kSpecBins];

	FftTables ()
	{
		for (size_t i = 0; i < kFftN; ++i) {
			hann[i] = (float)(0.5 * (1.0 - cos (2.0 * M_PI * (double)i / (double)kFftN)));
		}
		for (size_t i = 0, j = 0; i < kFftN; ++i) {
			bitrev[i] = (uint16_t)j;
			size_t bit = kFftN >> 1;
			for (; j & bit; bit >>= 1) {
				j ^= bit;
			}
			j ^= bit;
		}
		for (size_t k = 0; k < kFftN / 2; ++k) {
			const double ang = -2.0 * M_PI * (double)k / (double)kFftN;
			tw_re[k]         = (float)cos (ang);
			tw_im[k]         = (float)sin (ang);
		}
		const double sixth_oct = pow (2.0, 1.0 / 12.0);
		for (int i = 0; i < kSpecBins; ++i) {
			freqs[i] = 20.0 * pow (1000.0, (double)i / 63.0);
			f_lo[i]  = freqs[i] / sixth_oct;
			f_hi[i]  = freqs[i] * sixth_oct;
		}
	}
};

FftTables const&
fft_tables ()
{
	static const FftTables t;
	return t;
}

/* In-place radix-2 Cooley-Tukey FFT using precomputed bit-reversal and twiddle tables */
void
fft_radix2 (float* re, float* im, FftTables const& tbl)
{
	for (size_t i = 0; i < kFftN; ++i) {
		const size_t j = tbl.bitrev[i];
		if (i < j) {
			std::swap (re[i], re[j]);
			std::swap (im[i], im[j]);
		}
	}
	for (size_t len = 2; len <= kFftN; len <<= 1) {
		const size_t half = len >> 1;
		const size_t step = kFftN / len;
		for (size_t i = 0; i < kFftN; i += len) {
			size_t tw = 0;
			for (size_t j = 0; j < half; ++j, tw += step) {
				const size_t u  = i + j;
				const size_t v  = u + half;
				const float  wr = tbl.tw_re[tw];
				const float  wi = tbl.tw_im[tw];
				const float  vr = re[v] * wr - im[v] * wi;
				const float  vi = re[v] * wi + im[v] * wr;
				re[v] = re[u] - vr;
				im[v] = im[u] - vi;
				re[u] += vr;
				im[u] += vi;
			}
		}
	}
}

void
compute_spectrum_64 (float const* ring, size_t ring_pos, double sr, double out_db[kSpecBins])
{
	FftTables const& tbl = fft_tables ();
	float            re[kFftN];
	float            im[kFftN];
	for (size_t i = 0; i < kFftN; ++i) {
		const size_t idx = (ring_pos + i) & (kFftN - 1);
		re[i]            = ring[idx] * tbl.hann[i];
		im[i]            = 0.f;
	}
	fft_radix2 (re, im, tbl);

	const size_t half = kFftN / 2;
	double       pwr[half + 1];
	for (size_t k = 0; k <= half; ++k) {
		const double scale = (k == 0 || k == half) ? (2.0 / (double)kFftN) : (4.0 / (double)kFftN);
		pwr[k]             = ((double)re[k] * re[k] + (double)im[k] * im[k]) * (scale * scale);
	}

	const double bin_hz = sr / (double)kFftN;
	for (int i = 0; i < kSpecBins; ++i) {
		int k_lo = (int)ceil (tbl.f_lo[i] / bin_hz);
		int k_hi = (int)floor (tbl.f_hi[i] / bin_hz);
		if (k_lo < 1) {
			k_lo = 1;
		}
		if (k_hi > (int)half) {
			k_hi = (int)half;
		}
		double p = 0.0;
		if (k_lo <= k_hi) {
			for (int k = k_lo; k <= k_hi; ++k) {
				p += pwr[k];
			}
			p /= (double)(k_hi - k_lo + 1);
		} else {
			const double fk = tbl.freqs[i] / bin_hz;
			const int    k0 = std::max (1, std::min ((int)half - 1, (int)floor (fk)));
			const double frac = std::max (0.0, std::min (1.0, fk - k0));
			p = pwr[k0] * (1.0 - frac) + pwr[k0 + 1] * frac;
		}
		out_db[i] = p > 1e-12 ? clamp_db (10.0 * log10 (p)) : kDbFloor;
	}
}

struct DynBlock {
	double in_rms   = kDbFloor;
	double in_peak  = kDbFloor;
	double out_rms  = kDbFloor;
	double out_peak = kDbFloor;
	double gr       = 0.0;
};

struct WatchedDevice {
	std::string                           key; /* "<route_id>/<device_index>" */
	std::string                           route_id;
	int                                   device_index = 0;
	ARDOUR::PluginInsert const*           insert_ptr   = nullptr;
	std::weak_ptr<ARDOUR::PluginInsert>   insert;
	std::shared_ptr<ARDOUR::HxDeviceTap>  tap;
	bool                                  want_spectrum = false;
	bool                                  want_dynamics = false;

	/* gain-reduction output port if the plug-in has one */
	bool                                  has_gr_port   = false;
	uint32_t                              gr_control_id = 0;

	/* spectrum rolling buffers (power-of-2 size kFftN) */
	float                                 pre_ring[kFftN];
	float                                 post_ring[kFftN];
	size_t                                pre_pos  = 0;
	size_t                                post_pos = 0;
	double                                pre_db[kSpecBins];
	double                                post_db[kSpecBins];

	/* dynamics 50 ms block accumulator */
	uint32_t                              dyn_fill   = 0;
	double                                dyn_in_sq  = 0.0;
	double                                dyn_in_pk  = 0.0;
	double                                dyn_out_sq = 0.0;
	double                                dyn_out_pk = 0.0;
	std::vector<DynBlock>                 pending_blocks;

	WatchedDevice ()
	{
		std::fill (pre_ring, pre_ring + kFftN, 0.f);
		std::fill (post_ring, post_ring + kFftN, 0.f);
		std::fill (pre_db, pre_db + kSpecBins, kDbFloor);
		std::fill (post_db, post_db + kSpecBins, kDbFloor);
	}
};

std::string
jesc (const std::string& s)
{
	std::string o;
	o.reserve (s.size () + 8);
	for (unsigned char c : s) {
		if (c == '"' || c == '\\') {
			o += '\\';
			o += (char)c;
		} else if (c < 0x20) {
			char b[8];
			snprintf (b, sizeof (b), "\\u%04x", c);
			o += b;
		} else {
			o += (char)c;
		}
	}
	return o;
}

/* a number for JSON: two decimals, or null for silence / not a number */
void
num (std::ostringstream& o, double v, double floor = -200)
{
	if (!std::isfinite (v) || v <= floor) {
		o << "null";
		return;
	}
	char b[32];
	snprintf (b, sizeof (b), "%.2f", v);
	o << b;
}

double
db_ms (double ms) /* mean square -> dB */
{
	return ms > 1e-20 ? 10.0 * log10 (ms) : -INFINITY;
}

double
db_amp (double a)
{
	return a > 1e-10 ? 20.0 * log10 (a) : -INFINITY;
}

double
lufs_of (double ksum)
{
	return ksum > 1e-20 ? -0.691 + 10.0 * log10 (ksum) : -INFINITY;
}

double
thread_cpu_seconds ()
{
#ifdef _WIN32
	FILETIME creation_time, exit_time, kernel_time, user_time;
	if (!GetThreadTimes (GetCurrentThread (), &creation_time, &exit_time, &kernel_time, &user_time)) {
		return 0;
	}
	ULARGE_INTEGER kt, ut;
	kt.LowPart  = kernel_time.dwLowDateTime;
	kt.HighPart = kernel_time.dwHighDateTime;
	ut.LowPart  = user_time.dwLowDateTime;
	ut.HighPart = user_time.dwHighDateTime;
	/* FILETIME counts 100 ns intervals; convert to seconds. */
	const uint64_t total_ns = (kt.QuadPart + ut.QuadPart) * 100ULL;
	return static_cast<double> (total_ns) * 1e-9;
#else
	struct timespec ts;
	if (clock_gettime (CLOCK_THREAD_CPUTIME_ID, &ts) != 0) {
		return 0;
	}
	return ts.tv_sec + ts.tv_nsec * 1e-9;
#endif
}

struct Block {
	double ksum = 0;           /* kL^2 + kR^2 */
	double pk[2] = { 0, 0 };   /* sample peak */
	double ms[2] = { 0, 0 };   /* mean square */
	double lr    = 0;          /* mean of L*R */
	double tp    = 0;          /* estimated true peak */
	double band[8] = { 0 };    /* mean square of the mid's bands */
};

struct Output {
	uint32_t    index;      /* the parameter's index, as plugin_get_description gives it */
	uint32_t    control_id;
	std::string label;
	float       lower, upper;
};

struct Device {
	int                                       plugin_index;
	std::string                               name;
	std::weak_ptr<ARDOUR::PluginInsert>       insert;
	std::vector<Output>                       outputs;
	std::vector<float>                        last;      /* the values last sent */
	int                                       since = 1 << 20; /* frames since last sent */
};

struct Probe {
	std::weak_ptr<ARDOUR::Route>          route;
	std::shared_ptr<ARDOUR::PeakMeter>    meter;
	std::shared_ptr<ARDOUR::HxMeterTap>   tap;
	std::unique_ptr<ARDOUR::DSP::HypnomixMeter> hm;
	std::string                           id, name, meter_point;
	bool                                  master = false;
	uint32_t                              order  = 0;
	uint32_t                              fill   = 0;
	Block                                 hist[kHist];
	int                                   nhist = 0, head = 0;
	int                                   new_blocks = 0;  /* finished since the last frame */
	double                                frame_pk[2] = { 0, 0 }, frame_tp = 0;
	double                                max_tp = 0;
	uint32_t                              histo[kHBins];
	uint64_t                              histo_n = 0;
	int                                   gate_phase = 0;
	uint64_t                              seen_written = 0;
	std::vector<Device>                   devices;

	Probe () { std::fill (histo, histo + kHBins, 0); }

	Block const& back (int k) const { return hist[(head - 1 - k + kHist * 4) % kHist]; } /* k = 0: newest */

	void reset_since_start ()
	{
		std::fill (histo, histo + kHBins, 0);
		histo_n = 0;
		max_tp  = 0;
	}

	void push (Block const& b)
	{
		hist[head] = b;
		head       = (head + 1) % kHist;
		nhist      = std::min (nhist + 1, kHist);
		++new_blocks;
		frame_pk[0] = std::max (frame_pk[0], b.pk[0]);
		frame_pk[1] = std::max (frame_pk[1], b.pk[1]);
		frame_tp    = std::max (frame_tp, b.tp);
		max_tp      = std::max (max_tp, b.tp);
		/* integrated (BS.1770 gating): a 400 ms block every 100 ms */
		if (++gate_phase >= 2 && nhist >= kMomBlocks) {
			gate_phase = 0;
			const double l = lufs_of (mean_ksum (kMomBlocks));
			if (l > -70.0) {
				const int bin = std::min (kHBins - 1, (int)((l + 70.0) * 10.0));
				++histo[bin];
				++histo_n;
			}
		}
	}

	double mean_ksum (int n) const
	{
		n = std::min (n, nhist);
		if (n <= 0) {
			return 0;
		}
		double s = 0;
		for (int k = 0; k < n; ++k) {
			s += back (k).ksum;
		}
		return s / n;
	}

	double integrated () const
	{
		if (histo_n == 0) {
			return -INFINITY;
		}
		double e = 0;
		for (int b = 0; b < kHBins; ++b) {
			if (histo[b]) {
				e += histo[b] * pow (10.0, (-70.0 + (b + 0.5) / 10.0 + 0.691) / 10.0);
			}
		}
		const double rel = lufs_of (e / histo_n) - 10.0;
		double       e2  = 0;
		uint64_t     n2  = 0;
		for (int b = 0; b < kHBins; ++b) {
			const double lb = -70.0 + (b + 0.5) / 10.0;
			if (histo[b] && lb >= rel) {
				e2 += histo[b] * pow (10.0, (lb + 0.691) / 10.0);
				n2 += histo[b];
			}
		}
		return n2 ? lufs_of (e2 / n2) : -INFINITY;
	}
};

class HxMeterServer
{
public:
	HxMeterServer (ARDOUR::Session& s)
		: _session (s)
	{
		memset (_protocols, 0, sizeof (_protocols));
		memset (&_info, 0, sizeof (_info));
		std::random_device rd;
		char               b[3];
		for (int i = 0; i < 16; ++i) {
			snprintf (b, sizeof (b), "%02x", (unsigned)(rd () & 0xff));
			_token += b;
		}
	}

	~HxMeterServer () { stop (); }

	int  start ();
	void stop ();

	HxMetersInfo        info ();
	HxDeviceWatchResult watch_device (std::string const& route_id, int device_index,
	                                  std::shared_ptr<ARDOUR::PluginInsert> insert,
	                                  bool want_spectrum, bool want_dynamics);
	HxDeviceWatchResult unwatch_device (std::string const& route_id, int device_index);

private:
	struct Client {
		uint64_t last_seq    = 0;
		int      every       = 1;
		bool     need_hello  = true;
		uint64_t layout_sent = 0;
	};

	ARDOUR::Session&                 _session;
	std::string                      _token;
	int                              _port = 0;
	struct lws_context*              _context = 0;
	struct lws_protocols             _protocols[2];
	struct lws_context_creation_info _info;
	std::thread                      _service_thread, _analysis_thread;
	std::atomic<bool>                _running { false };
	std::mutex                       _sleep_m;
	std::condition_variable          _sleep_cv;

	/* shared between the threads */
	std::mutex                           _frame_m;
	std::shared_ptr<const std::string>   _frame, _layout;
	uint64_t                             _seq = 0, _layout_seq = 0;
	std::atomic<size_t>                  _n_clients { 0 };
	std::atomic<bool>                    _reset_req { false };
	std::atomic<uint64_t>                _frames { 0 };
	std::atomic<uint64_t>                _dropped { 0 };
	std::atomic<size_t>                  _n_taps { 0 };
	std::atomic<double>                  _cpu_percent { 0 };
	std::atomic<double>                  _tick_ms { 0 };

	/* the service thread's own */
	std::unordered_map<struct lws*, Client> _clients;

	/* the analysis thread's own */
	std::vector<std::unique_ptr<Probe>> _probes;
	std::vector<float>                  _bl, _br;
	bool                                _was_rolling = false;

	/* watched device taps (shared between MCP thread and analysis thread) */
	std::mutex                                 _watch_m;
	std::vector<std::unique_ptr<WatchedDevice>> _watched;
	std::vector<float>                         _din, _dout;

	void service ();
	void analysis ();
	bool reconcile ();
	void refresh_devices (Probe&);
	void measure ();
	void measure_devices (double sr, uint32_t block_len);
	std::string build_frame (uint64_t seq, bool devices_due);
	std::string build_layout ();
	std::string hello () const;

	int callback (struct lws*, enum lws_callback_reasons, void*, void*, size_t);
	bool accept (struct lws*);
	int  send_text (struct lws*, std::string const&);

	static int lws_cb (struct lws* wsi, enum lws_callback_reasons r, void* user, void* in, size_t len)
	{
		struct lws_context* ctx = lws_get_context (wsi);
		HxMeterServer*      self = ctx ? static_cast<HxMeterServer*> (lws_context_user (ctx)) : 0;
		if (!self) {
			return 0;
		}
		try {
			return self->callback (wsi, r, user, in, len);
		} catch (...) {
			return -1;
		}
	}
};

int
HxMeterServer::start ()
{
	if (_context) {
		return 0;
	}
	_protocols[0].name                  = "hypnomix-meters";
	_protocols[0].callback              = HxMeterServer::lws_cb;
	_protocols[0].per_session_data_size = 0;
	_protocols[0].rx_buffer_size        = 4096;

	int port = 0; /* any free port; HYPNOMIX_METERS_PORT picks one */
	if (const char* p = getenv ("HYPNOMIX_METERS_PORT")) {
		port = std::max (0, std::min (65535, atoi (p)));
	}
	_info.port      = port;
	_info.iface     = "127.0.0.1"; /* loopback only */
	_info.protocols = _protocols;
	_info.gid       = -1;
	_info.uid       = -1;
	_info.user      = this;

	_context = lws_create_context (&_info);
	if (!_context) {
		PBD::error << "MCPHttp: the meter stream could not listen (port " << port << ")" << endmsg;
		return -1;
	}
	struct lws_vhost* vh = lws_get_vhost_by_name (_context, "default");
	_port                = vh ? lws_get_vhost_listen_port (vh) : port;

	_running         = true;
	_service_thread  = std::thread (&HxMeterServer::service, this);
	_analysis_thread = std::thread (&HxMeterServer::analysis, this);
	return 0;
}

void
HxMeterServer::stop ()
{
	if (!_context) {
		return;
	}
	_running = false;
	_sleep_cv.notify_all ();
	if (_analysis_thread.joinable ()) {
		_analysis_thread.join ();
	}
	lws_cancel_service (_context);
	if (_service_thread.joinable ()) {
		_service_thread.join ();
	}
	for (auto& p : _probes) {
		ARDOUR::HxMeterTap::detach (p->meter.get ());
	}
	_probes.clear ();
	{
		std::lock_guard<std::mutex> lk (_watch_m);
		ARDOUR::HxDeviceTap::detach_all ();
		_watched.clear ();
	}
	lws_context_destroy (_context);
	_context = 0;
	_clients.clear ();
}

HxMetersInfo
HxMeterServer::info ()
{
	HxMetersInfo i;
	i.running     = _context != 0 && _running;
	i.port        = _port;
	i.token       = _token;
	i.rate_hz     = kRateHz;
	i.block_ms    = kBlockSec * 1000.0;
	i.frames      = _frames.load ();
	i.clients     = _n_clients.load ();
	i.taps        = _n_taps.load ();
	i.dropped     = _dropped.load ();
	i.cpu_percent = _cpu_percent.load ();
	i.tick_ms_avg = _tick_ms.load ();
	return i;
}

void
HxMeterServer::service ()
{
	while (_running) {
		lws_service (_context, 50);
	}
}

/* ---- the analysis thread ---------------------------------------------- */

bool
HxMeterServer::reconcile ()
{
	bool changed = false;
	std::shared_ptr<ARDOUR::RouteList const> rl = _session.get_routes ();

	std::vector<std::shared_ptr<ARDOUR::Route>> want;
	for (auto const& r : *rl) {
		if (r->is_monitor () || r->is_auditioner () || r->is_surround_master ()) {
			continue;
		}
		if (r->peak_meter ()) {
			want.push_back (r);
		}
	}

	/* gone (removed, or its meter replaced) */
	for (auto it = _probes.begin (); it != _probes.end ();) {
		std::shared_ptr<ARDOUR::Route> r = (*it)->route.lock ();
		bool keep = r && r->peak_meter () == (*it)->meter
		            && std::find (want.begin (), want.end (), r) != want.end ();
		if (!keep) {
			ARDOUR::HxMeterTap::detach ((*it)->meter.get ());
			it      = _probes.erase (it);
			changed = true;
		} else {
			++it;
		}
	}

	const double sr = std::max (8000.0, (double)_session.nominal_sample_rate ());
	for (auto const& r : want) {
		Probe* have = 0;
		for (auto& p : _probes) {
			if (p->route.lock () == r) {
				have = p.get ();
			}
		}
		if (!have) {
			std::unique_ptr<Probe> p (new Probe);
			p->route  = r;
			p->meter  = r->peak_meter ();
			p->tap.reset (new ARDOUR::HxMeterTap (kRing));
			p->hm.reset (new ARDOUR::DSP::HypnomixMeter (sr));
			p->master = r->is_master ();
			if (!ARDOUR::HxMeterTap::attach (p->meter.get (), p->tap)) {
				continue; /* the table is full: this route is not measured */
			}
			have = p.get ();
			_probes.push_back (std::move (p));
			changed = true;
		}
		const std::string nm = r->name ();
		const std::string mp = [&] () -> std::string {
			switch (r->meter_point ()) {
				case ARDOUR::MeterInput: return "input";
				case ARDOUR::MeterPreFader: return "pre_fader";
				case ARDOUR::MeterPostFader: return "post_fader";
				case ARDOUR::MeterOutput: return "output";
				case ARDOUR::MeterCustom: return "custom";
			}
			return "unknown";
		}();
		const uint32_t ord = r->presentation_info ().order ();
		if (have->id.empty ()) {
			have->id = r->id ().to_s ();
		}
		if (nm != have->name || mp != have->meter_point || ord != have->order) {
			have->name        = nm;
			have->meter_point = mp;
			have->order       = ord;
			changed           = true;
		}
		const size_t before = have->devices.size ();
		std::string  sig_before;
		for (auto const& d : have->devices) {
			sig_before += d.name + "#" + std::to_string (d.plugin_index) + "#" + std::to_string (d.outputs.size ()) + ";";
		}
		refresh_devices (*have);
		std::string sig_after;
		for (auto const& d : have->devices) {
			sig_after += d.name + "#" + std::to_string (d.plugin_index) + "#" + std::to_string (d.outputs.size ()) + ";";
		}
		if (before != have->devices.size () || sig_before != sig_after) {
			changed = true;
		}
	}

	std::stable_sort (_probes.begin (), _probes.end (), [] (std::unique_ptr<Probe> const& a, std::unique_ptr<Probe> const& b) {
		if (a->master != b->master) {
			return b->master; /* master last */
		}
		return a->order < b->order;
	});
	_n_taps = _probes.size ();
	return changed;
}

/* the Hypnomix devices on a route (Hypnomix Probe, Hypnomix Main, ...) and their reading outputs */
void
HxMeterServer::refresh_devices (Probe& p)
{
	std::shared_ptr<ARDOUR::Route> r = p.route.lock ();
	if (!r) {
		p.devices.clear ();
		return;
	}
	std::vector<Device> now;
	for (int i = 0; i < 64; ++i) {
		std::shared_ptr<ARDOUR::Processor> proc = r->nth_plugin (i);
		if (!proc) {
			break;
		}
		std::shared_ptr<ARDOUR::PluginInsert> pi = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (proc);
		if (!pi || proc->name ().compare (0, 9, "Hypnomix ") != 0) {
			continue;
		}
		std::shared_ptr<ARDOUR::Plugin> pl = pi->plugin ();
		if (!pl) {
			continue;
		}
		/* the same device as before: keep its outputs and last values */
		bool kept = false;
		for (auto& d : p.devices) {
			if (d.insert.lock () == pi) {
				d.plugin_index = i;
				d.name         = proc->name ();
				now.push_back (d);
				kept = true;
				break;
			}
		}
		if (kept) {
			continue;
		}
		Device d;
		d.plugin_index = i;
		d.name         = proc->name ();
		d.insert       = pi;
		bool ok        = false;
		for (uint32_t ppi = 0; ppi < pl->parameter_count (); ++ppi) {
			const uint32_t cid = pl->nth_parameter (ppi, ok);
			if (!ok || !pl->parameter_is_output (cid) || !pl->parameter_is_control (cid)) {
				continue;
			}
			ARDOUR::ParameterDescriptor pd;
			if (pl->get_parameter_descriptor (cid, pd) != 0) {
				continue;
			}
			std::string lo = pd.label;
			std::transform (lo.begin (), lo.end (), lo.begin (), ::tolower);
			if (lo.compare (0, 3, "raw") == 0) {
				continue; /* the Probe's raw sums are for the scan (plugin_get_description has them) */
			}
			d.outputs.push_back (Output { ppi, cid, pd.label, pd.lower, pd.upper });
		}
		if (!d.outputs.empty ()) {
			now.push_back (d);
		}
	}
	p.devices.swap (now);
}

void
HxMeterServer::measure ()
{
	const double   sr        = std::max (8000.0, (double)_session.nominal_sample_rate ());
	const uint32_t block_len = (uint32_t)std::max (64.0, std::round (sr * kBlockSec));

	if (_bl.size () < 8192) {
		_bl.resize (8192);
		_br.resize (8192);
	}

	/* how much audio the engine ran this frame: a route whose meter did not run (inactive) hears silence */
	size_t ref = 0;
	for (auto& p : _probes) {
		ref = std::max (ref, p->tap->read_space ());
	}

	uint64_t dropped = 0;
	for (auto& p : _probes) {
		p->new_blocks  = 0;
		size_t avail   = p->tap->read_space ();
		bool   silence = false;
		if (avail == 0 && ref > 0) {
			avail   = ref;
			silence = true;
		}
		while (avail > 0) {
			size_t n = std::min (avail, _bl.size ());
			if (silence) {
				std::fill (_bl.begin (), _bl.begin () + n, 0.f);
				std::fill (_br.begin (), _br.begin () + n, 0.f);
			} else {
				n = p->tap->read (_bl.data (), _br.data (), n);
				if (n == 0) {
					break;
				}
			}
			avail -= n;
			size_t off = 0;
			while (off < n) {
				const uint32_t take = (uint32_t)std::min<size_t> (n - off, block_len - p->fill);
				p->hm->process (_bl.data () + off, _br.data () + off, take);
				p->fill += take;
				off += take;
				if (p->fill >= block_len) {
					p->hm->finish ();
					Block b;
					const double kl = p->hm->read (0), kr = p->hm->read (1);
					b.ksum  = kl * kl + kr * kr;
					b.pk[0] = p->hm->read (2);
					b.pk[1] = p->hm->read (3);
					b.ms[0] = (double)p->hm->read (4) * p->hm->read (4);
					b.ms[1] = (double)p->hm->read (5) * p->hm->read (5);
					b.lr    = p->hm->read (8);
					for (int k = 0; k < 8; ++k) {
						const double v = p->hm->read (12 + k);
						b.band[k]      = v * v;
					}
					b.tp = p->hm->read (20);
					p->push (b);
					p->fill = 0;
				}
			}
		}
		dropped += p->tap->dropped ();
	}
	_dropped = dropped;
	measure_devices (sr, block_len);
}

static bool
find_gr_output_port (std::shared_ptr<ARDOUR::Plugin> const& pl, uint32_t& out_cid)
{
	if (!pl) {
		return false;
	}
	bool ok = false;
	for (uint32_t ppi = 0; ppi < pl->parameter_count (); ++ppi) {
		const uint32_t cid = pl->nth_parameter (ppi, ok);
		if (!ok || !pl->parameter_is_output (cid) || !pl->parameter_is_control (cid)) {
			continue;
		}
		ARDOUR::ParameterDescriptor pd;
		if (pl->get_parameter_descriptor (cid, pd) != 0) {
			continue;
		}
		std::string lo = pd.label;
		std::transform (lo.begin (), lo.end (), lo.begin (), ::tolower);
		if (lo.find ("gain reduction") != std::string::npos || lo == "gr" || lo == "gain_reduction") {
			out_cid = cid;
			return true;
		}
	}
	return false;
}

HxDeviceWatchResult
HxMeterServer::watch_device (std::string const& route_id, int device_index,
                             std::shared_ptr<ARDOUR::PluginInsert> insert,
                             bool want_spectrum, bool want_dynamics)
{
	HxDeviceWatchResult res;
	if (!insert) {
		res.error = "Device not found";
		return res;
	}
	const std::string key = route_id + "/" + std::to_string (device_index);
	std::lock_guard<std::mutex> lk (_watch_m);

	/* Prune any expired inserts first so they don't count against the cap */
	for (auto it = _watched.begin (); it != _watched.end ();) {
		if ((*it)->insert.expired ()) {
			ARDOUR::HxDeviceTap::detach ((*it)->insert_ptr);
			it = _watched.erase (it);
		} else {
			++it;
		}
	}

	for (auto& w : _watched) {
		if (w->key == key) {
			w->want_spectrum = want_spectrum;
			w->want_dynamics = want_dynamics;
			if (w->insert_ptr != insert.get ()) {
				ARDOUR::HxDeviceTap::detach (w->insert_ptr);
				w->insert_ptr = insert.get ();
				w->insert     = insert;
				w->tap.reset (new ARDOUR::HxDeviceTap (kRing));
				ARDOUR::HxDeviceTap::attach (w->insert_ptr, w->tap);
				w->has_gr_port = find_gr_output_port (insert->plugin (), w->gr_control_id);
			}
			res.ok       = true;
			res.watching = _watched.size ();
			return res;
		}
	}

	if (_watched.size () >= kMaxWatchedDevices) {
		res.ok       = false;
		res.watching = _watched.size ();
		res.error    = "Maximum of 8 watched devices reached";
		return res;
	}

	std::unique_ptr<WatchedDevice> w (new WatchedDevice);
	w->key           = key;
	w->route_id      = route_id;
	w->device_index  = device_index;
	w->insert_ptr    = insert.get ();
	w->insert        = insert;
	w->want_spectrum = want_spectrum;
	w->want_dynamics = want_dynamics;
	w->tap.reset (new ARDOUR::HxDeviceTap (kRing));
	w->has_gr_port = find_gr_output_port (insert->plugin (), w->gr_control_id);

	if (!ARDOUR::HxDeviceTap::attach (w->insert_ptr, w->tap)) {
		res.ok       = false;
		res.watching = _watched.size ();
		res.error    = "Could not attach device tap";
		return res;
	}
	_watched.push_back (std::move (w));
	res.ok       = true;
	res.watching = _watched.size ();
	return res;
}

HxDeviceWatchResult
HxMeterServer::unwatch_device (std::string const& route_id, int device_index)
{
	HxDeviceWatchResult res;
	const std::string key = route_id + "/" + std::to_string (device_index);
	std::lock_guard<std::mutex> lk (_watch_m);
	for (auto it = _watched.begin (); it != _watched.end (); ++it) {
		if ((*it)->key == key) {
			ARDOUR::HxDeviceTap::detach ((*it)->insert_ptr);
			_watched.erase (it);
			break;
		}
	}
	res.ok       = true;
	res.watching = _watched.size ();
	return res;
}

void
HxMeterServer::measure_devices (double sr, uint32_t block_len)
{
	std::lock_guard<std::mutex> lk (_watch_m);
	if (_watched.empty ()) {
		return;
	}
	if (_din.size () < 8192) {
		_din.resize (8192);
		_dout.resize (8192);
	}

	for (auto it = _watched.begin (); it != _watched.end ();) {
		WatchedDevice& w = **it;
		std::shared_ptr<ARDOUR::PluginInsert> pi = w.insert.lock ();
		if (!pi) {
			ARDOUR::HxDeviceTap::detach (w.insert_ptr);
			it = _watched.erase (it);
			continue;
		}
		std::shared_ptr<ARDOUR::Plugin> pl = pi->plugin ();

		size_t n_in  = w.tap->read_space_in ();
		size_t n_out = w.tap->read_space_out ();
		size_t avail = std::min (n_in, n_out);

		while (avail > 0) {
			size_t take = std::min (avail, _din.size ());
			size_t r1   = w.tap->read_in (_din.data (), take);
			size_t r2   = w.tap->read_out (_dout.data (), r1);
			size_t n    = std::min (r1, r2);
			if (n == 0) {
				break;
			}
			avail -= n;

			for (size_t i = 0; i < n; ++i) {
				const float s_in  = _din[i];
				const float s_out = _dout[i];

				if (w.want_spectrum) {
					w.pre_ring[w.pre_pos]   = s_in;
					w.post_ring[w.post_pos] = s_out;
					w.pre_pos               = (w.pre_pos + 1) & (kFftN - 1);
					w.post_pos              = (w.post_pos + 1) & (kFftN - 1);
				}

				if (w.want_dynamics) {
					const double ai = fabs ((double)s_in);
					const double ao = fabs ((double)s_out);
					w.dyn_in_sq  += (double)s_in * (double)s_in;
					w.dyn_out_sq += (double)s_out * (double)s_out;
					if (ai > w.dyn_in_pk) {
						w.dyn_in_pk = ai;
					}
					if (ao > w.dyn_out_pk) {
						w.dyn_out_pk = ao;
					}
					if (++w.dyn_fill >= block_len) {
						DynBlock blk;
						blk.in_rms   = clamp_db (db_ms (w.dyn_in_sq / (double)block_len));
						blk.in_peak  = clamp_db (db_amp (w.dyn_in_pk));
						blk.out_rms  = clamp_db (db_ms (w.dyn_out_sq / (double)block_len));
						blk.out_peak = clamp_db (db_amp (w.dyn_out_pk));
						if (w.has_gr_port && pl) {
							float v = pl->get_parameter (w.gr_control_id);
							blk.gr  = std::isfinite (v) ? (double)v : 0.0;
						} else {
							blk.gr = blk.out_rms - blk.in_rms;
						}
						if (w.pending_blocks.size () >= 8) {
							w.pending_blocks.erase (w.pending_blocks.begin ());
						}
						w.pending_blocks.push_back (blk);
						w.dyn_fill       = 0;
						w.dyn_in_sq      = 0.0;
						w.dyn_in_pk      = 0.0;
						w.dyn_out_sq     = 0.0;
						w.dyn_out_pk     = 0.0;
					}
				}
			}
		}

		if (w.want_spectrum) {
			compute_spectrum_64 (w.pre_ring, w.pre_pos, sr, w.pre_db);
			compute_spectrum_64 (w.post_ring, w.post_pos, sr, w.post_db);
		}
		++it;
	}
}

std::string
HxMeterServer::build_frame (uint64_t seq, bool devices_due)
{
	std::ostringstream o;
	const auto         now_ms = std::chrono::duration_cast<std::chrono::milliseconds> (std::chrono::system_clock::now ().time_since_epoch ()).count ();
	bool               exporting = false;
	{
		std::shared_ptr<ARDOUR::ExportStatus> st = _session.get_export_status ();
		exporting                                = st && st->running ();
	}
	o << "{\"type\":\"meters\",\"seq\":" << seq << ",\"timeMs\":" << now_ms
	  << ",\"sample\":" << _session.transport_sample ()
	  << ",\"rolling\":" << (_session.transport_rolling () ? "true" : "false")
	  << ",\"speed\":";
	num (o, _session.transport_speed (), -1e9);
	o << ",\"exporting\":" << (exporting ? "true" : "false")
	  << ",\"sampleRate\":" << _session.nominal_sample_rate ();

	auto route_json = [&] (Probe& p) {
		o << "{\"id\":\"" << jesc (p.id) << "\",\"name\":\"" << jesc (p.name) << "\",\"channels\":" << std::max<uint32_t> (1, p.tap->channels ());
		if (p.nhist == 0) {
			o << ",\"peakDb\":[null,null],\"rmsDb\":[null,null],\"momentaryLufs\":null,\"shortTermLufs\":null,\"integratedLufs\":null,"
			     "\"truePeakDb\":null,\"maxTruePeakDb\":null,\"correlation\":null,\"bandsDb\":null}";
			return;
		}
		/* peaks since the last frame (or the newest block when no new one finished) */
		double pk0 = p.frame_pk[0], pk1 = p.frame_pk[1], tp = p.frame_tp;
		if (p.new_blocks == 0) {
			pk0 = p.back (0).pk[0];
			pk1 = p.back (0).pk[1];
			tp  = p.back (0).tp;
		}
		p.frame_pk[0] = p.frame_pk[1] = p.frame_tp = 0;
		const int nr = std::min (kRmsBlocks, p.nhist);
		const int nm = std::min (kMomBlocks, p.nhist);
		double    ms0 = 0, ms1 = 0, lr = 0, a0 = 0, a1 = 0, band[8] = { 0 };
		for (int k = 0; k < nr; ++k) {
			ms0 += p.back (k).ms[0];
			ms1 += p.back (k).ms[1];
		}
		for (int k = 0; k < nm; ++k) {
			Block const& b = p.back (k);
			lr += b.lr;
			a0 += b.ms[0];
			a1 += b.ms[1];
			for (int j = 0; j < 8; ++j) {
				band[j] += b.band[j];
			}
		}
		o << ",\"peakDb\":[";
		num (o, db_amp (pk0));
		o << ",";
		num (o, db_amp (pk1));
		o << "],\"rmsDb\":[";
		num (o, db_ms (ms0 / nr));
		o << ",";
		num (o, db_ms (ms1 / nr));
		o << "],\"momentaryLufs\":";
		num (o, lufs_of (p.mean_ksum (kMomBlocks)));
		o << ",\"shortTermLufs\":";
		num (o, lufs_of (p.mean_ksum (kHist)));
		o << ",\"integratedLufs\":";
		num (o, p.integrated ());
		o << ",\"truePeakDb\":";
		num (o, db_amp (tp));
		o << ",\"maxTruePeakDb\":";
		num (o, db_amp (p.max_tp));
		o << ",\"correlation\":";
		if (a0 > 1e-12 * nm && a1 > 1e-12 * nm) {
			num (o, std::max (-1.0, std::min (1.0, lr / sqrt (a0 * a1))), -2);
		} else {
			o << "null";
		}
		o << ",\"bandsDb\":[";
		for (int j = 0; j < 8; ++j) {
			o << (j ? "," : "");
			num (o, db_ms (band[j] / nm));
		}
		o << "]";

		/* the Hypnomix devices' readings: when they changed, and once a second regardless */
		bool first = true;
		for (auto& d : p.devices) {
			std::shared_ptr<ARDOUR::PluginInsert> pi = d.insert.lock ();
			std::shared_ptr<ARDOUR::Plugin>       pl = pi ? pi->plugin () : std::shared_ptr<ARDOUR::Plugin> ();
			if (!pl) {
				continue;
			}
			if (!devices_due) {
				++d.since;
				continue;
			}
			std::vector<float> vals;
			vals.reserve (d.outputs.size ());
			for (auto const& out : d.outputs) {
				float v = pl->get_parameter (out.control_id);
				vals.push_back (std::isfinite (v) ? v : out.lower);
			}
			if (vals == d.last && d.since < (int)kRateHz) {
				++d.since;
				continue;
			}
			d.last  = vals;
			d.since = 0;
			o << (first ? ",\"devices\":[" : ",") << "{\"pluginIndex\":" << d.plugin_index << ",\"name\":\"" << jesc (d.name) << "\",\"values\":{";
			first = false;
			for (size_t k = 0; k < d.outputs.size (); ++k) {
				char b[48];
				snprintf (b, sizeof (b), "%s\"%u\":%.6g", k ? "," : "", d.outputs[k].index, vals[k]);
				o << b;
			}
			o << "}}";
		}
		if (!first) {
			o << "]";
		}
		o << "}";
	};

	o << ",\"master\":";
	Probe* master = 0;
	for (auto& p : _probes) {
		if (p->master) {
			master = p.get ();
		}
	}
	if (master) {
		route_json (*master);
	} else {
		o << "null";
	}
	o << ",\"routes\":[";
	bool first = true;
	for (auto& p : _probes) {
		if (p->master) {
			continue;
		}
		o << (first ? "" : ",");
		first = false;
		route_json (*p);
	}
	o << "],\"stats\":{\"dropped\":" << _dropped.load () << ",\"cpuPercent\":";
	num (o, _cpu_percent.load (), -1);
	o << "}";

	{
		std::lock_guard<std::mutex> lk (_watch_m);
		if (!_watched.empty ()) {
			o << ",\"devices\":{";
			bool dfirst = true;
			for (auto& up : _watched) {
				WatchedDevice& w = *up;
				o << (dfirst ? "" : ",") << "\"" << jesc (w.key) << "\":{";
				dfirst = false;
				bool field_first = true;
				if (w.want_spectrum) {
					o << "\"pre\":[";
					for (int i = 0; i < kSpecBins; ++i) {
						char b[24];
						snprintf (b, sizeof (b), "%s%.2f", i ? "," : "", w.pre_db[i]);
						o << b;
					}
					o << "],\"post\":[";
					for (int i = 0; i < kSpecBins; ++i) {
						char b[24];
						snprintf (b, sizeof (b), "%s%.2f", i ? "," : "", w.post_db[i]);
						o << b;
					}
					o << "]";
					field_first = false;
				}
				if (w.want_dynamics) {
					o << (field_first ? "" : ",") << "\"blocks\":[";
					auto emit_blk = [&] (DynBlock const& blk, bool comma) {
						char b[160];
						snprintf (b, sizeof (b),
						          "%s{\"in_rms\":%.2f,\"in_peak\":%.2f,\"out_rms\":%.2f,\"out_peak\":%.2f,\"gr\":%.2f}",
						          comma ? "," : "", blk.in_rms, blk.in_peak, blk.out_rms, blk.out_peak, blk.gr);
						o << b;
					};
					/* only the blocks finished since the last frame (an empty list when none): never repeat one */
					for (size_t k = 0; k < w.pending_blocks.size (); ++k) {
						emit_blk (w.pending_blocks[k], k > 0);
					}
					w.pending_blocks.clear ();
					o << "]";
				}
				o << "}";
			}
			o << "}";
		}
	}

	o << "}";
	return o.str ();
}

std::string
HxMeterServer::build_layout ()
{
	std::ostringstream o;
	o << "{\"type\":\"layout\",\"routes\":[";
	bool first = true;
	for (auto& p : _probes) {
		o << (first ? "" : ",") << "{\"id\":\"" << jesc (p->id) << "\",\"name\":\"" << jesc (p->name) << "\",\"master\":" << (p->master ? "true" : "false")
		  << ",\"order\":" << p->order << ",\"meterPoint\":\"" << p->meter_point << "\",\"devices\":[";
		first = false;
		for (size_t i = 0; i < p->devices.size (); ++i) {
			Device const& d = p->devices[i];
			o << (i ? "," : "") << "{\"pluginIndex\":" << d.plugin_index << ",\"name\":\"" << jesc (d.name) << "\",\"outputs\":[";
			for (size_t k = 0; k < d.outputs.size (); ++k) {
				o << (k ? "," : "") << "{\"index\":" << d.outputs[k].index << ",\"label\":\"" << jesc (d.outputs[k].label) << "\",\"lower\":";
				num (o, d.outputs[k].lower, -1e30);
				o << ",\"upper\":";
				num (o, d.outputs[k].upper, -1e30);
				o << "}";
			}
			o << "]}";
		}
		o << "]}";
	}
	o << "]}";
	return o.str ();
}

std::string
HxMeterServer::hello () const
{
	std::ostringstream o;
	o << "{\"type\":\"hello\",\"version\":1,\"rateHz\":" << kRateHz << ",\"blockMs\":" << kBlockSec * 1000.0
	  << ",\"windows\":{\"rmsMs\":" << kRmsBlocks * kBlockSec * 1000.0 << ",\"momentaryMs\":" << kMomBlocks * kBlockSec * 1000.0
	  << ",\"shortTermMs\":" << kHist * kBlockSec * 1000.0 << ",\"correlationMs\":" << kMomBlocks * kBlockSec * 1000.0
	  << ",\"bandsMs\":" << kMomBlocks * kBlockSec * 1000.0 << "}"
	  << ",\"bandNames\":[";
	for (int i = 0; i < 8; ++i) {
		o << (i ? "," : "") << "\"" << kBandNames[i] << "\"";
	}
	o << "],\"bandEdgesHz\":[";
	for (int i = 0; i < 7; ++i) {
		o << (i ? "," : "") << kBandEdges[i];
	}
	o << "],\"commands\":[\"{\\\"rate\\\":N} (1-20 frames a second, this client)\",\"{\\\"reset\\\":true} (integrated and max true peak)\"]}";
	return o.str ();
}

void
HxMeterServer::analysis ()
{
	const auto period   = std::chrono::microseconds ((long long)(1e6 / kRateHz));
	auto       next     = std::chrono::steady_clock::now ();
	auto       last_rec = next - std::chrono::seconds (10);
	uint64_t   seq      = 0;
	double     cpu_t0   = thread_cpu_seconds ();
	auto       wall_t0  = std::chrono::steady_clock::now ();
	uint64_t   ticks_w  = 0;

	while (_running) {
		const double c0 = thread_cpu_seconds ();
		try {
			const auto now = std::chrono::steady_clock::now ();
			bool       layout_changed = false;
			if (now - last_rec >= std::chrono::seconds (1)) {
				layout_changed = reconcile ();
				last_rec       = now;
			}
			measure ();

			const bool rolling = _session.transport_rolling ();
			if ((rolling && !_was_rolling) || _reset_req.exchange (false)) {
				for (auto& p : _probes) {
					p->reset_since_start (); /* integrated and max true peak: since the transport last started */
				}
			}
			_was_rolling = rolling;

			++seq;
			std::shared_ptr<const std::string> f (new std::string (build_frame (seq, (seq % 2) == 0)));
			std::shared_ptr<const std::string> l;
			if (layout_changed) {
				l.reset (new std::string (build_layout ()));
			}
			{
				std::lock_guard<std::mutex> lk (_frame_m);
				_frame = f;
				_seq   = seq;
				if (l) {
					_layout = l;
					++_layout_seq;
				}
			}
			_frames = seq;
			if (_n_clients.load () > 0 || l) {
				lws_cancel_service (_context);
			}
		} catch (...) {
			/* never let the analysis thread die: try again next frame */
		}
		const double c1 = thread_cpu_seconds ();
		++ticks_w;
		const auto wall = std::chrono::steady_clock::now ();
		const double ws = std::chrono::duration<double> (wall - wall_t0).count ();
		if (ws >= 2.0) {
			_cpu_percent = 100.0 * (c1 - cpu_t0) / ws;
			_tick_ms     = 1000.0 * (c1 - cpu_t0) / std::max<uint64_t> (1, ticks_w);
			cpu_t0       = c1;
			wall_t0      = wall;
			ticks_w      = 0;
		}
		(void)c0;

		next += period;
		const auto now = std::chrono::steady_clock::now ();
		if (next < now - period) {
			next = now; /* fell behind (a stall, a busy machine): skip, never burst to catch up (clients see at most rateHz) */
		}
		std::unique_lock<std::mutex> lk (_sleep_m);
		_sleep_cv.wait_until (lk, next, [this] { return !_running.load (); });
	}
}

/* ---- the WebSocket thread ---------------------------------------------- */

bool
HxMeterServer::accept (struct lws* wsi)
{
	char uri[256];
	if (lws_hdr_copy (wsi, uri, sizeof (uri), WSI_TOKEN_GET_URI) <= 0 || std::string (uri) != "/meters") {
		return false;
	}
	/* a browser page from another site must not read the meters: no Origin (local tools, the app's
	 * proxy) or a loopback one, like MCP */
	char origin[256];
	if (lws_hdr_copy (wsi, origin, sizeof (origin), WSI_TOKEN_ORIGIN) > 0) {
		std::string o (origin);
		bool        local = false;
		for (const char* ok : { "http://127.0.0.1", "http://localhost", "http://[::1]" }) {
			std::string p (ok);
			if (o == p || (o.compare (0, p.size (), p) == 0 && o.size () > p.size () && o[p.size ()] == ':')) {
				local = true;
			}
		}
		if (!local) {
			PBD::warning << "MCPHttp: the meter stream refused origin " << o << endmsg;
			return false;
		}
	}
	char tok[80];
	int  n = lws_get_urlarg_by_name_safe (wsi, "token", tok, sizeof (tok));
	if (n <= 0 || (size_t)n != _token.size ()) {
		return false;
	}
	unsigned diff = 0;
	for (size_t i = 0; i < _token.size (); ++i) {
		diff |= (unsigned)(tok[i] ^ _token[i]);
	}
	return diff == 0;
}

int
HxMeterServer::send_text (struct lws* wsi, std::string const& s)
{
	std::vector<unsigned char> buf (LWS_PRE + s.size ());
	memcpy (buf.data () + LWS_PRE, s.data (), s.size ());
	const int w = lws_write (wsi, buf.data () + LWS_PRE, s.size (), LWS_WRITE_TEXT);
	return w < (int)s.size () ? -1 : 0;
}

int
HxMeterServer::callback (struct lws* wsi, enum lws_callback_reasons reason, void* /*user*/, void* in, size_t len)
{
	switch (reason) {
		case LWS_CALLBACK_HTTP:
			/* this port is the meter stream only */
			lws_return_http_status (wsi, 404, 0);
			return -1;

		case LWS_CALLBACK_FILTER_PROTOCOL_CONNECTION:
			return accept (wsi) ? 0 : 1;

		case LWS_CALLBACK_ESTABLISHED:
			_clients[wsi] = Client ();
			_n_clients    = _clients.size ();
			lws_callback_on_writable (wsi);
			return 0;

		case LWS_CALLBACK_CLOSED:
			_clients.erase (wsi);
			_n_clients = _clients.size ();
			return 0;

		case LWS_CALLBACK_EVENT_WAIT_CANCELLED:
			if (!_clients.empty ()) {
				lws_callback_on_writable_all_protocol (_context, &_protocols[0]);
			}
			return 0;

		case LWS_CALLBACK_RECEIVE: {
			auto it = _clients.find (wsi);
			if (it == _clients.end () || len == 0 || len > 1024 || !lws_is_final_fragment (wsi)) {
				return 0;
			}
			try {
				std::istringstream            is (std::string (static_cast<char*> (in), len));
				boost::property_tree::ptree   pt;
				boost::property_tree::read_json (is, pt);
				if (boost::optional<double> r = pt.get_optional<double> ("rate")) {
					const double hz  = std::max (1.0, std::min (kRateHz, *r));
					it->second.every = std::max (1, (int)std::lround (kRateHz / hz));
				}
				if (pt.get<bool> ("reset", false)) {
					_reset_req = true;
				}
			} catch (...) {
				/* not a command: ignored */
			}
			return 0;
		}

		case LWS_CALLBACK_SERVER_WRITEABLE: {
			auto it = _clients.find (wsi);
			if (it == _clients.end ()) {
				return 0;
			}
			Client& c = it->second;
			if (lws_send_pipe_choked (wsi)) {
				return 0; /* still sending the last one: this frame is skipped */
			}
			if (c.need_hello) {
				c.need_hello = false;
				if (send_text (wsi, hello ())) {
					return -1;
				}
				lws_callback_on_writable (wsi);
				return 0;
			}
			std::shared_ptr<const std::string> f, l;
			uint64_t                           seq, lseq;
			{
				std::lock_guard<std::mutex> lk (_frame_m);
				f    = _frame;
				l    = _layout;
				seq  = _seq;
				lseq = _layout_seq;
			}
			if (l && c.layout_sent != lseq) {
				/* a new layout (routes, names, devices) goes out before the next frame */
				c.layout_sent = lseq;
				if (send_text (wsi, *l)) {
					return -1;
				}
				lws_callback_on_writable (wsi);
				return 0;
			}
			if (f && seq > c.last_seq && (c.last_seq == 0 || seq - c.last_seq >= (uint64_t)c.every)) {
				c.last_seq = seq;
				if (send_text (wsi, *f)) {
					return -1;
				}
			}
			return 0;
		}

		default:
			break;
	}
	return 0;
}

std::mutex                     g_m;
std::unique_ptr<HxMeterServer> g_server;
std::string                    g_error;

} // namespace

int
ArdourSurface::hx_meters_start (ARDOUR::Session& s)
{
	if (getenv ("HYPNOMIX_METERS") && std::string (getenv ("HYPNOMIX_METERS")) == "off") {
		return 0;
	}
	std::lock_guard<std::mutex> lk (g_m);
	if (g_server) {
		return 0;
	}
	try {
		std::unique_ptr<HxMeterServer> srv (new HxMeterServer (s));
		if (srv->start ()) {
			g_error = "the meter stream could not listen on a loopback port";
			return -1;
		}
		g_server = std::move (srv);
		g_error.clear ();
	} catch (std::exception const& e) {
		g_error = e.what ();
		return -1;
	} catch (...) {
		g_error = "the meter stream failed to start";
		return -1;
	}
	return 0;
}

void
ArdourSurface::hx_meters_stop ()
{
	std::unique_ptr<HxMeterServer> srv;
	{
		std::lock_guard<std::mutex> lk (g_m);
		srv = std::move (g_server);
	}
	if (srv) {
		srv->stop ();
	}
}

HxMetersInfo
ArdourSurface::hx_meters_info ()
{
	std::lock_guard<std::mutex> lk (g_m);
	if (!g_server) {
		HxMetersInfo i;
		i.error = g_error.empty () ? std::string ("the meter stream is off") : g_error;
		return i;
	}
	return g_server->info ();
}

HxDeviceWatchResult
ArdourSurface::hx_device_watch (std::string const& route_id, int device_index,
                                std::shared_ptr<ARDOUR::PluginInsert> insert,
                                bool want_spectrum, bool want_dynamics)
{
	std::lock_guard<std::mutex> lk (g_m);
	if (!g_server) {
		HxDeviceWatchResult r;
		r.error = "The meter stream is not running";
		return r;
	}
	return g_server->watch_device (route_id, device_index, insert, want_spectrum, want_dynamics);
}

HxDeviceWatchResult
ArdourSurface::hx_device_unwatch (std::string const& route_id, int device_index)
{
	std::lock_guard<std::mutex> lk (g_m);
	if (!g_server) {
		HxDeviceWatchResult r;
		r.error = "The meter stream is not running";
		return r;
	}
	return g_server->unwatch_device (route_id, device_index);
}
