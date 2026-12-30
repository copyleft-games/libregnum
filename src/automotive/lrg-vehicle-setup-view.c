/* lrg-vehicle-setup-view.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Widgets of src/ui put together: tabs with rows on the left, buttons below them, and one
 * painted widget on the right with the numbers of the bench and the pull in each gear.
 * The rows follow the setup ("changed") and the setup follows the rows; in_sync keeps the
 * one from being taken for the other.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../paint/lrg-paint-font.h"
#include "../paint/lrg-paint-list.h"
#include "../ui/lrg-button.h"
#include "../ui/lrg-canvas.h"
#include "../ui/lrg-custom-widget.h"
#include "../ui/lrg-hbox.h"
#include "../ui/lrg-label.h"
#include "../ui/lrg-scroll-box.h"
#include "../ui/lrg-slider.h"
#include "../ui/lrg-tab-view.h"
#include "../ui/lrg-theme.h"
#include "../ui/lrg-ui-event.h"
#include "../ui/lrg-vbox.h"
#include "lrg-vehicle-setup-view.h"
#include "lrg-vehicle-setup-view-private.h"

#define N_RUNS     (2)          /* the file, and the setup */
#define STEPS      (100)        /* of the bench in a frame: 5 to 10 ms */
#define LABEL_WIDE (170.0f)
#define VALUE_WIDE (110.0f)
#define RESET_WIDE (76.0f)
#define TABLE_WIDE (440.0f)
#define ROW_HIGH   (24.0f)

typedef struct
{
	LrgVehicleSetupView *view;
	guint                item;
	LrgSlider           *control;
	LrgLabel            *value;
	LrgWidget           *reset;
} Row;

struct _LrgVehicleSetupView
{
	LrgContainer          parent_instance;
	LrgVehicleSetup      *setup;
	gulong                changed;
	LrgWidget            *body;             /* an LrgHBox with all the rest; the tree owns them */
	LrgTabView           *tabs;
	LrgWidget            *compare;
	LrgWidget            *reset_all;
	LrgWidget            *numbers;
	Row                  *rows;
	guint                 n_rows;
	gboolean              in_sync;
	LrgVehicleBenchSetup  bench_setup;
	LrgVehicleBench      *running[N_RUNS];  /* until both are done; */
	LrgVehicleBench      *done[N_RUNS];     /* what is shown */
	gdouble               speed;            /* that they were tested at, m/s */
	gboolean              begun_with_old;   /* changed since the bench began */
	gboolean              old;              /* changed since the shown one began */
	gchar                *trouble;
};

G_DEFINE_FINAL_TYPE (LrgVehicleSetupView, lrg_vehicle_setup_view, LRG_TYPE_CONTAINER)

enum
{
	PROP_0,
	PROP_SETUP,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];
static guint       apply_signal;

/* ==========================================================================
 * Rows
 * ========================================================================== */

gchar *
_lrg_vehicle_setup_write_value (const LrgVehicleSetupItem *item,
                                gdouble                    value)
{
	const gint decimals = item->step >= 0.999 ? 0 : item->step >= 0.0999 ? 1 : item->step >= 0.00999 ? 2 : 3;

	if (item->choices != NULL)
		return g_strdup (item->choices[(guint) value]);
	return g_strdup_printf (*item->unit != '\0' ? "%.*f %s" : "%.*f%s", decimals, value + 0.0, item->unit);
}

static void
show_row (Row *row)
{
	LrgVehicleSetupView *self = row->view;
	LrgVehicleSetupItem  item;
	g_autofree gchar    *text = NULL;
	gboolean             is_set;
	gdouble              value;

	(void) lrg_vehicle_setup_get_item (self->setup, row->item, &item);
	value = lrg_vehicle_setup_get_value (self->setup, item.name);
	is_set = lrg_vehicle_setup_is_set (self->setup, item.name);
	self->in_sync = TRUE;
	lrg_slider_set_value (row->control, value);
	self->in_sync = FALSE;
	text = _lrg_vehicle_setup_write_value (&item, value);
	lrg_label_set_text (row->value, text);
	/* what is as the file has it stays quiet */
	lrg_widget_set_opacity (LRG_WIDGET (row->value), is_set ? 1.0f : 0.6f);
	lrg_widget_set_enabled (row->reset, is_set);
	lrg_widget_set_opacity (row->reset, is_set ? 1.0f : 0.0f);
}

