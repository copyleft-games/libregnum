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

/* demolition site (the demolition view): a stone bridge on two piers,
 * a plank hut behind a wall of gold (metal: it soaks blasts up), all on
 * the tower's levelled ground */
#define SITE_X0 (72)
#define SITE_X1 (123)
#define SITE_Z0 (20)
#define SITE_Z1 (54)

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
	else if (g_strcmp0 (name, "demolition") == 0)
	{
		o->target[0] = 96.0f;
		o->target[1] = 18.0f;
		o->target[2] = 40.0f;
		o->yaw = 0.05f;
		o->pitch = 0.42f;
		o->distance = 58.0f;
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

/* build_demolition:
 * The demolition view's site, on a pad at the tower's base height. */
static void
build_demolition (LrgVoxelWorld *world,
                  const Ids     *ids,
                  guint32        seed)
{
	g_autoptr(LrgVoxelEditBatch) b = lrg_voxel_edit_batch_new ();
	g_autoptr(LrgVoxelEditBatch) undo = NULL;
	gint                         y0 = tower_base (seed);

	/* the pad: stone, a grass skin, air above (trees go) */
	lrg_voxel_edit_batch_fill_box (b, SITE_X0, 0, SITE_Z0, SITE_X1, y0 - 2, SITE_Z1, ids->stone);
	lrg_voxel_edit_batch_fill_box (b, SITE_X0, y0 - 1, SITE_Z0, SITE_X1, y0 - 1, SITE_Z1, ids->grass);
	lrg_voxel_edit_batch_fill_box (b, SITE_X0, y0, SITE_Z0, SITE_X1, y0 + 30, SITE_Z1, LRG_VOXEL_AIR);
	/* the bridge: two 2 x 3 piers, a 20-long deck with brick parapets */
	lrg_voxel_edit_batch_fill_box (b, 101, y0, 40, 102, y0 + 8, 42, ids->stone);
	lrg_voxel_edit_batch_fill_box (b, 113, y0, 40, 114, y0 + 8, 42, ids->stone);
	lrg_voxel_edit_batch_fill_box (b, 98, y0 + 9, 40, 118, y0 + 9, 42, ids->stone);
	lrg_voxel_edit_batch_fill_box (b, 98, y0 + 10, 40, 118, y0 + 10, 40, ids->brick);
	lrg_voxel_edit_batch_fill_box (b, 98, y0 + 10, 42, 118, y0 + 10, 42, ids->brick);
	/* the hut, then the gold wall between it and the blast */
	lrg_voxel_edit_batch_fill_box (b, 78, y0, 42, 84, y0 + 4, 48, ids->planks);
	lrg_voxel_edit_batch_fill_box (b, 79, y0, 43, 83, y0 + 3, 47, LRG_VOXEL_AIR);
	lrg_voxel_edit_batch_fill_box (b, 78, y0 + 5, 42, 84, y0 + 5, 48, ids->roof);
	lrg_voxel_edit_batch_fill_box (b, 84, y0 + 1, 44, 84, y0 + 2, 46, ids->glass);
	lrg_voxel_edit_batch_fill_box (b, 86, y0, 40, 87, y0 + 6, 50, ids->gold);
	build_tower (b, ids, seed);
	undo = lrg_voxel_edit_batch_apply (b, world);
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
	/* the demolition view: destruction through LrgVoxelDestructible */
	LrgDestructionWorld  *dw;
	LrgVoxelDestructible *vd;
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
	if (ds->vd != NULL)
		lrg_voxel_destructible_release_gpu (ds->vd);
	g_clear_object (&ds->vd);
	g_clear_object (&ds->dw);
	if (ds->collider != NULL)
		lrg_voxel_collider_set_dynamics (ds->collider, NULL);
	g_clear_object (&ds->collider);
	g_clear_object (&ds->dynamics);
	g_clear_object (&ds->mesher);
}

/* destruction_enable_demolition:
 * Destruction through the engine's module: block materials (gold is
 * metal, so it soaks blasts up), blast rays, a stress graph over bricks
 * of voxels, cracks and debris that settles back. */
static void
destruction_enable_demolition (Destruction *ds,
                               const Ids   *ids)
{
	struct
	{
		guint16      block;
		const gchar *preset;
	} table[] = {
		{ ids->brick, "brick" }, { ids->planks, "wood" }, { ids->log, "wood" }, { ids->roof, "wood" },
		{ ids->glass, "glass" }, { ids->gold, "metal" }, { ids->dirt, "dirt" }, { ids->grass, "dirt" },
		{ ids->sand, "dirt" },
	};
	guint i;

	ds->dw = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (ds->dw, ds->dynamics);
	ds->vd = lrg_voxel_destructible_new ("island", ds->world, NULL);
	for (i = 0; i < G_N_ELEMENTS (table); i++)
	{
		g_autoptr(LrgDestructionMaterial) m = lrg_destruction_material_new_preset (table[i].preset, NULL);

		if (table[i].block != 0)
			lrg_voxel_destructible_set_block_material (ds->vd, table[i].block, m);
	}
	/* game strength: real stone would shrug these charges off */
	g_object_set (ds->vd, "strength-scale", 0.25, "settle-time", 2.0, NULL);
	if (lrg_light_set_get_shader (ds->lights) != NULL)
		lrg_voxel_destructible_set_debris_shader (ds->vd, lrg_light_set_get_shader (ds->lights));
	lrg_destruction_world_add (ds->dw, LRG_DESTRUCTIBLE (ds->vd), NULL);
}

/* destruction_charge:
 * A demolition charge through the destruction world. */
static void
destruction_charge (Destruction *ds,
                    gdouble      x,
                    gdouble      y,
                    gdouble      z,
                    gdouble      radius,
                    gdouble      energy)
{
	g_autoptr(LrgDamageEvent) e = NULL;
	gdouble                   at[3] = { x, y, z };

	e = lrg_damage_event_new_explosion (at, radius, energy);
	lrg_destruction_world_apply_damage (ds->dw, e, NULL);
}

/* the knight's hammer in the demolition view: from frame
 * KNIGHT_SWING_FIRST it swings KNIGHT_SWINGS times at the bridge's second
 * pier, one blow every KNIGHT_SWING_EVERY frames, landing
 * KNIGHT_HIT_FRAME frames into the swing (the clip's strike at 0.15 s) */
#define KNIGHT_SWING_FIRST (90)
#define KNIGHT_SWING_EVERY (36)
#define KNIGHT_SWINGS      (8)
#define KNIGHT_HIT_FRAME   (9)
#define KNIGHT_PIER_X      (114.0f)   /* in front of the second pier's south face */
#define KNIGHT_PIER_Z      (43.95f)

/* destruction_blow:
 * A hammer blow through the event API: an impact event at chest height,
 * 1 m in front of whoever swings (the face of the block it stands at),
 * along its facing @yaw (0 looks along +Z). Game strength, not a real
 * arm: 50000 N·s at 80 m/s (2 MJ, a 1.5 m reach, quadratic falloff)
 * puts about 520 kJ into the stone voxel in front, a little more than
 * it holds (500 kJ), so each blow knocks one out and the next goes
 * deeper. */
static void
destruction_blow (Destruction  *ds,
                  const gfloat *feet,
                  gfloat        yaw)
{
	g_autoptr(LrgDamageEvent) e = NULL;
	gdouble                   dir[3] = { sin (yaw), 0.0, cos (yaw) };
	gdouble                   at[3];

	at[0] = feet[0] + dir[0] * 1.0;
	at[1] = feet[1] + 1.2;
	at[2] = feet[2] + dir[2] * 1.0;
	e = lrg_damage_event_new_impact (at, dir, 50000.0, 80.0, 1.5);
	lrg_destruction_world_apply_damage (ds->dw, e, NULL);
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
		if (ds->dw != NULL)
			lrg_destruction_world_step (ds->dw, 1.0 / 60.0);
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
	/* the engine's pieces and cracks (demolition view) */
	if (ds->vd != NULL)
	{
		lrg_voxel_destructible_draw_debris (ds->vd, ds->mesher);
		lrg_voxel_destructible_draw_cracks (ds->vd);
	}
}

/* ==========================================================================
 * The hero: a rigged voxel knight who walks, jumps, digs and builds
 * ========================================================================== */

/* knight voxels are 1/16 m: the knight stands about 1.8 blocks tall,
 * like a block game's player */
#define HERO_HALF      (0.3f)
#define HERO_HEIGHT    (1.8f)
#define HERO_EYE       (1.62f)
#define HERO_SPEED     (4.3f)
#define HERO_JUMP      (8.2f)
#define HERO_GRAVITY   (26.0f)
#define HERO_REACH     (7.0)
#define HERO_N_BLOCKS  (9)
/* where the knight stands on the island (and the tour walks it) */
#define TOUR_HERO_X    (74.5f)
#define TOUR_HERO_Z    (70.5f)
/* the knight model faces +Z: turning it by its yaw points it along its motion */
#define HERO_FACING    (0.0f)

/* hero_key:
 * A clip keyframe on @bone: its bind pose turned by X, then Y, then Z
 * (radians). The quaternion is built by hand so the axes are exactly the
 * ones named (lrg_bone_pose_set_rotation_euler() swaps X and Y). */
static void
hero_key (LrgAnimationClip *clip,
          LrgSkeleton      *sk,
          const gchar      *bone,
          gfloat            t,
          gfloat            ax,
          gfloat            ay,
          gfloat            az)
{
	LrgBone              *b = lrg_skeleton_get_bone_by_name (sk, bone);
	LrgBonePose           pose;
	LrgAnimationKeyframe *kf;
	gint                  track;
	gfloat                sx = sinf (ax * 0.5f);
	gfloat                cx = cosf (ax * 0.5f);
	gfloat                sy = sinf (ay * 0.5f);
	gfloat                cy = cosf (ay * 0.5f);
	gfloat                sz = sinf (az * 0.5f);
	gfloat                cz = cosf (az * 0.5f);
	gfloat                yx[4];

	if (b == NULL)
		return;
	pose = *lrg_bone_get_bind_pose (b);
	/* qy * qx, then qz * (qy * qx) */
	yx[0] = cy * sx;
	yx[1] = sy * cx;
	yx[2] = -sy * sx;
	yx[3] = cy * cx;
	pose.rotation_x = cz * yx[0] - sz * yx[1];
	pose.rotation_y = cz * yx[1] + sz * yx[0];
	pose.rotation_z = cz * yx[2] + sz * yx[3];
	pose.rotation_w = cz * yx[3] - sz * yx[2];
	track = lrg_animation_clip_find_track (clip, bone);
	if (track < 0)
		track = (gint) lrg_animation_clip_add_track (clip, bone);
	kf = lrg_animation_keyframe_new_with_pose (t, &pose);
	lrg_animation_clip_add_keyframe (clip, (guint) track, kf);
	lrg_animation_keyframe_free (kf);
}

/* hero_idle_clip:
 * Two seconds of breathing: torso and head sway, sword arm raised. */
static LrgAnimationClip *
hero_idle_clip (LrgSkeleton *sk)
{
	LrgAnimationClip *c = lrg_animation_clip_new ("idle");
	guint             i;

	lrg_animation_clip_set_duration (c, 2.0f);
	lrg_animation_clip_set_loop_mode (c, LRG_ANIMATION_LOOP_REPEAT);
	for (i = 0; i < 3; i++)
	{
		gfloat b = (i == 1) ? 1.0f : 0.0f;
		gfloat t = (gfloat) i;

		hero_key (c, sk, "torso", t, 0.04f * b, 0.0f, 0.0f);
		hero_key (c, sk, "head", t, -0.05f * b, 0.12f - 0.24f * b, 0.0f);
		hero_key (c, sk, "upper_arm.r", t, -0.35f - 0.05f * b, 0.0f, -0.15f);
		hero_key (c, sk, "lower_arm.r", t, -0.6f, 0.0f, 0.0f);
		hero_key (c, sk, "upper_arm.l", t, -0.1f, 0.0f, 0.12f + 0.04f * b);
		hero_key (c, sk, "lower_arm.l", t, -0.9f, 0.0f, 0.0f);
	}
	return c;
}

/* hero_walk_clip:
 * A walk cycle in place (the hero's motion moves it): legs in opposition
 * with knee bend, arms counter-swing, torso twist. @rate is cycles per
 * second at the walking speed. */
static LrgAnimationClip *
hero_walk_clip (LrgSkeleton *sk)
{
	static const gfloat thigh[5] = { -0.55f, 0.0f, 0.55f, 0.0f, -0.55f };
	static const gfloat knee[5] = { 0.15f, 0.25f, 0.3f, 1.0f, 0.15f };
	LrgAnimationClip   *c = lrg_animation_clip_new ("walk");
	guint               i;

	lrg_animation_clip_set_duration (c, 0.7f);
	lrg_animation_clip_set_loop_mode (c, LRG_ANIMATION_LOOP_REPEAT);
	for (i = 0; i < 5; i++)
	{
		gfloat t = (gfloat) i * 0.175f;
		guint  o = (i + 2) % 4;

		hero_key (c, sk, "thigh.l", t, thigh[i], 0.0f, 0.0f);
		hero_key (c, sk, "shin.l", t, knee[i], 0.0f, 0.0f);
		hero_key (c, sk, "thigh.r", t, thigh[o], 0.0f, 0.0f);
		hero_key (c, sk, "shin.r", t, knee[o], 0.0f, 0.0f);
		hero_key (c, sk, "upper_arm.l", t, -0.7f * thigh[o], 0.0f, 0.08f);
		hero_key (c, sk, "lower_arm.l", t, -0.5f, 0.0f, 0.0f);
		hero_key (c, sk, "upper_arm.r", t, -0.25f - 0.5f * thigh[i], 0.0f, -0.08f);
		hero_key (c, sk, "lower_arm.r", t, -0.5f, 0.0f, 0.0f);
		hero_key (c, sk, "torso", t, 0.06f, 0.12f * thigh[i], 0.0f);
		hero_key (c, sk, "hips", t, 0.0f, -0.08f * thigh[i], 0.0f);
	}
	return c;
}

/* hero_swing_clip:
 * One overhead blow with the weapon arm (0.6 s, held at the end): wind
 * up over the head, strike down at 0.15 s (KNIGHT_HIT_FRAME), recover.
 * The torso leans into the blow. */
static LrgAnimationClip *
hero_swing_clip (LrgSkeleton *sk)
{
	static const gfloat t[4] = { 0.0f, 0.15f, 0.3f, 0.6f };
	static const gfloat arm[4] = { -2.8f, -0.9f, -0.6f, -0.35f };
	static const gfloat elbow[4] = { -0.4f, -0.1f, -0.3f, -0.6f };
	static const gfloat lean[4] = { -0.08f, 0.22f, 0.15f, 0.0f };
	LrgAnimationClip   *c = lrg_animation_clip_new ("swing");
	guint               i;

	lrg_animation_clip_set_duration (c, 0.6f);
	lrg_animation_clip_set_loop_mode (c, LRG_ANIMATION_LOOP_CLAMP_FOREVER);
	for (i = 0; i < 4; i++)
	{
		hero_key (c, sk, "upper_arm.r", t[i], arm[i], 0.0f, -0.15f);
		hero_key (c, sk, "lower_arm.r", t[i], elbow[i], 0.0f, 0.0f);
		hero_key (c, sk, "upper_arm.l", t[i], -0.1f, 0.0f, 0.12f);
		hero_key (c, sk, "lower_arm.l", t[i], -0.9f, 0.0f, 0.0f);
		hero_key (c, sk, "torso", t[i], lean[i], 0.0f, 0.0f);
	}
	return c;
}

typedef struct
{
	LrgVoxelModel    *model;
	LrgSkeleton      *skeleton;
	LrgVoxelRig      *rig;
	LrgSkinnedMesh   *mesh;
	LrgAnimator      *animator;
	gboolean          ready;
	gfloat            origin[3];    /* model offset: feet centred at 0 */
	gfloat            feet[3];      /* bottom centre, world units */
	gfloat            vy;
	gfloat            yaw;          /* facing: 0 looks along +Z */
	gboolean          grounded;
	gboolean          walking;
	/* camera: third person orbits the head; first person looks out */
	gboolean          first_person;
	gfloat            look_yaw;
	gfloat            look_pitch;
	gfloat            cam_distance;
	/* building */
	guint16           blocks[HERO_N_BLOCKS];
	guint             block;        /* index into blocks */
	gboolean          has_target;
	LrgVoxelRayHit    target;
	guint             dug;
	guint             placed;
} Hero;

static void
hero_clear (Hero *h)
{
	if (h->mesh != NULL)
		lrg_skinned_mesh_unload (h->mesh);
	g_clear_object (&h->animator);
	g_clear_object (&h->mesh);
	g_clear_object (&h->rig);
	g_clear_object (&h->skeleton);
	g_clear_object (&h->model);
	h->ready = FALSE;
}

/* hero_ground:
 * The top of the collidable column under (x, z), or -1. */
static gfloat
hero_ground (LrgVoxelWorld *world,
             gfloat         x,
             gfloat         z)
{
	LrgVoxelRayHit hit;

	if (!lrg_voxel_world_raycast (world, LRG_VOXEL_RAY_COLLIDABLE, x, 250.0, z, 0.0, -1.0, 0.0, 400.0, &hit))
		return -1.0f;
	return (gfloat) hit.y + 1.0f;
}

/* hero_init:
 * Loads the knight (examples/data/voxel/knight.vox: parts with bones,
 * parents and pivots), rigs it (one bone per part), builds its skinned
 * mesh and an animator with idle and walk, and stands it at (x, z). */
static gboolean
hero_init (Hero          *h,
           LrgVoxelWorld *world,
           const Ids     *ids,
           const gchar   *path,
           gfloat         x,
           gfloat         z,
           GError       **error)
{
	memset (h, 0, sizeof *h);
	h->model = lrg_voxel_model_new_from_file (path, error);
	if (h->model == NULL)
		return FALSE;
	h->skeleton = lrg_voxel_rig_build_skeleton (h->model);
	if (h->skeleton == NULL)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_FAILED, "%s: no part hierarchy to rig", path);
		return FALSE;
	}
	h->rig = lrg_voxel_rig_new (h->model, h->skeleton);
	h->mesh = lrg_voxel_rig_build_skinned_mesh (h->rig, 0, error);
	if (h->mesh == NULL)
		return FALSE;
	h->animator = lrg_animator_new (h->skeleton);
	{
		g_autoptr(LrgAnimationClip) idle = hero_idle_clip (h->skeleton);
		g_autoptr(LrgAnimationClip) walk = hero_walk_clip (h->skeleton);
		g_autoptr(LrgAnimationClip) swing = hero_swing_clip (h->skeleton);

		lrg_animator_add_clip (h->animator, "idle", idle);
		lrg_animator_add_clip (h->animator, "walk", walk);
		lrg_animator_add_clip (h->animator, "swing", swing);
	}
	lrg_animator_play (h->animator, "idle");

	/* the bind pose's bounds put the feet at the origin, centred */
	{
		gfloat mn[3];
		gfloat mx[3];

		lrg_skeleton_calculate_world_poses (h->skeleton);
		lrg_skinned_mesh_apply_skeleton (h->mesh, h->skeleton);
		lrg_skinned_mesh_get_skinned_bounds (h->mesh, mn, mx);
		h->origin[0] = -0.5f * (mn[0] + mx[0]);
		h->origin[1] = -mn[1];
		h->origin[2] = -0.5f * (mn[2] + mx[2]);
	}

	h->feet[0] = x;
	h->feet[2] = z;
	h->feet[1] = MAX (hero_ground (world, x, z), 0.0f);
	h->grounded = TRUE;
	h->cam_distance = 7.0f;
	h->look_pitch = 0.3f;
	h->blocks[0] = ids->planks;
	h->blocks[1] = ids->brick;
	h->blocks[2] = ids->stone;
	h->blocks[3] = ids->glass;
	h->blocks[4] = ids->lamp;
	h->blocks[5] = ids->torch;
	h->blocks[6] = ids->gold;
	h->blocks[7] = ids->leaves;
	h->blocks[8] = ids->roof;
	h->ready = TRUE;
	return TRUE;
}

