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

/* ----- Who fights ----- */

static void
test_give (EditorAppFixture *f,
           gconstpointer     data)
{
	static const gchar *const names[] = { "guard", "soldier", "recruit", "veteran" };
	g_autoptr(JsonNode)       list = NULL, plain = NULL;
	g_autofree gchar         *before = NULL, *after = NULL;
	JsonObject               *o;
	gdouble                   courage[4];
	guint                     i;

	(void) data;
	open_text (f, LEVEL);
	list = efx_ipc_result (f, "{'id':2,'method':'fight.list'}");
	g_assert_cmpuint (length (list, "in_level"), ==, 2);
	g_assert_cmpuint (length (list, "presets"), ==, 4);
	g_assert_true (truth (json_node_get_object (list), "tracking"));
	g_assert_false (truth (json_node_get_object (list), "smoke_hides"));
	o = called (list, "in_level", "Bo");
	g_assert_cmpstr (json_object_get_string_member (o, "team"), ==, "blue");
	g_assert_cmpstr (json_object_get_string_member (o, "gun"), ==, "rifle-556");
	g_assert_cmpstr (json_object_get_string_member (o, "gun_node"), ==, lrg_node_get_guid (node (f, "Bo/BoGun")));
	g_assert_cmpfloat (of (o, "range"), ==, 120.0);
	/* what the level does not say is what the engine has */
	g_assert_cmpfloat (of (o, "reaction"), ==, 0.4);
	g_assert_cmpfloat (of (o, "patience"), ==, 25.0);

	/* a level without anybody gets a life with the first one, and all of it goes with one undo */
	open_text (f, "type: level\nname: range\ndefault_view: 3d\nnodes:\n" FLOOR "  - name: Thing\n  - name: Walker\n    components:\n      - {type: creature3d, props: {species: person, lift: 0.5}}\n");
	before = lrg_editor_serialize (f->editor);
	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		g_autofree gchar *request = g_strdup_printf ("{'id':3,'method':'fight.give','params':{'node':'Thing','preset':'%s','team':'green'}}", names[i]);

		efx_ipc_ok (f, request);
		(void) node (f, "Life");
		g_clear_pointer (&list, json_node_unref);
		list = efx_ipc_result (f, "{'id':4,'method':'fight.list'}");
		o = called (list, "in_level", "Thing");
		g_assert_cmpstr (json_object_get_string_member (o, "species"), ==, "soldier");
		g_assert_cmpstr (json_object_get_string_member (o, "team"), ==, "green");
		g_assert_false (json_object_has_member (o, "gun"));
		courage[i] = of (o, "courage");
		efx_ipc_ok (f, "{'id':5,'method':'edit.undo'}");
		g_clear_pointer (&after, g_free);
		after = lrg_editor_serialize (f->editor);
		g_assert_cmpstr (before, ==, after);
	}
	g_assert_cmpfloat (courage[2], <, courage[1]);
	g_assert_cmpfloat (courage[1], <, courage[3]);
	/* a person becomes a soldier and keeps the rest; without a word of a team they keep theirs */
	efx_ipc_ok (f, "{'id':6,'method':'fight.give','params':{'node':'Walker','preset':'guard','team':'red'}}");
	efx_ipc_ok (f, "{'id':7,'method':'fight.give','params':{'node':'Walker','preset':'veteran'}}");
	g_assert_nonnull (part (f, "Walker", "fighter3d"));
	g_assert_nonnull (lrg_component_desc_get_value (part (f, "Walker", "creature3d"), "lift"));
	plain = efx_ipc_result (f, "{'id':8,'method':'fight.list'}");
	o = called (plain, "in_level", "Walker");
	g_assert_cmpstr (json_object_get_string_member (o, "species"), ==, "soldier");
	g_assert_cmpstr (json_object_get_string_member (o, "team"), ==, "red");
	g_assert_cmpfloat (of (o, "patience"), ==, 60.0);
	refused (f, "{'id':9,'method':'fight.give','params':{'node':'Thing','preset':'hero'}}", "veteran");
	refused (f, "{'id':10,'method':'fight.give','params':{'node':'Thing'}}", "preset");
	refused (f, "{'id':11,'method':'fight.give','params':{'node':'Nobody','preset':'guard'}}", "Nobody");
	refused (f, "{'id':12,'method':'fight.info','params':{'node':'Thing'}}", "fight.give");
}

