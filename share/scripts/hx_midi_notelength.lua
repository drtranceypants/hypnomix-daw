ardour {
   ["type"]    = "dsp",
   name        = "HypnoMix Note Length",
   category    = "midi_effect",
   author      = "HypnoMix",
   license     = "MIT",
   description = [[HypnoMix Note Length

Overrides incoming MIDI note durations with a sample-accurate length (10-5000 ms) and Gate scale, supporting Note-On or Note-Off trigger modes without hanging notes.
]]
}

function dsp_ioconfig ()
   return { { midi_in = 1, midi_out = 1, audio_in = -1, audio_out = -1 }, }
end

function dsp_params ()
   return {
      {
         type = "input", name = "Trigger", min = 0, max = 1, default = 0, integer = true,
         doc = "trigger fixed-length note on Note On or Note Off",
         scalepoints = { ["Note On"] = 0, ["Note Off"] = 1 },
      },
      { type = "input", name = "Length",   min = 10.0, max = 5000.0, default = 250.0, doc = "note length in milliseconds" },
      { type = "input", name = "Gate",     min = 10.0, max = 200.0,  default = 100.0, doc = "gate percentage applied to length" },
      { type = "input", name = "Rel Vel",  min = 0,    max = 127,    default = 64,    integer = true, doc = "note-off release velocity" },
      { type = "input", name = "Bypass",   min = 0,    max = 1,      default = 0,     toggled = true, doc = "bypass note length shaping" },
   }
end

local sr = 48000
local pending_offs = {} -- { rem = samples_until_off, ch = ch, note = note, vel = rel_vel }
local held_vel = {}     -- held_vel[ch][note] = last note-on velocity (for Note-Off trigger mode)

function dsp_init (rate)
   if rate and rate > 0 then sr = rate end
end

local function clamp_t (t, n)
   if t < 1 then return 1 end
   if t > n then return n end
   return math.floor (t)
end

function dsp_run (_, _, n_samples)
   assert (type (midiout) == "table")
   local n = n_samples or 256
   local ctrl    = CtrlPorts:array ()
   local trig    = math.floor ((ctrl[1] or 0) + 0.5)
   local len_ms  = ctrl[2] or 250.0
   local gate    = (ctrl[3] or 100.0) * 0.01
   local rel_vel = math.floor ((ctrl[4] or 64) + 0.5)
   local bypass  = (ctrl[5] or 0) > 0.5

   local dur_samp = math.max (1, math.floor (len_ms * gate * 0.001 * sr + 0.5))
   local out = {}

   -- Emit any scheduled note-offs due in this block
   local next_pending = {}
   for _, item in ipairs (pending_offs) do
      if item.rem <= n then
         table.insert (out, { time = clamp_t (item.rem, n), data = { 0x80 + item.ch, item.note, item.vel } })
      else
         item.rem = item.rem - n
         table.insert (next_pending, item)
      end
   end
   pending_offs = next_pending

   for _, ev in ipairs (midiin) do
      local status, num, val = table.unpack (ev.data)
      if not status or bypass then
         table.insert (out, ev)
      else
         local ch  = status & 0x0f
         local msg = status & 0xf0
         local t   = clamp_t (ev.time or 1, n)

         if msg == 0x90 and val and val > 0 then
            if trig == 0 then
               -- Trigger on Note On: cancel any prior scheduled off for same ch/note, emit note-on, schedule off
               for i = #pending_offs, 1, -1 do
                  if pending_offs[i].ch == ch and pending_offs[i].note == num then
                     table.insert (out, { time = t, data = { 0x80 + ch, num, rel_vel } })
                     table.remove (pending_offs, i)
                  end
               end
               table.insert (out, { time = t, data = { 0x90 + ch, num, val } })
               local off_at = t + dur_samp
               if off_at <= n then
                  table.insert (out, { time = clamp_t (off_at, n), data = { 0x80 + ch, num, rel_vel } })
               else
                  table.insert (pending_offs, { rem = off_at - n, ch = ch, note = num, vel = rel_vel })
               end
            else
               -- Note-Off trigger mode: remember velocity until key is released
               if not held_vel[ch] then held_vel[ch] = {} end
               held_vel[ch][num] = val
            end

         elseif msg == 0x80 or (msg == 0x90 and (not val or val == 0)) then
            if trig == 1 then
               local v = (held_vel[ch] and held_vel[ch][num]) or 100
               if held_vel[ch] then held_vel[ch][num] = nil end
               table.insert (out, { time = t, data = { 0x90 + ch, num, v } })
               local off_at = t + dur_samp
               if off_at <= n then
                  table.insert (out, { time = clamp_t (off_at, n), data = { 0x80 + ch, num, rel_vel } })
               else
                  table.insert (pending_offs, { rem = off_at - n, ch = ch, note = num, vel = rel_vel })
               end
            end
            -- In Note-On trigger mode, incoming note-off is absorbed since scheduled off handles it

         elseif msg == 0xb0 and (num == 120 or num == 123) then
            pending_offs = {}
            held_vel = {}
            table.insert (out, ev)
         else
            table.insert (out, ev)
         end
      end
   end

   table.sort (out, function (a, b) return (a.time or 1) < (b.time or 1) end)
   for i, ev in ipairs (out) do
      midiout[i] = ev
   end
end
