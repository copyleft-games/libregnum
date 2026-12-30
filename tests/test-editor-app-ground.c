/* test-editor-app-ground.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ground that gives in lrgeditor, frame by frame without a window: the ground.* methods,
 * strokes and their undo, the file beside the level, dry runs that leave nothing, what is
 * found wrong, the Ground panel and its brush in the viewport, and a level that plays with
 * what was not saved.
 */

#include "editor-app-fixture.h"
#include <raylib.h>
#include <math.h>

#define LEVEL  "type: level\nname: field\ndefault_view: 3d\nnodes:\n"
#define GROUND(props) "  - name: Field\n    components:\n      - {type: ground3d, props: {" props "}}\n"
#define PATCH(name, x, props) \
	"  - name: " name "\n    transform: {location: [" x ", 0, 0]}\n    components:\n      - {type: ground-patch3d, props: {" props "}}\n"
#define PLAIN  LEVEL GROUND ("size-x: 20, size-z: 20, depth: 0.5, cell: 0.1") PATCH ("Mud", "6", "soil: mud, depth: 0.3, size-x: 4, size-z: 4")

static void
open_level (EditorAppFixture *f,
            const gchar      *text)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;

	if (lrg_editor_app_get_project_dir (f->app) == NULL)
	{
		g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Field", &error));
		g_assert_no_error (error);
	}
	path = g_build_filename (f->project, "levels", "field.rlevel", NULL);
	g_assert_true (g_file_set_contents (path, text, -1, &error));
	efx_ipc_ok (f, "{'id':1,'method':'level.open','params':{'path':'levels/field.rlevel','force':true}}");
	efx_frames (f, 2);
}

static JsonObject *
ask (EditorAppFixture  *f,
     const gchar       *method,
     const gchar       *params,
     JsonNode         **keep)
{
	g_autofree gchar *request = g_strdup_printf ("{'id':2,'method':'%s','params':%s}", method, params);

	g_clear_pointer (keep, json_node_unref);
	*keep = efx_ipc_result (f, request);
	return json_node_get_object (*keep);
}

static void
refuses (EditorAppFixture *f,
         const gchar      *method,
         const gchar      *params,
         const gchar      *word)
{
	g_autofree gchar *request = g_strdup_printf ("{'id':3,'method':'%s','params':%s}", method, params);
	g_autofree gchar *reply = efx_ipc (f, request);

	if (strstr (reply, "\"error\"") == NULL || strstr (reply, word) == NULL)
		g_error ("%s %s: %s", method, params, reply);
}

static gdouble
height_at (EditorAppFixture *f,
           gdouble           x,
           gdouble           z)
{
	g_autoptr(JsonNode) keep = NULL;
	g_autofree gchar   *params = g_strdup_printf ("{'at':[%g,%g]}", x, z);

	return json_object_get_double_member (ask (f, "ground.probe", params, &keep), "height");
}

static guint
problems (EditorAppFixture *f,
          const gchar      *kind)
{
	g_autoptr(JsonNode) keep = NULL;
	JsonArray          *a = json_object_get_array_member (ask (f, "ground.problems", "{}", &keep), "findings");
	guint               n = 0;
	guint               i;

	for (i = 0; i < json_array_get_length (a); i++)
	{
		JsonObject *o = json_array_get_object_element (a, i);

		if (kind == NULL)
			g_test_message ("%s: %s", json_object_get_string_member (o, "kind"), json_object_get_string_member (o, "text"));
		n += kind == NULL || strcmp (json_object_get_string_member (o, "kind"), kind) == 0 ? 1u : 0u;
	}
	return n;
}

static gchar *
level_file (EditorAppFixture *f,
            const gchar      *name)
{
	return g_build_filename (f->project, "levels", name, NULL);
}

static void
save_level (EditorAppFixture *f)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = level_file (f, "field.rlevel");

	g_assert_true (lrg_editor_save_level (f->editor, path, &error));
	g_assert_no_error (error);
}

/* ----- Asking ----- */

