# Destructible environments (0.16.0) and the systems on them (0.17.0)

How to make things break with libregnum's `destruction/` module: one damage model for meshes, buildings, terrain, metal, 2D worlds and voxel worlds. Full reference: `docs/modules/destruction/` (start at `index.org`). This page is the working summary; it grows with each part of the module. The second half ("Systems on destruction") covers what 0.17 built on top: fire, build-and-destroy, AI, vehicle damage, MMO replication, generated structures and template weapons.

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

## Systems on destruction (0.17.0)

The sections below take one system each, after one on what 0.17 added to the destructibles themselves. All of the systems sit on an `LrgDestructionWorld` and reach destructibles only through its public API; none changes the 0.16 rules above. Each has a module page, a test and an example with `--self-test` and `--screenshot FILE --frames N` (example pages: `docs/examples/<example>.org`). Function names and signatures below are from the headers; open the header before using one not listed here.

Step order when several are in play, each fixed step: game logic and AI trees (may queue damage) -> `lrg_dynamics_world_step()` -> `lrg_fire_system_step()` -> `lrg_destruction_world_step()` -> whatever follows the world (`lrg_building_destruction_step()`, `lrg_destruction_sense_step()`; each is documented only relative to the world step) -> server only: `lrg_mmo_destruction_replicator_refresh()`, then build pages.

### Additions to destructibles (0.17: `src/destruction/lrg-destructible.h`, `lrg-destructible-mesh.h`, `lrg-destructible-structure.h`)

Added to the `LrgDestructible` interface in 0.17 (optional vfuncs `occupancy`, `save_snapshot`, `load_snapshot`; a type without them is its solid bounds box and its `LrgSimStateful` bytes):

```c
gdouble  lrg_destructible_get_occupancy   (LrgDestructible *self, const gdouble *min, const gdouble *max, LrgDestructionMaterial **material);
gboolean lrg_destructible_segment_blocked (LrgDestructible *self, const gdouble *from, const gdouble *to, gdouble radius, gdouble *hit_t);
gboolean lrg_destructible_segment_matter  (LrgDestructible *self, const gdouble *from, const gdouble *to, gdouble radius, gdouble *hit_t, gdouble *thickness);
GBytes  *lrg_destructible_save_snapshot   (LrgDestructible *self);
gboolean lrg_destructible_load_snapshot   (LrgDestructible *self, GBytes *bytes, GError **error);
```

- `get_occupancy()` is the filled fraction 0 .. 1 of a world box as the destructible is now; unlike the bounds it sees holes. A pure, deterministic read. 2D destructibles ignore Z.
- `segment_blocked()` / `segment_matter()` march a segment (radius 0 = line of sight, > 0 = a corridor) over the occupancy with at most `LRG_DESTRUCTIBLE_SEGMENT_STEPS` (128) probes; a probe is blocked above `LRG_DESTRUCTIBLE_BLOCKING_FRACTION` (1e-3). Keep segments short through destructibles with unbounded bounds (voxel worlds).
- Per-part repair in place: `lrg_destructible_mesh_restore_part (mesh, part, &error)` and `lrg_destructible_structure_restore_member (structure, name, &error)` put one part or member back to intact where it stands (chunks attached with full health, its debris removed, bonded to what stands around it now, anchored as a join would). No part is added and no index moves, so the result is an ordinary `LrgSimStateful` state; call between steps, never from a dynamics or damage handler. A removed part or a member that left cannot be restored: add it again.
- Per-member figures: `lrg_destructible_structure_get_member_integrity (structure, name)` (standing, undamaged share by volume; says nothing about bonds), `lrg_destructible_structure_get_member_state (structure, name)`, and `lrg_destructible_structure_update (structure)` once per fixed step after the world step to get `member-state-changed` (whoever owns the structure calls it; `LrgBuildingDestruction` does for its own). `lrg_destructible_mesh_get_part_revision (mesh, part)` is a change counter to compare for equality only (not state, not saved).
- A snapshot is what another process needs to turn its intact copy into this one (the state plus what lives elsewhere: voxel chunks, debris records). It is not rollback state and not part of any checksum; loads treat it as untrusted and are all-or-nothing. The debris part is `lrg_debris_manager_save_owner (manager, owner_id)` / `lrg_debris_manager_check_owner_state (bytes, &n, &error)` / `lrg_debris_manager_load_owner (manager, owner_id, bytes, &error)`; after a load, hand rebuilt bodies to pieces with `lrg_debris_manager_rebind_piece()` before the next manager update.

