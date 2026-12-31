/* test-editor-app-fire.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Fire in lrgeditor, frame by frame without a window: the fire.* methods, a house that is burnt
 * down on another thread, what is found wrong, and the panel Fire.
 */

#include "editor-app-fixture.h"
#include <math.h>

#define LEVEL \
	"type: level\nname: yard\ndefault_view: 3d\nnodes:\n" \
	"  - name: Floor\n    transform: {location: [0, -0.5, 0]}\n    components:\n" \
	"      - {type: rigid-body3d, props: {body-kind: static}}\n" \
	"      - {type: collider3d, props: {kind: box, half-extent-x: 40, half-extent-y: 0.5, half-extent-z: 40}}\n" \
	"  - name: Pyre\n    transform: {location: [0, 0.3, 0]}\n    components:\n" \
	"      - {type: flame3d, props: {material: pine, watts: 400000, radius: 0.5, growth: 10, mass: 1.5}}\n" \
	"  - name: Bale\n    transform: {location: [1.3, 0.3, 0]}\n    children:\n" \
	"      - name: BaleFire\n        components:\n" \
	"          - {type: flame3d, props: {material: straw, watts: 900000, radius: 0.6, lit: false, catches: true, growth: 20, mass: 2}}\n" \
	"  - name: Cells\n    transform: {location: [20, 0, 0]}\n    components: [{type: fire3d, props: {lit: false}}]\n" \
	"  - name: Tar\n    transform: {location: [24, 0, 0]}\n    components: [{type: shimmer3d}]\n" \
	"  - name: Thing\n"

static void
open_text (EditorAppFixture *f,
           const gchar      *text)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;

	if (!g_file_test (f->project, G_FILE_TEST_IS_DIR))
		g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Yard", &error));
	g_assert_no_error (error);
	path = g_build_filename (f->project, "levels", "yard.rlevel", NULL);
	g_assert_true (g_file_set_contents (path, text, -1, &error));
	efx_ipc_ok (f, "{'id':1,'method':'level.open','params':{'path':'levels/yard.rlevel','force':true}}");
	efx_frames (f, 2);
}

static LrgNode *
node (EditorAppFixture *f,
      const gchar      *name)
{
	LrgNode *n = lrg_editor_find_node (f->editor, name);

	g_assert_nonnull (n);
	return n;
}

static LrgComponentDesc *
fire (EditorAppFixture *f,
      const gchar      *name)
{
	return lrg_node_find_component (node (f, name), "flame3d");
}

static gdouble
number (JsonNode    *result,
        const gchar *key)
{
	return json_object_get_double_member (json_node_get_object (result), key);
}

static JsonObject *
entry (JsonNode    *result,
       const gchar *list,
       guint        index)
{
	return json_array_get_object_element (json_object_get_array_member (json_node_get_object (result), list), index);
}

/* the one that is called so, or NULL */
static JsonObject *
called (JsonNode    *result,
        const gchar *list,
        const gchar *name)
{
	JsonArray *all = json_object_get_array_member (json_node_get_object (result), list);
	guint      i;

	for (i = 0; i < json_array_get_length (all); i++)
		if (g_strcmp0 (json_object_get_string_member (json_array_get_object_element (all, i), "name"), name) == 0)
			return json_array_get_object_element (all, i);
	return NULL;
}

static gboolean
finds (JsonNode    *result,
       const gchar *kind)
{
	JsonArray *all = json_object_get_array_member (json_node_get_object (result), "findings");
	guint      i;

	for (i = 0; i < json_array_get_length (all); i++)
		if (g_strcmp0 (json_object_get_string_member (json_array_get_object_element (all, i), "kind"), kind) == 0)
			return TRUE;
	return FALSE;
}

static void
refused (EditorAppFixture *f,
         const gchar      *request,
         const gchar      *says)
{
	g_autofree gchar *reply = efx_ipc (f, request);

	if (strstr (reply, "\"error\"") == NULL || strstr (reply, says) == NULL)
		g_error ("%s -> %s", request, reply);
}

