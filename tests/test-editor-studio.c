/* test-editor-studio.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The editor's studio tools without a window: jobs, the pixel art document
 * (tools, undo, files), and the job.*, mesh.*, groom.*, texture.*,
 * backdrop.*, sprite.bake, render.*, pixel.* and generate.* IPC methods.
 */

#include <libregnum.h>
#include <glib/gstdio.h>
#include <string.h>

typedef struct
{
	LrgEditor       *editor;
	LrgEditorServer *server;
	gchar           *dir;
} Fixture;

static void
set_up (Fixture       *f,
        gconstpointer  data)
{
	f->editor = lrg_editor_new ();
	f->server = lrg_editor_server_new (f->editor);
	f->dir = g_dir_make_tmp ("lrg-studio-XXXXXX", NULL);
	lrg_editor_server_set_project_dir (f->server, f->dir);
}

static void
remove_tree (const gchar *path)
{
	GDir        *dir = g_dir_open (path, 0, NULL);
	const gchar *name;

	while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
	{
		g_autofree gchar *full = g_build_filename (path, name, NULL);

		if (g_file_test (full, G_FILE_TEST_IS_DIR))
			remove_tree (full);
		else
			g_unlink (full);
	}
	if (dir != NULL)
		g_dir_close (dir);
	g_rmdir (path);
}

static void
tear_down (Fixture       *f,
           gconstpointer  data)
{
	g_clear_object (&f->server);
	g_clear_object (&f->editor);
	remove_tree (f->dir);
	g_free (f->dir);
}

static gchar *
in_dir (Fixture     *f,
        const gchar *name)
{
	return g_build_filename (f->dir, name, NULL);
}

static void
write_file (Fixture     *f,
            const gchar *name,
            const gchar *text)
{
	g_autofree gchar  *path = in_dir (f, name);
	g_autoptr(GError)  error = NULL;

	g_file_set_contents (path, text, -1, &error);
	g_assert_no_error (error);
}

static gboolean
exists (Fixture     *f,
        const gchar *name)
{
	g_autofree gchar *path = in_dir (f, name);

	return g_file_test (path, G_FILE_TEST_IS_REGULAR);
}

static gchar *
checksum (Fixture     *f,
          const gchar *name)
{
	g_autofree gchar  *path = in_dir (f, name);
	g_autofree gchar  *data = NULL;
	g_autoptr(GError)  error = NULL;
	gsize              size = 0;

	g_file_get_contents (path, &data, &size, &error);
	g_assert_no_error (error);
	return g_compute_checksum_for_data (G_CHECKSUM_SHA256, (const guchar *) data, size);
}

/* The whole response of a request; quotes in PARAMS are ' for legibility. */
static JsonNode *
request (Fixture     *f,
         const gchar *method,
         const gchar *params)
{
	g_autofree gchar     *json = g_strdelimit (g_strdup (params != NULL ? params : "{}"), "'", '"');
	g_autofree gchar     *line = g_strdup_printf ("{\"id\":1,\"method\":\"%s\",\"params\":%s}", method, json);
	g_autofree gchar     *reply = lrg_editor_server_dispatch (f->server, line);
	g_autoptr(JsonParser) parser = json_parser_new ();
	g_autoptr(GError)     error = NULL;

	json_parser_load_from_data (parser, reply, -1, &error);
	g_assert_no_error (error);
	return json_node_copy (json_parser_get_root (parser));
}

/* The result object of a method that succeeds. */
static JsonObject *
call (Fixture     *f,
      const gchar *method,
      const gchar *params)
{
	g_autoptr(JsonNode) reply = request (f, method, params);
	JsonObject         *o = json_node_get_object (reply);

	if (json_object_has_member (o, "error"))
		g_error ("%s %s: %s", method, params != NULL ? params : "",
		         json_object_get_string_member (json_object_get_object_member (o, "error"), "message"));
	return json_object_ref (json_object_get_object_member (o, "result"));
}

/* A method that succeeds, and nobody asks what it says. */
static void
does (Fixture     *f,
      const gchar *method,
      const gchar *params)
{
	json_object_unref (call (f, method, params));
}

/* A method that must fail with CODE and a message that contains TEXT. */
static void
refused (Fixture     *f,
         const gchar *method,
         const gchar *params,
         const gchar *code,
         const gchar *text)
{
	g_autoptr(JsonNode) reply = request (f, method, params);
	JsonObject         *o = json_node_get_object (reply);
	JsonObject         *e;

	if (!json_object_has_member (o, "error"))
		g_error ("%s %s was not refused", method, params);
	e = json_object_get_object_member (o, "error");
	g_assert_cmpstr (json_object_get_string_member (e, "code"), ==, code);
	if (strstr (json_object_get_string_member (e, "message"), text) == NULL)
		g_error ("%s: '%s' does not contain '%s'", method, json_object_get_string_member (e, "message"), text);
}

/* Waits for the newest job; its final job.status. */
static JsonObject *
wait_job (Fixture *f)
{
	LrgEditorJob *job = lrg_editor_job_find (f->editor, 0);

	g_assert_nonnull (job);
	while (lrg_editor_job_get_state (job) == LRG_EDITOR_JOB_RUNNING)
		g_main_context_iteration (NULL, TRUE);
	return call (f, "job.status", "{}");
}

/* Starts a job, waits for it and gives its result. */
static JsonObject *
run (Fixture     *f,
     const gchar *method,
     const gchar *params)
{
	g_autoptr(JsonObject) started = call (f, method, params);
	g_autoptr(JsonObject) status = NULL;

	g_assert_cmpint (json_object_get_int_member (started, "job"), >, 0);
	g_assert_cmpstr (json_object_get_string_member (started, "kind"), ==, method);
	status = wait_job (f);
	if (g_strcmp0 (json_object_get_string_member (status, "state"), "done") != 0)
		g_error ("%s: %s: %s", method, json_object_get_string_member (status, "state"),
		         json_object_has_member (status, "error") ? json_object_get_string_member (status, "error") : "");
	return json_object_ref (json_object_get_object_member (status, "result"));
}

/* ==========================================================================
 * Jobs
 * ========================================================================== */

typedef struct
{
	gint hold;
	gint freed;
} Work;

static gboolean
work (LrgEditorJob  *job,
      GCancellable  *cancellable,
      gpointer       user_data,
      GError       **error)
{
	Work *w = user_data;

	lrg_editor_job_report (job, 0.5, "half");
	while (g_atomic_int_get (&w->hold))
	{
		if (g_cancellable_set_error_if_cancelled (cancellable, error))
			return FALSE;
		g_usleep (1000);
	}
	/* a window of the main thread is not for this one */
	return TRUE;
}

static gboolean
fail_work (LrgEditorJob  *job,
           GCancellable  *cancellable,
           gpointer       user_data,
           GError       **error)
{
	g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED, "no luck");
	return FALSE;
}

static void
work_freed (gpointer data)
{
	((Work *) data)->freed++;
}

static void
on_finished (LrgEditorJob *job,
             gint         *count)
{
	(*count)++;
}

static void
test_jobs (Fixture       *f,
           gconstpointer  data)
{
	g_autoptr(GError)     error = NULL;
	g_autoptr(JsonObject) list = NULL;
	g_autofree gchar     *stage = NULL;
	Work                  w = { 1, 0 };
	LrgEditorJob         *job[LRG_EDITOR_JOB_MAX_RUNNING];
	gint                  finished = 0;
	guint                 i;

	refused (f, "job.status", "{}", "not-found", "no job");
	for (i = 0; i < LRG_EDITOR_JOB_MAX_RUNNING; i++)
	{
		job[i] = lrg_editor_job_start (f->editor, "test.work", "Work", work, &w, work_freed, &error);
		g_assert_no_error (error);
		g_signal_connect (job[i], "finished", G_CALLBACK (on_finished), &finished);
	}
	/* one too many: its data is freed all the same */
	g_assert_null (lrg_editor_job_start (f->editor, "test.work", "Work", work, &w, work_freed, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_BUSY);
	g_clear_error (&error);
	g_assert_cmpint (w.freed, ==, 1);
	g_assert_true (lrg_editor_job_find_running (f->editor, "test.") == job[0]);
	g_assert_null (lrg_editor_job_find_running (f->editor, "render."));

	while (lrg_editor_job_get_progress (job[0]) < 0.5)
		g_usleep (1000);
	stage = lrg_editor_job_dup_stage (job[0]);
	g_assert_cmpstr (stage, ==, "half");

	g_assert_true (lrg_editor_job_cancel (job[1]));
	while (lrg_editor_job_get_state (job[1]) == LRG_EDITOR_JOB_RUNNING)
		g_main_context_iteration (NULL, TRUE);
	g_assert_cmpint (lrg_editor_job_get_state (job[1]), ==, LRG_EDITOR_JOB_CANCELLED);
	g_assert_false (lrg_editor_job_cancel (job[1]));
	g_assert_cmpint (lrg_editor_job_get_state (job[0]), ==, LRG_EDITOR_JOB_RUNNING);

	g_atomic_int_set (&w.hold, 0);
	while (finished < LRG_EDITOR_JOB_MAX_RUNNING)
		g_main_context_iteration (NULL, TRUE);
	g_assert_cmpint (lrg_editor_job_get_state (job[0]), ==, LRG_EDITOR_JOB_DONE);
	g_assert_cmpfloat (lrg_editor_job_get_progress (job[0]), ==, 1.0);
	g_assert_cmpint (w.freed, ==, 1 + LRG_EDITOR_JOB_MAX_RUNNING);

	job[0] = lrg_editor_job_start (f->editor, "test.fail", "Fail", fail_work, NULL, NULL, &error);
	while (lrg_editor_job_get_state (job[0]) == LRG_EDITOR_JOB_RUNNING)
		g_main_context_iteration (NULL, TRUE);
	g_assert_cmpint (lrg_editor_job_get_state (job[0]), ==, LRG_EDITOR_JOB_FAILED);
	g_assert_cmpstr (lrg_editor_job_get_error (job[0]), ==, "no luck");

	list = call (f, "job.list", NULL);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (list, "jobs")), ==, 5);
	refused (f, "job.cancel", "{'job':99}", "not-found", "99");
}

