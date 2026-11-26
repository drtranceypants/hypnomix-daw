ardour {
	["type"]    = "EditorAction",
	name        = "Hypnomix: Match target (one round)",
	license     = "MIT",
	author      = "hypnomix",
	description = [[One round of Match target: while the loudest part of the song plays, it reads Hypnomix Main's
short-term loudness (the master fader included) and turns the mastering chain's Drive (the ACE Amplifier before
the limiter) by the difference to the song card's Target LUFS, at most 6 dB a round. Press it again after 3 s of
playing until it says "on target" (within 0.4 LU). The automatic version, which plays and repeats by itself, is
hypnomix/tools/hypnomix_devices_mcp.py match, over MCP.]]
}

function factory (unused_params)
	return function ()
		hypnomix_match = hypnomix_match or {}
		local function say (t) print ("hypnomix: " .. t); hypnomix_match.said = t end

		local master = Session:master_out ()
		if master:isnil () then say ("this session has no master bus"); return end
		local main, drive, i = nil, nil, 0
		while true do
			local p = master:nth_processor (i)
			if p:isnil () then break end
			local pi = p:to_insert ()
			if not pi:isnil () then
				local n = pi:plugin (0):name ()
				if n == "Hypnomix Main" then main = pi; break end
				if n == "ACE Amplifier" then drive = pi end -- the last one before Main
			end
			i = i + 1
		end
		if not main then say ("put Hypnomix Main on the master first (Hypnomix: Build mastering chain)"); return end
		if not drive then say ("no Drive (ACE Amplifier) before Hypnomix Main: build the chain first"); return end
		if not Session:transport_rolling () then say ("play the loudest part of the song, then press again"); return end

		local function reading (pi, label)
			local pl = pi:plugin (0)
			for k = 0, pl:parameter_count () - 1 do
				if pl:parameter_label (k) == label then return pl:get_parameter (k) end
			end
			return nil
		end
		local blocks = reading (main, "Block")
		local st = reading (main, "Short-term LUFS")
		local target = reading (main, "Target LUFS") or -14
		if not st or st <= -70 then say ("the master is silent: play the song, then press again"); return end
		if hypnomix_match.blocks and blocks >= hypnomix_match.blocks and blocks - hypnomix_match.blocks < 30 then
			say ("wait 3 s after the last change (the short-term loudness is still settling)"); return
		end
		local fader = master:gain_control ():get_value ()
		local L = st + (fader > 0 and 20 * math.log (fader, 10) or -120)
		local diff = target - L
		local gain = drive:plugin (0):get_parameter (0) -- ACE Amplifier: Gain (dB) is its first control
		if math.abs (diff) < 0.4 then
			say (string.format ("master %.1f LUFS: on target (Drive %.1f dB)", L, gain))
			hypnomix_match.blocks = nil
			return
		end
		local step = math.max (-6, math.min (6, diff))
		local new = math.max (-20, math.min (20, gain + step))
		ARDOUR.LuaAPI.set_processor_param (drive, 0, new)
		hypnomix_match.blocks = blocks
		say (string.format ("master %.1f LUFS, target %.1f: Drive %.1f -> %.1f dB. Press again in 3 s", L, target, gain, new))
	end
end
