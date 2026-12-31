#!/usr/bin/env python3
# make-revolver-357.py - writes the shape, mesh, material and prefab files of the revolver in .357 Magnum
#
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# The engine reads the YAML files only and never needs this script; whoever
# changes the form of the gun changes it here and runs
#
#     ./make-revolver-357.py            (writes revolver-357/, two prefabs and materials in common/)
#     ./make-revolver-357.py --check    (exit 1 when a file is not what it would write)
#
# A double action revolver for six, of stainless steel, as films and games need
# it: outside, and what a cutaway shows. It has no names or marks on it and is
# after no single maker's.
#
# The helpers, and what they say about axes and units, are in make-firearms.py.
# Only the standard library is used.

import argparse
import importlib.util
import math
import os
import sys

from types import ModuleType
from typing import Any


def load_helpers() -> ModuleType:
	"""make-firearms.py, whose name no import statement takes."""
	path: str = os.path.join(os.path.dirname(os.path.abspath(__file__)), "make-firearms.py")
	spec: Any = importlib.util.spec_from_file_location("make_firearms", path)
	module: ModuleType = importlib.util.module_from_spec(spec)
	kept: bool = sys.dont_write_bytecode
	sys.dont_write_bytecode = True
	spec.loader.exec_module(module)
	sys.dont_write_bytecode = kept
	return module


mf: ModuleType = load_helpers()
from_mf: tuple[str, ...] = ("QUARTER", "WIDE", "make", "union", "both", "cut", "grow", "mirror", "twist", "block", "rod", "funnel", "capsule", "plane", "prism",
                            "grooves", "coil", "Node")
QUARTER, WIDE, make, union, both, cut, grow, mirror, twist, block, rod, funnel, capsule, plane, prism, grooves, coil, Node = (getattr(mf, n) for n in from_mf)

Shape = dict[str, Any]
Point = tuple[float, float]
Vector = tuple[float, float, float]
ZERO: Vector = (0.0, 0.0, 0.0)


class Writer(mf.Writer):
	"""Says in each file which script wrote it."""

	def add(self, path: str, comment: str, body: str) -> None:
		super().add(path, comment, body)
		self.files[path] = self.files[path].replace("make-firearms.py", "make-revolver-357.py", 1)


def disc(a: Point, b: Point, c: Point, more: float = 0.0) -> Shape:
	"""The round body along X through three points (z, y), larger by @more."""
	d: float = 2 * (a[0] * (b[1] - c[1]) + b[0] * (c[1] - a[1]) + c[0] * (a[1] - b[1]))
	sa, sb, sc = (p[0] * p[0] + p[1] * p[1] for p in (a, b, c))
	z: float = (sa * (b[1] - c[1]) + sb * (c[1] - a[1]) + sc * (a[1] - b[1])) / d
	y: float = (sa * (c[0] - b[0]) + sb * (a[0] - c[0]) + sc * (b[0] - a[0])) / d
	return rod("x", math.hypot(a[0] - z, a[1] - y) + more, -WIDE, WIDE, at=(y, z))


def write_common(w: Writer) -> None:
	w.material("stainless", "Stainless steel, finely brushed: revolvers.", base_color=[0.60, 0.595, 0.58, 1], metallic=1, roughness=0.34, porosity=0, rain_drops=1)
	w.material("sight-red", "Red plastic in the ramp of a front sight.", base_color=[0.55, 0.02, 0.01, 1], metallic=0, roughness=0.35, porosity=0)


