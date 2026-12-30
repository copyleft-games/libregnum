/* lrg-editor-vehicle-tune.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The page works on a setup of its own until Save writes it to the file of the vehicle.
 * The bench runs a little in each frame, so nothing stands still meanwhile.
 */

#include "config.h"

#include <string.h>

#define LRG_EDITOR_PANEL_INTERNAL
#include "lrg-editor-vehicle-tune-private.h"
#include "lrg-editor-app-private.h"
#include "lrg-editor-console-panel.h"
#include "lrg-editor-rows-private.h"
#include "../lrg-editor-vehicle-setup-private.h"
#include "../../automotive/lrg-vehicle-setup-view-private.h"
#include "../../ui/lrg-combo-box.h"
#include "../../ui/lrg-custom-widget.h"
#include "../../ui/lrg-hbox.h"
#include "../../ui/lrg-label.h"
#include "../../ui/lrg-slider.h"
#include "../../ui/lrg-vbox.h"

#define STEPS      (100)         /* of the bench in a frame */
#define LABEL_WIDE (156.0f)
#define VALUE_WIDE (74.0f)

typedef struct
{
	guint      item;
	LrgSlider *slider;
	LrgLabel  *value;
	LrgWidget *reset;
} Row;

struct _EditorVehicleTune
{
	LrgEditorApp             *app;       /* it outlives its panels */
	LrgMotorVehicleComponent *playing;   /* of this frame, only for what is clicked in it */
	gchar                    *guid;      /* of whom the setup is, */
	gchar                    *path;      /* and what setup-path said */
	LrgVehicleSetup          *setup;     /* NULL without a vehicle, or with a damaged file */
	gchar                    *saved;     /* the text of the file */
	GArray                   *rows;      /* Row, of the group that is shown */
	gboolean                  syncing;
	LrgVehicleBench          *running[2];
	LrgVehicleBench          *done[2];   /* the file, and with the setup */
	gchar                    *tested;    /* the text of the setup that done is of */
	gchar                    *testing;

	LrgWidget                *note;
	LrgComboBox              *group;
	LrgWidget                *list;
	LrgWidget                *compare;
	LrgWidget                *reset;
	LrgWidget                *save;
	LrgWidget                *drive;
	LrgWidget                *said;
	LrgWidget                *numbers;
	LrgWidget                *plot;
};

/* ==========================================================================
 * What is shown
 * ========================================================================== */

static gboolean
is_saved (EditorVehicleTune *self)
{
	g_autofree gchar *text = self->setup != NULL ? lrg_vehicle_setup_write (self->setup) : NULL;

	return g_strcmp0 (text, self->saved) == 0;
}

static void
show_numbers (EditorVehicleTune *self)
{
	LrgTheme              *theme = lrg_widget_get_theme (self->numbers);
	LrgVehicleBenchResult  results[2];
	LrgVehicleBenchRow     row;
	g_autofree gchar      *text = self->setup != NULL ? lrg_vehicle_setup_write (self->setup) : NULL;
	guint                  i;

	editor_rows_begin (self->numbers);
	if (self->done[0] != NULL)
	{
		LrgVehicleBenchSetup usual;

		lrg_vehicle_bench_setup_init (&usual);
		lrg_vehicle_bench_get_result (self->done[0], &results[0]);
		lrg_vehicle_bench_get_result (self->done[1], &results[1]);
		for (i = 0; lrg_vehicle_bench_describe (i, &row); i++)
		{
			g_autofree gchar *label = _lrg_vehicle_bench_write_label (&row, usual.speed);
			g_autofree gchar *was = NULL, *is = NULL, *change = NULL;
			gdouble           values[2];
			gint              good;
			EditorRow        *line;

			if (!_lrg_vehicle_bench_is_shown (&row, i, results))
				continue;
			(void) lrg_vehicle_bench_result_get (&results[0], i, &values[0]);
			(void) lrg_vehicle_bench_result_get (&results[1], i, &values[1]);
			was = _lrg_vehicle_bench_write_number (values[0]);
			is = _lrg_vehicle_bench_write_number (values[1]);
			change = _lrg_vehicle_bench_write_change (&row, values[0], values[1], &good);
			line = *change == '=' ? editor_rows_add (self->numbers, label, NULL, "%s", was)
			                      : editor_rows_add (self->numbers, label, NULL, "%s to %s (%s)", was, is, change);
			if (good != 0)
				line->dot = *lrg_theme_get_color (theme, good > 0 ? LRG_THEME_COLOR_SUCCESS : LRG_THEME_COLOR_DANGER);
		}
	}
	editor_rows_end (self->numbers);
	lrg_widget_set_visible (self->plot, self->done[0] != NULL);
	if (self->running[0] != NULL)
		editor_note_set (self->said, "The test bench is driving ...");
	else if (self->done[0] == NULL)
		editor_note_set (self->said, "Compare drives the vehicle of the file and this one on a test bench. The level stays as it is.");
	else
		editor_note_set (self->said, g_strcmp0 (text, self->tested) == 0 ? "From its file to this setup; green is better." : "The setup has changed since: compare again.");
}

