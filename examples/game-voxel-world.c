/* game-voxel-world.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A voxel world built with libregnum's voxel module: blocks from a YAML
 * registry, greedy meshes with ambient occlusion, a smooth rock outcrop
 * meshed with surface nets, glass and water in the transparent pass, all
 * lit by an LrgLightSet.
 *
 * Keys: arrows / right mouse drag orbit, wheel or +/- zoom, Space toggles
 * the automatic orbit, Esc quits.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>

#define DEFAULT_BLOCKS "data/voxel/blocks.yaml"
#define DEFAULT_RECIPE "data/voxel/world.rvgen"
#define DEMO_CHUNKS_X  (4)
#define DEMO_CHUNKS_Z  (4)

static const gchar *license_text =
	"game-voxel-world - libregnum voxel world example\n"
	"Copyright (C) 2026  Zach Podbielniak\n\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n";

/* ==========================================================================
 * The demo scene
 * ========================================================================== */

typedef struct
{
	guint16 stone, dirt, grass, sand, snow, log, leaves, planks, brick;
	guint16 glass, water, torch, lamp, gold, rock, moss, ore, roof;
} Ids;

/* lookup_ids:
 * The ids of the example's blocks, by name. */
static gboolean
lookup_ids (LrgVoxelBlockRegistry *reg,
            Ids                   *ids)
{
	ids->stone = lrg_voxel_block_registry_lookup (reg, "stone");
	ids->dirt = lrg_voxel_block_registry_lookup (reg, "dirt");
	ids->grass = lrg_voxel_block_registry_lookup (reg, "grass");
	ids->sand = lrg_voxel_block_registry_lookup (reg, "sand");
	ids->snow = lrg_voxel_block_registry_lookup (reg, "snow");
	ids->log = lrg_voxel_block_registry_lookup (reg, "log");
	ids->leaves = lrg_voxel_block_registry_lookup (reg, "leaves");
	ids->planks = lrg_voxel_block_registry_lookup (reg, "planks");
	ids->brick = lrg_voxel_block_registry_lookup (reg, "brick");
	ids->glass = lrg_voxel_block_registry_lookup (reg, "glass");
	ids->water = lrg_voxel_block_registry_lookup (reg, "water");
	ids->torch = lrg_voxel_block_registry_lookup (reg, "torch");
	ids->lamp = lrg_voxel_block_registry_lookup (reg, "lamp");
	ids->gold = lrg_voxel_block_registry_lookup (reg, "gold");
	ids->rock = lrg_voxel_block_registry_lookup (reg, "rock");
	ids->moss = lrg_voxel_block_registry_lookup (reg, "moss");
	ids->ore = lrg_voxel_block_registry_lookup (reg, "ore");
	ids->roof = lrg_voxel_block_registry_lookup (reg, "roof");
	return ids->stone != 0 && ids->grass != 0 && ids->rock != 0 && ids->roof != 0;
}

/* terrain_height:
 * Rolling hills from fBm noise. */
static gint
terrain_height (gint    x,
                gint    z,
                guint32 seed)
{
	gfloat n = lrg_noise_fbm2 ((gfloat) x * 0.018f, (gfloat) z * 0.018f, 5, 2.0f, 0.5f, 0.0f, seed);

	return 14 + (gint) lrintf (n * 9.0f);
}

/* build_tree:
 * A trunk and a leaf ball. */
static void
build_tree (LrgVoxelEditBatch *b,
            const Ids         *ids,
            gint               x,
            gint               y,
            gint               z,
            gint               h)
{
	lrg_voxel_edit_batch_fill_sphere (b, x + 0.5, y + h + 0.5, z + 0.5, 2.8, ids->leaves);
	lrg_voxel_edit_batch_fill_box (b, x, y, z, x, y + h, z, ids->log);
}

/* build_house:
 * Brick walls with glass windows, a planked floor and a stepped roof. */
static void
build_house (LrgVoxelEditBatch *b,
             const Ids         *ids,
             gint               x0,
             gint               y0,
             gint               z0)
{
	gint w = 9;
	gint d = 7;
	gint h = 5;
	gint i;

	lrg_voxel_edit_batch_fill_box (b, x0, y0 - 1, z0, x0 + w - 1, y0 - 1, z0 + d - 1, ids->planks);
	lrg_voxel_edit_batch_fill_box (b, x0, y0, z0, x0 + w - 1, y0 + h - 1, z0 + d - 1, ids->brick);
	lrg_voxel_edit_batch_fill_box (b, x0 + 1, y0, z0 + 1, x0 + w - 2, y0 + h - 1, z0 + d - 2, LRG_VOXEL_AIR);
	/* door and windows on the sunny +Z and +X sides */
	lrg_voxel_edit_batch_fill_box (b, x0 + 4, y0, z0 + d - 1, x0 + 4, y0 + 2, z0 + d - 1, LRG_VOXEL_AIR);
	lrg_voxel_edit_batch_fill_box (b, x0 + 1, y0 + 2, z0 + d - 1, x0 + 2, y0 + 3, z0 + d - 1, ids->glass);
	lrg_voxel_edit_batch_fill_box (b, x0 + 6, y0 + 2, z0 + d - 1, x0 + 7, y0 + 3, z0 + d - 1, ids->glass);
	lrg_voxel_edit_batch_fill_box (b, x0 + w - 1, y0 + 2, z0 + 2, x0 + w - 1, y0 + 3, z0 + 4, ids->glass);
	/* stepped roof */
	for (i = 0; i <= d / 2 + 1; i++)
		lrg_voxel_edit_batch_fill_box (b, x0 - 1, y0 + h + i, z0 - 1 + i, x0 + w, y0 + h + i,
		                               z0 + d - i, ids->roof);
	/* lamp inside, torch by the door */
	lrg_voxel_edit_batch_set (b, x0 + 4, y0 + h - 1, z0 + 3, ids->lamp);
	lrg_voxel_edit_batch_set (b, x0 + 3, y0 + 2, z0 + d, ids->torch);
}

/* tower placement (the explosion view blows its base out) */
#define TOWER_X (94)
#define TOWER_Z (34)

/* tower_base:
 * The height the watchtower stands on. */
static gint
tower_base (guint32 seed)
{
	return MAX (terrain_height (TOWER_X, TOWER_Z, seed), 13) + 1;
}

/* build_tower:
 * A 4 x 4 stone watchtower 14 high on a levelled pad, a plank platform
 * with brick battlements and a torch on top. */
static void
build_tower (LrgVoxelEditBatch *b,
             const Ids         *ids,
             guint32            seed)
{
	gint y0 = tower_base (seed);
	gint x0 = TOWER_X - 2;
	gint z0 = TOWER_Z - 2;
	gint top = y0 + 14;

	lrg_voxel_edit_batch_fill_box (b, x0 - 3, 0, z0 - 3, x0 + 6, y0 - 2, z0 + 6, ids->stone);
	lrg_voxel_edit_batch_fill_box (b, x0 - 3, y0 - 1, z0 - 3, x0 + 6, y0 - 1, z0 + 6, ids->grass);
	lrg_voxel_edit_batch_fill_box (b, x0 - 3, y0, z0 - 3, x0 + 6, y0 + 24, z0 + 6, LRG_VOXEL_AIR);
	lrg_voxel_edit_batch_fill_box (b, x0, y0, z0, x0 + 3, top - 1, z0 + 3, ids->stone);
	lrg_voxel_edit_batch_fill_box (b, x0 - 2, top, z0 - 2, x0 + 5, top, z0 + 5, ids->planks);
	lrg_voxel_edit_batch_fill_box (b, x0 - 2, top + 1, z0 - 2, x0 + 5, top + 1, z0 + 5, ids->brick);
	lrg_voxel_edit_batch_fill_box (b, x0 - 1, top + 1, z0 - 1, x0 + 4, top + 1, z0 + 4, LRG_VOXEL_AIR);
	lrg_voxel_edit_batch_set (b, x0 + 1, top + 1, z0 + 1, ids->torch);
	/* a gold band to see it tumble */
	lrg_voxel_edit_batch_fill_box (b, x0, top - 4, z0, x0 + 3, top - 4, z0 + 3, ids->gold);
}

