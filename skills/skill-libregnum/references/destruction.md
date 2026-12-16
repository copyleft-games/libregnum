# Destructible environments (0.16.0)

How to make things break with libregnum's `destruction/` module: one damage model for meshes, buildings, terrain, metal, 2D worlds and voxel worlds. Full reference: `docs/modules/destruction/` (start at `index.org`). This page is the working summary; it grows with each part of the module.

## Rules that matter

- One `LrgDestructionWorld` per level. Destructibles register with `lrg_destruction_world_add()`; **registration order is simulation order** (events reach targets in that order, steps run in that order). Add them in a fixed order.
- Damage is an `LrgDamageEvent` (impact, explosion, projectile, crush, slice). Build with the constructors (`lrg_damage_event_new_explosion (pos, radius, energy)` ...): they apply the physics (impact E = p v / 2, projectile E = m v² / 2) and normalise directions; every entry point validates.
- `apply_damage()` delivers now; **inside an `LrgDynamicsWorld` signal handler use `queue_damage()`** (applied at the next `lrg_destruction_world_step()`). `event-budget` caps queued events per step.
- Contacts become damage: `lrg_destruction_world_set_dynamics()` + `lrg_destruction_world_bind_body (world, body, destructible)`; contacts with a normal impulse >= `contact-threshold` (50 N·s) queue impacts.
- Determinism: no `g_random_*()`, no wall clock, no hash order in destructibles. Randomness comes from `lrg_damage_event_derive_seed (event, salt)`. The event log (`recording`) replayed at the same ticks reproduces everything; compare `lrg_destruction_world_checksum()`.
- The world is `LrgSimStateful` ("destruction-world") and `LrgSaveable`; loads are all-or-nothing and need the same level (same destructibles, same ids, same order).
- Effects never feed back into the simulation: servers skip `LrgDestructionEffects`.

## Materials (material.org)

```c
g_autoptr(LrgDestructionMaterial) m = lrg_destruction_material_new_preset ("brick", &error);
gdouble dmg = lrg_destruction_material_effective_damage (m, LRG_DAMAGE_TYPE_BLAST, energy); /* energy x mult - hardness */
gdouble hp  = lrg_destruction_material_health_for_volume (m, volume);                       /* toughness x volume */
```

- Presets: concrete, brick, stone, wood, glass, metal, ice, dirt, plaster (`lrg_destruction_material_list_presets()`).
- Bond limits (tensile/compressive/shear, Pa) feed the stress solver; toughness (J/m³) sets health; hardness (J per event) ignores weak hits; pattern (voronoi, brick, radial, splinter, slice), chunk size, hierarchy depth, grain axis; deformable + yield + max dent; debris lifetime, smallest body, colours, sound family.
- `.rdmat` YAML: `format: rdmat`, `version: 1`, `name` required; `preset:` fills the rest first; unknown keys are errors.

## Writing a destructible (destructible.org)

Implement `LrgDestructible` (prerequisite `LrgSimStateful`): id, dimension, bounds, material, state, `apply_damage (event, result, error)`, `restore`; optional `step`, `attach`/`detach`.

- Call the `lrg_destructible_*()` wrappers. `lrg_destructible_apply_damage()` validates, skips out-of-reach events, initialises the result and **emits `state-changed` itself** — never emit it from `apply_damage`; do emit it (`lrg_destructible_emit_state_changed()`) for changes in `step`, loads, restores.
- New debris body → `lrg_destructible_emit_debris_spawned (self, body, volume, tag)`; the world registers it with the debris manager (owner = your id, tag = your index).
- Bounds must shrink as pieces fall off. Loads must be all-or-nothing.

## Debris (debris.org)

`lrg_destruction_world_get_debris_manager()`: ages pieces, freezes ones asleep for `freeze-delay`, fades after the material's lifetime (`get_piece_fade()`), culls past `cull-distance` from `lrg_destruction_world_set_viewer()`, removes the oldest over `max-pieces` (256), drops pieces whose body was evicted. Drop render data in `piece-removed`; bake resting pieces in `piece-settled`.