static void
show_rows (EditorVehicleTune *self)
{
	const guint       n = self->setup != NULL ? lrg_vehicle_setup_get_n_set (self->setup) : 0;
	const gboolean    saved = is_saved (self);
	g_autofree gchar *note = NULL;
	guint             i;

	self->syncing = TRUE;
	for (i = 0; self->setup != NULL && i < self->rows->len; i++)
	{
		const Row           *row = &g_array_index (self->rows, Row, i);
		LrgVehicleSetupItem  item;
		g_autofree gchar    *text = NULL;
		gdouble              value;
		gboolean             is_set;

		(void) lrg_vehicle_setup_get_item (self->setup, row->item, &item);
		value = lrg_vehicle_setup_get_value (self->setup, item.name);
		is_set = lrg_vehicle_setup_is_set (self->setup, item.name);
		text = _lrg_vehicle_setup_write_value (&item, value);
		lrg_slider_set_value (row->slider, value);
		lrg_label_set_text (row->value, text);
		lrg_widget_set_opacity (LRG_WIDGET (row->value), is_set ? 1.0f : 0.6f);
		lrg_widget_set_enabled (row->reset, is_set);
		lrg_widget_set_opacity (row->reset, is_set ? 1.0f : 0.0f);
	}
	self->syncing = FALSE;
	lrg_widget_set_enabled (LRG_WIDGET (self->group), self->setup != NULL);
	lrg_widget_set_enabled (self->compare, self->setup != NULL);
	lrg_widget_set_enabled (self->reset, n > 0);
	lrg_widget_set_enabled (self->save, self->setup != NULL && !saved);
	if (self->setup == NULL)
		return;
	if (n == 0)
		note = g_strdup_printf ("As its file has it.%s", saved ? "" : " Not saved.");
	else
		note = g_strdup_printf ("%u %s set otherwise than in its file.%s%s", n, n == 1 ? "thing is" : "things are", saved ? " In " : " Not saved.",
		                        saved && self->path != NULL ? self->path : "");
	editor_note_set (self->note, note);
}

/* Swapped, from the setup and from what was done with it. */
static void
show_all (EditorVehicleTune *self)
{
	show_rows (self);
	show_numbers (self);
}

/* ==========================================================================
 * Rows
 * ========================================================================== */

static const Row *
row_of (EditorVehicleTune *self,
        gconstpointer      widget)
{
	guint i;

	for (i = 0; i < self->rows->len; i++)
	{
		const Row *row = &g_array_index (self->rows, Row, i);

		if ((gconstpointer) row->slider == widget || (gconstpointer) row->reset == widget)
			return row;
	}
	return NULL;
}

static void
on_slid (LrgSlider  *slider,
         GParamSpec *pspec,
         gpointer    user_data)
{
	EditorVehicleTune   *self = user_data;
	const Row           *row = row_of (self, slider);
	LrgVehicleSetupItem  item;

	if (self->syncing || row == NULL || self->setup == NULL)
		return;
	(void) lrg_vehicle_setup_get_item (self->setup, row->item, &item);
	(void) lrg_vehicle_setup_set_value (self->setup, item.name, CLAMP (lrg_slider_get_value (slider), item.least, item.most), NULL);
}

static void
on_reset_one (LrgWidget *chip,
              gpointer   user_data)
{
	EditorVehicleTune   *self = user_data;
	const Row           *row = row_of (self, chip);
	LrgVehicleSetupItem  item;

	if (row == NULL || self->setup == NULL)
		return;
	(void) lrg_vehicle_setup_get_item (self->setup, row->item, &item);
	lrg_vehicle_setup_reset (self->setup, item.name);
}

static gpointer
add_to (gpointer box,
        gpointer child)
{
	lrg_container_add_child (LRG_CONTAINER (box), LRG_WIDGET (child));
	g_object_unref (child);
	return child;
}