static void
test_info (EditorAppFixture *f,
           gconstpointer     data)
{
	g_autoptr(JsonNode)  keep = NULL;
	g_autofree gchar    *before = NULL;
	g_autofree gchar    *after = NULL;
	JsonObject          *o;
	JsonArray           *a;

	open_level (f, LEVEL "  - name: Nothing\n");
	refuses (f, "ground.info", "{}", "no ground3d");
	refuses (f, "ground.stroke", "{'mode':'dig','points':[[0,0]]}", "no ground3d");
	refuses (f, "ground.show", "{'tool':'dig'}", "no ground3d");
	g_assert_cmpuint (problems (f, NULL), ==, 0);

	open_level (f, PLAIN);
	before = lrg_editor_serialize (f->editor);
	o = ask (f, "ground.info", "{}", &keep);
	g_assert_cmpstr (json_object_get_string_member (o, "name"), ==, "Field");
	g_assert_cmpstr (json_object_get_string_member (o, "soil"), ==, "loam");
	g_assert_cmpfloat (json_object_get_double_member (o, "cell"), ==, 0.1);
	a = json_object_get_array_member (o, "area");
	g_assert_cmpfloat (json_array_get_double_element (a, 0), ==, -10.0);
	g_assert_cmpfloat (json_array_get_double_element (a, 3), ==, 10.0);
	g_assert_cmpint (json_object_get_int_member (json_object_get_object_member (o, "cost"), "columns"), ==, 201 * 201);
	g_assert_false (json_object_has_member (o, "shaped"));
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "beds")), ==, 1);

	/* from the top: the bed first.  Mud holds a foot (37 kPa) and lets go under a wheel
	 * (200 kPa): with its exponent of 0.15 it is firm up to a point, then hardly at all */
	o = ask (f, "ground.probe", "{'at':[0,0]}", &keep);
	a = json_object_get_array_member (o, "layers");
	g_assert_cmpuint (json_array_get_length (a), ==, 1);
	g_assert_cmpstr (json_object_get_string_member (json_array_get_object_element (a, 0), "soil"), ==, "loam");
	g_assert_cmpfloat (fabs (json_object_get_double_member (o, "floor") + 0.5), <, 1e-6);
	g_assert_false (json_object_get_boolean_member (o, "firm"));
	{
		const gdouble loam = json_object_get_double_member (o, "wheel_sinks");
		const gdouble bears = json_object_get_double_member (o, "bears");

		o = ask (f, "ground.probe", "{'at':[6,0]}", &keep);
		a = json_object_get_array_member (o, "layers");
		g_assert_cmpuint (json_array_get_length (a), ==, 2);
		g_assert_cmpstr (json_object_get_string_member (json_array_get_object_element (a, 0), "soil"), ==, "mud");
		g_assert_cmpfloat (fabs (json_object_get_double_member (json_array_get_object_element (a, 0), "thickness") - 0.3), <, 1e-3);
		g_assert_cmpfloat (json_object_get_double_member (o, "wheel_sinks"), >, 2.0 * loam);
		g_assert_cmpfloat (json_object_get_double_member (o, "bears"), <, bears);
		g_assert_cmpfloat (loam, >, 0.0);
	}
	refuses (f, "ground.probe", "{'at':[11,0]}", "no ground at");
	refuses (f, "ground.probe", "{}", "at");
	refuses (f, "ground.stroke", "{'mode':'explode','points':[[0,0]]}", "raise");
	refuses (f, "ground.stroke", "{'mode':'dig'}", "points");
	refuses (f, "ground.stroke", "{'mode':'dig','points':[1,2,3]}", "points");
	refuses (f, "ground.stroke", "{'mode':'dig','points':[[0,0]],'radius':-1}", "radius");
	refuses (f, "ground.try", "{'at':[0,0]}", "charge");
	refuses (f, "ground.try", "{'at':[0,0],'charge':1,'load':100}", "charge");
	refuses (f, "ground.try", "{'at':[50,0],'charge':1}", "no ground at");
	g_assert_cmpuint (problems (f, NULL), ==, 0);
	o = ask (f, "ground.presets", "{'type':'ground-patch3d'}", &keep);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "ground-patch3d")), >=, 4);
	g_assert_false (json_object_has_member (o, "ground3d"));
	o = ask (f, "ground.items", "{}", &keep);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "items")), ==, 8);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
	g_assert_false (lrg_editor_is_dirty (f->editor));
}

/* ----- Strokes ----- */

