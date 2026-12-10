ardour {
   ["type"]    = "dsp",
   name        = "HypnoMix Pitch",
   category    = "midi_effect",
   author      = "HypnoMix",
   license     = "MIT",
   description = [[HypnoMix Pitch

Transposes incoming MIDI notes by -48..+48 semitones with configurable Lowest Note, Range, and Block/Fold boundary handling plus reference-counted note-off pairing.
]]
}

function dsp_ioconfig ()
   return { { midi_in = 1, midi_out = 1, audio_in = -1, audio_out = -1 }, }
end

function dsp_params ()
   return {
      { type = "input", name = "Pitch",   min = -48, max = 48,  default = 0,   integer = true, doc = "transpose in semitones" },
      { type = "input", name = "Lowest",  min = 0,   max = 127, default = 0,   integer = true, doc = "lowest allowed output note" },
      { type = "input", name = "Range",   min = 1,   max = 127, default = 127, integer = true, doc = "allowed range above Lowest" },
      {
         type = "input", name = "Mode", min = 0, max = 1, default = 0, integer = true,
         doc = "handling for notes outside Lowest..Lowest+Range",
         scalepoints = { ["Block"] = 0, ["Fold"] = 1 },
      },
      { type = "input", name = "Bypass",  min = 0, max = 1, default = 0, toggled = true, doc = "bypass pitch transpose" },
   }
end

local active_in = {}
local refcount  = {}

local function chan_tables (ch)
   if not active_in[ch] then active_in[ch] = {} end
   if not refcount[ch] then refcount[ch] = {} end
   return active_in[ch], refcount[ch]
end

function dsp_run (_, _, _)
   assert (type (midiout) == "table")
   local ctrl   = CtrlPorts:array ()
   local shift  = math.floor ((ctrl[1] or 0) + 0.5)
   local low    = math.floor ((ctrl[2] or 0) + 0.5)
   local range  = math.floor ((ctrl[3] or 127) + 0.5)
   local mode   = math.floor ((ctrl[4] or 0) + 0.5)
   local bypass = (ctrl[5] or 0) > 0.5
   local high   = math.min (127, low + range)

   local k = 1
   for _, ev in ipairs (midiin) do
      local status, num, val = table.unpack (ev.data)
      if not status then
         midiout[k] = ev
         k = k + 1
      else
         local ch  = status & 0x0f
         local msg = status & 0xf0

         if msg == 0x90 and val and val > 0 then
            local a_in, r_cnt = chan_tables (ch)
            local out_note = bypass and num or (num + shift)
            if not bypass then
               if mode == 1 then
                  -- Fold by octaves into [low, high]
                  while out_note < low and out_note + 12 <= 127 do out_note = out_note + 12 end
                  while out_note > high and out_note - 12 >= 0 do out_note = out_note - 12 end
                  if out_note < low then out_note = low elseif out_note > high then out_note = high end
               else
                  if out_note < low or out_note > high or out_note < 0 or out_note > 127 then
                     out_note = nil
                  end
               end
            end

            if not a_in[num] then a_in[num] = {} end
            if out_note ~= nil and out_note >= 0 and out_note <= 127 then
               table.insert (a_in[num], out_note)
               local c = (r_cnt[out_note] or 0) + 1
               r_cnt[out_note] = c
               if c == 1 then
                  midiout[k] = { time = ev.time, data = { 0x90 + ch, out_note, val } }
                  k = k + 1
               end
            else
               table.insert (a_in[num], -1)
            end

         elseif msg == 0x80 or (msg == 0x90 and (not val or val == 0)) then
            local a_in, r_cnt = chan_tables (ch)
            local q = a_in[num]
            if q and #q > 0 then
               local out_note = table.remove (q, 1)
               if out_note >= 0 then
                  local c = (r_cnt[out_note] or 0) - 1
                  if c <= 0 then
                     r_cnt[out_note] = nil
                     midiout[k] = { time = ev.time, data = { 0x80 + ch, out_note, 0 } }
                     k = k + 1
                  else
                     r_cnt[out_note] = c
                  end
               end
            else
               midiout[k] = ev
               k = k + 1
            end

         elseif msg == 0xb0 and (num == 120 or num == 123) then
            active_in[ch] = {}
            refcount[ch] = {}
            midiout[k] = ev
            k = k + 1
         else
            midiout[k] = ev
            k = k + 1
         end
      end
   end
end
