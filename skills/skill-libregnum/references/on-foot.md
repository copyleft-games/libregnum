# People on foot (0.51)

`walker3d` gives an entity feet: planted on stairs and slopes, with grip by sole and floor, slips, falls, footprints in `ground3d`, marks of mud and water on floors, and footsteps heard through `air-sound3d`. Whoever moves the entity goes on doing so. Reference: `docs/modules/foot/index.org`.

```yaml
materials: {effort: true, living: true, friction: true}   # tiredness and real falls are off until asked for
nodes:
  - name: Sam
    components:
      - {type: person3d, props: {person-path: people/sam.person.yaml}}
      - {type: living3d}
      - {type: walker3d, props: {footwear: boot, mass: 95, load: 15}}
```

- `footwear`: bare, tennis, boot, dress, rubber, snowshoe, crampon, a name in `footwear/`, or a `*.footwear.yaml` (`like: boot`, then what differs).
- Move at `lrg_walker_component_get_speed (walker, wanted)`: mud, snow, slopes, load and breath slow somebody down.
- `care` 1 sneaks (quieter because the blow is smaller), `crouch` 1 goes low.
- Switches: `footing`, `footsteps` (both on with a `walker3d`), `effort` (off).
- Signals: `stepped (side)`, `slipped (side)`, `fell`.

```bash
lrgeditorctl foot wear boot --node Sam
lrgeditorctl foot info Sam        # how it sinks, holds, sounds and what it costs, by ground
lrgeditorctl foot problems
```
