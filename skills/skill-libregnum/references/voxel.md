# Voxel worlds and voxel assets (0.15.0)

How to build voxel games with libregnum's `voxel/` module: editable streamed worlds, voxel art assets, and the engine systems that work with them. Full reference: `docs/modules/voxel/` (start at `index.org`). This page is the working summary; it grows with each part of the module.

## Rules that matter

- A voxel is a `guint16` id; `0` is `LRG_VOXEL_AIR`. Ids mean nothing without a block registry (`LrgVoxelBlockRegistry`); art uses a 256-entry `LrgVoxelPalette` and `lrg_voxel_palette_to_registry()`.
- Voxel `(x, y, z)` covers `[x, x+1)` on each axis; Y is up; `voxel-size` scales to world units. Chunks are 32^3; negative coordinates use floor division (`lrg_voxel_world_to_chunk()`), never `/` or `%`.
- One thread owns a world, its chunks and its registry. Off-thread work uses `lrg_voxel_chunk_copy()` / `lrg_voxel_block_registry_copy()`. `LrgVoxelRegionStore` is the only thread-safe type.
- Iteration is sorted (z, y, x) and checksums ignore layout: keep it that way (replays and lockstep compare `lrg_voxel_world_checksum()`).
- Block ids are assigned in registration order: register blocks in a fixed order (load one YAML file) or saves and network edits break.
- Large edits: `LrgVoxelEditBatch` (one `chunk-changed` per chunk, returns its undo batch) or `lrg_voxel_world_begin_batch()` / `end_batch()`.
- Binary formats (`LVCK` chunks, `LVVL` volumes, `LVEB` edit batches, `LVRG` regions) are little-endian, validated field by field, and fail with `LRG_VOXEL_ERROR_CORRUPT` / `_VERSION`, never crash. Changing one means bumping its version byte and its docs page.

## Storage (chunk.org, volume.org)

- `LrgVoxelChunk`: palette compressed; widths 0 (uniform), 1, 2, 4, 8, 16 bits. Bulk: `lrg_voxel_chunk_copy_ids()` / `set_ids()` (dense, `x + 32 (y + 32 z)`). `compact()` shrinks after mass overwrites. Density channel (smooth surfaces, iso 128) and light channel (sky << 4 | block; derived, not in revision/checksum).
- `LrgVoxelVolume`: finite dense box (model parts, stamps, debris); rotate/mirror/trim/crop/paste; `LVVL` RLE bytes.

## World (world.org)

```c
g_autoptr(LrgVoxelWorld) world = lrg_voxel_world_new ();
lrg_voxel_block_registry_load_from_file (lrg_voxel_world_get_registry (world), "data/blocks.yaml", &error);
guint16 stone = lrg_voxel_block_registry_lookup (lrg_voxel_world_get_registry (world), "stone");
lrg_voxel_world_set_voxel (world, x, y, z, stone);   /* creates the chunk; emits chunk-changed */
```

- Signals `chunk-changed` (also for loaded face neighbours of a border write), `chunk-loaded`, `chunk-unloaded`.
- Dirty = re-mesh (`take_dirty_chunks()` once a frame). Modified = differs from generation, save it (`get_modified_chunks()`, set by edits, cleared by `insert_chunk()` and saving).
- `LrgVoxelSource` (world and volume): `get_voxel`, `get_bounds`, `get_density`, `copy_region`.

## Blocks (blocks-palette.org)

YAML (`lrg_voxel_block_registry_load_from_file`, all-or-nothing, `LRG_VOXEL_ERROR_PARSE` names the key):

```yaml
atlas: { path: blocks.png, tiles-x: 16, tiles-y: 16 }
blocks:
  - { name: grass, color: "#5d8a3a", tiles: { side: 2, top: 0, bottom: 1 } }
  - { name: glass, mode: transparent, color: "#ccddff88", light-opacity: 0 }
  - { name: torch, mode: cutout, emission: 14, collidable: false }
```

Modes: `opaque` (hides neighbours), `cutout` (alpha test), `transparent`, `liquid` (not collidable), `invisible` (not meshed, collidable).

Mods add blocks with `LrgVoxelBlockProvider` (`add_blocks (registry)`); the game calls `lrg_mod_manager_add_voxel_blocks (manager, registry, &error)` after its own registry, so ids follow mod load order.

## Picking and editing (raycast-editing.org)

