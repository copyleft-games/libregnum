/* studio-duck.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A feathered duck in a top hat on a pond: as a path-traced still, a still
 * and a short film from the real-time renderer, a pixel art sprite sheet and
 * a GLB, all from one scene.
 *
 * The scene is data (examples/data/studio-duck): shapes, procedural
 * textures, materials, a groom, a water body, a level and a sequence.  This
 * program loads the files, puts them together and hands the world to the
 * renderers.  It makes no geometry, colours or pixels of its own.
 *
 * Everything but --engine and --film works without a window.  Those two draw
 * in a hidden one; without a display run them under build-aux/xrun.sh.
 */

#include <libregnum.h>
#include <raylib.h>
#include <stdio.h>

static gchar    *opt_out = NULL;
static gchar    *opt_size = NULL;
static gchar    *opt_film_size = NULL;
static gint      opt_samples = 128;
static gint      opt_film_samples = 8;
static gdouble   opt_detail = 1.0;
static gboolean  opt_still = FALSE;
static gboolean  opt_engine = FALSE;
static gboolean  opt_film = FALSE;
static gboolean  opt_sprites = FALSE;
static gboolean  opt_glb = FALSE;
static gboolean  opt_license = FALSE;

static GOptionEntry entries[] = {
	{ "out", 'o', 0, G_OPTION_ARG_FILENAME, &opt_out, "Folder for the results (default: current folder)", "DIR" },
	{ "still", 'p', 0, G_OPTION_ARG_NONE, &opt_still, "Path-traced still (duck-still.png)", NULL },
	{ "engine", 'e', 0, G_OPTION_ARG_NONE, &opt_engine, "Still of the real-time renderer (duck-engine.png)", NULL },
	{ "film", 'f', 0, G_OPTION_ARG_NONE, &opt_film, "Four seconds of film (duck-film.gif)", NULL },
	{ "sprites", 'x', 0, G_OPTION_ARG_NONE, &opt_sprites, "Pixel art from 8 sides (duck-sprites.png)", NULL },
	{ "glb", 'g', 0, G_OPTION_ARG_NONE, &opt_glb, "The model (duck.glb)", NULL },
	{ "size", 's', 0, G_OPTION_ARG_STRING, &opt_size, "Size of the stills (default 960x720)", "WxH" },
	{ "samples", 'n', 0, G_OPTION_ARG_INT, &opt_samples, "Samples per pixel of the stills (default 128)", "N" },
	{ "film-size", 0, 0, G_OPTION_ARG_STRING, &opt_film_size, "Size of the film (default 320x240)", "WxH" },
	{ "film-samples", 0, 0, G_OPTION_ARG_INT, &opt_film_samples, "Moments per frame of the film (default 8)", "N" },
	{ "detail", 'd', 0, G_OPTION_ARG_DOUBLE, &opt_detail, "Finer (over 1) or coarser meshes", "FACTOR" },
	{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license and exit", NULL },
	{ NULL }
};

/* The parts: the level's node, the files' name and the size of a mesh cell */
static const struct
{
	const gchar *node;
	const gchar *files;
	gfloat       cell;
} parts[] = {
	{ "Body",      "body",   0.022f },
	{ "Bill",      "bill",   0.006f },
	{ "Left eye",  "eye",    0.003f },
	{ "Right eye", "eye",    0.003f },
	{ "Left lid",  "lid",    0.003f },
	{ "Right lid", "lid",    0.003f },
	{ "Hat",       "hat",    0.005f },
	{ "Ribbon",    "ribbon", 0.0022f }
};

static gchar *
data_path (const gchar *name,
           const gchar *suffix)
{
	static const gchar *const roots[] = { "examples/data/studio-duck", "data/studio-duck" };
	g_autofree gchar *file = g_strconcat (name, suffix, NULL);
	g_autofree gchar *exe = g_file_read_link ("/proc/self/exe", NULL);
	g_autofree gchar *dir = exe != NULL ? g_path_get_dirname (exe) : NULL;
	guint             i;

	for (i = 0; i < G_N_ELEMENTS (roots); i++)
		if (g_file_test (roots[i], G_FILE_TEST_IS_DIR))
			return g_build_filename (roots[i], file, NULL);
	/* beside this binary, in examples/build/<config>/examples */
	return g_build_filename (dir != NULL ? dir : ".", "..", "..", "..", roots[1], file, NULL);
}

/* ==========================================================================
 * The scene
 * ========================================================================== */

/* A part of the duck: its shape, meshed and painted by its texture. */
static LrgMeshData *
make_part (const gchar  *files,
           gfloat        cell,
           GError      **error)
{
	g_autofree gchar                *shape_path = data_path (files, ".shape.yaml");
	g_autofree gchar                *texture_path = data_path (files, ".texture.yaml");
	g_autoptr(LrgSdfShape)           shape = lrg_sdf_shape_new_from_file (shape_path, error);
	g_autoptr(LrgProceduralTexture)  texture = NULL;
	g_autoptr(LrgSdfMesher)          mesher = lrg_sdf_mesher_new ();
	g_autoptr(LrgMeshData)           mesh = NULL;

	if (shape == NULL)
		return NULL;
	texture = lrg_procedural_texture_new_from_file (texture_path, error);
	if (texture == NULL)
		return NULL;
	lrg_sdf_mesher_set_cell_size (mesher, cell / (gfloat) opt_detail);
	lrg_sdf_mesher_set_threads (mesher, 0);
	mesh = lrg_sdf_mesher_build_shape (mesher, shape, error);
	if (mesh == NULL || !lrg_procedural_texture_apply_to_mesh (texture, mesh, 0.0f, TRUE, error))
		return NULL;
	/* fibres, ribs and growth lines are real relief; the body only stores
	 * the length of its feathers there */
	if (g_strcmp0 (files, "body") != 0 &&
	    !lrg_procedural_texture_displace_mesh (texture, mesh, 0.0f, 0.5f, error))
		return NULL;
	return g_steal_pointer (&mesh);
}

static gboolean
build_duck (LrgWorld3D  *world,
            GError     **error)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (parts); i++)
	{
		LrgEntity3D                         *entity = lrg_world3d_find_by_name (world, parts[i].node);
		g_autofree gchar                    *path = data_path (parts[i].files, ".rmat");
		g_autoptr(LrgMeshData)               mesh = make_part (parts[i].files, parts[i].cell, error);
		g_autoptr(LrgMeshRendererComponent)  renderer = NULL;
		g_autoptr(LrgMaterial)               material = NULL;

		if (mesh == NULL)
			return FALSE;
		material = lrg_material_new_from_file (path, NULL, error);
		if (material == NULL)
			return FALSE;
		if (i == 0)
		{
			g_autofree gchar             *groom_path = data_path ("duck", ".rgroom");
			g_autoptr(LrgGroom)           groom = lrg_groom_new_from_file (groom_path, error);
			g_autoptr(LrgGroomCoat)       coat = groom != NULL ? lrg_groom_grow (groom, mesh, error) : NULL;
			g_autoptr(LrgGroomComponent)  feathers = NULL;
			guint                         layer;

			if (coat == NULL)
				return FALSE;
			lrg_groom_coat_tint_skin (coat, mesh);
			feathers = lrg_groom_component_new (coat);
			for (layer = 0; layer < lrg_groom_coat_get_n_layers (coat); layer++)
				g_print ("%s: %u feathers\n", lrg_groom_coat_get_layer_name (coat, layer),
				         lrg_groom_coat_get_n_strands (coat, layer));
			lrg_entity3d_add_component (entity, LRG_COMPONENT (feathers));
		}
		renderer = lrg_mesh_renderer_component_new_mesh_data (mesh);
		lrg_mesh_renderer_component_set_material (renderer, G_OBJECT (material));
		lrg_entity3d_add_component (entity, LRG_COMPONENT (renderer));
	}
	return TRUE;
}