/* build_world:
 * Terrain, a lake, trees, a house, a smooth rock outcrop, gold and a
 * watchtower. */
static void
build_world (LrgVoxelWorld *world,
             const Ids     *ids,
             guint32        seed)
{
	g_autoptr(LrgVoxelEditBatch) b = lrg_voxel_edit_batch_new ();
	g_autoptr(LrgVoxelEditBatch) undo = NULL;
	gint size_x = DEMO_CHUNKS_X * LRG_VOXEL_CHUNK_SIZE;
	gint size_z = DEMO_CHUNKS_Z * LRG_VOXEL_CHUNK_SIZE;
	gint water_level = 11;
	gint x;
	gint z;

	/* terrain columns written straight into chunks: much faster than a batch */
	lrg_voxel_world_begin_batch (world);
	for (z = 0; z < size_z; z++)
		for (x = 0; x < size_x; x++)
		{
			gint h = terrain_height (x, z, seed);
			gint y;

			for (y = 0; y <= h; y++)
			{
				guint16 id;

				if (y == h)
					id = (h <= water_level + 1) ? ids->sand : (h > 21) ? ids->snow : ids->grass;
				else if (y >= h - 3)
					id = (h <= water_level + 1) ? ids->sand : ids->dirt;
				else
					id = ((x * 7 + y * 13 + z * 5) % 97 == 0) ? ids->ore : ids->stone;
				lrg_voxel_world_set_voxel (world, x, y, z, id);
			}
			for (y = h + 1; y <= water_level; y++)
				lrg_voxel_world_set_voxel (world, x, y, z, ids->water);
		}
	lrg_voxel_world_end_batch (world);

	/* trees on grass, away from the house */
	for (z = 6; z < size_z - 6; z += 11)
		for (x = 6; x < size_x - 6; x += 13)
		{
			gint jx = x + (gint) ((x * 31 + z * 17 + (gint) seed) % 5) - 2;
			gint jz = z + (gint) ((x * 13 + z * 29 + (gint) seed) % 5) - 2;
			gint h = terrain_height (jx, jz, seed);

			if (h <= water_level + 1 || h > 21)
				continue;
			if (jx > 48 && jx < 76 && jz > 44 && jz < 70)
				continue;
			if (abs (jx - 28) < 15 && abs (jz - 92) < 18)
				continue;
			if (abs (jx - TOWER_X) < 14 && abs (jz - TOWER_Z) < 14)
				continue;
			build_tree (b, ids, jx, h + 1, jz, 4 + (jx + jz) % 3);
		}

	/* a house on a levelled pad */
	{
		gint pad = terrain_height (60, 56, seed) + 1;

		lrg_voxel_edit_batch_fill_box (b, 52, 0, 48, 70, pad - 2, 62, ids->stone);
		lrg_voxel_edit_batch_fill_box (b, 52, pad - 1, 48, 70, pad - 1, 62, ids->grass);
		lrg_voxel_edit_batch_fill_box (b, 52, pad, 48, 70, pad + 14, 62, LRG_VOXEL_AIR);
		build_house (b, ids, 56, pad, 52);
		/* gold blocks on a plinth */
		lrg_voxel_edit_batch_fill_box (b, 66, pad, 50, 67, pad, 51, ids->gold);
	}
	build_tower (b, ids, seed);
	undo = lrg_voxel_edit_batch_apply (b, world);

	/* a smooth rock outcrop with graded density, mossy on top */
	{
		gdouble cx = 28.0;
		gdouble cz = 92.0;
		gdouble cy = (gdouble) terrain_height (28, 92, seed) + 2.0;
		gint    r = 12;
		gint    y;

		lrg_voxel_world_begin_batch (world);
		for (z = (gint) cz - r; z <= (gint) cz + r; z++)
			for (y = (gint) cy - r; y <= (gint) cy + r; y++)
				for (x = (gint) cx - r; x <= (gint) cx + r; x++)
				{
					gdouble dx = (x + 0.5 - cx) / 1.0;
					gdouble dy = (y + 0.5 - cy) / 0.7;
					gdouble dz = (z + 0.5 - cz) / 1.3;
					gdouble wobble = 1.6 * lrg_noise_simplex3 ((gfloat) x * 0.15f, (gfloat) y * 0.15f,
					                                            (gfloat) z * 0.15f, seed + 7);
					gdouble dist = 8.5 + wobble - sqrt (dx * dx + dy * dy + dz * dz);
					gint    dens = CLAMP ((gint) lrint (128.0 + 64.0 * dist), 0, 255);

					if (dens >= LRG_VOXEL_DENSITY_ISO)
						lrg_voxel_world_set_voxel (world, x, y, z, (dy > 3.5) ? ids->moss : ids->rock);
					else if (lrg_voxel_world_get_voxel (world, x, y, z) != LRG_VOXEL_AIR)
						continue;
					if (dens > 0)
						lrg_voxel_world_set_density (world, x, y, z, (guint8) dens);
				}
		lrg_voxel_world_end_batch (world);
	}
}

/* ==========================================================================
 * Camera
 * ========================================================================== */

typedef struct
{
	gfloat   target[3];
	gfloat   yaw;
	gfloat   pitch;
	gfloat   distance;
	gboolean spin;
} Orbit;

static void
orbit_update (Orbit  *o,
              gfloat  delta)
{
	if (IsKeyPressed (KEY_SPACE))
		o->spin = !o->spin;
	if (o->spin)
		o->yaw += 0.15f * delta;
	if (IsKeyDown (KEY_LEFT))
		o->yaw -= 1.2f * delta;
	if (IsKeyDown (KEY_RIGHT))
		o->yaw += 1.2f * delta;
	if (IsKeyDown (KEY_UP))
		o->pitch += 0.8f * delta;
	if (IsKeyDown (KEY_DOWN))
		o->pitch -= 0.8f * delta;
	if (IsMouseButtonDown (MOUSE_BUTTON_RIGHT))
	{
		Vector2 md = GetMouseDelta ();

		o->yaw += md.x * 0.005f;
		o->pitch += md.y * 0.005f;
	}
	o->distance *= 1.0f - 0.1f * GetMouseWheelMove ();
	if (IsKeyDown (KEY_EQUAL) || IsKeyDown (KEY_KP_ADD))
		o->distance *= 1.0f - delta;
	if (IsKeyDown (KEY_MINUS) || IsKeyDown (KEY_KP_SUBTRACT))
		o->distance *= 1.0f + delta;
	o->pitch = CLAMP (o->pitch, 0.05f, 1.45f);
	o->distance = CLAMP (o->distance, 8.0f, 400.0f);
}

