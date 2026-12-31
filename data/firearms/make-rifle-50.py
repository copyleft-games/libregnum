#!/usr/bin/env python3
# make-rifle-50.py - writes the shape, mesh, material and prefab files of the rifle in .50
#
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
#     ./make-rifle-50.py            (writes rifle-50/, its prefabs and some of common/)
#     ./make-rifle-50.py --check    (exit 1 when a file is not what it would write)
#
# A picture of a heavy self-loading rifle whose barrel recoils, for films and
# games: outside, and what a cutaway shows. It has no names or marks on it. The
# inside is drawn so that it looks right, and is not a design of anything.
#
# Frame and units are those of make-firearms.py; the helpers for long guns, the
# grip and the trigger are those of make-rifle-556.py.

import importlib.util
import math
import os
import sys

from types import ModuleType
from typing import Any


def load(name: str) -> ModuleType:
	"""Another script of this folder as a module."""
	spec: Any = importlib.util.spec_from_file_location(name.replace("-", "_"), os.path.join(os.path.dirname(os.path.abspath(__file__)), name + ".py"))
	module: ModuleType = importlib.util.module_from_spec(spec)
	old: bool = sys.dont_write_bytecode
	sys.dont_write_bytecode = True
	spec.loader.exec_module(module)
	sys.dont_write_bytecode = old
	return module


rifle: ModuleType = load("make-rifle-556")
base: ModuleType = rifle.base

Shape = dict[str, Any]
Point = tuple[float, float]
Vector = tuple[float, float, float]

QUARTER: float = math.pi / 2
WIDE: float = 150.0             # wider than the gun with its legs

make = base.make
union = base.union
both = base.both
cut = base.cut
mirror = base.mirror
twist = base.twist
block = base.block
rod = base.rod
funnel = base.funnel
capsule = base.capsule
horn = base.horn
plane = base.plane
prism = base.prism
grooves = base.grooves
coil = base.coil
plan = rifle.plan
front = rifle.front
rail = rifle.rail
ring = rifle.ring


def write_common(w: Any) -> None:
	w.material("parkerized", "Sheet steel with a grey manganese phosphate: receivers of heavy rifles.", base_color=[0.20, 0.20, 0.198, 1], metallic=0.85, roughness=0.55, porosity=0, rain_drops=1)
	w.material("rubber-black", "Butt pads, cheek pads and the rings of sights.", base_color=[0.024, 0.024, 0.025, 1], metallic=0, roughness=0.8, porosity=0, rain_drops=1)
	w.material("lens-coated", "Coated glass of a telescopic sight, seen from outside.", base_color=[0.10, 0.045, 0.12, 1], metallic=1, roughness=0.04, porosity=0, rain_drops=1)