/* Closing the editor stops its jobs and waits for them. */
static void
test_jobs_dispose (void)
{
	LrgEditor *editor = lrg_editor_new ();
	Work       w = { 1, 0 };

	g_assert_nonnull (lrg_editor_job_start (editor, "test.work", NULL, work, &w, work_freed, NULL));
	g_object_unref (editor);
	while (g_main_context_iteration (NULL, FALSE))
		;
	g_assert_cmpint (w.freed, ==, 1);
}

/* ==========================================================================
 * The pixel document
 * ========================================================================== */

static const GrlColor red = { 220, 40, 40, 255 };
static const GrlColor blue = { 40, 60, 220, 255 };

static guint32
pixel (LrgEditorPixelDocument *doc,
       gint                    x,
       gint                    y)
{
	g_autoptr(GrlImage) image = lrg_editor_pixel_document_render (doc, FALSE);
	g_autoptr(GrlColor) c = grl_image_get_pixel (image, x, y);

	return c->a == 0 ? 0 : ((guint32) c->r << 16) | ((guint32) c->g << 8) | c->b;
}

#define RED  0xdc2828u
#define BLUE 0x283cdcu

static void
test_pixel_tools (void)
{
	g_autoptr(LrgEditorPixelDocument) doc = lrg_editor_pixel_document_new (16, 16);
	GrlColor                          c;

	lrg_editor_pixel_document_set_color (doc, FALSE, &red);
	lrg_editor_pixel_document_set_color (doc, TRUE, &blue);
	g_assert_null (lrg_editor_pixel_document_get_undo_label (doc, FALSE));

	/* a stroke, one undo step */
	g_assert_true (lrg_editor_pixel_document_press (doc, 1, 1, FALSE));
	g_assert_true (lrg_editor_pixel_document_is_drawing (doc));
	lrg_editor_pixel_document_drag (doc, 6, 1);
	lrg_editor_pixel_document_release (doc, TRUE);
	g_assert_cmphex (pixel (doc, 1, 1), ==, RED);
	g_assert_cmphex (pixel (doc, 4, 1), ==, RED);
	g_assert_cmpstr (lrg_editor_pixel_document_get_undo_label (doc, FALSE), ==, "Draw");
	g_assert_true (lrg_editor_pixel_document_undo (doc));
	g_assert_cmphex (pixel (doc, 4, 1), ==, 0);
	g_assert_null (lrg_editor_pixel_document_get_undo_label (doc, FALSE));
	g_assert_true (lrg_editor_pixel_document_redo (doc));
	g_assert_cmphex (pixel (doc, 4, 1), ==, RED);

	/* a rectangle follows the pointer, and only the last one stays */
	g_object_set (doc, "tool", LRG_EDITOR_PIXEL_TOOL_RECTANGLE, NULL);
	g_assert_true (lrg_editor_pixel_document_press (doc, 2, 4, TRUE));
	lrg_editor_pixel_document_drag (doc, 14, 14);
	g_assert_cmphex (pixel (doc, 14, 14), ==, BLUE);
	lrg_editor_pixel_document_drag (doc, 8, 9);
	g_assert_cmphex (pixel (doc, 14, 14), ==, 0);
	lrg_editor_pixel_document_release (doc, TRUE);
	g_assert_cmphex (pixel (doc, 8, 9), ==, BLUE);
	g_assert_cmphex (pixel (doc, 5, 6), ==, 0);

	/* fill, taken back by a press that is given up */
	g_object_set (doc, "tool", LRG_EDITOR_PIXEL_TOOL_FILL, NULL);
	g_assert_true (lrg_editor_pixel_document_press (doc, 5, 6, FALSE));
	g_assert_cmphex (pixel (doc, 5, 6), ==, RED);
	g_assert_cmphex (pixel (doc, 0, 15), ==, 0);
	g_object_set (doc, "tool", LRG_EDITOR_PIXEL_TOOL_ERASER, NULL);
	g_assert_true (lrg_editor_pixel_document_press (doc, 5, 6, FALSE));
	g_assert_cmphex (pixel (doc, 5, 6), ==, 0);
	lrg_editor_pixel_document_release (doc, FALSE);
	g_assert_cmphex (pixel (doc, 5, 6), ==, RED);
	g_assert_cmpstr (lrg_editor_pixel_document_get_undo_label (doc, FALSE), ==, "Fill");

	/* the picker, also for the second colour */
	g_object_set (doc, "tool", LRG_EDITOR_PIXEL_TOOL_PICKER, NULL);
	g_assert_true (lrg_editor_pixel_document_press (doc, 8, 9, FALSE));
	lrg_editor_pixel_document_get_color (doc, FALSE, &c);
	g_assert_cmpint (c.b, ==, 220);
	g_assert_false (lrg_editor_pixel_document_press (doc, 0, 15, FALSE));

	/* select and move */
	g_object_set (doc, "tool", LRG_EDITOR_PIXEL_TOOL_SELECT, NULL);
	g_assert_true (lrg_editor_pixel_document_press (doc, 2, 4, FALSE));
	lrg_editor_pixel_document_drag (doc, 8, 9);
	lrg_editor_pixel_document_release (doc, TRUE);
	g_object_set (doc, "tool", LRG_EDITOR_PIXEL_TOOL_MOVE, NULL);
	g_assert_true (lrg_editor_pixel_document_press (doc, 5, 5, FALSE));
	lrg_editor_pixel_document_drag (doc, 9, 9);
	lrg_editor_pixel_document_drag (doc, 10, 10);
	lrg_editor_pixel_document_release (doc, TRUE);
	g_assert_cmphex (pixel (doc, 2, 4), ==, 0);
	g_assert_cmphex (pixel (doc, 7, 9), ==, BLUE);
	g_assert_cmphex (pixel (doc, 1, 1), ==, RED);
	lrg_editor_pixel_document_undo (doc);
	g_assert_cmphex (pixel (doc, 2, 4), ==, BLUE);

	/* a locked layer */
	lrg_image_layer_set_locked (lrg_image_document_get_layer (lrg_editor_pixel_document_get_image_document (doc), 0),
	                            TRUE);
	g_object_set (doc, "tool", LRG_EDITOR_PIXEL_TOOL_PENCIL, NULL);
	g_assert_false (lrg_editor_pixel_document_press (doc, 5, 5, FALSE));
}

/* Undo over layers and frames keeps everything a file keeps. */
static void
test_pixel_undo (void)
{
	g_autoptr(LrgEditorPixelDocument) doc = lrg_editor_pixel_document_new (8, 8);
	g_autoptr(GrlImage)               cel = NULL;
	LrgImageDocument                 *layers;
	guint                             i, steps = 0;

	lrg_editor_pixel_document_set_color (doc, FALSE, &red);
	lrg_editor_pixel_document_press (doc, 1, 1, FALSE);
	lrg_editor_pixel_document_release (doc, TRUE);
	g_assert_cmpint (lrg_editor_pixel_document_add_frame (doc, TRUE), ==, 1);
	g_assert_cmphex (pixel (doc, 1, 1), ==, RED);
	g_assert_cmpint (lrg_editor_pixel_document_add_layer (doc, "Top"), ==, 1);
	lrg_editor_pixel_document_set_color (doc, FALSE, &blue);
	lrg_editor_pixel_document_press (doc, 2, 2, FALSE);
	lrg_editor_pixel_document_release (doc, TRUE);
	g_assert_cmpint (lrg_editor_pixel_document_duplicate_layer (doc, 0), ==, 1);
	g_assert_cmpuint (lrg_image_document_get_n_layers (lrg_editor_pixel_document_get_image_document (doc)), ==, 3);
	/* the copy is there in the other frame too */
	lrg_editor_pixel_document_set_frame (doc, 0);
	cel = lrg_pixel_animation_get_cel_image (lrg_editor_pixel_document_get_animation (doc), 1, 0, NULL, NULL);
	g_assert_nonnull (cel);
	g_assert_true (lrg_editor_pixel_document_move_layer (doc, 2, 0));
	g_assert_true (lrg_editor_pixel_document_remove_layer (doc, 1));
	g_assert_true (lrg_editor_pixel_document_remove_frame (doc, 0));
	g_assert_false (lrg_editor_pixel_document_remove_frame (doc, 0));
	g_assert_cmphex (pixel (doc, 1, 1), ==, RED);
	g_assert_cmphex (pixel (doc, 2, 2), ==, BLUE);

	while (lrg_editor_pixel_document_undo (doc))
		steps++;
	g_assert_cmpuint (steps, ==, 8);
	g_assert_cmphex (pixel (doc, 1, 1), ==, 0);
	g_assert_cmpuint (lrg_pixel_animation_get_n_frames (lrg_editor_pixel_document_get_animation (doc)), ==, 1);
	for (i = 0; i < steps; i++)
		g_assert_true (lrg_editor_pixel_document_redo (doc));
	g_assert_false (lrg_editor_pixel_document_redo (doc));
	g_assert_cmphex (pixel (doc, 1, 1), ==, RED);
	g_assert_cmphex (pixel (doc, 2, 2), ==, BLUE);
	layers = lrg_editor_pixel_document_get_image_document (doc);
	g_assert_cmpuint (lrg_image_document_get_n_layers (layers), ==, 2);
	g_assert_cmpstr (lrg_image_layer_get_name (lrg_image_document_get_layer (layers, 0)), ==, "Top");
}

