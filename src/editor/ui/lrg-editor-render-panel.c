/* lrg-editor-render-panel.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorRenderPanel: the picture, then what to render, then how.
 *
 * The panel fills the parameters of render.still or render.sequence from its
 * widgets and starts the job through the function behind those methods, so a
 * click and a script do the same.  It shows whatever render runs, also one
 * started over IPC.
 */

#include "config.h"

#define LRG_EDITOR_PANEL_INTERNAL
#include "lrg-editor-render-panel.h"
#include "lrg-editor-app-private.h"
#include "lrg-editor-console-panel.h"
#include "lrg-editor-sequencer-panel.h"
#include "../lrg-editor-server-params-private.h"
#include "../../level/lrg-node.h"
#include "../../level/lrg-node-visual.h"
#include "../../ui/lrg-combo-box.h"
#include "../../ui/lrg-custom-widget.h"
#include "../../ui/lrg-hbox.h"
#include "../../ui/lrg-label.h"
#include "../../ui/lrg-progress-bar.h"
#include "../../ui/lrg-scroll-box.h"
#include "../../ui/lrg-spin-box.h"
#include "../../ui/lrg-text-input.h"
#include "../../ui/lrg-vbox.h"
#include "../../paint/lrg-paint-list.h"

#include <raylib.h>

#define PANEL_KEY "lrg-editor-render-panel"

static const struct
{
	const gchar *label;
	gint         width;
	gint         height;
} sizes[] = {
	{ "480 x 270", 480, 270 },
	{ "960 x 540", 960, 540 },
	{ "1280 x 720", 1280, 720 },
	{ "1920 x 1080", 1920, 1080 },
	{ "3840 x 2160", 3840, 2160 },
	{ "1024 x 1024", 1024, 1024 }
};

struct _LrgEditorRenderPanel
{
	LrgContainer    parent_instance;

	LrgEditorApp   *app;           /* weak */
	gboolean        film;
	gboolean        paths;         /* films: path trace them */
	gboolean        denoise;
	gchar          *cameras_seen;  /* what the camera list was made from */
	GPtrArray      *cameras;       /* GUIDs of its entries after the viewport */
	guint           shown_job;
	guint           shown_serial;
	GrlTexture     *texture;

	LrgWidget      *top;
	LrgWidget      *header;
	LrgWidget      *mode_chips[2];
	LrgWidget      *start_chip;
	LrgProgressBar *bar;
	LrgLabel       *status;
	LrgWidget      *scroll;
	LrgWidget      *picture;
	LrgWidget      *still_box;
	LrgWidget      *film_box;
	LrgComboBox    *camera;
	LrgTextInput   *sequence;
	LrgComboBox    *size;
	LrgWidget      *samples_row;
	LrgSpinBox     *samples;
	LrgWidget      *denoise_chip;
	LrgWidget      *paths_chip;
	LrgSpinBox     *fps;
	LrgSpinBox     *motion;
	LrgTextInput   *output;
};

G_DEFINE_FINAL_TYPE (LrgEditorRenderPanel, lrg_editor_render_panel, LRG_TYPE_CONTAINER)

static gpointer
add_to (gpointer box,
        gpointer child)
{
	lrg_container_add_child (LRG_CONTAINER (box), LRG_WIDGET (child));
	g_object_unref (child);
	return child;
}

/* The render that runs, else the last one. */
static LrgEditorJob *
current_job (LrgEditorRenderPanel *self)
{
	LrgEditorJob     *job;
	g_autoptr(GList)  jobs = NULL;
	GList            *l;

	if (self->app == NULL)
		return NULL;
	job = lrg_editor_job_find_running (self->app->editor, "render.");
	if (job != NULL)
		return job;
	jobs = lrg_editor_job_list (self->app->editor);
	for (l = g_list_last (jobs); l != NULL; l = l->prev)
		if (g_str_has_prefix (lrg_editor_job_get_kind (l->data), "render."))
			return l->data;
	return NULL;
}

