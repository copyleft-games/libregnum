# drops.py - tests/test-surface-drops-script.c
#
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later

import gi
gi.require_version("Libregnum", "1")
from gi.repository import Libregnum as Lrg

# a pane of 40 x 40 cm that stands upright
pane = Lrg.MeshData.new_from_triangles(
    [-0.2, 0, 0, 0.2, 0, 0, 0.2, 0.4, 0, -0.2, 0.4, 0], [0, 1, 2, 0, 2, 3])
drops = Lrg.SurfaceDrops.new(pane, None, 0.01, 1000)
drops.set_angles(70, 50)

# a charged comb draws them up, against their weight
def comb(drops, drop, x, y, z, dt, pull, *data):
    pull.y += 9.81 * 998 * drop.volume * 2

drops.add_pull("comb", comb)
drops.add([0, 0.1, 0], 0.01, 40e-9, None, 0)
for i in range(30):
    drops.advance(1 / 60)
found = drops.get_drops()
assert len(found) >= 1
highest = max(d.position[1] for d in found)
assert highest > 0.12, highest

# without it they run down
drops.add_rule("comb", None)
for i in range(90):
    drops.advance(1 / 60)
assert max(d.position[1] for d in drops.get_drops()) < highest - 0.02
sums = drops.get_totals()
assert abs(sums.drops + sums.film + sums.falling + sums.left - 40e-9) < 1e-14
drops_done = True
