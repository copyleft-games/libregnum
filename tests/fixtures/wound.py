# wound.py - tests/test-wound-script.c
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
wound_done = True