static void
test_stroke (EditorAppFixture *f,
             gconstpointer     data)
{
	g_autoptr(JsonNode)  keep = NULL;
	g_autofree gchar    *before = NULL;
	g_autofree gchar    *undone = NULL;
	g_autofree gchar    *file = NULL;
	JsonObject          *o;
	gdouble              dug;
	gdouble              kg;
	guint                steps;

	open_level (f, PLAIN);
	file = level_file (f, "field.rground");
	before = lrg_editor_serialize (f->editor);
	steps = lrg_editor_get_undo_count (f->editor);
	o = ask (f, "ground.stroke", "{'mode':'dig','points':[[-4,0],[2,0]],'radius':1,'strength':0.5,'depth':0.1}", &keep);
	g_assert_cmpstr (json_object_get_string_member (o, "file"), ==, "field.rground");
	g_assert_cmpint (json_object_get_int_member (o, "columns"), >, 500);
	g_assert_cmpint (json_object_get_int_member (o, "dabs"), ==, 25);
	g_assert_true (json_object_get_boolean_member (o, "rests"));
	kg = json_object_get_double_member (json_object_get_object_member (o, "taken"), "loam");
	g_assert_cmpfloat (kg, >, 100.0);
	dug = height_at (f, -1.0, 0.0);
	g_assert_cmpfloat (dug, <, -0.1);
	/* one step, and nothing is written before the level is */
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, steps + 1u);
	g_assert_true (lrg_editor_is_dirty (f->editor));
	g_assert_false (g_file_test (file, G_FILE_TEST_EXISTS));

	o = json_object_get_object_member (ask (f, "ground.info", "{}", &keep), "shaped");
	g_assert_cmpstr (json_object_get_string_member (o, "file"), ==, "field.rground");
	g_assert_true (json_object_get_boolean_member (o, "unsaved"));
	o = json_object_get_object_member (json_node_get_object (keep), "ledger");
	g_assert_true (json_object_get_boolean_member (o, "balances"));
	/* what lay there and what lies there now differ by what was taken */
	g_assert_cmpfloat (fabs (json_object_get_double_member (json_object_get_object_member (o, "before"), "loam") -
	                         json_object_get_double_member (json_object_get_object_member (o, "now"), "loam") - kg), <, 0.02 * kg + 20.0);

	/* a second one goes on from the first */
	(void) ask (f, "ground.stroke", "{'mode':'pour','soil':'sand','points':[-1,0],'radius':0.5,'strength':1,'depth':0.5}", &keep);
	g_assert_cmpfloat (height_at (f, -1.0, 0.0), >, dug + 0.05);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, steps + 2u);
	lrg_editor_undo (f->editor);
	g_assert_cmpfloat (height_at (f, -1.0, 0.0), ==, dug);
	lrg_editor_undo (f->editor);
	g_assert_cmpfloat (height_at (f, -1.0, 0.0), ==, 0.0);
	undone = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, undone);
	lrg_editor_redo (f->editor);
	g_assert_cmpfloat (height_at (f, -1.0, 0.0), ==, dug);

	/* one that changes nothing is no step */
	steps = lrg_editor_get_undo_count (f->editor);
	o = ask (f, "ground.stroke", "{'mode':'restore','points':[[8,8]]}", &keep);
	g_assert_cmpint (json_object_get_int_member (o, "columns"), ==, 0);
	o = ask (f, "ground.stroke", "{'mode':'dig','points':[[30,30]]}", &keep);
	g_assert_cmpint (json_object_get_int_member (o, "columns"), ==, 0);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, steps);

	/* all of it away, and back */
	o = ask (f, "ground.clear", "{}", &keep);
	g_assert_true (json_object_get_boolean_member (o, "changed"));
	g_assert_cmpfloat (height_at (f, -1.0, 0.0), ==, 0.0);
	lrg_editor_undo (f->editor);
	g_assert_cmpfloat (height_at (f, -1.0, 0.0), ==, dug);
}

/* Each mode does what it is called */
static void
test_modes (EditorAppFixture *f,
            gconstpointer     data)
{
	g_autoptr(JsonNode) keep = NULL;
	JsonArray          *a;
	gdouble             high;

	open_level (f, PLAIN);
	(void) ask (f, "ground.stroke", "{'mode':'raise','soil':'clay','points':[[0,0]],'radius':1.5,'strength':1,'depth':0.4,'settle':false}", &keep);
	high = height_at (f, 0.0, 0.0);
	g_assert_cmpfloat (fabs (high - 0.4), <, 0.01);
	(void) ask (f, "ground.stroke", "{'mode':'flatten','points':[[0,0],[0.5,0]],'radius':1,'strength':1,'height':0.2}", &keep);
	g_assert_cmpfloat (fabs (height_at (f, 0.0, 0.0) - 0.2), <, 0.02);
	(void) ask (f, "ground.stroke", "{'mode':'paint','soil':'snow','points':[[-5,-5]],'radius':1,'strength':1,'depth':0.1}", &keep);
	g_assert_cmpfloat (fabs (height_at (f, -5.0, -5.0)), <, 1e-3);
	a = json_object_get_array_member (ask (f, "ground.probe", "{'at':[-5,-5]}", &keep), "layers");
	g_assert_cmpstr (json_object_get_string_member (json_array_get_object_element (a, 0), "soil"), ==, "snow");
	g_assert_true (json_object_get_boolean_member (json_node_get_object (keep), "shaped"));
	(void) ask (f, "ground.stroke", "{'mode':'restore','points':[[-5,-5]],'radius':3}", &keep);
	g_assert_false (json_object_get_boolean_member (ask (f, "ground.probe", "{'at':[-5,-5]}", &keep), "shaped"));
	(void) ask (f, "ground.stroke", "{'mode':'smooth','points':[[1.2,0],[1.2,1]],'radius':1,'strength':1}", &keep);
	g_assert_true (json_object_get_boolean_member (json_object_get_object_member (ask (f, "ground.info", "{}", &keep), "ledger"), "balances"));
}

/* ----- The file ----- */

