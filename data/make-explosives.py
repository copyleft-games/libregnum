#!/usr/bin/env python3
# make-explosives.py - writes grenades, a well, a wheelbarrow and the levels of two examples
#
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# python3 make-explosives.py            write them
# python3 make-explosives.py --check    whether they are what this writes
"""Props of data/explosives/ and smoke-screen.rlevel, oil-well.rlevel. They are only shapes: nothing in here says how such things are made."""
import math
import random
import sys
from pathlib import Path

HERE: Path = Path(__file__).resolve().parent
FILES: dict[str, str] = {}


def head(name: str, about: str) -> str:
    return (f"# {name} - written by data/make-explosives.py\n#\n# Copyright 2026 Zach Podbielniak\n"
            f"# SPDX-License-Identifier: AGPL-3.0-or-later\n#\n# {about}\n")


def shape(name: str, about: str, cell: float, body: str) -> None:
    FILES[f"explosives/{name}.shape.yaml"] = head(f"{name}.shape.yaml", about) + "version: 1\nshape:\n  type: union\n  smooth: 0.0015\n  children:\n" + body
    FILES[f"explosives/{name}.mesh.yaml"] = head(f"{name}.mesh.yaml", f"See {name}.shape.yaml.") + f"shape: {name}.shape.yaml\ncell-size: {cell}\nsimplify: {cell * 0.04:.6f}\nsimplify-shading: 12\n"


def paint(name: str, about: str, color: tuple[float, float, float], metallic: float, rough: float) -> None:
    FILES[f"explosives/{name}.rmat"] = (head(f"{name}.rmat", about) + f"version: 1\nname: {name}\nbase_color: [{color[0]}, {color[1]}, {color[2]}, 1]\nmetallic: {metallic}\nroughness: {rough}\nporosity: 0\nrain_drops: 1\n")


def grenade(name: str, about: str, kind: str, body: str, material: str, radius: float, half: float, mass: float, props: str) -> None:
    shape(name, about, 0.0016, body)
    FILES[f"explosives/{name}.rprefab"] = (
        head(f"{name}.rprefab", about + " Give it a speed with lrg_grenade_component_throw().") +
        f"type: prefab\nname: {name}\nnodes:\n  - name: {''.join(p.capitalize() for p in name.split('-'))}\n"
        f"    visual: {{kind: mesh_asset, asset: explosives/{name}.mesh.yaml, material: explosives/{material}.rmat}}\n"
        f"    components:\n"
        f"      - {{type: rigid-body3d, props: {{body-kind: dynamic, mass: {mass}, friction: 0.6, restitution: 0.25, linear-damping: 0.05, angular-damping: 1.8}}}}\n"
        f"      - {{type: collider3d, props: {{kind: capsule, radius: {radius}, half-height: {half}}}}}\n"
        f"      - {{type: grenade3d, props: {{kind: {kind}{props}}}}}\n")


