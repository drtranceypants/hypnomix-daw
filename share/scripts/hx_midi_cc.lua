ardour {
   ["type"]    = "dsp",
   name        = "HypnoMix MIDI CC",
   category    = "midi_effect",
   author      = "HypnoMix",
   license     = "MIT",
   description = [[HypnoMix MIDI CC

Remaps, scales, inverts, or manually generates MIDI Control Change (CC) messages in real time.
]]
}

function dsp_ioconfig ()
   return { { midi_in = 1, midi_out = 1, audio_in = -1, audio_out = -1 }, }
end

function dsp_params ()
   return {
      { type = "input", name = "Source CC",     min = 0, max = 127, default = 1,   integer = true, doc = "incoming CC number to transform" },
      { type = "input", name = "Target CC",     min = 0, max = 127, default = 74,  integer = true, doc = "outgoing CC number" },
      { type = "input", name = "Min Out",       min = 0, max = 127, default = 0,   integer = true, doc = "scaled minimum CC output" },
      { type = "input", name = "Max Out",       min = 0, max = 127, default = 127, integer = true, doc = "scaled maximum CC output" },
      { type = "input", name = "Invert",        min = 0, max = 1,   default = 0,   toggled = true, doc = "invert CC direction" },
      { type = "input", name = "Manual Value",  min = -1, max = 127, default = -1, integer = true, doc = "emit target CC when changed (-1 = off)" },
      { type = "input", name = "Pass Original", min = 0, max = 1,   default = 0,   toggled = true, doc = "also pass through source CC unchanged" },
      { type = "input", name = "Channel",       min = 0, max = 16,  default = 0,   integer = true, doc = "MIDI channel for Manual Value (0 = Ch 1)" },
      { type = "input", name = "Bypass",        min = 0, max = 1,   default = 0,   toggled = true, doc = "bypass CC remapping" },
   }
end

local last_manual = -1

local function clamp_cc (v)
   v = math.floor (v + 0.5)
   if v < 0 then return 0 end
   if v > 127 then return 127 end
   return v
end

function dsp_run (_, _, _)
   assert (type (midiout) == "table")
   local ctrl      = CtrlPorts:array ()
   local src_cc    = math.floor ((ctrl[1] or 1) + 0.5)
   local dst_cc    = math.floor ((ctrl[2] or 74) + 0.5)
   local min_out   = math.floor ((ctrl[3] or 0) + 0.5)
   local max_out   = math.floor ((ctrl[4] or 127) + 0.5)
   local invert    = (ctrl[5] or 0) > 0.5
   local manual    = math.floor ((ctrl[6] or -1) + 0.5)
   local pass_orig = (ctrl[7] or 0) > 0.5
   local man_ch    = math.max (0, math.min (15, math.floor ((ctrl[8] or 0) + 0.5)))
   local bypass    = (ctrl[9] or 0) > 0.5

   local k = 1
   if not bypass and manual >= 0 and manual ~= last_manual then
      last_manual = manual
      midiout[k] = { time = 1, data = { 0xb0 + man_ch, clamp_cc (dst_cc), clamp_cc (manual) } }
      k = k + 1
   elseif manual < 0 then
      last_manual = -1
   end

   for _, ev in ipairs (midiin) do
      local status, num, val = table.unpack (ev.data)
      if not status or bypass then
         midiout[k] = ev
         k = k + 1
      else
         local ch  = status & 0x0f
         local msg = status & 0xf0
         if msg == 0xb0 and num == src_cc and val then
            if pass_orig and src_cc ~= dst_cc then
               midiout[k] = ev
               k = k + 1
            end
            local u = val / 127.0
            if invert then u = 1.0 - u end
            local mapped = clamp_cc (min_out + u * (max_out - min_out))
            midiout[k] = { time = ev.time, data = { 0xb0 + ch, clamp_cc (dst_cc), mapped } }
            k = k + 1
         else
            midiout[k] = ev
            k = k + 1
         end
      end
   end
end