/* hero_move:
 * One step of block-game movement: @fwd / @side (-1 .. 1) relative to
 * the camera's yaw, gravity, a jump, stepping up one block, all through
 * lrg_voxel_world_move_aabb(). The knight turns toward its motion and
 * plays walk while it moves. */
static void
hero_move (Hero          *h,
           LrgVoxelWorld *world,
           gfloat         fwd,
           gfloat         side,
           gboolean       jump,
           gfloat         dt)
{
	gfloat       dir[2];
	gfloat       len;
	gfloat       motion[3];
	LrgVoxelMove out;
	gboolean     walking;

	/* the camera looks along (-sin yaw, -cos yaw) on XZ: that is forward,
	 * and (cos yaw, -sin yaw) is to its right */
	dir[0] = -sinf (h->look_yaw) * fwd + cosf (h->look_yaw) * side;
	dir[1] = -cosf (h->look_yaw) * fwd - sinf (h->look_yaw) * side;
	len = sqrtf (dir[0] * dir[0] + dir[1] * dir[1]);
	walking = len > 0.01f;
	if (walking)
	{
		dir[0] /= len;
		dir[1] /= len;
		h->yaw = atan2f (dir[0], dir[1]);
	}
	if (jump && h->grounded)
		h->vy = HERO_JUMP;
	h->vy -= HERO_GRAVITY * dt;
	motion[0] = walking ? dir[0] * HERO_SPEED * dt : 0.0f;
	motion[1] = h->vy * dt;
	motion[2] = walking ? dir[1] * HERO_SPEED * dt : 0.0f;
	lrg_voxel_world_move_aabb (world, h->feet, HERO_HALF, HERO_HEIGHT, motion, 1.05f, &out);
	memcpy (h->feet, out.position, sizeof h->feet);
	h->grounded = out.grounded;
	if (out.hit_y)
		h->vy = 0.0f;
	if (walking != h->walking)
		lrg_animator_play (h->animator, walking ? "walk" : "idle");
	h->walking = walking;
	lrg_animator_update (h->animator, dt);
	lrg_skeleton_calculate_world_poses (h->skeleton);
	lrg_skinned_mesh_apply_skeleton (h->mesh, h->skeleton);
}