static void
orbit_apply (const Orbit *o,
             LrgCamera3D *camera,
             gfloat      *eye)
{
	eye[0] = o->target[0] + o->distance * cosf (o->pitch) * sinf (o->yaw);
	eye[1] = o->target[1] + o->distance * sinf (o->pitch);
	eye[2] = o->target[2] + o->distance * cosf (o->pitch) * cosf (o->yaw);
	lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
	lrg_camera3d_set_target_xyz (camera, o->target[0], o->target[1], o->target[2]);
}

/* find_biome:
 * The nearest column (searching outward) whose biome has this name. */
static gboolean
find_biome (LrgVoxelNoiseGenerator *gen,
            const gchar            *name,
            gint                   *out_x,
            gint                   *out_z)
{
	gint r;

	for (r = 0; r <= 4000; r += 24)
	{
		gint k;

		for (k = 0; k < 16; k++)
		{
			gdouble a = (gdouble) k / 16.0 * 2.0 * G_PI;
			gint    x = (gint) lrint (cos (a) * r);
			gint    z = (gint) lrint (sin (a) * r);
			guint   b = lrg_voxel_noise_generator_biome_at (gen, x, z);
			gfloat  h = lrg_voxel_noise_generator_height_at (gen, (gfloat) x, (gfloat) z);

			if (g_strcmp0 (lrg_voxel_noise_generator_get_biome_name (gen, b), name) == 0 && h > 31.0f)
			{
				gint dx;
				gint dz;
				gboolean wide = TRUE;

				/* the biome must also cover the ring around the column */
				for (dz = -24; dz <= 24 && wide; dz += 24)
					for (dx = -24; dx <= 24 && wide; dx += 24)
						if (g_strcmp0 (lrg_voxel_noise_generator_get_biome_name (
						                   gen, lrg_voxel_noise_generator_biome_at (gen, x + dx, z + dz)),
						               name) != 0)
							wide = FALSE;
				if (!wide)
					continue;
				*out_x = x;
				*out_z = z;
				return TRUE;
			}
		}
	}
	return FALSE;
}

/* view_preset:
 * Named camera placements for screenshots; @gen is the stream scene's
 * generator (NULL for the island). */
static gboolean
view_preset (const gchar            *name,
             LrgVoxelNoiseGenerator *gen,
             Orbit                  *o)
{
	o->spin = FALSE;
	if (gen != NULL)
	{
		gint x = 0;
		gint z = 0;

		if (name != NULL && g_strcmp0 (name, "highlands") == 0 && !find_biome (gen, "highlands", &x, &z))
			return FALSE;
		if (name != NULL && g_strcmp0 (name, "desert") == 0 && !find_biome (gen, "desert", &x, &z))
			return FALSE;
		if (name != NULL && g_strcmp0 (name, "ground") == 0 && !find_biome (gen, "forest", &x, &z))
			return FALSE;
		o->target[0] = (gfloat) x;
		o->target[1] = MAX (lrg_voxel_noise_generator_height_at (gen, (gfloat) x, (gfloat) z), 30.0f);
		o->target[2] = (gfloat) z;
		if (name == NULL || g_strcmp0 (name, "overview") == 0)
		{
			o->yaw = 0.6f;
			o->pitch = 0.5f;
			o->distance = 230.0f;
		}
		else if (g_strcmp0 (name, "ground") == 0)
		{
			o->yaw = 2.2f;
			o->pitch = 0.32f;
			o->distance = 75.0f;
		}
		else if (g_strcmp0 (name, "lod") == 0)
		{
			o->yaw = 0.3f;
			o->pitch = 1.1f;
			o->distance = 640.0f;
		}
		else if (g_strcmp0 (name, "highlands") == 0 || g_strcmp0 (name, "desert") == 0)
		{
			o->yaw = 1.0f;
			o->pitch = 0.45f;
			o->distance = 120.0f;
		}
		else
			return FALSE;
		return TRUE;
	}

	o->target[0] = 64.0f;
	o->target[1] = 14.0f;
	o->target[2] = 64.0f;
	if (name == NULL || g_strcmp0 (name, "overview") == 0)
	{
		o->yaw = 0.75f;
		o->pitch = 0.62f;
		o->distance = 150.0f;
	}
	else if (g_strcmp0 (name, "house") == 0)
	{
		o->target[0] = 61.0f;
		o->target[1] = 22.0f;
		o->target[2] = 55.0f;
		o->yaw = 0.45f;
		o->pitch = 0.32f;
		o->distance = 30.0f;
	}
	else if (g_strcmp0 (name, "explosion") == 0)
	{
		o->target[0] = (gfloat) TOWER_X;
		o->target[1] = 24.0f;
		o->target[2] = (gfloat) TOWER_Z;
		o->yaw = 0.35f;
		o->pitch = 0.22f;
		o->distance = 62.0f;
	}
	else if (g_strcmp0 (name, "rock") == 0)
	{
		o->target[0] = 28.0f;
		o->target[1] = 18.0f;
		o->target[2] = 92.0f;
		o->yaw = 0.9f;
		o->pitch = 0.35f;
		o->distance = 38.0f;
	}
	else
		return FALSE;
	return TRUE;
}

/* ==========================================================================
 * Headless self-test
 * ========================================================================== */

/* default_data_path:
 * A data file next to the working directory, or next to the binary
 * (examples/build/<type>/examples/ -> examples/). */
static gchar *
default_data_path (const gchar *argv0,
                   const gchar *relative)
{
	g_autofree gchar *dir = NULL;

	if (g_file_test (relative, G_FILE_TEST_IS_REGULAR))
		return g_strdup (relative);
	dir = g_path_get_dirname (argv0);
	return g_build_filename (dir, "..", "..", "..", relative, NULL);
}

/* self_test:
 * Builds the world, meshes every chunk, picks a block, saves and reloads
 * the edited chunks, and writes a YAML report into @out_dir. */