/* The trees and the sky, the sun that belongs to them, and waves. */
static void
add_surroundings (LrgWorld3D *world)
{
	g_autoptr(LrgBackdrop)    backdrop = lrg_backdrop_new (LRG_BACKDROP_SKY_CLOUDY, LRG_BACKDROP_SCENERY_FOREST);
	g_autoptr(LrgEnvironment) environment = NULL;
	LrgEntity3D              *sun = lrg_world3d_find_by_name (world, "Sun");
	LrgEntity3D              *pond = lrg_world3d_find_by_name (world, "Pond");

	g_object_set (backdrop, "time-of-day", 15.9f, "sun-heading", -8.0f, "seed", 4u, NULL);
	environment = lrg_backdrop_create_environment (backdrop, (guint) (4096.0 * MIN (opt_detail, 1.0)));
	lrg_environment_set_resolution (environment, LRG_ENVIRONMENT_MAX_RESOLUTION);
	lrg_world3d_set_environment (world, environment);
	lrg_backdrop_apply_to_light (backdrop, LRG_LIGHT_COMPONENT (
		lrg_entity3d_get_component (sun, LRG_TYPE_LIGHT_COMPONENT)));

	/* a light breeze: more waves than the four a water file can hold */
	lrg_water_surface_generate_waves (lrg_water_component_get_surface (LRG_WATER_COMPONENT (
		lrg_entity3d_get_component (pond, LRG_TYPE_WATER_COMPONENT))), 9, 32, -0.6f, 0.8f, 2.4f, 0.25f, 3.0f, 0.065f, 0.2f);
}