class Rifle50(object):
	"""Its measures, in millimetres, and its parts."""

	bore: float = 74.0
	breech: float = -254.0
	muzzle: float = -1092.0         # end of the barrel, 838 from the breech
	mouth: float = -1188.0          # end of the brake
	seam: float = 46.0              # between upper and lower receiver
	floor: float = 10.0             # underside of the lower receiver
	roof: float = 108.0
	half: float = 27.0              # half the width of the upper receiver
	nose: float = -606.0            # ends of the receivers
	rear: float = 258.0
	top: float = 119.0              # of the rail
	travel: float = 190.0
	magazine_z: Point = (-251.0, -101.0)
	base_: float = -70.0            # underside of the magazine
	handle: float = -92.0           # z of the handle on the carrier
	hammer: Point = (27.0, -78.0)   # (y, z) of the pins
	trigger: Point = (22.5, -50.0)
	sight: float = 158.0            # axis of the telescope
	legs: Point = (14.0, -566.0)    # (y, z) where the bipod turns
	coils: int = 10                 # pieces of the recoil spring

	def __init__(self, gun: Any) -> None:
		self.model: Any = rifle.Model(gun, ((-240.0, 210.0), (-1200.0, 300.0)))
		# grip and trigger are those of the smaller rifle, a little higher
		self.small: Any = rifle.Rifle556(gun)

	# --- receivers ---

	def upper(self, inside: bool) -> Shape:
		b: float = self.bore
		w: float = self.half
		n: float = self.nose
		r: float = self.rear
		box: Shape = both(block((-w, w), (self.seam - 20, self.roof), (n - 10, r + 10), 3.2), plane(0, -1, 0, -self.seam), plane(0, 0, -1, -n), plane(0, 0, 1, r), smooth=0.6)
		# the chamfered shoulders of the bent sheet, and a rim along the seam
		box = both(box, front([(-w - 1, 0), (-w - 1, self.roof - 9), (-w + 8, self.roof + 1), (w - 8, self.roof + 1), (w + 1, self.roof - 9), (w + 1, 0)], (n - 20, r + 20)), smooth=2.0)
		rim: Shape = block((-w - 1.4, w + 1.4), (self.seam + 0.2, self.seam + 7.0), (n + 14, r - 2), 0.8)
		cheek: Shape = block((-w - 1.8, w + 1.8), (self.seam + 8, self.roof - 9), (self.breech - 30, self.breech - 2), 1.2)
		solid: Shape = union(box, rim, cheek, smooth=0.6)
		solid = union(solid, block((-13, 13), (self.roof - 2, self.top - 6.0), (-452, 6), 0.8))
		holes: list[Shape] = [
			front([(-w + 3, 0), (-w + 3, self.roof - 10.4), (-w + 9.4, self.roof - 3), (w - 9.4, self.roof - 3), (w - 3, self.roof - 10.4), (w - 3, 0)], (n - 1, r + 1)),
			# the slot in which the handle of the carrier moves
			block((0, WIDE), (b - 6.5, b + 6.5), (-130, self.handle + self.travel + 9), 5.0),
		]
		# holes that let air at the barrel, and make it lighter
		for i in range(5):
			at: float = -578.0 + 56.0 * i
			holes.append(block((-WIDE, WIDE), (b - 7.5, b + 7.5), (at, at + 42), 7.0))
		port: Shape = block((0, WIDE), (b - 17, b + 20), (self.breech + 1, -119), 4.0)
		return cut(cut(solid, *holes, smooth=0.5), port, smooth=0.9)

	def front_plate(self, inside: bool) -> Shape:
		b: float = self.bore
		n: float = self.nose
		w: float = self.half
		plate: Shape = prism([(n - 9, 31), (n - 9, self.roof - 2), (n - 6, self.roof + 1.5), (n + 0.5, self.roof + 1.5), (n + 0.5, 25), (n - 6, 25)], (-w - 1.6, w + 1.6), 1.2, 1.8)
		sleeve: Shape = rod("z", 22.5, n - 17, n + 6, at=(0, b), round_=1.4)
		body: Shape = cut(union(plate, sleeve, smooth=2.0), rod("z", 17.4, n - 30, n + 30, at=(0, b)))
		screws: list[Shape] = []
		for x in (-21, 21):
			for y in (35, self.roof - 6.5):
				screws.append(cut(rod("z", 3.8, n - 10.8, n - 6, at=(x, y), round_=0.5), rod("z", 1.9, n - 12, n - 9, at=(x, y))))
		return union(cut(body, *[rod("z", 4.4, n - 12, n - 8.4, at=(x, y)) for x in (-21, 21) for y in (35, self.roof - 6.5)]), *screws)

	def lower(self, inside: bool) -> Shape:
		w: float = self.half - 1.6
		n: float = self.nose
		r: float = self.rear
		s: float = self.seam - 0.25
		f: float = self.floor
		long: Shape = prism([(n + 1, s), (n + 1, 30), (n + 30, 20), (-262, f), (r - 90, f), (r, f), (r, s)], (-w, w), 1.2, 2.5)
		heel: Shape = prism([(112, f + 14), (112, f), (196, -8), (r, -8), (r, f + 14)], (-w, w), 1.2, 4.0)
		mouth: Shape = prism([(-258, f + 10), (-258, f - 8), (-255, f - 11), (-97, f - 11), (-93, f - 7), (-88, f + 10)], (-23.5, 23.5), 1.0, 1.6)
		solid: Shape = union(union(long, heel), mouth, smooth=1.5)
		# pads round the pins that hold both halves together
		pads: list[Shape] = [rod("x", 8.0, w - 2, w + 1.6, at=(y, z), round_=0.8) for y, z in self.pins()]
		solid = union(solid, mirror(*pads), smooth=0.8)
		# a long pressed bead that stiffens the sheet
		bead: Shape = mirror(union(capsule((w - 0.6, 31.0, -540), (w - 0.6, 31.0, -290), 2.4), capsule((w - 0.6, 26.0, 40), (w - 0.6, 26.0, 205), 2.4)))
		solid = union(solid, bead, smooth=1.5)
		holes: list[Shape] = [
			block((-w + 3, w - 3), (f + 15, 80), (n + 4, r - 3), 1.0),
			block((-w + 3, w - 3), (f + 3, 80), (-556, -262), 1.0),
			block((-w + 3, w - 3), (f + 3, 80), (-92, r - 3), 1.0),
			block((-19.4, 19.4), (-40, 80), (self.magazine_z[0] - 1.2, self.magazine_z[1] + 1.2), 1.5),
			block((-3.8, 3.8), (-5, 40), (-64.0, -41)),
			block((-w + 3, w - 3), (-4.5, 30), (150, r - 3), 1.0),
		]
		holes[0] = both(holes[0], plane(0, 0, -1, 600))
		if inside:
			holes.append(rod("y", 2.4, 0, 20, at=(0, -18)))
		return cut(solid, *holes, smooth=0.3)

	def pins(self) -> list[Point]:
		"""(y, z) of the pins between the halves."""
		return [(35.0, -588.0), (32.0, -276.0), (33.0, 236.0)]

	def hardware(self) -> Shape:
		"""Pins, rivets, safety lever, catch of the magazine."""
		w: float = self.half - 1.6
		parts: list[Shape] = []
		for y, z in self.pins():
			head: Shape = cut(rod("x", 5.4, w - 4, w + 3.0, at=(y, z), round_=0.7), rod("x", 2.6, w + 1.4, w + 5, at=(y, z)))
			parts.append(mirror(head))
			parts.append(rod("x", 5.0, -w, w, at=(y, z)))
		for y, z in (self.hammer, self.trigger):
			parts.append(mirror(rod("x", 2.6, w - 6, w + 0.5, at=(y, z), round_=0.4)))
		for z in (-420, -330, 60, 130, 200):
			parts.append(mirror(rod("x", 2.4, w - 2, w + 1.0, at=(39.0, z), round_=0.7)))
		at: Point = (33.0, -24.0)
		lever: Shape = union(rod("x", 6.6, -w - 4.2, -w - 0.3, at=at, round_=0.8),
		                     prism([(at[1], at[0] + 5), (at[1], at[0] - 5), (at[1] - 26, at[0] - 3.2), (at[1] - 28, at[0]), (at[1] - 26, at[0] + 3.2)], (-w - 4.2, -w - 0.8), 0.8, 1.8), smooth=1.2)
		pad: Shape = cut(block((-w - 8.4, -w - 2), (at[0] - 2.8, at[0] + 2.8), (at[1] - 27, at[1] - 13), 1.3), *grooves((-w - 8.4, at[0], at[1] - 25), (0, 0, 1.8), 7, (0.9, 12, 0.9), (0, QUARTER / 2, 0)))
		parts += [lever, pad, rod("x", 4.2, w - 3, w + 0.8, at=at, round_=0.4)]
		# the lever behind the magazine that lets it out
		catch: Shape = union(prism([(-97.5, 4), (-97.5, -16), (-95.5, -22), (-92.0, -23.0), (-92.5, 4)], (-9.0, 9.0), 0.9, 1.4), rod("x", 3.0, -13, 13, at=(0.5, -92.5), round_=0.6), smooth=1.0)
		catch = cut(catch, *[make("box", size=[30, 0.9, 0.9], loc=(0, -10 - 2.0 * i, -91.9), rot=(QUARTER / 2, 0, 0)) for i in range(6)])
		return union(*parts, catch)

	def trigger_guard(self) -> Shape:
		f: float = self.floor
		return cut(prism([(-88.5, f + 1), (-88.5, -12), (-81, -19.0), (-56, -19.0), (-38.0, -11), (-34, f + 1)], (-6.0, 6.0), 1.0, 4.5),
		           prism([(-85.8, f + 12), (-85.8, -10.0), (-79, -16.0), (-57, -16.0), (-40.8, -8.8), (-37, f + 12)], (-WIDE, WIDE), 0.0, 3.5), smooth=0.8)

	def butt(self) -> Shape:
		"""The rubber pad."""
		r: float = self.rear
		t: float = self.roof
		pad: Shape = prism([(r + 5, -11), (r + 5, t + 3), (r + 21, t + 1), (r + 25, t - 12), (r + 22.5, 46), (r + 26, 4), (r + 21, -10)], (-25.5, 25.5), 0.0, 5.0)
		# hollow for the shoulder
		pad = cut(pad, rod("x", 190.0, -WIDE, WIDE, at=(52, r + 210.5)), smooth=3.0)
		pad = both(pad, front([(-25.5, 0), (-21, -12), (21, -12), (25.5, 0), (25.5, t - 7), (18, t + 3.5), (-18, t + 3.5), (-25.5, t - 7)], (r, r + 40)), smooth=3.5)
		lines: list[Shape] = [cut(block((-40, 40), (-40, 160), (r + 9.5 + 3.6 * i, r + 11.0 + 3.6 * i)), block((-23.8, 23.8), (-9.0, t + 0.8), (r, r + 40), 3.0)) for i in range(3)]
		return cut(pad, *lines)

	def butt_plate(self) -> Shape:
		r: float = self.rear
		return block((-26.6, 26.6), (-10.5, self.roof + 2.0), (r - 0.4, r + 5.2), 1.2)

	def cheek(self) -> Shape:
		t: float = self.roof
		pad: Shape = both(block((-24.5, 24.5), (t - 14, t + 9), (62, 236), 6.0), plane(0, 0.32, -1, -62 + 0.32 * (t + 2)), smooth=3.0)
		return cut(pad, block((-19.6, 19.6), (0, t + 0.1), (0, 300)), front([(-27.2, 0), (-27.2, t - 9), (-19, t + 0.1), (19, t + 0.1), (27.2, t - 9), (27.2, 0)], (0, 300)))

	def carry_handle(self) -> Shape:
		"""Folded down on the left side."""
		w: float = self.half
		y: float = self.roof - 14
		arms: list[Shape] = [union(capsule((-w - 6, y, z), (-w - 11, y - 34, z + side * 6), 3.2), rod("z", 5.4, z - 7, z + 7, at=(-w - 5.4, y), round_=1.0),
		                           block((-w - 6, -w + 0.5), (y - 6, y + 6), (z - 6.8, z + 6.8), 1.0), smooth=1.5) for z, side in ((-440, 1), (-326, -1))]
		bar: Shape = rod("z", 8.4, -431, -335, at=(-w - 11, y - 35), round_=2.5)
		return union(*arms, cut(bar, *[ring(20, 7.7, -424 + 6.0 * i, -422.6 + 6.0 * i, (-w - 11, y - 35)) for i in range(14)]))

	def monopod(self, inside: bool) -> Shape:
		z: float = 214.0
		socket: Shape = rod("y", 13.0, -20, -6, at=(0, z), round_=1.2)
		post: Shape = rod("y", 8.6, -78, -10, at=(0, z), round_=0.6)
		collar: Shape = cut(rod("y", 13.6, -38, -24, at=(0, z), round_=1.2), *[rod("y", 1.5, -50, -10, at=(14.2 * math.cos(math.pi / 9 * i), z + 14.2 * math.sin(math.pi / 9 * i))) for i in range(18)])
		foot: Shape = union(rod("y", 15.0, -88, -79, at=(0, z), round_=2.6), rod("y", 10.5, -81, -74, at=(0, z), round_=1.0), smooth=1.0)
		return union(socket, post, collar, foot)

	# --- barrel ---

	def barrel(self, inside: bool) -> Shape:
		b: float = self.bore
		e: float = self.breech
		m: float = self.muzzle
		solid: Shape = union(
			rod("z", 22.6, e - 70, e + 26, at=(0, b), round_=0.8),
			rod("z", 20.4, e - 138, e - 60, at=(0, b), round_=1.0),
			funnel(16.6, 20.4, e - 180, e - 137, at=(0, b)),
			rod("z", 16.6, m, e - 170, at=(0, b), round_=0.8))
		solid = union(solid, rod("z", 18.6, m + 48, m + 60, at=(0, b), round_=0.8))
		flutes: list[Shape] = []
		for i in range(8):
			angle: float = QUARTER / 2 * i + QUARTER / 4
			x: float = 18.6 * math.cos(angle)
			y: float = b + 18.6 * math.sin(angle)
			flutes.append(capsule((x, y, m + 88), (x, y, self.nose - 78), 4.6))
		holes: list[Shape] = [rod("z", 6.5, m - 1, e, at=(0, b)), funnel(8.2, 6.5, m - 0.1, m + 1.8, at=(0, b)),
		                      # room for the lugs of the bolt, and the ways in for them
		                      rod("z", 16.6, e + 0.8, e + 30, at=(0, b)), rod("z", 20.0, e + 0.8, e + 16, at=(0, b))]
		for i in range(3):
			angle = 2 * math.pi * i / 3 + 0.52
			holes.append(make("box", size=[13.0, 8, 24], loc=(18.4 * math.sin(angle), b + 18.4 * math.cos(angle), e + 20), rot=(0, 0, -angle)))
		if inside:
			lands: list[Shape] = [rod("z", 1.9, e - 164, e - 112, at=(5.0 * math.cos(math.pi / 4 * i), 5.0 * math.sin(math.pi / 4 * i))) for i in range(8)]
			holes += [union(twist(2 * math.pi / 381, *lands), loc=(0, b, 0)),
			          funnel(9.0, 10.2, e - 76, e + 1, at=(0, b)), funnel(7.1, 9.0, e - 84, e - 76, at=(0, b)), rod("z", 7.1, e - 100, e - 83, at=(0, b))]
		return cut(cut(solid, *flutes, smooth=0.6), *holes)

	def brake(self, inside: bool) -> Shape:
		"""Two arrowheads, one behind the other, with openings that throw the gas back and to the sides."""
		b: float = self.bore
		f: float = self.mouth
		k: float = 23.0 / 47.0
		heads: list[Shape] = []
		ports: list[Shape] = []
		for i in range(2):
			z: float = f + 50.0 * i
			heads.append(plan([(z, -15), (z + 47, -38), (z + 55, -38), (z + 62, -16), (z + 62, 16), (z + 55, 38), (z + 47, 38), (z, 15)], (b - 21.5, b + 21.5), 1.0, 1.5))
			first: float = z + 13.0 - (15.0 - 9.0) / k
			last: float = z + 50.0 - (15.0 - 9.0) / k
			reach: float = (46.0 - 9.0) / k
			ports.append(plan([(first, 9), (first + reach, 46), (last + reach, 46), (last, 9)], (b - 15.0, b + 15.0), 0.0, 2.0))
		collar: Shape = rod("z", 21.0, f + 58, self.muzzle + 46, at=(0, b), round_=1.4)
		neck: Shape = block((-16, 16), (b - 20.6, b + 20.6), (f + 60, f + 116), 2.0)
		solid: Shape = union(*heads, union(collar, neck, smooth=3.0))
		solid = cut(solid, mirror(*ports), smooth=0.8)
		clamp: list[Shape] = [cut(rod("x", 4.4, 11, 21.5, at=(b - 17.5, z), round_=0.6), rod("x", 2.2, 19.5, 23, at=(b - 17.5, z))) for z in (self.muzzle + 21, self.muzzle + 36)]
		lug: Shape = block((-14, 14), (b - 24.5, b - 12), (self.muzzle + 5, self.muzzle + 43), 2.0)
		solid = union(solid, lug, smooth=1.5)
		return union(cut(solid, rod("z", 8.6, f - 1, self.muzzle + 2, at=(0, b)), rod("z", 11.0, f + 13, self.muzzle - 6, at=(0, b), round_=2.0), rod("z", 16.6, self.muzzle - 0.2, self.muzzle + 60, at=(0, b)),
		                 block((-0.8, 0.8), (b - 30, b - 15), (self.muzzle + 3, self.muzzle + 50))), *clamp)

	def barrel_spring(self) -> Shape:
		return union(coil(3.6, 0.7, 6.2, 30, 0.0, (0, 0), 10), rod("z", 2.0, -6, 196))

	# --- carrier and bolt ---

	def carrier(self, inside: bool) -> Shape:
		b: float = self.bore
		e: float = self.breech
		r: float = -14.0
		body: Shape = both(block((-22.0, 22.0), (self.seam + 6, self.roof - 6), (e + 30, r), 1.6), front([(-22.5, b - 10), (-14, b - 23), (14, b - 23), (22.5, b - 10), (22.5, b + 16), (12, b + 28.5), (-12, b + 28.5), (-22.5, b + 16)], (e, r + 10)), smooth=1.5)
		collar: Shape = rod("z", 19.6, e + 27.5, e + 40, at=(0, b), round_=1.0)
		boss: Shape = rod("x", 9.0, 15, 23.4, at=(b, self.handle), round_=1.0)
		solid: Shape = union(body, collar, boss)
		holes: list[Shape] = [
			# lightening cuts on the sides, slot of the hammer
			mirror(block((18.6, 30), (b - 7, b + 7), (e + 62, e + 122), 3.5), block((18.6, 30), (b - 7, b + 7), (-72, -28), 3.5)),
			block((-6.4, 6.4), (0, b + 10), (-90, r + 1), 0.8),
			# the cam slot of the bolt
			block((-4.8, 4.8), (b + 12, 200), (e + 46, e + 76), 4.6),
		]
		if inside:
			holes += [rod("z", 15.4, e, e + 100, at=(0, b)), rod("z", 4.4, e + 90, -90, at=(0, b)), rod("z", 15.2, -62, r + 1, at=(0, b))]
		else:
			holes += [rod("z", 15.4, e, e + 44, at=(0, b)), rod("z", 15.2, r - 6, r + 1, at=(0, b))]
		return cut(solid, *holes, smooth=0.5)

	def charging_handle(self) -> Shape:
		b: float = self.bore
		z: float = self.handle
		stem: Shape = rod("x", 5.2, 17, 40, at=(b, z), round_=0.5)
		knob: Shape = cut(rod("x", 9.2, 36, 62, at=(b, z), round_=2.4), *[rod("x", 1.3, 30, 70, at=(b + 9.7 * math.cos(math.pi / 8 * i), z + 9.7 * math.sin(math.pi / 8 * i))) for i in range(16)])
		return union(stem, knob, smooth=1.0)

	def bolt(self) -> Shape:
		b: float = self.bore
		e: float = self.breech
		lugs: list[Shape] = []
		for i in range(3):
			angle: float = 2 * math.pi * i / 3
			lugs.append(make("box", size=[12.0, 9.0, 13.0], round=0.8, loc=(15.2 * math.sin(angle), b + 15.2 * math.cos(angle), e + 8.6), rot=(0, 0, -angle)))
		body: Shape = union(rod("z", 14.6, e + 1.2, e + 92, at=(0, b), round_=0.8), *lugs, smooth=0.6)
		dimple: Shape = rod("z", 10.3, e, e + 3.0, at=(0, b))
		claw: Shape = union(block((11.0, 16.2), (b - 4.2, b + 4.2), (e + 1.0, e + 26), 0.9))
		eject: Shape = rod("z", 2.2, e + 1.6, e + 5, at=(-6.4, b + 2.0), round_=0.5)
		cam: Shape = rod("y", 4.4, b, b + 25, at=(0, e + 52), round_=0.8)
		return union(cut(union(body, claw), dimple, rod("z", 1.4, e - 1, e + 8, at=(0, b)), rod("x", 1.2, 13, 20, at=(b, e + 19))), eject, cam)

	def firing_pin(self) -> Shape:
		b: float = self.bore
		e: float = self.breech
		return union(rod("z", 1.3, e + 2.4, e + 20, at=(0, b), round_=0.4), rod("z", 3.6, e + 92, -82, at=(0, b), round_=0.6), rod("z", 6.0, -90, -84.4, at=(0, b), round_=0.8))

	def hammer_shape(self) -> Shape:
		"""Fallen: its face on the firing pin."""
		y, z = self.hammer
		b: float = self.bore
		hub: Shape = rod("x", 8.0, -7.0, 7.0, at=(y, z), round_=0.6)
		arm: Shape = prism([(z - 6.2, y), (z - 6.2, b + 6), (z - 4.6, b + 8.5), (z + 5, b + 7.0), (z + 12, b - 5), (z + 12, b - 13), (z + 6, y)], (-5.6, 5.6), 1.0, 1.6)
		spring: Shape = mirror(union(coil(8.6, 1.1, 2.5, 2, 0.0, (0, 0), 16), rot=(0, QUARTER, 0), loc=(7.4, y, z)))
		return union(cut(union(hub, arm, smooth=2.5), rod("x", 2.6, -9, 9, at=(y, z))), spring)

	def buffer(self, inside: bool) -> Shape:
		b: float = self.bore
		r: float = self.rear
		guide: Shape = union(rod("z", 7.6, 70, r - 2, at=(0, b), round_=1.2), rod("z", 19.5, r - 9, r - 0.4, at=(0, b), round_=1.0))
		return union(guide, block((-23.4, 23.4), (self.seam + 1, self.roof - 3.5), (r - 5, r - 0.6), 0.6))

	# --- magazine ---

	def magazine(self) -> Shape:
		z0, z1 = self.magazine_z
		y: float = self.base_
		top: float = 50.0
		tube: Shape = both(block((-18.6, 18.6), (y, top + 6), (z0, z1), 2.6), plane(0, 1, 0, top))
		# pressed panels on the sides, a thick rim on the floor
		ribs: list[Shape] = [block((17.6, 19.6), (y + 12, 4), (z, z + 11.0), 0.9) for z in (z0 + 19, z0 + 52.5, z0 + 86, z0 + 119.5)]
		box: Shape = cut(union(tube, mirror(*ribs), smooth=0.8), block((-17.2, 17.2), (y + 2, top + 9), (z0 + 1.4, z1 - 1.4), 1.6), block((-WIDE, WIDE), (22, 90), (z0 - 1, z0 + 34), 3.0))
		lips: Shape = cut(block((-18.4, 18.4), (top - 6, top + 3.0), (z0 + 38, z1 - 0.4), 2.0), block((-9.6, 9.6), (0, 90), (z0, z1 + 5)), block((-17.0, 17.0), (0, top + 1.6), (z0, z1 - 2), 1.0))
		floor: Shape = block((-20.4, 20.4), (y - 5, y + 2.2), (z0 - 1.6, z1 + 1.6), 1.6)
		notch: Shape = block((-7, 7), (0, 6), (z1 - 1, z1 + 3.0), 0.8)
		return union(box, lips, floor, notch)

	def follower(self) -> Shape:
		z0, z1 = self.magazine_z
		plate: Shape = union(block((-15.8, 15.8), (30.0, 36.5), (z0 + 5, z1 - 5), 1.4), rod("z", 9.0, z0 + 12, z1 - 8, at=(-5.5, 33.5), round_=1.6), smooth=1.5)
		return union(plate, block((-14.5, 14.5), (6, 34), (z0 + 5, z0 + 8), 0.8), block((-14.5, 14.5), (6, 34), (z1 - 8, z1 - 5), 0.8))

	def magazine_spring(self) -> Shape:
		z0, z1 = self.magazine_z
		wire: list[Vector] = [(0.0, 29.0 - 8.2 * i, z1 - 11 if i % 2 else z0 + 11) for i in range(12)]
		pieces: list[Shape] = []
		for p, q in zip(wire, wire[1:]):
			for x in (-10.0, 10.0):
				pieces.append(capsule((x, p[1], p[2]), (x, q[1], q[2]), 1.1))
		for p in wire:
			pieces.append(capsule((-10.0, p[1], p[2]), (10.0, p[1], p[2]), 1.1))
		return union(*pieces)

	# --- bipod ---

	def yoke(self, inside: bool) -> Shape:
		y, z = self.legs
		body: Shape = prism([(z - 17, y + 13), (z - 17, y - 3), (z - 11, y - 10), (z + 11, y - 10), (z + 17, y - 3), (z + 17, y + 11)], (-18, 18), 1.6, 3.0)
		knob: Shape = rod("y", 7.0, y - 18, y - 8, at=(0, z), round_=1.6)
		return union(body, knob, smooth=0.8)

	def leg(self, side: int) -> Shape:
		"""About the pin in the yoke; @side is 1 for the right one."""
		y, z = self.legs

		def at(t: float) -> Vector:
			"""Along the leg, @t from 0 at the pin to 1 at the foot."""
			return (side * (22.0 + 84.0 * t), y - 1.0 - 226.0 * t, z - 26.0 * t)

		hinge: Shape = union(rod("x", 9.5, 16.5, 26, at=(y - 1, z), round_=1.2) if side > 0 else rod("x", 9.5, -26, -16.5, at=(y - 1, z), round_=1.2),
		                     cut(rod("x", 5.4, 25, 30, at=(y - 1, z), round_=0.8), rod("x", 2.7, 28.5, 32, at=(y - 1, z))) if side > 0 else rod("x", 5.4, -30, -25, at=(y - 1, z), round_=0.8))
		upper: Shape = capsule(at(0.02), at(0.60), 7.8)
		lower: Shape = capsule(at(0.5), at(0.93), 5.6)
		collar: Shape = capsule(at(0.565), at(0.615), 9.6)
		latch: Shape = capsule(at(0.15), at(0.19), 9.2)
		foot: Shape = union(horn(at(0.925), at(0.95), 8.5, 10.5), horn(at(0.955), at(1.05), 8.5, 1.4), smooth=2.0)
		return union(union(hinge, upper, smooth=2.5), collar, latch, lower, foot, smooth=0.8)

	# --- telescopic sight ---

	def telescope(self, inside: bool) -> Shape:
		s: float = self.sight
		axis: Point = (0.0, s)
		tube: Shape = union(
			rod("z", 30.5, -336, -284, at=axis, round_=1.6), funnel(30.2, 15.2, -285, -244, at=axis),
			rod("z", 15.0, -250, -28, at=axis),
			funnel(15.2, 21.6, -52, -26, at=axis), rod("z", 21.8, -27, 30, at=axis, round_=1.4), smooth=2.0)
		# the ring that changes the magnification, the eyepiece, the saddle of the turrets
		zoom: Shape = cut(rod("z", 23.0, -24, -8, at=axis, round_=1.0), *[rod("z", 1.4, -30, 0, at=(23.6 * math.cos(math.pi / 14 * i), s + 23.6 * math.sin(math.pi / 14 * i))) for i in range(28)])
		saddle: Shape = union(both(rod("z", 18.5, -166, -128, at=axis, round_=2.0)), rod("y", 12.5, s, s + 21, at=(0, -147), round_=1.0), rod("x", 12.5, 0, 21, at=(s, -147), round_=1.0), rod("x", 12.5, -20, 0, at=(s, -147), round_=1.0), smooth=2.0)
		teeth: list[Shape] = []
		for i in range(20):
			c: float = 12.3 * math.cos(math.pi / 10 * i)
			q: float = 12.3 * math.sin(math.pi / 10 * i)
			teeth += [rod("y", 1.0, s + 27, s + 50, at=(c, -147 + q)), rod("x", 1.0, 27, 50, at=(s + c, -147 + q)), rod("x", 1.0, -50, -25, at=(s + c, -147 + q))]
		caps: Shape = cut(union(rod("y", 11.8, s + 21.6, s + 39, at=(0, -147), round_=1.2), rod("x", 11.8, 21.6, 39, at=(s, -147), round_=1.2), rod("x", 11.8, -35, -20.6, at=(s, -147), round_=1.2)), *teeth)
		solid: Shape = union(tube, zoom, saddle, caps)
		solid = cut(solid, rod("z", 28.4, -340, -322, at=axis), rod("z", 19.6, 22, 40, at=axis))
		if inside:
			solid = cut(solid, rod("z", 28.4, -324, -288, at=axis), funnel(28.0, 13.2, -288.5, -246, at=axis), rod("z", 13.2, -247, -50, at=axis), funnel(13.2, 19.6, -51, -28, at=axis), rod("z", 19.6, -28.5, 24, at=axis))
		return solid

	def lenses(self, inside: bool) -> Shape:
		s: float = self.sight
		first: Shape = both(rod("z", 28.6, -330, -318, at=(0, s)), make("sphere", radius=90.0, loc=(0, s, -237.5)), smooth=0.3)
		last: Shape = both(rod("z", 19.8, 17, 26, at=(0, s)), make("sphere", radius=60.0, loc=(0, s, -35.0)), smooth=0.3)
		parts: list[Shape] = [first, last]
		if inside:
			parts += [both(rod("z", 13.4, -104, -90, at=(0, s)), make("sphere", radius=26, loc=(0, s, -79)), make("sphere", radius=26, loc=(0, s, -115))), both(rod("z", 13.4, -214, -200, at=(0, s)), make("sphere", radius=26, loc=(0, s, -189)), make("sphere", radius=26, loc=(0, s, -225)))]
		return union(*parts)

	def mount(self, z: float) -> Shape:
		"""A ring on the rail."""
		s: float = self.sight
		t: float = self.top
		foot: Shape = front([(-14.5, t - 6.8), (14.5, t - 6.8), (14.5, t + 1.5), (10.5, t + 8), (-10.5, t + 8), (-14.5, t + 1.5)], (z - 11, z + 11), 0.8)
		body: Shape = union(foot, block((-9.5, 9.5), (t + 4, s - 8), (z - 9, z + 9), 1.0), rod("z", 19.4, z - 10, z + 10, at=(0, s), round_=0.8), mirror(block((15, 23.5), (s - 5.5, s + 5.5), (z - 10, z + 10), 1.0)), smooth=1.2)
		body = cut(body, rod("z", 14.9, z - 20, z + 20, at=(0, s)), block((-40, 40), (s - 0.5, s + 0.5), (z - 20, z + 20)),
		           front([(-7.6, t - 12), (7.6, t - 12), (10.8, t - 4.1), (10.8, t - 2.6), (8.0, t + 0.05), (-8.0, t + 0.05), (-10.8, t - 2.6), (-10.8, t - 4.1)], (z - 20, z + 20)))
		screws: list[Shape] = [cut(rod("y", 2.4, s + 4, s + 7.6, at=(side * 20.2, z + dz), round_=0.4), rod("y", 1.2, s + 6, s + 9, at=(side * 20.2, z + dz))) for side in (-1, 1) for dz in (-5.5, 5.5)]
		nut: Shape = make("box", size=[6, 11, 11], round=1.0, loc=(17.0, t - 2.6, z))
		return union(body, *screws, nut, rod("x", 3.0, 19, 22.5, at=(t - 2.6, z), round_=0.6), rod("x", 4.6, -17.5, -14, at=(t - 2.6, z), round_=0.8))

	# --- all together ---

	def write(self) -> None:
		m: Any = self.model
		b: float = self.bore
		breech: Vector = (0.0, b, self.breech)
		well: Vector = (0.0, 0.0, sum(self.magazine_z) / 2)
		trigger: Vector = (0.0, *self.trigger)
		hammer: Vector = (0.0, *self.hammer)
		sheet: str = "parkerized"
		steel: str = "phosphate-black"
		lift: Vector = (0.0, 6.0, 0.0)

		m.part("Receiver", "", "lower", "The lower receiver.", self.lower, sheet, 0.7, simplify=0.02, shading=1.2)
		m.part("Upper", "Receiver", "upper", "The upper receiver, a box of sheet steel.", self.upper, sheet, 0.7, simplify=0.02, shading=1.2)
		m.part("Rail", "Upper", "rail", "The rail for the sight.", lambda inside: rail(self.top, (-450, 4), -444.0, 0.0), "anodized-black", 0.6, simplify=0.02, shading=3.0)
		m.part("FrontPlate", "Upper", "front-plate", "The plate in front, in which the barrel moves.", self.front_plate, steel, 0.5)
		m.empty("Port", "Upper", (self.half, b + 1.0, self.breech + 66.0))
		m.part("Hardware", "Receiver", "hardware", "Pins, rivets, safety, catch of the magazine.", self.hardware(), steel, 0.5, how="half", simplify=0.03, shading=7.0)
		m.part("TriggerGuard", "Receiver", "trigger-guard", "Trigger guard.", self.trigger_guard(), steel, 0.5)
		m.part("Grip", "Receiver", "grip", "Pistol grip.", lambda inside: union(self.small.grip(inside), loc=lift), "polymer-black", 0.5, simplify=0.04, shading=7.0)
		m.part("GripScrew", "Grip", "grip-screw", "The screw that holds the grip.", union(self.small.grip_screw(), loc=lift), steel, 0.4, how="inside")
		y, z = self.small.on_grip(-46.0, 0.0)
		m.empty("GripRight", "Grip", (0.0, y + 6.0, z), (-self.small.lean, 0.0, 0.0))
		m.part("ButtPlate", "Receiver", "butt-plate", "The plate behind the receivers.", self.butt_plate(), steel, 0.6)
		m.part("ButtPad", "Receiver", "butt-pad", "Rubber pad.", self.butt(), "rubber-black", 0.6, simplify=0.02, shading=2.0)
		m.part("CheekPad", "Upper", "cheek-pad", "Pad for the cheek.", self.cheek(), "rubber-black", 0.6)
		m.part("CarryHandle", "Upper", "carry-handle", "Handle for carrying, folded down on the left.", self.carry_handle(), steel, 0.5, how="keep", simplify=0.04, shading=10.0)
		m.part("Monopod", "Receiver", "monopod", "The leg under the butt.", self.monopod, steel, 0.5)
		m.part("Yoke", "Receiver", "yoke", "What the legs hang on.", self.yoke, steel, 0.5)
		pin: Vector = (0.0, *self.legs)
		m.part("LegRight", "Yoke", "leg-right", "Right leg of the bipod.", self.leg(1), steel, 0.6, pin, "gone", simplify=0.04, shading=9.0)
		m.part("LegLeft", "Yoke", "leg-left", "Left leg of the bipod.", self.leg(-1), steel, 0.6, pin, "keep", simplify=0.04, shading=9.0)
		m.empty("GripLeft", "Receiver", (0.0, 14.0, -330.0), rifle.UNDER_HAND)

		m.part("Telescope", "Upper", "telescope", "Telescopic sight.", self.telescope, "anodized-black", 0.5, simplify=0.03, shading=6.0)
		m.part("Lenses", "Telescope", "lenses", "Its glass.", self.lenses, "lens-coated", 0.5, how="half", shading=1.0)
		m.part("MountFront", "Telescope", "mount", "A ring that holds the sight.", self.mount(-215.0), steel, 0.5, (0.0, self.top, -215.0), "half")
		m.again("MountRear", "Telescope", "mount", steel, (0.0, self.top, -75.0), "half")

		m.part("Barrel", "", "barrel", "The barrel, fluted.", self.barrel, steel, 0.55, breech, window=self.breech - 150.0, simplify=0.03, shading=6.0)
		m.part("Brake", "Barrel", "brake", "Muzzle brake.", self.brake, steel, 0.5, simplify=0.03, shading=4.0)
		m.part("BarrelSpring", "", "barrel-spring", "The spring that brings the barrel forward.", self.barrel_spring(), "bare-steel", 0.7, (0.0, 0.0, 0.0), "inside", simplify=0.12, shading=40.0)
		m.parts[-1] = (*m.parts[-1][:2], (0.0, 53.0, self.nose + 8.0), *m.parts[-1][3:])

		m.part("BoltCarrier", "", "bolt-carrier", "The carrier of the bolt.", self.carrier, "magazine-steel", 0.5, breech, simplify=0.02, shading=1.5)
		m.part("ChargingHandle", "BoltCarrier", "charging-handle", "The handle on the carrier.", self.charging_handle(), steel, 0.45, how="gone")
		m.empty("GripSlide", "BoltCarrier", (50.0, b, self.handle), rifle.BEHIND_HAND)
		m.part("Bolt", "BoltCarrier", "bolt", "The bolt with its three lugs.", self.bolt(), "bare-steel", 0.4, breech, "keep")
		m.part("FiringPin", "BoltCarrier", "firing-pin", "The firing pin.", self.firing_pin(), "bare-steel", 0.4, breech, "inside")
		m.part("Hammer", "", "hammer", "The hammer, fallen, with its spring.", self.hammer_shape(), steel, 0.45, hammer, "inside", simplify=0.02, shading=9.0)
		m.part("Trigger", "", "trigger", "The trigger.", union(self.small.trigger_shape(), loc=(0.0, 6.0, 4.0)), steel, 0.35, trigger, "keep")
		m.empty("TriggerPoint", "Trigger", (0.0, 1.5, self.trigger[1] - 5.6))
		m.part("Magazine", "", "magazine", "Magazine for ten rounds.", self.magazine(), sheet, 0.55, well, simplify=0.02, shading=1.5)
		m.part("Follower", "Magazine", "follower", "Follower of the magazine.", self.follower(), "dark-steel", 0.55, well, "keep", simplify=0.03, shading=6.0)
		m.part("MagazineSpring", "Magazine", "magazine-spring", "Spring of the magazine.", self.magazine_spring(), "bare-steel", 0.5, well, "inside", simplify=0.12, shading=40.0)
		m.empty("GripMagazine", "Magazine", (0.0, self.base_ - 5.0, well[2]))

		m.part("Buffer", "Receiver", "buffer", "Guide of the recoil spring, and the plate that it stands on.", self.buffer, steel, 0.5, how="inside")
		start: float = -60.5
		length: float = self.rear - 9.5 - start
		pitch: float = length / self.coils / 4
		m.shape("recoil-spring", "Four turns of the recoil spring; there are several of these in a row.", coil(12.6, 1.45, pitch, 4, 0.0, (0, 0), 16), "inside", 0.6, (0.0, 0.0, 0.0), simplify=0.15, shading=40.0)
		for i in range(self.coils):
			m.again(f"Coil{i + 1}", "", "recoil-spring", "bare-steel", (0.0, b, start + length * i / self.coils), "inside")
		m.empty("Chamber", "", breech)
		m.empty("Muzzle", "", (0.0, b, self.mouth), component=rifle.SHOOTS % 2500)

		m.gun.prefab("rifle-50", "A heavy self-loading rifle in .50 whose barrel recoils. It looks along -Z; the origin is where the web of the hand holds it.", m.tree("Rifle50", False))
		m.gun.prefab("rifle-50-cutaway", "The same rifle with its right half cut away, as in teaching.", m.tree("Rifle50Cutaway", True))


def write_all(writer: Any) -> None:
	write_common(writer)
	Rifle50(base.Gun(writer, "rifle-50", 0x5000)).write()


if __name__ == "__main__":
	sys.exit(rifle.run("the rifle in .50", "make-rifle-50.py", write_all))