def props() -> None:
    paint("olive", "Paint of things that should not be seen.", (0.115, 0.125, 0.065), 0.0, 0.55)
    paint("smoke-can", "A light grey tin.", (0.30, 0.32, 0.31), 0.35, 0.42)
    paint("flash-steel", "Bare dark steel.", (0.20, 0.20, 0.21), 0.9, 0.45)
    paint("thermite-red", "A red tin.", (0.38, 0.045, 0.030), 0.2, 0.45)
    paint("bottle-brown", "Brown glass.", (0.09, 0.035, 0.010), 0.0, 0.12)
    paint("rusty-steel", "Steel that stood outside.", (0.19, 0.105, 0.065), 0.45, 0.78)
    paint("valve-red", "Paint of a hand wheel.", (0.42, 0.035, 0.025), 0.1, 0.45)
    paint("barrow-green", "Paint of a wheelbarrow.", (0.045, 0.16, 0.075), 0.15, 0.42)
    paint("crate-wood", "Boards of a box.", (0.46, 0.33, 0.185), 0.0, 0.80)
    paint("board-white", "Plywood that was painted.", (0.70, 0.69, 0.64), 0.0, 0.72)
    paint("handle-wood", "Ash that hands have polished.", (0.42, 0.27, 0.13), 0.0, 0.50)
    paint("tyre", "Rubber.", (0.028, 0.028, 0.030), 0.0, 0.85)
    fuze: str = ("    - {type: cylinder, radius: 0.0105, height: 0.022, round: 0.002, location: [0, %s, 0]}\n"
                 "    - {type: box, size: [0.012, 0.0022, 0.030], round: 0.0008, location: [0, %s, 0.012]}\n"
                 "    - {type: box, size: [0.012, %s, 0.0022], round: 0.0008, location: [0, %s, %s], rotation: [0.06, 0, 0]}\n"
                 "    - {type: torus, radius: 0.012, radius2: 0.0012, location: [0.020, %s, 0], rotation: [1.5708, 0, 0]}\n")
    grenade("frag-grenade", "A round hand grenade.", "fragmentation",
            "    - {type: ellipsoid, radii: [0.0318, 0.0345, 0.0318]}\n    - {type: torus, radius: 0.0312, radius2: 0.0014}\n" + fuze % (0.040, 0.052, 0.058, 0.026, 0.034, 0.044),
            "olive", 0.032, 0.006, 0.40, "")
    can: str = "    - {type: cylinder, radius: 0.0305, height: 0.112, round: 0.004}\n    - {type: torus, radius: 0.0300, radius2: 0.0014, location: [0, 0.050, 0]}\n    - {type: torus, radius: 0.0300, radius2: 0.0014, location: [0, -0.050, 0]}\n"
    for name, about, kind, material, mass, more in (
            ("smoke-grenade", "A tin that gives white smoke for a minute.", "smoke", "smoke-can", 0.54, ""),
            ("smoke-grenade-red", "A tin that gives red smoke for a minute.", "smoke", "smoke-can", 0.54, ', color: "#c8302a"'),
            ("smoke-grenade-green", "A tin that gives green smoke for a minute.", "smoke", "smoke-can", 0.54, ', color: "#3aa045"'),
            ("smoke-grenade-violet", "A tin that gives violet smoke for a minute.", "smoke", "smoke-can", 0.54, ', color: "#7a3fb0"'),
            ("flash-grenade", "A tube with holes that blinds and deafens.", "flash", "flash-steel", 0.24, ", fuse: 1.6"),
            ("thermite-grenade", "A tin that burns through what it lies on.", "thermite", "thermite-red", 0.90, ", fuse: 2")):
        grenade(name, about, kind, can + fuze % (0.066, 0.078, 0.070, 0.044, 0.0345, 0.070), material, 0.031, 0.026, mass, more)
    grenade("fire-bottle", "A bottle that breaks, and burns where it does.", "incendiary",
            "    - {type: cylinder, radius: 0.037, height: 0.150, round: 0.010}\n    - {type: cone, radius: 0.034, radius2: 0.013, height: 0.060, round: 0.004, location: [0, 0.098, 0]}\n"
            "    - {type: cylinder, radius: 0.0135, height: 0.070, round: 0.002, location: [0, 0.150, 0]}\n    - {type: torus, radius: 0.0135, radius2: 0.002, location: [0, 0.180, 0]}\n",
            "bottle-brown", 0.037, 0.055, 0.75, ", impact: true, fuse: 6")

    # what is left of a well head: casing, flanges, a broken off spool with its valve
    ring: str = ""
    for y, r, h in ((0.05, 0.42, 0.10), (0.34, 0.34, 0.07), (0.43, 0.34, 0.07), (0.88, 0.30, 0.07), (0.97, 0.30, 0.07)):
        ring += f"    - {{type: cylinder, radius: {r}, height: {h}, round: 0.008, location: [0, {y}, 0]}}\n"
        for i in range(12):
            a: float = 2.0 * math.pi * i / 12.0
            ring += f"    - {{type: cylinder, radius: 0.018, height: {h + 0.05:.3f}, round: 0.003, location: [{(r - 0.045) * math.cos(a):.4f}, {y}, {(r - 0.045) * math.sin(a):.4f}]}}\n"
    shape("well-head", "The lower half of a well head, broken off above its second spool.", 0.012,
          ring + "    - {type: cylinder, radius: 0.24, height: 0.60, round: 0.01, location: [0, 0.16, 0]}\n    - {type: cylinder, radius: 0.175, height: 0.45, round: 0.01, location: [0, 0.66, 0]}\n"
          "    - {type: shell, thickness: 0.024, children: [{type: cylinder, radius: 0.115, height: 0.34, location: [0, 1.10, 0]}]}\n"
          "    - {type: capsule, from: [0.16, 0.66, 0], to: [0.62, 0.66, 0], radius: 0.055}\n    - {type: cylinder, radius: 0.12, height: 0.05, round: 0.005, location: [0.60, 0.66, 0], rotation: [0, 0, 1.5708]}\n"
          "    - {type: cylinder, radius: 0.12, height: 0.05, round: 0.005, location: [0.66, 0.66, 0], rotation: [0, 0, 1.5708]}\n")
    shape("hand-wheel", "Of a valve.", 0.006,
          "    - {type: torus, radius: 0.17, radius2: 0.014}\n    - {type: capsule, from: [-0.17, 0, 0], to: [0.17, 0, 0], radius: 0.010}\n    - {type: capsule, from: [0, 0, -0.17], to: [0, 0, 0.17], radius: 0.010}\n"
          "    - {type: cylinder, radius: 0.030, height: 0.06, round: 0.006}\n")
    shape("bent-pipe", "A length of drill pipe that was thrown about.", 0.016,
          "    - type: bend\n      axis: y\n      toward: x\n      angle: 0.28\n      from: -1.4\n      to: 1.4\n      children:\n        - {type: cylinder, radius: 0.064, height: 4.2}\n"
          "    - {type: cylinder, radius: 0.088, height: 0.22, round: 0.01, location: [-0.27, 2.02, 0], rotation: [0, 0, 0.39]}\n")
    # a wheelbarrow that looks along +X, its wheel at the front, its feet at 0
    shape("barrow-tray", "The tray of a wheelbarrow.", 0.010,
          "    - type: subtract\n      smooth: 0.004\n      children:\n"
          "        - type: taper\n          axis: y\n          from: -0.16\n          to: 0.16\n          scale_from: 0.72\n          scale_to: 1.08\n          children:\n            - {type: box, size: [0.86, 0.30, 0.62], round: 0.07}\n"
          "        - type: taper\n          axis: y\n          from: -0.16\n          to: 0.16\n          scale_from: 0.72\n          scale_to: 1.08\n          children:\n            - {type: box, size: [0.82, 0.34, 0.58], round: 0.06, location: [0, 0.045, 0]}\n")
    shape("barrow-frame", "Its shafts, legs and stays.", 0.008,
          "    - {type: capsule, from: [0.62, 0.20, 0.07], to: [-0.95, 0.52, 0.29], radius: 0.018}\n    - {type: capsule, from: [0.62, 0.20, -0.07], to: [-0.95, 0.52, -0.29], radius: 0.018}\n"
          "    - {type: capsule, from: [-0.25, 0.38, 0.20], to: [-0.36, 0.015, 0.24], radius: 0.014}\n    - {type: capsule, from: [-0.25, 0.38, -0.20], to: [-0.36, 0.015, -0.24], radius: 0.014}\n"
          "    - {type: capsule, from: [-0.36, 0.015, 0.24], to: [-0.36, 0.015, -0.24], radius: 0.014}\n    - {type: capsule, from: [0.62, 0.20, 0.09], to: [0.62, 0.20, -0.09], radius: 0.014}\n"
          "    - {type: capsule, from: [0.30, 0.27, 0.12], to: [0.40, 0.46, 0.14], radius: 0.011}\n    - {type: capsule, from: [0.30, 0.27, -0.12], to: [0.40, 0.46, -0.14], radius: 0.011}\n")
    shape("barrow-wheel", "Its wheel.", 0.006, "    - {type: torus, radius: 0.150, radius2: 0.046}\n    - {type: cylinder, radius: 0.125, height: 0.020, round: 0.006}\n    - {type: cylinder, radius: 0.030, height: 0.13, round: 0.006}\n")
    shape("water-cannon", "A nozzle on three legs that looks along -Z; the origin is its joint.", 0.007,
          "    - {type: cone, radius: 0.050, radius2: 0.030, height: 0.50, round: 0.004, location: [0, 0, -0.30], rotation: [-1.5708, 0, 0]}\n    - {type: torus, radius: 0.036, radius2: 0.010, location: [0, 0, -0.55], rotation: [1.5708, 0, 0]}\n"
          "    - {type: sphere, radius: 0.085}\n    - {type: capsule, from: [0, 0, 0.05], to: [0, -0.10, 0.34], radius: 0.048}\n    - {type: capsule, from: [0, -0.10, 0.34], to: [0.10, -0.62, 0.95], radius: 0.046}\n    - {type: capsule, from: [0.10, -0.62, 0.95], to: [0.5, -0.64, 3.2], radius: 0.046}\n"
          "    - {type: capsule, from: [0, -0.05, -0.02], to: [0.34, -0.66, -0.34], radius: 0.020}\n    - {type: capsule, from: [0, -0.05, -0.02], to: [-0.34, -0.66, -0.34], radius: 0.020}\n    - {type: capsule, from: [0, -0.05, 0.02], to: [0, -0.66, 0.42], radius: 0.020}\n")
    boards: str = ""
    for i in range(4):
        y: float = -0.0975 + 0.065 * i
        boards += f"    - {{type: box, size: [0.44, 0.059, 0.022], round: 0.002, location: [0, {y:.4f}, 0.139]}}\n    - {{type: box, size: [0.44, 0.059, 0.022], round: 0.002, location: [0, {y:.4f}, -0.139]}}\n"
        boards += f"    - {{type: box, size: [0.022, 0.059, 0.256], round: 0.002, location: [0.209, {y:.4f}, 0]}}\n    - {{type: box, size: [0.022, 0.059, 0.256], round: 0.002, location: [-0.209, {y:.4f}, 0]}}\n"
        boards += f"    - {{type: box, size: [0.44, 0.020, 0.066], round: 0.002, location: [0, 0.140, {-0.105 + 0.07 * i:.4f}]}}\n"
    for x in (-0.17, 0.17):
        for z in (-0.156, 0.156):
            boards += f"    - {{type: box, size: [0.050, 0.262, 0.018], round: 0.002, location: [{x}, 0, {z}]}}\n"
    shape("crate", "A wooden box with a lid.", 0.005, boards + "    - {type: box, size: [0.40, 0.24, 0.25], location: [0, -0.01, 0]}\n")