/* ==========================================================================
 * The results
 * ========================================================================== */

static gboolean
render_film (LrgWorld3D        *world,
             LrgFrameRenderer  *pictures,
             gboolean           film,
             const gchar       *name,
             GError           **error)
{
	g_autofree gchar                *sequence_path = data_path ("studio-duck", ".rseq");
	g_autofree gchar                *path = g_build_filename (opt_out, name, NULL);
	g_autoptr(LrgSequence)           sequence = lrg_sequence_new_from_file (sequence_path, error);
	g_autoptr(LrgCinematicRenderer)  cinema = NULL;
	g_autoptr(GrlImage)              image = NULL;
	const gchar                     *size = film ? opt_film_size : opt_size;
	gint                             width = film ? 320 : 960;
	gint                             height = film ? 240 : 720;

	if (sequence == NULL)
		return FALSE;
	if (size != NULL && sscanf (size, "%dx%d", &width, &height) != 2)
	{
		g_set_error (error, G_OPTION_ERROR, G_OPTION_ERROR_BAD_VALUE, "'%s' is not a size", size);
		return FALSE;
	}
	cinema = lrg_cinematic_renderer_new (world, sequence, pictures);
	lrg_cinematic_renderer_set_size (cinema, width, height);
	if (film)
	{
		lrg_cinematic_renderer_set_fps (cinema, 12.0);
		lrg_cinematic_renderer_set_samples (cinema, (guint) MAX (opt_film_samples, 1), 4);
		return lrg_cinematic_renderer_render_file (cinema, path, NULL, error);
	}
	/* the path tracer has its own samples of the lens */
	lrg_cinematic_renderer_set_samples (cinema, 1, LRG_IS_PATH_TRACER_FRAME_RENDERER (pictures) ? 1 :
	                                    (guint) MAX (opt_samples, 1));
	image = lrg_cinematic_renderer_render_still (cinema, 0, error);
	return image != NULL && grl_image_export (image, path);
}

static gboolean
render_path_traced (LrgWorld3D  *world,
                    GError     **error)
{
	g_autoptr(LrgPathTracerFrameRenderer) pictures = lrg_path_tracer_frame_renderer_new (NULL);

	g_object_set (lrg_path_tracer_frame_renderer_get_settings (pictures), "samples", (guint) MAX (opt_samples, 1),
	              "environment-size", 4096u, "denoise-strength", 0.5f, NULL);
	return render_film (world, LRG_FRAME_RENDERER (pictures), FALSE, "duck-still.png", error);
}

static gboolean
render_engine (LrgWorld3D  *world,
               GError     **error)
{
	g_autoptr(LrgWorld3DRenderer)      renderer = lrg_world3d_renderer_new ();
	g_autoptr(LrgWorld3DFrameRenderer) pictures = NULL;
	LrgShadowRenderer                 *shadows = lrg_world3d_renderer_get_shadow_renderer (renderer);
	gboolean                           ok = TRUE;

	lrg_world3d_renderer_set_flags (renderer, lrg_world3d_renderer_get_flags (renderer) | LRG_WORLD3D_RENDER_FLAG_POST);
	lrg_shadow_renderer_set_sun (shadows, 4096, 3, 16.0f, 0.3f);
	lrg_shadow_renderer_set_bias (shadows, 0.008f, 1.5f);
	lrg_world3d_renderer_set_ssao_enabled (renderer, TRUE);
	g_object_set (lrg_world3d_renderer_get_ssao (renderer), "radius", 0.14f, "bias", 0.012f, NULL);
	pictures = lrg_world3d_frame_renderer_new (renderer);
	if (opt_engine)
		ok = render_film (world, LRG_FRAME_RENDERER (pictures), FALSE, "duck-engine.png", error);
	if (ok && opt_film)
		ok = render_film (world, LRG_FRAME_RENDERER (pictures), TRUE, "duck-film.gif", error);
	lrg_world3d_renderer_release (renderer);
	return ok;
}

