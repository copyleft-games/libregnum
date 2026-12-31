#!/usr/bin/env python3
# make-rifle-556.py - writes the shape, mesh, material and prefab files of the rifle in 5.56 mm
#
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
#     ./make-rifle-556.py            (writes rifle-556/, its prefabs and some of common/)
#     ./make-rifle-556.py --check    (exit 1 when a file is not what it would write)
#
# A picture of a self-loading rifle of the AR-15 pattern for films and games:
# outside, and what a cutaway shows. It has no names or marks on it. The inside
# is drawn so that it looks right, and is not a design of anything.
#
# Frame and units are those of make-firearms.py, whose helpers this uses: it
# looks along -Z, +Y is up, +X is right, the origin is where the web of the
# hand holds the grip, and the numbers are millimetres.

import argparse
import importlib.util
import math
import os
import sys

from types import ModuleType
from typing import Any, Callable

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


base: ModuleType = load("make-firearms")

Shape = dict[str, Any]
Point = tuple[float, float]
Vector = tuple[float, float, float]
Form = Any                      # a shape, or a function that makes it and is told whether the inside will be seen

QUARTER: float = math.pi / 2
WIDE: float = 90.0              # wider than any gun

make = base.make
union = base.union
both = base.both
cut = base.cut
grow = base.grow
mirror = base.mirror
twist = base.twist
block = base.block
rod = base.rod
funnel = base.funnel
capsule = base.capsule
plane = base.plane
prism = base.prism
grooves = base.grooves
coil = base.coil
Node = base.Node


# --- helpers for long guns --------------------------------------------------

class NamedWriter(base.Writer):
	"""Names the script that wrote a file."""

	def __init__(self, script: str) -> None:
		super().__init__()
		self.script: str = script

	def add(self, path: str, comment: str, body: str) -> None:
		super().add(path, comment, body)
		self.files[path] = self.files[path].replace("make-firearms.py", self.script, 1)


def plan(points: list[Point], y: Point, bevel: float = 0.0, corner: float = 0.0) -> Shape:
	"""A convex view from above, points as (z, x), from one y to another."""
	return union(prism([(z, -x) for z, x in points], y, bevel, corner), rot=(0, 0, QUARTER))


def front(points: list[Point], z: Point, bevel: float = 0.0, corner: float = 0.0) -> Shape:
	"""A convex view from the front, points as (x, y), from one z to another."""
	area: float = sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(points, points[1:] + points[:1]))
	s: float = 1.0 if area > 0 else -1.0
	sides: list[Shape] = []
	for a, b in zip(points, points[1:] + points[:1]):
		nx: float = (b[1] - a[1]) * s
		ny: float = (a[0] - b[0]) * s
		sides.append(plane(nx, ny, 0.0, nx * a[0] + ny * a[1]))
	xs: list[float] = [p[0] for p in points]
	ys: list[float] = [p[1] for p in points]
	slab: Shape = block((min(xs) - 4, max(xs) + 4), (min(ys) - 4, max(ys) + 4), z)
	if corner > bevel:
		return both(slab, both(slab, *sides, smooth=corner), smooth=bevel)
	return both(slab, *sides, smooth=bevel)


def rail(top: float, z: Point, first: float, neck: float = 6.0, pitch: float = 10.0) -> Shape:
	"""A rail for sights with its cross slots, the first of them at @first."""
	profile: list[Point] = [(-7.9, top), (7.9, top), (10.6, top - 2.7), (10.6, top - 4.1), (7.8, top - 6.9), (7.8, top - 6.9 - neck),
	                        (-7.8, top - 6.9 - neck), (-7.8, top - 6.9), (-10.6, top - 4.1), (-10.6, top - 2.7)]
	# the profile is not convex: the head, and the neck below it
	head: Shape = front(profile[:5] + profile[7:], z, 0.25)
	stem: Shape = block((-7.8, 7.8), (top - 7.0 - neck, top - 5), z)
	slots: list[Shape] = []
	at: float = first
	while at < z[1] - 4:
		slots.append(block((-WIDE, WIDE), (top - 3.0, top + 5), (at - 2.67, at + 2.67)))
		at += pitch
	return cut(union(head, stem), *slots, smooth=0.3)


def ring(radius: float, inner: float, start: float, end: float, at: Point, round_: float = 0.0) -> Shape:
	return cut(rod("z", radius, start, end, at=at, round_=round_), rod("z", inner, start - 1, end + 1, at=at))


# how hands lie: under a fore-end with the thumb to the muzzle, over a charging handle, behind a
# handle that stands out on the right
UNDER_HAND: Vector = (-QUARTER, 0.0, QUARTER)
OVER_HAND: Vector = (QUARTER, 0.0, -QUARTER)
BEHIND_HAND: Vector = (-QUARTER, QUARTER, 0.0)
SHOOTS: str = "{type: air-gun3d, props: {range: %d}}"


class Model(object):
	"""Parts by name, from which come a whole gun and one that is cut open.

	How a part shows in the cutaway: "cut" is its left half with a painted
	face, "half" the same without the paint, "keep" all of it, "gone" nothing;
	"inside" is seen only there, "opened" too, and is cut."""

	def __init__(self, gun: Any, reach: tuple[Point, Point]) -> None:
		self.gun: Any = gun
		self.reach: tuple[Point, Point] = reach         # (y, z) limits of the gun
		self.parts: list[tuple[str, str, Vector, str, str, str]] = []
		self.meshes: dict[str, str] = {}
		self.lies: dict[str, Vector] = {}               # how hands lie on the empty entities
		self.does: dict[str, str] = {}                  # components of entities

	def shape(self, name: str, comment: str, form: Form, how: str, cell: float, origin: Vector, window: float | None = None, **more: Any) -> None:
		"""With @window only what is behind that z is cut away, the rest stays whole."""
		solid: Callable[[bool], Shape] = form if callable(form) else lambda inside: form
		more.setdefault("simplify", 0.02)
		more.setdefault("shading", 4.0)
		if how not in ("inside", "opened"):
			self.meshes[name] = self.gun.mesh(name, comment, solid(False), cell, origin, **more)
		if how in ("keep", "gone"):
			return
		if how == "inside":
			self.meshes[name] = self.gun.mesh(name, comment, solid(True), cell, origin, **more)
			return
		limit: float = 0.0 if how == "half" else -0.5
		y, z = self.reach
		if window is not None:
			z = (window, z[1])
			left: Shape = cut(solid(True), block((-0.5, WIDE), y, z))
			self.meshes[name + "-cut"] = self.gun.mesh(name + "-cut", comment + " Its rear end is cut open.", left, cell, origin, **more)
		else:
			self.meshes[name + "-cut"] = self.gun.mesh(name + "-cut", comment + " Its left half.", both(solid(True), plane(1, 0, 0, limit)), cell, origin, **more)
		if how != "half":
			self.meshes[name + "-face"] = self.gun.mesh(name + "-face", comment + " The face where it was cut.",
			                                            both(solid(True), block((-0.5, 0.5), y, z)), cell, origin, simplify=0.03, shading=4.0)

	def part(self, node: str, parent: str, mesh: str, comment: str, form: Form, material: str, cell: float = 0.5, origin: Vector = (0.0, 0.0, 0.0),
	         how: str = "cut", **more: Any) -> None:
		self.shape(mesh, comment, form, how, cell, origin, **more)
		self.parts.append((node, parent, origin, mesh, material + ".rmat", how))

	def again(self, node: str, parent: str, mesh: str, material: str, at: Vector, how: str) -> None:
		"""A mesh that was made before, in another place."""
		self.parts.append((node, parent, at, mesh, material + ".rmat", how))

	def empty(self, node: str, parent: str, at: Vector, euler: Vector = (0.0, 0.0, 0.0), component: str = "") -> None:
		self.lies[node] = euler
		if component:
			self.does[node] = component
		self.parts.append((node, parent, at, "", "", "keep"))

	def tree(self, name: str, open_: bool) -> Any:
		root: Any = Node(name).has(f"{{type: firearm3d, props: {{firearm: {self.gun.name}}}}}")
		nodes: dict[str, Any] = {"": root}
		for node, parent, at, mesh, material, how in self.parts:
			if parent not in nodes or (open_ and how == "gone") or (not open_ and how in ("inside", "opened")):
				continue
			halved: bool = open_ and how in ("cut", "half", "opened")
			new: Any = Node(node, at, self.meshes[mesh + ("-cut" if halved else "")] if mesh else "", material, euler=self.lies.get(node, (0.0, 0.0, 0.0)))
			if node in self.does:
				new.has(self.does[node])
			if halved and how != "half":
				new.add(Node(node + "Face", at, self.meshes[mesh + "-face"], "cut-face.rmat"))
			nodes[parent].add(new)
			nodes[node] = new
		return root


