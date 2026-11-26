ardour {
	["type"]    = "dsp",
	name        = "Hypnomix Main",
	category    = "Analyser",
	license     = "MIT",
	author      = "hypnomix",
	description = [[The song card, and the mix measured for the hypnomix app and the Assistant; audio passes through.
Put it LAST on the master bus (after the mastering chain). The song card: genre, key and scale (tuning and harmony
use them instead of guessing), the loudness target, true-peak ceiling, limiter character and amount (the loudness
checks, the mastering proposals and Match target use them). It measures the mix exactly like Hypnomix Probe and adds
two readings against the card: short-term loudness against the target, and the highest true peak against the
ceiling. "Match gain dB" is set by hypnomix during an A/B (applied after measuring); leave it at 0.]]
}

local GENRES = { "not set", "pop", "rock", "indie", "folk", "country", "singer-songwriter", "r&b / soul", "hip-hop",
                 "electronic", "dance", "ambient", "jazz", "blues", "metal", "orchestral", "world", "psychedelic", "other" }
local KEYS = { "not set", "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" }
local SCALES = { "major", "minor", "dorian", "phrygian", "lydian", "mixolydian", "locrian" }

local function menu (items)
	local sp = {}
	for i, n in ipairs (items) do sp[n] = i - 1 end
	return sp
end

local N_IN = 8 -- input controls before the readings (OUT0 = N_IN + 1 is the first reading)
local P_TARGET, P_CEILING, P_MATCH = 5, 6, 8

-- >>> hypnomix meter: keep this block identical in hypnomix_probe.lua and hypnomix_main.lua
-- (hypnomix/tests/test_lua_meters.py checks it). The measuring is done in C++ by ARDOUR.DSP.HypnomixMeter
-- (libs/ardour/hypnomix_meter.cc, one pass over the audio, about 0.1 % of a core). On an Ardour without it the
-- same measurements run from Ardour's general C++ helpers (Biquad, copy_vector, mmult, compute_peak) on whole
-- buffers: the same numbers, but about 5 % of a core per instance (the "Native meter" reading says which).

local BANDS = { "Sub", "Bass", "Upper bass", "Low-mid", "Mid", "Upper-mid", "Presence", "Air" }
local SPLITS = { 60, 120, 250, 500, 2000, 4000, 8000 }
local RAW = { "kL", "kR", "pL", "pR", "rL", "rR", "mid", "side", "lr", "lowL", "lowR", "lowLR",
              "b0", "b1", "b2", "b3", "b4", "b5", "b6", "b7" }

-- the readings, in order, from OUT0: { name, min, max, unit, doc }
local READINGS = {
	{ "Block", 0, 16777216, nil, "counts the 100 ms blocks measured: a reader sees a new value when it moves" },
	{ "Playing", 0, 1, nil, "1 while the transport rolls" },
	{ "Position s", 0, 86400, nil, "song position (seconds) at the end of the last block" },
	{ "Momentary LUFS", -120, 10, nil, "loudness over the last 400 ms (BS.1770 K-weighting, ungated)" },
	{ "Short-term LUFS", -120, 10, nil, "loudness over the last 3 s" },
	{ "Integrated LUFS", -120, 10, nil, "gated loudness (BS.1770: -70 LUFS absolute, -10 LU relative) since the transport last started" },
	{ "Peak dBFS", -120, 20, "dB", "sample peak of the last 100 ms, louder channel" },
	{ "True peak dBTP", -120, 20, "dB", "estimated true peak of the last 100 ms (sample peak and three fractional-delay phases)" },
	{ "Max true peak dBTP", -120, 20, "dB", "the highest estimated true peak since the transport last started" },
	{ "RMS dBFS", -120, 20, "dB", "RMS over the last 3 s (both channels)" },
	{ "Crest dB", 0, 60, nil, "highest sample peak over RMS, last 3 s" },
	{ "Correlation", -1, 1, nil, "L/R correlation, last 3 s (1 mono, 0 unrelated, -1 out of phase)" },
	{ "Low correlation", -1, 1, nil, "L/R correlation below 120 Hz, last 3 s (is the low end mono?)" },
	{ "Side vs mid dB", -120, 40, nil, "side level against mid level, last 3 s" },
}
for i, b in ipairs (BANDS) do
	READINGS[#READINGS + 1] = { b .. " dB", -120, 20, "dB",
		"energy in the " .. b:lower () .. " band of the mid signal, last 3 s (" ..
		(i == 1 and "20" or tostring (SPLITS[i - 1])) .. "-" .. (i == 8 and "20k" or tostring (SPLITS[i])) .. " Hz)" }
