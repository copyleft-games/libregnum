#!/usr/bin/env python3
# make-vehicles.py - writes the shape, mesh and prefab files of the demo vehicles
#
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# The panels of a car are cut from one surface: a door, the body round it and
# the pane in it need the same curves, or the gaps between them are not even.
# A shape file cannot include another one, so this script writes that surface
# into the file of every panel. The engine reads the YAML files only and never
# needs this script; whoever changes the form of a car changes it here and runs
#
#     ./make-vehicles.py            (writes the folders of all vehicles and common/)
#     ./make-vehicles.py --check    (exit 1 when a file is not what it would write)
#
# Frame: +X forward, +Y up, +Z right, metres, the origin on the ground midway
# between the axles. Only the standard library is used.

import math
import os
import random
import struct
import sys
import zlib

from typing import Any

Shape = dict[str, Any]
Point = tuple[float, float]

ROOT: str = os.path.dirname(os.path.abspath(__file__))
YEAR: str = "2026"
QUARTER: float = 1.5708


# --- writing YAML -----------------------------------------------------------

def number(value: float) -> str:
    """A number without the noise of floating point."""
    text: str = f"{value:.4f}".rstrip("0").rstrip(".")
    return "0" if text in ("-0", "") else text


def flow(value: Any) -> str:
    """A value on one line."""
    if isinstance(value, dict):
        return "{" + ", ".join(f"{k}: {flow(v)}" for k, v in value.items()) + "}"
    if isinstance(value, (list, tuple)):
        return "[" + ", ".join(flow(v) for v in value) + "]"
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, float):
        return number(value)
    return str(value)


def shape_lines(shape: Any, indent: int, names: dict[str, str], seen: set[str]) -> list[str]:
    """A shape over several lines, starting at its first key. What is in the
    file more than once, by its text in @names, is written once and then named
    (a YAML anchor and its aliases)."""
    pad: str = " " * indent
    lines: list[str] = [f"{pad}{key}: {flow(item)}" for key, item in shape.items() if key != "children"]
    if "children" not in shape:
        return lines
    lines.append(f"{pad}children:")
    for child in shape["children"]:
        text: str = flow(child)
        name: str = names.get(text, "")
        if name and text in seen:
            lines.append(f"{pad}  - *{name}")
        elif len(text) < 110:
            lines.append(f"{pad}  - {text}")
        elif name:
            seen.add(text)
            lines.append(f"{pad}  - &{name}")
            lines.extend(shape_lines(child, indent + 4, names, seen))
        else:
            inner: list[str] = shape_lines(child, indent + 4, names, seen)
            inner[0] = f"{pad}  - " + inner[0].lstrip()
            lines.extend(inner)
    return lines


def shape_text(shape: Any) -> str:
    """A shape file."""
    # what comes more than once, not counting what is only inside such a thing
    count: dict[str, int] = {}
    order: list[str] = []

    def visit(item: Any) -> None:
        text: str = flow(item)
        if len(text) >= 110:
            count[text] = count.get(text, 0) + 1
            if count[text] == 1:
                order.append(text)
            else:
                return
        for child in item.get("children", []):
            visit(child)

    visit(shape)
    names: dict[str, str] = {}
    for text in order:
        if count[text] > 1:
            names[text] = "surface" if "surface" not in names.values() and len(text) > 900 else f"part{len(names)}"
    return "\n".join(["version: 1", "shape:"] + shape_lines(shape, 2, names, set()))


# --- shapes -----------------------------------------------------------------

def make(kind: str, name: str = "", loc: Any = None, rot: Any = None, color: Any = None, **params: Any) -> Shape:
    shape: Shape = {"type": kind}
    if name:
        shape["name"] = name
    shape.update({k: v for k, v in params.items() if v is not None})
    if loc is not None:
        shape["location"] = [float(v) for v in loc]
    if rot is not None:
        shape["rotation"] = [float(v) for v in rot]
    if color is not None:
        shape["color"] = color
    return shape


def group(kind: str, children: list[Shape], smooth: float = 0.0, **extra: Any) -> Shape:
    shape: Shape = make(kind, **extra)
    if smooth > 0.0:
        shape["smooth"] = smooth
    shape["children"] = children
    return shape


def box(size: Any, loc: Any = (0, 0, 0), rot: Any = None, round_: float = 0.0, **extra: Any) -> Shape:
    return make("box", size=[float(v) for v in size], round=round_ or None, loc=loc, rot=rot, **extra)


def ellipsoid(radii: Any, loc: Any, **extra: Any) -> Shape:
    return make("ellipsoid", radii=[float(v) for v in radii], loc=loc, **extra)


def sphere(radius: float, loc: Any, **extra: Any) -> Shape:
    return make("sphere", radius=radius, loc=loc, **extra)


def capsule(a: Any, b: Any, radius: float, **extra: Any) -> Shape:
    return make("capsule", **{"from": [float(v) for v in a], "to": [float(v) for v in b]}, radius=radius, **extra)


def cone(a: Any, b: Any, radius: float, radius2: float, **extra: Any) -> Shape:
    return make("round-cone", **{"from": [float(v) for v in a], "to": [float(v) for v in b]},
                radius=radius, radius2=radius2, **extra)


def tube(axis: str, radius: float, height: float, loc: Any = (0, 0, 0), round_: float = 0.0, **extra: Any) -> Shape:
    """A cylinder along x, y or z."""
    turn: Any = {"x": [0, 0, QUARTER], "y": None, "z": [QUARTER, 0, 0]}[axis]
    return make("cylinder", radius=radius, height=height, round=round_ or None, loc=loc, rot=turn, **extra)


def ring(axis: str, radius: float, thick: float, loc: Any = (0, 0, 0), **extra: Any) -> Shape:
    turn: Any = {"x": [0, 0, QUARTER], "y": None, "z": [QUARTER, 0, 0]}[axis]
    return make("torus", radius=radius, radius2=thick, loc=loc, rot=turn, **extra)


def plane(nx: float, ny: float, nz: float, offset: float) -> Shape:
    """Everything with normal . p < offset."""
    length: float = math.sqrt(nx * nx + ny * ny + nz * nz)
    return {"type": "plane", "normal": [nx / length, ny / length, nz / length], "offset": offset / length}


def union(*children: Shape, smooth: float = 0.0, **extra: Any) -> Shape:
    return group("union", list(children), smooth, **extra)


def both(*children: Shape, smooth: float = 0.0, **extra: Any) -> Shape:
    return group("intersect", list(children), smooth, **extra)


def cut(first: Shape, *others: Shape, smooth: float = 0.0, **extra: Any) -> Shape:
    return group("subtract", [first] + list(others), smooth, **extra) if others else first


def grow(distance: float, shape: Shape) -> Shape:
    return {"type": "round", "distance": distance, "children": [shape]} if distance != 0.0 else shape


def mirror(*children: Shape, axis: str = "z", **extra: Any) -> Shape:
    return make("mirror", axis=axis, **extra) | {"children": list(children)}


def outline(points: list[Point], smooth: float = 0.0, by: str = "xy", **extra: Any) -> Shape:
    """A convex outline, endless across: points as (x, y), (x, z) or (z, y)."""
    area: float = sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(points, points[1:] + points[:1]))
    sides: list[Shape] = []
    for a, b in zip(points, points[1:] + points[:1]):
        # the normal points to the right of the way for a counterclockwise outline
        nu: float = (b[1] - a[1]) * (1.0 if area > 0 else -1.0)
        nv: float = (a[0] - b[0]) * (1.0 if area > 0 else -1.0)
        offset: float = nu * a[0] + nv * a[1]
        normal: tuple[float, float, float] = {"xy": (nu, nv, 0.0), "xz": (nu, 0.0, nv), "zy": (0.0, nv, nu)}[by]
        sides.append(plane(*normal, offset))
    return both(*sides, smooth=smooth, **extra)


def ball_through(a: Point, b: Point, radius: float, below: bool = True) -> Shape:
    """A large ball whose surface goes through two points of the side view, its middle below them."""
    mx: float = (a[0] + b[0]) / 2
    my: float = (a[1] + b[1]) / 2
    dx: float = b[0] - a[0]
    dy: float = b[1] - a[1]
    half: float = math.hypot(dx, dy) / 2
    nx: float = -dy / (2 * half)
    ny: float = dx / (2 * half)
    if (ny > 0) == below:
        nx, ny = -nx, -ny
    depth: float = math.sqrt(radius * radius - half * half)
    return sphere(radius, (mx + nx * depth, my + ny * depth, 0))


def spokes(count: int, shape_at: Any) -> list[Shape]:
    """Copies turned round Z."""
    return [union(shape_at(), rot=(0, 0, 2 * math.pi * i / count)) if i else shape_at() for i in range(count)]


def fold(levels: int, item: Shape) -> Shape:
    """2^(levels + 2) even copies of @item round Z, given as it stands at +X."""
    step: float = math.pi / 2 / 2 ** levels
    shape: Shape = union(item, rot=(0, 0, step / 2))
    for level in range(levels):
        # a mirror along the line at this angle
        angle: float = step * 2 ** level
        shape = mirror(union(shape, rot=(0, 0, -angle)), axis="y", rot=(0, 0, angle))
    return mirror(mirror(shape, axis="y"), axis="x")


# --- files ------------------------------------------------------------------

class Writer(object):
    """Collects files and writes or compares them."""

    def __init__(self) -> None:
        self.files: dict[str, str] = {}
        self.dots: dict[str, bytes] = {}

    def add(self, path: str, comment: str, body: str) -> None:
        name: str = os.path.basename(path)
        lines: list[str] = [f"# {name} - written by data/vehicles/make-vehicles.py", "#",
                            f"# Copyright {YEAR} Zach Podbielniak", "# SPDX-License-Identifier: AGPL-3.0-or-later", "#"]
        lines += [("# " + line).rstrip() for line in comment.strip().split("\n")]
        self.files[path] = "\n".join(lines) + "\n" + body.rstrip() + "\n"

    def dot(self, path: str, color: tuple[int, int, int]) -> None:
        """A picture of 4 x 4 pixels of one colour, written once: another zlib packs it otherwise."""
        def chunk(kind: bytes, data: bytes) -> bytes:
            return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

        rows: bytes = (b"\0" + bytes(color) * 4) * 4
        self.dots[path] = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 4, 4, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b"")

    def shape(self, folder: str, name: str, comment: str, shape: Shape, cell: float,
              simplify: float = 0.0004, sharp: bool = False, crease: float = 0.0, smooth: int = 0, shading: float = 0.0) -> str:
        """A shape and its recipe; returns the name of the recipe."""
        self.add(f"{folder}/{name}.shape.yaml", comment, shape_text(shape))
        recipe: list[str] = [f"shape: {name}.shape.yaml", f"cell-size: {number(cell)}"]
        if smooth:
            recipe.append(f"smooth: {smooth}")
        if sharp:
            recipe.append("sharp: true")
        if simplify > 0:
            recipe.append(f"simplify: {simplify:.6f}".rstrip("0"))
        if shading > 0:
            recipe.append(f"simplify-shading: {number(shading)}")
        if crease > 0:
            recipe.append(f"crease: {number(crease)}")
        self.add(f"{folder}/{name}.mesh.yaml", f"See {name}.shape.yaml.", "\n".join(recipe))
        return f"{name}.mesh.yaml"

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
        for path, data in self.dots.items():
            full = os.path.join(ROOT, path)
            if os.path.exists(full):
                continue
            stale += 1
            if check:
                print(f"{path} is missing", file=sys.stderr)
                continue
            with open(full, "wb") as stream:
                stream.write(data)
        print(f"{len(self.files)} files, {stale} {'stale' if check else 'written'}")
        return 1 if check and stale else 0


# --- what the cars are made with --------------------------------------------

GAP: float = 0.0040     # between two panels
PAINT: float = 2.0     # degrees: paint mirrors, and shows shading that is off
EDGE: float = 0.010     # how round their edges are: hard ones would show the grid of the mesher
SKIN: float = 0.030     # thickness of a panel
BLACK: list[float] = [0.032, 0.032, 0.034]


def side_of(s: int, inner: float) -> Shape:
    """The half of the car right (s = 1) or left (-1) of a plane @inner from the middle."""
    return plane(0, 0, -s, -inner)


class Car(object):
    """The curves of one car and the parts cut from them."""

    rollers: list[dict[str, Any]] = []

    def __init__(self, **values: Any) -> None:
        self.v: dict[str, Any] = values

    def __getattr__(self, name: str) -> Any:
        try:
            return self.__dict__["v"][name]
        except KeyError as error:
            raise AttributeError(name) from error

    # The surface is made of large balls and rings only, whose distances are
    # exact: the mesher skips empty space by them, and panels have one thickness.

    def sides(self, extra: float = 0.0) -> Shape:
        """The flanks: half width at the widest place, its height, how round lengthwise and upright."""
        cx, cy, half, long, high = self.side
        return both(*[flank(s, cx, cy, half + extra, long, high) for s in (1, -1)])

    def end(self, front: bool) -> Shape:
        """The rounded nose or tail: a ball in front of what it may not cut."""
        x, y, r = self.nose if front else self.tail
        s: int = 1 if front else -1
        return union(sphere(r, (x - s * r, y, 0)), plane(s, 0, 0, s * (x - s * r) + 0.35 * r))

    def lower(self) -> Shape:
        """The body up to the windows."""
        top: list[Shape] = [
            both(ball_through(*self.bonnet_line), plane(-1, 0, 0, 0.0)),
            both(ball_through(*self.belt_line), plane(1, 0, 0, 0.6), smooth=0.1),
        ]
        solid: Shape = both(self.sides(), union(*top, smooth=0.12), self.end(True), self.end(False),
                            plane(0, -1, 0, -self.floor), smooth=self.soft)
        grooves: list[Shape] = []
        for x, y, r, deep, fade in self.scoops:
            grooves.append(mirror(ring("y", fade, r, (x, y, self.side_z(x, y) - deep + r + fade))))
        return cut(solid, *grooves, smooth=0.04)

    def cabin(self) -> Shape:
        """The windows and the roof as one solid."""
        cx, top, long, across = self.roof
        x, base, upper, high, along = self.glass_side
        # the circle through both half widths, in the section of the car
        dy: float = upper[0] - base[0]
        dz: float = upper[1] - base[1]
        half: float = math.hypot(dy, dz) / 2
        depth: float = math.sqrt(high * high - half * half)
        cy: float = (base[0] + upper[0]) / 2 + dz / (2 * half) * depth
        cz: float = (base[1] + upper[1]) / 2 - dy / (2 * half) * depth
        return both(ball_through(*self.screen), ring("z", long - across, across, (cx, top - long, 0)),
                    ball_through(*self.rear_screen), *[flank(s, x, cy, cz + high, along, high) for s in (1, -1)],
                    plane(0, -1, 0, -0.6), smooth=0.09)

    def flares(self) -> Shape:
        """What the arches stand out by."""
        parts: list[Shape] = []
        for x, y, r, wide in self.arches:
            parts.append(both(tube("z", r + 0.045, 2.4, (x, y, 0)), self.sides(wide), smooth=0.02))
        return both(union(*parts), plane(0, -1, 0, -self.floor), self.end(True), self.end(False), smooth=0.02)

    def solid(self) -> Shape:
        """The outer surface of the car."""
        parts: list[Shape] = [union(self.lower(), self.cabin(), smooth=0.05), self.flares()]
        body: Shape = union(*parts, smooth=0.035)
        return union(body, *self.extra, smooth=0.03) if self.extra else body

    def skin(self, thick: float = SKIN, sunk: float = 0.0) -> Shape:
        return cut(grow(-sunk, self.solid()), grow(-sunk - thick, self.solid()))

    # the outlines of the panels

    def arch_holes(self, more: float = 0.0) -> list[Shape]:
        return [tube("z", r + more, 0.9, (x, y, s * 0.95)) for x, y, r, _ in self.arches for s in (1, -1)]

    def door(self, s: int) -> Shape:
        return both(outline(self.door_line, 0.035), side_of(s, 0.35))

    def bonnet(self) -> Shape:
        back, front, half, nose = self.bonnet_plan
        return both(plane(-1, 0, 0, -back), tube("y", nose, 4.0, (front - nose, 0.6, 0)),
                    outline([(back - 1, -half - 0.03), (back, -half - 0.02), (front, -half + 0.05), (front + 1, -half + 0.10),
                             (front + 1, half - 0.10), (front, half - 0.05), (back, half + 0.02), (back - 1, half + 0.03)], 0.0, "xz"),
                    plane(0, -1, 0, -self.bonnet_low), smooth=0.05)

    def boot(self) -> Shape:
        return both(*[outline(line, 0.02, by) for line, by in self.boot_lines], smooth=0.04)

    def front_bumper(self) -> Shape:
        return outline(self.bumper_front)

    def rear_bumper(self) -> Shape:
        return outline(self.bumper_rear)

    def lamp_front(self, s: int) -> Shape:
        size, at, turn, tilt = self.headlamp
        return union(box(size, rot=(s * tilt, 0, 0), round_=0.028), loc=(at[0], at[1], s * at[2]), rot=(0, -s * turn, 0))

    def lamp_rear(self, s: int) -> Shape:
        size, at, turn, tilt = self.tail_lamp
        return union(box(size, rot=(s * tilt, 0, 0), round_=0.022), loc=(at[0], at[1], s * at[2]), rot=(0, s * turn, 0))

    def lamps(self) -> list[Shape]:
        return [f(s) for f in (self.lamp_front, self.lamp_rear) for s in (1, -1)]

    def screen_hole(self) -> Shape:
        """The windscreen as seen from above."""
        return both(outline(self.screen_plan, 0.05, "xz"), plane(0, -1, 0, -0.8), plane(-1, 0, 0, 0.6))

    def rear_hole(self) -> Shape:
        return both(outline(self.rear_plan, 0.05, self.rear_by), plane(0, -1, 0, -0.75), plane(1, 0, 0, -0.45))

    def band(self) -> Shape:
        """The dark band of the side windows."""
        return both(outline(self.band_line, 0.03), union(side_of(1, 0.4), side_of(-1, 0.4)))

    def band_rear(self) -> Shape:
        """The part of the band behind the door; the rest is the door's own, up to its edge."""
        return both(self.band(), plane(1, 0, 0, self.door_line[-1][0] + 0.03))

    def pane_door(self) -> Shape:
        return outline(self.pane_line, 0.03)

    def pane_side(self) -> Shape:
        return outline(self.quarter_line, 0.03)

    # what shines, in the frame of a lamp

    def daylight(self, s: int, size: Any) -> list[Shape]:
        return [box((0.8, 0.011, size[2] - 0.05), (0, -size[1] / 2 + 0.021, 0))]

    def blinker(self, s: int, size: Any) -> list[Shape]:
        return [box((0.8, size[1] - 0.055, 0.020), (0, 0.010, s * (size[2] / 2 - 0.028)))]

    def rear_lights(self, s: int) -> dict[str, tuple[str, str, tuple[float, ...], list[Shape]]]:
        _, high, wide = self.tail_lamp[0]
        h: float = high - 0.024
        w: float = wide - 0.024
        inner: float = h - 0.040
        return {
            "tail-lamp": ("Tail lamp: a frame of light.", "lamp-red.rmat", (1.0, 0.03, 0.015, 0.3),
                          [cut(box((0.8, h, w)), box((0.9, h - 0.022, w - 0.022)))]),
            "brake-lamp": ("Brake lamp.", "lamp-red.rmat", (1.0, 0.03, 0.015),
                           [box((0.8, inner * 0.56, w * 0.60), (0, inner * 0.20, s * w * 0.14))]),
            "indicator-rear": ("Rear indicator.", "lamp-amber.rmat", (1.0, 0.20, 0.010, 0.35),
                               [box((0.8, inner * 0.30, w * 0.60), (0, -inner * 0.33, s * w * 0.14))]),
            "reversing-lamp": ("Reversing lamp.", "lamp-white.rmat", (1.0, 0.98, 0.95, 0.4),
                               [box((0.8, inner * 0.90, w * 0.20), (0, 0, -s * w * 0.32))])}

    def more(self, body: Any, mesh: Any, common: str) -> None:
        """What only this car has."""

    def rear_door(self, boot: Any, own: str, common: str) -> None:
        """What hangs on the rear door."""

    # the panels, in the frame of the car

    def openings(self) -> list[Shape]:
        return self.arch_holes()

    def body(self) -> Shape:
        gone: list[Shape] = [grow(GAP, self.door(1)), grow(GAP, self.door(-1)), grow(GAP, self.bonnet()), grow(GAP, self.boot()),
                             self.front_bumper(), self.rear_bumper(), self.band_rear(),
                             self.cowl(), self.screen_hole(), plane(0, 1, 0, self.skirt)]
        if not self.rear_in_boot:
            gone.append(self.rear_hole())
        return cut(self.skin(), *gone, *[grow(0.003, lamp) for lamp in self.lamps()], *self.arch_holes(), *self.cuts, smooth=EDGE)

    def cowl(self) -> Shape:
        """The black strip before the windscreen, where the wipers live."""
        front, back = self.cowl_x
        return both(plane(1, 0, 0, front), plane(-1, 0, 0, -back), plane(0, 0, 1, 0.70), plane(0, 0, -1, 0.70), plane(0, -1, 0, -0.7))

    def body_black(self) -> Shape:
        """Sills, the band between the windows, the strip below the windscreen, the edge of the panes."""
        doors: list[Shape] = [grow(GAP, self.door(1)), grow(GAP, self.door(-1))]
        frames: Shape = cut(self.band_rear(), *doors, self.pane_side(), smooth=0.008)
        rim: Shape = cut(self.screen_hole(), grow(-0.045, self.screen_hole()), smooth=0.006)
        sills: Shape = cut(plane(0, 1, 0, self.skirt - 0.002), *self.arch_holes(), grow(0.002, self.front_bumper()), grow(0.002, self.rear_bumper()))
        parts: list[Shape] = [frames, rim, sills, cut(self.cowl(), grow(-0.002, self.screen_hole()))]
        if not self.rear_in_boot:
            parts.append(cut(self.rear_hole(), grow(-0.04, self.rear_hole())))
        return both(self.skin(0.0335, 0.0015), union(*parts), smooth=0.008, color=BLACK)

    def lining(self) -> Shape:
        """What is seen behind the gaps and inside: dark, all round, open where panels open."""
        inside: Shape = cut(self.skin(0.026, SKIN + 0.001), plane(0, 1, 0, self.skirt - 0.01),
                            grow(-0.03, self.door(1)), grow(-0.03, self.door(-1)), grow(-0.03, self.bonnet()), grow(-0.03, self.boot()),
                            grow(-0.035, self.screen_hole()), grow(-0.01, self.pane_side_box()), *self.arch_holes(0.01),
                            grow(-0.02, self.front_bumper()), grow(-0.02, self.rear_bumper()), *self.lamps(), smooth=0.012)
        if not self.rear_in_boot:
            inside["children"].append(grow(-0.03, self.rear_hole()))
        return inside | {"color": BLACK}

    def pane_side_box(self) -> Shape:
        return both(self.pane_side(), union(side_of(1, 0.4), side_of(-1, 0.4)))

    def door_paint(self, s: int) -> Shape:
        hx, hy, hz = self.handle
        panel: Shape = cut(both(self.skin(), self.door(s), smooth=EDGE), self.band(), *self.arch_holes(), plane(0, 1, 0, self.skirt),
                           capsule((hx - 0.055, hy, s * (hz + 0.020)), (hx + 0.050, hy, s * (hz + 0.020)), 0.030), smooth=EDGE)
        return union(panel, box((0.17, 0.020, 0.014), (hx - 0.01, hy + 0.012, s * (hz + 0.012)), round_=0.006),
                     box((0.02, 0.018, 0.03), (hx - 0.08, hy + 0.012, s * hz), round_=0.004))

    def door_black(self, s: int) -> Shape:
        """The frame of the pane, the sill of the door, the card inside with its arm rest."""
        frame: Shape = cut(self.band(), self.pane_door(), smooth=0.008)
        sill: Shape = cut(plane(0, 1, 0, self.skirt - 0.002), *self.arch_holes())
        outer: Shape = both(self.skin(0.030, 0.0015), self.door(s), union(frame, sill), smooth=0.008)
        card: Shape = cut(both(self.skin(0.034, SKIN - 0.002), grow(-0.036, self.door(s)), smooth=0.010), grow(0.004, self.pane_door()), *self.arch_holes(0.02), smooth=0.010)
        ax, az = self.arm_at
        rest: Shape = box((0.55, 0.06, 0.09), (ax, self.arm, s * az), round_=0.025)
        pull: Shape = capsule((ax + 0.2, self.arm + 0.12, s * (az + 0.01)), (ax + 0.05, self.arm + 0.13, s * (az + 0.01)), 0.012)
        return union(outer, card, rest, pull, color=BLACK)

    def boot_paint(self) -> Shape:
        gone: list[Shape] = [grow(0.003, self.lamp_rear(1)), grow(0.003, self.lamp_rear(-1))]
        if self.rear_in_boot:
            gone.append(self.rear_hole())
        return cut(both(self.skin(), self.boot(), smooth=EDGE), *gone, *self.boot_cuts, smooth=EDGE)

    def boot_black(self) -> Shape:
        card: Shape = cut(both(self.skin(0.026, SKIN + 0.004), grow(-0.036, self.boot())), self.lamp_rear(1), self.lamp_rear(-1))
        parts: list[Shape] = [card]
        if self.rear_in_boot:
            card["children"].append(grow(-0.03, self.rear_hole()))
            parts.append(cut(both(self.skin(0.030, 0.0015), self.rear_hole()), grow(-0.04, self.rear_hole())))
        return union(*parts, color=BLACK)

    def bumper_paint(self, front: bool) -> Shape:
        region: Shape = self.front_bumper() if front else self.rear_bumper()
        holes: list[Shape] = self.intakes if front else self.diffuser
        other: list[Shape] = [grow(GAP, self.bonnet())] if front else [grow(GAP, self.boot())]
        return cut(both(self.skin(), grow(-GAP, region), smooth=EDGE), *other, *holes, *[grow(0.003, x) for x in self.lamps()],
                   *self.arch_holes(), plane(0, 1, 0, self.skirt), smooth=EDGE)

    def bumper_black(self, front: bool) -> Shape:
        region: Shape = self.front_bumper() if front else self.rear_bumper()
        holes: list[Shape] = self.intakes if front else self.diffuser
        slats: list[Shape] = self.slats if front else self.fins
        back: Shape = both(self.skin(0.02, 0.055), grow(0.02, union(*holes)))
        lattice: Shape = both(self.skin(0.05, 0.010), grow(0.004, union(*holes)), union(*slats))
        lip: Shape = cut(both(self.skin(0.03, 0.003), grow(-GAP, region), plane(0, 1, 0, self.skirt - 0.002)), *self.arch_holes())
        return union(back, lattice, lip, color=[0.035, 0.035, 0.038])

    def slab(self, region: Shape, inset: float = 0.0035, thick: float = 0.018, sunk: float = 0.007) -> Shape:
        """A pane: a thin sheet along the surface."""
        return both(self.skin(thick, sunk), grow(-inset, region), smooth=0.004)

    # what hangs on the surface

    def side_z(self, x: float, y: float) -> float:
        """How far out the side of the lower body is."""
        cx, cy, half, long, high = self.side
        across: float = long - high + math.sqrt(high * high - (y - cy) ** 2)
        return half - long + math.sqrt(across * across - (x - cx) ** 2)

    def on_screen(self, x: float, z: float) -> tuple[list[float], list[float]]:
        """A point of the windscreen and the rotation that takes +Y to its normal there."""
        ball: Shape = ball_through(*self.screen)
        cx, cy, _ = ball["location"]
        r: float = ball["radius"]
        y: float = cy + math.sqrt(r * r - (x - cx) ** 2 - z * z)
        nx, ny, nz = (x - cx) / r, (y - cy) / r, z / r
        return [x + nx * 0.012, y + ny * 0.012, z + nz * 0.012], [math.asin(nz), 0.0, math.atan2(-nx, ny)]

    def in_lamp(self, front: bool, s: int, item: Shape) -> Shape:
        """@item from the frame of a lamp, whose +Z is outward, to that of the car."""
        _, at, turn, tilt = self.headlamp if front else self.tail_lamp
        return union(union(item, rot=(s * tilt, 0, 0)), loc=(at[0], at[1], s * at[2]), rot=(0, (-s if front else s) * turn, 0))

    def lamp_part(self, front: bool, s: int, depth: float, thick: float, *items: Shape) -> Shape:
        """A lamp's piece: a sheet @depth below the surface, cut out by @items."""
        region: Shape = self.lamp_front(s) if front else self.lamp_rear(s)
        inner: list[Shape] = [self.in_lamp(front, s, item) for item in items]
        return both(self.skin(thick, depth), grow(-0.008, region), *([union(*inner)] if inner else []), smooth=0.004)

    def lamp_housing(self, front: bool, s: int) -> Shape:
        region: Shape = self.lamp_front(s) if front else self.lamp_rear(s)
        wall: Shape = cut(both(self.skin(0.075, 0.006), region), grow(-0.014, region))
        back: Shape = both(self.skin(0.015, 0.062), region)
        parts: list[Shape] = [wall, back]
        if front:
            for z in self.projectors:
                parts.append(both(self.skin(0.050, 0.014), region, self.in_lamp(front, s, cut(
                    tube("x", self.projector + 0.010, 0.8, (0, self.projector_y, s * z)),
                    tube("x", self.projector + 0.002, 0.9, (0, self.projector_y, s * z)))), color=[0.62, 0.63, 0.65]))
        return union(*parts, color=[0.03, 0.03, 0.032])

    def under(self) -> Shape:
        """Floor, wheel houses, bulkheads, cross members, tank."""
        inside: Shape = grow(-0.036, self.solid())
        wells: list[Shape] = []
        holes: list[Shape] = []
        for x, y, r, _ in self.arches:
            for s in (1, -1):
                wells.append(tube("z", r + 0.022, 0.50, (x, y, s * (self.well + 0.25))))
                holes.append(tube("z", r + 0.006, 0.60, (x, y, s * (self.well + 0.31))))
        x0, x1 = self.cabin_x
        parts: list[Shape] = [
            box((4.4, 0.03, 1.8), (0, self.floor + 0.05, 0), color=[0.05, 0.05, 0.052]),
            box((0.03, 0.62, 1.8), (x1, self.floor + 0.33, 0)),
            box((0.03, 0.42, 1.8), (x0, self.floor + 0.24, 0)),
            box((x1 - x0, 0.17, 0.24), ((x0 + x1) / 2, self.floor + 0.12, 0), round_=0.04, color=[0.045, 0.045, 0.048]),
            *wells]
        shell: Shape = cut(both(union(*parts), inside), *holes)
        below: list[Shape] = [
            box((0.09, 0.07, 1.10), (self.arches[0][0] - 0.12, self.floor + 0.03, 0), round_=0.02),
            box((0.09, 0.07, 1.10), (self.arches[1][0] + 0.16, self.floor + 0.03, 0), round_=0.02),
            box((0.42, 0.13, 0.9), (self.arches[1][0] + 0.52, self.floor + 0.02, 0), round_=0.04),
            mirror(box((1.4, 0.05, 0.07), (0, self.floor + 0.025, 0.42), round_=0.015))]
        return union(shell, *below, color=[0.07, 0.07, 0.073])

    def lever(self) -> tuple[float, float]:
        """Where the gear lever leaves the console."""
        return self.hip[0] + 0.38, self.floor + 0.275

    def pedal(self, z: float, wide: float, high: float) -> tuple[Any, float, Shape]:
        """Place, turn about Z and shape of a pedal: +X is the way it is pressed, the origin the middle of its face."""
        dx, dy = self.dash
        px: float = self.hip[0] + 0.80
        py: float = max(self.hip[1] - 0.30, self.floor + 0.065 + high / 2 + 0.03)
        turn: float = -0.40
        # its arm goes up into the dashboard
        ax, ay = dx + 0.10 - px, dy - 0.20 - py
        c, n = math.cos(-turn), math.sin(-turn)
        top: tuple[float, float, float] = (c * ax - n * ay, n * ax + c * ay, 0.0)
        steel: list[float] = [0.42, 0.42, 0.44]
        grooves: list[Shape] = [box((0.004, 0.004, wide + 0.02), (0.0, -high / 2 + high * (i + 1) / 5, 0)) for i in range(4)]
        return (px, py, self.driver + z), turn, union(
            cut(box((0.012, high, wide), (0.006, 0, 0), round_=0.004), *grooves, color=[0.05, 0.05, 0.05]),
            box((0.006, high - 0.012, wide - 0.012), (0.014, 0, 0), color=steel),
            capsule((0.016, high / 2 - 0.03, 0), (0.05, high / 2 + 0.05, 0), 0.007, color=steel),
            capsule((0.05, high / 2 + 0.05, 0), top, 0.007, color=steel))

    def interior(self) -> Shape:
        """Carpet tunnel, boot of the gear lever, hand brake, console, the shelf behind."""
        floor: float = self.floor + 0.065
        dx, dy = self.dash
        zd: float = self.driver
        hx: float = self.hip[0]
        inside: Shape = grow(-0.048, self.solid())
        console: Shape = union(
            box((0.50, 0.40, 0.23), (dx + 0.20, dy - 0.33, 0), rot=(0, 0, 0.16), round_=0.035),
            box((0.95, 0.24, 0.21), (hx + 0.36, floor + 0.10, 0), round_=0.035), smooth=0.05)
        lx, ly = self.lever()
        parts: list[Shape] = [
            console,
            box((0.36, 0.10, 0.19), (hx + 0.05, floor + 0.24, 0), round_=0.03),
            cone((lx, ly, 0), (lx - 0.01, ly + 0.05, 0), 0.055, 0.018),
            capsule((hx + 0.20, floor + 0.23, 0.082), (hx + 0.42, floor + 0.29, 0.082), 0.013)]
        shelf: list[float] = self.shelf
        parts.append(both(box((shelf[0], 0.02, 1.7), (shelf[1], shelf[2], 0), round_=0.008), inside))
        return union(both(union(*parts), inside), color=[0.045, 0.045, 0.048])


def flank(s: int, x: float, y: float, half: float, long: float, high: float) -> Shape:
    """The outer side of a large ring: @half from the middle at (@x, @y), with the radii @long and @high."""
    return ring("y", long - high, high, (x, y, s * (half - long)))


# --- wheels -----------------------------------------------------------------

def tire(radius: float, wide: float, rim: float, levels: int, tread: float) -> Shape:
    """A tire round Z. @levels 0 is a slick."""
    wall: float = radius - rim
    solid: Shape = tube("z", radius, wide * 1.02, round_=min(0.40 * wall, wide * 0.22))
    cuts: list[Shape] = [tube("z", rim - 0.004, wide * 2)]
    if levels:
        for z in (0.12, 0.33):
            cuts.append(mirror(cut(tube("z", radius + 0.02, 0.009, (0, 0, wide * z)), tube("z", radius - tread, 0.02, (0, 0, wide * z)))))
        # blocks at the shoulders, slanted cuts in the ribs between the grooves
        step: float = radius * math.pi / 2 / 2 ** levels
        shoulder: Shape = box((tread * 2.2, 0.0055, wide * 0.20), (radius, 0, wide * 0.46), rot=(0.10, 0, 0))
        sipe: Shape = box((tread * 1.3, 0.004, wide * 0.15), (radius, step * 0.2, wide * 0.225), rot=(0.5, 0, 0))
        cuts.append(mirror(fold(levels, union(shoulder, sipe))))
    body: Shape = cut(solid, *cuts)
    ribs: list[Shape] = [mirror(ring("z", rim + 0.012, 0.006, (0, 0, wide * 0.485))),
                         mirror(ring("z", rim + wall * 0.42, 0.0045, (0, 0, wide * 0.505)))]
    return union(body, *ribs, smooth=0.004, color=[0.017, 0.017, 0.018])


def rim_shape(rim: float, wide: float, count: int, twin: float, thick: float, dish: float, face: float) -> Shape:
    """A wheel round Z with its face toward +Z: @count spokes, in pairs when @twin is not 0."""
    edge: float = wide / 2
    barrel: Shape = cut(tube("z", rim, wide, round_=0.006), tube("z", rim - 0.014, wide * 1.2))
    lips: Shape = union(ring("z", rim - 0.004, 0.0085, (0, 0, edge - 0.004)), ring("z", rim - 0.004, 0.0085, (0, 0, -edge + 0.004)))
    hub_z: float = face - dish

    def spoke() -> Shape:
        arms: list[Shape] = []
        for sign in ((1, -1) if twin else (1,)):
            a: tuple[float, ...] = (0.030, sign * twin * 0.35, hub_z)
            b: tuple[float, ...] = (rim - 0.006, sign * twin, face)
            length: float = math.hypot(b[0] - a[0], b[1] - a[1])
            arms.append(box((length + 0.01, thick, 0.034), ((a[0] + b[0]) / 2, (a[1] + b[1]) / 2, (a[2] + b[2]) / 2 - 0.012),
                            rot=(0, -math.atan2(face - hub_z, b[0] - a[0]), math.atan2(b[1] - a[1], b[0] - a[0])), round_=0.007))
        return union(*arms) if len(arms) > 1 else arms[0]

    hub: Shape = tube("z", 0.074, 0.05, (0, 0, hub_z - 0.012), round_=0.012)
    star: Shape = union(hub, *spokes(count, spoke), smooth=0.012)
    nuts: list[Shape] = spokes(5, lambda: tube("z", 0.0105, 0.05, (0.0545, 0, hub_z + 0.02)))
    cap: Shape = tube("z", 0.030, 0.012, (0, 0, hub_z + 0.013), round_=0.004, color=[0.05, 0.05, 0.055])
    bolts: list[Shape] = spokes(5, lambda: tube("z", 0.0075, 0.014, (0.0545, 0, hub_z + 0.001), color=[0.25, 0.25, 0.26]))
    return union(both(union(barrel, lips, cut(star, *nuts)), tube("z", rim + 0.006, 1.0)), cap, *bolts, color=[1.0, 1.0, 1.0])


def disc(radius: float) -> Shape:
    """A brake disc with its bell, face toward +Z, modelled about the hub."""
    holes: Shape = fold(2, union(*[tube("z", 0.0035, 0.1, (radius * k, radius * d, 0)) for k, d in ((0.70, -0.04), (0.80, 0.0), (0.90, 0.04))]))
    plate: Shape = cut(tube("z", radius, 0.022, (0, 0, 0), round_=0.0015), tube("z", radius * 0.94, 0.007, (0, 0, 0)), holes,
                       tube("z", radius * 0.40, 0.1))
    core: Shape = tube("z", radius * 0.60, 0.022)
    return union(plate, core, tube("z", radius * 0.52, 0.05, (0, 0, 0.020), round_=0.004, color=[0.30, 0.30, 0.31]), color=[0.62, 0.62, 0.63])


def caliper(radius: float) -> Shape:
    """A caliper that grips the disc of the hub from +X; the hub does not turn it."""
    block: Shape = both(cut(tube("z", radius + 0.022, 0.092, round_=0.008), tube("z", radius * 0.62, 0.2), tube("z", radius + 0.004, 0.030)),
                        box((radius * 0.8, radius * 1.02, 0.2), (radius, 0, 0), round_=0.02), smooth=0.006)
    return union(block, *[tube("z", 0.018, 0.098, (radius * 0.82, y, 0), round_=0.004) for y in (-0.036, 0.036)])


def suspension(rear: bool) -> Shape:
    """Strut, spring and arm of a right wheel, about its hub."""
    dark: list[float] = [0.09, 0.09, 0.095]
    foot: tuple[float, ...] = (0.0, 0.02, -0.17)
    top: tuple[float, ...] = (0.0, 0.40, -0.235)
    parts: list[Shape] = [
        capsule(foot, (0, 0.24, -0.20), 0.024), capsule((0, 0.24, -0.20), top, 0.010, color=[0.6, 0.6, 0.62]),
        box((0.07, 0.17, 0.05), (0, 0.0, -0.13), round_=0.015), tube("z", 0.045, 0.10, (0, 0, -0.10)),
        capsule((0.0, -0.09, -0.14), (0.16, -0.085, -0.42), 0.018), capsule((0.0, -0.09, -0.14), (-0.16, -0.085, -0.42), 0.018)]
    if not rear:
        parts.append(capsule((-0.11, -0.03, -0.14), (-0.12, -0.02, -0.42), 0.009))
    red: list[float] = [0.45, 0.04, 0.03]
    for i in range(7):
        y: float = 0.17 + 0.03 * i
        parts.append(ring("y", 0.052, 0.0062, (0, 0, 0), color=red) | {"location": [0.0, y, -0.19 - 0.17 * (y - 0.13)],
                                                                      "rotation": [0.12 if i % 2 else 0.28, 0.0, 0.09]})
    parts.append(tube("y", 0.060, 0.008, (0, 0.145, -0.19)))
    return union(*parts, color=dark)


# --- things in the cabin ----------------------------------------------------

def seat(sport: bool) -> Shape:
    """A seat about the hip point, facing +X."""
    main: list[float] = [0.060, 0.060, 0.064]
    side: list[float] = [0.30, 0.035, 0.03] if sport else [0.12, 0.12, 0.125]
    lift: float = 0.055 if sport else 0.035
    lean: float = 0.30
    cushion: Shape = union(
        box((0.50, 0.12, 0.36), (0.16, -0.10, 0), rot=(0, 0, 0.12), round_=0.045),
        mirror(capsule((-0.06, -0.085, 0.20), (0.34, -0.055, 0.215), 0.040 + lift * 0.4, color=side)), smooth=0.03)
    back: Shape = union(
        box((0.10, 0.60, 0.34), (-0.05, 0.27, 0), round_=0.045),
        mirror(cone((0.035, 0.05, 0.195), (0.03, 0.36, 0.215), 0.046 + lift * 0.3, 0.042, color=side)),
        mirror(cone((0.03, 0.36, 0.215), (-0.02, 0.56, 0.145), 0.042, 0.035, color=side)), smooth=0.03,
        loc=(-0.10, -0.03, 0), rot=(0, 0, lean))
    head: Shape = union(
        box((0.09, 0.17, 0.25), (-0.02, 0.70, 0), round_=0.040),
        mirror(capsule((-0.05, 0.52, 0.055), (-0.03, 0.66, 0.055), 0.007, color=[0.6, 0.6, 0.62])),
        loc=(-0.10, -0.03, 0), rot=(0, 0, lean * 0.8))
    rails: Shape = mirror(box((0.42, 0.10, 0.03), (0.12, -0.20, 0.17), round_=0.01))
    return union(cushion, back, head, rails, color=main)


def bench() -> Shape:
    """The rear seat about the hip points, facing +X."""
    parts: list[Shape] = [box((0.46, 0.13, 1.12), (0.14, -0.10, 0), rot=(0, 0, 0.14), round_=0.05),
                          box((0.12, 0.56, 1.12), (-0.17, 0.20, 0), rot=(0, 0, 0.30), round_=0.05)]
    parts.append(mirror(box((0.08, 0.13, 0.22), (-0.27, 0.52, 0.33), rot=(0, 0, 0.25), round_=0.035)))
    grooves: Shape = mirror(box((1.2, 1.4, 0.008), (0.24, 0.12, 0.02)), box((1.2, 1.4, 0.008), (0.24, 0.12, 0.50)))
    return cut(union(*parts, smooth=0.02), grooves, smooth=0.012, color=[0.060, 0.060, 0.064])


def dashboard(zd: float, wide: float) -> Shape:
    """The dashboard about the middle of its upper rear edge; the dials stand at x = 0.036."""
    soft: list[float] = [0.045, 0.045, 0.048]
    hood: Shape = box((0.26, 0.150, 0.44), (0.075, 0.0, zd), round_=0.035)
    # ends right behind the dials and leans as they do
    recess: Shape = box((0.20, 0.112, 0.385), (-0.059, 0.012, zd), rot=(0, 0, -0.12), round_=0.035)
    base: Shape = union(
        box((0.62, 0.075, wide), (0.30, -0.040, 0), rot=(0, 0, -0.03), round_=0.03),
        box((0.16, 0.20, wide), (0.10, -0.145, 0), rot=(0, 0, 0.18), round_=0.035), smooth=0.05)
    holes: list[Shape] = [box((0.09, 0.115, 0.23), (0.00, -0.075, 0.0), rot=(0, 0, 0.05), round_=0.012),
                          box((0.09, 0.006, 0.42), (0.03, -0.150, -zd), rot=(0, 0, 0.18)),
                          mirror(box((0.07, 0.055, 0.13), (0.012, -0.080, wide / 2 - 0.12), round_=0.012)),
                          mirror(box((0.07, 0.030, 0.10), (0.014, -0.165, 0.06), round_=0.006))]
    face: Shape = box((0.012, 0.10, 0.215), (0.030, -0.075, 0.0), rot=(0, 0, 0.05), color=[0.012, 0.012, 0.014])
    bars: list[Shape] = [mirror(box((0.02, 0.004, 0.12), (0.030, -0.098 + 0.012 * i, wide / 2 - 0.12), color=[0.02, 0.02, 0.02])) for i in range(4)]
    vents: list[Shape] = [mirror(box((0.02, 0.003, 0.09), (0.036, -0.173 + 0.008 * i, 0.06), color=[0.02, 0.02, 0.02])) for i in range(3)]
    bezels: list[Shape] = [ring("y", r + 0.003, 0.0055, color=[0.30, 0.30, 0.31]) | {
        "location": [0.036, y, zd + z], "rotation": [0.0, 0.0, 1.45]} for _, r, y, z in GAUGES]
    strip: Shape = box((0.012, 0.012, wide - 0.10), (0.012, -0.128, 0), rot=(0, 0, 0.18), round_=0.004, color=[0.35, 0.35, 0.36])
    return union(cut(union(base, hood, smooth=0.02), recess, *holes, smooth=0.008), face, strip, *bars, *vents, *bezels, color=soft)


# name, radius, height above the origin of the dashboard, sideways from the driver
GAUGES: list[tuple[str, float, float, float]] = [
    ("gauge-revs", 0.046, 0.000, -0.062), ("gauge-speed", 0.046, 0.000, 0.062),
    ("gauge-water", 0.024, -0.014, -0.146), ("gauge-fuel", 0.024, -0.014, 0.146)]
GAUGE_SHOWS: dict[str, str] = {"gauge-revs": "rpm", "gauge-speed": "speed", "gauge-water": "coolant", "gauge-fuel": "fuel"}


def steering_wheel(sport: bool) -> Shape:
    """Round Y, which points at the driver; +X is up."""
    dark: list[float] = [0.03, 0.03, 0.032]
    grip: Shape = ring("y", 0.178, 0.0155)
    pad: Shape = box((0.115, 0.042, 0.13), (-0.005, -0.012, 0), round_=0.02)
    arms: list[Shape] = [mirror(cone((0.0, -0.015, 0.04), (0.012, -0.002, 0.172), 0.014, 0.010)),
                         *([mirror(cone((-0.03, -0.015, 0.03), (-0.155, -0.002, 0.082), 0.011, 0.009))] if sport
                           else [cone((-0.03, -0.015, 0), (-0.172, -0.002, 0), 0.014, 0.011)])]
    column: Shape = tube("y", 0.032, 0.25, (0, -0.155, 0), round_=0.01)
    stalks: Shape = mirror(capsule((0.01, -0.075, 0.03), (0.02, -0.068, 0.135), 0.0065))
    return union(union(grip, pad, *arms, smooth=0.016), column, stalks, color=dark)


def mirror_shell(s: int) -> Shape:
    """A door mirror about the foot of its arm."""
    head: Shape = cut(both(ellipsoid((0.085, 0.082, 0.128), (0.0, 0.085, s * 0.145)), plane(-1, 0, 0, 0.035),
                           box((0.3, 0.135, 0.225), (0, 0.082, s * 0.14)), smooth=0.03),
                      box((0.02, 0.10, 0.17), (-0.035, 0.084, s * 0.142), round_=0.008))
    arm: Shape = cone((0.02, 0.0, -s * 0.02), (0.012, 0.050, s * 0.075), 0.026, 0.016, color=[0.03, 0.03, 0.03])
    return union(head, arm, smooth=0.012)


def wiper(length: float, radius: float) -> Shape:
    """A wiper about its spindle: +Y leaves the glass, the blade lies toward +Z; it bends with the glass."""
    mid: float = length * 0.62
    arm: list[Shape] = [
        tube("y", 0.017, 0.030, (0, 0.004, 0), round_=0.004),
        box((0.018, 0.010, mid * 0.5), (0.0, 0.020, mid * 0.25), round_=0.003),
        box((0.010, 0.006, mid * 0.55), (0.002, 0.022, mid * 0.72), round_=0.002),
        box((0.016, 0.016, 0.04), (0.010, 0.016, mid), round_=0.003)]
    blade: list[Shape] = [box((0.012, 0.007, length * 0.72), (0.014, 0.009, length * 0.64), round_=0.002),
                          box((0.004, 0.012, length * 0.72), (0.014, 0.001, length * 0.64))]
    return make("bend", axis="z", toward="y", angle=-1.0 / radius, color=[0.02, 0.02, 0.021]) | {"children": arm + blade}


# --- prefabs ----------------------------------------------------------------

class Node(object):
    """A node of a prefab; @at is where its origin is in the car, not in its parent."""

    def __init__(self, name: str, at: Any = (0.0, 0.0, 0.0), rot: Any = None, mesh: str = "", material: str = "",
                 visual: Any = None, components: Any = None, note: str = "", since: bool = False) -> None:
        self.name: str = name
        self.at: tuple[float, ...] = tuple(float(v) for v in at)
        self.rot: Any = rot
        # looked up from the folder that holds vehicles/, wherever the level is
        self.visual: Any = visual or ({"kind": "mesh_asset", "asset": mesh, "material": material} if mesh else None)
        self.components: list[Any] = list(components or [])
        # its paint gets dirty where a level switches =soaking= on
        if material.endswith("/paint.rmat"):
            self.components.append({"type": "condition3d", "props": {"material": "mild-steel", "thickness": 0.0008, "grain": 0.015}})
        self.physics: Any = None
        self.note: str = note
        # added after 0.47: numbered by itself, so that the others keep the numbers that levels may name
        self.since: bool = since
        self.children: list["Node"] = []

    def add(self, *nodes: "Node") -> "Node":
        self.children.extend(nodes)
        return self

    def write(self, lines: list[str], indent: int, origin: tuple[float, ...], count: list[int], car: int) -> None:
        pad: str = " " * indent
        kind: int = 1 if self.since else 0
        count[kind] += 1
        if self.note:
            lines.append(f"{pad}# {self.note}")
        lines.append(f"{pad}- name: {self.name}")
        lines.append(f"{pad}  guid: 9e0a{car:04x}-0000-4000-8000-{count[kind]:012x}")
        local: list[float] = [a - b for a, b in zip(self.at, origin)]
        place: dict[str, Any] = {}
        if any(abs(v) > 1e-6 for v in local):
            place["location"] = local
        if self.rot is not None:
            place["rotation"] = [float(v) for v in self.rot]
        if place:
            lines.append(f"{pad}  transform: {flow(place)}")
        if self.visual:
            lines.append(f"{pad}  visual: {flow(self.visual)}")
        if self.physics:
            lines.append(f"{pad}  physics:")
            for key, value in self.physics.items():
                if key == "shapes":
                    lines.append(f"{pad}    shapes:")
                    lines.extend(f"{pad}      - {flow(v)}" for v in value)
                else:
                    lines.append(f"{pad}    {key}: {flow(value)}")
        if self.components:
            lines.append(f"{pad}  components:")
            lines.extend(f"{pad}    - {flow(v)}" for v in self.components)
        if self.children:
            lines.append(f"{pad}  children:")
            # below a turned node the children say where they are in it themselves
            for child in self.children:
                child.write(lines, indent + 4, (0.0, 0.0, 0.0) if self.rot is not None else self.at, count, car)

    def names(self, level: int = 0) -> list[str]:
        out: list[str] = ["  " * level + self.name]
        for child in self.children:
            out.extend(child.names(level + 1))
        return out


def about(origin: Any, shape: Shape) -> Shape:
    """@shape with its origin moved to @origin."""
    if not any(origin):
        return shape
    return union(shape, loc=[-v for v in origin])


def lamp(red: float, green: float, blue: float, glow: float = 1.0, loads: str = "", bulb: int = -1) -> list[Any]:
    """A lamp, and which of the driver's switches it follows: what the car says of @loads, and of which @bulb of them."""
    out: list[Any] = [{"type": "lamp3d", "props": {"on": False, "color-r": red, "color-g": green, "color-b": blue, "glow": glow}}]
    if loads:
        out.append({"type": "car-lamp3d", "props": {"loads": f'"{loads}"' if set(loads) & set(":,") else loads} | ({"bulb": bulb} if bulb >= 0 else {})})
    return out


FLAT: tuple[str, ...] = ("body", "bonnet", "boot", "door-left", "door-right", "windscreen", "rear-window", "side-window-left", "side-window-right", "door-window-left", "door-window-right")
SIDES: tuple[tuple[str, int], ...] = (("left", -1), ("right", 1))


def dress_glass(node: Node) -> None:
    """What draws fog, frost and rain on the panes of a car, and moves its wipers."""
    name: str = node.name
    props: dict[str, Any] = {}
    if name == "windscreen":
        props = {"pane": "windscreen", "wipers": "wiper-left wiper-right"}
    elif name == "rear-window":
        props = {"pane": "rear"}
    elif name.startswith(("door-window-", "side-window-")):
        props = {"pane": name.rsplit("-", 1)[1]}
    if props:
        node.components.append({"type": "car-glass3d", "props": props})
    for child in node.children:
        dress_glass(child)


def write_car(out: Writer, index: int, name: str, title: str, car: Car) -> None:
    """All files of one car."""

    def mesh(part: str, comment: str, shape: Shape, origin: Any = (0, 0, 0), cell: float = 0.010, **more: Any) -> str:
        # flat sides mirror evenly up to their rims only with hard edges
        if car.v.get("flat") and part in FLAT:
            more["crease"] = 30
        return f"vehicles/{name}/" + out.shape(name, part, comment, about(origin, shape), cell, **more)

    car.out = out
    common: str = "vehicles/common/"
    own: str = f"vehicles/{name}/"
    paint: str = own + "paint.rmat"
    dark: str = common + "trim.rmat"
    # puddles and hot discs are there when the car has the systems that make them
    root: Node = Node(name, components=[{"type": "motor-vehicle3d", "props": {"vehicle-path": name}}, {"type": "car-leaks3d"}, {"type": "brake-glow3d"}])
    root.physics = {"body": "dynamic", "mass": car.mass, "friction": 0.4, "shapes": [
        {"kind": "box", "half_extents": [v / 2 for v in size], "offset": at} | ({"rotation": [0, 0, turn]} if turn else {})
        for size, at, turn in car.boxes] + car.rollers}

    # the shell with what is fixed to it
    body: Node = Node("body", mesh=mesh("body", "The painted shell: hollow, open where doors, bonnet, boot, bumpers, lamps and panes are.", car.body(), cell=0.0085, simplify=0.00035, shading=PAINT), material=paint)
    body.add(Node("body-trim", mesh=mesh("body-trim", "Dark parts of the shell: frames of the panes, sills, the strip below the windscreen.", car.body_black(), cell=0.0075, simplify=0.0009), material=dark))
    body.add(Node("lining", mesh=mesh("lining", "What covers the shell inside, and what is seen through the gaps between the panels.", car.lining(), cell=0.0095, simplify=0.0014), material=common + "cabin-cloth.rmat"))
    body.add(Node("underbody", mesh=mesh("underbody", "Floor, wheel houses, bulkheads, cross members and tank.", car.under(), cell=0.016, simplify=0.0025), material=dark))
    body.add(Node("interior", mesh=mesh("interior", "Console, tunnel, hand brake and the shelf behind the seats.", car.interior(), cell=0.009, simplify=0.0008), material=common + "cabin-trim.rmat"))
    ex, ey, ez = car.engine_at
    block_: Shape = union(
        box((0.42, 0.34, 0.50), (0, 0, 0), round_=0.04), box((0.30, 0.10, 0.46), (0, 0.20, 0), round_=0.03, color=[0.05, 0.05, 0.055]),
        box((0.10, 0.20, 0.30), (0.24, 0.05, 0), round_=0.04), tube("x", 0.10, 0.26, (-0.30, -0.04, 0)),
        *[capsule((0.22, 0.06, -0.18 + 0.12 * i), (0.10, 0.20, -0.18 + 0.12 * i), 0.024) for i in range(4)],
        mirror(tube("z", 0.05, 0.05, (0.0, -0.08, 0.27))), color=[0.42, 0.42, 0.43])
    body.add(Node("engine", (ex, ey, ez), mesh=f"vehicles/{name}/" + out.shape(name, "engine", "The engine as far as one sees it with the bonnet open.", union(block_, rot=(0, QUARTER if car.across else 0, 0)), 0.014, simplify=0.001), material=common + "metal.rmat"))
    root.add(body)

    # glass of the shell
    screen_at: tuple[float, float, float] = (car.screen[0][0], car.screen[0][1], 0.0)
    body.add(Node("windscreen", screen_at, mesh=mesh("windscreen", "The windscreen, about the middle of its lower edge.", car.slab(car.screen_hole(), 0.036), screen_at, cell=0.0075, simplify=0.0003), material=common + "glass.rmat"))
    for word, s in SIDES:
        at: tuple[float, ...] = (car.quarter_line[0][0], car.quarter_line[0][1], s * 0.7)
        body.add(Node(f"side-window-{word}", at, mesh=mesh(f"side-window-{word}", "The fixed pane behind the door.", both(car.slab(car.pane_side(), -0.009), side_of(s, 0.4)), at, cell=0.0075, simplify=0.0003), material=common + "glass-dark.rmat"))
    rear_at: tuple[float, float, float] = (car.rear_screen[0][0], car.rear_screen[0][1], 0.0)
    rear: Node = Node("rear-window", rear_at, mesh=mesh("rear-window", "The rear window, about the middle of its upper edge.", car.slab(car.rear_hole(), 0.031), rear_at, cell=0.0075, simplify=0.0003), material=common + "glass-dark.rmat")

    # bonnet and boot: hinges at the windscreen and at the upper edge
    hinge: tuple[float, float, float] = (car.bonnet_plan[0], car.bonnet_hinge, 0.0)
    bonnet: Node = Node("bonnet", hinge, mesh=mesh("bonnet", "The bonnet; it opens about Z at its rear edge, positive upwards.", cut(both(car.skin(), car.bonnet(), smooth=EDGE), *[grow(0.003, x) for x in car.lamps()], *car.bonnet_cuts, smooth=EDGE), hinge, cell=0.0080, simplify=0.00035, shading=PAINT), material=paint)
    body.add(bonnet)
    aside: float = car.v.get("boot_side", 0.0)
    hinge = (car.boot_hinge[0], car.boot_hinge[1], aside)
    boot: Node = Node("boot", hinge, mesh=mesh("boot", "The rear door; it opens about Y at its right edge, negative outwards." if aside else "Boot lid or tailgate; it opens about Z at its upper front edge, negative upwards.", car.boot_paint(), hinge, cell=0.0080, simplify=0.00035, shading=PAINT), material=paint)
    boot.add(Node("boot-trim", hinge, mesh=mesh("boot-trim", "Lining of the boot lid and the dark edge of its pane.", car.boot_black(), hinge, cell=0.012, simplify=0.0008), material=dark))
    (boot if car.rear_in_boot else body).add(rear)
    car.rear_door(boot, own, common)
    body.add(boot)

    # doors: hinge at the front edge, about Y
    for word, s in SIDES:
        x: float = car.door_line[1][0] + 0.02
        hinge = (x, 0.6, s * (car.side_z(x, 0.6) - 0.045))
        door: Node = Node(f"door-{word}", hinge, mesh=mesh(f"door-{word}", f"The {word} door; it opens about Y at its front edge, {'positive' if s > 0 else 'negative'} outwards.", car.door_paint(s), hinge, cell=0.0080, simplify=0.00035, shading=PAINT), material=paint)
        door.add(Node(f"door-trim-{word}", hinge, mesh=mesh(f"door-trim-{word}", "Frame of the pane, sill, and the inside of the door.", car.door_black(s), hinge, cell=0.0075, simplify=0.0007), material=dark))
        door.add(Node(f"door-window-{word}", hinge, mesh=mesh(f"door-window-{word}", "The pane of the door.", both(car.slab(car.pane_door(), -0.009), side_of(s, 0.4)), hinge, cell=0.0075, simplify=0.0003), material=common + "glass.rmat"))
        mx, my, mz = car.mirror_at
        door.add(Node(f"mirror-{word}", (mx, my, s * mz), mesh=common + f"mirror-{word}.mesh.yaml", material=paint).add(
            Node(f"mirror-glass-{word}", (mx - 0.031, my + 0.084, s * (mz + 0.142)), rot=(0, -s * 0.12, 0),
                 visual={"kind": "primitive", "primitive": "cube", "material": common + "mirror.rmat", "params": {"size_x": 0.003, "size_y": 0.092, "size_z": 0.162}})))
        body.add(door)

    # bumpers
    for word, front in (("front", True), ("rear", False)):
        at = (car.bumper_front[-1][0] if front else car.bumper_rear[1][0], 0.45, 0.0)
        body.add(Node(f"bumper-{word}", at, mesh=mesh(f"bumper-{word}", f"The {word} bumper.", car.bumper_paint(front), at, cell=0.0080, simplify=0.00035, shading=PAINT), material=car.v.get("bumper_material", paint)).add(
            Node(f"bumper-trim-{word}", at, mesh=mesh(f"bumper-trim-{word}", "Grilles and the dark lower edge.", car.bumper_black(front), at, cell=0.009, simplify=0.0009), material=dark)))

    # lamps
    for word, s in SIDES:
        lx, ly, lz = car.headlamp[1]
        at = (lx, ly, s * lz)
        size: Any = car.headlamp[0]
        body.add(Node(f"headlamp-housing-{word}", at, mesh=mesh(f"headlamp-housing-{word}", "The bowl of the front lamps.", car.lamp_housing(True, s), at, cell=0.006, simplify=0.0022), material=dark))
        side: int = 0 if word == "left" else 1
        # the outer ones are for low beam and the innermost for high beam; a single one does both
        low, high = car.projectors[1:] or car.projectors, car.projectors[:-1][:1]

        def bulb(which: Any) -> Shape:
            return union(*[car.lamp_part(True, s, 0.030, 0.014, tube("x", car.projector, 0.8, (0, car.projector_y, s * z))) for z in which])

        def beam(called: str, shape: str, strength: float, far: int, tilt: float, wide: int, **more: Any) -> Node:
            return Node(f"{called}-{word}", (lx + 0.32, ly, s * (lz - 0.03)), rot=(tilt, -QUARTER, 0),
                        visual={"kind": "light", "params": {"light_type": "spot", "beam": shape, "intensity": strength, "range": far, "outer-angle": wide, "cast_shadows": True}}, **more)

        head: Node = Node(f"headlamp-{word}", at, mesh=mesh(f"headlamp-{word}", "What shines in the headlamp: low beam." if high else "What shines in the headlamp.", bulb(low), at, cell=0.006, simplify=0.0004), material=common + "lamp-white.rmat",
                          components=lamp(1.0, 0.95, 0.86, 1.0, "low", side))
        head.add(beam("headlamp-beam", "dipped", 3.4, 45, -0.022, 50))
        far: Node = beam("headlamp-high-beam", "full", 4.0, 120, -0.004, 40, since=True, components=None if high else lamp(1.0, 0.95, 0.86, 1.0, "high", side))
        body.add(head)
        if high:
            body.add(Node(f"headlamp-high-{word}", at, mesh=mesh(f"headlamp-high-{word}", "What shines in the headlamp: high beam.", bulb(high), at, cell=0.006, simplify=0.0004), material=common + "lamp-white.rmat",
                          components=lamp(1.0, 0.95, 0.86, 1.0, "high", side), since=True).add(far))
        else:
            head.add(far)
        body.add(Node(f"daylight-{word}", at, mesh=mesh(f"daylight-{word}", "Daytime lamp: a strip along the lower edge.", car.lamp_part(True, s, 0.016, 0.012, *car.daylight(s, size)), at, cell=0.005, simplify=0.0004), material=common + "lamp-white.rmat", components=lamp(1.0, 0.98, 0.95, 0.5, "side", side)))
        body.add(Node(f"indicator-front-{word}", at, mesh=mesh(f"indicator-front-{word}", "Front indicator: a strip along the outer edge.", car.lamp_part(True, s, 0.022, 0.012, *car.blinker(s, size)), at, cell=0.005, simplify=0.0004), material=common + "lamp-amber.rmat", components=lamp(1.0, 0.20, 0.010, 0.6, word, 0)))
        body.add(Node(f"headlamp-lens-{word}", at, mesh=mesh(f"headlamp-lens-{word}", "The clear cover of the front lamps.", car.slab(car.lamp_front(s), 0.0005, 0.012, 0.0005), at, cell=0.0045, simplify=0.0003), material=common + "lens.rmat"))
    for word, s in SIDES:
        lx, ly, lz = car.tail_lamp[1]
        at = (lx, ly, s * lz)
        body.add(Node(f"tail-lamp-housing-{word}", at, mesh=mesh(f"tail-lamp-housing-{word}", "The bowl of the rear lamps.", car.lamp_housing(False, s), at, cell=0.006, simplify=0.0022), material=dark))
        side = 0 if word == "left" else 1
        follows: dict[str, tuple[str, int]] = {"tail-lamp": ("side", 2 + side), "brake-lamp": ("brake", side), "indicator-rear": (word, 1), "reversing-lamp": ("reverse", side)}
        for part, (text, material, tint, items) in car.rear_lights(s).items():
            node: Node = Node(f"{part}-{word}", at, mesh=mesh(f"{part}-{word}", text, car.lamp_part(False, s, 0.018, 0.012, *items), at, cell=0.005, simplify=0.0004), material=common + material, components=lamp(*tint, *([1.0] if len(tint) < 4 else []), *follows[part]))
            body.add(node)
        body.add(Node(f"tail-lamp-lens-{word}", at, mesh=mesh(f"tail-lamp-lens-{word}", "The cover of the rear lamps.", car.slab(car.lamp_rear(s), 0.0005, 0.012, 0.0005), at, cell=0.0045, simplify=0.0003), material=common + car.tail_lens))

    # wipers: about the normal of the glass
    for (word, _), z in zip(SIDES, car.wipers):
        spot, turn = car.on_screen(car.screen[0][0] - 0.012, z)
        body.add(Node(f"wiper-{word}", spot, turn, mesh=mesh(f"wiper-{word}", "A wiper about its spindle; -Y sweeps it up the glass.", wiper(car.wiper_length[0 if word == "left" else 1], car.screen[2]), cell=0.004, simplify=0.0004), material=dark))

    # the cabin
    dx, dy = car.dash
    zd: float = car.driver
    dash: Node = Node("dashboard", (dx, dy, 0), mesh=mesh("dashboard", "The dashboard about the middle of its upper rear edge.", both(car_dash(car), about((dx, dy, 0), grow(-0.05, car.solid())), color=[0.045, 0.045, 0.048]), cell=0.0045, simplify=0.0006, shading=8), material=common + "cabin-trim.rmat")
    for gauge, r, y, z in GAUGES:
        shows: dict[str, Any] = {"shows": GAUGE_SHOWS[gauge], "style": car.dials, "width": 2 * r, "height": 2 * r, "lift": 0.0025}
        if gauge == "gauge-speed":
            shows.update({"most": car.dial_speed, "major": 20 if car.dial_speed <= 240 else 40})
        if r < 0.03:
            shows["pixels"] = 256
        dash.add(Node(gauge, (dx + 0.036, dy + y, zd + z), (0, 0, 1.45), visual={"kind": "primitive", "primitive": "cylinder", "material": common + "gauge.rmat", "params": {"radius": r, "height": 0.004}}, components=[{"type": "gauge3d", "props": shows}]))
    body.add(dash)
    wx, wy = car.wheel_at
    body.add(Node("steering-wheel", (wx, wy, zd), (0, 0, car.column), mesh=common + ("steering-wheel-sport" if car.sport else "steering-wheel") + ".mesh.yaml", material=common + "cabin-leather.rmat"))
    # for the feet and the hand; a car with a clutch pedal adds the third
    for word, z, wide, high in (("throttle", 0.095, 0.045, 0.13), ("brake", -0.020, 0.085, 0.06), ("clutch", -0.140, 0.062, 0.06)):
        at, turn, shape = car.pedal(z, wide, high)
        recipe: str = f"vehicles/{name}/" + out.shape(name, f"pedal-{word}", f"The {word} pedal about the middle of its face; +X is the way it is pressed.", shape, 0.0045, simplify=0.0004)
        if word != "clutch":
            body.add(Node(f"pedal-{word}", at, (0, 0, turn), mesh=recipe, material=common + "cabin-trim.rmat"))
    lx, ly = car.lever()
    body.add(Node("gear-lever", (lx - 0.03, ly + 0.165, 0), mesh=common + "gear-lever.mesh.yaml", material=common + "cabin-leather.rmat"))
    hx, hy = car.hip
    for word, s in SIDES:
        body.add(Node(f"seat-{word}", (hx, hy, s * abs(zd)), mesh=common + ("seat-sport" if car.sport else "seat") + ".mesh.yaml", material=common + "cabin-cloth.rmat"))
    if car.rear_seat:
        rx, ry, rs = car.rear_seat
        body.add(Node("seat-rear", (rx, ry, 0), mesh=mesh("seat-rear", "The rear seat about the hip points.", union(bench(), scale=float(rs)) if rs != 1 else bench(), cell=0.013, simplify=0.0012), material=common + "cabin-cloth.rmat"))
    px, py = car.mirror_in
    body.add(Node("mirror-inside", (px, py, 0), mesh=common + "mirror-inside.mesh.yaml", material=common + "cabin-trim.rmat").add(
        Node("mirror-glass-inside", (px - 0.013, py - 0.065, 0), rot=(0, 0.20, -0.10), visual={"kind": "primitive", "primitive": "cube", "material": common + "mirror.rmat", "params": {"size_x": 0.002, "size_y": 0.050, "size_z": 0.205}})))
    body.add(Node("driver", (hx, hy, zd), note="where the hips of the driver belong"))

    # exhaust
    pipe, end = car.exhaust
    body.add(Node("exhaust-pipe", mesh=mesh("exhaust-pipe", "Pipe, silencer and tail pipe.", pipe, cell=0.0075, simplify=0.0006), material=common + "metal.rmat").add(
        Node("exhaust", end, (0, math.pi, 0), note="the open end; gas leaves along +X of this node").add(gas())))
    car.more(body, mesh, common)

    # hubs: they steer and move with the suspension; wheels turn about Z
    for row, word_row in enumerate(("front", "rear")):
        spec: dict[str, Any] = car.wheels[row]
        hub_x, hub_y, hub_z = spec["hub"]
        for word, s in SIDES:
            where: str = f"{word_row}-{word}"
            at = (hub_x, hub_y, s * hub_z)
            hub: Node = Node(f"hub-{where}", at)
            turned: Any = None if s > 0 else (0, math.pi, 0)
            wheel: Node = Node(f"wheel-{where}", at)
            wheel.add(Node(f"rim-{where}", at, turned, mesh=own + spec["name"] + "-rim.mesh.yaml", material=car.rim_material),
                      Node(f"tire-{where}", at, turned, mesh=own + spec["name"] + "-tire.mesh.yaml", material=common + "rubber.rmat"),
                      Node(f"brake-disc-{where}", (hub_x, hub_y, s * (hub_z - spec["inset"])), turned, mesh=own + spec["name"] + "-disc.mesh.yaml", material=common + "metal.rmat"))
            hub.add(wheel, Node(f"caliper-{where}", (hub_x, hub_y, s * (hub_z - spec["inset"])), (0, 0, 0 if row == 0 and spec.get("ahead") else math.pi), mesh=own + spec["name"] + "-caliper.mesh.yaml", material=car.caliper_material))
            root.add(hub)
            if spec["strut"]:
                root.add(Node(f"suspension-{where}", at, turned, mesh=common + f"suspension-{word_row}.mesh.yaml", material=common + "metal.rmat"))
        mesh(spec["name"] + "-tire", f"The {word_row} tire, {spec['size']}, about its hub.", (mud_tire if spec.get("mud") else tire)(*spec["tire"]), cell=spec["cells"][0], simplify=0.0018, sharp=True, crease=30)
        mesh(spec["name"] + "-rim", f"The {word_row} rim about its hub, its face toward +Z.", rim_shape(*spec["rim"]), cell=spec["cells"][1], simplify=0.0009, sharp=True)
        mesh(spec["name"] + "-disc", f"The {word_row} brake disc.", disc(spec["disc"]), cell=0.005, simplify=0.0013, sharp=True, crease=30)
        mesh(spec["name"] + "-caliper", f"The {word_row} brake caliper, at the front of the disc.", caliper(spec["disc"]), cell=0.006, simplify=0.0005)

    dress_glass(root)
    comment: str = title + "\n\n" + FRAME + "\nNodes (docs/modules/automotive/models.org says what each is for):\n" + "\n".join("  " + n for n in root.names())
    lines: list[str] = ["type: prefab", f"name: {name}", "nodes:"]
    root.write(lines, 2, (0.0, 0.0, 0.0), [0, 0x1000], index)
    out.add(f"{name}/{name}.rprefab", comment, "\n".join(lines))


FRAME: str = """+X is forward, +Y up, +Z right; metres; the origin is on the ground midway
between the axles. A node's origin is its hinge, spindle or hub. Hubs steer
about Y and move with the suspension, wheels turn about Z. Lamps follow
the switches of the car by their car-lamp3d; "on" of their lamp3d lights one by hand.
"""


def car_dash(car: Car) -> Shape:
    return dashboard(car.driver, 1.62)


# --- the cars ---------------------------------------------------------------

def gas() -> Node:
    """What leaves an exhaust, for the node at its open end: car-exhaust3d blows along -X."""
    return Node("exhaust-gas", (0, 0, 0), (0, math.pi, 0), components=[{"type": "car-exhaust3d"}], since=True)


def exhaust_pipe(points: list[tuple[float, ...]], radius: float, box_at: Any, box_size: Any, tip: float) -> tuple[Shape, tuple[float, ...]]:
    """A pipe through @points with a silencer; its end is open."""
    a: tuple[float, ...] = points[-1]
    parts: list[Shape] = [capsule(p, q, radius) for p, q in zip(points, points[1:])]
    parts.append(box(box_size, box_at, round_=0.045))
    pipe: Shape = union(*parts, tube("x", tip, 0.16, (a[0] + 0.07, a[1], a[2]), color=[0.80, 0.80, 0.81]), color=[0.36, 0.35, 0.34])
    return cut(pipe, tube("x", tip - 0.011, 0.30, (a[0], a[1], a[2]))), (a[0] - 0.01, a[1], a[2])


def hatchback() -> Car:
    slats: list[Shape] = [box((0.7, 0.007, 1.6), (2.0, 0.27 + 0.032 * i, 0)) for i in range(12)]
    return Car(
        # collision: size, middle, degrees about Z
        boxes=[((3.20, 0.68, 1.70), (-0.26, 0.60, 0), 0), ((0.80, 0.50, 1.50), (1.62, 0.50, 0), 0), ((1.75, 0.46, 1.24), (-0.70, 1.19, 0), 0), ((0.85, 0.16, 1.30), (0.55, 1.10, 0), -31)],
        mass=1230, floor=0.165, soft=0.16, skirt=0.235, sport=False, dials="modern", dial_speed=220, across=True, well=0.52,
        side=(-0.05, 0.60, 0.880, 24.0, 2.4), nose=(2.11, 0.42, 1.55), tail=(-1.98, 0.55, 2.0),
        bonnet_line=((0.98, 0.975), (2.02, 0.74), 3.0), belt_line=((-2.0, 0.96), (1.2, 0.90), 8.0),
        roof=(-0.45, 1.465, 11.0, 2.7), screen=((1.02, 0.955), (0.30, 1.395), 2.8), rear_screen=((-1.66, 1.34), (-1.93, 0.93), 2.4),
        glass_side=(-0.2, (0.95, 0.80), (1.38, 0.61), 2.2, 16.0),
        arches=((1.30, 0.316, 0.358, 0.014), (-1.30, 0.316, 0.358, 0.014)), scoops=[(-0.05, 0.50, 0.20, 0.028, 16.0)], extra=[], cuts=[],
        door_line=[(-0.46, 0.20), (0.80, 0.20), (0.86, 0.60), (0.82, 0.88), (0.757, 0.9445), (0.160, 1.3185), (-0.44, 1.331), (-0.46, 1.331)],
        band_line=[(-1.46, 0.985), (0.775, 0.944), (0.172, 1.323), (-0.45, 1.3355), (-1.24, 1.302)],
        pane_line=[(-0.405, 0.992), (0.655, 0.968), (0.145, 1.290), (-0.405, 1.302)],
        quarter_line=[(-1.34, 1.010), (-0.52, 0.996), (-0.52, 1.302), (-1.17, 1.274)],
        bonnet_plan=(1.03, 1.90, 0.70, 2.3), bonnet_low=0.62, bonnet_hinge=0.95, bonnet_cuts=[],
        boot_lines=[([(-3, 0.55), (-1.52, 0.55), (-1.52, 1.7), (-3, 1.7)], "xy"),
                    ([(-0.62, 0.605), (0.62, 0.605), (0.60, 0.95), (0.46, 1.6), (-0.46, 1.6), (-0.60, 0.95)], "zy")],
        boot_hinge=(-1.54, 1.385), boot_cuts=[box((0.3, 0.035, 0.42), (-2.04, 0.70, 0), round_=0.012)],
        bumper_front=[(1.60, 0.05), (2.6, 0.05), (2.6, 1.2), (1.84, 1.2), (1.84, 0.74), (1.655, 0.60)],
        bumper_rear=[(-2.6, 0.05), (-1.62, 0.05), (-1.655, 0.52), (-1.72, 0.60), (-2.6, 0.60)],
        headlamp=((0.50, 0.135, 0.36), (1.86, 0.735, 0.66), 0.45, 0.12), projectors=(-0.07, 0.055), projector=0.040, projector_y=0.010,
        tail_lamp=((0.42, 0.17, 0.34), (-1.86, 0.85, 0.70), 0.50, -0.10), tail_lens="lens-smoke.rmat",
        cowl_x=(1.035, 0.955), screen_plan=[(0.33, -0.54), (1.00, -0.685), (1.00, 0.685), (0.33, 0.54)],
        rear_in_boot=True, rear_by="zy", rear_plan=[(-0.535, 0.985), (0.535, 0.985), (0.445, 1.325), (-0.445, 1.325)],
        handle=(-0.33, 0.845, 0.868), arm=0.62, arm_at=(0.08, 0.745), mirror_at=(0.60, 0.985, 0.80),
        intakes=[box((0.6, 0.15, 1.10), (2.0, 0.345, 0), round_=0.04), box((0.6, 0.050, 0.92), (2.0, 0.600, 0), round_=0.02),
                 mirror(box((0.6, 0.12, 0.16), (1.95, 0.345, 0.69), round_=0.035))],
        slats=slats, diffuser=[box((0.4, 0.10, 0.95), (-1.98, 0.27, 0), round_=0.03)], fins=[mirror(box((0.6, 0.3, 0.010), (-1.98, 0.27, 0.08 + 0.16 * i))) for i in range(3)],
        cabin_x=(-0.98, 0.93), engine_at=(1.42, 0.55, 0.0), shelf=(0.40, -1.55, 0.93), dash=(0.60, 0.945), driver=-0.36, hip=(-0.115, 0.52),
        wheel_at=(0.37, 0.88), column=1.12, rear_seat=(-1.00, 0.55, 1), mirror_in=(0.23, 1.335),
        wipers=(-0.62, -0.05), wiper_length=(0.60, 0.50),
        exhaust=exhaust_pipe([(0.9, 0.19, 0.12), (-1.0, 0.19, 0.12), (-1.35, 0.27, 0.40), (-1.99, 0.245, 0.52)], 0.022, (-1.66, 0.27, 0.40), (0.42, 0.15, 0.24), 0.030),
        rim_material="vehicles/common/alloy.rmat", caliper_material="vehicles/common/metal.rmat",
        wheels=(dict(name="front", hub=(1.30, 0.316, 0.770), size="205/55R16", tire=(0.316, 0.205, 0.2032, 4, 0.007), rim=(0.2032, 0.190, 5, 0.048, 0.024, 0.026, 0.078), disc=0.140, inset=0.030, strut=True, cells=(0.0068, 0.0052)),
                dict(name="rear", hub=(-1.30, 0.316, 0.770), size="205/55R16", tire=(0.316, 0.205, 0.2032, 4, 0.007), rim=(0.2032, 0.190, 5, 0.048, 0.024, 0.026, 0.078), disc=0.130, inset=0.030, strut=True, cells=(0.0068, 0.0052))))


def coupe() -> Car:
    slats: list[Shape] = [box((0.7, 0.006, 1.7), (2.0, 0.22 + 0.026 * i, 0)) for i in range(16)]
    return Car(
        # collision: size, middle, degrees about Z
        boxes=[((2.75, 0.66, 1.76), (-0.68, 0.53, 0), 0), ((1.35, 0.46, 1.56), (1.36, 0.42, 0), 0), ((0.95, 0.36, 1.14), (-0.55, 1.06, 0), 0), ((0.85, 0.14, 1.24), (0.22, 0.98, 0), -24), ((0.90, 0.14, 1.10), (-1.35, 1.00, 0), 23)],
        mass=1390, floor=0.130, soft=0.17, skirt=0.200, sport=True, dials="classic", dial_speed=280, across=False, well=0.54,
        side=(-0.35, 0.52, 0.905, 20.0, 1.8), nose=(2.14, 0.36, 1.50), tail=(-2.10, 0.62, 1.9),
        bonnet_line=((0.60, 0.90), (1.98, 0.64), 3.6), belt_line=((-2.15, 0.90), (0.9, 0.83), 9.0),
        roof=(-0.50, 1.285, 8.5, 2.5), screen=((0.66, 0.885), (-0.12, 1.235), 2.6), rear_screen=((-0.95, 1.235), (-1.78, 0.885), 3.2),
        glass_side=(-0.3, (0.90, 0.76), (1.24, 0.56), 1.9, 11.0),
        arches=((1.275, 0.330, 0.366, 0.014), (-1.275, 0.331, 0.368, 0.034)), scoops=[(-0.10, 0.44, 0.22, 0.040, 11.0)],
        extra=[both(box((0.16, 0.030, 1.24), (-2.00, 0.915, 0), rot=(0, 0, -0.16), round_=0.012), sphere(1.93, (-0.20, 0.62, 0)))], cuts=[],
        door_line=[(-0.72, 0.20), (0.46, 0.20), (0.53, 0.55), (0.45, 0.80), (0.315, 0.877), (-0.212, 1.1525), (-0.50, 1.167), (-0.72, 1.152)],
        band_line=[(-1.34, 0.927), (0.335, 0.8735), (-0.205, 1.157), (-0.50, 1.1715), (-0.98, 1.138)],
        pane_line=[(-0.665, 0.933), (0.215, 0.906), (-0.235, 1.127), (-0.50, 1.139), (-0.665, 1.131)],
        quarter_line=[(-1.20, 0.952), (-0.785, 0.938), (-0.785, 1.120), (-0.945, 1.108)],
        bonnet_plan=(0.70, 1.86, 0.73, 2.4), bonnet_low=0.52, bonnet_hinge=0.87,
        bonnet_cuts=[mirror(box((0.16, 0.5, 0.20), (1.15, 0.85, 0.34), rot=(0, 0.35, 0), round_=0.02))],
        boot_lines=[([(-3, 0.66), (-1.70, 0.66), (-1.66, 1.3), (-3, 1.3)], "xy"), ([(-0.61, 0), (0.61, 0), (0.59, 2), (-0.59, 2)], "zy")],
        boot_hinge=(-1.68, 0.90), boot_cuts=[],
        bumper_front=[(1.58, 0.05), (2.6, 0.05), (2.6, 1.2), (1.82, 1.2), (1.82, 0.66), (1.64, 0.55)],
        bumper_rear=[(-2.6, 0.05), (-1.60, 0.05), (-1.66, 0.52), (-1.75, 0.655), (-2.6, 0.655)],
        headlamp=((0.56, 0.105, 0.36), (1.80, 0.665, 0.68), 0.55, 0.16), projectors=(-0.09, 0.01, 0.10), projector=0.028, projector_y=0.008,
        tail_lamp=((0.42, 0.095, 0.48), (-1.99, 0.775, 0.60), 0.32, -0.04), tail_lens="lens-smoke.rmat",
        cowl_x=(0.705, 0.625), screen_plan=[(-0.085, -0.49), (0.650, -0.655), (0.650, 0.655), (-0.085, 0.49)],
        rear_in_boot=False, rear_by="xz", rear_plan=[(-1.61, -0.56), (-0.98, -0.47), (-0.98, 0.47), (-1.61, 0.56)],
        handle=(-0.58, 0.80, 0.893), arm=0.55, arm_at=(-0.14, 0.77), mirror_at=(0.19, 0.905, 0.79),
        intakes=[box((0.7, 0.20, 1.02), (2.0, 0.33, 0), round_=0.06), mirror(box((0.7, 0.17, 0.20), (1.95, 0.335, 0.70), rot=(0.25, 0, 0), round_=0.04))],
        slats=slats, diffuser=[box((0.5, 0.15, 1.05), (-2.05, 0.25, 0), round_=0.04)], fins=[mirror(box((0.6, 0.4, 0.010), (-2.05, 0.27, 0.09 + 0.17 * i))) for i in range(3)],
        cabin_x=(-1.12, 0.62), engine_at=(1.05, 0.50, 0.0), shelf=(0.62, -1.42, 0.86), dash=(0.27, 0.865), driver=-0.35, hip=(-0.44, 0.36),
        wheel_at=(0.045, 0.735), column=1.25, rear_seat=(-1.10, 0.48, 0.82), mirror_in=(-0.17, 1.165),
        wipers=(-0.60, -0.04), wiper_length=(0.58, 0.50),
        exhaust=exhaust_pipe([(0.6, 0.165, 0.10), (-1.0, 0.165, 0.10), (-1.45, 0.24, 0.30), (-2.08, 0.235, 0.40)], 0.030, (-1.72, 0.25, 0.34), (0.40, 0.15, 0.30), 0.044),
        rim_material="vehicles/common/rim-dark.rmat", caliper_material="vehicles/common/caliper-red.rmat",
        wheels=(dict(name="front", hub=(1.275, 0.330, 0.790), size="225/45R18", tire=(0.330, 0.225, 0.2286, 4, 0.006), rim=(0.2286, 0.210, 10, 0.0, 0.021, 0.034, 0.088), disc=0.172, inset=0.030, strut=True, cells=(0.0074, 0.0052)),
                dict(name="rear", hub=(-1.275, 0.331, 0.790), size="255/40R18", tire=(0.331, 0.255, 0.2286, 4, 0.006), rim=(0.2286, 0.240, 10, 0.0, 0.021, 0.046, 0.102), disc=0.165, inset=0.030, strut=True, cells=(0.0074, 0.0052))))


class Dragster(Car):
    """A drag car has a scoop, a cage, wheelie bars and a parachute."""

    # the wheels of the bars, which turn freely: next to no friction
    rollers: list[dict[str, Any]] = [{"kind": "sphere", "radius": 0.062, "offset": (-3.20, 0.385, z), "friction": 0.02} for z in (-0.30, 0.30)]

    def more(self, body: Any, mesh: Any, common: str) -> None:
        at: tuple[float, float, float] = (1.28, 0.93, 0.0)
        scoop: Shape = cut(union(both(box((0.62, 0.22, 0.50), (0, 0.035, 0), round_=0.06), plane(-0.42, 1, 0, 0.215), smooth=0.05),
                                 box((0.86, 0.10, 0.62), (-0.03, -0.055, 0), round_=0.045), smooth=0.10),
                           box((0.50, 0.105, 0.40), (0.22, 0.062, 0), round_=0.035), box((2, 1, 2), (0, -0.60, 0)))
        body.children[[c.name for c in body.children].index("bonnet")].add(
            Node("scoop", at, mesh=mesh("scoop", "The scoop on the bonnet: air for the engine, its mouth forward.", scoop, cell=0.009, simplify=0.0003), material="vehicles/dragster/paint.rmat"),
            Node("scoop-throat", at, mesh=mesh("scoop-throat", "Three butterflies deep in the scoop.", union(box((0.02, 0.10, 0.40), (0.06, 0.06, 0)), *[ring("x", 0.044, 0.006, (0.075, 0.062, -0.12 + 0.12 * i), color=[0.6, 0.12, 0.08]) for i in range(3)], color=[0.03, 0.03, 0.032]), cell=0.006, simplify=0.0004), material=common + "trim.rmat"))
        r: float = 0.022
        cage: Shape = mirror(
            capsule((-0.72, 0.22, 0.62), (-0.72, 0.90, 0.63), r), capsule((-0.72, 0.90, 0.63), (-0.72, 1.23, 0.48), r),
            capsule((-0.72, 1.23, 0.48), (-0.72, 1.25, 0.0), r), capsule((-0.72, 1.23, 0.48), (0.02, 1.215, 0.47), r),
            capsule((0.02, 1.215, 0.47), (0.44, 0.93, 0.62), r), capsule((0.44, 0.93, 0.62), (0.46, 0.24, 0.62), r),
            capsule((0.02, 1.215, 0.47), (0.02, 1.225, 0.0), r), capsule((-0.72, 0.50, 0.63), (0.45, 0.42, 0.63), r),
            capsule((-0.72, 1.21, 0.47), (-1.42, 0.74, 0.42), r), capsule((-0.72, 0.24, 0.60), (-0.72, 1.22, -0.44), r))
        body.add(Node("roll-cage", mesh=mesh("roll-cage", "The cage round the driver: main hoop, front hoop, side bars, stays.", union(cage, color=[0.60, 0.60, 0.61]), cell=0.009, simplify=0.0008), material=common + "metal.rmat"))
        at = (-2.02, 0.34, 0.0)
        bars: Shape = mirror(
            capsule((0, 0, 0.30), (-1.18, 0.045, 0.26), 0.017), capsule((0, 0.16, 0.30), (-1.18, 0.045, 0.26), 0.013),
            capsule((-0.55, 0.021, 0.28), (-0.55, 0.106, 0.28), 0.010),
            capsule((-1.18, 0.045, 0.26), (-1.18, 0.045, 0.0), 0.014), tube("z", 0.062, 0.035, (-1.18, 0.045, 0.30), round_=0.008, color=[0.05, 0.05, 0.05]))
        body.add(Node("wheelie-bars", at, mesh=mesh("wheelie-bars", "Bars that keep the car from going over; their small wheels hang 32 cm above the road and touch it when the nose is about 10 degrees up.", union(bars, color=[0.55, 0.55, 0.56]), cell=0.008, simplify=0.0006), material=common + "metal.rmat"))
        at = (-2.37, 0.62, 0.0)
        pack: Shape = union(box((0.20, 0.20, 0.30), (-0.02, 0, 0), round_=0.05), box((0.16, 0.03, 0.31), (-0.03, 0.02, 0), round_=0.01, color=[0.5, 0.42, 0.05]),
                            capsule((0.12, -0.08, 0), (0.28, -0.10, 0), 0.02), color=[0.05, 0.05, 0.055])
        body.add(Node("parachute", at, mesh=mesh("parachute", "The pack of the brake parachute.", pack, cell=0.009, simplify=0.0006), material=common + "cloth.rmat"))
        hub: Any = self.wheels[1]["hub"]
        axle: Shape = union(mirror(cone((0, 0, 0.12), (0, 0, hub[2] - 0.18), 0.055, 0.042), box((0.62, 0.05, 0.05), (0.33, -0.06, 0.43), rot=(0, 0, 0.05), round_=0.01),
                                   capsule((-0.02, 0.02, 0.36), (-0.06, 0.38, 0.32), 0.026, color=[0.45, 0.04, 0.03])),
                            ellipsoid((0.19, 0.17, 0.17), (0, 0, 0)), capsule((0.1, 0, 0), (0.42, 0.0, 0), 0.05), smooth=0.02, color=[0.12, 0.12, 0.125])
        body.add(Node("axle-rear", (hub[0], hub[1], 0), mesh=mesh("axle-rear", "The live rear axle with its links and dampers.", axle, cell=0.009, simplify=0.0008), material=common + "metal.rmat"))


def dragster() -> Car:
    slats: list[Shape] = [box((0.8, 0.008, 1.7), (2.1, 0.24 + 0.034 * i, 0)) for i in range(16)]
    return Dragster(
        # collision: size, middle, degrees about Z
        boxes=[((3.00, 0.70, 1.78), (-0.78, 0.60, 0), 0), ((1.40, 0.56, 1.66), (1.42, 0.50, 0), 0), ((1.10, 0.38, 1.18), (-0.47, 1.16, 0), 0), ((0.76, 0.14, 1.28), (0.39, 1.08, 0), -28), ((0.70, 0.14, 1.16), (-1.28, 1.08, 0), 30)],
        mass=1390, floor=0.150, soft=0.13, skirt=0.215, sport=True, dials="rally", dial_speed=400, across=False, well=0.44,
        side=(-0.1, 0.62, 0.905, 30.0, 2.6), nose=(2.25, 0.52, 2.3), tail=(-2.35, 0.66, 2.8),
        bonnet_line=((0.72, 0.98), (2.15, 0.78), 4.5), belt_line=((-2.35, 0.97), (0.9, 0.93), 12.0),
        roof=(-0.42, 1.385, 7.5, 2.8), screen=((0.78, 0.965), (0.10, 1.325), 2.6), rear_screen=((-1.00, 1.32), (-1.62, 0.965), 2.6),
        glass_side=(-0.35, (0.97, 0.78), (1.33, 0.60), 2.2, 13.0),
        arches=((1.375, 0.330, 0.370, 0.010), (-1.375, 0.419, 0.458, 0.034)), scoops=[(0.0, 0.50, 0.16, 0.022, 16.0)], extra=[], cuts=[],
        door_line=[(-0.62, 0.18), (0.60, 0.18), (0.66, 0.60), (0.60, 0.88), (0.465, 0.9585), (-0.012, 1.2325), (-0.42, 1.2465), (-0.62, 1.2385)],
        band_line=[(-1.24, 0.985), (0.483, 0.955), (-0.005, 1.237), (-0.42, 1.2510), (-0.94, 1.224)],
        pane_line=[(-0.57, 1.008), (0.37, 0.990), (-0.045, 1.207), (-0.42, 1.220), (-0.57, 1.213)],
        quarter_line=[(-1.10, 1.012), (-0.68, 1.004), (-0.68, 1.207), (-0.91, 1.196)],
        bonnet_plan=(0.82, 2.02, 0.72, 3.6), bonnet_low=0.66, bonnet_hinge=0.955, bonnet_cuts=[box((0.4, 0.5, 0.36), (1.28, 1.0, 0))],
        boot_lines=[([(-3.2, 0.70), (-1.74, 0.70), (-1.72, 1.4), (-3.2, 1.4)], "xy"), ([(-0.66, 0), (0.66, 0), (0.64, 2), (-0.64, 2)], "zy")],
        boot_hinge=(-1.74, 0.955), boot_cuts=[],
        bumper_front=[(1.70, 0.05), (3.0, 0.05), (3.0, 1.2), (1.98, 1.2), (1.98, 0.62), (1.76, 0.55)],
        bumper_rear=[(-3.0, 0.05), (-1.80, 0.05), (-1.83, 0.52), (-1.90, 0.60), (-3.0, 0.60)],
        headlamp=((0.42, 0.150, 0.34), (2.08, 0.715, 0.63), 0.24, 0.0), projectors=(-0.075, 0.070), projector=0.050, projector_y=0.004,
        tail_lamp=((0.40, 0.125, 0.46), (-2.24, 0.80, 0.58), 0.22, 0.0), tail_lens="lens-red.rmat",
        cowl_x=(0.825, 0.745), screen_plan=[(0.135, -0.53), (0.77, -0.670), (0.77, 0.670), (0.135, 0.53)],
        rear_in_boot=False, rear_by="xz", rear_plan=[(-1.52, -0.56), (-1.035, -0.49), (-1.035, 0.49), (-1.52, 0.56)],
        handle=(-0.48, 0.865, 0.885), arm=0.60, arm_at=(-0.02, 0.775), mirror_at=(0.33, 0.995, 0.80),
        intakes=[box((0.8, 0.135, 0.86), (2.1, 0.715, 0), round_=0.03), box((0.8, 0.13, 1.25), (2.1, 0.33, 0), round_=0.04)],
        slats=slats, diffuser=[box((0.5, 0.09, 0.9), (-2.25, 0.28, 0), round_=0.03)], fins=[mirror(box((0.6, 0.3, 0.010), (-2.25, 0.27, 0.10 + 0.2 * i))) for i in range(2)],
        cabin_x=(-0.80, 0.74), engine_at=(1.28, 0.56, 0.0), shelf=(0.55, -1.32, 0.90), dash=(0.40, 0.945), driver=-0.36, hip=(-0.315, 0.46),
        wheel_at=(0.17, 0.83), column=1.20, rear_seat=None, mirror_in=(0.05, 1.262),
        wipers=(-0.61, -0.05), wiper_length=(0.56, 0.48),
        exhaust=exhaust_pipe([(0.9, 0.185, 0.30), (-0.55, 0.185, 0.36), (-0.75, 0.185, 0.36), (-0.95, 0.170, 0.36)], 0.042, (-0.25, 0.185, 0.35), (0.60, 0.11, 0.18), 0.050),
        rim_material="vehicles/common/alloy.rmat", caliper_material="vehicles/common/metal.rmat",
        wheels=(dict(name="front", hub=(1.375, 0.330, 0.775), size="26 x 4.5 in on 15 in", tire=(0.330, 0.114, 0.1905, 3, 0.004), rim=(0.1905, 0.105, 5, 0.0, 0.040, 0.010, 0.036), disc=0.125, inset=0.030, strut=True, cells=(0.0058, 0.0052)),
                dict(name="rear", hub=(-1.375, 0.419, 0.735), size="33 x 14 in slick on 15 in", tire=(0.419, 0.356, 0.1905, 0, 0.0), rim=(0.1905, 0.350, 5, 0.0, 0.046, 0.030, 0.080), disc=0.140, inset=0.060, strut=False, cells=(0.0090, 0.0056))))


# --- machines ---------------------------------------------------------------
#
# A bulldozer and an excavator. All of their shapes are written where the parts
# are in the machine as modelled; about() moves them to the pivot of their node.

Point3 = tuple[float, float, float]

STEEL: list[float] = [0.050, 0.050, 0.054]      # dark paint of the running gear
WORN: list[float] = [0.24, 0.225, 0.21]          # what soil polishes
HOSE: list[float] = [0.022, 0.022, 0.024]
RAIL: float = 0.050                             # from the pins of a chain to where its rollers run


def minus(a: Point3, b: Point3) -> Point3:
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def along(a: Point3, b: Point3) -> tuple[Point3, float]:
    """The direction from @a to @b and how far it is."""
    d: Point3 = minus(b, a)
    length: float = math.sqrt(sum(v * v for v in d))
    return (d[0] / length, d[1] / length, d[2] / length), length


def aim(x: Point3, z: Point3) -> list[float]:
    """The rotation that takes +X to @x and +Z as near as can be to @z."""
    dot: float = sum(p * q for p, q in zip(x, z))
    z = (z[0] - dot * x[0], z[1] - dot * x[1], z[2] - dot * x[2])
    size: float = math.sqrt(sum(v * v for v in z))
    z = (z[0] / size, z[1] / size, z[2] / size)
    y: Point3 = (z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0])
    return [math.atan2(y[2], z[2]), -math.asin(max(-1.0, min(1.0, x[2]))), math.atan2(x[1], x[0])]


def beam(a: Point3, b: Point3, high: float, wide: float, round_: float = 0.0, more: float = 0.0, **extra: Any) -> Shape:
    """A bar from @a to @b, @wide across."""
    way, length = along(a, b)
    return box((length + more, high, wide), [(p + q) / 2 for p, q in zip(a, b)], aim(way, (0.0, 0.0, 1.0)), round_, **extra)


def lug(pin: Point3, foot: Point3, radius: float, half: float, plate: float, grow_: float = 1.25, **extra: Any) -> Shape:
    """Two ears about a pin along Z, with @half on each side of it free between them, that stand on @foot."""
    way, length = along(pin, foot)
    parts: list[Shape] = []
    for s in (1, -1):
        z: float = pin[2] + s * (half + plate / 2)
        parts.append(tube("z", radius, plate, (pin[0], pin[1], z)))
        parts.append(beam((pin[0], pin[1], z), (foot[0], foot[1], z), radius * 2 * grow_ * 0.8, plate))
    parts.append(tube("z", radius * 0.45, 2 * half + 2 * plate + 0.03, pin, color=[0.30, 0.30, 0.31]))
    return union(*parts, **extra)


def prism(points: list[Point], z0: float, z1: float, smooth: float = 0.0) -> Shape:
    """A plate or a block: a convex outline from the side, from @z0 to @z1."""
    return both(outline(points, smooth), around(points, z0, z1))


def around(points: list[Point], z0: float, z1: float) -> Shape:
    """The box about an outline: slanted planes alone tell the mesher no bounds."""
    x0, x1 = min(p[0] for p in points), max(p[0] for p in points)
    y0, y1 = min(p[1] for p in points), max(p[1] for p in points)
    return box((x1 - x0, y1 - y0, abs(z1 - z0)), ((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2))


def hose(points: list[Point3], radius: float = 0.016) -> Shape:
    return union(*[capsule(a, b, radius) for a, b in zip(points, points[1:])], color=HOSE)


class Circle(object):
    """Something a chain runs round; @radius is that of the pins of the chain."""

    def __init__(self, node: str, x: float, y: float, radius: float) -> None:
        self.node: str = node
        self.x: float = x
        self.y: float = y
        self.radius: float = radius


class Track(object):
    """The way of a chain: over its circles in their order, clockwise seen from the right,
    which is the way it runs when the machine goes forward."""

    def __init__(self, circles: list[Circle], pitch: float, height: float, width: float, z: float) -> None:
        self.circles: list[Circle] = circles
        self.pitch: float = pitch
        self.height: float = height
        self.width: float = width
        self.z: float = z
        self.count: int = 0
        self.offset: float = 0.0
        # the idler is pushed forward until a whole number of shoes fits
        idler: Circle = [c for c in circles if c.node == "idler"][0]
        self.count = math.ceil(self.length() / pitch)
        low, high = idler.x, idler.x + 0.3
        for _ in range(50):
            idler.x = (low + high) / 2
            low, high = (idler.x, high) if self.length() < self.count * pitch else (low, idler.x)
        idler.x = round(idler.x, 4)
        # the first pin lies in the rearmost gap of the sprocket: its arc begins where the last line ends
        first: Circle = circles[0]
        start: float = math.atan2(self.pieces()[0][1][1] - first.y, self.pieces()[0][1][0] - first.x)
        self.offset = ((start - math.pi) % (2 * math.pi)) * first.radius % pitch

    def pieces(self) -> list[tuple[str, Any, Any, float, Any]]:
        """Arcs and lines: kind, from, to, length, (circle, angle at the start)."""
        n: int = len(self.circles)
        normals: list[tuple[float, float]] = []
        for i in range(n):
            a, b = self.circles[i], self.circles[(i + 1) % n]
            dx, dy = b.x - a.x, b.y - a.y
            far: float = math.hypot(dx, dy)
            dx, dy = dx / far, dy / far
            lean: float = (a.radius - b.radius) / far
            up: float = math.sqrt(1 - lean * lean)
            normals.append((dx * lean - dy * up, dy * lean + dx * up))
        out: list[tuple[str, Any, Any, float, Any]] = []
        for i, c in enumerate(self.circles):
            m0, m1 = normals[i - 1], normals[i]
            a0: float = math.atan2(m0[1], m0[0])
            turn: float = (a0 - math.atan2(m1[1], m1[0])) % (2 * math.pi)
            if turn > 6.2:
                turn = 0.0
            out.append(("arc", (c.x + c.radius * m0[0], c.y + c.radius * m0[1]), (c.x + c.radius * m1[0], c.y + c.radius * m1[1]), turn * c.radius, (c, a0)))
            d: Circle = self.circles[(i + 1) % n]
            p: tuple[float, float] = (c.x + c.radius * m1[0], c.y + c.radius * m1[1])
            q: tuple[float, float] = (d.x + d.radius * m1[0], d.y + d.radius * m1[1])
            out.append(("line", p, q, math.hypot(q[0] - p[0], q[1] - p[1]), None))
        return out

    def length(self) -> float:
        return sum(p[3] for p in self.pieces())

    def point(self, way: float) -> tuple[float, float]:
        """Where a pin is that has gone @way from the start of the first arc."""
        way %= self.length()
        for kind, p, q, length, arc in self.pieces():
            if way <= length and length > 0:
                if kind == "line":
                    return p[0] + (q[0] - p[0]) * way / length, p[1] + (q[1] - p[1]) * way / length
                c, a0 = arc
                return c.x + c.radius * math.cos(a0 - way / c.radius), c.y + c.radius * math.sin(a0 - way / c.radius)
            way -= length
        return self.pieces()[0][1]

    def shoes(self) -> list[tuple[float, float, float]]:
        """Middle between its pins and turn about Z of each shoe."""
        out: list[tuple[float, float, float]] = []
        for i in range(self.count):
            a: tuple[float, float] = self.point(self.offset + i * self.pitch)
            b: tuple[float, float] = self.point(self.offset + (i + 1) * self.pitch)
            out.append(((a[0] + b[0]) / 2, (a[1] + b[1]) / 2, math.atan2(b[1] - a[1], b[0] - a[0])))
        return out


def track_shoe(pitch: float, width: float, height: float, bars: int) -> Shape:
    """A shoe with its links: the origin midway between its pins, +X the way of the chain, +Y away from the rollers."""
    base: float = 0.044
    plate: float = 0.016
    tip: float = height - base - plate
    grousers: list[Shape] = []
    for i in range(bars):
        x: float = -pitch * 0.36 if bars == 1 else pitch * (-0.36 + 0.72 * i / (bars - 1))
        grousers.append(box((0.020 if bars == 1 else 0.018, tip + 0.01, width - 0.03), (x, base + plate + tip / 2 - 0.005, 0), color=WORN))
    links: Shape = mirror(union(box((pitch * 0.62, 2 * RAIL - 0.008, 0.022), (-pitch * 0.20, -0.004, 0.090)),
                                box((pitch * 0.62, 2 * RAIL - 0.008, 0.022), (pitch * 0.20, -0.004, 0.067))))
    return union(cut(box((pitch * 0.97, plate, width), (0, base + plate / 2, 0)), mirror(tube("y", 0.018, 0.2, (0.0, base, width / 2 - 0.12)))),
                 *grousers, links, tube("z", 0.027, 0.112, (pitch / 2, 0, 0)), tube("z", 0.017, 0.215, (pitch / 2, 0, 0)), color=[0.10, 0.095, 0.09])


def sprocket(radius: float, teeth: int, motor: float) -> Shape:
    """A sprocket round Z with a gap of its teeth toward -X; +Z is the outer side."""
    wheel: Shape = cut(tube("z", radius + 0.022, 0.050), *[tube("z", 0.031, 0.2, (-radius * math.cos(2 * math.pi * i / teeth), -radius * math.sin(2 * math.pi * i / teeth), 0)) for i in range(teeth)], smooth=0.004)
    holes: list[Shape] = [union(tube("z", radius * 0.10, 0.3, (radius * 0.72, 0, 0)), rot=(0, 0, 2 * math.pi * (i + 0.5) / 6)) for i in range(6)]
    hub: Shape = union(tube("z", motor, 0.13, (0, 0, 0.03), round_=0.02), tube("z", motor * 0.72, 0.19, (0, 0, 0.045), round_=0.02))
    bolts: list[Shape] = [tube("z", 0.012, 0.215, (motor * 0.55 * math.cos(math.pi * i / 4), motor * 0.55 * math.sin(math.pi * i / 4), 0.045)) for i in range(8)]
    return union(cut(wheel, *holes, color=[0.12, 0.115, 0.11]), hub, *bolts, color=STEEL)


def idler(radius: float) -> Shape:
    """An idler round Z: two rims for the links, a rib between them."""
    rim: float = radius - RAIL - 0.001
    return union(cut(tube("z", rim, 0.180, round_=0.008, color=WORN), mirror(tube("z", rim * 0.78, 0.09, (0, 0, 0.085), round_=0.02))),
                 tube("z", radius - 0.034, 0.075, round_=0.008), tube("z", rim * 0.36, 0.21, round_=0.012), color=STEEL)


def roller(radius: float, flanges: bool) -> Shape:
    """A roller round Z; the links run on it on both sides of the middle."""
    rim: float = radius - RAIL - 0.001
    parts: list[Shape] = [mirror(tube("z", rim, 0.064, (0, 0, 0.076), round_=0.004, color=WORN)), tube("z", rim * 0.72, 0.21), tube("z", rim * 0.42, 0.30, round_=0.01)]
    if flanges:
        parts.append(mirror(tube("z", rim + 0.024, 0.016, (0, 0, 0.116), round_=0.004)))
    return union(*parts, color=STEEL)


class Machine(object):
    """A machine of nodes with joints, cylinders and tracks: its prefab and the file that tells how it moves."""

    def __init__(self, out: Writer, index: int, name: str, title: str, mass: float, center: Point3) -> None:
        self.out: Writer = out
        self.index: int = index
        self.name: str = name
        self.title: str = title
        self.mass: float = mass
        self.center: Point3 = center
        self.root: Node = Node(name)
        self.nodes: dict[str, Node] = {name: self.root}
        self.parents: dict[str, str] = {}
        self.joints: list[dict[str, Any]] = []
        self.cylinders: list[dict[str, Any]] = []
        self.links: list[dict[str, Any]] = []
        self.tracks: list[dict[str, Any]] = []
        self.tools: list[dict[str, Any]] = []
        self.extra: list[str] = []
        self.levers: list[str] = []

    def part(self, parent: str, name: str, comment: str, shape: Any, material: str, at: Any = (0.0, 0.0, 0.0), cell: float = 0.014,
             simplify: float = 0.0008, sharp: bool = True, file: str = "", rot: Any = None, note: str = "", components: Any = None, crease: int = 0, shading: float = 0.0) -> Node:
        """A node with its mesh; @shape stands where it is in the machine, or is about the node when @rot is given."""
        mesh: str = ""
        if shape is not None:
            # the dark paint has its colour in the mesh
            if material == "paint-dark.rmat" and "color" not in shape:
                shape = shape | {"color": STEEL}
            body: Shape = shape if rot is not None else about(at, shape)
            mesh = f"vehicles/{self.name}/" + self.out.shape(self.name, file or name, comment, body, cell, simplify=simplify, sharp=sharp, crease=30 if sharp else crease, shading=shading)
        elif file:
            mesh = file if "/" in file else f"vehicles/{self.name}/{file}.mesh.yaml"
        node: Node = Node(name, at, rot, mesh=mesh, material=material if "/" in material else f"vehicles/common/{material}", components=components, note=note)
        return self.add(parent, node)

    def add(self, parent: str, node: Node) -> Node:
        self.nodes[parent].add(node)
        self.nodes[node.name] = node
        self.parents[node.name] = parent
        return node

    def joint(self, node: str, axis: Any, limits: Any, drive: str, speed: float) -> None:
        """@node turns about its origin; limits in radians from the pose of the model, None for all the way round."""
        self.joints.append({"node": node, "on": self.parents[node], "at": list(self.nodes[node].at), "axis": [float(v) for v in axis]}
                           | ({"limits": [float(v) for v in limits]} if limits else {}) | {"drive": drive, "speed": speed})

    def cylinder(self, name: str, on: str, a: Point3, to: str, b: Point3, reach: tuple[float, float], bore: float, rod: float,
                 gland: float, joint: str, pin: Any = (0.0, 0.0, 1.0), behind: float = 0.0) -> None:
        """A cylinder from a pin on one node to a pin on another. @reach is the least and the most between the
        pins, @gland how far from its pin the barrel ends, @behind how far it goes on behind a pin on its middle."""
        low, high = reach
        eye: float = rod * 1.9
        length: float = high - gland + 0.12
        if low < gland + eye or length + 0.02 > low + behind - (0.0 if behind else bore + 0.03):
            raise ValueError(f"{self.name}: {name} cannot be built: {low:.3f} to {high:.3f}, gland {gland:.3f}, rod {length:.3f}")
        way, far = along(a, b)
        if not low - 1e-6 <= far <= high + 1e-6:
            raise ValueError(f"{self.name}: {name} is {far:.3f} long as modelled")
        wide: float = bore * 1.7
        barrel: list[Shape] = [tube("x", bore, gland + behind - (bore * 0.8 if not behind else 0.0), ((gland - behind + (bore * 0.8 if not behind else 0.0)) / 2, 0, 0), round_=0.006),
                               tube("x", bore * 1.14, 0.055, (gland - 0.028, 0, 0), round_=0.006),
                               box((0.05, bore * 0.7, bore * 0.8), (gland - 0.10, bore, 0), round_=0.008), box((0.05, bore * 0.7, bore * 0.8), (-behind + bore * 1.6, bore, 0), round_=0.008),
                               capsule((gland - 0.10, bore * 1.25, 0), (-behind + bore * 1.6, bore * 1.25, 0), 0.012)]
        if behind:
            barrel += [tube("x", bore * 1.1, 0.03, (-behind + 0.015, 0, 0)), box((0.11, bore * 1.7, bore * 2.35), round_=0.012), tube("z", bore * 0.42, bore * 3.4)]
        else:
            barrel.append(tube("z", bore * 0.95, wide, round_=0.006))
        turn: list[float] = aim(way, pin)
        back: list[float] = aim((-way[0], -way[1], -way[2]), pin)
        self.part(on, f"{name}-barrel", "The barrel of a cylinder about its pin; +X is toward the rod.", union(*barrel, color=STEEL), "paint-dark.rmat", a, 0.010, 0.0007, file=f"{name}-barrel", rot=turn)
        self.part(to, f"{name}-rod", "The rod of a cylinder about its pin; +X is toward the barrel.", union(
            tube("x", rod, length - eye * 0.7, ((length + eye * 0.7) / 2, 0, 0)), tube("z", eye, wide, round_=0.005, color=STEEL), tube("x", rod * 1.35, eye * 0.9, (eye * 1.1, 0, 0), round_=0.004, color=STEEL),
            color=[0.72, 0.72, 0.74]), "chrome.rmat", b, 0.008, 0.0005, file=f"{name}-rod", rot=back)
        self.cylinders.append({"name": name, "barrel": f"{name}-barrel", "on": on, "from": list(a), "rod": f"{name}-rod", "to-node": to, "to": list(b),
                               "pin": [float(v) for v in pin], "length": [low, high], "bore": 2 * bore * 0.86, "rod-diameter": 2 * rod, "moves": joint})

    def track(self, side: str, track: Track, shoe: str, teeth: int) -> None:
        holder: Node = self.add(self.name, Node(f"track-{side}", note="the first shoe of this chain; machine-parts3d adds the others"))
        x, y, turn = track.shoes()[0]
        holder.add(Node(f"shoe-{side}", (x, y, track.z if side == "right" else -track.z), (0, 0, turn), mesh=shoe, material="vehicles/common/track.rmat"))
        self.tracks.append({"side": side, "track": track, "shoe": shoe, "teeth": teeth})

    def body(self, name: str, mass: float, boxes: list[tuple[Any, Any, float]]) -> None:
        """A body of its own for a node: size, middle in the machine and turn about Z of its boxes."""
        node: Node = self.nodes[name]
        node.physics = {"body": "dynamic", "mass": mass, "friction": 0.5, "shapes": [
            {"kind": "box", "half_extents": [v / 2 for v in size], "offset": list(minus(at, node.at))} | ({"rotation": [0, 0, turn]} if turn else {}) for size, at, turn in boxes]}

    def hinges(self, bodies: dict[str, str], swing: float, stops: dict[str, tuple[float, float]] = {}) -> None:
        """Joints between the bodies, each with a part of the one that holds it, and the cylinders that
        push them. Never the root: an instance in a level has another name."""
        turns: dict[str, dict[str, Any]] = {j["node"]: j for j in self.joints}
        for node, on in bodies.items():
            joint: Any = turns.get(node)
            # limits of a joint3d count how its target turns, so its axis is the other way
            axis: list[float] = [-v for v in joint["axis"]] if joint else [0.0, 0.0, -1.0]
            props: dict[str, Any] = {"kind": "hinge", "target-name": on, "collide": False, "axis-x": axis[0], "axis-y": axis[1], "axis-z": axis[2]}
            if joint and "limits" in joint:
                props |= {"limits-enabled": True, "limit-min": joint["limits"][0], "limit-max": joint["limits"][1]}
            if node in stops:
                props |= {"limits-enabled": True, "limit-min": round(stops[node][0], 4), "limit-max": round(stops[node][1], 4)}
            if joint and joint["drive"] == "motor":
                # at no speed it is the brake of the swing
                props |= {"motor-velocity": 0.0, "motor-max-force": swing}
            self.nodes[node].components.append({"type": "joint3d", "props": props})
        for c in self.cylinders:
            joint = turns[c["moves"]]
            if joint["node"] not in bodies:
                continue
            low, high = c["length"]
            speed: float = (high - low) / (joint["limits"][1] - joint["limits"][0]) * joint["speed"]
            # 5 mm more at each end: the joint stops first
            self.nodes[c["barrel"]].components.append({"type": "cylinder3d", "props": {
                "to": c["rod"], "bore": round(1000 * c["bore"], 1), "rod": round(1000 * c["rod-diameter"], 1), "shortest": low - 0.005, "stroke": high - low + 0.01, "most-speed": round(speed, 3)}})

    def finish(self, frame: str, boxes: list[tuple[Any, Any, float]], mass: float) -> None:
        self.body(self.name, mass, boxes)
        self.root.components.append({"type": "machine-parts3d", "props": {"file": self.name}})
        comment: str = self.title + "\n\n" + frame + "\nNodes (docs/modules/automotive/models.org says what each is for):\n" + "\n".join("  " + n for n in self.root.names())
        lines: list[str] = ["type: prefab", f"name: {self.name}", "nodes:"]
        self.root.write(lines, 2, (0.0, 0.0, 0.0), [0, 0x1000], self.index)
        self.out.add(f"{self.name}/{self.name}.rprefab", comment, "\n".join(lines))
        self.write_yaml()

    def write_yaml(self) -> None:
        def text(key: str, value: Any) -> str:
            return f"{key}: {flow(value)}"

        lines: list[str] = ["version: 1", f"name: {self.name}", f"mass: {flow(float(self.mass))}", f"center: {flow(list(self.center))}"]
        if self.joints:
            lines.append("joints:")
            for j in self.joints:
                lines.append("  - {" + ", ".join(text(k, v) for k, v in j.items()) + "}")
        if self.cylinders:
            lines.append("cylinders:")
            for c in self.cylinders:
                items: list[str] = [text(k, v) for k, v in c.items()]
                lines += [f"  - {items[0]}"] + [f"    {item}" for item in items[1:]]
        if self.links:
            lines.append("links:")
            for link in self.links:
                items = [text(k, v) for k, v in link.items()]
                lines += [f"  - {items[0]}"] + [f"    {item}" for item in items[1:]]
        if self.tracks:
            lines.append("tracks:")
            for entry in self.tracks:
                track: Track = entry["track"]
                side: str = entry["side"]
                lines += [f"  - side: {side}", f"    node: track-{side}", f"    shoe: {entry['shoe']}", "    material: vehicles/common/track.rmat",
                          f"    count: {track.count}", f"    teeth: {entry['teeth']}", f"    pitch: {number(track.pitch)}", f"    width: {number(track.width)}", f"    height: {number(track.height)}",
                          f"    z: {number(track.z if side == 'right' else -track.z)}", f"    offset: {number(track.offset)}", "    circles:"]
                for c in track.circles:
                    lines.append(f"      - {{node: {c.node}, x: {number(c.x)}, y: {number(c.y)}, radius: {number(c.radius)}}}".replace(f"node: {c.node}", f"node: {track_node(c.node, side)}"))
        if self.levers:
            lines += ["levers:"] + self.levers
        if self.tools:
            lines.append("tools:")
            for tool in self.tools:
                items = [text(k, v) for k, v in tool.items()]
                lines += [f"  - {items[0]}"] + [f"    {item}" for item in items[1:]]
        self.out.add(f"{self.name}/{self.name}.machine.yaml", "How the parts of the machine move. The format is in docs/modules/automotive/models.org.\n"
                     "All points are in the frame of the machine, metres, with every part as it is modelled.", "\n".join(lines + self.extra))


def track_node(name: str, side: str) -> str:
    """idler and right: idler-right; roller-2: roller-right-2."""
    word, _, rest = name.partition("-")
    return f"{word}-{side}" + (f"-{rest}" if rest else "")


def running_gear(m: Machine, track: Track, bars: int, teeth: int, motor: float, parent: str) -> None:
    """Chains, sprockets, idlers and rollers of both sides."""
    mesh: str = f"vehicles/{m.name}/"
    m.out.shape(m.name, "track-shoe", "One shoe of the chain with its links. The origin is midway between its pins, +X the way the chain runs,\n+Y away from the rollers. Code repeats it along the way of the chain.",
                track_shoe(track.pitch, track.width, track.height, bars), 0.009, simplify=0.0012, sharp=True, crease=30)
    done: set[str] = set()
    for word, s in SIDES:
        for c in track.circles:
            kind: str = c.node.partition("-")[0]
            shape: Any = None
            if kind not in done:
                done.add(kind)
                shape = {"sprocket": lambda: sprocket(c.radius, teeth, motor), "idler": lambda: idler(c.radius),
                         "carrier": lambda: roller(c.radius, False), "roller": lambda: roller(c.radius, True)}[kind]()
                m.out.shape(m.name, kind, {"sprocket": "The sprocket, round Z, its outer side toward +Z; a gap of its teeth is at -X.", "idler": "The idler, round Z.",
                                           "carrier": "A roller below the upper run of the chain, round Z.", "roller": "A roller on the lower run of the chain, round Z."}[kind], shape, 0.008, simplify=0.0009, sharp=True, crease=30)
            # the left side is the right one seen in a mirror: turned about X the gap stays behind
            m.add(parent, Node(track_node(c.node, word), (c.x, c.y, s * track.z), None if s > 0 or kind != "sprocket" else (math.pi, 0, 0), mesh=mesh + f"{kind}.mesh.yaml",
                               material="vehicles/common/paint-dark.rmat"))
        m.track(word, track, mesh + "track-shoe.mesh.yaml", teeth)


class Cab(object):
    """A cab from its outline seen from the side."""

    def __init__(self, line: list[Point], z0: float, z1: float, soft: float = 0.05) -> None:
        self.line: list[Point] = line
        self.z0: float = z0
        self.z1: float = z1
        self.soft: float = soft
        # name, comment, hole, where it is cut
        self.panes: list[tuple[str, Shape]] = []
        self.door: Any = None

    def solid(self) -> Shape:
        """All of it, with round edges."""
        return both(both(outline(self.line), plane(0, 0, 1, self.z1), plane(0, 0, -1, -self.z0), smooth=self.soft), around(self.line, self.z0, self.z1))

    def skin(self, thick: float, sunk: float) -> Shape:
        return cut(grow(-sunk, self.solid()), grow(-sunk - thick, self.solid()))

    def paint(self) -> Shape:
        return cut(self.skin(0.050, 0.0), *[grow(0.0, hole) for _, hole in self.panes], *([grow(0.005, self.door)] if self.door else []))

    def door_paint(self) -> Shape:
        return cut(both(self.skin(0.045, 0.0), self.door), *[hole for _, hole in self.panes])

    def seals(self, door: bool) -> Shape:
        rings: list[Shape] = [cut(grow(0.001, hole), grow(-0.022, hole)) for name, hole in self.panes if ("door" in name) == door]
        return both(self.skin(0.036, 0.006), union(*rings), color=BLACK)

    def lining(self) -> Shape:
        """The dark inside of the walls and the roof."""
        return cut(self.skin(0.022, 0.051), *[grow(0.004, hole) for _, hole in self.panes], *([grow(0.012, self.door)] if self.door else []), color=[0.055, 0.055, 0.058])

    def pane(self, hole: Shape) -> Shape:
        return both(self.skin(0.012, 0.018), grow(-0.010, hole))


def make_cab(m: Machine, parent: str, cab: Cab, floor: float, seat_at: Point3, door_hinge: Any) -> None:
    """The nodes of a cab with what a driver needs."""
    glass: str = "glass.rmat"
    m.part(parent, "cab", "The painted frame of the cab: open where panes and the door are.", cab.paint(), "paint-machine.rmat", cell=0.013, simplify=0.0008)
    m.part("cab", "cab-seals", "The rubber round the fixed panes.", cab.seals(False), "trim.rmat", cell=0.011, simplify=0.0012)
    x, y, z = seat_at
    dark: list[float] = [0.045, 0.045, 0.048]
    zm: float = (cab.z0 + cab.z1) / 2
    inside: Shape = grow(-0.055, cab.solid())
    front: float = max(p[0] for p in cab.line)
    fitted: Shape = both(union(
        box((3.0, 0.03, 3.0), (x, floor, zm), color=[0.035, 0.035, 0.037]),
        *[box((3.0, 0.004, 0.02), (x, floor + 0.017, z + 0.07 * i), color=[0.028, 0.028, 0.03]) for i in range(-5, 6)],
        *[box((0.62, 0.30, 0.15), (x + 0.10, y - 0.04, z + 0.36 * s), round_=0.03) for s in (1, -1)],
        *[box((0.34, 0.05, 0.11), (x + 0.06, y + 0.17, z + 0.36 * s), round_=0.022, color=[0.03, 0.03, 0.032]) for s in (1, -1)],
        box((0.30, 0.22, 0.42), (x, y - 0.33, z), round_=0.02),
        *[beam((front - 0.35, floor + 0.02, z + 0.10 * s), (front - 0.42, floor + 0.12, z + 0.10 * s), 0.012, 0.09, color=[0.06, 0.06, 0.06]) for s in (1, -1)]), inside, color=dark)
    m.part("cab", "cab-interior", "Floor, consoles, foot pedals and the lining of the walls.", union(cab.lining(), fitted), "cabin-trim.rmat", cell=0.013, simplify=0.0011)
    m.part("cab", "seat", "", None, "cabin-cloth.rmat", (x, y, z), file="vehicles/common/seat.mesh.yaml")
    m.add("cab", Node("driver", (x, y, z), note="where the hips of the driver belong"))
    for word, s in SIDES:
        at: Point3 = (x + 0.36, y + 0.19, z + 0.36 * s)
        m.part("cab", f"lever-{word}", "A lever about its joint in the console; the knob is where a hand goes.", union(
            tube("y", 0.032, 0.03, (0, 0.0, 0), round_=0.008), capsule((0, 0, 0), (0.0, 0.10, 0), 0.010), union(ellipsoid((0.024, 0.045, 0.022), (0.004, 0.145, 0))), color=[0.028, 0.028, 0.03]), "cabin-trim.rmat", at, 0.006, 0.0006, sharp=False, file="lever", rot=(0.0, 0.0, 0.0))
    # a screen on a stalk before the right hand
    m.part("cab", "monitor", "The instruments on their stalk.", union(
        box((0.035, 0.17, 0.24), (0, 0, 0), rot=(0, 0.35, -0.20), round_=0.012), capsule((0.02, -0.05, 0), (0.05, -0.42, 0.02), 0.016), color=[0.03, 0.03, 0.032]), "cabin-trim.rmat", (x + 0.62, y + 0.30, z + 0.33), 0.008, 0.0008, sharp=False, rot=(0.0, 0.0, 0.0))
    m.add("monitor", Node("gauge-screen", (-0.0185, 0.0038, -0.0068), (0, 0.35, -0.20), visual={"kind": "primitive", "primitive": "cube", "material": "vehicles/common/gauge.rmat", "params": {"size_x": 0.003, "size_y": 0.135, "size_z": 0.205}}))
    # its +Y looks at the driver and its +X is up
    m.add("gauge-screen", Node("gauge-machine", (-0.0025, 0.0, 0.0), (0, 0, QUARTER), note="what the screen shows", components=[{"type": "gauge3d", "props": {"file": "machine", "width": 0.20, "height": 0.13, "pixels": 1024}}]))
    if cab.door is not None:
        m.part("cab", "door-left", "The door; it opens about Y at its hinges.", cab.door_paint(), "paint-machine.rmat", door_hinge, 0.012, 0.0008)
        m.part("door-left", "door-seals", "The rubber round the panes of the door, and its handle.", union(cab.seals(True), color=BLACK), "trim.rmat", door_hinge, 0.011, 0.0012)
    for name, hole in cab.panes:
        m.part("door-left" if "door" in name else "cab", name, "A pane.", cab.pane(hole), glass, door_hinge if "door" in name else (0.0, 0.0, 0.0), 0.0055, 0.0003, sharp=False, crease=30)


def work_lamp(m: Machine, parent: str, name: str, at: Point3, turn: float) -> None:
    """A working lamp that shines along its own +X."""
    m.part(parent, name + "-housing", "The housing of a working lamp; it shines along +X.", union(
        cut(box((0.09, 0.115, 0.15), (0, 0, 0), round_=0.018), box((0.04, 0.095, 0.13), (0.045, 0, 0), round_=0.010)), box((0.03, 0.06, 0.03), (-0.02, -0.075, 0)), color=[0.03, 0.03, 0.032]), "trim.rmat", at, 0.006, 0.0007, sharp=False, file="lamp-housing", rot=(0.0, turn, 0.0))
    node: Node = m.part(name + "-housing", name, "What shines in a working lamp.", box((0.012, 0.092, 0.127), (0.027, 0, 0), round_=0.003), "lamp-white.rmat", (0.0, 0.0, 0.0), 0.005, 0.0004, sharp=False, file="lamp", rot=(0.0, 0.0, 0.0), components=lamp(1.0, 0.95, 0.86))
    node.add(Node(name + "-beam", (0.10, 0, 0), (-0.25, -QUARTER, 0), visual={"kind": "light", "params": {"light_type": "spot", "beam": "dipped", "intensity": 3.0, "range": 30, "outer-angle": 65, "cast_shadows": False}}))


def reach(a: Point3, b: Point3, pivot: Point3, axis: str, limits: tuple[float, float]) -> tuple[float, float]:
    """The least and the most between @a, which stays, and @b, which turns about @pivot."""
    far: list[float] = []
    for i in range(101):
        t: float = limits[0] + (limits[1] - limits[0]) * i / 100
        far.append(along(a, turned(b, pivot, axis, t))[1])
    if any((q - p) * (far[-1] - far[0]) < 0 for p, q in zip(far, far[1:])):
        raise ValueError("a cylinder goes over its dead point")
    return min(far), max(far)


def turned(p: Point3, pivot: Point3, axis: str, angle: float) -> Point3:
    x, y, z = minus(p, pivot)
    c, s = math.cos(angle), math.sin(angle)
    if axis == "z":
        x, y = c * x - s * y, s * x + c * y
    elif axis == "x":
        y, z = c * y - s * z, s * y + c * z
    else:
        x, z = c * x + s * z, c * z - s * x
    return (x + pivot[0], y + pivot[1], z + pivot[2])


MACHINE_FRAME: str = """+X is forward, +Y up, +Z right; metres; the origin is on the ground below the
middle of the tracks. A node's origin is its pin, hinge or hub, and a part
stands as modelled when its node is not turned. Barrels and rods of cylinders
have +X toward each other. The chains are not in here: code lays the shoes
along the way that the .machine.yaml gives.
"""


def bulldozer(out: Writer) -> Machine:
    """18 t: hull, cab, a blade on a push frame, a ripper."""
    m: Machine = Machine(out, 5, "bulldozer", "A crawler tractor of about 18 t with a blade that lifts and tilts, and a ripper.", 18000, (0.12, 0.95, 0.0))
    yellow: str = "paint-machine.rmat"
    dark: str = "paint-dark.rmat"

    track: Track = Track([Circle("sprocket", -1.45, 0.577, 0.3922), Circle("carrier-1", 0.10, 0.795, 0.125), Circle("idler", 1.45, 0.480, 0.335)]
                         + [Circle(f"roller-{i + 1}", 1.02 - 0.335 * i, 0.265, 0.150) for i in range(7)], 0.203, 0.115, 0.56, 0.94)
    ix: float = track.circles[2].x
    hull: Shape = union(
        # belly, tank and what the ripper hangs on
        prism([(-1.72, 0.52), (-1.50, 0.42), (1.45, 0.42), (1.66, 0.60), (1.66, 1.10), (-1.72, 1.10)], -0.50, 0.50),
        box((0.62, 0.86, 1.60), (-1.52, 1.62, 0), round_=0.07), box((0.40, 0.30, 0.96), (-1.62, 1.12, 0)),
        # the bonnet, its nose
        Cab([(0.16, 1.00), (1.42, 1.00), (1.42, 1.80), (0.16, 1.96)], -0.45, 0.45).solid(),
        cut(box((0.30, 1.30, 1.00), (1.55, 1.18, 0), round_=0.05), box((0.10, 0.92, 0.74), (1.70, 1.26, 0), round_=0.02)),
        # fenders
        mirror(box((1.86, 0.045, 0.78), (-0.72, 1.165, 0.86), round_=0.015), box((0.04, 0.10, 0.74), (0.20, 1.13, 0.86), round_=0.01), box((0.32, 0.045, 0.72), (-1.66, 1.165, 0.86), round_=0.015),
               # the bearing of a lifting cylinder on the side of the nose
               box((0.20, 0.26, 0.030), (1.62, 1.80, 0.515), round_=0.008), box((0.22, 0.24, 0.05), (1.58, 1.70, 0.485)), box((0.20, 0.26, 0.030), (1.62, 1.80, 0.745), round_=0.008), box((0.05, 0.22, 0.25), (1.535, 1.80, 0.63))),
        # brackets of the ripper
        mirror(prism([(-2.09, 0.66), (-2.02, 0.62), (-1.60, 0.62), (-1.60, 0.90), (-2.02, 0.82), (-2.09, 0.78)], 0.345, 0.385), prism([(-2.09, 0.66), (-2.02, 0.62), (-1.60, 0.62), (-1.60, 0.90), (-2.02, 0.82), (-2.09, 0.78)], 0.215, 0.255), tube("z", 0.045, 0.23, (-2.0, 0.72, 0.30)),
               prism([(-1.99, 1.58), (-1.92, 1.56), (-1.74, 1.56), (-1.74, 1.88), (-1.92, 1.76), (-1.99, 1.72)], 0.355, 0.385), prism([(-1.99, 1.58), (-1.92, 1.56), (-1.74, 1.56), (-1.74, 1.88), (-1.92, 1.76), (-1.99, 1.72)], 0.215, 0.245), tube("z", 0.030, 0.19, (-1.90, 1.66, 0.30))))
    m.part("bulldozer", "hull", "The hull: belly, bonnet, nose, tank, fenders and the brackets of blade and ripper.", hull, yellow, cell=0.015, simplify=0.0009)
    trim: Shape = union(
        *[box((0.03, 0.020, 0.72), (1.672, 0.84 + 0.052 * i, 0), rot=(0, 0, 0.35)) for i in range(17)], box((0.012, 0.92, 0.74), (1.653, 1.26, 0), color=[0.015, 0.015, 0.016]),
        *[box((0.66, 0.018, 0.014), (0.85, 1.22 + 0.055 * i, s * 0.452)) for i in range(8) for s in (1, -1)],
        mirror(box((1.70, 0.008, 0.62), (-0.70, 1.190, 0.86)), box((0.34, 0.03, 0.16), (-0.42, 0.98, 1.30)), box((0.03, 0.20, 0.03), (-0.56, 1.08, 1.27)), box((0.03, 0.20, 0.03), (-0.28, 1.08, 1.27)),
               hand_rail([(-1.32, 2.02, 0.72), (-1.32, 2.30, 0.72), (-1.74, 2.30, 0.72), (-1.74, 2.02, 0.72)])),
        tube("y", 0.10, 0.10, (0.52, 1.95, 0.20), round_=0.02), tube("y", 0.145, 0.16, (0.52, 2.05, 0.20), round_=0.03), tube("y", 0.055, 0.05, (-1.55, 2.07, 0.45), round_=0.01),
        mirror(hose([(1.45, 1.66, 0.50), (1.40, 1.90, 0.60), (1.55, 2.02, 0.62)])), color=[0.035, 0.035, 0.037])
    m.part("hull", "hull-trim", "Grille, louvres, tread plates, steps, rails, air filter, hoses.", trim, "trim.rmat", cell=0.010, simplify=0.0011)
    pipe: Shape = cut(union(tube("y", 0.052, 0.86, (0.92, 2.30, -0.18)), tube("y", 0.080, 0.42, (0.92, 2.12, -0.18), round_=0.02), beam((0.92, 2.70, -0.18), (0.80, 2.84, -0.18), 0.10, 0.10, 0.048), color=[0.10, 0.095, 0.09]),
                      beam((0.90, 2.72, -0.18), (0.68, 2.98, -0.18), 0.08, 0.08, 0.038))
    m.part("hull", "exhaust-pipe", "The exhaust on the bonnet.", pipe, "metal.rmat", cell=0.008, simplify=0.0007).add(Node("exhaust", (0.77, 2.875, -0.18), (0, 0, 2.28), note="the open end; gas leaves along +X of this node"))

    # what stands on the ground
    for word, s in SIDES:
        z: float = track.z

        def at_side(*shapes: Shape) -> Shape:
            # written for the right side; the left one is what a mirror shows of it
            return both(mirror(*shapes), side_of(s, 0.0))

        carrier: Circle = track.circles[1]
        frame: Shape = at_side(
            box((2.24, 0.26, 0.24), (0.0, 0.575, z), round_=0.02), box((2.36, 0.05, 0.34), (0.02, 0.435, z)),
            *[box((0.11, 0.12, 0.022), (c.x, 0.37, z + 0.153 * k), color=[0.09, 0.09, 0.092]) for c in track.circles if c.node.startswith("roller") for k in (1, -1)],
            box((0.10, 0.17, 0.05), (carrier.x, 0.76, z - 0.135)), tube("z", 0.028, 0.14, (carrier.x, carrier.y, z - 0.08)),
            *[beam((1.08, 0.50, z + 0.128 * k), (ix + 0.07, 0.480, z + 0.128 * k), 0.13, 0.032) for k in (1, -1)],
            # to the hull, and the trunnion of the push arm
            box((0.40, 0.20, 0.36), (-0.60, 0.60, 0.63)), box((0.22, 0.16, 0.36), (0.80, 0.60, 0.63)), tube("z", 0.085, 0.44, (-0.15, 0.50, 1.21)), tube("z", 0.135, 0.10, (-0.15, 0.50, 1.10), round_=0.01),
            tube("z", 0.24, 0.16, (-1.45, 0.577, 0.79), round_=0.02), box((0.40, 0.30, 0.22), (-1.18, 0.60, 0.70)))
        m.part("bulldozer", f"track-frame-{word}", "What carries the rollers, the idler and the push arm of one side.", frame, dark, cell=0.015, simplify=0.0010)
    running_gear(m, track, 1, 12, 0.20, "hull")

    # the cab
    cab: Cab = Cab([(-1.22, 1.20), (0.10, 1.20), (0.20, 1.95), (0.12, 3.02), (-1.22, 3.02)], -0.74, 0.74, 0.05)
    front: Shape = plane(-1, 0, 0, 0.0)
    rear: Shape = plane(1, 0, 0, -1.05)
    left: Shape = plane(0, 0, 1, -0.6)
    right: Shape = plane(0, 0, -1, -0.6)
    cab.door = both(outline([(-0.86, 1.30), (0.02, 1.30), (0.095, 1.95), (0.03, 2.86), (-0.86, 2.86)], 0.05), left)
    cab.panes = [
        ("windscreen", both(outline([(-0.62, 2.02), (0.62, 2.02), (0.62, 2.84), (-0.62, 2.84)], 0.05, "zy"), front)),
        ("window-door", both(outline([(-0.77, 1.95), (0.01, 1.95), (0.015, 2.05), (-0.04, 2.78), (-0.77, 2.78)], 0.04), left)),
        ("window-door-low", both(outline([(-0.77, 1.38), (-0.05, 1.38), (0.005, 1.86), (-0.77, 1.86)], 0.04), left)),
        ("window-side", both(outline([(-1.14, 1.95), (-0.93, 1.95), (-0.93, 2.80), (-1.14, 2.80)], 0.03), left)),
        ("window-right", both(outline([(-1.10, 1.45), (0.0, 1.45), (0.08, 1.98), (0.01, 2.82), (-1.10, 2.82)], 0.05), right)),
        ("window-rear", both(outline([(-0.62, 2.14), (0.62, 2.14), (0.62, 2.84), (-0.62, 2.84)], 0.05, "zy"), rear))]
    make_cab(m, "hull", cab, 1.27, (-0.62, 1.86, 0.0), (-0.86, 2.0, -0.72))
    m.part("cab", "cab-trim", "Rails, wipers and the box of the air conditioner.", union(
        hand_rail([(0.05, 1.42, -0.79), (0.15, 1.92, -0.79), (0.10, 2.50, -0.79)]), capsule((0.06, 1.46, -0.79), (0.06, 1.46, -0.72), 0.013), capsule((0.105, 2.46, -0.79), (0.10, 2.46, -0.72), 0.013),
        box((0.62, 0.12, 0.90), (-0.72, 3.08, 0), round_=0.03), beam((0.212, 2.05, 0.05), (0.168, 2.62, 0.30), 0.012, 0.018), beam((-1.232, 2.16, 0.05), (-1.232, 2.66, 0.25), 0.012, 0.018), color=[0.03, 0.03, 0.032]), "trim.rmat", cell=0.008, simplify=0.0009)
    m.part("cab", "beacon", "The amber beacon on the roof.", tube("y", 0.048, 0.10, (0, 0.06, 0), round_=0.018), "lamp-amber.rmat", (-0.72, 3.14, 0.0), 0.006, 0.0005, sharp=False, rot=(0.0, 0.0, 0.0), components=lamp(1.0, 0.45, 0.04))
    for word, s in SIDES:
        work_lamp(m, "cab", f"lamp-front-{word}", (0.02, 3.10, s * 0.55), 0.0)
        work_lamp(m, "cab", f"lamp-rear-{word}", (-1.14, 3.10, s * 0.55), math.pi)

    # the push frame turns about its trunnions, the blade tilts on a ball in the middle of its beam
    arm_at: Point3 = (-0.15, 0.50, 0.0)
    ball: Point3 = (2.46, 0.46, 0.0)
    lift: tuple[float, float] = (math.radians(-9), math.radians(19))
    push: Shape = union(
        mirror(beam((-0.15, 0.50, 1.345), (2.24, 0.42, 1.345), 0.22, 0.10, 0.012), tube("z", 0.165, 0.105, (-0.15, 0.50, 1.345)), tube("z", 0.095, 0.13, (-0.15, 0.50, 1.35), color=[0.24, 0.24, 0.25]),
               prism([(1.90, 0.32), (2.26, 0.32), (2.26, 0.53), (1.90, 0.54)], 1.10, 1.30),
               lug((2.30, 0.62, 0.63), (2.30, 0.50, 0.63), 0.062, 0.062, 0.028)),
        box((0.17, 0.22, 2.78), (2.30, 0.42, 0), round_=0.012), tube("x", 0.085, 0.10, (2.40, 0.46, 0)),
        # the mast that the back of the blade leans on
        prism([(2.24, 0.45), (2.38, 0.45), (2.47, 0.98), (2.47, 1.10), (2.40, 1.10)], -0.07, 0.07), box((0.02, 0.16, 0.26), (2.474, 1.03, 0), color=WORN),
        # the ear of the tilting cylinder
        box((0.030, 0.17, 0.13), (2.405, 0.585, -1.15)), box((0.030, 0.17, 0.13), (2.535, 0.585, -1.15)), box((0.16, 0.08, 0.13), (2.45, 0.49, -1.15)), tube("x", 0.026, 0.18, (2.47, 0.62, -1.15), color=[0.24, 0.24, 0.25]))
    m.part("bulldozer", "push-frame", "The arms and the beam that push the blade, about the line through the trunnions on the track frames.", push, dark, arm_at, 0.014, 0.0009)
    m.joint("push-frame", (0, 0, 1), lift, "cylinders", 0.16)
    tilt: tuple[float, float] = (math.radians(-6), math.radians(6))
    radius: float = 1.20
    mid: tuple[float, float] = (3.86, 0.72)
    wide: float = 1.63
    sheet: Shape = both(cut(tube("z", radius + 0.030, 2 * wide, (mid[0], mid[1], 0)), tube("z", radius, 4, (mid[0], mid[1], 0))), plane(1, 0, 0, 3.0), plane(0, -1, 0, -0.10), plane(0, 1, 0, 1.36), box((9, 9, 2 * wide)))
    ends: Shape = mirror(both(cut(tube("z", radius + 0.10, 0.030, (mid[0], mid[1], wide - 0.015)), tube("z", radius - 0.05, 4, (mid[0], mid[1], 0))), plane(1, 0, 0, 3.0), plane(0, -1, 0, -0.10), plane(0, 1, 0, 1.36)))
    back: Shape = union(
        box((0.10, 0.20, 2 * wide - 0.04), (2.600, 0.42, 0), round_=0.01), box((0.10, 0.16, 2 * wide - 0.04), (2.625, 1.12, 0), round_=0.01),
        box((0.10, 0.10, 2 * wide - 0.04), (2.76, 1.33, 0), round_=0.01),
        *[cut(box((0.40, 1.16, 0.024), (2.77, 0.76, z)), tube("z", radius + 0.012, 4, (mid[0], mid[1], 0))) for z in (-1.35, -0.90, -0.45, 0.45, 0.90, 1.35)],
        # the pads for ball and mast, the ear for the tilting cylinder
        box((0.09, 0.26, 0.30), (2.545, 0.46, 0), round_=0.01), box((0.10, 0.30, 0.34), (2.542, 1.03, 0)),
        box((0.030, 0.14, 0.13), (2.405, 1.12, -0.22)), box((0.030, 0.14, 0.13), (2.535, 1.12, -0.22)), box((0.16, 0.06, 0.13), (2.47, 1.215, -0.22)), box((0.14, 0.05, 0.13), (2.56, 1.215, -0.22)), tube("x", 0.026, 0.18, (2.47, 1.12, -0.22), color=[0.24, 0.24, 0.25]))
    guard: Shape = box((0.03, 0.16, 1.90), (2.895, 1.43, 0), rot=(0, 0, -0.42), round_=0.006)
    m.part("push-frame", "blade", "The blade about the ball on the push frame.", union(sheet, ends, back, guard), yellow, ball, 0.014, 0.0009)
    m.part("blade", "blade-edge", "The cutting edge and its corners, bolted on.", union(
        beam((2.900, 0.0, 0), (2.795, 0.225, 0), 0.028, 2 * wide - 0.50), mirror(beam((2.912, -0.004, wide - 0.115), (2.795, 0.235, wide - 0.115), 0.034, 0.26)),
        color=WORN), "metal.rmat", ball, 0.010, 0.0008)
    m.joint("blade", (1, 0, 0), tilt, "cylinders", 0.12)
    for word, s in SIDES:
        a: Point3 = (1.66, 1.80, s * 0.63)
        b: Point3 = (2.30, 0.62, s * 0.63)
        m.cylinder(f"lift-cylinder-{word}", "hull", a, "push-frame", b, reach(a, b, arm_at, "z", lift), 0.058, 0.036, 0.52, "push-frame", behind=0.78)
    a = (2.47, 0.62, -1.15)
    b = (2.47, 1.12, -0.22)
    m.cylinder("tilt-cylinder", "push-frame", a, "blade", b, reach(a, b, ball, "x", tilt), 0.060, 0.036, 0.82, "blade", pin=(1.0, 0.0, 0.0))

    # the ripper
    rip_at: Point3 = (-2.0, 0.72, 0.0)
    rip: tuple[float, float] = (math.radians(-24), math.radians(22))
    ripper: Shape = union(
        mirror(prism([(-2.62, 0.62), (-2.0, 0.645), (-1.93, 0.72), (-2.0, 0.795), (-2.62, 0.84)], 0.262, 0.338), lug((-2.62, 0.90, 0.30), (-2.60, 0.76, 0.30), 0.055, 0.056, 0.026)),
        box((0.22, 0.24, 2.00), (-2.62, 0.72, 0), round_=0.02),
        *[union(prism([(-2.79, 0.34), (-2.67, 0.34), (-2.67, 1.00), (-2.79, 1.00)], z - 0.035, z + 0.035), prism([(-2.79, 0.36), (-2.74, 0.16), (-2.62, 0.075), (-2.60, 0.10), (-2.67, 0.36)], z - 0.035, z + 0.035),
                box((0.20, 0.30, 0.13), (-2.70, 0.72, z), round_=0.01),
                prism([(-2.70, 0.105), (-2.50, 0.050), (-2.49, 0.062), (-2.62, 0.165), (-2.70, 0.185)], z - 0.045, z + 0.045) | {"color": WORN}) for z in (-0.80, 0.0, 0.80)])
    m.part("hull", "ripper", "The ripper about the line through its pins at the back of the hull.", ripper, dark, rip_at, 0.013, 0.0009)
    m.joint("ripper", (0, 0, 1), rip, "cylinders", 0.35)
    for word, s in SIDES:
        a = (-1.90, 1.66, s * 0.30)
        b = (-2.62, 0.90, s * 0.30)
        m.cylinder(f"ripper-cylinder-{word}", "hull", a, "ripper", b, reach(a, b, rip_at, "z", rip), 0.050, 0.032, 0.70, "ripper")

    m.tools.append({"node": "blade", "kind": "blade", "edge-from": [2.905, 0.0, -wide], "edge-to": [2.905, 0.0, wide], "top": [2.95, 1.49, 0.0], "face-center": [mid[0], mid[1], 0.0], "face-radius": radius, "volume": 4.6})
    m.tools.append({"node": "ripper", "kind": "ripper", "points": 3, "edge-from": [-2.49, 0.055, -0.80], "edge-to": [-2.49, 0.055, 0.80]})
    m.body("push-frame", 900, [((2.4, 0.22, 0.12), (1.10, 0.46, 1.345), 0), ((2.4, 0.22, 0.12), (1.10, 0.46, -1.345), 0), ((0.17, 0.22, 2.6), (2.30, 0.42, 0), 0)])
    m.body("blade", 1600, [((0.25, 1.30, 2 * wide), (2.74, 0.78, 0), 0)])
    m.add("blade", Node("blade-tool", (2.905, 0.0, 0.0), note="the middle of the cutting edge, x to where it cuts",
                        components=[{"type": "ground-tool3d", "props": {"width": 2 * wide, "height": 1.40, "arms": 1}}]))
    m.hinges({"push-frame": "hull", "blade": "push-frame"}, 0.0)
    m.root.components += [{"type": "hydraulics3d", "props": {"flow": 280, "pressure": 210, "power": 75, "tank": 120}},
                          {"type": "track-drive3d", "props": {"length": 2.45, "width": 0.56, "gauge": 1.88, "along": 0.02, "rise": 0.12, "rollers": 7, "sag": 0.008, "power": 115000, "most-speed": 2.9}}]
    m.levers = [
        "  - {node: lever-left, ahead: [.left, .right], side: [.left, -.right]}",
        "  - {node: lever-right, ahead: [lift-cylinder-left-barrel.lever], side: [tilt-cylinder-barrel.lever]}",
    ]
    m.finish(MACHINE_FRAME, [((3.4, 0.55, 2.4), (0.0, 0.675, 0), 0), ((1.5, 1.0, 1.0), (0.90, 1.40, 0), 0), ((1.95, 1.85, 1.6), (-0.85, 2.10, 0), 0)], 15500)
    return m


def excavator(out: Writer) -> Machine:
    """21 t: undercarriage, upper body on a slewing ring, boom, stick, bucket."""
    m: Machine = Machine(out, 6, "excavator", "A crawler excavator of about 21 t: tracks, an upper body that swings all the way round, boom, stick and bucket.", 21000, (-0.35, 1.15, 0.0))
    yellow: str = "paint-machine.rmat"
    dark: str = "paint-dark.rmat"

    # the chains
    track: Track = Track([Circle("sprocket", -1.80, 0.472, 0.337), Circle("carrier-1", -0.75, 0.735, 0.105), Circle("carrier-2", 0.65, 0.735, 0.105), Circle("idler", 1.72, 0.440, 0.310)]
                         + [Circle(f"roller-{i + 1}", 1.26 - 0.36 * i, 0.250, 0.145) for i in range(8)], 0.190, 0.105, 0.60, 1.19)
    ix: float = track.circles[3].x
    under: Shape = union(
        tube("y", 0.64, 0.20, (0, 0.86, 0)), tube("y", 0.56, 0.12, (0, 0.98, 0), color=[0.16, 0.155, 0.15]), box((1.10, 0.26, 1.30), (0, 0.80, 0), round_=0.03),
        mirror(mirror(beam((0.30, 0.80, 0.35), (1.02, 0.56, 1.12), 0.26, 0.34, 0.02), axis="x")),
        mirror(box((2.95, 0.22, 0.24), (0.0, 0.53, 1.19), round_=0.02), box((2.86, 0.05, 0.36), (-0.05, 0.415, 1.19)),
               *[box((0.10, 0.11, 0.02), (c.x, 0.35, 1.19 + 0.150 * k), color=[0.09, 0.09, 0.092]) for c in track.circles if c.node.startswith("roller") for k in (1, -1)],
               *[box((0.09, 0.16, 0.06), (c.x, 0.70, 1.02)) for c in track.circles if c.node.startswith("carrier")],
               *[tube("z", 0.028, 0.16, (c.x, c.y, 1.07)) for c in track.circles if c.node.startswith("carrier")],
               *[beam((1.40, 0.47, 1.19 + 0.125 * k), (ix + 0.06, 0.44, 1.19 + 0.125 * k), 0.12, 0.03) for k in (1, -1)],
               tube("z", 0.215, 0.13, (-1.80, 0.472, 1.055), round_=0.02), beam((-1.42, 0.54, 1.19), (-1.62, 0.50, 1.04), 0.22, 0.10),
               # a step on the side of the frame
               box((0.42, 0.03, 0.10), (0.30, 0.50, 1.345)), box((0.03, 0.10, 0.06), (0.13, 0.50, 1.33)), box((0.03, 0.10, 0.06), (0.47, 0.50, 1.33))),
        color=STEEL)
    m.part("excavator", "undercarriage", "The frame between and above the chains, with the ring on which the machine swings.", under, dark, cell=0.016, simplify=0.0010)
    running_gear(m, track, 3, 11, 0.185, "undercarriage")

    # the upper body
    upper_at: Point3 = (0.0, 1.04, 0.0)
    boom_pin: Point3 = (0.15, 1.78, 0.0)
    boom_foot: list[Point3] = [(0.70, 1.25, 0.36), (0.70, 1.25, -0.36)]
    cab: Cab = Cab([(-0.76, 1.34), (1.02, 1.34), (1.10, 1.80), (0.86, 2.84), (0.78, 2.95), (-0.76, 2.95)], -1.42, -0.52, 0.045)
    front: Shape = plane(-1, 0, 0, -0.70)
    left: Shape = plane(0, 0, 1, -1.2)
    right: Shape = plane(0, 0, -1, 0.7)
    cab.door = both(outline([(-0.02, 1.44), (0.86, 1.44), (0.93, 1.80), (0.74, 2.66), (0.66, 2.74), (-0.02, 2.74)], 0.05), left)
    cab.panes = [
        ("windscreen", both(outline([(-1.35, 1.98), (-0.59, 1.98), (-0.59, 2.74), (-1.35, 2.74)], 0.05, "zy"), front)),
        ("window-front-low", both(outline([(-1.35, 1.44), (-0.59, 1.44), (-0.59, 1.93), (-1.35, 1.93)], 0.04, "zy"), front)),
        ("window-door", both(outline([(0.07, 1.98), (0.82, 1.98), (0.67, 2.62), (0.62, 2.66), (0.07, 2.66)], 0.04), left)),
        ("window-door-low", both(outline([(0.07, 1.53), (0.80, 1.53), (0.845, 1.80), (0.825, 1.90), (0.07, 1.90)], 0.04), left)),
        ("window-side", both(outline([(-0.67, 1.98), (-0.10, 1.98), (-0.10, 2.68), (-0.67, 2.68)], 0.05), left)),
        ("window-right", both(outline([(-0.67, 1.55), (0.90, 1.55), (0.95, 1.80), (0.76, 2.64), (0.70, 2.70), (-0.67, 2.70)], 0.05), right)),
        ("window-rear", both(outline([(-1.32, 2.24), (-0.62, 2.24), (-0.62, 2.76), (-1.32, 2.76)], 0.05, "zy"), plane(1, 0, 0, -0.60)))]
    deck: Shape = union(
        cut(box((3.10, 0.20, 2.72), (-0.45, 1.20, 0), round_=0.02), box((0.60, 0.5, 0.94), (1.02, 1.30, 0))),
        # the engine under its cover, with doors at the sides
        cut(both(box((1.26, 0.92, 2.72), (-1.43, 1.76, 0), round_=0.05), plane(0.0, 1.0, 0.12, 2.20 + 0.10), smooth=0.03),
            mirror(box((1.02, 0.70, 0.01), (-1.42, 1.76, 1.36)), axis="z")),
        mirror(box((0.98, 0.66, 0.02), (-1.42, 1.76, 1.355), round_=0.006)),
        # tanks on the right side, a step before them
        box((1.32, 0.78, 0.80), (-0.12, 1.68, 0.95), round_=0.05), box((0.55, 0.36, 0.80), (0.82, 1.47, 0.95), round_=0.04),
        # behind the cab
        box((0.08, 0.80, 0.86), (-0.82, 1.70, -0.92), round_=0.02),
        # what carries the boom
        mirror(prism([(-0.62, 1.22), (1.00, 1.22), (0.86, 1.36), (0.33, 1.92), (0.02, 1.94), (-0.08, 1.88)], 0.245, 0.285), tube("z", 0.135, 0.055, (0.15, 1.78, 0.268)),
               tube("z", 0.095, 0.025, (0.70, 1.25, 0.292)), tube("z", 0.10, 0.03, (0.70, 1.25, 0.437)), box((0.24, 0.20, 0.03), (0.72, 1.18, 0.437))),
        box((0.05, 0.40, 0.50), (-0.30, 1.45, 0)))
    m.part("excavator", "upper", "The upper body about the middle of the ring below it: deck, engine cover, tanks and the bearings of the boom.", deck, yellow, upper_at, 0.016, 0.0009)
    dark_upper: Shape = union(
        # louvres of the cover, the grille of the cooler
        *[box((0.70, 0.016, 0.02), (-1.42, 1.62 + 0.045 * i, 1.368)) for i in range(8)], *[box((0.70, 0.016, 0.02), (-1.42, 1.62 + 0.045 * i, -1.368)) for i in range(8)],
        *[box((0.012, 0.06, 0.02), (-1.42 + 0.50 * k, 1.76, s * 1.368)) for k in (1, -1) for s in (1, -1)],
        # tread plates and handles where people climb up
        box((0.46, 0.012, 0.66), (0.82, 1.656, 0.95)), box((1.10, 0.012, 0.64), (-0.12, 2.076, 0.95)),
        hand_rail([(1.02, 1.62, 1.28), (1.02, 2.10, 1.28), (0.45, 2.52, 1.28), (-0.62, 2.52, 1.28), (-0.62, 2.05, 1.28)]), capsule((-0.10, 2.06, 1.28), (-0.10, 2.52, 1.28), 0.016),
        hand_rail([(0.62, 1.64, 0.60), (0.62, 2.20, 0.60), (0.42, 2.20, 0.60), (0.42, 2.06, 0.60)]),
        tube("y", 0.055, 0.05, (-0.45, 2.09, 1.15), round_=0.01), tube("y", 0.05, 0.05, (-0.45, 2.09, 0.78), round_=0.01),
        # the swing drive and hoses between the bearings
        tube("y", 0.13, 0.34, (-0.52, 1.46, 0.02), round_=0.02), tube("y", 0.10, 0.20, (-0.52, 1.72, 0.02), round_=0.02), box((0.30, 0.20, 0.34), (-0.02, 1.40, 0), round_=0.03),
        *[hose([(-0.04, 1.48, z), (-0.16, 1.72, z), (-0.02, 1.99, z)]) for z in (-0.12, -0.04, 0.04, 0.12)],
        # the air filter's hood
        tube("y", 0.085, 0.16, (-1.15, 2.27, -0.92), round_=0.02), tube("y", 0.115, 0.05, (-1.15, 2.36, -0.92), round_=0.02), color=[0.035, 0.035, 0.037])
    m.part("upper", "upper-trim", "Louvres, tread plates, rails, hoses, the swing drive.", dark_upper, "trim.rmat", upper_at, 0.010, 0.0011)
    weight: Shape = both(cut(tube("y", 2.75, 1.02, (0, 1.63, 0), round_=0.05), plane(-1, 0, 0, 2.075)), plane(0, 0, 1, 1.36), plane(0, 0, -1, 1.36), smooth=0.05)
    m.part("upper", "counterweight", "The counterweight.", cut(weight, box((0.10, 0.14, 0.60), (-2.76, 1.40, 0), round_=0.02), smooth=0.01), dark, upper_at, 0.016, 0.0008)
    pipe: Shape = cut(union(tube("y", 0.052, 0.62, (-1.30, 2.45, 0.70)), beam((-1.30, 2.72, 0.70), (-1.44, 2.86, 0.70), 0.10, 0.10, 0.048), tube("y", 0.085, 0.02, (-1.30, 2.27, 0.70)), color=[0.10, 0.095, 0.09]),
                      beam((-1.33, 2.75, 0.70), (-1.56, 2.98, 0.70), 0.08, 0.08, 0.038))
    m.part("upper", "exhaust-pipe", "The exhaust.", pipe, "metal.rmat", upper_at, 0.008, 0.0007).add(Node("exhaust", (-1.47, 2.89, 0.70), (0, 0, 2.36), note="the open end; gas leaves along +X of this node"))
    make_cab(m, "upper", cab, 1.40, (-0.08, 1.93, -0.97), (-0.02, 2.0, -1.40))
    m.part("cab", "cab-trim", "Rails, the mirror's arm, the wiper and the sun visor.", union(
        hand_rail([(1.02, 1.52, -1.47), (1.09, 1.82, -1.47), (0.93, 2.50, -1.47)]), capsule((1.02, 1.56, -1.47), (1.00, 1.56, -1.40), 0.013), capsule((0.94, 2.46, -1.47), (0.92, 2.46, -1.40), 0.013),
        beam((0.93, 2.80, -0.97), (1.10, 2.78, -0.97), 0.018, 0.80, 0.006), capsule((0.90, 2.74, -1.36), (1.02, 2.62, -1.60), 0.011), box((0.035, 0.26, 0.17), (1.02, 2.49, -1.62), round_=0.012),
        beam((1.085, 1.99, -0.66), (0.965, 2.52, -0.95), 0.012, 0.018), tube("y", 0.05, 0.07, (-0.62, 2.985, -1.25), round_=0.01), color=[0.03, 0.03, 0.032]), "trim.rmat", cell=0.007, simplify=0.0008)
    m.part("cab", "beacon", "The amber beacon on the roof.", tube("y", 0.048, 0.10, (0, 0.06, 0), round_=0.018), "lamp-amber.rmat", (-0.62, 3.01, -1.25), 0.006, 0.0005, sharp=False, rot=(0.0, 0.0, 0.0), components=lamp(1.0, 0.45, 0.04))
    work_lamp(m, "cab", "lamp-cab-left", (0.86, 3.03, -1.28), 0.0)
    work_lamp(m, "cab", "lamp-cab-right", (0.86, 3.03, -0.66), 0.0)
    work_lamp(m, "upper", "lamp-deck", (1.10, 1.73, 1.10), 0.0)
    m.joint("upper", (0, 1, 0), None, "motor", 1.2)

    # the boom: written along the line between its pins, then turned to where it stands
    up: float = math.radians(30.0)
    far: float = 5.70

    def on_boom(x: float, y: float, z: float = 0.0) -> Point3:
        return turned((boom_pin[0] + x, boom_pin[1] + y, z), boom_pin, "z", up)

    stick_pin: Point3 = on_boom(far, 0.0)
    boom_eye: Point3 = on_boom(2.60, 0.42)
    stick_base: Point3 = on_boom(2.60, 0.98)
    plate: float = 0.205
    body: Shape = union(
        prism([(-0.13, -0.10), (0.05, -0.15), (1.45, 0.02), (1.60, 0.62), (1.35, 0.60), (-0.10, 0.12)], -plate, plate),
        prism([(1.30, 0.0), (2.55, 0.12), (2.65, 0.80), (2.10, 0.80), (1.30, 0.585)], -plate, plate),
        prism([(2.45, 0.115), (3.30, 0.16), (3.42, 0.76), (2.45, 0.80)], -plate, plate),
        prism([(3.20, 0.155), (4.60, 0.02), (5.72, -0.12), (5.82, 0.02), (5.70, 0.13), (4.60, 0.44), (3.20, 0.775)], -plate, plate),
        tube("z", 0.165, 0.46), tube("z", 0.135, 0.46, (far, 0, 0)), mirror(tube("z", 0.13, 0.04, (2.60, 0.42, plate + 0.02))), tube("z", 0.045, 0.88, (2.60, 0.42, 0)),
        lug((2.60, 0.98, 0.0), (2.62, 0.72, 0.0), 0.085, 0.090, 0.040))
    # the fork that holds the stick
    body = cut(body, prism([(4.98, -0.6), (6.2, -0.6), (6.2, 0.8), (5.10, 0.8)], -0.166, 0.166))
    welds: Shape = union(tube("z", 0.055, 0.50), tube("z", 0.055, 0.50, (far, 0, 0)), color=[0.24, 0.24, 0.25])
    m.part("upper", "boom", "The boom about the pin at its foot.", union(union(body, welds, rot=(0, 0, up)), loc=boom_pin), yellow, boom_pin, 0.016, 0.0009)
    m.joint("boom", (0, 0, 1), (math.radians(-66), math.radians(32)), "cylinders", 0.45)
    pipes: Shape = union(
        *[hose([(0.16, 0.24, z), (0.55, 0.40, z), (1.45, 0.655, z), (2.12, 0.845, z), (2.42, 0.845, z)], 0.015) for z in (-0.17, -0.12, 0.12, 0.17)],
        *[hose([(2.42, 0.845, s * z), (2.70, 0.835, s * z), (3.38, 0.80, s * z), (4.55, 0.475, s * z), (4.95, 0.345, s * z)], 0.013) for z in (0.150, 0.185) for s in (1, -1)],
        *[box((0.05, 0.05, 0.42), (x, y, 0), rot=(0, 0, a)) for x, y, a in ((0.90, 0.50, 0.28), (1.60, 0.695, 0.27), (3.60, 0.735, -0.27), (4.40, 0.515, -0.27))], color=HOSE)
    m.part("boom", "boom-trim", "Pipes and hoses along the boom.", union(union(pipes, rot=(0, 0, up)), loc=boom_pin), "trim.rmat", boom_pin, 0.008, 0.0016, sharp=False)
    work_lamp(m, "boom", "lamp-boom", on_boom(2.95, 0.30, -0.29), 0.0)
    m.part("boom", "lamp-boom-bracket", "What holds the lamp of the boom.", box((0.05, 0.05, 0.10), on_boom(2.93, 0.24, -0.24)), "trim.rmat", boom_pin, 0.008, 0.0006)

    # the stick: along the line between its pins
    down: float = math.radians(-80.0)
    span: float = 2.92

    def on_stick(x: float, y: float, z: float = 0.0) -> Point3:
        return turned((stick_pin[0] + x, stick_pin[1] + y, z), stick_pin, "z", down)

    bucket_pin: Point3 = on_stick(span, 0.0)
    stick_eye: Point3 = on_stick(-0.85, 0.05)
    bucket_base: Point3 = on_stick(0.55, 0.42)
    rocker_pin: Point3 = on_stick(2.42, 0.03)
    half: float = 0.145
    arm: Shape = union(
        prism([(-0.92, -0.02), (-0.86, -0.06), (0.0, -0.17), (0.35, -0.14), (0.35, 0.27), (0.10, 0.28), (-0.80, 0.13), (-0.92, 0.09)], -half, half),
        prism([(0.25, -0.150), (1.90, -0.105), (2.95, -0.095), (3.01, 0.0), (2.95, 0.085), (1.90, 0.150), (0.25, 0.275)], -half, half),
        tube("z", 0.155, 0.32), tube("z", 0.105, 0.34, (span, 0, 0)), tube("z", 0.085, 0.31, (2.42, 0.03, 0)),
        lug((0.55, 0.42, 0.0), (0.58, 0.18, 0.0), 0.075, 0.080, 0.035))
    arm = cut(arm, box((0.62, 0.40, 0.176), (-0.89, 0.03, 0)))
    m.part("boom", "stick", "The stick about the pin at the end of the boom.", union(union(arm, tube("z", 0.040, 0.32, (-0.85, 0.05, 0), color=[0.24, 0.24, 0.25]), rot=(0, 0, down)), loc=stick_pin), yellow, stick_pin, 0.014, 0.0008)
    m.joint("stick", (0, 0, 1), (math.radians(-40), math.radians(72)), "cylinders", 0.70)
    m.part("stick", "stick-trim", "Hoses along the stick.", union(union(
        *[hose([(-0.35, 0.24, s * 0.115), (0.10, 0.31, s * 0.115), (0.40, 0.31, s * 0.115), (0.62, 0.32, s * 0.115)], 0.013) for s in (1, -1)],
        *[box((0.04, 0.04, 0.28), (x, y, 0)) for x, y in ((0.20, 0.285),)], color=HOSE, rot=(0, 0, down)), loc=stick_pin), "trim.rmat", stick_pin, 0.008, 0.0010)

    # the bucket hangs from the stick and is turned by a rocker and a link
    ra: float = 0.60
    rb: float = 0.65
    ear: float = 0.40
    aim_ear: float = math.radians(90.0)
    bucket_eye: Point3 = on_stick(span + ear * math.cos(aim_ear), ear * math.sin(aim_ear))
    meets: Point3 = meeting(rocker_pin, ra, bucket_eye, rb)
    way: float = math.atan2(meets[1] - rocker_pin[1], meets[0] - rocker_pin[0])
    m.part("stick", "bucket-rocker", "The rocker about its pin on the stick, one arm on each side.", union(union(
        mirror(prism([(-0.075, -0.03), (0.0, -0.075), (ra, -0.065), (ra + 0.065, 0.0), (ra, 0.065), (0.0, 0.075), (-0.075, 0.03)], 0.170, 0.205)), tube("z", 0.042, 0.46, color=[0.24, 0.24, 0.25]),
        tube("z", 0.042, 0.46, (ra, 0, 0), color=[0.24, 0.24, 0.25]), rot=(0, 0, way)), loc=rocker_pin), dark, rocker_pin, 0.010, 0.0007)
    way = math.atan2(meets[1] - bucket_eye[1], meets[0] - bucket_eye[0])
    link: Shape = union(cut(prism([(-0.085, -0.05), (0.0, -0.085), (rb, -0.080), (rb + 0.08, 0.0), (rb, 0.080), (0.0, 0.085), (-0.085, 0.05)], -0.155, 0.155), box((0.36, 0.4, 0.176), (rb + 0.03, 0, 0)), box((0.17, 0.4, 0.176), (rb * 0.42, 0, 0))),
                        tube("z", 0.040, 0.40, color=[0.24, 0.24, 0.25]), rot=(0, 0, way))
    # tilting of the frame of the bucket: +X from its pin toward the teeth
    lean: float = down + math.radians(-25.0)
    tooth: float = 1.46
    wide: float = 0.60

    def on_bucket(x: float, y: float, z: float = 0.0) -> Point3:
        return turned((bucket_pin[0] + x, bucket_pin[1] + y, z), bucket_pin, "z", lean)

    ex, ey = ear * math.cos(aim_ear + math.radians(25)), ear * math.sin(aim_ear + math.radians(25))
    scoop: Shape = bucket_shell(tooth, wide)
    ears: Shape = mirror(prism([(-0.10, -0.04), (0.02, -0.11), (0.42, -0.02), (0.60, 0.12), (0.36, 0.52), (ex + 0.03, ey + 0.09), (ex - 0.08, ey + 0.05)], 0.185, 0.222))
    steel: Shape = union(scoop, ears, tube("z", 0.045, 0.52, color=[0.24, 0.24, 0.25]), tube("z", 0.042, 0.50, (ex, ey, 0), color=[0.24, 0.24, 0.25]), rot=(0, 0, lean))
    m.part("stick", "bucket", "The bucket about its pin on the stick.", union(steel, loc=bucket_pin), dark, bucket_pin, 0.013, 0.0009)
    m.joint("bucket", (0, 0, 1), (math.radians(-75), math.radians(50)), "links", 1.1)
    m.part("bucket", "bucket-link", "The link between the bucket and the rocker, about its pin on the bucket.", union(link, loc=bucket_eye), dark, bucket_eye, 0.010, 0.0007)
    m.links.append({"name": "bucket", "rocker": "bucket-rocker", "rocker-on": "stick", "rocker-at": list(rocker_pin), "link": "bucket-link", "link-on": "bucket", "link-at": list(bucket_eye), "meets": list(meets), "moves": "bucket"})

    # the cylinders
    for word, foot in zip(("right", "left"), boom_foot):
        end: Point3 = (boom_eye[0], boom_eye[1], foot[2])
        m.cylinder(f"boom-cylinder-{word}", "upper", foot, "boom", end, reach(foot, end, boom_pin, "z", (math.radians(-66), math.radians(32))), 0.072, 0.046, 1.72, "boom")
    m.cylinder("stick-cylinder", "boom", stick_base, "stick", stick_eye, reach(stick_base, stick_eye, stick_pin, "z", (math.radians(-40), math.radians(72))), 0.082, 0.050, 2.34, "stick")
    lengths: list[float] = []
    rocks: list[float] = []
    for i in range(101):
        turn: float = math.radians(-75 + 125 * i / 100)
        met: Point3 = meeting(rocker_pin, ra, turned(bucket_eye, bucket_pin, "z", turn), rb)
        lengths.append(along(bucket_base, met)[1])
        rocks.append(math.remainder(math.atan2(met[1] - rocker_pin[1], met[0] - rocker_pin[0]) - math.atan2(meets[1] - rocker_pin[1], meets[0] - rocker_pin[0]), 2 * math.pi))
    m.cylinder("bucket-cylinder", "stick", bucket_base, "bucket-rocker", meets, (min(lengths), max(lengths)), 0.068, 0.043, 1.30, "bucket")

    edge: float = wide - 0.01
    m.tools.append({"node": "bucket", "kind": "bucket", "edge-from": list(on_bucket(tooth, 0.0, -edge)), "edge-to": list(on_bucket(tooth, 0.0, edge)),
                    "volume": 0.80, "heaped": 1.05, "mouth-from": list(on_bucket(0.24, 0.0)), "mouth-to": list(on_bucket(tooth, 0.0))})
    m.body("upper", 8900, [((3.2, 1.0, 2.7), (-1.0, 1.65, 0), 0), ((1.8, 1.6, 0.9), (0.14, 2.15, -0.97), 0)])
    m.body("boom", 1700, [((2.7, 0.5, 0.41), on_boom(1.25, 0.24), up + 0.21), ((3.3, 0.5, 0.41), on_boom(4.05, 0.24), up - 0.17)])
    m.body("stick", 950, [((3.7, 0.36, 0.29), on_stick(1.0, 0.03), down)])
    # with the link and the rod of the cylinder, which are no bodies of their own
    m.body("bucket-rocker", 200, [((ra, 0.14, 0.40), ((rocker_pin[0] + meets[0]) / 2, (rocker_pin[1] + meets[1]) / 2, 0), math.atan2(meets[1] - rocker_pin[1], meets[0] - rocker_pin[0]))])
    m.body("bucket", 820, [((1.0, 0.70, 2 * wide), on_bucket(0.70, 0.40), lean)])
    # it cuts to where its mouth looks; the height of its face goes back to its pin
    m.add("bucket", Node("bucket-tool", on_bucket(tooth, 0.0), aim(minus(on_bucket(0, 0), on_bucket(0, 1)), (0.0, 0.0, -1.0)), note="the middle of the teeth, x to where they cut",
                         components=[{"type": "ground-tool3d", "props": {"width": 2 * edge, "height": 1.05, "capacity": 1700}}]))
    # the pins of the four bars: the link between them has no weight
    m.add("bucket-rocker", Node("bucket-rocker-pin", meets, note="where rocker, link and cylinder meet"))
    m.add("bucket", Node("bucket-eye", bucket_eye, note="the pin of the link on the bucket"))
    m.hinges({"upper": "undercarriage", "boom": "upper", "stick": "boom", "bucket": "stick", "bucket-rocker": "stick"}, 90000.0,
             # past these it would meet the link on its other side
             {"bucket-rocker": (min(rocks) - 0.02, max(rocks) + 0.02)})
    m.nodes["bucket-rocker"].components.append({"type": "joint3d", "props": {
        "kind": "distance", "target-name": "bucket-eye", "collide": False, "anchor-x": meets[0] - rocker_pin[0], "anchor-y": meets[1] - rocker_pin[1],
        "limits-enabled": True, "limit-min": rb, "limit-max": rb}})
    m.root.components += [{"type": "hydraulics3d", "props": {"flow": 430, "pressure": 340, "power": 105, "tank": 240}},
                          {"type": "track-drive3d", "props": {"length": 2.95, "width": 0.60, "gauge": 2.38, "along": 0.0, "rise": 0.15, "rollers": 8, "sag": 0.004, "power": 90000, "most-speed": 1.5}}]
    m.levers = [
        "  - {node: lever-left, ahead: [-stick-cylinder-barrel.lever], side: [-upper.motor-velocity]}",
        "  - {node: lever-right, ahead: [-boom-cylinder-right-barrel.lever], side: [-bucket-cylinder-barrel.lever]}",
    ]
    m.finish(MACHINE_FRAME, [((3.6, 0.40, 2.9), (0.0, 0.60, 0), 0)], 8500)
    return m


def hand_rail(points: list[Point3]) -> Shape:
    return union(*[capsule(a, b, 0.016) for a, b in zip(points, points[1:])], color=[0.03, 0.03, 0.032])


def meeting(a: Point3, ra: float, b: Point3, rb: float) -> Point3:
    """Where a rocker of the length @ra about @a and a link of @rb about @b meet: left of the way from @a to @b."""
    dx, dy = b[0] - a[0], b[1] - a[1]
    far: float = math.hypot(dx, dy)
    x: float = (far * far + ra * ra - rb * rb) / (2 * far)
    y: float = math.sqrt(ra * ra - x * x)
    return (a[0] + dx / far * x - dy / far * y, a[1] + dy / far * x + dx / far * y, 0.0)


def bucket_shell(tooth: float, wide: float) -> Shape:
    """A bucket with its mouth along +X below it and its back toward +Y; the teeth end at @tooth."""
    side: list[Point] = [(0.17, 0.0), (tooth - 0.10, 0.0), (1.10, 0.55), (0.80, 0.80), (0.45, 0.82), (0.22, 0.62)]
    form: Shape = outline(side, 0.10)
    hollow: Shape = outline(side, 0.10)
    # without the plane of the mouth it is open there
    hollow["children"].pop(0)
    slab: Any = lambda half: both(plane(0, 0, 1, half), plane(0, 0, -1, half))
    body: Shape = cut(both(form, around(side, -wide, wide)), both(grow(-0.028, hollow), slab(wide - 0.028)))
    strips: list[Shape] = [cut(both(grow(0.014, form), box((3.0, 3.0, 0.06), (0, 0, z)), plane(-1, 0, 0, -0.45), plane(0, -1, 0, -0.03)), grow(-0.01, form), color=WORN) for z in (-0.42, -0.14, 0.14, 0.42)]
    teeth: list[Shape] = []
    for i in range(5):
        z: float = (wide - 0.055) * (i - 2) / 2
        teeth.append(prism([(tooth - 0.27, -0.032), (tooth - 0.10, -0.032), (tooth, -0.008), (tooth, 0.010), (tooth - 0.10, 0.062), (tooth - 0.27, 0.062)], z - 0.042, z + 0.042) | {"color": WORN})
    lip: Shape = box((0.22, 0.034, 2 * wide), (tooth - 0.21, 0.015, 0), color=WORN)
    cheeks: Shape = mirror(prism([(tooth - 0.62, -0.012), (tooth - 0.14, -0.012), (tooth - 0.30, 0.20), (tooth - 0.62, 0.10)], wide - 0.034, wide + 0.012) | {"color": WORN})
    return union(body, *strips, lip, *teeth, cheeks)


class OffRoader(Car):
    """A tall car on a frame with solid axles: round lamps, steel bumpers, a winch, a snorkel, the spare wheel on its rear door."""

    FLARE: list[float] = [0.028, 0.028, 0.030]

    def lamp_front(self, s: int) -> Shape:
        size, at, _, _ = self.headlamp
        return tube("x", size[1] / 2, size[0], (at[0], at[1], s * at[2]))

    def daylight(self, s: int, size: Any) -> list[Shape]:
        r: float = size[1] / 2 - 0.012
        return [both(cut(tube("x", r, 0.8), tube("x", r - 0.012, 0.9)), plane(0, -1, 0, 0.022))]

    def blinker(self, s: int, size: Any) -> list[Shape]:
        # the lower part of the ring, away from the bright middle
        return [both(cut(tube("x", size[1] / 2 - 0.010, 0.8), tube("x", self.projector + 0.018, 0.9)), plane(0, 1, 0, -0.030))]

    def flare_ring(self) -> Shape:
        """The rubber lips of the arches."""
        return union(*[mirror(both(tube("z", r + 0.050, 0.9, (x, y, 0.95)), plane(0, -1, 0, -self.floor))) for x, y, r, _ in self.arches])

    def body(self) -> Shape:
        return cut(super().body(), grow(-0.014, self.flare_ring()), smooth=EDGE)

    def body_black(self) -> Shape:
        lips: Shape = cut(both(self.skin(0.050, -0.010), self.flare_ring(), smooth=0.012), *self.arch_holes(-0.004), *[grow(0.004, self.door(s)) for s in (1, -1)], smooth=0.008)
        grille: Shape = union(*[box((0.012, 0.215, 0.80), (2.055, 0.995, 0))])
        # the belly is open: axles come up there
        return union(cut(super().body_black(), box((4.6, 0.30, 1.36), (0, self.floor - 0.08, 0))), lips, both(grille, grow(-0.03, self.solid())), color=self.FLARE)

    def bumper_paint(self, front: bool) -> Shape:
        """Steel bumpers. The front one carries the winch, the rear one shackles."""
        steel: list[float] = [0.045, 0.045, 0.048]
        if front:
            bar: Shape = union(
                box((0.13, 0.20, 1.10), (2.24, 0.70, 0), round_=0.02),
                mirror(beam((2.23, 0.71, 0.52), (2.10, 0.76, 0.93), 0.17, 0.12, 0.02), box((0.46, 0.09, 0.07), (2.00, 0.62, 0.36), round_=0.01),
                       # the bow over the winch
                       capsule((2.25, 0.78, 0.40), (2.26, 1.00, 0.37), 0.024), capsule((2.26, 1.00, 0.37), (2.26, 1.02, 0.0), 0.024),
                       # shackles
                       box((0.09, 0.09, 0.026), (2.335, 0.655, 0.44), round_=0.006)), color=steel)
            bar = cut(bar, box((0.16, 0.09, 0.36), (2.30, 0.71, 0), round_=0.01), mirror(tube("z", 0.017, 0.10, (2.350, 0.655, 0.44))))
            return union(bar, mirror(ring("y", 0.034, 0.010, (2.385, 0.655, 0.44), color=[0.42, 0.05, 0.03])))
        bar = union(box((0.12, 0.17, 1.30), (-2.17, 0.70, 0), round_=0.02), mirror(beam((-2.16, 0.70, 0.62), (-2.08, 0.74, 0.90), 0.15, 0.11, 0.02), box((0.36, 0.09, 0.07), (-1.98, 0.62, 0.36), round_=0.01),
                    box((0.09, 0.09, 0.026), (-2.255, 0.655, 0.50), round_=0.006)), box((0.14, 0.07, 0.07), (-2.25, 0.60, 0), round_=0.005), color=steel)
        bar = cut(bar, mirror(tube("z", 0.017, 0.10, (-2.272, 0.655, 0.50))), box((0.2, 0.05, 0.05), (-2.32, 0.60, 0)))
        return union(bar, mirror(ring("y", 0.034, 0.010, (-2.307, 0.655, 0.50), color=[0.42, 0.05, 0.03])))

    def bumper_black(self, front: bool) -> Shape:
        """In front the frame of the winch with its fairlead, behind the step."""
        if front:
            return union(mirror(box((0.13, 0.15, 0.10), (2.225, 0.880, 0.205), round_=0.02), box((0.030, 0.10, 0.03), (2.345, 0.71, 0.165), round_=0.006)), box((0.030, 0.020, 0.36), (2.345, 0.765, 0), round_=0.005),
                         box((0.030, 0.020, 0.36), (2.345, 0.655, 0), round_=0.005), color=[0.06, 0.06, 0.064])
        return box((0.10, 0.012, 1.10), (-2.17, 0.788, 0), color=[0.03, 0.03, 0.032])

    def under(self) -> Shape:
        """The floor and wheel houses of the body, and the ladder frame that it stands on."""
        inside: Shape = grow(-0.036, self.solid())
        wells: list[Shape] = [tube("z", r + 0.034, 0.50, (x, y, s * (self.well + 0.25))) for x, y, r, _ in self.arches for s in (1, -1)]
        holes: list[Shape] = [tube("z", r + 0.006, 0.60, (x, y, s * (self.well + 0.31))) for x, y, r, _ in self.arches for s in (1, -1)]
        x0, x1 = self.cabin_x
        low, high = self.floor + 0.05, self.floor + 0.175
        front, back = 0.86, -1.02
        # above the axles the floor is higher, so that they have room to come up
        shell: Shape = cut(both(union(box((front - back, 0.03, 1.9), ((front + back) / 2, low, 0)), box((2.2 - front, 0.03, 1.9), ((2.2 + front) / 2, high, 0)), box((2.1 + back, 0.03, 1.9), ((back - 2.1) / 2, high, 0)),
                                      *[box((0.03, high - low + 0.03, 1.9), (x, (low + high) / 2, 0)) for x in (front, back)], box((0.03, 0.62, 1.9), (x1, self.floor + 0.33, 0)),
                                      box((x1 - back, 0.17, 0.24), ((back + x1) / 2, self.floor + 0.12, 0), round_=0.04, color=[0.045, 0.045, 0.048]), *wells), inside), *holes,
                           # dampers go up through the wheel houses
                           *[mirror(capsule(a, (b[0], b[1] + d, b[2]), 0.050)) for a, b in (self.damper(1), self.damper(-1)) for d in (0.14, -0.20)])
        rail: list[Point] = [(-2.02, 0.650), (-1.86, 0.650), (-1.70, 0.715), (-1.10, 0.715), (-0.86, 0.590), (0.86, 0.590), (1.10, 0.715), (1.70, 0.715), (1.86, 0.650), (2.02, 0.650)]
        frame: Shape = union(
            mirror(*[beam((*p, 0.335), (*q, 0.335), 0.12, 0.065, 0.008, more=0.05) for p, q in zip(rail, rail[1:])],
                   # where the arms and the dampers hang
                   *[box((0.09, 0.11, 0.075), (x, 0.515, 0.315), round_=0.01) for x in (0.63, -0.63)], *[box((0.07, 0.07, 0.10), (x, 1.00, 0.375), round_=0.01) for x in (1.90, -1.90)],
                   *[box((0.05, 0.36, 0.05), (x, 0.85, 0.345), round_=0.01) for x in (1.90, -1.90)],
                   *[box((0.13, 0.27, 0.026), (x, 0.86, 0.366), round_=0.008) for x in (1.40, -1.40)], *[box((0.10, 0.06, 0.46), (x, 0.615, 0.56), round_=0.01) for x in (0.60, -0.35)]),
            *[box((0.09, 0.05, 0.66), (x, 0.660, 0), round_=0.01) for x in (0.78, -0.55)], *[box((0.09, 0.09, 0.66), (x, 0.650, 0), round_=0.01) for x in (1.92, -1.92)],
            # gearbox, transfer case, tank and their plate
            capsule((1.0, 0.66, 0), (0.42, 0.62, 0), 0.12), box((0.30, 0.24, 0.40), (0.12, 0.58, 0.03), round_=0.05, color=[0.20, 0.20, 0.21]), box((0.62, 0.015, 0.60), (0.14, 0.445, 0)), mirror(box((0.62, 0.09, 0.015), (0.14, 0.49, 0.30))),
            box((0.24, 0.13, 0.30), (-0.80, 0.62, 0.16), round_=0.04),
            # sliders below the doors
            mirror(capsule((0.78, 0.605, 0.84), (-0.76, 0.605, 0.84), 0.030), *[capsule((x, 0.605, 0.84), (x, 0.605, 0.34), 0.020) for x in (0.60, -0.35)]))
        return union(shell, frame, color=[0.07, 0.07, 0.073])

    def damper(self, s: int) -> tuple[Point3, Point3]:
        """Where a damper hangs on the frame and on the axle at that end, on the right."""
        return (s * 1.90, 1.00, 0.415), (s * 1.49, self.wheels[0]["hub"][1] - 0.040, 0.415)

    def more(self, body: Any, mesh: Any, common: str) -> None:
        dark: str = common + "trim.rmat"
        metal: str = common + "metal.rmat"
        steel: list[float] = [0.09, 0.09, 0.095]

        # breathing high: up beside the pillar
        pipe: Shape = union(
            box((0.30, 0.15, 0.045), (1.02, 1.12, 0.875), round_=0.018), capsule((0.95, 1.16, 0.900), (0.925, 1.30, 0.895), 0.036), capsule((0.925, 1.30, 0.895), (0.500, 1.815, 0.815), 0.036), capsule((0.500, 1.815, 0.815), (0.485, 1.92, 0.810), 0.036),
            cut(box((0.13, 0.13, 0.115), (0.510, 1.985, 0.808), round_=0.03), box((0.05, 0.095, 0.085), (0.580, 1.985, 0.808))), box((0.03, 0.05, 0.09), (0.76, 1.52, 0.845), round_=0.008), smooth=0.015, color=[0.028, 0.028, 0.030])
        body.add(Node("snorkel", (1.02, 1.12, 0.87), mesh=mesh("snorkel", "The snorkel: the engine breathes at the height of the roof.", pipe, (1.02, 1.12, 0.87), cell=0.008, simplify=0.0005), material=dark))
        rack: Shape = union(mirror(capsule((0.22, 1.935, 0.60), (-1.72, 1.935, 0.60), 0.016), *[box((0.05, 0.075, 0.03), (x, 1.895, 0.60), round_=0.008) for x in (0.05, -0.75, -1.55)]),
                            *[box((0.045, 0.020, 1.20), (0.10 - 0.29 * i, 1.940, 0), round_=0.006) for i in range(7)], color=[0.03, 0.03, 0.032])
        body.add(Node("roof-rack", (0, 1.9, 0), mesh=mesh("roof-rack", "The rack on the roof.", rack, (0, 1.9, 0), cell=0.008, simplify=0.0007), material=dark))

        # the winch
        at: tuple[float, float, float] = (2.225, 0.875, 0.0)
        rope: list[float] = [0.36, 0.34, 0.31]
        body.add(Node("winch-drum", at, mesh=mesh("winch-drum", "The drum of the winch with its rope, round Z.", union(
            tube("z", 0.040, 0.31), mirror(tube("z", 0.060, 0.012, (0, 0, 0.150))), *[ring("z", 0.046, 0.0068, (0, 0, -0.136 + 0.0136 * i), color=rope) for i in range(21)], color=[0.12, 0.12, 0.125]), cell=0.005, simplify=0.0012), material=metal))
        hook_at: tuple[float, float, float] = (2.385, 0.71, 0.0)
        body.add(Node("winch-hook", hook_at, mesh=mesh("winch-hook", "The hook of the winch where it rests before the fairlead; the rope leaves along -X.", union(
            capsule((-0.12, 0.05, 0), (-0.05, 0.0, 0), 0.007, color=rope), box((0.05, 0.032, 0.026), (-0.02, 0, 0), round_=0.008),
            both(ring("z", 0.026, 0.0085, (0.030, -0.018, 0)), union(plane(0, 1, 0, 0.0), plane(1, 0, 0, 0.028))), color=[0.50, 0.06, 0.03]), cell=0.0045, simplify=0.0003), material=metal))

        # axles: they go up and down and lean with their two wheels
        m: Machine = Machine(self.out, 4, "offroader", "", self.mass, (0.06, 0.80, 0.0))
        m.nodes = {"body": body}
        for row, x, dz in (("front", 1.40, 0.20), ("rear", -1.40, 0.0)):
            s: int = 1 if x > 0 else -1
            y: float = self.wheels[0]["hub"][1]
            middle: Point3 = (x, y, 0.0)
            axle: Shape = union(
                capsule((x, y, -0.60), (x, y, 0.60), 0.046), union(ellipsoid((0.165, 0.150, 0.125), (x, y, dz)), tube("x", 0.125, 0.20, (x, y, dz)), smooth=0.02), tube("x", 0.040, 0.36, (x - s * 0.16, y + 0.02, dz)),
                mirror(sphere(0.066, (x, y, 0.625)), tube("z", 0.052, 0.10, (x, y, 0.70)),
                       # where its arm holds it, the seat of the spring
                       lug((x - s * 0.085, y - 0.060, 0.36), (x, y - 0.02, 0.36), 0.030, 0.024, 0.012),
                       tube("y", 0.075, 0.014, (x, y + 0.070, 0.455)), box((0.08, 0.06, 0.09), (x, y + 0.035, 0.455), round_=0.01), box((0.06, 0.09, 0.03), (x + s * 0.09, y - 0.015, 0.430)), box((0.10, 0.05, 0.05), (x + s * 0.045, y, 0.430))),
                *([capsule((x + 0.17, y + 0.01, -0.62), (x + 0.17, y + 0.01, 0.62), 0.016, color=[0.30, 0.30, 0.31])] if s > 0 else []), color=steel)
            m.part("body", f"axle-{row}", f"The {row} axle about its middle: it goes up and down and leans about X with its wheels.", axle, metal, middle, 0.010, 0.0010, sharp=False)
            for word, side in SIDES:
                top: Point3 = (x, 0.985, side * 0.455)
                foot: Point3 = (x, y + 0.077, side * 0.455)
                rest: float = top[1] - foot[1]
                coils: list[Shape] = [ring("y", 0.060, 0.0075, (0, 0, 0)) | {"location": [0.0, -rest * (i + 0.5) / 7, 0.0], "rotation": [0.10, 0.0, 0.10 if i % 2 else -0.02]} for i in range(7)]
                m.part("body", f"spring-{row}-{word}", "A spring about its upper seat; scaled along Y it is as long as it has to be.", union(*coils, tube("y", 0.066, 0.012, (0, -0.004, 0)), color=[0.62, 0.36, 0.03]), metal, top, 0.0065, 0.0013, sharp=False, file="spring", rot=(0.0, 0.0, 0.0))
                m.extra.append(f"  - {{node: spring-{row}-{word}, on: body, from: {flow(list(top))}, to-node: axle-{row}, to: {flow(list(foot))}, length: {number(rest)}}}")
                hangs, holds = self.damper(s)
                a: Point3 = (hangs[0], hangs[1], side * hangs[2])
                b: Point3 = (holds[0], holds[1], side * holds[2])
                far: list[float] = [along(a, (b[0], b[1] + d, b[2]))[1] for d in (-0.20, 0.14)]
                m.cylinder(f"damper-{row}-{word}", "body", a, f"axle-{row}", b, (min(far), max(far)), 0.026, 0.0095, 0.500, f"axle-{row}")
                # it holds the axle from the middle of the car
                a = (s * 0.63, 0.500, side * 0.315)
                b = (x - s * 0.085, y - 0.060, side * 0.36)
                way, long = along(a, b)
                m.part("body", f"arm-{row}-{word}", "An arm that holds the axle, about its bushing on the frame; +X points at the axle.", union(
                    capsule((0, 0, 0), (long, 0, 0), 0.021), *[tube("z", 0.036, 0.044, (x_, 0, 0), round_=0.005) for x_ in (0.0, long)], color=steel), metal, a, 0.008, 0.0005, sharp=False, rot=aim(way, (0.0, 0.0, 1.0)))
                m.extra.append(f"  - {{node: arm-{row}-{word}, on: body, from: {flow(list(a))}, to-node: axle-{row}, to: {flow(list(b))}, length: {number(long)}, aims: true}}")
            # the shaft from the transfer case
            a = (0.30 if s > 0 else -0.06, 0.58, dz * 0.8)
            b = (x - s * 0.35, y + 0.02, dz)
            way, long = along(a, b)
            m.part("body", f"prop-shaft-{row}", "A shaft from the transfer case about its joint there; it turns about its own X.", union(
                tube("x", 0.026, long - 0.08, (long / 2, 0, 0)), *[union(box((0.05, 0.062, 0.030), (x_, 0, 0), round_=0.006), box((0.05, 0.030, 0.062), (x_ + 0.012, 0, 0), round_=0.006)) for x_ in (0.0, long - 0.012)], color=[0.14, 0.14, 0.145]),
                metal, a, 0.007, 0.0006, sharp=False, rot=aim(way, (0.0, 0.0, 1.0)))
            m.extra.append(f"  - {{node: prop-shaft-{row}, on: body, from: {flow(list(a))}, to-node: axle-{row}, to: {flow(list(b))}, length: {number(long)}, aims: true, turns: true}}")
        m.extra = ["axles:"] + [f"  - {{node: axle-{row}, at: {flow([x, self.wheels[0]['hub'][1], 0.0])}, hubs: [hub-{row}-left, hub-{row}-right], up: 0.14, down: 0.20}}" for row, x in (("front", 1.40), ("rear", -1.40))] \
            + ["stretched:"] + m.extra + ["winch: {drum: winch-drum, hook: winch-hook, fairlead: [2.35, 0.71, 0], drum-radius: 0.053}"]
        m.write_yaml()

    def rear_door(self, boot: Any, own: str, common: str) -> None:
        """The spare wheel on the rear door."""
        at: tuple[float, float, float] = (-2.255, 1.13, 0.0)
        spare: Node = Node("spare-wheel", at, (0, -QUARTER, 0), note="falls off by itself")
        boot.add(spare)
        spare.add(Node("spare-rim", (0, 0, 0), (0, 0, 0), mesh=own + "front-rim.mesh.yaml", material=self.rim_material),
                  Node("spare-tire", (0, 0, 0), (0, 0, 0.09), mesh=own + "front-tire.mesh.yaml", material=common + "rubber.rmat"))


def mud_tire(radius: float, wide: float, rim: float, levels: int, tread: float) -> Shape:
    """A tire with tall blocks for mud, round Z."""
    base: float = radius - tread
    wall: float = base - rim
    solid: Shape = cut(tube("z", base, wide * 0.985, round_=min(0.42 * wall, wide * 0.24)), tube("z", rim - 0.004, wide * 2))
    step: float = radius * math.pi / 2 / 2 ** levels
    deep: float = tread + 0.012
    at: float = radius - deep / 2
    half: float = wide / 2

    def lump(size: Any, along_: float, z: float, turn: float = 0.0, lean: float = 0.0) -> Shape:
        # stands on the round of the tire at that place
        angle: float = along_ / radius
        return union(box(size, (at, 0, z), rot=(turn, lean, 0), round_=0.004), rot=(0, 0, angle))

    blocks: list[Shape] = []
    for s in (1, -1):
        # the halves are shifted against each other
        shift: float = 0.0 if s > 0 else step * 0.18
        for i, long in ((-1, 0.105), (1, 0.085)):
            blocks.append(lump((deep, step * 0.31, long), i * step * 0.25 + shift * i, s * (half - long / 2 - 0.004)))
            blocks.append(lump((deep, step * 0.27, 0.062), i * step * 0.25 - i * step * 0.10, s * 0.040, s * 0.42))
        # bars down the side
        blocks.append(union(box((0.075, step * 0.26, 0.016), (radius - 0.052, 0, s * (half - 0.010)), rot=(0, -s * 0.22, 0), round_=0.004), rot=(0, 0, -0.25 * step / radius)))
    crown: Shape = both(tube("z", radius, wide, round_=0.014), fold(levels, union(*blocks)))
    # guards the rim
    rib: Shape = mirror(ring("z", rim + 0.020, 0.013, (0, 0, wide * 0.462)))
    return union(solid, crown, rib, color=[0.017, 0.017, 0.018])


def offroader() -> Car:
    return OffRoader(
        boxes=[((3.95, 0.60, 1.68), (0.0, 0.93, 0), 0), ((2.25, 0.62, 1.40), (-0.80, 1.55, 0), 0), ((0.80, 0.16, 1.36), (0.62, 1.50, 0), -48)],
        mass=1900, floor=0.600, soft=0.075, skirt=0.665, sport=False, dials="truck", dial_speed=180, across=False, well=0.40,
        side=(0.0, 0.95, 0.860, 60.0, 8.0), nose=(2.08, 0.95, 6.5), tail=(-2.06, 1.05, 9.0),
        bonnet_line=((0.88, 1.285), (2.05, 1.205), 8.0), belt_line=((-2.05, 1.29), (0.9, 1.285), 60.0),
        roof=(-0.60, 1.880, 26.0, 8.0), screen=((0.86, 1.300), (0.42, 1.800), 5.0), rear_screen=((-1.95, 1.80), (-2.03, 1.28), 9.0),
        glass_side=(-0.5, (1.28, 0.845), (1.80, 0.745), 8.0, 60.0),
        arches=((1.40, 0.515, 0.535, 0.060), (-1.40, 0.515, 0.535, 0.060)), scoops=[], extra=[],
        cuts=[box((0.4, 0.185, 0.044), (2.05, 0.995, -0.385 + 0.0855 * i), round_=0.018) for i in range(10)],
        door_line=[(-0.42, 0.62), (0.76, 0.62), (0.78, 1.00), (0.77, 1.185), (0.710, 1.2805), (0.325, 1.7605), (-0.40, 1.7700), (-0.42, 1.7700)],
        band_line=[(-1.86, 1.300), (0.720, 1.280), (0.335, 1.765), (-0.42, 1.7745), (-1.81, 1.765)],
        pane_line=[(-0.365, 1.335), (0.610, 1.325), (0.295, 1.722), (-0.365, 1.732)],
        quarter_line=[(-1.77, 1.345), (-0.48, 1.336), (-0.48, 1.732), (-1.74, 1.722)],
        bonnet_plan=(0.92, 1.985, 0.68, 9.0), bonnet_low=1.10, bonnet_hinge=1.275,
        bonnet_cuts=[mirror(box((0.22, 0.4, 0.014), (1.30, 1.25, 0.34 + 0.034 * i))) for i in range(3)],
        boot_lines=[([(-3, 0.70), (-1.95, 0.70), (-1.90, 1.80), (-3, 1.80)], "xy"), ([(-0.70, 0.5), (0.70, 0.5), (0.70, 1.28), (0.64, 1.79), (-0.64, 1.79), (-0.70, 1.28)], "zy")],
        boot_hinge=(-2.00, 1.05), boot_side=0.685, boot_cuts=[],
        bumper_front=[(1.90, 0.40), (2.6, 0.40), (2.6, 0.80), (1.90, 0.80)], bumper_rear=[(-2.6, 0.40), (-1.95, 0.40), (-1.95, 0.68), (-2.6, 0.68)],
        headlamp=((0.50, 0.200, 0.200), (2.03, 0.995, 0.600), 0.0, 0.0), projectors=(0.0,), projector=0.052, projector_y=0.0,
        tail_lamp=((0.30, 0.26, 0.105), (-2.02, 1.02, 0.765), 0.0, 0.0), tail_lens="lens-red.rmat",
        cowl_x=(0.925, 0.835), screen_plan=[(0.365, -0.63), (0.845, -0.715), (0.845, 0.715), (0.365, 0.63)],
        rear_in_boot=True, rear_by="zy", rear_plan=[(-0.60, 1.335), (0.60, 1.335), (0.555, 1.725), (-0.555, 1.725)],
        handle=(-0.28, 1.165, 0.851), arm=0.96, arm_at=(0.10, 0.745), mirror_at=(0.55, 1.315, 0.815),
        intakes=[], slats=[], diffuser=[], fins=[],
        cabin_x=(-1.90, 0.84), engine_at=(1.36, 0.90, 0.0), shelf=(0.02, -1.60, 0.70), dash=(0.415, 1.285), driver=-0.37, hip=(-0.30, 0.90),
        wheel_at=(0.185, 1.26), column=1.15, rear_seat=(-1.12, 0.93, 0.84), mirror_in=(0.36, 1.755),
        wipers=(-0.60, -0.05), wiper_length=(0.50, 0.46),
        exhaust=exhaust_pipe([(0.95, 0.52, -0.20), (0.40, 0.52, -0.17), (-0.96, 0.555, -0.17), (-1.14, 0.705, -0.22), (-1.64, 0.705, -0.24), (-1.80, 0.555, -0.30), (-1.98, 0.560, -0.60)], 0.026, (-0.60, 0.555, -0.17), (0.44, 0.12, 0.18), 0.032),
        flat=True, bumper_material="vehicles/common/paint-dark.rmat", rim_material="vehicles/common/rim-dark.rmat", caliper_material="vehicles/common/metal.rmat",
        wheels=(dict(name="front", hub=(1.40, 0.4445, 0.800), size="35x12.5R17", tire=(0.4445, 0.3175, 0.2159, 2, 0.022), rim=(0.2159, 0.240, 8, 0.0, 0.046, 0.030, 0.060), disc=0.155, inset=0.045, strut=False, mud=True, cells=(0.0075, 0.0056)),
                dict(name="rear", hub=(-1.40, 0.4445, 0.800), size="35x12.5R17", tire=(0.4445, 0.3175, 0.2159, 2, 0.022), rim=(0.2159, 0.240, 8, 0.0, 0.046, 0.030, 0.060), disc=0.155, inset=0.045, strut=False, mud=True, cells=(0.0075, 0.0056))))


# --- trucks -----------------------------------------------------------------

TRUCK_FRAME: str = """+X is forward, +Y up, +Z right; metres; the origin is on the ground, 2.4 m
behind the front axle. A node's origin is its hinge, spindle or hub. Hubs steer
about Y and move with the suspension, wheels turn about Z. Lamps follow the
switches of the truck by their car-lamp3d. Axles, springs, beams and shafts
follow the hubs by machine-parts3d.
"""
IRON: list[float] = [0.060, 0.060, 0.064]        # the paint of a chassis
TIN: list[float] = [0.55, 0.55, 0.56]            # tanks and tread plate


class TruckCab(Cab):
    """A cab whose sides lean in above the belt, with a door on each side."""

    BELT: float = 1.97
    LEAN: float = 0.10

    def solid(self) -> Shape:
        n, c = math.sin(self.LEAN), math.cos(self.LEAN)
        off: float = n * self.BELT + c * self.z1
        return both(both(outline(self.line), plane(0, 0, 1, self.z1), plane(0, 0, -1, self.z1), plane(0, n, c, off), plane(0, n, -c, off), smooth=self.soft), around(self.line, self.z0, self.z1))

    def door_at(self, s: int) -> Shape:
        return both(self.door, side_of(s, 0.94))

    def paint(self) -> Shape:
        # the pressed line along the belt goes over cab and doors
        return cut(self.skin(0.050, 0.0), *[hole for _, hole in self.panes], *[grow(0.005, self.door_at(s)) for s in (1, -1)], self.groove(), smooth=0.004)

    def door_skin(self, s: int) -> Shape:
        return cut(both(self.skin(0.045, 0.0), self.door_at(s)), *[hole for _, hole in self.panes], self.groove(), smooth=0.004)

    def groove(self) -> Shape:
        return mirror(box((3.0, 0.016, 0.016), (0.7, 1.885, self.z1), round_=0.003), box((3.0, 0.016, 0.016), (0.7, 1.465, self.z1), round_=0.003))

    def lining(self) -> Shape:
        """The dark inside of the walls and the roof."""
        return cut(self.skin(0.022, 0.051), *[grow(0.004, hole) for _, hole in self.panes], *[grow(0.012, self.door_at(s)) for s in (1, -1)], color=[0.075, 0.075, 0.078])

    def door_lining(self, s: int) -> Shape:
        return cut(both(self.skin(0.020, 0.046), grow(-0.008, self.door_at(s))), *[grow(0.004, hole) for _, hole in self.panes], color=[0.060, 0.060, 0.063])


class Truck(Machine):
    """A truck with a bonnet on three axles. What two of them have alike is written once, in truck/, for
    a truck that stands @lift higher than the one it is measured on."""

    DRIVER: float = -0.50
    HIP: tuple[float, float] = (0.44, 1.77)
    FLOOR: float = 1.31
    WHEEL_AT: tuple[float, float] = (0.865, 2.075)
    COLUMN: float = 0.62

    def __init__(self, out: Writer, index: int, name: str, title: str, mass: float, center: Point3, lift: float) -> None:
        super().__init__(out, index, name, title, mass, center)
        self.lift: float = lift
        self.paint: str = f"vehicles/{name}/paint.rmat"
        self.fixed: list[str] = []        # lines of "axles:"
        self.follow: list[str] = []       # lines of "stretched:"

    def up(self, at: Any) -> Point3:
        return (at[0], at[1] + self.lift, at[2])

    def alike(self, parent: str, name: str, comment: str, shape: Any, material: str, at: Any = (0.0, 0.0, 0.0), cell: float = 0.012, simplify: float = 0.0008,
              sharp: bool = True, file: str = "", rot: Any = None, note: str = "", components: Any = None, crease: int = 0, shading: float = 0.0) -> Node:
        """A part of all trucks, given where it is on the one that is measured."""
        body: Shape = shape if rot is not None else about(at, shape)
        mesh: str = "vehicles/truck/" + self.out.shape("truck", file or name, comment, body, cell, simplify=simplify, sharp=sharp, crease=30 if sharp else crease, shading=shading)
        return self.add(parent, Node(name, self.up(at), rot, mesh=mesh, material=material if "/" in material else f"vehicles/common/{material}", components=components, note=note))

    def raised(self, shape: Shape) -> Shape:
        """@shape, given where it is on the truck that is measured, where it is on this one."""
        return union(shape, loc=(0.0, self.lift, 0.0)) if self.lift else shape

    def lit(self, parent: str, name: str, comment: str, shape: Shape, material: str, at: Point3, tint: tuple[float, float, float], glow: float, loads: str, bulb: int, file: str = "", rot: Any = (0.0, 0.0, 0.0), light: Any = None) -> Node:
        """What shines in a lamp, about its own middle, and follows a switch."""
        node: Node = self.part(parent, name, comment, shape, material, at, 0.005, 0.0004, sharp=False, file=file, rot=rot, components=lamp(*tint, glow, loads, bulb))
        if light:
            node.add(light)
        return node

    # --- the cab ---

    def cab(self) -> None:
        cab: TruckCab = TruckCab([(-0.10, 1.24), (1.44, 1.24), (1.52, 1.97), (1.245, 2.72), (1.14, 2.80), (-0.10, 2.80)], -1.10, 1.10, 0.055)
        cab.door = outline([(0.28, 1.30), (1.355, 1.30), (1.425, 1.96), (1.165, 2.665), (0.28, 2.665)], 0.05)
        cab.panes = [
            ("windscreen", both(outline([(-0.97, 2.045), (0.97, 2.045), (0.895, 2.655), (-0.895, 2.655)], 0.06, "zy"), plane(-1, 0, 0, -0.9))),
            ("window-doors", outline([(0.365, 2.025), (1.335, 2.025), (1.110, 2.590), (0.365, 2.590)], 0.05)),
            ("rear-window", both(outline([(-0.62, 2.26), (0.62, 2.26), (0.62, 2.62), (-0.62, 2.62)], 0.05, "zy"), plane(1, 0, 0, 0.2)))]
        # a pane of the doors is not to cut the back of the cab
        cab.panes[1] = ("window-doors", both(cab.panes[1][1], union(side_of(1, 0.6), side_of(-1, 0.6))))
        holes: dict[str, Shape] = dict(cab.panes)
        black: list[float] = BLACK
        self.alike("body", "cab", "The painted shell of the cab: open where panes and doors are.", cab.paint(), self.paint, cell=0.0105, simplify=0.0005, shading=PAINT)
        ring_: Any = lambda hole: cut(grow(0.001, hole), grow(-0.024, hole))
        self.alike("cab", "cab-seals", "The rubber round the fixed panes and the gaps of the doors.", union(
            both(cab.skin(0.072, 0.004), union(ring_(holes["windscreen"]), ring_(holes["rear-window"]))),
            *[both(cab.skin(0.030, 0.012), cut(grow(0.012, cab.door_at(s)), grow(-0.002, cab.door_at(s)))) for s in (1, -1)],
            # inside, over the gap between the two linings
            *[both(cab.skin(0.042, 0.046), cut(grow(0.020, cab.door_at(s)), grow(-0.016, cab.door_at(s)))) for s in (1, -1)], color=black), "trim.rmat", cell=0.0085, simplify=0.0006)
        self.alike("cab", "lining", "What covers the inside of the cab.", union(
            cab.lining(), both(union(
                # mattress of the rear wall, seams of the roof
                *[box((0.03, 0.26, 0.56), (-0.012, 1.62 + 0.30 * j, -0.62 + 0.62 * i), round_=0.012) for i in range(3) for j in range(2)],
                box((0.30, 0.10, 1.70), (1.02, 2.70, 0), round_=0.03, color=[0.050, 0.050, 0.053])), grow(-0.045, cab.solid())), color=[0.085, 0.085, 0.088]), "cabin-cloth.rmat", cell=0.012, simplify=0.0010)
        for word, s in SIDES:
            hinge: Point3 = (1.40, 1.60, s * 1.075)
            self.alike("cab", f"door-{word}", f"The {word} door; it opens about Y at its front edge, {'positive' if s > 0 else 'negative'} outwards.", cab.door_skin(s), self.paint, hinge, 0.0105, 0.0005, shading=PAINT)
            side: Shape = side_of(s, 0.6)
            inner: float = s * 1.030
            self.alike(f"door-{word}", f"door-trim-{word}", "Rubber round the pane, handle, rail, and the inside of the door.", union(
                both(cab.skin(0.066, 0.004), ring_(both(holes["window-doors"], side))), both(cab.door_lining(s), side),
                # outside: handle in its bowl, hinges
                box((0.17, 0.026, 0.022), (0.41, 1.80, s * 1.112), round_=0.008), box((0.05, 0.05, 0.030), (0.335, 1.80, s * 1.103), round_=0.008),
                *[union(box((0.10, 0.045, 0.014), (1.300, y, s * 1.104), round_=0.004), tube("y", 0.014, 0.075, (1.372, y, s * 1.108))) for y in (1.36, 1.70)],
                # inside: arm rest, pocket, latch
                box((0.62, 0.065, 0.085), (0.78, 1.84, s * 1.005), round_=0.025), box((0.70, 0.18, 0.05), (0.86, 1.43, s * 1.015), round_=0.02, color=[0.045, 0.045, 0.047]),
                box((0.13, 0.022, 0.018), (1.12, 1.92, inner - s * 0.012), round_=0.006, color=[0.32, 0.32, 0.33]), color=black), "trim.rmat", hinge, 0.0085, 0.0008)
            self.alike(f"door-{word}", f"door-window-{word}", "The pane of the door.", cab.pane(both(holes["window-doors"], side)), "glass.rmat", hinge, 0.0055, 0.0003, sharp=False, crease=30)
            self.mirrors(word, s)
        for name, at in (("windscreen", (1.49, 2.045, 0.0)), ("rear-window", (-0.09, 2.62, 0.0))):
            self.alike("cab", name, "The windscreen." if name == "windscreen" else "The rear window.", cab.pane(holes[name]), "glass.rmat", at, 0.0055, 0.0003, sharp=False, crease=30)

        # what is fixed to it outside
        trim: Shape = union(
            # visor on its brackets, over the whole windscreen
            both(beam((1.17, 2.775, 0), (1.47, 2.690, 0), 0.014, 1.86, 0.005), plane(1, 0, 0, 1.47)), mirror(beam((1.20, 2.70, 0.86), (1.40, 2.705, 0.86), 0.05, 0.012), box((0.20, 0.03, 0.010), (1.36, 2.715, 0.925))),
            # rails to climb in by
            mirror(hand_rail([(0.205, 1.40, 1.150), (0.205, 2.30, 1.118)]), capsule((0.205, 1.42, 1.150), (0.205, 1.42, 1.085), 0.014), capsule((0.205, 2.28, 1.118), (0.205, 2.28, 1.050), 0.014)),
            # drip rail, the strip below the windscreen, feet of the cab
            mirror(beam((-0.06, 2.742, 1.030), (1.14, 2.742, 1.030), 0.018, 0.022, 0.004)), box((0.05, 0.040, 1.98), (1.507, 1.995, 0), rot=(0, 0, 0.1), round_=0.012),
            mirror(box((0.14, 0.13, 0.10), (0.05, 1.185, 0.44)), box((0.14, 0.13, 0.10), (1.24, 1.185, 0.44))), color=black)
        self.alike("cab", "cab-trim", "Visor, rails, drip rails and the feet of the cab.", trim, "trim.rmat", cell=0.0085, simplify=0.0008)
        for i, z in enumerate((-0.80, -0.16, 0.0, 0.16, 0.80)):
            at = (1.03, 2.822, z)
            house: Node = self.alike("cab", f"roof-lamp-housing-{i + 1}", "The housing of a lamp on the roof.", union(box((0.15, 0.030, 0.085), (0, -0.012, 0), round_=0.010), box((0.09, 0.030, 0.075), (-0.025, 0.008, 0), round_=0.012), color=black), "trim.rmat", at, 0.005, 0.0005, sharp=False, file="roof-lamp-housing", rot=(0.0, 0.0, 0.0))
            house.add(Node(f"roof-lamp-{i + 1}", (0.030, 0.014, 0.0), (0.0, 0.0, 0.0), mesh="vehicles/truck/" + self.out.shape("truck", "roof-lamp", "What shines in a lamp on the roof.", box((0.045, 0.026, 0.066), round_=0.011), 0.004, simplify=0.0003), material="vehicles/common/lamp-amber.rmat", components=lamp(1.0, 0.40, 0.03, 0.4, "side", 0)))
        for word, z in (("left", -0.86), ("right", -0.02)):
            self.alike("cab", f"wiper-{word}", "A wiper about its spindle; -Y sweeps it up the glass.", wiper(0.62, 60.0), "trim.rmat", (1.532, 2.030, z), 0.004, 0.0004, sharp=False, file="wiper", rot=self.on_glass())
        self.cabin(cab)

    def on_glass(self) -> list[float]:
        """The turn of what lies on the windscreen: +Y leaves the glass."""
        # the pane goes from (1.52, 1.97) to (1.245, 2.72); its normal points ahead and up
        return [0.0, 0.0, -math.atan2(0.75, 0.275)]

    def mirrors(self, word: str, s: int) -> None:
        """A tall mirror on tubes from the door."""
        at: Point3 = (1.33, 2.26, s * 1.36)
        self.alike(f"door-{word}", f"mirror-{word}", "The mirror and its arms, about the middle of its glass.", union(
            box((0.075, 0.44, 0.235), (0.030, 0, 0), round_=0.030), box((0.05, 0.02, 0.24), (0.005, -0.105, 0), round_=0.004),
            capsule((0.05, 0.17, 0), (0.05, 0.30, -s * 0.02), 0.013), capsule((0.05, 0.30, -s * 0.02), (-0.10, 0.30, -s * 0.31), 0.013),
            capsule((0.05, -0.17, 0), (0.05, -0.27, -s * 0.02), 0.013), capsule((0.05, -0.27, -s * 0.02), (0.02, -0.27, -s * 0.255), 0.013),
            box((0.06, 0.05, 0.02), (0.02, -0.27, -s * 0.262), round_=0.005), box((0.06, 0.05, 0.02), (-0.10, 0.30, -s * 0.315), round_=0.005), color=BLACK), "trim.rmat", at, 0.006, 0.0005, sharp=False, rot=(0.0, 0.0, 0.0))
        glass: str = "vehicles/common/mirror.rmat"
        self.nodes[f"mirror-{word}"].add(
            Node(f"mirror-glass-{word}", (-0.0095, 0.058, 0), (0, -s * 0.07, 0), visual={"kind": "primitive", "primitive": "cube", "material": glass, "params": {"size_x": 0.003, "size_y": 0.295, "size_z": 0.195}}),
            Node(f"mirror-low-glass-{word}", (-0.0095, -0.160, 0), (0, -s * 0.07, 0.04), visual={"kind": "primitive", "primitive": "cube", "material": glass, "params": {"size_x": 0.003, "size_y": 0.088, "size_z": 0.195}}))

    def cabin(self, cab: TruckCab) -> None:
        """What is inside: floor, dashboard, wheel, pedals, levers, seats."""
        zd: float = self.DRIVER
        hx, hy = self.HIP
        floor: float = self.FLOOR
        dark: list[float] = [0.048, 0.048, 0.051]
        inside: Shape = grow(-0.052, cab.solid())
        fitted: Shape = both(union(
            box((3.0, 0.03, 3.0), (0.6, floor, 0), color=[0.034, 0.034, 0.036]),
            *[mirror(box((0.80, 0.006, 0.022), (0.86, floor + 0.017, 0.24 + 0.055 * i), color=[0.026, 0.026, 0.028])) for i in range(12)],
            # the engine reaches back between the feet
            cut(prism([(0.46, floor), (1.60, floor), (1.60, 1.72), (1.12, 1.66), (0.74, 1.55), (0.46, 1.50)], -0.215, 0.215, 0.05)), box((0.30, 0.05, 0.30), (0.70, 1.545, 0), rot=(0, 0, 0.13), round_=0.02, color=[0.03, 0.03, 0.032]),
            # feet of the seats with their bellows
            *[union(box((0.42, 0.10, 0.40), (hx + 0.10, floor + 0.06, z), round_=0.02), *[box((0.33 - 0.03 * (i % 2), 0.036, 0.33 - 0.03 * (i % 2)), (hx + 0.10, floor + 0.128 + 0.036 * i, z), round_=0.014, color=[0.030, 0.030, 0.032]) for i in range(4)],
                    box((0.44, 0.03, 0.40), (hx + 0.10, hy - 0.218, z), round_=0.01)) for z in (zd, -zd)]), inside, color=dark)
        self.alike("cab", "interior", "Floor, the cover of the engine and the feet of the seats.", fitted, "cabin-trim.rmat", cell=0.010, simplify=0.0009)

        # the dashboard: a long body, a hood over the instruments, a tower with switches between the seats
        px, py, lean = 1.120, 2.045, math.radians(70.0)       # the middle of the instruments, and how far their upper edge is from ahead
        up: Point3 = (math.cos(lean), math.sin(lean), 0.0)
        back: Point3 = (-up[1], up[0], 0.0)

        def on_face(high: float, deep: float, z: float) -> Point3:
            return (px + up[0] * high + back[0] * deep, py + up[1] * high + back[1] * deep, zd + z)

        turn: tuple[float, float, float] = (0.0, 0.0, lean)
        hood: Shape = cut(box((0.225, 0.200, 0.555), on_face(0.0, -0.055, 0), turn, 0.035), box((0.160, 0.18, 0.480), on_face(0.0, 0.080, 0), turn, 0.014))
        tower: list[float] = [0.0, 0.32, 0.0]
        # turned to the driver
        stack: Shape = union(box((0.24, 0.42, 0.42), (0, -0.01, 0), round_=0.03),
                             box((0.012, 0.125, 0.235), (-0.118, 0.125, 0.0), round_=0.004, color=[0.010, 0.010, 0.012]),
                             *[union(box((0.018, 0.034, 0.030), (-0.120, 0.025, -0.150 + 0.0375 * i), round_=0.004, color=[0.022, 0.022, 0.024]), box((0.004, 0.004, 0.012), (-0.130, 0.034, -0.150 + 0.0375 * i), color=[0.55, 0.55, 0.56])) for i in range(9)],
                             *[union(tube("x", 0.026, 0.030, (-0.125, -0.050, z), round_=0.005, color=[0.022, 0.022, 0.024]), box((0.004, 0.020, 0.004), (-0.1405, -0.043, z), color=[0.6, 0.6, 0.62])) for z in (-0.12, 0.0, 0.12)],
                             loc=(1.275, 1.770, -0.045), rot=tower)
        body: Shape = union(
            box((0.40, 0.115, 2.4), (1.345, 1.915, 0), rot=(0, 0, 0.03), round_=0.035), box((0.26, 0.30, 2.4), (1.375, 1.765, 0), rot=(0, 0, 0.12), round_=0.03), smooth=0.05)
        vents: list[Shape] = [union(box((0.10, 0.062, 0.165), (1.165, 1.905, z), round_=0.012, color=[0.018, 0.018, 0.02]), *[box((0.014, 0.004, 0.150), (1.119, 1.888 + 0.0115 * i, z), color=[0.07, 0.07, 0.073]) for i in range(4)]) for z in (0.42, 0.90, -0.92)]
        glove: Shape = cut(box((0.05, 0.20, 0.62), (1.236, 1.765, 0.62), rot=(0, 0, 0.12), round_=0.012, color=[0.055, 0.055, 0.058]), box((0.03, 0.022, 0.12), (1.212, 1.838, 0.62), rot=(0, 0, 0.12), round_=0.006))
        rail: Shape = union(capsule((1.120, 2.005, 0.36), (1.120, 2.005, 0.98), 0.013, color=[0.03, 0.03, 0.032]), *[capsule((1.120, 2.005, z), (1.215, 1.950, z), 0.012, color=[0.03, 0.03, 0.032]) for z in (0.38, 0.96)])
        dials: list[Shape] = [ring("y", r + 0.002, 0.0038, color=[0.34, 0.34, 0.35]) | {"location": list(on_face(h, -0.002, z)), "rotation": [0.0, 0.0, lean]} for r, h, z in self.dials()]
        dash: Shape = both(union(cut(union(body, hood, smooth=0.012), *[box((0.06, 0.075, 0.178), (1.135, 1.905, z), round_=0.012) for z in (0.42, 0.90, -0.92)]), *vents, stack, glove, rail,
                                 # the column of the wheel and its stalks
                                 *self.column_shape()), inside, color=dark)
        at: Point3 = (1.15, 1.95, 0.0)
        self.alike("cab", "dashboard", "The dashboard with the hood of its instruments, switches, vents and the column of the wheel.", dash, "cabin-trim.rmat", at, 0.0058, 0.0006)
        self.alike("dashboard", "gauge-rims", "The rims round the instruments.", union(*dials), "metal.rmat", on_face(0.0, 0.0, 0.0), 0.0030, 0.0003, sharp=False)
        x, y, _ = on_face(0.0, -0.002, 0.0)
        self.add("dashboard", Node("gauge-panel", self.up((x, y, zd)), turn, visual={"kind": "primitive", "primitive": "cube", "material": "vehicles/common/gauge.rmat", "params": {"size_x": 0.145, "size_y": 0.004, "size_z": 0.464}},
                                   components=[{"type": "gauge3d", "props": {"file": "heavy-truck", "width": 0.448, "height": 0.140, "lift": 0.0025, "pixels": 1024}}], note="its +Y looks at the driver and its +X is up"))
        wx, wy = self.WHEEL_AT
        self.alike("cab", "steering-wheel", "The wheel of a truck round its own Y axis, which points at the driver; +X is up. Its rim has a radius of 0.22 m.", truck_steering_wheel(), "cabin-leather.rmat", (wx, wy, zd), 0.0050, 0.0003, sharp=False, rot=(0, 0, self.COLUMN))
        # pedals: +X is the way they are pressed. The gearbox shifts by itself, so there is no third
        for word, z, wide, high in (("throttle", 0.150, 0.065, 0.20), ("brake", 0.010, 0.085, 0.085)):
            tilt: float = -0.62
            c, n = math.cos(-tilt), math.sin(-tilt)
            fx, fy = hx + 0.725, floor + (0.155 if word == "throttle" else 0.190)
            ax, ay = 1.30 - fx, 1.62 - fy
            top: Point3 = (c * ax - n * ay, n * ax + c * ay, 0.0)
            steel: list[float] = [0.36, 0.36, 0.38]
            grooves: list[Shape] = [box((0.004, 0.005, wide + 0.02), (0.0, -high / 2 + high * (i + 1) / 7, 0)) for i in range(6)]
            shape: Shape = union(cut(box((0.014, high, wide), (0.007, 0, 0), round_=0.005), *grooves, color=[0.05, 0.05, 0.05]), box((0.007, high - 0.012, wide - 0.012), (0.017, 0, 0), color=steel),
                                 capsule((0.018, high / 2 - 0.03, 0), (0.05, high / 2 + 0.04, 0), 0.009, color=steel), capsule((0.05, high / 2 + 0.04, 0), top, 0.009, color=steel))
            self.alike("cab", f"pedal-{word}", f"The {word} pedal about the middle of its face; +X is the way it is pressed.", shape, "cabin-trim.rmat", (fx, fy, zd + z), 0.0045, 0.0004, sharp=False, rot=(0, 0, tilt))
        self.add("cab", Node("gear-lever", self.up((0.70, 1.725, -0.08)), mesh="vehicles/common/gear-lever.mesh.yaml", material="vehicles/common/cabin-leather.rmat"))
        self.alike("cab", "hand-brake", "The valve of the parking brake, beside the lever.", union(box((0.10, 0.05, 0.085), round_=0.015), capsule((0.0, 0.02, 0), (0.045, 0.085, 0), 0.008, color=[0.4, 0.4, 0.41]), sphere(0.017, (0.048, 0.092, 0), color=[0.45, 0.02, 0.015]), color=[0.03, 0.03, 0.032]),
                   "cabin-trim.rmat", (0.69, 1.585, 0.10), 0.005, 0.0004, sharp=False, rot=(0.0, 0.0, 0.0))
        for word, z in (("left", zd), ("right", -zd)):
            self.add("cab", Node(f"seat-{word}", self.up((hx, hy, z)), mesh="vehicles/common/seat.mesh.yaml", material="vehicles/common/cabin-cloth.rmat"))
        self.add("cab", Node("driver", self.up((hx, hy, zd)), note="where the hips of the driver belong"))
        self.add("cab", Node("passenger", self.up((hx, hy, -zd)), note="the same for somebody beside"))

    @staticmethod
    def dials() -> list[tuple[float, float, float]]:
        """The rims round the dials of truck.gauges.yaml: radius, height and place beside the middle of its picture of 16 x 5."""
        unit: float = 0.448 / 16
        found: list[tuple[float, float, float]] = []
        for x, y, w in ((3.2, 0.2, 3.9), (8.9, 0.2, 3.9), (0.3, 0.3, 2.3), (0.3, 2.65, 2.3), (13.4, 0.3, 2.3), (13.4, 2.65, 2.3)):
            found.append((w / 2 * unit * 0.99, (2.5 - y - w / 2) * unit, (x + w / 2 - 8.0) * unit))
        return found

    def column_shape(self) -> list[Shape]:
        wx, wy = self.WHEEL_AT
        zd: float = self.DRIVER
        c, n = math.cos(self.COLUMN), math.sin(self.COLUMN)
        # its axis is +Y of the wheel
        down: Any = lambda far: (wx + n * far, wy - c * far, zd)
        turn: tuple[float, float, float] = (0.0, 0.0, self.COLUMN)
        return [union(capsule(down(0.075), down(0.30), 0.045), box((0.10, 0.12, 0.12), down(0.12), turn, 0.025), smooth=0.02, color=[0.035, 0.035, 0.037]),
                capsule((down(0.10)[0], down(0.10)[1], zd - 0.05), (down(0.095)[0], down(0.095)[1], zd - 0.20), 0.008, color=[0.03, 0.03, 0.032]),
                capsule((down(0.10)[0], down(0.10)[1], zd + 0.05), (down(0.095)[0], down(0.095)[1], zd + 0.20), 0.008, color=[0.03, 0.03, 0.032])]

    # --- the front ---

    def nose(self, arch: tuple[float, float, float]) -> None:
        """Bonnet, mudguards with the lamps in them, grille. @arch is the middle and the radius of the opening for the wheel."""
        a: float = 0.030
        flanks: list[Shape] = [plane(math.sin(a), 0, s * math.cos(a), math.sin(a) * 1.47 + math.cos(a) * 0.72) for s in (1, -1)]
        line: list[Point] = [(1.462, 1.20), (3.27, 1.20), (3.305, 1.735), (3.19, 1.838), (1.532, 1.952)]
        solid: Shape = both(both(outline(line), *flanks, smooth=0.055), around(line, -0.74, 0.74))
        shell: Any = lambda thick, sunk: cut(grow(-sunk, solid), grow(-sunk - thick, solid))
        mouth: Shape = box((0.40, 0.37, 1.06), (3.30, 1.545, 0), round_=0.045)
        louvres: Shape = mirror(box((0.50, 0.225, 0.30), (2.05, 1.690, 0.70), rot=(0, 0, -0.07), round_=0.022))
        gills: Shape = mirror(both(union(box((0.52, 0.245, 0.010), (2.05, 1.690, 0.666), rot=(0, 0, -0.07), color=[0.012, 0.012, 0.013]), *[box((0.52, 0.030, 0.012), (2.05 + 0.003 * i, 1.612 + 0.039 * i, 0.693 - 0.002 * i), rot=(0.55, 0, -0.07), round_=0.003) for i in range(5)],
                                        cut(box((0.505, 0.230, 0.30), (2.05, 1.690, 0.70), rot=(0, 0, -0.07), round_=0.022), box((0.474, 0.199, 0.4), (2.05, 1.690, 0.70), rot=(0, 0, -0.07), round_=0.014))), union(box((0.505, 0.230, 0.30), (2.05, 1.690, 0.70), rot=(0, 0, -0.07), round_=0.022)), grow(0.004, solid), plane(0, 0, -1, -0.655)))
        hinge: Point3 = (3.24, 1.32, 0.0)
        lid: Shape = cut(both(shell(0.026, 0.0), plane(0, -1, 0, -1.315)), mouth, louvres,
                         # two pressed lines along the top
                         mirror(box((1.44, 0.020, 0.012), (2.36, 1.905, 0.40), rot=(0, 0, -0.0687), round_=0.003)), smooth=0.005)
        self.alike("body", "bonnet", "The bonnet; it opens about Z at its front edge, negative upwards.", lid, self.paint, hinge, 0.0105, 0.0003, shading=PAINT)
        slats: Shape = union(*[box((0.030, 0.020, 1.02), (3.285, 1.395 + 0.050 * i, 0), rot=(0, 0, -0.35), round_=0.005) for i in range(7)], *[box((0.022, 0.36, 0.022), (3.268, 1.545, z), round_=0.004) for z in (-0.26, 0.0, 0.26)])
        self.alike("bonnet", "bonnet-trim", "The grille, the net behind it, and the dark inside of the bonnet.", union(
            both(cut(shell(0.014, 0.028), mouth), plane(0, -1, 0, -1.33)), slats, box((0.012, 0.40, 1.08), (3.225, 1.545, 0), color=[0.012, 0.012, 0.013]),
            both(cut(grow(0.012, mouth), grow(-0.010, mouth)), box((0.05, 0.6, 1.3), (3.300, 1.545, 0))),
            # latches on the sides
            mirror(box((0.075, 0.035, 0.016), (1.70, 1.350, 0.716), round_=0.006)), gills, color=BLACK), "trim.rmat", hinge, 0.0075, 0.0007)

        apron: list[Shape] = [box((0.034, 0.024, 1.20), (3.232, 1.010 + 0.062 * i, 0), rot=(0, 0, -0.45), round_=0.005) for i in range(5)]
        self.alike("body", "front-panel", "What closes the front between the mudguards, below the bonnet.", union(box((0.014, 0.33, 1.205), (3.205, 1.140, 0), color=[0.012, 0.012, 0.013]), *apron, mirror(box((0.040, 0.33, 0.030), (3.226, 1.140, 0.30))), color=BLACK), "trim.rmat", cell=0.0080, simplify=0.0007)

        # mudguards: a block with a round opening and a sloping top
        x, y, r = arch
        side: list[Point] = [(1.485, 0.985), (3.275, 0.985), (3.305, 1.360), (3.105, 1.555), (1.500, 1.555)]
        guard: Shape = both(both(outline(side), plane(0, 0, 1, 1.235), plane(0, 0.60, 0.80, 0.60 * 1.555 + 0.80 * 1.150), smooth=0.045), around(side, 0.60, 1.235))
        well: Shape = tube("z", r, 1.20, (x, y, 1.0))
        pocket: Shape = box((0.24, 0.225, 0.430), (3.290, 1.180, 0.940), round_=0.022)
        self.part("body", "mudguards", "The mudguards of the front wheels, with the pockets of the lamps.", self.raised(mirror(cut(guard, well, pocket, box((2.4, 0.9, 0.2), (2.4, 1.2, 0.58)), smooth=0.010))), self.paint, cell=0.0105, simplify=0.0005, shading=PAINT)
        lips: Shape = both(cut(tube("z", r + 0.028, 0.068, (x, y, 1.217), round_=0.010), tube("z", r - 0.010, 0.4, (x, y, 1.217))), plane(0, -1, 0, -0.965))
        liner: Shape = both(cut(tube("z", r + 0.004, 0.62, (x, y, 0.915)), tube("z", r - 0.012, 0.8, (x, y, 0.915))), plane(0, -1, 0, -0.985))
        bezel: Shape = cut(box((0.13, 0.215, 0.420), (3.225, 1.180, 0.940), round_=0.018), *[tube("x", 0.0865, 0.30, (3.24, 1.198, z)) for z in (0.838, 1.028)], box((0.09, 0.022, 0.355), (3.285, 1.092, 0.933), round_=0.006), box((0.09, 0.150, 0.024), (3.285, 1.205, 1.134), round_=0.006))
        bowls: Shape = union(*[cut(tube("x", 0.0868, 0.080, (3.225, 1.198, z)), cone((3.200, 1.198, z), (3.275, 1.198, z), 0.044, 0.088)) for z in (0.838, 1.028)], color=[0.66, 0.67, 0.69])
        self.part("body", "mudguard-trim", "The rubber lips of the mudguards, their inside, and the bowls of the lamps.", self.raised(mirror(lips, liner, bezel, bowls, color=BLACK)), "trim.rmat", cell=0.0075, simplify=0.0009)
        for word, s in SIDES:
            bulb: int = 0 if word == "left" else 1

            def beam_(called: str, shape: str, strength: float, far: int, tilt: float, wide: int) -> Node:
                return Node(f"{called}-{word}", (0.16, 0, 0), rot=(tilt, -QUARTER, 0), visual={"kind": "light", "params": {"light_type": "spot", "beam": shape, "intensity": strength, "range": far, "outer-angle": wide, "cast_shadows": True}})

            glow: Shape = union(tube("x", 0.050, 0.012), *[ring("x", 0.012 + 0.013 * i, 0.0045, (0.005, 0, 0)) for i in range(3)])
            self.lit("body", f"headlamp-{word}", "What shines in a headlamp.", glow, "lamp-white.rmat", self.up((3.208, 1.198, s * 1.028)), (1.0, 0.95, 0.86), 1.0, "low", bulb, "headlamp", light=beam_("headlamp-beam", "dipped", 3.6, 50, -0.030, 50))
            self.lit("body", f"headlamp-high-{word}", "", glow, "lamp-white.rmat", self.up((3.208, 1.198, s * 0.838)), (1.0, 0.95, 0.86), 1.0, "high", bulb, "headlamp", light=beam_("headlamp-high-beam", "full", 4.2, 130, -0.006, 40))
            self.lit("body", f"daylight-{word}", "Position lamp below the headlamps.", box((0.012, 0.016, 0.345), round_=0.003), "lamp-white.rmat", self.up((3.262, 1.092, s * 0.933)), (1.0, 0.98, 0.95), 0.5, "side", bulb, "daylight")
            self.lit("body", f"indicator-front-{word}", "Front indicator, beside the headlamps.", box((0.014, 0.142, 0.018), round_=0.003), "lamp-amber.rmat", self.up((3.266, 1.205, s * 1.134)), (1.0, 0.20, 0.010), 0.7, word, 0, "indicator-front")
            self.part("body", f"headlamp-lens-{word}", "The clear cover of the front lamps.", box((0.007, 0.217, 0.422), round_=0.003), "lens.rmat", self.up((3.2915, 1.180, s * 0.940)), 0.0035, 0.0003, sharp=False, crease=30, file="headlamp-lens", rot=(0.0, 0.0, 0.0))

        # the engine as far as one sees it
        self.alike("body", "engine", "The engine with its turbo, fan and pipes: seen with the bonnet open, and from below.", union(
            box((1.02, 0.46, 0.46), (2.32, 1.18, 0), round_=0.03), box((1.00, 0.14, 0.30), (2.32, 1.47, 0), round_=0.03, color=[0.10, 0.10, 0.105]), box((0.90, 0.10, 0.34), (2.32, 0.995, 0), round_=0.03, color=[0.07, 0.07, 0.075]), box((0.27, 0.20, 0.34), (2.005, 0.94, 0), round_=0.04, color=[0.07, 0.07, 0.075]),
            *[capsule((1.92 + 0.16 * i, 1.35, 0.20), (1.92 + 0.16 * i, 1.30, 0.33), 0.030) for i in range(6)], capsule((1.90, 1.30, 0.34), (2.74, 1.30, 0.34), 0.040, color=[0.20, 0.13, 0.09]),
            tube("x", 0.095, 0.10, (2.36, 1.42, 0.42), round_=0.02), tube("x", 0.075, 0.12, (2.48, 1.42, 0.42), round_=0.02, color=[0.20, 0.13, 0.09]), capsule((2.28, 1.44, 0.42), (1.80, 1.62, 0.42), 0.050, color=[0.03, 0.03, 0.032]),
            tube("x", 0.27, 0.03, (2.96, 1.32, 0), color=[0.03, 0.03, 0.032]), tube("x", 0.06, 0.18, (2.90, 1.32, 0)), box((0.10, 0.62, 0.92), (3.09, 1.36, 0), round_=0.02, color=[0.04, 0.04, 0.042]),
            capsule((1.80, 1.12, 0), (0.86, 1.02, 0), 0.19), color=[0.36, 0.36, 0.37]), "metal.rmat", cell=0.014, simplify=0.0010)

    # --- below ---

    def frame(self, front: float, back: float, more: list[Shape]) -> None:
        """Two rails with their cross members; @more is what is welded on."""
        length: float = front - back
        middle: float = (front + back) / 2
        rails: Shape = mirror(cut(box((length, 0.27, 0.085), (middle, 0.985, 0.4175)), box((length + 0.1, 0.250, 0.075), (middle, 0.985, 0.4075))))
        cross: list[Shape] = [union(box((0.10, 0.20, 0.76), (x, 0.985, 0)), color=IRON) for x in (front - 0.10, -2.00, -3.25)] + [union(box((0.10, 0.12, 0.76), (-0.35, 1.025, 0)), color=IRON)]
        rivets: Shape = mirror(*[tube("z", 0.011, 0.012, (x, 0.985 + y, 0.463), color=[0.13, 0.13, 0.135]) for x in (front - 0.10, 1.05, 0.95, -0.35, -2.00, -3.25) for y in (-0.07, 0.07)])
        self.part(self.name, "body", "The ladder frame: everything else stands on it.", self.raised(union(rails, *cross, rivets, *more, color=IRON)), "paint-dark.rmat", (0.0, 0.0, 0.0), cell=0.012, simplify=0.0009)

    def under(self) -> None:
        """What hangs on the frame between the wheels: tanks, steps, the transfer case."""
        steps: Shape = mirror(
            *[box((0.80, 0.022, 0.250), (0.86, y, z), round_=0.006) for y, z in ((0.560, 1.100), (0.860, 1.075))],
            *[cut(box((0.026, 0.68, 0.30), (x, 0.850, 1.070), round_=0.006), box((0.05, 0.22, 0.20), (x, 0.710, 1.080), round_=0.03), box((0.05, 0.22, 0.20), (x, 1.010, 1.080), round_=0.03)) for x in (0.460, 1.260)],
            box((0.80, 0.62, 0.016), (0.86, 0.860, 0.925)), *[box((0.07, 0.07, 0.50), (x, 1.03, 0.70)) for x in (0.56, 1.16)],
            *[box((0.012, 0.012, 0.230), (0.52 + 0.062 * i, y + 0.013, z), round_=0.003, color=[0.10, 0.10, 0.105]) for i in range(12) for y, z in ((0.560, 1.100), (0.860, 1.075))], color=[0.045, 0.045, 0.048])
        self.alike("body", "steps", "The steps below the doors.", steps, "trim.rmat", cell=0.009, simplify=0.0008)
        tank: Shape = union(cut(box((0.88, 0.54, 0.60), (-0.070, 0.835, 0.880), round_=0.075), *[box((0.012, 0.8, 0.8), (x, 0.835, 0.880)) for x in ()]),
                            tube("y", 0.052, 0.05, (0.20, 1.115, 1.02), round_=0.010, color=[0.12, 0.12, 0.125]), color=TIN)
        self.alike("body", "fuel-tank", "The fuel tank on the right side, with its cap.", tank, "metal.rmat", cell=0.011, simplify=0.0006)
        straps: Shape = union(*[cut(box((0.050, 0.556, 0.616), (x, 0.835, 0.880), round_=0.080), box((0.2, 0.540, 0.600), (x, 0.835, 0.880), round_=0.075)) for x in (-0.33, 0.19)],
                              *[box((0.07, 0.10, 0.62), (x, 0.545, 0.72)) for x in (-0.33, 0.19)],
                              # the box of the batteries on the left, and two tanks of air below it
                              union(box((0.84, 0.34, 0.52), (-0.080, 0.950, -0.900), round_=0.03), box((0.80, 0.02, 0.54), (-0.080, 1.110, -0.905), round_=0.006), *[box((0.04, 0.09, 0.02), (x, 1.02, -1.165), round_=0.006, color=[0.14, 0.14, 0.145]) for x in (-0.34, 0.18)]),
                              *[box((0.05, 0.30, 0.50), (x, 0.74, -0.72)) for x in (-0.36, 0.20)], color=[0.045, 0.045, 0.048])
        self.alike("body", "chassis-trim", "Straps of the tank, the box of the batteries on the left.", straps, "trim.rmat", cell=0.009, simplify=0.0008)
        air: Shape = union(*[union(tube("x", 0.115, 0.80, (-0.080, 0.645, z), round_=0.045), *[tube("x", 0.119, 0.03, (x, 0.645, z), color=[0.10, 0.10, 0.105]) for x in (-0.34, 0.18)]) for z in (-1.030, -0.775)], color=IRON)
        self.alike("body", "air-tanks", "Two tanks of air for the brakes.", air, "metal.rmat", cell=0.009, simplify=0.0006)

    def breathing(self, x: float, right: float, left: float) -> None:
        """The exhaust stack behind the cab on the right, the filter on the left."""
        shield: Shape = cut(tube("y", 0.118, 0.80, (x, 1.86, right)), tube("y", 0.108, 0.9, (x, 1.86, right)), *[box((0.4, 0.018, 0.10), (x, 1.55 + 0.062 * i, right), round_=0.008) for i in range(11)])
        pipe: Shape = cut(union(
            tube("y", 0.092, 1.02, (x, 1.85, right), round_=0.03, color=[0.20, 0.19, 0.185]), capsule((x, 2.30, right), (x, 2.92, right), 0.056), capsule((x, 2.92, right), (x - 0.10, 3.04, right), 0.056),
            capsule((x, 1.40, right), (x, 1.06, right), 0.050, color=[0.20, 0.19, 0.185]), capsule((x, 1.06, right), (x + 0.35, 1.06, 0.56), 0.050, color=[0.20, 0.19, 0.185]), color=[0.62, 0.62, 0.63]),
            capsule((x - 0.045, 2.974, right), (x - 0.30, 3.28, right), 0.042), union(plane(0, -1, 0, -3.055)))
        node: Node = self.alike("body", "exhaust-pipe", "The stack behind the cab.", pipe, "metal.rmat", cell=0.0062, simplify=0.0004)
        node.add(Node("exhaust", self.up((x - 0.112, 3.056, right)), (0, 0, math.pi - math.atan2(0.12, 0.10)), note="the open end; gas leaves along +X of this node").add(gas()))
        self.alike("exhaust-pipe", "exhaust-shield", "What keeps hands off the hot silencer, and its holders.", union(shield, *[box((0.05, 0.03, 0.60), (x, y, right - 0.30)) for y in (1.36, 1.24)], *[box((0.05, 0.98 if s else 0.20, 0.05), (x, 1.24 if s else 1.24, right - 0.58)) for s in (0,)], color=[0.050, 0.050, 0.053]), "trim.rmat", cell=0.0075, simplify=0.0008)
        filter_: Shape = union(tube("y", 0.155, 0.56, (x, 1.60, left), round_=0.035), *[tube("y", 0.160, 0.022, (x, y, left), round_=0.006) for y in (1.42, 1.78)], capsule((x, 1.86, left), (x, 2.72, left), 0.066), *[tube("y", 0.073, 0.03, (x, y, left), round_=0.006) for y in (1.96, 2.55)],
                               tube("y", 0.115, 0.13, (x, 2.79, left), round_=0.030), tube("y", 0.128, 0.018, (x, 2.80, left), round_=0.006),
                               box((0.05, 0.03, 0.62), (x, 1.36, left + 0.30)), box((0.05, 0.20, 0.05), (x, 1.24, left + 0.58)), color=[0.032, 0.032, 0.034])
        self.alike("body", "air-filter", "The filter of the engine with its intake above the roof.", filter_, "trim.rmat", cell=0.0095, simplify=0.0007)

    # --- axles ---

    def axle(self, row: str, x: float, y: float, track: float, diff: float, up_: float, down: float, inner: float, steers: bool, drives: bool, seat: float, pack: float = 0.0, seat_behind: float = 0.0, straight: bool = False) -> None:
        """A solid axle about its middle. @inner is how far out its tube goes, @seat where springs or beams stand on it, @pack how thick the leaves are that its bolts hold.
        With @seat_behind an arm goes on that far behind it and carries a bag of air."""
        middle: Point3 = (x, y, 0.0)
        nose: float = -1.0 if steers else 1.0    # where the shaft comes from
        steel: list[float] = [0.085, 0.085, 0.090]
        parts: list[Shape] = []
        if drives:
            parts += [union(cone((x, y, diff), (x, y, inner), 0.105, 0.068), cone((x, y, diff), (x, y, -inner), 0.105, 0.068), smooth=0.02),
                      union(tube("x", 0.205, 0.20, (x, y, diff), round_=0.05), sphere(0.185, (x - nose * 0.05, y, diff)), tube("x", 0.075, 0.42, (x + nose * 0.16, y + 0.03, diff)), smooth=0.03),
                      *spokes_at((x + nose * 0.075, y, diff), 0.180, 10, 0.012)]
        elif straight:
            parts.append(tube("z", 0.062, 2 * inner, middle))
        else:
            # a forged beam that goes down between the wheels
            parts += [beam((x, y, inner), (x, y - 0.075, inner - 0.22), 0.105, 0.09, 0.012, more=0.04) | {}, beam((x, y, -inner), (x, y - 0.075, -inner + 0.22), 0.105, 0.09, 0.012, more=0.04), box((0.10, 0.115, 2 * inner - 0.42), (x, y - 0.080, 0), round_=0.015)]
        if steers:
            parts += [mirror(tube("y", 0.055, 0.26, (x, y, inner + 0.015), round_=0.012)), capsule((x - 0.24, y - 0.075, -inner), (x - 0.24, y - 0.075, inner), 0.024, color=[0.16, 0.16, 0.165]),
                      mirror(beam((x - 0.24, y - 0.075, inner), (x, y - 0.075, inner + 0.03), 0.04, 0.06, 0.01))]
        else:
            parts += [mirror(tube("z", 0.115, 0.05, (x, y, inner - 0.02), round_=0.01))]
        parts.append(mirror(box((0.17, 0.045, 0.13), (x, y + 0.080, seat), round_=0.008), *[capsule((x + dx, y + 0.09 + pack, seat + dz), (x + dx, y - 0.10, seat + dz), 0.011) for dx in (-0.066, 0.066) for dz in (-0.054, 0.054)], box((0.18, 0.03, 0.14), (x, y - 0.095 if drives else y - 0.072 if straight else y - 0.145, seat), round_=0.006)))
        if seat_behind > 0:
            low: float = y - 0.105 if drives else y + 0.080
            parts.append(mirror(box((seat_behind + 0.10, 0.040, 0.080), (x - seat_behind / 2 - 0.02, low, seat), round_=0.008), box((0.20, 0.020, 0.20), (x - seat_behind, low + 0.022, seat), round_=0.008)))
        self.part("body", f"axle-{row}", f"The {row if row != '2' else 'middle'} axle about its middle: it goes up and down and leans about X with its wheels.", union(*parts, color=steel), "metal.rmat", middle, 0.0115, 0.0010, sharp=False)
        self.fixed.append(f"  - {{node: axle-{row}, at: {flow(list(middle))}, hubs: [hub-{row}-left, hub-{row}-right], up: {number(up_)}, down: {number(down)}}}")

    # the springs stand beside the rails, so that they have room to bend
    SPRING_Z: float = 0.505
    PAD: float = 0.1025

    def hangers(self, x: float, hangs: float, half: float) -> Shape:
        """What holds the two eyes of a pack of leaves on each side, for the frame: a roof over the eye and a cheek outside."""
        z: float = self.SPRING_Z
        return mirror(*[union(box((0.090, 0.024, z - 0.385), (x + d, hangs + 0.056, (z + 0.500) / 2), round_=0.004), box((0.080, 0.120, 0.012), (x + d, hangs + 0.008, z + 0.059), round_=0.004),
                              tube("z", 0.016, 0.014, (x + d, hangs, z + 0.069), color=[0.13, 0.13, 0.135])) for d in (half, -half)])

    def leaves(self, row: str, x: float, y: float, half: float, count: int, hangs: float) -> None:
        """Leaf springs of an axle at @y about the line of their eyes, @hangs above the ground of the measured frame.
        They stand on the pads of the axle: scaled along Y they bend as it moves."""
        top: float = hangs + self.lift
        pad: float = y + self.PAD
        sag: float = top - pad - 0.015 * count
        r: float = (sag * sag + half * half) / (2 * sag)
        blades: list[Shape] = []
        for i in range(count):
            # the lower, the shorter
            long: float = half * (1.0 - 0.80 * i / count)
            blades.append(both(cut(tube("z", r + 0.015 * (i + 1), 0.080, (0, r - sag, 0)), tube("z", r + 0.015 * i + 0.002, 0.2, (0, r - sag, 0))), box((2 * long, 0.6, 0.2), (0, -0.2, 0))))
        for word, s in SIDES:
            at: Point3 = (x, top, s * self.SPRING_Z)
            self.part("body", f"spring-{row}-{word}", "A pack of leaves about the line of its eyes; scaled along Y it bends.", union(*blades, *[tube("z", 0.032, 0.084, (dx, 0.004, 0)) for dx in (half, -half)], color=[0.10, 0.10, 0.105]), "metal.rmat", at, 0.0065, 0.0008, sharp=False, file="spring", rot=(0.0, 0.0, 0.0))
            self.follow.append(f"  - {{node: spring-{row}-{word}, on: body, from: {flow(list(at))}, to-node: axle-{row}, to: {flow([x, pad, at[2]])}, length: {number(top - pad)}}}")

    def shaft(self, name: str, parent: str, a: Point3, to: str, b: Point3, radius: float = 0.045) -> None:
        """A shaft between two joints that turns with the wheels."""
        way, long = along(a, b)
        joint: Any = lambda x_: union(box((0.09, 0.115, 0.050), (x_, 0, 0), round_=0.010), box((0.09, 0.050, 0.115), (x_ + 0.020, 0, 0), round_=0.010))
        self.part(parent, name, "A shaft about its joint at one end; it turns about its own X, which points at the other.", union(tube("x", radius, long - 0.12, (long / 2, 0, 0)), tube("x", radius * 1.25, 0.16, (0.22, 0, 0), round_=0.008), joint(0.0), joint(long - 0.02), color=[0.14, 0.14, 0.145]),
                  "metal.rmat", a, 0.008, 0.0006, sharp=False, rot=aim(way, (0.0, 0.0, 1.0)))
        self.follow.append(f"  - {{node: {name}, on: {parent}, from: {flow(list(a))}, to-node: {to}, to: {flow(list(b))}, length: {number(long)}, aims: true, turns: true}}")

    def bogie(self, x2: float, x3: float, y: float, z: float, up_: float) -> None:
        """Two walking beams: each goes from one axle to the other, and a block of rubber on its middle carries the frame."""
        long: float = x2 - x3
        middle: float = (x2 + x3) / 2
        rest: float = 0.86 + self.lift - (y - 0.02 + 0.115)
        for word, s in SIDES:
            foot: Point3 = (x3, y - 0.02, s * z)
            self.part("axle-rear", f"beam-{word}", "A walking beam about its end on the rear axle; +X points at its other end.", union(
                prism([(-0.09, -0.055), (0.0, -0.085), (long * 0.5, -0.125), (long, -0.085), (long + 0.09, -0.055), (long + 0.09, 0.055), (long * 0.5 + 0.20, 0.115), (long * 0.5 - 0.20, 0.115), (-0.09, 0.055)], -0.055, 0.055, 0.012),
                *[tube("z", 0.080, 0.15, (x_, 0, 0), round_=0.012, color=[0.11, 0.11, 0.115]) for x_ in (0.0, long)], tube("z", 0.090, 0.16, (long / 2, -0.01, 0), round_=0.012, color=[0.13, 0.13, 0.135]), color=[0.085, 0.085, 0.090]),
                "metal.rmat", foot, 0.010, 0.0008, rot=(0.0, 0.0, 0.0), file="beam")
            self.follow.append(f"  - {{node: beam-{word}, on: axle-rear, from: {flow(list(foot))}, to-node: axle-2, to: {flow([x2, y - 0.02, s * z])}, length: {number(long)}, aims: true}}")
            top: Point3 = (middle, 0.86 + self.lift, s * z)
            self.part("body", f"spring-bogie-{word}", "A block of rubber and steel plates about its upper side; scaled along Y it gives.", union(
                *[box((0.30, rest / 5 * 0.86, 0.115), (0, -rest * (2 * i + 1) / 10, 0), round_=0.010, color=[0.020, 0.020, 0.021]) for i in range(5)], *[box((0.32, 0.010, 0.125), (0, -rest * i / 5, 0), color=[0.10, 0.10, 0.105]) for i in range(6)]),
                "metal.rmat", top, 0.0065, 0.0008, file="spring-bogie", rot=(0.0, 0.0, 0.0))
            self.follow.append(f"  - {{node: spring-bogie-{word}, on: body, from: {flow(list(top))}, to-node: beam-{word}, to: {flow([middle, y - 0.02 + 0.115, s * z])}, length: {number(rest)}}}")

    def bogie_seat(self, middle: float, z: float) -> Shape:
        """What the blocks of the bogie push on, for the frame."""
        return mirror(box((0.36, 0.030, z - 0.38), (middle, 0.875, (z + 0.46) / 2), round_=0.006), prism([(middle - 0.16, 0.875), (middle + 0.16, 0.875), (middle + 0.10, 1.09), (middle - 0.10, 1.09)], 0.455, 0.475),
                      *[prism([(middle + d - 0.007, 0.875), (middle + d + 0.007, 0.875), (middle + d + 0.007, 1.06), (middle + d - 0.007, 1.06)], 0.46, 0.60) for d in (-0.12, 0.12)])

    def wheels(self, row: str, x: float, y: float, z: float, tire_mesh: str, rim_mesh: str, rim_material: str, drum: str) -> None:
        for word, s in SIDES:
            where: str = f"{row}-{word}"
            at: Point3 = (x, y, s * z)
            turned_: Any = None if s > 0 else (0, math.pi, 0)
            hub: Node = self.add(self.name, Node(f"hub-{where}", at))
            hub.add(Node(f"wheel-{where}", at).add(Node(f"rim-{where}", at, turned_, mesh=rim_mesh, material=rim_material), Node(f"tire-{where}", at, turned_, mesh=tire_mesh, material="vehicles/common/rubber.rmat"),
                                                 Node(f"brake-drum-{where}", at, turned_, mesh=drum, material="vehicles/common/metal.rmat")))

    # --- the ends ---

    def rear_lamps(self, x: float, y: float, z: float, wide: float) -> None:
        """A bar of lamps on each side of the end of the frame."""
        cells: list[tuple[str, str, float, str, tuple[float, float, float], float, str]] = [
            ("indicator-rear", "lamp-amber.rmat", 0.36, "", (1.0, 0.20, 0.010), 0.7, ""), ("tail-lamp", "lamp-red.rmat", 0.12, "side", (1.0, 0.02, 0.008), 0.35, "side"),
            ("brake-lamp", "lamp-red.rmat", -0.12, "brake", (1.0, 0.02, 0.008), 1.0, "brake"), ("reversing-lamp", "lamp-white.rmat", -0.36, "reverse", (1.0, 0.95, 0.88), 0.6, "reverse")]
        house: Shape = cut(box((0.075, 0.145, wide), round_=0.014), *[box((0.05, 0.115, wide * 0.215), (-0.040, 0, wide * k), round_=0.008) for k in (0.36, 0.12, -0.12, -0.36)], color=BLACK)
        for word, s in SIDES:
            self.part("body", f"tail-lamp-housing-{word}", "The housing of the rear lamps.", house, "trim.rmat", (x, y, s * z), 0.005, 0.0006, sharp=False, crease=30, file="tail-lamp-housing", rot=(0.0, 0.0, 0.0))
            side: int = 0 if word == "left" else 1
            for name, material_, k, loads, tint, glow, _ in cells:
                # the housing of the left side is the same one: what is outside on the right is inside there
                self.lit("body", f"{name}-{word}", "What shines in one of the rear lamps.", box((0.020, 0.112, wide * 0.207), round_=0.005), material_, (x - 0.030, y, s * z + s * wide * k), tint, glow, loads or word, (2 + side) if loads == "side" else (1 if not loads else side), "tail-lamp")


def truck_steering_wheel() -> Shape:
    """Round Y, which points at the driver; +X is up."""
    dark: list[float] = [0.03, 0.03, 0.032]
    pad: Shape = union(box((0.15, 0.045, 0.17), (-0.01, -0.020, 0), round_=0.022), tube("y", 0.036, 0.012, (-0.005, 0.004, 0), round_=0.004, color=[0.20, 0.20, 0.21]))
    arms: list[Shape] = [mirror(cone((0.015, -0.022, 0.06), (0.045, -0.002, 0.212), 0.016, 0.012), cone((-0.05, -0.022, 0.05), (-0.180, -0.002, 0.120), 0.014, 0.011))]
    return union(union(ring("y", 0.220, 0.0155), pad, *arms, smooth=0.018), tube("y", 0.034, 0.07, (0, -0.060, 0), round_=0.01), color=dark)


def frustum(radius: float, radius2: float, height: float, at: float) -> Shape:
    """A cone with flat ends round Z about @at: @radius at its lower end, @radius2 at the one toward +Z."""
    return make("cone", radius=float(radius), radius2=float(radius2), height=float(height), loc=(0, 0, at), rot=(QUARTER, 0, 0))


def spokes_at(at: Point3, radius: float, count: int, bolt: float) -> list[Shape]:
    """Heads of bolts in a circle round X."""
    return [tube("x", bolt, 0.030, (at[0], at[1] + radius * math.cos(2 * math.pi * i / count), at[2] + radius * math.sin(2 * math.pi * i / count))) for i in range(count)]


def truck_rim(rim: float, wide: float, face: float, hub: float, stands: float, nuts: float, twin: float = 0.0) -> Shape:
    """A pressed steel wheel round Z, its outer side toward +Z: @face is where its plate is bolted on, @hub and @stands how thick the hub is and how far
    it comes out. Of two wheels side by side the plates meet in the middle."""
    parts: list[Shape] = []
    for middle in ((twin / 2, -twin / 2) if twin else (0.0,)):
        parts.append(cut(tube("z", rim, wide, (0, 0, middle), round_=0.008), tube("z", rim - 0.020, wide * 1.5, (0, 0, middle))))
        parts += [ring("z", rim + 0.002, 0.014, (0, 0, middle + s * (wide / 2 - 0.006))) for s in (1, -1)]
    # the plate: flat where the nuts are, then a cone to the well of the rim
    out: float = 0.045 if not twin else 0.075
    dish: Shape = both(cut(frustum(nuts + 0.030, rim + 0.030, 2 * out, face + out - 0.009), frustum(nuts + 0.030, rim + 0.030, 2 * out, face + out + 0.009)), tube("z", rim - 0.004, 1.0)) if twin else both(cut(frustum(rim + 0.030, nuts + 0.030, 2 * out, face - out + 0.009), frustum(rim + 0.030, nuts + 0.030, 2 * out, face - out - 0.009)), tube("z", rim - 0.004, 1.0))
    holes: list[Shape] = spokes(8, lambda: tube("z", 0.021, 0.4, ((rim + nuts) / 2 + 0.010, 0, face)))
    bolts: list[Shape] = spokes(10, lambda: union(tube("z", 0.0165, 0.034, (nuts, 0, face + 0.018), round_=0.004), tube("z", 0.0085, 0.060, (nuts, 0, face + 0.026)), color=[0.30, 0.30, 0.31]))
    cap: Shape = union(tube("z", hub, stands, (0, 0, face + stands / 2), round_=0.016), tube("z", hub * 0.62, 0.035, (0, 0, face + stands + 0.006), round_=0.010), smooth=0.008, color=[0.12, 0.12, 0.125])
    heads: list[Shape] = spokes(8, lambda: tube("z", 0.0085, 0.014, (hub * 0.80, 0, face + stands + 0.004), color=[0.28, 0.28, 0.29]))
    return union(*parts, cut(dish, *holes, smooth=0.004), *bolts, cap, *heads, color=[0.62, 0.62, 0.63])


def brake_drum(radius: float, at: float, wide: float) -> Shape:
    return union(cut(tube("z", radius, wide, (0, 0, at), round_=0.012), tube("z", radius - 0.030, wide, (0, 0, at - 0.03))), *[tube("z", radius + 0.004, 0.010, (0, 0, at + wide * k)) for k in (-0.30, -0.10, 0.10, 0.30)], tube("z", radius * 0.55, 0.05, (0, 0, at - wide * 0.4)), color=[0.17, 0.155, 0.145])


def off_road_tire(radius: float, wide: float, rim: float, tread: float) -> Shape:
    """A tall tire with blocks for mud, round Z: its section is nearly round."""
    half: float = wide / 2
    base: float = radius - tread
    bulge: float = half - 0.004
    carcass: Shape = cut(union(ring("z", base - bulge, bulge), tube("z", base, wide * 0.74, round_=0.050), smooth=0.05), tube("z", rim - 0.004, wide * 2))
    levels: int = 2
    step: float = radius * math.pi / 2 / 2 ** levels
    deep: float = tread + 0.030

    def lump(size: Any, along_: float, z: float, turn: float = 0.0, lean: float = 0.0) -> Shape:
        return union(box(size, (radius - deep / 2, 0, z), rot=(turn, lean, 0), round_=0.005), rot=(0, 0, along_ / radius))

    # bars from both shoulders, those of one side between those of the other; they meet in a
    # zigzag round the middle. Each stands where the fold mirrors it, so it is whole
    blocks: list[Shape] = []
    bar: float = step * 0.29
    long: float = half + 0.018
    for s, places in ((1, (0.0, 0.5, -0.5)), (-1, (0.25, -0.25))):
        for place in places:
            blocks.append(lump((deep, bar, long), place * step, s * (half - long / 2)))
            # each goes on down the side
            blocks.append(union(box((0.110, bar, 0.026), (radius - 0.070, 0, s * (half - 0.019)), rot=(0, -s * 0.34, 0), round_=0.005), rot=(0, 0, place * step / radius)))
    crown: Shape = both(tube("z", radius, wide, round_=0.020), fold(levels, union(*blocks)))
    # what guards the rim
    ribs: Shape = mirror(ring("z", rim + 0.026, 0.024, (0, 0, half * 0.62)))
    return cut(union(union(carcass, ribs, smooth=0.012), crown), tube("z", rim - 0.004, wide * 2), color=[0.017, 0.017, 0.018])


def road_tire(radius: float, wide: float, rim: float, tread: float) -> Shape:
    """A tire of a truck for the road, round Z: ribs and blocks, a flat crown."""
    levels: int = 3
    step: float = radius * math.pi / 2 / 2 ** levels
    solid: Shape = tube("z", radius, wide * 0.985, round_=0.026)
    side: Shape = union(ring("z", radius - 0.112, 0.090, (0, 0, wide / 2 - 0.090)), ring("z", radius - 0.112, 0.090, (0, 0, -wide / 2 + 0.090)), tube("z", radius - 0.022, wide - 0.18))
    body: Shape = union(both(solid, tube("z", radius, wide * 0.90, round_=0.012)), side, smooth=0.02)
    cuts: list[Shape] = [tube("z", rim - 0.004, wide * 2)]
    for z in (0.105, 0.30):
        cuts.append(mirror(cut(tube("z", radius + 0.02, 0.012, (0, 0, wide * z)), tube("z", radius - tread, 0.02, (0, 0, wide * z)))))
    block: Shape = union(box((tread * 2.0, 0.008, wide * 0.17), (radius, 0, wide * 0.395), rot=(0.12, 0, 0)), box((tread * 1.2, 0.005, wide * 0.17), (radius, step * 0.3, wide * 0.20), rot=(0.45, 0, 0)))
    cuts.append(mirror(fold(levels, block)))
    ribs: Shape = mirror(ring("z", rim + 0.022, 0.010, (0, 0, wide * 0.42)), ring("z", radius - 0.112, 0.0045, (0, 0, wide * 0.5)))
    return union(cut(body, *cuts), ribs, color=[0.017, 0.017, 0.018])


def twin_tires(one: Shape, apart: float) -> Shape:
    return union(union(one, loc=(0, 0, apart / 2)), union(one, loc=(0, 0, -apart / 2)))


TRUCK_BOXES: list[tuple[Any, Any, float]] = [((1.90, 0.75, 1.50), (2.42, 1.55, 0.0), 0.0), ((1.60, 1.56, 2.18), (0.70, 2.02, 0.0), 0.0)]


def finish_truck(m: Truck, boxes: list[tuple[Any, Any, float]], winch: str = "") -> Machine:
    """What each truck has at its root, and its files."""
    dress_glass(m.root)
    m.root.components += [{"type": "motor-vehicle3d", "props": {"vehicle-path": m.name}}, {"type": "car-leaks3d"}]
    m.extra = ["axles:"] + m.fixed + ["stretched:"] + m.follow + ([winch] if winch else [])
    m.finish(TRUCK_FRAME, [(size, m.up(at), turn) for size, at, turn in TRUCK_BOXES] + boxes, m.mass)
    return m


def coupling_point(m: Machine, parent: str, name: str, at: Point3, note: str) -> None:
    """Where something else is hung on: +X is ahead, +Y up."""
    m.add(parent, Node(name, at, (0.0, 0.0, 0.0), note=note))


def truck6x6(out: Writer) -> Truck:
    """An all-wheel truck: big single tires, a flatbed, winch, spare wheel."""
    m: Truck = Truck(out, 8, "truck6x6", "An off-road truck with six driven wheels: bonnet, flatbed with sides, winch, spare wheel. 7.6 m long, 2.5 m wide, axles at 2.40, -1.30 and -2.70 m, tires 14.00R20.",
                     10000, (0.62, 1.22, 0.0), 0.0)
    hub_y: float = 0.612
    trim: str = "trim.rmat"
    rows: tuple[tuple[str, float], ...] = (("front", 2.40), ("2", -1.30), ("rear", -2.70))
    winch_at: Point3 = (3.475, 1.105, 0.0)
    welded: list[Shape] = [m.bogie_seat(-2.0, 0.64),
                           # hangers of the front springs, the end member with its jaw
                           m.hangers(2.40, 0.960, 0.62),
                           box((0.05, 0.30, 0.92), (-3.965, 0.985, 0)), mirror(box((0.05, 0.10, 0.62), (-3.965, 0.985, 0.76), round_=0.006)),
                           # the transfer case and its holders
                           box((0.42, 0.36, 0.44), (0.42, 0.800, 0.05), round_=0.06, color=[0.15, 0.15, 0.155]), box((0.12, 0.06, 0.80), (0.42, 0.975, 0)),
                           # what holds the spare wheel
                           box((0.10, 0.34, 0.12), (-0.33, 1.25, 0), round_=0.01), *[beam((-0.44, 1.12, s * 0.38), (-0.44, 1.78, s * 0.10), 0.05, 0.05) for s in (1, -1)]]
    m.frame(3.40, -3.95, welded)
    m.cab()
    m.nose((2.40, 0.665, 0.800))
    m.under()
    m.breathing(-0.300, 0.900, -0.900)

    # bumper, bow, winch
    steel: list[float] = [0.050, 0.050, 0.054]
    bar: Shape = union(box((0.17, 0.30, 1.50), (3.475, 0.875, 0), round_=0.018), mirror(beam((3.475, 0.875, 0.70), (3.330, 0.875, 1.235), 0.30, 0.15, 0.018), beam((3.38, 0.985, 0.4175), (3.44, 0.985, 0.4175), 0.20, 0.07)),
                       smooth=0.015)
    bar = cut(bar, box((0.10, 0.105, 0.54), (3.550, 0.915, 0), round_=0.012), mirror(box((0.05, 0.06, 0.16), (3.572, 0.80, 0.52), round_=0.008)))
    guard: Shape = union(mirror(capsule((3.50, 1.02, 0.60), (3.46, 1.62, 0.55), 0.027), capsule((3.46, 1.62, 0.55), (3.45, 1.66, 0.49), 0.027), box((0.10, 0.02, 0.12), (3.50, 1.040, 0.60))), capsule((3.45, 1.66, 0.49), (3.45, 1.66, -0.49), 0.027), capsule((3.475, 1.36, 0.57), (3.475, 1.36, -0.57), 0.020))
    shackles: Shape = mirror(box((0.10, 0.11, 0.032), (3.605, 0.885, 0.44), round_=0.008), ring("y", 0.042, 0.013, (3.665, 0.885, 0.44), color=[0.42, 0.05, 0.03]))
    m.part("body", "bumper-front", "The steel bumper with its bow and shackles.", union(bar, guard, shackles, color=steel), "paint-dark.rmat", (3.40, 0.90, 0.0), 0.0095, 0.0007)
    m.part("bumper-front", "winch-frame", "The motor and the gearbox of the winch, and its fairlead.", union(
        mirror(box((0.17, 0.20, 0.13), (3.475, 1.125, 0.315), round_=0.03), tube("z", 0.055, 0.07, (3.475, 1.125, 0.405), round_=0.01)), mirror(tube("y", 0.018, 0.12, (3.572, 0.915, 0.235), color=[0.30, 0.30, 0.31])), *[tube("z", 0.016, 0.46, (3.574, 0.915 + d, 0), color=[0.30, 0.30, 0.31]) for d in (0.046, -0.046)],
        mirror(box((0.018, 0.15, 0.030), (3.566, 0.915, 0.268), round_=0.005)), color=[0.060, 0.060, 0.064]), trim, (3.475, 1.10, 0.0), 0.0065, 0.0006)
    rope: list[float] = [0.33, 0.32, 0.31]
    m.part("bumper-front", "winch-drum", "The drum of the winch with its rope, round Z.", union(tube("z", 0.050, 0.49), mirror(tube("z", 0.084, 0.014, (0, 0, 0.236))), *[ring("z", 0.058, 0.0088, (0, 0, -0.2112 + 0.0176 * i), color=rope) for i in range(25)], color=[0.12, 0.12, 0.125]),
           "metal.rmat", winch_at, 0.0055, 0.0010, sharp=False, rot=(0.0, 0.0, 0.0))
    lead: Point3 = (3.60, 0.915, 0.0)
    m.part("bumper-front", "winch-hook", "The hook of the winch where it rests before the fairlead; the rope leaves along -X.", union(
        capsule((-0.10, 0.0, 0), (-0.03, 0.0, 0), 0.009, color=rope), box((0.07, 0.045, 0.036), (-0.01, 0, 0), round_=0.010), both(ring("z", 0.038, 0.0125, (0.062, -0.026, 0)), union(plane(0, 1, 0, 0.0), plane(1, 0, 0, 0.058))), color=[0.50, 0.06, 0.03]),
           "metal.rmat", (3.66, 0.915, 0.0), 0.0050, 0.0003, sharp=False, rot=(0.0, 0.0, 0.0))
    coupling_point(m, "bumper-front", "winch-fairlead", lead, "where the rope of the winch comes out")

    # the spare wheel stands behind the cab
    spare: Node = m.add("body", Node("spare-wheel", (-0.235, 1.80, 0.0), (0, QUARTER, 0), note="falls off by itself"))
    spare.add(Node("spare-rim", (0, 0, 0), (0, 0, 0), mesh="vehicles/truck6x6/rim.mesh.yaml", material="vehicles/common/rim-dark.rmat"), Node("spare-tire", (0, 0, 0), (0, 0, 0.11), mesh="vehicles/truck6x6/tire.mesh.yaml", material="vehicles/common/rubber.rmat"))

    flatbed(m, -0.60, -4.02, 1.56)
    m.rear_lamps(-4.045, 0.985, 0.860, 0.42)
    # a jaw with a pin, for the eye of a drawbar
    m.part("body", "hitch", "The jaw for the eye of a drawbar; its pin comes from above.", union(
        cut(box((0.20, 0.17, 0.26), (-4.075, 0.900, 0), round_=0.02), box((0.24, 0.075, 0.30), (-4.12, 0.900, 0), round_=0.01)), mirror(beam((-4.14, 0.900, 0.10), (-4.24, 0.900, 0.165), 0.16, 0.025)), tube("y", 0.024, 0.24, (-4.115, 0.930, 0), color=[0.45, 0.05, 0.03]), tube("x", 0.06, 0.10, (-3.96, 0.900, 0)),
        capsule((-4.115, 1.045, 0), (-4.115, 1.045, 0.10), 0.010, color=[0.45, 0.05, 0.03]), color=[0.055, 0.055, 0.060]), "paint-dark.rmat", (-4.115, 0.900, 0.0), 0.0065, 0.0006)
    coupling_point(m, "hitch", "hitch-point", (-4.115, 0.900, 0.0), "the middle of the pin: where the eye of a drawbar goes")

    # axles
    for row, x in rows:
        front: bool = row == "front"
        m.axle(row, x, hub_y, 2.05, 0.12 if front else 0.0, 0.11, 0.16, 0.78, front, True, m.SPRING_Z if front else 0.64, 0.015 * 5 if front else 0.0)
    m.leaves("front", 2.40, hub_y, 0.62, 5, 0.960)
    m.bogie(-1.30, -2.70, hub_y, 0.64, 0.11)
    m.shaft("prop-shaft-front", "body", (0.64, 0.78, 0.12), "axle-front", (2.40 - 0.38, hub_y + 0.03, 0.12))
    m.shaft("prop-shaft-2", "body", (0.20, 0.80, 0.0), "axle-2", (-1.30 + 0.38, hub_y + 0.03, 0.0))
    m.shaft("prop-shaft-rear", "axle-2", (-1.30 - 0.18, hub_y + 0.03, 0.0), "axle-rear", (-2.70 + 0.38, hub_y + 0.03, 0.0))
    out.shape("truck6x6", "tire", "A tire 14.00R20 with blocks for mud, round Z.", off_road_tire(0.63, 0.375, 0.254, 0.024), 0.0105, simplify=0.0010, sharp=True, crease=30, shading=3.0)
    out.shape("truck6x6", "rim", "Its wheel, the outer side toward +Z, with the reduction gear of the hub.", truck_rim(0.256, 0.272, 0.055, 0.115, 0.105, 0.1675), 0.0055, simplify=0.0004, sharp=True)
    out.shape("truck6x6", "brake-drum", "The drum of its brake.", brake_drum(0.215, -0.085, 0.16), 0.0080, simplify=0.0010, sharp=True, crease=30)
    own: str = "vehicles/truck6x6/"
    for row, x in rows:
        m.wheels(row, x, hub_y, 1.025, own + "tire.mesh.yaml", own + "rim.mesh.yaml", "vehicles/common/rim-dark.rmat", own + "brake-drum.mesh.yaml")
    return finish_truck(m, [((3.42, 0.16, 2.46), (-2.31, 1.49, 0.0), 0), ((0.06, 0.95, 2.46), (-0.63, 2.0, 0.0), 0), ((3.36, 0.46, 0.05), (-2.33, 1.80, 1.215), 0), ((3.36, 0.46, 0.05), (-2.33, 1.80, -1.215), 0), ((0.05, 0.46, 2.40), (-4.0, 1.80, 0.0), 0),
                            ((0.24, 0.30, 2.20), (3.44, 0.89, 0.0), 0)],
                        "winch: {drum: winch-drum, hook: winch-hook, fairlead: " + flow(list(lead)) + ", drum-radius: 0.067}")


def flatbed(m: Truck, front: float, back: float, floor: float, flaps: bool = True) -> None:
    """A bed with a wooden floor, a wall behind the cab and sides that fold down. @floor is the height of its upper side."""
    half: float = 1.225
    long: float = front - back
    middle: float = (front + back) / 2
    beams: Shape = union(
        mirror(box((long - 0.10, 0.30, 0.070), (middle, floor - 0.290, 0.4175), round_=0.006)), *[box((0.060, 0.090, 2 * half - 0.06), (front - 0.16 - (long - 0.32) * i / 7, floor - 0.105, 0)) for i in range(8)],
        # brackets to the frame
        mirror(*[box((0.16, 0.26, 0.012), (x, floor - 0.50, 0.468)) for x in (front - 0.10 * long, front - 0.32 * long, front - 0.56 * long, front - 0.86 * long)]),
        # holders of the flaps
        *([mirror(*[box((0.03, 0.04, 0.42), (x, floor - 0.16, 1.02)) for x in (front - 0.02, back + 0.14)])] if flaps else []), color=IRON)
    m.part("body", "bed", "What carries the bed: two long beams and eight across.", beams, "paint-dark.rmat", cell=0.0115, simplify=0.0008)
    board: list[float] = [0.120, 0.090, 0.062]
    m.part("bed", "bed-floor", "The boards of the floor.", cut(box((long - 0.06, 0.038, 2 * half - 0.09), (middle, floor - 0.019, 0)), *[mirror(box((long, 0.012, 0.006), (middle, floor, 0.076 + 0.152 * i))) for i in range(8)], color=board), "cloth.rmat", cell=0.0085, simplify=0.0008)
    frame: Shape = union(mirror(cut(box((long, 0.105, 0.050), (middle, floor - 0.040, half - 0.020), round_=0.006), *[box((0.05, 0.025, 0.1), (front - 0.32 - (long - 0.64) * i / 5, floor - 0.052, half), round_=0.01) for i in range(6)])), box((0.050, 0.105, 2 * half - 0.05), (front - 0.025, floor - 0.040, 0), round_=0.006), box((0.050, 0.105, 2 * half - 0.05), (back + 0.025, floor - 0.040, 0), round_=0.006),
                         # posts: at the corners and in the middle of each side
                         mirror(*[box((0.075, 0.47, 0.055), (x, floor + 0.235, half - 0.020), round_=0.008) for x in (back + 0.0375, middle)]))
    wall: Shape = union(cut(box((0.050, 0.96, 2 * half), (front - 0.025, floor + 0.47, 0), round_=0.010), *[box((0.030, 0.60, 0.42), (front - 0.052, floor + 0.44, -0.80 + 0.53 * i), round_=0.012) for i in range(4)], *[box((0.030, 0.60, 0.42), (front + 0.002, floor + 0.44, -0.80 + 0.53 * i), round_=0.012) for i in range(4)]),
                        # a rack above it
                        capsule((front - 0.025, floor + 1.20, -half + 0.06), (front - 0.025, floor + 1.20, half - 0.06), 0.022), *[capsule((front - 0.025, floor + 0.94, z), (front - 0.025, floor + 1.20, z), 0.020) for z in (-half + 0.06, 0.0, half - 0.06)])
    m.part("bed", "bed-frame", "The painted rim of the bed, its posts and the wall behind the cab.", union(frame, wall), m.paint, cell=0.0100, simplify=0.0005, shading=PAINT)

    def panel(length: float) -> Shape:
        """A side about the middle of its lower edge: steel pressed into channels, its outer side toward +Z."""
        return union(cut(box((length, 0.425, 0.032), (0, 0.2175, 0), round_=0.008), *[box((length - 0.10, 0.052, 0.016), (0, 0.095 + 0.080 * i, 0.016), round_=0.007) for i in range(4)]),
                     *[box((0.045, 0.40, 0.036), (x, 0.2175, 0.006), round_=0.004) for x in (-length / 2 + 0.24, length / 2 - 0.24)])

    each: float = long / 2 - 0.105
    size: dict[str, float] = {"side": each, "tail": 2 * half - 0.17}
    for name, length in size.items():
        m.out.shape(m.name, f"bed-{name}", "A side of the bed about the middle of its lower edge, its outer side toward +Z.", panel(length), 0.0090, simplify=0.0005, sharp=True, crease=30, shading=PAINT)
        ears: Shape = union(*[union(box((0.060, 0.12, 0.012), (x, 0.0, 0.026), round_=0.004), tube("x", 0.013, 0.075, (x, -0.012, 0.030))) for x in (-length / 2 + 0.24, length / 2 - 0.24)],
                            *[union(box((0.045, 0.050, 0.026), (k * (length / 2 - 0.030), 0.365, 0.020), round_=0.006), capsule((k * (length / 2 - 0.030), 0.36, 0.036), (k * (length / 2 - 0.030), 0.27, 0.032), 0.008)) for k in (1, -1)], color=[0.045, 0.045, 0.048])
        m.out.shape(m.name, f"bed-{name}-trim", "Its hinges and latches.", ears, 0.0060, simplify=0.0006, sharp=False)
    own: str = f"vehicles/{m.name}/"
    spots: list[tuple[str, str, Point3, float]] = []
    for word, s in SIDES:
        spots += [(f"side-{word}-front", "side", (front - 0.055 - each / 2, floor + 0.022, s * (half - 0.020)), 0.0 if s > 0 else math.pi), (f"side-{word}-rear", "side", (middle - 0.0375 - 0.0065 - each / 2 + 0.0, floor + 0.022, s * (half - 0.020)), 0.0 if s > 0 else math.pi)]
    spots.append(("tailgate", "tail", (back + 0.0375, floor + 0.022, 0.0), -QUARTER))
    for name, kind, at, turn in spots:
        node: Node = m.add("bed", Node(name, at, (0.0, turn, 0.0), mesh=own + f"bed-{kind}.mesh.yaml", material=m.paint, note="folds down about its own X, positive outwards" if name == "side-left-front" else ""))
        node.add(Node(f"{name}-trim", (0, 0, 0), (0.0, 0.0, 0.0), mesh=own + f"bed-{kind}-trim.mesh.yaml", material="vehicles/common/trim.rmat"))
    if flaps:
        flap: Shape = mirror(*[union(box((0.012, high, 0.46), (x, floor - 0.15 - high / 2, 1.000), round_=0.004), box((0.016, 0.03, 0.46), (x, floor - 0.17, 1.000)), color=[0.020, 0.020, 0.021]) for x, high in ((front - 0.02, 0.72), (back + 0.14, 0.98))])
        m.part("bed", "mudflaps", "Rubber behind and before the wheels.", flap, "rubber.rmat", cell=0.0060, simplify=0.0008)
    # red lamps and white ones that say how long it is
    for i, (x, material_, tint) in enumerate(((front - 0.30, "lamp-amber.rmat", (1.0, 0.40, 0.03)), (middle, "lamp-amber.rmat", (1.0, 0.40, 0.03)), (back + 0.12, "lamp-amber.rmat", (1.0, 0.40, 0.03)))):
        for word, s in SIDES:
            m.lit("bed", f"marker-{i + 1}-{word}", "A small lamp on the side.", box((0.085, 0.030, 0.018), round_=0.007), material_, (x, floor - 0.058, s * (half + 0.008)), tint, 0.35, "side", 0 if s < 0 else 1, "marker")


def truck6x4(out: Writer) -> Truck:
    """The road tractor: the same cab lower down, twin tires, a fifth wheel."""
    m: Truck = Truck(out, 9, "truck6x4", "A road tractor with three axles, the two at the rear driven on twin tires: fifth wheel, walkway, wind deflector. 6.9 m long, 2.5 m wide, axles at 2.40, -1.45 and -2.80 m, tires 315/80R22.5.",
                     8800, (0.50, 0.98, 0.0), -0.15)
    hub_y: float = 0.53
    lift: float = m.lift
    rows: tuple[tuple[str, float], ...] = (("front", 2.40), ("2", -1.45), ("rear", -2.80))
    air_z: float = 0.4175
    welded: list[Shape] = [m.hangers(2.40, 0.9775, 0.62),
                           box((0.05, 0.26, 0.92), (-3.385, 0.985, 0)), mirror(box((0.05, 0.10, 0.62), (-3.385, 0.955, 0.76), round_=0.006)),
                           # hangers of the arms that lead the rear axles
                           mirror(*[prism([(x + 0.50, 0.86), (x + 0.68, 0.86), (x + 0.65, 0.63), (x + 0.55, 0.63)], 0.375, 0.460) for _, x in rows[1:]])]
    m.frame(3.17, -3.40, welded)
    m.cab()
    m.nose((2.40, hub_y - lift + 0.035, 0.665))
    m.under()
    m.breathing(-0.300, 0.900, -0.900)

    # the wind deflector on the roof: hollow behind
    line: list[Point] = [(0.78, 2.78), (0.62, 3.02), (0.20, 3.36), (-0.12, 3.44), (-0.12, 2.78)]
    lean: float = 0.12
    block: Shape = both(both(outline(line), *[plane(0, math.sin(lean), s * math.cos(lean), math.sin(lean) * 2.80 + math.cos(lean) * 0.93) for s in (1, -1)], smooth=0.09), around(line, -0.98, 0.98))
    m.alike("cab", "deflector", "What leads the wind over the trailer; open behind.", cut(block, both(grow(-0.022, block), plane(0, -1, 0, -2.70)), box((0.10, 1.2, 1.70), (-0.13, 3.05, 0), round_=0.02), box((3, 0.10, 3), (0, 2.755, 0))), m.paint, cell=0.0110, simplify=0.0005, shading=PAINT)
    m.alike("deflector", "deflector-stays", "Its stays.", mirror(capsule((-0.09, 2.80, 0.45), (-0.09, 3.38, 0.40), 0.016), capsule((-0.09, 2.80, 0.45), (0.36, 3.16, 0.42), 0.014), box((0.10, 0.02, 0.08), (-0.09, 2.805, 0.45)), color=BLACK), "trim.rmat", cell=0.0070, simplify=0.0008)

    # a road bumper in the colour of the cab
    plan: list[Point] = [(3.075, -1.235), (3.330, -1.235), (3.520, -0.80), (3.560, 0.0), (3.520, 0.80), (3.330, 1.235), (3.075, 1.235)]
    side: list[Point] = [(3.0, 0.375), (3.50, 0.375), (3.56, 0.46), (3.56, 0.755), (3.52, 0.810), (3.0, 0.810)]
    solid: Shape = both(both(outline(plan, by="xz"), outline(side), smooth=0.035), box((0.60, 0.45, 2.50), (3.30, 0.59, 0)))
    mouth: Shape = box((0.30, 0.150, 1.02), (3.56, 0.590, 0), round_=0.030)
    fog: Any = lambda more: mirror(box((0.40, 0.115 + more, 0.235 + more), (3.46, 0.585, 0.80), rot=(0, -0.28, 0), round_=0.030))
    m.part("body", "bumper-front", "The bumper with the fog lamps.", cut(solid, grow(-0.026, solid), plane(1, 0, 0, 3.110), mouth, fog(0.0), smooth=0.004), m.paint, (3.40, 0.60, 0.0), 0.0100, 0.0004, shading=PAINT)
    m.part("bumper-front", "bumper-front-trim", "The dark parts of the bumper, its plate and what pulls it.", union(
        both(cut(grow(-0.022, solid), grow(-0.036, solid)), union(grow(0.010, mouth), fog(0.020))), *[both(box((0.6, 0.014, 1.04), (3.40, 0.548 + 0.042 * i, 0)), cut(grow(-0.004, solid), grow(-0.036, solid))) for i in range(3)],
        mirror(box((0.40, 0.10, 0.07), (3.26, 0.62, 0.4175)), box((0.30, 0.06, 0.05), (3.20, 0.72, 0.95))), box((0.010, 0.115, 0.52), (3.562, 0.590, 0), round_=0.003, color=[0.55, 0.55, 0.53]), color=BLACK), "trim.rmat", (3.40, 0.60, 0.0), 0.0070, 0.0007)
    for word, s in SIDES:
        m.lit("bumper-front", f"fog-lamp-{word}", "A lamp in the bumper that burns with the side lamps.", union(tube("x", 0.042, 0.020), *[ring("x", 0.012 + 0.011 * i, 0.004, (0.010, 0, 0)) for i in range(3)]), "lamp-white.rmat", (3.487, 0.585, s * 0.795), (1.0, 0.95, 0.86), 0.4, "side", 0 if s < 0 else 1, "fog-lamp", rot=(0.0, -s * 0.28, 0.0))

    # walkway, the hoses to the trailer, their stand
    m.part("body", "walkway", "Tread plate behind the cab, and the end of the frame.", union(
        box((0.62, 0.016, 1.10), (-0.84, 0.990, 0), round_=0.004), *[box((0.60, 0.006, 0.010), (-0.84, 1.001, -0.50 + 0.05 * i), rot=(0, 0.0, 0), color=[0.42, 0.42, 0.43]) for i in range(21)], box((0.10, 0.016, 0.76), (-3.36, 0.985, 0)), color=TIN), "metal.rmat", cell=0.0070, simplify=0.0006)
    coils: list[Shape] = []
    for z, tint in ((-0.16, [0.42, 0.03, 0.02]), (0.0, [0.45, 0.34, 0.02]), (0.16, [0.02, 0.02, 0.022])):
        way: list[Point3] = []
        for i in range(97):
            t: float = i / 96
            # it hangs in a bow from the stand to where it is hooked on; between its ends it is wound
            x: float = -0.40 - 0.16 * math.sin(math.pi * t) + 0.02 * t
            y: float = 1.86 - 0.62 * math.sin(math.pi * t) + 0.0
            loose: float = 0.045 * min(1.0, 6 * t, 6 * (1 - t))
            way.append((x + loose * math.cos(2 * math.pi * 12 * t), y + loose * 0.3 * math.sin(2 * math.pi * 12 * t), z - 0.055 + 0.11 * t + loose * math.sin(2 * math.pi * 12 * t)))
        coils.append(union(*[capsule(a, b, 0.0075) for a, b in zip(way, way[1:])], color=tint))
    m.part("body", "hoses", "Hoses for air and current to the trailer, hooked on their stand.", union(*coils, mirror(box((0.05, 0.98, 0.05), (-0.37, 1.45, 0.26), round_=0.006)), box((0.05, 0.05, 0.57), (-0.37, 1.90, 0), round_=0.006), box((0.09, 0.07, 0.44), (-0.40, 1.86, 0), round_=0.01), color=[0.05, 0.05, 0.053]), "trim.rmat", cell=0.0048, simplify=0.0006, sharp=False)

    # the fifth wheel
    fx, fy = -2.02, 1.250
    funnel: list[Point] = [(-0.52, -0.23), (-0.52, 0.23), (-0.12, 0.045), (-0.12, -0.045)]
    plate: Shape = cut(both(union(tube("y", 0.455, 0.060, (0, -0.030, 0), round_=0.012), box((0.66, 0.060, 0.62), (-0.10, -0.030, 0), round_=0.012)), box((0.98, 0.4, 0.94), (-0.03, 0, 0), round_=0.05)),
                       outline(funnel, by="xz"), tube("y", 0.046, 0.3), box((0.30, 0.3, 0.090), (-0.14, 0, 0)), *[cut(tube("y", r + 0.005, 0.012), tube("y", r - 0.005, 0.03)) for r in (0.22, 0.34)])
    m.part("body", "fifth-wheel", "The plate that carries the front of a trailer: the kingpin goes into its middle from behind; it leans about Z.", union(
        plate, mirror(prism([(-0.13, -0.05), (0.13, -0.05), (0.06, -0.13), (-0.06, -0.13)], 0.24, 0.32)), capsule((0.12, -0.075, -0.10), (0.12, -0.075, 0.46), 0.014, color=[0.45, 0.05, 0.03]), color=[0.115, 0.110, 0.105]), "metal.rmat", (fx, fy, 0.0), 0.0085, 0.0006, rot=(0.0, 0.0, 0.0))
    m.part("body", "fifth-wheel-base", "Its feet on the frame.", union(box((0.86, 0.020, 0.94), (fx, 0.982, 0), round_=0.004), mirror(prism([(fx - 0.24, 0.985), (fx + 0.24, 0.985), (fx + 0.07, 1.150), (fx - 0.07, 1.150)], 0.330, 0.420, 0.010), tube("z", 0.036, 0.24, (fx, 1.125, 0.33), color=[0.25, 0.25, 0.26])), color=[0.055, 0.055, 0.058]), "paint-dark.rmat", cell=0.0095, simplify=0.0007)
    coupling_point(m, "fifth-wheel", "fifth-wheel-point", (0.0, 0.0, 0.0), "the middle of the upper side: where a kingpin goes")

    # guards over the twin wheels
    guards: list[Shape] = []
    for _, x in rows[1:]:
        band: Shape = cut(tube("z", 0.622, 0.62, (x, hub_y + 0.050, 0.935), round_=0.006), tube("z", 0.610, 0.8, (x, hub_y + 0.050, 0.935)))
        guards.append(both(band, plane(0, -1, 0, -(hub_y + 0.12)), plane(-1, 0, 0, 2.115) if x > -2.0 else plane(1, 0, 0, -2.135)))
    m.part("body", "rear-guards", "Black mudguards over the rear wheels.", union(mirror(*guards, *[box((0.05, 0.040, 0.245), (x, 1.180, 0.515)) for x in (-1.45, -2.80)], *[box((0.05, 0.24, 0.05), (x, 1.080, 0.4175)) for x in (-1.45, -2.80)]),
                                                                             mirror(box((0.012, 0.40, 0.60), (-3.435, 0.46, 0.935), round_=0.004)), color=BLACK), "trim.rmat", cell=0.0090, simplify=0.0008)
    m.rear_lamps(-3.455, 0.805, 0.870, 0.42)

    m.axle("front", 2.40, hub_y, 2.05, 0.0, 0.10, 0.12, 0.80, True, False, m.SPRING_Z, 0.015 * 3)
    m.leaves("front", 2.40, hub_y, 0.62, 3, 0.9775)
    for row, x in rows[1:]:
        m.axle(row, x, hub_y, 1.85, 0.0, 0.09, 0.12, 0.58, False, True, air_z, seat_behind=0.32)
        for word, s in SIDES:
            # an arm leads the axle, and a bag of air stands on its end behind it
            a: Point3 = (x + 0.60, 0.515, s * air_z)
            b: Point3 = (x, hub_y - 0.105, s * air_z)
            way_, long = along(a, b)
            m.part("body", f"arm-{row}-{word}", "An arm that leads an axle, about its eye; +X points at the axle.", union(tube("z", 0.050, 0.085, round_=0.008), box((long + 0.06, 0.050, 0.075), (long / 2 + 0.03, 0, 0), round_=0.010), color=[0.085, 0.085, 0.090]), "metal.rmat", a, 0.0085, 0.0008, file="arm", rot=aim(way_, (0.0, 0.0, 1.0)))
            m.follow.append(f"  - {{node: arm-{row}-{word}, on: body, from: {flow(list(a))}, to-node: axle-{row}, to: {flow(list(b))}, length: {number(long)}, aims: true}}")
            top: Point3 = (x - 0.32, 0.705, s * air_z)
            foot: Point3 = (x - 0.32, 0.455, s * air_z)
            m.part("body", f"air-bag-{row}-{word}", "A bag of air about its upper end; scaled along Y it gives.", union(tube("y", 0.115, 0.13, (0, -0.085, 0), round_=0.045), tube("y", 0.105, 0.10, (0, -0.165, 0), round_=0.030), tube("y", 0.075, 0.07, (0, -0.215, 0), color=[0.10, 0.10, 0.105]), tube("y", 0.095, 0.012, (0, -0.012, 0), color=[0.10, 0.10, 0.105]), color=[0.020, 0.020, 0.021]),
                   "rubber.rmat", top, 0.0065, 0.0006, sharp=False, file="air-bag", rot=(0.0, 0.0, 0.0))
            m.follow.append(f"  - {{node: air-bag-{row}-{word}, on: body, from: {flow(list(top))}, to-node: axle-{row}, to: {flow(list(foot))}, length: {number(0.25)}}}")
    m.shaft("prop-shaft-2", "body", (0.70, 0.80, 0.0), "axle-2", (-1.45 + 0.38, hub_y + 0.03, 0.0))
    m.shaft("prop-shaft-rear", "axle-2", (-1.45 - 0.18, hub_y + 0.03, 0.0), "axle-rear", (-2.80 + 0.38, hub_y + 0.03, 0.0))
    one: Shape = road_tire(0.5377, 0.312, 0.286, 0.015)
    out.shape("truck6x4", "tire", "A tire 315/80R22.5 for the road, round Z.", one, 0.0070, simplify=0.0008, sharp=True, crease=30, shading=3.0)
    out.shape("truck6x4", "tire-twin", "Two of them side by side, their middles 0.34 m apart, round Z.", twin_tires(one, 0.34), 0.0080, simplify=0.0008, sharp=True, crease=30, shading=3.0)
    out.shape("truck6x4", "rim", "The front wheel, its outer side toward +Z.", truck_rim(0.288, 0.229, 0.070, 0.085, 0.045, 0.1675), 0.0055, simplify=0.0004, sharp=True)
    out.shape("truck6x4", "rim-twin", "Two wheels side by side, their outer side toward +Z.", truck_rim(0.288, 0.229, 0.020, 0.105, 0.175, 0.1675, 0.34), 0.0060, simplify=0.0004, sharp=True)
    out.shape("truck6x4", "brake-drum", "The drum of a front brake.", brake_drum(0.225, -0.060, 0.16), 0.0080, simplify=0.0010, sharp=True, crease=30)
    out.shape("truck6x4", "brake-drum-twin", "The drum of a rear brake.", brake_drum(0.225, -0.180, 0.20), 0.0080, simplify=0.0010, sharp=True, crease=30)
    own: str = "vehicles/truck6x4/"
    m.wheels("front", 2.40, hub_y, 1.025, own + "tire.mesh.yaml", own + "rim.mesh.yaml", "vehicles/common/rim-alloy.rmat", own + "brake-drum.mesh.yaml")
    for row, x in rows[1:]:
        m.wheels(row, x, hub_y, 0.925, own + "tire-twin.mesh.yaml", own + "rim-twin.mesh.yaml", "vehicles/common/rim-alloy.rmat", own + "brake-drum-twin.mesh.yaml")
    return finish_truck(m, [((3.00, 0.30, 0.95), (-1.90, 0.86, 0.0), 0), ((0.90, 0.60, 0.90), (0.33, 3.02 + lift, 0.0), 0),
                            # not down to the lower edge of the bumper: steel goes through loose soil, a box stops at it
                            ((0.45, 0.21, 2.44), (3.30, 0.705, 0.0), 0)])


def finish_trailer(m: Truck, boxes: list[tuple[Any, Any, float]]) -> Machine:
    m.root.components += [{"type": "motor-vehicle3d", "props": {"vehicle-path": m.name}}]
    m.extra = ["axles:"] + m.fixed + ["stretched:"] + m.follow
    m.finish(TRAILER_FRAME, boxes, m.mass)
    return m


TRAILER_FRAME: str = """+X is forward, +Y up, +Z right; metres; the origin is on the ground below the
middle of the axles. A node's origin is its hinge, spindle or hub. Hubs move
with the suspension, wheels turn about Z. Lamps follow the switches by their
car-lamp3d. Axles and springs follow the hubs by machine-parts3d.
"""


def trailer_semi(out: Writer) -> Truck:
    """A flat semi trailer on three axles."""
    m: Truck = Truck(out, 10, "trailer-semi", "A flat semi trailer with three axles: 13.6 m long, 2.55 m wide, its kingpin at 7.70 m, axles at 1.31, 0 and -1.31 m, tires 385/65R22.5.", 7000, (2.10, 1.05, 0.0), 0.0)
    m.paint = "vehicles/truck6x4/paint.rmat"
    hub_y: float = 0.535
    front, back, floor, half = 9.30, -4.30, 1.440, 1.275
    long: float = front - back
    middle: float = (front + back) / 2
    pin: Point3 = (7.70, 1.250, 0.0)
    rows: tuple[tuple[str, float], ...] = (("front", 1.31), ("2", 0.0), ("rear", -1.31))
    dark: list[float] = [0.055, 0.055, 0.060]

    def web(s: int) -> Shape:
        """One of the two long beams: low at the front, where the tractor is below it."""
        z: float = s * 0.500
        deep: Shape = union(prism([(back + 0.02, 0.98), (4.85, 0.98), (5.60, 1.260), (5.60, 1.372), (back + 0.02, 1.372)], z - 0.006, z + 0.006), box((front - 5.5, 0.112, 0.012), ((front + 5.5) / 2, 1.316, z)))
        return union(deep, box((4.85 - back, 0.016, 0.14), ((4.85 + back) / 2, 0.986, z)), beam((4.85, 0.986, z), (5.60, 1.264, z), 0.016, 0.14), box((front - 5.60, 0.012, 0.14), ((front + 5.60) / 2, 1.264, z)), box((long - 0.04, 0.014, 0.14), (middle, 1.366, z)))

    beams: Shape = union(web(1), web(-1), *[box((0.045, 0.075, 2 * half - 0.10), (front - 0.20 - 0.55 * i, 1.335, 0)) for i in range(25)], *[box((0.10, 0.22, 1.0), (x, 1.10, 0)) for x in (4.4, 1.95, -1.95, -3.9)],
                         # the plate that lies on the fifth wheel
                         box((1.90, 0.012, 1.14), (7.85, 1.256, 0)), color=dark)
    m.part(m.name, "body", "The two long beams with their cross members: everything else hangs on them.", beams, "paint-dark.rmat", (0.0, 0.0, 0.0), 0.0130, 0.0009)
    rim_: Shape = union(mirror(cut(box((long, 0.130, 0.040), (middle, floor - 0.062, half - 0.020), round_=0.006), *[box((0.16, 0.045, 0.02), (front - 0.50 - 1.05 * i, floor - 0.070, half), round_=0.010) for i in range(13)])),
                        box((0.050, 0.130, 2 * half), (front - 0.025, floor - 0.062, 0)), box((0.050, 0.130, 2 * half), (back + 0.025, floor - 0.062, 0), round_=0.006),
                        # the wall at the front
                        cut(box((0.055, 1.18, 2 * half), (front - 0.028, floor + 0.59, 0)), *[box((0.018, 0.92, 0.42), (front - 0.056 + 0.058 * k, floor + 0.60, -0.98 + 0.49 * i)) for i in range(5) for k in (0, 1)]))
    m.part("body", "bed-frame", "The painted rim with the wall at the front.", rim_, m.paint, cell=0.0095, simplify=0.0003, shading=PAINT)
    board: list[float] = [0.120, 0.090, 0.062]
    m.part("body", "bed-floor", "The boards of the floor.", cut(box((long - 0.10, 0.030, 2 * half - 0.08), (middle, floor - 0.015, 0)), *[mirror(box((long, 0.012, 0.007), (middle, floor, 0.10 + 0.20 * i))) for i in range(6)], color=board), "cloth.rmat", cell=0.0100, simplify=0.0008)
    rings_: Shape = mirror(*[ring("x", 0.030, 0.007, (front - 0.50 - 1.05 * i, floor - 0.070, half + 0.004), color=[0.40, 0.40, 0.41]) for i in range(13)])
    m.part("body", "lashing-rings", "Rings to lash a load to.", rings_, "metal.rmat", cell=0.0050, simplify=0.0005, sharp=False)

    # kingpin
    m.part("body", "kingpin", "The kingpin below the front plate: it goes into a fifth wheel.", union(tube("y", 0.0445, 0.030, (0, -0.022, 0)), tube("y", 0.0365, 0.030, (0, -0.052, 0)), tube("y", 0.0445, 0.018, (0, -0.075, 0), round_=0.004), tube("y", 0.12, 0.012, (0, -0.001, 0)), color=[0.42, 0.42, 0.43]), "metal.rmat", pin, 0.0045, 0.0003, rot=(0.0, 0.0, 0.0))
    coupling_point(m, "kingpin", "kingpin-point", (0.0, 0.0, 0.0), "the kingpin at the height of the plate of the fifth wheel")

    # legs: raised; each foot moves on its own Y
    legs: Shape = union(mirror(box((0.115, 0.66, 0.115), (5.05, 0.930, 0.68), round_=0.010), box((0.16, 0.10, 0.14), (5.05, 1.22, 0.62)), beam((5.00, 0.80, 0.68), (4.30, 1.02, 0.55), 0.045, 0.045)), box((0.05, 0.05, 1.30), (5.05, 1.00, 0)), beam((5.05, 0.72, 0.66), (5.05, 1.18, -0.40), 0.04, 0.04),
                        capsule((5.05, 0.98, 0.72), (5.05, 0.98, 0.98), 0.014, color=[0.35, 0.35, 0.36]), capsule((5.05, 0.98, 0.98), (5.05, 0.80, 0.99), 0.012, color=[0.35, 0.35, 0.36]), box((0.14, 0.18, 0.11), (5.05, 0.97, 0.775), round_=0.02), color=dark)
    m.part("body", "leg-tubes", "The outer tubes of the landing legs with their crank.", legs, "paint-dark.rmat", cell=0.0085, simplify=0.0007)
    m.part("body", "landing-legs", "The feet of the landing legs, raised; move the node 0.39 m down and they stand on the ground. Their boxes reach down to 0.10 m, so that they hold up a trailer that is left alone; a coupling3d lifts them by 0.29 m.", mirror(box((0.085, 0.62, 0.085), (5.05, 0.740, 0.68), color=[0.36, 0.36, 0.37]), box((0.26, 0.022, 0.24), (5.05, 0.401, 0.68), round_=0.004), box((0.05, 0.06, 0.12), (5.05, 0.435, 0.68)), color=[0.36, 0.36, 0.37]), "metal.rmat", (5.05, 0.39, 0.0), 0.0085, 0.0006)

    # guards along the sides, box for tools, spare wheel, tank of air
    guard: Shape = union(mirror(*[box((2.20, 0.105, 0.028), (3.36, y, half - 0.030), round_=0.006) for y in (0.560, 0.860)], *[box((0.05, 0.60, 0.05), (x, 0.80, half - 0.070)) for x in (2.45, 4.27)], *[beam((x, 1.10, half - 0.07), (x, 1.24, 0.50), 0.05, 0.05) for x in (2.45, 4.27)]), color=[0.36, 0.36, 0.37])
    m.part("body", "side-guards", "What keeps people from under the trailer.", guard, "metal.rmat", cell=0.0090, simplify=0.0006)
    case: Shape = union(cut(box((0.90, 0.46, 0.44), (-2.75, 0.74, -0.96), round_=0.025), box((0.82, 0.38, 0.012), (-2.75, 0.74, -1.182), round_=0.004)), box((0.80, 0.36, 0.014), (-2.75, 0.74, -1.178), round_=0.004), *[box((0.06, 0.035, 0.022), (-2.75 + d, 0.865, -1.190), round_=0.004, color=[0.35, 0.35, 0.36]) for d in (-0.25, 0.25)], *[box((0.05, 0.30, 0.05), (-2.75 + d, 1.08, -0.80)) for d in (-0.35, 0.35)], color=[0.045, 0.045, 0.048])
    m.part("body", "tool-box", "A box for tools on the left.", case, "trim.rmat", cell=0.0085, simplify=0.0007)
    m.part("body", "air-tanks", "Tanks of air for the brakes.", union(*[union(tube("z", 0.120, 0.80, (x, 1.13, 0), round_=0.045), *[tube("z", 0.124, 0.03, (x, 1.13, z), color=[0.10, 0.10, 0.105]) for z in (-0.26, 0.26)]) for x in (2.45, 2.75)], color=IRON), "metal.rmat", cell=0.0100, simplify=0.0006)
    guards: list[Shape] = []
    for _, x in rows:
        band: Shape = cut(tube("z", 0.612, 0.46, (x, hub_y + 0.035, 1.03), round_=0.006), tube("z", 0.600, 0.6, (x, hub_y + 0.035, 1.03)))
        guards.append(both(band, plane(0, -1, 0, -(hub_y + (0.10 if x else 0.26))), plane(1, 0, 0, x + (0.62 if x >= 1.0 else 0.655)), plane(-1, 0, 0, -x + (0.62 if x <= -1.0 else 0.655))))
    m.part("body", "mudguards", "Mudguards over the wheels and flaps behind them.", mirror(*guards, *[box((0.05, 0.05, 0.50), (x, 1.205, 0.74)) for _, x in rows], box((0.012, 0.52, 0.46), (-1.965, 0.50, 1.03), round_=0.004), box((0.04, 0.05, 0.60), (-1.955, 0.785, 0.96)), box((0.04, 0.40, 0.05), (-1.955, 0.98, 0.66)), color=BLACK), "trim.rmat", cell=0.0090, simplify=0.0008)

    # the end: a bar that a car cannot get below, lamps, plates that warn
    m.part("body", "bumper-rear", "The bar at the end that keeps cars out.", union(box((0.10, 0.12, 2.40), (back + 0.10, 0.52, 0), round_=0.010), mirror(box((0.08, 0.50, 0.07), (back + 0.10, 0.78, 0.50))), color=dark), "paint-dark.rmat", cell=0.0090, simplify=0.0007)
    m.rear_lamps(back - 0.005, 0.905, 0.950, 0.52)
    m.part("body", "lamp-carrier", "What the rear lamps hang on.", box((0.05, 0.17, 2.44), (back + 0.045, 0.905, 0), round_=0.006, color=dark), "paint-dark.rmat", cell=0.0100, simplify=0.0008)
    markers(m, [(9.0 - 2.55 * i) for i in range(6)], floor - 0.070, half)

    for row, x in rows:
        m.axle(row, x, hub_y, 2.04, 0.0, 0.09, 0.12, 0.80, False, False, 0.50, seat_behind=0.34, straight=True)
        for word, s in SIDES:
            a: Point3 = (x + 0.50, 0.700, s * 0.50)
            b: Point3 = (x, hub_y + 0.080, s * 0.50)
            way_, reach = along(a, b)
            m.part("body", f"arm-{row}-{word}", "An arm that leads an axle, about its eye; +X points at the axle.", union(tube("z", 0.050, 0.110, round_=0.008), box((reach + 0.05, 0.055, 0.080), (reach / 2 + 0.025, 0, 0), round_=0.010), color=[0.085, 0.085, 0.090]), "metal.rmat", a, 0.0085, 0.0008, file="arm", rot=aim(way_, (0.0, 0.0, 1.0)))
            m.follow.append(f"  - {{node: arm-{row}-{word}, on: body, from: {flow(list(a))}, to-node: axle-{row}, to: {flow(list(b))}, length: {number(reach)}, aims: true}}")
            top: Point3 = (x - 0.34, 0.985, s * 0.50)
            foot: Point3 = (x - 0.34, 0.645, s * 0.50)
            m.part("body", f"air-bag-{row}-{word}", "A bag of air about its upper end; scaled along Y it gives.", union(tube("y", 0.145, 0.19, (0, -0.110, 0), round_=0.055), tube("y", 0.130, 0.12, (0, -0.235, 0), round_=0.035), tube("y", 0.090, 0.10, (0, -0.292, 0), color=[0.10, 0.10, 0.105]), tube("y", 0.110, 0.014, (0, -0.008, 0), color=[0.10, 0.10, 0.105]), color=[0.020, 0.020, 0.021]),
                   "rubber.rmat", top, 0.0075, 0.0006, sharp=False, file="air-bag", rot=(0.0, 0.0, 0.0))
            m.follow.append(f"  - {{node: air-bag-{row}-{word}, on: body, from: {flow(list(top))}, to-node: axle-{row}, to: {flow(list(foot))}, length: {number(0.34)}}}")
    m.part("body", "arm-hangers", "What the arms of the axles hang on.", mirror(*[prism([(x + 0.40, 0.99), (x + 0.62, 0.99), (x + 0.56, 0.645), (x + 0.44, 0.645)], z_ - 0.008, z_ + 0.008) for _, x in rows for z_ in (0.432, 0.568)], color=dark), "paint-dark.rmat", cell=0.0085, simplify=0.0008)
    out.shape("trailer-semi", "tire", "A tire 385/65R22.5, round Z.", road_tire(0.536, 0.385, 0.286, 0.014), 0.0080, simplify=0.0008, sharp=True, crease=30, shading=3.0)
    out.shape("trailer-semi", "rim", "Its wheel, the outer side toward +Z.", truck_rim(0.288, 0.298, 0.080, 0.095, 0.075, 0.1675), 0.0060, simplify=0.0004, sharp=True)
    own: str = "vehicles/trailer-semi/"
    for row, x in rows:
        m.wheels(row, x, hub_y, 1.02, own + "tire.mesh.yaml", own + "rim.mesh.yaml", "vehicles/common/rim-alloy.rmat", "vehicles/truck6x4/brake-drum.mesh.yaml")
    return finish_trailer(m, [((long, 0.19, 2 * half), (middle, floor - 0.095, 0.0), 0), ((9.15, 0.26, 1.14), (0.28, 1.11, 0.0), 0), ((0.06, 1.18, 2.55), (front - 0.03, floor + 0.59, 0.0), 0),
                              ((0.26, 0.90, 0.24), (5.05, 0.55, 0.68), 0), ((0.26, 0.90, 0.24), (5.05, 0.55, -0.68), 0), ((0.10, 0.12, 2.40), (back + 0.10, 0.52, 0.0), 0)])


def markers(m: Truck, along_: list[float], y: float, half: float) -> None:
    """Small amber lamps along both sides."""
    for i, x in enumerate(along_):
        for word, s in SIDES:
            m.lit("body", f"marker-{i + 1}-{word}", "A small lamp on the side.", box((0.085, 0.030, 0.018), round_=0.007), "lamp-amber.rmat", (x, y, s * (half + 0.006)), (1.0, 0.40, 0.03), 0.35, "side", 0 if s < 0 else 1, "marker")


def trailer_drawbar(out: Writer) -> Truck:
    """A flat trailer with two axles close together and a stiff drawbar."""
    m: Truck = Truck(out, 11, "trailer-drawbar", "A trailer with two axles close together, a stiff drawbar and a bed with sides: bed 5.4 m long and 2.45 m wide, the eye of its drawbar at 4.40 m, tires 285/70R19.5.", 2500, (0.22, 0.90, 0.0), 0.0)
    m.paint = "vehicles/truck6x6/paint.rmat"
    hub_y: float = 0.445
    eye: Point3 = (4.40, 0.900, 0.0)
    rows: tuple[tuple[str, float], ...] = (("front", 0.50), ("rear", -0.50))
    dark: list[float] = [0.055, 0.055, 0.060]
    base: Shape = union(mirror(box((5.40, 0.20, 0.070), (0.05, 0.830, 0.4175), round_=0.006), beam((2.70, 0.850, 0.4175), (4.05, 0.890, 0.055), 0.16, 0.080, more=0.08), ), *[m.hangers(x, 0.7375, 0.43) for _, x in rows],
                        *[box((0.08, 0.16, 0.80), (x, 0.830, 0)) for x in (2.55, 1.30, -0.05, -1.35, -2.60)], box((0.30, 0.15, 0.17), (4.06, 0.892, 0), round_=0.02), color=dark)
    m.part(m.name, "body", "The frame with its drawbar: everything else stands on it.", base, "paint-dark.rmat", (0.0, 0.0, 0.0), 0.0090, 0.0004, shading=3.0)
    m.part("body", "drawbar-eye", "The eye at the end of the drawbar: the pin of a hitch goes through it.", union(cut(tube("y", 0.075, 0.046, round_=0.012), tube("y", 0.027, 0.2)), box((0.17, 0.052, 0.070), (-0.135, 0, 0), round_=0.012), tube("x", 0.050, 0.06, (-0.200, 0, 0)), color=[0.20, 0.20, 0.21]), "metal.rmat", eye, 0.0050, 0.0004, rot=(0.0, 0.0, 0.0))
    coupling_point(m, "drawbar-eye", "drawbar-point", (0.0, 0.0, 0.0), "the middle of the eye")
    # wheel to stand on, hoses, tank of air
    m.part("body", "jockey-wheel", "A small wheel at the drawbar for parking, raised; it moves along its own Y.", union(tube("y", 0.032, 0.62, (0, 0.30, 0), color=[0.35, 0.35, 0.36]), tube("y", 0.040, 0.36, (0, 0.42, 0)), tube("z", 0.095, 0.060, (0, -0.060, 0), round_=0.015, color=[0.020, 0.020, 0.021]), tube("z", 0.045, 0.064, (0, -0.060, 0), color=[0.35, 0.35, 0.36]),
                                                             mirror(box((0.045, 0.12, 0.008), (0, -0.030, 0.040))), box((0.06, 0.012, 0.09), (0, 0.024, 0)), capsule((0, 0.62, 0), (0.12, 0.64, 0), 0.010), capsule((0.12, 0.64, 0), (0.12, 0.71, 0), 0.012), box((0.06, 0.09, 0.10), (0, 0.40, 0.055)), color=dark), "metal.rmat", (3.55, 0.470, -0.290), 0.0055, 0.0005, sharp=False, rot=(0.0, 0.0, 0.0))
    m.part("body", "air-tank", "The tank of air for the brakes, and the hoses to the truck.", union(tube("z", 0.110, 0.62, (1.62, 0.660, 0), round_=0.040), *[tube("z", 0.114, 0.03, (1.62, 0.660, z), color=[0.10, 0.10, 0.105]) for z in (-0.20, 0.20)], *[box((0.03, 0.14, 0.03), (1.62, 0.78, z)) for z in (-0.20, 0.20)],
                                                          *[hose([(2.95, 0.98, z * 0.6), (3.55, 1.02, z), (3.98, 1.00, z), (4.10, 0.985, z)], 0.011) for z in (0.045, -0.045)], color=IRON), "metal.rmat", cell=0.0070, simplify=0.0006, sharp=False)
    flatbed(m, 2.75, -2.65, 1.150, flaps=False)
    guards: list[Shape] = []
    for _, x in rows:
        band: Shape = cut(tube("z", 0.512, 0.36, (x, hub_y + 0.032, 1.00), round_=0.005), tube("z", 0.501, 0.5, (x, hub_y + 0.032, 1.00)))
        guards.append(both(band, plane(0, -1, 0, -(hub_y + 0.02)), plane(-x, 0, 0, 0.0)))
    m.part("body", "mudguards", "Mudguards over the wheels and flaps behind them.", mirror(*guards, *[box((0.05, 0.04, 0.50), (x, 1.005, 0.70)) for _, x in rows], box((0.012, 0.36, 0.36), (-1.015, 0.36, 1.00), round_=0.004), color=BLACK), "trim.rmat", cell=0.0085, simplify=0.0008)
    m.rear_lamps(-2.690, 0.930, 0.900, 0.42)
    m.part("body", "lamp-carrier", "What the rear lamps and the plate hang on.", union(box((0.05, 0.10, 2.20), (-2.655, 0.930, 0), round_=0.006), box((0.012, 0.115, 0.52), (-2.690, 0.930, 0), round_=0.003, color=[0.55, 0.55, 0.53]), mirror(box((0.07, 0.36, 0.06), (-2.630, 0.74, 0.55))), box((0.09, 0.10, 2.30), (-2.630, 0.530, 0), round_=0.010), color=dark), "paint-dark.rmat", cell=0.0085, simplify=0.0007)
    for row, x in rows:
        m.axle(row, x, hub_y, 2.0, 0.0, 0.08, 0.10, 0.80, False, False, m.SPRING_Z, 0.015 * 4, straight=True)
        m.leaves(row, x, hub_y, 0.43, 4, 0.7375)
    out.shape("trailer-drawbar", "tire", "A tire 285/70R19.5, round Z.", road_tire(0.4472, 0.285, 0.248, 0.013), 0.0070, simplify=0.0008, sharp=True, crease=30, shading=3.0)
    out.shape("trailer-drawbar", "rim", "Its wheel, the outer side toward +Z.", truck_rim(0.250, 0.215, 0.050, 0.080, 0.065, 0.1375), 0.0055, simplify=0.0004, sharp=True)
    out.shape("trailer-drawbar", "brake-drum", "The drum of its brake.", brake_drum(0.190, -0.060, 0.14), 0.0080, simplify=0.0010, sharp=True, crease=30)
    own: str = "vehicles/trailer-drawbar/"
    for row, x in rows:
        m.wheels(row, x, hub_y, 1.0, own + "tire.mesh.yaml", own + "rim.mesh.yaml", "vehicles/common/rim-dark.rmat", own + "brake-drum.mesh.yaml")
    return finish_trailer(m, [((5.40, 0.24, 2.45), (0.05, 1.03, 0.0), 0), ((0.06, 0.95, 2.45), (2.72, 1.62, 0.0), 0), ((5.30, 0.46, 0.05), (0.05, 1.38, 1.205), 0), ((5.30, 0.46, 0.05), (0.05, 1.38, -1.205), 0), ((0.05, 0.46, 2.40), (-2.62, 1.38, 0.0), 0),
                              ((1.60, 0.16, 0.30), (3.45, 0.88, 0.0), 0)])


def cargo(out: Writer) -> None:
    """Things to load: each a prefab with a body, its shape and a mass."""
    timber: list[float] = [0.330, 0.225, 0.125]
    pale: list[float] = [0.420, 0.300, 0.180]

    def log(radius: float, long: float, seed: int) -> Shape:
        """A trunk along X with bark, cut at both ends."""
        bark: Shape = make("displace", children=[tube("x", radius, long + 0.2)], amplitude=0.014, frequency=7.0, octaves=3, seed=seed, color=[0.115, 0.080, 0.055])
        # the years: discs that stand out a little more toward the middle
        years: list[Shape] = [tube("x", radius * k, long + 0.004 + 0.003 * i, color=pale if i % 2 == 0 else [0.300, 0.200, 0.110]) for i, k in enumerate((0.89, 0.76, 0.68, 0.48, 0.40, 0.18))]
        knots: list[Shape] = [cone((long * p, 0, 0), (long * p, math.sin(a) * radius * 1.15, math.cos(a) * radius * 1.15), radius * 0.30, radius * 0.16, color=[0.115, 0.080, 0.055]) for p, a in ((-0.31, 0.6 + seed), (0.08, 2.9 + seed), (0.36, 4.6 + seed))]
        return union(both(union(bark, *knots, smooth=0.02), box((long, 2.0, 2.0), color=[0.115, 0.080, 0.055])), *years)

    def crate(x: float, y: float, z: float) -> Shape:
        """A wooden crate about its middle: boards in a frame, a brace on each side."""
        t: float = 0.022
        w: float = 0.095
        boards: list[Shape] = [cut(box((x - 0.05, y - 0.05, z - 0.05)), *[cut(box((x, 0.007, z), (0, -y / 2 + (y / 6) * i, 0)), box((x - 0.07, 0.1, z - 0.07), (0, -y / 2 + (y / 6) * i, 0))) for i in range(1, 6)], color=timber)]
        rails: list[Shape] = []
        for s in (1, -1):
            rails += [box((x, w, t), (0, k * (y - w) / 2, s * (z / 2 - t / 2)), round_=0.004) for k in (1, -1)] + [box((w, y, t), (k * (x - w) / 2, 0, s * (z / 2 - t / 2)), round_=0.004) for k in (1, -1)]
            rails += [box((t, w, z), (s * (x / 2 - t / 2), k * (y - w) / 2, 0), round_=0.004) for k in (1, -1)] + [box((t, y, w), (s * (x / 2 - t / 2), 0, k * (z - w) / 2), round_=0.004) for k in (1, -1)]
            rails += [box((w, t, z), (k * (x - w) / 2, s * (y / 2 - t / 2), 0), round_=0.004) for k in (1, -1)] + [box((x, t, w), (0, s * (y / 2 - t / 2), k * (z - w) / 2), round_=0.004) for k in (1, -1)]
            rails.append(beam((-x / 2 + 0.05, -s * (y / 2 - 0.05), s * (z / 2 - t / 2)), (x / 2 - 0.05, s * (y / 2 - 0.05), s * (z / 2 - t / 2)), w, t - 0.004, 0.003))
        return union(*boards, union(*rails, color=pale))

    def slab(x: float, y: float, z: float) -> Shape:
        """A block of concrete with bevelled edges, grooves for a fork and two loops of steel."""
        body: Shape = cut(box((x, y, z), round_=0.030), union(*[box((0.18, 0.20, z + 0.2), (k * x * 0.24, -y / 2, 0), round_=0.012, color=[0.190, 0.185, 0.175]) for k in (1, -1)]), smooth=0.010)
        rough: Shape = make("displace", children=[body], amplitude=0.0035, frequency=9.0, octaves=4, seed=3, color=[0.190, 0.185, 0.175])
        pits: list[Shape] = [cone((k * x * 0.30, y / 2 + 0.02, 0), (k * x * 0.30, y / 2 - 0.055, 0), 0.095, 0.060, color=[0.190, 0.185, 0.175]) for k in (1, -1)]
        loops: list[Shape] = [ring("z", 0.042, 0.009, (k * x * 0.30, y / 2 - 0.035, 0), color=[0.24, 0.15, 0.10]) for k in (1, -1)]
        return union(cut(rough, *pits), *loops)

    def pallet() -> Shape:
        """1.2 x 0.8 m, its origin in the middle of its height."""
        return union(*[box((1.20, 0.022, 0.100), (0, 0.061, -0.35 + 0.175 * i), round_=0.003) for i in range(5)], *[box((0.145, 0.022, 0.80), (x, 0.039, 0), round_=0.003) for x in (-0.527, 0, 0.527)],
                     *[box((0.145, 0.078, 0.100), (x, -0.011, z), round_=0.004) for x in (-0.527, 0, 0.527) for z in (-0.35, 0, 0.35)], *[box((1.20, 0.022, 0.100), (0, -0.061, z), round_=0.003) for z in (-0.35, 0, 0.35)], color=timber)

    things: list[tuple[str, str, Shape, str, float, float, str, tuple[float, float, float], str]] = [
        ("log-long", "A trunk of spruce, 5.0 m long and 0.40 m thick.", log(0.20, 5.0, 1), "bark.rmat", 0.0120, 520.0, "cylinder", (5.0, 0.40, 0.40), "830 kg to the cubic metre: fresh spruce"),
        ("log-short", "A trunk of spruce, 2.4 m long and 0.32 m thick.", log(0.16, 2.4, 2), "bark.rmat", 0.0095, 160.0, "cylinder", (2.4, 0.32, 0.32), "830 kg to the cubic metre: fresh spruce"),
        ("crate-large", "A crate of 1.2 x 1.0 x 1.0 m.", crate(1.2, 1.0, 1.0), "wood.rmat", 0.0075, 450.0, "box", (1.2, 1.0, 1.0), "a guess: machine parts"),
        ("crate-small", "A crate of 0.8 x 0.6 x 0.6 m.", crate(0.8, 0.6, 0.6), "wood.rmat", 0.0062, 90.0, "box", (0.8, 0.6, 0.6), "a guess: tools"),
        ("concrete-block", "A block of concrete, 1.6 x 0.8 x 0.8 m, with loops to lift it.", slab(1.6, 0.8, 0.8), "concrete.rmat", 0.0090, 2300.0, "box", (1.6, 0.8, 0.8), "2400 kg to the cubic metre, less its grooves"),
        ("pallet", "A flat pallet of 1.2 x 0.8 m.", pallet(), "wood.rmat", 0.0060, 22.0, "box", (1.2, 0.144, 0.8), "what such a pallet of softwood weighs")]
    material(out, "cargo/wood.rmat", "Sawn wood; the colours are those of the mesh.", base_color=[1.0, 1.0, 1.0, 1.0], metallic=0.0, roughness=0.85)
    material(out, "cargo/bark.rmat", "Bark and cut wood; the colours are those of the mesh.", base_color=[1.0, 1.0, 1.0, 1.0], metallic=0.0, roughness=0.95)
    material(out, "cargo/concrete.rmat", "Concrete; the colour is that of the mesh.", base_color=[1.0, 1.0, 1.0, 1.0], metallic=0.0, roughness=0.90)
    for i, (name, title, shape, mat, cell, mass, kind, size, why) in enumerate(things):
        rounded: bool = kind == "cylinder"
        out.shape("cargo", name, title + " About its middle.", shape, cell, simplify=0.0012 if rounded or name == "concrete-block" else 0.0006, sharp=not rounded, crease=30)
        root: Node = Node(name, (0.0, 0.0, 0.0), mesh=f"vehicles/cargo/{name}.mesh.yaml", material=f"vehicles/cargo/{mat}")
        lines: list[str] = ["type: prefab", f"name: {name}", "nodes:"]
        # a trunk is a cylinder, which is given along Y; the turn of a shape is in degrees
        radius: float = size[1] / 2
        body: dict[str, Any] = {"kind": "cylinder", "radius": radius, "half_height": size[0] / 2, "rotation": [0, 0, 90]} if rounded else {"kind": "box", "half_extents": [v / 2 for v in size]}
        root.physics = {"body": "dynamic", "mass": mass, "friction": 0.6, "linear_damping": 0, "shapes": [body]}
        root.write(lines, 2, (0.0, 0.0, 0.0), [0, 0x1000], 12 + i)
        out.add(f"cargo/{name}.rprefab", f"{title}\n{number(mass)} kg: {why}.\nIts origin is its middle: put it half its height above what it lies on.", "\n".join(lines))


def rocks(out: Writer) -> None:
    """Rocks to drive over, bedded in the ground: the origin is where they come out of it."""
    material(out, "stage/rock.rmat", "Weathered rock; the colours are those of the mesh.", base_color=[1.0, 1.0, 1.0, 1.0], metallic=0.0, roughness=0.92)
    grey: list[float] = [0.330, 0.318, 0.290]
    pale: list[float] = [0.400, 0.385, 0.350]
    things: list[tuple[str, str, list[tuple[tuple[float, float, float], tuple[float, float, float]]], int]] = [
        ("rock-low", "A flat rock, 0.25 m high.", [((0.62, 0.27, 0.50), (0.0, 0.0, 0.0)), ((0.40, 0.22, 0.42), (0.34, -0.01, 0.16))], 3),
        ("rock-high", "A rock of 0.42 m.", [((0.66, 0.44, 0.56), (0.0, -0.01, 0.0)), ((0.42, 0.33, 0.44), (-0.36, -0.02, -0.18))], 11),
        ("rock-long", "A ridge of rock, 0.33 m high and as long as a car is wide.", [((0.52, 0.34, 0.95), (0.0, 0.0, 0.0)), ((0.44, 0.28, 0.60), (0.12, 0.0, 0.62))], 23)]
    for name, title, lumps, seed in things:
        body: Shape = union(*[ellipsoid(radii, at, color=grey if i == 0 else pale) for i, (radii, at) in enumerate(lumps)], smooth=0.12, color=grey)
        # broken faces: planes that cut a little off all round, more of them upwards; then the weather
        dice: random.Random = random.Random(seed)
        cuts: list[Shape] = []
        for k in range(17):
            turn: float = 2.399963 * k + dice.uniform(-0.3, 0.3)
            up: float = dice.uniform(0.05, 0.95)
            flat: float = math.sqrt(1.0 - up * up)
            way: tuple[float, float, float] = (flat * math.cos(turn), up, flat * math.sin(turn))
            # how far the lumps reach that way
            reach: float = max(sum(w * a for w, a in zip(way, at)) + math.sqrt(sum((w * r) ** 2 for w, r in zip(way, radii))) for radii, at in lumps)
            cuts.append(make("plane", normal=list(way), offset=reach * dice.uniform(0.80, 0.95)))
        out.shape("stage", name, title + " About where it comes out of the ground.",
                  make("displace", children=[both(body, *cuts, smooth=0.012, color=grey)], amplitude=0.028, frequency=5.0, octaves=6, seed=seed, color=grey), 0.018, simplify=0.0008, shading=12)


# --- shared parts and materials ---------------------------------------------

def material(out: Writer, path: str, comment: str, **values: Any) -> None:
    lines: list[str] = ["version: 1", f"name: {os.path.basename(path)[:-5]}"]
    lines += [f"{key}: {flow(value)}" for key, value in values.items()]
    out.add(path, comment, "\n".join(lines))


def write_common(out: Writer) -> None:
    def mesh(part: str, comment: str, shape: Shape, cell: float, **more: Any) -> None:
        out.shape("common", part, comment, shape, cell, **more)

    mesh("seat", "A front seat about the hip point, facing +X.", seat(False), 0.011, simplify=0.0008, smooth=1)
    mesh("seat-sport", "A front seat with high sides, about the hip point, facing +X.", seat(True), 0.011, simplify=0.0008, smooth=1)
    mesh("gear-lever", "A gear lever about the middle of its knob; its foot stands in the console.", union(
        sphere(0.026, (0, 0, 0)), capsule((0, 0, 0), (0.03, -0.165, 0), 0.007, color=[0.7, 0.7, 0.72]), color=[0.03, 0.03, 0.032]), 0.005, simplify=0.0003)
    mesh("steering-wheel", "A steering wheel round its own Y axis, which points at the driver; +X is up.", steering_wheel(False), 0.0045, simplify=0.0003)
    mesh("steering-wheel-sport", "The same with two lower spokes.", steering_wheel(True), 0.0045, simplify=0.0003)
    for word, s in SIDES:
        mesh(f"mirror-{word}", "The shell of a door mirror about the foot of its arm.", mirror_shell(s), 0.006, simplify=0.0002)
    mesh("mirror-inside", "The shell of the inner mirror about the foot of its stem.", union(
        capsule((0.02, 0.01, 0), (0, -0.05, 0), 0.007), box((0.020, 0.062, 0.222), (0, -0.065, 0), rot=(0, 0.20, -0.10), round_=0.009), color=[0.03, 0.03, 0.032]), 0.005, simplify=0.0004)
    mesh("suspension-front", "Strut, spring, arm and track rod of a right front wheel, about its hub.", suspension(False), 0.007, simplify=0.0020)
    mesh("suspension-rear", "Strut, spring and arm of a right rear wheel, about its hub.", suspension(True), 0.007, simplify=0.0020)

    white: list[float] = [1.0, 1.0, 1.0, 1.0]
    plain: dict[str, Any] = dict(metallic=0.0, porosity=0.0)
    material(out, "common/trim.rmat", "Plastic; the colour is in the mesh.", base_color=white, roughness=0.62, **plain)
    # no sky shines through a roof, and light in a cabin is half of that outside; the green of
    # the picture leaves the roughness as it is
    out.dot("common/cabin-shade.png", (130, 255, 255))
    shade: dict[str, Any] = {"textures": {"orm": "cabin-shade.png"}}
    material(out, "common/cabin-trim.rmat", "Plastic in a cabin; the colour is in the mesh.", base_color=white, roughness=0.85, **plain, **shade)
    material(out, "common/cabin-cloth.rmat", "Seats and linings; the colour is in the mesh.", base_color=white, roughness=0.92, **plain, **shade)
    material(out, "common/cabin-leather.rmat", "The steering wheel; the colour is in the mesh.", base_color=white, roughness=0.62, **plain, **shade)
    material(out, "common/cloth.rmat", "Seats, linings, straps; the colour is in the mesh.", base_color=white, roughness=0.88, **plain)
    material(out, "common/leather.rmat", "The steering wheel; the colour is in the mesh.", base_color=white, roughness=0.50, **plain)
    material(out, "common/rubber.rmat", "Tires; the colour is in the mesh.", base_color=white, roughness=0.78, **plain)
    material(out, "common/metal.rmat", "Bare and painted metal of the running gear; the colour is in the mesh.", base_color=white, metallic=0.85, roughness=0.45, porosity=0.0)
    material(out, "common/alloy.rmat", "Bright wheels.", base_color=[0.74, 0.75, 0.77, 1.0], metallic=1.0, roughness=0.45, porosity=0.0)
    material(out, "common/rim-dark.rmat", "Dark wheels under a clear coat.", base_color=[0.055, 0.056, 0.060, 1.0], metallic=0.6, roughness=0.35, clearcoat=0.6, clearcoat_roughness=0.08, porosity=0.0)
    material(out, "common/caliper-red.rmat", "Painted calipers.", base_color=[0.55, 0.03, 0.02, 1.0], roughness=0.30, clearcoat=0.7, clearcoat_roughness=0.06, **plain)
    material(out, "common/mirror.rmat", "Silvered glass.", base_color=[0.92, 0.93, 0.93, 1.0], metallic=1.0, roughness=0.02, porosity=0.0)
    material(out, "common/gauge.rmat", "A blank dial; a game draws on it or gives it a picture.", base_color=[0.025, 0.026, 0.028, 1.0], roughness=0.55, **plain)
    glass: dict[str, Any] = dict(metallic=0.0, roughness=0.02, transmission=1.0, ior=1.52, thin_walled=True, porosity=0.0, rain_drops=1.0)
    material(out, "common/glass.rmat", "Windscreen and door panes. The colour counts on each side of the pane.", base_color=[0.86, 0.90, 0.88, 1.0], **glass)
    material(out, "common/glass-dark.rmat", "Darker panes behind the front seats.", base_color=[0.50, 0.53, 0.53, 1.0], **glass)
    material(out, "common/lens.rmat", "The clear cover of the front lamps.", base_color=[0.97, 0.98, 0.98, 1.0], **glass)
    material(out, "common/lens-smoke.rmat", "The dark cover of the rear lamps; what shines below has the colour.", base_color=[0.60, 0.56, 0.56, 1.0], **glass)
    material(out, "common/lens-red.rmat", "The red cover of the rear lamps.", base_color=[0.80, 0.12, 0.09, 1.0], **glass)
    material(out, "common/paint-machine.rmat", "The yellow paint of the machines.", base_color=[0.780, 0.420, 0.022, 1.0], roughness=0.42, clearcoat=0.5, clearcoat_roughness=0.18, rain_drops=1.0, **plain)
    material(out, "common/paint-dark.rmat", "Painted running gear of the machines; the colour is in the mesh.", base_color=white, metallic=0.1, roughness=0.55, porosity=0.0)
    material(out, "common/track.rmat", "The shoes of a chain; the colour is in the mesh.", base_color=white, metallic=0.55, roughness=0.60, porosity=0.0)
    material(out, "common/chrome.rmat", "Rods of cylinders; the colour is in the mesh.", base_color=white, metallic=1.0, roughness=0.22, porosity=0.0)
    off: dict[str, Any] = dict(metallic=0.0, porosity=0.0, roughness=0.15)
    material(out, "common/lamp-white.rmat", "Headlamps, daytime and reversing lamps; the lamp3d of the node switches the light.", base_color=[0.42, 0.43, 0.45, 1.0], emission_color=[1.0, 0.95, 0.86], emission_strength=14.0, **off)
    material(out, "common/lamp-red.rmat", "Tail and brake lamps.", base_color=[0.42, 0.012, 0.010, 1.0], emission_color=[1.0, 0.05, 0.03], emission_strength=6.0, **off)
    material(out, "common/lamp-amber.rmat", "Indicators.", base_color=[0.60, 0.24, 0.03, 1.0], emission_color=[1.0, 0.45, 0.04], emission_strength=8.0, **off)


def write_stage(out: Writer, machines: list[tuple[Machine, float]], beside: float) -> None:
    """The level that shows the machines, with the shoes of their chains laid as code would lay them."""
    lines: list[str] = [
        "type: level", "name: machines", "default_view: 3d", "environment:", "  sky: {source: equirect, path: vehicles/stage/sky.backdrop.yaml}",
        "  ibl: {enabled: true, resolution: 512}", "  ambient: {color: [0.40, 0.43, 0.48], intensity: 1.0}", "  render_quality: {level: high, exposure_compensation: 0.2}", "nodes:",
        "  - name: Sun", "    guid: 9e0a0007-0000-4000-8000-000000000001", "    visual: {kind: light, params: {light_type: directional, cast_shadows: true, intensity: 1.0}}",
        "  - name: Ground", "    guid: 9e0a0007-0000-4000-8000-000000000002", "    transform: {location: [0, -0.05, 0]}",
        "    visual: {kind: primitive, primitive: cube, material: vehicles/stage/ground.rmat, params: {size_x: 120, size_y: 0.1, size_z: 120}}",
        "    physics: {body: static, shapes: [{kind: box, half_extents: [60, 0.05, 60]}]}"]
    count: int = 2

    def guid() -> str:
        nonlocal count
        count += 1
        return f"    guid: 9e0a0007-0000-4000-8000-{count:012x}"

    lines += ["  - name: Offroader", guid(), f"    transform: {{location: [0, 0, {number(beside)}]}}", "    prefab: {source: vehicles/offroader/offroader.rprefab, storage: reference}"]
    for m, z in machines:
        lines += [f"  - name: {m.name.capitalize()}", guid(), f"    transform: {{location: [0, 0, {number(z)}]}}", f"    prefab: {{source: vehicles/{m.name}/{m.name}.rprefab, storage: reference}}"]
        for entry in m.tracks:
            track: Track = entry["track"]
            s: int = 1 if entry["side"] == "right" else -1
            for i, (x, y, turn) in enumerate(track.shoes()):
                lines += [f"  - name: {m.name}-shoe-{entry['side']}-{i}", guid(), f"    transform: {{location: {flow([x, y, z + s * track.z])}, rotation: {flow([0.0, 0.0, turn])}}}",
                          f"    visual: {{kind: mesh_asset, asset: {entry['shoe']}, material: vehicles/common/track.rmat}}"]
    out.add("stage/machines.rlevel", "The bulldozer, the excavator and the 4x4 side by side, for pictures.\n  cd data && lrgeditor -p . -l vehicles/stage/machines.rlevel", "\n".join(lines))


def main() -> int:
    if any(a in ("-h", "--help") for a in sys.argv[1:]):
        print("usage: make-vehicles.py [--check] [--license]\n\nWrites the files of the demo vehicles beside itself.\n"
              "--check only says whether they are up to date.\n\nexample: data/vehicles/make-vehicles.py --check")
        return 0
    if "--license" in sys.argv[1:]:
        print("AGPL-3.0-or-later")
        return 0
    out: Writer = Writer()
    write_common(out)
    coat: dict[str, Any] = dict(clearcoat=1.0, clearcoat_roughness=0.03, porosity=0.0, rain_drops=1.0)
    material(out, "hatchback/paint.rmat", "Blue metallic under a clear coat.", base_color=[0.030, 0.145, 0.360, 1.0], metallic=0.55, roughness=0.36, **coat)
    material(out, "coupe/paint.rmat", "Red under a clear coat.", base_color=[0.500, 0.022, 0.018, 1.0], metallic=0.25, roughness=0.38, **coat)
    material(out, "dragster/paint.rmat", "Orange under a clear coat.", base_color=[0.720, 0.200, 0.012, 1.0], metallic=0.15, roughness=0.40, **coat)
    write_car(out, 1, "hatchback", "A compact car with a tailgate: front engine, front drive. 4.1 m long, wheelbase 2.60 m, tires 205/55R16.", hatchback())
    write_car(out, 2, "coupe", "A sports car with two doors: front engine, rear drive. 4.25 m long, wheelbase 2.55 m, tires 225/45R18 in front and 255/40R18 behind.", coupe())
    material(out, "offroader/paint.rmat", "Green under a clear coat.", base_color=[0.070, 0.135, 0.075, 1.0], metallic=0.10, roughness=0.42, **coat)
    write_car(out, 3, "dragster", "A drag car in the body of a road car: front engine, rear drive. 4.6 m long, wheelbase 2.75 m, slicks of 33 x 14 inches behind, 26 x 4.5 inches in front.", dragster())
    write_car(out, 4, "offroader", "A 4x4 with two doors on a ladder frame: solid axles, low range, winch, snorkel. 4.6 m long with bumpers and spare wheel, wheelbase 2.80 m, tires 35x12.5R17.", offroader())
    material(out, "truck6x6/paint.rmat", "Sand, under a thin clear coat.", base_color=[0.440, 0.375, 0.270, 1.0], metallic=0.0, roughness=0.50, clearcoat=0.35, clearcoat_roughness=0.25, porosity=0.0, rain_drops=1.0)
    material(out, "truck6x4/paint.rmat", "Petrol blue with a clear coat.", base_color=[0.035, 0.190, 0.260, 1.0], metallic=0.0, roughness=0.42, clearcoat=0.9, clearcoat_roughness=0.06, porosity=0.0, rain_drops=1.0)
    truck6x6(out)
    truck6x4(out)
    trailer_semi(out)
    trailer_drawbar(out)
    rocks(out)
    cargo(out)
    write_stage(out, [(bulldozer(out), 0.0), (excavator(out), -4.9)], 3.6)
    return out.finish("--check" in sys.argv[1:])


if __name__ == "__main__":
    sys.exit(main())