static gint
self_test (LrgVoxelWorld *world,
           const Ids     *ids,
           const gchar   *recipe,
           const gchar   *out_dir)
{
	g_autoptr(LrgVoxelMesher)      mesher = lrg_voxel_mesher_new (lrg_voxel_world_get_registry (world));
	g_autoptr(GArray)              coords = lrg_voxel_world_get_chunk_coords (world);
	g_autoptr(LrgVoxelRegionStore) store = NULL;
	g_autoptr(GError)              error = NULL;
	g_autofree gchar              *regions = g_build_filename (out_dir, "regions", NULL);
	g_autofree gchar              *report = g_build_filename (out_dir, "voxel-world-report.yaml", NULL);
	g_autofree gchar              *text = NULL;
	guint64 triangles = 0;
	guint64 transparent = 0;
	guint64 checksum;
	LrgVoxelRayHit hit;
	guint   i;
	guint   reloaded = 0;
	guint   streamed = 0;

	/* every chunk meshes headless */
	for (i = 0; i + 2 < coords->len; i += 3)
	{
		g_autoptr(LrgVoxelMeshData) op = lrg_voxel_mesh_data_new ();
		g_autoptr(LrgVoxelMeshData) tr = lrg_voxel_mesh_data_new ();

		lrg_voxel_mesher_mesh_chunk (mesher, world, g_array_index (coords, gint, i),
		                             g_array_index (coords, gint, i + 1),
		                             g_array_index (coords, gint, i + 2), op, tr);
		triangles += lrg_voxel_mesh_data_get_index_count (op) / 3;
		transparent += lrg_voxel_mesh_data_get_index_count (tr) / 3;
	}
	if (triangles == 0 || transparent == 0)
	{
		g_printerr ("game-voxel-world: meshing produced nothing\n");
		return 1;
	}

	/* a ray straight down onto the house roof */
	if (!lrg_voxel_world_raycast (world, LRG_VOXEL_RAY_VISIBLE, 60.5, 200.0, 55.5, 0.0, -1.0, 0.0,
	                              400.0, &hit) || hit.id != ids->roof)
	{
		g_printerr ("game-voxel-world: the ray did not hit the roof\n");
		return 1;
	}

	/* every chunk saved and loaded back unchanged */
	checksum = lrg_voxel_world_checksum (world);
	store = lrg_voxel_region_store_new (regions);
	if (!lrg_voxel_region_store_save_world (store, world, &error))
	{
		g_printerr ("game-voxel-world: %s\n", error->message);
		return 1;
	}
	{
		g_autoptr(LrgVoxelRegionStore) reader = lrg_voxel_region_store_new (regions);
		g_autoptr(LrgVoxelWorld)       copy = lrg_voxel_world_new ();

		for (i = 0; i + 2 < coords->len; i += 3)
		{
			LrgVoxelChunk *chunk = NULL;
			gint c[3];

			c[0] = g_array_index (coords, gint, i);
			c[1] = g_array_index (coords, gint, i + 1);
			c[2] = g_array_index (coords, gint, i + 2);
			if (!lrg_voxel_region_store_load_chunk (reader, c[0], c[1], c[2], &chunk, &error))
			{
				g_printerr ("game-voxel-world: %s\n", error->message);
				return 1;
			}
			if (chunk != NULL)
			{
				lrg_voxel_world_insert_chunk (copy, c[0], c[1], c[2], chunk);
				g_object_unref (chunk);
				reloaded++;
			}
		}
		if (lrg_voxel_world_checksum (copy) != checksum)
		{
			g_printerr ("game-voxel-world: the reloaded world differs\n");
			return 1;
		}
	}

	/* the stream scene: a small radius around the origin, headless */
	{
		g_autoptr(LrgVoxelWorld)          sworld = lrg_voxel_world_new ();
		g_autoptr(LrgVoxelNoiseGenerator) gen = NULL;
		g_autoptr(LrgVoxelStreamer)       streamer = NULL;
		LrgVoxelStreamerStats             st;

		lrg_voxel_world_set_registry (sworld, lrg_voxel_world_get_registry (world));
		gen = lrg_voxel_noise_generator_new_from_file (lrg_voxel_world_get_registry (world), recipe, &error);
		if (gen == NULL)
		{
			g_printerr ("game-voxel-world: %s\n", error->message);
			return 1;
		}
		streamer = lrg_voxel_streamer_new (sworld, LRG_VOXEL_GENERATOR (gen));
		lrg_voxel_streamer_set_load_radius (streamer, 2);
		lrg_voxel_streamer_set_height_range (streamer, 0, 2);
		lrg_voxel_streamer_add_viewer (streamer, 0.0, 40.0, 0.0);
		if (!lrg_voxel_streamer_wait_idle (streamer, 120000))
		{
			g_printerr ("game-voxel-world: streaming did not finish\n");
			return 1;
		}
		lrg_voxel_streamer_get_stats (streamer, &st);
		streamed = st.loaded;
	}

	text = g_strdup_printf ("chunks: %u\n"
	                        "streamed-chunks: %u\n"
	                        "reloaded-chunks: %u\n"
	                        "opaque-triangles: %" G_GUINT64_FORMAT "\n"
	                        "transparent-triangles: %" G_GUINT64_FORMAT "\n"
	                        "roof-hit: [%d, %d, %d]\n"
	                        "checksum: \"%016" G_GINT64_MODIFIER "x\"\n",
	                        coords->len / 3, streamed, reloaded, triangles, transparent,
	                        hit.x, hit.y, hit.z, checksum);
	if (!g_file_set_contents (report, text, -1, &error))
	{
		g_printerr ("game-voxel-world: %s\n", error->message);
		return 1;
	}
	g_print ("game-voxel-world: self-test ok (%u chunks, %" G_GUINT64_FORMAT " triangles)\n",
	         coords->len / 3, triangles + transparent);
	return 0;
}

/* ==========================================================================
 * Sky, sun and shadows
 * ========================================================================== */

/* make_lamp_post:
 * A three-log post with a torch on top, stamped through the stream world. */
static LrgVoxelVolume *
make_lamp_post (const Ids *ids)
{
	LrgVoxelVolume *post = lrg_voxel_volume_new (1, 4, 1);

	lrg_voxel_volume_fill_box (post, 0, 0, 0, 0, 2, 0, ids->log);
	lrg_voxel_volume_set (post, 0, 3, 0, ids->torch);
	return post;
}

/* scale_color:
 * @c times @f, clamped. */
static void
scale_color (const GrlColor *c,
             gfloat          f,
             GrlColor       *out)
{
	out->r = (guint8) CLAMP ((gint) lrintf ((gfloat) c->r * f), 0, 255);
	out->g = (guint8) CLAMP ((gint) lrintf ((gfloat) c->g * f), 0, 255);
	out->b = (guint8) CLAMP ((gint) lrintf ((gfloat) c->b * f), 0, 255);
	out->a = 255;
}

/* apply_sky:
 * Moves the sky to @hours and lights the world to match: the sun as the
 * light set's directional light (off below the horizon) and an ambient
 * that fades from the sky's colours by day to deep blue by night.
 * Returns the horizon colour for the background. */
static gfloat
apply_sky (LrgSkyDome  *sky,
           LrgLightSet *lights,
           gfloat       hours,
           GrlColor    *out_horizon)
{
	GrlVector3 sun;
	GrlColor   sun_color;
	GrlColor   zenith;
	GrlColor   amb;
	GrlColor   lit;
	gfloat     day;

	lrg_sky_dome_set_time_of_day (sky, hours);
	lrg_sky_dome_get_sun_direction (sky, &sun);
	lrg_sky_dome_get_sun_color (sky, &sun_color);
	lrg_sky_dome_get_zenith_color (sky, &zenith);
	lrg_sky_dome_get_horizon_color (sky, out_horizon);

	/* 0 at night, 1 once the sun is a little above the horizon */
	day = CLAMP (sun.y * 4.0f + 0.2f, 0.0f, 1.0f);
	amb.r = (guint8) lrintf (18.0f + day * (0.30f * zenith.r + 0.22f * out_horizon->r));
	amb.g = (guint8) lrintf (22.0f + day * (0.30f * zenith.g + 0.22f * out_horizon->g));
	amb.b = (guint8) lrintf (40.0f + day * (0.30f * zenith.b + 0.22f * out_horizon->b));
	amb.a = 255;
	lrg_light_set_set_ambient (lights, &amb);
	if (day > 0.01f)
	{
		GrlVector3 dir;

		dir.x = -sun.x;
		dir.y = -sun.y;
		dir.z = -sun.z;
		scale_color (&sun_color, day, &lit);
		lrg_light_set_set_directional (lights, &dir, &lit);
	}
	else
		lrg_light_set_set_directional (lights, NULL, NULL);
	return day;
}