static void
on_setup_changed (LrgVehicleSetup     *setup,
                  const gchar         *name,
                  LrgVehicleSetupView *self)
{
	guint i;

	for (i = 0; i < self->n_rows; i++)
		show_row (&self->rows[i]);
	lrg_widget_set_enabled (self->reset_all, lrg_vehicle_setup_get_n_set (self->setup) > 0);
	self->begun_with_old = self->old = TRUE;
}

static void
take (Row     *row,
      gdouble  value)
{
	LrgVehicleSetupItem item;

	if (row->view->in_sync)
		return;
	(void) lrg_vehicle_setup_get_item (row->view->setup, row->item, &item);
	/* the last step of a slider may lie a hair beyond the bound */
	(void) lrg_vehicle_setup_set_value (row->view->setup, item.name, CLAMP (value, item.least, item.most), NULL);
}

static void
on_slid (LrgSlider  *slider,
         GParamSpec *pspec,
         Row        *row)
{
	take (row, lrg_slider_get_value (slider));
}

static void
reset_row (Row *row)
{
	LrgVehicleSetupItem item;

	(void) lrg_vehicle_setup_get_item (row->view->setup, row->item, &item);
	lrg_vehicle_setup_reset (row->view->setup, item.name);
}

static void
on_reset (LrgButton *button,
          Row       *row)
{
	reset_row (row);
}

static LrgWidget *
new_label (const gchar      *text,
           gfloat            wide,
           LrgTextAlignment  align)
{
	LrgLabel *label = lrg_label_new (text);

	lrg_label_set_alignment (label, align);
	lrg_label_set_ellipsize (label, TRUE);
	lrg_widget_set_min_size (LRG_WIDGET (label), wide, 0.0f);
	lrg_widget_set_max_size (LRG_WIDGET (label), wide, 0.0f);
	return LRG_WIDGET (label);
}

/* Containers take a reference of their own. */
static void
add (LrgWidget *to,
     LrgWidget *widget)
{
	lrg_container_add_child (LRG_CONTAINER (to), widget);
	g_object_unref (widget);
}

static LrgWidget *
new_row (Row                       *row,
         const LrgVehicleSetupItem *item)
{
	LrgWidget *box = LRG_WIDGET (lrg_hbox_new ());

	lrg_container_set_spacing (LRG_CONTAINER (box), 12.0f);
	add (box, new_label (item->label, LABEL_WIDE, LRG_TEXT_ALIGN_LEFT));
	/* choices too: a list would keep the stick of a pad that wants to go on to the next row */
	row->control = lrg_slider_new_with_range (item->least, item->most, item->step);
	lrg_widget_set_name (LRG_WIDGET (row->control), item->name);
	lrg_widget_set_fill_weight (LRG_WIDGET (row->control), 1.0f);
	lrg_widget_set_valign (LRG_WIDGET (row->control), LRG_ALIGN_CENTER);
	add (box, LRG_WIDGET (row->control));
	row->value = LRG_LABEL (new_label ("", VALUE_WIDE, LRG_TEXT_ALIGN_RIGHT));
	add (box, LRG_WIDGET (row->value));
	row->reset = LRG_WIDGET (lrg_button_new ("Reset"));
	lrg_widget_set_min_size (row->reset, RESET_WIDE, 0.0f);
	lrg_widget_set_valign (row->reset, LRG_ALIGN_CENTER);
	add (box, row->reset);
	g_signal_connect (row->control, "notify::value", G_CALLBACK (on_slid), row);
	g_signal_connect (row->reset, "clicked", G_CALLBACK (on_reset), row);
	return box;
}

/* ==========================================================================
 * The numbers
 * ========================================================================== */

static void
write_text (LrgPaintList   *list,
            GrlFont        *font,
            const gchar    *text,
            gfloat          x,
            gfloat          y,
            gfloat          size,
            gboolean        to_right,
            const GrlColor *color)
{
	gfloat wide = 0.0f;

	if (to_right)
		lrg_paint_measure_text (font, text, size, 1.0f, &wide, NULL);
	lrg_paint_list_text (list, font, text, x - wide, y, size, 1.0f, color);
}