/* hero_eye:
 * The camera for the hero: first person at its eyes, or third person
 * behind and above its head. */
static void
hero_eye (const Hero  *h,
          LrgCamera3D *camera,
          gfloat      *eye,
          gfloat      *look)
{
	gfloat head[3] = { h->feet[0], h->feet[1] + HERO_EYE, h->feet[2] };
	gfloat d[3];

	d[0] = -sinf (h->look_yaw) * cosf (h->look_pitch);
	d[1] = -sinf (h->look_pitch);
	d[2] = -cosf (h->look_yaw) * cosf (h->look_pitch);
	if (h->first_person)
	{
		memcpy (eye, head, sizeof head);
		look[0] = head[0] + d[0];
		look[1] = head[1] + d[1];
		look[2] = head[2] + d[2];
	}
	else
	{
		eye[0] = head[0] - d[0] * h->cam_distance;
		eye[1] = head[1] - d[1] * h->cam_distance + 0.4f;
		eye[2] = head[2] - d[2] * h->cam_distance;
		look[0] = head[0] + d[0] * 2.0f;
		look[1] = head[1] + d[1] * 2.0f;
		look[2] = head[2] + d[2] * 2.0f;
	}
	lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
	lrg_camera3d_set_target_xyz (camera, look[0], look[1], look[2]);
}