static void
test_save (EditorAppFixture *f,
           gconstpointer     data)
{
	g_autoptr(JsonNode)       keep = NULL;
	g_autoptr(LrgGroundShape) shape = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *file = NULL;
	g_autofree gchar         *text = NULL;
	g_autofree gchar         *dir = NULL;
	g_autofree gchar         *other = NULL;
	g_autofree gchar         *copy = NULL;
	gdouble                   dug;

	open_level (f, PLAIN);
	file = level_file (f, "field.rground");
	(void) ask (f, "ground.stroke", "{'mode':'dig','points':[[0,0]],'radius':1,'strength':1,'depth':0.3}", &keep);
	dug = height_at (f, 0.0, 0.0);
	save_level (f);
	g_assert_false (lrg_editor_is_dirty (f->editor));
	shape = lrg_ground_shape_new_from_file (file, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_ground_shape_get_n_columns (shape), >, 100);
	text = lrg_editor_serialize (f->editor);
	g_assert_nonnull (strstr (text, "field.rground"));

	/* read again from there */
	efx_ipc_ok (f, "{'id':1,'method':'level.open','params':{'path':'levels/field.rlevel','force':true}}");
	efx_frames (f, 2);
	g_assert_cmpfloat (height_at (f, 0.0, 0.0), ==, dug);
	g_assert_false (json_object_get_boolean_member (json_object_get_object_member (ask (f, "ground.info", "{}", &keep), "shaped"), "unsaved"));
	g_assert_cmpuint (problems (f, NULL), ==, 0);

	/* elsewhere it takes its file along, but does not write over another one */
	dir = g_build_filename (f->project, "levels", "more", NULL);
	g_assert_cmpint (g_mkdir_with_parents (dir, 0755), ==, 0);
	other = g_build_filename (dir, "copy.rlevel", NULL);
	copy = g_build_filename (dir, "field.rground", NULL);
	g_assert_true (g_file_set_contents (copy, "mine", -1, NULL));
	g_assert_false (lrg_editor_save_level (f->editor, other, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_EXISTS);
	g_clear_error (&error);
	g_assert_false (g_file_test (other, G_FILE_TEST_EXISTS));
	g_assert_cmpint (g_unlink (copy), ==, 0);
	g_assert_true (lrg_editor_save_level (f->editor, other, &error));
	g_assert_no_error (error);
	g_assert_true (g_file_test (copy, G_FILE_TEST_EXISTS));
	g_assert_cmpfloat (height_at (f, 0.0, 0.0), ==, dug);

	/* a name that is taken is left alone */
	open_level (f, PLAIN);
	(void) ask (f, "ground.stroke", "{'mode':'dig','points':[[3,3]]}", &keep);
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (keep), "file"), ==, "field-2.rground");
}

/* What cannot be read is said, and never written over. */
static void
test_damaged (EditorAppFixture *f,
              gconstpointer     data)
{
	g_autoptr(JsonNode)  keep = NULL;
	g_autofree gchar    *file = NULL;
	g_autofree gchar    *is = NULL;

	open_level (f, PLAIN);
	file = level_file (f, "broken.rground");
	g_assert_true (g_file_set_contents (file, "LRGSHAPEnonsense", -1, NULL));
	open_level (f, LEVEL GROUND ("size-x: 20, size-z: 20, shaped: broken.rground"));
	g_assert_cmpuint (problems (f, "shape"), ==, 1);
	g_assert_cmpfloat (height_at (f, 0.0, 0.0), ==, 0.0);
	refuses (f, "ground.stroke", "{'mode':'dig','points':[[0,0]]}", "cannot be read");
	save_level (f);
	g_assert_true (g_file_get_contents (file, &is, NULL, NULL));
	g_assert_cmpstr (is, ==, "LRGSHAPEnonsense");
	/* without it there is a way on */
	(void) ask (f, "ground.clear", "{}", &keep);
	g_assert_cmpuint (problems (f, NULL), ==, 0);
	(void) ask (f, "ground.stroke", "{'mode':'dig','points':[[0,0]]}", &keep);

	open_level (f, LEVEL GROUND ("size-x: 20, size-z: 20, shaped: nowhere.rground"));
	g_assert_cmpuint (problems (f, "shape"), ==, 1);

	/* another width of its columns: it is asked for, not guessed */
	open_level (f, PLAIN);
	(void) ask (f, "ground.stroke", "{'mode':'dig','points':[[0,0]],'depth':0.3,'strength':1}", &keep);
	{
		LrgNode       *node = lrg_editor_find_node (f->editor, "Field");
		g_auto(GValue) cell = G_VALUE_INIT;

		g_value_init (&cell, G_TYPE_DOUBLE);
		g_value_set_double (&cell, 0.2);
		g_assert_true (lrg_editor_set_component_value (f->editor, node, 0, "cell", &cell, FALSE));
		g_assert_cmpuint (problems (f, "shape"), ==, 1);
		refuses (f, "ground.stroke", "{'mode':'dig','points':[[0,0]]}", "column every");
		lrg_editor_undo (f->editor);
		g_assert_cmpuint (problems (f, NULL), ==, 0);
		g_assert_cmpfloat (height_at (f, 0.0, 0.0), <, -0.2);
	}
}

/* ----- Dry runs ----- */

