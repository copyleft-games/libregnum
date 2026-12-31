/* lrg-editor-foot-panel.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 *   +------------------------------------------------------------------+
 *   | [Bare] [Tennis] [Boot] [Dress] [Rubber] [Snowshoe] [Crampon]     |
 *   +----------+-------------------------------------------------------+
 *   |  _/\_    | Ground       Sinks   Holds   Walk    Sneak   Effort   |
 *   | |::::|   | Asphalt              0.86    42 dB   20 dB   330 W    |
 *   | |::::|   | Mud          5 mm    0.15    48 dB   38 dB   470 W    |
 *   |  \__/    | ...                                                   |
 *   +----------+-------------------------------------------------------+
 *   | ! what will not work, or what the feet do while the level plays  |
 *   +------------------------------------------------------------------+
 */

#include "config.h"

#include <math.h>
#include <string.h>

#define LRG_EDITOR_PANEL_INTERNAL
#include "lrg-editor-foot-panel.h"
#include "lrg-editor-app-private.h"
#include "../lrg-editor-air-private.h"
#include "../lrg-editor-foot-private.h"
#include "lrg-editor-console-panel.h"
#include "../../ui/lrg-custom-widget.h"
#include "../../ui/lrg-hbox.h"
#include "../../ui/lrg-label.h"
#include "../../ui/lrg-table.h"
#include "../../world3d/lrg-entity3d.h"
#include "../../world3d/lrg-world3d.h"

#define N_KINDS (7u)
#define COLUMNS (6u)
#define SOLE    (112.0f)        /* of the panel that the sole takes */
#define MIN_TABLE_H (76.0f)

/* A line of the table. */
#define TYPE_FOOT_ROW (foot_row_get_type ())
G_DECLARE_FINAL_TYPE (FootRow, foot_row, EDITOR, FOOT_ROW, GObject)

struct _FootRow
{
	GObject  parent_instance;
	gchar   *cells[COLUMNS];
};

G_DEFINE_FINAL_TYPE (FootRow, foot_row, G_TYPE_OBJECT)

static void
foot_row_finalize (GObject *object)
{
	guint i;

	for (i = 0; i < COLUMNS; i++)
		g_free (EDITOR_FOOT_ROW (object)->cells[i]);
	G_OBJECT_CLASS (foot_row_parent_class)->finalize (object);
}

static void
foot_row_class_init (FootRowClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = foot_row_finalize;
}

static void
foot_row_init (FootRow *self)
{
	(void) self;
}

struct _LrgEditorFootPanel
{
	LrgContainer  parent_instance;

	LrgEditorApp *app;            /* weak */
	LrgEditor    *editor;         /* weak: whose "changed" we hear */
	gulong        hears;
	gboolean      stale;
	gchar        *shown;          /* GUID of the node */
	LrgFootwear  *shoe;           /* NULL when it cannot be read */
	GListStore   *rows;           /* FootRow */
	gfloat        looks;          /* s until the level that plays is asked again */
	gboolean      played;

	LrgWidget    *bar;
	LrgWidget    *chips[N_KINDS];
	LrgWidget    *sole;
	LrgTable     *table;
	LrgLabel     *footer;
};

G_DEFINE_FINAL_TYPE (LrgEditorFootPanel, lrg_editor_foot_panel, LRG_TYPE_CONTAINER)

static LrgEditor *
editor_of (LrgEditorFootPanel *self)
{
	return self->app != NULL ? lrg_editor_app_get_editor (self->app) : NULL;
}

/* who is meant: the selected node, or who it belongs to */
static LrgNode *
current (LrgEditorFootPanel *self)
{
	LrgEditor *editor = editor_of (self);
	LrgNode   *node = editor != NULL ? lrg_editor_selection_get_primary (lrg_editor_get_selection (editor)) : NULL;
	LrgNode   *walks = editor_foot_of (node);

	return walks != NULL ? walks : node;
}

/* ==========================================================================
 * What it shows
 * ========================================================================== */

static void
add_row (LrgEditorFootPanel   *self,
         const EditorFootLine *line)
{
	g_autoptr(FootRow) row = g_object_new (TYPE_FOOT_ROW, NULL);

	row->cells[0] = g_strdup (line->ground);
	if (isfinite (line->sinks))
		row->cells[1] = g_strdup_printf (line->sinks < 0.01 ? "%.1f mm" : "%.0f mm", 1e3 * line->sinks);
	row->cells[2] = g_strdup_printf ("%.2f", line->holds);
	row->cells[3] = g_strdup_printf ("%.0f dB", line->walk);
	row->cells[4] = g_strdup_printf ("%.0f dB", line->sneak);
	row->cells[5] = g_strdup_printf ("%.0f W", line->power);
	g_list_store_append (self->rows, row);
}