static LrgWidget *
new_label (LrgWidget        *row,
           const gchar      *text,
           gfloat            wide,
           LrgTextAlignment  align)
{
	LrgLabel *label = add_to (row, lrg_label_new (text));

	lrg_label_set_alignment (label, align);
	lrg_label_set_font_size (label, 12.0f);
	lrg_label_set_ellipsize (label, TRUE);
	lrg_widget_set_min_size (LRG_WIDGET (label), wide, 0.0f);
	lrg_widget_set_max_size (LRG_WIDGET (label), wide, 0.0f);
	return LRG_WIDGET (label);
}

/* The rows of the chosen group. */
static void
make_rows (EditorVehicleTune *self)
{
	const gchar *group = lrg_combo_box_get_selected_text (self->group);
	guint        i;

	g_array_set_size (self->rows, 0);
	lrg_container_remove_all (LRG_CONTAINER (self->list));
	for (i = 0; self->setup != NULL && i < lrg_vehicle_setup_get_n_items (self->setup); i++)
	{
		LrgVehicleSetupItem  item;
		Row                  row;
		LrgWidget           *box;
		g_autofree gchar    *name = NULL;
		g_autofree gchar    *reset = NULL;

		(void) lrg_vehicle_setup_get_item (self->setup, i, &item);
		if (g_strcmp0 (item.group, group) != 0)
			continue;
		name = g_strconcat ("vehicle-tune-", item.name, NULL);
		reset = g_strconcat ("vehicle-tune-reset-", item.name, NULL);
		box = add_to (self->list, lrg_hbox_new ());
		lrg_container_set_spacing (LRG_CONTAINER (box), 6.0f);
		(void) new_label (box, item.label, LABEL_WIDE, LRG_TEXT_ALIGN_LEFT);
		row.item = i;
		row.slider = add_to (box, lrg_slider_new_with_range (item.least, item.most, item.step));
		lrg_widget_set_name (LRG_WIDGET (row.slider), name);
		lrg_widget_set_fill_weight (LRG_WIDGET (row.slider), 1.0f);
		lrg_widget_set_valign (LRG_WIDGET (row.slider), LRG_ALIGN_CENTER);
		row.value = LRG_LABEL (new_label (box, "", VALUE_WIDE, LRG_TEXT_ALIGN_RIGHT));
		row.reset = add_to (box, editor_chip_new (reset, LRG_ICON_REFRESH, NULL, on_reset_one, self));
		g_array_append_val (self->rows, row);
		g_signal_connect (row.slider, "notify::value", G_CALLBACK (on_slid), self);
	}
	show_rows (self);
}

static void
on_group (LrgComboBox       *box,
          EditorVehicleTune *self)
{
	if (!self->syncing)
		make_rows (self);
}

/* The groups of this vehicle; the one that was chosen stays when it has that too. */
static void
make_groups (EditorVehicleTune *self)
{
	g_autofree gchar *was = g_strdup (lrg_combo_box_get_selected_text (self->group));
	const gchar      *last = NULL;
	gint              choose = 0;
	guint             i;

	self->syncing = TRUE;
	lrg_combo_box_remove_all (self->group);
	for (i = 0; self->setup != NULL && i < lrg_vehicle_setup_get_n_items (self->setup); i++)
	{
		LrgVehicleSetupItem item;

		(void) lrg_vehicle_setup_get_item (self->setup, i, &item);
		if (g_strcmp0 (item.group, last) == 0)
			continue;
		last = item.group;
		if (g_strcmp0 (last, was) == 0)
			choose = (gint) lrg_combo_box_get_n_items (self->group);
		lrg_combo_box_append (self->group, last);
	}
	if (self->setup != NULL)
		lrg_combo_box_set_selected (self->group, choose);
	self->syncing = FALSE;
	make_rows (self);
}

/* ==========================================================================
 * Buttons
 * ========================================================================== */

static void
stop (EditorVehicleTune *self)
{
	g_clear_object (&self->running[0]);
	g_clear_object (&self->running[1]);
	g_clear_pointer (&self->testing, g_free);
}

static void
on_compare (LrgWidget *chip,
            gpointer   user_data)
{
	EditorVehicleTune             *self = user_data;
	g_autoptr(LrgMotorVehicleDef)  tuned = NULL;
	g_autoptr(GError)              error = NULL;

	if (self->setup == NULL)
		return;
	stop (self);
	tuned = lrg_vehicle_setup_apply (self->setup, &error);
	if (tuned != NULL)
	{
		self->running[0] = lrg_vehicle_bench_new (lrg_vehicle_setup_get_def (self->setup));
		self->running[1] = lrg_vehicle_bench_new (tuned);
		if (lrg_vehicle_bench_begin (self->running[0], NULL, &error) && lrg_vehicle_bench_begin (self->running[1], NULL, &error))
			self->testing = lrg_vehicle_setup_write (self->setup);
		else
			stop (self);
	}
	show_numbers (self);
	if (error != NULL)
		editor_note_set (self->said, error->message);
}

