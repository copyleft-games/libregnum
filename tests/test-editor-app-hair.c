/* test-editor-app-hair.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hair styles in a headless editor (tests/editor-app-fixture.h): made, changed and undone by
 * requests and on the panel, given to somebody of the level, and shown on a head that moves.
 */

#include "editor-app-fixture.h"

#include <math.h>

#define OWN_FILE "hair/styles.hair.yaml"

static const gchar STREET[] =
	"name: Street\n"
	"nodes:\n"
	"  - name: Robin\n"
	"    components:\n"
	"      - {type: person3d, props: {person-path: people/robin.person.yaml}}\n"
	"  - name: Lamp\n"
	"    visual: {kind: primitive, primitive: cube}\n";

static void
put (EditorAppFixture *f,
     const gchar      *name,
     const gchar      *text)
{
	g_autofree gchar *path = g_build_filename (f->project, name, NULL);
	g_autofree gchar *folder = g_path_get_dirname (path);
	g_autoptr(GError) error = NULL;

	g_assert_cmpint (g_mkdir_with_parents (folder, 0755), ==, 0);
	g_file_set_contents (path, text, -1, &error);
	g_assert_no_error (error);
}

static gchar *
file_of (EditorAppFixture *f,
         const gchar      *name)
{
	g_autofree gchar *path = g_build_filename (f->project, name, NULL);
	gchar            *text = NULL;

	return g_file_get_contents (path, &text, NULL, NULL) ? text : NULL;
}

static void
says (EditorAppFixture *f,
      const gchar      *name,
      const gchar      *what,
      gboolean          wanted)
{
	g_autofree gchar *text = file_of (f, name);

	if ((text != NULL && strstr (text, what) != NULL) != wanted)
		g_error ("%s %s \"%s\":\n%s", name, wanted ? "does not say" : "says", what, text != NULL ? text : "(not there)");
}

static void
open_street (EditorAppFixture *f)
{
	g_autofree gchar *people = g_test_build_filename (G_TEST_DIST, "..", "examples", "data", "photoreal-game", "people", NULL);
	g_autofree gchar *full = g_canonicalize_filename (people, NULL);
	g_autofree gchar *robin = NULL;
	g_autoptr(GError) error = NULL;

	robin = g_strdup_printf ("# somebody wrote this\nversion: 1\nname: Robin\nrig: %s/person.rig.yaml\nparts:\n"
	                         "  - {name: head, mesh: %s/alex-head.mesh.yaml, bones: neck head}\n"
	                         "  - {name: hair, groom: \"style:bob\", on: head, material: %s/hair.rmat, levels: [1, 0.4, 0.15]}  # to be cut\n", full, full, full);
	put (f, "project.ryaml", "project:\n  name: Hair\n  main_scene: levels/street.rlevel\n");
	put (f, "levels/street.rlevel", STREET);
	put (f, "people/robin.person.yaml", robin);
	g_assert_true (lrg_editor_app_open_project (f->app, f->project, &error));
	g_assert_no_error (error);
	efx_ipc_ok (f, "{'id':1,'method':'level.open','params':{'path':'levels/street.rlevel'}}");
	efx_frames (f, 2);
}

/* the request is refused, in words that hold @what */
static void
refused (EditorAppFixture *f,
         const gchar      *request,
         const gchar      *what)
{
	g_autofree gchar *reply = efx_ipc (f, request);

	if (strstr (reply, "\"error\"") == NULL || strstr (reply, what) == NULL)
		g_error ("%s -> %s", request, reply);
}

/* and answered in words that hold @what */
static void
answers (EditorAppFixture *f,
         const gchar      *request,
         const gchar      *what)
{
	g_autofree gchar *reply = efx_ipc (f, request);

	if (strstr (reply, "\"error\"") != NULL || strstr (reply, what) == NULL)
		g_error ("%s -> %s", request, reply);
}