static void
test_try (EditorAppFixture *f,
          gconstpointer     data)
{
	g_autoptr(JsonNode)  keep = NULL;
	g_autofree gchar    *before = NULL;
	g_autofree gchar    *after = NULL;
	JsonObject          *o;
	gdouble              once;
	gdouble              was;
	guint                steps;

	open_level (f, PLAIN);
	(void) ask (f, "ground.stroke", "{'mode':'raise','points':[[-6,-6]],'depth':0.2,'strength':1}", &keep);
	was = height_at (f, -6.0, -6.0);
	before = lrg_editor_serialize (f->editor);
	steps = lrg_editor_get_undo_count (f->editor);

	o = json_object_get_object_member (ask (f, "ground.try", "{'at':[-3,-3],'charge':1,'buried':0.3}", &keep), "trial");
	g_assert_cmpfloat (json_object_get_double_member (o, "deepest"), >, 0.2);
	g_assert_cmpfloat (json_object_get_double_member (o, "size_x"), >, 0.8);
	g_assert_cmpfloat (json_object_get_double_member (o, "volume_down"), >, 0.1);
	g_assert_cmpfloat (height_at (f, -3.0, -3.0), <, -0.2);
	/* the level knows nothing of it */
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, steps);
	o = ask (f, "ground.drop", "{}", &keep);
	g_assert_true (json_object_get_boolean_member (o, "changed"));
	g_assert_cmpfloat (height_at (f, -3.0, -3.0), ==, 0.0);
	g_assert_cmpfloat (height_at (f, -6.0, -6.0), ==, was);

	/* a wheel leaves a rut, deeper with each pass, and deeper in mud */
	o = json_object_get_object_member (ask (f, "ground.try", "{'at':[-4,3],'to':[0,3],'load':400}", &keep), "trial");
	once = json_object_get_double_member (o, "deepest");
	g_assert_cmpfloat (once, >, 0.002);
	g_assert_cmpfloat (json_object_get_double_member (o, "size_z"), <, 1.0);
	(void) ask (f, "ground.drop", "{}", &keep);
	o = json_object_get_object_member (ask (f, "ground.try", "{'at':[4.5,0],'to':[7.5,0],'load':400}", &keep), "trial");
	g_assert_cmpfloat (json_object_get_double_member (o, "deepest"), >, 1.2 * once);
	/* a stroke begins on ground that is as it was */
	(void) ask (f, "ground.stroke", "{'mode':'dig','points':[[-3,-3]]}", &keep);
	g_assert_false (json_object_has_member (ask (f, "ground.info", "{}", &keep), "trial"));
	g_assert_cmpfloat (height_at (f, 6.0, 0.0), ==, 0.0);
	lrg_editor_undo (f->editor);
	g_clear_pointer (&after, g_free);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
}

/* ----- What is wrong, and what is added ----- */

static void
test_problems (EditorAppFixture *f,
               gconstpointer     data)
{
	static const struct { const gchar *level; const gchar *kind; } cases[] = {
		{ LEVEL PATCH ("Mud", "0", "soil: mud"), "none" },
		{ LEVEL GROUND ("size-x: 20") "  - name: Other\n    components:\n      - {type: ground3d}\n", "second" },
		{ LEVEL GROUND ("size-x: 20, terrain: Hills"), "terrain" },
		{ LEVEL GROUND ("size-x: 20, drawn: none"), "drawn" },
		{ LEVEL GROUND ("size-x: 20, depth: 0"), "firm" },
		{ LEVEL GROUND ("size-x: 20") PATCH ("Mud", "40", "soil: mud"), "bed" },
		{ LEVEL GROUND ("size-x: 20") PATCH ("Mud", "0", "soil: mud, depth: 0"), "bed" },
		{ LEVEL GROUND ("size-x: 500, size-z: 500"), "cost" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		open_level (f, cases[i].level);
		if (problems (f, cases[i].kind) != 1u || problems (f, NULL) != 1u)
			g_error ("case %u should find %s alone", i, cases[i].kind);
	}
}

static void
test_create (EditorAppFixture *f,
             gconstpointer     data)
{
	g_autoptr(JsonNode)  keep = NULL;
	g_autofree gchar    *before = NULL;
	g_autofree gchar    *after = NULL;
	JsonArray           *a;

	open_level (f, LEVEL "  - name: Nothing\n");
	before = lrg_editor_serialize (f->editor);
	(void) ask (f, "ground.create", "{'kind':'ground-yard','location':[10,1,0]}", &keep);
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (keep), "name"), ==, "Ground");
	a = json_object_get_array_member (ask (f, "ground.info", "{}", &keep), "beds");
	g_assert_cmpuint (json_array_get_length (a), ==, 3);
	g_assert_cmpuint (problems (f, NULL), ==, 0);
	/* its beds go along with it */
	a = json_object_get_array_member (ask (f, "ground.probe", "{'at':[-1,0]}", &keep), "layers");
	g_assert_cmpstr (json_object_get_string_member (json_array_get_object_element (a, 0), "soil"), ==, "sand");
	g_assert_cmpfloat (fabs (height_at (f, 10.0, 15.0) - 1.0), <, 1e-6);
	lrg_editor_undo (f->editor);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
	/* a bed alone brings the ground that it needs, but not twice */
	(void) ask (f, "ground.create", "{'kind':'ground-bed-mud'}", &keep);
	(void) ask (f, "ground.create", "{'kind':'ground-bed-snow','location':[12,0,0]}", &keep);
	g_assert_cmpuint (problems (f, NULL), ==, 0);
	refuses (f, "ground.create", "{'kind':'lava'}", "ground.items");
	(void) ask (f, "air.preset", "{'node':'Mud Bed','name':'Deep mud'}", &keep);
	/* let into the ground: thicker, not higher */
	a = json_object_get_array_member (ask (f, "ground.probe", "{'at':[0,0]}", &keep), "layers");
	g_assert_cmpfloat (fabs (json_object_get_double_member (json_array_get_object_element (a, 0), "thickness") - 0.8), <, 1e-3);
	g_assert_cmpfloat (fabs (height_at (f, 0.0, 0.0)), <, 1e-6);
	/* and from the menu */
	g_assert_true (lrg_editor_app_activate_action (f->app, "ground.create-bed-sand"));
	efx_frames (f, 2);
	g_assert_nonnull (lrg_editor_find_node (f->editor, "Sand Bed"));
}