static void
test_pixel_files (Fixture       *f,
                  gconstpointer  data)
{
	g_autoptr(LrgEditorPixelDocument) doc = lrg_editor_pixel_document_new (8, 6);
	g_autoptr(LrgEditorPixelDocument) again = NULL;
	g_autofree gchar                 *png = in_dir (f, "a.png");
	g_autofree gchar                 *ase = in_dir (f, "a.aseprite");
	g_autofree gchar                 *gif = in_dir (f, "a.gif");
	g_autofree gchar                 *sheet = in_dir (f, "a.rsprite");
	g_autofree gchar                 *other = in_dir (f, "sheet.rsprite");
	g_autoptr(LrgSpriteSheet)         sprites = NULL;
	g_autoptr(GError)                 error = NULL;

	g_assert_true (lrg_editor_pixel_document_get_dirty (doc));
	g_assert_false (lrg_editor_pixel_document_save (doc, NULL, &error));
	g_clear_error (&error);
	lrg_editor_pixel_document_set_color (doc, FALSE, &red);
	lrg_editor_pixel_document_press (doc, 3, 3, FALSE);
	lrg_editor_pixel_document_release (doc, TRUE);
	g_assert_true (lrg_editor_pixel_document_save (doc, png, &error));
	g_assert_no_error (error);
	g_assert_false (lrg_editor_pixel_document_get_dirty (doc));

	/* undoing to another state is a change, back to the saved one is not */
	lrg_editor_pixel_document_undo (doc);
	g_assert_true (lrg_editor_pixel_document_get_dirty (doc));
	lrg_editor_pixel_document_redo (doc);
	g_assert_false (lrg_editor_pixel_document_get_dirty (doc));

	again = lrg_editor_pixel_document_new_from_file (png, &error);
	g_assert_no_error (error);
	g_assert_cmphex (pixel (again, 3, 3), ==, RED);
	g_clear_object (&again);

	/* a PNG would lose the second frame */
	lrg_editor_pixel_document_add_frame (doc, TRUE);
	g_assert_false (lrg_editor_pixel_document_save (doc, NULL, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);
	g_clear_error (&error);
	g_assert_true (lrg_editor_pixel_document_save (doc, ase, &error));
	g_assert_cmpstr (lrg_editor_pixel_document_get_path (doc), ==, ase);
	again = lrg_editor_pixel_document_new_from_file (ase, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_pixel_animation_get_n_frames (lrg_editor_pixel_document_get_animation (again)), ==, 2);

	g_assert_true (lrg_editor_pixel_document_export (doc, gif, 4, &error));
	g_assert_true (lrg_editor_pixel_document_export (doc, other, 1, &error));
	g_assert_no_error (error);
	sprites = lrg_sprite_sheet_new_from_rsprite_file (other, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_sprite_sheet_get_frame_count (sprites), ==, 2);
	g_assert_true (exists (f, "sheet.png"));
	/* its own picture is never overwritten by a sheet, which finds another
	 * name and keeps it */
	g_assert_true (lrg_editor_pixel_document_export (doc, png, 1, &error));
	g_clear_object (&again);
	again = lrg_editor_pixel_document_new_from_file (png, &error);
	{
		g_autofree gchar *before = checksum (f, "a.png");
		g_autofree gchar *after = NULL;

		g_assert_true (lrg_editor_pixel_document_export (again, sheet, 1, &error));
		g_assert_no_error (error);
		g_assert_true (lrg_editor_pixel_document_export (again, sheet, 1, &error));
		g_assert_no_error (error);
		after = checksum (f, "a.png");
		g_assert_cmpstr (after, ==, before);
		g_assert_true (exists (f, "a-sheet.png"));

		/* it tells the name, and keeps clear of a source the caller names */
		{
			g_autofree gchar *source = in_dir (f, "b.png");
			g_autofree gchar *second = in_dir (f, "b.rsprite");
			g_autofree gchar *want = in_dir (f, "b-sheet.png");
			g_autofree gchar *image = NULL;

			g_assert_true (lrg_editor_pixel_document_export (again, source, 1, &error));
			g_assert_true (lrg_editor_pixel_document_export_sheet (again, second, source, &image, &error));
			g_assert_no_error (error);
			g_assert_cmpstr (image, ==, want);
			g_assert_false (lrg_editor_pixel_document_export_sheet (again, source, NULL, NULL, &error));
			g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);
			g_clear_error (&error);
		}
		g_assert_false (exists (f, "a-sheet-2.png"));
	}

	write_file (f, "bad.aseprite", "not a picture");
	g_free (ase);
	ase = in_dir (f, "bad.aseprite");
	g_assert_null (lrg_editor_pixel_document_new_from_file (ase, &error));
	g_assert_nonnull (error);
}

/* ==========================================================================
 * pixel.*
 * ========================================================================== */

static const gchar *
row_of (JsonObject *got,
        guint       row)
{
	return json_array_get_string_element (json_object_get_array_member (got, "rows"), row);
}

static void
test_ipc_pixel (Fixture       *f,
                gconstpointer  data)
{
	g_autoptr(JsonObject) o = NULL;
	JsonObject           *legend;
	guint                 i;

	refused (f, "pixel.info", "{}", "not-found", "No picture is open");
	refused (f, "pixel.info", "{'path':'none.aseprite'}", "not-found", "none.aseprite");
	refused (f, "pixel.new", "{'path':'hero.txt'}", "invalid-params", ".aseprite");
	refused (f, "pixel.new", "{'path':'hero.aseprite','width':0}", "invalid-params", "width");
	refused (f, "pixel.new", "{'path':'hero.aseprite','width':'8'}", "invalid-params", "a number");

	o = call (f, "pixel.new", "{'path':'art/hero.aseprite','width':8,'palette':'gameboy'}");
	g_assert_cmpint (json_object_get_int_member (o, "height"), ==, 8);
	g_assert_cmpint (json_object_get_int_member (o, "colors"), ==, 4);
	g_assert_false (json_object_get_boolean_member (o, "dirty"));
	g_assert_true (exists (f, "art/hero.aseprite"));
	refused (f, "pixel.new", "{'path':'art/hero.aseprite'}", "failed", "exists");

	/* text pixels, then shapes, in one step */
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.draw", "{'ops':[{'op':'rows','at':[1,1],'rows':['aab','.b_'],"
	                           "'legend':{'a':'#ff0000','b':[0,0,255]}},"
	                           "{'op':'line','from':[0,7],'to':[7,7],'color':'#00ff00'}]}");
	g_assert_true (json_object_get_boolean_member (o, "changed"));
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.get", "{}");
	legend = json_object_get_object_member (o, "legend");
	g_assert_cmpstr (row_of (o, 0), ==, "........");
	g_assert_cmpstr (row_of (o, 1), ==, ".aab....");
	g_assert_cmpstr (row_of (o, 2), ==, "..b.....");
	g_assert_cmpstr (row_of (o, 7), ==, "cccccccc");
	g_assert_cmpstr (json_object_get_string_member (legend, "a"), ==, "#ff0000");
	g_assert_cmpstr (json_object_get_string_member (legend, "b"), ==, "#0000ff");
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.undo", NULL);
	g_assert_true (json_object_get_boolean_member (o, "changed"));
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.get", "{'at':[1,1],'size':[3,2]}");
	g_assert_cmpstr (row_of (o, 0), ==, "...");
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.redo", NULL);

	/* a bad operation takes the ones before it back */
	refused (f, "pixel.draw", "{'ops':[{'op':'fill','at':[5,4],'color':'#ffffff'},{'op':'splash'}]}", "invalid-params",
	         "ellipse");
	refused (f, "pixel.draw", "{'op':'rows','rows':['x'],'legend':{}}", "invalid-params", "'x'");
	refused (f, "pixel.draw", "{'op':'line','from':[0,0]}", "invalid-params", "'to'");
	refused (f, "pixel.draw", "{'op':'pixels','points':[[1]]}", "invalid-params", "points");
	refused (f, "pixel.draw", "{'op':'fill','at':[1,1],'color':'#12345'}", "invalid-params", "colour");
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.get", "{'at':[0,4],'size':[8,1]}");
	g_assert_cmpstr (row_of (o, 0), ==, "........");

	/* mirrored pixels, and erasing */
	does (f, "pixel.draw", "{'op':'pixels','points':[[0,4]],'mirror':'x','color':'#ff0000'}");
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.get", "{'at':[0,4],'size':[8,1]}");
	g_assert_cmpstr (row_of (o, 0), ==, "a......a");
	does (f, "pixel.draw", "{'op':'pixels','points':[[0,4]],'color':'none'}");
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.get", "{'at':[0,4],'size':[8,1],'layer':0}");
	g_assert_cmpstr (row_of (o, 0), ==, ".......a");

	/* selection and transforms */
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.select", "{'op':'rectangle','at':[7,4],'size':[1,1]}");
	g_assert_cmpint (json_object_get_int_member (o, "selected_pixels"), ==, 1);
	does (f, "pixel.transform", "{'op':'move','by':[-7,0]}");
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.get", "{'at':[0,4],'size':[8,1]}");
	g_assert_cmpstr (row_of (o, 0), ==, "a.......");
	does (f, "pixel.select", "{'op':'none'}");
	refused (f, "pixel.transform", "{'op':'melt'}", "invalid-params", "rotate");

	/* layers and frames */
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.layer", "{'op':'add','name':'Hat'}");
	g_assert_cmpint (json_object_get_int_member (o, "layer"), ==, 1);
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.layer", "{'op':'set','opacity':0.5,'blend':'multiply','locked':true}");
	{
		JsonObject *l = json_array_get_object_element (json_object_get_array_member (o, "layers"), 1);

		g_assert_cmpstr (json_object_get_string_member (l, "name"), ==, "Hat");
		g_assert_cmpstr (json_object_get_string_member (l, "blend"), ==, "multiply");
		g_assert_true (json_object_get_boolean_member (l, "locked"));
	}
	refused (f, "pixel.draw", "{'op':'fill','at':[1,1]}", "failed", "locked");
	refused (f, "pixel.layer", "{'op':'set','blend':'mush'}", "invalid-params", "blend");
	refused (f, "pixel.layer", "{'op':'remove','layer':5}", "invalid-params", "layer");
	does (f, "pixel.undo", NULL);
	does (f, "pixel.frame", "{'op':'duplicate'}");
	does (f, "pixel.frame", "{'op':'set','frame':1,'duration':250}");
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.tag", "{'op':'add','name':'idle','direction':'ping-pong'}");
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "tags")), ==, 1);
	g_assert_cmpint (json_array_get_int_element (json_object_get_array_member (o, "frame_durations"), 1), ==, 250);
	refused (f, "pixel.tag", "{'op':'remove','name':'run'}", "not-found", "run");

	/* the palette */
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.palette", "{'op':'builtin'}");
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "palettes")), >, 5);
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.palette", "{'op':'extract','colors':8}");
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "colors")), ==, 3);
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.palette", "{'op':'ramp','color':'#806040','colors':4}");
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "colors")), >, 5);
	does (f, "pixel.palette", "{'op':'save','file':'art/hero.gpl'}");
	g_assert_true (exists (f, "art/hero.gpl"));
	does (f, "pixel.palette", "{'op':'builtin','name':'1bit','remap':true}");
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.get", "{}");
	g_assert_cmpuint (json_object_get_size (json_object_get_object_member (o, "legend")), <=, 2);
	refused (f, "pixel.palette", "{'op':'builtin','name':'mud'}", "failed", "mud");
	refused (f, "pixel.palette", "{'op':'remove','index':200}", "invalid-params", "index");

	/* outline, resize, save, close */
	does (f, "pixel.layer", "{'op':'select','layer':0}");
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.fix", "{'op':'outline','color':'#ff00ff'}");
	g_assert_cmpint (json_object_get_int_member (o, "pixels"), >, 0);
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.resize", "{'width':12,'height':10,'offset':[2,1]}");
	g_assert_cmpint (json_object_get_int_member (o, "width"), ==, 12);
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.tool", "{'tool':'ellipse','filled':true,'mirror':'xy','color':'#102030','brush_size':3}");
	g_assert_cmpstr (json_object_get_string_member (o, "tool"), ==, "ellipse");
	g_assert_cmpstr (json_object_get_string_member (o, "mirror"), ==, "xy");
	g_assert_true (json_object_get_boolean_member (o, "filled"));
	g_assert_true (json_object_get_boolean_member (o, "contiguous"));
	refused (f, "pixel.close", "{}", "failed", "not saved");
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.save", NULL);
	g_assert_false (json_object_get_boolean_member (o, "dirty"));
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.export", "{'output':'art/hero-sheet.rsprite'}");
	g_assert_true (exists (f, "art/hero-sheet.png"));
	does (f, "pixel.close", NULL);
	g_assert_null (lrg_editor_pixel_document_find (f->editor, NULL));

	/* file to file: a sheet of 12 x 10 pictures is an animation again */
	{
		g_autofree gchar    *path = in_dir (f, "art/hero-sheet.png");
		g_autoptr(GrlImage)  image = grl_image_new_from_file (path);

		g_assert_cmpint (grl_image_get_width (image), >=, 24);
	}
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.convert", "{'path':'art/hero.aseprite','output':'art/hero.gif','scale':4}");
	g_assert_cmpint (json_object_get_int_member (o, "frames"), ==, 2);
	g_assert_null (lrg_editor_pixel_document_find (f->editor, NULL));
	for (i = 0; i < 2; i++)
	{
		g_autoptr(JsonNode) reply = request (f, "pixel.convert", "{'path':'art/hero.aseprite','output':'art/hero.aseprite'}");

		g_assert_true (json_object_has_member (json_node_get_object (reply), "error"));
	}
}

