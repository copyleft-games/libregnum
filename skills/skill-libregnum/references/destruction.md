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
- ECS: `destructible-mesh3d` component (material, pattern, chunk-count, hierarchy-depth, structure, strength-scale); `lrg_world3d_get_destruction()`.
- `LrgNavRebaker` (`set_nav_rebaker`), `LrgStaticBatch` items (`add_mesh_item`/`remove_item`), `lrg_fracture_chunk_get_contact()`.

## Dents and craters (deformation.org, terrain.org)

- `LrgDeformableMesh`: `set_box (half, subdivisions)`, `thickness` for shells (2 mm car panel: 0.002), `set_body (body)` before adding to follow a car (its crashes dent it), `set_tear_fracture` to tear; `deformable3d` component.
- `LrgDestructibleTerrain (id, terrain, material)`: craters from blasts/impacts, `scorch-material`, `max-depth`, heightfield body per chunk; call `lrg_terrain_upload()` each frame.

## Tests and gates

- Suites: `tests/test-destruction-*.c`, `test-damage-event.c`, `test-destructible.c`, `test-debris-manager.c`; fixture `tests/destruction-fixture.h` (a box destructible).
- `tests/test-api-coverage.sh` (in `make test`): every function documented `Since: 0.16` must be called by a test. Add the test with the function.
- `tests/test-doc-snippets.sh` (in `make test`): every C block of `docs/modules/destruction/*.org` compiles. Statement lists are wrapped in a function; blocks with a column-0 `{` or `#include`/`typedef`/`G_DECLARE` are whole files; `#+begin_src c :snippet no` skips one.
