#!/usr/bin/env python3
# make-shotgun-12.py - writes the shape, mesh and prefab files of the pump action shotgun
#
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# The engine reads the YAML files only and never needs this script; whoever
# changes the form of the shotgun changes it here and runs
#
#     ./make-shotgun-12.py            (writes shotgun-12/ and its prefabs)
#     ./make-shotgun-12.py --check    (exit 1 when a file is not what it would write)
#
# A picture of a gun for films and games: outside, and what a cutaway shows.
# It has no names or marks on it.
#
# The frame, the units and the helpers are those of make-firearms.py; what
# long guns share, and the walnut of the stock, comes from make-rifle-308.py.

import importlib.util
import math
import os
import sys

from types import ModuleType
from typing import Any


def load(name: str) -> ModuleType:
	"""A generator beside this one, as a module."""
	path: str = os.path.join(os.path.dirname(os.path.abspath(__file__)), name + ".py")
	spec: Any = importlib.util.spec_from_file_location(name.replace("-", "_"), path)
	module: ModuleType = importlib.util.module_from_spec(spec)
	sys.dont_write_bytecode = True
	spec.loader.exec_module(module)
	return module


long: ModuleType = load("make-rifle-308")

Shape = dict[str, Any]
Point = tuple[float, float]
Vector = tuple[float, float, float]

QUARTER, WIDE, ALONG = long.QUARTER, long.WIDE, long.ALONG
union, both, cut, grow, mirror = long.union, long.both, long.cut, long.grow, long.mirror
block, rod, funnel, capsule, horn, plane, prism = long.block, long.rod, long.funnel, long.capsule, long.horn, long.plane, long.prism
make, coil, grooves = long.make, long.coil, long.grooves
under, over, beside, before, behind = long.under, long.over, long.beside, long.before, long.behind
along, left_half, screw = long.along, long.left_half, long.screw
Node = long.LongNode


