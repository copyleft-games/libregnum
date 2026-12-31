-- burn.lua - run by tests/test-scripting-burn.c; shown in docs/modules/flame/scripting.org
--
-- Lua sees objects and their properties. The game hands them over with
-- lrg_scripting_set_global(): fire is a flame3d.

local time = 0

function update(delta)
  time = time + delta
  fire.burning = math.max(1.0 - time / 2.0, 0.0)   -- it dies down in two seconds
  if time > 2.2 then
    fire.lit = false
    burn_done = true
  end
end

assert(fire.material == "pine" and fire.lit)