static gboolean
is_running (LrgEditorRenderPanel *self)
{
	return self->app != NULL && lrg_editor_job_find_running (self->app->editor, "render.") != NULL;
}

/* ==========================================================================
 * The picture
 * ========================================================================== */

static void
picture_measure (LrgCustomWidget     *widget,
                 gfloat               avail_width,
                 gfloat               avail_height,
                 LrgCustomWidgetSize *size,
                 gpointer             user_data)
{
	gfloat width = lrg_widget_get_width (LRG_WIDGET (widget));

	size->width = 160.0f;
	size->height = CLAMP (width * 9.0f / 16.0f, 90.0f, 420.0f);
}

static void
picture_paint (LrgCustomWidget *widget,
               LrgPaintList    *list,
               gfloat           x,
               gfloat           y,
               gfloat           width,
               gfloat           height,
               gpointer         user_data)
{
	static const GrlColor  white = { 255, 255, 255, 255 };
	LrgEditorRenderPanel  *self = LRG_EDITOR_RENDER_PANEL (user_data);
	LrgTheme              *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	gfloat                 w, h, scale;
	GrlRectangle           all;

	lrg_paint_list_rect (list, x, y, width, height, 6.0f, lrg_theme_get_color (theme, LRG_THEME_COLOR_INPUT));
	if (self->texture == NULL)
	{
		const gchar *text = is_running (self) ? "Rendering..." : "The picture appears here";
		GrlFont     *font = lrg_theme_get_ui_font (theme);
		gfloat       fs = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE);
		gfloat       tw = 0.0f, th = 0.0f;

		lrg_paint_measure_text (font, text, fs, 0.0f, &tw, &th);
		lrg_paint_list_text (list, font, text, x + (width - tw) * 0.5f, y + (height - fs) * 0.5f, fs, 0.0f,
		                     lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT_MUTED));
		return;
	}
	w = (gfloat) grl_texture_get_width (self->texture);
	h = (gfloat) grl_texture_get_height (self->texture);
	all.x = all.y = 0.0f;
	all.width = w;
	all.height = h;
	scale = MIN (width / w, height / h);
	lrg_paint_list_image (list, self->texture, &all, x + (width - w * scale) * 0.5f, y + (height - h * scale) * 0.5f,
	                      w * scale, h * scale, 0.0f, &white);
}

static void
sync_picture (LrgEditorRenderPanel *self,
              LrgEditorJob         *job)
{
	g_autoptr(GrlImage) image = NULL;
	guint               id = job != NULL ? lrg_editor_job_get_id (job) : 0;
	guint               serial = job != NULL ? lrg_editor_job_get_preview_serial (job) : 0;

	if (id == self->shown_job && serial == self->shown_serial)
		return;
	self->shown_job = id;
	self->shown_serial = serial;
	g_clear_object (&self->texture);
	if (serial == 0 || !IsWindowReady ())
		return;
	image = lrg_editor_job_dup_preview (job);
	if (image == NULL)
		return;
	/* 4K is more than the panel shows */
	if (grl_image_get_width (image) > 1280)
		grl_image_resize (image, 1280, MAX (grl_image_get_height (image) * 1280 / grl_image_get_width (image), 1));
	self->texture = grl_texture_new_from_image (image);
	if (self->texture != NULL)
		grl_texture_set_filter (self->texture, GRL_TEXTURE_FILTER_BILINEAR);
}

/* ==========================================================================
 * Following the level and the job
 * ========================================================================== */

typedef struct
{
	GPtrArray *guids;
	GPtrArray *names;
	GString   *seen;
} CameraList;

static gboolean
collect_camera (LrgNode  *node,
                gpointer  user_data)
{
	CameraList    *list = user_data;
	LrgNodeVisual *visual = lrg_node_get_visual (node);

	if (visual == NULL || lrg_node_visual_get_kind (visual) != LRG_NODE_VISUAL_CAMERA)
		return TRUE;
	g_ptr_array_add (list->guids, g_strdup (lrg_node_get_guid (node)));
	g_ptr_array_add (list->names, g_strdup (lrg_node_get_name (node)));
	g_string_append_printf (list->seen, "%s\n%s\n", lrg_node_get_guid (node), lrg_node_get_name (node));
	return TRUE;
}

