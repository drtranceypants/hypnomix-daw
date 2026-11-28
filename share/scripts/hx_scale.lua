ardour {
   ["type"]    = "dsp",
   name        = "HypnoMix Scale",
   category    = "midi_effect",
   author      = "HypnoMix",
   license     = "MIT",
   description = [[HypnoMix Scale

Snaps incoming MIDI notes to a chosen root and scale (major, minor, modes, pentatonics, or chromatic = off) with consistent note-off mapping so no note hangs even if the scale changes mid-note.
]]
}

function dsp_ioconfig ()
   return { { midi_in = 1, midi_out = 1, audio_in = -1, audio_out = -1 }, }
end

function dsp_params ()
   return {
      {
         type = "input", name = "Root", min = 0, max = 11, default = 0, integer = true,
         doc = "scale root pitch class",
         scalepoints = {
            ["C"] = 0, ["C#"] = 1, ["D"] = 2, ["D#"] = 3, ["E"] = 4, ["F"] = 5,
            ["F#"] = 6, ["G"] = 7, ["G#"] = 8, ["A"] = 9, ["A#"] = 10, ["B"] = 11,
         },
      },
      {
         type = "input", name = "Scale", min = 0, max = 10, default = 0, integer = true,
         doc = "scale type (0 = chromatic / off)",
         scalepoints = {
            ["Chromatic (Off)"] = 0,
            ["Major"] = 1,
            ["Minor"] = 2,
            ["Dorian"] = 3,
            ["Phrygian"] = 4,
            ["Lydian"] = 5,
            ["Mixolydian"] = 6,
            ["Locrian"] = 7,
            ["Harmonic Minor"] = 8,
            ["Major Pentatonic"] = 9,
            ["Minor Pentatonic"] = 10,
         },
      },
      {
         type = "input", name = "Direction", min = 0, max = 2, default = 0, integer = true,
         doc = "rounding direction for out-of-scale notes",
         scalepoints = { ["Nearest"] = 0, ["Down"] = 1, ["Up"] = 2 },
      },
      { type = "input", name = "Bypass", min = 0, max = 1, default = 0, toggled = true, doc = "bypass scale snapping" },
   }
end

local SCALES = {
   [1]  = { 0, 2, 4, 5, 7, 9, 11 }, -- Major (Ionian)
   [2]  = { 0, 2, 3, 5, 7, 8, 10 }, -- Minor (Aeolian)
   [3]  = { 0, 2, 3, 5, 7, 9, 10 }, -- Dorian
   [4]  = { 0, 1, 3, 5, 7, 8, 10 }, -- Phrygian
   [5]  = { 0, 2, 4, 6, 7, 9, 11 }, -- Lydian
   [6]  = { 0, 2, 4, 5, 7, 9, 10 }, -- Mixolydian
   [7]  = { 0, 1, 3, 5, 6, 8, 10 }, -- Locrian
   [8]  = { 0, 2, 3, 5, 7, 8, 11 }, -- Harmonic Minor
   [9]  = { 0, 2, 4, 7, 9 },        -- Major Pentatonic
   [10] = { 0, 3, 5, 7, 10 },       -- Minor Pentatonic
}

local function build_scale_set (degrees)
   local set = {}
   for _, d in ipairs (degrees) do
      set[d % 12] = true
   end
   return set
end

local SCALE_SETS = {}
for idx, degrees in pairs (SCALES) do
   SCALE_SETS[idx] = build_scale_set (degrees)
end

local function snap_note (note, root, scale_idx, direction)
   local set = SCALE_SETS[scale_idx]
   if not set then
      return note
   end
   local pc = (note - root) % 12
   if set[pc] then
      return note
   end

   local down_note = nil
   for d = 1, 11 do
      local cand = note - d
      if cand >= 0 and set[(cand - root) % 12] then
         down_note = cand
         break
      end
   end

   local up_note = nil
   for d = 1, 11 do
      local cand = note + d
      if cand <= 127 and set[(cand - root) % 12] then
         up_note = cand
         break
      end
   end

   if direction == 1 then
      return down_note or up_note or note
   elseif direction == 2 then
      return up_note or down_note or note
   else
      if down_note and up_note then
         if (note - down_note) <= (up_note - note) then
            return down_note
         else
            return up_note
         end
      end
      return down_note or up_note or note
   end
end

-- Per-channel state:
-- active_in[ch][in_note] = FIFO list of emitted out_notes
-- refcount[ch][out_note] = number of active input notes holding out_note
local active_in = {}
local refcount = {}

local function chan_tables (ch)
   if not active_in[ch] then active_in[ch] = {} end
   if not refcount[ch] then refcount[ch] = {} end
   return active_in[ch], refcount[ch]
end

function dsp_run (_, _, _)
   assert (type (midiout) == "table")
   local ctrl = CtrlPorts:array ()
   local root      = math.floor ((ctrl[1] or 0) + 0.5) % 12
   local scale_idx = math.floor ((ctrl[2] or 0) + 0.5)
   local direction = math.floor ((ctrl[3] or 0) + 0.5)
   local bypass    = (ctrl[4] or 0) > 0.5

   local k = 1
   for _, ev in ipairs (midiin) do
      local status, num, val = table.unpack (ev.data)
      if not status then
         midiout[k] = ev
         k = k + 1
      else
         local ch = status & 0x0f
         local msg = status & 0xf0

         if msg == 0x90 and val and val > 0 then
            local a_in, r_cnt = chan_tables (ch)
            local out_note = num
            if not bypass and scale_idx > 0 then
               out_note = snap_note (num, root, scale_idx, direction)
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
            local queue = a_in[num]
            if queue and #queue > 0 then
               local out_note = table.remove (queue, 1)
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