static void
on_reset_all (LrgWidget *chip,
              gpointer   user_data)
{
	EditorVehicleTune *self = user_data;

	if (self->setup != NULL)
		lrg_vehicle_setup_reset (self->setup, NULL);
}

static void
on_save (LrgWidget *chip,
         gpointer   user_data)
{
	EditorVehicleTune *self = user_data;
	LrgNode           *node = self->guid != NULL ? lrg_editor_find_node (self->app->editor, self->guid) : NULL;
	g_autoptr(GError)  error = NULL;
	gchar             *path;

	if (node == NULL || self->setup == NULL)
		return;
	path = editor_vehicle_setup_save (self->app->editor, editor_app_base_dir (self->app), node, self->setup, NULL, &error);
	if (path == NULL)
	{
		editor_note_set (self->note, error->message);
		return;
	}
	g_free (self->path);
	self->path = path;
	g_free (self->saved);
	self->saved = lrg_vehicle_setup_write (self->setup);
	show_rows (self);
}

static void
on_drive (LrgWidget *chip,
          gpointer   user_data)
{
	EditorVehicleTune *self = user_data;
	g_autoptr(GError)  error = NULL;

	if (self->playing != NULL && self->setup != NULL && !lrg_motor_vehicle_component_set_setup (self->playing, self->setup, &error))
		editor_note_set (self->note, error->message);
}

/* ==========================================================================
 * The plot
 * ========================================================================== */

static void
plot_measure (LrgCustomWidget     *widget,
              gfloat               avail_width,
              gfloat               avail_height,
              LrgCustomWidgetSize *size,
              gpointer             user_data)
{
	size->width = 160.0f;
	size->height = 170.0f;
}

static void
plot_paint (LrgCustomWidget *widget,
            LrgPaintList    *list,
            gfloat           x,
            gfloat           y,
            gfloat           width,
            gfloat           height,
            gpointer         user_data)
{
	EditorVehicleTune *self = user_data;
	LrgTheme          *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	GrlColor           track = *lrg_theme_get_color (theme, LRG_THEME_COLOR_TRACK);

	if (self->done[0] == NULL)
		return;
	track.a = (guint8) (track.a / 2);
	lrg_paint_list_rect (list, x, y, width, height, lrg_theme_get_metric (theme, LRG_THEME_METRIC_CORNER_RADIUS), &track);
	_lrg_vehicle_bench_paint_pulls (self->done, list, theme, x + 6.0f, y + 5.0f, width - 12.0f, height - 10.0f);
}

/* ==========================================================================
 * For the panel
 * ========================================================================== */

static void
forget (EditorVehicleTune *self)
{
	guint i;

	stop (self);
	for (i = 0; i < 2; i++)
		g_clear_object (&self->done[i]);
	g_clear_pointer (&self->tested, g_free);
	if (self->setup != NULL)
		g_signal_handlers_disconnect_by_data (self->setup, self);
	g_clear_object (&self->setup);
	g_clear_pointer (&self->saved, g_free);
	g_clear_pointer (&self->path, g_free);
	g_clear_pointer (&self->guid, g_free);
}

static void
tune_free (gpointer data)
{
	EditorVehicleTune *self = data;

	forget (self);
	g_array_unref (self->rows);
	g_free (self);
}

/* Whether two readings of a file say the same; the page then goes on with its own. */
static gboolean
is_same_vehicle (LrgMotorVehicleDef *a,
                 LrgMotorVehicleDef *b)
{
	LrgMotorVehicleSpec one, other;
	LrgDriveAidsSpec    aids, others;

	memset (&aids, 0, sizeof aids);
	memset (&others, 0, sizeof others);
	lrg_motor_vehicle_def_get_spec (a, &one);
	lrg_motor_vehicle_def_get_spec (b, &other);
	lrg_motor_vehicle_def_get_aids (a, &aids);
	lrg_motor_vehicle_def_get_aids (b, &others);
	return memcmp (&one, &other, sizeof one) == 0 && memcmp (&aids, &others, sizeof aids) == 0;
}

