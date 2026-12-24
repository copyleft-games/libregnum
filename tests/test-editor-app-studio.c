/* test-editor-app-studio.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The drawing tab and the Render panel in lrgeditor, frame by frame
 * without a window: the pointer on the canvas, keys, layers, frames, the
 * palette, the question before a tab with changes closes, and a render
 * started and cancelled with the panel's button.
 */

#include "editor-app-fixture.h"
#include <math.h>
#include <utime.h>

static LrgEditorPixelEditor *
open_picture (EditorAppFixture *f)
{
	g_autoptr(GError)     error = NULL;
	LrgEditorPixelEditor *tab;
	const GrlColor        red = { 200, 30, 30, 255 };

	g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Studio", &error));
	g_assert_no_error (error);
	efx_ipc_ok (f, "{'id':1,'method':'pixel.new','params':{'path':'art/hero.aseprite','width':16}}");
	tab = lrg_editor_pixel_editor_open (f->app, "art/hero.aseprite", &error);
	g_assert_no_error (error);
	g_assert_nonnull (tab);
	efx_frames (f, 3);
	g_assert_true (lrg_editor_pixel_editor_find (f->app, NULL) == tab);
	g_assert_true (lrg_editor_pixel_editor_find (f->app, "art/hero.aseprite") == tab);
	g_assert_true (lrg_editor_pixel_editor_open (f->app, "art/hero.aseprite", &error) == tab);
	lrg_editor_pixel_document_set_color (lrg_editor_pixel_editor_get_document (tab), FALSE, &red);
	return tab;
}

static gboolean
is_set (LrgEditorPixelEditor *tab,
        gint                  x,
        gint                  y)
{
	g_autoptr(GrlImage) image = lrg_editor_pixel_document_render (lrg_editor_pixel_editor_get_document (tab), FALSE);
	g_autoptr(GrlColor) c = grl_image_get_pixel (image, x, y);

	return c->a > 0;
}

static void
drag_pixels (EditorAppFixture     *f,
             LrgEditorPixelEditor *tab,
             gint                  x0,
             gint                  y0,
             gint                  x1,
             gint                  y1)
{
	gfloat ax, ay, bx, by;

	lrg_editor_pixel_editor_pixel_to_canvas (tab, x0, y0, &ax, &ay);
	lrg_editor_pixel_editor_pixel_to_canvas (tab, x1, y1, &bx, &by);
	efx_drag (f, GRL_MOUSE_BUTTON_LEFT, ax, ay, bx, by, 8);
}

