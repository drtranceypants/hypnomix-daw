ardour {
   ["type"]    = "dsp",
   name        = "HypnoMix Chord",
   category    = "midi_effect",
   author      = "HypnoMix",
   license     = "MIT",
   description = [[HypnoMix Chord

Adds up to 6 semitone intervals (each with its own velocity scale) to every incoming MIDI note, with reference-counted note-off pairing so overlapping notes and mid-note parameter changes never hang.
]]
}

function dsp_ioconfig ()
   return { { midi_in = 1, midi_out = 1, audio_in = -1, audio_out = -1 }, }
end

function dsp_params ()
   return {
      { type = "input", name = "Shift 1", min = -36, max = 36, default = 0, integer = true, doc = "interval 1 in semitones (0 = off)" },
      { type = "input", name = "Vel 1",   min = 0.0, max = 2.0, default = 1.0, doc = "velocity scale for interval 1" },
      { type = "input", name = "Shift 2", min = -36, max = 36, default = 0, integer = true, doc = "interval 2 in semitones (0 = off)" },
      { type = "input", name = "Vel 2",   min = 0.0, max = 2.0, default = 1.0, doc = "velocity scale for interval 2" },
      { type = "input", name = "Shift 3", min = -36, max = 36, default = 0, integer = true, doc = "interval 3 in semitones (0 = off)" },
      { type = "input", name = "Vel 3",   min = 0.0, max = 2.0, default = 1.0, doc = "velocity scale for interval 3" },
      { type = "input", name = "Shift 4", min = -36, max = 36, default = 0, integer = true, doc = "interval 4 in semitones (0 = off)" },
      { type = "input", name = "Vel 4",   min = 0.0, max = 2.0, default = 1.0, doc = "velocity scale for interval 4" },
      { type = "input", name = "Shift 5", min = -36, max = 36, default = 0, integer = true, doc = "interval 5 in semitones (0 = off)" },
      { type = "input", name = "Vel 5",   min = 0.0, max = 2.0, default = 1.0, doc = "velocity scale for interval 5" },
      { type = "input", name = "Shift 6", min = -36, max = 36, default = 0, integer = true, doc = "interval 6 in semitones (0 = off)" },
      { type = "input", name = "Vel 6",   min = 0.0, max = 2.0, default = 1.0, doc = "velocity scale for interval 6" },
      { type = "input", name = "Bypass",  min = 0, max = 1, default = 0, toggled = true, doc = "bypass chord generation" },
   }
end

-- Per-channel state:
-- active_in[ch][in_note] = FIFO list of tables of emitted out_notes
-- refcount[ch][out_note] = number of active input notes holding out_note
local active_in = {}
local refcount = {}

local function chan_tables (ch)
   if not active_in[ch] then active_in[ch] = {} end
   if not refcount[ch] then refcount[ch] = {} end
   return active_in[ch], refcount[ch]
end

local function clamp_vel (v)
   v = math.floor (v + 0.5)
   if v < 1 then return 1 end
   if v > 127 then return 127 end
   return v
end

function dsp_run (_, _, _)
   assert (type (midiout) == "table")
   local ctrl = CtrlPorts:array ()
   local bypass = (ctrl[13] or 0) > 0.5

   local shifts = {}
   local vels = {}
   for i = 1, 6 do
      shifts[i] = math.floor ((ctrl[2 * i - 1] or 0) + 0.5)
      vels[i] = ctrl[2 * i] or 1.0
   end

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
            local emitted = {}
            local seen = {}

            local function add_note (out_note, out_vel)
               if out_note < 0 or out_note > 127 or seen[out_note] then
                  return
               end
               seen[out_note] = true
               table.insert (emitted, out_note)
               local c = (r_cnt[out_note] or 0) + 1
               r_cnt[out_note] = c
               if c == 1 then
                  midiout[k] = { time = ev.time, data = { 0x90 + ch, out_note, out_vel } }
                  k = k + 1
               end
            end

            add_note (num, clamp_vel (val))
            if not bypass then
               for i = 1, 6 do
                  if shifts[i] ~= 0 then
                     add_note (num + shifts[i], clamp_vel (val * vels[i]))
                  end
               end
            end

            if not a_in[num] then a_in[num] = {} end
            table.insert (a_in[num], emitted)

         elseif msg == 0x80 or (msg == 0x90 and (not val or val == 0)) then
            local a_in, r_cnt = chan_tables (ch)
            local queue = a_in[num]
            if queue and #queue > 0 then
               local emitted = table.remove (queue, 1)
               for _, out_note in ipairs (emitted) do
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
