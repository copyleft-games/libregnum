#!/usr/bin/env python3
# make-rifle-308.py - writes the shape, mesh, material and prefab files of the bolt action rifle
#
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# The engine reads the YAML files only and never needs this script; whoever
# changes the form of the rifle changes it here and runs
#
#     ./make-rifle-308.py            (writes rifle-308/, its prefabs and what long guns share in common/)
#     ./make-rifle-308.py --check    (exit 1 when a file is not what it would write)
#
# A picture of a gun for films and games: outside, and what a cutaway shows.
# It has no names or marks on it.
#
# The frame, the units and most helpers are those of make-firearms.py. The
# first half of this file is what all guns with a wooden stock share;
# make-shotgun-12.py uses it too.

import argparse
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
	old: bool = sys.dont_write_bytecode
	sys.dont_write_bytecode = True
	spec.loader.exec_module(module)
	sys.dont_write_bytecode = old
	return module


base: ModuleType = load("make-firearms")

Shape = dict[str, Any]
Point = tuple[float, float]
Vector = tuple[float, float, float]

QUARTER: float = base.QUARTER
WIDE: float = base.WIDE
union, both, cut, grow, mirror = base.union, base.both, base.cut, base.grow, base.mirror
block, rod, funnel, capsule, horn, plane, prism = base.block, base.rod, base.funnel, base.capsule, base.horn, base.plane, base.prism
make, coil, twist, grooves, flow = base.make, base.coil, base.twist, base.grooves, base.flow


# --- what long guns share -----------------------------------------------------

class LongWriter(base.Writer):
	"""A writer that says which generator a file comes from."""

	def __init__(self, script: str) -> None:
		super().__init__()
		self.script: str = script

	def add(self, path: str, comment: str, body: str) -> None:
		super().add(path, comment, body)
		self.files[path] = self.files[path].replace("make-firearms.py", self.script, 1)


LongNode = base.Node
LongGun = base.Gun


def turned(x: Vector, y: Vector, z: Vector) -> Vector:
	"""The rotation of an entity whose own axes point to @x, @y and @z."""
	if abs(x[2]) > 0.99999:
		# X points along Z: the turn about Z goes into the one about X
		return (math.atan2(-z[1], y[1]), math.copysign(QUARTER, -x[2]), 0.0)
	return (math.atan2(y[2], z[2]), math.asin(-x[2]), math.atan2(x[1], x[0]))


def under(z1: float, y1: float, z2: float, y2: float) -> Shape:
	"""Everything below a line of the side view; z1 < z2."""
	ny: float = z2 - z1
	nz: float = y1 - y2
	return plane(0.0, ny, nz, ny * y1 + nz * z1)


def over(z1: float, y1: float, z2: float, y2: float) -> Shape:
	"""Everything above a line of the side view; z1 < z2."""
	ny: float = z1 - z2
	nz: float = y2 - y1
	return plane(0.0, ny, nz, ny * y1 + nz * z1)


def beside(z1: float, x1: float, z2: float, x2: float, side: float) -> Shape:
	"""Everything between the middle and a line of the top view, on one side."""
	nx: float = z2 - z1
	nz: float = x1 - x2
	return plane(side * nx, 0.0, nz, nx * x1 + nz * z1)


def before(z: float) -> Shape:
	return plane(0, 0, 1, z)


def behind(z: float) -> Shape:
	return plane(0, 0, -1, -z)


def left_half(shape: Shape, edge: float = -0.5) -> Shape:
	return both(shape, plane(1, 0, 0, edge))


def cut_face(shape: Shape) -> Shape:
	return both(shape, block((-0.5, 0.5), (-200, 160), (-900, 320)))


def along(shape: Shape) -> Shape:
	"""A stock lies along Y while its mesh is made, for the grain of the picture runs that way."""
	return union(shape, rot=(QUARTER, 0, 0))


ALONG: float = -QUARTER         # and the turn about X that brings it back

# how hands lie on a long gun: under the fore-end, thumb to the muzzle
UNDER_HAND: Vector = turned((0.0, 1.0, 0.0), (0.0, 0.0, -1.0), (-1.0, 0.0, 0.0))


def leaning_hand(lean: float) -> Vector:
	"""Round a grip whose upper end is @lean radians further in front than straight up."""
	return (-lean, 0.0, 0.0)


def screw(axis: str, radius: float, face: float, inward: float, at: Point, slot: float = 1.0) -> Shape:
	"""The head of a slotted screw whose face lies at @face; @inward is where its shank goes."""
	head: Shape = rod(axis, radius, min(face, face + inward), max(face, face + inward), at=at, round_=0.3)
	depth: Point = (face - 0.7, face + 0.7)
	if axis == "x":
		return cut(head, block(depth, (at[0] - 9, at[0] + 9), (at[1] - slot / 2, at[1] + slot / 2)))
	return cut(head, block((at[0] - 9, at[0] + 9), depth, (at[1] - slot / 2, at[1] + slot / 2)))