/* Ground on a terrain is as high as that, also after the terrain was changed. */
static void
test_terrain (EditorAppFixture *f,
              gconstpointer     data)
{
	g_autoptr(JsonNode) keep = NULL;
	LrgNode            *node;
	LrgTerrainAsset    *asset;
	g_autofree gchar   *path = NULL;
	gdouble             was;

	open_level (f, LEVEL "  - name: Nothing\n");
	efx_ipc_ok (f, "{'id':1,'method':'terrain.create','params':{'name':'Hills'}}");
	node = lrg_editor_find_node (f->editor, "Hills");
	g_assert_nonnull (node);
	path = lrg_editor_terrain_node_path (f->editor, lrg_editor_scene_renderer_get_runtime_renderer (lrg_editor_app_get_scene_renderer (f->app)), node);
	asset = lrg_editor_terrain_store_get_terrain (f->editor, path, NULL);
	g_assert_nonnull (asset);
	(void) ask (f, "ground.create", "{'kind':'ground-field'}", &keep);
	g_assert_cmpuint (problems (f, NULL), ==, 0);
	was = height_at (f, 0.0, 0.0);
	efx_ipc_ok (f, "{'id':1,'method':'terrain.stroke','params':{'node':'Hills','tool':'raise','points':[[0,0]],'world':true,'radius':6,'strength':1}}");
	(void) ask (f, "ground.stroke", "{'mode':'raise','points':[[8,8]],'depth':0.1}", &keep);
	g_assert_cmpfloat (height_at (f, 0.0, 0.0), >, was + 0.01);
	/* it gives the terrain back when it goes */
	g_assert_true (lrg_editor_delete_node (f->editor, lrg_editor_find_node (f->editor, "Hills")));
	efx_frames (f, 3);
}

/* ----- With the hand ----- */

static void
camera_above (EditorAppFixture *f,
              gfloat            height)
{
	LrgEditorViewState  *vs = lrg_editor_app_get_view_state (f->app);
	LrgEditorViewCamera *cam = lrg_editor_view_state_get_camera (vs, 0);

	cam->view.orthographic = FALSE;
	cam->view_2d = FALSE;
	cam->view.position[0] = 0.0f;
	cam->view.position[1] = height;
	cam->view.position[2] = height * 0.6f;
	memset (cam->view.target, 0, sizeof cam->view.target);
	cam->view.up[0] = cam->view.up[2] = 0.0f;
	cam->view.up[1] = 1.0f;
	lrg_editor_view_state_camera_changed (vs, 0);
	efx_frames (f, 2);
}

static void
canvas_of (EditorAppFixture *f,
           gfloat            wx,
           gfloat            wz,
           gfloat           *x,
           gfloat           *y)
{
	const gfloat  world[3] = { wx, 0.0f, wz };
	LrgEditorView view;
	gfloat        rx, ry, rw, rh, u, v;

	lrg_editor_view_state_get_view (lrg_editor_app_get_view_state (f->app), 0, &view);
	g_assert_true (lrg_editor_view_project (&view, world, &u, &v, NULL));
	efx_viewport_rect (f, &rx, &ry, &rw, &rh);
	*x = rx + u * rw / view.width;
	*y = ry + v * rh / view.height;
}

