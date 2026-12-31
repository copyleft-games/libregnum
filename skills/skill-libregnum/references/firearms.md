# Firearms (0.52)

`firearm3d` is a gun whose parts are moved by the shot: pressure pushes slide, bolt or barrel against springs, and jams follow from weak cartridges, dirt, heat and wear. `shooter3d` puts it in the hands of a `person3d`. Reference: `docs/modules/firearm/index.org`.

```yaml
materials: {trajectory: true, barrel-heat: true, fouling: true, handling: true}   # each off until asked for
nodes:
  - {name: Target, transform: {location: [25, 1.4, 0]}}
  - name: Sam
    components:
      - {type: person3d, props: {person-path: people/sam.person.yaml}}
      - {type: shooter3d, props: {gun: Pistol, target: Target, skill: 0.7}}
  - name: Pistol
    prefab: {source: firearms/pistol-1911.rprefab, storage: reference}
```

- Guns: pistol-1911, pistol-9mm, revolver-357, rifle-556, rifle-308, shotgun-12, rifle-50, machine-gun-762, each also as `*-cutaway.rprefab`; or a `*.firearm.yaml`.
- `machine-gun-762` (0.55): belt of 100, open bolt, full-auto at some 800 a minute, every fifth a tracer (needs `trajectory`). Hold the trigger; count `fired` to end a burst. Bipod: place it 0.268 m over the ground. `machine-gun-762-tripod.rprefab`: origin on the ground, `firearm3d` on its child `MachineGun762`.
- Belt-fed guns of your own: `action: {kind: gas, open-bolt: true, belt: true, full-auto: true, capacity: 100, pulls: 45}`, `bullet: {tracer: 0.0005, tracer-every: 5}`, entities `Belt0`, `Belt1`... (the line of the belt), `LinkPort`, and `Port` turned to throw cases down.
- Fire with `lrg_firearm_component_set_trigger()`; let go between shots. `hands: true` (default) clears jams and changes magazines.
- `systems: simple|standard|full` on a `firearm3d` or `shooter3d` sets the switches for that one alone.
- `cartridge: 45-acp-jhp` loads another one of the same size (`45-acp-fmj`, `45-acp-jhp`, `5-56x45-tracer`, or a `*.cartridge.yaml` with a `projectile`); `suppressor: 30` is in dB.
- `lrg_firearm_component_clean (gun, 20.0)` takes a gun apart and cleans it: the way out when hands clear the same jam again and again.
- `projectiles: true` in `materials:` makes bullets what their files say: `7-62x51-fmj|steel-tip|ap|api|otm`, `5-56x45-fmj|steel-tip|tracer`, `9x19-fmj|jhp`, `357-magnum-jsp`, `50-bmg-ball|api|heiap`. Off: a lump of lead.
- Weight in grains: `bullet-grains: 147` on a `firearm3d` (speed follows; `bullet-speed` sets it), `grains:` in a `*.projectile.yaml`, `bullet-grains:` in a `*.cartridge.yaml`; `lrgeditorctl firearm strike firearm=pistol-9mm cartridge=9x19-jhp grains=147`.
- Targets: `failure-panel3d` with `made-of: hardened-armour-steel` or layers from the front on (`boron-carbide 8 mm, aramid-cloth 17 mm`; front is +X/+Y/+Z), `gelatin3d` with a static box body, `liquid3d`, `ground3d`. Armour for `wound3d`: `outfit-path: armour/soft-iiia.outfit.yaml`.
- Signals of `firearm3d`: `fired (speed, time)`, `clicked`, `thrown (live, speed)`, `jammed (jam)`, `handled`, `unlinked` (a link fell).
- The muzzle is an `air-gun3d` on an entity below it, looking along -Z. Without it nothing comes out.
- Moving parts are named under `parts:` in the `*.firearm.yaml`; never pose them by hand.

```bash
lrgeditorctl firearm info firearm=rifle-308        # speed, pressure, drop and drift by distance
lrgeditorctl firearm fire firearm=rifle-556 shots=90 rate=300 distance=100   # group, heat, jams
lrgeditorctl firearm problems
```