ENV: str = """  sky: {{source: gradient, zenith: [{z}], horizon: [{h}], ground: [{g}]}}
  ambient: {{color: [{a}], intensity: 1.0}}
  render_quality: {{level: high}}
"""


def level(name: str, about: str, env: str, more: str) -> str:
    return head(f"{name}.rlevel", about) + f"type: level\nname: {name}\ndefault_view: 3d\nenvironment:\n{env}" + more


def smoke_screen() -> str:
    env: str = ENV.format(z="0.16, 0.29, 0.56", h="0.56, 0.64, 0.76", g="0.10, 0.11, 0.09", a="0.44, 0.50, 0.60")
    out: str = """materials: {trajectory: on, projectiles: on, breaking: on, flames: on, fragments: on}
nodes:
  - name: Sun
    transform: {rotation: [-0.80, -0.85, 0]}
    visual: {kind: light, params: {light_type: directional, cast_shadows: true, intensity: 2.0, color: [1.0, 0.95, 0.86]}}
  - name: Wind
    transform: {location: [0, -0.1, 0]}
    components:
      - {type: air-flow3d, props: {size-x: 40, size-y: 16, size-z: 40, cell: 0.5, wind-speed: 2.0, wind-heading: 0, turbulence: 0.6, seed: 9}}
  - name: Air
    transform: {location: [0, 6, 0]}
    components:
      - {type: air-sound3d, props: {size-x: 40, size-y: 14, size-z: 40, cell: 1, full-scale: 126, ears: speakers}}
  - name: Floor
    transform: {location: [0, -0.5, 0]}
    components:
      - {type: rigid-body3d, props: {body-kind: static, friction: 0.8}}
      - {type: collider3d, props: {kind: box, half-extent-x: 60, half-extent-y: 0.5, half-extent-z: 60}}
  - name: Land
    transform: {location: [0, -0.05, 0]}
    components:
      - {type: landscape3d, props: {landscape-path: range.landscape.yaml}}
  - name: Rifle
    transform: {location: [0.4, 1.18, 4.2]}
    prefab: {source: firearms/rifle-308.rprefab, storage: reference}
  - name: Post
    transform: {location: [0.4, 0.565, 4.215]}
    visual: {kind: primitive, primitive: cylinder, material: firearms/common/dark-steel.rmat, params: {radius: 0.012, height: 1.13}}
  - name: SmokeGrenade
    transform: {location: [-6.4, 1.7, 3.4], rotation: [0.4, 0, 1.1]}
    prefab: {source: explosives/smoke-grenade.rprefab, storage: reference}
  - name: FragGrenade
    transform: {location: [-1.6, 1.7, 5.6], rotation: [0.2, 0, 0.6]}
    prefab: {source: explosives/frag-grenade.rprefab, storage: reference}
"""
    # boards behind the smoke that show what came through, and one beside it for the pieces of the grenade
    for i, (x, z, turn) in enumerate(((0.4, -4.6, 1.570796), (4.1, 2.3, -0.55))):
        out += (f"  - name: Board{i}\n    transform: {{location: [{x}, 1.02, {z}], rotation: [0, {turn}, 0]}}\n"
                "    visual: {kind: primitive, primitive: cube, material: explosives/board-white.rmat, params: {size_x: 0.018, size_y: 1.7, size_z: 1.5}}\n"
                "    physics: {body: static, shapes: [{kind: box, half_extents: [0.009, 0.85, 0.75]}]}\n"
                "    components:\n      - {type: failure-panel3d, props: {made-of: plywood, detail: 3, max-pieces: 160, inside-color: \"#b08a58\"}}\n")
        for s in (-1, 1):
            zz: float = z + s * 0.66 * math.cos(turn)
            xx: float = x + s * 0.66 * math.sin(turn) + 0.045
            out += (f"  - name: Stake{i}{'a' if s < 0 else 'b'}\n    transform: {{location: [{xx:.3f}, 0.88, {zz:.3f}], rotation: [0, {turn}, 0]}}\n"
                    "    visual: {kind: primitive, primitive: cube, material: explosives/handle-wood.rmat, params: {size_x: 0.05, size_y: 1.8, size_z: 0.05}}\n")
    return level("smoke-screen", "A smoke grenade, shots through its smoke and a fragmentation grenade beside it, for examples/smoke-screen.c.", env, out)