static void
test_draw (EditorAppFixture *f,
           gconstpointer     data)
{
	LrgEditorPixelEditor   *tab = open_picture (f);
	LrgEditorPixelDocument *doc = lrg_editor_pixel_editor_get_document (tab);
	gfloat                  zoom = lrg_editor_pixel_editor_get_zoom (tab);
	LrgEditorPixelTool      tool;
	gfloat                  x, y;

	/* fitted: whole pixels, larger than on screen */
	g_assert_cmpfloat (zoom, >=, 2.0f);
	g_assert_cmpfloat (zoom, ==, floorf (zoom));

	drag_pixels (f, tab, 2, 3, 12, 3);
	g_assert_true (is_set (tab, 2, 3));
	g_assert_true (is_set (tab, 7, 3));
	g_assert_true (is_set (tab, 12, 3));
	g_assert_false (is_set (tab, 13, 3));
	g_assert_true (lrg_editor_pixel_document_get_dirty (doc));

	/* undo here is the picture's, not the level's */
	efx_key (f, GRL_KEY_Z, LRG_INPUT_MODIFIER_CTRL);
	g_assert_false (is_set (tab, 7, 3));
	efx_key (f, GRL_KEY_Z, LRG_INPUT_MODIFIER_CTRL | LRG_INPUT_MODIFIER_SHIFT);
	g_assert_true (is_set (tab, 7, 3));

	/* letters choose tools; the buttons do, too */
	efx_key (f, GRL_KEY_U, 0);
	g_object_get (doc, "tool", &tool, NULL);
	g_assert_cmpint (tool, ==, LRG_EDITOR_PIXEL_TOOL_RECTANGLE);
	efx_click_widget (f, efx_find (f, "pixel-filled"));
	drag_pixels (f, tab, 4, 6, 9, 11);
	g_assert_true (is_set (tab, 6, 8));
	efx_click_widget (f, efx_find (f, "pixel-tool-Eraser"));
	g_object_get (doc, "tool", &tool, NULL);
	g_assert_cmpint (tool, ==, LRG_EDITOR_PIXEL_TOOL_ERASER);
	lrg_editor_pixel_editor_pixel_to_canvas (tab, 6, 8, &x, &y);
	efx_click (f, x, y);
	g_assert_false (is_set (tab, 6, 8));

	/* Escape takes a stroke back while the button is down */
	efx_button (f, x + zoom, y, GRL_MOUSE_BUTTON_LEFT, TRUE);
	g_assert_true (lrg_editor_pixel_document_is_drawing (doc));
	efx_key (f, GRL_KEY_ESCAPE, 0);
	g_assert_false (lrg_editor_pixel_document_is_drawing (doc));
	efx_button (f, x + zoom, y, GRL_MOUSE_BUTTON_LEFT, FALSE);
	g_assert_true (is_set (tab, 7, 8));

	/* zooming keeps the pixel under the pointer in place */
	lrg_editor_pixel_editor_set_zoom (tab, 8.0f);
	lrg_editor_pixel_editor_pixel_to_canvas (tab, 3, 3, &x, &y);
	efx_key (f, GRL_KEY_EQUAL, 0);
	g_assert_cmpfloat (lrg_editor_pixel_editor_get_zoom (tab), ==, 12.0f);
	efx_key (f, GRL_KEY_ZERO, 0);
	g_assert_cmpfloat (lrg_editor_pixel_editor_get_zoom (tab), ==, zoom);
}

static void
test_layers_and_frames (EditorAppFixture *f,
                        gconstpointer     data)
{
	LrgEditorPixelEditor   *tab = open_picture (f);
	LrgEditorPixelDocument *doc = lrg_editor_pixel_editor_get_document (tab);
	LrgWidget              *layers = efx_find (f, "pixel-layers");
	gfloat                  x, y, w, h;
	guint                   before = 0;

	drag_pixels (f, tab, 1, 1, 5, 1);
	efx_click_widget (f, efx_find (f, "pixel-layer-add"));
	efx_frames (f, 2);
	g_assert_cmpuint (lrg_image_document_get_n_layers (lrg_editor_pixel_document_get_image_document (doc)), ==, 2);
	g_assert_cmpuint (lrg_image_document_get_active_index (lrg_editor_pixel_document_get_image_document (doc)), ==, 1);

	/* rows are top first: the second row is the bottom layer; its eye */
	efx_rect_of (layers, &x, &y, &w, &h);
	efx_click (f, x + 90.0f, y + h * 0.75f);
	g_assert_cmpuint (lrg_image_document_get_active_index (lrg_editor_pixel_document_get_image_document (doc)), ==, 0);
	efx_click (f, x + 12.0f, y + h * 0.75f);
	g_assert_false (is_set (tab, 3, 1));
	efx_click (f, x + 12.0f, y + h * 0.75f);
	g_assert_true (is_set (tab, 3, 1));

	/* frames, the strip, onion skin */
	efx_click_widget (f, efx_find (f, "pixel-frame-copy"));
	g_assert_cmpuint (lrg_pixel_animation_get_n_frames (lrg_editor_pixel_document_get_animation (doc)), ==, 2);
	g_assert_cmpuint (lrg_pixel_animation_get_current_frame (lrg_editor_pixel_document_get_animation (doc)), ==, 1);
	efx_rect_of (efx_find (f, "pixel-strip"), &x, &y, &w, &h);
	efx_click (f, x + 20.0f, y + 20.0f);
	g_assert_cmpuint (lrg_pixel_animation_get_current_frame (lrg_editor_pixel_document_get_animation (doc)), ==, 0);
	efx_key (f, GRL_KEY_PERIOD, 0);
	g_assert_cmpuint (lrg_pixel_animation_get_current_frame (lrg_editor_pixel_document_get_animation (doc)), ==, 1);
	efx_click_widget (f, efx_find (f, "pixel-onion"));
	g_object_get (doc, "onion-before", &before, NULL);
	g_assert_cmpuint (before, ==, 1);
	efx_click_widget (f, efx_find (f, "pixel-play"));
	g_assert_true (lrg_editor_pixel_editor_get_playing (tab));
	efx_frames (f, 20);
	efx_click_widget (f, efx_find (f, "pixel-frame-remove"));
	g_assert_cmpuint (lrg_pixel_animation_get_n_frames (lrg_editor_pixel_document_get_animation (doc)), ==, 1);

	/* a swatch of the palette, by both buttons */
	efx_rect_of (efx_find (f, "pixel-palette"), &x, &y, &w, &h);
	{
		GrlColor want, got;

		lrg_palette_get_color (lrg_editor_pixel_document_get_palette (doc), 2, &want);
		efx_click (f, x + 50.0f, y + 10.0f);
		lrg_editor_pixel_document_get_color (doc, FALSE, &got);
		g_assert_cmpint (got.r, ==, want.r);
		g_assert_cmpint (got.g, ==, want.g);
	}
}

