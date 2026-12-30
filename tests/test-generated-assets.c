/* test-generated-assets.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A level that names things that are made, not drawn: shapes, procedural
 * textures, a groom, a sky and a sculpt.  Loading it, with no other code,
 * gives a world with all of them; no window is needed.
 */

#include <glib/gstdio.h>
#include <math.h>
#include <raylib.h>
#include <string.h>

#include <libregnum.h>

typedef struct
{
	gchar *directory;
} Fixture;

static const gchar level_text[] =
	"type: level\n"
	"name: made\n"
	"default_view: 3d\n"
	"environment:\n"
	"  sky: {source: equirect, path: noon.backdrop.yaml}\n"
	"nodes:\n"
	"  - name: Sun\n"
	"    visual: {kind: light, params: {light_type: directional}}\n"
	"  - name: Ball\n"
	"    visual: {kind: mesh_asset, asset: ball.mesh.yaml, material: bark.texture.yaml}\n"
	"    components:\n"
	"      - type: groom3d\n"
	"        props: {groom-path: fur.rgroom, tint-skin: true}\n"
	"  - name: Plain\n"
	"    visual: {kind: mesh_asset, asset: ball.shape.yaml}\n"
	"  - name: Clay\n"
	"    visual: {kind: mesh_asset, asset: clay.rmesh}\n"
	"  - name: Live\n"
	"    visual: {kind: mesh_asset, asset: ball.shape.yaml}\n"
	"    components:\n"
	"      - type: sculpt3d\n"
	"        props: {sculpt-path: clay.rmesh, collider-interval: 1.0}\n";

static void
write_file (Fixture     *fixture,
            const gchar *name,
            const gchar *text)
{
	g_autofree gchar *path = g_build_filename (fixture->directory, name, NULL);

	g_assert_true (g_file_set_contents (path, text, -1, NULL));
}

static gchar *
path_of (Fixture     *fixture,
         const gchar *name)
{
	return g_build_filename (fixture->directory, name, NULL);
}

static void
set_up (Fixture       *fixture,
        gconstpointer  data)
{
	g_autoptr(LrgProceduralTexture) bark = lrg_procedural_texture_new_preset (LRG_PROCEDURAL_PRESET_FELT);
	g_autofree gchar               *bark_path = NULL;

	fixture->directory = g_dir_make_tmp ("lrg-made-XXXXXX", NULL);
	write_file (fixture, "made.rlevel", level_text);
	write_file (fixture, "noon.backdrop.yaml", "sky: clear\nscenery: meadow\ntime-of-day: 12\nimage-width: 64\nlight: Sun\n");
	write_file (fixture, "ball.shape.yaml", "version: 1\nshape: {type: sphere, radius: 0.5}\n");
	write_file (fixture, "ball.mesh.yaml", "shape: ball.shape.yaml\ncell-size: 0.05\ntexture: bark.texture.yaml\n"
	            "displace: 0.1\nscale: 2\n");
	write_file (fixture, "fur.rgroom", "type: groom\nname: fur\nlayers:\n"
	            "  - {name: fur, kind: hair, density: 40, length: 0.1}\n");
	bark_path = path_of (fixture, "bark.texture.yaml");
	g_assert_true (lrg_procedural_texture_save_to_file (bark, bark_path, NULL));
}

static void
tear_down (Fixture       *fixture,
           gconstpointer  data)
{
	g_autoptr(GDir) dir = g_dir_open (fixture->directory, 0, NULL);
	const gchar    *name;

	while ((name = g_dir_read_name (dir)) != NULL)
	{
		g_autofree gchar *path = path_of (fixture, name);

		g_remove (path);
	}
	g_rmdir (fixture->directory);
	g_free (fixture->directory);
}

/* A dented ball, saved. */
static void
save_clay (Fixture *fixture)
{
	g_autofree gchar         *shape = path_of (fixture, "ball.shape.yaml");
	g_autofree gchar         *path = path_of (fixture, "clay.rmesh");
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_recipe_load_mesh (shape, NULL);
	g_autoptr(LrgMeshSculpt)  sculpt = lrg_mesh_sculpt_new (mesh, NULL);
	g_autoptr(GBytes)         bytes = NULL;

	lrg_mesh_sculpt_set_brush (sculpt, LRG_SCULPT_BRUSH_GRAB);
	lrg_mesh_sculpt_set_radius (sculpt, 0.3f);
	lrg_mesh_sculpt_set_strength (sculpt, 1.0f);
	lrg_mesh_sculpt_apply (sculpt, (const gfloat[3]) { 0, 0.5f, 0 }, (const gfloat[3]) { 0, 0.4f, 0 });
	bytes = lrg_mesh_sculpt_save (sculpt, NULL);
	g_assert_true (g_file_set_contents (path, g_bytes_get_data (bytes, NULL), (gssize) g_bytes_get_size (bytes), NULL));
}