/* Lets the editor go on until the last fire.run has ended.  Returns what job.status says then. */
static JsonNode *
wait_for_job (EditorAppFixture *f)
{
	const gint64 last = g_get_monotonic_time () + 600 * G_USEC_PER_SEC;

	for (;;)
	{
		g_autoptr(JsonNode) now = efx_ipc_result (f, "{'id':90,'method':'job.status'}");

		if (g_strcmp0 (json_object_get_string_member (json_node_get_object (now), "state"), "running") != 0)
			return g_steal_pointer (&now);
		g_assert_cmpint (g_get_monotonic_time (), <, last);
		efx_frame (f);
		g_usleep (2000);
	}
}

/* fire.run with @params, to its end.  Returns the timeline. */
static JsonNode *
run_fire (EditorAppFixture *f,
          const gchar      *params)
{
	g_autofree gchar   *request = g_strdup_printf ("{'id':91,'method':'fire.run','params':%s}", params);
	g_autoptr(JsonNode) job = efx_ipc_result (f, request);
	g_autoptr(JsonNode) done = NULL;
	JsonObject         *o;

	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (job), "kind"), ==, "fire.run");
	done = wait_for_job (f);
	o = json_node_get_object (done);
	if (g_strcmp0 (json_object_get_string_member (o, "state"), "done") != 0)
		g_error ("%s", json_to_string (done, TRUE));
	return json_node_copy (json_object_get_member (o, "result"));
}

static void
test_methods (EditorAppFixture *f,
              gconstpointer     data)
{
	g_autoptr(JsonNode) list = NULL, pine = NULL, wet = NULL, foam = NULL, petrol = NULL, bale = NULL;
	JsonObject         *o;

	(void) data;
	open_text (f, LEVEL);
	list = efx_ipc_result (f, "{'id':2,'method':'fire.list'}");
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (json_node_get_object (list), "in_level")), ==, 4);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (json_node_get_object (list), "things")), ==, 7);
	o = called (list, "in_level", "Pyre");
	g_assert_cmpstr (json_object_get_string_member (o, "material"), ==, "pine");
	g_assert_true (json_object_get_boolean_member (o, "lit"));
	g_assert_false (json_object_get_boolean_member (o, "catches"));
	o = called (list, "in_level", "BaleFire");
	g_assert_cmpfloat (json_object_get_double_member (o, "watts"), ==, 9e5);
	g_assert_false (json_object_get_boolean_member (o, "lit"));
	g_assert_true (json_object_get_boolean_member (o, "catches"));
	g_assert_cmpstr (json_object_get_string_member (called (list, "in_level", "Cells"), "type"), ==, "fire3d");
	g_assert_false (json_object_get_boolean_member (called (list, "in_level", "Cells"), "lit"));
	g_assert_cmpstr (json_object_get_string_member (called (list, "in_level", "Tar"), "type"), ==, "shimmer3d");

	/* pine as the page about burning has it: 8 kW/m2, 17 s at 35 */
	pine = efx_ipc_result (f, "{'id':3,'method':'fire.info','params':{'material':'pine','watts':1000000,'radius':0.5,'mass':10}}");
	g_assert_cmpfloat_with_epsilon (number (pine, "critical_kw_m2"), 8.0, 1.0);
	g_assert_false (json_object_has_member (entry (pine, "ignition", 0), "never"));
	g_assert_cmpfloat (json_object_get_double_member (entry (pine, "ignition", 2), "kw_m2"), ==, 35.0);
	g_assert_cmpfloat_with_epsilon (json_object_get_double_member (entry (pine, "ignition", 2), "seconds"), 17.0, 2.0);
	/* Heskestad for 1 MW on 1 m: 0.235 * 1000^0.4 - 1.02 */
	g_assert_cmpfloat_with_epsilon (number (pine, "flame_height"), 2.70, 0.01);
	/* a third of it on all sides, and no more than in flames */
	g_assert_cmpfloat_with_epsilon (json_object_get_double_member (entry (pine, "shines", 2), "kw_m2"), 6.56, 0.02);
	g_assert_cmpfloat (json_object_get_double_member (entry (pine, "shines", 0), "kw_m2"), ==, 60.0);
	/* 123 MJ at 1 MW, and its last third dies down */
	g_assert_cmpfloat (number (pine, "lasts"), >, 123.0);
	g_assert_cmpfloat (number (pine, "lasts"), <, 400.0);
	/* what is wet has less heat and more smoke, and takes longer */
	wet = efx_ipc_result (f, "{'id':4,'method':'fire.info','params':{'material':'pine','moisture':0.6,'watts':1000000}}");
	g_assert_cmpfloat (number (wet, "heat_mj_kg"), <, number (pine, "heat_mj_kg"));
	g_assert_cmpfloat (number (wet, "soot_share"), >, number (pine, "soot_share"));
	g_assert_cmpfloat (json_object_get_double_member (entry (wet, "ignition", 2), "seconds"), >, 40.0);
	g_assert_false (json_object_has_member (json_node_get_object (wet), "lasts"));
	/* nothing makes it burn that is weaker than its critical flux */
	foam = efx_ipc_result (f, "{'id':5,'method':'fire.info','params':{'material':'polyethylene'}}");
	g_assert_false (json_object_has_member (entry (foam, "ignition", 0), "seconds"));
	/* a kind has its own heat, for its mass too */
	petrol = efx_ipc_result (f, "{'id':6,'method':'fire.info','params':{'kind':'petrol','watts':1000000,'mass':10}}");
	g_assert_cmpfloat (number (petrol, "heat_mj_kg"), >, 40.0);
	g_assert_cmpfloat (number (petrol, "lasts"), >, 3.0 * number (pine, "lasts"));
	/* the thing that a fire is in will do for it */
	bale = efx_ipc_result (f, "{'id':7,'method':'fire.info','params':{'node':'Bale'}}");
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (bale), "name"), ==, "BaleFire");
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (bale), "material"), ==, "straw");
	refused (f, "{'id':8,'method':'fire.info'}", "Which");
	refused (f, "{'id':9,'method':'fire.info','params':{'node':'Thing'}}", "flame3d");
	refused (f, "{'id':10,'method':'fire.info','params':{'node':'Nothing'}}", "Nothing");
	refused (f, "{'id':11,'method':'fire.info','params':{'material':'granite'}}", "does not burn");
	refused (f, "{'id':12,'method':'fire.info','params':{'material':'phlogiston'}}", "phlogiston");
	refused (f, "{'id':13,'method':'fire.info','params':{'material':'pine','watts':-1}}", "watts");
	refused (f, "{'id':14,'method':'fire.info','params':{'kind':'magic'}}", "petrol");
}