static void
test_brush (EditorAppFixture *f,
            gconstpointer     data)
{
	LrgEditorGroundPanel *panel = lrg_editor_ground_panel_find (f->app);
	g_autoptr(JsonNode)   keep = NULL;
	guint                 steps;
	gfloat                x[2];
	gfloat                y[2];
	gdouble               radius;
	gdouble               dug;

	g_assert_nonnull (panel);
	/* no tool without ground */
	open_level (f, LEVEL "  - name: Nothing\n");
	lrg_editor_ground_panel_set_tool (panel, LRG_EDITOR_GROUND_TOOL_DIG);
	g_assert_cmpint (lrg_editor_ground_panel_get_tool (panel), ==, LRG_EDITOR_GROUND_TOOL_SELECT);
	open_level (f, PLAIN);
	if (efx_find (f, "viewport-split") == NULL)
	{
		LrgDockPanel           *dock = lrg_dock_area_get_panel (lrg_editor_app_get_dock (f->app), "viewport");
		LrgEditorViewportSplit *split = lrg_editor_viewport_split_new (f->app);

		lrg_dock_panel_set_child (dock, LRG_WIDGET (split));
		g_object_unref (split);
	}
	efx_frames (f, 3);
	camera_above (f, 14.0f);
	canvas_of (f, -2.0f, 0.0f, &x[0], &y[0]);
	canvas_of (f, 1.0f, 0.0f, &x[1], &y[1]);

	g_assert_true (lrg_editor_app_activate_action (f->app, "ground.tool-dig"));
	efx_frames (f, 2);
	g_assert_cmpint (lrg_editor_ground_panel_get_tool (panel), ==, LRG_EDITOR_GROUND_TOOL_DIG);
	g_assert_cmpstr (lrg_node_get_name (lrg_editor_selection_get_primary (lrg_editor_get_selection (f->editor))), ==, "Field");
	(void) ask (f, "ground.show", "{'strength':0.5,'depth':0.2}", &keep);
	efx_frames (f, 2);
	canvas_of (f, -2.0f, 0.0f, &x[0], &y[0]);
	canvas_of (f, 1.0f, 0.0f, &x[1], &y[1]);
	steps = lrg_editor_get_undo_count (f->editor);
	efx_drag (f, GRL_MOUSE_BUTTON_LEFT, x[0], y[0], x[1], y[1], 8);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, steps + 1u);
	dug = height_at (f, -0.5, 0.0);
	g_assert_cmpfloat (dug, <, -0.05);
	lrg_editor_undo (f->editor);
	efx_frames (f, 1);
	g_assert_cmpfloat (height_at (f, -0.5, 0.0), ==, 0.0);

	/* Ctrl turns it round */
	f->mods = LRG_INPUT_MODIFIER_CTRL;
	efx_drag (f, GRL_MOUSE_BUTTON_LEFT, x[0], y[0], x[1], y[1], 8);
	f->mods = LRG_INPUT_MODIFIER_NONE;
	g_assert_cmpfloat (height_at (f, -0.5, 0.0), >, 0.05);
	lrg_editor_undo (f->editor);

	/* it goes on while it is held, and Escape takes all of it back */
	steps = lrg_editor_get_undo_count (f->editor);
	efx_move (f, x[0], y[0]);
	efx_button (f, x[0], y[0], GRL_MOUSE_BUTTON_LEFT, TRUE);
	efx_frames (f, 5);
	dug = height_at (f, -2.0, 0.0);
	efx_frames (f, 30);
	g_assert_cmpfloat (height_at (f, -2.0, 0.0), <, dug - 0.01);
	efx_key (f, GRL_KEY_ESCAPE, LRG_INPUT_MODIFIER_NONE);
	efx_button (f, x[0], y[0], GRL_MOUSE_BUTTON_LEFT, FALSE);
	g_assert_cmpfloat (height_at (f, -2.0, 0.0), ==, 0.0);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, steps);

	radius = json_object_get_double_member (ask (f, "ground.show", "{}", &keep), "radius");
	efx_move (f, x[0] + 1.0f, y[0]);
	efx_key (f, GRL_KEY_RIGHT_BRACKET, LRG_INPUT_MODIFIER_NONE);
	g_assert_cmpfloat (json_object_get_double_member (ask (f, "ground.show", "{}", &keep), "radius"), >, radius);

	/* a charge by a click, in its own time; Escape drops it, the next one the tool */
	lrg_editor_ground_panel_set_tool (panel, LRG_EDITOR_GROUND_TOOL_CHARGE);
	g_assert_cmpint (lrg_editor_ground_panel_get_page (panel), ==, LRG_EDITOR_GROUND_PAGE_TRY);
	efx_click (f, x[0], y[0]);
	efx_frames (f, 60);
	g_assert_cmpfloat (height_at (f, -2.0, 0.0), <, -0.1);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, steps);
	efx_key (f, GRL_KEY_ESCAPE, LRG_INPUT_MODIFIER_NONE);
	g_assert_cmpfloat (height_at (f, -2.0, 0.0), ==, 0.0);
	lrg_editor_ground_panel_set_tool (panel, LRG_EDITOR_GROUND_TOOL_WHEEL);
	efx_drag (f, GRL_MOUSE_BUTTON_LEFT, x[0], y[0], x[1], y[1], 5);
	efx_frames (f, 10);
	g_assert_cmpfloat (height_at (f, -0.5, 0.0), <, -0.001);
	g_assert_true (lrg_editor_app_activate_action (f->app, "ground.drop"));
	g_assert_cmpfloat (height_at (f, -0.5, 0.0), ==, 0.0);
	efx_key (f, GRL_KEY_ESCAPE, LRG_INPUT_MODIFIER_NONE);
	g_assert_cmpint (lrg_editor_ground_panel_get_tool (panel), ==, LRG_EDITOR_GROUND_TOOL_SELECT);

	/* what is selected decides */
	lrg_editor_ground_panel_set_tool (panel, LRG_EDITOR_GROUND_TOOL_RAISE);
	lrg_editor_select (f->editor, lrg_editor_find_node (f->editor, "Mud"), FALSE);
	efx_frames (f, 2);
	g_assert_cmpint (lrg_editor_ground_panel_get_tool (panel), ==, LRG_EDITOR_GROUND_TOOL_SELECT);
}

