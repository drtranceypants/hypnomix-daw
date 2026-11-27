ardour {
	["type"]    = "EditorAction",
	name        = "Hypnomix: Build mastering chain",
	license     = "MIT",
	author      = "hypnomix",
	description = [[Builds the hypnomix mastering chain on the master bus from Ardour's own plug-ins, just before Hypnomix Main
(added last, before the fader, if it is not there yet). Every gain starts at 0 dB: the chain starts neutral and you add
only what the song needs. It follows the song card on Hypnomix Main: the ceiling sets the limiter's threshold and the
limiter character (clean, punch, loud) sets its release and the glue's attack.
  1 Low cut   ACE High/Low Pass Filter: 12 dB/oct at 25 Hz (rumble the limiter would react to)
  2 Tone      ACE EQ: low shelf 90 Hz, bells 300 Hz and 3 kHz, high shelf 10 kHz, all at 0 dB, ready to move
  3 Glue      ACE Compressor: 2:1, attack 30 ms, Auto release, Range 3 dB, threshold -12 dB (an older ACE
              Compressor without Range and Auto release: release 150 ms, no range)
  4 Warmth    Hypnomix Saturator: Soft Sine, drive 0 dB, added switched off (as in Live); turn it on to warm
              the master (left out when this build has no Hypnomix Saturator)
  5 Width     Hypnomix Utility: bass mono below 120 Hz, width 100 % (else the Lua Hypnomix Bass Mono)
  6 Drive     ACE Amplifier: 0 dB; "Hypnomix: Match target" turns it until the master lands on the target
  7 Limiter   Hypnomix Limiter: true-peak ceiling from the song card (4x oversampled, look-ahead 1.5 ms);
              else x42-limiter (dpl) when it is installed, else ACE Compressor as a peak catcher (20:1, 0.1 ms;
              not a brickwall: Hypnomix Main shows the true peak against the ceiling)
Not built (Ardour ships no equivalent): Tame (multiband dynamics). Plug-ins already before Hypnomix Main on the
master are replaced only after you say so.]]
}

-- The chain, in order. Controls are found by their label (as plugin_get_description lists them), so a control
-- that is not there is reported instead of a wrong one being set. "optional" controls are newer ones an older
-- build's plug-in may lack (noted, not reported as missed); an "optional" stage is left out when not installed;
-- an "off" stage is added switched off.
local STOCK = {
	{ stage = "Low cut", lua = "ACE High/Low Pass Filter",
	  set = { { "High Pass Steepness", 1 }, { "High Pass Cut off frequency", 25 }, { "High Pass Resonance", 0.7071 },
	          { "Low Pass Steepness", 0 } } },
	{ stage = "Tone", lv2 = "urn:ardour:a-eq",
	  set = { { "Frequency L", 90 }, { "Gain L", 0 }, { "Frequency 1", 300 }, { "Gain 1", 0 },
	          { "Frequency 2", 3000 }, { "Gain 2", 0 }, { "Frequency H", 10000 }, { "Gain H", 0 },
	          { "Master Gain", 0 }, { "Filter 3", 0 }, { "Filter 4", 0 } } },
	{ stage = "Glue", lv2 = "urn:ardour:a-comp#stereo",
	  set = { { "Attack", "glue_attack" }, { "Release", 150 }, { "Knee", 2 }, { "Ratio", 2 },
	          { "Threshold", -12 }, { "Makeup", 0 },
	          { "Range", 3, optional = true }, { "Auto Release", 1, optional = true }, { "Mix", 100, optional = true } } },
	{ stage = "Warmth", lv2 = "urn:hypnomix:saturator", optional = true, off = true,
	  set = { { "Drive", 0 }, { "Curve", 0 }, { "Output", 0 }, { "Mix", 100 } } },
	{ stage = "Width", lv2 = "urn:hypnomix:utility",
	  set = { { "Bass Mono", 1 }, { "Bass Mono Frequency", 120 }, { "Width", 100 } },
	  fallback = { stage = "Width", lua = "Hypnomix Bass Mono", set = { { "Mono below", 120 } } } },
	{ stage = "Drive", lua = "ACE Amplifier", set = { { "Gain", 0 } } },
	{ stage = "Limiter", lv2 = "urn:hypnomix:limiter",
	  set = { { "Gain", 0 }, { "Ceiling", "ceiling" }, { "Release", "release" }, { "Lookahead", 1.5 }, { "True Peak", 1 } },
	  fallback = { stage = "Limiter", lv2 = "http://gareus.org/oss/lv2/dpl#stereo",
	  set = { { "Input Gain", 0 }, { "Threshold", "ceiling" }, { "Release", "release_s" } },
	  fallback = { stage = "Limiter", lv2 = "urn:ardour:a-comp#stereo",
	               set = { { "Attack", 0.1 }, { "Release", "release" }, { "Knee", 0 }, { "Ratio", 20 },
	                       { "Threshold", "ceiling" }, { "Makeup", 0 } } } } },
}
-- the song card's limiter character (the same as the REAPER chain's)
local CHARACTER = { [0] = { release = 120, glue_attack = 30 }, [1] = { release = 60, glue_attack = 30 },
                    [2] = { release = 20, glue_attack = 10 } }