static void
test_close (EditorAppFixture *f,
            gconstpointer     data)
{
	LrgEditorPixelEditor *tab = open_picture (f);
	g_autofree gchar     *path = NULL;
	g_autoptr(GError)     error = NULL;

	path = g_strdup (lrg_editor_pixel_document_get_path (lrg_editor_pixel_editor_get_document (tab)));

	/* what the IPC draws shows here */
	efx_ipc_ok (f, "{'id':2,'method':'pixel.draw','params':{'op':'pixels','points':[[4,4]],'color':'#ffffff'}}");
	g_assert_true (is_set (tab, 4, 4));

	/* asks first */
	g_assert_false (lrg_editor_pixel_editor_close (tab, FALSE));
	efx_frames (f, 2);
	g_assert_cmpstr (lrg_editor_view_state_get_dialog (lrg_editor_app_get_view_state (f->app)), ==, "pixel-close");
	efx_key (f, GRL_KEY_ESCAPE, 0);
	efx_frames (f, 2);
	g_assert_true (lrg_editor_pixel_editor_find (f->app, path) == tab);

	/* saved with the keys, it closes at once */
	efx_ipc_ok (f, "{'id':3,'method':'pixel.show'}");
	efx_frames (f, 2);
	efx_key (f, GRL_KEY_S, LRG_INPUT_MODIFIER_CTRL);
	g_assert_false (lrg_editor_pixel_document_get_dirty (lrg_editor_pixel_editor_get_document (tab)));
	g_assert_true (lrg_editor_pixel_editor_close (tab, FALSE));
	g_assert_null (lrg_editor_pixel_editor_find (f->app, path));
	g_assert_null (lrg_editor_pixel_document_find (f->editor, path));
	efx_frames (f, 2);

	/* closing the document over IPC closes the tab */
	g_assert_nonnull (lrg_editor_pixel_editor_open (f->app, path, &error));
	efx_ipc_ok (f, "{'id':4,'method':'pixel.close'}");
	g_assert_null (lrg_editor_pixel_editor_find (f->app, path));
	efx_frames (f, 2);
}

