#!/usr/bin/env python3
# make-firearms.py - writes the shape, mesh, material and prefab files of the firearms
#
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# The engine reads the YAML files only and never needs this script; whoever
# changes the form of a gun changes it here and runs
#
#     ./make-firearms.py            (writes the folders of all guns and common/)
#     ./make-firearms.py --check    (exit 1 when a file is not what it would write)
#
# These are pictures of guns for films and games: outside, and what a cutaway
# shows. They have no names or marks on them.
#
# Frame: a gun looks along -Z, +Y is up, +X is right, and the origin is where
# the web of the hand holds the grip. The numbers here and in the shape files
# are millimetres; "scale: 0.001" in the mesh files makes metres of them. The
# prefabs are in metres. Only the standard library is used.

import argparse
import math
import os
import sys

from typing import Any, Callable

Shape = dict[str, Any]
Point = tuple[float, float]
Vector = tuple[float, float, float]

ROOT: str = os.path.dirname(os.path.abspath(__file__))
YEAR: str = "2026"
QUARTER: float = math.pi / 2
WIDE: float = 60.0      # wider than any gun


# --- writing YAML -----------------------------------------------------------

def number(value: float, places: int = 4) -> str:
	"""A number without the noise of floating point."""
	text: str = f"{value:.{places}f}".rstrip("0").rstrip(".")
	return "0" if text in ("-0", "") else text


def flow(value: Any, places: int = 4) -> str:
	"""A value on one line."""
	if isinstance(value, dict):
		return "{" + ", ".join(f"{k}: {flow(v, places)}" for k, v in value.items()) + "}"
	if isinstance(value, (list, tuple)):
		return "[" + ", ".join(flow(v, places) for v in value) + "]"
	if isinstance(value, bool):
		return "true" if value else "false"
	if isinstance(value, float):
		return number(value, places)
	return str(value)


def shape_lines(shape: Shape, indent: int) -> list[str]:
	"""A shape over several lines, starting at its first key."""
	pad: str = " " * indent
	lines: list[str] = [f"{pad}{key}: {flow(item)}" for key, item in shape.items() if key != "children"]
	if "children" not in shape:
		return lines
	lines.append(f"{pad}children:")
	for child in shape["children"]:
		text: str = flow(child)
		if len(text) < 140:
			lines.append(f"{pad}  - {text}")
		else:
			inner: list[str] = shape_lines(child, indent + 4)
			inner[0] = f"{pad}  - " + inner[0].lstrip()
			lines.extend(inner)
	return lines


# --- shapes -----------------------------------------------------------------

def make(kind: str, loc: Any = None, rot: Any = None, **params: Any) -> Shape:
	shape: Shape = {"type": kind}
	shape.update({k: v for k, v in params.items() if v is not None})
	if loc is not None:
		shape["location"] = [float(v) for v in loc]
	if rot is not None:
		shape["rotation"] = [float(v) for v in rot]
	return shape


def group(kind: str, children: list[Shape], smooth: float = 0.0, **extra: Any) -> Shape:
	shape: Shape = make(kind, **extra)
	if smooth > 0.0:
		shape["smooth"] = smooth
	shape["children"] = children
	return shape


def union(*children: Shape, smooth: float = 0.0, **extra: Any) -> Shape:
	return group("union", list(children), smooth, **extra)


def both(*children: Shape, smooth: float = 0.0, **extra: Any) -> Shape:
	return group("intersect", list(children), smooth, **extra)


def cut(first: Shape, *others: Shape, smooth: float = 0.0, **extra: Any) -> Shape:
	return group("subtract", [first] + list(others), smooth, **extra) if others else first


def grow(distance: float, shape: Shape) -> Shape:
	return {"type": "round", "distance": distance, "children": [shape]} if distance != 0.0 else shape


def mirror(*children: Shape, axis: str = "x") -> Shape:
	return {"type": "mirror", "axis": axis, "children": list(children)}


def twist(angle: float, *children: Shape) -> Shape:
	"""Turned round Z by @angle for each millimetre."""
	return {"type": "twist", "axis": "z", "angle": f"{angle:.6f}", "children": list(children)}


def block(x: Point, y: Point, z: Point, round_: float = 0.0, rot: Any = None) -> Shape:
	"""A box from its limits."""
	return make("box", size=[abs(v[1] - v[0]) for v in (x, y, z)], round=round_ or None,
	            loc=[(v[0] + v[1]) / 2 for v in (x, y, z)], rot=rot)


def rod(axis: str, radius: float, start: float, end: float, at: Point = (0.0, 0.0), round_: float = 0.0) -> Shape:
	"""A cylinder along an axis from @start to @end; @at is the other two of (x, y, z), in that order."""
	middle: float = (start + end) / 2
	where: Vector = {"x": (middle, at[0], at[1]), "y": (at[0], middle, at[1]), "z": (at[0], at[1], middle)}[axis]
	turn: Any = {"x": [0, 0, QUARTER], "y": None, "z": [QUARTER, 0, 0]}[axis]
	return make("cylinder", radius=radius, height=abs(end - start), round=round_ or None, loc=where, rot=turn)


def funnel(radius: float, radius2: float, start: float, end: float, at: Point = (0.0, 0.0)) -> Shape:
	"""A cone along Z, @radius at @start (the smaller z) and @radius2 at @end."""
	return make("cone", radius=radius, radius2=radius2, height=end - start, loc=(at[0], at[1], (start + end) / 2), rot=[QUARTER, 0, 0])


def capsule(a: Vector, b: Vector, radius: float) -> Shape:
	return make("capsule", **{"from": [float(v) for v in a], "to": [float(v) for v in b]}, radius=radius)


def horn(a: Vector, b: Vector, radius: float, radius2: float) -> Shape:
	return make("round-cone", **{"from": [float(v) for v in a], "to": [float(v) for v in b]}, radius=radius, radius2=radius2)


def plane(nx: float, ny: float, nz: float, offset: float) -> Shape:
	"""Everything with normal . p < offset."""
	length: float = math.sqrt(nx * nx + ny * ny + nz * nz)
	return {"type": "plane", "normal": [nx / length, ny / length, nz / length], "offset": offset / length}


def prism(points: list[Point], x: Point, bevel: float = 0.0, corner: float = 0.0) -> Shape:
	"""A convex side view, points as (z, y), from one x to another. @bevel
	softens all edges, @corner the corners of the side view more than that."""
	area: float = sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(points, points[1:] + points[:1]))
	sides: list[Shape] = []
	for a, b in zip(points, points[1:] + points[:1]):
		s: float = 1.0 if area > 0 else -1.0
		nz: float = (b[1] - a[1]) * s
		ny: float = (a[0] - b[0]) * s
		sides.append(plane(0.0, ny, nz, ny * a[1] + nz * a[0]))
	zs: list[float] = [p[0] for p in points]
	ys: list[float] = [p[1] for p in points]
	# the box gives the two sides, and the mesher a place to look in
	slab: Shape = block(x, (min(ys) - 4, max(ys) + 4), (min(zs) - 4, max(zs) + 4))
	if corner > bevel:
		return both(slab, both(slab, *sides, smooth=corner), smooth=bevel)
	return both(slab, *sides, smooth=bevel)


def grooves(first: Vector, step: Vector, count: int, size: Vector, rot: Any) -> list[Shape]:
	"""A row of equal cuts."""
	return [make("box", size=list(size), loc=[first[i] + step[i] * n for i in range(3)], rot=rot) for n in range(count)]