## Effects (effects.org)

```c
LrgDestructionEffects *fx = lrg_destruction_effects_new ();
lrg_destruction_effects_set_dust_particles (fx, dust);
lrg_destruction_effects_set_screen_shake (fx, shake);
lrg_destruction_effects_set_decal_set (fx, decals);      /* crack + scorch decals drawn by the decal pass */
lrg_destruction_effects_attach (fx, world);
lrg_destruction_effects_preload_sounds (fx);              /* synthesize clips on a worker during load */
```

- Hits: knock sound, puff, crack decal. Breaks: dust, shards, break sound, scorch for blasts. Blasts: explosion sound + shake once. Collapse (to destroyed): rumble, shake, dust.
- Every request goes through the `effect` signal (default handler runs last): stop the emission to replace one kind.
- Sounds only play into an audio device the game already opened; new foley clips: `LRG_FOLEY_IMPACT_{STONE,WOOD,GLASS,METAL}`, `BREAK_{STONE,WOOD,METAL}`, `SHATTER_GLASS`, `EXPLOSION`, `COLLAPSE`.

## Fracture (physics/fracture.org)

```c
LrgFracture *f = lrg_fracture_new ();
lrg_fracture_set_mesh (f, nv, pos, uv, ni, idx, mats, &error);   /* any closed, outward mesh; convex or not */
g_object_set (f, "pattern", LRG_FRACTURE_PATTERN_SPLINTER, "elongation", 6.0f, "chunk-count", 24, NULL);
lrg_fracture_set_grain_axis (f, axis);
LrgFractureJob *job = lrg_fracture_build_start (f);              /* worker; wait at a fixed tick */
LrgFracture *built = lrg_fracture_job_wait (job, &error);
lrg_fracture_build_hierarchy (built, 1, &error);                 /* second level per chunk */
lrg_fracture_get_bond (built, i, &a, &b, &area, centroid, normal); /* stress-solver input */
```

- Patterns: voronoi (seed mode), brick (running bond), radial (glass rings round the impact), splinter (stretched along the grain), slice (slabs across it).
- Chunk count != seed count: cells split into components, slivers (< 1e-9 volume) are dropped. Non-convex chunks have convex parts; `create_shape()` makes a compound.
- `.rfracture` is v2 (parts, bonds, children); v1 loads with bonds recomputed. `NOT_CONVEX` is never returned since 0.16; inside-out is `INVALID`; `DEGENERATE` only after 8 perturbed/re-seeded retries (no known input reaches it).
- Geometry is in `src/physics/lrg-fracture-geometry.c` (private): strict half-space clip, canonical crossings, leftmost-turn loop chaining, ear clipping with hole bridges plus diagonal checks. `tests/test-fracture-shapes.c` fuzzes it (`LRG_TEST_FUZZ_ROUNDS=6000`).

## Structures (stress-solver.org, destructible-mesh.org)

```c
LrgDestructibleMesh *house = lrg_destructible_mesh_new ("house");
lrg_destructible_mesh_add_part (house, slab_fracture, concrete, slab_matrix, &error);  /* built fractures, rigid matrices */
lrg_destructible_mesh_add_part (house, wall_fracture, brick, wall_matrix, &error);    /* bonded where faces touch */
g_object_set (house, "strength-scale", 0.5, NULL);                                    /* real strengths rarely collapse */
lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (house), &error);                  /* prepares: graph, anchors, statics */
/* each fixed step */
lrg_dynamics_world_step (physics, dt, NULL, NULL);
lrg_destruction_world_step (world, dt);
lrg_destructible_mesh_draw (house);                                                   /* inside a 3D mode */
```