/* The viewport and the level's cameras; the choice survives a change. */
static void
sync_cameras (LrgEditorRenderPanel *self)
{
	LrgLevel         *level = self->app != NULL ? lrg_editor_get_level (self->app->editor) : NULL;
	CameraList        list;
	g_autofree gchar *chosen = NULL;
	gint              selected = lrg_combo_box_get_selected (self->camera);
	guint             i;

	list.guids = g_ptr_array_new_with_free_func (g_free);
	list.names = g_ptr_array_new_with_free_func (g_free);
	list.seen = g_string_new (NULL);
	if (level != NULL && lrg_level_get_root (level) != NULL)
		lrg_node_foreach (lrg_level_get_root (level), collect_camera, &list);
	if (g_strcmp0 (list.seen->str, self->cameras_seen) != 0 || lrg_combo_box_get_n_items (self->camera) == 0)
	{
		if (selected > 0 && (guint) selected <= self->cameras->len)
			chosen = g_strdup (g_ptr_array_index (self->cameras, selected - 1));
		lrg_combo_box_remove_all (self->camera);
		lrg_combo_box_append (self->camera, "Viewport");
		selected = 0;
		for (i = 0; i < list.names->len; i++)
		{
			lrg_combo_box_append (self->camera, g_ptr_array_index (list.names, i));
			if (g_strcmp0 (chosen, g_ptr_array_index (list.guids, i)) == 0)
				selected = (gint) i + 1;
		}
		lrg_combo_box_set_selected (self->camera, selected);
		g_free (self->cameras_seen);
		self->cameras_seen = g_strdup (list.seen->str);
		g_ptr_array_unref (self->cameras);
		self->cameras = g_ptr_array_ref (list.guids);
	}
	g_ptr_array_unref (list.guids);
	g_ptr_array_unref (list.names);
	g_string_free (list.seen, TRUE);
}

static void
sync_widgets (LrgEditorRenderPanel *self)
{
	LrgEditorJob     *job = current_job (self);
	gboolean          running = job != NULL && lrg_editor_job_get_state (job) == LRG_EDITOR_JOB_RUNNING;
	g_autofree gchar *text = NULL;
	g_autofree gchar *stage = job != NULL ? lrg_editor_job_dup_stage (job) : NULL;

	if (self->output == NULL)
		return;
	sync_cameras (self);
	sync_picture (self, job);
	editor_chip_set_checked (self->mode_chips[0], !self->film);
	editor_chip_set_checked (self->mode_chips[1], self->film);
	editor_chip_set_checked (self->denoise_chip, self->denoise);
	editor_chip_set_checked (self->paths_chip, self->paths);
	lrg_widget_set_visible (self->still_box, !self->film);
	lrg_widget_set_visible (self->film_box, self->film);
	lrg_widget_set_visible (self->denoise_chip, !self->film);
	/* the GPU knows no paths */
	lrg_widget_set_visible (self->samples_row, !self->film || self->paths);
	editor_chip_set_label (self->start_chip, running ? "Cancel" : "Render");
	editor_chip_set_icon (self->start_chip, running ? LRG_ICON_STOP : LRG_ICON_PLAY);
	editor_chip_set_tint (self->start_chip, running ? LRG_THEME_COLOR_DANGER : LRG_THEME_COLOR_SUCCESS);
	lrg_widget_set_visible (LRG_WIDGET (self->bar), running);
	if (running)
	{
		gdouble done = lrg_editor_job_get_progress (job);
		gdouble spent = lrg_editor_job_get_elapsed (job);

		lrg_progress_bar_set_value (self->bar, done);
		if (done > 0.02 && spent > 1.0)
			text = g_strdup_printf ("%s   %.0f s, about %.0f s to go", stage != NULL ? stage : "", spent,
			                        spent / done * (1.0 - done));
		else
			text = g_strdup_printf ("%s   %.0f s", stage != NULL ? stage : "Starting", spent);
	}
	else if (job == NULL)
		text = g_strdup ("");
	else if (lrg_editor_job_get_state (job) == LRG_EDITOR_JOB_FAILED)
		text = g_strdup (lrg_editor_job_get_error (job));
	else if (lrg_editor_job_get_state (job) == LRG_EDITOR_JOB_CANCELLED)
		text = g_strdup ("Cancelled");
	else
	{
		g_autoptr(JsonNode)  result = lrg_editor_job_dup_result (job);
		const gchar         *output = result != NULL ? json_object_get_string_member_with_default (
			json_node_get_object (result), "output", "") : "";
		g_autofree gchar    *shown = editor_app_relative_path (self->app, output);

		text = g_strdup_printf ("%s   %.1f s", shown != NULL ? shown : output, lrg_editor_job_get_elapsed (job));
	}
	lrg_label_set_text (self->status, text);
}