static void
test_requests (EditorAppFixture *f,
               gconstpointer     data)
{
	refused (f, "{'id':1,'method':'hair.make','params':{'title':'Mine','from':'bob'}}", "open a project first");
	open_street (f);
	answers (f, "{'id':1,'method':'hair.list'}", "\"two-braids\"");
	answers (f, "{'id':1,'method':'hair.get','params':{'style':'bob'}}", "\"engine\"");
	refused (f, "{'id':1,'method':'hair.get','params':{'style':'nothing'}}", "nothing");
	refused (f, "{'id':1,'method':'hair.set','params':{'style':'bob','property':'ends','value':0.3}}", "hair.make");
	refused (f, "{'id':1,'method':'hair.make','params':{'title':'77','from':'bob'}}", "begins with a letter");

	efx_ipc_ok (f, "{'id':1,'method':'hair.make','params':{'title':'Short Bob','from':'bob'}}");
	says (f, OWN_FILE, "name: short-bob", TRUE);
	says (f, OWN_FILE, "from: \"style:bob\"", TRUE);
	says (f, OWN_FILE, "ends", FALSE);
	refused (f, "{'id':1,'method':'hair.make','params':{'title':'Short Bob','from':'bob'}}", "already");

	efx_ipc_ok (f, "{'id':1,'method':'hair.set','params':{'style':'short-bob','property':'ends','value':0.2}}");
	says (f, OWN_FILE, "ends: 0.2\n", TRUE);
	efx_ipc_ok (f, "{'id':1,'method':'hair.set','params':{'style':'short-bob','property':'right.length','value':0.004}}");
	answers (f, "{'id':1,'method':'hair.get','params':{'style':'short-bob'}}", "\"right\"");
	efx_ipc_ok (f, "{'id':1,'method':'hair.set','params':{'style':'short-bob','property':'tie.1.kind','value':'braid'}}");
	says (f, OWN_FILE, "kind: braid", TRUE);
	efx_ipc_ok (f, "{'id':1,'method':'hair.set','params':{'style':'short-bob','property':'root-color','value':'0.2 0.02 0.01'}}");

	/* what makes no sense changes nothing */
	{
		g_autofree gchar *before = file_of (f, OWN_FILE), *after = NULL;

		refused (f, "{'id':1,'method':'hair.set','params':{'style':'short-bob','property':'ends','value':40}}", "0.02 to 2");
		refused (f, "{'id':1,'method':'hair.set','params':{'style':'short-bob','property':'ends','value':'long'}}", "0.02 to 2");
		refused (f, "{'id':1,'method':'hair.set','params':{'style':'short-bob','property':'elbow.length','value':1}}", "elbow");
		refused (f, "{'id':1,'method':'hair.set','params':{'style':'short-bob','property':'tie.7.kind','value':'tail'}}", "tie.2");
		refused (f, "{'id':1,'method':'hair.set','params':{'style':'short-bob','property':'tie.1.kind','value':'knot'}}", "braid");
		refused (f, "{'id':1,'method':'hair.set','params':{'style':'short-bob','property':'root-color','value':'red'}}", "root-color");
		after = file_of (f, OWN_FILE);
		g_assert_cmpstr (before, ==, after);
	}
	/* a whole place, and a whole tie */
	efx_ipc_ok (f, "{'id':1,'method':'hair.set','params':{'style':'short-bob','property':'right','value':null}}");
	efx_ipc_ok (f, "{'id':1,'method':'hair.set','params':{'style':'short-bob','property':'tie.1','value':null}}");
	says (f, OWN_FILE, "regions", FALSE);
	says (f, OWN_FILE, "ties", FALSE);
	says (f, OWN_FILE, "ends: 0.2\n", TRUE);

	/* all of it can be undone, to no file at all */
	lrg_editor_undo (f->editor);
	says (f, OWN_FILE, "ties", TRUE);
	while (lrg_editor_can_undo (f->editor))
		lrg_editor_undo (f->editor);
	{
		g_autofree gchar *gone = file_of (f, OWN_FILE);

		g_assert_null (gone);
	}
}