def write_common(w: Any) -> None:
	w.material("anodized-black", "Hard anodized aluminium: receivers and handguards of rifles.", base_color=[0.15, 0.153, 0.16, 1], metallic=0.75, roughness=0.48, porosity=0, rain_drops=1)
	w.material("phosphate-black", "Phosphated steel: barrels, bolts and flash hiders of rifles.", base_color=[0.215, 0.215, 0.215, 1], metallic=0.9, roughness=0.48, porosity=0, rain_drops=1)
	w.material("polymer-black", "Moulded polymer: stocks and grips of rifles.", base_color=[0.036, 0.036, 0.038, 1], metallic=0, roughness=0.55, porosity=0, rain_drops=1)
	w.material("magazine-alloy", "Magazines of sheet aluminium with a grey dry film on it.", base_color=[0.215, 0.22, 0.225, 1], metallic=0.8, roughness=0.5, porosity=0, rain_drops=1)


# --- the rifle --------------------------------------------------------------

class Rifle556(object):
	"""Its measures, in millimetres, and its parts."""

	bore: float = 48.0              # height of the bore above the web of the hand
	breech: float = -165.0
	muzzle: float = -673.0          # end of the barrel
	mouth: float = -716.0           # end of the flash hider
	seam: float = 35.3              # between upper and lower receiver
	nose: float = -190.0            # ends of the upper receiver
	rear: float = 10.0
	top: float = 78.5               # of the rail
	guard: Point = (-560.0, -193.0) # handguard
	port: float = -495.0            # of the gas, 330 from the breech
	butt: float = 276.0
	travel: float = 95.0
	hammer: Point = (25.5, -75.0)   # (y, z) of the pins
	trigger: Point = (16.5, -54.0)
	catch: Point = (31.0, -88.0)
	lean: float = math.radians(24)  # of the grip
	middle: Point = (-23.0, 2.0)    # (z, y) at the upper end of its middle line
	bend: float = 330.0             # radius of the middle line of the magazine
	knee: float = -8.0              # height where it begins to bend
	well: float = -127.0            # z of its middle
	sight: float = 113.0            # height of the line of sight
	coils: int = 10                 # pieces of the recoil spring

	def __init__(self, gun: Any) -> None:
		self.model: Model = Model(gun, ((-190.0, 130.0), (-730.0, 300.0)))

	def leaning(self, *shapes: Shape) -> Shape:
		"""Shapes of the grip, x and (h, v) as y and z, put where the grip is."""
		return union(*shapes, loc=(0, self.middle[1], self.middle[0]), rot=(-self.lean, 0, 0))

	def on_grip(self, h: float, v: float) -> Point:
		"""(y, z) of a point of the grip."""
		c: float = math.cos(self.lean)
		s: float = math.sin(self.lean)
		return (self.middle[1] + h * c + v * s, self.middle[0] - h * s + v * c)

	# --- upper receiver ---

	def upper(self, inside: bool) -> Shape:
		b: float = self.bore
		n: float = self.nose
		r: float = self.rear
		long: Point = (n - 4, r + 4)
		ends: list[Shape] = [plane(0, 0, -1, -n), plane(0, 0, 1, r)]
		tube: Shape = both(union(rod("z", 16.9, *long, at=(0, b)), block((-12.9, 12.9), (self.seam, b), long, 0.6), smooth=1.5), *ends, smooth=0.7)
		neck: Shape = block((-8.4, 8.4), (b + 10, self.top - 6.0), (n, r), 0.4)
		collar: Shape = rod("z", 17.6, n, n + 8, at=(0, b), round_=0.8)
		# the wall is thicker round the port, down to the hinge of its cover
		cheek: Shape = block((8, 18.0), (b - 12.0, b + 9.5), (self.breech - 4, -95), 1.2)
		hinge: Shape = rod("z", 2.5, self.breech - 5, -99.5, at=(17.2, b - 11.6), round_=0.6)
		deflector: Shape = both(plan([(-100, 8), (-100, 18.5), (-93, 25.0), (-89.5, 25.0), (-78, 12.0), (-78, 8)], (b - 7.0, b + 13.5), 0.8, 1.2),
		                        plane(0.55, 1, 0, 0.55 * 25.0 + b + 7.0), plane(0.5, -1, 0, 0.5 * 25.0 - b + 1.0), smooth=1.5)
		# the housing of the forward assist runs into the wall towards the front
		assist: Shape = union(rod("z", 7.9, -34, 0, round_=1.0), loc=(19.0, b + 3.4, -27.0), rot=(0, math.radians(14), 0))
		lugs: Shape = union(prism([(-187.5, 40), (-187.5, 25), (-184, 22.5), (-178, 22.5), (-174.5, 25), (-174.5, 40)], (-6.2, 6.2), 0.4),
		                    prism([(-6, 40), (-6, 25), (-3, 22.5), (3, 22.5), (6, 25), (6, 40)], (-6.2, 6.2), 0.4))
		solid: Shape = union(union(tube, neck, cheek, union(deflector, assist, smooth=2.0), smooth=2.2), collar, hinge)
		solid = union(solid, rail(self.top, (n, r), n + 8.0, 5.0))
		if inside:
			solid = union(solid, lugs)
		holes: list[Shape] = [
			rod("z", 12.9, n - 1, r + 1, at=(0, b)),
			# the way of the charging handle, and of the key on the carrier
			block((-5.2, 5.2), (b + 8, b + 18.2), (-168, r + 1)),
			block((-14, 14), (b + 13.6, b + 21.6), (r - 6.0, r + 1), 0.4),
			# open below for magazine and hammer
			block((-11.6, 11.6), (0, b), (-160, -92)),
			block((-9.0, 9.0), (0, b), (-93, r - 14)),
			rod("x", 3.2, -WIDE, WIDE, at=(28.5, -181)),
			rod("x", 3.2, -WIDE, WIDE, at=(28.5, 0)),
		]
		port: Shape = block((9, WIDE), (b - 8.0, b + 7.6), (-158.5, -102.5), 2.6)
		return cut(cut(solid, *holes), port, smooth=0.7)

	def assist_button(self) -> Shape:
		"""The button of the forward assist, round with a notch."""
		b: float = self.bore
		head: Shape = union(rod("z", 6.7, 0.4, 5.2, round_=0.9), rod("z", 4.6, -6, 1))
		head = cut(head, *grooves((0, -5.6, 5.4), (0, 1.6, 0), 8, (20, 0.7, 0.7), (QUARTER / 2, 0, 0)))
		return union(head, loc=(19.0, b + 3.4, -27.0), rot=(0, math.radians(14), 0))

	def cover(self) -> Shape:
		"""The cover of the port as it hangs open, about its hinge."""
		b: float = self.bore
		leaf: Shape = block((17.6, 19.0), (b - 29.5, b - 11.6), (-161.5, -101.0), 0.4)
		rib: Shape = block((16.7, 18.2), (b - 27.0, b - 15.0), (-158.0, -104.5), 0.5)
		latch: Shape = block((15.2, 18), (b - 24.5, b - 19.0), (-135, -127), 0.6)
		knuckles: list[Shape] = [rod("z", 2.1, z, z + 9, at=(18.9, b - 11.6), round_=0.3) for z in (-161, -135.5, -110)]
		return union(leaf, rib, latch, *knuckles, smooth=0.4)

	def charging_handle(self) -> Shape:
		b: float = self.bore
		r: float = self.rear
		cross: Shape = plan([(r + 0.4, -21), (r + 0.4, 21), (r + 5.5, 21.5), (r + 9.5, 12), (r + 9.5, -12), (r + 5.5, -21.5)], (b + 14.0, b + 21.2), 0.9, 1.6)
		cross = cut(cross, *[make("box", size=[0.8, 12, 0.8], loc=(side * (13.4 + 1.5 * i), b + 17.6, r + 0.4), rot=(0, QUARTER / 2, 0)) for side in (-1, 1) for i in range(5)])
		latch: Shape = plan([(r - 9, -16.2), (r + 0.6, -17.5), (r + 6.6, -25.5), (r + 1.0, -25.5), (r - 9, -18.6)], (b + 15.0, b + 20.2), 0.6)
		stem: Shape = cut(block((-4.8, 4.8), (b + 14.0, b + 17.8), (-163, r + 2), 0.4), block((-3.4, 3.4), (b + 5, b + 16.4), (-158, -4)))
		return union(cross, latch, stem)

	# --- lower receiver ---

	def lower(self, inside: bool) -> Shape:
		b: float = self.bore
		s: float = self.seam - 0.15
		w: float = 11.6
		body: Shape = prism([(-100, s), (-100, 4.5), (-52, 4.5), (-18, 3.0), (4, 3.6), (13, 11), (15.5, 20), (15.5, s)], (-w, w), 0.9, 2.5)
		# the web of the hand lies under the hook at the rear
		body = cut(body, rod("x", 15.0, -WIDE, WIDE, at=(-5.5, 11.5)), smooth=1.5)
		tower: Shape = both(union(rod("z", 17.4, 8, 24, at=(0, b)), block((-13, 13), (20, b), (8, 24))),
		                    plane(0, 0, -1, -10.35), plane(0, 0, 1, 20.0), plane(0, -1, 0.9, -(b - 17.5) + 0.9 * 14.5), smooth=0.9)
		well: Shape = prism([(-172.0, s), (-172.0, 14), (-170.0, -24.0), (-90.5, -15.5), (-90.5, s)], (-14.4, 14.4), 1.2, 1.6)
		flare: Shape = prism([(-171.6, -18.5), (-171.2, -25.2), (-89.2, -16.6), (-89.4, -9.8)], (-15.4, 15.4), 1.0, 1.4)
		lug: Shape = prism([(-187.8, s), (-187.8, 25), (-183, 21.2), (-165, 14), (-165, s)], (-12.6, 12.6), 1.0, 2.0)
		solid: Shape = union(union(body, well, smooth=3.0), lug, smooth=2.0)
		solid = union(solid, flare, smooth=1.5)
		solid = union(solid, tower, smooth=1.5)
		# the fence round the button of the magazine, and the shelf of the pins
		fence: Shape = both(cut(rod("x", 11.0, 9, 15.6, at=(16.5, -92.5)), rod("x", 8.4, 0, 20, at=(16.5, -92.5))), plane(0, -0.2, -1, 93.0 - 0.2 * 16.5))
		bead: Shape = capsule((12.0, 28.2, -94), (12.0, 28.2, -82), 1.6)
		solid = union(solid, fence, bead, smooth=1.2)
		solid = union(solid, mirror(rod("x", 5.0, 9, 13.0, at=(28.5, -181), round_=0.7), rod("x", 5.0, 9, 12.7, at=(28.0, 0), round_=0.7)), smooth=0.8)
		holes: list[Shape] = [
			# the well of the magazine, a little wider at its mouth
			block((-11.8, 11.8), (-60, 80), (-158.6, -95.4), 1.0),
			prism([(-161, -40), (-158.6, -15), (-95.4, -8), (-93, -40)], (-13.4, 13.4)),
			# pocket of trigger and hammer
			block((-8.8, 8.8), (10.0, 80), (-90, 6), 1.0),
			block((-3.4, 3.4), (-5, 20), (-67.5, -45)),
			rod("z", 15.0, 5, 40, at=(0, b)),
			block((-6.8, 6.8), (22.0, 80), (-189, -172.5)),
			rod("x", 7.6, 13.0, 40, at=(16.5, -92.5)),
		]
		if inside:
			holes.append(rod("y", 2.2, -10, 12, at=(0, -16)))
		# sunk panels on the sides of the well
		panel: Shape = prism([(-164, 26), (-163, -13.5), (-104, -7.0), (-104, 5), (-110, 26)], (13.75, WIDE), 0.0, 3.0)
		solid = cut(solid, mirror(panel), smooth=0.5)
		return cut(solid, *holes)

	def trigger_guard(self) -> Shape:
		bow: Shape = cut(prism([(-91, -3), (-91, -17), (-84, -21.6), (-58, -21.6), (-42.0, -14.5), (-42.0, -3)], (-5.6, 5.6), 1.0, 4.0),
		                 prism([(-88.6, 10), (-88.6, -14.6), (-82, -18.8), (-59, -18.8), (-44.5, -12.0), (-44.5, 10)], (-WIDE, WIDE), 0.0, 3.0), smooth=0.8)
		ears: Shape = union(prism([(-95.5, -11), (-95.5, -17.5), (-88, -18.5), (-85.5, -14), (-88, -9.5)], (-8.0, 8.0), 0.8, 1.6))
		return union(both(bow, plane(0, 1, 0, -6)), ears, smooth=1.0)

	def fire_controls(self) -> Shape:
		"""Ends of the pins, button of the magazine, selector."""
		w: float = 11.6
		pins: Shape = mirror(rod("x", 2.0, 8, w + 0.25, at=self.hammer, round_=0.3), rod("x", 2.0, 8, w + 0.25, at=self.trigger, round_=0.3))
		cross: Shape = cut(union(rod("x", 3.7, -13.6, 13.5, at=(28.5, -181), round_=0.5), rod("x", 3.7, -13.3, 13.2, at=(28.0, 0), round_=0.5)),
		                   mirror(make("sphere", radius=3.2, loc=(15.4, 28.5, -181)), make("sphere", radius=3.2, loc=(15.1, 28.0, 0))))
		button: Shape = rod("x", 6.6, 9, 15.4, at=(16.5, -92.5), round_=0.9)
		button = cut(button, *grooves((15.5, 11.5, -92.5), (0, 1.45, 0), 8, (0.7, 0.7, 20), (0, 0, QUARTER / 2)))
		drum: Shape = mirror(cut(rod("x", 4.6, 8, w + 0.7, at=(26.5, -31), round_=0.4), block((w + 0.2, 20), (26.1, 26.9), (-34, -28))))
		lever: Shape = union(rod("x", 5.4, -w - 3.6, -w - 0.2, at=(26.5, -31), round_=0.7),
		                     prism([(-31, 30.4), (-31, 22.6), (-50.5, 23.8), (-52, 26.5), (-50.5, 29.2)], (-w - 3.6, -w - 0.5), 0.7, 1.5), smooth=1.0)
		lever = union(lever, block((-w - 6.4, -w - 2), (24.4, 28.6), (-50.5, -40), 1.2), smooth=0.8)
		return union(pins, cross, button, drum, lever)

	def bolt_catch(self) -> Shape:
		"""On the left side above the magazine; about its pin."""
		y, z = self.catch
		paddle: Shape = prism([(z - 9.5, 47), (z - 9.5, 38), (z - 6, 35), (z + 5, 35), (z + 7, 38), (z + 7, 47)], (-18.6, -15.2), 0.8, 2.0)
		paddle = cut(paddle, *grooves((-18.8, 38, z), (0, 1.5, 0), 6, (0.8, 0.8, 40), (0, 0, QUARTER / 2)))
		foot: Shape = prism([(z - 7, 22), (z - 7, 18.5), (z + 3.5, 18.5), (z + 3.5, 22), (z + 1, 38), (z - 5, 38)], (-16.2, -12.0), 0.8, 1.4)
		return union(paddle, foot, rod("z", 2.2, z - 11, z + 8, at=(-14.6, y), round_=0.4), smooth=1.2)

	def trigger_shape(self) -> Shape:
		y, z = self.trigger
		shoe: Shape = prism([(z - 9.5, 13), (z - 9.5, -13.0), (z - 7.0, -14.6), (z - 4.4, -13.6), (z + 2.0, 2), (z + 3, 13)], (-3.2, 3.2), 0.9)
		shoe = cut(shoe, rod("x", 14.0, -WIDE, WIDE, at=(-3.0, z - 19.6)), smooth=0.8)
		deck: Shape = prism([(z - 23, 14.8), (z - 23, 11.6), (z + 21, 11.6), (z + 21, 16), (z + 6, 20.0), (z - 6, 20.0)], (-3.6, 3.6), 0.6)
		return union(shoe, deck, smooth=1.5)

	def hammer_shape(self) -> Shape:
		"""Fallen: its face on the firing pin."""
		y, z = self.hammer
		b: float = self.bore
		hub: Shape = rod("x", 6.0, -5.5, 5.5, at=(y, z), round_=0.4)
		arm: Shape = prism([(z - 5.4, y), (z - 5.4, b + 5.0), (z - 4.0, b + 7.5), (z + 3.5, b + 5.5), (z + 9.0, b - 3.0), (z + 9.0, b - 8.0), (z + 4.4, y)], (-4.4, 4.4), 0.8, 1.2)
		spring: Shape = mirror(union(coil(6.4, 0.75, 1.75, 2, 0.0, (0, 0), 16), rot=(0, QUARTER, 0), loc=(5.6, y, z)))
		return union(cut(union(hub, arm, smooth=2.0), rod("x", 2.0, -7, 7, at=(y, z))), spring)

	# --- barrel ---

	def barrel(self, inside: bool) -> Shape:
		b: float = self.bore
		e: float = self.breech
		m: float = self.muzzle
		solid: Shape = union(
			rod("z", 12.6, e - 26, e + 7.5, at=(0, b), round_=0.4),
			rod("z", 14.6, e - 28.2, e - 25.2, at=(0, b), round_=0.4),
			rod("z", 12.4, e - 66, e - 24, at=(0, b), round_=1.2),
			rod("z", 10.4, self.port - 13, e - 60, at=(0, b), round_=0.6),
			rod("z", 9.3, m + 14, self.port, at=(0, b), round_=0.6),
			rod("z", 6.3, m, m + 16, at=(0, b), round_=0.8))
		solid = union(solid, funnel(10.4, 12.4, e - 74, e - 66, at=(0, b)))
		lugs: list[Shape] = []
		for i in range(8):
			angle: float = QUARTER / 2 * i
			lugs.append(make("box", size=[4.0, 4.2, 9.5], loc=(9.6 * math.sin(angle), b + 9.6 * math.cos(angle), e + 5.5), rot=(0, 0, -angle)))
		holes: list[Shape] = [rod("z", 2.85, m - 1, e, at=(0, b)), funnel(4.2, 2.85, m - 0.1, m + 1.4, at=(0, b)), rod("z", 8.4, e + 0.7, e + 9, at=(0, b))] + lugs
		if inside:
			lands: list[Shape] = [rod("z", 0.9, e - 84, e - 48, at=(2.35 * math.cos(math.pi / 3 * i), 2.35 * math.sin(math.pi / 3 * i))) for i in range(6)]
			holes += [
				union(twist(2 * math.pi / 178, *lands), loc=(0, b, 0)),
				# the chamber: body, shoulder and neck
				funnel(4.55, 4.85, e - 36, e + 1, at=(0, b)), funnel(3.25, 4.55, e - 39.5, e - 36, at=(0, b)), rod("z", 3.25, e - 45, e - 39, at=(0, b)),
				rod("y", 1.2, b, b + 12, at=(0, self.port)),
			]
		return cut(solid, *holes)

	def gas_block(self, inside: bool) -> Shape:
		b: float = self.bore
		p: float = self.port
		body: Shape = union(rod("z", 13.2, p - 11, p + 11, at=(0, b), round_=0.8), block((-5.6, 5.6), (b, b + 17.6), (p - 11, p + 11), 1.0), smooth=1.5)
		body = cut(body, rod("z", 10.4, p - 12, p + 12, at=(0, b)))
		screws: list[Shape] = [cut(rod("y", 2.4, b - 14.0, b - 10.8, at=(0, z), round_=0.3), rod("y", 1.2, b - 15, b - 12.5, at=(0, z))) for z in (p - 5.5, p + 5.5)]
		if inside:
			body = cut(body, rod("y", 1.2, b, b + 13.5, at=(0, p)))
		return union(body, *screws)

	def gas_tube(self, inside: bool) -> Shape:
		b: float = self.bore
		tube: Shape = union(rod("z", 2.3, self.port - 8, self.breech + 11, at=(0, b + 13.6), round_=0.3))
		return cut(tube, rod("z", 1.4, self.port - 5, self.breech + 12, at=(0, b + 13.6)))

	def flash_hider(self, inside: bool) -> Shape:
		b: float = self.bore
		m: float = self.muzzle
		f: float = self.mouth
		washer: Shape = rod("z", 9.8, m + 11.6, m + 14.0, at=(0, b), round_=0.4)
		body: Shape = union(rod("z", 10.9, f, m + 11.4, at=(0, b), round_=1.4))
		flats: Shape = mirror(block((9.4, 20), (b - 20, b + 20), (m + 1.5, m + 9.5)))
		slots: list[Shape] = []
		for i in range(5):
			angle: float = math.radians(-72 + 36 * i)
			slots.append(union(block((-1.6, 1.6), (4, 20), (f + 6.5, m - 6.5), 1.5), loc=(0, b, 0), rot=(0, 0, angle)))
		hole: Shape = union(funnel(7.9, 6.2, f - 0.1, m - 3, at=(0, b)), rod("z", 6.2, m - 4, m + 12, at=(0, b)))
		return union(cut(body, flats, *slots, hole, smooth=0.3), washer)

	def nut(self) -> Shape:
		b: float = self.bore
		n: float = self.nose
		body: Shape = rod("z", 17.4, n - 28, n - 3.4, at=(0, b), round_=0.8)
		return cut(body, rod("z", 12.7, n - 40, n, at=(0, b)))

	def handguard(self, inside: bool) -> Shape:
		b: float = self.bore
		z0, z1 = self.guard
		tube: Shape = rod("z", 21.6, z0, z1, at=(0, b), round_=0.9)
		solid: Shape = union(tube, block((-8.4, 8.4), (b + 12, self.top - 6.6), (z0 + 0.8, z1), 0.4), smooth=2.5)
		clamp: Shape = block((-9.5, 9.5), (b - 24.6, b - 15), (z1 - 32, z1 - 0.6), 1.6)
		solid = union(solid, clamp, smooth=2.0)
		slots: list[Shape] = []
		for row in range(1, 8):
			angle: float = math.pi / 4 * row
			# the slots of one row lie between those of the next
			step: float = 40.0
			shift: float = 0.0 if row % 2 == 0 else 20.0
			at: float = z0 + 30.0 + shift
			while at < z1 - 36:
				slots.append(union(block((-3.5, 3.5), (12, 40), (at - 15.5, at + 15.5), 3.2), loc=(0, b, 0), rot=(0, 0, angle)))
				at += step
		hollow: Shape = rod("z", 18.6, z0 - 1, z1 + 1, at=(0, b))
		return cut(cut(solid, *slots, smooth=0.5), hollow,
		           rod("x", 1.9, 8.2, 20, at=(b - 21.6, z1 - 9)), rod("x", 1.9, 8.2, 20, at=(b - 21.6, z1 - 24)), rod("z", 19.4, z0 - 1, z0 + 1.2, at=(0, b)))

	def guard_rail(self, inside: bool) -> Shape:
		z0, z1 = self.guard
		return rail(self.top, (z0 + 1.5, z1 - 0.3), self.nose + 8.0 - 360.0, -0.5)

	# --- bolt and carrier ---

	def carrier(self, inside: bool) -> Shape:
		"""About the breech face on the axis of the bore."""
		b: float = self.bore
		e: float = self.breech
		r: float = self.rear - 1.5
		body: Shape = both(rod("z", 12.5, e + 9.5, r, at=(0, b), round_=0.8))
		# slimmer in the middle, so that it rides on four rails
		body = cut(body, ring(20, 11.9, e + 86, r - 32, (0, b)), smooth=0.6)
		key: Shape = union(block((-3.9, 3.9), (b + 10, b + 14.6), (e + 38, e + 83), 0.6), rod("z", 3.9, e + 18, e + 56, at=(0, b + 13.6), round_=0.5), smooth=0.8)
		screws: list[Shape] = [cut(rod("y", 2.5, b + 13, b + 17.2, at=(0, z), round_=0.4), rod("y", 1.3, b + 15.6, b + 18, at=(0, z))) for z in (e + 64, e + 75)]
		solid: Shape = union(body, both(key, plane(0, 1, 0, b + 17.5)), *screws)
		holes: list[Shape] = [
			# flats below, the cut that shows the bolt, notches of the forward assist and the holes of the gas
			block((-WIDE, WIDE), (0, b - 10.6), (e, e + 88)),
			block((-5.6, 5.6), (0, b + 5.5), (e + 84, r + 1), 0.8),
			block((-WIDE, WIDE), (0, b - 7.5), (r - 60, r - 34), 2.0),
			rod("z", 2.4, e + 10, e + 38, at=(0, b + 13.6)),
			*grooves((12.0, b + 3.6, e + 62), (0, 0, 2.6), 15, (2.6, 9.0, 1.2), (0, 0, -0.29)),
			rod("x", 1.8, 9, 14, at=(b + 1.0, e + 27)), rod("x", 1.8, 9, 14, at=(b + 1.0, e + 34)),
		]
		if inside:
			holes += [rod("z", 6.9, e, e + 45, at=(0, b)), rod("z", 3.3, e + 40, e + 90, at=(0, b)), rod("z", 9.4, r - 50, r + 1, at=(0, b))]
		else:
			holes += [rod("z", 7.0, e, e + 14, at=(0, b)), rod("z", 9.4, r - 6, r + 1, at=(0, b))]
		return cut(solid, *holes, smooth=0.3)

	def bolt(self) -> Shape:
		"""About the breech face on the axis of the bore, along which it turns."""
		b: float = self.bore
		e: float = self.breech
		teeth: list[Shape] = []
		for i in range(8):
			# the extractor stands where the eighth would be, on the right
			if i == 2:
				continue
			angle: float = QUARTER / 2 * i
			teeth.append(make("box", size=[3.4, 3.8, 6.6], round=0.5, loc=(7.9 * math.sin(angle), b + 7.9 * math.cos(angle), e + 4.2), rot=(0, 0, -angle)))
		body: Shape = union(rod("z", 7.4, e + 0.9, e + 7.6, at=(0, b), round_=0.4), rod("z", 6.6, e + 6, e + 38, at=(0, b), round_=0.4), rod("z", 3.2, e + 36, e + 58, at=(0, b), round_=0.4), *teeth)
		rings: Shape = union(*[rod("z", 6.85, e + 33 + 1.4 * i, e + 34.1 + 1.4 * i, at=(0, b)) for i in range(3)])
		claw: Shape = block((5.4, 9.0), (b - 2.6, b + 2.6), (e + 0.7, e + 22), 0.6)
		dimple: Shape = rod("z", 4.85, e, e + 1.8, at=(0, b))
		eject: Shape = rod("z", 1.2, e + 0.7, e + 3, at=(-3.0, b + 1.0), round_=0.3)
		cam: Shape = rod("y", 3.6, b, b + 11.4, at=(0, e + 24), round_=0.5)
		return union(cut(union(body, rings, claw), dimple, rod("z", 0.95, e - 1, e + 6, at=(0, b))), eject, cam)

	def firing_pin(self) -> Shape:
		b: float = self.bore
		e: float = self.breech
		return union(rod("z", 0.85, e + 1.4, e + 8, at=(0, b), round_=0.3), rod("z", 2.4, e + 58, e + 82, at=(0, b), round_=0.3), rod("z", 3.9, e + 80, e + 84.3, at=(0, b), round_=0.6))

	# --- grip and stock ---

	def grip(self, inside: bool) -> Shape:
		slab: Shape = block((-14.4, 14.4), (-101, 30), (-24.0, 22.0), 11.0)
		form: Shape = both(slab, plane(0, -1, 0, 98.0), smooth=2.5)
		# a ledge below the middle finger, and a tail under the receiver
		ledge: Shape = make("capsule", **{"from": [-5.0, -33.0, -22.5], "to": [5.0, -33.0, -22.5]}, radius=4.2)
		tail: Shape = both(block((-10.8, 10.8), (-14, 30), (4, 38), 5.0), plane(0, -0.75, 1, 25.5), smooth=4.0)
		solid: Shape = form
		solid = union(solid, tail, smooth=8.0)
		solid = union(solid, ledge, smooth=5.0)
		world: Shape = both(self.leaning(solid), plane(0, 1, 0, 3.6), smooth=0.8)
		world = cut(world, rod("x", 15.2, -WIDE, WIDE, at=(-5.5, 11.5)), smooth=9.0)
		# fine lines on front and back, a rough field on each side
		lines: list[Shape] = [make("box", size=[60, 0.9, 0.9], loc=(0, -42.0 - 2.4 * i, side), rot=(QUARTER / 2, 0, 0)) for i in range(21) for side in (-24.0, 22.0)]
		field: Shape = prism([(-13.5, -84), (13.5, -84), (13.5, -26), (3, -16), (-13.5, -22)], (10.0, WIDE), 0.0, 5.0)
		cuts: Shape = both(union(*[make("box", size=[1.1, 160, 1.1], loc=(14.4, -50, 3.2 * i), rot=(turn, 0, 0)) for i in range(-18, 19) for turn in (0.62, -0.62)]), field)
		world = cut(world, self.leaning(*lines), self.leaning(mirror(cuts)))
		if inside:
			world = cut(world, self.leaning(block((-9.6, 9.6), (-110, -22), (-17.5, 17.5), 4.0), rod("y", 4.6, -24, -10, at=(0, 0)), rod("y", 2.6, -12, 40, at=(0, 0))))
		else:
			world = cut(world, self.leaning(block((-9.6, 9.6), (-110, -88), (-17.5, 17.5), 4.0)))
		return world

	def grip_screw(self) -> Shape:
		return self.leaning(union(rod("y", 2.4, -13, 11, at=(0, 0)), rod("y", 4.2, -17, -12, at=(0, 0), round_=0.5)))

	def stock(self, inside: bool) -> Shape:
		b: float = self.bore
		k: float = self.butt
		outline: list[Point] = [(20.3, b + 17.8), (20.3, b - 13.5), (k - 9, b - 111.0), (k - 1, b - 111.0), (k - 1, b + 17.6)]
		side: Shape = prism(outline, (-19.0, 19.0), 0.0, 1.5)
		nose: Shape = funnel(18.0, 13.0, 20.3, 125, at=(0, b))
		# round above like the tube inside, flat on the sides, thinner towards the front
		section: Shape = union(rod("z", 18.6, 0, k + 20, at=(0, b - 0.6)), front([(-18.6, b - 1.5), (18.6, b - 1.5), (16.2, b - 125), (-16.2, b - 125)], (0, k + 20)))
		lower: Shape = both(side, section, smooth=4.5)
		solid: Shape = both(union(lower, nose, smooth=5.0), plane(0, 0, -1, -20.3), plane(0, 0, 1, k - 1), smooth=0.8)
		# a sunk panel on each side, and the web of the sling
		panel: Shape = prism([(112, b - 29), (k - 30, b - 80), (k - 30, b - 27)], (17.0, WIDE), 0.0, 8.0)
		solid = cut(solid, mirror(panel), smooth=1.0)
		holes: list[Shape] = [rod("z", 15.4, 0, k - 14, at=(0, b))]
		if inside:
			holes.append(both(prism([(98, b - 22), (98, b - 29), (k - 14, b - 101), (k + 4, b - 101), (k + 4, b - 22)], (-13.0, 13.0), 0.0, 4.0)))
		return cut(solid, *holes)

	def butt_plate(self) -> Shape:
		b: float = self.bore
		k: float = self.butt
		plate: Shape = both(prism([(k - 1.2, b + 17.2), (k + 3.4, b + 15.6), (k + 4.0, b - 50), (k + 3.4, b - 109), (k - 1.2, b - 110.6)], (-18.2, 18.2), 1.2, 2.5),
		                    front([(-18.2, b), (-12, b + 19), (12, b + 19), (18.2, b), (16.0, b - 112), (-16.0, b - 112)], (k - 10, k + 10), 0.0, 7.0), smooth=0.8)
		lines: list[Shape] = [make("box", size=[60, 1.1, 1.1], loc=(0, b + 11.0 - 3.0 * i, k + 4.0), rot=(QUARTER / 2, 0, 0)) for i in range(40)]
		return cut(plate, *lines)

	def swivel(self) -> Shape:
		b: float = self.bore
		k: float = self.butt
		at: Point = (b - 101.0, k - 26)
		loop: Shape = cut(block((-17, 17), (at[0] - 14.5, at[0]), (at[1] - 1.8, at[1] + 1.8), 1.7), block((-13.4, 13.4), (at[0] - 11, at[0] - 3.6), (at[1] - 9, at[1] + 9), 1.0))
		return union(loop, block((-5.0, 5.0), (at[0] - 3, at[0] + 9), (at[1] - 5, at[1] + 5), 1.5))

	def tube(self, inside: bool) -> Shape:
		b: float = self.bore
		return cut(rod("z", 14.9, 9.5, 262, at=(0, b), round_=0.6), rod("z", 13.2, 0, 258, at=(0, b)))

	def end_plate(self) -> Shape:
		b: float = self.bore
		return cut(union(rod("z", 17.2, 19.9, 21.6, at=(0, b), round_=0.3)), rod("z", 14.8, 10, 30, at=(0, b)))

	def buffer(self) -> Shape:
		b: float = self.bore
		r: float = self.rear - 1.2
		return union(rod("z", 12.6, r, r + 4.2, at=(0, b), round_=0.5), rod("z", 9.0, r + 3, r + 118, at=(0, b), round_=1.0), rod("z", 11.4, r + 118, r + 124, at=(0, b), round_=0.8),
		             rod("z", 8.6, r + 122, r + 140, at=(0, b), round_=1.6))

	# --- sights: they stand up on the rail ---

	def sight_base(self, z0: float, z1: float) -> Shape:
		t: float = self.top
		body: Shape = front([(-13.0, t - 6.6), (13.0, t - 6.6), (13.0, t), (8.8, t + 6.0), (-8.8, t + 6.0), (-13.0, t)], (z0, z1), 0.7)
		body = cut(body, front([(-7.6, t - 12), (7.6, t - 12), (10.8, t - 4.1), (10.8, t - 2.6), (8.0, t + 0.05), (-8.0, t + 0.05), (-10.8, t - 2.6), (-10.8, t - 4.1)], (z0 - 3, z1 + 3)))
		middle: float = (z0 + z1) / 2
		screw: Shape = cut(rod("x", 3.4, 12.6, 15.0, at=(t - 2.8, middle), round_=0.4), block((14.2, 16), (t - 3.3, t - 2.3), (middle - 5, middle + 5)))
		return union(body, screw, rod("x", 2.4, -14.2, -12.6, at=(t - 2.8, middle), round_=0.4))

	def rear_sight(self) -> Shape:
		t: float = self.top
		s: float = self.sight
		z: float = -14.0
		leaf: Shape = front([(-8.0, t + 2), (8.0, t + 2), (8.0, s - 5), (6.4, s + 7.0), (-6.4, s + 7.0), (-8.0, s - 5)], (z - 2.6, z + 2.6), 0.6, 3.0)
		ears: Shape = mirror(prism([(z - 8.0, t + 4), (z + 8.0, t + 4), (z + 4.2, s + 8.5), (z - 4.2, s + 8.5)], (7.6, 9.8), 0.6, 3.0))
		window: Shape = front([(-4.6, t + 11), (4.6, t + 11), (4.6, s - 8), (-4.6, s - 8)], (z - 9, z + 9), 0.0, 2.0)
		body: Shape = cut(union(leaf, ears), window, rod("z", 2.1, z - 9, z + 9, at=(0, s)), funnel(2.1, 5.0, z + 0.4, z + 3.2, at=(0, s)), smooth=0.2)
		drum: Shape = cut(rod("x", 5.4, 9.6, 13.4, at=(t + 9.5, z), round_=0.5), *[make("box", size=[12, 0.9, 0.9], loc=(14.0, t + 9.5 + 5.4 * math.sin(math.pi / 8 * i), z + 5.4 * math.cos(math.pi / 8 * i)), rot=(QUARTER / 2 - math.pi / 8 * i, 0, 0)) for i in range(16)])
		return union(self.sight_base(z - 13.0, z + 13.0), body, drum, rod("x", 2.0, -10.4, -7, at=(t + 9.5, z), round_=0.4))

	def front_sight(self) -> Shape:
		t: float = self.top
		s: float = self.sight
		z: float = self.guard[0] + 16.0
		tower: Shape = cut(prism([(z - 11.0, t + 2), (z + 11.0, t + 2), (z + 5.0, s - 6), (z - 5.0, s - 6)], (-6.6, 6.6), 0.8, 1.5),
		                   front([(-3.4, t + 9), (3.4, t + 9), (3.4, s - 14), (-3.4, s - 14)], (z - 20, z + 20), 0.0, 1.5), smooth=0.4)
		wing: Shape = both(union(block((5.0, 7.0), (s - 12, s + 9.0), (z - 5.0, z + 5.0), 0.6), loc=(0, 0, 0)), plane(0, 0.6, 1, 0.6 * (s + 8) + z + 1.0), plane(0, 0.6, -1, 0.6 * (s + 8) - z + 1.0), smooth=1.0)
		# the wings lean a little outwards
		wings: Shape = mirror(union(union(wing, loc=(-6.0, -s + 10, 0)), rot=(0, 0, -0.16), loc=(6.0, s - 10, 0)))
		post: Shape = union(rod("y", 0.95, s - 8, s, at=(0, z)), rod("y", 3.0, s - 8, s - 5.2, at=(0, z), round_=0.4))
		return union(self.sight_base(z - 13.0, z + 13.0), tower, wings, post)

	# --- magazine ---

	def curved(self, more: float, below: float, above: float) -> Shape:
		"""The outer form of the magazine, straight above and bent below, made larger by @more; from the height @above to @below along its middle."""
		half: float = 30.4 + more
		wide: float = 11.0 + more
		z: float = self.well
		k: float = self.knee
		centre: Point = (k, z - self.bend)
		straight: Shape = block((-wide, wide), (k - 0.01, above), (z - half, z + half))
		angle: float = (k - below) / self.bend
		bent: Shape = both(rod("x", self.bend + half, -wide, wide, at=centre), block((-WIDE, WIDE), (-260, k), (z - 120, z + 60)),
		                   plane(0, -math.cos(angle), -math.sin(angle), -math.cos(angle) * centre[0] - math.sin(angle) * centre[1]))
		bent = cut(bent, rod("x", self.bend - half, -WIDE, WIDE, at=centre))
		return union(straight, bent)

	def on_magazine(self, along: float, across: float) -> Point:
		"""(y, z) of a point @along below the knee and @across to the rear of the middle line."""
		angle: float = max(along, 0.0) / self.bend
		r: float = self.bend + across
		return (self.knee - r * math.sin(angle) + (-min(along, 0.0)), self.well - self.bend + r * math.cos(angle))

	depth: float = -148.0           # height of its floor, counted along the middle line

	def magazine(self) -> Shape:
		b: float = self.bore
		z: float = self.well
		box: Shape = self.curved(0.0, self.depth, b - 11.0)
		corners: Shape = both(box, block((-WIDE, WIDE), (-300, 90), (-400, 0)), smooth=1.5)
		# ribs that are pressed into its sides
		centre: Point = (self.knee, z - self.bend)
		ribs: list[Shape] = []
		for across in (-19.0, 8.0):
			bow: Shape = cut(rod("x", self.bend + across + 4.6, 10.4, 11.9, at=centre), rod("x", self.bend + across - 4.6, 0, 20, at=centre))
			ribs.append(both(bow, block((0, 20), (-126, self.knee - 16), (-400, 0)), smooth=0.8))
		walls: Shape = cut(union(corners, mirror(*ribs), smooth=0.6), self.curved(-0.95, self.depth + 1.0, b + 5))
		# lips above, open in the middle and in front
		lips: Shape = cut(both(self.curved(0.0, 0.0, b - 9.0), plane(0, -1, 0, -(b - 13.0)), plane(0, 0, -1, -(z - 6))), block((-5.4, 5.4), (0, 90), (-300, z + 28.5)))
		open_: Shape = prism([(z - 40, b), (z - 40, b - 20), (z - 12, b - 20), (z - 4, b - 13), (z - 4, b)], (-WIDE, WIDE))
		y0, z0 = self.on_magazine(self.knee - self.depth, 0.0)
		angle: float = (self.knee - self.depth) / self.bend
		floor: Shape = union(block((-12.6, 12.6), (-3.0, 0.6), (-33.0, 33.0), 1.1), loc=(0, y0, z0), rot=(angle, 0, 0))
		return union(cut(walls, open_), lips, floor)

	def follower(self) -> Shape:
		b: float = self.bore
		z: float = self.well
		plate: Shape = union(block((-9.6, 9.6), (b - 24, b - 19.5), (z - 28, z + 28), 1.0), rod("z", 4.6, z - 24, z + 27, at=(-3.2, b - 19.6), round_=1.0), smooth=1.0)
		legs: Shape = union(block((-9.0, 9.0), (b - 44, b - 20), (z - 28, z - 25.5), 0.6), block((-9.0, 9.0), (b - 38, b - 20), (z + 25.5, z + 28), 0.6))
		return union(plate, legs)

	def magazine_spring(self) -> Shape:
		b: float = self.bore
		pieces: list[Shape] = []
		count: int = 18
		last: float = self.knee - self.depth - 2.0
		wire: list[Point] = [self.on_magazine(-(b - 25.0 - self.knee) + (last + b - 25.0 - self.knee) * i / (count - 1), -24.0 if i % 2 else 24.0) for i in range(count)]
		for i, (p, q) in enumerate(zip(wire, wire[1:])):
			for x in (-6.0, 6.0):
				pieces.append(capsule((x, *p), (x, *q), 0.6))
		for p in wire:
			pieces.append(capsule((-6.0, *p), (6.0, *p), 0.6))
		return union(*pieces)

	# --- all together ---

	def write(self) -> None:
		m: Model = self.model
		b: float = self.bore
		breech: Vector = (0.0, b, self.breech)
		well: Vector = (0.0, 0.0, self.well)
		trigger: Vector = (0.0, *self.trigger)
		hammer: Vector = (0.0, *self.hammer)
		catch: Vector = (-14.6, *self.catch)
		alloy: str = "anodized-black"
		steel: str = "phosphate-black"
		plastic: str = "polymer-black"

		m.part("Receiver", "", "lower", "The lower receiver.", self.lower, alloy, 0.45, simplify=0.02, shading=1.5)
		m.part("Upper", "Receiver", "upper", "The upper receiver with its rail, deflector and the housing of the forward assist.", self.upper, alloy, 0.45, simplify=0.02, shading=1.5)
		m.part("ForwardAssist", "Upper", "forward-assist", "Button of the forward assist.", self.assist_button(), steel, 0.35, how="gone")
		m.part("DustCover", "Upper", "dust-cover", "Cover of the port, hanging open.", self.cover(), steel, 0.35, how="gone")
		m.empty("Port", "Upper", (17.0, b, self.breech + 38.0))
		m.part("ChargingHandle", "Upper", "charging-handle", "Charging handle with its latch.", self.charging_handle(), alloy, 0.4, how="keep")
		m.empty("GripSlide", "ChargingHandle", (0.0, b + 17.6, self.rear + 6.0), OVER_HAND)
		m.part("Handguard", "Upper", "handguard", "Handguard with slots and a rail.", self.handguard, alloy, 0.6, simplify=0.03, shading=5.0)
		m.part("GuardRail", "Handguard", "guard-rail", "The rail on the handguard.", self.guard_rail, alloy, 0.5, simplify=0.02, shading=3.0)
		m.empty("GripLeft", "Handguard", (0.0, b - 2.0, -385.0), UNDER_HAND)
		m.part("FrontSight", "Handguard", "front-sight", "Front sight: a post between wings.", self.front_sight(), steel, 0.4, how="half")
		m.part("RearSight", "Upper", "rear-sight", "Rear sight with an aperture.", self.rear_sight(), steel, 0.4, how="half")
		m.part("BarrelNut", "Upper", "barrel-nut", "The nut that holds the barrel.", self.nut(), steel, 0.5, how="cut")
		m.part("TriggerGuard", "Receiver", "trigger-guard", "Trigger guard.", self.trigger_guard(), alloy, 0.4)
		m.part("Controls", "Receiver", "controls", "Ends of the pins, button of the magazine, selector.", self.fire_controls(), steel, 0.35, how="half")
		m.part("Grip", "Receiver", "grip", "Pistol grip.", self.grip, plastic, 0.5, simplify=0.04, shading=7.0)
		m.part("GripScrew", "Grip", "grip-screw", "The screw that holds the grip.", self.grip_screw(), steel, 0.4, how="inside")
		m.empty("GripRight", "Grip", (0.0, *self.on_grip(-46.0, 0.0)), (-self.lean, 0.0, 0.0))
		m.part("Stock", "Receiver", "stock", "Fixed stock.", self.stock, plastic, 0.6, simplify=0.02, shading=1.0)
		m.part("ButtPlate", "Stock", "butt-plate", "Butt plate.", self.butt_plate(), plastic, 0.45)
		m.part("Swivel", "Stock", "swivel", "Loop for a sling.", self.swivel(), steel, 0.45, how="half")
		m.part("EndPlate", "Receiver", "end-plate", "Ring between receiver and stock.", self.end_plate(), steel, 0.4, how="half")
		m.part("BufferTube", "Receiver", "buffer-tube", "The tube in the stock in which buffer and spring move.", self.tube, alloy, 0.5, how="opened")

		m.part("Barrel", "", "barrel", "The barrel, 508 mm.", self.barrel, steel, 0.4, breech, window=self.breech - 72.0, simplify=0.02, shading=4.0)
		m.part("GasBlock", "Barrel", "gas-block", "The block that leads gas from the barrel into the tube.", self.gas_block, steel, 0.4)
		m.part("GasTube", "Barrel", "gas-tube", "The tube for the gas.", self.gas_tube, "bare-steel", 0.35, how="keep")
		m.part("FlashHider", "Barrel", "flash-hider", "Flash hider with five slots.", self.flash_hider, steel, 0.35)

		m.part("BoltCarrier", "", "bolt-carrier", "The carrier of the bolt.", self.carrier, steel, 0.35, breech)
		m.part("Bolt", "BoltCarrier", "bolt", "The bolt, turned by the carrier.", self.bolt(), "bare-steel", 0.3, breech, "keep")
		m.part("FiringPin", "BoltCarrier", "firing-pin", "The firing pin.", self.firing_pin(), "bare-steel", 0.3, breech, "inside")
		m.part("Hammer", "", "hammer", "The hammer, fallen, with its spring.", self.hammer_shape(), steel, 0.35, hammer, "keep", simplify=0.02, shading=6.0)
		m.part("Trigger", "", "trigger", "The trigger.", self.trigger_shape(), steel, 0.35, trigger, "keep")
		m.empty("TriggerPoint", "Trigger", (0.0, -4.5, self.trigger[1] - 5.6))
		m.part("Magazine", "", "magazine", "Magazine for thirty rounds.", self.magazine(), "magazine-alloy", 0.45, well, simplify=0.02, shading=2.0)
		m.part("Follower", "Magazine", "follower", "Follower of the magazine.", self.follower(), "dark-steel", 0.45, well, "keep", simplify=0.03, shading=6.0)
		m.part("MagazineSpring", "Magazine", "magazine-spring", "Spring of the magazine.", self.magazine_spring(), "bare-steel", 0.6, well, "inside", simplify=0.1, shading=40.0)
		y, z = self.on_magazine(self.knee - self.depth, 0.0)
		# the magazine leans the other way there
		m.empty("GripMagazine", "Magazine", (0.0, y, z), ((self.knee - self.depth) / self.bend, 0.0, 0.0))
		m.part("BoltCatch", "", "bolt-catch", "Bolt catch, left.", self.bolt_catch(), steel, 0.35, catch, "keep")

		m.part("Buffer", "", "buffer", "The buffer that the carrier pushes back.", self.buffer(), "bare-steel", 0.4, breech, "inside")
		start: float = self.rear + 3.2
		length: float = 257.6 - start
		pitch: float = length / self.coils / 4
		m.shape("recoil-spring", "Four turns of the recoil spring; there are several of these in a row.", coil(11.8, 0.85, pitch, 4, 0.0, (0, 0), 16), "inside", 0.45, (0.0, 0.0, 0.0), simplify=0.1, shading=40.0)
		for i in range(self.coils):
			m.again(f"Coil{i + 1}", "", "recoil-spring", "bare-steel", (0.0, b, start + length * i / self.coils), "inside")
		m.empty("Chamber", "", breech)
		m.empty("Muzzle", "", (0.0, b, self.mouth), component=SHOOTS % 1500)

		m.gun.prefab("rifle-556", "A self-loading rifle of the AR-15 pattern in 5.56 mm. It looks along -Z; the origin is where the web of the hand holds it.", m.tree("Rifle556", False))
		m.gun.prefab("rifle-556-cutaway", "The same rifle with its right half cut away, as in teaching.", m.tree("Rifle556Cutaway", True))


def run(title: str, script: str, write: Callable[[Any], None]) -> int:
	parser: argparse.ArgumentParser = argparse.ArgumentParser(description=f"Writes the shape, mesh, material and prefab files of {title}.",
	                                                          epilog=f"examples:\n  {script}\n  {script} --check",
	                                                          formatter_class=argparse.RawDescriptionHelpFormatter)
	parser.add_argument("--check", action="store_true", help="write nothing; exit 1 when a file is not what it would write")
	parser.add_argument("--license", action="store_true", help="print the license and exit")
	arguments: argparse.Namespace = parser.parse_args()
	if arguments.license:
		print("AGPL-3.0-or-later")
		return 0
	writer: NamedWriter = NamedWriter(script)
	write(writer)
	return writer.finish(arguments.check)


def write_all(writer: Any) -> None:
	write_common(writer)
	Rifle556(base.Gun(writer, "rifle-556", 0x5560)).write()


if __name__ == "__main__":
	sys.exit(run("the rifle in 5.56 mm", "make-rifle-556.py", write_all))