/* hero_aim:
 * The block the crosshair points at (from the eye, within reach). */
static void
hero_aim (Hero          *h,
          LrgVoxelWorld *world,
          const gfloat  *eye,
          const gfloat  *look)
{
	gdouble d[3] = { look[0] - eye[0], look[1] - eye[1], look[2] - eye[2] };
	gdouble reach = HERO_REACH + (h->first_person ? 0.0 : h->cam_distance);

	h->has_target = lrg_voxel_world_raycast (world, LRG_VOXEL_RAY_VISIBLE, eye[0], eye[1], eye[2], d[0], d[1],
	                                         d[2], reach, &h->target);
}

/* hero_dig:
 * Breaks the aimed block (one voxel; lighting and meshes follow the
 * world's signals). Its density goes too, so smooth rock dents. */
static gboolean
hero_dig (Hero          *h,
          LrgVoxelWorld *world)
{
	if (!h->has_target)
		return FALSE;
	lrg_voxel_world_set_voxel (world, h->target.x, h->target.y, h->target.z, LRG_VOXEL_AIR);
	lrg_voxel_world_set_density (world, h->target.x, h->target.y, h->target.z, 0);
	h->has_target = FALSE;
	h->dug++;
	return TRUE;
}

/* hero_place:
 * Places the chosen block in front of the aimed face, unless it would
 * overlap the knight. */
static gboolean
hero_place (Hero          *h,
            LrgVoxelWorld *world)
{
	gint   nx;
	gint   ny;
	gint   nz;
	gint   c[3];
	gfloat lo[3];
	gfloat hi[3];

	if (!h->has_target)
		return FALSE;
	lrg_voxel_face_get_normal (h->target.face, &nx, &ny, &nz);
	c[0] = h->target.x + nx;
	c[1] = h->target.y + ny;
	c[2] = h->target.z + nz;
	lo[0] = h->feet[0] - HERO_HALF;
	lo[1] = h->feet[1];
	lo[2] = h->feet[2] - HERO_HALF;
	hi[0] = h->feet[0] + HERO_HALF;
	hi[1] = h->feet[1] + HERO_HEIGHT;
	hi[2] = h->feet[2] + HERO_HALF;
	if ((gfloat) c[0] < hi[0] && (gfloat) c[0] + 1.0f > lo[0] && (gfloat) c[1] < hi[1] &&
	    (gfloat) c[1] + 1.0f > lo[1] && (gfloat) c[2] < hi[2] && (gfloat) c[2] + 1.0f > lo[2])
		return FALSE;
	lrg_voxel_world_set_voxel (world, c[0], c[1], c[2], h->blocks[h->block]);
	h->has_target = FALSE;
	h->placed++;
	return TRUE;
}

/* hero_light:
 * Tints the knight with the voxel light where it stands: sky light
 * scaled by the sun's height at @hours (bright at noon, dim at dusk), or
 * block light from torches and
 * lamps when that is brighter, with a floor so it never goes black.
 * The skinned mesh draws with its own shader, so this is its lighting. */
