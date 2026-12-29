# Soft things, living bodies, hair and hats (0.45)

Everything here is a part of the material system and off until a project, level or thing says so. Start from `examples/data/soft/first.rlevel` (a bed, a pillow, somebody with long hair who is knocked onto both); `docs/modules/soft/start.org` builds it line by line.

```yaml
materials: {soft: on, living: on, flesh: on, strands: on, coats: on, weight: on, friction: on}
nodes:
  - name: Pillow
    transform: {location: [0, 0.6, 0]}
    components:
      - {type: mesh-renderer}
      - {type: cushion3d, props: {filling: down, mass: 0.6, size-x: 0.46, size-y: 0.18, size-z: 0.66}}
  - name: Robin
    components:
      - {type: person3d, props: {person-path: robin.person.yaml, body-mass: 68}}
      - {type: living3d}
      - {type: flesh3d}
      - {type: headwear3d, props: {wears: "hat:cap"}}
```

| Component | What | Part | Page |
|---|---|---|---|
| `rod3d`, `spring3d`, `softbody3d` | bars, wires, coil springs, blocks and balls of rubber, foam, jelly (`tears: true`) | `soft` | `docs/modules/soft/index.org` |
| `cushion3d`, `inflatable3d` | pillows, mattresses (`layers:`), balls, air beds | `soft` | `docs/modules/soft/fillings.org` |
| `rope3d`, `cloth3d` | ropes and cloth that lie on soft things | `soft` | `docs/modules/soft/index.org` |
| `living3d` | keeps its balance, steps, falls, holds on, gets up (`rises`) | `living` | `docs/modules/physics/living.org` |
| `flesh3d` | belly, thighs, cheeks that come after the bones | `flesh` | `docs/modules/soft/flesh.org` |
| `headwear3d` | caps, hats, hoods, helmets: `hat:NAME`, `FILE#NAME` (beside the file that names it), `none` | none | `docs/modules/person/headwear.org` |
| `coat-water3d` | water in fur, feathers, wool, hair | `coats` | `docs/modules/groom/index.org` |
| `groom3d` | hair that swings and touches | `strands` | `docs/modules/groom/index.org` |

## From the command line

```bash
lrgeditorctl substance show soft test=cushion preset="Pillow of down, 600 g"   # the bench, page Soft Things
lrgmaterial tests                                                              # all tests with their presets
lrgeditorctl hair list
lrgeditorctl hair make "Short Bob" bob                 # a style of your own in hair/styles.hair.yaml
lrgeditorctl hair set short-bob ends 0.2               # metres; sides.length, tie.1.kind, root-color ...
lrgeditorctl hair show short-bob turn=true wind=true
lrgeditorctl hair use short-bob --node Robin
```

## Rules

- `hair use` writes into the `.person.yaml`. It edits a part that stands on one line (`- {name: hair, groom: ...}`) and refuses one that is written over several.
- A style's `- name:` stands first in its block; a file written otherwise is refused on saving, not changed.
- Measure with `examples/softspeed`. What sleeps costs little; `cell` of a soft body is the first thing to make larger.
- Several players: `LrgSoftNet` (the host tells what stays bent, torn, flat). `living3d` is not saved by itself: keep the bytes of `lrg_living_component_save()`.
- The examples `bed`, `bedroom`, `cushions`, `springs`, `flesh`, `stumble`, `coat-water`, `strands` are run from the folder `examples`.
