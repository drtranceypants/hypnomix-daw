-- Headless test of Hypnomix Probe, Hypnomix Main, Hypnomix Bass Mono and the two mastering-chain actions.
-- Run by hypnomix/tests/test_lua_meters.py (which checks the numbers) with the bundled interpreter:
--   ARDOUR_DATA_PATH=<tree>/share:<bundle>/Resources <bundle>/lib/hypnomix9-lua hypnomix/tests/meters_test.lua
-- Environment: HM_DIR (a scratch folder for the session), HM_SCRIPTS (the folder with the .lua scripts).
-- It uses the Dummy backend's "Sine Wave 1K, 1/3 Oct" inputs: capture_5 is 1 kHz, capture_2 500 Hz, -18 dBFS peak.
-- Section 0 runs the meter directly on a buffer (no session); the others use a session.
-- Output: lines "R <where> <label>=<value>", "S <where> <avg us> <max us>", "C <text>", "OK" at the end.

local dir = os.getenv ("HM_DIR") or "/tmp/hm-meters-test"
local scripts = os.getenv ("HM_SCRIPTS") or "share/scripts"

-- 0. the meter called directly on a known buffer: 12 kHz at 45 degrees (every sample at 0.707 of the peak, so the
-- sample peak reads 3 dB under the true peak), through the C++ meter and the Lua fallback
local function direct (force_lua)
	hypnomix_force_lua = force_lua
	local ctrlmem = ARDOUR.DSP.DspShm (128)
	ctrlmem:clear ()
	CtrlPorts = { array = function () return ctrlmem:to_float (0):array () end }
	Session = { transport_rolling = function () return true end, transport_sample = function () return 0 end }
	ardour = function (t) end
	dofile (scripts .. "/hypnomix_probe.lua")
	dsp_init (48000)
	local mem = ARDOUR.DSP.DspShm (2048)
	local L, R = mem:to_float (0), mem:to_float (1024)
	local a, b = L:array (), R:array ()
	local ctrl = ctrlmem:to_float (0):array ()
	local labels = {}
	for i, p in ipairs (dsp_params ()) do labels[p.name] = i end
	local n0 = 0
	for k = 1, 10 do
		for i = 1, 1024 do
			local n = n0 + i - 1
			a[i] = 0.5 * math.sin (math.pi * n / 2 + math.pi / 4)
			b[i] = 0.05 * math.sin (2 * math.pi * 1000 * n / 48000)
		end
		n0 = n0 + 1024
		dsp_run ({ L, R }, { L, R }, 1024)
	end
	local where = force_lua and "direct-lua" or "direct"
	-- the cost: 1000 periods of 1024 samples, timed here (the same load for both meters)
	local t0 = os.clock ()
	for k = 1, 1000 do dsp_run ({ L, R }, { L, R }, 1024) end
	print (string.format ("S %s %.2f 0", where, (os.clock () - t0) / 1000 * 1e6))
	for _, name in ipairs ({ "Native meter", "Peak dBFS", "True peak dBTP", "Momentary LUFS", "raw kL", "raw kR", "raw b6", "raw b7" }) do
		print (string.format ("R %s %s=%.9g", where, name, ctrl[labels[name]]))
	end
end
direct (false)
direct (true)

backend = AudioEngine:set_backend ("None (Dummy)", "", "")
backend:set_device_name ("Sine Wave 1K, 1/3 Oct")
PBD.remove_directory (dir)
local s = create_session (dir, "meters", 48000)
assert (s, "could not create a session")
Session = s
print ("C period " .. s:get_block_size () .. " rate " .. s:nominal_sample_rate ())

local function track (name, n_in, ports)
	local tl = s:new_audio_track (n_in, 2, ARDOUR.RouteGroup (), 1, name, ARDOUR.PresentationInfo.max_order, ARDOUR.TrackMode.Normal, false) -- no auto-connect: it would add physical inputs later
	local t = tl:front ()
	t:input ():disconnect_all ()
	for c, p in ipairs (ports) do t:input ():audio (c - 1):connect (p) end
	t:monitoring_control ():set_value (ARDOUR.MonitorChoice.MonitorInput, PBD.GroupControlDisposition.NoGroup)
	return t
end

-- the index (as add_processor_by_index counts) of the fader: a probe goes just before it
local function fader_index (route)
	local i, j = 0, 0
	while true do
		local p = route:nth_processor (i)
		if p:isnil () then return -1 end
		if p:display_to_user () then
			if not p:to_amp ():isnil () then return j end
			j = j + 1
		end
		i = i + 1
	end
end