static void
test_render_panel (EditorAppFixture *f,
                   gconstpointer     data)
{
	LrgEditorRenderPanel *panel = lrg_editor_render_panel_find (f->app);
	g_autoptr(GError)     error = NULL;
	g_autoptr(JsonNode)   r = NULL;
	LrgEditorJob         *job;
	gint                  i;

	g_assert_nonnull (panel);
	g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Studio", &error));
	efx_ipc_ok (f, "{'id':1,'method':'node.create','params':{'name':'Ball','primitive':'uv-sphere'}}");
	r = efx_ipc_result (f, "{'id':2,'method':'render.show','params':{'mode':'still'}}");
	g_assert_false (json_object_get_boolean_member (json_node_get_object (r), "rendering"));
	efx_frames (f, 3);

	/* the viewport, with the button: started, then cancelled */
	lrg_spin_box_set_value (LRG_SPIN_BOX (efx_find (f, "render-samples")), 60000.0);
	efx_click_widget (f, efx_find (f, "render-start"));
	job = lrg_editor_job_find_running (f->editor, "render.");
	g_assert_nonnull (job);
	efx_frames (f, 3);
	g_assert_true (lrg_widget_get_visible (efx_find (f, "render-progress")));
	efx_click_widget (f, efx_find (f, "render-start"));
	for (i = 0; i < 3000 && lrg_editor_job_get_state (job) == LRG_EDITOR_JOB_RUNNING; i++)
	{
		while (g_main_context_iteration (NULL, FALSE))
			;
		efx_frame (f);
		g_usleep (10000);
	}
	g_assert_cmpint (lrg_editor_job_get_state (job), ==, LRG_EDITOR_JOB_CANCELLED);
	efx_frames (f, 2);
	g_assert_false (lrg_widget_get_visible (efx_find (f, "render-progress")));

	/* over IPC from the viewport */
	efx_ipc_ok (f, "{'id':3,'method':'render.still','params':{'output':'a.png','camera':'viewport','width':32,"
	               "'height':24,'samples':2}}");
	job = lrg_editor_job_find (f->editor, 0);
	while (lrg_editor_job_get_state (job) == LRG_EDITOR_JOB_RUNNING)
		g_main_context_iteration (NULL, TRUE);
	g_assert_cmpstr (lrg_editor_job_get_error (job), ==, NULL);

	/* a film without a sequence is refused with a reason */
	lrg_editor_render_panel_set_film (panel, TRUE);
	g_assert_null (lrg_editor_render_panel_start (panel, &error));
	g_assert_nonnull (error);
	g_assert_nonnull (strstr (error->message, "sequence"));
}

/* One undo step for each drag of the opacity slider, never one that belongs to
 * another layer. */