/* What they see and want, and their cover: by the same law that fighter3d goes by. */
static void
test_info (EditorAppFixture *f,
           gconstpointer     data)
{
	g_autoptr(JsonNode) ada = NULL, bo = NULL, alone = NULL, dead = NULL;
	g_autofree gchar   *before = NULL, *after = NULL;
	JsonObject         *cover, *thing;

	(void) data;
	open_text (f, LEVEL);
	before = lrg_editor_serialize (f->editor);
	ada = efx_ipc_result (f, "{'id':2,'method':'fight.info','params':{'node':'Ada'}}");
	g_test_message ("%s; %s", json_object_get_string_member (json_node_get_object (ada), "why"), json_object_get_string_member (object (ada, "cover"), "text"));
	g_assert_false (truth (json_node_get_object (ada), "playing"));
	g_assert_true (truth (json_node_get_object (ada), "lives"));
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (ada), "does"), ==, "fight");
	g_assert_nonnull (strstr (json_object_get_string_member (json_node_get_object (ada), "why"), "Bo"));
	g_assert_cmpstr (json_object_get_string_member (object (ada, "sees"), "what"), ==, "Bo");
	g_assert_cmpstr (json_object_get_string_member (object (ada, "sees"), "node"), ==, lrg_node_get_guid (node (f, "Bo")));
	g_assert_cmpfloat_with_epsilon (of (object (ada, "sees"), "distance"), 25.0, 0.5);
	cover = object (ada, "cover");
	g_assert_true (truth (cover, "found"));
	g_assert_false (truth (cover, "covered"));
	g_assert_cmpstr (json_object_get_string_member (cover, "against"), ==, "Bo");
	thing = json_object_get_object_member (cover, "behind");
	g_assert_cmpstr (json_object_get_string_member (thing, "node"), ==, lrg_node_get_guid (node (f, "Bricks")));
	g_assert_cmpstr (json_object_get_string_member (thing, "made_of"), ==, "brick");
	/* 0.4 m, and a little more at a slant */
	g_assert_cmpfloat (of (thing, "thickness"), >=, 0.4);
	g_assert_cmpfloat (of (thing, "thickness"), <, 0.42);
	g_assert_cmpfloat (of (thing, "needs"), >, 0.03);
	g_assert_cmpfloat (of (thing, "needs"), <, 0.2);

	bo = efx_ipc_result (f, "{'id':3,'method':'fight.info','params':{'node':'Bo/BoGun'}}");
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (bo), "name"), ==, "Bo");
	cover = object (bo, "cover");
	g_test_message ("%s", json_object_get_string_member (cover, "text"));
	g_assert_false (truth (cover, "found"));
	g_assert_false (json_object_has_member (cover, "behind"));
	thing = json_object_get_object_member (cover, "too_thin");
	g_assert_cmpstr (json_object_get_string_member (thing, "made_of"), ==, "plywood");
	g_assert_cmpfloat (of (thing, "needs"), >, of (thing, "thickness"));
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
	refused (f, "{'id':4,'method':'fight.info'}", "Who");

	/* somebody alone waits, and there is nobody to hide from */
	open_text (f, "type: level\nname: range\ndefault_view: 3d\nnodes:\n" LIFE FLOOR SOMEBODY ("Ada", "0", "0", "0", "team: red"));
	alone = efx_ipc_result (f, "{'id':5,'method':'fight.info'}");
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (alone), "does"), ==, "wait");
	g_assert_false (json_object_has_member (json_node_get_object (alone), "sees"));
	g_assert_false (json_object_has_member (object (alone, "cover"), "against"));
	/* and nobody lives without a life3d */
	open_text (f, "type: level\nname: range\ndefault_view: 3d\nnodes:\n" FLOOR SOMEBODY ("Ada", "0", "0", "0", "team: red"));
	dead = efx_ipc_result (f, "{'id':6,'method':'fight.info'}");
	g_assert_false (truth (json_node_get_object (dead), "lives"));
	g_assert_nonnull (strstr (json_object_get_string_member (json_node_get_object (dead), "why"), "life3d"));
}

/* ----- A fight ----- */

/* the first event of a kind, or NULL */
static JsonObject *
first (JsonNode    *result,
       const gchar *kind)
{
	JsonArray *all = json_object_get_array_member (json_node_get_object (result), "events");
	guint      i;

	for (i = 0; i < json_array_get_length (all); i++)
		if (g_strcmp0 (json_object_get_string_member (json_array_get_object_element (all, i), "kind"), kind) == 0)
			return json_array_get_object_element (all, i);
	return NULL;
}