/* draw_shadows:
 * The sun's shadow cascades: the voxel renderer's opaque geometry drawn
 * into each pass with the caster shader. */
static void
draw_shadows (LrgShadowRenderer *shadows,
              LrgLightSet       *lights,
              LrgVoxelRenderer  *renderer,
              const gfloat      *eye,
              const gfloat      *target,
              gfloat             fovy,
              gfloat             aspect)
{
	gfloat     fwd[3];
	gfloat     up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat     len;
	GrlShader *caster;
	guint      n;
	guint      p;

	fwd[0] = target[0] - eye[0];
	fwd[1] = target[1] - eye[1];
	fwd[2] = target[2] - eye[2];
	len = sqrtf (fwd[0] * fwd[0] + fwd[1] * fwd[1] + fwd[2] * fwd[2]);
	if (len < 1e-4f)
		return;
	fwd[0] /= len;
	fwd[1] /= len;
	fwd[2] /= len;
	n = lrg_shadow_renderer_update (shadows, lights, eye, fwd, up, fovy, aspect, 0.1f);
	caster = lrg_shadow_renderer_get_caster_shader (shadows);
	if (n == 0 || caster == NULL)
		return;
	for (p = 0; p < n; p++)
	{
		if (!lrg_shadow_renderer_begin_pass (shadows, p))
			continue;
		lrg_voxel_renderer_draw_casters (renderer, caster);
		rlDrawRenderBatchActive ();
		lrg_shadow_renderer_end_pass (shadows);
	}
}

/* ==========================================================================
 * Destruction: blasts, falling islands, quick save
 * ========================================================================== */

typedef struct
{
	LrgVoxelBody *body;
	GPtrArray    *models;      /* GrlModel parts drawn at the body's pose */
	gfloat        rest;        /* seconds asleep */
} Debris;

typedef struct
{
	LrgVoxelWorld    *world;
	LrgVoxelCollider *collider;
	LrgDynamicsWorld *dynamics;
	LrgVoxelMesher   *mesher;
	LrgLightSet      *lights;
	GArray           *debris;  /* Debris */
	gfloat            clock;
} Destruction;

/* debris_release:
 * Drops a piece: its models (handing the light set's shader back first,
 * raylib would unload it with the material) and its body. */
static void
debris_release (Debris *d)
{
	guint i;

	for (i = 0; d->models != NULL && i < d->models->len; i++)
	{
		Model *m = grl_model_get_handle (g_ptr_array_index (d->models, i));

		if (m != NULL && m->materialCount > 0)
			m->materials[0].shader = (Shader) { rlGetShaderIdDefault (), rlGetShaderLocsDefault () };
	}
	g_clear_pointer (&d->models, g_ptr_array_unref);
	g_clear_object (&d->body);
}

static void
destruction_init (Destruction   *ds,
                  LrgVoxelWorld *world,
                  LrgLightSet   *lights)
{
	gfloat g[3] = { 0.0f, -20.0f, 0.0f };

	memset (ds, 0, sizeof *ds);
	ds->world = world;
	ds->lights = lights;
	ds->dynamics = lrg_dynamics_world_new ();
	lrg_dynamics_world_set_gravity (ds->dynamics, g, NULL);
	ds->collider = lrg_voxel_collider_new (world);
	lrg_voxel_collider_set_dynamics (ds->collider, ds->dynamics);
	lrg_voxel_collider_update (ds->collider, 0);
	ds->mesher = lrg_voxel_mesher_new (lrg_voxel_world_get_registry (world));
	ds->debris = g_array_new (FALSE, TRUE, sizeof (Debris));
}

static void
destruction_clear (Destruction *ds)
{
	guint i;

	for (i = 0; ds->debris != NULL && i < ds->debris->len; i++)
		debris_release (&g_array_index (ds->debris, Debris, i));
	g_clear_pointer (&ds->debris, g_array_unref);
	if (ds->collider != NULL)
		lrg_voxel_collider_set_dynamics (ds->collider, NULL);
	g_clear_object (&ds->collider);
	g_clear_object (&ds->dynamics);
	g_clear_object (&ds->mesher);
}

/* destruction_explode:
 * Carves a sphere, then every piece it cut loose becomes a falling body
 * thrown away from the blast. */
static guint
destruction_explode (Destruction *ds,
                     gdouble      x,
                     gdouble      y,
                     gdouble      z,
                     gdouble      radius)
{
	g_autoptr(GPtrArray) bodies = NULL;
	gint  mn[3];
	gint  mx[3];
	guint i;

	lrg_voxel_world_carve_sphere (ds->world, x, y, z, radius, NULL);
	/* search well around the hole: whole towers come off */
	mn[0] = (gint) floor (x) - 24;
	mn[1] = MAX ((gint) floor (y) - 8, 1);
	mn[2] = (gint) floor (z) - 24;
	mx[0] = mn[0] + 48;
	mx[1] = (gint) floor (y) + 40;
	mx[2] = mn[2] + 48;
	bodies = lrg_voxel_world_detach_islands (ds->world, mn, mx, 20000, NULL);
	lrg_voxel_collider_update (ds->collider, 0);
	for (i = 0; bodies != NULL && i < bodies->len; i++)
	{
		g_autoptr(LrgVoxelMeshData) mesh = lrg_voxel_mesh_data_new ();
		g_autoptr(GPtrArray)        parts = NULL;
		Debris d;
		gfloat p[3];
		gfloat v[3];
		guint  k;

		memset (&d, 0, sizeof d);
		d.body = g_object_ref (g_ptr_array_index (bodies, i));
		if (!lrg_voxel_body_add_to_dynamics (d.body, ds->dynamics, 1.0f, NULL))
		{
			g_clear_object (&d.body);
			continue;
		}
		/* a shove away from the blast and a spin that tips it over away
		 * from it: omega = up x (away from the blast) */
		lrg_voxel_body_get_pose (d.body, p, NULL);
		{
			gfloat ax = p[0] - (gfloat) x;
			gfloat az = p[2] - (gfloat) z;
			gfloat len = sqrtf (ax * ax + az * az);
			gfloat w[3];

			if (len < 1e-3f)
			{
				ax = 1.0f;
				az = 0.0f;
				len = 1.0f;
			}
			ax /= len;
			az /= len;
			v[0] = ax * 5.0f;
			v[1] = 1.5f;
			v[2] = az * 5.0f;
			w[0] = az * 1.4f;
			w[1] = 0.0f;
			w[2] = -ax * 1.4f;
			lrg_dynamics_world_set_linear_velocity (ds->dynamics, lrg_voxel_body_get_body_id (d.body), v, NULL);
			lrg_dynamics_world_set_angular_velocity (ds->dynamics, lrg_voxel_body_get_body_id (d.body), w, NULL);
		}
		/* its mesh, lit by the same shader as the world */
		lrg_voxel_body_mesh (d.body, ds->mesher, mesh, mesh);
		parts = lrg_voxel_mesh_data_split (mesh, 65535);
		d.models = g_ptr_array_new_with_free_func (g_object_unref);
		for (k = 0; parts != NULL && k < parts->len; k++)
		{
			g_autoptr(GrlMesh) gm = lrg_voxel_mesh_data_create_grl_mesh (g_ptr_array_index (parts, k));
			GrlModel          *model;
			Model             *mh;

			if (gm == NULL)
				continue;
			model = grl_model_new_from_mesh (gm);
			mh = grl_model_get_handle (model);
			if (lrg_light_set_get_shader (ds->lights) != NULL && mh->materialCount > 0)
				mh->materials[0].shader = *(Shader *) grl_shader_get_handle (lrg_light_set_get_shader (ds->lights));
			g_ptr_array_add (d.models, model);
		}
		g_array_append_val (ds->debris, d);
	}
	return (bodies != NULL) ? bodies->len : 0;
}

