/* test-editor-app-blast.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Explosives in lrgeditor, frame by frame without a window: the blast.* methods, charges and
 * grenades that are set off on another thread, what is found wrong, and the panel Explosives.
 */

#include "editor-app-fixture.h"
#include <math.h>

#define FLOOR \
	"  - name: Floor\n    transform: {location: [0, -0.5, 0]}\n    visual: {kind: primitive, primitive: cube, params: {size_x: 80, size_y: 1, size_z: 80}}\n" \
	"    physics: {body: static, shapes: [{kind: box, half_extents: [40, 0.5, 40]}]}\n"

#define LEVEL \
	"type: level\nname: range\ndefault_view: 3d\nmaterials: {flames: on, breaking: on}\nnodes:\n" FLOOR \
	"  - name: Charge\n    transform: {location: [0, 0.2, 0]}\n    components:\n" \
	"      - {type: air-charge3d, props: {mass: 3, on-ground: true, walls: 0}}\n" \
	"  - name: Pool\n    transform: {location: [2, 0.05, 0]}\n    components:\n" \
	"      - {type: flame3d, props: {kind: petrol, watts: 200000, radius: 0.35}}\n" \
	"  - name: FarPool\n    transform: {location: [-30, 0.05, 0]}\n    components:\n" \
	"      - {type: flame3d, props: {kind: petrol, watts: 200000, radius: 0.35}}\n" \
	"  - name: Window\n    transform: {location: [0, 1.2, 6]}\n    components:\n" \
	"      - {type: air-pane3d, props: {size-x: 1, size-y: 1}}\n" \
	"  - name: Board\n    transform: {location: [-4, 1, 6]}\n    visual: {kind: primitive, primitive: cube, params: {size_x: 0.018, size_y: 1.7, size_z: 1.5}}\n" \
	"    physics: {body: static, shapes: [{kind: box, half_extents: [0.009, 0.85, 0.75]}]}\n" \
	"    components:\n      - {type: failure-panel3d, props: {made-of: plywood}}\n" \
	"  - name: Crate\n    transform: {location: [-3, 0.26, -1]}\n    visual: {kind: primitive, primitive: cube, params: {size_x: 0.5, size_y: 0.5, size_z: 0.5}}\n" \
	"    physics: {body: dynamic, mass: 12, shapes: [{kind: box, half_extents: [0.25, 0.25, 0.25]}]}\n" \
	"  - name: Grenade\n    transform: {location: [-6, 0.5, 6]}\n    components:\n" \
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 0.4}}\n" \
	"      - {type: collider3d, props: {kind: capsule, radius: 0.032, half-height: 0.006}}\n" \
	"      - {type: grenade3d, props: {kind: fragmentation, fuse: 1.5}}\n" \
	"  - name: Tin\n    transform: {location: [10, 0.1, 10]}\n    components:\n" \
	"      - {type: smoke3d, props: {rate: 8, lasts: 3, smoking: false}}\n" \
	"  - name: WellHead\n    transform: {location: [0, 0, -25]}\n    children:\n" \
	"      - name: Well\n        transform: {location: [0, 1.2, 0]}\n        components: [{type: blowout3d, props: {barrels: 7000, gas: 90, bore: 0.2, lit: true}}]\n" \
	"  - name: WellCharge\n    transform: {location: [3, 0.2, -25]}\n    components:\n" \
	"      - {type: air-charge3d, props: {mass: 110, on-ground: true, walls: 0}}\n" \
	"  - name: Thing\n    transform: {location: [0, 0.1, 20]}\n"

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