static const LrgMeshData *
mesh_of (LrgWorld3D  *world,
         const gchar *name)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);

	g_assert_nonnull (entity);
	return lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (
		lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT)));
}

static gfloat
top_of (const LrgMeshData *mesh)
{
	gfloat min[3];
	gfloat max[3];

	g_assert_true (lrg_mesh_data_get_bounds (mesh, min, max));
	return max[1];
}

/* Flat sides need few triangles, and stay where they were. */
static void
test_simplify (Fixture       *fixture,
               gconstpointer  data)
{
	g_autofree gchar       *shape = path_of (fixture, "box.shape.yaml");
	g_autofree gchar       *all = path_of (fixture, "all.mesh.yaml");
	g_autofree gchar       *few = path_of (fixture, "few.mesh.yaml");
	g_autoptr(LrgMeshData)  fine = NULL;
	g_autoptr(LrgMeshData)  coarse = NULL;
	g_autoptr(GError)       error = NULL;
	gfloat                  a[6], b[6];
	guint                   k;

	g_assert_true (g_file_set_contents (shape, "version: 1\nshape: {type: box, size: [1, 0.5, 2], round: 0.1}\n", -1, NULL));
	g_assert_true (g_file_set_contents (all, "shape: box.shape.yaml\ncell-size: 0.04\n", -1, NULL));
	g_assert_true (g_file_set_contents (few, "shape: box.shape.yaml\ncell-size: 0.04\nsimplify: 0.002\n", -1, NULL));
	fine = lrg_mesh_recipe_load_mesh (all, &error);
	g_assert_no_error (error);
	coarse = lrg_mesh_recipe_load_mesh (few, &error);
	g_assert_no_error (error);
	g_test_message ("%u triangles, simplified %u", lrg_mesh_data_get_n_triangles (fine),
	                lrg_mesh_data_get_n_triangles (coarse));
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (coarse), >, 12);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (coarse) * 3, <, lrg_mesh_data_get_n_triangles (fine));
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (coarse), <, lrg_mesh_data_get_n_vertices (fine));
	g_assert_nonnull (lrg_mesh_data_get_normals (coarse, NULL));
	g_assert_true (lrg_mesh_data_get_bounds (fine, a, a + 3));
	g_assert_true (lrg_mesh_data_get_bounds (coarse, b, b + 3));
	for (k = 0; k < 6; k++)
		g_assert_cmpfloat_with_epsilon (a[k], b[k], 0.005f);
}

/* How many degrees the shading of an edge longer than @from is off an even bend, at most. */
static gdouble
worst_shading (LrgMeshData *mesh,
               gdouble      from)
{
	const gfloat  *p = lrg_mesh_data_get_positions (mesh, NULL);
	const gfloat  *n = lrg_mesh_data_get_normals (mesh, NULL);
	gsize          count = 0;
	const guint32 *index = lrg_mesh_data_get_indices (mesh, &count);
	gdouble        worst = 0.0;
	gsize          i;
	guint          k;

	for (i = 0; i < count; i++)
	{
		const gsize a = index[i], b = index[i % 3 == 2 ? i - 2 : i + 1];
		gdouble     off = 0.0, length = 0.0;

		for (k = 0; k < 3; k++)
		{
			const gdouble e = (gdouble) p[b * 3 + k] - p[a * 3 + k];

			off += 0.5 * e * ((gdouble) n[a * 3 + k] + n[b * 3 + k]);
			length += e * e;
		}
		if (length > from * from)
			worst = MAX (worst, fabs (off) / sqrt (length));
	}
	return asin (MIN (worst, 1.0)) * 180.0 / G_PI;
}