static void
test_run (EditorAppFixture *f,
          gconstpointer     data)
{
	g_autoptr(JsonNode) one = NULL, two = NULL, job = NULL, stopped = NULL;
	g_autofree gchar   *before = NULL, *after = NULL;
	JsonArray          *all;
	JsonObject         *o;
	gdouble             last = 0.0;
	guint               i;

	(void) data;
	open_text (f, LEVEL);
	before = lrg_editor_serialize (f->editor);
	one = run_fight (f, "{'seconds':25}");
	print_events (one);
	g_assert_cmpfloat_with_epsilon (number (one, "seconds"), 25.0, 0.02);
	g_assert_cmpuint (length (one, "fighters"), ==, 2);
	g_assert_cmpuint (length (one, "sides"), ==, 2);
	o = called (one, "fighters", "Ada");
	g_assert_cmpfloat (of (o, "saw"), <, 1.0);
	g_assert_cmpint (json_object_get_int_member (o, "shots"), >, 5);
	g_assert_cmpfloat (of (called (one, "fighters", "Bo"), "fear"), >, 0.3);
	g_assert_cmpuint (events (one, "sees"), >=, 2);
	g_assert_cmpuint (events (one, "fires"), >, 2);
	g_assert_cmpuint (events (one, "hides"), >=, 1);
	/* they see before they shoot, and are told of in order */
	g_assert_cmpfloat (of (first (one, "sees"), "time"), <, of (first (one, "fires"), "time"));
	all = json_object_get_array_member (json_node_get_object (one), "events");
	for (i = 0; i < json_array_get_length (all); i++)
	{
		g_assert_cmpfloat (of (json_array_get_object_element (all, i), "time"), >=, last);
		last = of (json_array_get_object_element (all, i), "time");
	}
	/* the same again: a fight is worked out, not played with dice */
	two = run_fight (f, "{'seconds':25}");
	json_object_remove_member (json_node_get_object (one), "took");
	json_object_remove_member (json_node_get_object (two), "took");
	{
		g_autofree gchar *a = json_to_string (one, FALSE), *b = json_to_string (two, FALSE);

		g_assert_cmpstr (a, ==, b);
	}
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);

	/* one at a time, and it can be stopped */
	job = efx_ipc_result (f, "{'id':20,'method':'fight.run','params':{'seconds':300}}");
	refused (f, "{'id':21,'method':'fight.run'}", "already");
	efx_ipc_ok (f, "{'id':22,'method':'job.cancel'}");
	stopped = wait_for_job (f);
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (stopped), "state"), ==, "cancelled");
	refused (f, "{'id':23,'method':'fight.run','params':{'seconds':0}}", "seconds");
	refused (f, "{'id':24,'method':'fight.run','params':{'smoke':[1,2]}}", "smoke");
	open_text (f, "type: level\nname: range\ndefault_view: 3d\nnodes:\n" LIFE FLOOR);
	refused (f, "{'id':25,'method':'fight.run'}", "fighter3d");
}

/* A grenade beside somebody makes them run; a dry gun is loaded. */
static void
test_extras (EditorAppFixture *f,
             gconstpointer     data)
{
	g_autoptr(JsonNode) run = NULL, smoke = NULL;

	(void) data;
	open_text (f, LEVEL);
	run = run_fight (f, "{'seconds':3,'throw':[1.2,0.1,0.6]}");
	print_events (run);
	g_assert_cmpuint (events (run, "grenade"), ==, 1);
	g_assert_cmpuint (events (run, "flees"), >=, 1);
	g_assert_cmpstr (json_object_get_string_member (first (run, "flees"), "node"), ==, lrg_node_get_guid (node (f, "Ada")));
	g_assert_nonnull (strstr (json_object_get_string_member (first (run, "flees"), "text"), "grenade"));
	/* nobody sees through it for long */
	{
		g_autofree gchar *text = g_strdup (LEVEL);
		gchar            *at = strstr (text, "tracking: on}");
		g_autofree gchar *hides = NULL;

		*at = '\0';
		hides = g_strconcat (text, "smoke-hides: on}", at + strlen ("tracking: on}"), NULL);
		open_text (f, hides);
	}
	smoke = run_fight (f, "{'seconds':20,'smoke':[0,0.2,-12]}");
	print_events (smoke);
	g_assert_cmpuint (events (smoke, "searches"), >=, 1);
}

/* ----- What will not work ----- */