class Shotgun12(long.Stocked):
	"""Its measures, in millimetres, and its parts."""

	bore: float = 32.0              # height of the bore above the web of the hand
	muzzle: float = -697.0
	breech: float = -227.0
	front: float = -258.0           # of the receiver
	rear: float = -37.0
	half: float = 16.5              # half the width of the receiver
	low: float = -14.0              # and its lower edge
	tube: float = 3.0               # height of the axis of the magazine
	wide: float = 12.75             # radius of the magazine
	cap: Point = (-683.0, -657.0)   # of the magazine
	wood: Point = (-530.0, -355.0)  # of the fore-end, in front
	butt: float = 261.0             # end of the wood
	end: float = 283.0              # and of the pad
	heel: Point = (-15.0, -135.0)
	pivot: Vector = (0.0, -11.0, -67.0)     # of the trigger
	joint: Vector = (0.0, -7.0, -76.0)      # of the carrier
	hammer: Vector = (0.0, -4.0, -118.0)
	slope: tuple[float, float, float, float] = (-66.0, 49.0, -37.0, 25.2)       # of the end of the receiver
	long: float = 78.0              # of the bolt

	# stock

	def stock_form(self, end: float) -> Shape:
		"""The outer form; @end is where it ends."""
		slab: Shape = block((-40, 40), (-180, 60), (-60, 330))
		side: Shape = both(slab, union(over(-60, -14.3, 0, -14.3), over(75, -57, 262, -131), smooth=12))
		knob: Shape = prism([(-60, -4), (-40, -15), (16, -78), (30, -78), (56, -30), (30, 5)], (-40, 40), 0, 0)
		side = union(side, knob, smooth=20)
		top: Shape = union(under(-75, 51.5, 5, -6.0), both(under(20, -12, 56, 8.5), under(44, 6.5, 262, -13.5), smooth=12), smooth=16)
		walls: list[Shape] = []
		for s in (1.0, -1.0):
			walls.append(union(beside(-37, 16.9, 40, 16.9, s), beside(50, 16.6, 262, 20.6, s), smooth=5))
			walls.append(union(plane(s, 0.30, 0, 12.6), before(44), smooth=14))
		form: Shape = both(side, *walls, top, smooth=22)
		cap: Shape = union(over(6, -57.0, 40, -55.5), behind(64), smooth=4)
		return both(both(form, cap, smooth=5), before(end), smooth=1.6)

	# checkered fields as (z, y)
	fields: list[list[Point]] = [[(-25, -1), (-18, -17), (7, -42.5), (25, -41.5), (33, -30), (-13, 5)]]

	def field(self, more: float = 0.0) -> Shape:
		return mirror(*[grow(more, prism(points, (9.0, WIDE), 0.0, 3.0)) for points in self.fields])

	def stock(self, inside: bool) -> Shape:
		form: Shape = cut(both(self.stock_form(self.butt), behind(self.rear + 0.15), smooth=0.6), self.field(), smooth=0.5)
		if not inside:
			return form
		# the long bolt through the stock
		return cut(form, rod("z", 10.0, 95, 280, at=(0, -38)), union(rod("z", 4.0, -60, 110), loc=(0, -21.2, 0), rot=(0.174, 0, 0)))

	def stock_field(self) -> Shape:
		return both(grow(-0.12, self.stock_form(self.butt)), self.field(-0.02))

	def stock_bolt(self) -> Shape:
		return union(rod("z", 3.2, -50, 100, round_=0.4), rod("z", 7.2, 98, 106, round_=0.6), loc=(0, -21.2, 0), rot=(0.174, 0, 0))

	# barrel and magazine

	def barrel(self, inside: bool) -> Shape:
		b: float = self.bore
		m: float = self.muzzle
		e: float = self.breech
		form: Shape = union(rod("z", 13.1, -292, e, at=(0, b), round_=0.5), both(funnel(10.9, 13.2, -420, -286, at=(0, b)), before(-291)), rod("z", 10.9, m, -400, at=(0, b), round_=0.6))
		# the ring that holds it to the magazine, just behind the cap
		hold: Shape = both(union(rod("z", 14.6, -655.6, -641, at=(0, self.tube)), block((-7.0, 7.0), (self.tube, b), (-655.6, -641)), rod("z", 12.4, -655.6, -641, at=(0, b)), smooth=5.0),
		                   behind(-655.6), before(-641), smooth=0.8)
		hold = cut(hold, rod("z", self.wide + 0.1, -700, -600, at=(0, self.tube)))
		solid: Shape = union(form, hold, smooth=0.6)
		last: float = e + 1 if inside else m + 90
		return cut(solid, rod("z", 9.25, m - 1, last, at=(0, b)), funnel(9.9, 9.2, m - 0.3, m + 0.5, at=(0, b)),
		           rod("z", 10.3, e - 70, e + 1, at=(0, b)), funnel(9.25, 10.3, e - 82, e - 69.9, at=(0, b)), rod("z", 11.35, e - 1.9, e + 1, at=(0, b)))

	def bead(self) -> Shape:
		b: float = self.bore
		z: float = self.muzzle + 9.0
		foot: Shape = both(block((-2.2, 2.2), (b + 9, b + 15.6), (z - 5, z + 9), 0.6), under(z - 5, b + 15.6, z + 9, b + 12.0), smooth=0.6)
		return union(foot, rod("y", 1.0, b + 12, b + 17, at=(0, z)))

	def pearl(self) -> Shape:
		return make("sphere", radius=1.8, loc=(0, self.bore + 18.0, self.muzzle + 9.0))

	def magazine_tube(self, inside: bool) -> Shape:
		solid: Shape = rod("z", self.wide, -664, -247, at=(0, self.tube), round_=0.4)
		return cut(solid, rod("z", 11.2, -662 if inside else -262, -240, at=(0, self.tube)))

	def magazine_cap(self, inside: bool) -> Shape:
		first, last = self.cap
		y: float = self.tube
		form: Shape = both(rod("z", 14.4, first, last, at=(0, y)), make("sphere", radius=30, loc=(0, y, first + 28.5)), smooth=1.6)
		teeth: list[Shape] = [rod("z", 0.9, first + 7.0, last - 3.5, at=(14.7 * math.cos(2 * math.pi * i / 36), y + 14.7 * math.sin(2 * math.pi * i / 36))) for i in range(36)]
		groove: Shape = cut(rod("z", 20, last - 2.7, last - 1.7, at=(0, y)), rod("z", 13.7, last - 4, last, at=(0, y)))
		solid: Shape = cut(form, *teeth, groove)
		if inside:
			solid = cut(solid, rod("z", self.wide + 0.05, first + 18, last + 1, at=(0, y)))
		# where a sling goes
		eye: Shape = cut(union(rod("x", 4.2, -2.2, 2.2, at=(y - 20.5, first + 13), round_=0.8), block((-2.2, 2.2), (y - 20, y - 13), (first + 10, first + 16), 0.6), smooth=1.0),
		                 rod("x", 1.9, -9, 9, at=(y - 20.5, first + 13)))
		return union(solid, eye)

	def follower(self) -> Shape:
		"""The follower: a cup that the spring stands in."""
		y: float = self.tube
		return cut(rod("z", 10.9, -274, -249, at=(0, y), round_=1.0), rod("z", 9.8, -276, -251, at=(0, y)))

	# receiver

	def receiver_form(self) -> Shape:
		b: float = self.bore
		w: float = self.half
		around: Shape = union(rod("z", w, self.front - 5, self.rear + 5, at=(0, b + 0.5)), block((-w, w), (self.low - 5, b + 0.5), (self.front - 5, self.rear + 5)))
		back: Shape = both(under(-300, 49.0, 0, 49.0), under(*self.slope), smooth=9)
		return both(around, behind(self.front), before(self.rear), plane(0, -1, 0, -self.low), back, smooth=1.8)

	def receiver(self, inside: bool) -> Shape:
		b: float = self.bore
		t: float = self.tube
		solid: Shape = self.receiver_form()
		roof: Shape = grow(-3.4, under(*self.slope))
		hollow: Shape = both(union(rod("z", 13.35, self.front + 6, self.rear - 5, at=(0, b)), block((-13.35, 13.35), (-12, b), (self.front + 6, self.rear - 5))), roof, smooth=1.0)
		holes: list[Shape] = [
			hollow,
			rod("z", 13.15, self.front - 1, self.front + 10, at=(0, b)),
			rod("z", self.wide + 0.1, self.front - 1, self.front + 10, at=(0, t)),
			# ways of the action bars
			block((-15.35, 15.35), (t - 5.0, t + 5.0), (self.front - 1, self.rear - 14)),
			# loading gate, and behind it the bed of the trigger plate
			block((-11.4, 11.4), (-30, 0), (-231, -140), 3.0),
			block((-9.7, 9.7), (-30, 0), (-150, self.rear - 6)),
		]
		solid = cut(solid, *holes)
		# the edge of the gate is broken wide, for a thumb goes in there
		solid = cut(solid, both(block((-13.2, 13.2), (-30, -10), (-233, -139), 3.0), plane(0, 1, 0, self.low + 1.2)), smooth=0.6)
		port: Shape = block((6.0, WIDE), (b - 8.5, b + 10.5), (self.breech + 0.6, -151.0), 3.0)
		return cut(solid, port, smooth=0.9)

	def pins(self) -> Shape:
		w: float = self.half
		ends: list[Shape] = [mirror(rod("x", r, w - 2.5, w + 0.2, at=at, round_=0.3)) for r, at in ((2.7, (-3.5, -128.0)), (2.7, (-4.5, -57.0)))]
		dents: list[Shape] = [mirror(make("sphere", radius=2.2, loc=(w + 1.6, *at))) for at in ((-3.5, -128.0), (-4.5, -57.0))]
		return cut(union(*ends), *dents)

	# what moves with the hand

	def fore_form(self) -> Shape:
		"""The outer form of the fore-end without its ribs."""
		first, last = self.wood
		t: float = self.tube
		ring: Shape = union(rod("z", 20.8, first, last, at=(0, t - 0.5)), block((-20.8, 20.8), (t - 0.5, 19.5), (first, last)))
		return both(ring, behind(first), before(last), plane(0, 1, 0, 19.5), smooth=3.5)

	def fore_end(self) -> Shape:
		first, last = self.wood
		form: Shape = self.fore_form()
		count: int = 15
		step: float = (last - first - 26.0) / count
		ribs: list[Shape] = [block((-WIDE, WIDE), (-40, 40), (first + 13 + step * (i + 0.5) - 2.6, first + 13 + step * (i + 0.5) + 2.6)) for i in range(count)]
		# the ribs end below the upper edge
		skin: Shape = both(cut(union(*ribs), grow(-2.1, form)), plane(0, 1, 0, 14.0))
		return cut(cut(form, skin, smooth=1.2), rod("z", 15.0, first - 1, last + 1, at=(0, self.tube)), rod("z", 14.3, first - 1, last + 1, at=(0, self.bore)), smooth=0.5)

	def bars(self) -> Shape:
		"""The sleeve in the fore-end with the two bars that reach into the receiver."""
		first, last = self.wood
		t: float = self.tube
		sleeve: Shape = union(rod("z", 14.9, first - 1.5, last + 1.5, at=(0, t)), rod("z", 16.6, first - 5.5, first - 0.2, at=(0, t), round_=0.6), rod("z", 15.7, last + 0.2, last + 4.0, at=(0, t), round_=0.4))
		sleeve = cut(sleeve, rod("z", self.wide + 0.2, first - 10, last + 10, at=(0, t)), block((-WIDE, WIDE), (t + 11.0, 60), (first - 10, last + 10)),
		             # slots for the wrench
		             block((-WIDE, WIDE), (t - 1.2, t + 1.2), (first - 8, first - 4.0)))
		bar: Shape = union(block((12.95, 15.15), (t - 4.6, t + 4.6), (last - 4, -168), 0.4), block((11.0, 13.2), (t - 4.6, 21.0), (-196, -168), 0.4))
		return union(sleeve, mirror(bar))

	def bolt(self) -> Shape:
		b: float = self.bore
		e: float = self.breech
		form: Shape = both(rod("z", 12.7, e, e + self.long, at=(0, b), round_=0.7), plane(0, -1, 0, -b + 8.6),
		                   # its end fits below the slope of the receiver when it is back
		                   union(under(e + self.long - 13.6, b + 12.9, e + self.long, b + 1.9), before(e + 40)), smooth=0.5)
		slide: Shape = block((-12.2, 12.2), (19.0, b - 8.3), (e + 26, e + 62), 0.6)
		claw: Shape = block((9.6, 13.0), (b - 3.0, b + 3.0), (e - 1.2, e + 34), 0.6)
		solid: Shape = union(cut(form, block((9.3, 20), (b - 3.6, b + 3.6), (e - 3, e + 36), 0.4)), claw, slide)
		return cut(solid, rod("z", 1.4, e - 2, e + 6, at=(0, b)), block((-5, 5), (b + 10.6, 60), (e + 12, e + 34), 0.6),
		           # a flat along the side that is seen in the port
		           block((12.2, 20), (b - 12, b + 12), (e + 44, e + 100)))

	def bolt_inside(self) -> Shape:
		b: float = self.bore
		e: float = self.breech
		return cut(self.bolt(), rod("z", 4.2, e + 14, e + 68, at=(0, b)), rod("z", 1.9, e + 66, e + 95, at=(0, b)))

	def firing_pin(self) -> Shape:
		b: float = self.bore
		e: float = self.breech
		return union(rod("z", 1.1, e + 0.6, e + 18, at=(0, b), round_=0.3), rod("z", 2.4, e + 16, e + 67.6, at=(0, b), round_=0.4), rod("z", 1.6, e + 64, e + self.long + 0.6, at=(0, b), round_=0.4),
		             coil(3.2, 0.55, 3.0, 9, e + 17, (0, b), 12))

	def carrier(self) -> Shape:
		"""The lifter: a trough for the shell in front, an arm on each side."""
		trough: Shape = block((-10.4, 10.4), (-13.6, -7.0), (-226, -146), 1.6)
		trough = cut(trough, rod("z", 13.5, -240, -100, at=(0, 3.8)), prism([(-230, -16), (-230, -9), (-206, -16)], (-4.5, 4.5), 0))
		arms: Shape = mirror(union(prism([(-160, -13.0), (-160, -8.5), (-78, -2.5), (-72, -7), (-78, -11)], (8.0, 10.2), 0.4, 1.0), rod("x", 4.8, 8.0, 10.2, at=(self.joint[1], self.joint[2]), round_=0.3), smooth=0.6))
		return union(trough, arms)

	# trigger

	def guard(self) -> Shape:
		plate: Shape = block((-9.4, 9.4), (-15.8, -8.6), (-139, self.rear - 7), 1.2)
		plate = cut(plate, block((-6.0, 6.0), (-13.0, 0), (-134, -46), 0.6))
		bow: Shape = cut(prism([(-124, -11), (-117, -33), (-103, -47), (-58, -47), (-46, -36), (-42, -11)], (-6.8, 6.8), 1.6, 9.0),
		                 prism([(-115.5, -16), (-111, -33), (-99, -43.6), (-60, -43.6), (-53, -36), (-53, -16)], (-WIDE, WIDE), 0, 8.0), smooth=1.4)
		return cut(union(plate, bow, smooth=3.0), block((-3.3, 3.3), (-30, 0), (-86, -60), 0.5), rod("x", 3.6, -WIDE, WIDE, at=(-18.0, -48.6)), smooth=0.3)

	def safety(self) -> Shape:
		"""The button across the guard, with its ring of paint left out."""
		return cut(rod("x", 3.45, -7.4, 9.6, at=(-18.0, -48.6), round_=0.7), rod("x", 1.6, 9.0, 12, at=(-18.0, -48.6)))

	def trigger(self) -> Shape:
		ring: Shape = both(block((-3.6, 3.6), (-41.0, -9), (-95, -60)), rod("x", 27.8, -9, 9, at=(-26.0, -98.0)), smooth=1.0)
		ring = cut(ring, rod("x", 23.6, -9, 9, at=(-26.0, -98.0)), smooth=0.6)
		return union(ring, prism([(-78, -15), (-76, -7), (-62, -7), (-62, -12), (-70, -18)], (-3.0, 3.0), 0.6), smooth=1.5)

	def hammer_shape(self) -> Shape:
		_, y, z = self.hammer
		foot: Shape = rod("x", 6.0, -4, 4, at=(y, z), round_=0.4)
		arm: Shape = prism([(z - 5, y), (z - 19, y + 24), (z - 10, y + 26), (z + 5, y)], (-3.4, 3.4), 0.5)
		head: Shape = prism([(z - 29.6, y + 24), (z - 30.0, y + 40), (z - 15, y + 42), (z - 8, y + 35), (z - 10, y + 22)], (-4.6, 4.6), 0.8, 1.6)
		return cut(union(foot, arm, head, smooth=2.0), rod("x", 2.1, -9, 9, at=(y, z)))

	def lockwork(self) -> Shape:
		"""Sear, the springs of trigger and hammer, and their pins."""
		_, y, z = self.hammer
		sear: Shape = union(prism([(z + 5.6, y - 3), (z + 5.6, y + 1.5), (-73, -1.5), (-72, -6)], (-2.6, 2.6), 0.5), rod("x", 3.4, -2.6, 2.6, at=(-4.0, -84.0)), smooth=0.8)
		pins: Shape = union(*[rod("x", r, -8.5, 4.6, at=at, round_=0.3) for r, at in ((2.0, (y, z)), (1.5, (-4.0, -84.0)), (1.7, (-11.0, -67.0)))])
		spring: Shape = union(coil(2.0, 0.45, 1.5, 7, 0.0, (0, 0), 12), loc=(0, -11.5, -134), rot=(-0.18, 0, 0))
		plunger: Shape = capsule((0, -9.0, -122.0), (0, -11.4, -134), 1.0)
		return union(sear, pins, spring, plunger)

	# all together

	def write(self, gun: Any) -> None:
		b: float = self.bore
		t: float = self.tube
		breech: Vector = (0.0, b, self.breech)
		m: Any = long.Meshes(gun)
		f: dict[str, str] = m.files

		m.one("stock", "The stock. It lies along Y here, for the grain.", along(self.stock(False)), 0.8, uv=0.28, simplify=0.02)
		m.one("stock-checkered", "The checkered fields of the stock.", along(self.stock_field()), 0.7, uv=0.015, simplify=0.02)
		m.one("butt-pad", "Rubber pad.", self.pad(), 0.6, simplify=0.02)
		m.one("butt-spacer", "The line between wood and rubber.", self.spacer(), 0.7, simplify=0.03)
		m.one("barrel", "Smooth barrel with the ring that holds it to the magazine.", self.barrel(False), 0.45, breech, shading=0.8)
		m.one("bead-foot", "What the bead stands on.", self.bead(), 0.3)
		m.one("bead", "The bead.", self.pearl(), 0.25)
		m.one("magazine-tube", "Tube for six shells.", self.magazine_tube(False), 0.5)
		m.one("magazine-cap", "The nut in front of the tube.", self.magazine_cap(False), 0.4)
		m.one("magazine-follower", "What pushes the shells back.", self.follower(), 0.5)
		m.one("receiver", "The receiver with its port and its gate.", self.receiver(False), 0.4, shading=0.5)
		m.one("pins", "Pins that hold the trigger plate.", self.pins(), 0.3)
		m.one("fore-end", "Ribbed fore-end. It lies along Y here, for the grain.", along(self.fore_end()), 0.6, uv=0.28, shading=2.0)
		m.one("action-bars", "Sleeve and bars of the fore-end.", self.bars(), 0.4)
		m.one("bolt", "The bolt with its claw.", self.bolt(), 0.35, breech)
		m.one("carrier", "What lifts the shells.", self.carrier(), 0.4, self.joint)
		m.one("trigger-guard", "Trigger plate and guard.", self.guard(), 0.4, shading=0.8)
		m.one("safety", "Button of the safety.", self.safety(), 0.25)
		m.one("trigger", "Trigger.", self.trigger(), 0.3, self.pivot)
		m.one("hammer", "Hammer, fallen.", self.hammer_shape(), 0.35, self.hammer)

		m.cut("stock", "The stock.", self.stock(True), 0.8, simplify=0.02)
		m.one("stock-cut", "The stock. Its left half. It lies along Y here, for the grain.", along(left_half(self.stock(True))), 0.8, uv=0.28, simplify=0.02)
		m.one("stock-checkered-cut", "The checkered field of the left side.", along(left_half(self.stock_field())), 0.7, uv=0.015, simplify=0.02)
		m.cut("butt-pad", "Rubber pad.", self.pad(), 0.6, simplify=0.02)
		m.cut("barrel", "Smooth barrel.", self.barrel(True), 0.5, breech)
		m.cut("magazine-tube", "Tube for six shells.", self.magazine_tube(True), 0.5)
		m.cut("magazine-cap", "The nut in front of the tube.", self.magazine_cap(True), 0.4)
		m.cut("magazine-follower", "What pushes the shells back.", self.follower(), 0.5)
		m.cut("receiver", "The receiver.", self.receiver(True), 0.45)
		m.cut("fore-end", "Ribbed fore-end.", self.fore_end(), 0.6)
		m.one("fore-end-cut", "Ribbed fore-end. Its left half. It lies along Y here, for the grain.", along(left_half(self.fore_end())), 0.6, uv=0.28, shading=2.0)
		m.cut("action-bars", "Sleeve and bars.", self.bars(), 0.4)
		m.cut("bolt", "The bolt.", self.bolt_inside(), 0.35, breech)
		m.cut("carrier", "What lifts the shells.", self.carrier(), 0.4, self.joint)
		m.cut("trigger-guard", "Trigger plate and guard.", self.guard(), 0.4)
		m.one("magazine-spring", "Four turns of the spring of the magazine; there are several of these in a row.", coil(9.9, 0.8, 10.8, 4, 0.0, (0, 0), 18), 0.45, simplify=0.03, shading=10.0)
		m.one("firing-pin", "Firing pin with its spring.", self.firing_pin(), 0.35, breech, simplify=0.03, shading=8.0)
		m.one("lockwork", "Sear, springs and pins.", self.lockwork(), 0.35, simplify=0.03, shading=6.0)
		m.one("stock-bolt", "The bolt that holds the stock.", self.stock_bolt(), 0.4)

		def tree(name: str, open_: bool) -> Any:
			part: str = "-cut" if open_ else ""
			receiver: Any = m.node(open_, "Receiver", "receiver", "blued.rmat").add(
				Node("Stock", mesh=f["stock" + part], material="stock-walnut.rmat", turn=ALONG),
				Node("Checkering", mesh=f["stock-checkered" + part], material="walnut-checkered.rmat", turn=ALONG),
				m.node(open_, "ButtPad", "butt-pad", "butt-rubber.rmat"),
				m.node(open_, "MagazineTube", "magazine-tube", "blued.rmat"),
				m.node(open_, "MagazineCap", "magazine-cap", "blued-matte.rmat"),
				m.node(open_, "MagazineFollower", "magazine-follower", "dark-steel.rmat"),
				m.node(open_, "TriggerGuard", "trigger-guard", "blued-matte.rmat"),
				Node("Safety", mesh=f["safety"], material="dark-steel.rmat"))
			if open_:
				receiver.add(Node("StockFace", mesh=f["stock-face"], material="cut-face.rmat"),
				             Node("Lockwork", mesh=f["lockwork"], material="bare-steel.rmat"),
				             Node("StockBolt", mesh=f["stock-bolt"], material="bare-steel.rmat"))
				spring: Any = Node("MagazineSpring", (0.0, t, -664.0))
				for i in range(9):
					spring.add(Node(f"Coil{i + 1}", (0.0, t, -661.0 + 43.2 * i), f["magazine-spring"], "bare-steel.rmat"))
				receiver.add(spring)
			else:
				receiver.add(Node("ButtSpacer", mesh=f["butt-spacer"], material="dark-steel.rmat"), Node("Pins", mesh=f["pins"], material="dark-steel.rmat"))
			# the wood lies along Y in its mesh, and the entity that moves must not be turned
			pump: Any = Node("Pump").add(
				Node("ForeEnd", mesh=f["fore-end" + part], material="stock-walnut.rmat", turn=ALONG),
				m.node(open_, "ActionBars", "action-bars", "blued-matte.rmat"),
				Node("GripLeft", (0.0, t - 2.0, -440.0), euler=long.UNDER_HAND),
				Node("GripSlide", (0.0, t - 2.0, -440.0), euler=long.UNDER_HAND))
			if open_:
				pump.add(Node("ForeEndFace", mesh=f["fore-end-face"], material="cut-face.rmat"))
			bolt: Any = m.node(open_, "Bolt", "bolt", "bare-steel.rmat", breech)
			if open_:
				bolt.add(Node("FiringPin", breech, f["firing-pin"], "bare-steel.rmat"))
			return Node(name).add(
				receiver,
				m.node(open_, "Barrel", "barrel", "blued.rmat", breech).add(
					Node("BeadFoot", mesh=f["bead-foot"], material="blued.rmat"), Node("Bead", mesh=f["bead"], material="bead-brass.rmat")),
				pump, bolt,
				m.node(open_, "Carrier", "carrier", "bare-steel.rmat", self.joint),
				Node("Hammer", self.hammer, f["hammer"], "dark-steel.rmat"),
				Node("Trigger", self.pivot, f["trigger"], "blued-matte.rmat").add(Node("TriggerPoint", (0.0, -28.0, -74.4))),
				# shells go in one by one through the gate: it does not move
				Node("Magazine", (0.0, self.low, -186.0)).add(Node("GripMagazine", (0.0, self.low - 4.0, -186.0), euler=long.UNDER_HAND)),
				Node("Chamber", breech),
				Node("Port", (self.half, b + 2.0, -188.0)),
				Node("Muzzle", (0.0, b, self.muzzle)).has("{type: air-gun3d, props: {range: 300}}"),
				Node("GripRight", (0.0, -26.0, -2.0), euler=long.leaning_hand(0.72))).has("{type: firearm3d, props: {firearm: shotgun-12}}")

		gun.prefab("shotgun-12", "A pump action shotgun in 12 gauge. It looks along -Z; the origin is where the web of the hand holds it.", tree("Shotgun12", False))
		gun.prefab("shotgun-12-cutaway", "The same shotgun with its right half cut away, as in teaching.", tree("Shotgun12Cutaway", True))


def fill(writer: Any) -> None:
	writer.material("bead-brass", "The bead of a shotgun.", base_color=[0.86, 0.62, 0.28, 1], metallic=1, roughness=0.25, porosity=0)
	Shotgun12().write(long.LongGun(writer, "shotgun-12", 0x0120))


if __name__ == "__main__":
	sys.exit(long.run("make-shotgun-12.py", "the pump action shotgun", fill))
