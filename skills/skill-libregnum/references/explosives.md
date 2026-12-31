# Explosives and fire fighting (0.55)

`grenade3d`, `smoke3d`, `blowout3d`, `sprayer3d` and the `casing` and `jet` (shaped charge: m of armour steel, along -Z) of an `air-charge3d`. Prefabs: `data/explosives/*.rprefab`.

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
- In the editor (panel Explosives): see what follows without playing the level:

```bash
lrgeditorctl blast give charge-10kg --node Crate   # frag smoke smoke-red smoke-green flash thermite incendiary charge-1kg charge-100kg well
lrgeditorctl blast info Charge                 # radii, pieces, which fires go out and how much TNT is lacking or to spare
lrgeditorctl blast info mass=3                 # without a node
lrgeditorctl blast run Charge burns=20 --wait  # events: panes, panels struck, fires out and again, bodies thrown
lrgeditorctl blast run Grenade 'throw=[12,8,0]' --wait
lrgeditorctl blast problems                    # fix these first
```

- `blast info` is in the open; `blast run` has walls. `burns` lights all fires and wells so many seconds before: a well whose steel is hot lights again. Over MCP: `blast_run`, then `job_status`.
- Docs: `docs/editor/explosives.org`, `docs/modules/explosive/`, `docs/guides/grenades.org`.