/* A sheet cut into frames, and a blurry enlarged picture cleaned up. */
static void
test_ipc_pixel_import (Fixture       *f,
                       gconstpointer  data)
{
	const GrlColor        clear = { 0, 0, 0, 0 };
	const GrlColor        paper = { 250, 250, 250, 255 };
	g_autoptr(GrlImage)   sheet = grl_image_new_color (32, 8, &clear);
	g_autoptr(GrlImage)   small = grl_image_new_color (16, 16, &paper);
	g_autoptr(GrlImage)   large = NULL;
	g_autofree gchar     *sheet_path = in_dir (f, "sheet.png");
	g_autofree gchar     *large_path = in_dir (f, "large.png");
	g_autoptr(JsonObject) o = NULL;
	gint                  i;

	for (i = 0; i < 3; i++)
	{
		GrlRectangle r = { (gfloat) (i * 8 + 1 + i), 2.0f, 3.0f, 3.0f };

		grl_image_draw_rectangle (sheet, &r, &red);
	}
	g_assert_true (grl_image_export (sheet, sheet_path));
	o = call (f, "pixel.convert", "{'path':'sheet.png','output':'walk.aseprite','frame_size':[8,8]}");
	/* the empty fourth cell is no frame */
	g_assert_cmpint (json_object_get_int_member (o, "frames"), ==, 3);
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.open", "{'path':'walk.aseprite'}");
	g_assert_cmpint (json_object_get_int_member (o, "width"), ==, 8);
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.get", "{'frame':2}");
	g_assert_cmpstr (row_of (o, 2), ==, "...aaa..");
	refused (f, "pixel.convert", "{'path':'sheet.png','output':'x.aseprite','frame_size':[64,64]}", "failed", "frames");

	/* the sheet of a picture does not replace the picture, however often it is
	 * made and whatever lies beside it */
	{
		g_autofree gchar *before = checksum (f, "sheet.png");

		for (i = 0; i < 3; i++)
		{
			g_autofree gchar *after = NULL;
			g_autofree gchar *image = NULL;

			g_clear_pointer (&o, json_object_unref);
			o = call (f, "pixel.convert", "{'path':'sheet.png','output':'sheet.rsprite','frame_size':[8,8]}");
			image = g_path_get_basename (json_object_get_string_member (o, "image"));
			g_assert_cmpstr (image, ==, "sheet-sheet.png");
			after = checksum (f, "sheet.png");
			g_assert_cmpstr (after, ==, before);
		}
		g_assert_false (exists (f, "sheet-sheet-2.png"));
		g_clear_pointer (&o, json_object_unref);
		write_file (f, "walk.png", "somebody's");
		o = call (f, "pixel.convert", "{'path':'walk.aseprite','output':'walk.rsprite'}");
		g_assert_true (g_str_has_suffix (json_object_get_string_member (o, "image"), "walk-sheet.png"));
		g_assert_true (exists (f, "walk-sheet.png"));
	}

	{
		GrlRectangle r = { 4.0f, 3.0f, 8.0f, 9.0f };
		GrlRectangle eye = { 6.0f, 5.0f, 2.0f, 2.0f };

		grl_image_draw_rectangle (small, &r, &red);
		grl_image_draw_rectangle (small, &eye, &blue);
	}
	large = grl_image_scaled_nearest (small, 16 * 9, 16 * 9);
	g_assert_true (grl_image_export (large, large_path));
	g_clear_pointer (&o, json_object_unref);
	o = run (f, "pixel.cleanup", "{'path':'large.png','output':'clean.aseprite','colors':4}");
	g_assert_cmpint (json_object_get_int_member (o, "width"), ==, 16);
	g_assert_cmpfloat_with_epsilon (json_object_get_double_member (o, "grid"), 9.0, 0.05);
	does (f, "pixel.open", "{'path':'clean.aseprite'}");
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "pixel.get", "{}");
	g_assert_cmpstr (row_of (o, 0), ==, "................");
	g_assert_cmpstr (row_of (o, 5), ==, "....aabbaaaa....");
	refused (f, "pixel.cleanup", "{'path':'large.png','output':'large.png'}", "invalid-params", "another file");
}

/* ==========================================================================
 * mesh.*, groom.*, texture.*, backdrop.*, sprite.bake
 * ========================================================================== */

static const gchar egg[] =
	"version: 1\n"
	"shape:\n"
	"  type: union\n"
	"  smooth: 0.1\n"
	"  color: [0.9, 0.7, 0.2]\n"
	"  children:\n"
	"    - { type: ellipsoid, name: body, radii: [0.5, 0.6, 0.7] }\n"
	"    - { type: sphere, name: head, radius: 0.3, location: [0, 0.7, 0.4], color: [0.2, 0.5, 0.2] }\n";

static void
test_ipc_mesh (Fixture       *f,
               gconstpointer  data)
{
	g_autoptr(JsonObject) o = NULL;
	gint64                triangles;

	write_file (f, "egg.yaml", egg);
	write_file (f, "bad.yaml", "version: 1\nshape: {type: blob}\n");
	refused (f, "mesh.build", "{'path':'none.yaml','output':'x.glb'}", "not-found", "none.yaml");
	refused (f, "mesh.build", "{'path':'egg.yaml','output':'x.fbx'}", "invalid-params", ".glb");
	refused (f, "mesh.build", "{'path':'egg.yaml','output':'x.glb','resolution':9999}", "invalid-params", "4 to 1024");
	refused (f, "mesh.build", "{'path':'bad.yaml','output':'x.glb'}", "failed", "expected one of");

	o = run (f, "mesh.build", "{'path':'egg.yaml','output':'models/egg.glb','resolution':32,'unwrap':true}");
	triangles = json_object_get_int_member (o, "triangles");
	g_assert_cmpint (triangles, >, 500);
	g_assert_true (json_object_get_boolean_member (o, "uvs"));
	g_assert_true (json_object_get_boolean_member (o, "colors"));
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "mesh.info", "{'path':'models/egg.glb'}");
	g_assert_cmpint (json_object_get_int_member (o, "triangles"), ==, triangles);
	g_assert_cmpfloat_with_epsilon (json_array_get_double_element (json_object_get_array_member (o, "max"), 1), 1.0, 0.05);

	/* outlines */
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "mesh.profile", "{'kind':'lathe','points':[[0.8,0.05,true],[0.6,0,true],[0.45,0.02],[0.42,0.4,true],"
	                             "[0.48,0.8],[0,0.8]],'around':24,'color':'#202020','output':'hat.glb'}");
	g_assert_cmpfloat_with_epsilon (json_array_get_double_element (json_object_get_array_member (o, "max"), 1), 0.8, 0.02);
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "mesh.profile", "{'kind':'extrude','outline':'polygon','radius':1,'inner_radius':0.4,'sides':5,"
	                             "'depth':0.3,'bevel':0.05,'output':'star.obj'}");
	g_assert_true (exists (f, "star.obj"));
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "mesh.profile", "{'kind':'sweep','outline':'circle','radius':0.1,'sides':8,"
	                             "'path':[[0,0,0,true],[0.3,0.5,0,true,0.7],[0.2,1,0,true,0.1,45]],'output':'horn.glb'}");
	g_assert_cmpint (json_object_get_int_member (o, "triangles"), >, 50);
	refused (f, "mesh.profile", "{'kind':'melt','output':'x.glb'}", "invalid-params", "lathe");
	refused (f, "mesh.profile", "{'kind':'lathe','output':'x.glb'}", "invalid-params", "points");
	refused (f, "mesh.profile", "{'kind':'lathe','points':[[1]],'output':'x.glb'}", "invalid-params", "points");
	refused (f, "mesh.profile", "{'kind':'sweep','outline':'circle','path':[[0,0]],'output':'x.glb'}", "invalid-params",
	         "path");
	g_assert_false (exists (f, "x.glb"));

	/* export keeps the shape */
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "mesh.export", "{'path':'models/egg.glb','output':'egg.obj'}");
	g_assert_cmpint (json_object_get_int_member (o, "triangles"), ==, triangles);
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "mesh.export", "{'path':'egg.obj','output':'egg2.glb'}");
	g_assert_cmpint (json_object_get_int_member (o, "triangles"), ==, triangles);
	refused (f, "mesh.export", "{'path':'egg.obj','output':'egg.obj'}", "invalid-params", "another file");
	refused (f, "mesh.export", "{'node':'Egg','output':'x.glb'}", "not-found", "Egg");
}