```c
LrgVoxelRayHit hit;
if (lrg_voxel_world_raycast (world, LRG_VOXEL_RAY_VISIBLE, eye.x, eye.y, eye.z, dir.x, dir.y, dir.z, 6.0, &hit))
    lrg_voxel_world_set_voxel (world, hit.prev_x, hit.prev_y, hit.prev_z, stone);   /* place on the face */

g_autoptr(LrgVoxelEditBatch) blast = lrg_voxel_edit_batch_new ();
lrg_voxel_edit_batch_fill_sphere (blast, cx, cy, cz, 4.0, LRG_VOXEL_AIR);
g_autoptr(LrgVoxelEditBatch) undo = lrg_voxel_edit_batch_apply (blast, world);  /* apply undo to revert */
```

Network: `record_revisions()` + `to_bytes()` on the sender, `new_from_bytes()` + `apply_checked()` (`LRG_VOXEL_ERROR_STALE`) on the receiver.

## Saving (region-format.org)

`LrgVoxelRegionStore` over a directory: `save_world()` stores modified chunks only (zlib, 16^3 chunks per `r.X.Y.Z.rvreg`, atomic writes); `load_chunk()` returns `NULL` with success when nothing is stored. Restored chunks must be marked modified.

## Meshing and drawing (meshing.org, rendering.org)

```c
g_autoptr(LrgVoxelRenderer) renderer = lrg_voxel_renderer_new (world);
lrg_voxel_renderer_set_shader (renderer, lrg_light_set_get_shader (lights));   /* lit; NULL = unlit */
/* each frame */
lrg_voxel_renderer_update (renderer, eye.x, eye.y, eye.z);   /* meshes dirty chunks, nearest first, budgeted */
lrg_light_set_apply (lights, eye.x, eye.y, eye.z);
lrg_camera_begin (cam); lrg_voxel_renderer_draw (renderer); lrg_camera_end (cam);
/* before closing the window */
lrg_voxel_renderer_release_gpu (renderer);
```

- `LrgVoxelMesher` (greedy faces + per-vertex AO + baked light; surface nets for `smooth: true` blocks) reads a box padded by one cell: chunks mesh independently and seamlessly. Output `LrgVoxelMeshData` is in voxel units relative to the region.
- Merging never changes the picture; faces with atlas tiles never merge. The renderer appends a white tile row to the atlas: untextured faces sample it.
- Smooth blocks never hide neighbouring faces (no gaps against blocky ground) but do darken their AO.
- The renderer consumes the world's dirty set (one consumer). With an external mesher (streamer) call `set_auto_mesh (FALSE)` and `set_chunk_mesh()`.
- Culling and sorting read the active 3D mode's matrices, so `draw_casters (renderer, caster_shader)` works inside shadow passes.
- Surface nets can make non-manifold edges (a cell face whose 4 edges all change sign); test closure as "every welded edge used an even number of times".
- Example: `examples/game-voxel-world.c` (`--view overview|house|rock --screenshot F --frames N`; run from `examples/` under `build-aux/xrun.sh`).

## Generation and streaming (generator.org, streaming.org)

```c
gen = lrg_voxel_noise_generator_new_from_file (registry, "data/world.rvgen", &error);   /* biomes, caves, ores, trees */
streamer = lrg_voxel_streamer_new (world, LRG_VOXEL_GENERATOR (gen));
lrg_voxel_streamer_set_region_store (streamer, store);   /* edits saved on unload, restored on return */
lrg_voxel_streamer_set_renderer (streamer, renderer);    /* meshing on workers */
lrg_voxel_streamer_set_load_radius (streamer, 12); lrg_voxel_streamer_set_height_range (streamer, -1, 3);
lrg_voxel_streamer_set_lod (streamer, 2, 6);
viewer = lrg_voxel_streamer_add_viewer (streamer, x, y, z);
/* each frame */ lrg_voxel_streamer_set_viewer (streamer, viewer, x, y, z); lrg_voxel_streamer_update (streamer);
```

- Generators are pure functions of (settings, seed, chunk coordinate): thread safe, order independent. Custom ones subclass `LrgVoxelGenerator` (`generate_chunk`), use `lrg_voxel_hash3()` for random decisions, never `g_random_*`.
- Mountains are bounded by their amplitude (smoothstep mask): size the height range to `base + amplitude + mountains`.
- A biome with a smooth surface block writes density (128 + 64 d) and meshes with surface nets.
- Trees and stamps belong to xz cells, so every chunk draws its share of a canopy that spans chunks.
- Changing terrain output must regenerate `tests/golden/voxel-generator.golden` (`LRG_UPDATE_GOLDEN=1`) and say so: old saves regenerate differently.
- Workers use a `GThreadPool` (no main loop needed); full-detail meshes wait for all 26 neighbours that will load; LOD meshes are downsampled and closed at their borders. `wait_idle()` for loading screens and tests; drop the streamer before the world.
- Profiler sections: `voxel-stream`, `voxel-draw`.