static void
test_problems (EditorAppFixture *f,
               gconstpointer     data)
{
#define TOP "type: level\nname: range\ndefault_view: 3d\n"
#define BARE(name, more) "  - name: " name "\n    components:\n      - {type: fighter3d, props: {" more "}}\n"
	static const struct { const gchar *kind; const gchar *level; } cases[] = {
		{ "creature", TOP "nodes:\n" LIFE BARE ("Ada", "team: red") },
		{ "gun", TOP "nodes:\n" LIFE SOMEBODY ("Ada", "0", "0", "0", "team: red") },
		{ "gun", TOP "nodes:\n" LIFE SOMEBODY ("Ada", "0", "0", "0", "team: red") "      - {type: shooter3d, props: {gun: Rifle}}\n" },
		{ "person", TOP "nodes:\n" LIFE SOMEBODY ("Ada", "0", "0", "0", "team: red") "      - {type: shooter3d, props: {gun: AdaGun}}\n" GUN ("AdaGun") },
		{ "muzzle", TOP "nodes:\n" LIFE SOMEBODY ("Ada", "0", "0", "0", "team: red") "      - {type: firearm3d, props: {firearm: rifle-556}}\n" },
		{ "life", TOP "nodes:\n" SOMEBODY ("Ada", "0", "0", "0", "team: red") GUN ("AdaGun") },
		{ "sides", TOP "nodes:\n" LIFE SOMEBODY ("Ada", "0", "0", "0", "team: red") GUN ("AdaGun") SOMEBODY ("Bo", "0", "-9", "0", "team: red") GUN ("BoGun") },
		{ "sides", TOP "nodes:\n" LIFE SOMEBODY ("Ada", "0", "0", "0", "courage: 1") GUN ("AdaGun") },
		{ "species", TOP "nodes:\n" LIFE BARE ("Ada", "team: red") "      - {type: creature3d, props: {species: person}}\n" },
		{ "tracking", TOP "nodes:\n" LIFE SOMEBODY ("Ada", "0", "0", "0", "team: red") "  - name: Player\n    components: [{type: walker3d}]\n" },
		{ "smoke-hides", TOP "nodes:\n" LIFE SOMEBODY ("Ada", "0", "0", "0", "team: red") "  - name: Tin\n    components: [{type: smoke3d}]\n" },
		{ "smoke-hides", TOP "nodes:\n" LIFE SOMEBODY ("Ada", "0", "0", "0", "team: red") "  - name: Can\n    components: [{type: grenade3d, props: {kind: smoke}}]\n" }
	};
	g_autoptr(JsonNode) good = NULL, one = NULL, none = NULL, quiet = NULL;
	guint               i;

	(void) data;
	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(JsonNode) now = NULL;

		open_text (f, cases[i].level);
		now = efx_ipc_result (f, "{'id':2,'method':'fight.problems'}");
		if (!finds (now, cases[i].kind))
			g_error ("%s is not in %s", cases[i].kind, json_to_string (now, TRUE));
	}
	/* nothing of it where all is well, or where nobody fights */
	open_text (f, LEVEL);
	good = efx_ipc_result (f, "{'id':3,'method':'fight.problems'}");
	g_assert_cmpuint (length (good, "findings"), ==, 0);
	open_text (f, TOP "nodes:\n" FLOOR "  - name: Tin\n    components: [{type: smoke3d}]\n  - name: Player\n    components: [{type: walker3d}]\n");
	none = efx_ipc_result (f, "{'id':4,'method':'fight.problems'}");
	g_assert_cmpuint (length (none, "findings"), ==, 0);
	/* with switches, foes and a frag instead of smoke */
	open_text (f, TOP "materials: {tracking: on, smoke-hides: on}\nnodes:\n" LIFE SOMEBODY ("Ada", "0", "0", "0", "foes: player") GUN ("AdaGun")
	              "  - name: Tin\n    components: [{type: smoke3d}]\n  - name: Player\n    components: [{type: walker3d}]\n");
	quiet = efx_ipc_result (f, "{'id':5,'method':'fight.problems'}");
	g_assert_cmpuint (length (quiet, "findings"), ==, 0);
	/* of one of them */
	open_text (f, TOP "nodes:\n" LIFE SOMEBODY ("Ada", "0", "0", "0", "team: red") GUN ("AdaGun") SOMEBODY ("Bo", "0", "-9", "0", "team: blue"));
	one = efx_ipc_result (f, "{'id':6,'method':'fight.problems','params':{'node':'Ada'}}");
	g_assert_false (finds (one, "gun"));
	refused (f, "{'id':7,'method':'fight.problems','params':{'node':'Life'}}", "fighter3d");
}