static gint
count_decimals (gdouble value)
{
	return fabs (value) >= 99.95 ? 0 : fabs (value) >= 19.995 ? 1 : 2;
}

gchar *
_lrg_vehicle_bench_write_label (const LrgVehicleBenchRow *row,
                                gdouble                   speed)
{
	if (g_str_equal (row->name, "sprint"))
		return g_strdup_printf ("0 to %.0f km/h, s", speed * 3.6);
	if (g_str_equal (row->name, "brakes"))
		return g_strdup_printf ("Stops from %.0f km/h, m", speed * 3.6);
	return g_strdup_printf ("%s, %s", row->label, row->unit);
}

gboolean
_lrg_vehicle_bench_is_shown (const LrgVehicleBenchRow    *row,
                             guint                        i,
                             const LrgVehicleBenchResult  results[2])
{
	gdouble        values[2];
	const gboolean first = lrg_vehicle_bench_result_get (&results[0], i, &values[0]);
	const gboolean second = lrg_vehicle_bench_result_get (&results[1], i, &values[1]);

	/* a car that burns nothing, or takes nothing out of a socket */
	return (first || second) && (values[0] > 0.0 || values[1] > 0.0 || row->test != LRG_VEHICLE_BENCH_CRUISE);
}

gchar *
_lrg_vehicle_bench_write_number (gdouble value)
{
	return g_strdup_printf ("%.*f", count_decimals (value), value);
}

gchar *
_lrg_vehicle_bench_write_change (const LrgVehicleBenchRow *row,
                                 gdouble                   from,
                                 gdouble                   to,
                                 gint                     *good)
{
	const gint decimals = count_decimals (from);

	*good = 0;
	/* what rounds to nothing is no change */
	if (fabs (to - from) < 0.5 * pow (10.0, -decimals))
		return g_strdup ("=");
	*good = to > from ? row->better : -row->better;
	return g_strdup_printf ("%+.*f", decimals, to - from);
}

void
_lrg_vehicle_bench_paint_pulls (LrgVehicleBench *const  benches[2],
                                LrgPaintList           *list,
                                LrgTheme               *theme,
                                gfloat                  x,
                                gfloat                  y,
                                gfloat                  width,
                                gfloat                  height)
{
	const GrlColor   *muted = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT_MUTED);
	const GrlColor   *colors[N_RUNS];
	GrlFont          *font = lrg_theme_get_ui_font (theme);
	const gfloat      size = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL);
	g_autofree gchar *most_speed = NULL;
	g_autofree gchar *most_force = NULL;
	gdouble           speed = 0.0, force = 0.0;
	guint             k, gear, i, n;

	colors[0] = muted;
	colors[1] = lrg_theme_get_color (theme, LRG_THEME_COLOR_ACCENT);
	for (k = 0; k < N_RUNS; k++)
		for (gear = 1; gear <= lrg_vehicle_bench_get_n_gears (benches[k]); gear++)
		{
			const LrgVehicleBenchPull *pulls = lrg_vehicle_bench_get_pulls (benches[k], gear, &n);

			for (i = 0; i < n; i++)
			{
				speed = MAX (speed, pulls[i].speed);
				force = MAX (force, pulls[i].force);
			}
		}
	if (speed <= 0.0 || force <= 0.0 || height < 4.0f * size)
		return;
	most_force = g_strdup_printf ("Pull at the wheels, up to %.1f kN", force / 1000.0);
	most_speed = g_strdup_printf ("%.0f km/h", speed * 3.6);
	write_text (list, font, most_force, x, y, size, FALSE, muted);
	write_text (list, font, "0", x, y + height - size, size, FALSE, muted);
	write_text (list, font, most_speed, x + width, y + height - size, size, TRUE, muted);
	y += 1.6f * size;
	height -= 3.2f * size;
	lrg_paint_list_line (list, x, y + height, x + width, y + height, 1.0f, lrg_theme_get_color (theme, LRG_THEME_COLOR_BORDER));
	for (k = 0; k < N_RUNS; k++)
		for (gear = 1; gear <= lrg_vehicle_bench_get_n_gears (benches[k]); gear++)
		{
			const LrgVehicleBenchPull *pulls = lrg_vehicle_bench_get_pulls (benches[k], gear, &n);

			for (i = 1; i < n; i++)
				lrg_paint_list_line (list,
				                     x + width * (gfloat) (pulls[i - 1].speed / speed), y + height * (gfloat) (1.0 - MAX (pulls[i - 1].force, 0.0) / force),
				                     x + width * (gfloat) (pulls[i].speed / speed), y + height * (gfloat) (1.0 - MAX (pulls[i].force, 0.0) / force),
				                     k == 0 ? 1.5f : 2.0f, colors[k]);
		}
}