end
for _, r in ipairs (RAW) do
	READINGS[#READINGS + 1] = { "raw " .. r, -4, 4, nil,
		"the last 100 ms, the same value the Live and REAPER probes send (" .. r .. ")" }
end
READINGS[#READINGS + 1] = { "Native meter", 0, 1, nil, "1: measured by the C++ core (cheap); 0: by the Lua fallback" }
local N_READ = #READINGS
local R_BLOCK, R_PLAY, R_POS, R_MOM, R_ST, R_INT, R_PK, R_TP, R_MTP, R_RMS, R_CREST, R_CORR, R_LCORR, R_SIDE =
	0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13
local R_BAND, R_RAW, R_NATIVE = 14, 22, 42

local function meter_params (t)
	for _, r in ipairs (READINGS) do
		t[#t + 1] = { ["type"] = "output", name = r[1], min = r[2], max = r[3], unit = r[4], doc = r[5] }
	end
	return t
end

local CAP = 8192         -- samples per chunk (Ardour's largest period)
local RING = 30          -- 3 s of 100 ms blocks
local HBINS = 800        -- integrated loudness: histogram of 400 ms windows, 0.1 LU bins from -70 LUFS
local LN10 = math.log (10)

local SR, blocklen, fill
local hm -- ARDOUR.DSP.HypnomixMeter, when this Ardour has it
local A, M, OP, LL, LR, aA, aM, aOP, aLL, aLR
local integ, kw, lowp, xo, tph
local acc, vals, means, pkL, pkR, tpk
local ring, rpos, rcount, blocks, hist_n, hist_e, hist_lo, hist_hi, max_tp, was_rolling

local copy, mmult, peak, mixg, mix1   -- ARDOUR.DSP's C++ helpers (set in meter_init: the script scanner has no ARDOUR)

local function biquad (a1, a2, b0, b1, b2)
	local f = ARDOUR.DSP.Biquad (SR)
	f:set_coefficients (a1, a2, b0, b1, b2)
	return f
end

-- BS.1770 K-weighting, the same coefficients as the Live and REAPER probes
local function kweight ()
	local K = math.tan (math.pi * 1681.974450955533 / SR)
	local Q = 0.7071752369554196
	local Vh = 10 ^ (3.999843853973347 / 20)
	local Vb = Vh ^ 0.4996667741545416
	local a0 = 1 + K / Q + K * K
	local s1 = biquad (2 * (K * K - 1) / a0, (1 - K / Q + K * K) / a0,
		(Vh + Vb * K / Q + K * K) / a0, 2 * (K * K - Vh) / a0, (Vh - Vb * K / Q + K * K) / a0)
	K = math.tan (math.pi * 38.13547087602444 / SR)
	Q = 0.5003270373238773
	a0 = 1 + K / Q + K * K
	local s2 = biquad (2 * (K * K - 1) / a0, (1 - K / Q + K * K) / a0, 1, -2, 1)
	return { s1, s2 }
end

-- 3rd-order Butterworth crossover (Max's cross~, the REAPER probe's xo): a one-pole and a Q=1 biquad
local function crossover (f)
	local w = math.tan (math.pi * math.min (f, SR * 0.45) / SR)
	local p, g = (w - 1) / (w + 1), w / (1 + w)
	local K = w
	local a0 = 1 + K + K * K
	local a1, a2 = 2 * (K * K - 1) / a0, (1 - K + K * K) / a0
	local lb0 = K * K / a0
	return {
		op = biquad (p, 0, g, g, 0),                       -- one-pole low-pass
		lo = biquad (a1, a2, lb0, 2 * lb0, lb0),           -- Q=1 low-pass on the one-pole's low
		hi = biquad (a1, a2, 1 / a0, -2 / a0, 1 / a0),     -- Q=1 high-pass on its complement
	}
end

-- 2nd-order Thiran all-pass: a fractional delay of D samples (flat group delay, magnitude exactly 1)
local function fracdelay (D)
	local a1 = -2 * (D - 2) / (D + 1)
	local a2 = (D - 1) * (D - 2) / ((D + 1) * (D + 2))
	return biquad (a1, a2, a2, a1, 1)
end

local function meter_init (rate)
	copy, mmult, peak = ARDOUR.DSP.copy_vector, ARDOUR.DSP.mmult, ARDOUR.DSP.compute_peak
	mixg, mix1 = ARDOUR.DSP.mix_buffers_with_gain, ARDOUR.DSP.mix_buffers_no_gain
	SR = rate
	blocklen = math.floor (0.1 * rate + 0.5)
	local ok, cls = pcall (function () return ARDOUR.DSP.HypnomixMeter end)
	if ok and cls and not hypnomix_force_lua then hm = cls (rate) end
	local mem = ARDOUR.DSP.DspShm (CAP * 5)
	meter_mem = mem -- keep it alive (global: this plug-in's own Lua state)
	A, M, OP, LL, LR = mem:to_float (0), mem:to_float (CAP), mem:to_float (2 * CAP), mem:to_float (3 * CAP), mem:to_float (4 * CAP)
	aA, aM, aOP, aLL, aLR = A:array (), M:array (), OP:array (), LL:array (), LR:array ()
	integ = biquad (-1, 0, 1, 0, 0)                      -- y[n] = x[n] + y[n-1]: a running sum, in C
	kw = { kweight (), kweight () }
	lowp = { crossover (120), crossover (120) }
	xo = {}
	for i, f in ipairs (SPLITS) do xo[i] = crossover (f) end
	tph = {}
	for c = 1, 2 do tph[c] = { fracdelay (2.25), fracdelay (2.5), fracdelay (2.75) } end
	acc, vals, means = {}, {}, {}
	for i = 1, 20 do acc[i] = 0; vals[i] = 0; means[i] = 0 end
	ring = {}
	for q = 1, 20 do
		ring[q] = {}
		for i = 1, RING do ring[q][i] = 0 end
	end
	hist_n, hist_e = {}, {}
	for i = 1, HBINS do hist_n[i] = 0; hist_e[i] = 0 end
	hist_lo, hist_hi = HBINS + 1, 0
	pkL, pkR, tpk, fill, rpos, rcount, blocks, max_tp, was_rolling = 0, 0, 0, 0, 0, 0, 0, 0, false
end

-- the sum of the squares (or, with b, of the products) of buffer x: x is overwritten
local function sum (x, ax, n)
	integ:reset ()
	integ:run (x, n)
	return ax[n]
end
local function sumsq (src, n)
	copy (A, src, n)
	mmult (A, A, n)
	return sum (A, aA, n)
end

local function measure (L, R, n)
	pkL = peak (L, n, pkL)
	pkR = peak (R, n, pkR)
	-- true peak (estimated): the samples between the samples, at 1/4, 1/2 and 3/4
	for c = 1, 2 do
		local X = c == 1 and L or R
		local th = tph[c]
		for k = 1, 3 do
			copy (A, X, n); th[k]:run (A, n); tpk = peak (A, n, tpk)
		end
	end
	-- K-weighted mean square, per channel
	copy (A, L, n); kw[1][1]:run (A, n); kw[1][2]:run (A, n); mmult (A, A, n); acc[1] = acc[1] + sum (A, aA, n)
	copy (A, R, n); kw[2][1]:run (A, n); kw[2][2]:run (A, n); mmult (A, A, n); acc[2] = acc[2] + sum (A, aA, n)
	acc[5] = acc[5] + sumsq (L, n)
	acc[6] = acc[6] + sumsq (R, n)
	copy (A, L, n); mmult (A, R, n); acc[9] = acc[9] + sum (A, aA, n)                     -- L*R
	copy (M, L, n); mix1 (M, R, n)                                                         -- L+R (mid x 2)
	acc[7] = acc[7] + sumsq (M, n)
	copy (A, L, n); mixg (A, R, n, -1); mmult (A, A, n); acc[8] = acc[8] + sum (A, aA, n) -- L-R (side x 2)
	-- below 120 Hz, per channel, and their product
	copy (LL, L, n); lowp[1].op:run (LL, n); lowp[1].lo:run (LL, n)
	copy (LR, R, n); lowp[2].op:run (LR, n); lowp[2].lo:run (LR, n)
	copy (A, LL, n); mmult (A, LR, n); acc[12] = acc[12] + sum (A, aA, n)
	mmult (LL, LL, n); acc[10] = acc[10] + sum (LL, aLL, n)
	mmult (LR, LR, n); acc[11] = acc[11] + sum (LR, aLR, n)
	-- 8 bands of the mid: a chain of crossovers, each split's high goes on to the next
	for s = 1, 7 do
		local x = xo[s]
		copy (OP, M, n); x.op:run (OP, n)
		mixg (M, OP, n, -1); x.hi:run (M, n)
		x.lo:run (OP, n); mmult (OP, OP, n); acc[12 + s] = acc[12 + s] + sum (OP, aOP, n)
	end
	mmult (M, M, n); acc[20] = acc[20] + sum (M, aM, n)
	fill = fill + n
end

local function db (x) if x > 0 then return math.max (-120, 20 * math.log (x) / LN10) end return -120 end
local function lk (ms) if ms > 0 then return math.max (-120, -0.691 + 10 * math.log (ms) / LN10) end return -120 end

local function integrated ()
	if hist_hi < hist_lo then return -120 end
	local n, e = 0, 0
	for i = hist_lo, hist_hi do n = n + hist_n[i]; e = e + hist_e[i] end
	if n == 0 then return -120 end
	local rel = lk (e / n) - 10
	local b0 = math.max (hist_lo, math.floor ((rel + 70) * 10) + 1)
	n, e = 0, 0
	for i = b0, hist_hi do n = n + hist_n[i]; e = e + hist_e[i] end
	if n == 0 then return -120 end
	return lk (e / n)
end

-- the mean K-weighted square (both channels) of the last k blocks
local function window (k)
	k = math.min (k, rcount)
	local s, i = 0, rpos
	for _ = 1, k do
		s = s + ring[1][i] ^ 2 + ring[2][i] ^ 2
		i = i - 1; if i < 1 then i = RING end
	end
	return s / k
end

-- called when a 100 ms block is complete: work out the readings, write them to the output controls
local function block_done (ctrl, out0)
	local v = vals
	if hm then
		hm:finish ()
		for q = 1, 20 do v[q] = hm:read (q - 1) end
		tpk = hm:read (20)
	else
		local f = fill
		v[1], v[2] = math.sqrt (acc[1] / f), math.sqrt (acc[2] / f)
		v[3], v[4] = pkL, pkR
		v[5], v[6] = math.sqrt (acc[5] / f), math.sqrt (acc[6] / f)
		v[7], v[8] = math.sqrt (0.25 * acc[7] / f), math.sqrt (0.25 * acc[8] / f)
		v[9] = acc[9] / f
		v[10], v[11], v[12] = math.sqrt (acc[10] / f), math.sqrt (acc[11] / f), acc[12] / f
		for b = 13, 20 do v[b] = math.sqrt (0.25 * acc[b] / f) end
	end
	local bpL, bpR = v[3], v[4]

	rpos = rpos % RING + 1
	if rcount < RING then rcount = rcount + 1 end
	for q = 1, 20 do ring[q][rpos] = v[q] end
	blocks = blocks + 1

	local rolling = Session:transport_rolling ()
	local started = rolling and not was_rolling
	if started then                               -- a new play: integrated loudness and max true peak start again
		for i = hist_lo, hist_hi do hist_n[i] = 0; hist_e[i] = 0 end
		hist_lo, hist_hi, max_tp = HBINS + 1, 0, 0
	end
	was_rolling = rolling

	-- momentary (4 blocks) and short-term (30 blocks)
	local mom = window (4)
	if rolling and not started then              -- (the block the play started in began before it)
		max_tp = math.max (max_tp, tpk, bpL, bpR)
		if rcount >= 4 and lk (mom) > -70 then
			local bin = math.min (HBINS, math.floor ((lk (mom) + 70) * 10) + 1)
			hist_n[bin] = hist_n[bin] + 1; hist_e[bin] = hist_e[bin] + mom
			if bin < hist_lo then hist_lo = bin end
			if bin > hist_hi then hist_hi = bin end
		end
	end

	-- 3 s means
	local m = means
	for q = 1, 20 do m[q] = 0 end
	local pmax = 0
	for i = 1, rcount do
		for q = 5, 20 do
			if q == 9 or q == 12 then m[q] = m[q] + ring[q][i] else m[q] = m[q] + ring[q][i] ^ 2 end
		end
		pmax = math.max (pmax, ring[3][i], ring[4][i])
	end
	for q = 5, 20 do m[q] = m[q] / rcount end

	local o = out0
	ctrl[o + R_BLOCK] = blocks % 16777216
	ctrl[o + R_PLAY] = rolling and 1 or 0
	ctrl[o + R_POS] = Session:transport_sample () / SR
	ctrl[o + R_MOM] = lk (mom)
	ctrl[o + R_ST] = lk (window (RING))
	ctrl[o + R_INT] = integrated ()
	ctrl[o + R_PK] = db (math.max (bpL, bpR))
	ctrl[o + R_TP] = db (math.max (tpk, bpL, bpR))
	ctrl[o + R_MTP] = db (max_tp)
	local ms = 0.5 * (m[5] + m[6])
	ctrl[o + R_RMS] = ms > 0 and math.max (-120, 10 * math.log (ms) / LN10) or -120
	ctrl[o + R_CREST] = (pmax > 0 and ms > 0) and math.min (60, math.max (0, db (pmax) - 10 * math.log (ms) / LN10)) or 0
	local den = math.sqrt (m[5] * m[6])
	ctrl[o + R_CORR] = den > 1e-12 and math.max (-1, math.min (1, m[9] / den)) or 0
	den = math.sqrt (m[10] * m[11])
	ctrl[o + R_LCORR] = den > 1e-12 and math.max (-1, math.min (1, m[12] / den)) or 0
	ctrl[o + R_SIDE] = (m[7] > 0 and m[8] > 0) and math.max (-120, math.min (40, 10 * math.log (m[8] / m[7]) / LN10)) or -120
	for b = 1, 8 do ctrl[o + R_BAND + b - 1] = m[12 + b] > 0 and math.max (-120, 10 * math.log (m[12 + b]) / LN10) or -120 end
	for q = 1, 20 do ctrl[o + R_RAW + q - 1] = math.max (-4, math.min (4, v[q])) end
	ctrl[o + R_NATIVE] = hm and 1 or 0

	for i = 1, 20 do acc[i] = 0 end
	pkL, pkR, tpk, fill = 0, 0, 0, 0
	return mom
end

-- measure ins (1 or 2 channels; mono is measured as both channels, as Live plays it); true at the end of a block
local function meter_run (ins, n_samples, ctrl, out0)
	local L = ins[1]
	local R = ins[2] or ins[1]
	if hm then
		hm:process (L, R, n_samples)
		fill = hm:fill ()
		if fill >= blocklen then
			block_done (ctrl, out0)
			return true
		end
		return false
	end
	local off = 0
	while off < n_samples do
		local n = math.min (CAP, n_samples - off)
		if off == 0 then measure (L, R, n) else measure (L:offset (off), R:offset (off), n) end
		off = off + n
	end
	if fill >= blocklen then
		block_done (ctrl, out0)
		return true
	end
	return false
end
-- <<< hypnomix meter

local X_VS_TARGET, X_TP_VS_CEILING = N_IN + 1 + N_READ, N_IN + 2 + N_READ  -- Main's own two readings

function dsp_ioconfig ()
	return { [1] = { audio_in = 2, audio_out = 2 }, [2] = { audio_in = 1, audio_out = 1 } }
end

function dsp_params ()
	local t = meter_params {
		{ ["type"] = "input", name = "Genre", min = 0, max = #GENRES - 1, default = 0, enum = true, integer = true,
		  scalepoints = menu (GENRES) },
		{ ["type"] = "input", name = "Key", min = 0, max = #KEYS - 1, default = 0, enum = true, integer = true,
		  scalepoints = menu (KEYS), doc = "tuning and harmony use it instead of guessing" },
		{ ["type"] = "input", name = "Scale", min = 0, max = #SCALES - 1, default = 0, enum = true, integer = true,
		  scalepoints = menu (SCALES), doc = "a mode becomes the major key with the same notes" },
		{ ["type"] = "input", name = "Limiter", min = 0, max = 2, default = 0, enum = true, integer = true,
		  scalepoints = menu { "clean", "punch", "loud" }, doc = "the limiter character the mastering chain follows" },
		{ ["type"] = "input", name = "Target LUFS", min = -24, max = -6, default = -14,
		  doc = "integrated loudness the master should land on (Match target)" },
		{ ["type"] = "input", name = "Ceiling dBTP", min = -3, max = 0, default = -1, unit = "dB",
		  doc = "the true-peak ceiling" },
		{ ["type"] = "input", name = "Amount %", min = 0, max = 100, default = 100,
		  doc = "how far the mastering proposals go" },
		{ ["type"] = "input", name = "Match gain dB", min = -12, max = 12, default = 0, unit = "dB",
		  doc = "set by hypnomix during an A/B to match loudness; applied after measuring. Leave at 0" },
	}
	t[#t + 1] = { ["type"] = "output", name = "Short-term vs target LU", min = -60, max = 30,
	              doc = "short-term loudness minus Target LUFS: positive is louder than the target" }
	t[#t + 1] = { ["type"] = "output", name = "Max true peak vs ceiling dB", min = -120, max = 30,
	              doc = "the highest estimated true peak since the transport started, minus Ceiling dBTP: positive is over" }
	return t
end

function dsp_init (rate)
	meter_init (rate)
end

function dsp_run (ins, outs, n_samples)
	local ctrl = CtrlPorts:array ()
	if meter_run (ins, n_samples, ctrl, N_IN + 1) then
		ctrl[X_VS_TARGET] = math.max (-60, math.min (30, ctrl[N_IN + 1 + R_ST] - ctrl[P_TARGET]))
		ctrl[X_TP_VS_CEILING] = math.max (-120, math.min (30, ctrl[N_IN + 1 + R_MTP] - ctrl[P_CEILING]))
	end
	for c = 1, #outs do
		if not ins[c]:sameinstance (outs[c]) then
			ARDOUR.DSP.copy_vector (outs[c], ins[c], n_samples)
		end
	end
	-- the A/B match gain, after measuring: Main reports the level before matching
	if ctrl[P_MATCH] ~= 0 then
		local g = ARDOUR.DSP.dB_to_coefficient (ctrl[P_MATCH])
		for c = 1, #outs do ARDOUR.DSP.apply_gain_to_buffer (outs[c], n_samples, g) end
	end
end