/* ----- The page ----- */

static void
play_for (EditorAppFixture *f,
          guint             frames)
{
	guint i;

	for (i = 0; i < frames; i++)
	{
		efx_frame (f);
		g_usleep (5000);
	}
}

static void
test_page (EditorAppFixture *f,
           gconstpointer     data)
{
	g_autoptr(LrgDebugDraw) draw = lrg_debug_draw_new ();
	g_autoptr(LrgPaintList) list = lrg_paint_list_new ();
	g_autoptr(JsonNode)     done = NULL;
	LrgEditorLifePanel     *panel;
	LrgEditorView           view;
	guint                   all, more;
	gfloat                  x, y, w, h;

	(void) data;
	open_text (f, LEVEL);
	panel = lrg_editor_life_panel_find (f->app);
	lrg_editor_view_init_default (&view, 1280.0f, 720.0f);
	efx_ipc_ok (f, "{'id':2,'method':'life.show','params':{'page':'fighters','overlay':'fight'}}");
	g_assert_cmpint (lrg_editor_life_panel_get_page (panel), ==, LRG_EDITOR_LIFE_PAGE_FIGHTERS);
	g_assert_cmpint (lrg_editor_life_panel_get_overlay (panel), ==, LRG_EDITOR_LIFE_OVERLAY_FIGHT);
	/* the level is looked at once it has been still for a moment */
	g_usleep (650000);
	efx_frames (f, 4);
	g_assert_false (lrg_widget_get_visible (efx_find (f, "fight-facts")));
	all = lrg_editor_life_panel_record_overlay (panel, draw);
	g_assert_cmpuint (all, >=, 4);
	g_assert_cmpuint (lrg_editor_life_panel_paint (panel, list, lrg_theme_get_default (), &view, 0.0f, 0.0f, 1.0f), >=, 1);
	/* the first of two rows is Ada */
	efx_rect_of (efx_find (f, "fight-people"), &x, &y, &w, &h);
	efx_click (f, x + 40.0f, y + 0.25f * h);
	efx_frames (f, 3);
	g_assert_true (lrg_editor_selection_get_primary (lrg_editor_get_selection (f->editor)) == node (f, "Ada"));
	g_assert_true (lrg_widget_get_visible (efx_find (f, "fight-facts")));
	/* range, whom they see, and cover */
	more = lrg_editor_life_panel_record_overlay (panel, draw);
	g_test_message ("%u things, %u with somebody selected", all, more);
	g_assert_cmpuint (more, >=, all + 5u);

	/* the chips and the actions */
	efx_click_widget (f, efx_find (f, "fight-drawn"));
	efx_frames (f, 2);
	g_assert_cmpint (lrg_editor_life_panel_get_overlay (panel), ==, LRG_EDITOR_LIFE_OVERLAY_NONE);
	g_assert_cmpuint (lrg_editor_life_panel_record_overlay (panel, draw), ==, 0);
	g_assert_true (lrg_editor_app_activate_action (f->app, "life.overlay-fight"));
	g_assert_cmpint (lrg_editor_life_panel_get_overlay (panel), ==, LRG_EDITOR_LIFE_OVERLAY_FIGHT);
	lrg_editor_select (f->editor, node (f, "Thing"), FALSE);
	efx_frames (f, 2);
	g_assert_true (lrg_editor_app_activate_action (f->app, "fight.give-recruit"));
	efx_frames (f, 2);
	g_assert_nonnull (part (f, "Thing", "fighter3d"));
	efx_ipc_ok (f, "{'id':3,'method':'edit.undo'}");
	g_assert_null (part (f, "Thing", "fighter3d"));
	g_assert_true (lrg_editor_app_activate_action (f->app, "fight.show-problems"));
	efx_frames (f, 2);
	g_assert_true (lrg_widget_get_visible (efx_find (f, "fight-problems")));

	/* a run from outside is followed, too: what came of it is shown */
	done = run_fight (f, "{'seconds':3}");
	efx_frames (f, 3);
	g_assert_true (lrg_widget_get_visible (efx_find (f, "fight-events")));
	efx_rect_of (efx_find (f, "fight-events"), &x, &y, &w, &h);
	g_assert_cmpfloat (h, >, 60.0f);
	g_assert_true (lrg_editor_app_activate_action (f->app, "fight.run"));
	efx_frames (f, 2);
	/* the same chip stops it */
	efx_click_widget (f, efx_find (f, "fight-run"));
	{
		g_autoptr(JsonNode) end = wait_for_job (f);

		g_test_message ("the run was %s", json_object_get_string_member (json_node_get_object (end), "state"));
	}
	efx_frames (f, 2);

	/* a level with nobody, and none at all */
	open_text (f, "type: level\nname: range\ndefault_view: 3d\nnodes:\n" FLOOR);
	g_assert_true (lrg_editor_app_activate_action (f->app, "fight.show-page"));
	g_usleep (650000);
	efx_frames (f, 3);
	g_assert_cmpuint (lrg_editor_life_panel_record_overlay (panel, draw), ==, 0);
}