/* blast.run with @params, to its end.  Returns the timeline. */
static JsonNode *
run_blast (EditorAppFixture *f,
          const gchar      *params)
{
	g_autofree gchar   *request = g_strdup_printf ("{'id':91,'method':'blast.run','params':%s}", params);
	g_autoptr(JsonNode) job = efx_ipc_result (f, request);
	g_autoptr(JsonNode) done = NULL;
	JsonObject         *o;

	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (job), "kind"), ==, "blast.run");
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
	g_autoptr(JsonNode) list = NULL, charge = NULL, bare = NULL, air = NULL, frag = NULL, well = NULL, tin = NULL, more = NULL, flash = NULL;
	JsonObject         *o;
	LrgBlastWave        wave;
	LrgSnuffFire        fire;

	(void) data;
	open_text (f, LEVEL);
	list = efx_ipc_result (f, "{'id':2,'method':'blast.list'}");
	g_assert_cmpuint (length (list, "in_level"), ==, 5);
	g_assert_cmpuint (length (list, "things"), ==, 11);
	o = called (list, "in_level", "Charge");
	g_assert_cmpstr (json_object_get_string_member (o, "type"), ==, "air-charge3d");
	g_assert_cmpfloat (of (o, "tnt"), ==, 3.0);
	g_assert_false (json_object_has_member (o, "fuse"));
	o = called (list, "in_level", "Grenade");
	g_assert_cmpstr (json_object_get_string_member (o, "kind"), ==, "fragmentation");
	g_assert_cmpstr (json_object_get_string_member (o, "what"), ==, "frag grenade");
	g_assert_cmpfloat (of (o, "fuse"), ==, 1.5);
	g_assert_cmpfloat (of (o, "tnt"), >, 0.18);
	g_assert_true (truth (called (list, "in_level", "Well"), "lit"));
	g_assert_cmpfloat (of (called (list, "in_level", "Tin"), "rate"), ==, 8.0);

	/* the engine's own laws say the same at those distances */
	charge = efx_ipc_result (f, "{'id':3,'method':'blast.info','params':{'node':'Charge'}}");
	(void) lrg_blast_wave_init (&wave, 3.0, number (charge, "eardrums"), LRG_BLAST_BURST_GROUND);
	g_assert_cmpfloat_with_epsilon (wave.peak, lrg_blast_get_effect_pressure ("eardrum-1"), 50.0);
	(void) lrg_blast_wave_init (&wave, 3.0, number (charge, "windows"), LRG_BLAST_BURST_GROUND);
	g_assert_cmpfloat_with_epsilon (lrg_blast_get_window_probability (wave.peak, 1.0), 0.5, 0.01);
	g_assert_cmpfloat_with_epsilon (number (charge, "ball"), 1.75 * cbrt (3.0), 1e-4);
	g_assert_cmpfloat (number (charge, "lungs"), <, number (charge, "eardrums"));
	g_assert_cmpfloat (number (charge, "eardrums"), <, number (charge, "windows"));
	g_assert_cmpuint (length (charge, "effects"), ==, 10);
	g_assert_false (json_object_has_member (json_node_get_object (charge), "pieces"));
	/* the fires, the nearest first */
	g_assert_cmpuint (length (charge, "fires"), ==, 3);
	o = entry (charge, "fires", 0);
	g_assert_cmpstr (json_object_get_string_member (o, "name"), ==, "Pool");
	g_assert_cmpfloat_with_epsilon (of (o, "distance"), 2.0056, 1e-3);
	g_assert_true (truth (o, "out"));
	lrg_snuff_fire_init (&fire, 200e3, 0.7);
	g_assert_cmpfloat_with_epsilon (of (o, "needs_tnt"), lrg_snuff_get_charge (&fire, of (o, "distance"), LRG_BLAST_BURST_GROUND), 1e-4);
	g_assert_cmpfloat_with_epsilon (of (o, "spare_tnt"), 3.0 - of (o, "needs_tnt"), 1e-4);
	g_assert_cmpfloat (of (o, "speed"), >, of (o, "needs_speed"));
	g_assert_cmpfloat (of (o, "way"), >, of (o, "needs_way"));
	g_assert_false (json_object_has_member (o, "again_after"));
	o = called (charge, "fires", "FarPool");
	g_assert_false (truth (o, "out"));
	g_assert_cmpfloat (of (o, "spare_tnt"), <, 0.0);
	o = called (charge, "fires", "Well");
	g_assert_cmpstr (json_object_get_string_member (o, "type"), ==, "blowout3d");
	g_assert_cmpfloat (of (o, "again_after"), >, 5.0);

	/* without a node, and over what a node says */
	bare = efx_ipc_result (f, "{'id':4,'method':'blast.info','params':{'mass':14,'explosive':'comp-b','casing':'shell-105'}}");
	g_assert_cmpfloat_with_epsilon (number (bare, "tnt"), 14.0 * lrg_blast_get_equivalence ("comp-b"), 1e-4);
	g_assert_cmpfloat (of (object (bare, "pieces"), "harms_to"), >, of (object (bare, "pieces"), "likely_to"));
	g_assert_false (json_object_has_member (json_node_get_object (bare), "fires"));
	more = efx_ipc_result (f, "{'id':5,'method':'blast.info','params':{'node':'Charge','mass':3000}}");
	g_assert_cmpfloat_with_epsilon (number (more, "eardrums"), 10.0 * number (charge, "eardrums"), 0.05 * number (more, "eardrums"));
	/* in the air it is weaker */
	air = efx_ipc_result (f, "{'id':6,'method':'blast.info','params':{'node':'Charge','on_ground':false}}");
	g_assert_cmpfloat (number (air, "eardrums"), <, number (charge, "eardrums"));

	/* what the grenade3d puts on its entity is what is told of it */
	frag = efx_ipc_result (f, "{'id':7,'method':'blast.info','params':{'node':'Grenade'}}");
	o = object (frag, "pieces");
	g_test_message ("%d pieces, %d followed, %.0f m/s, the heaviest %.1f g; likely to %.1f m, harms to %.0f m", (gint) json_object_get_int_member (o, "count"),
	                (gint) json_object_get_int_member (o, "followed"), of (o, "speed"), of (o, "heaviest_g"), of (o, "likely_to"), of (o, "harms_to"));
	g_assert_cmpint (json_object_get_int_member (o, "count"), >, 800);
	g_assert_cmpint (json_object_get_int_member (o, "followed"), <=, 260);
	g_assert_cmpfloat (of (o, "likely_to"), >, 1.0);
	g_assert_cmpfloat (of (o, "likely_to"), <, 15.0);
	g_assert_cmpfloat (of (o, "harms_to"), >, 30.0);
	{
		g_autoptr(LrgWorld3D)          world = lrg_world3d_new ();
		g_autoptr(LrgEntity3D)         entity = lrg_entity3d_new_with_name ("Grenade");
		g_autoptr(LrgGrenadeComponent) grenade = lrg_grenade_component_new (LRG_GRENADE_KIND_FRAGMENTATION);
		LrgComponent                  *made;
		g_autofree gchar              *explosive = NULL, *casing = NULL;
		gdouble                        mass = 0.0;

		lrg_entity3d_add_component (entity, LRG_COMPONENT (grenade));
		lrg_world3d_add_entity (world, entity);
		lrg_world3d_step (world, 1.0f / 60.0f);
		made = lrg_entity3d_get_component (entity, LRG_TYPE_AIR_CHARGE_COMPONENT);
		g_assert_nonnull (made);
		g_object_get (made, "mass", &mass, "explosive", &explosive, "casing", &casing, NULL);
		g_assert_cmpfloat_with_epsilon (number (frag, "mass"), mass, 1e-9);
		g_assert_cmpstr (json_object_get_string_member (json_node_get_object (frag), "explosive"), ==, explosive);
		g_assert_cmpstr (json_object_get_string_member (o, "casing"), ==, casing);
	}

	/* the thing that a well stands in will do for it */
	well = efx_ipc_result (f, "{'id':8,'method':'blast.info','params':{'node':'WellHead'}}");
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (well), "name"), ==, "Well");
	g_test_message ("%.1f kg/s, %.0f m/s, %.0f m, flames of %.0f m, %.0f MW, hot after %.0f s, cools in %.0f s, %.0f kg from 3 m", number (well, "oil_kg_s"), number (well, "speed"),
	                number (well, "height"), number (well, "flames"), number (well, "megawatts"), number (well, "hot_after"), number (well, "cools_in"), number (well, "tnt_from_3m"));
	g_assert_cmpfloat_with_epsilon (number (well, "oil_kg_s"), 7000.0 * 0.158987 / 86400.0 * 860.0, 0.01);
	g_assert_cmpfloat (number (well, "megawatts"), >, 50.0);
	g_assert_cmpfloat (number (well, "hot_after"), >, 5.0);
	g_assert_cmpfloat (number (well, "cools_in"), >, 5.0);
	g_assert_cmpfloat (number (well, "tnt_from_3m"), >, 10.0);
	g_assert_cmpfloat (number (well, "tnt_from_3m"), <, 110.0);
	tin = efx_ipc_result (f, "{'id':9,'method':'blast.info','params':{'node':'Tin'}}");
	g_assert_cmpfloat (number (tin, "lasts"), ==, 3.0);
	g_assert_false (json_object_has_member (json_node_get_object (tin), "tnt"));
	efx_ipc_ok (f, "{'id':10,'method':'blast.give','params':{'node':'Thing','thing':'flash'}}");
	flash = efx_ipc_result (f, "{'id':11,'method':'blast.info','params':{'node':'Thing'}}");
	g_assert_cmpfloat (number (flash, "blinds_to"), >, 1.5);
	g_assert_cmpfloat (number (flash, "deafens_to"), >, number (flash, "blinds_to"));

	refused (f, "{'id':20,'method':'blast.info'}", "Which");
	refused (f, "{'id':21,'method':'blast.info','params':{'node':'Pool'}}", "blast.give");
	refused (f, "{'id':22,'method':'blast.info','params':{'node':'Nothing'}}", "Nothing");
	refused (f, "{'id':23,'method':'blast.info','params':{'mass':-1}}", "mass");
	refused (f, "{'id':24,'method':'blast.info','params':{'mass':1,'explosive':'magic'}}", "comp-b");
	refused (f, "{'id':25,'method':'blast.info','params':{'mass':1,'casing':'teapot'}}", "hand-grenade");
	refused (f, "{'id':26,'method':'blast.info','params':{'node':'Tin','mass':1}}", "no charge");
	refused (f, "{'id':27,'method':'blast.info','params':{'node':7}}", "node");
}

