#!/usr/bin/env python3
# make-campfire.py - writes campfire.rlevel: logs, stones and what burns on them
#
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# python3 make-campfire.py            write it
# python3 make-campfire.py --check    whether it is what this writes
"""Lays a camp fire: two logs on the ground, five leant together, stones round them."""
import math
import random
import sys
from pathlib import Path

HEAD: str = """# campfire.rlevel - a camp fire at night, for examples/campfire.c; written by make-campfire.py
#
# Look at it in the editor: lrgeditor -p data -l campfire.rlevel
#
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
type: level
name: campfire
default_view: 3d
environment:
  sky: {source: gradient, zenith: [0.015, 0.022, 0.050], horizon: [0.050, 0.060, 0.090], ground: [0.010, 0.011, 0.014]}
  ambient: {color: [0.05, 0.06, 0.09], intensity: 1.0}
  render_quality: {level: high}
nodes:
  # the moon
  - name: Sun
    transform: {rotation: [0.9, 0.6, 0]}
    visual: {kind: light, params: {light_type: directional, cast_shadows: true, intensity: 0.05, color: [0.65, 0.75, 1.0]}}
  - name: Wind
    transform: {location: [0, -0.1, 0]}
    components:
      - {type: air-flow3d, props: {size-x: 40, size-y: 16, size-z: 40, cell: 0.25, wind-speed: 1.0, turbulence: 1.0, seed: 4}}
  - name: Air
    transform: {location: [0, 6, 0]}
    components:
      - {type: air-sound3d, props: {size-x: 40, size-y: 14, size-z: 40, cell: 1, full-scale: 96, ears: speakers}}
  - name: Floor
    transform: {location: [0, -0.5, 0]}
    components:
      - {type: rigid-body3d, props: {body-kind: static}}
      - {type: collider3d, props: {kind: box, half-extent-x: 60, half-extent-y: 0.5, half-extent-z: 30}}
  - name: Land
    transform: {location: [0, -0.05, 0]}
    components:
      - {type: landscape3d, props: {landscape-path: range.landscape.yaml}}
"""


def node(name: str, at: tuple[float, float, float], turn: tuple[float, float, float], rest: str) -> str:
    return (f"  - name: {name}\n    transform: {{location: [{at[0]:.4f}, {at[1]:.4f}, {at[2]:.4f}], "
            f"rotation: [{turn[0]:.4f}, {turn[1]:.4f}, {turn[2]:.4f}]}}\n{rest}")


def log(name: str, a: tuple[float, float, float], b: tuple[float, float, float], radius: float, watts: float) -> str:
    """A log from a to b, along the Y of its node, and what burns on it."""
    d = [b[k] - a[k] for k in range(3)]
    length: float = math.sqrt(sum(v * v for v in d))
    d = [v / length for v in d]
    middle = tuple(0.5 * (a[k] + b[k]) for k in range(3))
    # X, then Y, then Z: Y is turned to z over X, then round Z
    tip: float = math.asin(max(-1.0, min(1.0, d[2])))
    roll: float = math.atan2(-d[0], d[1])
    rest: str = (f"    visual: {{kind: primitive, primitive: cylinder, material: fire/log.texture.yaml, params: {{radius: {radius}, height: {length:.4f}}}}}\n"
                 f"    physics: {{body: static, shapes: [{{kind: cylinder, radius: {radius}, height: {length:.4f}}}]}}\n"
                 f"    children:\n      - name: {name}Fire\n        transform: {{rotation: [0, 0, 1.5708]}}\n        components:\n"
                 f"          - {{type: flame3d, props: {{kind: wood, watts: {watts:g}, radius: {radius + 0.012:.4f}, length: {0.62 * length:.4f}, cell: 0.02}}}}\n")
    return node(name, middle, (tip, 0.0, roll), rest)


def stub(name: str, at: tuple[float, float, float], turn: tuple[float, float, float], radius: float, length: float) -> str:
    """What is left of a log in the morning"""
    return (f"      - name: {name}\n        transform: {{location: [{at[0]:.4f}, {at[1]:.4f}, {at[2]:.4f}], rotation: [{turn[0]:.3f}, {turn[1]:.3f}, {turn[2]:.3f}]}}\n"
            f"        visual: {{kind: primitive, primitive: cylinder, material: fire/coal.texture.yaml, params: {{radius: {radius:.4f}, height: {length:.4f}}}}}\n")


