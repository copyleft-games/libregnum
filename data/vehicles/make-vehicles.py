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
#     ./make-vehicles.py            (writes hatchback/, coupe/, dragster/, common/)
#     ./make-vehicles.py --check    (exit 1 when a file is not what it would write)
#
# Frame: +X forward, +Y up, +Z right, metres, the origin on the ground midway
# between the axles. Only the standard library is used.

import math
import os
import sys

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

    def add(self, path: str, comment: str, body: str) -> None:
        name: str = os.path.basename(path)
        lines: list[str] = [f"# {name} - written by data/vehicles/make-vehicles.py", "#",
                            f"# Copyright {YEAR} Zach Podbielniak", "# SPDX-License-Identifier: AGPL-3.0-or-later", "#"]
        lines += [("# " + line).rstrip() for line in comment.strip().split("\n")]
        self.files[path] = "\n".join(lines) + "\n" + body.rstrip() + "\n"

    def shape(self, folder: str, name: str, comment: str, shape: Shape, cell: float,
              simplify: float = 0.0004, sharp: bool = False, crease: float = 0.0, smooth: int = 0) -> str:
        """A shape and its recipe; returns the name of the recipe."""
        self.add(f"{folder}/{name}.shape.yaml", comment, shape_text(shape))
        recipe: list[str] = [f"shape: {name}.shape.yaml", f"cell-size: {number(cell)}"]
        if smooth:
            recipe.append(f"smooth: {smooth}")
        if sharp:
            recipe.append("sharp: true")
        if simplify > 0:
            recipe.append(f"simplify: {simplify:.6f}".rstrip("0"))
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
        print(f"{len(self.files)} files, {stale} {'stale' if check else 'written'}")
        return 1 if check and stale else 0


# --- what the cars are made with --------------------------------------------

GAP: float = 0.0040     # between two panels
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
            "indicator-rear": ("Rear indicator.", "lamp-amber.rmat", (1.0, 0.45, 0.04),
                               [box((0.8, inner * 0.30, w * 0.60), (0, -inner * 0.33, s * w * 0.14))]),
            "reversing-lamp": ("Reversing lamp.", "lamp-white.rmat", (1.0, 0.98, 0.95, 0.4),
                               [box((0.8, inner * 0.90, w * 0.20), (0, 0, -s * w * 0.32))])}

    def more(self, body: Any, mesh: Any, common: str) -> None:
        """What only this car has."""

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
                 visual: Any = None, components: Any = None, note: str = "") -> None:
        self.name: str = name
        self.at: tuple[float, ...] = tuple(float(v) for v in at)
        self.rot: Any = rot
        # looked up from the folder that holds vehicles/, wherever the level is
        self.visual: Any = visual or ({"kind": "mesh_asset", "asset": mesh, "material": material} if mesh else None)
        self.components: list[Any] = components or []
        self.physics: Any = None
        self.note: str = note
        self.children: list["Node"] = []

    def add(self, *nodes: "Node") -> "Node":
        self.children.extend(nodes)
        return self

    def write(self, lines: list[str], indent: int, origin: tuple[float, ...], count: list[int], car: int) -> None:
        pad: str = " " * indent
        count[0] += 1
        if self.note:
            lines.append(f"{pad}# {self.note}")
        lines.append(f"{pad}- name: {self.name}")
        lines.append(f"{pad}  guid: 9e0a{car:04x}-0000-4000-8000-{count[0]:012x}")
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


def lamp(red: float, green: float, blue: float, glow: float = 1.0) -> list[Any]:
    return [{"type": "lamp3d", "props": {"on": False, "color-r": red, "color-g": green, "color-b": blue, "glow": glow}}]


SIDES: tuple[tuple[str, int], ...] = (("left", -1), ("right", 1))