def write_long_common(w: LongWriter) -> None:
	"""Materials that guns with a wooden stock need beside those of make-firearms.py."""
	# The pictures are baked from the .texture.yaml file, after a change of it again:
	#   lrgeditorctl texture bake firearms/common/stock-walnut.texture.yaml OUT name=stock-walnut size=1024 --wait
	w.material("stock-walnut", "Walnut of long stocks, oiled and rubbed. Its pictures are baked from stock-walnut.texture.yaml.",
	           metallic=1, roughness=1, clearcoat=0.35, clearcoat_roughness=0.22, porosity=0.15,
	           textures={"albedo": "stock-walnut-albedo.png", "normal": "stock-walnut-normal.png", "orm": "stock-walnut-orm.png"})
	w.material("butt-rubber", "Rubber of butt pads.", base_color=[0.028, 0.027, 0.026, 1], metallic=0, roughness=0.75, porosity=0)
	w.add("common/stock-walnut.texture.yaml", "Walnut with a figure; one picture covers 280 mm, the grain runs along v.", """version: 1
name: walnut of a stock
seed: 11
height_scale: 0.0002
tileable: true
nodes:
  - {id: here, type: position}
  - {id: long, type: transform, inputs: {position: here.position, scale: [1, 0.16, 1]}}
  - {id: bend, type: warp, params: {octaves: 3, seed: 5}, inputs: {position: long.out, amount: 0.16, scale: 1.7}}
  - {id: bands, type: fbm, params: {octaves: 5, seed: 8}, inputs: {position: bend.out, scale: 9}}
  - {id: fine, type: transform, inputs: {position: bend.out, scale: [1, 0.4, 1]}}
  - {id: lines, type: fbm, params: {octaves: 3, seed: 21}, inputs: {position: fine.out, scale: 48}}
  - {id: both, type: lerp, inputs: {a: bands.out, b: lines.out, t: 0.3}}
  - {id: thin, type: transform, inputs: {position: here.position, scale: [1, 0.06, 1]}}
  - {id: pores, type: noise_simplex, params: {seed: 4}, inputs: {position: thin.out, scale: 260}}
  - {id: pore, type: smoothstep, inputs: {edge0: 0.7, edge1: 0.92, x: pores.out}}
  - {id: tone, type: ramp, inputs: {t: both.out}, params: {interpolation: smooth, stops: [{at: 0.28, color: "#1c110b"}, {at: 0.42, color: "#362216"}, {at: 0.55, color: "#4a2f1e"}, {at: 0.68, color: "#573a26"}, {at: 0.8, color: "#2c1a11"}]}}
  - {id: dark, type: lerp, inputs: {a: 1.0, b: 0.55, t: pore.out}}
  - {id: colour, type: mul, inputs: {a: tone.rgb, b: dark.out}}
  - {id: rough, type: lerp, inputs: {a: 0.4, b: 0.62, t: pore.out}}
  - {id: high, type: one_minus, inputs: {in: pore.out}}
  - {id: out, type: pbr_output, inputs: {albedo: colour.out, roughness: rough.out, height: high.out}}""")


class Meshes(object):
	"""Makes the meshes of a gun and remembers their files."""

	def __init__(self, gun: LongGun) -> None:
		self.gun: LongGun = gun
		self.files: dict[str, str] = {}

	def one(self, name: str, comment: str, shape: Shape, cell: float, origin: Vector = (0.0, 0.0, 0.0), **more: Any) -> None:
		self.files[name] = self.gun.mesh(name, comment, shape, cell, origin, **more)

	def cut(self, name: str, comment: str, shape: Shape, cell: float, origin: Vector = (0.0, 0.0, 0.0), **more: Any) -> None:
		"""The left half of a part, and the painted layer where it was cut."""
		self.one(f"{name}-cut", comment + " Its left half.", left_half(shape), cell, origin, **more)
		self.one(f"{name}-face", comment + " The face where it was cut.", cut_face(shape), cell, origin)

	def node(self, open_: bool, node: str, mesh: str, material: str, at: Vector = (0.0, 0.0, 0.0)) -> LongNode:
		"""A part as it is, or its left half with a painted face."""
		if not open_:
			return LongNode(node, at, self.files[mesh], material)
		return LongNode(node, at, self.files[mesh + "-cut"], material).add(LongNode(node + "Face", at, self.files[mesh + "-face"], "cut-face.rmat"))


class Stocked(object):
	"""A gun with a wooden stock and a rubber pad behind it."""

	butt: float = 0.0
	end: float = 0.0
	heel: Point = (0.0, 0.0)

	def stock_form(self, end: float) -> Shape:
		raise NotImplementedError

	def pad(self) -> Shape:
		form: Shape = both(self.stock_form(400), behind(self.butt + 1.4), before(self.end), smooth=1.8)
		# hollow from heel to toe, with fine ridges
		middle: Point = (sum(self.heel) / 2, self.end + 416.5)
		rows: list[Shape] = [block((-WIDE, WIDE), (y - 0.5, y + 0.5), (self.end - 9.0, self.end + 2)) for y in range(int(self.heel[1]) + 4, int(self.heel[0]), 4)]
		lines: Shape = both(union(*rows), rod("x", 421.2, -WIDE, WIDE, at=middle))
		return cut(form, rod("x", 420, -WIDE, WIDE, at=middle), lines, smooth=0.5)

	def spacer(self) -> Shape:
		return grow(-0.3, both(self.stock_form(400), behind(self.butt - 0.3), before(self.butt + 1.8)))


def run(script: str, what: str, fill: Any) -> int:
	"""The command line of a generator; @fill puts the files into a writer."""
	parser: argparse.ArgumentParser = argparse.ArgumentParser(description=f"Writes the shape, mesh, material and prefab files of {what}.",
	                                                          epilog=f"examples:\n  {script}\n  {script} --check",
	                                                          formatter_class=argparse.RawDescriptionHelpFormatter)
	parser.add_argument("--check", action="store_true", help="write nothing; exit 1 when a file is not what it would write")
	parser.add_argument("--license", action="store_true", help="print the license and exit")
	arguments: argparse.Namespace = parser.parse_args()
	if arguments.license:
		print("AGPL-3.0-or-later")
		return 0
	writer: LongWriter = LongWriter(script)
	fill(writer)
	return writer.finish(arguments.check)


# --- the rifle ----------------------------------------------------------------