def oil_well() -> str:
    rng = random.Random(7)
    env: str = ENV.format(z="0.20, 0.31, 0.52", h="0.70, 0.67, 0.60", g="0.20, 0.17, 0.12", a="0.46, 0.46, 0.48")
    out: str = """materials: {flames: on, air-outdoors: on}
nodes:
  - name: Sun
    transform: {rotation: [0.80, 2.2, 0]}
    visual: {kind: light, params: {light_type: directional, cast_shadows: true, intensity: 1.6, color: [1.0, 0.92, 0.80]}}
  - name: Wind
    transform: {location: [0, -0.1, 0]}
    components:
      - {type: air-flow3d, props: {size-x: 60, size-y: 40, size-z: 60, cell: 1, wind-speed: 2.2, wind-heading: 15, turbulence: 0.8, seed: 3}}
  - name: Air
    transform: {location: [0, 9, 0]}
    components:
      - {type: air-sound3d, props: {size-x: 60, size-y: 20, size-z: 60, cell: 1, full-scale: 134, ears: speakers}}
  - name: Floor
    transform: {location: [0, -0.5, 0]}
    components:
      - {type: rigid-body3d, props: {body-kind: static, friction: 0.9}}
      - {type: collider3d, props: {kind: box, half-extent-x: 80, half-extent-y: 0.5, half-extent-z: 80}}
  - name: Land
    transform: {location: [0, -0.05, 0]}
    components:
      - {type: landscape3d, props: {landscape-path: explosives/desert.landscape.yaml}}
  - name: WellHead
    transform: {location: [0, 0, 0]}
    visual: {kind: mesh_asset, asset: explosives/well-head.mesh.yaml, material: explosives/rusty-steel.rmat}
    physics: {body: static, shapes: [{kind: box, half_extents: [0.28, 1.2, 0.28]}]}
  - name: HandWheel
    transform: {location: [0.80, 0.66, 0], rotation: [0, 0, 1.5708]}
    visual: {kind: mesh_asset, asset: explosives/hand-wheel.mesh.yaml, material: explosives/valve-red.rmat}
  - name: Well
    transform: {location: [0, 1.28, 0]}
    components:
      - {type: blowout3d, props: {barrels: 7000, gas: 90, bore: 0.20, shine: 0.035, wide: 26, high: 52, cell: 0.26}}
  - name: Oil
    transform: {location: [0, -0.1, 0]}
    components:
      - {type: liquid3d, props: {liquid: crude-oil, size-x: 44, size-y: 2, size-z: 44, cell: 0.25, roughness: 0.04}}
"""
    for i in range(9):
        a: float = 2.0 * math.pi * (i + 0.7 * rng.random()) / 9.0
        r: float = 3.6 + 5.0 * rng.random()
        out += (f"  - name: Pipe{i}\n    transform: {{location: [{r * math.cos(a):.3f}, {0.07 + 0.04 * rng.random():.3f}, {r * math.sin(a):.3f}], rotation: [1.5708, {6.28 * rng.random():.3f}, {0.05 * rng.random():.3f}]}}\n"
                "    visual: {kind: mesh_asset, asset: explosives/bent-pipe.mesh.yaml, material: explosives/rusty-steel.rmat}\n")
    # the barrow looks along +X; the example wheels it to the well
    out += ("  - name: Barrow\n    transform: {location: [-17, 0, 0]}\n    children:\n"
            "      - name: Tray\n        transform: {location: [0.08, 0.56, 0], rotation: [0, 0, -0.06]}\n        visual: {kind: mesh_asset, asset: explosives/barrow-tray.mesh.yaml, material: explosives/barrow-green.rmat}\n"
            "      - name: Frame\n        visual: {kind: mesh_asset, asset: explosives/barrow-frame.mesh.yaml, material: explosives/handle-wood.rmat}\n"
            "      - name: Wheel\n        transform: {location: [0.62, 0.196, 0], rotation: [1.5708, 0, 0]}\n        visual: {kind: mesh_asset, asset: explosives/barrow-wheel.mesh.yaml, material: explosives/tyre.rmat}\n")
    for i, (x, y, z, t) in enumerate(((-0.10, 0.62, 0.0, 0.02), (0.33, 0.61, 0.02, 0.10), (0.10, 0.90, 0.0, -0.06))):
        out += (f"      - name: Box{i}\n        transform: {{location: [{x}, {y}, {z}], rotation: [0, {t}, {-0.06 if i < 2 else -0.05}]}}\n"
                "        visual: {kind: mesh_asset, asset: explosives/crate.mesh.yaml, material: explosives/crate-wood.rmat}\n")
    out += "      - name: Charge\n        transform: {location: [0.1, 0.75, 0]}\n        components:\n          - {type: air-charge3d, props: {mass: 110, on-ground: true, walls: 0, echo: 0.8}}\n"
    for i, (x, z) in enumerate(((10.5, 7.0), (7.5, -10.5))):
        # it looks along -Z: turned to the well, and up a little for the way that water falls
        turn: float = math.atan2(x, z)
        out += (f"  - name: Cannon{i}\n    transform: {{location: [{x}, 0.70, {z}], rotation: [0, {turn:.4f}, 0]}}\n"
                "    visual: {kind: mesh_asset, asset: explosives/water-cannon.mesh.yaml, material: explosives/valve-red.rmat}\n"
                f"    children:\n      - name: Nozzle{i}\n        transform: {{location: [0, 0.0, -0.58], rotation: [0.115, 0, 0]}}\n        components:\n"
                "          - {type: sprayer3d, props: {preset: hose, rate: 10, left: -1, speed: 24, reach: 22, spread: 1.6, on: false}}\n")
    out += "  - name: SmallCharge\n    transform: {location: [-4.5, 0.35, 1.5]}\n    components:\n      - {type: air-charge3d, props: {mass: 6, on-ground: true, walls: 0, echo: 0.8}}\n"
    return level("oil-well", "A well that blows out, burns, and is blown out, for examples/oil-well.c.", env, out)


