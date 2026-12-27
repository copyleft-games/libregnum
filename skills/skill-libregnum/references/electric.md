# Electricity and machines (0.42)

`electric3d` (one a level) switches electricity on, `machine3d` everything that turns. Reference: `docs/modules/electric/index.org`, `docs/modules/machine/index.org`; from nothing: `docs/guides/wiring-a-building.org`; ready pieces: `docs/guides/power-recipes.org`; the editor: `docs/editor/power.org`.

## Wire something

```bash
lrgeditorctl power create power-mains location=[-3,1.5,0]     # kinds: power items; brings electric3d
lrgeditorctl power create power-breaker location=[-2,1.5,0]
lrgeditorctl power create power-lamp location=[2,2.4,0]
lrgeditorctl power cable 16 15                                # which copper for 16 A over 15 m
lrgeditorctl power connect Mains Breaker area=6
lrgeditorctl power connect Breaker Lamp area=1.5 name="Lamp Line"
lrgeditorctl power info 2                                     # volts, amperes, watts, findings
lrgeditorctl power read "Lamp Line"
```

In a level file parts name what feeds them, with `from`; `to` only where a cable ends:

```yaml
- {name: Electric, components: [{type: electric3d}]}
- {name: Mains, components: [{type: power-source3d, props: {volts: 230}}]}
- {name: Breaker, components: [{type: breaker3d, props: {from: Mains, amps: 16}}]}
- {name: Switch, components: [{type: switch3d, props: {from: Breaker, closed: false}}]}
- name: Lamp
  components:
    - {type: appliance3d, props: {kind: lamp, watts: 60, from: Switch}}
    - {type: light}
    - {type: lamp3d}
```

## Rules

- `appliance3d` drives what is on the same entity: `lamp3d`, `air-vent3d`, `air-source3d`, `vessel3d`, `pipe3d`, `hull-room3d`, `joint3d`. What those say of themselves is what they do at full power.
- A name is an entity's name, a path or a GUID; `Box/light` is the part `light` of the file of the `circuit3d` called Box; `Lamp.watts` is a meter for control logic.
- Each cable needs a breaker before it that lets through no more than the cable bears: findings `unguarded`, `guard-too-large`, `too-thin`. Correct those with copper (`power cable`) or a smaller breaker, never by taking the breaker out.
- Switching from logic: `control: NAME` on the switch or appliance, not a script that sets `closed`.
- `sensor3d` needs a `value`: with 0 it is always on.
- Damp places: a `residual` breaker (0.03 A) before them, `watertight: true` on what lies in water. A breaker of 16 A does not save anybody; `shock3d` shows it.
- Alternating current is reckoned in RMS with a power factor, without phases. This is for games, not for judging a real installation.
- Multiplayer with a host: `LrgElectricNet` on `lrg_electric_component_get_wiring()`; guests cannot switch, they ask (`references/netcode.md`).
- Rollback or replays: `deterministic: true` on `electric3d`.
- A `pulse` is not prolonged by a second press: a light that stays on for a minute after the last one is a `delay` with `seconds: 0, seconds-off: 60`.
- A `joint3d` counts how its *target* moves: to raise a gate joined to the world, `limit-min: -2, limit-max: 0, motor-velocity: -0.5`.
- `transform.rotation` is in radians. Give parts names of their own: a search by name takes the first, and a strand of a belt called `Run` hides the block `Run`.
- `watts` of a `transformer3d` is what it takes for itself, not what it is made for.
- Scripts switch with the `closed` property, press buttons with the `value` of a `control3d` input, and read a comparator's or sensor's state from the signal `changed`.