static void
test_opacity (EditorAppFixture *f,
              gconstpointer     data)
{
	LrgEditorPixelEditor   *tab = open_picture (f);
	LrgEditorPixelDocument *doc = lrg_editor_pixel_editor_get_document (tab);
	LrgImageDocument       *layers;
	LrgWidget              *slider;
	gfloat                  x;
	gfloat                  y;
	gfloat                  w;
	gfloat                  h;
	gfloat                  first;

	efx_click_widget (f, efx_find (f, "pixel-layer-add"));
	efx_frames (f, 3);
	slider = efx_find (f, "pixel-layer-opacity");
	g_assert_nonnull (slider);
	efx_rect_of (slider, &x, &y, &w, &h);
	efx_drag (f, GRL_MOUSE_BUTTON_LEFT, x + w * 0.9f, y + h * 0.5f, x + w * 0.5f, y + h * 0.5f, 5);
	efx_frames (f, 2);
	layers = lrg_editor_pixel_document_get_image_document (doc);
	first = lrg_image_layer_get_opacity (lrg_image_document_get_layer (layers, 1));
	g_assert_cmpfloat (first, <, 0.7f);

	/* the other layer: the first one keeps what it got, up to the 255 steps
	 * of an undone picture */
	lrg_editor_pixel_document_set_active_layer (doc, 0);
	efx_frames (f, 3);
	efx_drag (f, GRL_MOUSE_BUTTON_LEFT, x + w * 0.9f, y + h * 0.5f, x + w * 0.3f, y + h * 0.5f, 5);
	efx_frames (f, 2);
	layers = lrg_editor_pixel_document_get_image_document (doc);
	g_assert_cmpfloat_with_epsilon (lrg_image_layer_get_opacity (lrg_image_document_get_layer (layers, 1)), first, 0.005f);
	g_assert_cmpfloat (lrg_image_layer_get_opacity (lrg_image_document_get_layer (layers, 0)), <, 0.5f);

	/* a drag is one step, two are two */
	efx_drag (f, GRL_MOUSE_BUTTON_LEFT, x + w * 0.3f, y + h * 0.5f, x + w * 0.8f, y + h * 0.5f, 5);
	efx_frames (f, 2);
	lrg_editor_pixel_document_undo (doc);
	layers = lrg_editor_pixel_document_get_image_document (doc);
	g_assert_cmpfloat (lrg_image_layer_get_opacity (lrg_image_document_get_layer (layers, 0)), <, 0.5f);
	lrg_editor_pixel_document_undo (doc);
	layers = lrg_editor_pixel_document_get_image_document (doc);
	g_assert_cmpfloat_with_epsilon (lrg_image_layer_get_opacity (lrg_image_document_get_layer (layers, 0)), 1.0f, 0.005f);
	g_assert_cmpfloat_with_epsilon (lrg_image_layer_get_opacity (lrg_image_document_get_layer (layers, 1)), first, 0.005f);
}

/* The sheet of a picture is written again, the picture of somebody else is
 * not. */
static void
test_export (EditorAppFixture *f,
             gconstpointer     data)
{
	g_autofree gchar *sheet = NULL;
	g_autofree gchar *picture = NULL;
	g_autofree gchar *second = NULL;
	g_autofree gchar *image = NULL;
	g_autofree gchar *third = NULL;
	g_autofree gchar *before = NULL;
	g_autofree gchar *after = NULL;
	g_autofree gchar *text = NULL;

	open_picture (f);
	sheet = g_build_filename (f->project, "art", "hero.rsprite", NULL);
	picture = g_build_filename (f->project, "art", "hero.png", NULL);
	second = g_build_filename (f->project, "art", "hero-sheet.rsprite", NULL);
	image = g_build_filename (f->project, "art", "hero-sheet.png", NULL);
	third = g_build_filename (f->project, "art", "hero-sheet-2.rsprite", NULL);
	efx_click_widget (f, efx_find (f, "pixel-export"));
	g_assert_true (g_file_test (sheet, G_FILE_TEST_EXISTS));
	efx_click_widget (f, efx_find (f, "pixel-export"));
	g_assert_false (g_file_test (second, G_FILE_TEST_EXISTS));

	/* now hero.rsprite is a sheet of a picture we did not make: it stays, and
	 * so does the picture, however often we export */
	g_assert_true (g_file_set_contents (picture, "mine", -1, NULL));
	g_assert_true (g_file_get_contents (sheet, &before, NULL, NULL));
	efx_click_widget (f, efx_find (f, "pixel-export"));
	efx_click_widget (f, efx_find (f, "pixel-export"));
	g_assert_true (g_file_get_contents (sheet, &after, NULL, NULL));
	g_assert_cmpstr (before, ==, after);
	g_assert_true (g_file_get_contents (picture, &text, NULL, NULL));
	g_assert_cmpstr (text, ==, "mine");
	g_assert_true (g_file_test (second, G_FILE_TEST_EXISTS));
	g_assert_true (g_file_test (image, G_FILE_TEST_EXISTS));
	g_assert_false (g_file_test (third, G_FILE_TEST_EXISTS));

	/* a picture in the way alone does not make a new sheet each time */
	g_assert_cmpint (g_unlink (sheet), ==, 0);
	g_assert_cmpint (g_unlink (second), ==, 0);
	efx_click_widget (f, efx_find (f, "pixel-export"));
	efx_click_widget (f, efx_find (f, "pixel-export"));
	g_assert_true (g_file_test (sheet, G_FILE_TEST_EXISTS));
	g_assert_false (g_file_test (second, G_FILE_TEST_EXISTS));
}