def write_car(out: Writer, index: int, name: str, title: str, car: Car) -> None:
    """All files of one car."""

    def mesh(part: str, comment: str, shape: Shape, origin: Any = (0, 0, 0), cell: float = 0.010, **more: Any) -> str:
        return f"vehicles/{name}/" + out.shape(name, part, comment, about(origin, shape), cell, **more)

    common: str = "vehicles/common/"
    own: str = f"vehicles/{name}/"
    paint: str = own + "paint.rmat"
    dark: str = common + "trim.rmat"
    root: Node = Node(name, components=[{"type": "motor-vehicle3d", "props": {"vehicle-path": name}}])
    root.physics = {"body": "dynamic", "mass": car.mass, "friction": 0.4, "shapes": [
        {"kind": "box", "half_extents": [v / 2 for v in size], "offset": at} | ({"rotation": [0, 0, turn]} if turn else {})
        for size, at, turn in car.boxes] + car.rollers}

    # the shell with what is fixed to it
    body: Node = Node("body", mesh=mesh("body", "The painted shell: hollow, open where doors, bonnet, boot, bumpers, lamps and panes are.", car.body(), cell=0.0085, simplify=0.00035), material=paint)
    body.add(Node("body-trim", mesh=mesh("body-trim", "Dark parts of the shell: frames of the panes, sills, the strip below the windscreen.", car.body_black(), cell=0.0075, simplify=0.0009), material=dark))
    body.add(Node("lining", mesh=mesh("lining", "What covers the shell inside, and what is seen through the gaps between the panels.", car.lining(), cell=0.0095, simplify=0.0014), material=common + "cloth.rmat"))
    body.add(Node("underbody", mesh=mesh("underbody", "Floor, wheel houses, bulkheads, cross members and tank.", car.under(), cell=0.016, simplify=0.0025), material=dark))
    body.add(Node("interior", mesh=mesh("interior", "Console, tunnel, hand brake and the shelf behind the seats.", car.interior(), cell=0.009, simplify=0.0008), material=dark))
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
    bonnet: Node = Node("bonnet", hinge, mesh=mesh("bonnet", "The bonnet; it opens about Z at its rear edge, positive upwards.", cut(both(car.skin(), car.bonnet(), smooth=EDGE), *[grow(0.003, x) for x in car.lamps()], *car.bonnet_cuts, smooth=EDGE), hinge, cell=0.0080, simplify=0.00035), material=paint)
    body.add(bonnet)
    hinge = (car.boot_hinge[0], car.boot_hinge[1], 0.0)
    boot: Node = Node("boot", hinge, mesh=mesh("boot", "Boot lid or tailgate; it opens about Z at its upper front edge, negative upwards.", car.boot_paint(), hinge, cell=0.0080, simplify=0.00035), material=paint)
    boot.add(Node("boot-trim", hinge, mesh=mesh("boot-trim", "Lining of the boot lid and the dark edge of its pane.", car.boot_black(), hinge, cell=0.012, simplify=0.0008), material=dark))
    (boot if car.rear_in_boot else body).add(rear)
    body.add(boot)

    # doors: hinge at the front edge, about Y
    for word, s in SIDES:
        x: float = car.door_line[1][0] + 0.02
        hinge = (x, 0.6, s * (car.side_z(x, 0.6) - 0.045))
        door: Node = Node(f"door-{word}", hinge, mesh=mesh(f"door-{word}", f"The {word} door; it opens about Y at its front edge, {'positive' if s > 0 else 'negative'} outwards.", car.door_paint(s), hinge, cell=0.0080, simplify=0.00035), material=paint)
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
        body.add(Node(f"bumper-{word}", at, mesh=mesh(f"bumper-{word}", f"The {word} bumper.", car.bumper_paint(front), at, cell=0.0080, simplify=0.00035), material=paint).add(
            Node(f"bumper-trim-{word}", at, mesh=mesh(f"bumper-trim-{word}", "Grilles and the dark lower edge.", car.bumper_black(front), at, cell=0.009, simplify=0.0009), material=dark)))

    # lamps
    for word, s in SIDES:
        lx, ly, lz = car.headlamp[1]
        at = (lx, ly, s * lz)
        size: Any = car.headlamp[0]
        body.add(Node(f"headlamp-housing-{word}", at, mesh=mesh(f"headlamp-housing-{word}", "The bowl of the front lamps.", car.lamp_housing(True, s), at, cell=0.006, simplify=0.0022), material=dark))
        head: Node = Node(f"headlamp-{word}", at, mesh=mesh(f"headlamp-{word}", "What shines in the headlamp.", union(
            *[car.lamp_part(True, s, 0.030, 0.014, tube("x", car.projector, 0.8, (0, car.projector_y, s * z))) for z in car.projectors]), at, cell=0.006, simplify=0.0004), material=common + "lamp-white.rmat", components=lamp(1.0, 0.95, 0.86))
        head.add(Node(f"headlamp-beam-{word}", (lx + 0.32, ly, s * (lz - 0.03)), rot=(-0.022, -QUARTER, 0),
                      visual={"kind": "light", "params": {"light_type": "spot", "beam": "dipped", "intensity": 3.4, "range": 45, "outer-angle": 50, "cast_shadows": True}}))
        body.add(head)
        body.add(Node(f"daylight-{word}", at, mesh=mesh(f"daylight-{word}", "Daytime lamp: a strip along the lower edge.", car.lamp_part(True, s, 0.016, 0.012, *car.daylight(s, size)), at, cell=0.005, simplify=0.0004), material=common + "lamp-white.rmat", components=lamp(1.0, 0.98, 0.95, 0.5)))
        body.add(Node(f"indicator-front-{word}", at, mesh=mesh(f"indicator-front-{word}", "Front indicator: a strip along the outer edge.", car.lamp_part(True, s, 0.022, 0.012, *car.blinker(s, size)), at, cell=0.005, simplify=0.0004), material=common + "lamp-amber.rmat", components=lamp(1.0, 0.45, 0.04)))
        body.add(Node(f"headlamp-lens-{word}", at, mesh=mesh(f"headlamp-lens-{word}", "The clear cover of the front lamps.", car.slab(car.lamp_front(s), 0.0005, 0.012, 0.0005), at, cell=0.0045, simplify=0.0003), material=common + "lens.rmat"))
    for word, s in SIDES:
        lx, ly, lz = car.tail_lamp[1]
        at = (lx, ly, s * lz)
        body.add(Node(f"tail-lamp-housing-{word}", at, mesh=mesh(f"tail-lamp-housing-{word}", "The bowl of the rear lamps.", car.lamp_housing(False, s), at, cell=0.006, simplify=0.0022), material=dark))
        for part, (text, material, tint, items) in car.rear_lights(s).items():
            node: Node = Node(f"{part}-{word}", at, mesh=mesh(f"{part}-{word}", text, car.lamp_part(False, s, 0.018, 0.012, *items), at, cell=0.005, simplify=0.0004), material=common + material, components=lamp(*tint))
            body.add(node)
        body.add(Node(f"tail-lamp-lens-{word}", at, mesh=mesh(f"tail-lamp-lens-{word}", "The cover of the rear lamps.", car.slab(car.lamp_rear(s), 0.0005, 0.012, 0.0005), at, cell=0.0045, simplify=0.0003), material=common + car.tail_lens))

    # wipers: about the normal of the glass
    for (word, _), z in zip(SIDES, car.wipers):
        spot, turn = car.on_screen(car.screen[0][0] - 0.012, z)
        body.add(Node(f"wiper-{word}", spot, turn, mesh=mesh(f"wiper-{word}", "A wiper about its spindle; -Y sweeps it up the glass.", wiper(car.wiper_length[0 if word == "left" else 1], car.screen[2]), cell=0.004, simplify=0.0004), material=dark))

    # the cabin
    dx, dy = car.dash
    zd: float = car.driver
    dash: Node = Node("dashboard", (dx, dy, 0), mesh=mesh("dashboard", "The dashboard about the middle of its upper rear edge.", both(car_dash(car), about((dx, dy, 0), grow(-0.05, car.solid()))), cell=0.0045, simplify=0.0006), material=dark)
    for gauge, r, y, z in GAUGES:
        dash.add(Node(gauge, (dx + 0.036, dy + y, zd + z), (0, 0, 1.45), visual={"kind": "primitive", "primitive": "cylinder", "material": common + "gauge.rmat", "params": {"radius": r, "height": 0.004}}))
    body.add(dash)
    wx, wy = car.wheel_at
    body.add(Node("steering-wheel", (wx, wy, zd), (0, 0, car.column), mesh=common + ("steering-wheel-sport" if car.sport else "steering-wheel") + ".mesh.yaml", material=common + "leather.rmat"))
    # for the feet and the hand; a car with a clutch pedal adds the third
    for word, z, wide, high in (("throttle", 0.095, 0.045, 0.13), ("brake", -0.020, 0.085, 0.06), ("clutch", -0.140, 0.062, 0.06)):
        at, turn, shape = car.pedal(z, wide, high)
        recipe: str = f"vehicles/{name}/" + out.shape(name, f"pedal-{word}", f"The {word} pedal about the middle of its face; +X is the way it is pressed.", shape, 0.0045, simplify=0.0004)
        if word != "clutch":
            body.add(Node(f"pedal-{word}", at, (0, 0, turn), mesh=recipe, material=dark))
    lx, ly = car.lever()
    body.add(Node("gear-lever", (lx - 0.03, ly + 0.165, 0), mesh=common + "gear-lever.mesh.yaml", material=common + "leather.rmat"))
    hx, hy = car.hip
    for word, s in SIDES:
        body.add(Node(f"seat-{word}", (hx, hy, s * abs(zd)), mesh=common + ("seat-sport" if car.sport else "seat") + ".mesh.yaml", material=common + "cloth.rmat"))
    if car.rear_seat:
        rx, ry, rs = car.rear_seat
        body.add(Node("seat-rear", (rx, ry, 0), mesh=mesh("seat-rear", "The rear seat about the hip points.", union(bench(), scale=float(rs)) if rs != 1 else bench(), cell=0.013, simplify=0.0012), material=common + "cloth.rmat"))
    px, py = car.mirror_in
    body.add(Node("mirror-inside", (px, py, 0), mesh=common + "mirror-inside.mesh.yaml", material=dark).add(
        Node("mirror-glass-inside", (px - 0.013, py - 0.065, 0), rot=(0, 0.20, -0.10), visual={"kind": "primitive", "primitive": "cube", "material": common + "mirror.rmat", "params": {"size_x": 0.002, "size_y": 0.050, "size_z": 0.205}})))
    body.add(Node("driver", (hx, hy, zd), note="where the hips of the driver belong"))

    # exhaust
    pipe, end = car.exhaust
    body.add(Node("exhaust-pipe", mesh=mesh("exhaust-pipe", "Pipe, silencer and tail pipe.", pipe, cell=0.0075, simplify=0.0006), material=common + "metal.rmat").add(
        Node("exhaust", end, (0, math.pi, 0), note="the open end; gas leaves along +X of this node")))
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
        mesh(spec["name"] + "-tire", f"The {word_row} tire, {spec['size']}, about its hub.", tire(*spec["tire"]), cell=spec["cells"][0], simplify=0.0018, sharp=True, crease=30)
        mesh(spec["name"] + "-rim", f"The {word_row} rim about its hub, its face toward +Z.", rim_shape(*spec["rim"]), cell=spec["cells"][1], simplify=0.0009, sharp=True)
        mesh(spec["name"] + "-disc", f"The {word_row} brake disc.", disc(spec["disc"]), cell=0.005, simplify=0.0013, sharp=True, crease=30)
        mesh(spec["name"] + "-caliper", f"The {word_row} brake caliper, at the front of the disc.", caliper(spec["disc"]), cell=0.006, simplify=0.0005)

    comment: str = title + "\n\n" + FRAME + "\nNodes (docs/modules/automotive/models.org says what each is for):\n" + "\n".join("  " + n for n in root.names())
    lines: list[str] = ["type: prefab", f"name: {name}", "nodes:"]
    root.write(lines, 2, (0.0, 0.0, 0.0), [0], index)
    out.add(f"{name}/{name}.rprefab", comment, "\n".join(lines))


