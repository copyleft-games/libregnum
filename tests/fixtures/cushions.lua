-- cushions.lua - run by tests/test-scripting-substance.c; shown in
-- docs/modules/soft/fillings.org
--
-- The game hands over: rules (a material-parts3d of the level's root), pillow
-- (cushion3d) and bed (inflatable3d).

rules.parts = "soft: { flattening: 2, loudness: 0.5 }"

pillow.filling = "feathers"
pillow.mass = 0.5
bed.pressure = 2500
bed["hole-area"] = 0.0002

local least = 1e9

function cushions_update(delta)
  least = math.min(least, bed.gas)
end

function cushions_report()
  assert(pillow.weight > 0.5 and pillow.weight < 0.8)
  assert(pillow.warmth > 1)
  assert(pillow.hole == 0)
  assert(least < 2500)
  assert(bed["gas-mass"] > 0)
  cushions_done = true
end
