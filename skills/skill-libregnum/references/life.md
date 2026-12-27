# Life: animals and people (0.43)

`life3d` (one a level) holds time, weather, scent and all creatures. Reference: `docs/modules/life/index.org` and the pages beside it; the editor: `docs/editor/life.org`; from Python, JavaScript, Lua: `docs/modules/life/scripting.org`.

## Fill a level

```bash
lrgeditorctl life create life-deer location=[4,0,4]           # kinds: life items; brings life3d
lrgeditorctl life create life-water location=[20,0,4]
lrgeditorctl life create life-grass location=[4,0,24]
lrgeditorctl life info 9                                      # who does what at nine, findings
lrgeditorctl life read Deer                                   # one mind: needs, senses, memories, why
```

In a level file:

```yaml
- {name: Life, components: [{type: life3d, props: {hour: 7, day-length: 1200, wind: "3 0"}}]}
- name: Bella
  components:
    - {type: creature3d, props: {species: deer, facing: 90}}
    - {type: gait3d}
    - {type: person3d, props: {person-path: deer, wait: false, body-mass: 60}}
- {name: Tom, components: [{type: creature3d, props: {species: person, routine: baker}}]}
- {name: Oven, components: [{type: place3d, props: {kind: oven, turns-on: Bakery Light}}]}
- {name: Wood, components: [{type: region3d, props: {radius: 1000, animals: "deer: 40; wolf: 2"}}]}
```

## Rules

- Species that come with it: cow, deer, dog, person, wolf. Own ones: a `.creature.yaml` beside the level (`species-path`). Routines: worker, baker, farmer, night-guard, or `.routine.yaml` (`routine-path`).
- A routine names *kinds* of places. Without such a place the hour is free time: finding `no-place`.
- Each needs food of its diet and water in reach, or it dies after days of the game: `no-food`, `no-water`.
- The bodies look along +X, a creature along -Z: `facing: 90` on `creature3d` with the bodies that come with the engine.
- Times and dates in quotes: `at: "04:00"`, `date: "2026-06-15"`.
- Creatures walk straight without a `nav-agent3d` and a navmesh.
- `region3d` animals are numbers until an eye (`eyes` of `life3d`, else the camera) comes near; `bodies: "deer; wolf"` gives them something to see. Keep the number or name of an animal, never its entity.
- Deciding is not at once: four times a second near, more seldom far away. A test steps the world some seconds before it looks.
- `lrg_life_put()` and `guided: true` are for what the game moves (a player). `lrg_life_send()` for a cutscene; send with NULL gives it back.
- Time only goes forward: `lrg_world_clock_skip()`, `life time skip=8`.
- Rollback or replays: `deterministic: true` on `life3d`, or the same `eyes` for all peers.
- Animals are shown by the editor's viewport only while the level plays; before that the overlays draw boxes.
- Scripts cannot fill C arrays: use `lrg_life_explain()` instead of `lrg_life_get_percepts()`.