static void
test_ipc_groom (Fixture       *f,
                gconstpointer  data)
{
	g_autoptr(JsonObject) o = NULL;
	g_autoptr(JsonObject) info = NULL;
	gint64                bare, dressed;
	LrgNode              *node;

	write_file (f, "egg.yaml", egg);
	write_file (f, "fur.rgroom", "type: groom\nname: fur\nseed: 3\nlayers:\n- name: coat\n  kind: fur\n  density: 60\n"
	                             "  length: 0.12\n");
	info = call (f, "groom.info", "{'path':'fur.rgroom'}");
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (info, "layers")), ==, 1);
	o = run (f, "mesh.build", "{'path':'egg.yaml','output':'egg.glb','resolution':24}");
	bare = json_object_get_int_member (o, "triangles");
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "node.create", "{'name':'Egg','visual':{'kind':'mesh-asset','asset':'egg.glb'}}");
	node = lrg_editor_find_node (f->editor, "Egg");
	g_assert_nonnull (node);
	if (lrg_node_visual_get_kind (lrg_node_get_visual (node)) != LRG_NODE_VISUAL_MESH_ASSET)
	{
		g_autoptr(LrgNodeVisual) visual = lrg_node_visual_new (LRG_NODE_VISUAL_MESH_ASSET);

		lrg_node_visual_set_asset (visual, "egg.glb");
		lrg_editor_set_visual (f->editor, node, visual);
	}

	/* on a node: the node shows the result, and that can be undone */
	g_clear_pointer (&o, json_object_unref);
	o = run (f, "groom.apply", "{'path':'fur.rgroom','node':'Egg','output':'models/furry.glb'}");
	dressed = json_object_get_int_member (o, "triangles");
	g_assert_cmpint (dressed, >, bare);
	g_assert_cmpint (json_object_get_int_member (json_array_get_object_element (json_object_get_array_member (o, "layers"), 0),
	                                             "strands"), >, 20);
	g_assert_cmpstr (lrg_node_visual_get_asset (lrg_node_get_visual (node)), ==, "models/furry.glb");
	lrg_editor_undo (f->editor);
	g_assert_cmpstr (lrg_node_visual_get_asset (lrg_node_get_visual (node)), ==, "egg.glb");

	/* the coat has its own material: strips cut out by the baked texture */
	{
		g_autofree gchar           *path = in_dir (f, "models/furry.glb");
		g_autoptr(GError)           error = NULL;
		g_autoptr(LrgGltfGeometry)  geo = lrg_gltf_geometry_new_from_file (path, &error);
		guint                       last = lrg_gltf_geometry_get_primitive_count (geo) - 1;
		gint                        body = lrg_gltf_geometry_get_primitive_material (geo, 0);
		gint                        coat = lrg_gltf_geometry_get_primitive_material (geo, last);

		g_assert_no_error (error);
		g_assert_cmpint (body, !=, coat);
		g_assert_cmpint (lrg_gltf_geometry_get_material_image (geo, (guint) coat), >=, 0);
		g_assert_cmpint (lrg_gltf_geometry_get_material_alpha_mode (geo, (guint) coat, NULL), ==, LRG_GLTF_ALPHA_MODE_MASK);
		g_assert_cmpint (lrg_gltf_geometry_get_material_image (geo, (guint) body), <, 0);
	}

	/* the coat alone, in full */
	g_clear_pointer (&o, json_object_unref);
	o = run (f, "groom.apply", "{'path':'fur.rgroom','mesh':'egg.glb','output':'coat.glb','detail':'full','body':false}");
	g_assert_cmpint (json_object_get_int_member (o, "triangles"), !=, dressed);
	refused (f, "groom.apply", "{'path':'fur.rgroom','output':'x.glb'}", "invalid-params", "mesh");
	refused (f, "groom.apply", "{'path':'fur.rgroom','mesh':'egg.glb','output':'egg.glb'}", "invalid-params", "another file");
}

static void
test_ipc_texture (Fixture       *f,
                  gconstpointer  data)
{
	g_autoptr(JsonObject)  o = NULL;
	g_autoptr(LrgMaterial) material = NULL;
	g_autoptr(GrlImage)    image = NULL;
	g_autoptr(LrgHdrImage) hdr = NULL;
	g_autofree gchar      *path = in_dir (f, "textures/oak.rmat");
	g_autofree gchar      *albedo = in_dir (f, "textures/oak-albedo.png");
	g_autofree gchar      *sky = in_dir (f, "sky/dusk.hdr");
	g_autoptr(GError)      error = NULL;

	o = call (f, "texture.presets", NULL);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "presets")), ==, 8);
	g_clear_pointer (&o, json_object_unref);
	o = run (f, "texture.bake", "{'texture':'wood','name':'oak','output':'textures','size':64,"
	                            "'parameters':{'light':'#c0a070','rings':9}}");
	material = lrg_material_new_from_file (path, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_material_get_texture_ref (material, LRG_MATERIAL_SLOT_ALBEDO), ==, "oak-albedo.png");
	image = grl_image_new_from_file (albedo);
	g_assert_cmpint (grl_image_get_width (image), ==, 64);
	refused (f, "texture.bake", "{'texture':'wood','output':'t','parameters':{'glitter':1}}", "invalid-params", "glitter");
	refused (f, "texture.bake", "{'texture':'jelly','output':'t'}", "failed", "jelly");
	refused (f, "texture.bake", "{'texture':'wood','name':'../oak','output':'t'}", "invalid-params", "slashes");

	/* onto the uvs of a mesh */
	does (f, "mesh.profile", "{'kind':'lathe','points':[[0.5,0],[0.5,1]],'capped':false,'output':'tube.glb'}");
	g_clear_pointer (&o, json_object_unref);
	o = run (f, "texture.bake", "{'texture':'metal','name':'tube','output':'textures','size':64,'mesh':'tube.glb'}");
	g_assert_true (exists (f, "textures/tube-albedo.png"));
	g_assert_true (exists (f, "textures/tube-orm.png"));

	g_clear_pointer (&o, json_object_unref);
	o = run (f, "backdrop.bake", "{'sky':'sunset','scenery':'waterside','width':64,'seed':3,'output':'sky/dusk.hdr',"
	                             "'preview':'sky/dusk.png'}");
	g_assert_cmpint (json_object_get_int_member (o, "height"), ==, 32);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "sun_direction")), ==, 3);
	hdr = lrg_hdr_image_new_from_file (sky, &error);
	g_assert_no_error (error);
	g_assert_true (exists (f, "sky/dusk.png"));
	refused (f, "backdrop.bake", "{'sky':'green','output':'x.hdr'}", "invalid-params", "clear, cloudy");
	refused (f, "backdrop.bake", "{'haze':7,'output':'x.hdr'}", "invalid-params", "haze");
}

static void
test_ipc_sprite (Fixture       *f,
                 gconstpointer  data)
{
	g_autoptr(JsonObject)     o = NULL;
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autofree gchar         *path = in_dir (f, "sprites/egg.rsprite");
	g_autoptr(GError)         error = NULL;
	guint                     i;

	write_file (f, "egg.yaml", egg);
	o = run (f, "mesh.build", "{'path':'egg.yaml','output':'egg.glb','resolution':24}");
	g_clear_pointer (&o, json_object_unref);
	o = run (f, "sprite.bake", "{'path':'egg.glb','output':'sprites/egg.rsprite','frame_width':24,'frame_height':24,"
	                           "'directions':4,'palette':'studio16','outline':'outer'}");
	g_assert_cmpint (json_object_get_int_member (o, "frames"), ==, 4);
	g_assert_cmpint (json_object_get_int_member (o, "frame_width"), ==, 24);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "animations")), ==, 4);
	sheet = lrg_sprite_sheet_new_from_rsprite_file (path, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_sprite_sheet_get_frame_count (sheet), ==, 4);
	/* the reply names the files; a picture that was there is left alone */
	g_assert_true (g_str_has_suffix (json_object_get_string_member (o, "image"), "sprites" G_DIR_SEPARATOR_S "egg.png"));
	g_assert_false (json_object_has_member (o, "warnings"));
	write_file (f, "sprites/own.png", "somebody's");
	for (i = 0; i < 2; i++)
	{
		g_autofree gchar *own = in_dir (f, "sprites/own.png");
		g_autofree gchar *text = NULL;

		g_clear_pointer (&o, json_object_unref);
		o = run (f, "sprite.bake", "{'path':'egg.glb','output':'sprites/own.rsprite','frame_width':24,"
		                           "'frame_height':24,'directions':1,'normal_map':true}");
		g_assert_true (g_str_has_suffix (json_object_get_string_member (o, "image"), "sprites" G_DIR_SEPARATOR_S "own-sheet.png"));
		g_assert_true (g_str_has_suffix (json_object_get_string_member (o, "normal_image"), "own-sheet-normal.png"));
		g_assert_true (exists (f, "sprites/own-sheet-normal.png"));
		g_assert_true (g_file_get_contents (own, &text, NULL, NULL));
		g_assert_cmpstr (text, ==, "somebody's");
	}
	refused (f, "sprite.bake", "{'path':'egg.glb','output':'x.rsprite','frame_width':99999}", "invalid-params", "frame_width");
	refused (f, "sprite.bake", "{'path':'egg.glb','output':'x.rsprite','view':'under'}", "invalid-params", "isometric");
	refused (f, "sprite.bake", "{'path':'egg.glb','output':'x.rsprite','clips':[{'frames':3}]}", "invalid-params", "name");
}

