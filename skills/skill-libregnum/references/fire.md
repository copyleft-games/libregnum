# Fire and smoke (0.54)

`flame3d` is something that gives off gas that burns. What decides (catching fire, growth, air) runs on the CPU and is deterministic; the picture needs OpenGL 4.3.

```yaml
materials: {flames: on}            # rooms flash over, panes crack, fire3d burns with gas, too
nodes:
  - name: Wind
    components:
      - {type: air-flow3d, props: {size-x: 18, size-y: 9, size-z: 12, cell: 0.1, layers: true, wind-speed: 2}}
  - name: Sofa
    components:
      - {type: flame3d, props: {material: soft-foam, watts: 1700000, radius: 0.6, lit: true, growth: 100, mass: 26}}
  - name: Chair
    components:
      - {type: flame3d, props: {material: pine, watts: 400000, radius: 0.35, lit: false, catches: true, growth: 150, mass: 12}}
  - name: Stove
    components:
      - {type: shimmer3d, props: {kelvin: 300, radius: 0.3, strength: 3}}
```

- Size by `watts`: candle 80, log 15 kW, armchair 700 kW, sofa 1.7 MW, car 5 MW.
- `kind` (wood, damp-wood, gas, methane, alcohol, petrol, oil, rubber, plastic) or `material` (any with a `burning-heat`), `moisture`, `salt` (copper, strontium, ... or `#rrggbb`).
- Signals `caught`, `went-out (burnt)`; `lrg_flame_component_light()`, `_put_out()`, `_get_phase()`, `_get_heat()`.
- Things that burn alike should have the same `material`: they share a box. Six boxes at most.
- A closed room starves its fire; an open door feeds it to a flashover. `layers: true` is needed for both.
- Outdoors air never runs out unless `air-outdoors: on`.
- Never name the node with the `air-flow3d` "Air" in a level that an example plays: mute films remove it.
- In the editor (panel Fire): make things burn, and see what follows without playing the level:

```bash
lrgeditorctl fire give armchair --node Chair   # candle torch log dustbin armchair sofa car
lrgeditorctl fire info Chair                   # flame height, what lights it and how fast, how long it lasts
lrgeditorctl fire run Sofa seconds=300 --wait  # timeline: caught, starved, panes, rooms, flashover or why not
lrgeditorctl fire problems                     # fix these first
```

- `fire run` steps a copy with fires, air, panes, bodies and walls only: no scripts, no people. Over MCP: `fire_run`, then `job_status`.
- Docs: `docs/editor/fire.org`, `docs/modules/flame/`, `docs/guides/fire-and-smoke.org`.
