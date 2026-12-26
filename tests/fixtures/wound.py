# wound.py - tests/test-scripting-wound.c
#
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later

import gi
gi.require_version("Libregnum", "1")
from gi.repository import Libregnum as Lrg

# one's own rules: green, and torn muscle seeps twice as much
mine = Lrg.WoundSettings.new()
assert mine.set_color("#0a7a20")
seep = mine.get_constant("seep")
assert mine.set_constant("seep", 2 * seep)
assert not mine.set_constant("seep", -1)
mine.set_level(Lrg.WoundLevel.LITTLE)
assert "seep" in Lrg.WoundSettings.list_constants()

# what is worn, and who wears it
outfit = Lrg.Outfit.new_from_data("worn:\n  - {name: coat, layers: wool 4 mm, covers: chest}\n", -1)
assert outfit.get_n() == 1 and outfit.get_name(0) == "coat"
body = Lrg.Anatomy.new()
assert body.get_mass() == 75

# somebody who is well, and is given a transfusion without need
person = Lrg.Bleeding.new(75)
person.set_settings(mine)
assert person.get_stage() == 1 and person.get_n_wounds() == 0
person.advance(1)
assert person.get_loss() == 0

# a floor, poured upon and looked at
floor = Lrg.BloodFloor.new([0, 0, 0], [0, 1, 0])
floor.set_settings(mine)
floor.pour([0.1, 0, 0.1], 0.02, 20e-6)
floor.advance(5)
area, depth = floor.get_pool()
assert area > 0.002 and 0.0005 < depth < 0.004, (area, depth)
again = Lrg.BloodFloor.new([0, 0, 0], [0, 1, 0])
assert again.load(floor.save())
assert abs(again.get_pool()[0] - area) < 1e-6

# the part of a person, as an editor or a script would add it
part = Lrg.WoundComponent.new()
part.props.color = "dust"
part.set_outfit(outfit)
assert part.get_settings().get_color() == "dust"

# somebody of flesh in a level: hit from a script, held, rained on, saved
world = Lrg.World3D.new()
Lrg.SubstanceParts.ensure(world).set("wounds", Lrg.SubstanceSwitch.ON)
Lrg.SubstanceParts.ensure(world).set("bleeding", Lrg.SubstanceSwitch.ON)
who = Lrg.Entity3D.new_with_name("somebody")
who.add_component(part)
part.props.color = "real"
world.add_entity(who)
world.step(1 / 60)
load = Lrg.Load.init_projectile(Lrg.LoadNose.ROUND, 0.008, 0.009, 360, 100e6)
assert part.strike([3, 1.28, 0.05], [-1, 0, 0], load) == 1
assert load.get_energy() < 0.99 * 0.5 * 0.008 * 360 ** 2
for i in range(120):
    world.step(1 / 60)
bleeding = part.get_bleeding()
assert bleeding.get_n_wounds() >= 1 and 0 < bleeding.get_loss() < 0.2
assert 0.5 < bleeding.get_strength() <= 1
loss = bleeding.get_loss()
part.wet(0, 0.1)
kept = part.save()
assert part.load(kept)
assert abs(part.get_bleeding().get_loss() - loss) < 1e-9

# rain on the floor, joints, and the colour of a layer of blood on a thing
floor.set_joints([0.2, 0.2], 0.004, 0.002)
floor.rain([0.1, 0, 0.1], 0.1, 0.001)
assert Lrg.blood_get_color(None, 0.5, 1, 0, [0.5, 0.5, 0.5])[0] > 0.02
kinds = Lrg.ConditionKinds.new()
thing = Lrg.Condition.new(kinds, 1, 0)
thing.add_layer(kinds.find_layer("blood"), None, 0, 0.1, 1)
look = Lrg.ConditionLook.init_with_blood(thing, None, 0, Lrg.ConditionShows.LAYERS, mine)
assert look.color[1] > look.color[0] and look.color[3] > 0.9
wound_done = True