def write() -> str:
    rng = random.Random(11)
    out: str = HEAD
    out += "  # two logs on the ground, and five that lean on each other\n"
    out += log("Log0", (-0.28, 0.055, -0.11), (0.28, 0.055, -0.08), 0.055, 13000)
    out += log("Log1", (-0.27, 0.055, 0.12), (0.29, 0.055, 0.09), 0.055, 13000)
    for i in range(5):
        turn: float = 2.0 * math.pi * i / 5.0 + 0.3
        foot = (0.26 * math.cos(turn), 0.04, 0.26 * math.sin(turn))
        top = (-0.05 * math.cos(turn + 0.5), 0.46 + 0.05 * rng.random(), -0.05 * math.sin(turn + 0.5))
        out += log(f"Log{i + 2}", foot, top, 0.032 + 0.010 * rng.random(), 13000)
    # hours later, which the example shows instead of the logs
    out += ("  - name: Embers\n    transform: {location: [0, -5, 0]}\n    children:\n"
            "      - name: Bed\n        transform: {location: [0, 0.012, 0], scale: [0.66, 0.05, 0.60]}\n        visual: {kind: primitive, primitive: cylinder, material: fire/ash.texture.yaml, params: {radius: 0.5, height: 0.5}}\n")
    for i in range(34):
        turn = 6.2832 * rng.random()
        far = 0.24 * math.sqrt(rng.random())
        size = 0.035 + 0.04 * rng.random()
        out += (f"      - name: Coal{i}\n        transform: {{location: [{far * math.cos(turn):.4f}, {0.022 + 0.02 * rng.random():.4f}, {far * math.sin(turn):.4f}], rotation: [{3 * rng.random():.3f}, {6 * rng.random():.3f}, 0], "
                f"scale: [{size:.3f}, {size:.3f}, {size:.3f}]}}\n        visual: {{kind: mesh_asset, asset: vehicles/stage/rock-{('low', 'high', 'long')[i % 3]}.mesh.yaml, material: fire/coal.texture.yaml}}\n")
    for i in range(6):
        turn = 2.0 * math.pi * (i + 0.6 * rng.random()) / 6.0
        far: float = 0.10 + 0.10 * rng.random()
        out += stub(f"Stub{i}", (far * math.cos(turn), 0.045 + 0.012 * rng.random(), far * math.sin(turn)), (1.45 + 0.2 * rng.random(), -turn + 0.4 * rng.random(), 0.0), 0.022 + 0.014 * rng.random(), 0.16 + 0.12 * rng.random())
    out += ("      - name: LastFire\n        transform: {location: [0.03, 0.07, 0]}\n        components:\n"
            "          - {type: flame3d, props: {material: pine, moisture: 0.35, watts: 2500, radius: 0.09, lit: false, cell: 0.02, embers: 0.5}}\n"
            "      - name: Glow\n        transform: {location: [0, 0.16, 0]}\n        visual: {kind: light, params: {light_type: point, intensity: 0.0, range: 2.5, color: [1.0, 0.30, 0.08]}}\n")
    out += "  # stones round them\n"
    for i in range(11):
        turn = 2.0 * math.pi * (i + 0.25 * rng.random()) / 11.0
        size: float = 0.20 + 0.07 * rng.random()
        kind: str = ("low", "high", "long")[i % 3]
        at = (0.52 * math.cos(turn), 0.02, 0.52 * math.sin(turn))
        out += (f"  - name: Stone{i}\n    transform: {{location: [{at[0]:.4f}, {at[1]:.4f}, {at[2]:.4f}], "
                f"rotation: [0, {rng.uniform(0, 6.28):.3f}, 0], scale: [{size:.3f}, {size:.3f}, {size:.3f}]}}\n"
                f"    visual: {{kind: mesh_asset, asset: vehicles/stage/rock-{kind}.mesh.yaml, material: vehicles/stage/rock.rmat}}\n")
    return out


def main() -> int:
    path: Path = Path(__file__).with_name("campfire.rlevel")
    text: str = write()
    if "--check" in sys.argv:
        return 0 if path.read_text() == text else 1
    path.write_text(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