/* ==========================================================================
 * render.*
 * ========================================================================== */

/* A red ball over a floor, seen by a camera that looks at it. */
static void
make_level (Fixture *f)
{
	LrgNode *node;

	does (f, "node.create", "{'name':'Floor','primitive':'plane'}");
	does (f, "node.set", "{'node':'Floor','scale':[10,1,10]}");
	does (f, "node.create", "{'name':'Ball','primitive':'uv-sphere'}");
	does (f, "node.set", "{'node':'Ball','location':[0,0.5,0],'visual':{'color':[0.9,0.05,0.05,1]}}");
	does (f, "node.create", "{'name':'Eye','kind':'camera'}");
	does (f, "node.set", "{'node':'Eye','location':[0,0.5,3]}");
	node = lrg_editor_find_node (f->editor, "Ball");
	{
		/* a render never runs scripts */
		g_autoptr(LrgScriptBinding) binding = lrg_script_binding_new (LRG_SCRIPT_LANGUAGE_LUA, "missing.lua");

		lrg_editor_add_script (f->editor, node, binding);
	}
}

static void
assert_red_middle (const gchar *path)
{
	g_autoptr(GrlImage) image = grl_image_new_from_file (path);
	g_autoptr(GrlColor) c = NULL;
	g_autoptr(GrlColor) corner = NULL;

	g_assert_nonnull (image);
	c = grl_image_get_pixel (image, grl_image_get_width (image) / 2, grl_image_get_height (image) / 2);
	corner = grl_image_get_pixel (image, 1, 1);
	g_assert_cmpint (c->r, >, 2 * c->g);
	g_assert_cmpint (c->r, >, 60);
	g_assert_cmpint (corner->b, >=, corner->r);
}

static void
test_ipc_render_still (Fixture       *f,
                       gconstpointer  data)
{
	g_autoptr(JsonObject) o = NULL;
	g_autofree gchar     *path = in_dir (f, "shots/ball.png");
	LrgEditorJob         *job;

	refused (f, "render.still", "{'output':'x.png'}", "invalid-params", "no camera");
	make_level (f);
	refused (f, "render.still", "{'output':'x.png','camera':'Ball'}", "invalid-params", "not a camera");
	refused (f, "render.still", "{'output':'x.png','camera':'Nobody'}", "not-found", "Nobody");
	refused (f, "render.still", "{'output':'x.jpg'}", "invalid-params", ".png");
	refused (f, "render.still", "{'output':'x.png','width':8000,'height':8000}", "invalid-params", "16 million");

	o = run (f, "render.still", "{'output':'shots/ball.png','width':48,'height':32,'samples':8,'camera':'Eye'}");
	g_assert_cmpint (json_object_get_int_member (o, "samples"), ==, 8);
	assert_red_middle (path);
	g_assert_cmpuint (lrg_editor_job_get_preview_serial (lrg_editor_job_find (f->editor, 0)), >, 0);
	/* the level was only read */
	g_assert_cmpuint (lrg_node_get_scripts (lrg_editor_find_node (f->editor, "Ball"))->len, ==, 1);

	/* from anywhere, and in high dynamic range */
	g_clear_pointer (&o, json_object_unref);
	o = run (f, "render.still", "{'output':'shots/free.png','width':48,'height':32,'samples':4,"
	                            "'position':[3,0.5,0],'target':[0,0.5,0],'fov':30}");
	g_free (path);
	path = in_dir (f, "shots/free.png");
	assert_red_middle (path);
	g_clear_pointer (&o, json_object_unref);
	o = run (f, "render.still", "{'output':'shots/ball.hdr','width':16,'height':16,'samples':1}");
	g_assert_true (exists (f, "shots/ball.hdr"));

	/* cancelling; meanwhile no second render starts */
	does (f, "render.still", "{'output':'shots/long.png','width':640,'height':480,'samples':60000}");
	job = lrg_editor_job_find (f->editor, 0);
	refused (f, "render.still", "{'output':'x.png','width':8,'height':8}", "failed", "rendering");
	does (f, "job.cancel", NULL);
	while (lrg_editor_job_get_state (job) == LRG_EDITOR_JOB_RUNNING)
		g_main_context_iteration (NULL, TRUE);
	g_assert_cmpint (lrg_editor_job_get_state (job), ==, LRG_EDITOR_JOB_CANCELLED);
	g_assert_false (exists (f, "shots/long.png"));
}

static void
test_ipc_render_sequence (Fixture       *f,
                          gconstpointer  data)
{
	g_autoptr(JsonObject)       o = NULL;
	g_autoptr(LrgSequence)      sequence = lrg_sequence_new ();
	g_autoptr(LrgSequenceTrack) track = NULL;
	g_autofree gchar           *path = in_dir (f, "pan.rseq");
	g_autofree gchar           *frame = in_dir (f, "film/frame_00000.png");
	g_autoptr(GError)           error = NULL;

	make_level (f);
	track = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_CAMERA_CUT, "Cuts");
	{
		g_autoptr(LrgSequenceSection) section = lrg_sequence_section_new (0.0f,
			lrg_node_get_guid (lrg_editor_find_node (f->editor, "Eye")));

		section->duration = 1.0f;
		lrg_sequence_track_add_section (track, section);
	}
	lrg_sequence_add_track (sequence, track);
	g_assert_true (lrg_sequence_save_to_file (sequence, path, &error));
	g_assert_no_error (error);

	/* no window here: only path tracing */
	refused (f, "render.sequence", "{'sequence':'pan.rseq','output':'film'}", "failed", "no window");
	refused (f, "render.sequence", "{'sequence':'pan.rseq','output':'film.avi','path_traced':1}", "invalid-params", ".mp4");
	refused (f, "render.sequence", "{'output':'film'}", "invalid-params", "sequence");
	o = run (f, "render.sequence", "{'sequence':'pan.rseq','output':'film','path_traced':4,'width':48,'height':32,"
	                               "'fps':8,'to':0.25}");
	g_assert_cmpint (json_object_get_int_member (o, "frames"), ==, 2);
	g_assert_true (exists (f, "film/frame_00001.png"));
	assert_red_middle (frame);
	g_clear_pointer (&o, json_object_unref);
	o = run (f, "render.sequence", "{'sequence':'pan.rseq','output':'film.gif','path_traced':1,'width':32,'height':16,"
	                               "'fps':8,'to':0.25}");
	g_assert_true (exists (f, "film.gif"));
}

/* ==========================================================================
 * generate.*
 * ========================================================================== */

static void
test_ipc_generate (Fixture       *f,
                   gconstpointer  data)
{
	g_autoptr(JsonObject)        o = NULL;
	g_autoptr(LrgEditorSettings) settings = lrg_editor_settings_new ();
	g_autofree gchar            *generator = NULL;

	/* off by default */
	g_object_get (settings, "asset-generator", &generator, NULL);
	g_assert_true (generator == NULL || *generator == '\0');
	g_assert_null (lrg_editor_server_get_asset_generator (f->server));
	o = call (f, "generate.status", NULL);
	g_assert_false (json_object_get_boolean_member (o, "enabled"));
	refused (f, "generate.start", "{'prompt':'a barrel','output':'art'}", "failed", "off");
	g_assert_null (lrg_editor_job_find (f->editor, 0));

	lrg_editor_server_set_asset_generator (f->server, "mock");
	g_clear_pointer (&o, json_object_unref);
	o = call (f, "generate.status", NULL);
	g_assert_true (json_object_get_boolean_member (o, "enabled"));
	g_clear_pointer (&o, json_object_unref);
	o = run (f, "generate.start", "{'prompt':'a small barrel','output':'art','name':'barrel','width':32,'height':32,"
	                              "'source_width':128,'source_height':128,'seed':4,'palette':'studio16'}");
	g_assert_cmpint (json_object_get_int_member (o, "width"), ==, 32);
	g_assert_true (exists (f, "art/barrel.png"));
	g_assert_true (exists (f, "art/barrel.png.provenance.yaml"));
	refused (f, "generate.start", "{'output':'art'}", "failed", "prompt");
	refused (f, "generate.start", "{'prompt':'x','output':'art','kind':'song'}", "invalid-params", "sprite");

	/* a description that cannot be read is an error, not a silent off */
	lrg_editor_server_set_asset_generator (f->server, "/nonexistent/service.yaml");
	refused (f, "generate.start", "{'prompt':'x','output':'art'}", "failed", "service.yaml");
}

