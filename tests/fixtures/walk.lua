-- walk.lua - run by tests/test-scripting-walk.c; shown in docs/modules/foot/scripting.org
--
-- Lua sees objects and their properties. The game hands them over with
-- lrg_scripting_set_global(): walker is the walker3d of somebody.

local time = 0

function update(delta)
  time = time + delta
  if time > 1.0 then
    walker.crouch = 1.0                        -- something is there: down, and softly
    walker.care = 1.0
  end
  if time > 2.0 and not walk_done then
    assert(walker.crouch == 1.0 and walker.load == 15)
    walker.footwear = "snowshoe"
    walk_done = true
  end
end

assert(walker.mass == 95 and walker.footwear == "boot")