def desert() -> str:
    return (head("desert.landscape.yaml", "Stony desert with hills far off, for oil-well.rlevel.") +
            "type: landscape\nname: desert\nseed: 23\ncells: 768\ncell-size: 1\nhills: 24\nhill-size: 420\nrim: 22\ncalm: 60\ncalm-border: 90\nclearing: 60\nfield-size: 0\nwoods: 0\ngrass: 0\nwetness: 0\n"
            "grounds:\n  - {kind: grass, texture: sand.texture.yaml, size: 4.0}\n  - {kind: earth, texture: sand.texture.yaml, size: 4.0}\n"
            "  - {kind: gravel, texture: ../../examples/data/photoreal-game/gravel.texture.yaml, size: 3.2}\n  - {kind: rock, texture: ../../examples/data/photoreal-game/rock.texture.yaml, size: 6.0}\n")


def sand() -> str:
    return ("# sand.texture.yaml - written by data/make-explosives.py\n#\n# Copyright 2026 Zach Podbielniak\n# SPDX-License-Identifier: AGPL-3.0-or-later\n"
            "version: 1\nname: desert-sand\nseed: 12\nplane_size: 4.0\nheight_scale: 0.030\ntileable: true\nnodes:\n"
            "  - {id: here, type: position}\n  - {id: broad, type: fbm, params: {octaves: 4, seed: 3}, inputs: {position: here.position, scale: 1.1}}\n"
            "  - {id: fine, type: fbm, params: {octaves: 6, seed: 8}, inputs: {position: here.position, scale: 14}}\n"
            "  - {id: stones, type: cellular, params: {seed: 5}, inputs: {position: here.position, scale: 9, jitter: 0.95}}\n"
            "  - {id: is_stone, type: smoothstep, inputs: {edge0: 0.24, edge1: 0.14, x: stones.f1}}\n  - {id: some, type: smoothstep, inputs: {edge0: 0.50, edge1: 0.62, x: broad.out}}\n"
            "  - {id: stone, type: mul, inputs: {a: is_stone.out, b: some.out}}\n  - {id: sand, type: blend, inputs: {a: \"#9a7a52\", b: \"#c4a478\", t: fine.out}}\n"
            "  - {id: shade, type: blend, inputs: {a: sand.out, b: \"#8a7050\", t: broad.out}}\n  - {id: tone, type: blend, inputs: {a: shade.out, b: \"#6e5f4c\", t: stone.out}}\n"
            "  - {id: up, type: blend, inputs: {a: fine.out, b: \"#ffffff\", t: stone.out}}\n"
            "  - {id: out, type: pbr_output, inputs: {albedo: tone.out, roughness: 0.93, metallic: 0.0, height: fine.out}}\n")


def main() -> int:
    props()
    FILES["explosives/desert.landscape.yaml"] = desert()
    FILES["explosives/sand.texture.yaml"] = sand()
    FILES["smoke-screen.rlevel"] = smoke_screen()
    FILES["oil-well.rlevel"] = oil_well()
    if "--check" in sys.argv:
        for name, text in FILES.items():
            if not (HERE / name).exists() or (HERE / name).read_text() != text:
                print(f"{name} is not what make-explosives.py writes")
                return 1
        return 0
    for name, text in FILES.items():
        (HERE / name).parent.mkdir(parents=True, exist_ok=True)
        (HERE / name).write_text(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