/* Sculpting, booleans and remeshing from file to file. */
static void
test_ipc_mesh_work (Fixture       *f,
                    gconstpointer  data)
{
	g_autoptr(JsonObject) r = NULL;
	gint64                n;

	write_file (f, "ball.yaml", "version: 1\nshape: { type: sphere, radius: 1 }\n");
	r = run (f, "mesh.build", "{'path':'ball.yaml','output':'ball.glb','cell_size':0.1,'smooth':2}");
	n = json_object_get_int_member (r, "triangles");
	g_assert_cmpint (n, >, 1000);

	g_clear_pointer (&r, json_object_unref);
	r = run (f, "mesh.sculpt", "{'path':'ball.glb','output':'horn.rmesh','strokes':["
	         "{'brush':'inflate','radius':0.4,'strength':1,'points':[[0,1,0]]},"
	         "{'brush':'grab','radius':0.5,'strength':1,'points':[[0,1,0]],'by':[0,1,0]},"
	         "{'brush':'draw','radius':0.2,'strength':0.5,'view':'front','symmetry':'x','detail':0.05,"
	         "'points':[[0,0],[0.5,0.2,0.5],[5,5]]}]}");
	g_assert_cmpint (json_object_get_int_member (r, "strokes"), ==, 3);
	g_assert_cmpint (json_object_get_int_member (r, "triangles"), >, n);
	g_assert_true (exists (f, "horn.rmesh"));
	{
		g_autofree gchar       *path = in_dir (f, "horn.rmesh");
		g_autoptr(GError)       error = NULL;
		g_autoptr(LrgMeshData)  mesh = lrg_mesh_data_new_from_file (path, &error);
		gfloat                  min[3];
		gfloat                  max[3];

		g_assert_no_error (error);
		lrg_mesh_data_get_bounds (mesh, min, max);
		g_assert_cmpfloat (max[1], >, 1.7f);
		g_assert_cmpfloat (max[2], >, 1.0f);
	}
	refused (f, "mesh.sculpt", "{'path':'ball.glb','output':'x.glb'}", "invalid-params", "strokes");
	refused (f, "mesh.sculpt", "{'path':'ball.glb','output':'x.glb','strokes':[{'points':[[1,2]]}]}", "invalid-params",
	         "points");
	refused (f, "mesh.sculpt", "{'path':'ball.glb','output':'x.glb','strokes':[{'points':[[1,2,'x']]}]}",
	         "invalid-params", "points");
	refused (f, "mesh.sculpt", "{'path':'ball.glb','output':'x.glb','strokes':[{'size':3,'points':[[1,2,3]]}]}",
	         "invalid-params", "size");
	refused (f, "mesh.sculpt", "{'path':'ball.glb','output':'x.glb','strokes':[{'radius':-3,'points':[[1,2,3]]}]}",
	         "invalid-params", "radius");
	refused (f, "mesh.sculpt", "{'path':'ball.glb','output':'x.glb','strokes':[{'brush':'spoon','points':[[1,2,3]]}]}",
	         "invalid-params", "brush");
	refused (f, "mesh.sculpt", "{'path':'ball.glb','output':'x.glb','strokes':[{'symmetry':'w','points':[[1,2,3]]}]}",
	         "invalid-params", "symmetry");
	refused (f, "mesh.sculpt", "{'path':'ball.glb','output':'x.glb','strokes':[{'view':'up','points':[[1,2]]}]}",
	         "invalid-params", "view");

	/* a ball less one beside it: both ways */
	g_clear_pointer (&r, json_object_unref);
	r = run (f, "mesh.boolean", "{'path':'ball.glb','with':'ball.glb','operation':'subtract','location':[1,0,0],"
	         "'scale':[0.7,0.7,0.7],'output':'bite.glb'}");
	g_assert_cmpint (json_object_get_int_member (r, "triangles"), >, 1000);
	{
		g_autoptr(JsonObject) voxel = run (f, "mesh.boolean", "{'path':'ball.glb','with':'ball.glb','exact':false,"
		                                   "'operation':'union','location':[1,0,0],'output':'two.obj'}");

		g_assert_cmpint (json_object_get_int_member (voxel, "triangles"), >, 100);
	}
	refused (f, "mesh.boolean", "{'path':'ball.glb','with':'ball.glb','operation':'xor','output':'x.glb'}",
	         "invalid-params", "operation");
	refused (f, "mesh.boolean", "{'path':'ball.glb','with':'gone.glb','output':'x.glb'}", "not-found", "gone");
	refused (f, "mesh.boolean", "{'path':'ball.glb','with':'ball.glb','smooth':1,'output':'x.glb'}", "invalid-params",
	         "smooth");

	g_clear_pointer (&r, json_object_unref);
	r = run (f, "mesh.remesh", "{'path':'bite.glb','size':0.2,'output':'even.glb'}");
	g_assert_cmpint (json_object_get_int_member (r, "triangles"), >, 100);
	g_assert_cmpint (json_object_get_int_member (r, "triangles"), <, 1500);
	json_object_unref (run (f, "mesh.remesh", "{'path':'bite.glb','mode':'voxel','size':0.1,'output':'voxel.glb'}"));
	refused (f, "mesh.remesh", "{'path':'bite.glb','mode':'quad','output':'x.glb'}", "invalid-params", "mode");
}

/* A figure gets bones, a texture painted on and maps baked. */
static void
test_ipc_mesh_dress (Fixture       *f,
                     gconstpointer  data)
{
	g_autoptr(JsonObject) r = NULL;
	JsonObject           *maps;

	write_file (f, "ball.yaml", "version: 1\nshape: { type: sphere, radius: 1 }\n");
	json_object_unref (run (f, "mesh.build", "{'path':'ball.yaml','output':'high.glb','cell_size':0.08}"));
	json_object_unref (run (f, "mesh.build", "{'path':'ball.yaml','output':'low.glb','cell_size':0.25}"));

	r = run (f, "mesh.paint", "{'path':'low.glb','output':'painted.glb','size':128,'strokes':["
	         "{'radius':0.5,'strength':1,'color-r':1,'color-g':0,'color-b':0,'view':'front','points':[[0,0],[0.2,0]]}]}");
	g_assert_true (exists (f, "painted.glb"));
	{
		g_autofree gchar       *path = in_dir (f, "painted.glb");
		g_autoptr(GError)       error = NULL;
		g_autoptr(LrgGltfGeometry) scene = lrg_gltf_geometry_new_from_file (path, &error);

		g_assert_no_error (error);
		g_assert_cmpuint (lrg_gltf_geometry_get_image_count (scene), ==, 1);
		{
			g_autoptr(GrlImage) image = lrg_gltf_geometry_load_image (scene, 0, &error);
			guint               reds = 0;
			gint                x;
			gint                y;

			g_assert_no_error (error);
			g_assert_cmpint (grl_image_get_width (image), ==, 128);
			for (y = 0; y < 128; y++)
				for (x = 0; x < 128; x++)
				{
					g_autoptr(GrlColor) c = grl_image_get_pixel (image, x, y);

					reds += c->r > 200 && c->g < 60;
				}
			g_assert_cmpuint (reds, >, 50);
			g_assert_cmpuint (reds, <, 128 * 64);
		}
	}
	g_clear_pointer (&r, json_object_unref);
	refused (f, "mesh.paint", "{'path':'low.glb','output':'x.obj'}", "invalid-params", "output");
	refused (f, "mesh.paint", "{'path':'low.glb','output':'x.glb','size':3}", "invalid-params", "size");

	/* painted.glb has the uvs a bake needs */
	r = run (f, "mesh.bake", "{'path':'painted.glb','from':'high.glb','output':'maps','size':64,"
	         "'maps':['normal','height'],'name':'ball'}");
	maps = json_object_get_object_member (r, "maps");
	g_assert_cmpuint (json_object_get_size (maps), ==, 2);
	g_assert_true (exists (f, "maps/ball-normal.png"));
	g_assert_true (exists (f, "maps/ball-height.png"));
	refused (f, "mesh.bake", "{'path':'low.glb','from':'high.glb','output':'maps','maps':['smell']}", "invalid-params",
	         "maps");
	refused (f, "mesh.bake", "{'path':'low.glb','output':'maps'}", "invalid-params", "from");

	refused (f, "mesh.rig", "{'path':'high.glb','output':'x.glb','markers':{'tail':[0,0,0]}}", "invalid-params",
	         "markers");
	refused (f, "mesh.rig", "{'path':'high.glb','output':'x.obj'}", "invalid-params", "output");
	/* something with arms and legs, two metres tall */
	write_file (f, "man.yaml",
	            "version: 1\nshape:\n  type: union\n  children:\n"
	            "    - { type: capsule, from: [0, 0.9, 0], to: [0, 1.4, 0], radius: 0.17 }\n"
	            "    - { type: sphere, location: [0, 1.75, 0], radius: 0.14 }\n"
	            "    - { type: capsule, from: [0, 1.4, 0], to: [0, 1.7, 0], radius: 0.07 }\n"
	            "    - { type: capsule, from: [0.1, 1.4, 0], to: [0.8, 1.4, 0], radius: 0.06 }\n"
	            "    - { type: capsule, from: [-0.1, 1.4, 0], to: [-0.8, 1.4, 0], radius: 0.06 }\n"
	            "    - { type: capsule, from: [0.12, 0.9, 0], to: [0.14, 0.08, 0], radius: 0.08 }\n"
	            "    - { type: capsule, from: [-0.12, 0.9, 0], to: [-0.14, 0.08, 0], radius: 0.08 }\n");
	json_object_unref (run (f, "mesh.build", "{'path':'man.yaml','output':'man.glb','cell_size':0.03}"));
	g_clear_pointer (&r, json_object_unref);
	r = run (f, "mesh.rig", "{'path':'man.glb','output':'rigged.glb','skeleton':'biped'}");
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (r, "bones")), >, 10);
	{
		g_autofree gchar       *path = in_dir (f, "rigged.glb");
		g_autoptr(GError)       error = NULL;
		g_autoptr(LrgGltfGeometry) scene = lrg_gltf_geometry_new_from_file (path, &error);

		g_assert_no_error (error);
		g_assert_cmpuint (lrg_gltf_geometry_get_skin_count (scene), ==, 1);
	}
}

/* A box of one colour whose material has no name. */
static void
write_box (Fixture     *f,
           const gchar *name,
           gfloat       red,
           gfloat       blue)
{
	g_autofree gchar         *path = in_dir (f, name);
	g_autoptr(LrgGltfWriter)  writer = lrg_gltf_writer_new ();
	g_autoptr(LrgMeshProfile) square = lrg_mesh_profile_new_rectangle (1.0f, 1.0f, 0.0f, 1);
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new_extrude (square, 1.0f, 0.0f, 1, NULL);
	g_autoptr(LrgMaterial)    material = lrg_material_new ();
	g_autoptr(GError)         error = NULL;

	lrg_mesh_data_clear_submeshes (mesh);
	lrg_material_set_base_color (material, red, 0.0f, blue, 1.0f);
	lrg_gltf_writer_set_material (writer, lrg_gltf_writer_add_mesh (writer, "box", mesh, NULL), 0, material);
	g_assert_true (lrg_gltf_writer_save (writer, path, &error));
	g_assert_no_error (error);
}

