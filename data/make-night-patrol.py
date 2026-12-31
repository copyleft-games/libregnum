#!/usr/bin/env python3
# make-night-patrol.py - writes night-patrol.rlevel
#
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
#     ./make-night-patrol.py            (writes the level)
#     ./make-night-patrol.py --check    (exit 1 when it is not what this would write)

import argparse
import os
import re
import sys

HERE: str = os.path.dirname(os.path.abspath(__file__))
PEOPLE: str = "../examples/data/photoreal-game/people"

HEAD: str = """# night-patrol.rlevel - a camp in the snow at night, for examples/night-patrol.c; written by make-night-patrol.py
#
# Look at it in the editor: lrgeditor -p data -l night-patrol.rlevel
#
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
type: level
name: night-patrol
default_view: 3d
materials: {trajectory: on, projectiles: on, breaking: on, flames: on, fragments: on, tracking: on, smoke-hides: on, handling: on, living: on}
environment:
  sky: {source: gradient, zenith: [0.020, 0.030, 0.070], horizon: [0.050, 0.065, 0.110], ground: [0.012, 0.014, 0.020]}
  ambient: {color: [0.030, 0.040, 0.070], intensity: 1.0}
  render_quality: {level: high}
nodes:
  # the moon
  - name: Sun
    transform: {rotation: [-0.72, 0.75, 0]}
    visual: {kind: light, params: {light_type: directional, cast_shadows: true, intensity: 0.14, color: [0.55, 0.70, 1.0]}}
  - name: Wind
    transform: {location: [0, -0.1, -4]}
    components:
      - {type: air-flow3d, props: {size-x: 60, size-y: 16, size-z: 50, cell: 0.5, wind-speed: 1.3, wind-heading: 0, turbulence: 0.7, seed: 4}}
  - name: Air
    transform: {location: [0, 6, -4]}
    components:
      - {type: air-sound3d, props: {size-x: 60, size-y: 14, size-z: 50, cell: 1, full-scale: 120, ears: speakers}}
  - name: Life
    components:
      - {type: life3d}
  - name: Floor
    transform: {location: [0, -0.56, 0]}
    components:
      - {type: rigid-body3d, props: {body-kind: static}}
      - {type: collider3d, props: {kind: box, half-extent-x: 80, half-extent-y: 0.5, half-extent-z: 60}}
  - name: Land
    transform: {location: [0, 0, 0]}
    components:
      - {type: landscape3d, props: {landscape-path: night/camp.landscape.yaml, solid: true}}
  # snow that keeps what steps on it
  - name: Snow
    transform: {location: [9, 0, -6]}
    components:
      - {type: ground3d, props: {size-x: 66, size-z: 36, cell: 0.1, soil: snow, depth: 0.14, terrain: Land, drawn: all, spray: 0}}
"""


def wall(name: str, x: float, z: float, turn: float, width: float, height: float) -> str:
    return (f"  - name: {name}\n    transform: {{location: [{x}, {height / 2:.3f}, {z}], rotation: [0, {turn}, 0]}}\n"
            f"    visual: {{kind: primitive, primitive: cube, material: vehicles/stage/wall.rmat, params: {{size_x: {width}, size_y: {height}, size_z: 0.24}}}}\n"
            f"    physics: {{body: static, shapes: [{{kind: box, half_extents: [{width / 2}, {height / 2}, 0.12]}}]}}\n"
            "    components:\n      - {type: made-of3d, props: {made-of: brick}}\n")


def crate(name: str, x: float, y: float, z: float, turn: float) -> str:
    return (f"  - name: {name}\n    transform: {{location: [{x}, {y}, {z}], rotation: [0, {turn}, 0]}}\n"
            "    visual: {kind: primitive, primitive: cube, material: explosives/crate-wood.rmat, params: {size_x: 0.8, size_y: 0.7, size_z: 0.8}}\n"
            "    physics: {body: static, shapes: [{kind: box, half_extents: [0.4, 0.35, 0.4]}]}\n"
            "    components:\n      - {type: made-of3d, props: {made-of: pine}}\n")


def fire() -> str:
    """The logs of the campfire, moved to where the camp is."""
    text: str = open(os.path.join(HERE, "campfire.rlevel"), encoding="utf-8").read()
    start: int = text.index("  - name: Log0\n")
    end: int = len(text)
    logs: str = text[start:end]
    # what comes after the logs belongs to the other film
    parts: list[str] = [p for p in re.split(r"(?m)^(?=  - name: )", logs) if re.match(r"  - name: (Log|Stub|Ash|Stone)", p)]
    return "".join(parts)


def person(name: str, who: str, x: float, z: float, team: str, gun: str, prefab: str, more: str) -> str:
    fighter: str = f"      - {{type: fighter3d, props: {{team: {team}{more}}}}}\n" if team else ""
    return (f"  - name: {name}\n    transform: {{location: [{x}, 0, {z}]}}\n    components:\n"
            f"      - {{type: creature3d, props: {{species: soldier, facing: 90, guided: {'false' if team else 'true'}}}}}\n"
            f"      - {{type: person3d, props: {{person-path: {PEOPLE}/{who}.person.yaml, wait: false, look-weight: 0}}}}\n"
            "      - {type: walker3d, props: {footwear: boot, mass: 88}}\n"
            f"      - {{type: shooter3d, props: {{gun: {gun}, raised: false, skill: 0.6}}}}\n" + fighter +
            f"  - name: {gun}\n    transform: {{location: [{x}, 1.2, {z}]}}\n    prefab: {{source: firearms/{prefab}.rprefab, storage: reference}}\n")


def write() -> str:
    out: str = HEAD + fire()
    out += wall("Wall0", 4.6, -3.4, 0.25, 2.6, 1.15) + wall("Wall1", -3.2, -5.2, -0.10, 2.4, 1.05) + wall("Wall2", 11.5, -9.0, 1.5708, 3.0, 2.1)
    out += crate("Crate0", -2.2, 0.35, 2.3, 0.3) + crate("Crate1", -3.1, 0.35, 2.5, -0.2) + crate("Crate2", -2.6, 1.05, 2.4, 0.1)
    out += person("Guard", "alex", 1.1, 1.2, "camp", "GuardGun", "rifle-556", ", foes: soldier, courage: 0.45")
    out += person("Patrol", "sam", -13.0, 3.0, "camp", "PatrolGun", "rifle-556", ", foes: soldier, courage: 0.6")
    out += person("Stranger", "alex", -17.0, -9.0, "", "StrangerGun", "pistol-9mm", "")
    for i in range(2):
        out += (f"  - name: SmokeGrenade{i}\n    transform: {{location: [{14 + i}, 1.4, -9.6]}}\n    prefab: {{source: explosives/smoke-grenade.rprefab, storage: reference}}\n")
    return out


def main() -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description="Writes night-patrol.rlevel.", epilog="example: ./make-night-patrol.py --check")
    parser.add_argument("--check", action="store_true", help="only say whether the file is up to date")
    args: argparse.Namespace = parser.parse_args()
    path: str = os.path.join(HERE, "night-patrol.rlevel")
    text: str = write()
    if args.check:
        same: bool = os.path.exists(path) and open(path, encoding="utf-8").read() == text
        print("night-patrol.rlevel is " + ("up to date" if same else "not what make-night-patrol.py writes"))
        return 0 if same else 1
    with open(path, "w", encoding="utf-8") as out:
        out.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
