/* test-studio-api-editor.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The small public functions of the editor's jobs, pixel documents, pixel
 * editor and render panel (see test-studio-api.c for the other modules).
 * Headless: the application is driven through editor-app-fixture.h.
 */

#include "editor-app-fixture.h"

/* ==========================================================================
 * Jobs
 * ========================================================================== */

static JsonNode *
number_node (gint64 value)
{
	JsonNode   *node = json_node_new (JSON_NODE_OBJECT);
	JsonObject *object = json_object_new ();

	json_object_set_int_member (object, "frames", value);
	json_node_take_object (node, object);
	return node;
}

static void
on_finished (LrgEditorJob *job,
             gpointer      user_data)
{
	(*(guint *) user_data)++;
}

/* A job done in steps: named, listed, finished once. */
static void
test_job_life (void)
{
	g_autoptr(LrgEditor)    editor = lrg_editor_new ();
	g_autoptr(GError)       error = NULL;
	g_autoptr(GError)       failure = g_error_new_literal (G_IO_ERROR, G_IO_ERROR_NO_SPACE, "the disk is full");
	g_autoptr(GList)        jobs = NULL;
	LrgEditorJob           *render;
	LrgEditorJob           *import;
	gdouble                 elapsed;
	guint                   finished = 0;

	g_assert_null (lrg_editor_job_list (editor));
	render = lrg_editor_job_begin (editor, "render", "Shot 4", &error);
	g_assert_no_error (error);
	import = lrg_editor_job_begin (editor, "import", NULL, &error);
	g_assert_no_error (error);

	g_assert_cmpstr (lrg_editor_job_get_kind (render), ==, "render");
	g_assert_cmpstr (lrg_editor_job_get_label (render), ==, "Shot 4");
	/* a job without a label is called what it is */
	g_assert_cmpstr (lrg_editor_job_get_label (import), ==, "import");
	g_assert_cmpuint (lrg_editor_job_get_id (render), !=, 0);
	g_assert_cmpuint (lrg_editor_job_get_id (import), >, lrg_editor_job_get_id (render));
	g_assert_true (lrg_editor_job_find (editor, lrg_editor_job_get_id (import)) == import);

	/* oldest first */
	jobs = lrg_editor_job_list (editor);
	g_assert_cmpuint (g_list_length (jobs), ==, 2);
	g_assert_true (jobs->data == (gpointer) render);
	g_assert_true (jobs->next->data == (gpointer) import);

	g_signal_connect (render, "finished", G_CALLBACK (on_finished), &finished);
	g_assert_cmpint (lrg_editor_job_get_state (render), ==, LRG_EDITOR_JOB_RUNNING);
	g_assert_cmpfloat (lrg_editor_job_get_elapsed (render), >=, 0.0);
	lrg_editor_job_finish (render, NULL);
	g_assert_cmpuint (finished, ==, 1);
	g_assert_cmpint (lrg_editor_job_get_state (render), ==, LRG_EDITOR_JOB_DONE);
	g_assert_cmpfloat (lrg_editor_job_get_progress (render), ==, 1.0);
	/* the clock has stopped */
	elapsed = lrg_editor_job_get_elapsed (render);
	g_assert_cmpfloat (elapsed, >=, 0.0);
	g_assert_cmpfloat (lrg_editor_job_get_elapsed (render), ==, elapsed);

	lrg_editor_job_finish (import, failure);
	g_assert_cmpint (lrg_editor_job_get_state (import), ==, LRG_EDITOR_JOB_FAILED);
	g_assert_cmpstr (lrg_editor_job_get_error (import), ==, "the disk is full");
}