static void
paint_numbers (LrgCustomWidget *widget,
               LrgPaintList    *list,
               gfloat           x,
               gfloat           y,
               gfloat           width,
               gfloat           height,
               gpointer         user_data)
{
	LrgVehicleSetupView   *self = LRG_VEHICLE_SETUP_VIEW (user_data);
	LrgTheme              *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	GrlFont               *font = lrg_theme_get_ui_font (theme);
	const GrlColor        *text = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT);
	const GrlColor        *muted = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT_MUTED);
	const gfloat           size = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE);
	const gfloat           ends[3] = { width - 160.0f, width - 80.0f, width };
	const gchar           *note = "Compare: the test bench drives both.";
	LrgVehicleBenchResult  results[N_RUNS];
	LrgVehicleBenchRow     row;
	guint                  i;

	write_text (list, font, "Test bench", x, y, size, FALSE, text);
	write_text (list, font, "File", x + ends[0], y, size, TRUE, muted);
	write_text (list, font, "Setup", x + ends[1], y, size, TRUE, lrg_theme_get_color (theme, LRG_THEME_COLOR_ACCENT));
	write_text (list, font, "Change", x + ends[2], y, size, TRUE, muted);
	y += ROW_HIGH;
	height -= ROW_HIGH;
	lrg_paint_list_line (list, x, y - 4.0f, x + width, y - 4.0f, 1.0f, lrg_theme_get_color (theme, LRG_THEME_COLOR_BORDER));

	if (self->trouble != NULL)
		note = self->trouble;
	else if (self->running[0] != NULL)
		note = "The test bench is driving ...";
	else if (self->done[0] != NULL)
		note = self->old ? "The setup has changed since. Compare again." : "";
	write_text (list, font, note, x, y, size, FALSE, self->trouble != NULL ? lrg_theme_get_color (theme, LRG_THEME_COLOR_DANGER) : muted);
	y += ROW_HIGH;
	height -= ROW_HIGH;

	if (self->done[0] == NULL)
		return;
	for (i = 0; i < N_RUNS; i++)
		lrg_vehicle_bench_get_result (self->done[i], &results[i]);
	/* numbers of another setup are there, but dim */
	lrg_paint_list_push_opacity (list, self->old || self->running[0] != NULL ? 0.5f : 1.0f);
	for (i = 0; lrg_vehicle_bench_describe (i, &row); i++)
	{
		g_autofree gchar *label = NULL;
		gdouble           values[N_RUNS] = { 0.0, 0.0 };
		gboolean          both = TRUE;
		guint             k;

		if (!_lrg_vehicle_bench_is_shown (&row, i, results))
			continue;
		label = _lrg_vehicle_bench_write_label (&row, self->speed);
		write_text (list, font, label, x, y, size, FALSE, text);
		for (k = 0; k < N_RUNS; k++)
		{
			const gboolean    there = lrg_vehicle_bench_result_get (&results[k], i, &values[k]);
			g_autofree gchar *number = there ? _lrg_vehicle_bench_write_number (values[k]) : g_strdup ("-");

			write_text (list, font, number, x + ends[k], y, size, TRUE, text);
			both = both && there;
		}
		if (both)
		{
			gint              good;
			g_autofree gchar *number = _lrg_vehicle_bench_write_change (&row, values[0], values[1], &good);

			write_text (list, font, number, x + ends[2], y, size, TRUE,
			            good == 0 ? muted : lrg_theme_get_color (theme, good > 0 ? LRG_THEME_COLOR_SUCCESS : LRG_THEME_COLOR_DANGER));
		}
		y += ROW_HIGH;
		height -= ROW_HIGH;
	}
	_lrg_vehicle_bench_paint_pulls (self->done, list, theme, x, y + 10.0f, width, MIN (height - 10.0f, 260.0f));
	lrg_paint_list_pop_opacity (list);
}