/* destruction_step:
 * Fixed steps, then pieces asleep for a second become world voxels again. */
static void
destruction_step (Destruction *ds,
                  gfloat       delta)
{
	guint i;

	if (ds->dynamics == NULL)
		return;
	lrg_voxel_collider_update (ds->collider, 8);
	ds->clock += delta;
	while (ds->clock >= 1.0f / 60.0f)
	{
		lrg_dynamics_world_step (ds->dynamics, 1.0f / 60.0f, NULL, NULL);
		ds->clock -= 1.0f / 60.0f;
	}
	for (i = 0; i < ds->debris->len; )
	{
		Debris *d = &g_array_index (ds->debris, Debris, i);

		d->rest = lrg_voxel_body_sync (d->body) ? d->rest + delta : 0.0f;
		if (d->rest > 1.0f)
		{
			lrg_voxel_body_remove_from_dynamics (d->body);
			lrg_voxel_body_settle_into_world (d->body, ds->world);
			debris_release (d);
			g_array_remove_index (ds->debris, i);
			continue;
		}
		i++;
	}
}

/* destruction_draw:
 * Every flying piece at its pose (inside 3D mode). */
static void
destruction_draw (Destruction *ds)
{
	guint i;

	for (i = 0; ds->debris != NULL && i < ds->debris->len; i++)
	{
		Debris *d = &g_array_index (ds->debris, Debris, i);
		gfloat  m[16];
		guint   k;

		lrg_voxel_body_get_transform (d->body, m);
		rlDrawRenderBatchActive ();
		rlPushMatrix ();
		rlMultMatrixf (m);
		for (k = 0; k < d->models->len; k++)
		{
			g_autoptr(GrlVector3) at = grl_vector3_new (0.0f, 0.0f, 0.0f);
			g_autoptr(GrlColor)   white = grl_color_new (255, 255, 255, 255);

			grl_model_draw (g_ptr_array_index (d->models, k), at, 1.0f, white);
		}
		rlDrawRenderBatchActive ();
		rlPopMatrix ();
	}
}