/* The rim of a rounded box does not shade its sides, for more triangles. */
static void
test_simplify_shading (Fixture       *fixture,
                       gconstpointer  data)
{
	g_autofree gchar       *few = path_of (fixture, "few.mesh.yaml");
	g_autofree gchar       *even = path_of (fixture, "even.mesh.yaml");
	g_autoptr(LrgMeshData)  coarse = NULL;
	g_autoptr(LrgMeshData)  shaded = NULL;
	g_autoptr(GError)       error = NULL;

	write_file (fixture, "box.shape.yaml", "version: 1\nshape: {type: box, size: [1, 0.5, 2], round: 0.1}\n");
	write_file (fixture, "few.mesh.yaml", "shape: box.shape.yaml\ncell-size: 0.04\nsimplify: 0.002\n");
	write_file (fixture, "even.mesh.yaml", "shape: box.shape.yaml\ncell-size: 0.04\nsimplify: 0.002\nsimplify-shading: 2\n");
	coarse = lrg_mesh_recipe_load_mesh (few, &error);
	g_assert_no_error (error);
	shaded = lrg_mesh_recipe_load_mesh (even, &error);
	g_assert_no_error (error);
	g_test_message ("%u triangles off by %.1f degrees, %u by %.1f", lrg_mesh_data_get_n_triangles (coarse), worst_shading (coarse, 0.1),
	                lrg_mesh_data_get_n_triangles (shaded), worst_shading (shaded, 0.1));
	g_assert_cmpfloat (worst_shading (coarse, 0.1), >, 5.0);
	/* what was off in the fine mesh, at the rim, may stay so */
	g_assert_cmpfloat (worst_shading (shaded, 0.1), <, 4.0);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (shaded), <, 6u * lrg_mesh_data_get_n_triangles (coarse));
}

static void
test_level (Fixture       *fixture,
            gconstpointer  data)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	g_autoptr(LrgLevel)   level = NULL;
	g_autoptr(GError)     error = NULL;
	g_autofree gchar     *path = path_of (fixture, "made.rlevel");
	LrgEnvironment       *environment;
	LrgLight3DDesc        sun;
	LrgGroomCoat         *coat;
	LrgEntity3D          *entity;
	GObject              *material;

	save_clay (fixture);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), &error));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);

	/* the sky is painted, and the light is its sun: high at noon */
	environment = lrg_world3d_get_environment (world);
	g_assert_nonnull (environment);
	g_assert_nonnull (lrg_environment_get_equirect (environment));
	g_assert_cmpuint (lrg_hdr_image_get_width (lrg_environment_get_equirect (environment)), ==, 64);
	lrg_light_component_fill_desc (LRG_LIGHT_COMPONENT (lrg_entity3d_get_component (
		lrg_world3d_find_by_name (world, "Sun"), LRG_TYPE_LIGHT_COMPONENT)), &sun);
	g_assert_cmpfloat (sun.direction[1], <, -0.6f);

	/* the shape, twice as large, coloured, with relief and hair */
	g_assert_nonnull (mesh_of (world, "Ball"));
	g_assert_cmpfloat_with_epsilon (top_of (mesh_of (world, "Ball")), 1.0f, 0.1);
	g_assert_true (lrg_mesh_data_has_attribute (mesh_of (world, "Ball"), LRG_MESH_ATTRIBUTE_COLOR));
	entity = lrg_world3d_find_by_name (world, "Ball");
	coat = lrg_groom_component_get_coat (LRG_GROOM_COMPONENT (lrg_entity3d_get_component (entity,
	                                                                                      LRG_TYPE_GROOM_COMPONENT)));
	g_assert_nonnull (coat);
	g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 0), >, 100);

	/* the texture as a material with maps */
	material = lrg_mesh_renderer_component_get_material (LRG_MESH_RENDERER_COMPONENT (
		lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT)));
	g_assert_true (LRG_IS_MATERIAL (material));
	g_assert_nonnull (lrg_material_get_texture_ref (LRG_MATERIAL (material), LRG_MATERIAL_SLOT_ALBEDO));

	/* a shape alone, a sculpt that is only shown, and one that goes on */
	g_assert_cmpfloat_with_epsilon (top_of (mesh_of (world, "Plain")), 0.5f, 0.01);
	g_assert_cmpfloat_with_epsilon (top_of (mesh_of (world, "Clay")), 0.9f, 0.01);
	g_assert_nonnull (lrg_mesh_data_get_normals (mesh_of (world, "Clay"), NULL));
	lrg_world3d_step (world, 0.05f);
	g_assert_cmpfloat_with_epsilon (top_of (mesh_of (world, "Live")), 0.9f, 0.01);
	entity = lrg_world3d_find_by_name (world, "Live");
	g_assert_true (lrg_sculpt_component_dent (LRG_SCULPT_COMPONENT (lrg_entity3d_get_component (entity,
		LRG_TYPE_SCULPT_COMPONENT)), (const gfloat[3]) { 0, 0.9f, 0 }, (const gfloat[3]) { 0, -1, 0 }, 0.3f, 0.3f));
	g_assert_cmpfloat (top_of (mesh_of (world, "Live")), <, 0.75f);

	/* a level named relative to where the game runs finds its files too */
	{
		g_autoptr(LrgWorld3D) near_world = lrg_world3d_new ();
		g_autoptr(LrgLevel)   near_level = NULL;
		g_autofree gchar     *before = g_get_current_dir ();
		g_autofree gchar     *parent = g_path_get_dirname (fixture->directory);
		g_autofree gchar     *folder = g_path_get_basename (fixture->directory);
		g_autofree gchar     *relative = g_build_filename (folder, "made.rlevel", NULL);

		g_assert_cmpint (g_chdir (parent), ==, 0);
		near_level = lrg_level_load_world3d (relative, near_world, &error);
		g_assert_cmpint (g_chdir (before), ==, 0);
		g_assert_no_error (error);
		material = lrg_mesh_renderer_component_get_material (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (
			lrg_world3d_find_by_name (near_world, "Ball"), LRG_TYPE_MESH_RENDERER_COMPONENT)));
		g_assert_true (LRG_IS_MATERIAL (material));
	}
	lrg_engine_shutdown (lrg_engine_get_default ());
}

