-- life.lua - run by tests/test-scripting-life.c; shown in docs/modules/life/scripting.org
--
-- Lua sees objects and their properties. The game hands them over with
-- lrg_scripting_set_global(): door is a door, table_ a place with food, tom a creature.

local time = 0

function update(delta)
  local before = time
  time = time + delta
  local function at(when) return before < when and time >= when end

  if at(0.5) then door.locked = true end          -- nobody comes in before ten
  if at(1.0) then table_.enabled = false end       -- and the food is cleared away
  if at(2.0) then door.locked = false end
  if at(2.5) then tom.routine = "night-guard" end -- Tom has another job from now on
  if at(3.0) then
    assert(not door.locked and tom.routine == "night-guard")
    life_done = true
  end
end

assert(tom.species == "person" and tom.routine == "baker")