static void
test_give (EditorAppFixture *f,
           gconstpointer     data)
{
	static const gchar *const things[] = { "candle", "torch", "log", "dustbin", "armchair", "sofa", "car" };
	guint                     i;

	(void) data;
	open_text (f, LEVEL);
	efx_ipc_ok (f, "{'id':2,'method':'fire.give','params':{'node':'Thing','thing':'armchair'}}");
	g_assert_cmpstr (g_value_get_string (lrg_component_desc_get_value (fire (f, "Thing"), "material")), ==, "soft-foam");
	g_assert_cmpfloat (g_value_get_double (lrg_component_desc_get_value (fire (f, "Thing"), "watts")), ==, 7e5);
	g_assert_false (g_value_get_boolean (lrg_component_desc_get_value (fire (f, "Thing"), "lit")));
	/* one that there is becomes another thing */
	efx_ipc_ok (f, "{'id':3,'method':'fire.give','params':{'node':'Thing','thing':'log'}}");
	g_assert_cmpfloat_with_epsilon (g_value_get_float (lrg_component_desc_get_value (fire (f, "Thing"), "length")), 0.4f, 1e-6f);
	g_assert_true (g_value_get_boolean (lrg_component_desc_get_value (fire (f, "Thing"), "lit")));
	/* and each is one step */
	lrg_editor_undo (f->editor);
	g_assert_cmpfloat (g_value_get_double (lrg_component_desc_get_value (fire (f, "Thing"), "watts")), ==, 7e5);
	lrg_editor_undo (f->editor);
	g_assert_null (fire (f, "Thing"));
	lrg_editor_redo (f->editor);
	g_assert_nonnull (fire (f, "Thing"));
	/* nothing is wrong with any of them */
	for (i = 0; i < G_N_ELEMENTS (things); i++)
	{
		g_autofree gchar   *request = g_strdup_printf ("{'id':4,'method':'fire.give','params':{'node':'Thing','thing':'%s'}}", things[i]);
		g_autoptr(JsonNode) wrong = NULL, info = NULL;
		g_autofree gchar   *text = NULL;

		efx_ipc_ok (f, request);
		wrong = efx_ipc_result (f, "{'id':5,'method':'fire.problems','params':{'node':'Thing'}}");
		text = json_to_string (wrong, FALSE);
		if (json_array_get_length (json_object_get_array_member (json_node_get_object (wrong), "findings")) != 0)
			g_error ("%s: %s", things[i], text);
		info = efx_ipc_result (f, "{'id':6,'method':'fire.info','params':{'node':'Thing'}}");
		g_test_message ("%-9s %8.0f W, flames of %.2f m, %.2f MW/m2, lasts %.0f min", things[i], number (info, "watts"), number (info, "flame_height"), number (info, "mw_m2"),
		                number (info, "lasts") / 60.0);
	}
	refused (f, "{'id':7,'method':'fire.give','params':{'node':'Thing','thing':'volcano'}}", "armchair");
	refused (f, "{'id':8,'method':'fire.give','params':{'node':'Nothing','thing':'log'}}", "Nothing");
	refused (f, "{'id':9,'method':'fire.give','params':{'node':'Thing'}}", "thing");
}