### Fire and heat (`docs/modules/destruction/fire.org`)

`LrgFireSystem` (`src/destruction/lrg-fire-system.h`, final, `LrgSimStateful`): a sparse heat grid over one destruction world. Cells exist only near heat; wood catches, burns its fuel, heats its neighbours and queues thermal damage through the normal damage path. `LrgFireProfile` (`src/destruction/lrg-fire-profile.h`, boxed plain struct: `flammability`, `ignition_temperature`, `fuel_density`, `burn_rate`, `heat_release`, `conductivity`, `flame_color`, `smoke_color`) says how a material burns; `lrg_fire_profile_new_preset (material_name)` has one per destruction-material preset, of which only "wood" burns (the others differ in conductivity).

```c
LrgFireSystem *fire = lrg_fire_system_new (world);                 /* holds a ref on the world */
g_object_set (fire, "damage-fraction", 3.0e-4, "solid-inertia", 12.0, NULL);
lrg_fire_system_ignite (fire, position, 0.3, 1300.0);              /* (position, radius, temperature K) -> cells heated */
lrg_fire_system_extinguish (fire, position, 1.5, 900.0);           /* (position, radius, cooling K) -> burning cells put out */
lrg_fire_system_set_wind (fire, wind);                             /* m/s vector; NULL = calm */
/* each fixed step, in this order */
lrg_dynamics_world_step (physics, dt, NULL, NULL);
lrg_fire_system_step (fire, dt);                                   /* queues thermal damage */
lrg_destruction_world_step (world, dt);                            /* applies it in the same tick */
/* drawing */
lrg_fire_system_set_time (fire, render_time);
n = lrg_fire_system_get_hottest (fire, 6, positions, temperatures); /* for point lights */
lrg_fire_system_draw (fire, &camera_position);                     /* last inside the camera pass */
```

