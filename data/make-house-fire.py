#!/usr/bin/env python3
# make-house-fire.py - two rooms with furniture that burns, for examples/house-fire.c
#
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# python3 make-house-fire.py            write house-fire.rlevel and house-fire/
# python3 make-house-fire.py --check    whether they are what this writes
#
# A living room (x -5 to 0) and a bedroom (x 0.2 to 4.2), 4 m deep and 2.5 m high, with a door
# that stands open between them and a window each.  The front wall stops air and light of the
# fire, but nobody draws it: one looks in as into a dolls' house.

import sys
from pathlib import Path

HERE: Path = Path(__file__).parent
NAME: str = "house-fire"

NOTE: str = """# {file} - written by make-house-fire.py
#
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
"""


def box(size: tuple[float, float, float], at: tuple[float, float, float], color: str, rounding: float = 0.02, turn: str = "") -> str:
    return (f"{{type: box, size: [{size[0]}, {size[1]}, {size[2]}], location: [{at[0]}, {at[1]}, {at[2]}], "
            f"round: {rounding}, color: {color}{turn}}}")


RED: str = "[0.42, 0.16, 0.13]"
SAND: str = "[0.66, 0.58, 0.46]"
PINE: str = "[0.62, 0.44, 0.27]"
DARK: str = "[0.30, 0.20, 0.13]"
LINEN: str = "[0.82, 0.80, 0.76]"
BLUE: str = "[0.24, 0.34, 0.46]"
LEAF: str = "[0.72, 0.66, 0.50]"


def sofa(width: float) -> list[str]:
    """Along x, its back at -z, on y = 0"""
    parts: list[str] = [
        box((width, 0.24, 0.86), (0, 0.20, 0), RED, 0.05), box((width, 0.62, 0.24), (0, 0.52, -0.33), RED, 0.09),
        box((0.20, 0.50, 0.86), (-width / 2 + 0.10, 0.36, 0), RED, 0.08), box((0.20, 0.50, 0.86), (width / 2 - 0.10, 0.36, 0), RED, 0.08),
    ]
    seats: int = max(1, round((width - 0.4) / 0.72))
    each: float = (width - 0.42) / seats
    for i in range(seats):
        x: float = -width / 2 + 0.21 + each * (i + 0.5)
        parts.append(box((each - 0.015, 0.17, 0.62), (round(x, 3), 0.40, 0.08), RED, 0.06))
        parts.append(box((each - 0.03, 0.40, 0.18), (round(x, 3), 0.66, -0.20), RED, 0.07, ", rotation: [-0.16, 0, 0]"))
    for x in (-width / 2 + 0.12, width / 2 - 0.12):
        for z in (-0.34, 0.34):
            parts.append(box((0.06, 0.10, 0.06), (x, 0.05, z), DARK, 0.01))
    return parts


