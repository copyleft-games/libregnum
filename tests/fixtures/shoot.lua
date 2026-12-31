-- shoot.lua - run by tests/test-scripting-shoot.c; shown in docs/modules/firearm/scripting.org
--
-- Lua sees objects and their properties. The game hands them over with
-- lrg_scripting_set_global(): gun is a firearm3d.

local time = 0

function update(delta)
  time = time + delta
  gun.trigger = time > 0.5 and time % 0.4 < 0.15   -- two and a half shots a second
  if time > 2.0 and not shoot_done then
    assert(gun.rounds < 7)
    gun.trigger = false
    shoot_done = true
  end
end

assert(gun.firearm == "pistol-1911" and gun.hands)