/* ==========================================================================
 * Starting
 * ========================================================================== */

/* The active viewport's camera as parameters of render.still. */
static void
viewport_params (LrgEditorApp *app,
                 JsonObject   *params)
{
	const LrgEditorView *view = &lrg_editor_view_state_get_camera (app->view, -1)->view;
	static const gchar  *const keys[] = { "position", "target", "up" };
	guint                i, k;

	for (i = 0; i < 3; i++)
	{
		const gfloat *v = i == 0 ? view->position : i == 1 ? view->target : view->up;
		JsonArray    *a = json_array_new ();

		for (k = 0; k < 3; k++)
			json_array_add_double_element (a, v[k]);
		json_object_set_array_member (params, keys[i], a);
	}
	if (view->orthographic)
		json_object_set_double_member (params, "ortho_height", view->ortho_height);
	else
		json_object_set_double_member (params, "fov", CLAMP (view->fovy, 1.0f, 170.0f));
	json_object_remove_member (params, "camera");
}

/* NAME, or NAME-2 and so on when there is one already: a click never
 * replaces a picture. */
static gchar *
free_output (LrgEditorRenderPanel *self,
             const gchar          *name)
{
	const gchar      *dot = strrchr (name, '.');
	const gchar      *slash = strrchr (name, G_DIR_SEPARATOR);
	g_autofree gchar *stem = NULL;
	guint             i;

	if (dot == NULL || (slash != NULL && dot < slash))
		dot = name + strlen (name);
	stem = g_strndup (name, (gsize) (dot - name));
	for (i = 1; i < 100000; i++)
	{
		g_autofree gchar *candidate = i == 1 ? g_strdup (name) : g_strdup_printf ("%s-%u%s", stem, i, dot);
		g_autofree gchar *full = editor_app_project_path (self->app, candidate);

		if (!g_file_test (full, G_FILE_TEST_EXISTS))
			return g_steal_pointer (&candidate);
	}
	return g_strdup (name);
}