static gboolean
bake_sprites (LrgEntity3D  *duck,
              GError      **error)
{
	g_autofree gchar          *png = g_build_filename (opt_out, "duck-sprites.png", NULL);
	g_autofree gchar          *file = g_build_filename (opt_out, "duck-sprites.rsprite", NULL);
	g_autoptr(LrgSpriteBaker)  baker = lrg_sprite_baker_new ();
	g_autoptr(LrgSpriteSheet)  sheet = NULL;

	lrg_sprite_baker_set_entity (baker, duck);
	lrg_sprite_baker_set_directions (baker, 8);
	g_object_set (baker, "frame-width", 64u, "frame-height", 64u, "pitch", 25.0f,
	              "view", LRG_SPRITE_BAKER_VIEW_CUSTOM, "palette-size", 12u, NULL);
	sheet = lrg_sprite_baker_bake (baker, "duck", NULL, error);
	return sheet != NULL && lrg_sprite_baker_save (baker, sheet, png, file, error);
}

static gboolean
export_glb (LrgEntity3D  *duck,
            GError      **error)
{
	g_autofree gchar         *path = g_build_filename (opt_out, "duck.glb", NULL);
	g_autoptr(LrgGltfWriter)  writer = lrg_gltf_writer_new ();

	lrg_gltf_writer_add_entity (writer, duck, LRG_GROOM_DETAIL_CARD);
	return lrg_gltf_writer_save (writer, path, error);
}

static gboolean
open_hidden_window (void)
{
	/* raylib aborts when there is no display at all: ask first */
	if (g_getenv ("DISPLAY") == NULL && g_getenv ("WAYLAND_DISPLAY") == NULL)
		return FALSE;
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	InitWindow (64, 64, "studio-duck");
	return IsWindowReady ();
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = g_option_context_new ("- a duck in a top hat, made and shown with libregnum");
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgWorld3D)     world = NULL;
	g_autoptr(LrgLevel)       level = NULL;
	g_autofree gchar         *level_path = data_path ("studio-duck", ".rlevel");
	LrgEntity3D              *duck;
	gboolean                  ok;

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context, "Without --still, --engine, --film, --sprites or --glb it makes them all.");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("studio-duck: %s\n", error->message);
		return 2;
	}
	if (opt_license)
	{
		g_print ("studio-duck - Copyright (C) 2026 Zach Podbielniak\n"
		         "Licensed under the GNU Affero General Public License, version 3 or later.\n");
		return 0;
	}
	if (!opt_still && !opt_engine && !opt_film && !opt_sprites && !opt_glb)
		opt_still = opt_engine = opt_film = opt_sprites = opt_glb = TRUE;
	if (opt_out == NULL)
		opt_out = g_strdup (".");
	opt_detail = CLAMP (opt_detail, 0.1, 4.0);
	SetTraceLogLevel (LOG_WARNING);
	if (g_mkdir_with_parents (opt_out, 0755) != 0)
	{
		g_printerr ("studio-duck: cannot make %s\n", opt_out);
		return 1;
	}
	if ((opt_engine || opt_film) && !open_hidden_window ())
	{
		g_printerr ("studio-duck: --engine and --film need a display; try build-aux/xrun.sh\n");
		return 1;
	}

	ok = lrg_engine_startup (lrg_engine_get_default (), &error);
	world = lrg_world3d_new ();
	if (ok)
		level = lrg_level_load_world3d (level_path, world, &error);
	ok = level != NULL && build_duck (world, &error);
	if (ok)
	{
		add_surroundings (world);
		duck = lrg_world3d_find_by_name (world, "Duck");
		ok = (!opt_sprites || bake_sprites (duck, &error)) &&
		     (!opt_glb || export_glb (duck, &error)) &&
		     (!opt_still || render_path_traced (world, &error)) &&
		     ((!opt_engine && !opt_film) || render_engine (world, &error));
	}
	if (!ok)
		g_printerr ("studio-duck: %s\n", error != NULL ? error->message : "could not write a file");
	g_clear_object (&level);
	g_clear_object (&world);
	if (IsWindowReady ())
		CloseWindow ();
	return ok ? 0 : 1;
}