def coil(radius: float, wire: float, pitch: float, turns: float, start: float, at: Point, sides: int = 14) -> Shape:
	"""A helix along Z from short straight pieces."""
	count: int = round(turns * sides)
	points: list[Vector] = []
	for i in range(count + 1):
		angle: float = 2 * math.pi * i / sides
		points.append((at[0] + radius * math.cos(angle), at[1] + radius * math.sin(angle), start + pitch * i / sides))
	return union(*[capsule(a, b, wire) for a, b in zip(points, points[1:])])


# --- files ------------------------------------------------------------------

class Writer(object):
	"""Collects files and writes or compares them."""

	def __init__(self) -> None:
		self.files: dict[str, str] = {}

	def add(self, path: str, comment: str, body: str) -> None:
		name: str = os.path.basename(path)
		lines: list[str] = [f"# {name} - written by data/firearms/make-firearms.py", "#",
		                    f"# Copyright {YEAR} Zach Podbielniak", "# SPDX-License-Identifier: AGPL-3.0-or-later", "#"]
		lines += [("# " + line).rstrip() for line in comment.strip().split("\n")]
		self.files[path] = "\n".join(lines) + "\n" + body.rstrip() + "\n"

	def material(self, name: str, comment: str, **values: Any) -> None:
		body: list[str] = ["version: 1", f"name: {name}"] + [f"{key}: {flow(value)}" for key, value in values.items()]
		self.add(f"common/{name}.rmat", comment, "\n".join(body))

	def finish(self, check: bool) -> int:
		stale: int = 0
		for path, text in sorted(self.files.items()):
			full: str = os.path.join(ROOT, path)
			old: str = ""
			if os.path.exists(full):
				with open(full, encoding="utf-8") as stream:
					old = stream.read()
			if old == text:
				continue
			stale += 1
			if check:
				print(f"{path} is not up to date", file=sys.stderr)
				continue
			os.makedirs(os.path.dirname(full), exist_ok=True)
			with open(full, "w", encoding="utf-8") as stream:
				stream.write(text)
		print(f"{len(self.files)} files, {stale} {'stale' if check else 'written'}")
		return 1 if check and stale else 0


class Node(object):
	"""An entity of a prefab. @at is its place in the gun, in millimetres."""

	def __init__(self, name: str, at: Vector = (0.0, 0.0, 0.0), mesh: str = "", material: str = "", turn: float = 0.0,
	             half_turn: bool = False, euler: Vector = (0.0, 0.0, 0.0)) -> None:
		self.name: str = name
		self.at: Vector = at
		self.mesh: str = mesh
		self.material: str = material
		self.turn: float = turn         # about X, radians; what hangs on it must be where it is
		self.half_turn: bool = half_turn        # about Y: what was made for the right side stands on the left
		self.euler: Vector = euler      # the whole rotation, for empty entities that say how a hand lies
		self.components: list[str] = [] # as they stand in a file: "{type: firearm3d, props: {...}}"
		self.children: list["Node"] = []

	def has(self, *components: str) -> "Node":
		self.components.extend(components)
		return self

	def add(self, *children: "Node") -> "Node":
		self.children.extend(children)
		return self


class Gun(object):
	"""The files of one gun: meshes in a folder of its name, prefabs beside its description."""

	def __init__(self, writer: Writer, name: str, number_: int) -> None:
		self.writer: Writer = writer
		self.name: str = name
		self.number: int = number_
		self.count: int = 0

	def mesh(self, name: str, comment: str, shape: Shape, cell: float = 0.45, origin: Vector = (0.0, 0.0, 0.0),
	         simplify: float = 0.012, shading: float = 1.5, uv: float = 0.0) -> str:
		"""A shape given where it is in the gun, and its recipe; @origin becomes the origin of the mesh."""
		if origin != (0.0, 0.0, 0.0):
			shape = union(shape, loc=[-v for v in origin])
		folder: str = self.name
		self.writer.add(f"{folder}/{name}.shape.yaml", comment + "\nMillimetres.",
		                "\n".join(["version: 1", "shape:"] + shape_lines(shape, 2)))
		recipe: list[str] = [f"shape: {name}.shape.yaml", f"cell-size: {number(cell)}", "sharp: true"]
		if simplify > 0:
			recipe.append(f"simplify: {number(simplify)}")
		if shading > 0:
			recipe.append(f"simplify-shading: {number(shading)}")
		recipe.append("scale: 0.001")
		if uv > 0:
			recipe.append(f"uv-size: {number(uv)}")
		self.writer.add(f"{folder}/{name}.mesh.yaml", f"See {name}.shape.yaml.", "\n".join(recipe))
		return f"firearms/{folder}/{name}.mesh.yaml"

	def prefab(self, name: str, comment: str, root: Node) -> None:
		lines: list[str] = ["type: prefab", f"name: {name}", "nodes:"]
		tree: list[str] = []
		self.number += 1
		self.count = 0

		def visit(node: Node, parent: Vector, indent: int) -> None:
			pad: str = " " * indent
			self.count += 1
			tree.append("  " + " " * (indent - 2) + node.name)
			lines.append(f"{pad}- name: {node.name}")
			lines.append(f"{pad}  guid: 9e0b{self.number:04x}-0000-4000-8000-{self.count:012x}")
			place: Vector = (node.at[0] - parent[0], node.at[1] - parent[1], node.at[2] - parent[2])
			values: dict[str, Any] = {}
			if any(abs(v) > 1e-9 for v in place):
				values["location"] = [v / 1000 for v in place]
			if any(node.euler):
				values["rotation"] = list(node.euler)
			elif node.turn or node.half_turn:
				values["rotation"] = [node.turn, math.pi if node.half_turn else 0, 0]
			if values:
				lines.append(f"{pad}  transform: {flow(values, 6)}")
			if node.mesh:
				lines.append(f"{pad}  visual: {{kind: mesh_asset, asset: {node.mesh}, material: firearms/common/{node.material}}}")
			if node.components:
				lines.append(f"{pad}  components:")
				lines.extend(f"{pad}    - {component}" for component in node.components)
			if node.children:
				lines.append(f"{pad}  children:")
				for child in node.children:
					visit(child, node.at, indent + 4)

		visit(root, (0.0, 0.0, 0.0), 2)
		self.writer.add(f"{name}.rprefab", comment + "\n\nNodes:\n" + "\n".join(tree), "\n".join(lines))


# --- what the guns are made with ---------------------------------------------