static void
test_recipe (Fixture       *fixture,
             gconstpointer  data)
{
	static const gchar *const bad[] = { "shape: 3x\nmesh: a", "cells: 1", "cell-size: -1", "scale: 0", "- a", NULL };
	g_autoptr(LrgMeshRecipe) recipe = lrg_mesh_recipe_new ();
	g_autoptr(LrgMeshRecipe) again = NULL;
	g_autoptr(LrgMeshData)   mesh = NULL;
	g_autoptr(LrgMeshData)   coarse = NULL;
	g_autoptr(GError)        error = NULL;
	g_autofree gchar        *path = path_of (fixture, "again.mesh.yaml");
	g_autofree gchar        *loop = path_of (fixture, "loop.mesh.yaml");
	guint                    i;

	g_assert_true (lrg_mesh_recipe_is_mesh_file ("a/B.Shape.YAML"));
	g_assert_false (lrg_mesh_recipe_is_mesh_file ("a/b.yaml"));
	g_assert_false (lrg_mesh_recipe_is_mesh_file (NULL));
	g_assert_null (lrg_mesh_recipe_build (recipe, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING);
	g_clear_error (&error);

	g_object_set (recipe, "shape", "ball.shape.yaml", "sharp", TRUE, "subdivide", 1, "smooth", 2, NULL);
	g_assert_true (lrg_mesh_recipe_save_to_file (recipe, path, &error));
	again = lrg_mesh_recipe_new_from_file (path, &error);
	g_assert_no_error (error);
	mesh = lrg_mesh_recipe_build (again, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat_with_epsilon (top_of (mesh), 0.5f, 0.02);
	lrg_mesh_recipe_set_quality (0.25f);
	coarse = lrg_mesh_recipe_build (again, &error);
	lrg_mesh_recipe_set_quality (1.0f);
	g_assert_cmpfloat (lrg_mesh_recipe_get_quality (), ==, 1.0f);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (coarse), <, lrg_mesh_data_get_n_vertices (mesh) / 8);

	for (i = 0; bad[i] != NULL; i++)
	{
		g_autoptr(LrgMeshRecipe) wrong = lrg_mesh_recipe_new_from_data (bad[i], -1, fixture->directory, &error);

		if (wrong != NULL)
			g_assert_null (lrg_mesh_recipe_build (wrong, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
	}
	/* the second time it is only copied, until a file changes */
	{
		g_autoptr(GTimer)      timer = g_timer_new ();
		g_autoptr(LrgMeshData) first = lrg_mesh_recipe_load_mesh (path, &error);
		g_autoptr(LrgMeshData) second = NULL;
		g_autoptr(LrgMeshData) third = NULL;
		gdouble                made;
		gdouble                copied = G_MAXDOUBLE;

		g_assert_no_error (error);
		made = g_timer_elapsed (timer, NULL);
		for (i = 0; i < 5; i++)
		{
			g_clear_pointer (&second, lrg_mesh_data_free);
			g_timer_start (timer);
			second = lrg_mesh_recipe_load_mesh (path, &error);
			copied = MIN (copied, g_timer_elapsed (timer, NULL));
		}
		g_test_message ("made in %.1f ms, copied in %.2f ms", made * 1000.0, copied * 1000.0);
		g_assert_cmpfloat (copied, <, made / 4.0);
		g_assert_cmpuint (lrg_mesh_data_get_n_vertices (first), ==, lrg_mesh_data_get_n_vertices (second));
		g_assert_true (lrg_mesh_data_edit_positions (second) != lrg_mesh_data_edit_positions (first));

		/* the shape it names, not the recipe */
		write_file (fixture, "ball.shape.yaml", "version: 1\nshape: { type: sphere, radius: 0.75 }\n");
		third = lrg_mesh_recipe_load_mesh (path, &error);
		g_assert_no_error (error);
		g_assert_cmpfloat_with_epsilon (top_of (third), 0.75f, 0.02);
		/* and the quality counts */
		lrg_mesh_recipe_set_quality (0.25f);
		g_clear_pointer (&coarse, lrg_mesh_data_free);
		coarse = lrg_mesh_recipe_load_mesh (path, &error);
		lrg_mesh_recipe_set_quality (1.0f);
		g_assert_cmpuint (lrg_mesh_data_get_n_vertices (coarse), <, lrg_mesh_data_get_n_vertices (third) / 8);
		lrg_mesh_recipe_forget_meshes ();
	}
	/* a file that names itself ends */
	write_file (fixture, "loop.mesh.yaml", "mesh: loop.mesh.yaml\n");
	g_assert_null (lrg_mesh_recipe_load_mesh (loop, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT);
}

/* bricks of one size on every side of a box */
static void
test_uv_size (Fixture       *fixture,
              gconstpointer  data)
{
	g_autofree gchar       *shape = path_of (fixture, "wall.shape.yaml");
	g_autofree gchar       *mesh = path_of (fixture, "wall.mesh.yaml");
	g_autoptr(LrgMeshData)  made = NULL;
	g_autoptr(GError)       error = NULL;
	const gfloat           *p, *uv;
	const guint32          *index;
	gsize                   n, i;
	guint                   k, flat = 0;

	g_assert_true (g_file_set_contents (shape, "version: 1\nshape: {type: box, size: [4, 2, 1], round: 0.02}\n", -1, NULL));
	g_assert_true (g_file_set_contents (mesh, "shape: wall.shape.yaml\ncell-size: 0.1\nuv-size: 2\n", -1, NULL));
	made = lrg_mesh_recipe_load_mesh (mesh, &error);
	g_assert_no_error (error);
	p = lrg_mesh_data_get_vertices (made, NULL);
	uv = lrg_mesh_data_get_uvs (made, NULL);
	index = lrg_mesh_data_get_indices (made, &n);
	g_assert_nonnull (uv);
	for (i = 0; i + 2 < n; i += 3)
		for (k = 0; k < 3; k++)
		{
			guint  a = index[i + k], b = index[i + (k + 1) % 3];
			gfloat d[3] = { p[b * 3] - p[a * 3], p[b * 3 + 1] - p[a * 3 + 1], p[b * 3 + 2] - p[a * 3 + 2] };
			gfloat far = sqrtf (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
			gfloat on = hypotf (uv[b * 2] - uv[a * 2], uv[b * 2 + 1] - uv[a * 2 + 1]);

			/* never stretched over more than its size, exact on the flat sides */
			g_assert_cmpfloat (on, <=, far / 2.0f + 1e-3f);
			flat += fabsf (on - far / 2.0f) < 1e-3f;
		}
	g_assert_cmpuint (flat * 10, >, n * 7);
}

/* A picture that repeats takes nothing from a mesh: materials, colours and
 * the numbers of the texture stay. */
static void
test_uv_size_keeps (Fixture       *fixture,
                    gconstpointer  data)
{
	static const gchar *const recipes[2] = { "shape: two.shape.yaml\ncell-size: 0.1\ntexture: bark.texture.yaml\n",
	                                         "shape: two.shape.yaml\ncell-size: 0.1\ntexture: bark.texture.yaml\n"
	                                         "uv-size: 1\n" };
	LrgMeshData           *mesh[2] = { NULL, NULL };
	g_autoptr(GError)      error = NULL;
	const gfloat          *p, *q;
	const guint32         *a, *b;
	gsize                  n, m, i;
	guint                  k;

	write_file (fixture, "two.shape.yaml", "version: 1\nshape: {type: union, children: ["
	            "{type: sphere, radius: 0.5, material_slot: 0}, "
	            "{type: sphere, radius: 0.5, location: [2, 0, 0], material_slot: 1}]}\n");
	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgMeshRecipe) recipe = lrg_mesh_recipe_new_from_data (recipes[k], -1, fixture->directory, &error);

		g_assert_no_error (error);
		mesh[k] = lrg_mesh_recipe_build (recipe, &error);
		g_assert_no_error (error);
	}
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (mesh[0]), ==, 2);
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (mesh[1]), ==, 2);
	g_assert_cmpuint (lrg_mesh_data_get_n_material_slots (mesh[1]), ==, lrg_mesh_data_get_n_material_slots (mesh[0]));
	for (k = 0; k < 2; k++)
	{
		guint slot[2];
		gsize first[2], count[2];

		lrg_mesh_data_get_submesh (mesh[0], k, NULL, &slot[0], &first[0], &count[0]);
		lrg_mesh_data_get_submesh (mesh[1], k, NULL, &slot[1], &first[1], &count[1]);
		g_assert_cmpuint (slot[0], ==, slot[1]);
		g_assert_cmpuint (first[0], ==, first[1]);
		g_assert_cmpuint (count[0], ==, count[1]);
	}
	g_assert_nonnull (lrg_mesh_data_get_uvs (mesh[1], NULL));
	g_assert_nonnull (lrg_mesh_data_get_layer (mesh[1], "roughness", NULL, NULL));

	/* the same corners in the same order, with the same colours */
	a = lrg_mesh_data_get_indices (mesh[0], &n);
	b = lrg_mesh_data_get_indices (mesh[1], &m);
	g_assert_cmpuint (n, ==, m);
	for (k = 0; k < 3; k++)
	{
		const guint width = k == 2 ? 4 : 3;

		p = k == 0 ? lrg_mesh_data_get_positions (mesh[0], NULL)
		  : k == 1 ? lrg_mesh_data_get_normals (mesh[0], NULL) : lrg_mesh_data_get_colors (mesh[0], NULL);
		q = k == 0 ? lrg_mesh_data_get_positions (mesh[1], NULL)
		  : k == 1 ? lrg_mesh_data_get_normals (mesh[1], NULL) : lrg_mesh_data_get_colors (mesh[1], NULL);
		for (i = 0; i < n; i++)
			g_assert_cmpmem (p + (gsize) a[i] * width, width * sizeof (gfloat), q + (gsize) b[i] * width, width * sizeof (gfloat));
	}
	lrg_mesh_data_free (mesh[0]);
	lrg_mesh_data_free (mesh[1]);
}

/* Lowest and highest distance from the middle of a bumpy ball, and the largest
 * angle between its normals and those its triangles give, in degrees. */
static void
measure_relief (Fixture     *fixture,
                const gchar *keys,
                gfloat      *low,
                gfloat      *high,
                gfloat      *bend)
{
	g_autofree gchar         *text = g_strconcat ("shape: ball.shape.yaml\ncell-size: 0.03\ntexture: stone.texture.yaml\n",
	                                              keys, NULL);
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgMeshRecipe)  recipe = lrg_mesh_recipe_new_from_data (text, -1, fixture->directory, &error);
	g_autoptr(LrgMeshData)    mesh = NULL;
	g_autoptr(LrgMeshData)    again = NULL;
	const gfloat             *p, *n, *m;
	guint                     i;

	g_assert_no_error (error);
	mesh = lrg_mesh_recipe_build (recipe, &error);
	g_assert_no_error (error);
	again = lrg_mesh_data_copy (mesh);
	lrg_mesh_data_compute_normals (again, 180.0f);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (again), ==, lrg_mesh_data_get_n_vertices (mesh));
	p = lrg_mesh_data_get_positions (mesh, NULL);
	n = lrg_mesh_data_get_normals (mesh, NULL);
	m = lrg_mesh_data_get_normals (again, NULL);
	*low = G_MAXFLOAT;
	*high = *bend = 0.0f;
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++, p += 3, n += 3, m += 3)
	{
		gfloat far = sqrtf (p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);

		*low = MIN (*low, far);
		*high = MAX (*high, far);
		*bend = MAX (*bend, acosf (CLAMP (n[0] * m[0] + n[1] * m[1] + n[2] * m[2], -1.0f, 1.0f)) * 57.29578f);
	}
	g_test_message ("%s: %g to %g, normals off by %g degrees", keys, *low, *high, *bend);
}

