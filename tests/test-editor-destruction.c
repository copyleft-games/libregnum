/* test-editor-destruction.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The editor's destruction sandbox (LrgEditorDestruction) and the
 * destruction.* IPC methods (0.16): making a node destructible (undoable),
 * previewing it without touching the level, detonating, stepping,
 * restoring, the view settings, anchors and baking written through the
 * component (undoable), materials, and the errors of each method.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <json-glib/json-glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

typedef struct
{
	LrgEditor       *editor;
	LrgEditorServer *server;
	gchar           *dir;
} Fixture;

static void
fixture_setup (Fixture       *f,
               gconstpointer  data)
{
	f->editor = lrg_editor_new ();
	f->server = lrg_editor_server_new (f->editor);
	f->dir = g_dir_make_tmp ("lrg-destruction-XXXXXX", NULL);
	lrg_editor_server_set_project_dir (f->server, f->dir);
}

static void
remove_tree (const gchar *dir)
{
	g_autoptr(GDir) d = g_dir_open (dir, 0, NULL);
	const gchar    *name;

	while (d != NULL && (name = g_dir_read_name (d)) != NULL)
	{
		g_autofree gchar *p = g_build_filename (dir, name, NULL);

		if (g_file_test (p, G_FILE_TEST_IS_DIR))
			remove_tree (p);
		else
			g_unlink (p);
	}
	g_rmdir (dir);
}

static void
fixture_teardown (Fixture       *f,
                  gconstpointer  data)
{
	g_clear_object (&f->server);
	g_clear_object (&f->editor);
	remove_tree (f->dir);
	g_free (f->dir);
}

/* call:
 * Dispatches a request; returns the result object (or NULL and the
 * error code in @code). */
static JsonObject *
call (Fixture     *f,
      const gchar *request,
      gint64      *code)
{
	g_autofree gchar     *line = lrg_editor_server_dispatch (f->server, request);
	g_autoptr(JsonParser) parser = json_parser_new ();
	JsonObject           *o;

	g_assert_nonnull (line);
	g_assert_true (json_parser_load_from_data (parser, line, -1, NULL));
	o = json_node_get_object (json_parser_get_root (parser));
	if (json_object_has_member (o, "error"))
	{
		if (code == NULL)
			g_error ("unexpected error from %s: %s", request,
			         json_object_get_string_member (json_object_get_object_member (o, "error"), "message"));
		/* the server's codes are strings: count that there was one */
		*code = json_object_has_member (json_object_get_object_member (o, "error"), "code") ? 1 : 0;
		return NULL;
	}
	g_assert_null (code);
	return json_object_ref (json_object_get_object_member (o, "result"));
}

/* run: dispatches a request that must succeed, whatever its result */
static void
run (Fixture     *f,
     const gchar *request)
{
	g_autofree gchar *line = lrg_editor_server_dispatch (f->server, request);

	g_assert_nonnull (line);
	g_assert_null (strstr (line, "\"error\""));
}

static void
expect_error (Fixture     *f,
              const gchar *request)
{
	gint64 code = 0;

	g_assert_null (call (f, request, &code));
	g_assert_cmpint (code, !=, 0);
}

/* a 2 x 3 x 0.4 m wall standing on y = 0 */
static LrgNode *
make_wall (Fixture *f)
{
	JsonObject *r = call (f, "{\"id\":1,\"method\":\"node.create\",\"params\":{\"name\":\"Wall\",\"primitive\":\"cube\","
	                         "\"location\":[0,1.5,0]}}", NULL);
	LrgNode    *node = lrg_editor_find_node (f->editor, "Wall");

	json_object_unref (r);
	g_assert_nonnull (node);
	lrg_node_set_scale_xyz (node, 2.0f, 3.0f, 0.4f);
	return node;
}

/* The sandbox headless: preview, detonate, fall, restore; the level is
 * never touched. */