/* the feet in the level that plays; NULL when they do not */
static gchar *
describe_playing (LrgEditorFootPanel *self,
                  LrgNode            *node)
{
	LrgWorld3D         *world = self->app != NULL && self->app->play != NULL && lrg_editor_play_session_is_playing (self->app->play)
	                              ? lrg_editor_play_session_get_world3d (self->app->play) : NULL;
	LrgEntity3D        *entity = world != NULL && node != NULL ? lrg_world3d_find_by_guid (world, lrg_node_get_guid (node)) : NULL;
	LrgComponent       *walker = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_WALKER_COMPONENT) : NULL;
	LrgStride          *stride = walker != NULL ? lrg_walker_component_get_stride (LRG_WALKER_COMPONENT (walker)) : NULL;
	GString            *text;
	LrgStrideReading    now;
	guint               side;

	if (stride == NULL)
		return NULL;
	lrg_stride_read (stride, &now);
	text = g_string_new (NULL);
	g_string_append_printf (text, "%.2f m/s, stride %.2f m%s, %u slips%s", now.speed, now.stride, now.runs ? ", running" : "", now.slips, now.falls ? ", fallen" : "");
	if (now.gives < 0.99)
		g_string_append_printf (text, ", the ground gives back %.0f %%", 100.0 * now.gives);
	for (side = 0; side < 2u; side++)
	{
		LrgStrideFoot foot;
		LrgSoleState  sole;

		(void) lrg_stride_get_foot (stride, side, &foot);
		(void) lrg_stride_get_sole (stride, side, &sole);
		g_string_append_printf (text, "\n%s: ", side == 0 ? "Left" : "Right");
		if (foot.down)
			g_string_append_printf (text, "%.0f N down, %.0f of %.0f N along, %.0f mm in", foot.load, hypot (foot.push[0], foot.push[1]), foot.holds, 1e3 * foot.sunk);
		else
			g_string_append (text, "in the air");
		if (sole.packed > 0.02 || sole.mud > 0.02 || sole.water > 0.02)
			g_string_append_printf (text, "; tread %.0f %% full, mud %.0f %%, wet %.0f %%", 100.0 * sole.packed, 100.0 * sole.mud, 100.0 * sole.water);
	}
	if (lrg_walker_component_get_effort (LRG_WALKER_COMPONENT (walker)) != NULL)
	{
		LrgEffortReading tired;

		lrg_effort_read (lrg_walker_component_get_effort (LRG_WALKER_COMPONENT (walker)), &tired);
		g_string_append_printf (text, "\n%.0f W, pulse %.0f, %.0f %% of the breath left", tired.power, tired.pulse, 100.0 * tired.reserve);
	}
	return g_string_free (text, FALSE);
}