/* ==========================================================================
 * The bench
 * ========================================================================== */

static void
stop (LrgVehicleSetupView *self)
{
	guint k;

	for (k = 0; k < N_RUNS; k++)
		g_clear_object (&self->running[k]);
}

gboolean
lrg_vehicle_setup_view_compare (LrgVehicleSetupView  *self,
                                GError              **error)
{
	g_autoptr(LrgMotorVehicleDef) tuned = NULL;
	guint                         k;

	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP_VIEW (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	stop (self);
	tuned = lrg_vehicle_setup_apply (self->setup, error);
	if (tuned == NULL)
		return FALSE;
	for (k = 0; k < N_RUNS; k++)
	{
		self->running[k] = lrg_vehicle_bench_new (k == 0 ? lrg_vehicle_setup_get_def (self->setup) : tuned);
		if (!lrg_vehicle_bench_begin (self->running[k], &self->bench_setup, error))
		{
			stop (self);
			return FALSE;
		}
	}
	self->begun_with_old = FALSE;
	self->speed = self->bench_setup.speed;
	g_clear_pointer (&self->trouble, g_free);
	return TRUE;
}

static gboolean
lrg_vehicle_setup_view_step (LrgWidget *widget,
                             gfloat     delta_time)
{
	LrgVehicleSetupView *self = LRG_VEHICLE_SETUP_VIEW (widget);
	guint                k;

	if (self->running[0] == NULL)
		return FALSE;
	/* one after the other */
	for (k = 0; k < N_RUNS; k++)
		if (lrg_vehicle_bench_work (self->running[k], STEPS))
			return TRUE;
	for (k = 0; k < N_RUNS; k++)
	{
		g_clear_object (&self->done[k]);
		self->done[k] = g_steal_pointer (&self->running[k]);
	}
	self->old = self->begun_with_old;
	return TRUE;
}

static void
on_compare (LrgButton           *button,
            LrgVehicleSetupView *self)
{
	g_autoptr(GError) error = NULL;

	if (!lrg_vehicle_setup_view_compare (self, &error))
	{
		g_free (self->trouble);
		self->trouble = g_strdup (error->message);
	}
}

static void
on_reset_all (LrgButton           *button,
              LrgVehicleSetupView *self)
{
	lrg_vehicle_setup_reset (self->setup, NULL);
}

static void
on_apply (LrgButton           *button,
          LrgVehicleSetupView *self)
{
	g_signal_emit (self, apply_signal, 0);
}

/* ==========================================================================
 * As a widget
 * ========================================================================== */

static void
lrg_vehicle_setup_view_layout_children (LrgContainer *container)
{
	LrgVehicleSetupView *self = LRG_VEHICLE_SETUP_VIEW (container);
	const gfloat         pad = lrg_container_get_padding (container);

	if (self->body != NULL)
		lrg_widget_place_in_slot (self->body, pad, pad,
		                          MAX (0.0f, lrg_widget_get_width (LRG_WIDGET (self)) - 2.0f * pad),
		                          MAX (0.0f, lrg_widget_get_height (LRG_WIDGET (self)) - 2.0f * pad));
}

static void
lrg_vehicle_setup_view_measure (LrgWidget *widget,
                                gfloat    *preferred_width,
                                gfloat    *preferred_height)
{
	const gfloat pad = lrg_container_get_padding (LRG_CONTAINER (widget));

	if (preferred_width != NULL)
		*preferred_width = 1200.0f + 2.0f * pad;
	if (preferred_height != NULL)
		*preferred_height = 640.0f + 2.0f * pad;
}

/* The first control of the open tab. */
static LrgWidget *
get_first (LrgVehicleSetupView *self)
{
	const gchar *open = lrg_tab_view_get_tab_label (self->tabs, lrg_tab_view_get_active_tab (self->tabs));
	guint        i;

	for (i = 0; i < self->n_rows; i++)
	{
		LrgVehicleSetupItem item;

		(void) lrg_vehicle_setup_get_item (self->setup, i, &item);
		if (g_strcmp0 (item.group, open) == 0)
			return LRG_WIDGET (self->rows[i].control);
	}
	return NULL;
}

static gboolean
go_to (LrgVehicleSetupView *self,
       LrgWidget           *widget)
{
	LrgWidget *root = lrg_widget_get_root (LRG_WIDGET (self));

	if (widget == NULL || !LRG_IS_CANVAS (root))
		return FALSE;
	lrg_canvas_set_focused_widget (LRG_CANVAS (root), widget);
	lrg_widget_set_state_flags (widget, LRG_WIDGET_STATE_FOCUS_VISIBLE);
	return TRUE;
}

/* The button of a pad (or Enter) on a slider has no use there, and the button beside it
 * cannot be reached with a stick that moves the slider: so it puts the value back. */
static gboolean
lrg_vehicle_setup_view_handle_event (LrgWidget        *widget,
                                     const LrgUIEvent *event)
{
	LrgVehicleSetupView *self = LRG_VEHICLE_SETUP_VIEW (widget);
	const LrgUIEventType type = lrg_ui_event_get_event_type (event);
	const gboolean       back = type == LRG_UI_EVENT_ACTIVATE || (type == LRG_UI_EVENT_KEY_DOWN && lrg_ui_event_get_key (event) == GRL_KEY_BACKSPACE);
	LrgWidget           *target = lrg_ui_event_get_target (event);
	const GrlKey         key = type == LRG_UI_EVENT_KEY_DOWN ? lrg_ui_event_get_key (event) : GRL_KEY_NULL;
	guint                i;

	for (i = 0; back && i < self->n_rows; i++)
		if (target == LRG_WIDGET (self->rows[i].control))
		{
			reset_row (&self->rows[i]);
			return TRUE;
		}
	/* between the tabs and the first row of the open one */
	if (key == GRL_KEY_UP && target == get_first (self))
		return go_to (self, LRG_WIDGET (self->tabs));
	if (key == GRL_KEY_DOWN && target == LRG_WIDGET (self->tabs))
		return go_to (self, get_first (self));
	return LRG_WIDGET_CLASS (lrg_vehicle_setup_view_parent_class)->handle_event (widget, event);
}

static LrgWidget *
new_button (LrgVehicleSetupView *self,
            LrgWidget           *into,
            const gchar         *text,
            GCallback            callback)
{
	LrgWidget *button = LRG_WIDGET (lrg_button_new (text));

	g_signal_connect (button, "clicked", callback, self);
	add (into, button);
	return button;
}

static void
lrg_vehicle_setup_view_constructed (GObject *object)
{
	LrgVehicleSetupView *self = LRG_VEHICLE_SETUP_VIEW (object);
	LrgCustomWidgetFuncs funcs;
	LrgWidget           *left = LRG_WIDGET (lrg_vbox_new ());
	LrgWidget           *buttons = LRG_WIDGET (lrg_hbox_new ());
	LrgWidget           *list = NULL;
	const gchar         *group = NULL;
	guint                i;

	G_OBJECT_CLASS (lrg_vehicle_setup_view_parent_class)->constructed (object);
	g_return_if_fail (LRG_IS_VEHICLE_SETUP (self->setup));

	/* a stick goes to what has its middle nearest, and the middle of the tabs is among the
	 * rows: so neither they nor the lists take part, and go_to () leads to the tabs */
	self->tabs = lrg_tab_view_new ();
	lrg_widget_set_focusable (LRG_WIDGET (self->tabs), FALSE);
	lrg_widget_set_fill_weight (LRG_WIDGET (self->tabs), 1.0f);
	self->n_rows = lrg_vehicle_setup_get_n_items (self->setup);
	self->rows = g_new0 (Row, self->n_rows);
	for (i = 0; i < self->n_rows; i++)
	{
		LrgVehicleSetupItem item;

		(void) lrg_vehicle_setup_get_item (self->setup, i, &item);
		if (g_strcmp0 (item.group, group) != 0)
		{
			LrgScrollBox *scroll = lrg_scroll_box_new ();

			lrg_widget_set_focusable (LRG_WIDGET (scroll), FALSE);
			group = item.group;
			list = LRG_WIDGET (lrg_vbox_new ());
			lrg_container_set_spacing (LRG_CONTAINER (list), 10.0f);
			lrg_container_set_padding (LRG_CONTAINER (list), 14.0f);
			lrg_scroll_box_set_child (scroll, list);
			lrg_tab_view_add_tab (self->tabs, group, LRG_WIDGET (scroll));
			g_object_unref (list);
			g_object_unref (scroll);
		}
		self->rows[i].view = self;
		self->rows[i].item = i;
		add (list, new_row (&self->rows[i], &item));
	}
	lrg_container_set_spacing (LRG_CONTAINER (left), 12.0f);
	add (left, LRG_WIDGET (self->tabs));
	lrg_container_set_spacing (LRG_CONTAINER (buttons), 10.0f);
	self->compare = new_button (self, buttons, "Compare", G_CALLBACK (on_compare));
	self->reset_all = new_button (self, buttons, "Reset all", G_CALLBACK (on_reset_all));
	(void) new_button (self, buttons, "Drive with it", G_CALLBACK (on_apply));
	add (left, buttons);
	lrg_widget_set_fill_weight (left, 1.0f);

	memset (&funcs, 0, sizeof funcs);
	funcs.paint = paint_numbers;
	self->numbers = LRG_WIDGET (lrg_custom_widget_new ());
	lrg_custom_widget_set_funcs (LRG_CUSTOM_WIDGET (self->numbers), &funcs, self, NULL);
	lrg_widget_set_min_size (self->numbers, TABLE_WIDE, 0.0f);

	self->body = LRG_WIDGET (lrg_hbox_new ());
	lrg_container_set_spacing (LRG_CONTAINER (self->body), 28.0f);
	add (self->body, left);
	add (self->body, self->numbers);
	add (LRG_WIDGET (self), self->body);

	self->changed = g_signal_connect (self->setup, "changed", G_CALLBACK (on_setup_changed), self);
	on_setup_changed (self->setup, NULL, self);
}

/* ==========================================================================
 * What programs ask
 * ========================================================================== */

LrgVehicleSetupView *
lrg_vehicle_setup_view_new (LrgVehicleSetup *setup)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP (setup), NULL);

	return g_object_new (LRG_TYPE_VEHICLE_SETUP_VIEW, "setup", setup, NULL);
}

