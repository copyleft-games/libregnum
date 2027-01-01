# Fighters, trails, smoke that hides (0.56)

`fighter3d` beside a `creature3d` (species `soldier`), with a gun in a `shooter3d` or a `firearm3d` below it. Needs one `life3d` in the level.

```yaml
materials: {trajectory: on, tracking: on, smoke-hides: on}
components:
  - {type: creature3d, props: {species: soldier, facing: 90}}
  - {type: walker3d, props: {footwear: boot}}
  - {type: shooter3d, props: {gun: Rifle, raised: false, skill: 0.6}}
  - {type: fighter3d, props: {team: camp, foes: "player", courage: 0.5, reaction: 0.4, patience: 25, range: 300}}
```

- They fight every other `team` and the kinds in `foes`. A player who is no creature: `lrg_life_set_thing (life, 0, "player", at, 1.8, 0, 0)`, moved each step.
- `lrg_fighter_component_set_post()` sends them to a place (patrol), `_tell()` tells them of a foe, `does` says what they do.
- Cover counts by what it is made of: give walls `weight3d` with `made-of`. 12 cm of something unknown count.
- `tracking`: steps of `walker3d` are heard and leave an `LrgTrail`; `smoke-hides`: nobody sees through `smoke3d`, `flame3d`, `blowout3d`.
- They do not shoot: kind not in `foes`, gun without `air-gun3d` at its muzzle, `skill` too low for the distance. They run away: species is not `soldier`.
- Docs: `docs/modules/fight/`; multiplayer `docs/guides/boots-net.org`; players from templates `docs/guides/template-player.org`.