class Revolver357(object):
	"""Its measures, in millimetres, and its parts."""

	bore: float = 40.0              # height of the bore above the web of the hand
	axis: float = 27.3              # and of the axis of the drum
	shield: float = -30.0           # the breech face
	drum: Point = (-71.2, -31.5)    # ends of the drum
	muzzle: float = -173.0
	front: float = -82.0            # end of the frame
	top: float = 54.3               # of the frame and the rib
	half: float = 7.2               # half the width of the frame
	ring: float = 12.7              # from the axis of the drum to those of the chambers
	hinge: Point = (-3.2, 3.2)      # (x, y) of the axis that the crane swings on
	hammer: Point = (11.0, -13.0)   # (y, z) of its pin
	trigger: Point = (4.0, -46.0)
	lean: float = math.radians(31)  # of the grip
	grip: Vector = (0.0, -46.0, 6.0)        # its middle
	back: tuple[Point, Point, Point] = ((0.6, -4.0), (30.5, -42.0), (57.5, -86.0))
	fore: tuple[Point, Point, Point] = ((-36.5, -8.0), (-19.5, -45.0), (8.0, -90.0))
	screws: tuple[Point, ...] = ((0.6, -66.5), (0.8, -51.0), (9.5, -20.5))      # (y, z) on the right side

	def __init__(self, gun: Any) -> None:
		self.gun: Any = gun

	def straight(self, shape: Shape) -> Shape:
		"""A shape of the gun in the coordinates of the grip, whose grain runs along it."""
		return union(union(shape, loc=[-v for v in self.grip]), rot=(self.lean, 0, 0))

	# barrel

	def barrel(self) -> Shape:
		b: float = self.bore
		a: float = self.axis
		m: float = self.muzzle
		f: float = self.front + 0.1
		long: Point = (m - 6, f)
		tube: Shape = rod("z", 8.7, *long, at=(0, b))
		rib: Shape = block((-4.7, 4.7), (b, self.top), long, 0.5)
		lug: Shape = union(rod("z", 7.0, *long, at=(0, a - 0.2)), block((-7.0, 7.0), (a, b), long))
		solid: Shape = union(tube, rib, lug, smooth=1.8)
		solid = both(solid, plane(0, 0, -1, -m - 0.6), plane(0, -7, -12, 12 * 173.4 - 7 * 32.0), smooth=1.2)
		solid = union(solid, rod("z", 7.6, m, m + 3, at=(0, b), round_=0.5), rod("z", 7.3, f - 2, self.drum[0] - 0.2, at=(0, b), round_=0.4))
		# fine lines along the rib take the light away
		lines: list[Shape] = [make("box", size=[0.6, 0.6, 130.0], loc=(-3.0 + 1.0 * i, self.top, -127.0), rot=(0, 0, QUARTER / 2)) for i in range(7)]
		lands: list[Shape] = []
		for i in range(6):
			angle: float = 2 * math.pi * i / 6
			lands.append(rod("z", 0.75, m - 2, 0, at=(4.75 * math.cos(angle), 4.75 * math.sin(angle))))
		rifling: Shape = union(twist(-2 * math.pi / 476, *lands), loc=(0, b, 0))
		return cut(solid, *lines, cut(rod("z", 4.55, m - 1, 0, at=(0, b)), rifling), funnel(6.2, 4.4, m - 0.5, m + 0.9, at=(0, b)),
		           funnel(4.4, 5.6, self.drum[0] - 9, self.drum[0], at=(0, b)),
		           # bed of the ejector rod, open to the left where the drum swings to
		           rod("z", 3.9, -113.0, 0, at=(0, a), round_=0.5), block((-WIDE, 0), (a - 3.9, a + 3.9), (-113.0, 0), 0.5))

	def front_sight(self) -> Shape:
		t: float = self.top
		foot: Shape = block((-2.6, 2.6), (t - 0.1, t + 1.0), (-168.0, -141.5), 0.4)
		blade: Shape = prism([(-167.0, t), (-162.0, 59.6), (-159.5, 59.9), (-144.0, t + 0.6), (-144.0, t)], (-1.6, 1.6), 0.25)
		blade = cut(blade, self.insert_form(0.0))
		return union(foot, blade)

	def insert_form(self, less: float) -> Shape:
		"""The red piece in the ramp."""
		t: float = self.top
		return prism([(-158.6, t + 2.6), (-159.4, 64.0), (-149.6, 64.0), (-149.0, t + 1.2)], (-1.05 + less, 1.05 - less))

	def insert(self) -> Shape:
		return both(self.insert_form(0.02), prism([(-167.0, 50), (-162.0, 59.55), (-159.5, 59.85), (-144.0, self.top + 0.55), (-144.0, 50)], (-3, 3)))

	def rear_sight(self) -> Shape:
		t: float = self.top
		leaf: Shape = prism([(-62.0, t - 0.1), (-62.0, t + 1.0), (-59.5, t + 1.9), (-30.0, t + 2.5), (-26.5, t + 2.5), (-26.5, t - 0.1)], (-4.4, 4.4), 0.4)
		blade: Shape = block((-7.4, 7.4), (t + 0.7, 60.2), (-31.0, -26.2), 0.5)
		blade = cut(blade, block((-1.6, 1.6), (57.2, 70), (-40, -20)), make("box", size=[20.0, 6.0, 6.0], loc=(0, 61.6, -33.6), rot=(QUARTER / 2, 0, 0)))
		screws: Shape = union(cut(rod("y", 2.3, t, t + 3.0, at=(0, -38.0), round_=0.3), block((-0.4, 0.4), (t + 2.2, 70), (-45, -30))),
		                      cut(rod("y", 2.0, t, t + 2.4, at=(0, -57.0), round_=0.3), block((-4, 4), (t + 1.8, 70), (-57.4, -56.6))),
		                      cut(rod("x", 1.7, 5, 8.3, at=(57.4, -28.6), round_=0.3), block((7.6, 9), (50, 70), (-28.95, -28.25))))
		return union(leaf, blade, screws)

	# frame

	def outline(self, x: Point, bevel: float = 0.0) -> Shape:
		"""The frame from the side, without its window."""
		f: float = self.front
		form: Shape = prism([(-140.0, -3.2), (-140.0, self.top), (-26.0, self.top), (-17.0, 49.5), (-5.0, 34.5), (4.0, 19.0), (6.4, 10.5), (3.6, 3.0), (-5.0, -3.2)], x, bevel, 5.0)
		return both(form, plane(0, 0, -1, -f), plane(0, -5.5, -16.6, 16.6 * -f - 5.5 * 15.0), smooth=bevel)

	def tang(self, less: float = 0.0) -> Shape:
		"""The steel inside the grip."""
		slab: Shape = block((-6.4 + less, 6.4 - less), (-75.6 + less, 8.0), (-60, 90))
		return both(slab, disc(*self.back, more=-less), plane(0, -0.55, -1, 0.55 * 8.0 + 22.0 - 1.15 * less), smooth=1.3 if less == 0.0 else 0.0)

	def frame(self, inside: bool) -> Shape:
		a: float = self.axis
		b: float = self.bore
		h: float = self.half
		f: float = self.front
		plate: Shape = self.outline((-h, h), 1.5)
		around: Shape = union(rod("z", 9.5, f, -71.4, at=(0, b), round_=0.6), block((-h - 0.2, h + 0.2), (24, b), (f, -71.4), 0.6), smooth=1.0)
		shield: Shape = both(funnel(19.4, 7.0, self.shield, -12.0, at=(0, a)), block((-15.5, 15.5), (5.0, 47.0), (-40, 0)), smooth=1.5)
		guard: Shape = cut(prism([(-79.5, 3), (-79.0, -8.0), (-72.0, -23.0), (-57, -31.0), (-41.0, -27.5), (-31.0, -13.0), (-31.0, 3)], (-4.7, 4.7), 1.8, 7.0),
		                   prism([(-74.3, -3.2), (-74.0, -9.5), (-68.0, -20.4), (-56.5, -26.4), (-43.5, -23.5), (-36.8, -12.5), (-37.5, -3.2)], (-WIDE, WIDE), 0, 6.0), smooth=1.8)
		solid: Shape = union(plate, around, smooth=0.8)
		solid = union(solid, shield, smooth=3.0)
		solid = union(solid, guard, smooth=1.8)
		solid = union(solid, self.tang(), smooth=2.0)
		window: Shape = union(block((-WIDE, WIDE), (6.2, 47.6), (-71.4, self.shield), 1.2), rod("z", 20.4, -71.4, self.shield, at=(0, a)))
		holes: list[Shape] = [
			window,
			rod("z", 7.35, f - 1, -71, at=(0, b)),
			# bed of the crane on the left
			block((-WIDE, 4.5), (0.6, 32.5), (f - 1, -71.3)),
			# slots of hammer and trigger
			prism([(-26.4, 14.0), (-8.0, 14.0), (12.0, 25.0), (30.0, 80.0), (-26.4, 80.0)], (-3.5, 3.5), 0.3),
			block((-4.3, 4.3), (-6, 3.0), (-64.0, -40.0), 0.3),
			rod("z", 1.6, self.shield - 1, -20, at=(0, b)),
			rod("z", 2.4, self.shield - 1, -27, at=(0, a)),
			# seam of the plate on the right side
			both({"type": "shell", "thickness": 0.5, "children": [prism([(-28.0, -8), (-28.0, 21.0), (-20.5, 33.0), (-9.5, 32.0), (-0.5, 17.0), (1.0, 8.0), (-4.0, -8)], (-WIDE, WIDE), 0.0, 3.0)]},
			     block((h - 0.5, WIDE), (-20, 60), (-60, 20))),
		]
		holes += [rod("x", 2.75, h - 1.2, WIDE, at=where) for where in self.screws]
		if inside:
			holes.append(prism([(-62.0, -2.4), (-62.0, 3.4), (-20.0, 3.4), (-20.0, -4.0)], (-5.2, 5.2), 0.0, 0.8))
			holes.append(prism([(-26.6, -4.0), (-26.6, 24.0), (-20.0, 36.0), (-9.0, 27.0), (0.0, 13.0), (1.6, 8.0), (-3.0, 0.0), (-10.0, -4.0)], (-5.2, 5.2), 0.0, 0.8))
			holes.append(both(self.tang(3.0), plane(0, 1, 0, 6.0)))
		return cut(solid, *holes)

	def crane(self) -> Shape:
		"""It carries the drum, and swings it out to the left."""
		x, y = self.hinge
		a: float = self.axis
		f: float = self.front
		arm: Shape = both(union(rod("z", 5.1, f + 0.15, -71.55, at=(0, a), round_=0.5), block((-self.half, 4.35), (0.75, a + 0.5), (f + 0.15, -71.55), 0.8)), self.outline((-WIDE, WIDE)),
		                  smooth=0.6)
		tube: Shape = rod("z", 4.2, -72, -45, at=(0, a))
		pin: Shape = rod("z", 2.2, -77.0, -60.0, at=(x, y))
		return cut(union(arm, tube, pin), rod("z", 2.95, f - 1, 0, at=(0, a)))

	def screw(self) -> Shape:
		"""Looks along +X, its head at the origin."""
		return cut(rod("x", 2.6, -2.0, 0.0, round_=0.3), block((-0.7, 1), (-5, 5), (-0.4, 0.4)))

	def latch(self) -> Shape:
		"""It lets the drum out, for the thumb, left."""
		h: float = self.half
		foot: Shape = prism([(-26.0, 19.0), (-26.0, 29.0), (-12.0, 27.5), (-10.0, 24.0), (-12.0, 20.5)], (-h - 5.0, -h + 0.5), 0.9, 2.5)
		foot = cut(foot, make("cylinder", radius=11.0, height=40.0, loc=(-h - 13.6, 24.0, -21.0)), smooth=0.8)
		return cut(foot, *grooves((-h - 5.0, 24.0, -14.6), (0, 0, 1.1), 4, (0.7, 12, 0.7), (0, QUARTER / 2, 0)))

	# drum

	def turned(self, shape: Shape, angle: float) -> Shape:
		"""@shape, made about the axis Z, turned round the axis of the drum."""
		return union(shape, loc=(0, self.axis, 0), rot=(0, 0, angle))

	def drum_body(self) -> Shape:
		a: float = self.axis
		z0, z1 = self.drum
		body: Shape = both(rod("z", 19.6, z0, z1, at=(0, a), round_=0.35), funnel(18.3, 63.3, z0, z0 + 45, at=(0, a)), smooth=0.4)
		star: Shape = union(rod("z", 7.4, z1 - 1, z1 + 0.75, at=(0, a), round_=0.2), rod("z", 2.2, z1, self.shield + 1.6, at=(0, a), round_=0.4))
		holes: list[Shape] = []
		for i in range(6):
			turn: float = 2 * math.pi * i / 6
			holes.append(self.turned(union(rod("z", 4.86, z0 + 8, z1 + 3, at=(0, self.ring)), rod("z", 4.58, z0 - 1, z0 + 9, at=(0, self.ring)),
			                               funnel(4.86, 5.4, z1 - 0.5, z1 + 0.05, at=(0, self.ring))), turn))
			# flutes between the chambers
			holes.append(self.turned(capsule((0, 23.0, z0 - 20), (0, 23.0, z0 + 20.5), 6.6), turn + math.pi / 6))
			# notches that the stop catches
			holes.append(self.turned(union(block((-1.7, 1.7), (18.0, 25), (z1 - 11.5, z1 - 5.5), 0.3),
			                               make("box", size=[7.0, 2.0, 4.6], loc=(3.0, 19.75, z1 - 8.5), rot=(0, 0, -0.26), round=0.3)), turn + 0.12))
			# teeth of the star
			holes.append(self.turned(make("box", size=[1.6, 4.4, 3.0], loc=(1.3, 5.6, z1 + 1.55), rot=(0, 0.35, 0)), turn + math.pi / 6))
		return cut(union(body, star), *holes)

	def ejector(self) -> Shape:
		a: float = self.axis
		z0: float = self.drum[0]
		tip: Shape = rod("z", 3.45, -110.5, -101.0, at=(0, a), round_=0.7)
		lines: list[Shape] = []
		for i in range(18):
			angle: float = 2 * math.pi * i / 18
			lines.append(make("box", size=[0.5, 0.5, 7.0], loc=(3.5 * math.cos(angle), a + 3.5 * math.sin(angle), -105.5), rot=(0, 0, angle + QUARTER / 2)))
		return union(cut(tip, *lines), rod("z", 2.7, -102, z0 + 4, at=(0, a)))

	# lockwork

	def hammer_shape(self) -> Shape:
		y, z = self.hammer
		b: float = self.bore
		foot: Shape = union(rod("x", 6.0, -3.2, 3.2, at=(y, z), round_=0.3), prism([(-20.0, 4.6), (-20.0, 14.0), (-8.0, 14.0), (-10.0, 5.0)], (-3.2, 3.2), 0.3))
		body: Shape = prism([(-26.0, 45.5), (-26.0, 33.0), (-19.0, 11.0), (-7.3, 11.0), (-9.6, 28.0), (-13.5, 44.0), (-20.0, 50.0)], (-3.2, 3.2), 0.5)
		spur: Shape = prism([(-22.0, 49.2), (-14.0, 40.0), (-2.0, 45.4), (6.0, 48.8), (7.4, 50.6), (5.0, 52.0), (-4.0, 51.6), (-14.0, 50.4)], (-3.2, 3.2), 0.7, 1.4)
		thumb: Shape = prism([(-7.0, 48.0), (-7.0, 51.8), (5.0, 52.6), (7.8, 50.8), (6.0, 48.6)], (-4.9, 4.9), 0.9, 1.2)
		solid: Shape = union(foot, union(body, spur, smooth=2.0), thumb, smooth=0.8)
		solid = cut(solid, rod("x", 11.0, -WIDE, WIDE, at=(35.6, 1.2)), smooth=1.2)
		lines: list[Shape] = [make("box", size=[12.0, 0.75, 0.75], loc=(0, 52.05 + 0.06 * i, -5.5 + 1.25 * i), rot=(QUARTER / 2, 0, 0)) for i in range(9)]
		nose: Shape = prism([(-30.2, b - 0.5), (-30.2, b + 0.6), (-25.0, b + 1.6), (-22.0, b + 1.6), (-22.0, b - 2.2), (-25.0, b - 1.7)], (-1.15, 1.15), 0.35)
		return union(cut(solid, *lines, rod("x", 1.8, -5, 5, at=(y, z)), smooth=0.15), nose)

	def trigger_shape(self) -> Shape:
		y, z = self.trigger
		form: Shape = prism([(-64.0, -18.6), (-61.0, 1.5), (z, y + 4.4), (z + 5.0, y), (-44.0, -4.0), (-54.0, -16.6), (-59.4, -20.8), (-62.6, -20.8)], (-3.9, 3.9), 1.0, 1.6)
		form = cut(form, rod("x", 14.0, -WIDE, WIDE, at=(-8.6, -73.4)), rod("x", 13.0, -WIDE, WIDE, at=(-19.2, -40.4)), smooth=0.9)
		lines: list[Shape] = [make("box", size=[0.42, 14.0, 0.42], loc=(-2.4 + 0.8 * i, -10.0, -59.4), rot=(0, QUARTER / 2, 0)) for i in range(7)]
		return cut(form, rod("x", 1.8, -5, 5, at=(y, z)), *lines)

	def pins(self) -> Shape:
		"""Studs that hammer and trigger turn on, and the sear between them, for the cutaway."""
		studs: Shape = union(rod("x", 1.7, -5.2, 3.6, at=self.hammer, round_=0.3), rod("x", 1.7, -5.2, 4.3, at=self.trigger, round_=0.3))
		# the slide that pushes the trigger forward again, on its spring
		slide: Shape = cut(block((-3.4, 3.4), (-3.2, 3.0), (-36.0, -19.0), 0.4), block((-0.3, 5), (-2.0, 1.8), (-34.5, -18), 0.3))
		spring: Shape = union(coil(1.5, 0.35, 1.3, 11, -33.6, (0, 0), 10), loc=(0, -0.1, 0))
		link: Shape = capsule((0, -0.4, -41.5), (0, -0.2, -34.0), 1.0)
		# the hand that turns the drum, and the stop that holds it
		hand: Shape = prism([(-40.5, 2.0), (-38.0, 1.0), (-28.4, 17.0), (-28.0, 23.4), (-29.6, 23.4), (-31.0, 18.0)], (-4.9, -3.3), 0.25)
		hold: Shape = prism([(-61.0, -1.8), (-58.0, 2.4), (-45.0, 5.4), (-40.6, 7.6), (-39.2, 7.4), (-41.0, 2.2), (-52.0, -1.8)], (-1.4, 1.4), 0.25)
		return union(studs, slide, spring, link, hand, hold)

	def mainspring(self) -> Shape:
		"""A leaf that stands in the grip and pulls at the hammer, with the screw that bends it."""
		points: list[Point] = [(21.0, -77.5), (15.5, -68.0), (9.0, -56.0), (3.0, -43.0), (-1.0, -30.0), (-3.6, -16.0), (-4.6, -4.0), (-4.2, 5.0), (-5.6, 9.0)]
		leaf: list[Shape] = []
		for (z0, y0), (z1, y1) in zip(points, points[1:]):
			length: float = math.hypot(z1 - z0, y1 - y0)
			leaf.append(make("box", size=[7.0, length + 0.4, 1.4], loc=(0, (y0 + y1) / 2, (z0 + z1) / 2), rot=(math.atan2(z1 - z0, y1 - y0), 0, 0), round=0.3))
		stirrup: Shape = capsule((0, 9.0, -5.6), (0, 14.5, -8.4), 1.0)
		strain: Shape = union(capsule((0, -59.0, 4.0), (0, -56.6, 8.6), 1.7), capsule((0, -60.6, 1.2), (0, -59.0, 4.0), 2.4))
		return union(union(*leaf, smooth=0.15), stirrup, strain)

	# grip

	def grip_form(self) -> Shape:
		slab: Shape = both(block((-15.4, 15.4), (-91.0, 20), (-60, 90)), *[plane(side * 54, 5.0, 0, 54 * 11.2 + 5.0 * 4.0) for side in (-1, 1)], smooth=5.0)
		form: Shape = both(slab, disc(*self.fore), smooth=11.0)
		form = both(form, disc(*self.back, more=-1.5), smooth=12.0)
		# places for two fingers
		form = cut(form, rod("x", 13.0, -WIDE, WIDE, at=(-37.0, -36.2)), rod("x", 13.0, -WIDE, WIDE, at=(-59.5, -26.6)), smooth=5.0)
		top: Shape = rod("x", 36.0, -WIDE, WIDE, at=(-33.0, -14.0))
		return both(form, union(top, block((-WIDE, WIDE), (-120, -20), (-90, 90)), smooth=6.0), plane(0, -1, 0.22, 90.0), smooth=1.6)

	def grip_area(self) -> Shape:
		"""What is checkered, on both sides."""
		area: Shape = prism([(-15.0, -22.0), (-9.0, -13.5), (3.0, -13.5), (19.5, -40.0), (36.0, -73.0), (33.5, -78.0), (12.0, -78.0), (2.0, -56.0)], (-WIDE, WIDE), 0.0, 3.0)
		z, y = 8.0, -46.0
		c: float = math.cos(self.lean)
		s: float = math.sin(self.lean)
		diamond: Shape = prism([(z + 8.5 * c, y + 8.5 * s), (z - 13 * s, y + 13 * c), (z - 8.5 * c, y - 8.5 * s), (z + 13 * s, y - 13 * c)], (-WIDE, WIDE))
		return cut(area, diamond, block((-9, 9), (-100, 20), (-60, 90)))

	def steel(self) -> Shape:
		"""What the wood goes around."""
		h: float = self.half + 0.05
		return union(grow(0.05, self.tang()), self.outline((-h, h)))

	def wood(self) -> Shape:
		screw: Shape = mirror(rod("x", 3.8, 13.0, WIDE, at=(-46.0, 8.0)))
		return cut(cut(self.grip_form(), cut(self.grip_area(), grow(-0.9, self.grip_form())), screw, smooth=0.25), self.steel())

	def checkers(self) -> Shape:
		return cut(both(grow(-0.15, self.grip_form()), self.grip_area()), grow(-1.1, self.grip_form()))

	def grip_screw(self) -> Shape:
		head: Shape = both(rod("x", 3.65, -4.5, 0.0, round_=0.3), make("sphere", radius=11.0, loc=(-11.0, 0, 0)), smooth=0.3)
		return cut(head, block((-1.0, 1), (-5, 5), (-0.5, 0.5)))

	# all together

	def write(self) -> None:
		gun: Any = self.gun
		bore: Vector = (0.0, self.bore, self.muzzle)
		breech: Vector = (0.0, self.bore, self.shield)
		axis: Vector = (0.0, self.axis, self.shield)
		hinge: Vector = (self.hinge[0], self.hinge[1], self.front)
		hammer: Vector = (0.0, *self.hammer)
		trigger: Vector = (0.0, *self.trigger)
		left: Shape = plane(1, 0, 0, -0.5)
		half: Shape = plane(1, 0, 0, 0.5)
		layer: Shape = block((-0.5, 0.5), (-140, 90), (-260, 90))
		done: dict[str, str] = {}

		def mesh(name: str, comment: str, shape: Shape, cell: float, origin: Vector = ZERO, **more: Any) -> None:
			done[name] = gun.mesh(name, comment, shape, cell, origin, **more)

		# whole, the left half of it for the cutaway, and the painted layer where it was cut
		whole: list[tuple[str, str, Any, float, Vector]] = [
			("frame", "Frame with trigger guard and the steel inside the grip.", self.frame, 0.4, ZERO),
			("barrel", "Barrel with its rib, the lug below and the rifling.", lambda inside: self.barrel(), 0.4, bore),
			("drum", "Drum for six.", lambda inside: self.drum_body(), 0.35, axis),
		]
		for name, comment, make_, cell, origin in whole:
			mesh(name, comment, make_(False), cell, origin, shading=0.6)
			mesh(f"{name}-cut", comment + " Its left half.", both(make_(True), left), cell, origin, shading=0.6)
			mesh(f"{name}-face", comment + " The face where it was cut.", both(make_(True), layer), cell, origin)
		mesh("front-sight", "Ramp of the front sight.", self.front_sight(), 0.3)
		mesh("front-insert", "The red piece in the ramp.", self.insert(), 0.25)
		mesh("rear-sight", "Rear sight with its screws.", self.rear_sight(), 0.3)
		mesh("front-sight-cut", "Ramp of the front sight, left half.", both(self.front_sight(), half), 0.3)
		mesh("rear-sight-cut", "Rear sight, left half.", both(self.rear_sight(), half), 0.3)
		mesh("crane", "The crane that the drum turns on.", self.crane(), 0.35, hinge)
		mesh("ejector", "Rod of the ejector.", self.ejector(), 0.3, axis)
		mesh("screw", "A screw of the frame.", self.screw(), 0.2)
		mesh("latch", "Thumb latch of the drum.", self.latch(), 0.3)
		mesh("hammer", "Hammer with its spur, fallen.", self.hammer_shape(), 0.3, hammer)
		mesh("trigger", "Trigger.", self.trigger_shape(), 0.3, trigger)
		mesh("lockwork", "Studs, rebound slide with its spring, hand and drum stop.", self.pins(), 0.3, simplify=0.02, shading=6.0)
		mesh("mainspring", "Leaf spring of the hammer.", self.mainspring(), 0.25, simplify=0.02, shading=3.0)
		mesh("grip", "Walnut, in the coordinates of the grip.", self.straight(self.wood()), 0.45, uv=0.06)
		mesh("grip-checkered", "The checkered parts of the grip, in its coordinates.", self.straight(self.checkers()), 0.5, uv=0.015)
		mesh("grip-cut", "Walnut, left half.", self.straight(both(self.wood(), left)), 0.45, uv=0.06)
		mesh("grip-face", "Walnut, the face where it was cut.", self.straight(both(self.wood(), layer)), 0.45)
		mesh("grip-checkered-cut", "The checkered part, left.", self.straight(both(self.checkers(), left)), 0.5, uv=0.015)
		mesh("grip-screw", "A slotted screw.", self.grip_screw(), 0.25)

		def tree(name: str, open_: bool) -> Any:
			part: str = "-cut" if open_ else ""

			def halves(node: str, mesh_: str, material: str, at: Vector = ZERO, turn: float = 0.0) -> Any:
				"""A part as it is, or its left half with a painted face."""
				whole_: Any = Node(node, at, done[mesh_ + part], material, turn)
				return whole_.add(Node(node + "Face", at, done[mesh_ + "-face"], "cut-face.rmat")) if open_ else whole_

			frame: Any = halves("Frame", "frame", "stainless.rmat").add(
				halves("Grip", "grip", "walnut.rmat", self.grip, -self.lean),
				Node("Checkering", self.grip, done["grip-checkered" + part], "walnut-checkered.rmat", -self.lean),
				Node("RearSight", mesh=done["rear-sight" + part], material="dark-steel.rmat"),
				Node("Latch", mesh=done["latch"], material="stainless.rmat"),
				Node("GripScrewLeft", (-14.6, -46.0, 8.0), done["grip-screw"], "stainless.rmat", half_turn=True))
			if open_:
				frame.add(Node("Lockwork", mesh=done["lockwork"], material="bare-steel.rmat"), Node("Mainspring", mesh=done["mainspring"], material="bare-steel.rmat"))
			else:
				frame.add(Node("GripScrewRight", (14.6, -46.0, 8.0), done["grip-screw"], "stainless.rmat"))
				for i, (y, z) in enumerate(self.screws):
					frame.add(Node(f"Screw{i + 1}", (self.half - 0.05, y, z), done["screw"], "stainless.rmat"))
			barrel: Any = halves("Barrel", "barrel", "stainless.rmat", bore).add(
				Node("FrontSight", mesh=done["front-sight" + part], material="stainless.rmat"),
				Node("FrontInsert", mesh=done["front-insert"], material="sight-red.rmat"))
			crane: Any = Node("Crane", hinge, done["crane"], "stainless.rmat").add(
				halves("Drum", "drum", "stainless.rmat", axis).add(Node("EjectorRod", axis, done["ejector"], "stainless.rmat")),
				# the hands bring cartridges to the rear of the drum
				Node("Magazine", axis).add(Node("GripMagazine", (0.0, self.axis, self.shield + 6.0), turn=QUARTER)))
			return Node(name).add(
				frame, barrel, crane,
				Node("Hammer", hammer, done["hammer"], "magazine-steel.rmat").add(Node("GripSlide", (0.0, 50.0, 1.0))),
				Node("Trigger", trigger, done["trigger"], "magazine-steel.rmat").add(Node("TriggerPoint", (0.0, -10.0, -59.6))),
				Node("Chamber", breech),
				Node("Port", (-14.0, self.axis, self.shield)),
				Node("Muzzle", bore).has("{type: air-gun3d, props: {range: 900}}"),
				Node("GripRight", (0.0, -32.0, 14.0), turn=-self.lean),
				Node("GripLeft", (-3.0, -40.0, 9.0), euler=(-0.3493, -0.4453, 0.1556))).has("{type: firearm3d, props: {firearm: revolver-357}}")

		gun.prefab("revolver-357", "A double action revolver in .357 Magnum for six. It looks along -Z; the origin is where the web of the hand holds it.", tree("Revolver357", False))
		gun.prefab("revolver-357-cutaway", "The same revolver with its right half cut away, as in teaching.", tree("Revolver357Cutaway", True))


def main() -> int:
	parser: argparse.ArgumentParser = argparse.ArgumentParser(description="Writes the shape, mesh, material and prefab files of the revolver in .357 Magnum.",
	                                                          epilog="examples:\n  make-revolver-357.py\n  make-revolver-357.py --check",
	                                                          formatter_class=argparse.RawDescriptionHelpFormatter)
	parser.add_argument("--check", action="store_true", help="write nothing; exit 1 when a file is not what it would write")
	parser.add_argument("--license", action="store_true", help="print the license and exit")
	arguments: argparse.Namespace = parser.parse_args()
	if arguments.license:
		print("AGPL-3.0-or-later")
		return 0
	writer: Writer = Writer()
	write_common(writer)
	Revolver357(mf.Gun(writer, "revolver-357", 0x357)).write()
	return writer.finish(arguments.check)


if __name__ == "__main__":
	sys.exit(main())