static const gchar *const things[] = { "frag", "smoke", "smoke-red", "smoke-green", "flash", "thermite", "incendiary", "charge-1kg", "charge-10kg", "charge-100kg", "well" };

static void
test_give (EditorAppFixture *f,
           gconstpointer     data)
{
	g_autofree gchar *before = NULL, *after = NULL;
	guint             i;

	(void) data;
	open_text (f, LEVEL);
	before = lrg_editor_serialize (f->editor);
	efx_ipc_ok (f, "{'id':2,'method':'blast.give','params':{'node':'Thing','thing':'smoke-red'}}");
	g_assert_cmpstr (g_value_get_string (lrg_component_desc_get_value (part (f, "Thing", "grenade3d"), "color")), ==, "#c8302a");
	g_assert_nonnull (part (f, "Thing", "rigid-body3d"));
	g_assert_nonnull (part (f, "Thing", "collider3d"));
	/* the grenade, its body and its shape are one step */
	lrg_editor_undo (f->editor);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
	lrg_editor_redo (f->editor);
	g_assert_nonnull (part (f, "Thing", "collider3d"));
	/* what is one thing is no other */
	efx_ipc_ok (f, "{'id':3,'method':'blast.give','params':{'node':'Thing','thing':'well'}}");
	g_assert_null (part (f, "Thing", "grenade3d"));
	g_assert_true (g_value_get_boolean (lrg_component_desc_get_value (part (f, "Thing", "blowout3d"), "lit")));
	lrg_editor_undo (f->editor);
	g_assert_nonnull (part (f, "Thing", "grenade3d"));
	g_assert_null (part (f, "Thing", "blowout3d"));
	/* a shell that becomes a bare charge, and a body that somebody made */
	{
		LrgNode       *charge = node (f, "Charge");
		g_auto(GValue) casing = G_VALUE_INIT;
		guint          index = 0;

		g_value_init (&casing, G_TYPE_STRING);
		g_value_set_static_string (&casing, "shell-105");
		g_assert_true (g_ptr_array_find (lrg_node_get_components (charge), part (f, "Charge", "air-charge3d"), &index));
		(void) lrg_editor_set_component_value (f->editor, charge, index, "casing", &casing, FALSE);
		efx_ipc_ok (f, "{'id':4,'method':'blast.give','params':{'node':'Charge','thing':'charge-10kg'}}");
		g_assert_null (lrg_component_desc_get_value (part (f, "Charge", "air-charge3d"), "casing"));
		g_assert_cmpfloat (g_value_get_double (lrg_component_desc_get_value (part (f, "Charge", "air-charge3d"), "mass")), ==, 10.0);
		lrg_editor_undo (f->editor);
		g_assert_cmpstr (g_value_get_string (lrg_component_desc_get_value (part (f, "Charge", "air-charge3d"), "casing")), ==, "shell-105");
	}
	efx_ipc_ok (f, "{'id':5,'method':'blast.give','params':{'node':'Crate','thing':'frag'}}");
	g_assert_null (part (f, "Crate", "rigid-body3d"));
	/* nothing is wrong with any of them, but for the oil that has nowhere to go */
	for (i = 0; i < G_N_ELEMENTS (things); i++)
	{
		g_autofree gchar   *request = g_strdup_printf ("{'id':6,'method':'blast.give','params':{'node':'Thing','thing':'%s'}}", things[i]);
		g_autoptr(JsonNode) wrong = NULL, info = NULL;
		const guint         fine = strcmp (things[i], "well") == 0 ? 1u : 0u;

		efx_ipc_ok (f, request);
		wrong = efx_ipc_result (f, "{'id':7,'method':'blast.problems','params':{'node':'Thing'}}");
		if (length (wrong, "findings") != fine)
			g_error ("%s: %s", things[i], json_to_string (wrong, FALSE));
		info = efx_ipc_result (f, "{'id':8,'method':'blast.info','params':{'node':'Thing'}}");
		g_test_message ("%s: %s", things[i], json_object_get_string_member (json_node_get_object (info), "what"));
	}
	refused (f, "{'id':9,'method':'blast.give','params':{'node':'Thing','thing':'volcano'}}", "charge-100kg");
	refused (f, "{'id':10,'method':'blast.give','params':{'node':'Nothing','thing':'frag'}}", "Nothing");
	refused (f, "{'id':11,'method':'blast.give','params':{'node':'Thing'}}", "thing");
}

