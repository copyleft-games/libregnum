-- boom.lua - run by tests/test-scripting-boom.c; shown in docs/modules/explosive/scripting.org
--
-- Lua sees objects and their properties. The game hands them over with
-- lrg_scripting_set_global(): tin is a smoke3d, well a blowout3d.

local time = 0

function update(delta)
  time = time + delta
  if time > 0.5 then
    tin.smoking = false          -- no more comes
    well.lit = true              -- somebody dropped a match
    boom_done = true
  end
end

assert(tin.smoking and not well.lit)