LrgEditorJob *
lrg_editor_render_panel_start (LrgEditorRenderPanel  *self,
                               GError               **error)
{
	g_autoptr(JsonObject)  params = json_object_new ();
	g_autofree gchar      *output = NULL;
	LrgEditorJob          *job;
	gint                   size, camera;
	const gchar           *text;

	g_return_val_if_fail (LRG_IS_EDITOR_RENDER_PANEL (self), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);
	g_return_val_if_fail (self->app != NULL, NULL);

	size = CLAMP (lrg_combo_box_get_selected (self->size), 0, (gint) G_N_ELEMENTS (sizes) - 1);
	json_object_set_int_member (params, "width", sizes[size].width);
	json_object_set_int_member (params, "height", sizes[size].height);
	text = lrg_text_input_get_text (self->output);
	if (text == NULL || *text == '\0')
		text = self->film ? "renders/film.mp4" : "renders/still.png";
	output = free_output (self, text);
	json_object_set_string_member (params, "output", output);
	if (self->film)
	{
		LrgEditorSequencerPanel *sequencer = lrg_editor_sequencer_panel_find (self->app);

		text = lrg_text_input_get_text (self->sequence);
		if ((text == NULL || *text == '\0') && sequencer != NULL)
			text = lrg_editor_sequencer_panel_get_path (sequencer);
		if (text != NULL && *text != '\0')
		{
			const gchar      *open = sequencer != NULL ? lrg_editor_sequencer_panel_get_path (sequencer) : NULL;
			g_autofree gchar *wanted = editor_app_project_path (self->app, text);
			g_autofree gchar *shown = editor_app_project_path (self->app, open);

			/* the film is made from the file, not from what the panel shows */
			if (g_strcmp0 (wanted, shown) == 0 && lrg_editor_sequencer_panel_get_dirty (sequencer))
			{
				g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
				             "%s has unsaved changes: save the sequence before you render it", text);
				return NULL;
			}
			json_object_set_string_member (params, "sequence", text);
		}
		if (lrg_spin_box_get_value (self->fps) > 0.0)
			json_object_set_double_member (params, "fps", lrg_spin_box_get_value (self->fps));
		json_object_set_int_member (params, "motion_samples", (gint64) lrg_spin_box_get_value (self->motion));
		if (self->paths)
			json_object_set_int_member (params, "path_traced", (gint64) lrg_spin_box_get_value (self->samples));
	}
	else
	{
		camera = lrg_combo_box_get_selected (self->camera);
		if (camera > 0 && (guint) camera <= self->cameras->len)
			json_object_set_string_member (params, "camera", g_ptr_array_index (self->cameras, camera - 1));
		else
			viewport_params (self->app, params);
		json_object_set_int_member (params, "samples", (gint64) lrg_spin_box_get_value (self->samples));
		json_object_set_boolean_member (params, "denoise", self->denoise);
	}
	job = editor_render_start (self->app->server, self->film, params, error);
	sync_widgets (self);
	return job;
}

static void
start_or_cancel (LrgEditorRenderPanel *self)
{
	LrgEditorJob      *job = self->app != NULL ? lrg_editor_job_find_running (self->app->editor, "render.") : NULL;
	g_autoptr(GError)  error = NULL;

	if (self->app == NULL)
		return;
	if (job != NULL)
		lrg_editor_job_cancel (job);
	else if (lrg_editor_render_panel_start (self, &error) == NULL)
		editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "%s", error->message);
	sync_widgets (self);
}

static void
on_start (LrgWidget *chip,
          gpointer   user_data)
{
	start_or_cancel (LRG_EDITOR_RENDER_PANEL (user_data));
}

static void
on_mode (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorRenderPanel *self = LRG_EDITOR_RENDER_PANEL (user_data);

	lrg_editor_render_panel_set_film (self, chip == self->mode_chips[1]);
}

static void
on_denoise (LrgWidget *chip,
            gpointer   user_data)
{
	LrgEditorRenderPanel *self = LRG_EDITOR_RENDER_PANEL (user_data);

	self->denoise = !self->denoise;
	sync_widgets (self);
}

static void
on_paths (LrgWidget *chip,
          gpointer   user_data)
{
	LrgEditorRenderPanel *self = LRG_EDITOR_RENDER_PANEL (user_data);

	self->paths = !self->paths;
	sync_widgets (self);
}

/* ==========================================================================
 * Actions and IPC
 * ========================================================================== */

static void
a_show (gpointer data)
{
	LrgEditorRenderPanel *self = data;

	if (self->app != NULL)
		editor_app_show_panel (self->app, LRG_EDITOR_RENDER_PANEL_ID);
}

static void
a_start (gpointer data)
{
	a_show (data);
	start_or_cancel (data);
}

static void
a_cancel (gpointer data)
{
	start_or_cancel (data);
}