static void
say (LrgEditorFootPanel *self,
     LrgNode            *node)
{
	g_autofree gchar *text = describe_playing (self, node);

	self->played = text != NULL;
	if (text == NULL && editor_foot_of (node) == NULL)
		text = g_strdup (node != NULL && lrg_node_get_parent (node) != NULL ? "No walker3d yet: choose footwear, and it gets feet." : "Select somebody who walks, or who shall.");
	else if (text == NULL)
	{
		const gchar      *dir = lrg_editor_app_get_project_dir (self->app);
		g_autoptr(GArray) findings = editor_foot_check (editor_of (self), dir, node);
		GString          *all = g_string_new (NULL);
		guint             i;

		for (i = 0; i < findings->len; i++)
		{
			const EditorVehicleFinding *finding = &g_array_index (findings, EditorVehicleFinding, i);

			g_string_append_printf (all, "%s%s%s", i > 0 ? "\n" : "", finding->weight == EDITOR_VEHICLE_INFO ? "" : "! ", finding->text);
		}
		if (all->len == 0)
			g_string_append (all, "Nothing is wrong. Play the level to see what the feet do.");
		text = g_string_free (all, FALSE);
	}
	if (g_strcmp0 (lrg_label_get_text (self->footer), text) == 0)
		return;
	lrg_label_set_text (self->footer, text);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

static void
look (LrgEditorFootPanel *self)
{
	LrgNode          *node = current (self);
	LrgComponentDesc *desc = node != NULL ? editor_foot_desc (node, NULL) : NULL;
	const gchar      *wears = desc != NULL ? editor_air_word (desc, "footwear", "") : NULL;
	GEnumClass       *kinds = g_type_class_ref (LRG_TYPE_FOOTWEAR_KIND);
	guint             i;

	g_clear_object (&self->shoe);
	g_list_store_remove_all (self->rows);
	for (i = 0; i < N_KINDS; i++)
	{
		const gchar *nick = kinds->values[i].value_nick;

		editor_chip_set_checked (self->chips[i], wears != NULL && g_str_equal (*wears != '\0' ? wears : "bare", nick));
		lrg_widget_set_enabled (self->chips[i], node != NULL && lrg_node_get_parent (node) != NULL);
	}
	g_type_class_unref (kinds);
	if (desc != NULL)
		self->shoe = editor_foot_load (lrg_editor_app_get_project_dir (self->app), wears, NULL);
	if (self->shoe != NULL)
	{
		g_autoptr(GArray) lines = editor_foot_table (self->shoe, editor_air_number (desc, "mass"));

		for (i = 0; i < lines->len; i++)
			add_row (self, &g_array_index (lines, EditorFootLine, i));
	}
	say (self, node);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

/* ==========================================================================
 * The sole
 * ========================================================================== */

static void
paint_sole (LrgCustomWidget *widget,
            LrgPaintList    *list,
            gfloat           x,
            gfloat           y,
            gfloat           width,
            gfloat           height,
            gpointer         user_data)
{
	LrgEditorFootPanel *self = user_data;
	LrgTheme           *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	GrlColor            back = *lrg_theme_get_color (theme, LRG_THEME_COLOR_TRACK);
	const GrlColor     *ink = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT);
	LrgFootwearSpec     spec;
	gdouble             each;
	gint                rows, i, k;

	back.a = (guint8) (back.a / 2);
	lrg_paint_list_rect (list, x, y, width, height, lrg_theme_get_metric (theme, LRG_THEME_METRIC_CORNER_RADIUS), &back);
	if (self->shoe == NULL)
		return;
	lrg_footwear_get_spec (self->shoe, &spec);
	/* m for a square of 2 units, so that all of it is seen */
	each = 2.0 * MAX (spec.length / MAX (height - 12.0f, 8.0f), 1.25 * MAX (spec.width, spec.heel_width) / MAX (width - 12.0f, 8.0f));
	rows = (gint) ceil (0.5 * spec.length / each) + 1;
	for (k = -rows; k <= rows; k++)
	{
		/* squares of one shade beside each other are one */
		gint from = 0, shade = -1;

		for (i = -rows; i <= rows + 1; i++)
		{
			gdouble high;
			gint    is = -1;

			if (i <= rows && lrg_footwear_get_profile (self->shoe, NULL, -k * each, i * each, &high))
				is = high < 0.0012 ? 0 : high < 0.005 ? 1 : 2;
			if (is == shade)
				continue;
			if (shade >= 0)
			{
				GrlColor color = *ink;

				color.a = (guint8) (color.a * (shade == 0 ? 0.95f : shade == 1 ? 0.5f : 0.28f));
				lrg_paint_list_rect (list, x + 0.5f * width + 2.0f * (gfloat) from - 1.0f, y + 0.5f * height + 2.0f * (gfloat) k - 1.0f, 2.0f * (gfloat) (i - from), 2.0f, 0.0f, &color);
			}
			from = i;
			shade = is;
		}
	}
}

/* ==========================================================================
 * Widget
 * ========================================================================== */

static void
on_chip (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorFootPanel *self = user_data;
	GEnumClass         *kinds = g_type_class_ref (LRG_TYPE_FOOTWEAR_KIND);
	g_autoptr(GError)   error = NULL;
	guint               i;

	for (i = 0; i < N_KINDS; i++)
		if (self->chips[i] == chip && !lrg_editor_foot_panel_wear (self, kinds->values[i].value_nick, &error) && self->app != NULL)
			editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "%s", error->message);
	g_type_class_unref (kinds);
}

static void
on_changed (LrgEditorFootPanel *self)
{
	self->stale = TRUE;
}

