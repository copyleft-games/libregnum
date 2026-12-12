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

## Tests

`tests/test-voxel-{chunk,world,raycast,region,blocks}.c`. Run one suite: `make -C tests build/release/tests/test-voxel-world` then run it with `LD_LIBRARY_PATH=build/release/lib:...` (or `make test`). Sanitize just these: `make -C tests SANITIZE=1 run-sanitize TEST_SOURCES="test-voxel-chunk.c ..."` after `make SANITIZE=1 deps lib`.
