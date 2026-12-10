ardour {
   ["type"]    = "dsp",
   name        = "HypnoMix Microtuner",
   category    = "midi_effect",
   author      = "HypnoMix",
   license     = "MIT",
   description = [[HypnoMix Microtuner

Retunes incoming MIDI notes to microtonal temperaments (Just Intonation, Pythagorean, Meantone, Bohlen-Pierce, 19-TET, 24-TET, Maqam Rast, Slendro) using polyphonic MPE per-note pitch bend across channels 2-16.
]]
}

function dsp_ioconfig ()
   return { { midi_in = 1, midi_out = 1, audio_in = -1, audio_out = -1 }, }
end

function dsp_params ()
   return {
      {
         type = "input", name = "Tuning", min = 0, max = 8, default = 1, integer = true,
         doc = "microtonal scale / temperament preset",
         scalepoints = {
            ["12-TET (Equal)"]      = 0,
            ["Just Intonation"]     = 1,
            ["Pythagorean"]         = 2,
            ["Quarter-Comma Mean"]  = 3,
            ["Bohlen-Pierce"]       = 4,
            ["19-TET"]              = 5,
            ["24-TET Quarter-Tone"] = 6,
            ["Maqam Rast"]          = 7,
            ["Slendro (5-tone)"]    = 8,
         },
      },
      {
         type = "input", name = "Root", min = 0, max = 11, default = 0, integer = true,
         doc = "reference root pitch class",
         scalepoints = {
            ["C"] = 0, ["C#"] = 1, ["D"] = 2, ["D#"] = 3, ["E"] = 4, ["F"] = 5,
            ["F#"] = 6, ["G"] = 7, ["G#"] = 8, ["A"] = 9, ["A#"] = 10, ["B"] = 11,
         },
      },
      { type = "input", name = "MPE Bend Range", min = 2, max = 96, default = 48, integer = true, doc = "synth MPE pitch bend range in semitones" },
      { type = "input", name = "Fine Detune",    min = -50.0, max = 50.0, default = 0.0, doc = "global detune in cents" },
      { type = "input", name = "Bypass",         min = 0, max = 1, default = 0, toggled = true, doc = "bypass microtonal retuning" },
   }
end

-- Cents deviations from 12-TET for 12-note-per-octave tunings
local TABLES_12 = {
   [0] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },                                              -- 12-TET
   [1] = { 0, 11.73, 3.91, 15.64, -13.69, -1.96, -9.78, 1.96, 13.69, -15.64, 17.60, -11.73 }, -- 5-Limit Just
   [2] = { 0, -9.78, 3.91, -5.87, 7.82, -1.96, 11.73, 1.96, -7.82, 5.87, -3.91, 9.78 },       -- Pythagorean
   [3] = { 0, -24.0, -6.84, 10.26, -13.69, 3.42, -20.53, -3.42, -27.37, -10.26, 6.84, -17.11 },-- 1/4-Comma Meantone
   [7] = { 0, 0, 4.0, -45.0, -14.0, -2.0, 0, 2.0, 0, -16.0, -45.0, -12.0 },                   -- Maqam Rast (neutral 3rd & 7th)
}

-- Round-robin MPE member channels (0-indexed 1..15 = MIDI channels 2..16)
local next_ch = 1
local active_notes = {} -- active_notes[in_ch][in_note] = { { ch = mpe_ch, note = out_note }, ... }

local function target_semitones (note, root, tuning)
   local rel = note - (60 + root)
   if tuning == 4 then
      -- Bohlen-Pierce: 13 steps per tritave (3:1 = 1901.955 cents)
      return (60 + root) + rel * (19.01955 / 13.0)
   elseif tuning == 5 then
      -- 19-TET: 19 equal steps per octave
      return (60 + root) + rel * (12.0 / 19.0)
   elseif tuning == 6 then
      -- 24-TET Quarter-Tone: 50 cents per MIDI step
      return (60 + root) + rel * 0.5
   elseif tuning == 8 then
      -- Slendro: 5 equal steps per octave (240 cents per step)
      return (60 + root) + rel * (12.0 / 5.0)
   else
      local tbl = TABLES_12[tuning] or TABLES_12[0]
      local deg = (note - root) % 12
      local cents = tbl[deg + 1] or 0.0
      return note + (cents * 0.01)
   end
end

local function alloc_mpe_ch ()
   local c = next_ch
   next_ch = next_ch + 1
   if next_ch > 15 then next_ch = 1 end
   return c
end

function dsp_run (_, _, _)
   assert (type (midiout) == "table")
   local ctrl     = CtrlPorts:array ()
   local tuning   = math.floor ((ctrl[1] or 1) + 0.5)
   local root     = math.floor ((ctrl[2] or 0) + 0.5) % 12
   local bend_rng = math.max (2, math.min (96, math.floor ((ctrl[3] or 48) + 0.5)))
   local fine_st  = (ctrl[4] or 0.0) * 0.01
   local bypass   = (ctrl[5] or 0) > 0.5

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
            local desired_st = target_semitones (num, root, tuning) + fine_st
            local base_note  = math.floor (desired_st + 0.5)
            if base_note < 0 then base_note = 0 elseif base_note > 127 then base_note = 127 end
            local delta_st   = desired_st - base_note
            local norm_bend  = delta_st / bend_rng
            if norm_bend < -1.0 then norm_bend = -1.0 elseif norm_bend > 1.0 then norm_bend = 1.0 end
            local raw_bend   = math.floor (norm_bend * 8192.0 + 8192.5)
            if raw_bend < 0 then raw_bend = 0 elseif raw_bend > 16383 then raw_bend = 16383 end

            local mpe_ch = alloc_mpe_ch ()
            if not active_notes[ch] then active_notes[ch] = {} end
            if not active_notes[ch][num] then active_notes[ch][num] = {} end
            table.insert (active_notes[ch][num], { ch = mpe_ch, note = base_note })

            -- Send per-note MPE Pitch Bend immediately before Note-On on that member channel
            midiout[k] = { time = ev.time, data = { 0xe0 + mpe_ch, raw_bend & 0x7f, (raw_bend >> 7) & 0x7f } }
            k = k + 1
            midiout[k] = { time = ev.time, data = { 0x90 + mpe_ch, base_note, val } }
            k = k + 1

         elseif msg == 0x80 or (msg == 0x90 and (not val or val == 0)) then
            local q = active_notes[ch] and active_notes[ch][num]
            if q and #q > 0 then
               local entry = table.remove (q, 1)
               midiout[k] = { time = ev.time, data = { 0x80 + entry.ch, entry.note, 0 } }
               k = k + 1
            else
               midiout[k] = ev
               k = k + 1
            end

         elseif msg == 0xb0 and (num == 120 or num == 123) then
            active_notes = {}
            for mc = 0, 15 do
               midiout[k] = { time = ev.time, data = { 0xb0 + mc, num, 0 } }
               k = k + 1
            end
         else
            midiout[k] = ev
            k = k + 1
         end
      end
   end
end
