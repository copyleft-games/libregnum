# Explosives and fire fighting (0.55)

`grenade3d`, `smoke3d`, `blowout3d`, `sprayer3d` and the `casing` of an `air-charge3d`. Prefabs: `data/explosives/*.rprefab`.

```yaml
materials: {breaking: on, flames: on}     # fragments are on for charges with a casing
nodes:
  - name: Grenade
    prefab: {source: explosives/frag-grenade.rprefab, storage: reference}
  - name: Well
    components:
      - {type: blowout3d, props: {barrels: 7000, gas: 90, lit: true, shine: 0.1}}   # shine 0.1 by day, 1 by night
  - name: Charge
    components:
      - {type: air-charge3d, props: {mass: 110, fuse: 20, on-ground: true, walls: 0}}
```

- `lrg_grenade_component_throw (grenade, velocity)`; signal `goes-off`. Kinds: fragmentation, smoke, flash, thermite, incendiary.
- Whether a blast puts a fire out: `lrg_snuff_blast()`, `lrg_snuff_get_charge()`. Too small or too far fails; hot steel lights a well again within seconds (`caught (again)`), so cool it first: `lrg_blowout_component_cool()`.
- `smoke3d`: `rate` 3 g/s for a coloured tin, 8 to screen; `span-x/y/z` is the box that is worked out.
- The floor needs `physics: {body: static, shapes: [...]}` or grenades fall through it.
- Smoke is only seen: AI does not know of it.
- Docs: `docs/modules/explosive/`, `docs/guides/grenades.org`.