static gboolean
en_idle (gpointer data)
{
	return !is_running (data);
}

static gboolean
en_running (gpointer data)
{
	return is_running (data);
}

/* render.show {mode?: still|film}: raises the panel */
static JsonNode *
m_show (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorApp         *app = LRG_EDITOR_APP (user_data);
	LrgEditorRenderPanel *self = lrg_editor_render_panel_find (app);
	const gchar          *mode;
	JsonObject           *o;

	if (self == NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "No Render panel");
		return NULL;
	}
	if (!sp_str (params, "mode", FALSE, &mode, error))
		return NULL;
	if (mode != NULL && strcmp (mode, "still") != 0 && strcmp (mode, "film") != 0)
	{
		sp_bad (error, "mode", "still or film");
		return NULL;
	}
	if (mode != NULL)
		lrg_editor_render_panel_set_film (self, *mode == 'f');
	editor_app_show_panel (app, LRG_EDITOR_RENDER_PANEL_ID);
	o = json_object_new ();
	json_object_set_string_member (o, "mode", self->film ? "film" : "still");
	json_object_set_boolean_member (o, "rendering", is_running (self));
	return sp_node (o);
}

/* render.still in the application: the camera may be "viewport" */
static JsonNode *
m_still (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	LrgEditorApp          *app = LRG_EDITOR_APP (user_data);
	g_autoptr(JsonObject)  own = NULL;
	const gchar           *camera;
	LrgEditorJob          *job;

	if (!sp_str (params, "camera", FALSE, &camera, error))
		return NULL;
	if (g_strcmp0 (camera, "viewport") == 0)
	{
		g_autoptr(GList)  members = json_object_get_members (params);
		GList            *l;

		own = json_object_new ();
		for (l = members; l != NULL; l = l->next)
			json_object_set_member (own, l->data, json_object_dup_member (params, l->data));
		viewport_params (app, own);
		params = own;
	}
	job = editor_render_start (server, FALSE, params, error);
	return job != NULL ? editor_job_reply (job, NULL, error) : NULL;
}

/* ==========================================================================
 * Widget
 * ========================================================================== */

static gboolean
lrg_editor_render_panel_step (LrgWidget *widget,
                              gfloat     delta_time)
{
	LrgEditorRenderPanel *self = LRG_EDITOR_RENDER_PANEL (widget);
	LrgWidgetClass       *parent = LRG_WIDGET_CLASS (lrg_editor_render_panel_parent_class);
	gboolean              busy = parent->step != NULL && parent->step (widget, delta_time);

	sync_widgets (self);
	return busy || is_running (self);
}

static void
lrg_editor_render_panel_layout_children (LrgContainer *container)
{
	LrgEditorRenderPanel *self = LRG_EDITOR_RENDER_PANEL (container);

	if (self->scroll == NULL)
		return;
	editor_panel_fit_toolbar (self->header, lrg_widget_get_width (LRG_WIDGET (self)) - 16.0f);
	editor_panel_place_column (container, self->top, self->scroll, NULL);
}

static void
lrg_editor_render_panel_dispose (GObject *object)
{
	LrgEditorRenderPanel *self = LRG_EDITOR_RENDER_PANEL (object);

	if (self->app != NULL && g_object_get_data (G_OBJECT (self->app), PANEL_KEY) == self)
		g_object_set_data (G_OBJECT (self->app), PANEL_KEY, NULL);
	g_clear_weak_pointer (&self->app);
	g_clear_object (&self->texture);
	self->scroll = NULL;
	self->output = NULL;
	G_OBJECT_CLASS (lrg_editor_render_panel_parent_class)->dispose (object);
}

static void
lrg_editor_render_panel_finalize (GObject *object)
{
	LrgEditorRenderPanel *self = LRG_EDITOR_RENDER_PANEL (object);

	g_free (self->cameras_seen);
	g_ptr_array_unref (self->cameras);
	G_OBJECT_CLASS (lrg_editor_render_panel_parent_class)->finalize (object);
}