static JsonNode *
problems_of (EditorAppFixture *f,
             const gchar      *name)
{
	g_autofree gchar *request = g_strdup_printf ("{'id':30,'method':'blast.problems','params':{'node':'%s'}}", name);

	return efx_ipc_result (f, request);
}

static void
test_problems (EditorAppFixture *f,
               gconstpointer     data)
{
	static const struct { const gchar *node; const gchar *kind; } wrong[] = {
		{ "Hanging", "body" }, { "Falling", "collider" }, { "Loose", "floor" }, { "Outside", "floor" }, { "Shell", "fragments" }, { "Shell", "flames" }, { "Magic", "explosive" },
		{ "Magic", "casing" }, { "InRoom", "walls" }, { "Roofed", "roof" }, { "Roofed", "liquid" }, { "Dry", "barrels" }
	};
	static const gchar *const examples[] = { "../data/smoke-screen.rlevel", "../data/oil-well.rlevel" };
	g_autoptr(JsonNode)       good = NULL, all = NULL;
	guint                     i;

	(void) data;
	open_text (f, LEVEL);
	good = efx_ipc_result (f, "{'id':2,'method':'blast.problems'}");
	/* only the well has something to say, and that is a hint */
	g_assert_cmpuint (length (good, "findings"), ==, 1);
	g_assert_true (finds (good, "liquid"));
	g_assert_cmpstr (json_object_get_string_member (entry (good, "findings", 0), "severity"), ==, "info");
	refused (f, "{'id':3,'method':'blast.problems','params':{'node':'Pool'}}", "blast.give");

	open_text (f, "type: level\nname: range\ndefault_view: 3d\nmaterials: {fragments: off}\nnodes:\n"
	              "  - name: Floor\n    transform: {location: [0, -0.5, 0]}\n    visual: {kind: primitive, primitive: cube, params: {size_x: 20, size_y: 1, size_z: 20}}\n"
	              "    physics: {body: static}\n"
	              "  - name: Hanging\n    transform: {location: [0, 1, 0]}\n    components: [{type: grenade3d}]\n"
	              "  - name: Falling\n    transform: {location: [1, 1, 0]}\n    components: [{type: rigid-body3d}, {type: grenade3d, props: {kind: smoke}}]\n"
	              "  - name: Loose\n    transform: {location: [2, 1, 0]}\n    components: [{type: rigid-body3d}, {type: collider3d}, {type: grenade3d, props: {kind: smoke}}]\n"
	              "  - name: Outside\n    transform: {location: [40, 1, 0]}\n    components: [{type: rigid-body3d}, {type: collider3d}, {type: grenade3d, props: {kind: smoke}}]\n"
	              "  - name: Shell\n    transform: {location: [3, 1, 0]}\n    components: [{type: air-charge3d, props: {mass: 2, casing: shell-105}}]\n"
	              "  - name: Magic\n    transform: {location: [4, 1, 0]}\n    components: [{type: air-charge3d, props: {mass: 2, explosive: magic, casing: teapot}}]\n"
	              "  - name: WallA\n    transform: {location: [97, 1.5, 0]}\n    visual: {kind: primitive, primitive: cube, params: {size_x: 0.2, size_y: 3, size_z: 6}}\n"
	              "  - name: WallB\n    transform: {location: [103, 1.5, 0]}\n    visual: {kind: primitive, primitive: cube, params: {size_x: 0.2, size_y: 3, size_z: 6}}\n"
	              "  - name: WallC\n    transform: {location: [100, 1.5, 3]}\n    visual: {kind: primitive, primitive: cube, params: {size_x: 6, size_y: 3, size_z: 0.2}}\n"
	              "  - name: Roof\n    transform: {location: [100, 3.1, 0]}\n    visual: {kind: primitive, primitive: cube, params: {size_x: 6, size_y: 0.2, size_z: 6}}\n"
	              "  - name: InRoom\n    transform: {location: [100, 0.5, 0]}\n    components: [{type: air-charge3d, props: {mass: 1, walls: 0}}]\n"
	              "  - name: Beside\n    transform: {location: [100, 0.5, 0.5]}\n    components: [{type: air-charge3d, props: {mass: 1, walls: 16}}]\n"
	              "  - name: Roofed\n    transform: {location: [101, 0.5, 0]}\n    components: [{type: blowout3d}]\n"
	              "  - name: Dry\n    transform: {location: [-9, 0.5, 0]}\n    components: [{type: blowout3d, props: {barrels: 0}}]\n");
	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autoptr(JsonNode) one = problems_of (f, wrong[i].node);

		if (!finds (one, wrong[i].kind))
			g_error ("%s of %s is not found: %s", wrong[i].kind, wrong[i].node, json_to_string (one, TRUE));
	}
	{
		g_autoptr(JsonNode) beside = problems_of (f, "Beside"), dry = problems_of (f, "Dry"), magic = problems_of (f, "Magic");

		g_assert_false (finds (beside, "walls"));
		g_assert_false (finds (dry, "roof"));
		/* no pieces, so nothing that a switch could hold back */
		g_assert_false (finds (magic, "fragments"));
	}
	all = efx_ipc_result (f, "{'id':4,'method':'blast.problems'}");
	/* the worst comes first */
	g_assert_cmpstr (json_object_get_string_member (entry (all, "findings", 0), "severity"), ==, "error");
	g_assert_cmpstr (json_object_get_string_member (entry (all, "findings", length (all, "findings") - 1u), "severity"), ==, "info");

	/* the levels of the examples are as they should be */
	for (i = 0; i < G_N_ELEMENTS (examples); i++)
	{
		g_autofree gchar   *path = g_canonicalize_filename (examples[i], NULL);
		g_autofree gchar   *request = g_strdup_printf ("{'id':6,'method':'level.open','params':{'path':'%s','force':true}}", path);
		g_autoptr(JsonNode) none = NULL;

		efx_ipc_ok (f, request);
		none = efx_ipc_result (f, "{'id':7,'method':'blast.problems'}");
		if (length (none, "findings") != 0)
			g_error ("%s: %s", examples[i], json_to_string (none, TRUE));
	}
}

