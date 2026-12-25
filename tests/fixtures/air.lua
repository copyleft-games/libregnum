-- air.lua - run by tests/test-scripting-air.c; shown in docs/modules/air/scripting.org
--
-- Lua sees objects and their properties, so a level's parts are worked by what
-- they are set to: firing, open, running, lit, broken.  The game hands them over
-- with lrg_scripting_set_global(): air, gun, vent, bottle, window, tap.

local time = 0

function storm()
  air["wind-speed"] = 20
  air["wind-heading"] = 0
end

function update(delta)
  local before = time
  time = time + delta
  local function at(when) return before < when and time >= when end

  if at(0.1) then vent.running = true end
  if at(0.2) then bottle.open = true end
  if at(0.3) then tap.rate = 0.05 end
  if at(0.5) then gun.firing = true end        -- the trigger is pulled
  if at(1.0) then gun.firing = false end       -- and let go
  if at(1.2) then storm() end
  if window.broken and not noticed then
    noticed = time
    Log.info("the window broke after " .. time .. " s")
  end
end

assert(gun.rounds == 17)
assert(window.broken == false)