static void
test_sandbox (Fixture       *f,
              gconstpointer  data)
{
	LrgEditorDestruction *d = lrg_editor_destruction_get (f->editor);
	LrgNode              *node = make_wall (f);
	g_autoptr(GError)     error = NULL;
	const gdouble         foot[3] = { 0.0, 0.2, 0.0 };
	guint                 chunks;
	guint                 n_comp;

	g_assert_true (lrg_editor_destruction_get (f->editor) == d);
	g_assert_false (lrg_editor_destruction_is_active (d));
	g_assert_cmpint (lrg_editor_destruction_node_component (f->editor, node), ==, -1);
	g_assert_false (lrg_editor_destruction_preview (d, "Wall", &error));
	g_clear_error (&error);
	g_assert_false (lrg_editor_destruction_preview (d, "Nope", &error));
	g_clear_error (&error);
	/* one undo step adds the component; undo takes it away */
	g_assert_cmpint (lrg_editor_destruction_make_destructible (f->editor, node, "brick"), ==, 0);
	g_assert_cmpint (lrg_editor_destruction_make_destructible (f->editor, node, NULL), ==, 0);
	lrg_editor_undo (f->editor);
	g_assert_cmpint (lrg_editor_destruction_node_component (f->editor, node), ==, -1);
	g_assert_cmpint (lrg_editor_destruction_make_destructible (f->editor, node, "brick"), ==, 0);
	n_comp = lrg_node_get_components (node)->len;

	g_assert_true (lrg_editor_destruction_preview (d, "Wall", &error));
	g_assert_no_error (error);
	g_assert_true (lrg_editor_destruction_is_active (d));
	g_assert_cmpstr (lrg_editor_destruction_get_node_guid (d), ==, lrg_node_get_guid (node));
	g_assert_nonnull (lrg_editor_destruction_get_world (d));
	chunks = lrg_destructible_mesh_get_chunk_count (lrg_editor_destruction_get_mesh (d));
	g_assert_cmpuint (chunks, >=, 12);
	/* it stands on its own */
	lrg_editor_destruction_step (d, 30);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (lrg_editor_destruction_get_mesh (d),
	                                                      LRG_DESTRUCTION_CHUNK_ATTACHED), ==, chunks);
	/* a blast at the foot brings chunks down */
	g_assert_cmpuint (lrg_editor_destruction_detonate (d, "explosion", foot, NULL, 1.5, 3.0e7, &error), ==, 1);
	g_assert_no_error (error);
	lrg_editor_destruction_step (d, 60);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (lrg_editor_destruction_get_mesh (d),
	                                                      LRG_DESTRUCTION_CHUNK_ATTACHED), <, chunks);
	lrg_editor_destruction_restore (d);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (lrg_editor_destruction_get_mesh (d),
	                                                      LRG_DESTRUCTION_CHUNK_ATTACHED), ==, chunks);
	/* events of every kind, and bad ones */
	{
		const gdouble side[3] = { 0.0, 0.0, 1.0 };

		g_assert_cmpuint (lrg_editor_destruction_detonate (d, "impact", foot, side, 0.5, 1.0e5, &error), ==, 1);
		g_assert_cmpuint (lrg_editor_destruction_detonate (d, "slice", foot, side, 1.0, 1.0e6, &error), ==, 1);
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_editor_destruction_detonate (d, "nuke", foot, NULL, 1.0, 1.0, &error), ==, 0);
		g_assert_nonnull (error);
		g_clear_error (&error);
		g_assert_cmpuint (lrg_editor_destruction_detonate (d, NULL, foot, NULL, -1.0, 1.0, &error), ==, 0);
		g_assert_nonnull (error);
		g_clear_error (&error);
	}
	/* picking: a ray at the wall hits its face; one past it misses */
	{
		const gfloat o[3] = { 0.0f, 1.5f, 10.0f };
		const gfloat in[3] = { 0.0f, 0.0f, -1.0f };
		const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
		gdouble      hit[3];

		g_assert_true (lrg_editor_destruction_pick (d, o, in, hit));
		g_assert_cmpfloat (hit[2], >, 0.0);
		g_assert_cmpfloat (hit[2], <, 2.0);
		g_assert_false (lrg_editor_destruction_pick (d, o, up, hit));
	}
	/* view settings */
	lrg_editor_destruction_set_exploded (d, 2.0);
	g_assert_cmpfloat (lrg_editor_destruction_get_exploded (d), ==, 1.0);
	lrg_editor_destruction_set_stress_overlay (d, TRUE);
	g_assert_true (lrg_editor_destruction_get_stress_overlay (d));
	lrg_editor_destruction_set_playing (d, TRUE);
	g_assert_true (lrg_editor_destruction_get_playing (d));
	/* no window: drawing does nothing */
	lrg_editor_destruction_draw (d);
	/* the level never changed */
	g_assert_cmpuint (lrg_node_get_components (node)->len, ==, n_comp);
	lrg_editor_destruction_stop (d);
	g_assert_false (lrg_editor_destruction_is_active (d));
	g_assert_false (lrg_editor_destruction_get_playing (d));
	g_assert_cmpuint (lrg_editor_destruction_detonate (d, NULL, foot, NULL, 1.0, 1.0, &error), ==, 0);
	g_clear_error (&error);
}