FRAME: str = """+X is forward, +Y up, +Z right; metres; the origin is on the ground midway
between the axles. A node's origin is its hinge, spindle or hub. Hubs steer
about Y and move with the suspension, wheels turn about Z. Lamps are switched
by "on" of their lamp3d component.
"""


def car_dash(car: Car) -> Shape:
    return dashboard(car.driver, 1.62)


# --- the cars ---------------------------------------------------------------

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
        mass=1230, floor=0.165, soft=0.16, skirt=0.235, sport=False, across=True, well=0.52,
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
        mass=1390, floor=0.130, soft=0.17, skirt=0.200, sport=True, across=False, well=0.54,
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
        mass=1390, floor=0.150, soft=0.13, skirt=0.215, sport=True, across=False, well=0.44,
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
    off: dict[str, Any] = dict(metallic=0.0, porosity=0.0, roughness=0.15)
    material(out, "common/lamp-white.rmat", "Headlamps, daytime and reversing lamps; the lamp3d of the node switches the light.", base_color=[0.42, 0.43, 0.45, 1.0], emission_color=[1.0, 0.95, 0.86], emission_strength=14.0, **off)
    material(out, "common/lamp-red.rmat", "Tail and brake lamps.", base_color=[0.42, 0.012, 0.010, 1.0], emission_color=[1.0, 0.05, 0.03], emission_strength=6.0, **off)
    material(out, "common/lamp-amber.rmat", "Indicators.", base_color=[0.60, 0.24, 0.03, 1.0], emission_color=[1.0, 0.45, 0.04], emission_strength=8.0, **off)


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
    write_car(out, 3, "dragster", "A drag car in the body of a road car: front engine, rear drive. 4.6 m long, wheelbase 2.75 m, slicks of 33 x 14 inches behind, 26 x 4.5 inches in front.", dragster())
    return out.finish("--check" in sys.argv[1:])


if __name__ == "__main__":
    sys.exit(main())
