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

#ifndef _ardour_hypnomix_meter_h_
#define _ardour_hypnomix_meter_h_

#include <cstdint>

#include "ardour/libardour_visibility.h"

namespace ARDOUR { namespace DSP {

/** The measuring core of the Hypnomix Probe and Hypnomix Main Lua processors
 * (share/scripts/hypnomix_probe.lua, hypnomix_main.lua): the same 20 values the hypnomix Live
 * and REAPER probes measure, in one pass over the audio, plus an estimated true peak.
 *
 * Call process() with every period, then finish() at the end of a block (100 ms): read (0..19) are
 * the block's values in this order: kL kR (K-weighted RMS), pL pR (sample peak), rL rR (RMS), mid side
 * (RMS of (L+R)/2 and (L-R)/2), lr (mean of L*R), lowL lowR lowLR (the same below 120 Hz), b0..b7
 * (RMS of 8 bands of the mid: splits at 60 120 250 500 2k 4k 8k Hz, 3rd-order Butterworth
 * crossovers). read (20) is the estimated true peak (sample peak and the three fractional-delay
 * phases 1/4, 1/2, 3/4, 2nd-order Thiran all-passes). finish() clears the accumulators; filter state
 * carries on.
 */
class LIBARDOUR_API HypnomixMeter
{
public:
	HypnomixMeter (double samplerate);

	void     process (float const* L, float const* R, uint32_t n_samples);
	void     finish ();
	float    read (uint32_t which) const;
	uint32_t fill () const { return _fill; }
	void     reset ();

	enum { N_VALUES = 21 };

private:
	struct BQ {
		double b0, b1, b2, a1, a2;
		double x1, x2, y1, y2;
		void   set (double a1_, double a2_, double b0_, double b1_, double b2_);
		void   clear () { x1 = x2 = y1 = y2 = 0; }
		void   flush ();
		inline double tick (double x)
		{
			const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
			x2 = x1; x1 = x; y2 = y1; y1 = y;
			return y;
		}
	};
	struct XO { /* one split: a one-pole low-pass, then Q=1 low-pass / high-pass biquads */
		BQ op, lo, hi;
		void set (double f, double sr);
		void clear () { op.clear (); lo.clear (); hi.clear (); }
		void flush () { op.flush (); lo.flush (); hi.flush (); }
	};

	double _sr;
	BQ     _k1[2], _k2[2];   // K-weighting per channel
	XO     _low[2];          // 120 Hz split per channel
	XO     _band[7];         // the band chain on the mid
	BQ     _th[2][3];        // fractional delays
	double _acc[20];
	double _pk[2], _tp;
	uint32_t _fill;
	float  _val[N_VALUES];
};

} } // namespace ARDOUR::DSP

#endif