- Chunk states: ATTACHED (static body, collision instance, nav solid) -> FALLING (cluster body; keeps breaking where it rests) -> GONE.
- Anchors: ground (lowest point by default), `add_anchor_box`, `clear_anchors`. No anchor = it falls.
- `LrgStressSolver` alone for any bond graph: `add_node`, `add_bond`, `solve`, `break_overloaded`, `update_islands`.
- Named members (0.16.4, destructible-structure.org): `LrgDestructibleStructure *st = lrg_destructible_structure_new ("house")`; `add_member (st, "east-wall", fracture, material, matrix, &error)`; add `lrg_destructible_structure_get_mesh (st)` to the world. Members added while it stands bond in at once (no overlap with falling pieces); `remove_member` takes one out in place (what hung from it falls); `get_chunk_member`, `count_member_chunks`, signals `member-added`/`member-removed`. Restore undoes damage, not membership; a state from another membership is refused. Mesh level: `add_part` works on a prepared mesh, `remove_part`, `is_part_removed`, `get_part_chunks`.
- ECS: `destructible-mesh3d` component (material, pattern, chunk-count, hierarchy-depth, structure, strength-scale); `lrg_world3d_get_destruction()`. Same `structure` name = members of one `LrgDestructibleStructure` (named by GUID, else entity name); late joiners bond in, a leaving member takes only its part; `lrg_destructible_mesh_component_get_destructible_structure()`.
- Levels (0.16.2): a node's `destructible:` block (`kind: mesh|terrain|deformable`, then component properties; `chunks`/`depth`/`fracture` aliases, `_` -> `-`) loads as that component and saves as `components:` with `props:`. Component properties in a level always go under `props:`.
- `LrgNavRebaker` (`set_nav_rebaker`), `LrgStaticBatch` items (`add_mesh_item`/`remove_item`), `lrg_fracture_chunk_get_contact()`.

## Dents and craters (deformation.org, terrain.org)

- Editor terrains (`.rterrain`, `terrain3d`): add `destructible-terrain3d` beside it (material, crater-scale, max-depth, scorch-material); in code `LrgDestructibleHeightfield (id, asset, material)` + `set_transform (entity world matrix)`.
- `LrgDeformableMesh`: `set_box (half, subdivisions)`, `thickness` for shells (2 mm car panel: 0.002), `set_body (body)` before adding to follow a car (its crashes dent it), `set_tear_fracture` to tear; `deformable3d` component.
- `LrgDestructibleTerrain (id, terrain, material)`: craters from blasts/impacts, `scorch-material`, `max-depth`, heightfield body per chunk; call `lrg_terrain_upload()` each frame.

## 2D (2d.org, physics-world.org#contact-solver-2d)

- Turn `contact-solver` on in the `LrgPhysicsWorld` first; without it polygons, chains and debris pass through everything. Polygons: convex, counter-clockwise, 3-64 corners (`set_polygon_shape` returns FALSE otherwise). Chains are two-sided and only for static bodies.
- `LrgDestructibleTerrain2D (id, w, h, pixel_size, material)`: `set_palette (index, rgba, bedrock)`, `fill_rect`/`fill_heights` (authoring: becomes the restore picture), `carve_circle`/`carve_polygon`, `set_physics`, `update()`; islands not joined to the bottom row or bedrock fall.
- `LrgDestructibleTilemap (id, map, layer, material)`: tileset data `health`, `material`, `damaged_tile`, `destroyed_tile`, `anchor`, `indestructible` (1-based tile ids); `rebuild()` after editing the layer by hand. The stress graph sees statics: an L-shaped tower loads the tower as much as its arm.
- `LrgSpriteShatter (id, w, h, material)`: `set_transform`, `set_texture`, `set_alpha_mask`, `set_physics`, `shatter (x, y, speed)` or damage past its health.
- A world not in metres: set `units-per-meter` on all three and physics gravity in the same units (tiles draw at their texture size, so 32-pixel tiles = 32 units a metre).

