/* test-editor-app-hosted.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * An editor shown by another program (lrg_editor_app_set_hosted()): it asks
 * before it throws work away, offers a newer autosave, says what is unsaved
 * and whether it needs frames, and autosaves while nothing is drawn. No
 * window is opened: hosted without a context only leaves the GPU out.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>
#include <json-glib/json-glib.h>
#include <libregnum.h>

#ifdef LRG_BUILD_EDITOR_UI

#include "editor-app-fixture.h"

typedef EditorAppFixture Fixture;

static void
new_project (Fixture *f)
{
	g_autoptr(GError) error = NULL;

	g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Test Game", &error));
	g_assert_no_error (error);
	efx_frames (f, 2);
}

/* dialog_is: whether the open dialog is @id (NULL: none) */
static gboolean
dialog_is (Fixture     *f,
           const gchar *id)
{
	g_autoptr(JsonNode)  r = efx_ipc_result (f, "{'id':1,'method':'ui.state'}");
	JsonNode            *d = json_object_get_member (json_node_get_object (r), "dialog");

	return g_strcmp0 (JSON_NODE_HOLDS_NULL (d) ? NULL : json_node_get_string (d), id) == 0;
}

static void
edit (Fixture *f)
{
	g_autoptr(JsonNode) r = efx_ipc_result (f, "{'id':1,'method':'node.create','params':{'name':'Keep'}}");

	g_assert_true (lrg_editor_is_dirty (f->editor));
}

/* Frames until nothing asks for one; how many it took. */
static guint
settle (Fixture *f)
{
	guint i;

	for (i = 0; i < 1200 && lrg_editor_app_needs_frame (f->app); i++)
		efx_frames (f, 1);
	return i;
}

static void
test_asks (Fixture       *f,
           gconstpointer  data)
{
	g_auto(GStrv) names = NULL;

	new_project (f);
	g_assert_false (lrg_editor_app_get_hosted (f->app));
	names = lrg_editor_app_list_unsaved (f->app, TRUE);
	g_assert_cmpuint (g_strv_length (names), ==, 0);

	lrg_editor_app_set_hosted (f->app, TRUE);
	g_assert_true (lrg_editor_app_get_hosted (f->app));
	edit (f);
	g_strfreev (names);
	names = lrg_editor_app_list_unsaved (f->app, TRUE);
	g_assert_cmpuint (g_strv_length (names), ==, 1);

	/* New level and Quit wait for an answer */
	g_assert_true (lrg_editor_app_activate_action (f->app, "file.new-level"));
	efx_frames (f, 3);
	g_assert_true (dialog_is (f, "confirm"));
	g_assert_nonnull (lrg_editor_find_node (f->editor, "Keep"));
	efx_key (f, GRL_KEY_ESCAPE, LRG_INPUT_MODIFIER_NONE);
	efx_frames (f, 30);
	g_assert_true (dialog_is (f, NULL));
	g_assert_nonnull (lrg_editor_find_node (f->editor, "Keep"));

	lrg_editor_app_request_quit (f->app);
	efx_frames (f, 3);
	g_assert_false (lrg_editor_app_should_quit (f->app));
	g_assert_true (dialog_is (f, "confirm"));

	/* the host goes: the dialog too, the level stays */
	lrg_editor_app_set_hosted (f->app, FALSE);
	efx_frames (f, 30);
	g_assert_true (dialog_is (f, NULL));
	g_assert_nonnull (lrg_editor_find_node (f->editor, "Keep"));
}

/* Nobody sees a headless editor: it cannot ask, as before. */
static void
test_headless (Fixture       *f,
               gconstpointer  data)
{
	new_project (f);
	edit (f);
	lrg_editor_app_request_quit (f->app);
	efx_frames (f, 2);
	g_assert_true (dialog_is (f, NULL));
	g_assert_true (lrg_editor_app_should_quit (f->app));
}

/* Scripts and other files in tabs are work too. */
static void
test_tabs (Fixture       *f,
           gconstpointer  data)
{
	g_autofree gchar   *path = NULL;
	g_autofree gchar   *dir = NULL;
	g_autofree gchar   *disk = NULL;
	g_auto(GStrv)       names = NULL;
	g_autoptr(GError)   error = NULL;
	LrgEditorCodePanel *panel;

	new_project (f);
	lrg_editor_app_set_hosted (f->app, TRUE);
	path = g_build_filename (f->project, "scripts", "door.lua", NULL);
	dir = g_path_get_dirname (path);
	g_mkdir_with_parents (dir, 0755);
	g_assert_true (g_file_set_contents (path, "return 1\n", -1, NULL));
	panel = LRG_EDITOR_CODE_PANEL (lrg_dock_panel_get_child (
		lrg_dock_area_get_panel (lrg_editor_app_get_dock (f->app), "code")));
	g_assert_true (lrg_editor_code_panel_open (panel, path, 1, &error));
	g_assert_no_error (error);
	efx_frames (f, 2);
	lrg_text_editor_insert_text (lrg_editor_code_panel_get_editor (panel, path), "-- mine\n");

	/* the level is as it was: another one can be opened, but not quit */
	names = lrg_editor_app_list_unsaved (f->app, FALSE);
	g_assert_cmpuint (g_strv_length (names), ==, 0);
	g_strfreev (names);
	names = lrg_editor_app_list_unsaved (f->app, TRUE);
	g_assert_cmpuint (g_strv_length (names), ==, 1);
	g_assert_cmpstr (names[0], ==, "scripts/door.lua");
	lrg_editor_app_request_quit (f->app);
	efx_frames (f, 3);
	g_assert_true (dialog_is (f, "confirm"));

	/* Save saves it, and then the editor may go */
	efx_key (f, GRL_KEY_ENTER, LRG_INPUT_MODIFIER_NONE);
	efx_frames (f, 30);
	g_assert_true (g_file_get_contents (path, &disk, NULL, NULL));
	g_assert_nonnull (strstr (disk, "-- mine"));
	g_assert_true (lrg_editor_app_should_quit (f->app));
}