static void
follow (LrgEditorFootPanel *self,
        gfloat              delta)
{
	LrgEditor   *editor = editor_of (self);
	LrgNode     *node = current (self);
	const gchar *guid = node != NULL ? lrg_node_get_guid (node) : NULL;

	if (editor != self->editor)
	{
		if (self->editor != NULL)
			g_signal_handler_disconnect (self->editor, self->hears);
		g_set_weak_pointer (&self->editor, editor);
		if (editor != NULL)
			self->hears = g_signal_connect_object (editor, "changed", G_CALLBACK (on_changed), self, G_CONNECT_SWAPPED);
		self->stale = TRUE;
	}
	if (self->stale || g_strcmp0 (guid, self->shown) != 0)
	{
		self->stale = FALSE;
		g_set_str (&self->shown, guid);
		look (self);
		return;
	}
	/* four times a second is as fast as one reads */
	self->looks -= delta;
	if (self->looks > 0.0f || (!self->played && (self->app == NULL || self->app->play == NULL)))
		return;
	self->looks = 0.25f;
	say (self, node);
}

static gboolean
lrg_editor_foot_panel_step (LrgWidget *widget,
                            gfloat     delta)
{
	if (lrg_widget_get_width (widget) > 0.0f && lrg_widget_get_height (widget) > 0.0f)
		follow (LRG_EDITOR_FOOT_PANEL (widget), delta);
	return FALSE;
}

static void
lrg_editor_foot_panel_layout_children (LrgContainer *container)
{
	LrgEditorFootPanel *self = LRG_EDITOR_FOOT_PANEL (container);
	const gfloat        pad = 8.0f;
	const gfloat        gap = 6.0f;
	const gfloat        inner = MAX (0.0f, lrg_widget_get_width (LRG_WIDGET (self)) - 2.0f * pad);
	gfloat              bottom = lrg_widget_get_height (LRG_WIDGET (self)) - pad;
	gfloat              y = pad;
	gfloat              pw, ph;
	gboolean            room, wide;

	/* children are added one by one in init(): the footer is the last */
	if (self->footer == NULL)
		return;
	editor_panel_fit_toolbar (self->bar, inner);
	lrg_widget_get_preferred_size (self->bar, &pw, &ph);
	lrg_widget_place_in_slot (self->bar, pad, y, inner, ph);
	y += ph + gap;
	lrg_widget_get_preferred_size (LRG_WIDGET (self->footer), &pw, &ph);
	/* in a low panel the table comes first */
	room = bottom - y - ph - gap >= MIN_TABLE_H;
	lrg_widget_set_visible (LRG_WIDGET (self->footer), room);
	if (room)
	{
		lrg_widget_place_in_slot (LRG_WIDGET (self->footer), pad, bottom - ph, inner, ph);
		bottom -= ph + gap;
	}
	/* and in a narrow one there is no picture */
	wide = inner > 3.0f * SOLE;
	lrg_widget_set_visible (self->sole, wide);
	if (wide)
		lrg_widget_place_in_slot (self->sole, pad, y, SOLE, MAX (0.0f, bottom - y));
	lrg_widget_place_in_slot (LRG_WIDGET (self->table), pad + (wide ? SOLE + gap : 0.0f), y, inner - (wide ? SOLE + gap : 0.0f), MAX (0.0f, bottom - y));
}

static void
lrg_editor_foot_panel_dispose (GObject *object)
{
	LrgEditorFootPanel *self = LRG_EDITOR_FOOT_PANEL (object);

	if (self->editor != NULL)
		g_signal_handler_disconnect (self->editor, self->hears);
	g_clear_weak_pointer (&self->editor);
	g_clear_weak_pointer (&self->app);
	g_clear_object (&self->rows);
	g_clear_object (&self->shoe);
	G_OBJECT_CLASS (lrg_editor_foot_panel_parent_class)->dispose (object);
}

static void
lrg_editor_foot_panel_finalize (GObject *object)
{
	g_free (LRG_EDITOR_FOOT_PANEL (object)->shown);
	G_OBJECT_CLASS (lrg_editor_foot_panel_parent_class)->finalize (object);
}

static void
lrg_editor_foot_panel_class_init (LrgEditorFootPanelClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_editor_foot_panel_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_editor_foot_panel_finalize;
	LRG_WIDGET_CLASS (klass)->step = lrg_editor_foot_panel_step;
	LRG_CONTAINER_CLASS (klass)->layout_children = lrg_editor_foot_panel_layout_children;
}

static void
add_to (LrgContainer *box,
        LrgWidget    *child)
{
	lrg_container_add_child (box, child);
	g_object_unref (child);
}

static gchar *
cell (LrgTable  *table,
      LrgWidget *widget,
      GObject   *item,
      guint      position,
      gpointer   user_data)
{
	(void) table;
	(void) widget;
	(void) position;
	return g_strdup (EDITOR_FOOT_ROW (item)->cells[GPOINTER_TO_UINT (user_data)]);
}