def write_common(w: Writer) -> None:
	w.material("blued", "Blued steel: slides and frames.", base_color=[0.30, 0.31, 0.335, 1], metallic=1, roughness=0.36, porosity=0, rain_drops=1)
	w.material("blued-matte", "Blued steel that was sand blasted: grip safeties, housings.", base_color=[0.28, 0.285, 0.30, 1], metallic=1, roughness=0.5, porosity=0, rain_drops=1)
	w.material("dark-steel", "Hammers, catches and sights.", base_color=[0.235, 0.235, 0.24, 1], metallic=1, roughness=0.42, porosity=0, rain_drops=1)
	w.material("bare-steel", "Barrels, bushings and springs.", base_color=[0.64, 0.63, 0.61, 1], metallic=1, roughness=0.3, porosity=0, rain_drops=1)
	w.material("magazine-steel", "Sheet steel of magazines.", base_color=[0.36, 0.36, 0.37, 1], metallic=1, roughness=0.36, porosity=0, rain_drops=1)
	w.material("cut-face", "Where a teaching model is cut open.", base_color=[0.36, 0.14, 0.09, 1], metallic=0, roughness=0.55, porosity=0)
	# The pictures of these two are baked from the .texture.yaml files below, after a change of them again:
	#   lrgeditorctl texture bake firearms/common/walnut.texture.yaml OUT name=walnut size=512 --wait
	for wood in ("walnut", "walnut-checkered"):
		w.material(wood, f"Its pictures are baked from {wood}.texture.yaml.", metallic=1, roughness=1, porosity=0.2,
		           textures={"albedo": f"{wood}-albedo.png", "normal": f"{wood}-normal.png", "orm": f"{wood}-orm.png"})
	w.add("common/walnut.texture.yaml", "Oiled walnut; one picture covers 60 mm, the grain runs along v.", """version: 1
name: oiled walnut
seed: 3
height_scale: 0.0006
tileable: true
nodes:
  - {id: here, type: position}
  - {id: long, type: transform, inputs: {position: here.position, scale: [1, 0.12, 1]}}
  - {id: bend, type: warp, params: {octaves: 3, seed: 2}, inputs: {position: long.out, amount: 0.12, scale: 2.2}}
  - {id: bands, type: fbm, params: {octaves: 4, seed: 8}, inputs: {position: bend.out, scale: 6}}
  - {id: thin, type: transform, inputs: {position: here.position, scale: [1, 0.05, 1]}}
  - {id: pores, type: noise_simplex, params: {seed: 4}, inputs: {position: thin.out, scale: 130}}
  - {id: pore, type: smoothstep, inputs: {edge0: 0.72, edge1: 0.9, x: pores.out}}
  - {id: tone, type: ramp, inputs: {t: bands.out}, params: {interpolation: smooth, stops: [{at: 0.25, color: "#22150d"}, {at: 0.45, color: "#452b1b"}, {at: 0.6, color: "#5a3a24"}, {at: 0.8, color: "#331f13"}]}}
  - {id: dark, type: lerp, inputs: {a: 1.0, b: 0.45, t: pore.out}}
  - {id: colour, type: mul, inputs: {a: tone.rgb, b: dark.out}}
  - {id: rough, type: lerp, inputs: {a: 0.42, b: 0.7, t: pore.out}}
  - {id: high, type: one_minus, inputs: {in: pore.out}}
  - {id: out, type: pbr_output, inputs: {albedo: colour.out, roughness: rough.out, height: high.out}}""")
	w.add("common/walnut-checkered.texture.yaml", "Checkered walnut: one picture covers 15 mm, ten by seven diamonds.", """version: 1
name: checkered walnut
seed: 3
plane_size: 1
height_scale: 0.034
samples: 2
nodes:
  - {id: here, type: uv}
  - {id: place, type: position}
  - {id: parts, type: split, inputs: {in: here.uv}}
  - {id: u, type: mul, inputs: {a: parts.x, b: 10}}
  - {id: v, type: mul, inputs: {a: parts.y, b: 7}}
  - {id: one, type: add, inputs: {a: u.out, b: v.out}}
  - {id: two, type: sub, inputs: {a: u.out, b: v.out}}
  - {id: f1, type: fract, inputs: {in: one.out}}
  - {id: f2, type: fract, inputs: {in: two.out}}
  - {id: c1, type: sub, inputs: {a: f1.out, b: 0.5}}
  - {id: c2, type: sub, inputs: {a: f2.out, b: 0.5}}
  - {id: a1, type: abs, inputs: {in: c1.out}}
  - {id: a2, type: abs, inputs: {in: c2.out}}
  - {id: far, type: max, inputs: {a: a1.out, b: a2.out}}
  - {id: high, type: remap, inputs: {in: far.out, in_min: 0.0, in_max: 0.5, out_min: 1.0, out_max: 0.0}}
  - {id: grain, type: fbm, params: {octaves: 4, seed: 8}, inputs: {position: place.position, scale: 4}}
  - {id: tone, type: ramp, inputs: {t: high.out}, params: {stops: [{at: 0, color: "#100906"}, {at: 0.3, color: "#301d12"}, {at: 0.9, color: "#553622"}]}}
  - {id: shade, type: remap, inputs: {in: grain.out, in_min: 0.2, in_max: 0.8, out_min: 0.8, out_max: 1.15}}
  - {id: colour, type: mul, inputs: {a: tone.rgb, b: shade.out}}
  - {id: out, type: pbr_output, inputs: {albedo: colour.out, roughness: 0.55, height: high.out}}""")


# --- the pistol of the pattern of 1911 ---------------------------------------