/* A charge blows out what is near, breaks the glass and throws what is loose. */
static void
test_charge (EditorAppFixture *f,
             gconstpointer     data)
{
	g_autoptr(JsonNode) out = NULL, again = NULL, stopped = NULL;
	g_autofree gchar   *before = NULL, *after = NULL;
	JsonObject         *o;

	(void) data;
	open_text (f, LEVEL);
	before = lrg_editor_serialize (f->editor);
	out = run_blast (f, "{'node':'Charge','seconds':3}");
	print_events (out);
	g_assert_cmpfloat (number (out, "seconds"), ==, 3.0);
	g_assert_cmpuint (length (out, "went_off"), ==, 1);
	o = entry (out, "went_off", 0);
	g_assert_cmpstr (json_object_get_string_member (o, "name"), ==, "Charge");
	g_assert_cmpfloat (of (o, "tnt"), ==, 3.0);
	g_assert_cmpfloat (of (o, "time"), <, 0.05);
	/* 6 m from 3 kg no glass holds, and the wave takes its time */
	o = called (out, "panes", "Window");
	g_assert_cmpfloat (of (o, "broke"), >, 0.004);
	g_assert_cmpfloat (of (o, "broke"), <, 0.1);
	/* as blast.info says */
	o = called (out, "fires", "Pool");
	g_assert_true (truth (o, "burnt"));
	g_assert_false (truth (o, "burns"));
	g_assert_cmpfloat (of (o, "out"), <, 0.1);
	g_assert_false (json_object_has_member (o, "again"));
	o = called (out, "fires", "FarPool");
	g_assert_true (truth (o, "burns"));
	g_assert_false (json_object_has_member (o, "out"));
	o = called (out, "thrown", "Crate");
	g_assert_nonnull (o);
	g_assert_cmpfloat (of (o, "speed"), >, 1.0);
	g_assert_null (called (out, "thrown", "Grenade"));
	g_assert_cmpuint (events (out, "exploded"), ==, 1);
	g_assert_cmpuint (events (out, "broke"), ==, 1);
	g_assert_cmpuint (events (out, "out"), ==, 1);
	g_assert_cmpuint (events (out, "thrown"), ==, 1);
	g_assert_cmpstr (json_object_get_string_member (entry (out, "events", 0), "kind"), ==, "exploded");
	/* the level is as it was, and it comes out the same each time */
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
	again = run_blast (f, "{'node':'Charge','seconds':3}");
	json_object_remove_member (json_node_get_object (out), "took");
	json_object_remove_member (json_node_get_object (again), "took");
	g_assert_true (json_node_equal (out, again));

	/* one at a time, and it can be stopped */
	efx_ipc_ok (f, "{'id':3,'method':'blast.run','params':{'node':'Charge','seconds':300}}");
	refused (f, "{'id':4,'method':'blast.run','params':{'node':'Charge'}}", "already");
	efx_ipc_ok (f, "{'id':5,'method':'job.cancel'}");
	stopped = wait_for_job (f);
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (stopped), "state"), ==, "cancelled");

	refused (f, "{'id':6,'method':'blast.run','params':{'node':'Nothing'}}", "Nothing");
	refused (f, "{'id':7,'method':'blast.run','params':{'node':'Pool'}}", "blast.give");
	refused (f, "{'id':8,'method':'blast.run','params':{'node':'Charge','seconds':301}}", "seconds");
	refused (f, "{'id':9,'method':'blast.run','params':{'node':'Charge','burns':-1}}", "burns");
	refused (f, "{'id':10,'method':'blast.run','params':{'node':'Charge','throw':[1,2,3]}}", "grenades");
	refused (f, "{'id':11,'method':'blast.run','params':{'node':'Grenade','throw':[1,2]}}", "throw");
	refused (f, "{'id':12,'method':'blast.run','params':{'node':'Grenade','throw':[900,0,0]}}", "100 m/s");
	open_text (f, "type: level\nname: range\ndefault_view: 3d\nnodes:\n  - name: Thing\n");
	refused (f, "{'id':13,'method':'blast.run'}", "Nothing in this level");
}