/* displace is the strength of the relief, displace-midlevel what stays, and
 * the light falls on the new shape. */
static void
test_displace (Fixture       *fixture,
               gconstpointer  data)
{
	g_autoptr(LrgProceduralTexture) stone = lrg_procedural_texture_new_preset (LRG_PROCEDURAL_PRESET_STONE);
	g_autoptr(LrgMeshRecipe)        recipe = lrg_mesh_recipe_new ();
	g_autoptr(LrgMeshData)          box = NULL;
	g_autoptr(GError)               error = NULL;
	g_autofree gchar               *path = path_of (fixture, "stone.texture.yaml");
	g_autofree gchar               *file = path_of (fixture, "box.mesh.yaml");
	const gfloat                   *p, *n;
	gfloat                          low[2], high[2], whole, bend, midlevel;
	guint                           i, j, hard = 0;

	g_object_get (recipe, "displace-midlevel", &midlevel, NULL);
	g_assert_cmpfloat (midlevel, ==, 0.5f);

	lrg_procedural_texture_set_height_scale (stone, 0.1f);
	g_assert_true (lrg_procedural_texture_save_to_file (stone, path, NULL));
	measure_relief (fixture, "displace: 1", &low[0], &high[0], &bend);
	g_assert_cmpfloat (bend, <, 1.0f);
	whole = high[0] - low[0];
	g_assert_cmpfloat (whole, >, 0.03f);
	/* in and out from where the surface was */
	g_assert_cmpfloat (low[0], <, 0.495f);
	g_assert_cmpfloat (high[0], >, 0.505f);

	measure_relief (fixture, "displace: 0", &low[0], &high[0], &bend);
	g_assert_cmpfloat (high[0] - low[0], <, 0.002f);
	measure_relief (fixture, "displace: 0.5", &low[0], &high[0], &bend);
	g_assert_cmpfloat_with_epsilon (high[0] - low[0], whole * 0.5f, whole * 0.02f);
	measure_relief (fixture, "displace: 2", &low[0], &high[0], &bend);
	g_assert_cmpfloat_with_epsilon (high[0] - low[0], whole * 2.0f, whole * 0.04f);
	g_assert_cmpfloat (bend, <, 1.0f);
	/* what was a hill is a pit */
	measure_relief (fixture, "displace: -2", &low[1], &high[1], &bend);
	g_assert_cmpfloat_with_epsilon (high[1] - 0.5f, 0.5f - low[0], whole * 0.04f);
	/* the midlevel moves everything, and leaves the relief as deep */
	measure_relief (fixture, "displace: 1\ndisplace-midlevel: 0", &low[1], &high[1], &bend);
	g_assert_cmpfloat (low[1], >, 0.499f);
	g_assert_cmpfloat_with_epsilon (high[1] - low[1], whole, whole * 0.03f);

	/* the edges of a box stay hard */
	write_file (fixture, "box.shape.yaml", "version: 1\nshape: {type: box, size: [1, 1, 1]}\n");
	g_object_set (recipe, "shape", "box.shape.yaml", "texture", "stone.texture.yaml", "cell-size", 0.05f, "sharp", TRUE,
	              "crease", 40.0f, "displace", 0.1f, NULL);
	g_assert_true (lrg_mesh_recipe_save_to_file (recipe, file, &error));
	box = lrg_mesh_recipe_load_mesh (file, &error);
	g_assert_no_error (error);
	p = lrg_mesh_data_get_positions (box, NULL);
	n = lrg_mesh_data_get_normals (box, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (box); i++)
		for (j = i + 1; j < lrg_mesh_data_get_n_vertices (box); j++)
			if (memcmp (p + i * 3, p + j * 3, 3 * sizeof (gfloat)) == 0 &&
			    n[i * 3] * n[j * 3] + n[i * 3 + 1] * n[j * 3 + 1] + n[i * 3 + 2] * n[j * 3 + 2] < 0.3f)
				hard++;
	g_assert_cmpuint (hard, >, 100);
}