class Pistol1911(object):
	"""Its measures, in millimetres, and its parts."""

	bore: float = 32.0              # height of the bore above the web of the hand
	muzzle: float = -197.0
	breech: float = -70.0
	rear: float = -9.0              # end of the slide
	travel: float = 52.0
	half: float = 11.7              # half the width of the slide
	frame: float = 9.8              # and of the frame
	seam: float = 20.0              # between slide and frame
	spring: float = 17.8            # height of the axis of the recoil spring
	dust: float = -154.0            # front end of the dust cover
	lean: float = math.radians(18)  # of the grip
	middle: Point = (-35.5, -4.0)   # (z, y) on the middle line of the magazine
	stop: Point = (14.5, -92.0)     # (y, z) of the pin of the slide stop
	hammer: Point = (10.0, -8.5)    # (y, z) of the pin of the hammer
	tilt: Vector = (0.0, 32.0, -194.0)
	lugs: Point = (-131.5, -121.5)  # z of the locking lugs on the barrel
	turns: int = 7                  # pieces of the recoil spring

	def __init__(self, gun: Gun) -> None:
		self.gun: Gun = gun

	# the grip has coordinates of its own: h up along it, v to the rear

	def world(self, h: float, v: float) -> Point:
		"""(z, y) of a point of the grip."""
		c: float = math.cos(self.lean)
		s: float = math.sin(self.lean)
		return (self.middle[0] - h * s + v * c, self.middle[1] + h * c + v * s)

	def leaning(self, *shapes: Shape) -> Shape:
		"""Shapes of the grip, x and (h, v) as y and z, put where the grip is."""
		return union(*shapes, loc=(0, self.middle[1], self.middle[0]), rot=(-self.lean, 0, 0))

	# slide and what it carries

	def slide(self, inside: bool) -> Shape:
		b: float = self.bore
		w: float = self.half
		front: float = self.muzzle + 1.2
		long: Point = (front - 4, self.rear + 4)
		around: Shape = union(rod("z", w, *long, at=(0, b + 0.4)), block((-w, w), (self.seam - 5, b + 0.4), long))
		ends: list[Shape] = [plane(0, 0, -1, -front), plane(0, 0, 1, self.rear), plane(0, -1, 0, -self.seam - 0.06)]
		body: Shape = both(around, *ends, smooth=0.9)
		# in front the sides end higher, and the tunnel of the spring shows
		body = cut(body, block((-WIDE, WIDE), (0, 24.0), (front - 9, self.dust - 1.5), 3.5), smooth=0.8)
		tunnel: Shape = both(union(rod("z", 7.9, front - 4, self.dust + 0.0, at=(0, self.spring)),
		                           block((-7.9, 7.9), (self.spring, 27), (front - 4, self.dust))),
		                     plane(0, 0, -1, -front), smooth=0.9)
		solid: Shape = union(body, tunnel, smooth=0.6)
		holes: list[Shape] = [
			rod("z", 8.9, front - 1, -185.5, at=(0, b)),
			rod("z", 8.8, -186, self.breech + 0.1, at=(0, b)),
			rod("z", 6.45, front - 1, self.dust + 1, at=(0, self.spring)),
			block((-8.2, 8.2), (0, 28), (self.dust - 0.01, self.breech + 0.1)),
			block((-8.2, 8.2), (0, 24.6), (self.breech - 1, 0)),
			block((-5.6, 5.6), (0, 25.4), (self.breech - 1, 0)),
			# the grooves that run on the rails of the frame
			block((-9.6, 9.6), (22.0, 24.0), (self.dust - 1, 0)),
			# where the bed of the firing pin stop is
			block((-4.9, 4.9), (24, 38.6), (self.rear - 0.35, self.rear + 1)),
			# notches for the slide stop: to hold it, and to take it out
			block((-WIDE, -8.0), (self.seam - 3, 23.2), (-134.5, -128.0), 0.5),
			rod("x", 3.4, -WIDE, -8.0, at=(self.seam, -92.0)),
			# and for the thumb safety
			block((-WIDE, -9.0), (self.seam - 3, 22.2), (-29.0, -24.5), 0.5),
		]
		# the locking lugs of the barrel go here
		for z in self.lugs:
			holes.append(both(rod("z", 10.1, z - 2.6, z + 2.6, at=(0, b)), plane(0, -1, 0, -b - 1.5)))
		# serrations, 1.6 mm apart
		teeth: list[Shape] = grooves((w + 0.05, 30.0, -44.8), (0, 0, 1.6), 20, (0.95, 22, 0.95), (0, math.pi / 4, 0))
		holes.append(mirror(*teeth))
		if inside:
			holes.append(rod("z", 2.7, self.breech + 3, self.rear + 1, at=(0, b)))
			holes.append(rod("z", 1.1, self.breech - 1, self.breech + 4, at=(0, b)))
		# the edge of the ejection port is broken, the other cuts are sharp
		port: Shape = block((-2.5, WIDE), (b - 1.5, WIDE), (self.breech - 47.0, self.breech + 0.6), 2.2)
		solid = cut(cut(solid, *holes), port, smooth=0.9)
		# the claw of the extractor beside the face of the breech
		claw: Shape = block((6.3, 8.2), (b - 2.2, b + 1.6), (self.breech - 1.6, self.breech + 2), 0.4)
		return union(solid, claw)

	def sights(self) -> Shape:
		top: float = self.bore + 0.4 + self.half
		front: Shape = prism([(-190, top - 1.2), (-190, top + 1.2), (-188.3, top + 4.4), (-183.0, top + 4.8), (-178.5, top + 1.0), (-178.5, top + 0.5), (-179.5, top - 1.2)], (-1.3, 1.3), 0.35)
		rear: Shape = prism([(-23.5, top - 1.6), (-22.5, top + 0.8), (-17.8, top + 5.2), (-13.4, top + 5.2), (-13.4, top - 1.6)], (-8.0, 8.0), 0.5)
		rear = cut(rear, block((-1.6, 1.6), (top + 2.5, 60), (-30, -5)))
		return union(front, rear)

	def firing_pin_stop(self) -> Shape:
		plate: Shape = block((-4.65, 4.65), (25.5, 38.3), (self.rear - 1.0, self.rear - 0.05), 0.3)
		pin: Shape = rod("z", 1.25, self.rear - 1, self.rear + 0.45, at=(0, self.bore), round_=0.3)
		extractor: Shape = rod("z", 2.4, self.rear - 1, self.rear + 0.12, at=(7.4, 33.5), round_=0.2)
		return union(cut(plate, rod("z", 1.75, self.rear - 0.6, self.rear + 1, at=(0, self.bore))), pin, extractor)

	def bushing(self) -> Shape:
		b: float = self.bore
		front: float = self.muzzle + 0.25
		collar: Shape = union(rod("z", 9.3, front, front + 1.6, at=(0, b), round_=0.4),
		                      block((-4.6, 4.6), (self.spring + 3.6, b), (front, front + 1.6), 0.4), smooth=1.5)
		tube: Shape = rod("z", 8.8, front + 0.5, front + 11, at=(0, b))
		return cut(union(collar, tube), rod("z", 7.5, front - 1, front + 12, at=(0, b)), smooth=1.0)

	def plug(self) -> Shape:
		front: float = self.muzzle + 0.7
		cup: Shape = cut(rod("z", 6.3, front, front + 42, at=(0, self.spring), round_=0.7), rod("z", 5.75, front + 1.6, front + 43, at=(0, self.spring)))
		ring: Shape = cut(rod("z", 4.6, front - 1, front + 0.6, at=(0, self.spring)), rod("z", 3.4, front - 2, front + 2, at=(0, self.spring)))
		return cut(cup, ring)

	# barrel

	def barrel(self) -> Shape:
		b: float = self.bore
		m: float = self.muzzle
		e: float = self.breech
		tube: Shape = rod("z", 7.35, m, -120, at=(0, b), round_=0.6)
		chamber: Shape = rod("z", 8.45, -141, e - 1.6, at=(0, b), round_=0.6)
		hood: Shape = both(rod("z", 8.45, -90, e - 0.1, at=(0, b)), block((-5.6, 5.6), (b + 2, 50), (-90, e - 0.1)))
		lugs: list[Shape] = [both(rod("z", 9.75, z - 2.1, z + 2.1, at=(0, b), round_=0.3), plane(0, -1, 0, -b - 1.8)) for z in self.lugs]
		foot: Shape = prism([(-103, 27), (-101.5, 21.0), (-97, 19.8), (-87, 19.8), (-81, 23), (-79, 27)], (-4.3, 4.3), 0.7)
		solid: Shape = union(tube, chamber, hood, *lugs, foot)
		lands: list[Shape] = []
		for i in range(6):
			angle: float = 2 * math.pi * i / 6
			lands.append(rod("z", 1.6, m - 2, e - 22, at=(4.2 * math.cos(angle), 4.2 * math.sin(angle))))
		rifling: Shape = union(twist(2 * math.pi / 406, *lands), loc=(0, b, 0))
		return cut(solid, rod("z", 5.6, m - 1, e - 20, at=(0, b)), rifling, rod("z", 6.1, e - 23, e + 1, at=(0, b)),
		           funnel(7.0, 5.6, m - 0.7, m + 0.75, at=(0, b)),
		           # the ramp for the cartridges, the place of the extractor, the slot of the link
		           make("cylinder", radius=6.3, height=20.0, loc=(0, 25.6, e + 0.5), rot=(QUARTER + 0.62, 0, 0)),
		           block((5.4, 12), (b - 3, b + 2.4), (e - 3.4, e + 1)),
		           block((-1.7, 1.7), (17, 25.6), (-98, -85), 0.5))

	def link(self) -> Shape:
		y, z = self.stop
		plate: Shape = union(rod("x", 3.9, -1.5, 1.5, at=(y, z)), rod("x", 2.8, -1.5, 1.5, at=(y + 9, z)), block((-1.5, 1.5), (y, y + 9), (z - 3.0, z + 3.0)), smooth=0.6)
		return union(cut(plate, rod("x", 2.75, -3, 3, at=(y, z))), rod("x", 1.4, -4.4, 4.4, at=(y + 9, z)))

	# frame

	def grip_body(self) -> Shape:
		"""The outer form of the grip with housing and grip safety, without the tang."""
		return self.leaning(self.grip_block())

	def grip_block(self) -> Shape:
		"""The same in the coordinates of the grip."""
		slab: Shape = block((-self.frame, self.frame), (-80.5, 45), (-40, 50))
		front: Shape = both(slab, plane(0, 0, -1, 20.6), smooth=9)
		return both(front, plane(0, 0, 1, 31.0), smooth=6)

	def safety_region(self) -> list[Point]:
		return [(2.5, 14), (-7, 1.5), (-1.6, -33), (40, -20), (40, 14)]

	def housing_region(self) -> list[Point]:
		"""In the coordinates of the grip, as (v, h)."""
		return [(23.5, -36.5), (21.0, -90), (45, -90), (45, -36.5)]

	def frame_solid(self) -> Shape:
		w: float = self.frame
		s: float = self.seam
		cover: Shape = both(block((-w, w), (7.9, s + 20), (self.dust - 20, -75), 5.0), plane(0, 0, -1, -self.dust), plane(0, 0, 1, -95), smooth=0.8)
		upper: Shape = both(block((-w, w), (6.3, s + 20), (-125, 30), 4.5), plane(0, -9, -3.1, 3.1 * 108 - 9 * 9.4), plane(0, 0, 1, 9), smooth=0.8)
		upper = cut(upper, rod("x", 16.5, -WIDE, WIDE, at=(27.3, 8.5)), smooth=0.8)
		guard: Shape = cut(prism([(-108.5, 12), (-105.5, -10), (-94, -23.0), (-46, -23.4), (-46, 12)], (-6.4, 6.4), 2.0, 9.0),
		                   prism([(-101, 6.3), (-99.5, -9), (-91, -18.6), (-52.5, -18.6), (-59, 6.3)], (-WIDE, WIDE), 0, 7.0), smooth=1.6)
		grip: Shape = both(self.grip_body(), plane(0, 1, 0, 9.0))
		grip = cut(grip, rod("x", 16.5, -WIDE, WIDE, at=(27.3, 8.5)), smooth=0.8)
		return both(union(cover, upper, union(guard, grip, smooth=5.0)), plane(0, 1, 0, s))

	def frame_mesh(self, inside: bool) -> Shape:
		s: float = self.seam
		w: float = self.frame
		solid: Shape = self.frame_solid()
		rails: list[Shape] = [block((6.2, 7.9), (s - 2, 24.2), (-104, self.rear - 1.0), 0.2), block((7, 9.35), (22.2, 23.8), (-104, self.rear - 1.0), 0.2)]
		tube: Shape = both(union(rod("z", 2.4, -58, -31, at=(-11.0, 16.6), round_=0.5), block((-11, -9), (14.6, 18.6), (-58, -31))))
		solid = union(solid, mirror(*rails), tube)
		holes: list[Shape] = [
			# bed of the slide's tunnel, of the barrel and of its foot
			union(rod("z", 8.25, self.dust - 1, -104, at=(0, self.spring)), block((-8.25, 8.25), (self.spring, 40), (self.dust - 1, -104))),
			rod("z", 8.7, -106, -62, at=(0, self.bore - 2.8)),
			block((-5.0, 5.0), (10.5, 40), (-104.5, -71)),
			make("cylinder", radius=6.6, height=22.0, loc=(0, 25.0, -66.0), rot=(QUARTER + 0.62, 0, 0)),
			# the well of the magazine
			self.leaning(self.well(0.3, (-95, 45))),
			self.leaning(prism([(19.5, -83.0), (-19.4, -83.0), (-17.2, -78.0), (17.3, -78.0)], (-8.0, 8.0), 0, 0)),
			# trigger, slide stop, hammer
			block((-3.45, 3.45), (-8.4, 5.0), (-64, -45), 0.4),
			rod("x", 2.6, -WIDE, WIDE, at=self.stop),
			block((-4.5, 4.5), (1.5, 40), (-21, 30)),
			# button of the magazine
			rod("x", 4.4, -WIDE, 0, at=self.button()),
			rod("x", 3.7, -1, WIDE, at=self.button()),
		]
		if inside:
			holes.append(block((-6, 6), (-16, 18), (-22, -5), 1.0))
		# the grip safety and the housing of the mainspring stand here
		solid = cut(solid, prism(self.safety_region(), (-WIDE, WIDE)), self.leaning(prism(self.housing_region(), (-WIDE, WIDE))), smooth=0.9)
		return cut(solid, *holes)

	def well(self, more: float, h: Point) -> Shape:
		"""The outer form of the magazine, round in front, made larger by @more."""
		tube: Shape = block((-6.85 - more, 6.85 + more), h, (-60, 17.0 + more))
		return both(tube, plane(0, 0, -1, 16.9 + more), smooth=8.0)

	def button(self) -> Point:
		z, y = self.world(-3.5, -15.2)
		return (y, z)

	def housing(self, inside: bool) -> Shape:
		"""In the coordinates of the grip, for its lines run along it."""
		region: Shape = prism(self.housing_region(), (-WIDE, WIDE))
		body: Shape = both(self.grip_block(), grow(-0.1, region), smooth=0.9)
		lines: list[Shape] = [make("box", size=[0.75, 37.0, 0.75], loc=(-6.0 + 1.2 * i, -58.5, 31.0), rot=(0, math.pi / 4, 0)) for i in range(11)]
		holes: list[Shape] = lines
		if inside:
			holes = lines + [rod("y", 3.6, -76, -30, at=(0, 26.6))]
		return cut(body, *holes)

	def grip_safety(self) -> Shape:
		region: Shape = prism(self.safety_region(), (-WIDE, WIDE))
		tang: Shape = both(prism([(-10, 11.5), (4, 9.6), (12, 7.2), (19.3, 7.6), (18.9, 4.4), (15, 1.2), (6, -2), (-10, -6)], (-self.frame, self.frame), 1.6, 3.0),
		                   union(rod("y", self.frame, -20, 20, at=(0, 9.0)), block((-self.frame, self.frame), (-20, 20), (-20, 9.0))), smooth=2.0)
		bump: Shape = self.leaning(make("ellipsoid", radii=[7.0, 13.0, 3.0], loc=(0, -25, 30.2)))
		body: Shape = union(both(self.grip_body(), plane(0, 1, 0, 9)), tang, smooth=9.0)
		body = union(body, bump, smooth=5.0)
		body = both(body, grow(-0.1, region), smooth=0.9)
		return cut(body, block((-4.7, 4.7), (6.6, 40), (-30, 12.5), 0.6), rod("x", 13.0, -4.7, 4.7, at=(20.3, 13.0)), smooth=0.5)

	def pins(self) -> Shape:
		"""The ends of the pins and the button of the magazine."""
		y, z = self.button()
		w: float = self.frame
		parts: list[Shape] = [
			mirror(rod("x", 1.6, w - 1, w + 0.25, at=(9.6, -17.5), round_=0.25), rod("x", 1.9, w - 1, w + 0.25, at=self.hammer, round_=0.25)),
			cut(rod("x", 3.5, 4, w + 0.2, at=(y, z), round_=0.3), block((w - 0.6, w + 2), (y - 4.4, y + 4.4), (z - 0.5, z + 0.5))),
		]
		button: Shape = rod("x", 4.2, -w - 2.6, -4, at=(y, z), round_=0.7)
		cuts: list[Shape] = []
		for i in range(-3, 4):
			cuts.append(make("box", size=[0.6, 9, 0.6], loc=(-w - 2.6, y, z + 1.1 * i), rot=(0, math.pi / 4, 0)))
			cuts.append(make("box", size=[0.6, 0.6, 9], loc=(-w - 2.6, y + 1.1 * i, z), rot=(0, 0, math.pi / 4)))
		return union(*parts, cut(button, *cuts))

	# grips: in the coordinates of the grip, for the grain runs along it

	def panel(self, side: int) -> Shape:
		"""One of the two panels as a solid; @side is 1 for the right one."""
		w: float = self.frame
		outline: list[Point] = [(-14.2, -77.5), (20.5, -77.5), (20.5, 2.0), (12.0, 13.5), (-14.2, 19.5)]
		form: Shape = prism(outline, (w + 0.05, w + 6.6) if side > 0 else (-w - 6.6, -w - 0.05), 0.0, 4.0)
		# rounded from front to back
		form = both(form, make("cylinder", radius=44.0, height=200.0, loc=(side * (w + 6.4 - 44.0), -30, 3.0)), smooth=2.2)
		c: float = math.cos(self.lean)
		s: float = math.sin(self.lean)
		by, bz = self.button()
		dy: float = by - self.middle[1]
		dz: float = bz - self.middle[0]
		cuts: list[Shape] = [rod("x", 5.6, -WIDE, WIDE, at=(dy * c - dz * s, dy * s + dz * c))]
		if side < 0:
			# room for the thumb safety
			dy, dz = 11.0 - self.middle[1], -3.0 - self.middle[0]
			cuts.append(rod("x", 9.0, -WIDE, WIDE, at=(dy * c - dz * s, dy * s + dz * c)))
		return cut(form, *cuts, smooth=0.8)

	screws: list[Point] = [(8.0, 3.0), (-69.5, 3.0)]        # (h, v)

	def field(self, side: int) -> Shape:
		"""What of a panel is checkered: all but its rim and a diamond round each screw."""
		x: Point = (12.4, WIDE) if side > 0 else (-WIDE, -12.4)
		area: Shape = prism([(-11.4, -74.8), (17.7, -74.8), (17.7, 1.0), (10.6, 10.6), (-11.4, 16.0)], x, 0.0, 3.0)
		diamonds: list[Shape] = [prism([(v - 9.5, h), (v, h - 14.5), (v + 9.5, h), (v, h + 14.5)], (-WIDE, WIDE)) for h, v in self.screws]
		c: float = math.cos(self.lean)
		s: float = math.sin(self.lean)
		by, bz = self.button()
		dy: float = by - self.middle[1]
		dz: float = bz - self.middle[0]
		diamonds.append(rod("x", 8.0, -WIDE, WIDE, at=(dy * c - dz * s, dy * s + dz * c)))
		if side < 0:
			dy, dz = 11.0 - self.middle[1], -3.0 - self.middle[0]
			diamonds.append(rod("x", 11.8, -WIDE, WIDE, at=(dy * c - dz * s, dy * s + dz * c)))
		return cut(area, *diamonds)

	def panel_wood(self, side: int) -> Shape:
		holes: list[Shape] = [rod("x", 3.9, -WIDE, WIDE, at=(h, v)) for h, v in self.screws]
		return cut(self.panel(side), self.field(side), *holes, smooth=0.3)

	def panel_field(self, side: int) -> Shape:
		return both(grow(-0.15, self.panel(side)), self.field(side))

	def screw(self) -> Shape:
		"""Looks along +X, its head at the origin."""
		head: Shape = both(rod("x", 3.75, -5.5, 0.0, round_=0.3), make("sphere", radius=11.0, loc=(-11.0, 0, 0)), smooth=0.3)
		return cut(head, block((-1.0, 1), (-5, 5), (-0.55, 0.55)))

	# controls

	def slide_stop(self) -> Shape:
		y, z = self.stop
		w: float = self.frame + 0.15
		pin: Shape = rod("x", 2.5, -w - 1, w + 0.5, at=(y, z), round_=0.4)
		eye: Shape = rod("x", 4.4, -w - 2.6, -w, at=(y, z), round_=0.4)
		arm: Shape = prism([(z, y + 3.2), (z, y - 3.6), (-64, 11.8), (-61, 15.4), (-66, 17.4), (z + 9, 17.4)], (-w - 2.6, -w), 0.6, 1.4)
		lug: Shape = prism([(-80.5, 14), (-79.7, 19.75), (-76.2, 19.75), (-74.5, 14)], (-11.6, -w), 0.3)
		pad: Shape = prism([(-75.5, 13.6), (-73, 18.7), (-62.5, 18.7), (-60.5, 14.0), (-63, 11.8), (-73, 11.8)], (-15.4, -w - 2.0), 0.9, 2.0)
		pad = cut(pad, *grooves((-15.4, 15.4, -72.0), (0, 0, 1.35), 8, (0.8, 12, 0.8), (0, math.pi / 4, 0)))
		return union(pin, union(eye, arm, smooth=1.5), lug, pad)

	def thumb_safety(self) -> Shape:
		w: float = self.frame + 0.15
		y, z = 10.6, -1.8
		plate: Shape = union(rod("x", 5.6, -w - 2.4, -w, at=(y, z - 1.5), round_=0.5),
		                     prism([(-28.5, 19.0), (-28.5, 15.6), (-14, 13.2), (-6, 5.4), (0, 9), (-5, 15.8), (-12, 19.0)], (-w - 2.4, -w), 0.6, 2.0), smooth=2.0)
		shelf: Shape = prism([(-29.0, 18.9), (-29.0, 16.2), (-26, 14.8), (-15.5, 14.0), (-13, 16.4), (-14.0, 18.9)], (-16.4, -w - 1.5), 0.9, 1.8)
		shelf = cut(shelf, *grooves((-16.4, 16.5, -27.4), (0, 0, 1.35), 10, (0.8, 9, 0.8), (0, math.pi / 4, 0)))
		pin: Shape = rod("x", 2.4, 5, w + 0.3, at=(y, z), round_=0.4)
		return union(plate, shelf, pin, rod("x", 1.7, -w - 2.75, -w, at=(y, z - 1.5), round_=0.3))

	def trigger(self) -> Shape:
		shoe: Shape = prism([(-70.0, -9.4), (-67.6, 4.5), (-56.5, 4.5), (-56.5, -7.8), (-58, -8.2), (-65, -10.4)], (-3.2, 3.2), 0.8)
		return cut(shoe, rod("x", 15.0, -WIDE, WIDE, at=(-1.6, -81.8)),
		           *grooves((-2.1, -2.5, -66.8), (1.05, 0, 0), 5, (0.45, 11, 0.45), (0, math.pi / 4, 0)), smooth=0.5)

	def hammer_shape(self) -> Shape:
		y, z = self.hammer

		def at(points: list[Point]) -> list[Point]:
			return [(z + p[0], y + p[1]) for p in points]

		foot: Shape = rod("x", 5.6, -4, 4, at=(y, z + 0.6), round_=0.4)
		body: Shape = prism(at([(-0.35, 0), (-0.35, 23.0), (1.2, 24.6), (5.4, 23.4), (7.0, 17), (6.2, 0)]), (-4.0, 4.0), 0.8)
		spur: Shape = prism(at([(1.0, 24.6), (13.6, 24.6), (15.4, 22.6), (14.6, 21.0), (11.0, 18.9), (4.0, 15.5)]), (-3.7, 3.7), 1.0, 2.0)
		solid: Shape = union(foot, body, spur, smooth=2.5)
		return cut(solid, rod("x", 2.0, -5, 5, at=(y, z)),
		           *[make("box", size=[9, 0.7, 0.7], loc=(0, y + 24.75, z + 7.6 + 1.2 * i), rot=(math.pi / 4, 0, 0)) for i in range(6)], smooth=0.2)

	# magazine

	def magazine(self) -> Shape:
		tube: Shape = self.well(0.0, (-81.0, 45))
		hollow: Shape = self.well(-0.9, (-79.5, 46))
		dots: list[Shape] = [rod("x", 1.5, -WIDE, WIDE, at=(-66.0 + 12.2 * i, 8.5)) for i in range(7)]
		box: Shape = both(self.leaning(cut(tube, hollow, *dots)), plane(0, 1, 0, 23.4))
		# lips that close over the cartridges
		lips: Shape = both(self.leaning(cut(tube, block((-4.4, 4.4), (-90, 50), (-20, 13.5)))),
		                   block((-6.85, 6.85), (22.0, 23.4), (-80, 0)), plane(0, 0, -1, 49.0))
		floor: Shape = self.leaning(block((-7.6, 7.6), (-83.0, -80.75), (-20.4, 18.4), 0.7))
		return union(cut(box, block((-WIDE, WIDE), (17.0, 40), (-90, -52.0)), smooth=0.4), lips, floor)

	def follower(self) -> Shape:
		plate: Shape = prism([(-60, 19.4), (-58, 21.3), (-31, 21.3), (-31, 19.4)], (-4.9, 4.9), 0.5)
		leg: Shape = self.leaning(block((-5.0, 5.0), (8.0, 24.0), (-14.8, -13.8), 0.2))
		wire: list[Vector] = []
		for i in range(18):
			wire.append((0.0, 21.0 - 5.8 * i, -13.5 if i % 2 else 13.5))
		spring: list[Shape] = []
		for a, b in zip(wire, wire[1:]):
			# a flattened coil: two wires side by side, joined round the ends
			spring.append(capsule((3.6, a[1], a[2]), (3.6, b[1], b[2]), 0.55))
			spring.append(capsule((-3.6, a[1], a[2]), (-3.6, b[1], b[2]), 0.55))
		for a in wire:
			spring.append(capsule((3.6, a[1], a[2]), (-3.6, a[1], a[2]), 0.55))
		return union(plate, leg, both(self.leaning(*spring), plane(0, 1, 0, 19.6)))

	# what only a cutaway shows

	def firing_pin(self) -> Shape:
		b: float = self.bore
		return union(rod("z", 2.1, self.rear - 16, self.rear + 0.4, at=(0, b), round_=0.3), rod("z", 0.95, self.breech + 0.6, self.rear - 10, at=(0, b)),
		             coil(1.75, 0.35, 1.9, 21, self.breech + 4, (0, b), 10))

	def lockwork(self) -> Shape:
		sear: Shape = union(rod("x", 2.9, -2.6, 2.6, at=(9.6, -17.5)), prism([(-19.5, 9), (-14.4, 14.6), (-13.2, 14.0), (-15.5, 8)], (-2.6, 2.6), 0.4),
		                    prism([(-20, 10), (-20.5, -3), (-18.7, -3), (-16, 8)], (-2.6, 2.6), 0.4), smooth=0.8)
		link: Shape = prism([(-22.4, -2), (-22.4, 24.0), (-20.6, 24.0), (-20.6, -2)], (-1.4, 1.4), 0.4)
		return union(sear, link)

	def mainspring(self) -> Shape:
		z0, y0 = self.world(-34.0, 26.6)
		strut: Shape = capsule((0, 6.5, -4.0), (0, y0, z0), 1.0)
		top: Shape = self.leaning(rod("y", 3.1, -39, -34, at=(0, 26.6), round_=0.6))
		# a coil along the grip
		wire: Shape = union(coil(2.5, 0.5, 2.2, 15, 0.0, (0, 0), 12), loc=(0, -39, 26.6), rot=(QUARTER, 0, 0))
		return union(strut, top, self.leaning(wire))

	def guide(self) -> Shape:
		z: float = -104.0
		return union(rod("z", 7.0, z - 1.6, z - 0.1, at=(0, self.spring), round_=0.3), rod("z", 3.7, z - 24, z, at=(0, self.spring), round_=0.8))

	# all together

	def write(self) -> None:
		gun: Gun = self.gun
		stop: Vector = (0.0, *self.stop)
		pin: Vector = (0.0, *self.hammer)
		grip: Vector = (0.0, self.middle[1], self.middle[0])
		breech: Vector = (0.0, self.bore, self.breech)
		shoe: Vector = (0.0, -2.0, -66.0)
		safety: Vector = (0.0, 10.6, -1.8)

		both_: dict[str, str] = {}

		def mesh(name: str, comment: str, shape: Shape, cell: float, origin: Vector = (0.0, 0.0, 0.0), **more: Any) -> None:
			both_[name] = gun.mesh(name, comment, shape, cell, origin, **more)

		mesh("sights", "Front and rear sight.", self.sights(), 0.4)
		mesh("firing-pin-stop", "The plate at the rear end of the slide, the firing pin in it, and the end of the extractor.", self.firing_pin_stop(), 0.3)
		mesh("bushing", "It holds the muzzle in the slide, and the plug of the spring.", self.bushing(), 0.3, (0.0, self.bore, self.muzzle))
		mesh("barrel", "Barrel with hood, two locking lugs, foot, rifling.", self.barrel(), 0.35, self.tilt)
		mesh("link", "The link under the barrel.", self.link(), 0.3, stop)
		mesh("grip-safety", "Grip safety with its tang.", self.grip_safety(), 0.4, safety)
		mesh("pins", "Ends of the pins, button of the magazine.", self.pins(), 0.3)
		mesh("grip-screw", "A slotted screw.", self.screw(), 0.25)
		for side, name in ((1, "right"), (-1, "left")):
			mesh(f"grip-{name}", "Walnut panel, in the coordinates of the grip.", self.panel_wood(side), 0.45, uv=0.06)
			mesh(f"grip-{name}-checkered", "The checkered part of the panel.", self.panel_field(side), 0.6, uv=0.015)
		mesh("slide-stop", "Slide stop with its pin.", self.slide_stop(), 0.35, stop)
		mesh("thumb-safety", "Thumb safety, left.", self.thumb_safety(), 0.35, safety)
		mesh("trigger", "Trigger.", self.trigger(), 0.35, shoe)
		mesh("hammer", "Hammer with a spur, fallen.", self.hammer_shape(), 0.35, pin)
		mesh("follower", "Follower and spring of the magazine.", self.follower(), 0.35, grip, simplify=0.03, shading=12.0)
		mesh("spring-guide", "Guide of the recoil spring.", self.guide(), 0.35)
		length: float = -105.7 - (self.muzzle + 2.4)
		pitch: float = length / self.turns / 3
		mesh("recoil-spring", "Three turns of the recoil spring; a gun has several of these in a row.",
		     coil(5.0, 0.52, pitch, 3, 0.0, (0, 0)), 0.3, simplify=0.03, shading=14.0)
		whole: list[tuple[str, str, Callable[[bool], Shape], float, Vector]] = [
			("slide", "The slide.", self.slide, 0.4, (0.0, 0.0, 0.0)),
			("frame", "The frame.", self.frame_mesh, 0.4, (0.0, 0.0, 0.0)),
			("spring-plug", "The plug in front of the recoil spring.", lambda inside: self.plug(), 0.3, (0.0, 0.0, 0.0)),
			("magazine", "Magazine for seven rounds.", lambda inside: self.magazine(), 0.4, grip),
		]
		# the housing is made in the coordinates of the grip
		whole.append(("housing", "Housing of the mainspring.", self.housing, 0.4, (0.0, 0.0, 0.0)))
		for name, comment, make_, cell, origin in whole:
			# large flat sides show the smallest fault in the shading
			fine: float = 0.4 if name in ("slide", "frame") else 1.5
			mesh(name, comment, make_(False), cell, origin, shading=fine)
			# what is left of it in the cutaway, and the painted layer where it was cut
			solid: Shape = make_(True)
			mesh(f"{name}-cut", comment + " Its left half.", both(solid, plane(1, 0, 0, -0.5)), cell, origin, shading=fine)
			mesh(f"{name}-face", comment + " The face where it was cut.", both(solid, block((-0.5, 0.5), (-140, 90), (-260, 80))), cell, origin)
		mesh("grip-safety-cut", "Grip safety, its left half.", both(self.grip_safety(), plane(1, 0, 0, -0.5)), 0.45, safety)
		mesh("grip-safety-face", "Grip safety, the face where it was cut.", both(self.grip_safety(), block((-0.5, 0.5), (-140, 90), (-260, 80))), 0.45, safety)
		mesh("sights-cut", "Front and rear sight, left half.", both(self.sights(), plane(1, 0, 0, 0.5)), 0.4)
		mesh("bushing-cut", "Bushing, its left half.", both(self.bushing(), plane(1, 0, 0, 0.5)), 0.4, (0.0, self.bore, self.muzzle))
		mesh("pins-cut", "Pins and button, left half.", both(self.pins(), plane(1, 0, 0, 0.5)), 0.3)
		mesh("firing-pin", "Firing pin with its spring.", self.firing_pin(), 0.3, simplify=0.03, shading=12.0)
		mesh("lockwork", "Sear and disconnector.", self.lockwork(), 0.35)
		mesh("mainspring", "Strut and mainspring of the hammer.", self.mainspring(), 0.35, simplify=0.03, shading=12.0)

		def tree(name: str, open_: bool) -> Node:
			def halves(node: str, mesh_: str, material: str, at: Vector = (0.0, 0.0, 0.0), turn: float = 0.0) -> Node:
				"""A part as it is, or its left half with a painted face."""
				if not open_:
					return Node(node, at, both_[mesh_], material, turn)
				return Node(node, at, both_[mesh_ + "-cut"], material, turn).add(Node(node + "Face", at, both_[mesh_ + "-face"], "cut-face.rmat"))

			part: str = "-cut" if open_ else ""
			slide: Node = halves("Slide", "slide", "blued.rmat").add(
				Node("Sights", mesh=both_["sights" + part], material="dark-steel.rmat"),
				Node("Bushing", (0.0, self.bore, self.muzzle), both_["bushing" + part], "bare-steel.rmat"),
				halves("SpringPlug", "spring-plug", "dark-steel.rmat"),
				Node("Port", (self.half, self.bore + 5.0, self.breech - 16.0)))
			slide.add(Node("FiringPin", mesh=both_["firing-pin"], material="bare-steel.rmat") if open_ else
			          Node("FiringPinStop", mesh=both_["firing-pin-stop"], material="dark-steel.rmat"))
			frame: Node = halves("Frame", "frame", "blued.rmat").add(
				halves("MainspringHousing", "housing", "blued-matte.rmat", grip, -self.lean),
				Node("Pins", mesh=both_["pins" + part], material="dark-steel.rmat"),
				Node("SpringGuide", mesh=both_["spring-guide"], material="bare-steel.rmat"))
			for side, word in ((-1, "left"), (1, "right")):
				if open_ and side > 0:
					continue
				title: str = word.capitalize()
				frame.add(Node(f"Panel{title}", grip, both_[f"grip-{word}"], "walnut.rmat", -self.lean),
				          Node(f"Checkering{title}", grip, both_[f"grip-{word}-checkered"], "walnut-checkered.rmat", -self.lean))
			for i, (side, (h, v)) in enumerate([(s, p) for s in ((-1,) if open_ else (-1, 1)) for p in self.screws]):
				z, y = self.world(h, v)
				frame.add(Node(f"Screw{i + 1}", (side * (self.frame + 5.9), y, z), both_["grip-screw"], "dark-steel.rmat", half_turn=side < 0))
			if open_:
				frame.add(Node("Lockwork", mesh=both_["lockwork"], material="bare-steel.rmat"),
				          Node("Mainspring", mesh=both_["mainspring"], material="bare-steel.rmat"))
			spring: Node = Node("RecoilSpring", (0.0, self.spring, self.muzzle + 2.4))
			for i in range(self.turns):
				spring.add(Node(f"Coil{i + 1}", (0.0, self.spring, self.muzzle + 2.4 + length * i / self.turns), both_["recoil-spring"], "bare-steel.rmat"))
			magazine: Node = halves("Magazine", "magazine", "magazine-steel.rmat", grip).add(Node("Follower", grip, both_["follower"], "bare-steel.rmat"))
			magazine.add(Node("GripMagazine", (0.0, -108.0, 2.0), euler=(1.5708, 0.0, 0.0)))
			# a hand over the top of the slide
			slide.add(Node("GripSlide", (0.0, self.bore - 2.0, -29.0), euler=(1.5708, 0.0, -1.5708)))
			return Node(name).add(
				frame, slide,
				Node("Barrel", breech).add(Node("Tilt", self.tilt, both_["barrel"], "bare-steel.rmat")),
				Node("Link", stop, both_["link"], "bare-steel.rmat"),
				Node("Hammer", pin, both_["hammer"], "dark-steel.rmat"),
				Node("Trigger", shoe, both_["trigger"], "dark-steel.rmat").add(Node("TriggerPoint", (0.0, -4.0, -68.5))),
				magazine,
				Node("SlideStop", stop, both_["slide-stop"], "dark-steel.rmat"),
				Node("ThumbSafety", safety, both_["thumb-safety"], "dark-steel.rmat"),
				halves("GripSafety", "grip-safety", "blued-matte.rmat", safety),
				spring,
				Node("GripRight", (0.0, -25.0, -19.5), turn=-self.lean),
				Node("GripLeft", (-3.0, -33.0, -25.0), euler=(-0.3493, -0.4453, 0.1556)),
				Node("Chamber", breech),
				Node("Muzzle", (0.0, self.bore, self.muzzle)).has("{type: air-gun3d, props: {range: 900}}")).has("{type: firearm3d, props: {firearm: pistol-1911}}")

		gun.prefab("pistol-1911", "A pistol of the pattern of 1911. It looks along -Z; the origin is where the web of the hand holds it.", tree("Pistol1911", False))
		gun.prefab("pistol-1911-cutaway", "The same pistol with its right half cut away, as in teaching.", tree("Pistol1911Cutaway", True))


def main() -> int:
	parser: argparse.ArgumentParser = argparse.ArgumentParser(description="Writes the shape, mesh, material and prefab files of the firearms.",
	                                                          epilog="examples:\n  make-firearms.py\n  make-firearms.py --check",
	                                                          formatter_class=argparse.RawDescriptionHelpFormatter)
	parser.add_argument("--check", action="store_true", help="write nothing; exit 1 when a file is not what it would write")
	parser.add_argument("--license", action="store_true", help="print the license and exit")
	arguments: argparse.Namespace = parser.parse_args()
	if arguments.license:
		print("AGPL-3.0-or-later")
		return 0
	writer: Writer = Writer()
	write_common(writer)
	Pistol1911(Gun(writer, "pistol-1911", 0)).write()
	return writer.finish(arguments.check)


if __name__ == "__main__":
	sys.exit(main())