static void
test_problems (EditorAppFixture *f,
               gconstpointer     data)
{
	static const gchar *const plain[] = { "no-air", "flames" };
	static const gchar *const all[] = { "material", "watts", "radius", "mass", "growth", "layers", "flames", "fuels", "pane", "name" };
	g_autoptr(JsonNode)       few = NULL, many = NULL, one = NULL, good = NULL;
	guint                     i;

	(void) data;
	open_text (f, LEVEL);
	few = efx_ipc_result (f, "{'id':2,'method':'fire.problems'}");
	for (i = 0; i < G_N_ELEMENTS (plain); i++)
		g_assert_true (finds (few, plain[i]));
	g_assert_false (finds (few, "layers"));
	refused (f, "{'id':3,'method':'fire.problems','params':{'node':'Thing'}}", "flame3d");

	open_text (f, "type: level\nname: yard\ndefault_view: 3d\nnodes:\n"
	              "  - name: Air\n    components: [{type: air-flow3d}]\n"
	              "  - name: Glass\n    components: [{type: air-pane3d}]\n"
	              "  - name: Stone\n    components: [{type: flame3d, props: {material: granite, watts: 100000, radius: 0.2}}]\n"
	              "  - name: Magic\n    components: [{type: flame3d, props: {material: phlogiston, watts: 0, radius: 0.2}}]\n"
	              "  - name: Wide\n    components: [{type: flame3d, props: {kind: petrol, watts: 1000, radius: 2, lit: false, catches: true}}]\n"
	              "  - name: Jet\n    components: [{type: flame3d, props: {kind: gas, watts: 5000000, radius: 0.2}}]\n"
	              "  - name: A\n    components: [{type: flame3d, props: {kind: alcohol, watts: 100000, radius: 0.2}}]\n"
	              "  - name: B\n    components: [{type: flame3d, props: {kind: rubber, watts: 100000, radius: 0.2}}]\n"
	              "  - name: C\n    components: [{type: flame3d, props: {kind: oil, watts: 100000, radius: 0.2}}]\n");
	many = efx_ipc_result (f, "{'id':4,'method':'fire.problems'}");
	for (i = 0; i < G_N_ELEMENTS (all); i++)
		if (!finds (many, all[i]))
			g_error ("%s is not found: %s", all[i], json_to_string (many, TRUE));
	g_assert_false (finds (many, "no-air"));
	/* the worst comes first */
	g_assert_cmpstr (json_object_get_string_member (entry (many, "findings", 0), "severity"), ==, "error");
	one = efx_ipc_result (f, "{'id':5,'method':'fire.problems','params':{'node':'Jet'}}");
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (json_node_get_object (one), "findings")), ==, 1);
	g_assert_true (finds (one, "radius"));

	/* the house of the example is as it should be */
	{
		g_autofree gchar *path = g_canonicalize_filename ("../data/house-fire.rlevel", NULL);
		g_autofree gchar *request = g_strdup_printf ("{'id':6,'method':'level.open','params':{'path':'%s','force':true}}", path);
		g_autofree gchar *text = NULL;

		efx_ipc_ok (f, request);
		good = efx_ipc_result (f, "{'id':7,'method':'fire.problems'}");
		text = json_to_string (good, FALSE);
		g_test_message ("%s", text);
		g_assert_cmpuint (json_array_get_length (json_object_get_array_member (json_node_get_object (good), "findings")), ==, 0);
	}
}

