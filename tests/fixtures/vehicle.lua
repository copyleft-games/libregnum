-- vehicle.lua - run by tests/test-scripting-vehicle.c; shown in docs/modules/automotive/scripting.org
--
-- Lua sees objects and their properties. The game hands them over with
-- lrg_scripting_set_global(): car is the motor-vehicle3d of a car.

local time = 0
local fastest = 0

function update(delta)
  time = time + delta
  fastest = math.max(fastest, car.speed)
  if time < 5.0 then
    car.throttle = 0.6
  else
    car.throttle = 0.0                         -- five seconds are enough
    car.brake = 1.0
    car.hazard = true
  end
  if time > 10.0 and not vehicle_done then
    assert(fastest > 6.0 and math.abs(car.speed) < 0.1)
    vehicle_done = true
  end
end

assert(car.rpm >= 0)