static void
lrg_editor_render_panel_class_init (LrgEditorRenderPanelClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_editor_render_panel_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_editor_render_panel_finalize;
	LRG_WIDGET_CLASS (klass)->step = lrg_editor_render_panel_step;
	LRG_CONTAINER_CLASS (klass)->layout_children = lrg_editor_render_panel_layout_children;
}

static void
lrg_editor_render_panel_init (LrgEditorRenderPanel *self)
{
	self->cameras = g_ptr_array_new_with_free_func (g_free);
	self->denoise = TRUE;
}

static LrgWidget *
new_row (gpointer     box,
         const gchar *label)
{
	LrgWidget *row = LRG_WIDGET (lrg_hbox_new ());

	lrg_container_set_spacing (LRG_CONTAINER (row), 6.0f);
	add_to (box, row);
	if (label != NULL)
	{
		LrgWidget *l = add_to (row, lrg_label_new (label));

		lrg_widget_set_valign (l, LRG_ALIGN_CENTER);
		lrg_widget_set_min_size (l, 74.0f, 0.0f);
	}
	return row;
}

static gpointer
fill (gpointer     row,
      gpointer     widget,
      const gchar *name)
{
	lrg_widget_set_name (LRG_WIDGET (widget), name);
	lrg_widget_set_fill_weight (LRG_WIDGET (widget), 1.0f);
	return add_to (row, widget);
}