/* A picture that was not saved comes back after a crash, as a step. */
static void
test_autosave (EditorAppFixture *f,
               gconstpointer     data)
{
	LrgEditorPixelEditor   *tab = open_picture (f);
	LrgEditorPixelDocument *doc = lrg_editor_pixel_editor_get_document (tab);
	g_autofree gchar       *path = g_strdup (lrg_editor_pixel_document_get_path (doc));
	g_autofree gchar       *before = NULL;
	g_autofree gchar       *after = NULL;
	g_autoptr(GError)       error = NULL;
	struct utimbuf          old = { 1000000000, 1000000000 };
	gsize                   n = 0;
	gsize                   m = 0;

	g_assert_cmpint (g_utime (path, &old), ==, 0);
	g_assert_true (g_file_get_contents (path, &before, &n, NULL));
	g_object_set (lrg_editor_app_get_settings (f->app), "autosave-interval", 1, NULL);
	efx_ipc_ok (f, "{'id':2,'method':'pixel.draw','params':{'op':'pixels','points':[[4,4]],'color':'#ffffff'}}");
	efx_frames (f, 90);
	g_assert_true (g_file_get_contents (path, &after, &m, NULL));
	g_assert_cmpmem (before, n, after, m);

	/* another editor on the same project finds it */
	g_clear_object (&f->app);
	g_clear_object (&f->editor);
	f->editor = lrg_editor_new ();
	f->app = lrg_editor_app_new (f->editor);
	g_assert_true (lrg_editor_app_open_project (f->app, f->project, &error));
	g_assert_no_error (error);
	tab = lrg_editor_pixel_editor_open (f->app, "art/hero.aseprite", &error);
	g_assert_no_error (error);
	doc = lrg_editor_pixel_editor_get_document (tab);
	g_assert_true (is_set (tab, 4, 4));
	g_assert_true (lrg_editor_pixel_document_get_dirty (doc));
	lrg_editor_pixel_document_undo (doc);
	g_assert_false (is_set (tab, 4, 4));

	/* thrown away on purpose: gone for good */
	lrg_editor_pixel_document_redo (doc);
	g_assert_true (lrg_editor_pixel_editor_close (tab, TRUE));
	tab = lrg_editor_pixel_editor_open (f->app, "art/hero.aseprite", &error);
	g_assert_no_error (error);
	g_assert_false (is_set (tab, 4, 4));
}

/* One that is opened over IPC without a tab brings the old work back too, and
 * the next autosave has both. */