static void
test_recovery (Fixture       *f,
               gconstpointer  data)
{
	g_autoptr(GError)  error = NULL;
	g_autofree gchar  *level = NULL;
	gdouble            before;

	new_project (f);
	lrg_editor_app_set_hosted (f->app, TRUE);
	level = g_strdup (lrg_editor_get_path (f->editor));
	g_assert_nonnull (level);

	/* No frame is drawn, yet the clock runs and the work is kept */
	edit (f);
	g_object_get (lrg_editor_app_get_settings (f->app), "autosave-interval", &before, NULL);
	g_usleep (1100 * 1000);   /* mtimes have seconds */
	lrg_editor_app_idle (f->app, 1.0);
	lrg_editor_app_idle (f->app, 3600.0);

	/* the editor "crashed"; opening the level offers what was kept */
	g_assert_true (lrg_editor_app_open_level (f->app, level, &error));
	g_assert_no_error (error);
	efx_frames (f, 3);
	g_assert_true (dialog_is (f, "recover"));
}

static void
test_frames (Fixture       *f,
             gconstpointer  data)
{
	g_autoptr(GError)  error = NULL;
	LrgEditorJob      *job;

	new_project (f);
	lrg_editor_app_set_hosted (f->app, TRUE);
	g_assert_cmpuint (settle (f), <, 1200);
	g_assert_false (lrg_editor_app_needs_frame (f->app));

	job = lrg_editor_job_begin (f->editor, "test.work", NULL, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_editor_app_needs_frame (f->app));
	efx_frames (f, 5);
	g_assert_true (lrg_editor_app_needs_frame (f->app));
	lrg_editor_job_finish (job, NULL);
	g_assert_cmpuint (settle (f), <, 1200);

	g_assert_true (lrg_editor_app_activate_action (f->app, "play.start"));
	g_assert_true (lrg_editor_app_needs_frame (f->app));
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.stop"));
	g_assert_cmpuint (settle (f), <, 1200);
}

/* Waits until the test lets it go, whatever the cancellable says. */
static gboolean
stubborn (LrgEditorJob  *job,
          GCancellable  *cancellable,
          gpointer       user_data,
          GError       **error)
{
	gint *go = user_data;

	while (!g_atomic_int_get (go))
		g_usleep (1000);
	return !g_cancellable_set_error_if_cancelled (cancellable, error);
}

static void
freed (gpointer data)
{
	g_atomic_int_set ((gint *) data, 2);
}

/* An editor goes without waiting for its jobs; they clean up later. */
static void
test_abandon (Fixture       *f,
              gconstpointer  data)
{
	g_autoptr(GError)  error = NULL;
	static gint        go = 0;
	gint64             start;

	g_assert_nonnull (lrg_editor_job_start (f->editor, "test.work", NULL, stubborn, &go, freed, &error));
	g_assert_no_error (error);
	start = g_get_monotonic_time ();
	lrg_editor_job_abandon_all (f->editor);
	g_clear_object (&f->app);
	g_clear_object (&f->editor);
	g_assert_cmpint (g_get_monotonic_time () - start, <, 5 * G_USEC_PER_SEC);
	g_assert_cmpint (go, ==, 0);
	g_atomic_int_set (&go, 1);
	while (g_atomic_int_get (&go) != 2)
		g_main_context_iteration (NULL, TRUE);
}

static void
on_handled (LrgEditorServer *server,
            const gchar     *method,
            GString         *seen)
{
	g_string_append_printf (seen, "%s ", method);
}

static void
test_handled (Fixture       *f,
              gconstpointer  data)
{
	g_autoptr(GString)  seen = g_string_new (NULL);
	g_autoptr(JsonNode) r = NULL;
	gulong              id;

	id = g_signal_connect (lrg_editor_app_get_server (f->app), "handled", G_CALLBACK (on_handled), seen);
	r = efx_ipc_result (f, "{'id':1,'method':'job.list'}");
	g_assert_cmpstr (seen->str, ==, "job.list ");
	g_signal_handler_disconnect (lrg_editor_app_get_server (f->app), id);
}

static void
test_rays (Fixture       *f,
           gconstpointer  data)
{
	LrgEditorSceneRenderer *renderer = lrg_editor_app_get_scene_renderer (f->app);

	g_assert_true (lrg_editor_scene_renderer_get_ray_tracing (renderer));
	lrg_editor_app_set_ray_tracing (f->app, FALSE);
	g_assert_false (lrg_editor_scene_renderer_get_ray_tracing (renderer));
	lrg_editor_app_set_ray_tracing (f->app, TRUE);
	g_assert_true (lrg_editor_scene_renderer_get_ray_tracing (renderer));
}

#endif /* LRG_BUILD_EDITOR_UI */

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

#ifdef LRG_BUILD_EDITOR_UI
#define ADD(path, func) \
	g_test_add ("/editor-app/hosted/" path, Fixture, NULL, efx_setup, func, efx_teardown)

	ADD ("asks", test_asks);
	ADD ("headless", test_headless);
	ADD ("tabs", test_tabs);
	ADD ("recovery", test_recovery);
	ADD ("frames", test_frames);
	ADD ("abandon", test_abandon);
	ADD ("handled", test_handled);
	ADD ("rays", test_rays);
#undef ADD
#endif

	return g_test_run ();
}