/* Pieces of a grenade go through a board; one that is thrown goes off elsewhere. */
static void
test_grenade (EditorAppFixture *f,
              gconstpointer     data)
{
	g_autoptr(JsonNode) out = NULL, thrown = NULL, tin = NULL;
	JsonObject         *o;

	(void) data;
	open_text (f, LEVEL);
	out = run_blast (f, "{'node':'Grenade'}");
	print_events (out);
	/* its fuse and what comes after, or ten seconds */
	g_assert_cmpfloat (number (out, "seconds"), ==, 10.0);
	o = called (out, "went_off", "Grenade");
	g_assert_cmpfloat_with_epsilon (of (o, "time"), 1.5, 0.05);
	o = called (out, "struck", "Board");
	g_assert_cmpint (json_object_get_int_member (o, "hits"), >, 3);
	g_assert_cmpint (json_object_get_int_member (o, "through"), >, 0);
	g_assert_cmpint (json_object_get_int_member (o, "through"), <=, json_object_get_int_member (o, "hits"));
	g_assert_cmpfloat (of (o, "first"), >=, 1.4);
	g_assert_cmpuint (events (out, "armed"), ==, 1);
	g_assert_cmpuint (events (out, "struck"), >=, 1);
	/* away from the board */
	thrown = run_blast (f, "{'node':'Grenade','throw':[-14,5,8],'seconds':3}");
	print_events (thrown);
	g_assert_cmpint (json_object_get_int_member (called (thrown, "struck", "Board"), "hits"), <, json_object_get_int_member (o, "hits"));

	tin = run_blast (f, "{'node':'Tin','seconds':4}");
	print_events (tin);
	g_assert_cmpuint (events (tin, "goes-off"), ==, 1);
	g_assert_cmpuint (events (tin, "ended"), ==, 1);
	g_assert_cmpuint (events (tin, "exploded"), ==, 0);
}

/* A well that has just been lit stays out; one that has burnt for a while lights again. */
static void
test_well (EditorAppFixture *f,
           gconstpointer     data)
{
	g_autoptr(JsonNode) cold = NULL, hot = NULL, info = NULL;
	g_autofree gchar   *request = NULL;
	JsonObject         *o;

	(void) data;
	open_text (f, LEVEL);
	info = efx_ipc_result (f, "{'id':2,'method':'blast.info','params':{'node':'WellHead/Well'}}");
	cold = run_blast (f, "{'node':'WellCharge','seconds':8}");
	print_events (cold);
	o = called (cold, "fires", "Well");
	g_assert_true (truth (o, "burnt"));
	g_assert_true (json_object_has_member (o, "out"));
	g_assert_false (truth (o, "burns"));
	/* what is on paper is what comes of it */
	request = g_strdup_printf ("{'node':'WellCharge','seconds':8,'burns':%.0f}", number (info, "hot_after") + 10.0);
	hot = run_blast (f, request);
	print_events (hot);
	o = called (hot, "fires", "Well");
	g_assert_true (json_object_has_member (o, "out"));
	g_assert_cmpfloat (of (o, "again"), >, of (o, "out") + 1.9);
	g_assert_true (truth (o, "burns"));
	g_assert_cmpuint (events (hot, "again"), ==, 1);
	/* a well itself is lit */
	{
		g_autoptr(JsonNode) lit = NULL;

		lrg_component_desc_set_boolean (part (f, "WellHead/Well", "blowout3d"), "lit", FALSE);
		lit = run_blast (f, "{'node':'WellHead/Well','seconds':1}");
		g_assert_true (truth (called (lit, "fires", "Well"), "burns"));
		g_assert_cmpuint (events (lit, "caught"), ==, 1);
	}
}