static void
hero_light (Hero          *h,
            LrgVoxelWorld *world,
            gfloat         hours)
{
	gfloat day = CLAMP (sinf ((hours - 6.0f) / 12.0f * (gfloat) G_PI), 0.0f, 1.0f);
	guint8 l = lrg_voxel_world_get_light (world, (gint) floorf (h->feet[0]), (gint) floorf (h->feet[1] + 1.0f),
	                                      (gint) floorf (h->feet[2]));
	gfloat sky = (gfloat) (l >> 4) / 15.0f * (0.25f + 0.75f * day);
	gfloat blk = (gfloat) (l & 15) / 15.0f;
	gfloat v = CLAMP (MAX (sky, blk), 0.18f, 1.0f);
	/* torchlight is warm */
	gfloat warm = (blk > sky) ? 1.0f : 0.0f;

	lrg_skinned_mesh_set_tint (h->mesh, (guint8) (255.0f * v), (guint8) (255.0f * v * (1.0f - 0.12f * warm)),
	                           (guint8) (255.0f * v * (1.0f - 0.3f * warm)), 255);
}

/* hero_draw:
 * The knight at its feet, turned to its facing; the aimed block's
 * outline. */
static void
hero_draw (const Hero *h)
{
	if (!h->first_person)
	{
		/* centre the feet, turn to the facing, stand at the feet (raylib
		 * order: the left matrix applies first) */
		g_autoptr(GrlMatrix)  o = grl_matrix_new_translate (h->origin[0], h->origin[1], h->origin[2]);
		g_autoptr(GrlVector3) up = grl_vector3_new (0.0f, 1.0f, 0.0f);
		g_autoptr(GrlMatrix)  r = grl_matrix_new_rotate (up, h->yaw + HERO_FACING);
		g_autoptr(GrlMatrix)  t = grl_matrix_new_translate (h->feet[0], h->feet[1], h->feet[2]);
		g_autoptr(GrlMatrix)  orr = grl_matrix_multiply (o, r);
		g_autoptr(GrlMatrix)  m = grl_matrix_multiply (orr, t);

		lrg_skinned_mesh_draw (h->mesh, m);
	}
	if (h->has_target)
		DrawCubeWires ((Vector3) { h->target.x + 0.5f, h->target.y + 0.5f, h->target.z + 0.5f }, 1.02f, 1.02f,
		               1.02f, (Color) { 255, 255, 255, 220 });
}

/* hero_input:
 * --play controls: the mouse looks (the cursor is captured), W A S D
 * walk relative to the view, Space jumps, V switches first and third
 * person, the wheel moves the third-person camera, 1 .. 9 pick a block. */
static void
hero_input (Hero          *h,
            LrgVoxelWorld *world,
            gfloat         dt)
{
	Vector2 md = GetMouseDelta ();
	gfloat  fwd = 0.0f;
	gfloat  side = 0.0f;
	gint    k;

	h->look_yaw -= md.x * 0.003f;
	h->look_pitch = CLAMP (h->look_pitch + md.y * 0.003f, -1.4f, 1.4f);
	if (IsKeyDown (KEY_W))
		fwd += 1.0f;
	if (IsKeyDown (KEY_S))
		fwd -= 1.0f;
	if (IsKeyDown (KEY_D))
		side += 1.0f;
	if (IsKeyDown (KEY_A))
		side -= 1.0f;
	if (IsKeyPressed (KEY_V))
		h->first_person = !h->first_person;
	h->cam_distance = CLAMP (h->cam_distance * (1.0f - 0.1f * GetMouseWheelMove ()), 2.5f, 20.0f);
	for (k = 0; k < HERO_N_BLOCKS; k++)
		if (IsKeyPressed (KEY_ONE + k))
			h->block = (guint) k;
	hero_move (h, world, fwd, side, IsKeyDown (KEY_SPACE), dt);
}

/* hero_self_test:
 * The knight headless: rig and mesh from the .vox, a second of walking
 * (it moves and stays on the ground), a jump (it rises and lands), building
 * a block in front and digging the one under its feet, then a YAML report
 * (voxel-knight-report.yaml) in @out_dir. Returns 0 on success. */
static gint
hero_self_test (LrgVoxelWorld *world,
                const Ids     *ids,
                const gchar   *knight,
                const gchar   *out_dir)
{
	Hero              h;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *report = g_build_filename (out_dir, "voxel-knight-report.yaml", NULL);
	g_autofree gchar *text = NULL;
	gfloat            start[3];
	gfloat            walked;
	gfloat            peak = 0.0f;
	gfloat            eye[3];
	gfloat            look[3];
	gint              dug[3] = { 0, 0, 0 };
	gint              placed[3] = { 0, 0, 0 };
	g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();
	guint             i;
	gint              status = 1;

	if (!hero_init (&h, world, ids, knight, TOUR_HERO_X, TOUR_HERO_Z, &error))
	{
		g_printerr ("game-voxel-world: knight: %s\n", error->message);
		return 1;
	}

	/* settle, then a second of walking toward the cottage */
	for (i = 0; i < 10; i++)
		hero_move (&h, world, 0.0f, 0.0f, FALSE, 1.0f / 60.0f);
	memcpy (start, h.feet, sizeof start);
	h.look_yaw = 0.61f;
	for (i = 0; i < 60; i++)
		hero_move (&h, world, 1.0f, 0.0f, FALSE, 1.0f / 60.0f);
	walked = hypotf (h.feet[0] - start[0], h.feet[2] - start[2]);
	if (walked < 1.5f || !h.grounded || !h.walking)
	{
		g_printerr ("game-voxel-world: knight: walked %.2f, grounded %d\n", walked, h.grounded);
		goto out;
	}

	/* a jump: up, then down onto the ground again */
	memcpy (start, h.feet, sizeof start);
	hero_move (&h, world, 0.0f, 0.0f, TRUE, 1.0f / 60.0f);
	for (i = 0; i < 90; i++)
	{
		hero_move (&h, world, 0.0f, 0.0f, FALSE, 1.0f / 60.0f);
		peak = MAX (peak, h.feet[1] - start[1]);
	}
	if (peak < 0.8f || !h.grounded || fabsf (h.feet[1] - start[1]) > 0.01f)
	{
		g_printerr ("game-voxel-world: knight: jump peak %.2f, landed %d\n", peak, h.grounded);
		goto out;
	}

	/* build on the ground in front (first person, looking down ahead);
	 * a step right in front refuses (the block would overlap the knight),
	 * so turn until a direction has room */
	h.first_person = TRUE;
	h.look_pitch = 0.7f;
	h.block = 1;
	for (i = 0; i < 8; i++)
	{
		h.look_yaw = 0.61f + (gfloat) i * (gfloat) G_PI_4;
		hero_eye (&h, camera, eye, look);
		hero_aim (&h, world, eye, look);
		if (h.has_target)
		{
			gint n[3];

			lrg_voxel_face_get_normal (h.target.face, &n[0], &n[1], &n[2]);
			placed[0] = h.target.x + n[0];
			placed[1] = h.target.y + n[1];
			placed[2] = h.target.z + n[2];
			if (hero_place (&h, world))
				break;
		}
	}
	if (i == 8 || lrg_voxel_world_get_voxel (world, placed[0], placed[1], placed[2]) != ids->brick)
	{
		g_printerr ("game-voxel-world: knight: could not build around it\n");
		goto out;
	}

	/* dig the block under the feet (first person, looking straight down) */
	h.look_pitch = 1.4f;
	hero_eye (&h, camera, eye, look);
	hero_aim (&h, world, eye, look);
	if (!h.has_target)
	{
		g_printerr ("game-voxel-world: knight: nothing under the feet\n");
		goto out;
	}
	dug[0] = h.target.x;
	dug[1] = h.target.y;
	dug[2] = h.target.z;
	if (!hero_dig (&h, world) || lrg_voxel_world_get_voxel (world, dug[0], dug[1], dug[2]) != LRG_VOXEL_AIR)
	{
		g_printerr ("game-voxel-world: knight: the dug block is still there\n");
		goto out;
	}

	text = g_strdup_printf ("bones: %u\n"
	                        "skinned-vertices: %u\n"
	                        "walked: %.2f\n"
	                        "jump-peak: %.2f\n"
	                        "dug: [%d, %d, %d]\n"
	                        "placed: [%d, %d, %d]\n",
	                        lrg_skeleton_get_bone_count (h.skeleton), lrg_skinned_mesh_get_vertex_count (h.mesh),
	                        walked, peak, dug[0], dug[1], dug[2], placed[0], placed[1], placed[2]);
	if (!g_file_set_contents (report, text, -1, &error))
	{
		g_printerr ("game-voxel-world: %s\n", error->message);
		goto out;
	}
	g_print ("game-voxel-world: knight self-test ok (walked %.2f, jumped %.2f)\n", walked, peak);
	status = 0;
out:
	hero_clear (&h);
	return status;
}

