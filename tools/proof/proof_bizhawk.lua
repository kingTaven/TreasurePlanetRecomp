-- proof_bizhawk.lua - the emulator's side of the proof: after every emulated frame, write the values named in
-- fields.txt into a CSV. Started by proof_bizhawk.py (which passes the job file's path in PROOF_JOB); not meant
-- to be opened by hand. It reads memory and presses the buttons the job lists; it never loads or saves a state
-- in BizHawk's own slots.
-- Job file, one "key=value" a line: fields, csv, mode (demos: press nothing until three demos have played;
-- level: play the buttons file, see proof_recomp.py), max (frames at most), buttons (level mode), card (a raw
-- memory card, put into the first slot before the first frame), shots (a folder: the picture after every frame
-- while a demo plays; in level mode after every shots_every frames).
local job = {}
for l in assert(io.open(os.getenv("PROOF_JOB"), "r")):lines() do
  local k, v = l:match("^([%w_]+)=(.*)$"); if k then job[k] = v end
end
local READ = { u8 = memory.read_u8, u16 = memory.read_u16_le, s16 = memory.read_s16_le, u32 = memory.read_u32_le,
  s32 = memory.read_s32_le }
local fields, at = {}, {}
for l in assert(io.open(job.fields, "r")):lines() do   -- name, address (of two the first: a PlayStation BIOS), type, @slot
  local name, addr, ty, slot = l:gsub("#.*", ""):match("^(%w+)%s+0x(%x+)%S*%s+(%w+)%s*@?(%d*)")
  if name then
    fields[#fields + 1] = { name = name, addr = tonumber(addr, 16) & 0x1FFFFF, read = READ[ty], slot = tonumber(slot) }; at[name] = #fields
  end
end
local v = {}
local function sample()   -- a value of one level only is 0 in every other
  v[at.slot] = fields[at.slot].read(fields[at.slot].addr, "MainRAM")
  for i, f in ipairs(fields) do v[i] = (not f.slot or f.slot == v[at.slot]) and f.read(f.addr, "MainRAM") or 0 end
end
local BUTTONS = { "D-Pad Up", "D-Pad Down", "D-Pad Left", "D-Pad Right", "L1", "L2", "R1", "R2", "Select", "Start",
  "X", "\u{25A1}", "\u{25B3}", "\u{25CB}", "Left Stick, Button", "Right Stick, Button" }
-- the PS1's button word, bit by bit, as BizHawk names them
local BIT = { [0] = "Select", [3] = "Start", [4] = "D-Pad Up", [5] = "D-Pad Right", [6] = "D-Pad Down",
  [7] = "D-Pad Left", [8] = "L2", [9] = "R2", [10] = "L1", [11] = "R1", [12] = "\u{25B3}", [13] = "\u{25CB}",
  [14] = "X", [15] = "\u{25A1}" }
local plan = {}   -- level mode: lines "slot step_from step_to word [A|B] [name=value] [name!value]", see proof_recomp.py
if job.buttons and job.buttons ~= "" then
  for l in assert(io.open(job.buttons, "r")):lines() do
    local s, a, b, w, rest = l:gsub("#.*", ""):match("^(%d+)%s+(%d+)%s+(%d+)%s+(%x+)(.*)$")
    if s then
      local p = { slot = tonumber(s), from = tonumber(a), to = tonumber(b), word = tonumber(w, 16), only = {} }
      for m in rest:gmatch("%S+") do
        local name, is, value = m:match("^(%w+)([=!])(.+)$")
        local x, y = m:match("^@(%d+),(%d+)$")
        if name then
          local one_of = {}; for x in value:gmatch("[^|]+") do one_of[assert(tonumber(x))] = true end
          p.only[#p.only + 1] = { assert(at[name], "no value " .. name .. " in fields.txt"), is == "=", one_of }
        elseif x then p.stick = { tonumber(x), tonumber(y) }
        else p.phase = assert(({ A = 0, B = 2 })[m], "what is " .. m .. "?") end
      end
      plan[#plan + 1] = p
    end
  end
end
local seen, shown, late, target = nil, nil, 0, nil
local function plan_step()   -- the step of the buttons file whose buttons have to be down in the next frame (why: proof_recomp.py, class Due)
  local new = v[at.target] ~= target
  if v[at.step] ~= seen then
    late = shown and shown + 1 or 0; shown = (new and shown) and 0 or nil; seen = v[at.step]
  elseif shown then shown = shown + 1
  elseif new then shown = 0 end
  target = v[at.target]
  return (shown and (shown > 0 or late == 0)) and seen + 1 or seen
end
local function holds(p, step)
  if v[at.slot] ~= p.slot or step < p.from or step >= p.to then return false end
  if p.phase and (step // 3) % 4 ~= p.phase then return false end
  for _, o in ipairs(p.only) do if (o[3][v[o[1]]] == true) ~= o[2] then return false end end
  return true
end
if job.card and job.card ~= "" then
  local f = assert(io.open(job.card, "rb")); local d = f:read("a"); f:close()
  for i = 1, #d do memory.write_u8(i - 1, d:byte(i), "Memcard 1") end
end
pcall(client.speedmode, 6400); pcall(emu.limitframerate, false); pcall(client.SetSoundOn, false)
local csv = assert(io.open(job.csv, "w"))
local names = {}
for i, f in ipairs(fields) do names[i] = f.name end
csv:write("n,held," .. table.concat(names, ",") .. "\n")
local max, n, demos, in_demo, after, begun, ended = tonumber(job.max), 0, 0, false, 0, false, nil
while n < max do
  sample()
  local word, step, stick = 0xFFFF, plan_step(), nil
  for _, p in ipairs(plan) do if holds(p, step) then word = word & p.word; stick = p.stick or stick end end
  local pad = {}
  for _, b in ipairs(BUTTONS) do pad[b] = false end
  for bit, b in pairs(BIT) do if word & (1 << bit) == 0 then pad[b] = true end end
  joypad.set(pad, 1)
  -- the left stick goes all the way along with the D-pad, if the buttons file gives it no place of its own
  local lx = stick and stick[1] or (word & 0x80 == 0) and 0 or (word & 0x20 == 0) and 254 or 128
  local ly = stick and stick[2] or (word & 0x10 == 0) and 0 or (word & 0x40 == 0) and 254 or 128
  local function set(v) return v > 128 and v + 1 or v end   -- the game reads one less than BizHawk is given there
  joypad.setanalog({ ["Left Stick Left / Right"] = set(lx), ["Left Stick Up / Down"] = set(ly),
    ["Right Stick Left / Right"] = 128, ["Right Stick Up / Down"] = 128 }, 1)
  emu.frameadvance()
  n = n + 1
  sample()
  csv:write(n .. "," .. string.format("%04X", word) .. "," .. table.concat(v, ",") .. "\n")
  if job.shots and job.shots ~= "" and (v[at.demo] == 1 or job.mode == "level" and n % tonumber(job.shots_every) == 0) then client.screenshot(string.format("%s/%06d.png", job.shots, n)) end
  if job.mode == "demos" then
    local d = v[at.slot] >= 2 and v[at.slot] <= 4
    if in_demo and not d then demos = demos + 1 end
    in_demo = d
    if demos >= 3 then after = after + 1; if after > 120 then ended = "three demos" break end end
  elseif job.mode == "level" and #plan > 0 then
    local last = plan[#plan]   -- (the step count of the level before stays until the new one begins)
    if v[at.slot] ~= last.slot then begun = false elseif v[at.step] < last.to then begun = true end
    if begun and v[at.step] >= last.to + 30 then ended = "buttons played" break end
  end
end
csv:close()
local f = io.open(job.csv .. ".done", "w"); f:write(ended or "stopped at the most frames", "\n"); f:close()
client.exit()