/* A few words must not fill the memory. */
static void
test_subdivide_limit (Fixture       *fixture,
                      gconstpointer  data)
{
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgMeshRecipe) recipe = lrg_mesh_recipe_new_from_data ("shape: ball.shape.yaml\nsubdivide: 6\n", -1,
	                                                                 fixture->directory, &error);

	g_assert_no_error (error);
	g_assert_null (lrg_mesh_recipe_build (recipe, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT);
	g_test_message ("%s", error->message);
}

static void
test_backdrop (Fixture       *fixture,
               gconstpointer  data)
{
	g_autoptr(LrgBackdrop) backdrop = lrg_backdrop_new (LRG_BACKDROP_SKY_SUNSET, LRG_BACKDROP_SCENERY_CITY);
	g_autoptr(LrgBackdrop) again = NULL;
	g_autoptr(GError)      error = NULL;
	g_autofree gchar      *path = path_of (fixture, "city.backdrop.yaml");
	g_autofree gchar      *light = NULL;
	guint                  width;

	g_object_set (backdrop, "haze", 0.7f, "seed", 9u, "image-width", 512, "light", "Moon", NULL);
	g_assert_true (lrg_backdrop_save_to_file (backdrop, path, &error));
	again = lrg_backdrop_new_from_file (path, &error);
	g_assert_no_error (error);
	g_assert_cmpint (lrg_backdrop_get_sky (again), ==, LRG_BACKDROP_SKY_SUNSET);
	g_assert_cmpfloat (lrg_backdrop_get_haze (again), ==, 0.7f);
	g_object_get (again, "image-width", &width, "light", &light, NULL);
	g_assert_cmpuint (width, ==, 512);
	g_assert_cmpstr (light, ==, "Moon");
	g_assert_null (lrg_backdrop_new_from_data ("sky: green", -1, &error));
	g_assert_error (error, LRG_ENVIRONMENT_ERROR, LRG_ENVIRONMENT_ERROR_PARSE);
}