static void
test_on_somebody (EditorAppFixture *f,
                  gconstpointer     data)
{
	g_autofree gchar *before = NULL, *after = NULL;

	open_street (f);
	before = file_of (f, "people/robin.person.yaml");
	efx_ipc_ok (f, "{'id':1,'method':'hair.make','params':{'title':'Curly Top','from':'curls'}}");
	refused (f, "{'id':1,'method':'hair.use','params':{'style':'curly-top','node':'Lamp'}}", "no person");
	refused (f, "{'id':1,'method':'hair.use','params':{'style':'curly-top','node':'Nobody'}}", "Nobody");
	efx_ipc_ok (f, "{'id':1,'method':'hair.use','params':{'style':'curly-top','node':'Robin'}}");
	says (f, "people/robin.person.yaml", "groom: \"../hair/styles.hair.yaml#curly-top\", on: head", TRUE);
	/* what else stands there stays */
	says (f, "people/robin.person.yaml", "# somebody wrote this", TRUE);
	says (f, "people/robin.person.yaml", "# to be cut", TRUE);
	/* a beard is a part of its own, beside the hair */
	efx_ipc_ok (f, "{'id':1,'method':'hair.use','params':{'style':'stubble','node':'Robin'}}");
	says (f, "people/robin.person.yaml", "name: beard, groom: \"style:stubble\", on: head", TRUE);
	says (f, "people/robin.person.yaml", "#curly-top", TRUE);
	lrg_editor_undo (f->editor);
	lrg_editor_undo (f->editor);
	after = file_of (f, "people/robin.person.yaml");
	g_assert_cmpstr (before, ==, after);
	/* hair that is written over several lines gets no second head of hair beside it */
	{
		g_autofree gchar *path = g_build_filename (f->project, "people", "robin.person.yaml", NULL);
		g_autofree gchar *block = g_strconcat (before, NULL);
		gchar            *at = strstr (block, "{name: hair");
		GString          *text = g_string_new_len (block, at - block);
		const gchar      *end = strchr (at, '\n');

		g_string_append (text, "name: hair\n    groom: \"style:bob\"\n    on: head");
		g_string_append (text, end != NULL ? end : "\n");
		g_assert_true (g_file_set_contents (path, text->str, -1, NULL));
		refused (f, "{'id':1,'method':'hair.use','params':{'style':'curly-top','node':'Robin'}}", "does not stand on one line");
		g_free (after);
		after = file_of (f, "people/robin.person.yaml");
		g_assert_cmpstr (text->str, ==, after);
		g_string_free (text, TRUE);
	}
}

static LrgEditorHairPanel *
show_panel (EditorAppFixture *f)
{
	LrgDockPanel *panel;

	g_assert_true (lrg_editor_app_activate_action (f->app, "hair.show-panel"));
	efx_frames (f, 3);
	panel = lrg_dock_area_get_panel (lrg_editor_app_get_dock (f->app), LRG_EDITOR_HAIR_PANEL_ID);
	g_assert_nonnull (panel);
	return LRG_EDITOR_HAIR_PANEL (lrg_dock_panel_get_child (panel));
}

static gfloat
ends_of (LrgEditorHairPanel *panel)
{
	gfloat ends;

	g_object_get (lrg_editor_hair_panel_get_style (panel), "ends", &ends, NULL);
	return ends;
}