static void
lrg_editor_foot_panel_init (LrgEditorFootPanel *self)
{
	static const gchar *const  labels[N_KINDS] = { "Bare", "Tennis", "Boot", "Dress", "Rubber", "Snowshoe", "Crampon" };
	static const gchar *const  titles[COLUMNS] = { "Ground", "Sinks", "Holds", "Walk", "Sneak", "Effort" };
	static const gfloat        widths[COLUMNS] = { 170.0f, 76.0f, 70.0f, 70.0f, 70.0f, 76.0f };
	const LrgCustomWidgetFuncs funcs = { .paint = paint_sole };
	GEnumClass                *kinds = g_type_class_ref (LRG_TYPE_FOOTWEAR_KIND);
	LrgContainer              *c = LRG_CONTAINER (self);
	LrgLabel                  *footer;
	guint                      i;

	self->rows = g_list_store_new (TYPE_FOOT_ROW);
	self->stale = TRUE;
	lrg_widget_set_name (LRG_WIDGET (self), "foot-panel");
	self->bar = LRG_WIDGET (lrg_hbox_new ());
	lrg_widget_set_name (self->bar, "foot-wear");
	lrg_container_set_spacing (LRG_CONTAINER (self->bar), 6.0f);
	for (i = 0; i < N_KINDS; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("foot-wear-%s", kinds->values[i].value_nick);

		self->chips[i] = editor_chip_new (name, LRG_ICON_NONE, labels[i], on_chip, self);
		add_to (LRG_CONTAINER (self->bar), self->chips[i]);
	}
	g_type_class_unref (kinds);
	add_to (c, self->bar);
	self->sole = LRG_WIDGET (lrg_custom_widget_new ());
	lrg_widget_set_name (self->sole, "foot-sole");
	lrg_custom_widget_set_funcs (LRG_CUSTOM_WIDGET (self->sole), &funcs, self, NULL);
	add_to (c, self->sole);
	self->table = lrg_table_new ();
	lrg_widget_set_name (LRG_WIDGET (self->table), "foot-grounds");
	lrg_table_set_selection_mode (self->table, LRG_SELECTION_MODE_NONE);
	for (i = 0; i < COLUMNS; i++)
		lrg_table_add_column (self->table, titles[i], cell, GUINT_TO_POINTER (i), NULL, widths[i],
		                      i == 0 ? LRG_TABLE_COLUMN_RESIZABLE | LRG_TABLE_COLUMN_EXPAND : LRG_TABLE_COLUMN_RESIZABLE);
	lrg_table_set_model (self->table, G_LIST_MODEL (self->rows));
	add_to (c, LRG_WIDGET (self->table));
	footer = lrg_label_new ("");
	lrg_widget_set_name (LRG_WIDGET (footer), "foot-advice");
	lrg_widget_add_class (LRG_WIDGET (footer), "dim-label");
	add_to (c, LRG_WIDGET (footer));
	self->footer = footer;
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

static void
a_show (gpointer data)
{
	editor_app_show_panel (LRG_EDITOR_APP (data), LRG_EDITOR_FOOT_PANEL_ID);
}

LrgEditorFootPanel *
lrg_editor_foot_panel_new (LrgEditorApp *app)
{
	LrgEditorFootPanel *self;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);
	self = g_object_new (LRG_TYPE_EDITOR_FOOT_PANEL, NULL);
	g_set_weak_pointer (&self->app, app);
	lrg_editor_actions_add (lrg_editor_app_get_actions (app), "foot.show-panel", "On Foot Panel", "People", NULL, a_show, NULL, NULL, app);
	return self;
}

gboolean
lrg_editor_foot_panel_wear (LrgEditorFootPanel  *self,
                            const gchar         *footwear,
                            GError             **error)
{
	g_autoptr(LrgFootwear) shoe = NULL;

	g_return_val_if_fail (LRG_IS_EDITOR_FOOT_PANEL (self), FALSE);
	g_return_val_if_fail (footwear != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	shoe = self->app != NULL ? editor_foot_load (lrg_editor_app_get_project_dir (self->app), footwear, error) : NULL;
	if (shoe == NULL || !editor_foot_put_on (editor_of (self), current (self), footwear, error))
		return FALSE;
	self->stale = TRUE;
	return TRUE;
}

const gchar *
lrg_editor_foot_panel_get_advice (LrgEditorFootPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_FOOT_PANEL (self), NULL);
	follow (self, 1.0f);
	return lrg_label_get_text (self->footer);
}