local function add (route, name)
	local p = ARDOUR.LuaAPI.new_luaproc (s, name)
	assert (not p:isnil (), name .. " did not load")
	assert (route:add_processor_by_index (p, fader_index (route), nil, true) == 0, name .. " could not be added")
	return p
end

local function dump (where, p)
	local pl = p:to_insert ():plugin (0)
	for i = 0, pl:parameter_count () - 1 do
		print (string.format ("R %s %s=%.9g", where, pl:parameter_label (i), pl:get_parameter (i)))
	end
end

local function stats (where, p)
	local ok, st = p:to_insert ():get_stats (0, 0, 0, 0)
	if ok then print (string.format ("S %s %.2f %.2f", where, st[3], st[2])) end
end

local function roll (secs)
	s:request_roll (ARDOUR.TransportRequestSource.TRS_UI)
	ARDOUR.LuaAPI.usleep (math.floor (secs * 1000000))
end
local function stop ()
	s:request_stop (false, false, ARDOUR.TransportRequestSource.TRS_UI)
	ARDOUR.LuaAPI.usleep (300000)
end

-- 1. the meters: stereo (L 1 kHz, R 500 Hz), mono (1 kHz), and Main on the master
local st = track ("Stereo", 2, { "system:capture_5", "system:capture_2" })
local mo = track ("Mono", 1, { "system:capture_5" })
local probe_st = add (st, "Hypnomix Probe")
local probe_mo = add (mo, "Hypnomix Probe")
mo:gain_control ():set_value (0, PBD.GroupControlDisposition.NoGroup) -- only Stereo reaches the master
local master = s:master_out ()
local main = add (master, "Hypnomix Main")
print ("C mono probe channels in=" .. probe_mo:input_streams ():n_audio () .. " out=" .. probe_mo:output_streams ():n_audio ())

roll (4.0)
dump ("stereo", probe_st)
dump ("mono", probe_mo)
dump ("main", main)
stats ("probe", probe_st)
stats ("main", main)
stop ()

-- 2. the mastering chain, built by the action script, then Match target (one round at a time)
ardour = function (t) end
dofile (scripts .. "/hypnomix_master_chain.lua")
hypnomix_chain = { replace = true }
factory () ()
local i = 0
while true do
	local p = master:nth_processor (i)
	if p:isnil () then break end
	if p:display_to_user () then print ("C master[" .. i .. "] " .. p:display_name ()) end
	if p:display_to_user () and not p:active () then print ("C inactive " .. p:display_name ()) end
	i = i + 1
end
for _, m in ipairs (hypnomix_chain.missed or {}) do print ("C missed " .. m) end
for _, m in ipairs (hypnomix_chain.older or {}) do print ("C older " .. m) end

dofile (scripts .. "/hypnomix_match_target.lua")
local match = factory ()
hypnomix_match = {}
roll (3.5)
for round = 1, 6 do
	hypnomix_match.said = nil
	match ()
	print ("C match " .. round .. ": " .. tostring (hypnomix_match.said))
	if hypnomix_match.said and hypnomix_match.said:find ("on target", 1, true) then break end
	ARDOUR.LuaAPI.usleep (3300000)
end
dump ("main-after", main)
local j = 0
while true do
	local p = master:nth_processor (j)
	if p:isnil () then break end
	if not p:to_insert ():isnil () then stats ("chain:" .. p:display_name (), p) end
	j = j + 1
end
stop ()

-- 2b. build again over the existing chain: it is replaced (asked first in the GUI; here replace = true)
dofile (scripts .. "/hypnomix_master_chain.lua")
hypnomix_chain = { replace = true }
factory () ()
i = 0
while true do
	local p = master:nth_processor (i)
	if p:isnil () then break end
	if p:display_to_user () then print ("C rebuilt[" .. i .. "] " .. p:display_name ()) end
	i = i + 1
end
-- and with replace = false nothing changes
hypnomix_chain = { replace = false }
factory () ()
print ("C kept " .. tostring (hypnomix_chain.built == nil))

-- 3. bass mono alone: a stereo signal of 500 Hz (L) and 1 kHz (R) keeps its width above 120 Hz
local bm = track ("Bass mono", 2, { "system:capture_2", "system:capture_5" })
bm:gain_control ():set_value (0, PBD.GroupControlDisposition.NoGroup)
add (bm, "Hypnomix Bass Mono")
local probe_bm = add (bm, "Hypnomix Probe")
roll (3.5)
dump ("bassmono", probe_bm)
stop ()

s:save_state ("", false, false, false, false, false)
close_session ()

print ("OK")
