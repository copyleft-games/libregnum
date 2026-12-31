#!/usr/bin/env python3
# make-machine-gun-762.py - writes the shape, mesh, material and prefab files of the belt-fed machine gun
#
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
#     ./make-machine-gun-762.py            (writes machine-gun-762/, its prefabs and some of common/)
#     ./make-machine-gun-762.py --check    (exit 1 when a file is not what it would write)
#
# A picture of a belt-fed general purpose machine gun for films and games:
# outside, and what a cutaway shows. It has no names or marks on it. The
# inside is drawn so that it looks right, and is not a design of anything.
#
# Frame and units are those of make-firearms.py; the helpers for long guns are
# those of make-rifle-556.py, and so are the pistol grip and the trigger. It
# looks along -Z, +Y is up, +X is right, the origin is where the web of the
# hand holds the grip, and the numbers are millimetres.

import importlib.util
import math
import os
import sys

from types import ModuleType
from typing import Any

ROOT: str = os.path.dirname(os.path.abspath(__file__))


def load(name: str) -> ModuleType:
	"""Another script of this folder as a module."""
	spec: Any = importlib.util.spec_from_file_location(name.replace("-", "_"), os.path.join(ROOT, name + ".py"))
	module: ModuleType = importlib.util.module_from_spec(spec)
	old: bool = sys.dont_write_bytecode
	sys.dont_write_bytecode = True
	spec.loader.exec_module(module)
	sys.dont_write_bytecode = old
	return module


long: ModuleType = load("make-rifle-556")
base: ModuleType = long.base

Shape = dict[str, Any]
Point = tuple[float, float]
Vector = tuple[float, float, float]

QUARTER: float = math.pi / 2
WIDE: float = 400.0             # wider than the gun and what stands beside it

make, union, both, cut, mirror = base.make, base.union, base.both, base.cut, base.mirror
block, rod, funnel, capsule, horn, plane = base.block, base.rod, base.funnel, base.capsule, base.horn, base.plane
prism, grooves, coil, Node = base.prism, base.grooves, base.coil, base.Node
front, ring = long.front, long.ring


def write_common(w: Any) -> None:
	w.material("ammo-olive", "Boxes for belts: sheet steel with olive paint.", base_color=[0.17, 0.19, 0.10, 1], metallic=0.0, roughness=0.62, porosity=0, rain_drops=1)