LrgEditorRenderPanel *
lrg_editor_render_panel_new (LrgEditorApp *app)
{
	static const LrgCustomWidgetFuncs picture_funcs = { picture_measure, picture_paint, NULL, NULL, { NULL } };
	const LrgInsets                   pad = { 8.0f, 6.0f, 8.0f, 4.0f };
	LrgEditorRenderPanel             *self;
	LrgEditorActions                 *actions;
	LrgWidget                        *content, *row, *w;
	guint                             i;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);

	self = g_object_new (LRG_TYPE_EDITOR_RENDER_PANEL, NULL);
	lrg_widget_set_name (LRG_WIDGET (self), "render-panel");
	g_set_weak_pointer (&self->app, app);
	g_object_set_data (G_OBJECT (app), PANEL_KEY, self);

	/* what, and go */
	self->top = LRG_WIDGET (lrg_vbox_new ());
	lrg_container_set_spacing (LRG_CONTAINER (self->top), 4.0f);
	lrg_widget_set_margin (self->top, &pad);
	row = new_row (self->top, NULL);
	lrg_widget_set_name (row, "render-header");
	self->header = row;
	self->mode_chips[0] = add_to (row, editor_chip_new ("render-mode-still", LRG_ICON_STAR, "Path Trace", on_mode, self));
	self->mode_chips[1] = add_to (row, editor_chip_new ("render-mode-film", LRG_ICON_PLAY, "Film", on_mode, self));
	w = add_to (row, lrg_label_new (""));
	lrg_widget_set_fill_weight (w, 1.0f);
	self->start_chip = add_to (row, editor_chip_new ("render-start", LRG_ICON_PLAY, "Render", on_start, self));
	self->bar = add_to (self->top, lrg_progress_bar_new ());
	lrg_widget_set_name (LRG_WIDGET (self->bar), "render-progress");
	lrg_progress_bar_set_max (self->bar, 1.0);
	self->status = add_to (self->top, lrg_label_new (""));
	lrg_widget_set_name (LRG_WIDGET (self->status), "render-status");
	lrg_widget_add_class (LRG_WIDGET (self->status), "dim-label");
	lrg_container_add_child (LRG_CONTAINER (self), self->top);
	g_object_unref (self->top);

	content = LRG_WIDGET (lrg_vbox_new ());
	lrg_container_set_spacing (LRG_CONTAINER (content), 6.0f);
	lrg_widget_set_margin (content, &pad);
	self->picture = LRG_WIDGET (lrg_custom_widget_new ());
	lrg_widget_set_name (self->picture, "render-picture");
	lrg_custom_widget_set_funcs (LRG_CUSTOM_WIDGET (self->picture), &picture_funcs, self, NULL);
	add_to (content, self->picture);

	/* a still: from where */
	self->still_box = add_to (content, lrg_vbox_new ());
	row = new_row (self->still_box, "Camera");
	self->camera = fill (row, lrg_combo_box_new (), "render-camera");

	/* a film: of what */
	self->film_box = add_to (content, lrg_vbox_new ());
	lrg_container_set_spacing (LRG_CONTAINER (self->film_box), 6.0f);
	row = new_row (self->film_box, "Sequence");
	self->sequence = fill (row, lrg_text_input_new_with_placeholder ("the one in the Sequencer"), "render-sequence");
	row = new_row (self->film_box, "FPS (0: its)");
	self->fps = fill (row, lrg_spin_box_new_with_range (0.0, 240.0, 1.0), "render-fps");
	w = add_to (row, lrg_label_new ("Blur"));
	lrg_widget_set_valign (w, LRG_ALIGN_CENTER);
	self->motion = fill (row, lrg_spin_box_new_with_range (1.0, 64.0, 1.0), "render-motion");
	row = new_row (self->film_box, "Drawn by");
	self->paths_chip = add_to (row, editor_chip_new ("render-path-traced", LRG_ICON_STAR, "Path Tracer (slow)", on_paths,
	                                                 self));

	/* both: how */
	row = new_row (content, "Size");
	self->size = fill (row, lrg_combo_box_new (), "render-size");
	for (i = 0; i < G_N_ELEMENTS (sizes); i++)
		lrg_combo_box_append (self->size, sizes[i].label);
	lrg_combo_box_set_selected (self->size, 1);
	row = self->samples_row = new_row (content, "Samples");
	self->samples = fill (row, lrg_spin_box_new_with_range (1.0, 65536.0, 16.0), "render-samples");
	lrg_spin_box_set_value (self->samples, 64.0);
	self->denoise_chip = add_to (row, editor_chip_new ("render-denoise", LRG_ICON_NONE, "Denoise", on_denoise, self));
	row = new_row (content, "Output");
	self->output = fill (row, lrg_text_input_new_with_placeholder ("renders/still.png"), "render-output");

	self->scroll = LRG_WIDGET (lrg_scroll_box_new ());
	lrg_scroll_box_set_child (LRG_SCROLL_BOX (self->scroll), content);
	g_object_unref (content);
	lrg_container_add_child (LRG_CONTAINER (self), self->scroll);
	g_object_unref (self->scroll);

	actions = lrg_editor_app_get_actions (app);
	lrg_editor_actions_add (actions, "render.show", "Render Panel", "View", NULL, a_show, NULL, NULL, self);
	lrg_editor_actions_add (actions, "render.start", "Render", "Tools", NULL, a_start, en_idle, NULL, self);
	lrg_editor_actions_add (actions, "render.cancel", "Cancel Render", "Tools", NULL, a_cancel, en_running, NULL, self);
	if (app->server != NULL)
	{
		lrg_editor_server_register_method (app->server, "render.show", m_show, app, NULL);
		lrg_editor_server_register_method (app->server, "render.still", m_still, app, NULL);
	}
	sync_widgets (self);
	return self;
}

LrgEditorRenderPanel *
lrg_editor_render_panel_find (LrgEditorApp *app)
{
	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);
	return g_object_get_data (G_OBJECT (app), PANEL_KEY);
}

gboolean
lrg_editor_render_panel_get_film (LrgEditorRenderPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_RENDER_PANEL (self), FALSE);
	return self->film;
}

void
lrg_editor_render_panel_set_film (LrgEditorRenderPanel *self,
                                  gboolean              film)
{
	g_return_if_fail (LRG_IS_EDITOR_RENDER_PANEL (self));

	self->film = film != FALSE;
	lrg_text_input_set_placeholder (self->output, film ? "renders/film.mp4" : "renders/still.png");
	sync_widgets (self);
}