static void
test_panel (EditorAppFixture *f,
            gconstpointer     data)
{
	LrgEditorHairPanel *panel;
	LrgWidget          *slider;
	g_autoptr(GError)   error = NULL;
	guint               i;

	open_street (f);
	panel = show_panel (f);
	{
		/* a second one, beside the one that requests mean */
		g_autoptr(LrgEditorHairPanel) other = lrg_editor_hair_panel_new (f->app);

		g_assert_true (lrg_editor_hair_panel_open_style (other, "bun", &error));
	}
	/* a preset is changed on the head only */
	g_assert_true (lrg_editor_hair_panel_open_style (panel, "long", &error));
	g_assert_true (lrg_editor_hair_panel_set_value (panel, "ends", "0.4", &error));
	g_assert_no_error (error);
	efx_frames (f, 40);
	says (f, OWN_FILE, "ends", FALSE);
	g_assert_false (lrg_editor_hair_panel_use (panel, &error));
	g_assert_nonnull (strstr (error->message, "own"));
	g_clear_error (&error);
	/* and is in the file when it is one's own */
	g_assert_true (lrg_editor_hair_panel_make (panel, "To the Shoulders", &error));
	g_assert_no_error (error);
	says (f, OWN_FILE, "name: to-the-shoulders", TRUE);
	says (f, OWN_FILE, "ends: 0.4\n", TRUE);
	{
		g_autofree gchar *path = g_build_filename (f->project, OWN_FILE, NULL);
		g_auto(GStrv)     names = lrg_hair_style_list_file (path, &error);

		g_assert_no_error (error);
		g_assert_cmpstr (names[0], ==, "to-the-shoulders");
		g_assert_null (names[1]);
		g_assert_null (lrg_hair_style_list_file ("/no/such/file.yaml", &error));
		g_clear_error (&error);
	}

	/* a drag of a slider is one step, written when it rests */
	slider = LRG_WIDGET (efx_find (f, "hair-ends"));
	g_assert_nonnull (slider);
	for (i = 0; i < 20; i++)
	{
		lrg_slider_set_value (LRG_SLIDER (slider), 40.0 - i);
		efx_frame (f);
	}
	says (f, OWN_FILE, "ends: 0.4\n", TRUE);
	efx_frames (f, 30);
	says (f, OWN_FILE, "ends: 0.21\n", TRUE);
	lrg_editor_undo (f->editor);
	says (f, OWN_FILE, "ends: 0.4\n", TRUE);
	/* the panel sees that */
	efx_frames (f, 40);
	g_assert_cmpfloat_with_epsilon (ends_of (panel), 0.4f, 1e-6f);
	g_assert_cmpfloat_with_epsilon (lrg_slider_get_value (LRG_SLIDER (slider)), 40.0, 1e-3);

	g_assert_false (lrg_editor_hair_panel_set_value (panel, "ends", "much", &error));
	g_clear_error (&error);
	/* what somebody else wrote a moment ago stays when it goes on */
	efx_ipc_ok (f, "{'id':1,'method':'hair.set','params':{'style':'to-the-shoulders','property':'fringe','value':0.7}}");
	g_assert_true (lrg_editor_hair_panel_set_value (panel, "ends", "0.31", &error));
	efx_frames (f, 40);
	says (f, OWN_FILE, "ends: 0.31\n", TRUE);
	says (f, OWN_FILE, "fringe: 0.7\n", TRUE);
	lrg_editor_undo (f->editor);
	lrg_editor_undo (f->editor);
	efx_frames (f, 40);
	/* a request that is refused has changed nothing, and the buttons are actions */
	{
		g_autoptr(LrgWidget) chip = g_object_ref (LRG_WIDGET (efx_find (f, "hair-wind")));
		const gboolean       was = ((lrg_widget_get_state_flags (chip) & LRG_WIDGET_STATE_CHECKED) != 0);

		refused (f, was ? "{'id':1,'method':'hair.show','params':{'wind':false,'yaw':4000}}" : "{'id':1,'method':'hair.show','params':{'wind':true,'yaw':4000}}", "yaw");
		efx_frames (f, 2);
		g_assert_true (lrg_editor_app_activate_action (f->app, "hair.wind"));
		g_assert_cmpint (((lrg_widget_get_state_flags (chip) & LRG_WIDGET_STATE_CHECKED) != 0), ==, !was);
		g_assert_true (lrg_editor_app_activate_action (f->app, "hair.wind"));
	}
	efx_ipc_ok (f, "{'id':1,'method':'selection.set','params':{'nodes':['Robin']}}");
	g_assert_true (lrg_editor_hair_panel_use (panel, &error));
	g_assert_no_error (error);
	says (f, "people/robin.person.yaml", "#to-the-shoulders", TRUE);
	/* its own making undone, what it was built on is there, and with a redo it is back */
	for (i = 0; lrg_editor_can_undo (f->editor); i++)
		lrg_editor_undo (f->editor);
	g_assert_cmpuint (i, ==, 2);
	efx_frames (f, 40);
	g_assert_cmpfloat_with_epsilon (ends_of (panel), 0.52f, 1e-6f);
	lrg_editor_redo (f->editor);
	efx_frames (f, 40);
	g_assert_cmpfloat_with_epsilon (ends_of (panel), 0.4f, 1e-6f);
	/* short lengths can be set with a slider */
	g_assert_true (lrg_editor_hair_panel_set_value (panel, "sides.length", "0.004", &error));
	g_assert_no_error (error);
	slider = LRG_WIDGET (efx_find (f, "hair-place-length"));
	g_assert_cmpfloat (lrg_slider_get_value (LRG_SLIDER (slider)), >, 0.02);
}

