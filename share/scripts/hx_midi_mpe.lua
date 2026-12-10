ardour {
   ["type"]    = "dsp",
   name        = "HypnoMix MPE Control",
   category    = "midi_effect",
   author      = "HypnoMix",
   license     = "MIT",
   description = [[HypnoMix MPE Control

Shapes all 5 dimensions of MPE expression in real time: Pitch Bend scaling, Slide (CC 74) range & curve, Pressure (Channel Aftertouch) range & curve, and Velocity curve.
]]
}

function dsp_ioconfig ()
   return { { midi_in = 1, midi_out = 1, audio_in = -1, audio_out = -1 }, }
end

function dsp_params ()
   return {
      { type = "input", name = "Bend Scale",    min = 0.0,  max = 200.0, default = 100.0, doc = "pitch bend scale percentage" },
      { type = "input", name = "Slide Min",     min = 0,    max = 127,   default = 0,     integer = true, doc = "CC 74 minimum output" },
      { type = "input", name = "Slide Max",     min = 0,    max = 127,   default = 127,   integer = true, doc = "CC 74 maximum output" },
      { type = "input", name = "Slide Curve",   min = -1.0, max = 1.0,   default = 0.0,   doc = "CC 74 curve (-1 log .. +1 exp)" },
      { type = "input", name = "Press Min",     min = 0,    max = 127,   default = 0,     integer = true, doc = "Channel Pressure minimum output" },
      { type = "input", name = "Press Max",     min = 0,    max = 127,   default = 127,   integer = true, doc = "Channel Pressure maximum output" },
      { type = "input", name = "Press Curve",   min = -1.0, max = 1.0,   default = 0.0,   doc = "Channel Pressure curve (-1 log .. +1 exp)" },
      { type = "input", name = "Vel Curve",     min = -1.0, max = 1.0,   default = 0.0,   doc = "Note-On velocity curve (-1 soft .. +1 hard)" },
      { type = "input", name = "Bypass",        min = 0,    max = 1,     default = 0,     toggled = true, doc = "bypass MPE expression shaping" },
   }
end

local function shape_7bit (val, lo, hi, curve)
   local u = val / 127.0
   if u < 0.0 then u = 0.0 elseif u > 1.0 then u = 1.0 end
   if math.abs (curve) > 1e-4 then
      u = u ^ (3.0 ^ (-curve))
   end
   local out = math.floor (lo + u * (hi - lo) + 0.5)
   if out < 0 then return 0 elseif out > 127 then return 127 end
   return out
end

function dsp_run (_, _, _)
   assert (type (midiout) == "table")
   local ctrl       = CtrlPorts:array ()
   local bend_scale = (ctrl[1] or 100.0) * 0.01
   local sl_min     = math.floor ((ctrl[2] or 0) + 0.5)
   local sl_max     = math.floor ((ctrl[3] or 127) + 0.5)
   local sl_curve   = ctrl[4] or 0.0
   local pr_min     = math.floor ((ctrl[5] or 0) + 0.5)
   local pr_max     = math.floor ((ctrl[6] or 127) + 0.5)
   local pr_curve   = ctrl[7] or 0.0
   local vel_curve  = ctrl[8] or 0.0
   local bypass     = (ctrl[9] or 0) > 0.5

   local k = 1
   for _, ev in ipairs (midiin) do
      local status, d1, d2 = table.unpack (ev.data)
      if not status or bypass then
         midiout[k] = ev
         k = k + 1
      else
         local ch  = status & 0x0f
         local msg = status & 0xf0

         if msg == 0xe0 and d1 and d2 then
            local raw = (d2 << 7) | d1
            local centered = (raw - 8192) * bend_scale
            local out_raw = math.floor (centered + 8192.5)
            if out_raw < 0 then out_raw = 0 elseif out_raw > 16383 then out_raw = 16383 end
            midiout[k] = { time = ev.time, data = { 0xe0 + ch, out_raw & 0x7f, (out_raw >> 7) & 0x7f } }
            k = k + 1

         elseif msg == 0xb0 and d1 == 74 and d2 then
            local s = shape_7bit (d2, sl_min, sl_max, sl_curve)
            midiout[k] = { time = ev.time, data = { 0xb0 + ch, 74, s } }
            k = k + 1

         elseif msg == 0xd0 and d1 then
            local p = shape_7bit (d1, pr_min, pr_max, pr_curve)
            midiout[k] = { time = ev.time, data = { 0xd0 + ch, p } }
            k = k + 1

         elseif msg == 0x90 and d1 and d2 and d2 > 0 then
            local v = math.max (1, shape_7bit (d2, 1, 127, vel_curve))
            midiout[k] = { time = ev.time, data = { 0x90 + ch, d1, v } }
            k = k + 1

         else
            midiout[k] = ev
            k = k + 1
         end
      end
   end
end