static void
test_panel (EditorAppFixture *f,
            gconstpointer     data)
{
	static const gchar *const pages[] = { "brush", "here", "try", "ground", "check" };
	LrgEditorGroundPanel     *panel = lrg_editor_ground_panel_find (f->app);
	g_autoptr(JsonNode)       keep = NULL;
	guint                     i;

	open_level (f, PLAIN);
	for (i = 0; i < G_N_ELEMENTS (pages); i++)
	{
		g_autofree gchar *params = g_strdup_printf ("{'page':'%s'}", pages[i]);
		g_autofree gchar *chip = g_strconcat ("ground-page-", pages[i], NULL);

		g_assert_cmpstr (json_object_get_string_member (ask (f, "ground.show", params, &keep), "page"), ==, pages[i]);
		efx_frames (f, 3);
		g_assert_cmpuint ((guint) lrg_editor_ground_panel_get_page (panel), ==, i);
		g_assert_nonnull (efx_find (f, chip));
	}
	efx_click_widget (f, efx_find (f, "ground-page-brush"));
	g_assert_cmpint (lrg_editor_ground_panel_get_page (panel), ==, LRG_EDITOR_GROUND_PAGE_BRUSH);
	efx_click_widget (f, efx_find (f, "ground-soil-snow"));
	g_assert_cmpstr (json_object_get_string_member (ask (f, "ground.show", "{}", &keep), "soil"), ==, "snow");
	efx_click_widget (f, efx_find (f, "ground-tool-paint"));
	g_assert_cmpint (lrg_editor_ground_panel_get_tool (panel), ==, LRG_EDITOR_GROUND_TOOL_PAINT);
	g_assert_true (lrg_editor_ground_panel_get_lines (panel));
	g_assert_true (lrg_editor_app_activate_action (f->app, "ground.lines"));
	g_assert_false (lrg_editor_ground_panel_get_lines (panel));
	lrg_editor_ground_panel_set_lines (panel, TRUE);
	lrg_editor_ground_panel_set_page (panel, LRG_EDITOR_GROUND_PAGE_CHECK);
	refuses (f, "ground.show", "{'page':'nothing'}", "brush");
	{
		/* one more is a panel like it, but has not the actions */
		LrgEditorGroundPanel *more = g_object_ref_sink (lrg_editor_ground_panel_new (f->app));

		g_assert_true (lrg_editor_ground_panel_find (f->app) == panel);
		g_object_unref (more);
	}
}

/* ----- Playing ----- */

static void
test_play (EditorAppFixture *f,
           gconstpointer     data)
{
	g_autoptr(JsonNode)   keep = NULL;
	g_autoptr(GPtrArray)  all = NULL;
	LrgWorld3D           *world;
	LrgGround            *ground;
	gdouble               dug;

	open_level (f, PLAIN);
	(void) ask (f, "ground.stroke", "{'mode':'dig','points':[[0,0]],'depth':0.3,'strength':1}", &keep);
	dug = height_at (f, 0.0, 0.0);
	g_assert_cmpfloat (dug, <, -0.2);
	/* nothing is saved, and it plays with it */
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.start"));
	efx_frames (f, 5);
	world = lrg_editor_play_session_get_world3d (lrg_editor_app_get_play_session (f->app));
	g_assert_nonnull (world);
	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_GROUND_COMPONENT);
	g_assert_cmpuint (all->len, ==, 1);
	ground = lrg_ground_component_get_ground (g_ptr_array_index (all, 0));
	g_assert_cmpfloat (fabs (lrg_ground_get_height (ground, 0.0, 0.0) - dug), <, 0.001);
	/* what the game does to it stays there */
	(void) lrg_ground_dig (ground, 3.0, 3.0, 1.0, -0.3, NULL);
	lrg_ground_component_reset (g_ptr_array_index (all, 0));
	g_assert_cmpfloat (fabs (lrg_ground_get_height (ground, 0.0, 0.0) - dug), <, 0.001);
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.stop"));
	efx_frames (f, 2);
	g_assert_cmpfloat (height_at (f, 0.0, 0.0), ==, dug);
	g_assert_cmpfloat (height_at (f, 3.0, 3.0), ==, 0.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	SetTraceLogLevel (LOG_WARNING);
	g_test_add ("/editor-app-ground/info", EditorAppFixture, NULL, efx_setup, test_info, efx_teardown);
	g_test_add ("/editor-app-ground/stroke", EditorAppFixture, NULL, efx_setup, test_stroke, efx_teardown);
	g_test_add ("/editor-app-ground/modes", EditorAppFixture, NULL, efx_setup, test_modes, efx_teardown);
	g_test_add ("/editor-app-ground/save", EditorAppFixture, NULL, efx_setup, test_save, efx_teardown);
	g_test_add ("/editor-app-ground/damaged", EditorAppFixture, NULL, efx_setup, test_damaged, efx_teardown);
	g_test_add ("/editor-app-ground/try", EditorAppFixture, NULL, efx_setup, test_try, efx_teardown);
	g_test_add ("/editor-app-ground/problems", EditorAppFixture, NULL, efx_setup, test_problems, efx_teardown);
	g_test_add ("/editor-app-ground/create", EditorAppFixture, NULL, efx_setup, test_create, efx_teardown);
	g_test_add ("/editor-app-ground/terrain", EditorAppFixture, NULL, efx_setup, test_terrain, efx_teardown);
	g_test_add ("/editor-app-ground/brush", EditorAppFixture, NULL, efx_setup, test_brush, efx_teardown);
	g_test_add ("/editor-app-ground/panel", EditorAppFixture, NULL, efx_setup, test_panel, efx_teardown);
	g_test_add ("/editor-app-ground/play", EditorAppFixture, NULL, efx_setup, test_play, efx_teardown);
	return g_test_run ();
}