class MachineGun762(long.Rifle556):
	"""Its measures, in millimetres, and its parts. Grip and trigger are those of the rifle."""

	bore: float = 62.0              # height of the bore above the web of the hand
	breech: float = -300.0
	muzzle: float = -930.0          # end of the barrel
	mouth: float = -982.0           # end of the flash hider
	nose: float = -388.0            # ends of the receiver
	rear: float = 34.0
	low: float = 4.0                # and below and above
	high: float = 84.0
	half: float = 25.0              # of its width
	port: float = -660.0            # of the gas, 360 from the breech
	drop: float = 30.0              # of the piston below the bore
	butt: float = 290.0
	travel: float = 140.0
	tray: float = 75.0              # height of the floor of the feed tray
	feed: Point = (-292.0, -196.0)  # ends of the opening for the belt
	slot: Vector = (0.0, 82.0, -208.0)      # head of the next cartridge
	hinge: Point = (91.0, -318.0)   # (y, z) of the cover
	pivot: Vector = (0.0, 26.0, -640.0)     # of the legs of the bipod
	ground: float = -268.0
	trigger: Point = (16.5, -54.0)
	sight: float = 124.0            # height of the line of sight
	coils: int = 8
	stand: float = 1050.0           # height of the gun on its tripod

	def __init__(self, gun: Any) -> None:
		self.model: Any = long.Model(gun, ((-300.0, 160.0), (-1010.0, 320.0)))

	# --- receiver ---

	def receiver(self, inside: bool) -> Shape:
		b: float = self.bore
		h: float = self.half
		n, r = self.nose, self.rear
		box: Shape = union(prism([(n, 14), (n, self.high), (r, self.high), (r, 17), (r - 8, 9.0), (n + 6, 9.0)], (-h, h), 1.2, 3.0),
		                   prism([(-124, 20), (-112, self.low), (-22, self.low), (r - 14, 10), (r - 14, 20)], (-h, h), 1.2, 3.0))
		# pressed ribs along the sides, and what the trunnion is riveted with
		ribs: Shape = mirror(union(block((h - 2, h + 1.6), (44, 50), (-184, 8), 1.4), block((h - 2, h + 1.6), (24, 30), (-300, -110), 1.4)))
		plate: Shape = mirror(prism([(n, 40), (n, 80), (-318, 80), (-306, 68), (-306, 40)], (h - 1, h + 2.4), 0.8, 2.0))
		rivets: Shape = mirror(*[rod("x", 3.0, h, h + 3.6, at=(y, z), round_=1.1) for z in (-374, -352, -330) for y in (48, 71)],
		                       *[rod("x", 2.5, h, h + 1.4, at=(y, z), round_=0.7) for z in (-290, -200, -130, -60, 16) for y in (17,)],
		                       *[rod("x", 2.5, h, h + 1.4, at=(y, z), round_=0.7) for z in (-150, -90, -30, 20) for y in (73,)])
		# the frame of the feed tray stands out on both sides
		shelf: Shape = block((-h - 12, h + 8), (self.tray - 6.0, self.tray + 1.0), (self.feed[0] - 4, self.feed[1] + 5), 1.5)
		solid: Shape = union(union(box, ribs, plate, smooth=0.8), rivets, shelf, smooth=0.5)
		holes: list[Shape] = [
			# the way of the bolt, and that of the piston below it
			block((-19.0, 19.0), (b - 14.5, self.high + 10 if inside else b + 13.0), (self.breech, r - 9), 1.0),
			rod("z", 14.8, n - 1, self.breech + 3, at=(0, b)),
			block((-13.0, 13.0), (b - self.drop - 12.0, b - 10), (n + 26, r - 9), 1.0),
			rod("z", 13.0, n - 1, n + 40, at=(0, b - self.drop)),
			# the belt goes through from left to right
			block((-WIDE, WIDE), (self.tray, self.high + 10), self.feed, 0.6),
			# cases fall out below, from the way of the bolt down
			block((-10.0, 10.0), (-20, b), (-268, -192), 2.0),
			# trigger
			block((-4.0, 4.0), (-5, 30), (-70, -42)),
			# the handle runs in a slot on the right
			block((h - 9, WIDE), (b - 3.6, b + 3.6), (-216, -58), 1.5),
		]
		if inside:
			holes += [block((-16.0, 16.0), (8.0, b), (-104, -24), 1.0)]
		solid = cut(solid, *holes, smooth=0.3)
		# the web of the hand lies under a hook at the rear
		return cut(solid, rod("x", 13.0, -WIDE, WIDE, at=(-6.0, 11.5)), smooth=1.2)

	def cover(self, inside: bool) -> Shape:
		"""The top cover, about its hinge."""
		y, z = self.hinge
		h: float = self.half
		s: float = self.high + 0.4
		body: Shape = union(prism([(z - 9, s), (z - 9, 95), (z + 4, 104), (-204, 106), (-186, 98), (-186, s)], (-h + 0.5, h - 0.5), 2.2, 4.0),
		                    prism([(-210, s), (-210, 99), (-122, 97.5), (-108, 91), (-108, s)], (-h + 0.5, h - 0.5), 2.2, 4.0), smooth=3.0)
		# it is wider over the tray, where levers push the belt
		wide: Shape = prism([(self.feed[0] - 2, s + 1), (self.feed[0] + 8, 103), (self.feed[1] - 10, 103), (self.feed[1] + 3, s + 1)], (-h - 10, h + 7), 1.8, 3.0)
		rib: Shape = block((-7, 7), (96, 108.5), (z + 14, -204), 2.2)
		pins: Shape = union(rod("x", 5.0, -h - 2.5, h + 2.5, at=(y, z), round_=1.0), rod("x", 4.0, -h - 4.5, h + 4.5, at=(90, -116), round_=1.2))
		solid: Shape = union(union(body, wide, rib, smooth=2.0), pins, smooth=0.6)
		if not inside:
			return cut(solid, block((-WIDE, WIDE), (60, 90), self.feed, 0.5))
		return cut(solid, block((-h + 3, h - 3), (60, 101), (z + 8, -122), 1.5), block((-WIDE, WIDE), (60, 90), self.feed, 0.5))

	def feed_lever(self) -> Shape:
		"""In the cover: the lever that a roller of the bolt pushes aside, with the pawls."""
		arm: Shape = union(capsule((9.0, 98.0, -134.0), (-6.0, 98.0, -232.0), 3.0), rod("y", 6.0, 95.0, 101.0, at=(3.0, -172.0), round_=0.6), smooth=2.0)
		slide: Shape = block((-20, 12), (95.0, 99.5), (-262, -226), 1.0)
		pawls: Shape = union(*[prism([(z - 5, 97), (z - 5, 90.5), (z + 5, 90.5), (z + 5, 97)], (-12, -4), 0.6, 1.0) for z in (-255, -234)])
		return union(arm, slide, pawls, smooth=0.6)

	def tray_shape(self) -> Shape:
		"""The floor that the belt slides on, with a lip on the left where it comes up."""
		z0, z1 = self.feed
		t: float = self.tray
		h: float = self.half
		floor: Shape = block((-h - 10, h + 7), (t - 3.0, t), (z0 + 0.6, z1 - 0.6), 0.6)
		lip: Shape = both(cut(rod("z", 12.0, z0 + 0.6, z1 - 0.6, at=(-h - 10, t - 12)), rod("z", 9.4, z0 - 1, z1 + 1, at=(-h - 10, t - 12))), plane(1, 0, 0, -h - 9.6), plane(0, -1, 0, -t + 14))
		# cartridges go forward and down through a gap in it
		return cut(union(floor, lip), block((-6.6, 6.6), (t - 10, t + 5), (z0 - 5, z1 - 12), 1.0))

	def rear_sight(self) -> Shape:
		z: float = -52.0
		s: float = self.sight
		foot: Shape = block((-13, 13), (self.high - 1, self.high + 6), (z - 26, z + 14), 1.5)
		leaf: Shape = cut(front([(-10.5, self.high + 3), (10.5, self.high + 3), (9.0, s + 9), (-9.0, s + 9)], (z - 2, z + 2), 0.6, 2.0),
		                  front([(-5.6, self.high + 12), (5.6, self.high + 12), (5.6, s - 8), (-5.6, s - 8)], (z - 9, z + 9), 0.0, 1.0), rod("z", 1.8, z - 9, z + 9, at=(0, s)))
		ears: Shape = mirror(prism([(z - 11, self.high + 2), (z + 9, self.high + 2), (z + 5, self.high + 18), (z - 6, self.high + 18)], (10.8, 13.4), 0.6, 3.0))
		drum: Shape = rod("x", 4.6, 12.5, 18.0, at=(self.high + 9, z), round_=0.8)
		return union(foot, leaf, ears, drum, smooth=0.5)

	def grip(self, inside: bool) -> Shape:
		return super().grip(inside)

	def guard(self) -> Shape:                       # type: ignore[override]
		bow: Shape = cut(prism([(-96, 8), (-96, -17), (-88, -23.5), (-58, -23.5), (-40.0, -14.5), (-40.0, 8)], (-6.5, 6.5), 1.0, 4.5),
		                 prism([(-92.6, 20), (-92.6, -15.4), (-86, -20.3), (-59, -20.3), (-43.0, -12.0), (-43.0, 20)], (-WIDE, WIDE), 0.0, 3.5), smooth=0.8)
		return both(bow, plane(0, 1, 0, 5.0))

	def controls(self) -> Shape:
		"""The ends of pins, and the safety."""
		h: float = self.half
		pins: Shape = mirror(*[rod("x", 3.2, h - 2, h + 1.2, at=at, round_=0.5) for at in ((16.5, -54.0), (13.0, -104.0), (23.0, 22.0))])
		safety: Shape = rod("x", 5.6, -h - 6.5, h + 6.5, at=(15.0, -31.0), round_=1.2)
		return union(pins, safety)

	def sear(self) -> Shape:
		return union(prism([(-104, 9), (-104, 15), (-70, 20.5), (-64, 20.5), (-64, 12)], (-5, 5), 0.8, 1.2), rod("x", 3.4, -8, 8, at=(13.0, -98.0)))

	def handle(self) -> Shape:
		"""The charging handle on the right, all the way forward."""
		h: float = self.half
		b: float = self.bore
		rail: Shape = block((h - 8, h + 1.2), (b - 3.2, b + 3.2), (-213, -186), 0.6)
		stem: Shape = rod("x", 4.4, h - 2, h + 16, at=(b, -204))
		knob: Shape = union(rod("x", 7.0, h + 10, h + 40, at=(b, -204), round_=3.0))
		return union(rail, stem, knob, smooth=1.0)

	# --- barrel and gas ---

	def barrel(self, inside: bool) -> Shape:
		b: float = self.bore
		e: float = self.breech
		m: float = self.muzzle
		solid: Shape = union(
			rod("z", 17.5, self.nose - 26, self.nose - 1, at=(0, b), round_=0.8), rod("z", 14.6, self.nose - 10, e, at=(0, b), round_=0.6), rod("z", 14.4, -520, self.nose - 20, at=(0, b), round_=0.8),
			funnel(11.6, 14.4, -560, -520, at=(0, b)), rod("z", 11.6, self.port, -559, at=(0, b)), rod("z", 10.4, m + 18, self.port, at=(0, b)), rod("z", 7.8, m, m + 20, at=(0, b), round_=0.8))
		# notches of the nut that holds it
		notches: list[Shape] = [make("box", size=[6, 5, 14], loc=(18.6 * math.cos(math.pi / 5 * i), b + 18.6 * math.sin(math.pi / 5 * i), self.nose - 13), rot=(0, 0, math.pi / 5 * i)) for i in range(10)]
		holes: list[Shape] = [rod("z", 3.9, m - 1, e + 1, at=(0, b)), funnel(5.2, 3.9, m - 0.1, m + 1.4, at=(0, b))] + notches
		if inside:
			holes += [funnel(5.75, 6.0, e - 39, e + 1, at=(0, b)), funnel(4.35, 5.75, e - 43.5, e - 39, at=(0, b)), rod("z", 4.35, e - 51, e - 43, at=(0, b)), rod("y", 1.6, b - 14, b, at=(0, self.port))]
		return cut(solid, *holes)

	def carry_handle(self) -> Shape:
		"""On the barrel, leaning to the right so that the sights are free."""
		z: float = -436.0
		clamp: Shape = cut(rod("z", 19.0, z - 9, z + 9, round_=1.2), rod("z", 14.0, z - 12, z + 12))
		stem: Shape = union(capsule((0, 16, z), (0, 58, z + 8), 4.6), capsule((0, 58, z + 8), (0, 62, z + 30), 4.6), smooth=3.0)
		hold: Shape = cut(union(rod("z", 11.0, z + 26, z + 132, at=(0, 62), round_=4.5)), *[ring(16, 10.2, z + 38 + 9.4 * i, z + 41 + 9.4 * i, (0, 62)) for i in range(10)], smooth=0.6)
		return union(union(clamp, stem, smooth=2.5), hold, loc=(0, self.bore, 0), rot=(0, 0, -0.62))

	def flash_hider(self, inside: bool) -> Shape:
		b: float = self.bore
		m: float = self.muzzle
		f: float = self.mouth
		body: Shape = union(rod("z", 11.2, f, m + 14, at=(0, b), round_=1.4), rod("z", 12.6, m + 6, m + 16, at=(0, b), round_=0.8), smooth=1.0)
		slots: list[Shape] = [union(block((-2.0, 2.0), (3, 20), (f + 7, m - 5), 1.9), loc=(0, b, 0), rot=(0, 0, 2 * math.pi / 5 * i + 0.3)) for i in range(5)]
		return cut(body, *slots, union(funnel(8.2, 5.6, f - 0.1, m - 2, at=(0, b)), rod("z", 5.6, m - 3, m + 1, at=(0, b))), rod("z", 7.7, m, m + 18, at=(0, b)), smooth=0.3)

	def front_sight(self) -> Shape:
		b: float = self.bore
		s: float = self.sight
		z: float = -884.0
		clamp: Shape = cut(rod("z", 14.8, z - 13, z + 13, at=(0, b), round_=1.0), rod("z", 10.3, z - 15, z + 15, at=(0, b)))
		tower: Shape = prism([(z - 11, b + 10), (z + 11, b + 10), (z + 5, s - 12), (z - 5, s - 12)], (-5.5, 5.5), 0.9, 1.5)
		wings: Shape = mirror(prism([(z - 7, s - 20), (z + 7, s - 20), (z + 4, s + 5), (z - 4, s + 5)], (6.2, 8.6), 0.7, 2.5))
		floor: Shape = block((-8.6, 8.6), (s - 20, s - 15), (z - 7, z + 7), 1.0)
		return union(union(clamp, tower, smooth=2.5), wings, floor, rod("y", 1.1, s - 16, s, at=(0, z)))

	def gas(self, inside: bool) -> Shape:
		"""The block at the port and the cylinder below the barrel, back to the receiver."""
		b: float = self.bore
		p: float = self.port
		y: float = b - self.drop
		tube: Shape = rod("z", 12.6, p + 8, self.nose + 24, at=(0, y))
		collars: Shape = union(*[rod("z", 14.4, z, z + 9, at=(0, y), round_=0.8) for z in (p + 40, self.nose - 26)])
		body: Shape = union(cut(rod("z", 16.4, p - 15, p + 15, at=(0, b), round_=1.2), rod("z", 11.5, p, p + 16, at=(0, b)), rod("z", 10.3, p - 16, p + 1, at=(0, b))),
		                    cut(block((-10.5, 10.5), (y - 4, b - 6), (p - 15, p + 15), 2.0), rod("z", 11.5, p - 16, p + 16, at=(0, b))), rod("z", 15.2, p - 17, p + 24, at=(0, y), round_=1.2), smooth=2.0)
		# the ring that sets how much gas comes in
		setter: Shape = cut(rod("z", 12.4, p - 31, p - 16, at=(0, y), round_=1.0), *[make("box", size=[3.2, 3.2, 20], loc=(12.8 * math.cos(math.pi / 6 * i), y + 12.8 * math.sin(math.pi / 6 * i), p - 24), rot=(0, 0, math.pi / 6 * i)) for i in range(12)])
		plug: Shape = rod("z", 6.2, p - 37, p - 28, at=(0, y), round_=1.0)
		solid: Shape = union(union(body, tube, smooth=0.8), collars, setter, plug)
		if not inside:
			return solid
		return cut(solid, rod("z", 9.8, p + 2, self.nose + 30, at=(0, y)), rod("y", 1.6, y, b, at=(0, p)), rod("z", 4.0, p - 20, p + 4, at=(0, y)))

	# --- what moves ---

	def carrier(self, inside: bool) -> Shape:
		"""Piston, rod and the post that carries the bolt; all about the breech face on the axis of the bore."""
		b: float = self.bore
		y: float = b - self.drop
		e: float = self.breech
		head: Shape = union(rod("z", 9.5, self.port + 8, self.port + 34, at=(0, y), round_=0.8), rod("z", 7.0, self.port + 30, e - 20, at=(0, y)))
		head = cut(head, *[ring(14, 8.7, self.port + 14 + 5 * i, self.port + 16.4 + 5 * i, (0, y)) for i in range(3)])
		slab: Shape = block((-10.5, 10.5), (y - 9.0, y + 8.5), (e - 34, e + 118), 1.4)
		post: Shape = prism([(e + 40, y), (e + 46, b - 5), (e + 76, b - 5), (e + 92, y)], (-7.5, 7.5), 0.8, 2.0)
		notch: Shape = prism([(e + 40, y - 14), (e + 40, y - 5.5), (e + 52, y - 5.5), (e + 60, y - 14)], (-WIDE, WIDE))
		solid: Shape = cut(union(union(head, slab, smooth=2.0), post, smooth=1.0), notch)
		return cut(solid, rod("z", 7.4, e + 74, e + 130, at=(0, y))) if inside else solid

	def bolt(self, inside: bool) -> Shape:
		"""About the breech face on the axis of the bore."""
		b: float = self.bore
		e: float = self.breech
		body: Shape = union(rod("z", 11.0, e + 0.8, e + 98, at=(0, b), round_=0.6), block((-13.5, 13.5), (b - 6.0, b + 4.0), (e + 22, e + 98), 1.0), smooth=1.0)
		roller: Shape = union(block((-5.5, 5.5), (b + 6, b + 13.0), (e + 60, e + 92), 0.8), rod("y", 4.2, b + 10, b + 17.0, at=(0, e + 80), round_=0.6), smooth=0.8)
		claw: Shape = block((5.5, 12.6), (b + 1.0, b + 6.6), (e + 0.6, e + 34), 0.7)
		feeder: Shape = block((-3.0, 3.0), (b + 7, b + 15.5), (e + 0.8, e + 40), 0.7)
		solid: Shape = union(body, roller, claw, feeder)
		solid = cut(solid, rod("z", 6.2, e, e + 1.8, at=(0, b)), rod("z", 1.1, e - 1, e + 8, at=(0, b)), block((-8.3, 8.3), (0, b + 2), (e + 38, e + 82), 0.5))
		return cut(solid, rod("z", 3.0, e + 6, e + 60, at=(0, b))) if inside else solid

	def pin(self) -> Shape:
		b: float = self.bore
		e: float = self.breech
		return union(rod("z", 1.0, e + 1.6, e + 9, at=(0, b), round_=0.3), rod("z", 2.4, e + 8, e + 50, at=(0, b), round_=0.4))

	lever_at: Point = (57.0, -212.0)

	def lever(self) -> Shape:
		"""The lever that swings down behind a shoulder when it locks; about its pin."""
		y, z = self.lever_at
		return union(prism([(z - 8, y - 6), (z - 8, y + 5), (z + 8, y + 6), (z + 66, y - 7), (z + 66, y - 17), (z + 50, y - 17)], (-6.0, 6.0), 0.8, 2.0), rod("x", 4.0, -9, 9, at=(y, z), round_=0.4))

	# --- butt ---

	def stock(self, inside: bool) -> Shape:
		k: float = self.butt
		r: float = self.rear
		outline: list[Point] = [(r + 0.3, 79), (r + 0.3, 13), (k - 3, -52), (k + 4, -46), (k - 1, 40), (k - 6, 79)]
		side: Shape = prism(outline, (-20.0, 20.0), 0.0, 6.0)
		section: Shape = union(rod("z", 20.0, r - 10, k + 20, at=(0, 60)), front([(-20.0, 62), (20.0, 62), (17.0, -60), (-17.0, -60)], (r - 10, k + 20)))
		solid: Shape = both(side, section, plane(0, 0, -1, -r - 0.3), smooth=5.0)
		collar: Shape = block((-21.5, 21.5), (13, 81.5), (r + 0.3, r + 12), 3.0)
		solid = cut(union(solid, collar, smooth=2.0), mirror(prism([(r + 60, 24), (k - 40, -26), (k - 36, 44), (r + 60, 44)], (18.0, WIDE), 0.0, 9.0)), smooth=1.2)
		if inside:
			solid = cut(solid, rod("z", 12.5, r - 4, r + 74, at=(0, self.bore - self.drop + 12)), prism([(r + 90, 50), (r + 90, 8), (k - 22, -34), (k - 16, 50)], (-12, 12), 0.0, 5.0))
		return solid

	def plate(self) -> Shape:
		k: float = self.butt
		plate: Shape = both(prism([(k - 9, 80.5), (k - 2, 80.5), (k + 5, 40), (k + 10, -47), (k + 2, -55), (k - 3, -52), (k - 2, 40)], (-20.5, 20.5), 1.0, 2.0),
		                    front([(-20.5, 58), (-13, 80.5), (13, 80.5), (20.5, 58), (17.5, -55), (-17.5, -55)], (k - 20, k + 20), 0.0, 6.0), smooth=0.8)
		strap: Shape = union(prism([(k - 56, 70), (k - 56, 81.0), (k - 4, 81.6), (k - 3, 70)], (-14.5, 14.5), 1.0, 2.0))
		return union(plate, strap)

	# --- bipod: made as it hangs down, about its pivot ---

	def bipod_head(self) -> Shape:
		x, y, z = self.pivot
		yoke: Shape = cut(rod("z", 19.0, z - 8, z + 8, at=(0, self.bore - self.drop), round_=1.5), rod("z", 12.7, z - 12, z + 12, at=(0, self.bore - self.drop)))
		ears: Shape = mirror(union(block((12, 23), (y - 16, y + 2), (z - 7, z + 7), 2.0)))
		bolt: Shape = rod("x", 4.2, -27, 27, at=(y - 8, z), round_=1.0)
		return union(union(yoke, ears, smooth=3.0), bolt)

	reach: float = 316.0            # of a leg

	def spread(self) -> float:
		"""How far a leg stands out, so that its foot is on the ground."""
		return math.acos((self.pivot[1] - 8.0 - self.ground - 1.6) / (self.reach - 6.0))

	def leg(self, side: float) -> Shape:
		"""A leg of two tubes with its foot, from the origin down."""
		n: float = self.reach
		upper: Shape = union(rod("y", 6.4, -170, 0, round_=0.8), rod("y", 7.8, -182, -160, round_=1.0), block((-4.0, 4.0), (-16, 7), (-6.4, 6.4), 2.0), smooth=1.0)
		lower: Shape = rod("y", 4.9, -n + 12, -160)
		foot: Shape = union(union(block((-17, 17), (-1.6, 1.6), (-21, 21), 1.5), prism([(-20, 0), (-20, -7), (-15, 0)], (-10, 10), 0.4)), loc=(0, -n + 6, 0), rot=(0, 0, -side * self.spread()))
		knuckle: Shape = make("sphere", radius=8.0, loc=(0, -n + 13, 0))
		return union(union(upper, lower, smooth=1.0), foot, knuckle)

	# --- the belt box: it stands on the ground beside the gun ---

	can: Vector = (-188.0, -268.0, -244.0)      # the middle of its floor

	def can_shape(self) -> Shape:
		x, y, z = self.can
		wide, deep, tall = 118.0, 50.0, 168.0
		outer: Shape = block((x - wide, x + wide), (y, y + tall), (z - deep, z + deep), 6.0)
		bead: Shape = cut(block((x - wide - 2, x + wide + 2), (y + tall - 12, y + tall - 5), (z - deep - 2, z + deep + 2), 2.0), block((x - wide + 2, x + wide - 2), (y, y + tall + 9), (z - deep + 2, z + deep - 2), 3.0))
		panel: list[Shape] = [block((x - wide + 18, x + wide - 18), (y + 24, y + tall - 34), (z + s * (deep + 6) - 7.0, z + s * (deep + 6) + 7.0), 3.0) for s in (-1, 1)]
		solid: Shape = union(cut(outer, *panel, smooth=1.5), bead, smooth=1.0)
		hollow: Shape = block((x - wide + 2.5, x + wide - 2.5), (y + 2.5, y + tall + 40), (z - deep + 2.5, z + deep - 2.5), 4.0)
		latch: Shape = union(block((x + wide - 1, x + wide + 4), (y + 96, y + tall - 14), (z - 12, z + 12), 1.2), rod("z", 3.0, z - 15, z + 15, at=(x + wide + 4, y + 98), round_=0.8))
		return union(cut(solid, hollow), latch)

	def lid(self) -> Shape:
		"""Open, hanging on the far end."""
		x, y, z = self.can
		sheet: Shape = cut(block((-4, 10), (-236, 0), (-53, 53), 3.0), block((-9, 7.4), (-233.5, -2.5), (-50.5, 50.5), 2.0))
		grip: Shape = cut(block((9, 24), (-160, -76), (-9, 9), 4.0), block((0, 19), (-153, -83), (-20, 20), 3.0))
		return union(union(sheet, grip), loc=(x - 127.0, y + 160.0, z), rot=(0, 0, -0.86))

	# --- a tripod of its height, for films ---

	def tripod_head(self) -> Shape:
		"""In the frame of the gun: the cradle under the receiver, the post and the hub of the legs."""
		z: float = -330.0
		cradle: Shape = union(cut(block((-33, 33), (-8, 26), (z - 30, z + 30), 3.0), block((-25.4, 25.4), (8.7, 40), (z - 50, z + 50))),
		                      mirror(rod("x", 6.0, 25, 40, at=(17, z), round_=1.5)))
		ball: Shape = union(block((-14, 14), (-58, 0), (z - 16, z + 16), 4.0), rod("x", 12.0, -22, 22, at=(-40, z), round_=2.0), smooth=3.0)
		post: Shape = union(rod("y", 17.0, -470, -56, at=(0, z), round_=1.0), rod("y", 23.0, -92, -58, at=(0, z), round_=3.0), rod("y", 27.0, -330, -262, at=(0, z), round_=4.0), smooth=2.0)
		lugs: list[Shape] = [union(block((-9, 9), (-326, -272), (18, 46), 3.0), loc=(0, 0, z), rot=(0, a, 0)) for a in self.legs]
		stay: list[Shape] = [union(capsule((0, -462, 14), (0, -560, 208), 3.6), loc=(0, 0, z), rot=(0, a, 0)) for a in self.legs]
		# the rear of the gun rests on a rod from the post
		brace: Shape = union(capsule((-17, -190, z + 10), (-17, 2.0, -152), 6.0), block((-18, 18), (-8, 3.6), (-164, -138), 2.0), smooth=2.0)
		return union(union(cradle, ball, post, smooth=2.0), union(*lugs), *stay, brace)

	legs: tuple[float, float, float] = (math.pi, math.pi / 3, -math.pi / 3)

	def tripod_legs(self) -> Shape:
		z: float = -330.0
		foot: float = -self.stand
		legs: list[Shape] = []
		for a in self.legs:
			tube: Shape = union(capsule((0, -296, 36), (0, -700, 300), 13.0), capsule((0, -680, 287), (0, foot + 16, 517), 9.5), capsule((0, -668, 279), (0, -712, 308), 16.0), smooth=1.5)
			shoe: Shape = union(rod("y", 30.0, foot, foot + 5, at=(0, 522), round_=2.0), make("sphere", radius=14.0, loc=(0, foot + 15, 518)), smooth=3.0)
			legs.append(union(tube, shoe, loc=(0, 0, z), rot=(0, a, 0)))
		return union(*legs)

	def shelf(self) -> Shape:
		"""Holds the belt box beside the post."""
		x, y, z = self.can
		plate: Shape = cut(block((x - 124, x + 124), (y - 5, y + 14), (z - 56, z + 56), 2.0), block((x - 121, x + 121), (y - 1.0, y + 30), (z - 53, z + 53), 1.0))
		arms: Shape = union(capsule((x - 60, y - 6, z), (-10, y - 6, -330), 6.5), capsule((x + 90, y - 6, z), (-10, y - 6, -330), 6.5), capsule((x - 20, y - 8, z - 20), (-14, y - 130, -330), 6.0))
		return union(plate, arms)

	# --- all together ---

	def write(self) -> None:
		m: Any = self.model
		b: float = self.bore
		breech: Vector = (0.0, b, self.breech)
		trigger: Vector = (0.0, *self.trigger)
		hinge: Vector = (0.0, *self.hinge)
		lever: Vector = (0.0, *self.lever_at)
		sheet: str = "parkerized"
		steel: str = "phosphate-black"
		plastic: str = "polymer-black"

		m.part("Receiver", "", "receiver", "The receiver, a box of steel.", self.receiver, sheet, 0.6, simplify=0.03, shading=3.0)
		m.part("FeedTray", "Receiver", "feed-tray", "The tray that the belt is pulled over.", self.tray_shape(), steel, 0.45, how="half")
		m.part("RearSight", "Receiver", "rear-sight", "Rear sight, a leaf with an aperture.", self.rear_sight(), steel, 0.4, how="half")
		m.part("TriggerGuard", "Receiver", "trigger-guard", "Trigger guard.", self.guard(), steel, 0.45)
		m.part("Controls", "Receiver", "controls", "Ends of pins, and the safety.", self.controls(), steel, 0.4, how="half")
		m.part("Grip", "Receiver", "grip", "Pistol grip.", self.grip, plastic, 0.5, simplify=0.04, shading=7.0)
		m.empty("GripRight", "Grip", (0.0, *self.on_grip(-46.0, 0.0)), (-self.lean, 0.0, 0.0))
		m.empty("GripLeft", "Receiver", (0.0, 6.0, -345.0), long.UNDER_HAND)
		# cases fall down and a little to the right, links go out on the right
		m.empty("Port", "Receiver", (0.0, 0.0, -226.0), (0.0, 0.0, -2.05))
		m.empty("LinkPort", "Receiver", (self.half + 18.0, self.tray + 8.0, -224.0))
		# the line that the belt lies on: tray, lip, and down into the box
		x, y, z = self.slot
		c: Vector = self.can
		line: list[Vector] = [(x, y, z), (-22.0, y, z), (-46.0, y - 3.0, z), (-68.0, y - 24.0, z), (-80.0, y - 70.0, z), (-86.0, -40.0, z), (-96.0, -110.0, z), (-122.0, c[1] + 98.0, z), (-170.0, c[1] + 88.0, z), (-286.0, c[1] + 90.0, z)]
		for i, at in enumerate(line):
			m.empty(f"Belt{i}", "", at)

		m.part("TopCover", "", "top-cover", "The cover over the feed tray, shut.", self.cover, sheet, 0.5, hinge, simplify=0.03, shading=3.0)
		m.part("FeedLever", "TopCover", "feed-lever", "Lever and pawls in the cover.", self.feed_lever(), "bare-steel", 0.45, hinge, "inside")
		m.part("ChargingHandle", "", "charging-handle", "The charging handle, forward.", self.handle(), steel, 0.45, breech, how="gone")
		m.empty("GripSlide", "ChargingHandle", (self.half + 28.0, b, -196.0), long.BEHIND_HAND)

		m.part("Barrel", "", "barrel", "The barrel, 630 mm.", self.barrel, steel, 0.5, breech, window=self.breech - 90.0, simplify=0.02, shading=4.0)
		m.part("CarryingHandle", "Barrel", "carrying-handle", "Handle to carry it and to change the barrel by.", self.carry_handle(), plastic, 0.5, how="keep")
		m.part("FlashHider", "Barrel", "flash-hider", "Flash hider with five slots.", self.flash_hider, steel, 0.4)
		m.part("FrontSight", "Barrel", "front-sight", "Front sight, a post between wings.", self.front_sight(), steel, 0.4, how="half")
		m.part("GasTube", "", "gas-tube", "Block, regulator and cylinder of the gas.", self.gas, steel, 0.5, simplify=0.02, shading=4.0)

		m.part("BoltCarrier", "", "bolt-carrier", "Piston, rod and the post under the bolt.", self.carrier, "bare-steel", 0.45, breech)
		m.part("Bolt", "BoltCarrier", "bolt", "The bolt.", self.bolt, "bare-steel", 0.4, breech)
		m.part("FiringPin", "BoltCarrier", "firing-pin", "The firing pin.", self.pin(), "stainless", 0.3, breech, "inside")
		m.part("LockingLever", "BoltCarrier", "locking-lever", "The lever that locks the bolt.", self.lever(), steel, 0.4, lever, "inside")
		m.part("Trigger", "", "trigger", "The trigger.", self.trigger_shape(), steel, 0.35, trigger, "keep")
		m.empty("TriggerPoint", "Trigger", (0.0, -4.5, self.trigger[1] - 5.6))
		m.part("Sear", "", "sear", "What holds the bolt back.", self.sear(), "bare-steel", 0.4, (0.0, 13.0, -98.0), "inside")

		m.part("Butt", "", "butt", "The butt.", self.stock, plastic, 0.6, simplify=0.03, shading=3.0)
		m.part("ButtPlate", "Butt", "butt-plate", "Its plate, with a strap over the shoulder.", self.plate(), steel, 0.5)
		start: float = self.breech + 118.0
		length: float = self.rear - 10.0 - start
		m.shape("recoil-spring", "Three turns of the recoil spring; there are several of these in a row.", coil(6.6, 1.0, length / self.coils / 3, 3, 0.0, (0, 0), 16), "inside", 0.45, (0.0, 0.0, 0.0), simplify=0.1, shading=40.0)
		for i in range(self.coils):
			m.again(f"Coil{i + 1}", "", "recoil-spring", "bare-steel", (0.0, b - self.drop, start + length * i / self.coils), "inside")

		m.part("Bipod", "", "bipod-head", "What the legs hang on.", self.bipod_head(), steel, 0.45, how="keep")
		for name, side in (("left", -1.0), ("right", 1.0)):
			m.shape(f"bipod-leg-{name}", "A leg of the bipod, hanging down.", self.leg(side), "keep", 0.5, (0.0, 0.0, 0.0))
		m.part("BeltBox", "", "belt-box", "A box for a belt, open.", self.can_shape(), "ammo-olive", 0.9, how="keep", simplify=0.04, shading=5.0)
		m.part("BeltBoxLid", "BeltBox", "belt-box-lid", "Its lid.", self.lid(), "ammo-olive", 0.8, how="keep", simplify=0.04, shading=5.0)
		m.empty("Chamber", "", breech)
		m.empty("Muzzle", "", (0.0, b, self.mouth), component="{type: air-gun3d, props: {range: 1800, max-casings: 220}}")

		m.gun.mesh("tripod-head", "Cradle, post and hub of the tripod.", self.tripod_head(), 0.9, simplify=0.04, shading=5.0)
		m.gun.mesh("tripod-legs", "The legs of the tripod.", self.tripod_legs(), 1.2, simplify=0.04, shading=5.0)
		m.gun.mesh("tripod-shelf", "The shelf for the belt box.", self.shelf(), 0.9, simplify=0.04, shading=5.0)

		words: str = "It looks along -Z; the origin is where the web of the hand holds it"
		m.gun.prefab("machine-gun-762", f"A belt-fed general purpose machine gun in 7.62 mm on its bipod, with its belt box beside it.\n{words},\nand its feet and the box stand {-self.ground:.0f} mm below that. Its butt has to rest on something.",
		             self.legged(m.tree("MachineGun762", False), False))
		m.gun.prefab("machine-gun-762-cutaway", "The same with its right half cut away, as in teaching.", self.legged(m.tree("MachineGun762Cutaway", True), False))
		m.gun.prefab("machine-gun-762-tripod", f"The same on a tripod as high as somebody who stands. The origin is on the ground, the gun is the child\nMachineGun762 {self.stand:.0f} mm above it.", self.on_tripod())

	def legged(self, root: Any, folded: bool) -> Any:
		"""With the legs of the bipod, down or along the gas tube."""
		x, y, z = self.pivot
		for name, side in (("Left", -1.0), ("Right", 1.0)):
			turn: Vector = (-QUARTER, 0.0, 0.0) if folded else (0.0, 0.0, side * self.spread())
			root.add(Node("Bipod" + name, (side * 23.0, y - 8.0, z), self.model.meshes["bipod-leg-" + name.lower()], "phosphate-black.rmat", euler=turn))
		return root

	def on_tripod(self) -> Any:
		gun: Any = self.legged(self.model.tree("MachineGun762", False), True)

		def lift(node: Any) -> None:
			node.at = (node.at[0], node.at[1] + self.stand, node.at[2])
			for child in node.children:
				lift(child)

		lift(gun)
		root: Any = Node("MachineGun762Tripod")
		for name, mesh in (("TripodHead", "tripod-head"), ("TripodLegs", "tripod-legs"), ("TripodShelf", "tripod-shelf")):
			root.add(Node(name, (0.0, self.stand, 0.0), f"firearms/machine-gun-762/{mesh}.mesh.yaml", "parkerized.rmat"))
		return root.add(gun)


def write_all(writer: Any) -> None:
	write_common(writer)
	MachineGun762(base.Gun(writer, "machine-gun-762", 0x7620)).write()


if __name__ == "__main__":
	sys.exit(long.run("the belt-fed machine gun", "make-machine-gun-762.py", write_all))