/* Each half keeps its material, also when neither has a name. */
static void
test_ipc_boolean_materials (Fixture       *f,
                            gconstpointer  data)
{
	static const gchar *const ways[] = { "true", "false" };
	guint                     w;

	write_box (f, "red.glb", 1.0f, 0.0f);
	write_box (f, "blue.glb", 0.0f, 1.0f);
	for (w = 0; w < G_N_ELEMENTS (ways); w++)
	{
		g_autofree gchar           *params = g_strdup_printf ("{'path':'red.glb','with':'blue.glb','exact':%s,"
		                                                      "'location':[0.5,0,0],'output':'both.glb'}", ways[w]);
		g_autoptr(JsonObject)       r = run (f, "mesh.boolean", params);
		g_autofree gchar           *path = in_dir (f, "both.glb");
		g_autoptr(LrgGltfGeometry)  geo = lrg_gltf_geometry_new_from_file (path, NULL);
		g_autoptr(LrgMeshData)      mesh = NULL;
		gboolean                    seen[2] = { FALSE, FALSE };
		guint                       i;

		g_assert_nonnull (geo);
		mesh = lrg_mesh_data_new_from_gltf_geometry (geo, NULL);
		g_assert_nonnull (mesh);
		g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (mesh), ==, 2);
		for (i = 0; i < 2; i++)
		{
			guint  slot = 0;
			gfloat c[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

			lrg_mesh_data_get_submesh (mesh, i, NULL, &slot, NULL, NULL);
			g_assert_true (lrg_gltf_geometry_get_material_color (geo, (gint) slot, c));
			seen[c[0] > 0.5f ? 0 : 1] = TRUE;
		}
		g_assert_true (seen[0] && seen[1]);
	}
}

/* Sizes nothing can be made of are refused with a reason. */
static void
test_ipc_profile_empty (Fixture       *f,
                        gconstpointer  data)
{
	refused (f, "mesh.profile", "{'kind':'extrude','outline':'circle','radius':0,'output':'x.glb'}", "invalid-params",
	         "radius");
	refused (f, "mesh.profile", "{'kind':'extrude','outline':'polygon','radius':0,'output':'x.glb'}", "invalid-params",
	         "radius");
	refused (f, "mesh.profile", "{'kind':'extrude','outline':'rectangle','size':[1,0],'output':'x.glb'}",
	         "invalid-params", "size");
	does (f, "mesh.profile", "{'kind':'extrude','outline':'rectangle','radius':0,'output':'x.glb'}");
}

/* ==========================================================================
 * What lrgeditorctl mcp tells of the methods
 * ========================================================================== */

/* Adds the names of the parameters @function of a source file reads, itself
 * or in functions of the same file. */
static void
add_params (const gchar *source,
            const gchar *function,
            GHashTable  *seen,
            GHashTable  *names)
{
	static const gchar *const  read = "\\b(?:sp|json_object|read|get)_\\w+\\s*\\((?:server, )?(?:params|op|own),\\s*\"(\\w+)\"";
	g_autofree gchar          *pattern = NULL;
	g_autoptr(GRegex)          regex = NULL;
	g_autoptr(GMatchInfo)      found = NULL;
	g_autofree gchar          *body = NULL;
	guint                      pass;

	if (!g_hash_table_add (seen, g_strdup (function)))
		return;
	pattern = g_strdup_printf ("^%s \\([^{};]*\\)\\s*\\{\\n(.*?)^\\}", function);
	regex = g_regex_new (pattern, G_REGEX_MULTILINE | G_REGEX_DOTALL, 0, NULL);
	g_assert_nonnull (regex);
	if (!g_regex_match (regex, source, 0, &found))
		return;
	body = g_match_info_fetch (found, 1);
	for (pass = 0; pass < 2; pass++)
	{
		g_autoptr(GRegex)     inner = g_regex_new (pass == 0 ? read : "\\b(\\w+) \\(", 0, 0, NULL);
		g_autoptr(GMatchInfo) each = NULL;

		g_assert_nonnull (inner);
		for (g_regex_match (inner, body, 0, &each); g_match_info_matches (each); g_match_info_next (each, NULL))
		{
			g_autofree gchar *word = g_match_info_fetch (each, 1);

			if (pass == 0)
				g_hash_table_add (names, g_steal_pointer (&word));
			else
				add_params (source, word, seen, names);
		}
	}
}

/* The tools of the MCP bridge know every parameter the methods read.  Both
 * are tables written by hand, so this reads the sources. */
static void
test_mcp_schemas (void)
{
	static const gchar *const files[] = { "editor/lrg-editor-server-studio.c", "editor/lrg-editor-server-sculpt.c",
		"editor/lrg-editor-server-render.c", "editor/lrg-editor-server-pixel.c",
		"editor/ui/lrg-editor-render-panel.c", "editor/ui/lrg-editor-sculpt-panel.c",
		"editor/ui/data/lrg-editor-pixel-editor.c" };
	/* read by a function that serves both, or in the list "strokes" */
	static const gchar *const stroke = " alpha brush by points preset view ";
	static const gchar *const still = " fps from lens_samples letterbox look motion_samples path_traced post resume "
		"safe_areas sequence supersampling to ";
	static const gchar *const film = " camera denoise exposure f_number focus_distance fov max_bounces ortho_height "
		"position samples seed target time_limit tonemap transparent up ";
	g_autofree gchar         *tools_path = g_test_build_filename (G_TEST_DIST, "..", "src", "editorctl",
	                                                              "lrgeditorctl-mcp.c", NULL);
	g_autofree gchar         *tools = NULL;
	guint                     n_methods = 0;
	guint                     n_missing = 0;
	guint                     i;

	if (!g_file_get_contents (tools_path, &tools, NULL, NULL))
	{
		g_test_skip ("The sources are not here");
		return;
	}
	for (i = 0; i < G_N_ELEMENTS (files); i++)
	{
		g_autofree gchar      *path = g_test_build_filename (G_TEST_DIST, "..", "src", files[i], NULL);
		g_autofree gchar      *source = NULL;
		g_autoptr(GRegex)      entry = g_regex_new ("\"([\\w]+\\.[\\w]+)\", (m_\\w+)", 0, 0, NULL);
		g_autoptr(GMatchInfo)  each = NULL;

		g_assert_true (g_file_get_contents (path, &source, NULL, NULL));
		for (g_regex_match (entry, source, 0, &each); g_match_info_matches (each); g_match_info_next (each, NULL))
		{
			g_autofree gchar      *method = g_match_info_fetch (each, 1);
			g_autofree gchar      *function = g_match_info_fetch (each, 2);
			g_autofree gchar      *head = g_strdup_printf ("\"%s\", TOOL_PASS", method);
			g_autoptr(GHashTable)  seen = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
			g_autoptr(GHashTable)  names = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
			const gchar           *tool = strstr (tools, head);
			const gchar           *end = tool != NULL ? strstr (tool, "\n\t{ \"") : NULL;
			g_autofree gchar      *text = NULL;
			const gchar           *skip = "";
			GHashTableIter         iter;
			gpointer               name;

			n_methods++;
			if (tool == NULL)
			{
				g_test_message ("%s has no tool", method);
				n_missing++;
				continue;
			}
			text = end != NULL ? g_strndup (tool, (gsize) (end - tool)) : g_strdup (tool);
			if (strcmp (method, "mesh.sculpt") == 0 || strcmp (method, "mesh.paint") == 0)
				skip = stroke;
			else if (strcmp (method, "render.still") == 0)
				skip = still;
			else if (strcmp (method, "render.sequence") == 0)
				skip = film;
			add_params (source, function, seen, names);
			g_hash_table_iter_init (&iter, names);
			while (g_hash_table_iter_next (&iter, &name, NULL))
			{
				g_autofree gchar *known = g_strdup_printf ("\\\"%s\\\":{", (const gchar *) name);
				g_autofree gchar *word = g_strdup_printf (" %s ", (const gchar *) name);

				if (strstr (text, known) == NULL && strstr (skip, word) == NULL)
				{
					g_test_message ("%s: the tool lacks %s", method, (const gchar *) name);
					n_missing++;
				}
			}
		}
	}
	g_assert_cmpuint (n_methods, >, 50);
	g_assert_cmpuint (n_missing, ==, 0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add ("/editor-studio/jobs", Fixture, NULL, set_up, test_jobs, tear_down);
	g_test_add_func ("/editor-studio/jobs-dispose", test_jobs_dispose);
	g_test_add_func ("/editor-studio/pixel-tools", test_pixel_tools);
	g_test_add_func ("/editor-studio/pixel-undo", test_pixel_undo);
	g_test_add ("/editor-studio/pixel-files", Fixture, NULL, set_up, test_pixel_files, tear_down);
	g_test_add ("/editor-studio/ipc-pixel", Fixture, NULL, set_up, test_ipc_pixel, tear_down);
	g_test_add ("/editor-studio/ipc-pixel-import", Fixture, NULL, set_up, test_ipc_pixel_import, tear_down);
	g_test_add ("/editor-studio/ipc-mesh", Fixture, NULL, set_up, test_ipc_mesh, tear_down);
	g_test_add ("/editor-studio/ipc-mesh-work", Fixture, NULL, set_up, test_ipc_mesh_work, tear_down);
	g_test_add ("/editor-studio/ipc-boolean-materials", Fixture, NULL, set_up, test_ipc_boolean_materials, tear_down);
	g_test_add ("/editor-studio/ipc-profile-empty", Fixture, NULL, set_up, test_ipc_profile_empty, tear_down);
	g_test_add_func ("/editor-studio/mcp-schemas", test_mcp_schemas);
	g_test_add ("/editor-studio/ipc-mesh-dress", Fixture, NULL, set_up, test_ipc_mesh_dress, tear_down);
	g_test_add ("/editor-studio/ipc-groom", Fixture, NULL, set_up, test_ipc_groom, tear_down);
	g_test_add ("/editor-studio/ipc-texture", Fixture, NULL, set_up, test_ipc_texture, tear_down);
	g_test_add ("/editor-studio/ipc-sprite", Fixture, NULL, set_up, test_ipc_sprite, tear_down);
	g_test_add ("/editor-studio/ipc-render-still", Fixture, NULL, set_up, test_ipc_render_still, tear_down);
	g_test_add ("/editor-studio/ipc-render-sequence", Fixture, NULL, set_up, test_ipc_render_sequence, tear_down);
	g_test_add ("/editor-studio/ipc-generate", Fixture, NULL, set_up, test_ipc_generate, tear_down);

	return g_test_run ();
}