LrgVehicleSetup *
lrg_vehicle_setup_view_get_setup (LrgVehicleSetupView *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP_VIEW (self), NULL);

	return self->setup;
}

LrgWidget *
lrg_vehicle_setup_view_get_control (LrgVehicleSetupView *self,
                                    const gchar         *name)
{
	gint i;

	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP_VIEW (self), NULL);
	g_return_val_if_fail (name != NULL, NULL);

	i = lrg_vehicle_setup_find (self->setup, name);
	return i >= 0 ? LRG_WIDGET (self->rows[i].control) : NULL;
}

gboolean
lrg_vehicle_setup_view_show (LrgVehicleSetupView *self,
                             const gchar         *group)
{
	guint i;

	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP_VIEW (self), FALSE);
	g_return_val_if_fail (group != NULL, FALSE);

	for (i = 0; i < lrg_tab_view_get_tab_count (self->tabs); i++)
		if (g_str_equal (lrg_tab_view_get_tab_label (self->tabs, i), group))
		{
			lrg_tab_view_set_active_tab (self->tabs, i);
			return TRUE;
		}
	return FALSE;
}

void
lrg_vehicle_setup_view_set_bench (LrgVehicleSetupView        *self,
                                  const LrgVehicleBenchSetup *bench)
{
	g_return_if_fail (LRG_IS_VEHICLE_SETUP_VIEW (self));
	g_return_if_fail (bench != NULL);

	self->bench_setup = *bench;
}