/* While it plays: who fights now, prints and smoke. */
static void
test_play (EditorAppFixture *f,
           gconstpointer     data)
{
	g_autoptr(LrgDebugDraw) draw = lrg_debug_draw_new ();
	g_autoptr(JsonNode)     now = NULL, later = NULL;
	LrgEditorLifePanel     *panel;
	LrgWorld3D             *world;
	guint                   before, prints, i;

	(void) data;
	open_text (f, LEVEL);
	panel = lrg_editor_life_panel_find (f->app);
	lrg_editor_select (f->editor, node (f, "Ada"), FALSE);
	efx_ipc_ok (f, "{'id':2,'method':'life.show','params':{'page':'fighters','overlay':'fight'}}");
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.start"));
	play_for (f, 60);
	now = efx_ipc_result (f, "{'id':3,'method':'fight.info','params':{'node':'Ada'}}");
	g_test_message ("%s", json_object_get_string_member (json_node_get_object (now), "why"));
	g_assert_true (truth (json_node_get_object (now), "playing"));
	g_assert_true (json_object_has_member (json_node_get_object (now), "rounds"));
	g_assert_true (json_object_has_member (json_node_get_object (now), "cover"));
	before = lrg_editor_life_panel_record_overlay (panel, draw);
	g_assert_cmpuint (before, >=, 5);
	/* what walkers would leave, and what a grenade would */
	world = lrg_editor_play_session_get_world3d (lrg_editor_app_get_play_session (f->app));
	g_assert_nonnull (world);
	for (i = 0; i < 20; i++)
	{
		LrgTrailPrint one;

		memset (&one, 0, sizeof one);
		one.who = 0x80000001u;
		one.sole = 3;
		one.at[0] = 5.0 + 0.7 * i;
		one.clear = 1.0;
		one.fades = 100.0;
		one.time = lrg_world3d_get_fixed_time (world);
		g_assert_cmpuint (lrg_trail_add (lrg_trail_of (world), &one), >, 0);
	}
	play_for (f, 80);
	prints = lrg_editor_life_panel_record_overlay (panel, draw);
	g_test_message ("%u things, %u with a trail", before, prints);
	g_assert_cmpuint (prints, >=, before + 30u);
	{
		const gfloat at[3] = { 6.0f, 1.0f, 6.0f };

		lrg_smoke_veil_add (lrg_smoke_veil_of (world), at, 1.0, 100.0, 0.0);
	}
	play_for (f, 80);
	i = lrg_editor_life_panel_record_overlay (panel, draw);
	g_test_message ("%u things with a puff", i);
	g_assert_cmpuint (i, >=, prints);
	later = efx_ipc_result (f, "{'id':4,'method':'fight.info','params':{'node':'Bo'}}");
	g_assert_true (json_object_has_member (object (later, "cover"), "text"));
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.stop"));
	efx_frames (f, 4);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add ("/editor-app-fight/give", EditorAppFixture, NULL, efx_setup, test_give, efx_teardown);
	g_test_add ("/editor-app-fight/info", EditorAppFixture, NULL, efx_setup, test_info, efx_teardown);
	g_test_add ("/editor-app-fight/run", EditorAppFixture, NULL, efx_setup, test_run, efx_teardown);
	g_test_add ("/editor-app-fight/extras", EditorAppFixture, NULL, efx_setup, test_extras, efx_teardown);
	g_test_add ("/editor-app-fight/problems", EditorAppFixture, NULL, efx_setup, test_problems, efx_teardown);
	g_test_add ("/editor-app-fight/page", EditorAppFixture, NULL, efx_setup, test_page, efx_teardown);
	g_test_add ("/editor-app-fight/play", EditorAppFixture, NULL, efx_setup, test_play, efx_teardown);
	return g_test_run ();
}