/* The levels of the examples and craters, whole: grenades that are prefabs, ground, landscapes */
static void
test_examples (EditorAppFixture *f,
               gconstpointer     data)
{
	static const struct { const gchar *path; const gchar *params; } all[] = {
		{ "../data/smoke-screen.rlevel", "{'node':'FragGrenade','throw':[4.4,3.0,-2.3],'seconds':5}" }, { "../data/oil-well.rlevel", "{'node':'Barrow/Charge','burns':3,'seconds':3}" }
	};
	guint i;

	(void) data;
	for (i = 0; i < G_N_ELEMENTS (all); i++)
	{
		g_autofree gchar   *path = g_canonicalize_filename (all[i].path, NULL);
		g_autofree gchar   *request = g_strdup_printf ("{'id':1,'method':'level.open','params':{'path':'%s','force':true}}", path);
		g_autoptr(JsonNode) out = NULL;

		efx_ipc_ok (f, request);
		efx_frames (f, 2);
		out = run_blast (f, all[i].params);
		print_events (out);
		g_assert_cmpuint (events (out, "exploded"), ==, 1);
		if (i == 0)
			g_assert_cmpint (json_object_get_int_member (called (out, "struck", "Board1"), "hits"), >, 0);
		else
			g_assert_true (truth (called (out, "fires", "Well"), "burnt"));
	}
}

static LrgEditorExplosivesPanel *
panel_of (EditorAppFixture *f)
{
	LrgDockPanel *dock = lrg_dock_area_get_panel (lrg_editor_app_get_dock (f->app), LRG_EDITOR_EXPLOSIVES_PANEL_ID);

	g_assert_nonnull (dock);
	return LRG_EDITOR_EXPLOSIVES_PANEL (lrg_dock_panel_get_child (dock));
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
	const gchar *text = lrg_editor_explosives_panel_get_advice (panel_of (f));

	if (strstr (text, words) == NULL)
		g_error ("'%s' is not in: %s", words, text);
}