SHAPES: dict[str, tuple[float, list[str]]] = {
    "sofa": (0.02, sofa(1.95)),
    "armchair": (0.02, sofa(0.95)),
    "table": (0.012, [box((1.05, 0.035, 0.60), (0, 0.42, 0), PINE, 0.008)] + [box((0.05, 0.41, 0.05), (x, 0.205, z), PINE, 0.006) for x in (-0.47, 0.47) for z in (-0.25, 0.25)]
              + [box((0.22, 0.03, 0.16), (0.2, 0.452, 0.05), BLUE, 0.004), box((0.20, 0.025, 0.15), (0.21, 0.479, 0.05), LEAF, 0.004, ", rotation: [0, 0.3, 0]")]),
    "shelf": (0.014, [box((0.03, 1.80, 0.30), (x, 0.90, 0), PINE, 0.004) for x in (-0.56, 0.56)] + [box((1.12, 0.025, 0.30), (0, y, 0), PINE, 0.004) for y in (0.06, 0.42, 0.78, 1.14, 1.50, 1.79)]
              + [box((1.12, 1.78, 0.012), (0, 0.90, -0.145), DARK, 0.002)]
              + [box((round(0.028 + 0.012 * ((i * 7) % 4) / 3, 4), round(0.20 + 0.05 * ((i * 5) % 6) / 5, 3), 0.18), (round(-0.51 + 0.046 * (i % 22), 3), round((0.42, 0.78, 1.14)[i // 22] + 0.0125 + 0.5 * (0.20 + 0.05 * ((i * 5) % 6) / 5), 4), -0.02),
                     (RED, BLUE, SAND, DARK, LEAF, "[0.20, 0.32, 0.22]")[(i * 11) % 6], 0.003) for i in range(66) if i % 9 != 4]),
    "bed": (0.022, [box((1.50, 0.22, 2.02), (0, 0.24, 0), PINE, 0.012), box((1.44, 0.20, 1.94), (0, 0.42, 0), LINEN, 0.07), box((1.56, 0.95, 0.05), (0, 0.48, -1.01), PINE, 0.015),
                    box((1.52, 0.10, 1.35), (0, 0.51, 0.30), BLUE, 0.05), box((0.62, 0.14, 0.40), (-0.35, 0.56, -0.70), LINEN, 0.065), box((0.62, 0.14, 0.40), (0.35, 0.56, -0.70), LINEN, 0.065)]
            + [box((0.07, 0.14, 0.07), (x, 0.07, z), PINE, 0.008) for x in (-0.68, 0.68) for z in (-0.92, 0.92)]),
    "wardrobe": (0.016, [box((1.10, 1.95, 0.55), (0, 0.995, 0), PINE, 0.012), box((0.006, 1.80, 0.02), (0, 1.0, 0.272), DARK, 0.002), box((0.02, 0.16, 0.03), (-0.05, 1.0, 0.29), DARK, 0.006),
                         box((0.02, 0.16, 0.03), (0.05, 1.0, 0.29), DARK, 0.006)]),
    "curtain": (0.012, [f"{{type: cylinder, radius: 0.045, height: 1.75, location: [{round(-0.24 + 0.08 * i, 3)}, 0.0, {0.012 if i % 2 else -0.012}], color: {SAND}}}" for i in range(7)]),
}

HEAD: str = """type: level
name: house-fire
default_view: 3d
materials: {flames: on}
environment:
  sky: {source: gradient, zenith: [0.050, 0.075, 0.145], horizon: [0.150, 0.160, 0.200], ground: [0.030, 0.032, 0.036]}
  ambient: {color: [0.10, 0.12, 0.17], intensity: 1.0}
  render_quality: {level: high}
nodes:
  - name: Sun
    transform: {rotation: [0.8, 0.5, 0]}
    visual: {kind: light, params: {light_type: directional, cast_shadows: true, intensity: 0.12, color: [0.65, 0.75, 1.0]}}
  - name: Wind
    transform: {location: [-0.4, -0.1, -2]}
    components:
      - {type: air-flow3d, props: {size-x: 18, size-y: 9, size-z: 12, cell: 0.1, wind-speed: 0.8, wind-heading: 180, turbulence: 0.5, layers: true, smoke: true, smoke-size-x: 11, smoke-size-y: 6, smoke-size-z: 8, seed: 3}}
  - name: Air
    transform: {location: [-0.4, 1.5, 0]}
    components:
      - {type: air-sound3d, props: {size-x: 16, size-y: 6, size-z: 16, cell: 1, full-scale: 96, ears: speakers}}
  - name: Lawn
    transform: {location: [0, -0.05, 0]}
    components:
      - {type: landscape3d, props: {landscape-path: range.landscape.yaml}}
"""


def solid(name: str, low: tuple[float, float, float], high: tuple[float, float, float], material: str | None, air: str = "gypsum-board") -> str:
    size: list[float] = [round(high[k] - low[k], 4) for k in range(3)]
    at: list[float] = [round(0.5 * (high[k] + low[k]), 4) for k in range(3)]
    out: str = f"  - name: {name}\n    transform: {{location: [{at[0]}, {at[1]}, {at[2]}]}}\n"
    if material is not None:
        out += f"    visual: {{kind: primitive, primitive: cube, material: {material}, params: {{size_x: {size[0]}, size_y: {size[1]}, size_z: {size[2]}}}}}\n"
    out += ("    components:\n      - {type: rigid-body3d, props: {body-kind: static}}\n"
            f"      - {{type: collider3d, props: {{kind: box, half-extent-x: {size[0] / 2:.4f}, half-extent-y: {size[1] / 2:.4f}, half-extent-z: {size[2] / 2:.4f}}}}}\n"
            f"      - {{type: air-surface3d, props: {{material: {air}}}}}\n")
    return out


def pane(name: str, low: tuple[float, float, float], high: tuple[float, float, float]) -> str:
    size: list[float] = [round(high[k] - low[k], 4) for k in range(3)]
    at: list[float] = [round(0.5 * (high[k] + low[k]), 4) for k in range(3)]
    return (f"  - name: {name}\n    transform: {{location: [{at[0]}, {at[1]}, {at[2]}]}}\n"
            f"    visual: {{kind: primitive, primitive: cube, material: {NAME}/glass.rmat, params: {{size_x: {size[0]}, size_y: {size[1]}, size_z: {size[2]}}}}}\n"
            "    components:\n      - {type: rigid-body3d, props: {body-kind: static}}\n"
            f"      - {{type: collider3d, props: {{kind: box, half-extent-x: {size[0] / 2:.3f}, half-extent-y: {size[1] / 2:.3f}, half-extent-z: {size[2] / 2:.3f}}}}}\n"
            "      - {type: air-surface3d, props: {material: glass}}\n"
            f"      - {{type: air-pane3d, props: {{size-x: {size[0]}, size-y: {size[1]}, size-z: {size[2]}, thickness: 0.004, strength: 45, shards: 60}}}}\n")


def thing(name: str, mesh: str, at: tuple[float, float, float], turn: float, body: tuple[float, float, float], fire: str) -> str:
    """Furniture: what is seen, what stops the air, and what burns on top of it."""
    return (f"  - name: {name}\n    transform: {{location: [{at[0]}, {at[1]}, {at[2]}], rotation: [0, {turn}, 0]}}\n"
            f"    visual: {{kind: mesh_asset, asset: {NAME}/{mesh}.mesh.yaml, material: {NAME}/cloth.rmat}}\n"
            f"    children:\n      - name: {name}Fire\n        transform: {{location: [0, {body[1]}, 0]}}\n        components:\n          - {{type: flame3d, props: {{{fire}, chars: true, shine: 0.07, brightness: 1.8}}}}\n")


def write() -> dict[str, str]:
    files: dict[str, str] = {}
    out: str = NOTE.format(file=f"{NAME}.rlevel") + HEAD
    wall: str = f"{NAME}/wall.texture.yaml"
    out += "  # --- the house\n"
    out += solid("Floor", (-5.2, -0.12, -4.2), (4.4, 0.0, 0.12), f"{NAME}/boards.texture.yaml", "wood")
    out += solid("Ceiling", (-5.2, 2.5, -4.2), (4.4, 2.80, 0.12), wall)
    # nobody sees the front
    out += solid("Front1", (-5.2, 0.0, 0.0), (-4.6, 2.5, 0.12), None)
    out += solid("Front2", (-3.7, 0.0, 0.0), (4.4, 2.5, 0.12), None)
    # somebody ran out and left the front door open: it feeds the fire
    out += solid("FrontLintel", (-4.6, 2.05, 0.0), (-3.7, 2.5, 0.12), None)
    out += solid("Left", (-5.2, 0.0, -4.2), (-5.0, 2.5, 0.0), wall)
    # back wall with the window of the living room, x -3.4 to -2.0
    out += solid("Back1", (-5.0, 0.0, -4.2), (-3.4, 2.5, -4.0), wall)
    out += solid("Back2", (-3.4, 0.0, -4.2), (-2.0, 0.9, -4.0), wall)
    out += solid("Back3", (-3.4, 2.1, -4.2), (-2.0, 2.5, -4.0), wall)
    out += solid("Back4", (-2.0, 0.0, -4.2), (4.4, 2.5, -4.0), wall)
    out += pane("Window", (-3.4, 0.9, -4.11), (-2.0, 2.1, -4.09))
    # between the rooms, with a door that stands open, z -1.9 to -1.0
    out += solid("Between1", (0.0, 0.0, -4.0), (0.2, 2.5, -1.9), wall)
    out += solid("Between2", (0.0, 0.0, -1.0), (0.2, 2.5, 0.0), wall)
    out += solid("Lintel", (0.0, 2.05, -1.9), (0.2, 2.5, -1.0), wall)
    # the right side with the window of the bedroom, z -2.7 to -1.5
    out += solid("Right1", (4.2, 0.0, -4.0), (4.4, 2.5, -2.7), wall)
    out += solid("Right2", (4.2, 0.0, -2.7), (4.4, 0.9, -1.5), wall)
    out += solid("Right3", (4.2, 2.1, -2.7), (4.4, 2.5, -1.5), wall)
    out += solid("Right4", (4.2, 0.0, -1.5), (4.4, 2.5, 0.0), wall)
    out += pane("SideWindow", (4.29, 0.9, -2.7), (4.31, 2.1, -1.5))
    out += "  # --- lamps\n"
    for name, x in (("Lamp", -2.6), ("BedLamp", 2.2)):
        out += (f"  - name: {name}\n    transform: {{location: [{x}, 2.25, -1.9]}}\n"
                "    visual: {kind: light, params: {light_type: point, intensity: 0.9, range: 7, cast_shadows: true, color: [1.0, 0.82, 0.60]}}\n")
    out += "  # --- what burns.  The sofa is lit by the example.\n"
    foam: str = "material: soft-foam"
    pine: str = "material: pine"
    out += thing("Sofa", "sofa", (-3.55, 0.0, -2.75), 0.0, (0, 0.52, 0), f"{foam}, watts: 1700000, growth: 100, mass: 26, radius: 0.62, lit: false, catches: true, cell: 0.07")
    out += thing("Armchair", "armchair", (-1.25, 0.0, -1.95), -1.1, (0, 0.52, 0), f"{foam}, watts: 700000, growth: 80, mass: 13, radius: 0.40, lit: false, catches: true, cell: 0.07")
    out += thing("Table", "table", (-3.0, 0.0, -1.35), 0.12, (0, 0.48, 0), f"{pine}, watts: 260000, growth: 150, mass: 16, radius: 0.38, lit: false, catches: true, cell: 0.07")
    out += thing("Shelf", "shelf", (-0.85, 0.0, -3.80), 0.0, (0, 1.05, 0.1), f"{pine}, watts: 900000, growth: 150, mass: 60, radius: 0.45, lit: false, catches: true, cell: 0.07")
    out += thing("Bed", "bed", (2.9, 0.0, -2.75), 0.0, (0, 0.62, 0.3), f"{foam}, watts: 1500000, growth: 110, mass: 30, radius: 0.70, lit: false, catches: true, cell: 0.07")
    out += thing("Wardrobe", "wardrobe", (1.0, 0.0, -3.65), 0.0, (0, 1.4, 0.32), f"{pine}, watts: 800000, growth: 160, mass: 70, radius: 0.42, lit: false, catches: true, cell: 0.07")
    for name, x in (("CurtainL", -3.62), ("CurtainR", -1.78)):
        out += thing(name, "curtain", (x, 1.42, -3.93), 0.0, (0, 0.0, 0.06), "material: cotton, watts: 160000, growth: 20, mass: 1.6, radius: 0.22, lit: false, catches: true, cell: 0.07")
    files[f"{NAME}.rlevel"] = out

    for name, (cell, parts) in SHAPES.items():
        files[f"{NAME}/{name}.shape.yaml"] = (NOTE.format(file=f"{name}.shape.yaml") + "version: 1\nshape:\n  type: union\n  children:\n"
                                              + "".join(f"    - {part}\n" for part in parts))
        files[f"{NAME}/{name}.mesh.yaml"] = NOTE.format(file=f"{name}.mesh.yaml") + f"shape: {name}.shape.yaml\ncell-size: {cell}\nsimplify: {cell / 25:.5f}\nsimplify-shading: 12\n"
    files[f"{NAME}/cloth.rmat"] = NOTE.format(file="cloth.rmat") + "version: 1\nname: furniture\nbase_color: [1, 1, 1, 1]\nmetallic: 0\nroughness: 0.86\n"
    files[f"{NAME}/glass.rmat"] = NOTE.format(file="glass.rmat") + "version: 1\nname: glass\nbase_color: [0.55, 0.65, 0.70, 0.16]\nmetallic: 0\nroughness: 0.05\nalpha_mode: blend\n"
    files[f"{NAME}/wall.texture.yaml"] = NOTE.format(file="wall.texture.yaml") + """version: 1
name: wall
seed: 45
plane_size: 1
height_scale: 0.0002
tileable: true
nodes:
  - {id: here, type: position}
  - {id: fine, type: fbm, params: {octaves: 6, seed: 3}, inputs: {position: here.position, scale: 30}}
  - {id: broad, type: fbm, params: {octaves: 5, seed: 6}, inputs: {position: here.position, scale: 2.4}}
  - {id: tone, type: blend, inputs: {a: "#b9b2a0", b: "#c9c3b2", t: broad.out}}
  - {id: out, type: pbr_output, inputs: {albedo: tone.out, roughness: 0.92, height: fine.out}}
"""
    files[f"{NAME}/boards.texture.yaml"] = NOTE.format(file="boards.texture.yaml") + """version: 1
name: boards
seed: 8
plane_size: 1
height_scale: 0.0016
tileable: true
nodes:
  - {id: here, type: position}
  - {id: long, type: transform, inputs: {position: here.position, scale: [0.14, 1, 1]}}
  - {id: bend, type: warp, params: {octaves: 3, seed: 2}, inputs: {position: long.out, amount: 0.10, scale: 2.2}}
  - {id: bands, type: fbm, params: {octaves: 4, seed: 8}, inputs: {position: bend.out, scale: 9}}
  - {id: tone, type: blend, inputs: {a: "#6f4a2b", b: "#a87a4c", t: bands.out}}
  - {id: out, type: pbr_output, inputs: {albedo: tone.out, roughness: 0.55, height: bands.out}}
"""
    return files


def main() -> int:
    files: dict[str, str] = write()
    if "--check" in sys.argv:
        return 0 if all((HERE / name).is_file() and (HERE / name).read_text() == text for name, text in files.items()) else 1
    for name, text in files.items():
        (HERE / name).parent.mkdir(exist_ok=True)
        (HERE / name).write_text(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