/* Only so many run at once, and one that ends makes room. */
static void
test_job_limit (void)
{
	g_autoptr(LrgEditor)  editor = lrg_editor_new ();
	g_autoptr(GError)     error = NULL;
	LrgEditorJob         *first = NULL;
	guint                 i;

	for (i = 0; i < LRG_EDITOR_JOB_MAX_RUNNING; i++)
	{
		LrgEditorJob *job = lrg_editor_job_begin (editor, "bake", NULL, &error);

		g_assert_no_error (error);
		if (first == NULL)
			first = job;
	}
	g_assert_null (lrg_editor_job_begin (editor, "bake", NULL, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_BUSY);
	g_clear_error (&error);
	lrg_editor_job_finish (first, NULL);
	g_assert_nonnull (lrg_editor_job_begin (editor, "bake", NULL, &error));
	g_assert_no_error (error);
}

static void
test_job_cancel (void)
{
	g_autoptr(LrgEditor)     editor = lrg_editor_new ();
	g_autoptr(GError)        error = NULL;
	LrgEditorJob            *job = lrg_editor_job_begin (editor, "render", NULL, &error);
	g_autoptr(GCancellable)  cancellable = NULL;

	g_assert_no_error (error);
	cancellable = g_object_ref (lrg_editor_job_get_cancellable (job));
	g_assert_false (g_cancellable_is_cancelled (cancellable));
	g_assert_true (lrg_editor_job_cancel (job));
	g_assert_true (g_cancellable_set_error_if_cancelled (cancellable, &error));
	lrg_editor_job_finish (job, error);
	g_assert_cmpint (lrg_editor_job_get_state (job), ==, LRG_EDITOR_JOB_CANCELLED);
	g_assert_false (lrg_editor_job_cancel (job));
}

/* What a job made, and what it has so far, are handed out as copies. */
static void
test_job_result (void)
{
	const GrlColor       red = { 200, 30, 20, 255 };
	const GrlColor       blue = { 20, 30, 200, 255 };
	g_autoptr(LrgEditor) editor = lrg_editor_new ();
	g_autoptr(GrlImage)  image = grl_image_new_color (4, 3, &red);
	g_autoptr(GrlImage)  shown = NULL;
	g_autoptr(JsonNode)  result = NULL;
	g_autoptr(JsonNode)  again = NULL;
	g_autoptr(GError)    error = NULL;
	LrgEditorJob        *job = lrg_editor_job_begin (editor, "render", NULL, &error);
	guint                serial;

	g_assert_no_error (error);
	g_assert_null (lrg_editor_job_dup_result (job));
	g_assert_null (lrg_editor_job_dup_preview (job));

	serial = lrg_editor_job_get_preview_serial (job);
	lrg_editor_job_set_preview (job, image);
	g_assert_cmpuint (lrg_editor_job_get_preview_serial (job), !=, serial);
	grl_image_clear_background (image, &blue);
	shown = lrg_editor_job_dup_preview (job);
	g_assert_true (shown != image);
	g_assert_cmpint (grl_image_get_width (shown), ==, 4);
	g_assert_cmpint (grl_image_get_height (shown), ==, 3);
	g_assert_cmpuint (grl_image_get_pixels (shown, NULL)[0], ==, 200);

	lrg_editor_job_set_result (job, number_node (48));
	lrg_editor_job_finish (job, NULL);
	result = lrg_editor_job_dup_result (job);
	g_assert_nonnull (result);
	g_assert_cmpint (json_object_get_int_member (json_node_get_object (result), "frames"), ==, 48);

	/* what is done to a copy does not reach the job */
	json_object_set_int_member (json_node_get_object (result), "frames", 7);
	again = lrg_editor_job_dup_result (job);
	g_assert_cmpint (json_object_get_int_member (json_node_get_object (again), "frames"), ==, 48);
}

/* ==========================================================================
 * Pixel documents
 * ========================================================================== */

static guint8
alpha_at (LrgEditorPixelDocument *document,
          gint                    x,
          gint                    y)
{
	g_autoptr(GrlImage) image = lrg_editor_pixel_document_render (document, FALSE);

	return grl_image_get_pixels (image, NULL)[(y * grl_image_get_width (image) + x) * 4 + 3];
}

static void
test_document_can_open (void)
{
	g_assert_true (lrg_editor_pixel_document_can_open ("art/hero.aseprite"));
	g_assert_true (lrg_editor_pixel_document_can_open ("HERO.ASE"));
	g_assert_true (lrg_editor_pixel_document_can_open ("hero.Png"));
	g_assert_false (lrg_editor_pixel_document_can_open ("hero.jpg"));
	g_assert_false (lrg_editor_pixel_document_can_open ("png"));
	g_assert_false (lrg_editor_pixel_document_can_open (".png"));
	g_assert_false (lrg_editor_pixel_document_can_open (NULL));
}

/* A change made with the painter is one undo step with a name, or none. */
static void
test_document_change (void)
{
	g_autoptr(LrgEditorPixelDocument) document = lrg_editor_pixel_document_new (8, 8);
	const GrlColor                    red = { 200, 30, 30, 255 };
	LrgPixelPainter                  *painter = lrg_editor_pixel_document_get_painter (document);
	g_autoptr(GError)                 error = NULL;
	guint                             serial;

	g_assert_true (lrg_pixel_painter_get_document (painter) == lrg_editor_pixel_document_get_image_document (document));
	lrg_pixel_painter_set_color (painter, &red);

	/* kept */
	serial = lrg_editor_pixel_document_get_serial (document);
	g_assert_true (lrg_editor_pixel_document_begin (document, "Flood", FALSE, &error));
	g_assert_no_error (error);
	g_assert_false (lrg_editor_pixel_document_begin (document, "Another", FALSE, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_BUSY);
	g_clear_error (&error);
	g_assert_true (lrg_pixel_painter_fill (painter, 2, 2, 0.0f, TRUE));
	g_assert_true (lrg_editor_pixel_document_end (document, TRUE));
	g_assert_cmpstr (lrg_editor_pixel_document_get_undo_label (document, FALSE), ==, "Flood");
	g_assert_cmpuint (lrg_editor_pixel_document_get_serial (document), !=, serial);
	g_assert_cmpuint (alpha_at (document, 7, 7), ==, 255);
	g_assert_true (lrg_editor_pixel_document_undo (document));
	g_assert_cmpuint (alpha_at (document, 7, 7), ==, 0);

	/* taken back; the undo may have replaced the painter */
	painter = lrg_editor_pixel_document_get_painter (document);
	lrg_pixel_painter_set_color (painter, &red);
	g_assert_true (lrg_editor_pixel_document_begin (document, "Flood", FALSE, &error));
	g_assert_true (lrg_pixel_painter_fill (painter, 2, 2, 0.0f, TRUE));
	g_assert_false (lrg_editor_pixel_document_end (document, FALSE));
	g_assert_cmpuint (alpha_at (document, 2, 2), ==, 0);
	g_assert_null (lrg_editor_pixel_document_get_undo_label (document, FALSE));

	/* nothing drawn, nothing to undo */
	g_assert_true (lrg_editor_pixel_document_begin (document, "Nothing", FALSE, &error));
	g_assert_false (lrg_editor_pixel_document_end (document, TRUE));
	g_assert_null (lrg_editor_pixel_document_get_undo_label (document, FALSE));

	/* a look does not change the picture */
	serial = lrg_editor_pixel_document_get_serial (document);
	g_assert_cmpuint (alpha_at (document, 0, 0), ==, 0);
	g_assert_cmpuint (lrg_editor_pixel_document_get_serial (document), ==, serial);
}

static void
test_document_order (void)
{
	g_autoptr(LrgEditorPixelDocument) document = lrg_editor_pixel_document_new (4, 4);
	LrgPixelAnimation                *animation = lrg_editor_pixel_document_get_animation (document);
	LrgImageDocument                 *layers = lrg_editor_pixel_document_get_image_document (document);
	g_autoptr(GError)                 error = NULL;

	/* the layer drawn on: a choice, not a change */
	g_assert_cmpint (lrg_editor_pixel_document_add_layer (document, "ink"), ==, 1);
	g_assert_true (lrg_editor_pixel_document_set_active_layer (document, 0));
	g_assert_cmpint (lrg_image_document_get_active_index (layers), ==, 0);
	g_assert_true (lrg_editor_pixel_document_set_active_layer (document, 1));
	g_assert_cmpint (lrg_image_document_get_active_index (layers), ==, 1);
	g_assert_false (lrg_editor_pixel_document_set_active_layer (document, 2));
	g_assert_cmpint (lrg_image_document_get_active_index (layers), ==, 1);

	/* three frames of 10, 20 and 30 ms */
	lrg_editor_pixel_document_add_frame (document, FALSE);
	lrg_editor_pixel_document_add_frame (document, FALSE);
	g_assert_cmpuint (lrg_pixel_animation_get_n_frames (animation), ==, 3);
	g_assert_true (lrg_editor_pixel_document_begin (document, "Timing", TRUE, &error));
	g_assert_no_error (error);
	lrg_pixel_animation_set_frame_duration (animation, 0, 10);
	lrg_pixel_animation_set_frame_duration (animation, 1, 20);
	lrg_pixel_animation_set_frame_duration (animation, 2, 30);
	g_assert_true (lrg_editor_pixel_document_end (document, TRUE));

	g_assert_true (lrg_editor_pixel_document_move_frame (document, 0, 2));
	g_assert_cmpuint (lrg_pixel_animation_get_frame_duration (animation, 0), ==, 20);
	g_assert_cmpuint (lrg_pixel_animation_get_frame_duration (animation, 1), ==, 30);
	g_assert_cmpuint (lrg_pixel_animation_get_frame_duration (animation, 2), ==, 10);
	g_assert_cmpuint (lrg_pixel_animation_get_current_frame (animation), ==, 2);
	g_assert_false (lrg_editor_pixel_document_move_frame (document, 0, 3));
	g_assert_false (lrg_editor_pixel_document_move_frame (document, 3, 0));
	/* undo may put another animation in its place */
	g_assert_true (lrg_editor_pixel_document_undo (document));
	animation = lrg_editor_pixel_document_get_animation (document);
	g_assert_cmpuint (lrg_pixel_animation_get_frame_duration (animation, 0), ==, 10);
	g_assert_cmpuint (lrg_pixel_animation_get_frame_duration (animation, 2), ==, 30);
}

static void
on_closed (LrgEditorPixelDocument *document,
           gpointer                user_data)
{
	(*(guint *) user_data)++;
}

/* An editor holds each file once, the last used one at the end. */
static void
test_document_list (void)
{
	g_autoptr(LrgEditor)               editor = lrg_editor_new ();
	g_autoptr(GError)                  error = NULL;
	g_autofree gchar                  *dir = g_dir_make_tmp ("lrg-studio-api-XXXXXX", &error);
	g_autofree gchar                  *a = g_build_filename (dir, "a.aseprite", NULL);
	g_autofree gchar                  *b = g_build_filename (dir, "b.aseprite", NULL);
	g_autofree gchar                  *none = g_build_filename (dir, "none.png", NULL);
	g_autoptr(LrgEditorPixelDocument)  fresh = lrg_editor_pixel_document_new (5, 7);
	g_autoptr(GList)                  open = NULL;
	LrgEditorPixelDocument            *first;
	LrgEditorPixelDocument            *second;
	guint                              closed = 0;

	g_assert_no_error (error);
	g_assert_null (lrg_editor_pixel_document_list (editor));
	g_assert_true (lrg_editor_pixel_document_save (fresh, a, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_editor_pixel_document_save (fresh, b, &error));
	g_assert_no_error (error);

	first = lrg_editor_pixel_document_open (editor, a, &error);
	g_assert_no_error (error);
	g_assert_cmpint (lrg_image_document_get_width (lrg_editor_pixel_document_get_image_document (first)), ==, 5);
	g_assert_cmpint (lrg_image_document_get_height (lrg_editor_pixel_document_get_image_document (first)), ==, 7);
	second = lrg_editor_pixel_document_open (editor, b, &error);
	g_assert_no_error (error);
	g_assert_true (second != first);
	g_assert_true (lrg_editor_pixel_document_open (editor, a, &error) == first);
	g_assert_null (lrg_editor_pixel_document_open (editor, none, &error));
	g_assert_nonnull (error);

	open = lrg_editor_pixel_document_list (editor);
	g_assert_cmpuint (g_list_length (open), ==, 2);
	g_assert_true (open->data == (gpointer) second);
	g_assert_true (open->next->data == (gpointer) first);

	g_signal_connect (first, "closed", G_CALLBACK (on_closed), &closed);
	lrg_editor_pixel_document_close (editor, first);
	g_assert_cmpuint (closed, ==, 1);
	g_assert_null (lrg_editor_pixel_document_find (editor, a));
	g_assert_true (lrg_editor_pixel_document_find (editor, NULL) == second);
	efx_rm_rf (dir);
}

/* ==========================================================================
 * The application
 * ========================================================================== */

static void
test_pixel_editor (EditorAppFixture *f,
                   gconstpointer     data)
{
	static const gchar *const  names[] = { "pixel.new", "pixel.grid", "pixel.onion", "pixel.play", "pixel.outline",
	                                       "pixel.export-sheet" };
	LrgEditorActions          *actions = lrg_editor_app_get_actions (f->app);
	g_autoptr(GError)          error = NULL;
	g_autoptr(GList)           before = lrg_editor_actions_list (actions);
	g_autoptr(GList)           after = NULL;
	LrgEditorPixelEditor      *tab;
	LrgEditorPixelDocument    *document;
	LrgPixelAnimation         *animation;
	gboolean                   grid;
	guint                      i;

	/* the application has installed it; again changes nothing */
	lrg_editor_pixel_editor_install (f->app);
	after = lrg_editor_actions_list (actions);
	g_assert_cmpuint (g_list_length (after), ==, g_list_length (before));
	for (i = 0; i < G_N_ELEMENTS (names); i++)
		g_assert_true (lrg_editor_actions_has (actions, names[i]));
	lrg_editor_actions_refresh_state (actions);
	g_assert_false (lrg_editor_actions_is_enabled (actions, "pixel.grid"));

	g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Studio", &error));
	g_assert_no_error (error);
	efx_ipc_ok (f, "{'id':1,'method':'pixel.new','params':{'path':'art/hero.aseprite','width':16}}");
	tab = lrg_editor_pixel_editor_open (f->app, "art/hero.aseprite", &error);
	g_assert_no_error (error);
	efx_frames (f, 3);

	/* the grid, from C, from the action and as IPC sees it */
	grid = lrg_editor_pixel_editor_get_show_grid (tab);
	lrg_editor_pixel_editor_set_show_grid (tab, !grid);
	g_assert_true (lrg_editor_pixel_editor_get_show_grid (tab) == !grid);
	{
		g_autoptr(JsonNode) shown = efx_ipc_result (f, "{'id':2,'method':'pixel.show'}");

		g_assert_true (json_object_get_boolean_member (json_node_get_object (shown), "grid") == !grid);
	}
	lrg_editor_actions_refresh_state (actions);
	g_assert_true (lrg_editor_actions_activate (actions, "pixel.grid"));
	g_assert_true (lrg_editor_pixel_editor_get_show_grid (tab) == grid);

	/* playing leaves the frame that is drawn on alone */
	document = lrg_editor_pixel_editor_get_document (tab);
	animation = lrg_editor_pixel_document_get_animation (document);
	lrg_editor_pixel_document_add_frame (document, TRUE);
	g_assert_false (lrg_editor_pixel_editor_get_playing (tab));
	lrg_editor_pixel_editor_set_playing (tab, TRUE);
	g_assert_true (lrg_editor_pixel_editor_get_playing (tab));
	efx_frames (f, 10);
	g_assert_true (lrg_editor_pixel_editor_get_playing (tab));
	g_assert_cmpuint (lrg_pixel_animation_get_current_frame (animation), ==, 1);
	lrg_editor_pixel_editor_set_playing (tab, FALSE);
	g_assert_false (lrg_editor_pixel_editor_get_playing (tab));
}

static void
test_render_panel (EditorAppFixture *f,
                   gconstpointer     data)
{
	LrgEditorRenderPanel *panel = lrg_editor_render_panel_find (f->app);
	LrgEditorRenderPanel *own;

	g_assert_nonnull (panel);
	g_assert_false (lrg_editor_render_panel_get_film (panel));
	lrg_editor_render_panel_set_film (panel, TRUE);
	g_assert_true (lrg_editor_render_panel_get_film (panel));
	efx_ipc_ok (f, "{'id':1,'method':'render.show','params':{'mode':'still'}}");
	g_assert_false (lrg_editor_render_panel_get_film (panel));

	/* a panel of its own has its own settings, and is the one found */
	own = lrg_editor_render_panel_new (f->app);
	g_object_ref_sink (own);
	g_assert_true (lrg_editor_render_panel_find (f->app) == own);
	lrg_editor_render_panel_set_film (own, TRUE);
	g_assert_true (lrg_editor_render_panel_get_film (own));
	g_assert_false (lrg_editor_render_panel_get_film (panel));
	g_assert_true (lrg_editor_actions_has (lrg_editor_app_get_actions (f->app), "render.start"));
	g_object_set_data_full (G_OBJECT (f->app), "test-render-panel", own, g_object_unref);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/studio-api-editor/job/life", test_job_life);
	g_test_add_func ("/studio-api-editor/job/limit", test_job_limit);
	g_test_add_func ("/studio-api-editor/job/cancel", test_job_cancel);
	g_test_add_func ("/studio-api-editor/job/result", test_job_result);
	g_test_add_func ("/studio-api-editor/document/can-open", test_document_can_open);
	g_test_add_func ("/studio-api-editor/document/change", test_document_change);
	g_test_add_func ("/studio-api-editor/document/order", test_document_order);
	g_test_add_func ("/studio-api-editor/document/list", test_document_list);
	g_test_add ("/studio-api-editor/app/pixel-editor", EditorAppFixture, NULL, efx_setup, test_pixel_editor, efx_teardown);
	g_test_add ("/studio-api-editor/app/render-panel", EditorAppFixture, NULL, efx_setup, test_render_panel, efx_teardown);

	return g_test_run ();
}