- Also: `lrg_fire_system_set_profile (fire, material_name, profile, &error)` / `get_profile()`, `lrg_fire_profile_new_preset (material_name)`, `lrg_fire_profile_burns()`, `lrg_fire_system_set_fuel_func (fire, func, data, destroy)`, `set_budget (fire, max_cells)`, `get_cell_count()` / `get_burning_count()` / `get_burnt_count()`, `foreach_cell()`, `sample_temperature (fire, position)`, `clear()`. Signals `ignited` and `burned-out` (x, y, z, destructible id), emitted at the end of the step.
- The system only ever QUEUES damage (`lrg_destruction_world_queue_damage()`); its own events come back through `event-applied` and are recognised by a 16-bit tag in the seed plus the `instigator` property. Keep both if you touch event construction, or every fire feeds itself.
- Fuel: an `LrgDestructibleMesh` (and a structure's mesh) is read chunk by chunk with each part's material; every other destructible answers `lrg_destructible_get_occupancy()`, so fuel is only where its matter is (a type without the `occupancy` vfunc is its bounds box). `lrg_fire_system_set_fuel_func()` only overrides.
- Energies are game-scale: tune `damage-fraction` (default 0.001) and `solid-inertia` (default 4; the speed of the fire front), not the physics. Stone survives because its material multiplies thermal energy by 0.05; wood by 2.
- `ignite()`, `extinguish()` and `step()` belong to the fixed step on the thread that steps the world; only `set_time()` and `draw()` may use the render clock.
- After `lrg_destruction_world_restore_all()` call `lrg_fire_system_clear()`. Burnt-out cells are remembered by position until `clear()`.
- Register the world, then the fire, in an `LrgSimulation` (registration order is serialization order). The fuel function is code, not state: set the same one on every peer.
- Heat moves through cell faces only (raise `air-conductivity` for fires that leap gaps). Call `lrg_fire_system_release_gpu()` before the window closes.
- Copy from `examples/destruction-fire.c` (`scene_init()`, `scene_step()`, `scene_restore()`).

### Build and destroy (`docs/modules/destruction/building.org`)

`LrgBuildingDestruction` (`src/building/lrg-building-destruction.h`, final): the bridge between the building module and one `LrgDestructibleStructure`. Every `LrgBuildingInstance` placed on a followed `LrgBuildGrid` becomes a named, load-bearing member. `LrgBuildingPiece` (boxed: `kind` FLOOR/WALL/PILLAR/BLOCK, `height`, `thickness`, `material`, `chunks`, `seed`, `anchored`) says how a definition is built.

```c
LrgBuildingDestruction *bridge = lrg_building_destruction_new (world, "base");
lrg_building_destruction_set_origin (bridge, 0.0, 0.0, 0.0);       /* mapping first: before any piece */
lrg_building_destruction_set_cell_size (bridge, 1.0);
lrg_building_destruction_add_grid (bridge, grid, level, &error);   /* one grid per build level */
lrg_building_destruction_set_level_base (bridge, level, metres);
g_autoptr(LrgBuildingPiece) piece = lrg_building_piece_new (LRG_BUILDING_PIECE_BLOCK);
piece->height = 2.4; piece->chunks = 12;
lrg_building_piece_set_material (piece, "brick");
lrg_building_destruction_set_piece (bridge, "wall", piece, &error);
lrg_building_destruction_add_def (bridge, wall_def);
/* placing: ask both rules, then put the building on the grid */
if (lrg_building_destruction_can_place_supported (bridge, def, x, y, rotation, level))
	lrg_build_grid_place_building (grid, instance);               /* the bridge queues it */
/* each fixed step, after the destruction world */
lrg_destruction_world_step (world, dt);
lrg_building_destruction_step (bridge);                            /* destroyed pieces leave, queued pieces join */
```

- Also: `flush()` (join everything queued now), `add_instance()` / `remove_instance()` (by hand), `is_joined()`, `has_instance()`, `get_integrity (bridge, instance)` (standing, undamaged share by volume, 0 .. 1), `repair (bridge, instance, &error)`, `get_piece_bounds()` (the box for a placement ghost), `cell_to_world()` / `world_to_cell()`, `get_member_name()` / `lookup_instance()`, `get_structure()`, `get_piece_count()` / `get_pending_count()`, `set_max_joins_per_step()` (default 4, 0 = no limit), `set_collapse_threshold()`, `save()` / `load (bridge, bytes, &error)`. Signals `piece-joined (instance)` and `piece-destroyed (instance, level)`.
- One bridge per structure; one `LrgBuildGrid` per level, because a grid holds one building per cell: slabs and the walls on them need different levels. Thin walls cannot share a corner cell; close rectangles with full-cell `BLOCK` walls laid as a pinwheel.
- Set origin, cell size and level bases before the first piece; levels must not overlap in height (parts of a structure must not overlap).
- The save form is the member operation log (every join and leave), because members that left keep their part index in the mesh. Never save only the living pieces. Load into a fresh, identically configured bridge, then load the mesh's own `LrgSimStateful` state for the damage: pieces first, damage second.
- `lrg_building_destruction_repair()` restores the member in place with `lrg_destructible_structure_restore_member()`: no new mesh part, `piece-repaired` fires (not `piece-joined`), and it is mesh state, not a membership change. Piece lists saved by 0.17.0 (REMOVE+ADD for a repair) still load.
- A destroyed piece is found by `step()`, not at the blast; its building is taken off the grid and its cells are free. With `collapse-threshold` 0 a wall with one standing chunk is not destroyed.
- Integrity is not stability: a whole piece whose support is failing reports 1 until it falls.
- The support rule can live in the placement system itself: `lrg_placement_system_set_placement_check (placement, check, user_data, destroy)` takes an `LrgPlacementCheck (definition, grid_x, grid_y, rotation, user_data)` consulted after the grid's and the resource check, so `is-valid` and `confirm()` follow it; call `lrg_placement_system_revalidate()` when what the check looks at changed while the cursor stood still (the structure under the ghost grew or fell). The callback gets no level: capture the bridge and the level in `user_data` and call `lrg_building_destruction_can_place_supported()` from it.
- `lrg_placement_system_confirm()` returns a reference the caller owns (transfer full); the example places on the grid itself after asking `lrg_placement_system_is_valid()`.
- Lower the structure mesh's `strength-scale` before the first piece joins for game-like collapse.
- Copy from `examples/destruction-builder.c` (`game_init()`, `game_can_place()`, `game_place()`, `game_repair()`, `game_step()`).

### AI that reacts to destruction (`docs/modules/ai/destruction.org`)

Three headers. `LrgDestructionSense` (`src/ai/lrg-destruction-sense.h`, final, `LrgSimStateful`) writes facts about a destruction world onto agents' blackboards. The breach planner (`src/ai/lrg-breach-planner.h`: `LrgBreachAttacker`, `LrgBreachPlan`, `LrgBreachCandidate`, `LrgBreachCrossing`, all plain structs) prices obstacles by material. Four leaves (`src/ai/lrg-bt-destruction.h`): `LrgBTHeardBlast`, `LrgBTCoverIntact`, `LrgBTIsUnsafe`, `LrgBTBreach`.

```c
LrgDestructionSense *sense = lrg_destruction_sense_new (world);
lrg_destruction_sense_add_agent (sense, agent_id, blackboard, hearing_radius, &error);
lrg_destruction_sense_set_agent_position (sense, agent_id, position);   /* whenever it moved */
lrg_destruction_sense_set_agent_goal (sense, agent_id, goal);           /* clears path-changed */
lrg_destruction_sense_set_cover (sense, agent_id, "wall-3", cover_position);
score = lrg_destruction_sense_evaluate_cover (sense, position, threat_position, &cover_id, &error); /* 0 .. 1 */
blocked = lrg_destruction_sense_line_blocked (sense, from, to);

g_autoptr(LrgBreachAttacker) weapon = lrg_breach_attacker_new (LRG_DAMAGE_KIND_EXPLOSION, LRG_DAMAGE_TYPE_BLAST, 6.0e4, 2.5, 2.0); /* kind, type, energy, radius, hits per second */
weapon->walk_speed = 2.5; weapon->detour = 8.0;
g_autoptr(LrgBreachPlan) plan = lrg_breach_planner_plan (world, start, goal, weapon, around_length, &error); /* around_length < 0: no path */
n = lrg_breach_planner_trace (world, from, to, radius, crossings, max_crossings);   /* standing destructibles a corridor crosses */

/* the breach leaf reads its inputs from the blackboard */
lrg_blackboard_set_object (bb, LRG_BREACH_KEY_WORLD, G_OBJECT (world));
lrg_bt_destruction_set_vector (bb, LRG_BREACH_KEY_START, start);
lrg_bt_destruction_set_vector (bb, LRG_BREACH_KEY_GOAL, goal);
lrg_bt_destruction_set_attacker (bb, weapon);
lrg_blackboard_set_float (bb, LRG_BREACH_KEY_AROUND_LENGTH, (gfloat) around_length);
LrgBTBreach *breach = lrg_bt_breach_new ();
lrg_bt_destruction_register_node_types ();   /* .rbt types heard_blast, cover_intact, is_unsafe, breach */
```

- The loop, every fixed step, in this order: trees tick (a breach leaf may queue one event) -> `lrg_destruction_world_step()` -> `lrg_destruction_sense_step (sense, dt)` -> move agents and call `set_agent_position()`. Facts are written in `sense_step()`, never in the world's signal handlers, so a fact appears one step after its cause.
- Facts are blackboard keys, constants in the header: `LRG_DESTRUCTION_KEY_HEARD`, `_BLAST_X/_Y/_Z`, `_BLAST_ENERGY`, `_BLAST_LOUDNESS`, `_BLAST_TICK`, `_BLAST_KIND` (-1 before the first), `_THREAT` (0 .. 1, decays linearly), `_COVER_LOST`, `_COVER_STATE`, `_UNSAFE`, `_UNSAFE_ID`, `_PATH_CHANGED` (stays until the goal is set again), `_PATH_CHANGED_ID`. Blackboard floats are single precision.
- Call `lrg_destruction_sense_step (sense, 0.0)` once after registering agents so the trees' first tick reads baseline facts.
- The world emits nothing when a destructible is removed: call `lrg_destruction_sense_resync()` after removing one.
- Obstacles are their matter: the planner's trace and `line_blocked()` march each destructible with `lrg_destructible_segment_matter()` / `segment_blocked()` (at most 128 probes), so a hole unblocks a line; only a type without `occupancy` is its bounds box. Prepared meshes are costed chunk by chunk (real hits never exceed the plan and are at least half of it). `LrgBTBreach` is through when its corridor trace is clear.
- `LrgBTBreach` plans on its first tick, then queues one event every 1 / `hits_per_second` s until the obstacle is through; it fails (so a selector can walk round) when walking is no slower, nothing can be opened or an input is missing, and after `max_hits_factor` (3) x the planned hits. Read `lrg_bt_breach_get_plan()` and `lrg_bt_breach_get_hits_fired()` for overlays; the first tick also writes the plan to the blackboard (`LRG_BREACH_KEY_DECISION`, `_TARGET_ID`, `_TARGET`, `_VIA`, `_TIME`, `_AROUND_TIME`, `_HITS_FIRED`, `_HITS_LEFT`), so the action after the leaf reads where to walk with `lrg_bt_destruction_get_vector (bb, LRG_BREACH_KEY_VIA, via)`.
- The planner is not a pathfinder: straight legs at the attacker's height, one obstacle per detour, the way round comes from the caller. `lrg_breach_plan_make_event (plan, attacker, shot, &event)` builds the event it costed; `lrg_breach_planner_candidates()` lists every candidate for debug views.
- Sound ignores walls. Loading the sense's state needs the same agents in the same order and writes the facts back to the blackboards (load the world first, then the sense).
- Copy from `examples/destruction-ai.c` (`game_init()`, `defender_tree()`, `breacher_tree()`, `follower_take_opening()`, `game_step()`).

### Vehicle damage (`docs/modules/destruction/vehicle.org`)

`LrgVehicleDamage` (`src/vehicle/lrg-vehicle-damage.h`, final, `LrgDestructible` + `LrgSimStateful`): the damage model of one `LrgVehicle`. One event dents the shell (an `LrgDeformableMesh`) and takes health from named part boxes; failed parts detach as debris, disable the engine or blow the fuel tank; `LrgVehicleHandling` is derived from what is left.

```c
LrgVehicleDamage *damage = lrg_vehicle_damage_new_box_body ("car-1", vehicle, NULL, NULL, 12, &error); /* id, vehicle, material, half extents, subdivisions */
/* or: lrg_vehicle_damage_new (id, vehicle, body, material) + lrg_vehicle_damage_add_default_parts (damage) */
lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (damage), &error);
lrg_vehicle_damage_apply_handling (damage);                        /* first call captures the baselines */
/* each fixed step */
lrg_vehicle_damage_set_steering (damage, steering);                /* instead of the vehicle's setter: adds the pull */
lrg_vehicle_update (vehicle, dt);
if (crashed)
	lrg_vehicle_damage_report_collision (damage, world_point, world_normal, relative_speed, other_mass); /* other_mass 0 = immovable */
lrg_vehicle_damage_sync_pose (damage);
lrg_dynamics_world_step (physics, dt, NULL, NULL);
lrg_destruction_world_step (world, dt);
lrg_vehicle_damage_apply_handling (damage);                        /* idempotent */
```

- Also: `add_part (damage, name, min, max, health, flags, wheel_index, &error)` (flags `LRG_VEHICLE_PART_DETACHABLE | _CRITICAL | _FUEL | _WHEEL`), `find_part (damage, "wheel_0")` (index or -1), `get_part_fraction (damage, index)`, `is_part_detached (damage, index)`, `get_part_health (damage, name)`, `get_part_transform (damage, index, matrix, half_extents)`, `damage_part (damage, name, amount)`, `get_handling (damage, &handling)`, `get_total_integrity()`, `is_disabled()`, `is_fuel_exploded()`, `repair_part (damage, name)`, `repair_all()`, `get_body()`. Signals `part-detached`, `fuel-exploded`, `disabled`.
- `LrgVehicle` has no collision detection: the game finds crashes. Report a car-against-car crash once, on either car; the world delivers the event by area to both. Crashes below `min-collision-speed` (2 m/s) are ignored; `impact-radius` defaults to 1.2 m.
- Do not add the shell to a destruction world yourself; the damage model feeds it.
- `LrgVehicle` calls -X "left" (wheel 0, negative steering, `left_door`); drawn in raylib's right-handed world with +Z forward that side is on the driver's right. Label by what is seen.
- Default parts: `front_bumper`, `rear_bumper`, `hood`, `left_door`, `right_door`, `roof`, `engine` (critical), `fuel_tank` (fuel), `wheel_0` ..; health is in joules of effective damage. Add parts before the first save; at most 64 parts, parts cannot be removed.
- Loose parts are removed last part first and rebuilt first part first so they keep their dynamics slots; do not change that order, peers that load state depend on it. State holds poses, never body ids.
- The steering pull is added to the input, not the physics; the arcade `LrgVehicle` does not read wheel friction. A disabled vehicle rolls out; `LrgVehicleDamage` does not touch `lrg_vehicle_damage()` / `lrg_vehicle_is_destroyed()`: connect `disabled` if the game wants that.
- The shell is one mesh: to show a hole where a part came off, draw from the arrays and skip triangles inside detached parts' boxes.
- Copy from `examples/vehicle-damage.c` (`car_init()`, `collide()`, `arena_step()`, `car_mesh_update()`).

### MMO replication (`docs/modules/mmo/destruction-replication.org`)

Server: `LrgMmoDestructionReplicator` (`src/mmo/lrg-mmo-destruction-replicator.h`). Client: `LrgMmoDestructionReplica` (`src/mmo/lrg-mmo-destruction-replica.h`). Both worlds load the same level (same destructibles, same ids). The server sends each viewer pages of damage events (128 bytes each) or state snapshots for what lies in its interest range, under a byte budget; the replica validates every page as untrusted input.

```c
/* server */
LrgMmoDestructionReplicator *rep = lrg_mmo_destruction_replicator_new (world, "zone");
lrg_destruction_world_queue_damage (world, event, NULL);
lrg_destruction_world_step (world, dt);
lrg_mmo_destruction_replicator_refresh (rep);                      /* after every step */
g_autoptr(GVariant) page = lrg_mmo_destruction_replicator_build_page (rep, viewer_id, x, y, z, radius, budget, &more, &error);
g_autoptr(GBytes) wire = g_variant_get_data_as_bytes (page);
lrg_mmo_destruction_replicator_acknowledge (rep, viewer_id, sequence, &error);
lrg_mmo_destruction_replicator_forget (rep, viewer_id);            /* disconnect */
lrg_mmo_destruction_replicator_remove (rep, id);                   /* after removing a destructible from the world */

/* client */
g_object_set (client_world, "contact-damage", FALSE, NULL);
LrgMmoDestructionReplica *replica = lrg_mmo_destruction_replica_new (client_world, "zone");
if (lrg_mmo_destruction_replica_apply_bytes (replica, wire, &sequence, &error))
	send_ack (sequence);                                           /* also for a page seen before */
```

- Also: `set_focus (rep, viewer_id, id)`, `mark_changed (rep, id)` (a host edit past the world), `get_revision (rep, id)`, `get_viewer_revision()`, `get_retained_events()`, `get_counters (rep, &pages, &events, &snapshots, &encodings, &bytes)`; replica `apply_page (replica, variant, &sequence, &error)`, `get_revision (replica, id)`, `get_last_sequence()`, `get_server_tick()`, `reset()`, `get_counters (replica, &pages, &events, &snapshots, &rejected)`. Replica signals `damaged`, `snapshot-applied`, `removed`.
- Stop and wait: the same pending page is returned until it is acknowledged; position and budget are ignored for a pending page. Budget between `LRG_MMO_DESTRUCTION_MIN_BUDGET` (1024) and `LRG_MMO_DESTRUCTION_MAX_BUDGET`; a snapshot that fits no page of the budget is sent alone in a larger page.
- The replica applies each event to its one destructible directly, never through the client world (which would deliver it to every destructible in reach again). So the client world's `damaged` signal does not fire for replicated damage: connect effects to the replica's `damaged` and rebuild derived data on `snapshot-applied`.
- Client worlds set `contact-damage` FALSE and never originate damage on replicated destructibles.
- Server loop: damage, step, `refresh()`, then pages. Never build pages inside a handler of the world's destruction signals.
- Membership is the host's: a destructible added at run time must be created on clients by the game's own message first (an unknown id refuses the page). Do not reuse a removed id.
- Damage applied past the world (`lrg_destructible_apply_damage()` directly on the server) needs `mark_changed()`.
- A refused page changes nothing (world, revisions, sequence). Ids over 255 bytes are not replicated.
- Snapshot payloads are the destructible's `lrg_destructible_save_snapshot()` block and `LRG_MMO_DESTRUCTION_PROTOCOL_VERSION` is 2 (0.18.0; version 1 sent the bare `LrgSimStateful` bytes). Any wire change is documented in the module page in the same change. Since 0.18.1 mesh and vehicle snapshots also carry the dynamics contact state (a late joiner stays equal while rubble moves) and a voxel snapshot carries only the chunks that destructible edited; 0.18.0 blocks still load. Since 0.24.1: voxel snapshots carry contact state too (set `LrgVoxelCollider:immediate` on both ends for an exact late joiner; in that mode edit voxels in batches), debris records carry piece ids (never hold a piece id across a snapshot load), and large snapshots can travel in parts: set `split-snapshots` TRUE on the replicator (all clients must be libregnum 0.24.1 or later) to send snapshots larger than a page or than `max-snapshot-bytes` over consecutive pages, up to `max-split-snapshot-bytes` (64 MiB default; set the replica's property of the same name at least as high). `lrg_mmo_destruction_replica_get_transfer()` reports progress; nothing is applied until the last part; `lrg_mmo_destruction_replica_reset()` drops a partial transfer. A 0.24.0 client refuses a 0.24.1 server's mesh, vehicle and in-contact voxel snapshots. Since 0.25.1, all opt-in (defaults write 0.24.1's bytes): parts go only to viewers declared with `lrg_mmo_destruction_replicator_set_viewer_protocol (viewer, version, max_transfers)` (the client reports `lrg_mmo_destruction_replica_get_protocol_version()`); a transfer cut by a reconnect resumes with `lrg_mmo_destruction_replica_reset_keeping_transfers()` + `get_transfer_info()` and `lrg_mmo_destruction_replicator_resume_transfer()`; `max-open-transfers` (both ends) allows several at once; `LrgDebrisManager:cross-owner-order` on the server makes a client that loads owners' snapshots of different ticks match the server; `LrgVoxelDestructible:exact-snapshots` makes voxel snapshots carry solver order at rest and work with default-mode colliders. Turn the last two on only when every client is 0.25.1.
- Copy from `examples/destruction-replication.c` (`client_connect()`, `serve_client()`, `session_step()`).

