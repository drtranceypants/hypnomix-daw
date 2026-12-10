ardour {
   ["type"]    = "dsp",
   name        = "HypnoMix Velocity",
   category    = "midi_effect",
   author      = "HypnoMix",
   license     = "MIT",
   description = [[HypnoMix Velocity

Shapes incoming MIDI note velocities with Drive, Compand, Randomization, Out Low/High range, and Clip/Gate/Fixed modes.
]]
}

function dsp_ioconfig ()
   return { { midi_in = 1, midi_out = 1, audio_in = -1, audio_out = -1 }, }
end

function dsp_params ()
   return {
      {
         type = "input", name = "Mode", min = 0, max = 2, default = 0, integer = true,
         doc = "velocity shaping mode",
         scalepoints = { ["Clip"] = 0, ["Gate"] = 1, ["Fixed"] = 2 },
      },
      { type = "input", name = "Out Low",    min = 1,   max = 127, default = 1,   integer = true, doc = "minimum output velocity" },
      { type = "input", name = "Out High",   min = 1,   max = 127, default = 127, integer = true, doc = "maximum output velocity" },
      { type = "input", name = "Drive",      min = -1.0, max = 1.0, default = 0.0, doc = "nonlinear velocity curve (-1 soft .. +1 hard)" },
      { type = "input", name = "Compand",    min = -1.0, max = 1.0, default = 0.0, doc = "compress (<0) or expand (>0) dynamic range" },
      { type = "input", name = "Random",     min = 0,   max = 64,  default = 0,   integer = true, doc = "random velocity spread (+/-)" },
      { type = "input", name = "Fixed Vel",  min = 1,   max = 127, default = 100, integer = true, doc = "velocity when Mode = Fixed" },
      { type = "input", name = "In Low",     min = 1,   max = 127, default = 1,   integer = true, doc = "input low threshold (for Gate/Range)" },
      { type = "input", name = "In High",    min = 1,   max = 127, default = 127, integer = true, doc = "input high threshold (for Gate/Range)" },
      { type = "input", name = "Bypass",     min = 0,   max = 1,   default = 0,   toggled = true, doc = "bypass velocity shaping" },
   }
end

local rng = 0x517CC1B7
local gated_notes = {}

local function next_rand ()
   rng = (rng * 1664525 + 1013904223) & 0xffffffff
   return ((rng >> 8) / 8388608.0) - 1.0
end

local function clamp_vel (v)
   v = math.floor (v + 0.5)
   if v < 1 then return 1 end
   if v > 127 then return 127 end
   return v
end

function dsp_run (_, _, _)
   assert (type (midiout) == "table")
   local ctrl    = CtrlPorts:array ()
   local mode    = math.floor ((ctrl[1] or 0) + 0.5)
   local out_lo  = math.floor ((ctrl[2] or 1) + 0.5)
   local out_hi  = math.floor ((ctrl[3] or 127) + 0.5)
   local drive   = ctrl[4] or 0.0
   local compand = ctrl[5] or 0.0
   local rnd     = ctrl[6] or 0.0
   local fixed   = math.floor ((ctrl[7] or 100) + 0.5)
   local in_lo   = math.floor ((ctrl[8] or 1) + 0.5)
   local in_hi   = math.floor ((ctrl[9] or 127) + 0.5)
   local bypass  = (ctrl[10] or 0) > 0.5

   if out_hi < out_lo then out_lo, out_hi = out_hi, out_lo end
   if in_hi < in_lo then in_lo, in_hi = in_hi, in_lo end

   local k = 1
   for _, ev in ipairs (midiin) do
      local status, num, val = table.unpack (ev.data)
      if not status or bypass then
         midiout[k] = ev
         k = k + 1
      else
         local ch  = status & 0x0f
         local msg = status & 0xf0

         if msg == 0x90 and val and val > 0 then
            if mode == 1 and (val < in_lo or val > in_hi) then
               if not gated_notes[ch] then gated_notes[ch] = {} end
               gated_notes[ch][num] = (gated_notes[ch][num] or 0) + 1
            else
               local v
               if mode == 2 then
                  v = fixed
               else
                  local span = math.max (1, in_hi - in_lo)
                  local u = (val - in_lo) / span
                  if u < 0.0 then u = 0.0 elseif u > 1.0 then u = 1.0 end
                  -- Compand around midpoint 0.5
                  if math.abs (compand) > 1e-4 then
                     local c = u - 0.5
                     local g = 1.0 + compand
                     u = 0.5 + c * g
                     if u < 0.0 then u = 0.0 elseif u > 1.0 then u = 1.0 end
                  end
                  -- Drive power curve
                  if math.abs (drive) > 1e-4 then
                     local exp_v = 3.0 ^ (-drive)
                     u = u ^ exp_v
                  end
                  v = out_lo + u * (out_hi - out_lo)
               end
               if rnd > 0 then
                  v = v + next_rand () * rnd
               end
               midiout[k] = { time = ev.time, data = { 0x90 + ch, num, clamp_vel (v) } }
               k = k + 1
            end

         elseif msg == 0x80 or (msg == 0x90 and (not val or val == 0)) then
            if gated_notes[ch] and gated_notes[ch][num] and gated_notes[ch][num] > 0 then
               gated_notes[ch][num] = gated_notes[ch][num] - 1
               if gated_notes[ch][num] <= 0 then gated_notes[ch][num] = nil end
            else
               midiout[k] = ev
               k = k + 1
            end

         elseif msg == 0xb0 and (num == 120 or num == 123) then
            gated_notes[ch] = {}
            midiout[k] = ev
            k = k + 1
         else
            midiout[k] = ev
            k = k + 1
         end
      end
   end
end
