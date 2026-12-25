-- substance.lua - run by tests/test-scripting-substance.c; shown in
-- docs/modules/substance/extend.org
--
-- Lua sees objects and their properties.  The game hands over: rules (a
-- material-parts3d of the level's root), screws (fastening3d), rope (strap3d),
-- roll (change3d) and pit (heap3d).

-- nothing of it is on until somebody says so
rules.parts = "joints, straps: 2, change: { factor: 30 }, loose"

screws.quality = 0.8                 -- somebody was in a hurry
rope.length = 1.9                    -- wound in
roll.temperature = 500               -- into the oven
pit.wetness = 0.1                    -- after the rain

local worst = 0

function update(delta)
  worst = math.max(worst, screws.load)
  if roll["is-now"] == "bread" and not baked then
    baked = true
    roll.temperature = 0             -- and out again
  end
end

function report()
  assert(screws.left == 4)
  assert(worst > 0 and worst < 1)
  assert(rope.tension > 100)
  assert(pit.mass > 1000)
  assert(baked)
  substance_done = true
end