### Generated structures (`docs/modules/procgen/destructible-structures.org`)

`src/procgen/lrg-procgen-structure.h`: a grid of cell tags becomes one standing `LrgDestructibleMesh` (walls, openings, floors, roof merged into boxes and fractured), and a seed becomes a multi-storey building.

```c
LrgProcgenStructureOptions so;
lrg_procgen_structure_options_init (&so);                          /* WALL concrete, DOOR wooden wall, FLOOR/CORRIDOR open */
so.cell_size = 0.5f; so.wall_height = 2.2f; so.strength_scale = 0.4; so.seed = 17;
lrg_procgen_structure_options_set_opening (&so, tag, "brick", 0.35f, 0.85f);   /* sill, lintel: fractions of the wall height */
LrgDestructibleMesh *walls = lrg_procgen_structure_build (grid, "yard-walls", &so, &error);

LrgProcgenBuildingOptions bo;
lrg_procgen_building_options_init (&bo);
bo.width = 16; bo.depth = 12; bo.storeys = 2; bo.strength_scale = 0.3;        /* cells of bo.cell_size */
LrgDestructibleMesh *house = lrg_procgen_building_generate ("house", seed, &bo, &error);
lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (house), &error);

LrgProcgenStructurePart part;
lrg_procgen_structure_get_part_cells (house, part_index, &part);  /* kind, storey, tag, cell rectangle, world box */
changed = lrg_procgen_structure_write_back (house, storey, grid, LRG_PROCGEN_CELL_FLOOR); /* destroyed walls -> floor cells */
hash = lrg_procgen_structure_hash (house);                         /* equal hashes: equal parts and chunks */
```

