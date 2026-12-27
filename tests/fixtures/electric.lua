-- electric.lua - run by tests/test-scripting-electric.c; shown in docs/modules/electric/scripting.org
--
-- Lua sees objects and their properties. The game hands them over with
-- lrg_scripting_set_global(): hall is a switch, heater an appliance, and lamp is the
-- light below the lamp of the hall.

local time = 0
seen = { lit = 0, dark = 0 }

function update(delta)
  local before = time
  time = time + delta
  local function at(when) return before < when and time >= when end

  if at(0.5) then seen.lit = lamp.intensity end
  if at(0.6) then hall.closed = false end        -- somebody goes out of the hall
  if at(1.5) then seen.dark = lamp.intensity end
  if at(1.6) then hall.closed = true end
  if at(1.7) then heater.closed = false end      -- and the heater is not needed
  if at(3.0) then
    assert(seen.lit > 1.0 and seen.dark < 0.01)
    electric_done = true
  end
end

assert(hall.closed and heater.closed)