## Lighting (lighting.org)

```c
lighting = lrg_voxel_lighting_new (world);          /* follows chunk-loaded/unloaded and voxel-changed */
lrg_voxel_streamer_set_lighting (streamer, lighting);   /* light before mesh; or call lrg_voxel_lighting_update() yourself */
/* each frame, after the sky moved the sun */
lrg_voxel_lighting_sync_light_set (lighting, lights, x, y, z, 12, 1.6f);   /* nearest emitters -> point lights */
```

- Per cell `sky << 4 | block` (0..15). Sky light falls straight down at 15 through opacity-0 cells; everything spreads as `L - 1 - opacity`. Block `emission` seeds block light; `opacity` comes from the registry.
- Edits relight incrementally (removal queue, then additions) through the world's `voxel-changed` signal; touched chunks and neighbours are marked dirty once the lighting is idle, so meshes never see half-spread light. Result equals `relight_all()` from scratch (tested).
- `set_open_sky (FALSE)` for caves/interiors with no sky; `set_budget()` caps cells per update.
- The lighting struct keeps its 64 K-entry tables on the heap: GType refuses instance structs over 64 KiB.
- Shadows: run `LrgShadowRenderer` passes (`draw_casters`) *before* `lrg_light_set_apply()`, which uploads the cascade matrices; the other order shades everything.
- Example: `game-voxel-world --view night|sunset`, `--time H`, `--no-shadows`; T runs the clock, N flips day/night.

## Models, formats, voxelizing, rigs (models.org, formats.org, voxelize.org, rigging-animation.org)

```c
model = lrg_voxel_model_new_from_file ("knight.vox", &error);     /* .vox, .qb, .rvoxel by extension */
lrg_voxel_model_save_to_file (model, "knight.rvoxel", &error);    /* writes knight.rvoxel + knight.rvoxel.bin */
skeleton = lrg_voxel_rig_build_skeleton (model);                  /* bone i = part i, rest at the part's pivot */
rig = lrg_voxel_rig_new (model, skeleton);                        /* binds parts by (canonical) name */
mesh = lrg_voxel_rig_build_skinned_mesh (rig, 0, &error);         /* LrgSkinnedMesh: animator, IK, ragdoll pose it */
/* each frame */ lrg_animator_update (anim, dt); lrg_skinned_mesh_apply_skeleton (mesh, skeleton); lrg_skinned_mesh_draw (mesh, m);
vz = lrg_voxelizer_new (); lrg_voxelizer_add_gltf (vz, gltf, &error); model = lrg_voxelizer_voxelize (vz, &error);
```

- A model is parts (volume of palette indices + integer offset + pivot + parent + bone name + frames + optional per-voxel bone layer) sharing a palette; voxel size scales voxel units to metres (default 1/16).
- Model a character as one part per limb with pivots at the joints and it animates with no rigging step; one-piece models use `lrg_voxel_rig_auto_assign()` (nearest bone segment) or painted bone layers, optionally `set_smooth_joints (TRUE)`.
- `.vox`: Z-up becomes Y-up as (x, z, -y - 1); bones/parents/pivots ride in `_lrg_*` nTRN attributes; bone layers only survive in `.rvoxel`. `.qb` keeps parts and colours only.
- Readers are fuzzed; every bad length is `LRG_VOXEL_ERROR_CORRUPT`. `.rvoxel` sidecar names must be plain names beside the header.
- `lrg_bone_pose_set_rotation_euler (pose, a, b, c)` turns `a` about Y and `c` about X despite its parameter names: build quaternions by hand for clips (see `key()` in `examples/voxel-model-viewer.c`).
- Static props: `lrg_voxel_model_mesh()` then `lrg_voxel_mesh_data_add_to_static_batch()`; flipbooks: `LrgVoxelFrameAnimation`.
- Example: `examples/voxel-model-viewer.c` (`--view idle|walk|ik|ragdoll|flipbook|voxelize`, `FILE`, `--export`, `--self-test`).

## Physics, navigation, destruction, saves, components (physics.org, navigation.org, destruction.org, save-replay-net.org, components-levels.org)

