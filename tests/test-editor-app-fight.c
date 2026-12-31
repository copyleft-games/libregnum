/* test-editor-app-fight.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * People with guns in lrgeditor, frame by frame without a window: the fight.* methods, a fight that
 * is worked out on another thread, what is found wrong, and the page Fighters of the Life panel.
 */

#include "editor-app-fixture.h"
#include <math.h>

#define FLOOR \
	"  - name: Floor\n    transform: {location: [0, -0.5, 0]}\n    visual: {kind: primitive, primitive: cube, params: {size_x: 80, size_y: 1, size_z: 80}}\n" \
	"    physics: {body: static, shapes: [{kind: box, half_extents: [40, 0.5, 40]}]}\n"
#define LIFE "  - name: Life\n    components:\n      - {type: life3d, props: {hour: 12}}\n"
#define SOMEBODY(name, x, z, turn, more) \
	"  - name: " name "\n    transform: {location: [" x ", 0, " z "], rotation: [0, " turn ", 0]}\n    components:\n" \
	"      - {type: creature3d, props: {species: soldier}}\n      - {type: fighter3d, props: {" more "}}\n"
#define GUN(name) \
	"    children:\n      - name: " name "\n        transform: {location: [0, 1.4, -0.4]}\n        components:\n          - {type: firearm3d, props: {firearm: rifle-556}}\n" \
	"        children:\n          - name: " name "Muzzle\n            transform: {location: [0, 0.03, -0.6]}\n            components:\n              - {type: air-gun3d, props: {profile: rifle-556}}\n"
#define WALL(name, x, z, thick, made) \
	"  - name: " name "\n    transform: {location: [" x ", 1, " z "]}\n    components:\n      - {type: weight3d, props: {made-of: " made "}}\n" \
	"    physics: {body: static, shapes: [{kind: box, half_extents: [1, 1, " thick "]}]}\n"

/* Ada has brick beside her, Bo a board; both look at each other over 25 m */
#define LEVEL \
	"type: level\nname: range\ndefault_view: 3d\nmaterials: {trajectory: on, tracking: on}\nnodes:\n" LIFE FLOOR \
	SOMEBODY ("Ada", "0", "0", "0", "team: red, courage: 0.4") GUN ("AdaGun") SOMEBODY ("Bo", "0", "-25", "3.14159", "team: blue, range: 120") GUN ("BoGun") \
	WALL ("Bricks", "2", "-1", "0.2", "brick") WALL ("Board", "-2", "-24", "0.01", "plywood") \
	"  - name: Thing\n    transform: {location: [20, 0, 20]}\n"

static void
open_text (EditorAppFixture *f,
           const gchar      *text)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;

	if (!g_file_test (f->project, G_FILE_TEST_IS_DIR))
		g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Range", &error));
	g_assert_no_error (error);
	path = g_build_filename (f->project, "levels", "range.rlevel", NULL);
	g_assert_true (g_file_set_contents (path, text, -1, &error));
	efx_ipc_ok (f, "{'id':1,'method':'level.open','params':{'path':'levels/range.rlevel','force':true}}");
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
part (EditorAppFixture *f,
      const gchar      *name,
      const gchar      *type)
{
	return lrg_node_find_component (node (f, name), type);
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

/* Lets the editor go on until the last fight.run has ended.  Returns what job.status says then. */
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

/* fight.run with @params, to its end.  Returns the timeline. */
static JsonNode *
run_fight (EditorAppFixture *f,
           const gchar      *params)
{
	g_autofree gchar   *request = g_strdup_printf ("{'id':91,'method':'fight.run','params':%s}", params);
	g_autoptr(JsonNode) job = efx_ipc_result (f, request);
	g_autoptr(JsonNode) done = NULL;
	JsonObject         *o;

	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (job), "kind"), ==, "fight.run");
	done = wait_for_job (f);
	o = json_node_get_object (done);
	if (g_strcmp0 (json_object_get_string_member (o, "state"), "done") != 0)
		g_error ("%s", json_to_string (done, TRUE));
	return json_node_copy (json_object_get_member (o, "result"));
}

static JsonObject *
object (JsonNode    *result,
        const gchar *key)
{
	return json_object_get_object_member (json_node_get_object (result), key);
}

static guint
length (JsonNode    *result,
        const gchar *list)
{
	return json_array_get_length (json_object_get_array_member (json_node_get_object (result), list));
}

static gboolean
truth (JsonObject  *o,
       const gchar *key)
{
	return json_object_get_boolean_member (o, key);
}

static gdouble
of (JsonObject  *o,
    const gchar *key)
{
	return json_object_get_double_member (o, key);
}

/* how many events of a kind there are */
static guint
events (JsonNode    *result,
        const gchar *kind)
{
	JsonArray *all = json_object_get_array_member (json_node_get_object (result), "events");
	guint      i, n = 0;

	for (i = 0; i < json_array_get_length (all); i++)
		n += g_strcmp0 (json_object_get_string_member (json_array_get_object_element (all, i), "kind"), kind) == 0 ? 1u : 0u;
	return n;
}

static void
print_events (JsonNode *result)
{
	JsonArray *all = json_object_get_array_member (json_node_get_object (result), "events");
	guint      i;

	for (i = 0; i < json_array_get_length (all); i++)
		g_test_message ("%7.3f s  %-9s %s", of (json_array_get_object_element (all, i), "time"), json_object_get_string_member (json_array_get_object_element (all, i), "kind"),
		                json_object_get_string_member (json_array_get_object_element (all, i), "text"));
	g_test_message ("took %.1f s", number (result, "took"));
}

static void
test_methods (EditorAppFixture *f,
              gconstpointer     data)
{
	g_autoptr(JsonNode) list = NULL, ada = NULL, bo = NULL, run = NULL;

	(void) data;
	(void) events; (void) truth; (void) length; (void) object; (void) refused; (void) finds; (void) called; (void) entry; (void) part; /* TMP */
	open_text (f, LEVEL);
	list = efx_ipc_result (f, "{'id':2,'method':'fight.list'}");
	g_test_message ("%s", json_to_string (list, TRUE));
	ada = efx_ipc_result (f, "{'id':3,'method':'fight.info','params':{'node':'Ada'}}");
	g_test_message ("%s", json_to_string (ada, TRUE));
	bo = efx_ipc_result (f, "{'id':3,'method':'fight.info','params':{'node':'Bo'}}");
	g_test_message ("%s", json_to_string (bo, TRUE));
	run = run_fight (f, "{'seconds':30}");
	print_events (run);
	g_test_message ("%s", json_to_string (run, TRUE));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add ("/editor-app-fight/methods", EditorAppFixture, NULL, efx_setup, test_methods, efx_teardown);
	return g_test_run ();
}
