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

/* build_world:
 * Terrain, a lake, trees, a house, a smooth rock outcrop and gold. */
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

/* view_preset:
 * Named camera placements for screenshots. */
static gboolean
view_preset (const gchar *name,
             Orbit       *o)
{
	o->target[0] = 64.0f;
	o->target[1] = 14.0f;
	o->target[2] = 64.0f;
	o->spin = FALSE;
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

/* default_blocks_path:
 * The registry next to the working directory, or next to the binary
 * (examples/build/<type>/examples/ -> examples/). */
static gchar *
default_blocks_path (const gchar *argv0)
{
	g_autofree gchar *dir = NULL;

	if (g_file_test (DEFAULT_BLOCKS, G_FILE_TEST_IS_REGULAR))
		return g_strdup (DEFAULT_BLOCKS);
	dir = g_path_get_dirname (argv0);
	return g_build_filename (dir, "..", "..", "..", DEFAULT_BLOCKS, NULL);
}

/* self_test:
 * Builds the world, meshes every chunk, picks a block, saves and reloads
 * the edited chunks, and writes a YAML report into @out_dir. */
static gint
self_test (LrgVoxelWorld *world,
           const Ids     *ids,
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

	text = g_strdup_printf ("chunks: %u\n"
	                        "reloaded-chunks: %u\n"
	                        "opaque-triangles: %" G_GUINT64_FORMAT "\n"
	                        "transparent-triangles: %" G_GUINT64_FORMAT "\n"
	                        "roof-hit: [%d, %d, %d]\n"
	                        "checksum: \"%016" G_GINT64_MODIFIER "x\"\n",
	                        coords->len / 3, reloaded, triangles, transparent,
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
 * main
 * ========================================================================== */

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext)        ctx = NULL;
	g_autoptr(GError)                error = NULL;
	g_autoptr(GrlWindow)             window = NULL;
	g_autoptr(LrgVoxelWorld)         world = NULL;
	g_autoptr(LrgVoxelRenderer)      renderer = NULL;
	g_autoptr(LrgLightSet)           lights = NULL;
	g_autoptr(LrgCamera3D)           camera = NULL;
	g_autoptr(GrlColor)              ambient = NULL;
	g_autoptr(GrlColor)              sun_color = NULL;
	g_autoptr(GrlVector3)            sun_dir = NULL;
	g_autofree gchar                *opt_screenshot = NULL;
	g_autofree gchar                *opt_blocks = NULL;
	g_autofree gchar                *opt_view = NULL;
	gint                             opt_frames = 60;
	gint                             opt_width = 1920;
	gint                             opt_height = 1080;
	gint                             opt_seed = 7;
	gboolean                         opt_license = FALSE;
	gboolean                         opt_unlit = FALSE;
	gboolean                         opt_self_test = FALSE;
	g_autofree gchar                *opt_out = NULL;
	Orbit                            orbit;
	Ids                              ids;
	gint                             frame = 0;

	GOptionEntry entries[] = {
		{ "seed", 0, 0, G_OPTION_ARG_INT, &opt_seed, "Terrain seed (default 7)", "N" },
		{ "view", 'v', 0, G_OPTION_ARG_STRING, &opt_view,
		  "Camera preset: overview, house, rock (default overview)", "NAME" },
		{ "blocks", 'b', 0, G_OPTION_ARG_FILENAME, &opt_blocks,
		  "Block registry YAML (default " DEFAULT_BLOCKS ")", "PATH" },
		{ "unlit", 0, 0, G_OPTION_ARG_NONE, &opt_unlit,
		  "Draw with raylib's default shader and baked face shading", NULL },
		{ "screenshot", 's', 0, G_OPTION_ARG_FILENAME, &opt_screenshot,
		  "Save a PNG after --frames frames and exit", "PATH" },
		{ "frames", 'f', 0, G_OPTION_ARG_INT, &opt_frames,
		  "Frames rendered before --screenshot (default 60)", "N" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &opt_width, "Window width (default 1920)", "PX" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &opt_height, "Window height (default 1080)", "PX" },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &opt_self_test,
		  "Build, mesh, pick, save and reload headless, write a report to --out, and exit", NULL },
		{ "out", 'o', 0, G_OPTION_ARG_FILENAME, &opt_out,
		  "Directory for --self-test output (default .)", "DIR" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Show the license and exit", NULL },
		{ NULL }
	};

	ctx = g_option_context_new ("- a voxel world with libregnum's voxel module");
	g_option_context_add_main_entries (ctx, entries, NULL);
	g_option_context_set_description (ctx,
		"Keys: arrows / right mouse drag orbit, wheel or +/- zoom, Space automatic orbit,\n"
		"Esc quit.\n\n"
		"Examples (from the examples/ directory):\n"
		"  game-voxel-world\n"
		"  game-voxel-world --view house --screenshot house.png --frames 30\n"
		"  game-voxel-world --seed 42 --view rock\n"
		"  game-voxel-world --unlit --screenshot unlit.png\n"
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
	if (opt_blocks == NULL)
		opt_blocks = default_blocks_path (argv[0]);
	if (!view_preset (opt_view, &orbit))
	{
		g_printerr ("game-voxel-world: unknown view '%s'\n", opt_view);
		return 2;
	}
	opt_frames = MAX (opt_frames, 1);

	/* the world: registry from YAML, then the scene */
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
	build_world (world, &ids, (guint32) opt_seed);
	if (opt_self_test)
		return self_test (world, &ids, (opt_out != NULL) ? opt_out : ".");

	/* window, camera, lights */
	SetConfigFlags (FLAG_MSAA_4X_HINT);
	window = grl_window_new (opt_width, opt_height, "libregnum - voxel world");
	grl_window_set_target_fps (window, 60);
	camera = lrg_camera3d_new ();
	lrg_camera3d_set_fovy (camera, 50.0f);
	renderer = lrg_voxel_renderer_new (world);
	lrg_voxel_renderer_set_mesh_budget (renderer, 512);
	lights = lrg_light_set_new ();
	ambient = grl_color_new (72, 80, 104, 255);
	sun_color = grl_color_new (255, 244, 220, 255);
	sun_dir = grl_vector3_new (-0.45f, -0.8f, -0.35f);
	lrg_light_set_set_ambient (lights, ambient);
	lrg_light_set_set_directional (lights, sun_dir, sun_color);
	if (opt_unlit || lrg_light_set_get_shader (lights) == NULL)
		lrg_voxel_mesher_set_face_shading (lrg_voxel_renderer_get_mesher (renderer), TRUE);
	else
		lrg_voxel_renderer_set_shader (renderer, lrg_light_set_get_shader (lights));

	while (!grl_window_should_close (window))
	{
		gfloat delta = (opt_screenshot != NULL) ? 1.0f / 60.0f : GetFrameTime ();
		gfloat eye[3];
		LrgVoxelRendererStats stats;

		orbit_update (&orbit, delta);
		orbit_apply (&orbit, camera, eye);
		lrg_voxel_renderer_update (renderer, eye[0], eye[1], eye[2]);
		lrg_light_set_apply (lights, eye[0], eye[1], eye[2]);

		grl_window_begin_drawing (window);
		ClearBackground ((Color) { 150, 196, 236, 255 });
		lrg_camera_begin (LRG_CAMERA (camera));
		lrg_voxel_renderer_draw (renderer);
		lrg_camera_end (LRG_CAMERA (camera));

		lrg_voxel_renderer_get_stats (renderer, &stats);
		DrawRectangle (12, 12, 470, 64, (Color) { 0, 0, 0, 120 });
		DrawText (TextFormat ("chunks %u  triangles %llu  drawn %u  culled %u", stats.chunks,
		                      (unsigned long long) stats.triangles, stats.drawn, stats.culled),
		          24, 22, 18, RAYWHITE);
		DrawText ("greedy meshing + ambient occlusion + surface nets", 24, 46, 18, RAYWHITE);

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

	/* GPU resources go before the window closes */
	lrg_voxel_renderer_release_gpu (renderer);
	g_clear_object (&renderer);
	g_clear_object (&lights);
	return 0;
}