/* A fire in the open lights what stands beside it, burns out, and never flashes over. */
static void
test_yard (EditorAppFixture *f,
           gconstpointer     data)
{
	g_autoptr(JsonNode)  out = NULL, again = NULL, stopped = NULL;
	g_autofree gchar    *before = NULL, *after = NULL, *text = NULL;
	JsonObject          *pyre, *bale;

	(void) data;
	open_text (f, LEVEL);
	before = lrg_editor_serialize (f->editor);
	/* what burns already needs nobody to light it */
	out = run_fire (f, "{'seconds':120,'every':12}");
	pyre = called (out, "fires", "Pyre");
	bale = called (out, "fires", "BaleFire");
	text = json_to_string (out, FALSE);
	g_test_message ("%s", text);
	g_assert_cmpfloat (number (out, "seconds"), ==, 120.0);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (json_node_get_object (out), "samples")), ==, 11);
	g_assert_cmpfloat (json_object_get_double_member (pyre, "caught"), ==, 0.0);
	g_assert_cmpstr (json_object_get_string_member (pyre, "phase"), ==, "out");
	g_assert_cmpfloat (json_object_get_double_member (pyre, "burnt_out"), >, 10.0);
	g_assert_cmpfloat (json_object_get_double_member (bale, "caught"), >, 1.0);
	g_assert_cmpfloat (json_object_get_double_member (bale, "caught"), <, json_object_get_double_member (pyre, "burnt_out"));
	g_assert_cmpfloat (json_object_get_double_member (bale, "peak_watts"), >, 5e5);
	g_assert_false (json_object_has_member (json_node_get_object (out), "flashover"));
	g_assert_nonnull (strstr (json_object_get_string_member (json_node_get_object (out), "no_flashover"), "air-flow3d"));
	g_assert_cmpstr (json_object_get_string_member (entry (out, "events", 0), "kind"), ==, "lit");
	/* the level is as it was, and it comes out the same each time */
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
	again = run_fire (f, "{'seconds':120,'every':12}");
	json_object_remove_member (json_node_get_object (out), "took");
	json_object_remove_member (json_node_get_object (again), "took");
	g_assert_true (json_node_equal (out, again));
	/* also while the same level plays in the editor */
	{
		g_autoptr(JsonNode) beside = NULL;

		efx_ipc_ok (f, "{'id':20,'method':'play.start'}");
		beside = run_fire (f, "{'seconds':120,'every':12}");
		efx_ipc_ok (f, "{'id':21,'method':'play.stop'}");
		json_object_remove_member (json_node_get_object (beside), "took");
		g_assert_true (json_node_equal (out, beside));
	}

	/* one at a time, and it can be stopped */
	efx_ipc_ok (f, "{'id':3,'method':'fire.run','params':{'light':'Bale','seconds':1800}}");
	refused (f, "{'id':4,'method':'fire.run'}", "already");
	efx_ipc_ok (f, "{'id':5,'method':'job.cancel'}");
	stopped = wait_for_job (f);
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (stopped), "state"), ==, "cancelled");

	refused (f, "{'id':6,'method':'fire.run','params':{'light':'Nothing'}}", "Nothing");
	refused (f, "{'id':7,'method':'fire.run','params':{'light':'Thing'}}", "flame3d");
	refused (f, "{'id':8,'method':'fire.run','params':{'seconds':1801}}", "seconds");
	refused (f, "{'id':9,'method':'fire.run','params':{'every':0}}", "every");
	lrg_component_desc_set_boolean (fire (f, "Pyre"), "lit", FALSE);
	refused (f, "{'id':10,'method':'fire.run'}", "say what is lit");
	/* cells of a fire3d can be lit as well */
	{
		g_autoptr(JsonNode) cells = run_fire (f, "{'light':'Cells','seconds':2}");

		g_assert_cmpstr (json_object_get_string_member (entry (cells, "events", 0), "text"), ==, "Cells is lit");
	}
	open_text (f, "type: level\nname: yard\ndefault_view: 3d\nnodes:\n  - name: Thing\n");
	refused (f, "{'id':11,'method':'fire.run'}", "Nothing in this level");
}