static void
test_autosave_ipc (EditorAppFixture *f,
                   gconstpointer     data)
{
	LrgEditorPixelEditor   *tab = open_picture (f);
	LrgEditorPixelDocument *doc = lrg_editor_pixel_editor_get_document (tab);
	g_autofree gchar       *path = g_strdup (lrg_editor_pixel_document_get_path (doc));
	g_autoptr(GError)       error = NULL;
	struct utimbuf          old = { 1000000000, 1000000000 };
	gint                    i;

	g_assert_cmpint (g_utime (path, &old), ==, 0);
	g_object_set (lrg_editor_app_get_settings (f->app), "autosave-interval", 1, NULL);
	efx_ipc_ok (f, "{'id':1,'method':'pixel.draw','params':{'op':'pixels','points':[[4,4]],'color':'#ffffff'}}");
	efx_frames (f, 90);
	for (i = 0; i < 2; i++)
	{
		g_autofree gchar *settings = g_build_filename (f->dir, "second.yaml", NULL);

		/* as after a crash */
		g_clear_object (&f->app);
		g_clear_object (&f->editor);
		f->editor = lrg_editor_new ();
		f->app = lrg_editor_app_new (f->editor);
		g_assert_true (lrg_editor_app_load_settings (f->app, settings, &error));
		g_assert_true (lrg_editor_app_open_project (f->app, f->project, &error));
		g_assert_no_error (error);
		g_object_set (lrg_editor_app_get_settings (f->app), "autosave-interval", 1, NULL);
		if (i == 0)
			efx_ipc_ok (f, "{'id':2,'method':'pixel.draw','params':{'path':'art/hero.aseprite','op':'pixels',"
			               "'points':[[9,9]],'color':'#ffffff'}}");
		efx_frames (f, 90);
	}
	tab = lrg_editor_pixel_editor_open (f->app, "art/hero.aseprite", &error);
	g_assert_no_error (error);
	g_assert_true (is_set (tab, 4, 4));
	g_assert_true (is_set (tab, 9, 9));
	lrg_editor_pixel_document_undo (lrg_editor_pixel_editor_get_document (tab));
	g_assert_false (is_set (tab, 4, 4));
}

/* The film comes from the file: not when the panel shows something newer. */
static void
test_render_dirty (EditorAppFixture *f,
                   gconstpointer     data)
{
	LrgEditorRenderPanel    *panel = lrg_editor_render_panel_find (f->app);
	LrgEditorSequencerPanel *sequencer = lrg_editor_sequencer_panel_find (f->app);
	g_autofree gchar        *path = NULL;
	g_autoptr(GError)        error = NULL;

	g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Studio", &error));
	path = g_build_filename (f->project, "intro.cutscene.yaml", NULL);
	g_assert_true (g_file_set_contents (path, "name: intro\nduration: 2\ntracks: []\n", -1, NULL));
	efx_ipc_ok (f, "{'id':1,'method':'sequence.open','params':{'path':'intro.cutscene.yaml'}}");
	efx_ipc_ok (f, "{'id':2,'method':'sequence.add_track','params':{'kind':'event'}}");
	efx_frames (f, 2);
	g_assert_true (lrg_editor_sequencer_panel_get_dirty (sequencer));
	lrg_editor_render_panel_set_film (panel, TRUE);
	g_assert_null (lrg_editor_render_panel_start (panel, &error));
	g_assert_nonnull (error);
	g_assert_nonnull (strstr (error->message, "unsaved"));
	g_assert_null (lrg_editor_job_find_running (f->editor, "render."));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add ("/editor-app-studio/draw", EditorAppFixture, NULL, efx_setup, test_draw, efx_teardown);
	g_test_add ("/editor-app-studio/layers-and-frames", EditorAppFixture, NULL, efx_setup, test_layers_and_frames,
	            efx_teardown);
	g_test_add ("/editor-app-studio/close", EditorAppFixture, NULL, efx_setup, test_close, efx_teardown);
	g_test_add ("/editor-app-studio/render-panel", EditorAppFixture, NULL, efx_setup, test_render_panel, efx_teardown);
	g_test_add ("/editor-app-studio/opacity", EditorAppFixture, NULL, efx_setup, test_opacity, efx_teardown);
	g_test_add ("/editor-app-studio/export", EditorAppFixture, NULL, efx_setup, test_export, efx_teardown);
	g_test_add ("/editor-app-studio/autosave", EditorAppFixture, NULL, efx_setup, test_autosave, efx_teardown);
	g_test_add ("/editor-app-studio/autosave-ipc", EditorAppFixture, NULL, efx_setup, test_autosave_ipc, efx_teardown);
	g_test_add ("/editor-app-studio/render-dirty", EditorAppFixture, NULL, efx_setup, test_render_dirty, efx_teardown);

	return g_test_run ();
}