static gdouble
number_of (EditorAppFixture *f,
           const gchar      *request,
           const gchar      *what)
{
	g_autoptr(JsonNode) node = efx_ipc_result (f, request);

	return json_object_get_double_member_with_default (json_node_get_object (node), what, -1.0);
}

/* Bounds that were set before: hair is there within 30 s of work, wind of 4 m/s moves the ends
 * by more than 5 mm, and a wet head holds 20 g to 500 g of water. */
static void
test_head (EditorAppFixture *f,
           gconstpointer     data)
{
	const gchar *const look = "{'id':1,'method':'hair.show','params':{}}";
	LrgEditorHairPanel *panel;
	gdouble             still, blown, water;
	guint               i, drafts = 0;

	open_street (f);
	panel = show_panel (f);
	efx_ipc_ok (f, "{'id':1,'method':'hair.show','params':{'style':'long'}}");
	for (i = 0; i < 3000 && number_of (f, look, "grown") < 1.0; i++)
	{
		efx_frame (f);
		g_usleep (10000);
	}
	g_assert_cmpfloat (number_of (f, look, "grown"), >=, 1.0);
	/* the last that was asked for */
	for (i = 0; i < 3000; i++)
	{
		g_autoptr(JsonNode) node = efx_ipc_result (f, look);

		if (!json_object_get_boolean_member (json_node_get_object (node), "growing"))
			break;
		efx_frame (f);
		g_usleep (10000);
	}
	/* after a change a part of the hairs comes first, and then all of them */
	g_assert_cmpfloat (number_of (f, look, "strands"), ==, 34000.0);
	g_assert_true (lrg_editor_hair_panel_set_value (panel, "ends", "0.45", NULL));
	for (i = 0; i < 3000; i++)
	{
		g_autoptr(JsonNode) node = efx_ipc_result (f, look);

		if (!json_object_get_boolean_member (json_node_get_object (node), "growing"))
			break;
		if (json_object_get_double_member (json_node_get_object (node), "strands") < 34000.0)
			drafts++;
		efx_frame (f);
		g_usleep (10000);
	}
	g_assert_cmpuint (drafts, >, 0);
	g_assert_cmpfloat (number_of (f, look, "strands"), ==, 34000.0);
	efx_frames (f, 60);
	still = number_of (f, look, "sway_mm");
	efx_ipc_ok (f, "{'id':1,'method':'hair.show','params':{'wind':true}}");
	efx_frames (f, 90);
	blown = number_of (f, look, "sway_mm");
	efx_ipc_ok (f, "{'id':1,'method':'hair.show','params':{'wind':false,'wet':true}}");
	efx_frames (f, 30);
	water = number_of (f, look, "water_g");
	g_test_message ("it grew for %.2f s", number_of (f, look, "grew_s"));
	g_test_message ("ends are %.1f mm from where they were combed, %.1f mm in wind; %.0f g of water when wet", still, blown, water);
	g_assert_cmpfloat (blown, >, still + 5.0);
	g_assert_cmpfloat (water, >, 20.0);
	g_assert_cmpfloat (water, <, 500.0);
	efx_ipc_ok (f, "{'id':1,'method':'hair.show','params':{'wet':false}}");
	g_assert_cmpfloat (number_of (f, look, "water_g"), ==, 0.0);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
#define ADD(path, func) g_test_add (path, EditorAppFixture, NULL, efx_setup, func, efx_teardown)
	ADD ("/editor-app/hair/requests", test_requests);
	ADD ("/editor-app/hair/on-somebody", test_on_somebody);
	ADD ("/editor-app/hair/panel", test_panel);
	ADD ("/editor-app/hair/head", test_head);
#undef ADD
	return g_test_run ();
}