- Also: `lrg_procgen_structure_options_set_wall (o, tag, material)`, `set_open (o, tag)`, `clear_tag (o, tag)`, `validate()`; `lrg_procgen_building_generate_grid (seed, &bo, storey, &error)` (one storey's plan), `lrg_procgen_structure_get_storey_count (mesh)`, `get_grid (mesh, storey)`, `get_cell_size (mesh, origin)`; 2D: `lrg_procgen_structure_build_tilemap (grid, id, rules, tileset, material, units_per_meter, &error)` gives an `LrgDestructibleTilemap`.
- The wall merge order (per tag, row-major, grow right then down, capped by `max_run`) decides part indices, fracture seeds and so every checksum. Treat the merge order, the fracture seeds and the plan generator as a format: changing one changes every generated structure.
- Grid columns run along +X, rows along +Z; `origin` is cell (0, 0)'s corner and the ground height. Boxes only, axis-aligned, walls a cell thick: use a small `cell_size`, not thin walls.
- Real strengths hold buildings up; lower `strength_scale` (the example: 0.3 buildings, 0.4 yard). Long slab spans at a low scale need `max_span` and its pillars.
- One mesh per building, not one for a town: each mesh has its own stress graph and only changed graphs are solved.
- Generation is synchronous and self-contained (a worker thread is fine); add the mesh to the world on the simulation thread at a fixed tick. For panes or stairs set `prepare` off, add parts with `lrg_destructible_mesh_add_part()`, then prepare.
- `write_back()` looks at walls only and does not tell a low hole from a high one; rebuild navigation when it returns > 0. At most 32 cell rules and 16 storeys.
- Copy from `examples/destruction-procgen.c` (`compound_init()`, `compound_paint()`, `compound_hash()`).

### Weapon damage in the templates (`docs/modules/template/weapon-damage.org`)

`LrgWeaponDamage` (`src/template/lrg-weapon-damage.h`, boxed plain struct: `kind`, `type`, `falloff`, `energy`, `impulse`, `radius`, `range`, `penetration`, `pellets`, `spread`) turns a muzzle and an aim into damage events. `LrgFPSTemplate`, `LrgThirdPersonTemplate` and `LrgShooter2DTemplate` gain the properties `destruction-world`, `weapon-damage`, `step-destruction` (default TRUE) and the signal `environment-hit (LrgDamageEvent *)`; the 2D shooter also `units-per-meter`.

```c
g_autoptr(LrgWeaponDamage) rocket = lrg_weapon_damage_new_preset ("rocket", &error);  /* pistol rifle shotgun rocket grenade melee */
g_object_set (game, "destruction-world", world, "weapon-damage", rocket, NULL);       /* the template's fire path now damages it */
/* the game steps physics, the template steps the destruction world */
static void
my_game_fixed_update (LrgGameTemplate *template, gdouble delta)
{
	lrg_dynamics_world_step (MY_GAME (template)->dynamics, (gfloat) delta, NULL, NULL);
	LRG_GAME_TEMPLATE_CLASS (my_game_parent_class)->fixed_update (template, delta);
}
/* without a template */
g_autoptr(GPtrArray) events = lrg_weapon_damage_fire (rocket, world, origin, direction, 1.0, seed, instigator, &error); /* units_per_meter 1 in 3D */
```

- Also: `lrg_weapon_damage_list_presets()`, `validate()`, `make_events (weapon, origin, direction, seed, instigator)` (events without tracing or queueing), `trace (world, origin, direction, max_distance, &distance)`, `get_pellet_direction()`; per template `lrg_fps_template_shoot_environment (self)`, `lrg_third_person_template_shoot_environment (self)`, `lrg_shooter_2d_template_shoot_environment (self, x, y, direction_x, direction_y)`.
- A template with a NULL `destruction-world` behaves exactly as before 0.17. Keep it that way when changing the templates.
- `fire()` queues (safe from physics callbacks); the events apply at the world's next step. Shots are hit scans: no flight time, no drop.
- Presets are real loads: a rifle round is 3.3 kJ against a concrete chunk's ~120 kJ. Scale `energy` for a game (the example multiplies rifle and shotgun by 60) and say so.
- A game that steps its destruction world itself (a `World3D` does) sets `step-destruction` FALSE, or the world is stepped twice.
- 2D: set the shooter's `units-per-meter` to the destructibles' value; radius, range and penetration are scaled, energies are not.
- The template's shot counter is not saved state: for rollback or replays record the events (`lrg_destruction_world_set_recording()`) or call `lrg_weapon_damage_fire()` with seeds from the simulation.
- Copy from `examples/destruction-procgen.c` (`game_build()`, `game_set_weapon()`, `game_on_fire()`, `game_fixed_update()`).

## Guide, recipes, benches

- Start from `docs/guides/destruction.org` (crate, anchored wall, building, craters, dents, 2D, voxel, network, budgets; its last block is a whole program `make test` runs) and `docs/guides/destruction-recipes.org` (custom `.rdmat`, custom destructible, own effects, prebaked fractures, debugging a collapse with `lrg_stress_solver_get_bond_load()`, performance).
- Costs: `docs/modules/destruction/performance.org`; measure with `build-aux/xrun.sh bench/build/release/bench/lrg-bench -s fracture-build -s stress-solve -s debris-500 -s crater -s pixel-carve -s voxel-blast` on an idle machine.

## Tests and gates

- Suites: `tests/test-destruction-*.c`, `test-damage-event.c`, `test-destructible.c`, `test-debris-manager.c`; fixture `tests/destruction-fixture.h` (a box destructible).
- 0.17 suites: `tests/test-fire-system.c`, `test-building-destruction.c`, `test-ai-destruction.c`, `test-vehicle-damage.c`, `test-mmo-destruction-replicator.c`, `test-procgen-structure.c`, `test-weapon-damage.c`; the six examples' `--self-test` runs in `tests/test-examples-smoke.sh`.
- `tests/test-api-coverage.sh` (in `make test`): every function documented `Since: 0.16` must be called by a test. Add the test with the function.
- `tests/test-doc-snippets.sh` (in `make test`): every C block of `docs/modules/destruction/*.org` and `docs/guides/destruction*.org` compiles; `#+begin_src c :snippet run` blocks are whole programs that are also linked and run (exit 0). Statement lists are wrapped in a function; blocks with a column-0 `{` or `#include`/`typedef`/`G_DECLARE` are whole files; `#+begin_src c :snippet no` skips one.