static void
test_panel (EditorAppFixture *f,
            gconstpointer     data)
{
	LrgEditorExplosivesPanel *panel = panel_of (f);
	g_autoptr(JsonNode)       done = NULL;
	g_autoptr(GError)         error = NULL;
	guint                     i;

	(void) data;
	open_text (f, LEVEL);
	g_assert_true (act (f, "blast.show-panel"));
	says (f, "Select what goes off");
	g_assert_cmpuint (rows_of (f, "blast-table"), ==, 5);
	g_assert_false (lrg_editor_explosives_panel_give (panel, "frag", &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	g_assert_false (lrg_editor_explosives_panel_run (panel, 0.0, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);

	/* each button makes the selected node such a thing, and each is a step */
	lrg_editor_select (f->editor, node (f, "Thing"), FALSE);
	efx_frames (f, 20);
	says (f, "Nothing that goes off yet");
	for (i = 0; i < G_N_ELEMENTS (things); i++)
	{
		g_autofree gchar *action = g_strdup_printf ("blast.give-%s", things[i]);

		g_assert_true (act (f, action));
		g_test_message ("%s", lrg_editor_explosives_panel_get_advice (panel));
	}
	g_assert_cmpuint (rows_of (f, "blast-table"), ==, 6);
	says (f, "TNT put it out from 3 m");
	for (i = 0; i < G_N_ELEMENTS (things); i++)
		lrg_editor_undo (f->editor);
	g_assert_null (part (f, "Thing", "grenade3d"));
	g_assert_null (part (f, "Thing", "rigid-body3d"));
	efx_click_widget (f, efx_find (f, "blast-is-frag"));
	efx_frames (f, 2);
	g_assert_nonnull (part (f, "Thing", "grenade3d"));
	lrg_editor_undo (f->editor);
	g_assert_false (lrg_editor_explosives_panel_give (panel, "volcano", &error));
	g_clear_error (&error);

	/* the facts of one that is selected */
	lrg_editor_select (f->editor, node (f, "Charge"), FALSE);
	efx_frames (f, 20);
	says (f, "Worth 3 kg of TNT");
	says (f, "Pool, 2.0 m off, goes out");
	says (f, "more would do");
	g_assert_cmpstr (lrg_table_get_cell_text (LRG_TABLE (efx_find (f, "blast-table")), 0, 2), ==, "3 kg TNT");

	/* what is wrong; who clicks it is taken to its node */
	g_assert_true (act (f, "blast.problems"));
	g_assert_cmpuint (rows_of (f, "blast-words"), ==, 1);
	g_assert_false (lrg_widget_get_visible (efx_find (f, "blast-chart")));
	lrg_table_select (LRG_TABLE (efx_find (f, "blast-words")), 0);
	efx_frames (f, 2);
	says (f, "There is no liquid3d");
	g_assert_true (lrg_editor_selection_get_primary (lrg_editor_get_selection (f->editor)) == node (f, "WellHead/Well"));

	g_assert_true (act (f, "blast.events"));
	says (f, "press Run");
	lrg_editor_select (f->editor, node (f, "Charge"), FALSE);
	g_assert_true (lrg_editor_explosives_panel_run (panel, 0.0, &error));
	g_assert_no_error (error);
	g_assert_false (lrg_editor_explosives_panel_run (panel, 0.0, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	done = wait_for_job (f);
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (done), "state"), ==, "done");
	efx_frames (f, 40);
	g_test_message ("%s", lrg_editor_explosives_panel_get_advice (panel));
	says (f, "1 went off. 1 of 1 pane broke");
	says (f, "1 of 3 fires went out");
	g_assert_cmpuint (rows_of (f, "blast-words"), >=, 4);
	g_assert_true (lrg_widget_get_visible (efx_find (f, "blast-chart")));
	lrg_table_select (LRG_TABLE (efx_find (f, "blast-words")), 0);
	efx_click_widget (f, efx_find (f, "blast-view-things"));
	efx_frames (f, 2);
	g_assert_cmpstr (lrg_table_get_cell_text (LRG_TABLE (efx_find (f, "blast-table")), 0, 5), ==, "0.02 s");

	/* by the button, which stops it, too */
	lrg_editor_select (f->editor, node (f, "WellCharge"), FALSE);
	lrg_spin_box_set_value (LRG_SPIN_BOX (efx_find (f, "blast-burns")), 900.0);
	efx_click_widget (f, efx_find (f, "blast-run"));
	efx_frames (f, 20);
	g_assert_true (act (f, "blast.run"));
	{
		g_autoptr(JsonNode) stopped = wait_for_job (f);

		g_assert_cmpstr (json_object_get_string_member (json_node_get_object (stopped), "state"), ==, "cancelled");
	}
	efx_frames (f, 40);
	says (f, "It was stopped");

	/* one of one's own */
	{
		LrgEditorExplosivesPanel *other = g_object_ref_sink (lrg_editor_explosives_panel_new (f->app));

		g_assert_nonnull (lrg_editor_explosives_panel_get_advice (other));
		g_object_unref (other);
	}

	/* another level has none of it */
	open_text (f, "type: level\nname: range\ndefault_view: 3d\nnodes:\n  - name: Thing\n");
	efx_frames (f, 20);
	g_assert_cmpuint (rows_of (f, "blast-table"), ==, 0);
	g_assert_true (act (f, "blast.events"));
	says (f, "press Run");
}

/* How far it gets is drawn round the selected one, whichever panel is open. */
static void
test_rings (EditorAppFixture *f,
            gconstpointer     data)
{
	LrgDockPanel           *dock = lrg_dock_area_get_panel (lrg_editor_app_get_dock (f->app), LRG_EDITOR_AIR_PANEL_ID);
	LrgEditorAirPanel      *panel = LRG_EDITOR_AIR_PANEL (lrg_dock_panel_get_child (dock));
	g_autoptr(LrgDebugDraw) draw = lrg_debug_draw_new ();
	guint                   none, charge, well;

	(void) data;
	open_text (f, LEVEL);
	lrg_editor_air_panel_set_overlay (panel, LRG_EDITOR_AIR_OVERLAY_PARTS);
	lrg_editor_select (f->editor, node (f, "Crate"), FALSE);
	none = lrg_editor_air_panel_record_overlay (panel, draw);
	lrg_editor_select (f->editor, node (f, "Charge"), FALSE);
	charge = lrg_editor_air_panel_record_overlay (panel, draw);
	/* three rings, each with its words */
	g_assert_cmpuint (charge, ==, none + 6u);
	lrg_editor_select (f->editor, node (f, "Grenade"), FALSE);
	g_assert_cmpuint (lrg_editor_air_panel_record_overlay (panel, draw), ==, charge);
	lrg_editor_select (f->editor, node (f, "WellHead/Well"), FALSE);
	well = lrg_editor_air_panel_record_overlay (panel, draw);
	g_assert_cmpuint (well, ==, none + 1u);
	lrg_editor_air_panel_set_overlay (panel, 0);
	g_assert_cmpuint (lrg_editor_air_panel_record_overlay (panel, draw), <, none);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add ("/editor-app-blast/methods", EditorAppFixture, NULL, efx_setup, test_methods, efx_teardown);
	g_test_add ("/editor-app-blast/give", EditorAppFixture, NULL, efx_setup, test_give, efx_teardown);
	g_test_add ("/editor-app-blast/problems", EditorAppFixture, NULL, efx_setup, test_problems, efx_teardown);
	g_test_add ("/editor-app-blast/charge", EditorAppFixture, NULL, efx_setup, test_charge, efx_teardown);
	g_test_add ("/editor-app-blast/grenade", EditorAppFixture, NULL, efx_setup, test_grenade, efx_teardown);
	g_test_add ("/editor-app-blast/well", EditorAppFixture, NULL, efx_setup, test_well, efx_teardown);
	g_test_add ("/editor-app-blast/examples", EditorAppFixture, NULL, efx_setup, test_examples, efx_teardown);
	g_test_add ("/editor-app-blast/panel", EditorAppFixture, NULL, efx_setup, test_panel, efx_teardown);
	g_test_add ("/editor-app-blast/rings", EditorAppFixture, NULL, efx_setup, test_rings, efx_teardown);
	return g_test_run ();
}