/* The house of the example, as it burns there. */
static void
test_house (EditorAppFixture *f,
            gconstpointer     data)
{
	g_autofree gchar   *path = g_canonicalize_filename ("../data/house-fire.rlevel", NULL);
	g_autofree gchar   *request = g_strdup_printf ("{'id':1,'method':'level.open','params':{'path':'%s','force':true}}", path);
	g_autoptr(JsonNode) out = NULL;
	JsonArray          *samples, *events;
	JsonObject         *window;
	gdouble             hottest = 0.0, most = 0.0, least = 100.0;
	guint               i, k, caught = 0;

	(void) data;
	efx_ipc_ok (f, request);
	efx_frames (f, 2);
	refused (f, "{'id':2,'method':'fire.run'}", "say what is lit");
	out = run_fire (f, "{'light':'Sofa','seconds':135}");
	events = json_object_get_array_member (json_node_get_object (out), "events");
	for (i = 0; i < json_array_get_length (events); i++)
		g_test_message ("%5.1f s  %s", json_object_get_double_member (json_array_get_object_element (events, i), "time"),
		                json_object_get_string_member (json_array_get_object_element (events, i), "text"));
	samples = json_object_get_array_member (json_node_get_object (out), "samples");
	for (i = 0; i < json_array_get_length (samples); i++)
	{
		JsonObject *one = json_array_get_object_element (samples, i);
		JsonArray  *rooms = json_object_get_array_member (one, "rooms");
		GString    *line = g_string_new (NULL);

		most = MAX (most, json_object_get_double_member (one, "watts"));
		for (k = 0; k < json_array_get_length (rooms); k++)
		{
			JsonObject *room = json_array_get_object_element (rooms, k);

			hottest = MAX (hottest, json_object_get_double_member (room, "high"));
			least = MIN (least, json_object_get_double_member (room, "oxygen"));
			g_string_append_printf (line, "  room %d: %.0f and %.0f C, %.1f %%", (gint) json_object_get_int_member (room, "room"), json_object_get_double_member (room, "high"),
			                        json_object_get_double_member (room, "low"), json_object_get_double_member (room, "oxygen"));
		}
		g_test_message ("%5.1f s %6.0f kW%s", json_object_get_double_member (one, "time"), 1e-3 * json_object_get_double_member (one, "watts"), line->str);
		g_string_free (line, TRUE);
	}
	g_test_message ("135 s of fire took %.1f s", number (out, "took"));
	window = called (out, "panes", "Window");
	g_assert_nonnull (window);
	g_assert_true (json_object_has_member (window, "broke"));
	g_assert_cmpfloat (json_object_get_double_member (window, "broke"), >, 60.0);
	g_assert_cmpfloat (json_object_get_double_member (window, "broke"), <, 100.0);
	g_assert_cmpfloat (number (out, "flashover"), >, 60.0);
	g_assert_cmpfloat (number (out, "flashover"), <, 130.0);
	g_assert_false (json_object_has_member (json_node_get_object (out), "no_flashover"));
	for (i = 0; i < 8; i++)
		caught += json_object_has_member (entry (out, "fires", i), "caught") ? 1u : 0u;
	g_assert_cmpuint (caught, >=, 3);
	g_assert_cmpfloat (most, >, 2.5e6);
	g_assert_cmpfloat (most, <, 1.2e7);
	g_assert_cmpfloat (hottest, >, 700.0);
	g_assert_cmpfloat (hottest, <, 1300.0);
	g_assert_cmpfloat (least, <, 10.0);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (json_node_get_object (out), "rooms")), >=, 2);
}