```c
collider = lrg_voxel_collider_new (world);                       /* follows chunk signals */
lrg_voxel_collider_set_dynamics (collider, dynamics);            /* + static chunk bodies */
lrg_voxel_collider_update (collider, 16);                        /* each frame / before each step */
lrg_character_controller_set_world (cc, lrg_voxel_collider_get_mesh (collider));
lrg_voxel_world_move_aabb (world, feet, 0.3f, 1.8f, motion, 0.6f, &move);   /* block-game mover */
path = lrg_voxel_pathfinder_find_path (pf, from_cell, to_cell, &error);     /* grid A*, 3 gints per cell */
lrg_voxel_world_carve_sphere (world, x, y, z, r, &undo);
bodies = lrg_voxel_world_detach_islands (world, min, max, 20000, &error);    /* LrgVoxelBody each */
lrg_voxel_body_add_to_dynamics (body, dynamics, 1.0f, &error); /* sync(), get_transform(), settle_into_world() */
```

- Collision surfaces cover collidable blocks only (water/grass tufts usually not); unloaded neighbours read as empty, so the loaded edge is walled.
- The mover hops one-voxel bumps and climbs ledges up to `step_height`; unloaded chunks are air; deterministic.
- `LrgVoxelWorld` is `LrgSaveable` and `LrgSimStateful` (modified chunks only, sorted; golden `tests/golden/voxel-world-state.golden`). Rollback restores chunks edited after a snapshot from first-edit copies; `forget_history()` frees them. `set_save_id()` when two worlds share a save.
- Network edits as `LrgVoxelEditBatch` bytes with `record_revisions()` / `apply_checked()` (STALE on conflict).
- world3d: `LrgVoxelWorldComponent` (`asset-path` .rvworld, streams around the camera, chunks as render items via `lrg_voxel_renderer_foreach_mesh()`, static bodies in world3d physics; call `lrg_world3d_ensure_physics()` first in tests) and `LrgVoxelModelComponent` (static, flipbook, or `rig()` for an animator). Level kinds `voxel-world` and `voxel-model` (`asset:`).
- Debris GrlModels drawn with the light set's shader: reset `materials[0].shader` to the default before unloading, or raylib unloads the shared shader.
- Example: `game-voxel-world --scene island --view explosion` (watchtower blast at frame 30; E blasts, F5/F9 quick-save/rollback).
- Playable knight: `game-voxel-world --play` (island; mouse look, WASD, Space jump, LMB dig, RMB build, 1-9 block, V first/third person, H free camera); `--tour DIR` writes 8 deterministic PNGs (overview, house, rock, knight, dig, build, night, explosion); `--self-test` also checks the knight (walk, jump, build, dig) into `voxel-knight-report.yaml`. Pattern to copy: `hero_init`/`hero_move`/`hero_aim`/`hero_dig`/`hero_place` in `examples/game-voxel-world.c`; tint the skinned mesh from `lrg_voxel_world_get_light()` since it draws with its own shader.
- Benches: `lrg-bench -s voxel-mesh|voxel-generate|voxel-light|voxel-stream` (`docs/modules/voxel/performance.org`). Guide: `docs/guides/voxel-game.org`.

## Editor (docs/editor/voxel-tools.org)

- `LrgEditorVoxelBrush` (`src/editor/lrg-editor-voxel-brush.h`): tools, block, size, mirror planes (`2*origin - c`), strokes (`begin_stroke`/`dab`/`end_stroke` = one undo step, gaps between dabs filled), shapes `box`/`line`/`sphere`/`fill`/`extrude`, `pick`, hover cell. Undo replays recorded (cell, old, new) batches through a private command whose "applied" property toggles.
- Store (`lrg-editor-voxel-store.h`): one `LrgVoxelWorldComponent` per `.rvworld` per editor; node assets resolve absolute, beside the level, then `set_base_dir()` (the project); saves on the editor's `saved` signal; model stand-ins load the file themselves (missing file = magenta box, no warning).
- `lrg_voxel_renderer_foreach_mesh()` gives chunk-LOCAL meshes plus each chunk's column-major matrix (voxel size, chunk origin); a renderer that ignores the matrix stacks every chunk at the origin.
- Clients: `voxel.*` IPC (`lrg-editor-server-voxel.c`), `lrgeditorctl voxel ...`, MCP `voxel_*`, Emacs `libregnum-voxel-*`. Tests: `tests/test-editor-app-voxel.c`, `make test-editorctl`, `make test-editor-x11`, `make test-emacs`.

## Tests

`tests/test-voxel-{chunk,world,raycast,region,blocks,mesher,render,generator,streamer,lighting,model,formats,voxelize,rig,physics,nav,state}.c` (render: GPU cases need `build-aux/xrun.sh`). Run one suite: `make -C tests build/release/tests/test-voxel-world` then run it with `LD_LIBRARY_PATH=build/release/lib:...` (or `make test`). Sanitize just these: `make -C tests SANITIZE=1 run-sanitize TEST_SOURCES="test-voxel-chunk.c ..."` after `make SANITIZE=1 deps lib`.
