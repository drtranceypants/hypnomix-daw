ardour {
   ["type"]    = "dsp",
   name        = "HypnoMix MIDI Echo",
   category    = "midi_effect",
   author      = "HypnoMix",
   license     = "MIT",
   description = [[HypnoMix MIDI Echo

Generates sample-accurate MIDI note echoes with configurable Delay (ms), Repeats (1-16), Velocity Feedback decay, per-repeat Pitch Shift, and echo Gate length.
]]
}

function dsp_ioconfig ()
   return { { midi_in = 1, midi_out = 1, audio_in = -1, audio_out = -1 }, }
end

function dsp_params ()
   return {
      { type = "input", name = "Delay",    min = 20.0, max = 2000.0, default = 250.0, doc = "delay between echoes in milliseconds" },
      { type = "input", name = "Repeats",  min = 1,    max = 16,     default = 4,     integer = true, doc = "number of echoes" },
      { type = "input", name = "Feedback", min = 10.0, max = 120.0,  default = 70.0,  doc = "velocity multiplier (%) per echo" },
      { type = "input", name = "Pitch",    min = -12,  max = 12,     default = 0,     integer = true, doc = "semitone shift per repeat" },
      { type = "input", name = "Gate",     min = 20.0, max = 2000.0, default = 180.0, doc = "echo note duration in milliseconds" },
      { type = "input", name = "Bypass",   min = 0,    max = 1,      default = 0,     toggled = true, doc = "bypass MIDI echo" },
   }
end

local sr = 48000
local queue = {} -- { rem = samples_from_block_start, data = { st, d1, d2 } }

function dsp_init (rate)
   if rate and rate > 0 then sr = rate end
end

local function clamp_t (t, n)
   if t < 1 then return 1 end
   if t > n then return n end
   return math.floor (t)
end

local function clamp_vel (v)
   v = math.floor (v + 0.5)
   if v < 1 then return 1 end
   if v > 127 then return 127 end
   return v
end

local function schedule_ev (out, offset, n, data)
   if offset <= n then
      table.insert (out, { time = clamp_t (offset, n), data = data })
   else
      table.insert (queue, { rem = offset - n, data = data })
   end
end

function dsp_run (_, _, n_samples)
   assert (type (midiout) == "table")
   local n = n_samples or 256
   local ctrl     = CtrlPorts:array ()
   local delay_ms = ctrl[1] or 250.0
   local repeats  = math.max (1, math.min (16, math.floor ((ctrl[2] or 4) + 0.5)))
   local fb       = (ctrl[3] or 70.0) * 0.01
   local pitch    = math.floor ((ctrl[4] or 0) + 0.5)
   local gate_ms  = ctrl[5] or 180.0
   local bypass   = (ctrl[6] or 0) > 0.5

   local delay_samp = math.max (1, math.floor (delay_ms * 0.001 * sr + 0.5))
   local gate_samp  = math.max (1, math.floor (gate_ms * 0.001 * sr + 0.5))
   local out = {}

   -- Drain due events from cross-block queue
   local next_q = {}
   for _, item in ipairs (queue) do
      if item.rem <= n then
         table.insert (out, { time = clamp_t (item.rem, n), data = item.data })
      else
         item.rem = item.rem - n
         table.insert (next_q, item)
      end
   end
   queue = next_q

   for _, ev in ipairs (midiin) do
      local status, num, val = table.unpack (ev.data)
      table.insert (out, ev)
      if status and not bypass then
         local ch  = status & 0x0f
         local msg = status & 0xf0
         local t   = clamp_t (ev.time or 1, n)

         if msg == 0x90 and val and val > 0 then
            local cur_vel = val
            for r = 1, repeats do
               cur_vel = cur_vel * fb
               local ev_vel = clamp_vel (cur_vel)
               local note = num + pitch * r
               if note >= 0 and note <= 127 and cur_vel >= 1.0 then
                  local on_off = t + delay_samp * r
                  schedule_ev (out, on_off, n, { 0x90 + ch, note, ev_vel })
                  schedule_ev (out, on_off + gate_samp, n, { 0x80 + ch, note, 0 })
               end
            end
         elseif msg == 0xb0 and (num == 120 or num == 123) then
            queue = {}
         end
      end
   end

   table.sort (out, function (a, b) return (a.time or 1) < (b.time or 1) end)
   for i, ev in ipairs (out) do
      midiout[i] = ev
   end
end
