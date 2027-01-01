-- fight.lua - run by tests/test-scripting-fight.c; shown in docs/modules/fight/scripting.org
--
-- Lua sees objects and their properties. The game hands them over with
-- lrg_scripting_set_global(): red is a fighter3d.

local time = 0

function update(delta)
  time = time + delta
  if time > 0.5 then
    red.team = "blue"            -- he changes sides
    red.courage = 1.0
    fight_done = true
  end
end

assert(red.team == "red" and red.reaction > 0)