void
editor_vehicle_tune_look (EditorVehicleTune  *self,
                          LrgNode            *node,
                          LrgMotorVehicleDef *def,
                          gboolean            again)
{
	const gchar                *path = node != NULL ? editor_air_word (editor_vehicle_desc (node, NULL), "setup-path", "") : "";
	g_autoptr(LrgVehicleSetup)  read = NULL;
	g_autoptr(GError)           error = NULL;
	g_autofree gchar           *text = NULL;

	if (node != NULL && def != NULL)
	{
		const gboolean same = self->setup != NULL && g_strcmp0 (self->guid, lrg_node_get_guid (node)) == 0 && g_strcmp0 (self->path, path) == 0 &&
		                      is_same_vehicle (def, lrg_vehicle_setup_get_def (self->setup));

		if (same && !again && !is_saved (self))
			return;
		read = editor_vehicle_setup_load (self->app->editor, editor_app_base_dir (self->app), node, def, &error);
		text = read != NULL ? lrg_vehicle_setup_write (read) : NULL;
		/* nothing new, and what the bench said stays */
		if (same && text != NULL && g_strcmp0 (text, self->saved) == 0 && is_saved (self))
			return;
		if (same && read != NULL)
		{
			/* the numbers are of the same car, but maybe of another setup */
			g_signal_handlers_disconnect_by_data (self->setup, self);
			g_clear_object (&self->setup);
			g_clear_pointer (&self->saved, g_free);
		}
		else
			forget (self);
	}
	else
		forget (self);
	if (read != NULL)
	{
		g_free (self->guid);
		g_free (self->path);
		self->guid = g_strdup (lrg_node_get_guid (node));
		self->path = g_strdup (path);
		self->saved = g_steal_pointer (&text);
		self->setup = g_steal_pointer (&read);
		g_signal_connect_swapped (self->setup, "changed", G_CALLBACK (show_all), self);
	}
	make_groups (self);
	show_numbers (self);
	if (self->setup == NULL)
		editor_note_set (self->note, error != NULL ? error->message : "No vehicle that can be set up.");
}

void
editor_vehicle_tune_step (EditorVehicleTune        *self,
                          LrgMotorVehicleComponent *playing)
{
	guint i;

	self->playing = playing;
	lrg_widget_set_enabled (self->drive, playing != NULL && self->setup != NULL);
	if (self->running[0] == NULL)
		return;
	for (i = 0; i < 2; i++)
		if (lrg_vehicle_bench_work (self->running[i], STEPS))
			return;
	for (i = 0; i < 2; i++)
	{
		g_clear_object (&self->done[i]);
		self->done[i] = g_steal_pointer (&self->running[i]);
	}
	g_free (self->tested);
	self->tested = g_steal_pointer (&self->testing);
	show_numbers (self);
}

EditorVehicleTune *
editor_vehicle_tune_new (LrgEditorApp *app,
                         LrgWidget    *page)
{
	static const LrgCustomWidgetFuncs funcs = { plot_measure, plot_paint, NULL, NULL, { NULL } };
	EditorVehicleTune                *self = g_new0 (EditorVehicleTune, 1);
	LrgWidget                        *row;

	self->app = app;
	self->rows = g_array_new (FALSE, TRUE, sizeof (Row));
	self->note = add_to (page, editor_note_new ("vehicle-tune-note", ""));
	row = add_to (page, lrg_hbox_new ());
	lrg_container_set_spacing (LRG_CONTAINER (row), 2.0f);
	self->compare = add_to (row, editor_chip_new ("vehicle-tune-compare", LRG_ICON_PLAY, "Compare", on_compare, self));
	self->reset = add_to (row, editor_chip_new ("vehicle-tune-reset", LRG_ICON_REFRESH, "Reset All", on_reset_all, self));
	self->save = add_to (row, editor_chip_new ("vehicle-tune-save", LRG_ICON_DOWNLOAD, "Save", on_save, self));
	self->drive = add_to (row, editor_chip_new ("vehicle-tune-drive", LRG_ICON_NONE, "Put On", on_drive, self));
	self->group = add_to (page, lrg_combo_box_new ());
	lrg_widget_set_name (LRG_WIDGET (self->group), "vehicle-tune-group");
	g_signal_connect (self->group, "changed", G_CALLBACK (on_group), self);
	self->list = add_to (page, lrg_vbox_new ());
	lrg_container_set_spacing (LRG_CONTAINER (self->list), 4.0f);
	self->said = add_to (page, editor_note_new ("vehicle-tune-said", ""));
	self->numbers = add_to (page, editor_rows_new (app, "vehicle-tune-numbers", "Nothing was compared yet", FALSE));
	self->plot = add_to (page, lrg_custom_widget_new ());
	lrg_widget_set_name (self->plot, "vehicle-tune-plot");
	lrg_custom_widget_set_funcs (LRG_CUSTOM_WIDGET (self->plot), &funcs, self, NULL);
	g_object_set_data_full (G_OBJECT (page), "editor-vehicle-tune", self, tune_free);
	editor_vehicle_tune_look (self, NULL, NULL, FALSE);
	return self;
}