static LrgEditorFirePanel *
panel_of (EditorAppFixture *f)
{
	LrgDockPanel *dock = lrg_dock_area_get_panel (lrg_editor_app_get_dock (f->app), LRG_EDITOR_FIRE_PANEL_ID);

	g_assert_nonnull (dock);
	return LRG_EDITOR_FIRE_PANEL (lrg_dock_panel_get_child (dock));
}

static guint
rows_of (EditorAppFixture *f,
         const gchar      *table)
{
	return g_list_model_get_n_items (lrg_table_get_model (LRG_TABLE (efx_find (f, table))));
}

static gboolean
act (EditorAppFixture *f,
     const gchar      *action)
{
	const gboolean done = lrg_editor_actions_activate (lrg_editor_app_get_actions (f->app), action);

	efx_frames (f, 2);
	return done;
}

static void
says (EditorAppFixture *f,
      const gchar      *words)
{
	const gchar *text = lrg_editor_fire_panel_get_advice (panel_of (f));

	if (strstr (text, words) == NULL)
		g_error ("'%s' is not in: %s", words, text);
}

static void
test_panel (EditorAppFixture *f,
            gconstpointer     data)
{
	static const gchar *const gives[] = { "fire.give-candle", "fire.give-torch", "fire.give-log", "fire.give-dustbin", "fire.give-armchair", "fire.give-sofa", "fire.give-car" };
	static const gdouble      watts[] = { 80.0, 4e3, 15e3, 150e3, 700e3, 1.7e6, 5e6 };
	LrgEditorFirePanel       *panel = panel_of (f);
	g_autoptr(JsonNode)       done = NULL;
	g_autoptr(GError)         error = NULL;
	guint                     i;

	(void) data;
	open_text (f, LEVEL);
	g_assert_true (act (f, "fire.show-panel"));
	says (f, "Select a fire");
	g_assert_cmpuint (rows_of (f, "fire-table"), ==, 2);
	g_assert_false (lrg_editor_fire_panel_give (panel, "log", &error));
	g_assert_nonnull (error);
	g_clear_error (&error);

	/* each button makes the selected node burn like that, and each is a step */
	lrg_editor_select (f->editor, node (f, "Thing"), FALSE);
	efx_frames (f, 20);
	says (f, "No flame3d yet");
	for (i = 0; i < G_N_ELEMENTS (gives); i++)
	{
		g_assert_true (act (f, gives[i]));
		g_assert_cmpfloat (g_value_get_double (lrg_component_desc_get_value (fire (f, "Thing"), "watts")), ==, watts[i]);
	}
	g_assert_cmpuint (rows_of (f, "fire-table"), ==, 3);
	says (f, "Catches fire above");
	g_test_message ("%s", lrg_editor_fire_panel_get_advice (panel));
	for (i = 0; i < G_N_ELEMENTS (gives); i++)
		lrg_editor_undo (f->editor);
	g_assert_null (fire (f, "Thing"));
	efx_click_widget (f, efx_find (f, "fire-is-sofa"));
	efx_frames (f, 2);
	g_assert_cmpfloat (g_value_get_double (lrg_component_desc_get_value (fire (f, "Thing"), "watts")), ==, 1.7e6);
	g_assert_false (lrg_editor_fire_panel_give (panel, "volcano", &error));
	g_clear_error (&error);
	/* lit, and put out again */
	g_assert_true (act (f, "fire.light"));
	g_assert_true (g_value_get_boolean (lrg_component_desc_get_value (fire (f, "Thing"), "lit")));
	g_assert_true (act (f, "fire.light"));
	g_assert_false (g_value_get_boolean (lrg_component_desc_get_value (fire (f, "Thing"), "lit")));
	lrg_editor_undo (f->editor);
	lrg_editor_undo (f->editor);
	lrg_editor_undo (f->editor);
	g_assert_null (fire (f, "Thing"));

	/* what is wrong; who clicks it is taken to its node */
	g_assert_true (act (f, "fire.problems"));
	g_assert_cmpuint (rows_of (f, "fire-words"), ==, 2);
	g_assert_true (lrg_widget_get_visible (efx_find (f, "fire-words")));
	g_assert_false (lrg_widget_get_visible (efx_find (f, "fire-chart")));
	lrg_table_select (LRG_TABLE (efx_find (f, "fire-words")), 0);
	efx_frames (f, 2);
	says (f, "There is no air-flow3d");

	/* before there is anything to tell of */
	g_assert_true (act (f, "fire.events"));
	says (f, "press Run");
	lrg_editor_select (f->editor, node (f, "Bale"), FALSE);
	g_assert_true (lrg_editor_fire_panel_run (panel, 120.0, &error));
	g_assert_no_error (error);
	g_assert_false (lrg_editor_fire_panel_run (panel, 120.0, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	done = wait_for_job (f);
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (done), "state"), ==, "done");
	efx_frames (f, 40);
	says (f, "There is no air-flow3d, so there are no rooms");
	/* pyre and bale burn, and burn out */
	g_assert_cmpuint (rows_of (f, "fire-words"), ==, 4);
	g_assert_true (lrg_widget_get_visible (efx_find (f, "fire-chart")));
	/* the first line is about the pyre */
	lrg_table_select (LRG_TABLE (efx_find (f, "fire-words")), 0);
	g_assert_true (lrg_editor_selection_get_primary (lrg_editor_get_selection (f->editor)) == node (f, "Pyre"));
	efx_click_widget (f, efx_find (f, "fire-view-fires"));
	efx_frames (f, 2);
	g_assert_cmpstr (lrg_table_get_cell_text (LRG_TABLE (efx_find (f, "fire-table")), 0, 4), ==, "0:00");

	/* by the button, which stops it, too */
	g_assert_true (act (f, "fire.fires"));
	lrg_spin_box_set_value (LRG_SPIN_BOX (efx_find (f, "fire-seconds")), 1800.0);
	efx_click_widget (f, efx_find (f, "fire-run"));
	efx_frames (f, 20);
	g_assert_true (act (f, "fire.run"));
	json_node_unref (wait_for_job (f));
	efx_frames (f, 40);
	g_test_message ("%s", lrg_editor_fire_panel_get_advice (panel));

	/* one of one's own */
	{
		LrgEditorFirePanel *other = g_object_ref_sink (lrg_editor_fire_panel_new (f->app));

		g_assert_nonnull (lrg_editor_fire_panel_get_advice (other));
		g_object_unref (other);
	}

	/* while it plays it is told of, and can be lit there */
	lrg_editor_select (f->editor, node (f, "Pyre"), FALSE);
	efx_ipc_ok (f, "{'id':20,'method':'play.start'}");
	efx_frames (f, 60);
	says (f, "It burns: ");
	g_test_message ("%s", lrg_editor_fire_panel_get_advice (panel));
	g_assert_true (act (f, "fire.light"));
	says (f, "It does not burn");
	/* the level that is made is not touched by that */
	g_assert_null (lrg_component_desc_get_value (fire (f, "Pyre"), "lit"));
	efx_ipc_ok (f, "{'id':21,'method':'play.stop'}");
	efx_frames (f, 30);
	g_assert_null (strstr (lrg_editor_fire_panel_get_advice (panel), "It does not burn"));

	/* another level has no such fire */
	open_text (f, "type: level\nname: yard\ndefault_view: 3d\nnodes:\n  - name: Thing\n");
	efx_frames (f, 20);
	g_assert_cmpuint (rows_of (f, "fire-table"), ==, 0);
	g_assert_true (act (f, "fire.events"));
	says (f, "press Run");
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add ("/editor-app-fire/methods", EditorAppFixture, NULL, efx_setup, test_methods, efx_teardown);
	g_test_add ("/editor-app-fire/give", EditorAppFixture, NULL, efx_setup, test_give, efx_teardown);
	g_test_add ("/editor-app-fire/problems", EditorAppFixture, NULL, efx_setup, test_problems, efx_teardown);
	g_test_add ("/editor-app-fire/yard", EditorAppFixture, NULL, efx_setup, test_yard, efx_teardown);
	g_test_add ("/editor-app-fire/panel", EditorAppFixture, NULL, efx_setup, test_panel, efx_teardown);
	g_test_add ("/editor-app-fire/house", EditorAppFixture, NULL, efx_setup, test_house, efx_teardown);
	return g_test_run ();
}
