-- soft.lua - run by tests/test-scripting-substance.c; shown in
-- docs/modules/soft/index.org
--
-- The game hands over: rules (a material-parts3d of the level's root), pole
-- (rod3d), coil (spring3d) and pillow (softbody3d).

rules.parts = "soft: { damping: 2 }"

pole.material = "bamboo"
pole.radius = 0.004
pole["to-x"] = 1.0
pole["to-y"] = 0
coil.wire = 0.003
pillow.material = "soft-foam"

local worst = 0

function soft_update(delta)
  worst = math.max(worst, pole.load)
end

function soft_report()
  assert(worst > 0 and worst < 1)
  assert(coil.rate > 100)
  assert(pillow.dent < 0.5)
  soft_done = true
end