/* The renderers that load a model by name take these files too. */
static void
test_model (Fixture       *fixture,
            gconstpointer  data)
{
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	const gchar                  *display = g_getenv ("DISPLAY");

	if (display == NULL || *display == '\0' || g_getenv ("WAYLAND_DISPLAY") != NULL)
	{
		g_test_skip ("needs the isolated X display (xrun.sh)");
		return;
	}
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	InitWindow (64, 64, "test-generated-assets");
	renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_base_dir (renderer, fixture->directory);
	g_assert_nonnull (lrg_world3d_renderer_get_model (renderer, "ball.mesh.yaml"));
	{
		g_autoptr(LrgAssetManager) manager = lrg_asset_manager_new ();
		g_autofree gchar          *path = path_of (fixture, "ball.shape.yaml");

		g_assert_nonnull (lrg_asset_manager_load_model (manager, path, NULL));
	}
	lrg_world3d_renderer_release (renderer);
	g_clear_object (&renderer);
	CloseWindow ();
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add ("/generated-assets/level", Fixture, NULL, set_up, test_level, tear_down);
	g_test_add ("/generated-assets/recipe", Fixture, NULL, set_up, test_recipe, tear_down);
	g_test_add ("/generated-assets/simplify", Fixture, NULL, set_up, test_simplify, tear_down);
	g_test_add ("/generated-assets/simplify-shading", Fixture, NULL, set_up, test_simplify_shading, tear_down);
	g_test_add ("/generated-assets/uv-size", Fixture, NULL, set_up, test_uv_size, tear_down);
	g_test_add ("/generated-assets/uv-size-keeps", Fixture, NULL, set_up, test_uv_size_keeps, tear_down);
	g_test_add ("/generated-assets/displace", Fixture, NULL, set_up, test_displace, tear_down);
	g_test_add ("/generated-assets/subdivide-limit", Fixture, NULL, set_up, test_subdivide_limit, tear_down);
	g_test_add ("/generated-assets/backdrop", Fixture, NULL, set_up, test_backdrop, tear_down);
	g_test_add ("/generated-assets/model", Fixture, NULL, set_up, test_model, tear_down);

	return g_test_run ();
}