function factory (unused_params)
	return function ()
		hypnomix_chain = hypnomix_chain or {}

		local function plugin_of (proc)
			if proc:isnil () then return nil end
			local pi = proc:to_insert ()
			if pi:isnil () then return nil end
			return pi:plugin (0)
		end

		-- the master's processors as the processor box shows them, and where Hypnomix Main is among them
		local function visible (route)
			local list, i = {}, 0
			while true do
				local p = route:nth_processor (i)
				if p:isnil () then break end
				if p:display_to_user () then list[#list + 1] = p end
				i = i + 1
			end
			return list
		end
		-- the n (as set_processor_param counts: control ports only) of the input control with this label
		local function control_n (pl, label)
			local n = 0
			for i = 0, pl:parameter_count () - 1 do
				if pl:parameter_is_control (i) then
					if pl:parameter_is_input (i) and pl:parameter_label (i) == label then return n end
					n = n + 1
				end
			end
			return nil
		end
		local function fader_index (route)
			for j, p in ipairs (visible (route)) do
				if not p:to_amp ():isnil () then return j - 1 end
			end
			return -1
		end
		local function find_main (route)
			for j, p in ipairs (visible (route)) do
				local pl = plugin_of (p)
				if pl and pl:name () == "Hypnomix Main" then return j - 1, p end
			end
			return nil
		end

		local function new_proc (st)
			local p
			if st.lua then
				p = ARDOUR.LuaAPI.new_luaproc (Session, st.lua)
			else
				p = ARDOUR.LuaAPI.new_plugin (Session, st.lv2, ARDOUR.PluginType.LV2, "")
			end
			if p:isnil () then return nil end
			return p
		end

		local master = Session:master_out ()
		if master:isnil () then print ("hypnomix: this session has no master bus"); return end

		-- Hypnomix Main last before the fader, and its song card
		local mi, main = find_main (master)
		if not main then
			main = ARDOUR.LuaAPI.new_luaproc (Session, "Hypnomix Main")
			if main:isnil () then print ("hypnomix: Hypnomix Main is not installed"); return end
			master:add_processor_by_index (main, fader_index (master), nil, true)
			mi, main = find_main (master)
		end
		local card = plugin_of (main)
		local function card_value (label, default)
			for i = 0, card:parameter_count () - 1 do
				if card:parameter_is_input (i) and card:parameter_label (i) == label then return card:get_parameter (i) end
			end
			return default
		end
		local ceiling = card_value ("Ceiling dBTP", -1)
		local ch = CHARACTER[math.floor (card_value ("Limiter", 0) + 0.5)] or CHARACTER[0]
		local vars = { ceiling = ceiling, release = ch.release, release_s = ch.release / 1000, glue_attack = ch.glue_attack }

		-- plug-ins already before Main: ask before replacing them
		local before = {}
		for j, p in ipairs (visible (master)) do
			if j - 1 >= mi then break end
			if plugin_of (p) then before[#before + 1] = p end
		end
		if #before > 0 then
			local names = {}
			for _, p in ipairs (before) do names[#names + 1] = p:display_name () end
			local replace = hypnomix_chain.replace
			if replace == nil and LuaDialog then
				local md = LuaDialog.Message ("Hypnomix mastering chain",
					"The master already has plug-ins before Hypnomix Main:\n" .. table.concat (names, ", ") ..
					"\n\nReplace them with the hypnomix chain?", LuaDialog.MessageType.Question, LuaDialog.ButtonType.Yes_No)
				replace = md:run () == LuaDialog.Response.Yes
			end
			if not replace then print ("hypnomix: kept the plug-ins on the master; nothing built"); return end
			for _, p in ipairs (before) do master:remove_processor (p, nil, true) end
			mi = find_main (master)
		end

		local built, missed, older = {}, {}, {}
		for _, st in ipairs (STOCK) do
			local p = new_proc (st)
			while not p and st.fallback do st = st.fallback; p = new_proc (st) end
			if not p then
				if st.optional then
					older[#older + 1] = st.stage .. " left out (" .. (st.lua or st.lv2) .. " is not installed)"
				else
					missed[#missed + 1] = st.stage .. " (" .. (st.lua or st.lv2) .. " is not installed)"
				end
			else
				local pl = plugin_of (p)
				for _, s in ipairs (st.set) do
					local label, v = s[1], s[2]
					if type (v) == "string" then v = vars[v] end
					local n = control_n (pl, label)
					if not n then
						local what = st.stage .. ": " .. pl:name () .. " has no control \"" .. label .. "\""
						if s.optional then older[#older + 1] = what .. " (an older build)" else missed[#missed + 1] = what end
					else
						ARDOUR.LuaAPI.set_processor_param (p, n, v)
					end
				end
				master:add_processor_by_index (p, mi, nil, true)
				mi = mi + 1
				if st.off then
					p:deactivate ()
					built[#built + 1] = st.stage .. ": " .. pl:name () .. " (off)"
				else
					built[#built + 1] = st.stage .. ": " .. pl:name ()
				end
			end
		end
		print ("hypnomix: built " .. #built .. " plug-ins before Hypnomix Main on the master")
		for _, b in ipairs (built) do print ("  " .. b) end
		for _, m in ipairs (missed) do print ("  not set: " .. m) end
		for _, o in ipairs (older) do print ("  note: " .. o) end
		hypnomix_chain.built, hypnomix_chain.missed, hypnomix_chain.older = built, missed, older
	end
end
