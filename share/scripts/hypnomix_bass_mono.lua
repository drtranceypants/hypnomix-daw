ardour {
	["type"]    = "dsp",
	name        = "Hypnomix Bass Mono",
	category    = "Utility",
	license     = "MIT",
	author      = "hypnomix",
	description = [[Makes the low end mono below a frequency (120 Hz by default) and leaves the rest of the stereo image alone.
The side signal is high-passed (Linkwitz-Riley, 24 dB/oct) and the mid goes through the matching all-pass, so the
two stay in phase and nothing is lost at the crossover. The "Width" stage of the hypnomix mastering chain.]]
}

function dsp_ioconfig ()
	return { [1] = { audio_in = 2, audio_out = 2 } }
end

function dsp_params ()
	return {
		{ ["type"] = "input", name = "Mono below", min = 40, max = 300, default = 120, unit = "Hz", logarithmic = true },
		{ ["type"] = "input", name = "Enable", min = 0, max = 1, default = 1, bypass = true, toggled = true },
	}
end

local CAP = 8192
local mem, M, S, hp1, hp2, ap, freq, rate

local function setup (f)
	-- LR4 high-pass = two Butterworth (Q 0.7071) high-passes; LR4 low + high sums to the Q 0.7071 all-pass,
	-- whose phase equals the LR4 high-pass's: the mid's all-pass keeps mid and side aligned
	hp1:compute (ARDOUR.DSP.BiquadType.HighPass, f, 0.7071067811865476, 0)
	hp2:compute (ARDOUR.DSP.BiquadType.HighPass, f, 0.7071067811865476, 0)
	ap:compute (ARDOUR.DSP.BiquadType.AllPass, f, 0.7071067811865476, 0)
	freq = f
end

function dsp_init (r)
	rate = r
	mem = ARDOUR.DSP.DspShm (2 * CAP)
	M, S = mem:to_float (0), mem:to_float (CAP)
	hp1, hp2, ap = ARDOUR.DSP.Biquad (r), ARDOUR.DSP.Biquad (r), ARDOUR.DSP.Biquad (r)
	setup (120)
end

local function process (L, R, oL, oR, n)
	local DSP = ARDOUR.DSP
	DSP.copy_vector (M, L, n); DSP.mix_buffers_no_gain (M, R, n)               -- M = L + R
	DSP.copy_vector (S, L, n); DSP.mix_buffers_with_gain (S, R, n, -1)         -- S = L - R
	ap:run (M, n)
	hp1:run (S, n); hp2:run (S, n)
	-- L = (M + S) / 2, R = (M - S) / 2
	DSP.copy_vector (oL, M, n); DSP.mix_buffers_no_gain (oL, S, n); DSP.apply_gain_to_buffer (oL, n, 0.5)
	DSP.copy_vector (oR, M, n); DSP.mix_buffers_with_gain (oR, S, n, -1); DSP.apply_gain_to_buffer (oR, n, 0.5)
end

function dsp_run (ins, outs, n_samples)
	local ctrl = CtrlPorts:array ()
	if ctrl[2] < 0.5 then -- bypassed (Enable is the designated bypass port: the plug-in passes audio itself)
		for c = 1, 2 do
			if not ins[c]:sameinstance (outs[c]) then ARDOUR.DSP.copy_vector (outs[c], ins[c], n_samples) end
		end
		return
	end
	if ctrl[1] ~= freq then setup (ctrl[1]) end
	local off = 0
	while off < n_samples do
		local n = math.min (CAP, n_samples - off)
		if off == 0 then
			process (ins[1], ins[2], outs[1], outs[2], n)
		else
			process (ins[1]:offset (off), ins[2]:offset (off), outs[1]:offset (off), outs[2]:offset (off), n)
		end
		off = off + n
	end
end
