-- MAME Lua for tools/inp2cap.py --active: plays alongside a goldnaxeud recording (mame goldnaxeud
-- -playback R01.inp -autoboot_script ...) and writes OUT: a line "frame p1 p2" each time player 1's or
-- player 2's slot ($FFC000 / $FFC200, bit 7) turns on or off.

local OUT = ... or "active.txt"   -- (as -autoboot_script: active.txt in the current directory)
local mem = manager.machine.devices[":maincpu"].spaces["program"]
local f = assert(io.open(OUT, "w"))
local n, p1, p2 = 0, -1, -1
GA_ACTIVE = emu.add_machine_frame_notifier(function()
  n = n + 1
  local a = mem:read_u8(0xffc000) >> 7
  local b = mem:read_u8(0xffc200) >> 7
  if a ~= p1 or b ~= p2 then f:write(string.format("%d %d %d\n", n, a, b)); f:flush(); p1, p2 = a, b end
end)