/* ==========================================================================
 * main
 * ========================================================================== */

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext)         ctx = NULL;
	g_autoptr(GError)                 error = NULL;
	g_autoptr(GrlWindow)              window = NULL;
	g_autoptr(LrgVoxelWorld)          world = NULL;
	g_autoptr(LrgVoxelRenderer)       renderer = NULL;
	g_autoptr(LrgVoxelNoiseGenerator) generator = NULL;
	g_autoptr(LrgVoxelStreamer)       streamer = NULL;
	g_autoptr(LrgLightSet)            lights = NULL;
	g_autoptr(LrgCamera3D)            camera = NULL;
	g_autoptr(LrgVoxelLighting)       lighting = NULL;
	g_autoptr(LrgSkyDome)             sky = NULL;
	g_autoptr(LrgShadowRenderer)      shadows = NULL;
	g_autoptr(LrgStateBuffer)         quick_save = NULL;
	Destruction                       ds;
	gint                              blast_frame = -1;
	gfloat                            eye_prev[3] = { 0.0f, 0.0f, 0.0f };
	const gchar                      *place;
	g_autofree gchar                 *opt_screenshot = NULL;
	g_autofree gchar                 *opt_blocks = NULL;
	g_autofree gchar                 *opt_recipe = NULL;
	g_autofree gchar                 *opt_view = NULL;
	g_autofree gchar                 *opt_scene = NULL;
	g_autofree gchar                 *opt_out = NULL;
	gint                              opt_frames = 60;
	gint                              opt_width = 1920;
	gint                              opt_height = 1080;
	gint                              opt_seed = -1;
	gint                              opt_radius = 14;
	gboolean                          opt_license = FALSE;
	gboolean                          opt_unlit = FALSE;
	gboolean                          opt_self_test = FALSE;
	gboolean                          opt_no_shadows = FALSE;
	gboolean                          cycle = FALSE;
	gdouble                           opt_time = -1.0;
	gfloat                            hours;
	gboolean                          stream;
	guint                             viewer = 0;
	Orbit                             orbit;
	Ids                               ids;
	gint                              frame = 0;

	GOptionEntry entries[] = {
		{ "scene", 0, 0, G_OPTION_ARG_STRING, &opt_scene,
		  "stream (an endless generated world, default) or island (a hand-built 4 x 4 chunk island)", "NAME" },
		{ "seed", 0, 0, G_OPTION_ARG_INT, &opt_seed, "World seed (default: the recipe's, 7 for the island)", "N" },
		{ "view", 'v', 0, G_OPTION_ARG_STRING, &opt_view,
		  "Camera preset. stream: overview, ground, lod, highlands, desert, night, sunset; island: overview, "
		  "house, rock, night, sunset, explosion", "NAME" },
		{ "radius", 'r', 0, G_OPTION_ARG_INT, &opt_radius, "Stream load radius in chunks (default 14)", "N" },
		{ "time", 't', 0, G_OPTION_ARG_DOUBLE, &opt_time,
		  "Time of day in hours, 0 .. 24 (default 10; night 22, sunset 18.3)", "HOURS" },
		{ "no-shadows", 0, 0, G_OPTION_ARG_NONE, &opt_no_shadows, "Draw without sun shadows", NULL },
		{ "blocks", 'b', 0, G_OPTION_ARG_FILENAME, &opt_blocks,
		  "Block registry YAML (default " DEFAULT_BLOCKS ")", "PATH" },
		{ "recipe", 0, 0, G_OPTION_ARG_FILENAME, &opt_recipe,
		  "Generator recipe of the stream scene (default " DEFAULT_RECIPE ")", "PATH" },
		{ "unlit", 0, 0, G_OPTION_ARG_NONE, &opt_unlit,
		  "Draw with raylib's default shader and baked face shading", NULL },
		{ "screenshot", 's', 0, G_OPTION_ARG_FILENAME, &opt_screenshot,
		  "Wait until the view is streamed in, save a PNG after --frames frames and exit", "PATH" },
		{ "frames", 'f', 0, G_OPTION_ARG_INT, &opt_frames,
		  "Frames rendered before --screenshot (default 60)", "N" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &opt_width, "Window width (default 1920)", "PX" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &opt_height, "Window height (default 1080)", "PX" },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &opt_self_test,
		  "Build, mesh, pick, save, reload and stream headless, write a report to --out, and exit", NULL },
		{ "out", 'o', 0, G_OPTION_ARG_FILENAME, &opt_out,
		  "Directory for --self-test output (default .)", "DIR" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Show the license and exit", NULL },
		{ NULL }
	};

	ctx = g_option_context_new ("- a voxel world with libregnum's voxel module");
	g_option_context_add_main_entries (ctx, entries, NULL);
	g_option_context_set_description (ctx,
		"Keys: arrows / right mouse drag orbit, wheel or +/- zoom, W A S D move the stream\n"
		"viewer, T run the day, N day / night, Space automatic orbit, Esc quit. Island: E blasts\n"
		"where the camera looks (loose pieces fall), F5 quick-saves, F9 rolls back.\n\n"
		"Examples (from the examples/ directory):\n"
		"  game-voxel-world\n"
		"  game-voxel-world --view lod --screenshot lod.png --frames 30\n"
		"  game-voxel-world --seed 42 --view highlands\n"
		"  game-voxel-world --view night --screenshot night.png\n"
		"  game-voxel-world --scene island --view explosion --frames 90 --screenshot falling.png\n"
		"  game-voxel-world --time 18.3 --view overview\n"
		"  game-voxel-world --scene island --view house --screenshot house.png\n"
		"  game-voxel-world --scene island --unlit --screenshot unlit.png\n"
		"  game-voxel-world --self-test --out /tmp/voxel\n");
	if (!g_option_context_parse (ctx, &argc, &argv, &error))
	{
		g_printerr ("game-voxel-world: %s\n", error->message);
		return 2;
	}
	if (opt_license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (opt_scene != NULL && g_strcmp0 (opt_scene, "stream") != 0 && g_strcmp0 (opt_scene, "island") != 0)
	{
		g_printerr ("game-voxel-world: unknown scene '%s'\n", opt_scene);
		return 2;
	}
	stream = (g_strcmp0 (opt_scene, "island") != 0);
	if (opt_blocks == NULL)
		opt_blocks = default_data_path (argv[0], DEFAULT_BLOCKS);
	if (opt_recipe == NULL)
		opt_recipe = default_data_path (argv[0], DEFAULT_RECIPE);
	opt_frames = MAX (opt_frames, 1);

	/* the world and its block registry */
	world = lrg_voxel_world_new ();
	if (!lrg_voxel_block_registry_load_from_file (lrg_voxel_world_get_registry (world), opt_blocks, &error))
	{
		g_printerr ("game-voxel-world: %s (run from the examples/ directory)\n", error->message);
		return 1;
	}
	if (!lookup_ids (lrg_voxel_world_get_registry (world), &ids))
	{
		g_printerr ("game-voxel-world: %s lacks the example's blocks\n", opt_blocks);
		return 1;
	}
	if (opt_self_test)
	{
		build_world (world, &ids, (opt_seed >= 0) ? (guint32) opt_seed : 7);
		return self_test (world, &ids, opt_recipe, (opt_out != NULL) ? opt_out : ".");
	}

	/* the scene: a generator and a streamer, or the hand-built island */
	if (stream)
	{
		generator = lrg_voxel_noise_generator_new_from_file (lrg_voxel_world_get_registry (world), opt_recipe,
		                                                     &error);
		if (generator == NULL)
		{
			g_printerr ("game-voxel-world: %s\n", error->message);
			return 1;
		}
		if (opt_seed >= 0)
			lrg_voxel_generator_set_seed (LRG_VOXEL_GENERATOR (generator), (guint32) opt_seed);
	}
	else
		build_world (world, &ids, (opt_seed >= 0) ? (guint32) opt_seed : 7);
	memset (&ds, 0, sizeof ds);
	/* night and sunset reuse a placement at another time of day */
	place = opt_view;
	hours = 10.0f;
	if (g_strcmp0 (opt_view, "explosion") == 0)
	{
		/* the tower's base goes at frame 30 */
		if (stream)
		{
			g_printerr ("game-voxel-world: the explosion view is in the island scene (--scene island)\n");
			return 2;
		}
		blast_frame = 30;
	}
	if (g_strcmp0 (opt_view, "night") == 0)
	{
		place = stream ? "ground" : "house";
		hours = 22.0f;
	}
	else if (g_strcmp0 (opt_view, "sunset") == 0)
	{
		place = "overview";
		hours = 18.3f;
	}
	if (opt_time >= 0.0)
		hours = (gfloat) fmod (opt_time, 24.0);
	if (!view_preset (place, generator, &orbit))
	{
		g_printerr ("game-voxel-world: unknown view '%s' (or its biome is not near the origin)\n", opt_view);
		return 2;
	}

	/* window, camera, lights, renderer */
	SetConfigFlags (FLAG_MSAA_4X_HINT);
	window = grl_window_new (opt_width, opt_height, "libregnum - voxel world");
	grl_window_set_target_fps (window, 60);
	camera = lrg_camera3d_new ();
	lrg_camera3d_set_fovy (camera, 50.0f);
	renderer = lrg_voxel_renderer_new (world);
	lrg_voxel_renderer_set_mesh_budget (renderer, 512);
	lights = lrg_light_set_new ();
	sky = lrg_sky_dome_new ();
	lrg_sky_dome_set_radius (sky, 3000.0f);
	if (opt_unlit || lrg_light_set_get_shader (lights) == NULL)
		lrg_voxel_mesher_set_face_shading (lrg_voxel_renderer_get_mesher (renderer), TRUE);
	else
	{
		lrg_voxel_renderer_set_shader (renderer, lrg_light_set_get_shader (lights));
		if (!opt_no_shadows)
		{
			shadows = lrg_shadow_renderer_new ();
			lrg_shadow_renderer_set_sun (shadows, 2048, 3, stream ? 260.0f : 160.0f, 0.65f);
			lrg_shadow_renderer_set_filter (shadows, 1);
			lrg_shadow_renderer_set_strength (shadows, 0.8f);
			lrg_light_set_set_shadow_renderer (lights, shadows);
		}
	}

	/* flood-fill light: sky shading in caves and under roofs, torches */
	lighting = lrg_voxel_lighting_new (world);
	if (stream)
	{
		g_autoptr(LrgVoxelVolume) post = make_lamp_post (&ids);

		/* lamp posts dotted over the land, lit at night */
		lrg_voxel_noise_generator_add_stamp (generator, post, 0.18f, 0, 0, 0);
		streamer = lrg_voxel_streamer_new (world, LRG_VOXEL_GENERATOR (generator));
		lrg_voxel_streamer_set_renderer (streamer, renderer);
		lrg_voxel_streamer_set_lighting (streamer, lighting);
		lrg_voxel_streamer_set_load_radius (streamer, (guint) CLAMP (opt_radius, 2, 32));
		lrg_voxel_streamer_set_height_range (streamer, -1, 3);
		lrg_voxel_streamer_set_lod (streamer, 2, 6);
		lrg_voxel_streamer_set_integrate_budget (streamer, 48);
		viewer = lrg_voxel_streamer_add_viewer (streamer, orbit.target[0], orbit.target[1], orbit.target[2]);
		/* a screenshot shows the finished view */
		if (opt_screenshot != NULL)
			lrg_voxel_streamer_wait_idle (streamer, 300000);
	}
	else
	{
		lrg_voxel_lighting_light_all (lighting);
		/* the island is small enough to collide everywhere */
		destruction_init (&ds, world, lights);
	}

	while (!grl_window_should_close (window))
	{
		gfloat   delta = (opt_screenshot != NULL) ? 1.0f / 60.0f : GetFrameTime ();
		gfloat   eye[3];
		gfloat   day;
		GrlColor horizon;
		GrlVector3 cam;
		LrgVoxelRendererStats stats;
		LrgVoxelLightingStats ls;

		/* time of day: T runs it, N flips between noon and night */
		if (IsKeyPressed (KEY_T))
			cycle = !cycle;
		/* destruction (island): E blasts where the camera looks, F5 / F9
		 * quick-save and roll back through LrgSimStateful */
		if (!stream)
		{
			if (frame == blast_frame)
				/* off-centre, on the tower's far side: it topples toward the camera */
				destruction_explode (&ds, (gdouble) TOWER_X, (gdouble) tower_base (
				                         (opt_seed >= 0) ? (guint32) opt_seed : 7) + 2.0, (gdouble) TOWER_Z - 1.5,
				                     3.4);
			if (IsKeyPressed (KEY_E))
			{
				LrgVoxelRayHit hit;

				if (lrg_voxel_world_raycast (world, LRG_VOXEL_RAY_COLLIDABLE, eye_prev[0], eye_prev[1],
				                             eye_prev[2], orbit.target[0] - eye_prev[0],
				                             orbit.target[1] - eye_prev[1], orbit.target[2] - eye_prev[2],
				                             400.0, &hit))
					destruction_explode (&ds, hit.x + 0.5, hit.y + 0.5, hit.z + 0.5, 4.0);
			}
			if (IsKeyPressed (KEY_F5))
			{
				g_clear_object (&quick_save);
				quick_save = lrg_state_buffer_new ();
				lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (world), quick_save);
			}
			if (IsKeyPressed (KEY_F9) && quick_save != NULL)
			{
				lrg_state_buffer_rewind (quick_save);
				lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (world), quick_save, NULL);
				lrg_voxel_lighting_relight_all (lighting);
			}
			destruction_step (&ds, delta);
		}
		if (IsKeyPressed (KEY_N))
			hours = (hours > 6.0f && hours < 19.0f) ? 22.0f : 10.0f;
		if (cycle)
			hours = fmodf (hours + delta * 0.5f, 24.0f);

		/* W A S D walk the stream viewer (the orbit target) over the world */
		if (stream)
		{
			gfloat speed = 60.0f * delta;
			gfloat fx = -sinf (orbit.yaw);
			gfloat fz = -cosf (orbit.yaw);

			if (IsKeyDown (KEY_W)) { orbit.target[0] += fx * speed; orbit.target[2] += fz * speed; }
			if (IsKeyDown (KEY_S)) { orbit.target[0] -= fx * speed; orbit.target[2] -= fz * speed; }
			if (IsKeyDown (KEY_A)) { orbit.target[0] += fz * speed; orbit.target[2] -= fx * speed; }
			if (IsKeyDown (KEY_D)) { orbit.target[0] -= fz * speed; orbit.target[2] += fx * speed; }
			orbit.target[1] = MAX (lrg_voxel_noise_generator_height_at (generator, orbit.target[0],
			                                                            orbit.target[2]), 30.0f);
			lrg_voxel_streamer_set_viewer (streamer, viewer, orbit.target[0], orbit.target[1], orbit.target[2]);
			/* streaming runs the lighting before it meshes */
			lrg_voxel_streamer_update (streamer);
		}
		else
			lrg_voxel_lighting_update (lighting);
		orbit_update (&orbit, delta);
		orbit_apply (&orbit, camera, eye);
		memcpy (eye_prev, eye, sizeof eye_prev);
		/* never inside a hill: lift the eye above the ground under it */
		if (stream)
		{
			gfloat ground = lrg_voxel_noise_generator_height_at (generator, eye[0], eye[2]) + 4.0f;

			if (eye[1] < ground)
			{
				eye[1] = ground;
				lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
			}
		}
		lrg_voxel_renderer_update (renderer, eye[0], eye[1], eye[2]);

		/* sun, sky, ambient, and the nearest torches as point lights */
		day = apply_sky (sky, lights, hours, &horizon);
		lrg_voxel_lighting_sync_light_set (lighting, lights, orbit.target[0], orbit.target[1], orbit.target[2],
		                                   12, 1.6f);

		grl_window_begin_drawing (window);
		/* shadow maps first: the light set uploads their matrices on apply */
		if (shadows != NULL && day > 0.01f)
			draw_shadows (shadows, lights, renderer, eye, orbit.target, 50.0f,
			              (gfloat) opt_width / (gfloat) MAX (opt_height, 1));
		lrg_light_set_apply (lights, eye[0], eye[1], eye[2]);
		ClearBackground ((Color) { horizon.r, horizon.g, horizon.b, 255 });
		lrg_camera_begin (LRG_CAMERA (camera));
		cam.x = eye[0];
		cam.y = eye[1];
		cam.z = eye[2];
		lrg_sky_dome_draw (sky, &cam);
		lrg_voxel_renderer_draw (renderer);
		if (!stream)
			destruction_draw (&ds);
		lrg_camera_end (LRG_CAMERA (camera));

		lrg_voxel_renderer_get_stats (renderer, &stats);
		lrg_voxel_lighting_get_stats (lighting, &ls);
		DrawRectangle (12, 12, 600, stream ? 112 : 88, (Color) { 0, 0, 0, 120 });
		DrawText (TextFormat ("chunks %u  triangles %llu  drawn %u  culled %u", stats.chunks,
		                      (unsigned long long) stats.triangles, stats.drawn, stats.culled),
		          24, 22, 18, RAYWHITE);
		DrawText (TextFormat ("%02d:%02d  lit chunks %u  emitters %u  point lights %u",
		                      (gint) hours, (gint) (fmodf (hours, 1.0f) * 60.0f), ls.lit_chunks, ls.emitters,
		                      lrg_light_set_get_point_light_count (lights)),
		          24, 46, 18, RAYWHITE);
		if (stream)
		{
			LrgVoxelStreamerStats st;

			lrg_voxel_streamer_get_stats (streamer, &st);
			DrawText (TextFormat ("streamed %u / %u  in flight %u  level-of-detail chunks %u", st.loaded, st.wanted,
			                      st.in_flight, st.lod_chunks),
			          24, 70, 18, RAYWHITE);
			DrawText (TextFormat ("biome %s", lrg_voxel_noise_generator_get_biome_name (
			                          generator, lrg_voxel_noise_generator_biome_at (generator,
			                                                                         (gint) orbit.target[0],
			                                                                         (gint) orbit.target[2]))),
			          24, 94, 18, RAYWHITE);
		}
		else
			DrawText (TextFormat ("greedy meshing + AO + surface nets + flood-fill light  falling pieces %u",
			                      ds.debris != NULL ? ds.debris->len : 0u), 24, 70, 18,
			          RAYWHITE);

		if (opt_screenshot != NULL && frame + 1 >= opt_frames)
		{
			Image shot;

			rlDrawRenderBatchActive ();
			shot = LoadImageFromScreen ();
			if (!ExportImage (shot, opt_screenshot))
				g_printerr ("game-voxel-world: could not write %s\n", opt_screenshot);
			UnloadImage (shot);
			grl_window_end_drawing (window);
			break;
		}
		grl_window_end_drawing (window);
		frame++;
	}

	/* workers stop before the world goes; GPU resources before the window */
	g_clear_object (&streamer);
	lrg_voxel_renderer_release_gpu (renderer);
	g_clear_object (&renderer);
	destruction_clear (&ds);
	lrg_light_set_set_shadow_renderer (lights, NULL);
	g_clear_object (&shadows);
	g_clear_object (&sky);
	g_clear_object (&lights);
	return 0;
}