/* Anchors and bakes go to the component (undoable) and rebuild the
 * preview; a baked fracture is loaded again by the next preview, as it
 * is (its chunks, not the component's chunk-count) and never rewritten;
 * without a baked file only cubes preview. */
static void
test_anchors_and_bake (Fixture       *f,
                       gconstpointer  data)
{
	LrgEditorDestruction *d = lrg_editor_destruction_get (f->editor);
	LrgNode              *node = make_wall (f);
	g_autoptr(GError)     error = NULL;
	const gdouble         lo[3] = { -1.0, 1.0, -0.2 };
	const gdouble         hi[3] = { -0.9, 1.5, 0.2 };
	const gdouble         bad[3] = { -2.0, 0.0, 0.0 };
	g_autofree gchar     *path = g_build_filename (f->dir, "fractures", "wall.rfracture", NULL);
	LrgComponentDesc     *desc;
	const GValue         *v;

	lrg_editor_destruction_make_destructible (f->editor, node, "concrete");
	g_assert_false (lrg_editor_destruction_add_anchor (d, lo, hi, &error));
	g_clear_error (&error);
	g_assert_true (lrg_editor_destruction_preview (d, "Wall", &error));
	g_assert_true (lrg_editor_destruction_add_anchor (d, lo, hi, &error));
	g_assert_true (lrg_editor_destruction_add_anchor (d, lo, hi, &error));
	g_assert_no_error (error);
	g_assert_false (lrg_editor_destruction_add_anchor (d, lo, bad, &error));
	g_clear_error (&error);
#define DESC() ((LrgComponentDesc *) g_ptr_array_index (lrg_node_get_components (node), 0))
	desc = DESC ();
	v = lrg_component_desc_get_value (desc, "anchors");
	g_assert_nonnull (v);
	g_assert_nonnull (strchr (g_value_get_string (v), ';'));
	/* undo, and the anchors go back to one box */
	lrg_editor_undo (f->editor);
	v = lrg_component_desc_get_value (DESC (), "anchors");
	g_assert_null (strchr (g_value_get_string (v), ';'));
	g_assert_true (lrg_editor_destruction_preview (d, "Wall", &error));
	g_assert_true (lrg_editor_destruction_clear_anchors (d, &error));
	g_assert_null (lrg_component_desc_get_value (DESC (), "anchors"));

	g_assert_true (lrg_editor_destruction_bake (d, path, "fractures/wall.rfracture", &error));
	g_assert_no_error (error);
	g_assert_true (g_file_test (path, G_FILE_TEST_EXISTS));
	v = lrg_component_desc_get_value (DESC (), "fracture-path");
	g_assert_cmpstr (g_value_get_string (v), ==, "fractures/wall.rfracture");

	/* the relative path is the project's; the next preview loads it */
	g_assert_null (lrg_editor_destruction_get_project_dir (d));
	lrg_editor_destruction_set_project_dir (d, f->dir);
	g_assert_cmpstr (lrg_editor_destruction_get_project_dir (d), ==, f->dir);
	{
		g_autofree gchar *before = NULL;
		g_autofree gchar *after = NULL;
		guint             baked = lrg_destructible_mesh_get_chunk_count (lrg_editor_destruction_get_mesh (d));
		GValue            count = G_VALUE_INIT;

		g_assert_true (g_file_get_contents (path, &before, NULL, NULL));
		g_value_init (&count, G_TYPE_DOUBLE);
		g_value_set_double (&count, (gdouble) baked + 7.0);
		g_assert_true (lrg_editor_set_component_value (f->editor, node, 0, "chunk-count", &count, FALSE));
		g_value_unset (&count);
		g_assert_true (lrg_editor_destruction_preview (d, "Wall", &error));
		g_assert_no_error (error);
		/* the baked chunks, not chunk-count's; the file untouched */
		g_assert_cmpuint (lrg_destructible_mesh_get_chunk_count (lrg_editor_destruction_get_mesh (d)), ==, baked);
		g_assert_true (g_file_get_contents (path, &after, NULL, NULL));
		g_assert_cmpstr (before, ==, after);
	}

	/* a sphere: nothing to fracture without the baked file */
	lrg_node_visual_set_primitive (lrg_node_get_visual (node), LRG_PRIMITIVE_UV_SPHERE);
	g_assert_true (lrg_editor_destruction_preview (d, "Wall", &error));   /* the file still covers it */
	g_assert_true (lrg_editor_destruction_clear_anchors (d, &error));   /* already clear: fine */
	{
		GValue none = G_VALUE_INIT;

		g_value_init (&none, G_TYPE_STRING);
		g_value_set_string (&none, "");
		g_assert_true (lrg_editor_set_component_value (f->editor, node, 0, "fracture-path", &none, FALSE));
		g_value_unset (&none);
	}
	g_assert_false (lrg_editor_destruction_preview (d, "Wall", &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	lrg_node_visual_set_primitive (lrg_node_get_visual (node), LRG_PRIMITIVE_CUBE);
	g_assert_true (lrg_editor_destruction_preview (d, "Wall", &error));
	lrg_editor_destruction_stop (d);
	g_assert_false (lrg_editor_destruction_bake (d, path, NULL, &error));
	g_clear_error (&error);
	g_assert_false (lrg_editor_destruction_clear_anchors (d, &error));
	g_clear_error (&error);
#undef DESC
}

/* The preview follows the level: a change marks it stale and
 * lrg_editor_destruction_refresh() rebuilds it (after the settle time);
 * deleting the node, undoing the component or opening another level
 * ends it. */
static void
test_follows_level (Fixture       *f,
                    gconstpointer  data)
{
	LrgEditorDestruction *d = lrg_editor_destruction_get (f->editor);
	LrgNode              *node = make_wall (f);
	g_autoptr(GError)     error = NULL;
	guint64               rev;

	lrg_editor_destruction_make_destructible (f->editor, node, "brick");
	g_assert_true (lrg_editor_destruction_preview (d, "Wall", &error));
	/* nothing changed: nothing to rebuild */
	g_assert_false (lrg_editor_destruction_refresh (d, 0.0));

	/* moved: stale, rebuilt once the settle time passed */
	run (f, "{\"id\":1,\"method\":\"node.set\",\"params\":{\"node\":\"Wall\",\"location\":[3,1.5,0]}}");
	g_assert_true (lrg_editor_destruction_is_active (d));
	g_assert_false (lrg_editor_destruction_refresh (d, 3600.0));
	rev = lrg_editor_destruction_get_revision (d);
	g_assert_true (lrg_editor_destruction_refresh (d, 0.0));
	g_assert_cmpuint (lrg_editor_destruction_get_revision (d), >, rev);
	g_assert_false (lrg_editor_destruction_refresh (d, 0.0));

	/* undoing the component ends it */
	lrg_editor_undo (f->editor);   /* the move */
	lrg_editor_undo (f->editor);   /* the component */
	g_assert_cmpint (lrg_editor_destruction_node_component (f->editor, node), ==, -1);
	g_assert_false (lrg_editor_destruction_is_active (d));

	/* deleting the node ends it */
	lrg_editor_redo (f->editor);
	g_assert_true (lrg_editor_destruction_preview (d, "Wall", &error));
	run (f, "{\"id\":1,\"method\":\"node.delete\",\"params\":{\"node\":\"Wall\"}}");
	g_assert_false (lrg_editor_destruction_is_active (d));

	/* another level ends it */
	node = make_wall (f);
	lrg_editor_destruction_make_destructible (f->editor, node, "brick");
	g_assert_true (lrg_editor_destruction_preview (d, "Wall", &error));
	lrg_editor_new_level (f->editor, "other");
	g_assert_false (lrg_editor_destruction_is_active (d));
	g_assert_false (lrg_editor_destruction_refresh (d, 0.0));
	g_assert_no_error (error);
}

/* Pixel terrain images over IPC: info, carve (the game's carve, written
 * back), fill (a patch of a colour), and the errors. */
static void
test_terrain2d_ipc (Fixture       *f,
                    gconstpointer  data)
{
	g_autofree gchar    *path = g_build_filename (f->dir, "ground.png", NULL);
	g_autoptr(GrlColor)  clear = grl_color_new (0, 0, 0, 0);
	g_autoptr(GrlColor)  dirt = grl_color_new (120, 80, 40, 255);
	g_autoptr(GrlImage)  img = grl_image_new_color (64, 32, clear);
	JsonObject          *r;
	gint64               solid;
	gint                 x;
	gint                 y;

	for (y = 16; y < 32; y++)
		for (x = 0; x < 64; x++)
			grl_image_draw_pixel (img, x, y, dirt);
	g_assert_true (grl_image_export (img, path));

	r = call (f, "{\"id\":1,\"method\":\"destruction.terrain2d.info\",\"params\":{\"path\":\"ground.png\"}}", NULL);
	g_assert_cmpint (json_object_get_int_member (r, "width"), ==, 64);
	g_assert_cmpint (json_object_get_int_member (r, "height"), ==, 32);
	solid = json_object_get_int_member (r, "solid");
	g_assert_cmpint (solid, ==, 64 * 16);
	json_object_unref (r);

	/* a crater at the surface */
	r = call (f, "{\"id\":1,\"method\":\"destruction.terrain2d.carve\",\"params\":{\"path\":\"ground.png\","
	             "\"x\":32,\"y\":16,\"radius\":6}}", NULL);
	g_assert_cmpint (json_object_get_int_member (r, "changed"), >, 0);
	g_assert_cmpint (json_object_get_int_member (r, "solid"), <, solid);
	json_object_unref (r);
	r = call (f, "{\"id\":1,\"method\":\"destruction.terrain2d.info\",\"params\":{\"path\":\"ground.png\"}}", NULL);
	g_assert_cmpint (json_object_get_int_member (r, "solid"), <, solid);
	solid = json_object_get_int_member (r, "solid");
	json_object_unref (r);

	/* a patch of rock in the air: more ground, a second colour */
	r = call (f, "{\"id\":1,\"method\":\"destruction.terrain2d.fill\",\"params\":{\"path\":\"ground.png\","
	             "\"x\":10,\"y\":6,\"radius\":3,\"color\":[90,90,100]}}", NULL);
	json_object_unref (r);
	r = call (f, "{\"id\":1,\"method\":\"destruction.terrain2d.info\",\"params\":{\"path\":\"ground.png\"}}", NULL);
	g_assert_cmpint (json_object_get_int_member (r, "solid"), >, solid);
	json_object_unref (r);

	/* errors */
	expect_error (f, "{\"id\":1,\"method\":\"destruction.terrain2d.info\"}");
	expect_error (f, "{\"id\":1,\"method\":\"destruction.terrain2d.info\",\"params\":{\"path\":\"nope.png\"}}");
	expect_error (f, "{\"id\":1,\"method\":\"destruction.terrain2d.carve\",\"params\":{\"path\":\"ground.png\"}}");
	expect_error (f, "{\"id\":1,\"method\":\"destruction.terrain2d.carve\",\"params\":{\"path\":\"ground.png\","
	                 "\"x\":1,\"y\":1,\"radius\":-2}}");
	expect_error (f, "{\"id\":1,\"method\":\"destruction.terrain2d.fill\",\"params\":{\"path\":\"ground.png\","
	                 "\"x\":1,\"y\":1,\"radius\":2,\"color\":[300,0,0]}}");
	expect_error (f, "{\"id\":1,\"method\":\"destruction.terrain2d.fill\",\"params\":{\"path\":\"nope.png\","
	                 "\"x\":1,\"y\":1,\"radius\":2,\"color\":[1,2,3]}}");
}

/* The IPC methods. */
static void
test_ipc (Fixture       *f,
          gconstpointer  data)
{
	JsonObject *r;
	LrgNode    *node = make_wall (f);
	guint       chunks;

	r = call (f, "{\"id\":1,\"method\":\"destruction.materials\"}", NULL);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (r, "materials")), >=, 9);
	json_object_unref (r);
	r = call (f, "{\"id\":1,\"method\":\"destruction.material.save\",\"params\":{\"preset\":\"glass\","
	             "\"path\":\"materials/glass.rdmat\"}}", NULL);
	g_assert_cmpstr (json_object_get_string_member (r, "name"), ==, "glass");
	g_assert_true (g_file_test (json_object_get_string_member (r, "path"), G_FILE_TEST_EXISTS));
	json_object_unref (r);
	expect_error (f, "{\"id\":1,\"method\":\"destruction.material.save\",\"params\":{\"preset\":\"glass\"}}");
	expect_error (f, "{\"id\":1,\"method\":\"destruction.material.save\",\"params\":{\"preset\":\"cheese\","
	                 "\"path\":\"x.rdmat\"}}");

	expect_error (f, "{\"id\":1,\"method\":\"destruction.make\",\"params\":{\"node\":\"Nope\"}}");
	r = call (f, "{\"id\":1,\"method\":\"destruction.make\",\"params\":{\"node\":\"Wall\",\"material\":\"stone\"}}", NULL);
	g_assert_true (json_object_get_boolean_member (r, "added"));
	json_object_unref (r);
	g_assert_cmpint (lrg_editor_destruction_node_component (f->editor, node), ==, 0);

	r = call (f, "{\"id\":1,\"method\":\"destruction.stats\"}", NULL);
	g_assert_false (json_object_get_boolean_member (r, "active"));
	json_object_unref (r);
	expect_error (f, "{\"id\":1,\"method\":\"destruction.step\"}");
	expect_error (f, "{\"id\":1,\"method\":\"destruction.preview\"}");
	r = call (f, "{\"id\":1,\"method\":\"destruction.preview\",\"params\":{\"node\":\"Wall\"}}", NULL);
	g_assert_true (json_object_get_boolean_member (r, "active"));
	chunks = (guint) json_object_get_int_member (r, "chunks");
	g_assert_cmpuint (chunks, ==, (guint) json_object_get_int_member (r, "attached"));
	g_assert_cmpint (json_object_get_int_member (r, "bonds"), >, 0);
	json_object_unref (r);

	expect_error (f, "{\"id\":1,\"method\":\"destruction.detonate\"}");
	/* coordinates are numbers, not strings or nulls */
	expect_error (f, "{\"id\":1,\"method\":\"destruction.detonate\",\"params\":{\"position\":[\"x\",0,0]}}");
	expect_error (f, "{\"id\":1,\"method\":\"destruction.detonate\",\"params\":{\"position\":[null,0,0]}}");
	/* at most a minute of steps at once */
	expect_error (f, "{\"id\":1,\"method\":\"destruction.step\",\"params\":{\"steps\":3601}}");
	expect_error (f, "{\"id\":1,\"method\":\"destruction.detonate\",\"params\":{\"position\":[0,0.2,0],"
	                 "\"radius\":\"big\"}}");
	r = call (f, "{\"id\":1,\"method\":\"destruction.detonate\",\"params\":{\"position\":[0,0.2,0],"
	             "\"radius\":1.5,\"energy\":3e7}}", NULL);
	g_assert_cmpint (json_object_get_int_member (r, "hit"), ==, 1);
	json_object_unref (r);
	expect_error (f, "{\"id\":1,\"method\":\"destruction.step\",\"params\":{\"steps\":-1}}");
	r = call (f, "{\"id\":1,\"method\":\"destruction.step\",\"params\":{\"steps\":60}}", NULL);
	g_assert_cmpint (json_object_get_int_member (r, "attached"), <, chunks);
	json_object_unref (r);
	r = call (f, "{\"id\":1,\"method\":\"destruction.restore\"}", NULL);
	g_assert_cmpint (json_object_get_int_member (r, "attached"), ==, chunks);
	json_object_unref (r);

	expect_error (f, "{\"id\":1,\"method\":\"destruction.view\",\"params\":{\"exploded\":3}}");
	expect_error (f, "{\"id\":1,\"method\":\"destruction.view\",\"params\":{\"stress\":1}}");
	r = call (f, "{\"id\":1,\"method\":\"destruction.view\",\"params\":{\"exploded\":0.5,\"stress\":true,"
	             "\"playing\":true}}", NULL);
	g_assert_cmpfloat (json_object_get_double_member (r, "exploded"), ==, 0.5);
	g_assert_true (json_object_get_boolean_member (r, "stress"));
	g_assert_true (json_object_get_boolean_member (r, "playing"));
	json_object_unref (r);

	expect_error (f, "{\"id\":1,\"method\":\"destruction.anchor\",\"params\":{\"min\":[0,0,0]}}");
	r = call (f, "{\"id\":1,\"method\":\"destruction.anchor\",\"params\":{\"min\":[-1,0,-0.2],\"max\":[1,0.3,0.2]}}",
	          NULL);
	json_object_unref (r);
	r = call (f, "{\"id\":1,\"method\":\"destruction.anchor\",\"params\":{\"clear\":true}}", NULL);
	json_object_unref (r);

	expect_error (f, "{\"id\":1,\"method\":\"destruction.bake\"}");
	r = call (f, "{\"id\":1,\"method\":\"destruction.bake\",\"params\":{\"path\":\"w.rfracture\"}}", NULL);
	g_assert_true (g_file_test (json_object_get_string_member (r, "path"), G_FILE_TEST_EXISTS));
	json_object_unref (r);

	r = call (f, "{\"id\":1,\"method\":\"destruction.stop\"}", NULL);
	g_assert_false (json_object_get_boolean_member (r, "active"));
	json_object_unref (r);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add ("/editor-destruction/sandbox", Fixture, NULL, fixture_setup, test_sandbox, fixture_teardown);
	g_test_add ("/editor-destruction/anchors-and-bake", Fixture, NULL, fixture_setup, test_anchors_and_bake,
	            fixture_teardown);
	g_test_add ("/editor-destruction/follows-level", Fixture, NULL, fixture_setup, test_follows_level,
	            fixture_teardown);
	g_test_add ("/editor-destruction/ipc", Fixture, NULL, fixture_setup, test_ipc, fixture_teardown);
	g_test_add ("/editor-destruction/terrain2d-ipc", Fixture, NULL, fixture_setup, test_terrain2d_ipc,
	            fixture_teardown);
	return g_test_run ();
}