/* ==========================================================================
 * The tour: a scripted walk through the island, one screenshot a stop
 * ========================================================================== */

typedef enum
{
	TOUR_OVERVIEW,
	TOUR_HOUSE,
	TOUR_ROCK,
	TOUR_KNIGHT,
	TOUR_DIG,
	TOUR_BUILD,
	TOUR_NIGHT,
	TOUR_EXPLOSION,
	N_TOUR_STOPS
} TourStop;

static const struct
{
	const gchar *name;
	gint         frames;
} tour_stops[N_TOUR_STOPS] = {
	{ "overview", 60 },
	{ "house", 30 },
	{ "rock", 30 },
	{ "knight", 95 },
	{ "dig", 100 },
	{ "build", 80 },
	{ "night", 30 },
	{ "explosion", 42 },
};


/* tour_build:
 * The build stop's blocks, one placed every other frame: two planks
 * pillars, a lintel, a lamp on top and a glass pane between. */
static gboolean
tour_build_block (const Hero *h,
                  const Ids  *ids,
                  guint       n,
                  gint       *out)
{
	static const gint cells[][4] = {
		{ 2, 0, -3, 0 }, { 2, 1, -3, 0 }, { 2, 2, -3, 0 }, { 2, 3, -3, 0 },
		{ -2, 0, -3, 0 }, { -2, 1, -3, 0 }, { -2, 2, -3, 0 }, { -2, 3, -3, 0 },
		{ -1, 3, -3, 0 }, { 0, 3, -3, 0 }, { 1, 3, -3, 0 },
		{ -1, 1, -3, 1 }, { 0, 1, -3, 1 }, { 1, 1, -3, 1 }, { -1, 2, -3, 1 }, { 0, 2, -3, 1 }, { 1, 2, -3, 1 },
		{ 0, 4, -3, 2 },
	};
	guint16 kinds[3];

	if (n >= G_N_ELEMENTS (cells))
		return FALSE;
	kinds[0] = ids->planks;
	kinds[1] = ids->glass;
	kinds[2] = ids->lamp;
	out[0] = (gint) floorf (h->feet[0]) + cells[n][0];
	out[1] = (gint) floorf (h->feet[1]) + cells[n][1];
	out[2] = (gint) floorf (h->feet[2]) + cells[n][2];
	out[3] = kinds[cells[n][3]];
	return TRUE;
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
	gboolean                          demolition = FALSE;
	gfloat                            eye_prev[3] = { 0.0f, 0.0f, 0.0f };
	const gchar                      *place;
	g_autofree gchar                 *opt_screenshot = NULL;
	g_autofree gchar                 *opt_blocks = NULL;
	g_autofree gchar                 *opt_recipe = NULL;
	g_autofree gchar                 *opt_view = NULL;
	g_autofree gchar                 *opt_scene = NULL;
	g_autofree gchar                 *opt_out = NULL;
	g_autofree gchar                 *opt_tour = NULL;
	gboolean                          opt_play = FALSE;
	Hero                              hero;
	gboolean                          hero_mode = FALSE;
	gint                              tour = -1;
	gint                              tour_frame = 0;
	gfloat                            look[3] = { 0.0f, 0.0f, 0.0f };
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
		  "house, rock, night, sunset, explosion, demolition", "NAME" },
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
		{ "play", 'p', 0, G_OPTION_ARG_NONE, &opt_play,
		  "Island: control the voxel knight (walk, jump, dig, build; first or third person)", NULL },
		{ "tour", 0, 0, G_OPTION_ARG_FILENAME, &opt_tour,
		  "Island: play the scripted tour and write one PNG a stop into DIR, then exit", "DIR" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Show the license and exit", NULL },
		{ NULL }
	};

	ctx = g_option_context_new ("- a voxel world with libregnum's voxel module");
	g_option_context_add_main_entries (ctx, entries, NULL);
	g_option_context_set_description (ctx,
		"Keys: arrows / right mouse drag orbit, wheel or +/- zoom, W A S D move the stream\n"
		"viewer, T run the day, N day / night, Space automatic orbit, Esc quit. Island: E blasts\n"
		"where the camera looks (loose pieces fall), F5 quick-saves, F9 rolls back.\n"
		"Knight (--play, or H on the island): mouse looks, W A S D walk, Space jumps, left click\n"
		"digs, right click builds, 1 .. 9 pick the block, V first / third person, wheel camera\n"
		"distance, H back to the free camera.\n\n"
		"Examples (from the examples/ directory):\n"
		"  game-voxel-world\n"
		"  game-voxel-world --view lod --screenshot lod.png --frames 30\n"
		"  game-voxel-world --seed 42 --view highlands\n"
		"  game-voxel-world --view night --screenshot night.png\n"
		"  game-voxel-world --scene island --view explosion --frames 90 --screenshot falling.png\n"
		"  game-voxel-world --scene island --view demolition --frames 160 --screenshot demolition.png\n"
		"  game-voxel-world --time 18.3 --view overview\n"
		"  game-voxel-world --scene island --view house --screenshot house.png\n"
		"  game-voxel-world --scene island --unlit --screenshot unlit.png\n"
		"  game-voxel-world --self-test --out /tmp/voxel\n"
		"  game-voxel-world --play\n"
		"  game-voxel-world --tour /tmp/voxel-tour\n");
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
	/* the knight and the tour live on the island */
	if (opt_play || opt_tour != NULL)
	{
		if (opt_scene != NULL && g_strcmp0 (opt_scene, "island") != 0)
		{
			g_printerr ("game-voxel-world: --play and --tour are in the island scene\n");
			return 2;
		}
		g_free (opt_scene);
		opt_scene = g_strdup ("island");
	}
	memset (&hero, 0, sizeof hero);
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
		g_autofree gchar *knight = default_data_path (argv[0], "data/voxel/knight.vox");

		build_world (world, &ids, (opt_seed >= 0) ? (guint32) opt_seed : 7);
		if (self_test (world, &ids, opt_recipe, (opt_out != NULL) ? opt_out : ".") != 0)
			return 1;
		/* the knight runs on the same island (after the world checks) */
		return hero_self_test (world, &ids, knight, (opt_out != NULL) ? opt_out : ".");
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
	if (g_strcmp0 (opt_view, "demolition") == 0)
	{
		if (stream)
		{
			g_printerr ("game-voxel-world: the demolition view is in the island scene (--scene island)\n");
			return 2;
		}
		build_demolition (world, &ids, (opt_seed >= 0) ? (guint32) opt_seed : 7);
		demolition = TRUE;
	}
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
		if (demolition)
			destruction_enable_demolition (&ds, &ids);
		/* the knight: always there, under control with --play or H */
		{
			g_autofree gchar *knight = default_data_path (argv[0], "data/voxel/knight.vox");

			if (!hero_init (&hero, world, &ids, knight, TOUR_HERO_X, TOUR_HERO_Z, &error))
			{
				g_printerr ("game-voxel-world: %s\n", error->message);
				return 1;
			}
		}
		/* demolition: the knight stands at the bridge's second pier,
		 * facing it (-Z), hammer ready */
		if (demolition && !opt_play)
		{
			hero.feet[0] = KNIGHT_PIER_X;
			hero.feet[1] = (gfloat) tower_base ((opt_seed >= 0) ? (guint32) opt_seed : 7);
			hero.feet[2] = KNIGHT_PIER_Z;
			hero.yaw = (gfloat) G_PI;
		}
		if (opt_play)
		{
			hero_mode = TRUE;
			hero.look_yaw = 0.61f;
			DisableCursor ();
		}
		if (opt_tour != NULL)
		{
			if (g_mkdir_with_parents (opt_tour, 0755) != 0)
			{
				g_printerr ("game-voxel-world: cannot create %s\n", opt_tour);
				return 1;
			}
			tour = 0;
		}
	}

	while (!grl_window_should_close (window))
	{
		gfloat   delta = (opt_screenshot != NULL || tour >= 0) ? 1.0f / 60.0f : GetFrameTime ();
		gfloat   eye[3];
		gfloat   day;
		GrlColor horizon;
		GrlVector3 cam;
		LrgVoxelRendererStats stats;
		LrgVoxelLightingStats ls;
		const gchar          *shot = NULL;
		g_autofree gchar     *tour_shot = NULL;

		/* the tour: each stop sets its scene on its first frame */
		if (tour >= 0 && tour_frame == 0)
		{
			hero_mode = FALSE;
			hero.first_person = FALSE;
			cycle = FALSE;
			hours = 10.0f;
			switch ((TourStop) tour)
			{
			case TOUR_OVERVIEW:
				view_preset ("overview", NULL, &orbit);
				break;
			case TOUR_HOUSE:
				view_preset ("house", NULL, &orbit);
				break;
			case TOUR_ROCK:
				view_preset ("rock", NULL, &orbit);
				break;
			case TOUR_KNIGHT:
				/* walking toward the cottage, seen from ahead and to the side */
				hero.look_yaw = 0.61f;
				orbit.pitch = 0.55f;
				orbit.distance = 8.0f;
				break;
			case TOUR_DIG:
				/* first person, east of the smooth rock, tunnelling west */
				hero_mode = TRUE;
				hero.first_person = TRUE;
				hero.feet[0] = 43.5f;
				hero.feet[2] = 92.5f;
				hero.feet[1] = MAX (hero_ground (world, hero.feet[0], hero.feet[2]), 0.0f);
				hero.look_yaw = (gfloat) G_PI_2;
				hero.look_pitch = 0.1f;
				break;
			case TOUR_BUILD:
				/* a fresh spot; a gate goes up in front of the knight at dusk */
				hours = 17.6f;
				hero.feet[0] = TOUR_HERO_X + 10.0f;
				hero.feet[2] = TOUR_HERO_Z + 6.0f;
				hero.feet[1] = MAX (hero_ground (world, hero.feet[0], hero.feet[2]), 0.0f);
				hero.yaw = G_PI;
				orbit.yaw = 1.05f;
				orbit.pitch = 0.3f;
				orbit.distance = 12.0f;
				break;
			case TOUR_NIGHT:
				hours = 22.0f;
				view_preset ("house", NULL, &orbit);
				break;
			case TOUR_EXPLOSION:
				view_preset ("explosion", NULL, &orbit);
				blast_frame = frame + 12;
				break;
			case N_TOUR_STOPS:
			default:
				break;
			}
		}

		/* the knight: the player, the tour's script, or standing idle */
		if (hero.ready)
		{
			if (IsKeyPressed (KEY_H) && tour < 0)
			{
				hero_mode = !hero_mode;
				if (hero_mode)
				{
					hero.look_yaw = orbit.yaw;
					DisableCursor ();
				}
				else
				{
					EnableCursor ();
					orbit.target[0] = hero.feet[0];
					orbit.target[1] = hero.feet[1] + 1.0f;
					orbit.target[2] = hero.feet[2];
				}
			}
			if (tour == TOUR_KNIGHT)
				hero_move (&hero, world, 1.0f, 0.0f, FALSE, delta);
			else if (tour == TOUR_DIG)
			{
				/* push into the rock for 60 frames, aiming alternately at
				 * head and foot height so the tunnel is two blocks tall,
				 * then back out into the daylight and look in */
				if (tour_frame < 60)
				{
					hero_move (&hero, world, 0.5f, 0.0f, FALSE, delta);
					hero.look_pitch = ((tour_frame / 6) % 2 == 0) ? 0.0f : 0.42f;
				}
				else
				{
					hero_move (&hero, world, (tour_frame < 88) ? -0.6f : 0.0f, 0.0f, FALSE, delta);
					hero.look_pitch = 0.18f;
				}
			}
			else if (hero_mode && tour < 0)
				hero_input (&hero, world, delta);
			else
				hero_move (&hero, world, 0.0f, 0.0f, FALSE, delta);
			if (tour == TOUR_BUILD && tour_frame % 3 == 0)
			{
				gint cell[4];

				if (tour_build_block (&hero, &ids, (guint) tour_frame / 3, cell))
					lrg_voxel_world_set_voxel (world, cell[0], cell[1], cell[2], (guint16) cell[3]);
			}
		}

		/* time of day: T runs it, N flips between noon and night */
		if (IsKeyPressed (KEY_T))
			cycle = !cycle;
		/* destruction (island): E blasts where the camera looks, F5 / F9
		 * quick-save and roll back through LrgSimStateful */
		if (!stream)
		{
			/* demolition: a pier of the bridge, a charge in front of the
			 * gold wall (the hut behind it is spared), the tower's foot */
			if (demolition)
			{
				gdouble y0 = (gdouble) tower_base ((opt_seed >= 0) ? (guint32) opt_seed : 7);

				if (frame == 20)
					destruction_charge (&ds, 102.0, y0 + 1.5, 41.5, 3.5, 4.0e7);
				if (frame == 45)
					destruction_charge (&ds, 90.5, y0 + 1.5, 45.5, 6.0, 1.5e7);
				if (frame == 70)
					destruction_charge (&ds, (gdouble) TOWER_X - 1.0, y0 + 1.5, (gdouble) TOWER_Z, 4.5, 1.5e8);
				/* the knight hammers the second pier: the swing clip
				 * restarts each blow, the impact lands at its strike */
				if (!hero_mode && frame >= KNIGHT_SWING_FIRST &&
				    frame < KNIGHT_SWING_FIRST + KNIGHT_SWINGS * KNIGHT_SWING_EVERY)
				{
					gint k = (frame - KNIGHT_SWING_FIRST) % KNIGHT_SWING_EVERY;

					if (k == 0)
					{
						lrg_animator_play (hero.animator, "swing");
						lrg_animator_set_time (hero.animator, 0.0f);
					}
					if (k == KNIGHT_HIT_FRAME)
						destruction_blow (&ds, hero.feet, hero.yaw);
					if (k == KNIGHT_SWING_EVERY - 1)
						lrg_animator_play (hero.animator, "idle");
				}
			}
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
		if (hero_mode)
		{
			/* the knight's camera; the sky and lights follow what it looks at */
			hero_eye (&hero, camera, eye, look);
			memcpy (orbit.target, look, sizeof look);
			hero_aim (&hero, world, eye, look);
			if (tour < 0 && IsMouseButtonPressed (MOUSE_BUTTON_LEFT))
				hero_dig (&hero, world);
			if (tour < 0 && IsMouseButtonPressed (MOUSE_BUTTON_RIGHT))
				hero_place (&hero, world);
			if (tour == TOUR_DIG && tour_frame % 6 == 3 && tour_frame < 60)
				hero_dig (&hero, world);
		}
		else
		{
			if (tour < 0)
				orbit_update (&orbit, delta);
			/* the tour's character stops frame the knight */
			if (tour == TOUR_KNIGHT || tour == TOUR_BUILD)
			{
				orbit.target[0] = hero.feet[0];
				orbit.target[1] = hero.feet[1] + ((tour == TOUR_BUILD) ? 1.8f : 1.0f);
				orbit.target[2] = hero.feet[2] - ((tour == TOUR_BUILD) ? 1.5f : 0.0f);
				if (tour == TOUR_KNIGHT)
					orbit.yaw = hero.yaw + 0.75f;
			}
			orbit_apply (&orbit, camera, eye);
		}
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
		if (hero.ready)
			hero_light (&hero, world, hours);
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
		if (hero.ready)
			hero_draw (&hero);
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
			DrawText (demolition ?
			          TextFormat ("demolition: %u voxels down, %u falling pieces, %u cracked",
			                      lrg_voxel_destructible_get_fallen_count (ds.vd),
			                      lrg_voxel_destructible_get_body_count (ds.vd),
			                      lrg_voxel_destructible_get_damaged_count (ds.vd)) :
			          TextFormat ("greedy meshing + AO + surface nets + flood-fill light  falling pieces %u",
			                      ds.debris != NULL ? ds.debris->len : 0u), 24, 70, 18,
			          RAYWHITE);

		/* the knight's HUD: crosshair, block, counts */
		if (hero_mode)
		{
			gint cx = opt_width / 2;
			gint cy = opt_height / 2;

			DrawLine (cx - 10, cy, cx + 10, cy, RAYWHITE);
			DrawLine (cx, cy - 10, cx, cy + 10, RAYWHITE);
			DrawRectangle (12, opt_height - 44, 760, 32, (Color) { 0, 0, 0, 120 });
			DrawText (TextFormat ("block %u: %s   dug %u  placed %u   %s", hero.block + 1,
			                      lrg_voxel_block_registry_get_name (lrg_voxel_world_get_registry (world),
			                                                         hero.blocks[hero.block]),
			                      hero.dug, hero.placed, hero.first_person ? "first person" : "third person"),
			          24, opt_height - 38, 18, RAYWHITE);
		}

		/* a screenshot: the tour's stop is done, or --frames reached */
		if (tour >= 0 && tour_frame + 1 >= tour_stops[tour].frames)
		{
			tour_shot = g_strdup_printf ("%s/voxel-tour-%02d-%s.png", opt_tour, tour + 1, tour_stops[tour].name);
			shot = tour_shot;
		}
		else if (tour < 0 && opt_screenshot != NULL && frame + 1 >= opt_frames)
			shot = opt_screenshot;
		if (shot != NULL)
		{
			Image image;

			rlDrawRenderBatchActive ();
			image = LoadImageFromScreen ();
			if (!ExportImage (image, shot))
				g_printerr ("game-voxel-world: could not write %s\n", shot);
			UnloadImage (image);
			grl_window_end_drawing (window);
			if (tour < 0 || ++tour >= N_TOUR_STOPS)
				break;
			tour_frame = 0;
			frame++;
			continue;
		}
		grl_window_end_drawing (window);
		if (tour >= 0)
			tour_frame++;
		frame++;
	}

	/* workers stop before the world goes; GPU resources before the window */
	hero_clear (&hero);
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
