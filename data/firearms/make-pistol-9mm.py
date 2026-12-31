#!/usr/bin/env python3
# make-pistol-9mm.py - writes the shape, mesh, material and prefab files of the pistol in 9x19
#
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# The engine reads the YAML files only and never needs this script; whoever
# changes the form of the gun changes it here and runs
#
#     ./make-pistol-9mm.py            (writes pistol-9mm/, two prefabs and materials in common/)
#     ./make-pistol-9mm.py --check    (exit 1 when a file is not what it would write)
#
# A service pistol of our days as films and games need it: outside, and what a
# cutaway shows. It has no names or marks on it and is after no single maker's.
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
		self.files[path] = self.files[path].replace("make-firearms.py", "make-pistol-9mm.py", 1)


def circle(a: Point, b: Point, c: Point) -> tuple[float, float, float]:
	"""Middle and radius of the circle through three points."""
	d: float = 2 * (a[0] * (b[1] - c[1]) + b[0] * (c[1] - a[1]) + c[0] * (a[1] - b[1]))
	sa, sb, sc = (p[0] * p[0] + p[1] * p[1] for p in (a, b, c))
	x: float = (sa * (b[1] - c[1]) + sb * (c[1] - a[1]) + sc * (a[1] - b[1])) / d
	y: float = (sa * (c[0] - b[0]) + sb * (a[0] - c[0]) + sc * (b[0] - a[0])) / d
	return x, y, math.hypot(a[0] - x, a[1] - y)


def write_common(w: Writer) -> None:
	w.material("nitrided", "Steel with a black nitrided skin: slides of service pistols.", base_color=[0.185, 0.186, 0.192, 1], metallic=1, roughness=0.46, porosity=0,
	           rain_drops=1)
	w.material("sight-white", "White paint in the dots of sights.", base_color=[0.86, 0.87, 0.84, 1], metallic=0, roughness=0.45, porosity=0)
	# The pictures of these two are baked from the .texture.yaml files below, after a change of them again:
	#   lrgeditorctl texture bake firearms/common/gun-polymer.texture.yaml OUT name=gun-polymer size=512 --wait
	for name in ("gun-polymer", "gun-polymer-grip"):
		w.material(name, f"Its pictures are baked from {name}.texture.yaml.", metallic=1, roughness=1, porosity=0,
		           textures={"albedo": f"{name}-albedo.png", "normal": f"{name}-normal.png", "orm": f"{name}-orm.png"})
	w.add("common/gun-polymer.texture.yaml", "Black glass filled polymer as it comes out of an eroded mould; one picture covers 20 mm.", """version: 1
name: gun polymer
seed: 5
height_scale: 0.0011
tileable: true
nodes:
  - {id: here, type: position}
  - {id: grain, type: noise_simplex, params: {seed: 4}, inputs: {position: here.position, scale: 60}}
  - {id: fine, type: noise_simplex, params: {seed: 9}, inputs: {position: here.position, scale: 110}}
  - {id: high, type: lerp, inputs: {a: grain.out, b: fine.out, t: 0.4}}
  - {id: broad, type: fbm, params: {octaves: 3, seed: 8}, inputs: {position: here.position, scale: 3}}
  - {id: rough, type: lerp, inputs: {a: 0.52, b: 0.62, t: broad.out}}
  - {id: tone, type: blend, inputs: {a: "#1c1c1e", b: "#222325", t: high.out}}
  - {id: out, type: pbr_output, inputs: {albedo: tone.out, roughness: rough.out, height: high.out}}""")
	w.add("common/gun-polymer-grip.texture.yaml", "Moulded grip: blunt grains close together; one picture covers 16 mm.", """version: 1
name: gun polymer grip
seed: 5
height_scale: 0.03
tileable: true
nodes:
  - {id: here, type: position}
  - {id: grains, type: cellular, params: {seed: 3}, inputs: {position: here.position, scale: 21, jitter: 0.5}}
  - {id: high, type: smoothstep, inputs: {edge0: 0.03, edge1: 0.42, x: grains.edge}}
  - {id: tone, type: blend, inputs: {a: "#0f0f10", b: "#262728", t: high.out}}
  - {id: rough, type: lerp, inputs: {a: 0.8, b: 0.56, t: high.out}}
  - {id: out, type: pbr_output, inputs: {albedo: tone.out, roughness: rough.out, height: high.out}}""")


