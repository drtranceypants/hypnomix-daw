ardour {
   ["type"]    = "dsp",
   name        = "HypnoMix Random",
   category    = "midi_effect",
   author      = "HypnoMix",
   license     = "MIT",
   description = [[HypnoMix Random

Randomizes or cycles incoming MIDI note pitches with configurable Chance (0-100%), Choices, Scale step, Add/Sub/Bi polarity, Random/Alt modes, and reference-counted note-off pairing.
]]
}

function dsp_ioconfig ()
   return { { midi_in = 1, midi_out = 1, audio_in = -1, audio_out = -1 }, }
end

function dsp_params ()
   return {
      { type = "input", name = "Chance",  min = 0.0, max = 100.0, default = 50.0, doc = "probability (%) to apply pitch shift" },
      { type = "input", name = "Choices", min = 1,   max = 24,    default = 4,    integer = true, doc = "number of step choices" },
      { type = "input", name = "Scale",   min = 1,   max = 24,    default = 1,    integer = true, doc = "semitones per choice step" },
      {
         type = "input", name = "Sign", min = 0, max = 2, default = 0, integer = true,
         doc = "pitch offset direction",
         scalepoints = { ["Add"] = 0, ["Sub"] = 1, ["Bi"] = 2 },
      },
      {
         type = "input", name = "Mode", min = 0, max = 1, default = 0, integer = true,
         doc = "random or deterministic alternating cycle",
         scalepoints = { ["Random"] = 0, ["Alt"] = 1 },
      },
      { type = "input", name = "Bypass", min = 0, max = 1, default = 0, toggled = true, doc = "bypass pitch randomization" },
   }
end

local rng = 0x243F6A88
local alt_step = 0
local active_in = {}
local refcount  = {}

local function rand_u32 ()
   rng = (rng * 1664525 + 1013904223) & 0xffffffff
   return rng
end

local function chan_tables (ch)
   if not active_in[ch] then active_in[ch] = {} end
   if not refcount[ch] then refcount[ch] = {} end
   return active_in[ch], refcount[ch]
end

function dsp_run (_, _, _)
   assert (type (midiout) == "table")
   local ctrl    = CtrlPorts:array ()
   local chance  = (ctrl[1] or 50.0) * 0.01
   local choices = math.max (1, math.floor ((ctrl[2] or 4) + 0.5))
   local step    = math.max (1, math.floor ((ctrl[3] or 1) + 0.5))
   local sign    = math.floor ((ctrl[4] or 0) + 0.5)
   local mode    = math.floor ((ctrl[5] or 0) + 0.5)
   local bypass  = (ctrl[6] or 0) > 0.5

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
            local out_note = num
            if not bypass then
               local roll = (rand_u32 () >> 8) / 16777216.0
               if roll < chance then
                  local idx
                  if mode == 1 then
                     alt_step = (alt_step % choices) + 1
                     idx = alt_step
                  else
                     idx = (rand_u32 () % choices) + 1
                  end
                  local delta = idx * step
                  if sign == 1 then
                     delta = -delta
                  elseif sign == 2 and ((rand_u32 () & 1) == 1) then
                     delta = -delta
                  end
                  out_note = num + delta
                  if out_note < 0 then out_note = 0 elseif out_note > 127 then out_note = 127 end
               end
            end

            if not a_in[num] then a_in[num] = {} end
            table.insert (a_in[num], out_note)
            local c = (r_cnt[out_note] or 0) + 1
            r_cnt[out_note] = c
            if c == 1 then
               midiout[k] = { time = ev.time, data = { 0x90 + ch, out_note, val } }
               k = k + 1
            end

         elseif msg == 0x80 or (msg == 0x90 and (not val or val == 0)) then
            local a_in, r_cnt = chan_tables (ch)
            local q = a_in[num]
            if q and #q > 0 then
               local out_note = table.remove (q, 1)
               local c = (r_cnt[out_note] or 0) - 1
               if c <= 0 then
                  r_cnt[out_note] = nil
                  midiout[k] = { time = ev.time, data = { 0x80 + ch, out_note, 0 } }
                  k = k + 1
               else
                  r_cnt[out_note] = c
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