- 2D authoring: pixel terrain is a PNG (transparent = air, colour = material): `new_from_image` / `load_image` (after `set_palette`) / `save_image`; `lrgeditorctl destruction terrain2d-info|terrain2d-carve|terrain2d-fill PATH ...`. Tile stages are `.rtileset` custom data (`health`, `material`, `damaged_tile`, `destroyed_tile`, `anchor`, `indestructible`).

## Voxel worlds (voxel.org)

- `LrgVoxelDestructible (id, world, material)`, added to an `LrgDestructionWorld` with a dynamics world (and an `LrgVoxelCollider` on it so pieces land). `set_block_material`, `set_block_indestructible` (bedrock), `damage_voxel`, `check_structure` after your own edits; `draw_debris (mesher)` and `draw_cracks ()` after the renderer.
- Blasts: rays that lose `blast-resistance x health` per voxel: thick or metal walls shield. Games lower `strength-scale` (the demolition view uses 0.25). Floating-island worlds: `floor-y` = `G_MININT` and indestructible cores.
- Stress (all destructibles): tension = bending - axial compression (kern rule); towers fall when their foot is cut to a stub off the middle, stand on opposite corners.

## Network and replays (net-replay.org)

- Send events, not geometry: `lrg_damage_event_to_bytes()` (128 bytes) in an `LrgNetMessage` DATA payload; peers `lrg_destruction_world_queue_damage()` at the stamped tick. Register the destruction world (plus voxel / 2D physics worlds) in the `LrgSimulation`.
- Never put allocation handles (body ids) in state; 2D pieces are transient bodies their owners save.

## Editor (docs/editor/destruction-tools.org)

- Destruction panel (dock `destruction`): Make Destructible, material chips, Preview / Play / Step / Restore, Detonate tool (Blast, Hammer, Cut), exploded view, stress overlay, Anchor Base, Bake. The preview is a sandbox: the level never changes except the component's material, `anchors` and `fracture-path`.
- CLI: `lrgeditorctl destruction materials|material-save|make|preview|stop|stats|detonate|step|restore|view|anchor|bake|show`; MCP `destruction_*`; IPC `destruction.*`.

```sh
lrgeditorctl destruction make material=brick --node Wall
lrgeditorctl destruction preview --node Wall
lrgeditorctl destruction detonate 'position=[0,1,0]' radius=1.5 energy=2e7
lrgeditorctl destruction step 60 && lrgeditorctl destruction stats
lrgeditorctl destruction bake fractures/wall.rfracture
```

## Guide, recipes, benches

- Start from `docs/guides/destruction.org` (crate, anchored wall, building, craters, dents, 2D, voxel, network, budgets; its last block is a whole program `make test` runs) and `docs/guides/destruction-recipes.org` (custom `.rdmat`, custom destructible, own effects, prebaked fractures, debugging a collapse with `lrg_stress_solver_get_bond_load()`, performance).
- Costs: `docs/modules/destruction/performance.org`; measure with `build-aux/xrun.sh bench/build/release/bench/lrg-bench -s fracture-build -s stress-solve -s debris-500 -s crater -s pixel-carve -s voxel-blast` on an idle machine.

## Tests and gates

- Suites: `tests/test-destruction-*.c`, `test-damage-event.c`, `test-destructible.c`, `test-debris-manager.c`; fixture `tests/destruction-fixture.h` (a box destructible).
- `tests/test-api-coverage.sh` (in `make test`): every function documented `Since: 0.16` must be called by a test. Add the test with the function.
- `tests/test-doc-snippets.sh` (in `make test`): every C block of `docs/modules/destruction/*.org` and `docs/guides/destruction*.org` compiles; `#+begin_src c :snippet run` blocks are whole programs that are also linked and run (exit 0). Statement lists are wrapped in a function; blocks with a column-0 `{` or `#include`/`typedef`/`G_DECLARE` are whole files; `#+begin_src c :snippet no` skips one.