class Pistol9mm(object):
	"""Its measures, in millimetres, and its parts."""

	bore: float = 29.0              # height of the bore above the web of the hand
	muzzle: float = -174.0
	breech: float = -72.0
	front: float = -172.8           # ends of the slide
	rear: float = 4.5
	top: float = 39.2
	half: float = 12.75             # half the width of the slide
	seam: float = 16.5              # between slide and frame
	spring: float = 16.6            # height of the axis of the recoil spring
	dust: float = -162.0            # front end of the frame
	lean: float = math.radians(20)  # of the grip
	middle: Point = (-41.3, -4.0)   # (z, y) on the middle line of the magazine
	depth: float = 16.4             # half of the magazine from front to rear
	wide: float = 11.1              # and across
	grip: float = 14.7              # half the width of the grip
	back: tuple[Point, Point, Point] = ((-6.0, 38.0), (-42.0, 33.8), (-79.0, 25.4))       # (h, v) on the back strap
	pivot: Point = (10.0, -80.0)    # (y, z) of the pin of the trigger
	stop: Point = (12.6, -86.0)     # and of the slide stop
	lever: Point = (10.6, -103.0)   # and of the takedown lever
	shown: float = 45.0             # height of the sights
	turns: int = 5                  # pieces of the recoil spring
	ends: Point = (-168.0, -103.6)  # of the recoil spring

	def __init__(self, gun: Any) -> None:
		self.gun: Any = gun

	# the grip has coordinates of its own: h up along it, v to the rear

	def world(self, h: float, v: float) -> Point:
		"""(z, y) of a point of the grip."""
		c: float = math.cos(self.lean)
		s: float = math.sin(self.lean)
		return (self.middle[0] - h * s + v * c, self.middle[1] + h * c + v * s)

	def leaning(self, *shapes: Shape) -> Shape:
		return union(*shapes, loc=(0, self.middle[1], self.middle[0]), rot=(-self.lean, 0, 0))

	# slide

	def facets(self, less: float = 0.0) -> list[Shape]:
		"""The slopes beside the flat top of the slide, on both sides."""
		return [plane(side * 7.2, 5.25, 0, 7.2 * self.half + 5.25 * 32.0 - less * 8.9) for side in (-1, 1)]

	def slide(self, inside: bool) -> Shape:
		b: float = self.bore
		w: float = self.half
		f: float = self.front
		bar: Shape = block((-w, w), (self.seam + 0.06, self.top), (f - 6, self.rear + 6))
		nose: list[Shape] = [plane(0, 6.8, -5.2, 6.8 * self.top - 5.2 * (f + 6.8)), plane(0, 0, -1, -f), plane(0, 0, 1, self.rear)]
		nose += [plane(side * 12.8, 0, -2.4, 12.8 * w + 2.4 * 158.0) for side in (-1, 1)]
		body: Shape = both(bar, *self.facets(), *nose, smooth=0.7)
		# below, the end of the recoil spring runs into the frame
		tunnel: Shape = both(rod("z", 6.9, f - 4, self.dust + 4, at=(0, self.spring)), plane(0, 0, -1, -f - 0.5), smooth=0.8)
		solid: Shape = union(body, tunnel, smooth=0.5)
		holes: list[Shape] = [
			rod("z", 7.45, f - 1, -159, at=(0, b)),
			rod("z", 8.9, -160.5, self.breech + 0.1, at=(0, b)),
			block((-8.9, 8.9), (0, b), (-160.5, self.breech + 0.1)),
			rod("z", 3.2, f - 1, -160, at=(0, self.spring)),
			rod("z", 5.6, f + 3.4, self.dust + 5, at=(0, self.spring)),
			block((-10.0, 10.0), (0, 22.6), (self.breech - 1, self.rear - 3.5)),
			# it runs on the rails of the frame
			block((-11.3, 11.3), (18.0, 19.8), (-150, self.rear - 3.5)),
			# notch of the slide stop
			mirror(block((8.0, WIDE), (self.seam - 3, 19.4), (-112.0, -106.0), 0.5)),
			# bed of the plate behind
			block((-8.7, 8.7), (19.4, 36.4), (self.rear - 0.5, self.rear + 1)),
			# bed of the extractor
			block((10.9, WIDE), (b - 3.2, b + 2.4), (self.breech - 1, self.breech + 30.3), 0.3),
		]
		# wide serrations, leaning with the grip, behind and in front
		for first, count in ((-23.5, 8), (-157.5, 5)):
			holes.append(mirror(*grooves((w + 0.1, 25.0, first), (0, 0, 3.3), count, (1.5, 12.6, 1.7), (-0.16, 0, 0))))
		if inside:
			holes.append(rod("z", 4.1, self.breech + 6, self.rear + 1, at=(0, b)))
			holes.append(rod("z", 1.2, self.breech - 1, self.breech + 8, at=(0, b)))
			holes.append(block((-2.2, 2.2), (20, b), (-34, -6)))
		port: Shape = block((-8.7, WIDE), (b - 3.6, WIDE), (self.breech - 33.0, self.breech + 0.4), 0.8)
		return cut(cut(solid, *holes), port, smooth=0.5)

	def fittings(self) -> Shape:
		"""The extractor, and the plate at the rear end of the slide."""
		b: float = self.bore
		e: float = self.breech
		arm: Shape = block((10.0, self.half - 0.1), (b - 2.8, b + 2.0), (e + 0.9, e + 29.9), 0.5)
		arm = cut(arm, block((self.half - 0.7, WIDE), (b - 5, b + 5), (e + 21.0, e + 22.2), 0.2))
		claw: Shape = block((7.6, self.half - 0.6), (b - 2.4, b + 1.6), (e - 2.2, e + 3), 0.5)
		plate: Shape = block((-8.5, 8.5), (19.6, 36.2), (self.rear - 1.2, self.rear - 0.02), 0.35)
		plate = cut(plate, rod("z", 1.5, self.rear - 0.5, self.rear + 1, at=(0, 27.6)), *grooves((0, 21.6, self.rear), (0, 1.2, 0), 3, (13.0, 0.5, 0.5), (QUARTER / 2, 0, 0)))
		return union(arm, claw, plate)

	def sights(self) -> Shape:
		t: float = self.top
		s: float = self.shown
		front: Shape = prism([(-165.5, t - 0.1), (-165.5, t + 0.8), (-160.5, s - 0.3), (-157.6, s), (-157.2, t - 0.1)], (-1.75, 1.75), 0.3)
		rear: Shape = prism([(-17.0, t - 0.1), (-17.0, t + 0.6), (-8.0, s), (-2.8, s), (-2.2, t - 0.1)], (-11.0, 11.0), 0.5)
		rear = both(rear, *[plane(side * 3.2, 1.6, 0, 3.2 * 10.4 + 1.6 * t) for side in (-1, 1)], smooth=0.5)
		rear = cut(rear, block((-1.9, 1.9), (s - 3.4, 60), (-30, 5)), rod("x", 3.4, -WIDE, WIDE, at=(s + 1.2, -13.8)))
		screw: Shape = rod("y", 1.6, t, t + 1.9, at=(0, -13.0))
		return union(front, rear, screw)

	def dots(self) -> Shape:
		s: float = self.shown
		parts: list[Shape] = [rod("z", 1.25, -158.0, -157.35, at=(0, s - 2.0))]
		parts += [rod("z", 1.05, -3.6, -2.62, at=(x, s - 2.0)) for x in (-4.6, 4.6)]
		return union(*parts)

	# barrel

	def barrel(self) -> Shape:
		b: float = self.bore
		m: float = self.muzzle
		e: float = self.breech
		tube: Shape = rod("z", 7.15, m, -100, at=(0, b), round_=0.5)
		hood: Shape = both(block((-8.35, 8.35), (b - 8.3, self.top - 0.15), (e - 32.7, e - 0.1)), *self.facets(0.15), smooth=0.45)
		hood = cut(hood, block((-WIDE, WIDE), (0, b - 0.5), (e - 6.5, e + 1)))
		round_: Shape = rod("z", 8.35, e - 30, e - 1.4, at=(0, b), round_=0.5)
		foot: Shape = prism([(-104.3, 24), (-103.6, 14.6), (-98.5, 11.6), (-90, 11.6), (-83.5, 17), (-80, 24)], (-5.0, 5.0), 0.6)
		foot = cut(foot, block((-WIDE, WIDE), (12.4, 16.4), (-94.0, -80.0), 0.8, rot=(0.35, 0, 0)))
		lands: list[Shape] = []
		for i in range(6):
			angle: float = 2 * math.pi * i / 6
			lands.append(rod("z", 0.75, m - 2, e - 16, at=(4.75 * math.cos(angle), 4.75 * math.sin(angle))))
		rifling: Shape = union(twist(2 * math.pi / 250, *lands), loc=(0, b, 0))
		return cut(union(tube, hood, round_, foot), cut(rod("z", 4.55, m - 1, e - 17, at=(0, b)), rifling), rod("z", 4.95, e - 19.2, e + 1, at=(0, b)),
		           funnel(5.9, 4.4, m - 0.6, m + 0.9, at=(0, b)),
		           # ramp of the cartridges, and room for the claw
		           make("cylinder", radius=5.3, height=18.0, loc=(0, b - 6.0, e + 1.0), rot=(QUARTER + 0.65, 0, 0)),
		           block((7.0, 12), (b - 3, b + 2.2), (e - 3.2, e + 1)))

	# frame

	def grip_block(self) -> Shape:
		"""The outer form of the grip, in its own coordinates."""
		w: float = self.grip
		slab: Shape = both(block((-w, w), (-95, 45), (-50, 60)),
		                   *[plane(side * 60, 2.4, 0, 60 * (w - 0.9) + 2.4 * -10) for side in (-1, 1)], smooth=6.0)
		h, v, radius = circle(*self.back)
		front: Shape = both(slab, plane(0, 0, -1, self.depth + 3.1), smooth=11.0)
		return both(front, rod("x", radius, -WIDE, WIDE, at=(h, v)), smooth=13.0)

	def field(self) -> Shape:
		"""Where the grip is rough: both sides, the front and the back strap."""
		sides: Shape = prism([(-10.5, -73.5), (21.5, -73.5), (24.5, -48.0), (25.0, -24.0), (17.0, -9.0), (-10.5, -21.0)], (-WIDE, WIDE), 0.0, 3.0)
		sides = cut(sides, block((-9.0, 9.0), (-100, 60), (-60, 60)))
		straps: Shape = union(block((-7.4, 7.4), (-73.5, -29.0), (-60, 0), 1.5), block((-7.6, 7.6), (-73.5, -22.0), (0, 60), 1.5))
		return union(sides, straps)

	def frame_solid(self) -> Shape:
		s: float = self.seam
		w: float = 12.7
		cover: Shape = both(block((-11.9, 11.9), (2.6, s + 20), (self.dust - 20, -70)), plane(0, 0, -1, -self.dust), plane(0, -6, -5, 5 * 159.0 - 6 * 2.6),
		                    *[plane(side * 12.8, 0, -2.4, 12.8 * 12.4 + 2.4 * 150.0) for side in (-1, 1)], smooth=1.0)
		upper: Shape = both(block((-w, w), (1.4, s + 20), (-116.0, 20)), plane(0, 0, 1, 3.9), plane(0, -4, -9, 9 * 114.0 - 4 * 3.0), smooth=2.2)
		upper = both(upper, plane(0, -11, 9.5, 11 * 5.2 + 9.5 * -14.0), smooth=2.0)
		# rail for a lamp
		rail: list[Shape] = [mirror(block((8.9, WIDE), (5.9, 8.6), (self.dust - 2, -119.0)),
		                            make("box", size=[4.0, 4.0, 60.0], loc=(12.6, 7.2, self.dust + 13.0), rot=(0, 0, QUARTER / 2)))]
		rail += [block((-WIDE, WIDE), (0, 5.2), (z - 2.65, z + 2.65)) for z in (-151.0, -141.0, -131.0)]
		cover = cut(cover, *rail, smooth=0.35)
		guard: Shape = cut(prism([(-114.5, 8), (-114.5, -14), (-110.0, -24.6), (-62, -27.6), (-46, -24), (-46, 8)], (-5.6, 5.6), 2.4, 7.0),
		                   prism([(-107.6, 1.8), (-107.6, -13.0), (-103.0, -19.6), (-66.0, -22.0), (-57.5, -17.5), (-61.0, 1.8)], (-WIDE, WIDE), 0, 6.5), smooth=2.2)
		# a rough front of the guard for the other hand
		guard = cut(guard, *grooves((0, -14.6, -114.3), (0, 2.1, 0), 7, (8.0, 0.9, 0.9), (QUARTER / 2, 0, 0)))
		grip: Shape = both(self.leaning(self.grip_block()), plane(0, 1, 0, 24.0))
		tang: Shape = both(prism([(-26, 14.8), (3, 14.8), (10.4, 13.4), (12.2, 10.8), (10.6, 8.2), (1.0, 3.4), (-9, -5), (-26, -9)], (-11.6, 11.6), 2.2, 3.0),
		                   union(rod("y", 11.6, -30, 30, at=(0, 0.4)), block((-11.6, 11.6), (-30, 30), (-40, 0.4))), smooth=2.5)
		handle: Shape = union(grip, tang, smooth=7.0)
		solid: Shape = union(cover, union(upper, union(guard, handle, smooth=5.0), smooth=5.0), smooth=0.8)
		solid = both(solid, plane(0, 1, 0, s))
		# the foot of the grip is cut square to it, and open where the magazine comes in
		foot: Shape = both(solid, self.leaning(plane(0, -1, 0, 79.6)), smooth=1.0)
		# a shelf for the thumb
		return cut(foot, mirror(make("ellipsoid", radii=[3.0, 6.5, 15.0], loc=(15.6, 3.0, -38.0))), smooth=2.0)

	def well(self, more: float, h: Point) -> Shape:
		"""The outer form of the magazine, made larger by @more."""
		box: Shape = block((-self.wide - more, self.wide + more), h, (-60, 60))
		return both(both(box, plane(0, 0, -1, self.depth + more), smooth=8.0), plane(0, 0, 1, self.depth + more), smooth=4.0)

	def button(self) -> Point:
		z, y = self.world(1.0, -14.6)
		return (y, z)

	def holes(self, inside: bool) -> list[Shape]:
		s: float = self.seam
		by, bz = self.button()
		holes: list[Shape] = [
			rod("z", 7.3, self.dust - 1, -104.6, at=(0, self.spring)),
			block((-9.6, 9.6), (4.6, 40), (-104.8, -2.5), 0.4),
			block((-10.6, 10.6), (s - 1.6, 40), (-150, -2.5)),
			self.leaning(self.well(0.3, (-95, 60))),
			self.leaning(self.well(1.0, (-95, -78.2))),
			block((-4.5, 4.5), (-3, 8), (-87.0, -62.0), 0.5),
			mirror(rod("x", 5.0, 11.0, WIDE, at=(by, bz))),
			rod("x", 4.1, -WIDE, WIDE, at=(by, bz)),
			rod("x", 3.1, -WIDE, 0, at=self.lever),
			mirror(rod("x", 1.7, 5, WIDE, at=(8.0, -13.0)), rod("x", 1.9, 5, WIDE, at=self.pivot)),
		]
		if inside:
			h, v, radius = circle(*self.back)
			holes.append(self.leaning(both(block((-9.0, 9.0), (-74.0, -14.0), (self.depth + 3.4, 60), 1.0), rod("x", radius - 4.0, -WIDE, WIDE, at=(h, v)), smooth=1.5)))
			holes.append(block((-8.0, 8.0), (-8.0, 12.0), (-21.0, -5.5), 1.0))
		return holes

	def frame_mesh(self, inside: bool) -> Shape:
		rough: Shape = self.leaning(cut(self.field(), grow(-0.9, self.grip_block())))
		return cut(cut(self.frame_solid(), *self.holes(inside)), rough, smooth=0.25)

	def grip_field(self) -> Shape:
		"""In the coordinates of the grip."""
		return cut(both(grow(-0.12, self.grip_block()), self.field()), grow(-1.0, self.grip_block()))

	def rails(self) -> Shape:
		"""Steel in the frame that the slide runs on, and the locking block under the barrel."""
		s: float = self.seam
		rail: Shape = union(block((8.9, 9.9), (6, 19.6), (0, 14)), block((8.9, 11.0), (18.2, 19.6), (0, 14)))
		parts: list[Shape] = [mirror(union(rail, loc=(0, 0, z))) for z in (-98.0, -20.0)]
		lock: Shape = prism([(-101.5, 5.0), (-101.5, s - 6.2), (-98.0, s - 6.2), (-90.0, s - 1.2), (-85.0, s - 1.2), (-85.0, 5.0)], (-8.6, 8.6), 0.4)
		return union(*parts, lock)

	# controls

	def pins(self) -> Shape:
		w: float = 12.75
		return mirror(rod("x", 1.6, 9, w + 0.1, at=(8.0, -13.0), round_=0.25), rod("x", 1.8, 9, w + 0.1, at=self.pivot, round_=0.25))

	def magazine_button(self) -> Shape:
		y, z = self.button()
		body: Shape = rod("x", 3.9, -14.2, 14.2, at=(y, z), round_=0.7)
		lines: list[Shape] = []
		for side in (-1, 1):
			lines += grooves((side * 14.3, y - 2.6, z), (0, 1.3, 0), 5, (0.6, 0.6, 12), (0, 0, QUARTER / 2))
		return cut(body, *lines)

	def slide_stop(self) -> Shape:
		y, z = self.stop
		w: float = 12.8
		arm: Shape = prism([(z - 2.6, y - 1.6), (z - 2.6, y + 2.0), (z + 6, 15.6), (-49.0, 15.6), (-49.0, 13.0), (z + 8, y - 1.6)], (w, w + 1.1), 0.35, 1.2)
		pad: Shape = prism([(-62.0, 13.2), (-60.0, 15.9), (-49.0, 15.9), (-48.0, 14.6), (-49.5, 12.8), (-60.0, 12.6)], (w, w + 2.6), 0.6, 1.2)
		pad = cut(pad, *grooves((w + 2.7, 16.0, -59.0), (0, 0, 1.5), 7, (0.9, 12, 0.9), (0, QUARTER / 2, 0)))
		lug: Shape = block((9.7, w + 0.6), (13.4, 16.3), (-66.4, -62.4), 0.3)
		return mirror(union(arm, pad, lug))

	def takedown(self) -> Shape:
		y, z = self.lever
		w: float = 12.8
		arm: Shape = prism([(z - 3.8, y - 3.8), (z - 3.8, y + 3.8), (z + 4, y + 3.4), (z + 13.5, y + 1.2), (z + 13.5, y - 2.6), (z + 4, y - 3.8)], (-w - 1.9, -w + 0.1), 0.5, 2.0)
		return cut(union(rod("x", 2.9, -w - 1, 9, at=(y, z), round_=0.3), arm), *grooves((-w - 2.0, y - 1.0, z + 7.4), (0, 0, 1.6), 4, (0.8, 12, 0.8), (0, QUARTER / 2, 0)))

	def trigger(self) -> Shape:
		y, z = self.pivot
		shoe: Shape = prism([(-84.5, -15.4), (-84.5, y + 3.0), (z + 9.0, y + 3.0), (-67.5, 0.0), (-73.6, -14.6), (-76.0, -16.8), (-81.0, -16.8)], (-3.9, 3.9), 0.9, 1.2)
		shoe = cut(shoe, rod("x", 17.0, -WIDE, WIDE, at=(-5.0, -94.2)), smooth=0.7)
		return cut(shoe, block((-1.35, 1.35), (-10.6, 3.5), (-90, -72.5), 0.2))

	def blade(self) -> Shape:
		"""The safety in the middle of the trigger."""
		form: Shape = prism([(-82.4, -9.8), (-80.8, 3.0), (-73.0, 3.0), (-73.0, -8.0), (-77.0, -10.4)], (-1.1, 1.1), 0.35)
		return cut(form, rod("x", 17.0, -WIDE, WIDE, at=(-4.4, -95.5)), smooth=0.3)

	# magazine

	def lips(self) -> list[Shape]:
		"""It narrows from two rows to one."""
		return [plane(side * 15.0, 4.2, 0, 15.0 * self.wide + 4.2 * 8.0) for side in (-1, 1)]

	def magazine(self) -> Shape:
		tube: Shape = both(self.well(0.0, (-80.5, 60)), *self.lips(), smooth=1.2)
		hollow: Shape = both(self.well(-0.9, (-79.0, 61)), *[grow(-0.9, one) for one in self.lips()])
		dots: list[Shape] = [rod("z", 1.4, 5, 40, at=(x, -62.0 + 9.5 * i + (4.7 if x > 0 else 0))) for i in range(7) for x in (-5.0, 5.0)]
		catch: Shape = block((8.0, WIDE), (-3.6, 2.4), (-self.depth - 2, -self.depth + 6.4))
		box: Shape = both(self.leaning(cut(tube, hollow, *dots, mirror(catch))), plane(0, 1, 0, 24.0))
		box = cut(box, block((-WIDE, WIDE), (19.0, 40), (-90, -58.0)), smooth=0.4)
		over: Shape = both(self.leaning(cut(tube, block((-4.0, 4.0), (-90, 80), (-30, self.depth - 2)))), block((-9, 9), (22.8, 24.0), (-80, 0)), plane(0, 0, -1, 55.0))
		return union(box, over)

	def floor(self) -> Shape:
		"""The foot of the magazine, in the coordinates of the grip."""
		base: Shape = both(block((-14.0, 14.0), (-88.4, -80.2), (-40, 40)), plane(0, 0, -1, 21.4), plane(0, 0, 1, 23.0),
		                   plane(0, -5, 1.5, 5 * 88.4 + 1.5 * 15.0), smooth=1.6)
		return cut(base, mirror(make("box", size=[1.0, 1.0, 26.0], loc=(14.0, -84.2, 0), rot=(0, 0, QUARTER / 2))))

	def follower(self) -> Shape:
		"""Polymer, in the coordinates of the grip."""
		top: Shape = prism([(-14.6, 14.8), (-13.0, 17.6), (13.6, 23.0), (14.4, 20.4), (14.4, 8.0), (-14.6, 6.0)], (-6.4, 6.4), 0.7)
		return cut(top, block((-5.0, 5.0), (0, 12.5), (-12.5, 12.5), 0.5))

	def feeder(self) -> Shape:
		"""The spring below the follower: flat turns, front to rear and back."""
		wire: list[Vector] = [(0.0, 12.6 - 6.05 * i, -13.4 if i % 2 else 13.4) for i in range(16)]
		parts: list[Shape] = []
		for a, b in zip(wire, wire[1:]):
			for x in (-7.2, 7.2):
				parts.append(capsule((x, a[1], a[2]), (x, b[1], b[2]), 0.6))
		parts += [capsule((-7.2, a[1], a[2]), (7.2, a[1], a[2]), 0.6) for a in wire]
		return union(*parts)

	# what only a cutaway shows

	def striker(self) -> Shape:
		"""Fallen: its tip is in the primer."""
		b: float = self.bore
		e: float = self.breech
		pin: Shape = union(rod("z", 0.85, e - 1.2, e + 10, at=(0, b), round_=0.4), rod("z", 2.0, e + 9, -20, at=(0, b), round_=0.3), rod("z", 3.6, -24, -12, at=(0, b), round_=0.4),
		                   rod("z", 3.4, e + 9, e + 13, at=(0, b), round_=0.4))
		lug: Shape = prism([(-21.0, b), (-21.0, 21.2), (-19.0, 20.4), (-15.5, 20.4), (-14.5, b)], (-1.9, 1.9), 0.3)
		return union(pin, lug)

	def striker_spring(self) -> Shape:
		return coil(3.0, 0.42, 2.35, 13, self.breech + 14.0, (0, self.bore), 12)

	def lockwork(self) -> Shape:
		"""Bar from the trigger, sear, and their springs."""
		bar: Shape = union(capsule((-3.4, 6.2, -76.0), (-6.8, 12.8, -64.0), 1.0), prism([(-65.0, 11.4), (-65.0, 14.0), (-16.0, 14.6), (-16.0, 11.8)], (-7.5, -6.3), 0.3), smooth=0.8)
		hook: Shape = prism([(-24.0, 14.0), (-20.5, 17.6), (-17.5, 17.6), (-15.5, 12.0), (-24.0, 12.0)], (-7.5, -2.5), 0.3)
		sear: Shape = union(rod("x", 2.6, -3.0, 3.0, at=(8.0, -13.0)), prism([(-15.5, 8.0), (-14.6, 20.0), (-12.4, 20.4), (-10.2, 9.0)], (-2.6, 2.6), 0.4),
		                    prism([(-14, 10), (-19.6, 6.4), (-19.6, 4.4), (-13, 5.6)], (-2.6, 2.6), 0.4), smooth=0.7)
		spring: Shape = union(coil(1.5, 0.32, 1.25, 8, 0.0, (0, 0), 10), loc=(0, 4.6, -18.0), rot=(QUARTER, 0, 0))
		house: Shape = block((-7.6, 7.6), (-7.0, -5.6), (-21.0, -6.0), 0.3)
		return union(bar, hook, sear, spring, house)

	def guide(self) -> Shape:
		z: float = self.ends[1]
		return union(rod("z", 5.4, z, z + 1.8, at=(0, self.spring), round_=0.3), rod("z", 2.9, self.front - 0.6, z + 1, at=(0, self.spring), round_=0.6))

	# all together

	def write(self) -> None:
		gun: Any = self.gun
		grip: Vector = (0.0, self.middle[1], self.middle[0])
		breech: Vector = (0.0, self.bore, self.breech)
		muzzle: Vector = (0.0, self.bore, self.muzzle)
		pivot: Vector = (0.0, *self.pivot)
		stop: Vector = (0.0, *self.stop)
		striker: Vector = (0.0, self.bore, -12.0)
		left: Shape = plane(1, 0, 0, -0.5)
		layer: Shape = block((-0.5, 0.5), (-140, 90), (-260, 80))
		done: dict[str, str] = {}

		def mesh(name: str, comment: str, shape: Shape, cell: float, origin: Vector = ZERO, **more: Any) -> None:
			done[name] = gun.mesh(name, comment, shape, cell, origin, **more)

		mesh("sights", "Front and rear sight.", self.sights(), 0.35)
		mesh("sight-dots", "Three dots of white paint.", self.dots(), 0.25)
		mesh("fittings", "The extractor, and the plate at the rear end of the slide.", self.fittings(), 0.3)
		mesh("barrel", "Barrel whose square hood locks into the port, with its foot and rifling.", self.barrel(), 0.35, muzzle, shading=0.7)
		mesh("rails", "Steel rails and locking block of the frame.", self.rails(), 0.4)
		mesh("pins", "Pins of trigger and lockwork.", self.pins(), 0.3)
		mesh("button", "Button of the magazine catch.", self.magazine_button(), 0.3)
		mesh("slide-stop", "Levers of the slide stop, left and right.", self.slide_stop(), 0.35, stop)
		mesh("takedown", "Takedown lever.", self.takedown(), 0.3)
		mesh("trigger", "Trigger.", self.trigger(), 0.3, pivot)
		mesh("trigger-blade", "The safety in the trigger.", self.blade(), 0.25, pivot)
		mesh("follower", "Follower of the magazine, in the coordinates of the grip.", self.follower(), 0.4)
		mesh("magazine-spring", "Spring of the magazine, in the coordinates of the grip.", self.feeder(), 0.35, simplify=0.03, shading=12.0)
		mesh("spring-guide", "Guide rod of the recoil spring.", self.guide(), 0.35)
		length: float = self.ends[1] - self.ends[0]
		mesh("recoil-spring", "Three turns of the recoil spring; a gun has several of these in a row.",
		     coil(4.3, 0.55, length / self.turns / 3, 3, 0.0, (0, 0)), 0.3, simplify=0.03, shading=12.0)
		# whole, the left half of it for the cutaway, and the painted layer where it was cut
		whole: list[tuple[str, str, Any, float, Vector, float]] = [
			("slide", "The slide.", self.slide, 0.4, ZERO, 0.0),
			("frame", "The polymer frame.", self.frame_mesh, 0.45, ZERO, 0.02),
			("magazine", "Magazine for seventeen rounds.", lambda inside: self.magazine(), 0.4, grip, 0.0),
			("magazine-floor", "Foot of the magazine, in the coordinates of the grip.", lambda inside: self.floor(), 0.45, ZERO, 0.02),
		]
		for name, comment, make_, cell, origin, uv in whole:
			mesh(name, comment, make_(False), cell, origin, shading=0.6, uv=uv)
			mesh(f"{name}-cut", comment + " Its left half.", both(make_(True), left), cell, origin, shading=0.6, uv=uv)
			mesh(f"{name}-face", comment + " The face where it was cut.", both(make_(True), layer), cell, origin)
		mesh("grip-field", "The rough parts of the grip, in its coordinates.", self.grip_field(), 0.45, uv=0.016)
		mesh("grip-field-cut", "The rough parts of the grip, left half.", both(self.grip_field(), left), 0.45, uv=0.016)
		half: Shape = plane(1, 0, 0, 0.5)
		mesh("sights-cut", "Front and rear sight, left half.", both(self.sights(), half), 0.35)
		mesh("sight-dots-cut", "What is left of the dots.", both(self.dots(), half), 0.25)
		mesh("fittings-cut", "The plate at the rear end of the slide, left half.", both(self.fittings(), half), 0.3)
		mesh("rails-cut", "Rails and locking block, left half.", both(self.rails(), half), 0.4)
		mesh("pins-cut", "Pins, left half.", both(self.pins(), half), 0.3)
		mesh("button-cut", "Button of the magazine catch, left half.", both(self.magazine_button(), half), 0.3)
		mesh("slide-stop-cut", "Slide stop, left lever.", both(self.slide_stop(), half), 0.35, stop)
		mesh("striker", "Striker, fallen.", self.striker(), 0.25, striker)
		mesh("striker-spring", "Spring of the striker.", self.striker_spring(), 0.3, simplify=0.03, shading=12.0)
		mesh("lockwork", "Trigger bar and sear.", self.lockwork(), 0.35)

		def tree(name: str, open_: bool) -> Any:
			part: str = "-cut" if open_ else ""

			def halves(node: str, mesh_: str, material: str, at: Vector = ZERO, turn: float = 0.0) -> Any:
				"""A part as it is, or its left half with a painted face."""
				whole_: Any = Node(node, at, done[mesh_ + part], material, turn)
				return whole_.add(Node(node + "Face", at, done[mesh_ + "-face"], "cut-face.rmat")) if open_ else whole_

			def place(node: str, h: float, v: float, x: float = 0.0, turn: float = 0.0) -> Any:
				z, y = self.world(h, v)
				return Node(node, (x, y, z), turn=turn)

			slide: Any = halves("Slide", "slide", "nitrided.rmat").add(
				Node("Sights", mesh=done["sights" + part], material="dark-steel.rmat"),
				Node("SightDots", mesh=done["sight-dots" + part], material="sight-white.rmat"),
				Node("Fittings", mesh=done["fittings" + part], material="dark-steel.rmat"),
				Node("Port", (self.half, self.bore + 3.0, self.breech - 12.0)),
				# a left hand lies on it, fingers over the top, thumb to the rear
				Node("GripSlide", (0.0, self.bore, -13.0), turn=QUARTER))
			if open_:
				slide.add(Node("Striker", striker, done["striker"], "bare-steel.rmat"), Node("StrikerSpring", mesh=done["striker-spring"], material="bare-steel.rmat"))
			frame: Any = halves("Frame", "frame", "gun-polymer.rmat").add(
				Node("GripField", grip, done["grip-field" + part], "gun-polymer-grip.rmat", -self.lean),
				Node("Rails", mesh=done["rails" + part], material="bare-steel.rmat"),
				Node("Pins", mesh=done["pins" + part], material="dark-steel.rmat"),
				Node("MagazineButton", mesh=done["button" + part], material="dark-steel.rmat"),
				Node("Takedown", mesh=done["takedown"], material="dark-steel.rmat"),
				Node("SpringGuide", mesh=done["spring-guide"], material="bare-steel.rmat"))
			if open_:
				frame.add(Node("Lockwork", mesh=done["lockwork"], material="bare-steel.rmat"))
			spring: Any = Node("RecoilSpring", (0.0, self.spring, self.ends[0]))
			for i in range(self.turns):
				spring.add(Node(f"Coil{i + 1}", (0.0, self.spring, self.ends[0] + length * i / self.turns), done["recoil-spring"], "bare-steel.rmat"))
			magazine: Any = halves("Magazine", "magazine", "magazine-steel.rmat", grip).add(
				halves("MagazineFloor", "magazine-floor", "gun-polymer.rmat", grip, -self.lean),
				Node("Follower", grip, done["follower"], "gun-polymer.rmat", -self.lean),
				Node("MagazineSpring", grip, done["magazine-spring"], "bare-steel.rmat", -self.lean),
				place("GripMagazine", -80.0, 0.0))
			return Node(name).add(
				frame, slide,
				Node("Barrel", breech).add(Node("Tilt", muzzle, done["barrel"], "bare-steel.rmat")),
				Node("Trigger", pivot, done["trigger"], "gun-polymer.rmat").add(
					Node("TriggerBlade", pivot, done["trigger-blade"], "dark-steel.rmat"),
					Node("TriggerPoint", (0.0, -5.0, -77.2))),
				magazine,
				Node("SlideStop", stop, done["slide-stop" + part], "dark-steel.rmat"),
				spring,
				Node("Chamber", breech),
				Node("Muzzle", muzzle).has("{type: air-gun3d, props: {range: 900}}"),
				Node("GripRight", (0.0, -25.0, -19.5), turn=-self.lean),
				Node("GripLeft", (-3.0, -33.0, -25.0), euler=(-0.3493, -0.4453, 0.1556))).has("{type: firearm3d, props: {firearm: pistol-9mm}}")

		gun.prefab("pistol-9mm", "A service pistol in 9x19 with a polymer frame. It looks along -Z; the origin is where the web of the hand holds it.", tree("Pistol9mm", False))
		gun.prefab("pistol-9mm-cutaway", "The same pistol with its right half cut away, as in teaching.", tree("Pistol9mmCutaway", True))


def main() -> int:
	parser: argparse.ArgumentParser = argparse.ArgumentParser(description="Writes the shape, mesh, material and prefab files of the pistol in 9x19.",
	                                                          epilog="examples:\n  make-pistol-9mm.py\n  make-pistol-9mm.py --check",
	                                                          formatter_class=argparse.RawDescriptionHelpFormatter)
	parser.add_argument("--check", action="store_true", help="write nothing; exit 1 when a file is not what it would write")
	parser.add_argument("--license", action="store_true", help="print the license and exit")
	arguments: argparse.Namespace = parser.parse_args()
	if arguments.license:
		print("AGPL-3.0-or-later")
		return 0
	writer: Writer = Writer()
	write_common(writer)
	Pistol9mm(mf.Gun(writer, "pistol-9mm", 0x900)).write()
	return writer.finish(arguments.check)


if __name__ == "__main__":
	sys.exit(main())