gboolean
lrg_vehicle_setup_view_is_comparing (LrgVehicleSetupView *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP_VIEW (self), FALSE);

	return self->running[0] != NULL;
}

gboolean
lrg_vehicle_setup_view_is_current (LrgVehicleSetupView *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP_VIEW (self), FALSE);

	return self->done[0] != NULL && !self->old;
}

gboolean
lrg_vehicle_setup_view_get_result (LrgVehicleSetupView   *self,
                                   gboolean               with_setup,
                                   LrgVehicleBenchResult *out)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_SETUP_VIEW (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	memset (out, 0, sizeof *out);
	if (self->done[0] == NULL)
		return FALSE;
	lrg_vehicle_bench_get_result (self->done[with_setup ? 1 : 0], out);
	return TRUE;
}

/* ==========================================================================
 * The class
 * ========================================================================== */

static void
lrg_vehicle_setup_view_get_property (GObject    *object,
                                     guint       id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
	switch (id)
	{
	case PROP_SETUP:
		g_value_set_object (value, LRG_VEHICLE_SETUP_VIEW (object)->setup);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_vehicle_setup_view_set_property (GObject      *object,
                                     guint         id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
	switch (id)
	{
	case PROP_SETUP:
		LRG_VEHICLE_SETUP_VIEW (object)->setup = g_value_dup_object (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

/* Somebody may keep one of the widgets, so nothing of them calls back from here on. */
static void
lrg_vehicle_setup_view_dispose (GObject *object)
{
	LrgVehicleSetupView *self = LRG_VEHICLE_SETUP_VIEW (object);
	guint                i;

	if (self->setup != NULL)
		g_clear_signal_handler (&self->changed, self->setup);
	for (i = 0; i < self->n_rows; i++)
	{
		(void) g_signal_handlers_disconnect_by_data (self->rows[i].control, &self->rows[i]);
		(void) g_signal_handlers_disconnect_by_data (self->rows[i].reset, &self->rows[i]);
	}
	self->n_rows = 0;
	if (self->numbers != NULL)
		lrg_custom_widget_set_funcs (LRG_CUSTOM_WIDGET (self->numbers), NULL, NULL, NULL);
	self->numbers = NULL;
	self->body = NULL;
	stop (self);
	for (i = 0; i < N_RUNS; i++)
		g_clear_object (&self->done[i]);
	G_OBJECT_CLASS (lrg_vehicle_setup_view_parent_class)->dispose (object);
}

static void
lrg_vehicle_setup_view_finalize (GObject *object)
{
	LrgVehicleSetupView *self = LRG_VEHICLE_SETUP_VIEW (object);

	g_clear_object (&self->setup);
	g_free (self->rows);
	g_free (self->trouble);
	G_OBJECT_CLASS (lrg_vehicle_setup_view_parent_class)->finalize (object);
}

static void
lrg_vehicle_setup_view_class_init (LrgVehicleSetupViewClass *klass)
{
	GObjectClass   *object_class = G_OBJECT_CLASS (klass);
	LrgWidgetClass *widget_class = LRG_WIDGET_CLASS (klass);

	object_class->constructed = lrg_vehicle_setup_view_constructed;
	object_class->get_property = lrg_vehicle_setup_view_get_property;
	object_class->set_property = lrg_vehicle_setup_view_set_property;
	object_class->dispose = lrg_vehicle_setup_view_dispose;
	object_class->finalize = lrg_vehicle_setup_view_finalize;
	widget_class->measure = lrg_vehicle_setup_view_measure;
	widget_class->step = lrg_vehicle_setup_view_step;
	widget_class->handle_event = lrg_vehicle_setup_view_handle_event;
	LRG_CONTAINER_CLASS (klass)->layout_children = lrg_vehicle_setup_view_layout_children;

	/**
	 * LrgVehicleSetupView:setup:
	 *
	 * What it shows and changes.
	 *
	 * Since: 0.50
	 */
	properties[PROP_SETUP] = g_param_spec_object ("setup", "Setup", "What it shows and changes", LRG_TYPE_VEHICLE_SETUP,
	                                              G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgVehicleSetupView::apply:
	 * @self: an #LrgVehicleSetupView
	 *
	 * Somebody wants to drive with the setup: time for
	 * lrg_motor_vehicle_component_set_setup().
	 *
	 * Since: 0.50
	 */
	apply_signal = g_signal_new ("apply", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_vehicle_setup_view_init (LrgVehicleSetupView *self)
{
	lrg_vehicle_bench_setup_init (&self->bench_setup);
	lrg_container_set_padding (LRG_CONTAINER (self), 16.0f);
}