class Rifle308(Stocked):
	"""Its measures, in millimetres, and its parts."""

	bore: float = 28.0              # height of the bore above the web of the hand
	muzzle: float = -835.0
	breech: float = -225.0
	ring: float = -262.0            # front of the receiver
	port: Point = (-211.0, -137.0)
	bridge: float = -98.0           # rear end of the closed part of the receiver
	butt: float = 254.0             # end of the wood
	end: float = 275.0              # and of the pad
	heel: Point = (4.0, -118.0)     # and its height, from heel to toe
	tube: float = 17.2              # radius of the receiver
	body: float = 8.75              # and of the bolt
	glass: float = 69.0             # height of the axis of the scope
	closed: float = math.radians(-42)       # of the handle of the bolt
	pivot: Vector = (0.0, -11.0, -67.0)     # of the trigger
	box: Vector = (0.0, -22.0, -174.5)      # middle of the bottom of the magazine

	# stock

	def stock_form(self, end: float) -> Shape:
		"""The outer form, without any hole; @end is where it ends."""
		slab: Shape = block((-40, 40), (-160, 40), (-560, 320))
		fore: Shape = both(over(-532, -5, -250, -19.0), over(-300, -20.5, 0, -20.5), smooth=8)
		side: Shape = both(slab, union(fore, over(55, -45, 255, -119), smooth=12))
		grip: Shape = prism([(-47, 0), (-10, -92), (20, -92), (40, -26), (30, 0)], (-40, 40), 0, 0)
		side = union(side, grip, smooth=20)
		top: Shape = union(under(-97, 23.5, 6, -4.0), both(under(17, -7, 46, 12.5), under(38, 10.5, 255, 4.5), smooth=12), smooth=14)
		walls: list[Shape] = []
		for s in (1.0, -1.0):
			walls.append(both(beside(-532, 18.0, -240, 22.3, s), beside(-300, 22.6, 0, 22.6, s),
			                  union(beside(-120, 22.8, -10, 18.2, s), beside(40, 16.8, 255, 20.8, s), smooth=5), smooth=5))
			# the comb is thinner than what is below it
			walls.append(union(plane(s, 0.30, 0, 0.30 * 6 + 12.0), before(34), smooth=14))
		form: Shape = both(side, *walls, top, plane(0, -0.25, -1, 530), smooth=24)
		cap: Shape = union(over(-22, -66.0, 26, -57.0), behind(50), smooth=4)
		return both(both(form, cap, smooth=5), under(-600, 23, 300, 23), before(end), smooth=1.6)

	# checkered fields as (z, y): on the grip and on the fore-end
	fields: list[list[Point]] = [
		[(-40, -13.5), (-21, -56), (15, -50.5), (26, -38), (13, -17), (-14, -7)],
		[(-506, 5), (-488, 14.5), (-336, 14.5), (-306, 5), (-336, -8.5), (-488, -5.5)],
	]

	def field(self, more: float = 0.0) -> Shape:
		return mirror(*[grow(more, prism(points, (9.0, WIDE), 0.0, 3.0)) for points in self.fields])

	def stock(self, inside: bool) -> Shape:
		b: float = self.bore
		form: Shape = cut(self.stock_form(self.butt), self.field(), smooth=0.5)
		holes: list[Shape] = [
			grow(0.9, self.barrel_form()),
			grow(0.15, self.receiver_form()),
			grow(0.12, self.plate()),
			block((-12.6, 12.6), (-60, 30), (-214.5, -134.5), 1.0),
			block((-7.5, 7.5), (-60, 30), (-106, -54), 1.0),
			# room for the handle of the bolt
			union(rod("x", 8.2, 8, WIDE, at=(5.5, -90.5)), block((8, WIDE), (5.5, 40), (-98.7, -82.3))),
		]
		if inside:
			# the two screws through stock and receiver
			holes += [rod("y", 3.6, -40, 30, at=(0, z)) for z in (-236.0, -50.0)]
			holes.append(rod("z", 9.0, 95, 260, at=(0, -35)))
		return cut(form, *holes, smooth=0.0)

	def stock_field(self) -> Shape:
		return both(grow(-0.12, self.stock_form(self.butt)), self.field(-0.02))

	def studs(self) -> Shape:
		"""Where a sling goes."""
		parts: list[Shape] = []
		for y, z in ((-7.3, -478.0), (-101.5, 212.0)):
			parts.append(union(rod("y", 4.2, y - 1.6, y + 3, at=(0, z), round_=0.5),
			                   cut(union(rod("x", 4.2, -2.2, 2.2, at=(y - 7.0, z), round_=0.8), block((-2.2, 2.2), (y - 7, y), (z - 3.2, z + 3.2), 0.6), smooth=1.0),
			                       rod("x", 1.9, -9, 9, at=(y - 7.0, z)))))
		return union(*parts)

	# barrel and receiver

	def barrel_form(self) -> Shape:
		b: float = self.bore
		m: float = self.muzzle
		return union(rod("z", 15.2, -304, self.ring - 1, at=(0, b)),
		             union(both(funnel(10.4, 15.4, -404, -300, at=(0, b)), before(-303)), funnel(8.35, 11.6, m, -330, at=(0, b)), smooth=3.0))

	def barrel(self, inside: bool) -> Shape:
		b: float = self.bore
		m: float = self.muzzle
		e: float = self.breech
		solid: Shape = union(both(self.barrel_form(), behind(m), smooth=1.6), rod("z", 12.9, self.ring - 2, e - 1.0, at=(0, b), round_=0.5))
		last: float = e if inside else m + 70
		turning: list[Shape] = []
		for i in range(4):
			angle: float = 2 * math.pi * i / 4 + 0.4
			turning.append(rod("z", 1.3, m - 2, (e - 55) if inside else m + 60, at=(2.95 * math.cos(angle), 2.95 * math.sin(angle))))
		return cut(solid, rod("z", 3.85, m - 1, last, at=(0, b)), union(twist(2 * math.pi / 305, *turning), loc=(0, b, 0)),
		           # the crown lies a little inside
		           funnel(6.3, 5.6, m - 0.8, m + 1.2, at=(0, b)), funnel(5.6, 3.8, m + 1.1, m + 2.0, at=(0, b)),
		           # chamber: body, shoulder, neck
		           funnel(5.80, 6.02, e - 38.5, e + 1, at=(0, b)), funnel(4.38, 5.80, e - 42.6, e - 38.4, at=(0, b)),
		           rod("z", 4.38, e - 51.5, e - 42.5, at=(0, b)), funnel(3.8, 4.38, e - 56, e - 51.4, at=(0, b)),
		           funnel(6.0, 7.2, e - 2.2, e - 0.9, at=(0, b)))

	def receiver_form(self) -> Shape:
		b: float = self.bore
		r: float = self.tube
		round_: Shape = both(union(rod("z", r, self.ring - 10, self.bridge + 20, at=(0, b)),
		                           block((-14.5, 14.5), (b - 18.4, b - 4), (self.ring - 10, self.bridge + 20))),
		                     behind(self.ring), before(self.bridge + 14.2), smooth=1.2)
		# behind the bridge only the lower half goes on
		round_ = cut(round_, block((-WIDE, WIDE), (b - 4.0, 90), (self.bridge, 0)), smooth=0.8)
		# the tang lies flush in the wood
		tang: Shape = both(block((-7.6, 7.6), (b - 18, b - 4), (self.bridge, -48)), under(-97, 22.4, 6, -5.0), rod("y", 14, -40, 60, at=(0, -61.5)), smooth=0.8)
		tang = union(tang, both(block((-7.6, 7.6), (b - 18, b - 4), (self.bridge, -60)), under(-97, 22.4, 6, -5.0), smooth=0.8))
		return union(round_, tang)

	def receiver(self, inside: bool) -> Shape:
		b: float = self.bore
		front, rear = self.port
		solid: Shape = self.receiver_form()
		# a fine line where the recoil lug stands between barrel and receiver
		line: Shape = cut(rod("z", 40, self.ring + 5.0, self.ring + 6.0, at=(0, b)), rod("z", self.tube - 0.8, self.ring + 4, self.ring + 7, at=(0, b)))
		hole: Shape = block((-6.5, WIDE), (b - 5.0, WIDE), (front, rear), 3.0)
		holes: list[Shape] = [
			line,
			rod("z", 13.15, self.ring - 1, self.breech + 12.5, at=(0, b)),
			rod("z", 9.05, self.ring - 1, 0, at=(0, b)),
			# the ways of the lugs
			block((-13.2, 13.2), (b - 4.3, b + 4.3), (self.ring - 1, self.bridge + 1)),
			block((-9.4, 9.4), (-20, b - 2), (front - 1, rear + 1)),
			block((8, 40), (0, 40), (self.bridge, self.bridge + 15.6), 0.6),
			block((-6, 6), (-20, b - 6), (-96, -70)),
		]
		solid = cut(cut(solid, *holes), hole, smooth=1.0)
		return solid

	def recoil_lug(self) -> Shape:
		return block((-14, 14), (-8, self.bore - 10), (self.ring + 0.6, self.ring + 5.0), 0.4)

	def safety(self) -> Shape:
		b: float = self.bore
		plate: Shape = union(rod("x", 5.0, 11.3, 13.0, at=(b - 5.5, -76.0), round_=0.4),
		                     prism([(-79, b - 4), (-74, b - 9), (-59, b + 3.0), (-61, b + 6.5)], (11.3, 13.0), 0.4, 1.0), smooth=1.5)
		pad: Shape = prism([(-65, b + 6.2), (-54.5, b + 8.2), (-53.5, b + 2.8), (-62.5, b + 1.0)], (11.3, 17.0), 0.8, 1.6)
		pad = cut(pad, *grooves((14, b + 7.0, -63.0), (0, 0.27, 1.5), 6, (9, 0.9, 0.9), (QUARTER / 2, 0, 0)))
		return union(plate, pad, rod("x", 1.8, 12, 13.6, at=(b - 5.5, -76.0), round_=0.3))

	# bolt

	def bolt_body(self) -> Shape:
		b: float = self.bore
		e: float = self.breech
		long: Shape = rod("z", self.body, e, self.bridge + 13.8, at=(0, b), round_=0.4)
		lugs: Shape = both(block((-4.0, 4.0), (b - 12.7, b + 12.7), (e, e + 11.0), 0.5), rod("z", 12.6, e - 1, e + 12, at=(0, b)), smooth=0.4)
		collar: Shape = rod("z", 9.9, self.bridge + 0.6, self.bridge + 13.8, at=(0, b), round_=0.6)
		solid: Shape = union(long, lugs, collar)
		claw: Shape = block((4.6, 6.2), (b - 2.4, b + 2.4), (e + 0.1, e + 2.4), 0.3)
		return union(cut(solid, rod("z", 6.05, e - 1, e + 1.7, at=(0, b)), rod("z", 1.1, e - 1, e + 5, at=(0, b))), claw,
		             rod("z", 1.3, e + 0.5, e + 4, at=(-3.6, b)))

	def bolt_inside(self) -> Shape:
		b: float = self.bore
		e: float = self.breech
		return cut(self.bolt_body(), rod("z", 5.4, e + 17, self.bridge + 20, at=(0, b)), rod("z", 2.3, e + 6, e + 18, at=(0, b)))

	def polar(self, r: float, z: float) -> Vector:
		"""A point of the closed handle, @r from the axis of the bolt."""
		return (r * math.cos(self.closed), self.bore + r * math.sin(self.closed), z)

	def handle(self) -> Shape:
		c: float = math.degrees(self.closed)
		root: Shape = both(union(horn(self.polar(4, -91.0), self.polar(17, -91.0), 6.4, 5.6)), rod("z", 60, self.bridge + 0.6, self.bridge + 13.8, at=(0, self.bore)), smooth=0.8)
		arm: Shape = union(horn(self.polar(12, -91), self.polar(25, -89.5), 5.4, 4.5), horn(self.polar(25, -89.5), self.polar(37, -83.5), 4.5, 4.0),
		                   horn(self.polar(37, -83.5), self.polar(50, -72.5), 4.0, 4.4), smooth=2.5)
		x, y, z = self.polar(56.5, -67.5)
		knob: Shape = make("sphere", radius=9.4, loc=(x, y, z))
		return union(root, arm, knob, smooth=3.0)

	def shroud(self) -> Shape:
		b: float = self.bore
		start: float = self.bridge + 14.0
		form: Shape = both(union(rod("z", 10.6, start - 5, -40, at=(0, b)), block((-7.5, 7.5), (b - 9.6, b), (start - 5, -40), 1.0), smooth=1),
		                   behind(start), make("ellipsoid", radii=[11.0, 11.0, 39.0], loc=(0, b, -84)), smooth=1.5)
		cocked: Shape = rod("z", 4.1, -60, -43.0, at=(0, b), round_=1.2)
		ring: Shape = cut(rod("z", 14, start + 3.2, start + 4.0, at=(0, b)), rod("z", 10.0, start, start + 9, at=(0, b)))
		return union(cut(form, ring, rod("z", 5.0, -56, 0, at=(0, b)), smooth=0.4), cocked)

	def shroud_inside(self) -> Shape:
		return cut(self.shroud(), rod("z", 4.4, self.bridge + 10, -58, at=(0, self.bore)))

	def firing_pin(self) -> Shape:
		b: float = self.bore
		e: float = self.breech
		return union(rod("z", 1.0, e + 1.9, e + 12, at=(0, b)), rod("z", 2.0, e + 8, e + 24, at=(0, b), round_=0.4), rod("z", 2.4, e + 20, -56, at=(0, b)),
		             rod("z", 4.9, e + 21, e + 24, at=(0, b), round_=0.5), coil(3.9, 0.75, 4.2, 26, e + 24.8, (0, b), 12))

	# below

	def plate(self) -> Shape:
		"""Outer form of floor plate and trigger guard."""
		flat: Shape = both(block((-13.6, 13.6), (-22.0, -17.5), (-243, -34), 0.6), rod("y", 40, -60, 0, at=(0, -206)), smooth=1.0)
		flat = union(flat, both(block((-13.6, 13.6), (-22.0, -17.5), (-215, -100), 0.6)),
		             block((-7.6, 7.6), (-22.0, -17.5), (-110, -42), 0.6), smooth=1.0)
		return both(flat, union(before(-104), plane(1, 0, 0, 7.6), smooth=3), union(before(-104), plane(-1, 0, 0, 7.6), smooth=3))

	def guard(self) -> Shape:
		bow: Shape = cut(prism([(-119, -17), (-112.5, -38), (-99, -51.5), (-56, -51.5), (-42, -40), (-38, -17)], (-6.6, 6.6), 1.4, 9.0),
		                 prism([(-111, -21.8), (-106.5, -38), (-96, -48.4), (-58, -48.4), (-49, -40), (-49, -21.8)], (-WIDE, WIDE), 0, 8.0), smooth=1.2)
		whole: Shape = union(self.plate(), bow, smooth=3.0)
		return cut(whole, block((-12.2, 12.2), (-60, 0), (-213.5, -135.5), 0.8), block((-3.2, 3.2), (-30, 0), (-86, -60), 0.5))

	def guard_screws(self) -> Shape:
		return union(screw("y", 4.4, -22.4, 4.0, (0, -232.0), 1.2), screw("y", 4.0, -22.4, 4.0, (0, -122.5), 1.1))

	def trigger(self) -> Shape:
		"""A bow that a finger lies in, wider in front."""
		ring: Shape = both(block((-3.6, 3.6), (-46.5, -9), (-95, -60)), rod("x", 27.8, -9, 9, at=(-30.0, -98.0)), smooth=1.0)
		ring = cut(ring, rod("x", 23.6, -9, 9, at=(-30.0, -98.0)), smooth=0.6)
		top: Shape = prism([(-78, -16), (-76, -8), (-62, -8), (-62, -14), (-70, -20)], (-3.0, 3.0), 0.6)
		return cut(union(ring, top, smooth=1.5), *grooves((-2.4, -30, -74.3), (1.2, 0, 0), 5, (0.45, 25, 0.45), (0, QUARTER / 2, 0)))

	def lockwork(self) -> Shape:
		"""The box of the trigger with its sear, as a cutaway shows it."""
		b: float = self.bore
		case: Shape = cut(block((-5.6, -3.6), (-13, 9.5), (-103, -60), 0.4))
		sear: Shape = prism([(-101, 1), (-101, 7), (-62, 13.0), (-61, 8.5), (-88, 0)], (-2.6, 2.6), 0.5)
		lever: Shape = prism([(-71, 6.5), (-68, 7), (-64, -9), (-70, -10)], (-2.4, 2.4), 0.5)
		pins: Shape = union(*[rod("x", 1.6, -6.2, 3.0, at=at, round_=0.3) for at in ((4.0, -97.0), (-11.0, -67.0), (-6, -97.0))])
		spring: Shape = union(coil(1.7, 0.4, 1.7, 9, 0.0, (0, 0), 10), loc=(0, -4.5, -88))
		screw_: Shape = rod("z", 2.1, -102, -91, at=(0, -4.5), round_=0.3)
		return union(case, sear, lever, pins, spring, screw_)

	def bedding(self) -> Shape:
		"""The two long screws from below into the receiver."""
		return union(*[union(rod("y", 2.9, -20, top, at=(0, z), round_=0.4)) for z, top in ((-236.0, 14.0), (-50.0, 8.0))])

	# magazine

	def magazine(self) -> Shape:
		front, rear = -212.6, -136.4
		tube: Shape = block((-11.4, 11.4), (-26, 15.5), (front, rear), 2.0)
		tube = both(tube, plane(1, 0.75, 0, 11.4 + 0.75 * 6.5), plane(-1, 0.75, 0, 11.4 + 0.75 * 6.5), plane(0, 1, 0, 15), smooth=0.8)
		hollow: Shape = both(block((-10.4, 10.4), (-24, 30), (front + 1.0, rear - 1.0), 1.4), plane(1, 0.75, 0, 10.2 + 0.75 * 6.5), plane(-1, 0.75, 0, 10.2 + 0.75 * 6.5))
		ribs: list[Shape] = [block((-WIDE, WIDE), (-14, 3), (z - 1.6, z + 1.6), 0.8) for z in (-196.0, -152.0)]
		ribs = [cut(rib, block((-11.0, 11.0), (-60, 60), (-300, 0))) for rib in ribs]
		floor: Shape = both(block((-12.0, 12.0), (-30.0, -20.5), (front - 0.4, rear + 0.4), 1.0), over(-213, -28.8, -135, -29.8),
		                    make("cylinder", radius=60, height=200, loc=(0, 30.2, -174), rot=(QUARTER, 0, 0)), smooth=1.4)
		# a place for the thumb at the catch
		notch: Shape = rod("x", 7.0, -8, 8, at=(-33.0, front + 3.0))
		return union(cut(tube, hollow, *ribs, block((-7, 7), (8.5, 40), (front - 4, front + 6), 1.0)), cut(floor, notch, block((-10.6, 10.6), (-22.5, 0), (front + 2, rear - 2)), smooth=0.6))

	def magazine_catch(self) -> Shape:
		return cut(prism([(-218.5, -21.0), (-218.5, -26.0), (-211, -26.6), (-209.5, -21.0)], (-7.0, 7.0), 0.6, 1.2),
		           *grooves((0, -26.8, -217.0), (0, 0, 1.4), 5, (20, 0.7, 0.7), (QUARTER / 2, 0, 0)))

	def follower(self) -> Shape:
		table: Shape = union(prism([(-207, 8.2), (-207, 12.0), (-139, 12.0), (-139, 8.2)], (-8.0, 1.5), 0.6), prism([(-207, 6.5), (-207, 8.8), (-139, 8.8), (-139, 6.5)], (-9.5, 9.5), 0.6), smooth=1.0)
		leaves: list[Shape] = []
		at: list[Point] = [(-199, 6.4), (-147, 0.5), (-199, -6.5), (-147, -13.5), (-199, -20.5), (-150, -23.0)]
		for (z1, y1), (z2, y2) in zip(at, at[1:]):
			leaves.append(prism([(z1, y1 - 0.5), (z1, y1 + 0.5), (z2, y2 + 0.5), (z2, y2 - 0.5)] if z1 < z2 else [(z2, y2 - 0.5), (z2, y2 + 0.5), (z1, y1 + 0.5), (z1, y1 - 0.5)], (-7.0, 7.0), 0.0))
		leaves += [rod("x", 1.2, -7, 7, at=(y, z)) for z, y in at[1:-1]]
		return union(table, *leaves)

	# scope

	def scope_form(self, less: float = 0.0) -> Shape:
		"""The outer form of the tube, or made thinner by @less all round."""
		y: float = self.glass
		at: Point = (0.0, y)
		r: float = less
		return union(rod("z", 24.4 - r, -353 - r * 9, -300 + r / 3, at=at), funnel(24.4 - r, 12.7 - r, -300, -262, at=at),
		             rod("z", 12.7 - r, -265, -98, at=at), funnel(12.7 - r, 18.6 - r, -104, -90, at=at), rod("z", 18.6 - r, -90.1, -84, at=at),
		             rod("z", 21.0 - r, -76.5, -38 + r * 9, at=at), rod("z", 18.6 - r, -85, -76, at=at), smooth=0.8)

	def scope(self, inside: bool) -> Shape:
		y: float = self.glass
		m: float = -180.0       # of the turrets
		at: Point = (0.0, y)
		form: Shape = both(self.scope_form(), behind(-353), before(-38), smooth=0.9)
		saddle: Shape = union(rod("z", 16.2, m - 17, m + 17, at=at, round_=3.0), rod("y", 11.0, y, y + 18.5, at=(0, m), round_=0.6), rod("x", 11.0, 0, 18.5, at=(y, m), round_=0.6), smooth=2.0)
		caps: list[Shape] = []
		for axis, where in (("y", (0.0, m)), ("x", (y, m))):
			start: float = y if axis == "y" else 0.0
			cap: Shape = rod(axis, 9.6, start + 18.3, start + 30.5, at=where, round_=1.0)
			nicks: list[Shape] = []
			for i in range(24):
				a: float = 2 * math.pi * i / 24
				where2: Point = (where[0] + 9.9 * math.cos(a), where[1] + 9.9 * math.sin(a))
				nicks.append(rod(axis, 0.75, start + 20.0, start + 28.4, at=where2))
			caps.append(cut(cap, *nicks))
		# the ring that sets the power, with a small ridge for the thumb
		power: Shape = rod("z", 20.4, -89.4, -78.0, at=at, round_=0.5)
		flutes: list[Shape] = [rod("z", 0.8, -87.6, -79.6, at=(20.7 * math.cos(2 * math.pi * i / 44), y + 20.7 * math.sin(2 * math.pi * i / 44))) for i in range(44)]
		power = union(cut(power, *flutes), block((-2.0, 2.0), (y + 18, y + 23.2), (-88.4, -79.0), 0.8))
		gap: Shape = cut(rod("z", 30, -346.0, -345.0, at=at), rod("z", 23.7, -348, -343, at=at))
		solid: Shape = cut(union(form, saddle, *caps, power), gap)
		if inside:
			solid = cut(solid, both(self.scope_form(2.4), behind(-360), before(-30)), rod("y", 6.5, y, y + 28.5, at=(0, m)))
			return union(solid, self.erector())
		return cut(solid, funnel(22.8, 21.2, -354, -346, at=at), funnel(18.0, 19.4, -46, -37, at=at))

	def erector(self) -> Shape:
		"""The inner tube with the lenses that turn the picture upright, and the screw that moves it."""
		at: Point = (0.0, self.glass)
		tube: Shape = cut(rod("z", 7.6, -205, -108, at=at, round_=0.4), rod("z", 6.4, -210, -100, at=at))
		mount: Shape = cut(rod("z", 11.0, -112, -106, at=at), rod("z", 6.4, -120, -100, at=at))
		turn: Shape = union(rod("y", 2.6, self.glass + 7.4, self.glass + 22, at=(0, -180.0), round_=0.3), rod("y", 5.8, self.glass + 19, self.glass + 24.5, at=(0, -180.0), round_=0.4))
		return union(tube, mount, turn)

	def lens(self, radius: float, z: float, bulge: float, thick: float) -> Shape:
		"""A disc whose two faces are parts of spheres."""
		y: float = self.glass
		ball: float = (radius * radius + bulge * bulge) / (2 * bulge)
		return both(rod("z", radius, z - thick, z + thick, at=(0, y)), make("sphere", radius=ball, loc=(0, y, z - thick / 2 + ball)),
		            make("sphere", radius=ball, loc=(0, y, z + thick / 2 - ball)))

	def lenses(self) -> Shape:
		return union(self.lens(21.5, -344.5, 1.6, 5.0), self.lens(18.4, -47.5, 1.4, 5.0))

	def inner_lenses(self) -> Shape:
		return union(self.lens(21.6, -343, 2.2, 7.0), self.lens(21.6, -333, 1.4, 5.0), self.lens(6.4, -192, 0.9, 4.0), self.lens(6.4, -150, 0.9, 4.5),
		             self.lens(6.4, -124, 0.9, 4.0), self.lens(18.4, -60, 1.6, 6.0), self.lens(18.4, -48, 1.6, 6.0))

	def mounts(self) -> Shape:
		"""Two bases with the rings that hold the scope, and their screws."""
		b: float = self.bore
		y: float = self.glass
		parts: list[Shape] = []
		for z in (-237.0, -118.0):
			foot: Shape = cut(prism([(z - 18, b + 14), (z - 18, b + 19.6), (z - 16, b + 21.6), (z + 16, b + 21.6), (z + 18, b + 19.6), (z + 18, b + 14)], (-8.6, 8.6), 0.8), rod("z", self.tube - 0.05, z - 30, z + 30, at=(0, b)))
			foot = cut(foot, *[cut(rod("y", 2.9, b + 20.4, b + 30, at=(0, z + d))) for d in (-13.0, 13.0)])
			heads: list[Shape] = [cut(rod("y", 2.7, b + 16, b + 20.9, at=(0, z + d), round_=0.3), block((-9, 9), (b + 20.3, b + 25), (z + d - 0.4, z + d + 0.4))) for d in (-13.0, 13.0)]
			ring: Shape = union(rod("z", 16.4, z - 7.5, z + 7.5, at=(0, y), round_=0.6), block((-20.5, 20.5), (y - 6.0, y + 6.0), (z - 7.5, z + 7.5), 0.8),
			                    block((-8.6, 8.6), (b + 20, y - 8), (z - 7.5, z + 7.5), 0.6), smooth=1.0)
			ring = cut(ring, block((-WIDE, WIDE), (y - 0.3, y + 0.3), (z - 20, z + 20)))
			ring = cut(ring, rod("z", 12.72, z - 20, z + 20, at=(0, y)))
			caps: list[Shape] = []
			for x in (-17.6, 17.6):
				for d in (-3.9, 3.9):
					caps.append(cut(rod("y", 2.3, y + 3, y + 7.6, at=(x, z + d), round_=0.3), make("cylinder", radius=1.15, height=3.0, loc=(x, y + 7.6, z + d))))
			parts += [foot, ring] + heads + caps
		return union(*parts)

	# all together

	def write(self, gun: LongGun) -> None:
		b: float = self.bore
		breech: Vector = (0.0, b, self.breech)
		m: Meshes = Meshes(gun)
		f: dict[str, str] = m.files

		m.one("stock", "The stock, with room for all that lies in it. It lies along Y here, for the grain.", along(self.stock(False)), 0.8, uv=0.28, simplify=0.02)
		m.one("stock-checkered", "The checkered fields of the stock.", along(self.stock_field()), 0.7, uv=0.015, simplify=0.02)
		m.one("butt-pad", "Rubber pad.", self.pad(), 0.6, simplify=0.02)
		m.one("butt-spacer", "The line between wood and rubber.", self.spacer(), 0.7, simplify=0.03)
		m.one("studs", "Studs for a sling.", self.studs(), 0.35)
		m.one("barrel", "Barrel with a light taper, crown and chamber.", self.barrel(False), 0.5, breech, shading=0.8)
		m.one("receiver", "The round receiver with its port and tang.", self.receiver(False), 0.45, shading=0.8)
		m.one("safety", "Lever of the safety.", self.safety(), 0.3)
		m.one("bolt-body", "The part of the bolt that turns, with its two lugs.", self.bolt_body(), 0.35, breech)
		m.one("bolt-handle", "Swept handle with its knob.", self.handle(), 0.4, breech, shading=0.8)
		m.one("bolt-shroud", "The end of the bolt, which does not turn.", self.shroud(), 0.35, breech)
		m.one("trigger-guard", "Floor plate and trigger guard.", self.guard(), 0.45, shading=0.8)
		m.one("guard-screws", "Screws in the floor plate.", self.guard_screws(), 0.3)
		m.one("trigger", "Trigger.", self.trigger(), 0.3, self.pivot)
		m.one("magazine", "Box for five rounds.", self.magazine(), 0.4, self.box)
		m.one("magazine-catch", "What holds the magazine in front.", self.magazine_catch(), 0.3)
		m.one("follower", "Follower and spring of the magazine.", self.follower(), 0.4, self.box, simplify=0.03, shading=6.0)
		m.one("scope", "The telescopic sight.", self.scope(False), 0.45, shading=0.8)
		m.one("scope-lenses", "Its first and its last lens.", self.lenses(), 0.5, shading=0.5)
		m.one("scope-mounts", "Rings and bases of the scope.", self.mounts(), 0.4)

		m.cut("stock", "The stock.", self.stock(True), 0.8, simplify=0.02)
		# the left half again along Y, for the grain
		m.one("stock-cut", "The stock. Its left half. It lies along Y here, for the grain.", along(left_half(self.stock(True))), 0.8, uv=0.28, simplify=0.02)
		m.one("stock-checkered-cut", "The checkered fields of the left side.", along(left_half(self.stock_field())), 0.7, uv=0.015, simplify=0.02)
		m.cut("butt-pad", "Rubber pad.", self.pad(), 0.6, simplify=0.02)
		m.cut("barrel", "Barrel with its chamber and the grooves in it.", self.barrel(True), 0.45, breech, simplify=0.03, shading=3.0)
		m.cut("receiver", "The receiver.", union(self.receiver(True), self.recoil_lug()), 0.45)
		m.cut("bolt-body", "The part of the bolt that turns.", self.bolt_inside(), 0.35, breech)
		m.cut("bolt-shroud", "The end of the bolt.", self.shroud_inside(), 0.35, breech)
		m.cut("trigger-guard", "Floor plate and trigger guard.", self.guard(), 0.45)
		m.cut("magazine", "Box for five rounds.", self.magazine(), 0.4, self.box)
		m.cut("scope", "The telescopic sight.", self.scope(True), 0.45)
		m.cut("scope-mounts", "Rings and bases of the scope.", self.mounts(), 0.4)
		m.one("scope-glass-cut", "The lenses of the sight, cut in half.", left_half(self.inner_lenses(), 0.4), 0.4, shading=1.0)
		m.one("firing-pin", "Firing pin with its spring.", self.firing_pin(), 0.35, breech, simplify=0.03, shading=8.0)
		m.one("lockwork", "Trigger box, sear and lever.", self.lockwork(), 0.35)
		m.one("bedding-screws", "The screws that hold the stock.", self.bedding(), 0.35)

		def tree(name: str, open_: bool) -> LongNode:
			grip: LongNode = LongNode("Stock", (0.0, 0.0, 0.0), f["stock-cut" if open_ else "stock"], "stock-walnut.rmat", ALONG)
			field: LongNode = LongNode("Checkering", (0.0, 0.0, 0.0), f["stock-checkered-cut" if open_ else "stock-checkered"], "walnut-checkered.rmat", ALONG)
			receiver: LongNode = m.node(open_, "Receiver", "receiver", "blued.rmat").add(
				grip, field,
				m.node(open_, "ButtPad", "butt-pad", "butt-rubber.rmat"),
				LongNode("ButtSpacer", mesh=f["butt-spacer"], material="dark-steel.rmat") if not open_ else LongNode("StockFace", mesh=f["stock-face"], material="cut-face.rmat"),
				LongNode("SlingStuds", mesh=f["studs"], material="dark-steel.rmat"),
				m.node(open_, "TriggerGuard", "trigger-guard", "blued.rmat"),
				LongNode("MagazineCatch", mesh=f["magazine-catch"], material="dark-steel.rmat"),
				m.node(open_, "ScopeMounts", "scope-mounts", "blued.rmat"),
				m.node(open_, "Scope", "scope", "scope-black.rmat").add(
					LongNode("ScopeLenses", mesh=f["scope-glass-cut" if open_ else "scope-lenses"], material="scope-glass.rmat" if open_ else "scope-lens.rmat")))
			if open_:
				receiver.add(LongNode("Lockwork", mesh=f["lockwork"], material="bare-steel.rmat"), LongNode("BeddingScrews", mesh=f["bedding-screws"], material="bare-steel.rmat"))
			else:
				receiver.add(LongNode("GuardScrews", mesh=f["guard-screws"], material="dark-steel.rmat"), LongNode("Safety", mesh=f["safety"], material="dark-steel.rmat"))
			turning: LongNode = m.node(open_, "BoltTurn", "bolt-body", "bare-steel.rmat", breech).add(
				LongNode("BoltHandle", breech, f["bolt-handle"], "blued.rmat"),
				# the palm looks to the left and a little up while the bolt is closed, and down when it is open
				LongNode("GripSlide", self.polar(56.5, -67.5), euler=(0.0, 0.0, -0.5)))
			bolt: LongNode = LongNode("Bolt", breech).add(turning, m.node(open_, "BoltShroud", "bolt-shroud", "blued.rmat", breech))
			if open_:
				bolt.add(LongNode("FiringPin", breech, f["firing-pin"], "bare-steel.rmat"))
			magazine: LongNode = m.node(open_, "Magazine", "magazine", "magazine-steel.rmat", self.box).add(
				LongNode("Follower", self.box, f["follower"], "bare-steel.rmat"),
				LongNode("GripMagazine", (0.0, -28.0, self.box[2])))
			return LongNode(name).add(
				receiver,
				m.node(open_, "Barrel", "barrel", "blued.rmat", breech),
				bolt,
				LongNode("Trigger", self.pivot, f["trigger"], "bare-steel.rmat").add(LongNode("TriggerPoint", (0.0, -31.0, -74.4))),
				magazine,
				LongNode("Chamber", breech),
				LongNode("Port", (self.tube, b + 4.0, -174.0)),
				LongNode("Muzzle", (0.0, b, self.muzzle)).has("{type: air-gun3d, props: {range: 900}}"),
				LongNode("GripRight", (0.0, -31.0, -8.0), euler=leaning_hand(0.5)),
				LongNode("GripLeft", (0.0, 3.0, -375.0), euler=UNDER_HAND)).has("{type: firearm3d, props: {firearm: rifle-308}}")

		gun.prefab("rifle-308", "A bolt action rifle in 7.62x51 with a telescopic sight. It looks along -Z; the origin is where the web of the hand holds it.", tree("Rifle308", False))
		gun.prefab("rifle-308-cutaway", "The same rifle with its right half cut away, as in teaching.", tree("Rifle308Cutaway", True))


def fill(writer: LongWriter) -> None:
	write_long_common(writer)
	writer.material("scope-black", "Anodised aluminium of telescopic sights.", base_color=[0.052, 0.053, 0.056, 1], metallic=0.6, roughness=0.42, porosity=0, rain_drops=1)
	writer.material("scope-lens", "Coated lenses of a sight, as they look from outside: dark, with a coloured mirror image.", base_color=[0.10, 0.05, 0.16, 1], metallic=0.75, roughness=0.03, clearcoat=1.0, clearcoat_roughness=0.02, porosity=0, rain_drops=1)
	writer.material("scope-glass", "Lenses in a sight that is cut open.", base_color=[0.90, 0.95, 0.97, 1], metallic=0, roughness=0.02, transmission=1.0, ior=1.55, porosity=0)
	Rifle308().write(LongGun(writer, "rifle-308", 0x0308))


if __name__ == "__main__":
	sys.exit(run("make-rifle-308.py", "the bolt action rifle", fill))
