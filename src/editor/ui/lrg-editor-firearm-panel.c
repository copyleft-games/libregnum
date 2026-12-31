/* lrg-editor-firearm-panel.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 *   +------------------------------------------------------------------+
 *   | [1911] [9 mm] [.357] [5.56] ...           [Fire 10] [Targets]    |
 *   +----------+-------------------------------------------------------+
 *   | pressure | Distance   Time     Speed     Energy   High    Wind   |
 *   |   /\___  | 25 m       0.10 s   249 m/s   461 J    0 cm    1 cm   |
 *   |  target  | ...                                                   |
 *   |   . :.   |                                                       |
 *   +----------+-------------------------------------------------------+
 *   | the last series, what will not work, or what it does in the play |
 *   +------------------------------------------------------------------+
 */

#include "config.h"

#include <math.h>
#include <string.h>

#define LRG_EDITOR_PANEL_INTERNAL
#include "lrg-editor-firearm-panel.h"
#include "lrg-editor-app-private.h"
#include "../lrg-editor-air-private.h"
#include "../lrg-editor-firearm-private.h"
#include "lrg-editor-console-panel.h"
#include "../../ui/lrg-custom-widget.h"
#include "../../ui/lrg-hbox.h"
#include "../../ui/lrg-label.h"
#include "../../ui/lrg-table.h"
#include "../../world3d/lrg-entity3d.h"
#include "../../world3d/lrg-world3d.h"

#define MOST_KINDS (12u)
#define COLUMNS (6u)
#define SOLE    (150.0f)        /* of the panel that curve and target take */
#define SERIES  (10u)
#define MIN_TABLE_H (76.0f)

/* A line of the table. */
#define TYPE_FIREARM_ROW (firearm_row_get_type ())
G_DECLARE_FINAL_TYPE (FirearmRow, firearm_row, EDITOR, FIREARM_ROW, GObject)

struct _FirearmRow
{
	GObject  parent_instance;
	gchar   *cells[COLUMNS];
};

G_DEFINE_FINAL_TYPE (FirearmRow, firearm_row, G_TYPE_OBJECT)

static void
firearm_row_finalize (GObject *object)
{
	guint i;

	for (i = 0; i < COLUMNS; i++)
		g_free (EDITOR_FIREARM_ROW (object)->cells[i]);
	G_OBJECT_CLASS (firearm_row_parent_class)->finalize (object);
}

static void
firearm_row_class_init (FirearmRowClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = firearm_row_finalize;
}

static void
firearm_row_init (FirearmRow *self)
{
	(void) self;
}

struct _LrgEditorFirearmPanel
{
	LrgContainer  parent_instance;

	LrgEditorApp *app;            /* weak */
	LrgEditor    *editor;         /* weak: whose "changed" we hear */
	gulong        hears;
	gboolean      stale;
	gchar        *shown;          /* GUID of the node */
	LrgFirearm   *firearm;        /* NULL when it cannot be read */
	GArray       *curve;          /* LrgInteriorPoint; NULL without one */
	GArray       *hits;           /* EditorFirearmHit of the last series, or NULL */
	gdouble       distance;       /* m of it */
	gchar        *told;           /* what came of it */
	GListStore   *rows;           /* FirearmRow */
	gfloat        looks;          /* s until the level that plays is asked again */
	gboolean      played;

	LrgWidget    *bar;
	GStrv         names;
	LrgWidget    *chips[MOST_KINDS];
	guint         n_kinds;
	LrgWidget    *fire;
	LrgWidget    *against;        /* flight, or what it goes through */
	gboolean      strikes;
	LrgWidget    *sole;
	LrgTable     *table;
	LrgTable     *targets;
	GListStore   *struck;         /* FirearmRow */
	LrgLabel     *footer;
};

G_DEFINE_FINAL_TYPE (LrgEditorFirearmPanel, lrg_editor_firearm_panel, LRG_TYPE_CONTAINER)

static LrgEditor *
editor_of (LrgEditorFirearmPanel *self)
{
	return self->app != NULL ? lrg_editor_app_get_editor (self->app) : NULL;
}

/* what is meant: the selected node, or the gun that it belongs to */
static LrgNode *
current (LrgEditorFirearmPanel *self)
{
	LrgEditor *editor = editor_of (self);
	LrgNode   *node = editor != NULL ? lrg_editor_selection_get_primary (lrg_editor_get_selection (editor)) : NULL;
	LrgNode   *gun = editor_firearm_of (node);

	return gun != NULL ? gun : node;
}

/* ==========================================================================
 * What it shows
 * ========================================================================== */

static void
add_row (LrgEditorFirearmPanel   *self,
         const EditorFirearmLine *line)
{
	g_autoptr(FirearmRow) row = g_object_new (TYPE_FIREARM_ROW, NULL);

	row->cells[0] = line->distance > 0.0 ? g_strdup_printf ("%.0f m", line->distance) : g_strdup ("Muzzle");
	row->cells[1] = g_strdup_printf ("%.2f s", line->time);
	row->cells[2] = g_strdup_printf ("%.0f m/s", line->speed);
	row->cells[3] = g_strdup_printf ("%.0f J", line->energy);
	row->cells[4] = g_strdup_printf ("%+.1f cm", 1e2 * line->high);
	row->cells[5] = g_strdup_printf ("%.1f cm", 1e2 * line->drifts);
	g_list_store_append (self->rows, row);
}

/* what it goes through at 25 m */
static void
look_at_targets (LrgEditorFirearmPanel *self,
                 LrgComponentDesc      *desc)
{
	g_autoptr(LrgFirearm) loaded = NULL;
	g_autoptr(GArray)     all = NULL;
	gdouble               speed = 0.0;
	guint                 i;

	g_list_store_remove_all (self->struck);
	if (!self->strikes || self->firearm == NULL)
		return;
	loaded = editor_firearm_with (self->firearm, desc != NULL ? editor_air_word (desc, "cartridge", "") : NULL, NULL);
	all = editor_firearm_strike (loaded != NULL ? loaded : self->firearm, 25.0, NULL, &speed, NULL);
	for (i = 0; all != NULL && i < all->len; i++)
	{
		const EditorFirearmTarget *one = &g_array_index (all, EditorFirearmTarget, i);
		g_autoptr(FirearmRow)      row = g_object_new (TYPE_FIREARM_ROW, NULL);

		row->cells[0] = g_strdup (one->made_of);
		row->cells[1] = g_strdup (one->through ? "through" : "holds");
		row->cells[2] = one->depth < 5e-4 ? g_strdup ("") : one->depth >= 0.1 ? g_strdup_printf ("%.0f cm", 1e2 * one->depth) : g_strdup_printf ("%.0f mm", 1e3 * one->depth);
		row->cells[3] = one->through ? g_strdup_printf ("%.0f m/s", one->speed) : g_strdup ("");
		row->cells[4] = one->dent > 0.0 ? g_strdup_printf ("%.0f mm", 1e3 * one->dent) : g_strdup ("");
		row->cells[5] = g_strdup (one->broken > 0.5 ? "broken" : one->bare ? "alone" : "");
		g_list_store_append (self->struck, row);
	}
}

/* the gun in the level that plays; NULL when there is none */
static gchar *
describe_playing (LrgEditorFirearmPanel *self,
                  LrgNode               *node)
{
	LrgWorld3D          *world = self->app != NULL && self->app->play != NULL && lrg_editor_play_session_is_playing (self->app->play)
	                               ? lrg_editor_play_session_get_world3d (self->app->play) : NULL;
	LrgEntity3D         *entity = world != NULL && node != NULL ? lrg_world3d_find_by_guid (world, lrg_node_get_guid (node)) : NULL;
	LrgComponent        *found = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_FIREARM_COMPONENT) : NULL;
	LrgFirearmComponent *gun = found != NULL ? LRG_FIREARM_COMPONENT (found) : NULL;
	LrgAction           *action = gun != NULL ? lrg_firearm_component_get_action (gun) : NULL;
	LrgActionReading     now;
	LrgBarrelHeat        heat;
	LrgFirearmDirt       dirt;
	GEnumClass          *jams;
	gchar               *text;

	if (action == NULL)
		return NULL;
	lrg_action_read (action, &now);
	lrg_firearm_component_get_heat (gun, &heat);
	lrg_firearm_component_get_dirt (gun, &dirt);
	jams = g_type_class_ref (LRG_TYPE_ACTION_JAM);
	text = g_strdup_printf ("%u in the magazine, %s%s%s\nSlide %.0f mm back%s, barrel %.0f °C, soot %.1f g, sand %.1f g, %u bullets in the air", now.left,
	                        now.loaded ? now.spent ? "an empty case in the chamber" : "one in the chamber" : "the chamber is empty",
	                        now.jam != LRG_ACTION_JAM_NONE ? ", jammed: " : "", now.jam != LRG_ACTION_JAM_NONE ? g_enum_get_value (jams, (gint) now.jam)->value_nick : "",
	                        1e3 * now.slide, now.held_open ? " and held open" : "", heat.kelvin[LRG_BARREL_LAYERS - 1] - 273.15, 1e3 * dirt.carbon, 1e3 * dirt.sand,
	                        lrg_firearm_component_get_n_flying (gun));
	g_type_class_unref (jams);
	return text;
}

static void
say (LrgEditorFirearmPanel *self,
     LrgNode            *node)
{
	g_autofree gchar *text = describe_playing (self, node);

	self->played = text != NULL;
	if (text == NULL && editor_firearm_of (node) == NULL)
		text = g_strdup (node != NULL && lrg_node_get_parent (node) != NULL ? "No firearm3d yet: choose a gun, and the node becomes one." : "Select a gun, or a node that shall be one.");
	else if (text == NULL && self->told != NULL)
		text = g_strdup (self->told);
	else if (text == NULL)
	{
		const gchar      *dir = lrg_editor_app_get_project_dir (self->app);
		g_autoptr(GArray) findings = editor_firearm_check (editor_of (self), dir, node);
		GString          *all = g_string_new (NULL);
		guint             i;

		for (i = 0; i < findings->len; i++)
		{
			const EditorVehicleFinding *finding = &g_array_index (findings, EditorVehicleFinding, i);

			g_string_append_printf (all, "%s%s%s", i > 0 ? "\n" : "", finding->weight == EDITOR_VEHICLE_INFO ? "" : "! ", finding->text);
		}
		if (all->len == 0)
			g_string_append (all, "Nothing is wrong. Click the target to fire ten at it.");
		text = g_string_free (all, FALSE);
	}
	if (g_strcmp0 (lrg_label_get_text (self->footer), text) == 0)
		return;
	lrg_label_set_text (self->footer, text);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

static void
forget_series (LrgEditorFirearmPanel *self)
{
	g_clear_pointer (&self->hits, g_array_unref);
	g_clear_pointer (&self->told, g_free);
}

static void
look (LrgEditorFirearmPanel *self)
{
	LrgNode          *node = current (self);
	LrgComponentDesc *desc = node != NULL ? editor_firearm_desc (node, NULL) : NULL;
	const gchar      *is = desc != NULL ? editor_air_word (desc, "firearm", "") : NULL;
	guint             i;

	g_clear_object (&self->firearm);
	g_clear_pointer (&self->curve, g_array_unref);
	forget_series (self);
	g_list_store_remove_all (self->rows);
	for (i = 0; i < self->n_kinds; i++)
	{
		editor_chip_set_checked (self->chips[i], g_strcmp0 (is, self->names[i]) == 0);
		lrg_widget_set_enabled (self->chips[i], node != NULL && lrg_node_get_parent (node) != NULL);
	}
	if (desc != NULL)
		self->firearm = editor_firearm_load (lrg_editor_app_get_project_dir (self->app), is, NULL);
	if (self->firearm != NULL)
	{
		g_autoptr(GArray) lines = editor_firearm_table (self->firearm);
		LrgInteriorSetup  setup;
		LrgBarrelSpec     barrel;

		for (i = 0; i < lines->len; i++)
			add_row (self, &g_array_index (lines, EditorFirearmLine, i));
		lrg_firearm_get_barrel (self->firearm, &barrel);
		lrg_interior_setup_init (&setup, barrel.length);
		self->curve = lrg_interior_get_curve (lrg_firearm_get_cartridge (self->firearm), &setup, 90);
	}
	lrg_widget_set_enabled (self->fire, self->firearm != NULL);
	look_at_targets (self, desc);
	say (self, node);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

/* ==========================================================================
 * The curve and the target
 * ========================================================================== */

/* round numbers for the ring that a group fits in */
static gdouble
round_up (gdouble x)
{
	const gdouble ten = pow (10.0, floor (log10 (MAX (x, 1e-3))));
	const gdouble of = x / ten;

	return ten * (of <= 1.0 ? 1.0 : of <= 2.0 ? 2.0 : of <= 5.0 ? 5.0 : 10.0);
}

static void
paint_curve (LrgEditorFirearmPanel *self,
             LrgTheme              *theme,
             LrgPaintList          *list,
             gfloat                 x,
             gfloat                 y,
             gfloat                 width,
             gfloat                 height)
{
	const GrlColor         *line = lrg_theme_get_color (theme, LRG_THEME_COLOR_ACCENT);
	const LrgInteriorPoint *points = (const LrgInteriorPoint *) (gconstpointer) self->curve->data;
	gdouble                 most = 1.0;
	guint                   i;

	for (i = 0; i < self->curve->len; i++)
		most = MAX (most, points[i].pressure);
	for (i = 1; i < self->curve->len; i++)
	{
		const gdouble all = points[self->curve->len - 1u].time;

		lrg_paint_list_line (list, x + width * (gfloat) (points[i - 1u].time / all), y + height * (gfloat) (1.0 - points[i - 1u].pressure / most),
		                     x + width * (gfloat) (points[i].time / all), y + height * (gfloat) (1.0 - points[i].pressure / most), 2.0f, line);
	}
}

static void
paint_sole (LrgCustomWidget *widget,
            LrgPaintList    *list,
            gfloat           x,
            gfloat           y,
            gfloat           width,
            gfloat           height,
            gpointer         user_data)
{
	LrgEditorFirearmPanel *self = user_data;
	LrgTheme              *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	GrlColor               back = *lrg_theme_get_color (theme, LRG_THEME_COLOR_TRACK);
	const GrlColor        *ink = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT);
	const GrlColor        *mark = lrg_theme_get_color (theme, LRG_THEME_COLOR_ACCENT);
	const gfloat           corner = lrg_theme_get_metric (theme, LRG_THEME_METRIC_CORNER_RADIUS);
	const gfloat           top = height > 150.0f ? MIN (0.32f * height, 70.0f) : 0.0f;
	const gfloat           r = 0.5f * MIN (width, height - top) - 6.0f;
	const gfloat           cx = x + 0.5f * width;
	const gfloat           cy = y + top + 0.5f * (height - top);
	GrlColor               faint = *ink;
	gdouble                wide = 0.05;
	guint                  i;

	back.a = (guint8) (back.a / 2);
	faint.a = (guint8) (faint.a / 4);
	lrg_paint_list_rect (list, x, y, width, height, corner, &back);
	if (self->firearm == NULL || r < 8.0f)
		return;
	if (top > 0.0f && self->curve != NULL && self->curve->len > 1u)
		paint_curve (self, theme, list, x + 6.0f, y + 6.0f, width - 12.0f, top - 10.0f);
	for (i = 0; self->hits != NULL && i < self->hits->len; i++)
	{
		const EditorFirearmHit *hit = &g_array_index (self->hits, EditorFirearmHit, i);

		wide = MAX (wide, hypot (hit->at[0], hit->at[1]));
	}
	wide = round_up (wide);
	lrg_paint_list_rect (list, cx - r, cy - 0.5f, 2.0f * r, 1.0f, 0.0f, &faint);
	lrg_paint_list_rect (list, cx - 0.5f, cy - r, 1.0f, 2.0f * r, 0.0f, &faint);
	for (i = 1; i <= 24u; i++)
	{
		/* two rings: all of @wide, and half */
		const gfloat a = 2.0f * (gfloat) G_PI * (gfloat) i / 24.0f;
		const gfloat b = 2.0f * (gfloat) G_PI * (gfloat) (i - 1u) / 24.0f;

		lrg_paint_list_line (list, cx + r * cosf (a), cy + r * sinf (a), cx + r * cosf (b), cy + r * sinf (b), 1.0f, &faint);
		lrg_paint_list_line (list, cx + 0.5f * r * cosf (a), cy + 0.5f * r * sinf (a), cx + 0.5f * r * cosf (b), cy + 0.5f * r * sinf (b), 1.0f, &faint);
	}
	for (i = 0; self->hits != NULL && i < self->hits->len; i++)
	{
		const EditorFirearmHit *hit = &g_array_index (self->hits, EditorFirearmHit, i);

		if (hit->speed > 0.0)
			lrg_paint_list_circle (list, cx + r * (gfloat) (hit->at[0] / wide), cy - r * (gfloat) (hit->at[1] / wide), 2.5f, mark);
	}
}

/* ==========================================================================
 * Widget
 * ========================================================================== */

static void
on_chip (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorFirearmPanel *self = user_data;
	g_autoptr(GError)      error = NULL;
	guint                  i;

	for (i = 0; i < self->n_kinds; i++)
		if (self->chips[i] == chip && !lrg_editor_firearm_panel_give (self, self->names[i], &error) && self->app != NULL)
			editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "%s", error->message);
}

static void
on_fire (LrgWidget *button,
         gpointer   user_data)
{
	(void) button;
	(void) lrg_editor_firearm_panel_fire (user_data, SERIES);
}

static void
on_against (LrgWidget *button,
            gpointer   user_data)
{
	LrgEditorFirearmPanel *self = user_data;
	LrgNode               *node = current (self);

	self->strikes = !self->strikes;
	editor_chip_set_checked (button, self->strikes);
	look_at_targets (self, node != NULL ? editor_firearm_desc (node, NULL) : NULL);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

static void
on_changed (LrgEditorFirearmPanel *self)
{
	self->stale = TRUE;
}

static void
follow (LrgEditorFirearmPanel *self,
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
lrg_editor_firearm_panel_step (LrgWidget *widget,
                            gfloat     delta)
{
	if (lrg_widget_get_width (widget) > 0.0f && lrg_widget_get_height (widget) > 0.0f)
		follow (LRG_EDITOR_FIREARM_PANEL (widget), delta);
	return FALSE;
}

static void
lrg_editor_firearm_panel_layout_children (LrgContainer *container)
{
	LrgEditorFirearmPanel *self = LRG_EDITOR_FIREARM_PANEL (container);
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
	/* one of the two tables */
	lrg_widget_set_visible (LRG_WIDGET (self->table), !self->strikes);
	lrg_widget_set_visible (LRG_WIDGET (self->targets), self->strikes);
	lrg_widget_place_in_slot (LRG_WIDGET (self->strikes ? self->targets : self->table), pad + (wide ? SOLE + gap : 0.0f), y, inner - (wide ? SOLE + gap : 0.0f), MAX (0.0f, bottom - y));
}

static void
lrg_editor_firearm_panel_dispose (GObject *object)
{
	LrgEditorFirearmPanel *self = LRG_EDITOR_FIREARM_PANEL (object);

	if (self->editor != NULL)
		g_signal_handler_disconnect (self->editor, self->hears);
	g_clear_weak_pointer (&self->editor);
	g_clear_weak_pointer (&self->app);
	g_clear_object (&self->rows);
	g_clear_object (&self->struck);
	g_clear_object (&self->firearm);
	g_clear_pointer (&self->curve, g_array_unref);
	forget_series (self);
	G_OBJECT_CLASS (lrg_editor_firearm_panel_parent_class)->dispose (object);
}

static void
lrg_editor_firearm_panel_finalize (GObject *object)
{
	g_free (LRG_EDITOR_FIREARM_PANEL (object)->shown);
	g_strfreev (LRG_EDITOR_FIREARM_PANEL (object)->names);
	G_OBJECT_CLASS (lrg_editor_firearm_panel_parent_class)->finalize (object);
}

static void
lrg_editor_firearm_panel_class_init (LrgEditorFirearmPanelClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_editor_firearm_panel_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_editor_firearm_panel_finalize;
	LRG_WIDGET_CLASS (klass)->step = lrg_editor_firearm_panel_step;
	LRG_CONTAINER_CLASS (klass)->layout_children = lrg_editor_firearm_panel_layout_children;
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
	return g_strdup (EDITOR_FIREARM_ROW (item)->cells[GPOINTER_TO_UINT (user_data)]);
}

/* a name short enough for a button: what stands behind the dash, if that says it */
static gchar *
label_of (const gchar *name)
{
	gchar *text = g_strdup (name);

	text[0] = g_ascii_toupper (text[0]);
	g_strdelimit (text, "-_", ' ');
	return text;
}

static void
lrg_editor_firearm_panel_init (LrgEditorFirearmPanel *self)
{
	static const gchar *const  titles[COLUMNS] = { "Distance", "Time", "Speed", "Energy", "High", "Wind 5 m/s" };
	static const gfloat        widths[COLUMNS] = { 90.0f, 76.0f, 86.0f, 80.0f, 96.0f, 96.0f };
	static const gchar *const  kinds[COLUMNS] = { "Target at 25 m", "", "Deep", "Behind it", "Into clay", "Its core" };
	const LrgCustomWidgetFuncs funcs = { .paint = paint_sole };
	LrgContainer              *c = LRG_CONTAINER (self);
	LrgLabel                  *footer;
	guint                      i;

	self->rows = g_list_store_new (TYPE_FIREARM_ROW);
	self->struck = g_list_store_new (TYPE_FIREARM_ROW);
	self->stale = TRUE;
	self->names = lrg_firearm_list ();
	lrg_widget_set_name (LRG_WIDGET (self), "firearm-panel");
	self->bar = LRG_WIDGET (lrg_hbox_new ());
	lrg_widget_set_name (self->bar, "firearm-kinds");
	lrg_container_set_spacing (LRG_CONTAINER (self->bar), 6.0f);
	for (i = 0; self->names[i] != NULL && i < MOST_KINDS; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("firearm-is-%s", self->names[i]);
		g_autofree gchar *label = label_of (self->names[i]);

		self->chips[i] = editor_chip_new (name, LRG_ICON_NONE, label, on_chip, self);
		add_to (LRG_CONTAINER (self->bar), self->chips[i]);
	}
	self->n_kinds = i;
	self->fire = editor_chip_new ("firearm-fire", LRG_ICON_PLAY, "Fire 10", on_fire, self);
	add_to (LRG_CONTAINER (self->bar), self->fire);
	self->against = editor_chip_new ("firearm-against", LRG_ICON_NONE, "Targets", on_against, self);
	add_to (LRG_CONTAINER (self->bar), self->against);
	add_to (c, self->bar);
	self->sole = LRG_WIDGET (lrg_custom_widget_new ());
	lrg_widget_set_name (self->sole, "firearm-target");
	lrg_custom_widget_set_funcs (LRG_CUSTOM_WIDGET (self->sole), &funcs, self, NULL);
	add_to (c, self->sole);
	self->table = lrg_table_new ();
	lrg_widget_set_name (LRG_WIDGET (self->table), "firearm-flight");
	lrg_table_set_selection_mode (self->table, LRG_SELECTION_MODE_NONE);
	for (i = 0; i < COLUMNS; i++)
		lrg_table_add_column (self->table, titles[i], cell, GUINT_TO_POINTER (i), NULL, widths[i],
		                      i == 0 ? LRG_TABLE_COLUMN_RESIZABLE | LRG_TABLE_COLUMN_EXPAND : LRG_TABLE_COLUMN_RESIZABLE);
	lrg_table_set_model (self->table, G_LIST_MODEL (self->rows));
	add_to (c, LRG_WIDGET (self->table));
	self->targets = lrg_table_new ();
	lrg_widget_set_name (LRG_WIDGET (self->targets), "firearm-targets");
	lrg_table_set_selection_mode (self->targets, LRG_SELECTION_MODE_NONE);
	for (i = 0; i < COLUMNS; i++)
		lrg_table_add_column (self->targets, kinds[i], cell, GUINT_TO_POINTER (i), NULL, i == 0 ? 250.0f : 86.0f,
		                      i == 0 ? LRG_TABLE_COLUMN_RESIZABLE | LRG_TABLE_COLUMN_EXPAND : LRG_TABLE_COLUMN_RESIZABLE);
	lrg_table_set_model (self->targets, G_LIST_MODEL (self->struck));
	lrg_widget_set_visible (LRG_WIDGET (self->targets), FALSE);
	add_to (c, LRG_WIDGET (self->targets));
	footer = lrg_label_new ("");
	lrg_widget_set_name (LRG_WIDGET (footer), "firearm-advice");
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
	editor_app_show_panel (LRG_EDITOR_APP (data), LRG_EDITOR_FIREARM_PANEL_ID);
}

static void
a_against (gpointer data)
{
	LrgDockPanel          *panel = lrg_dock_area_get_panel (lrg_editor_app_get_dock (LRG_EDITOR_APP (data)), LRG_EDITOR_FIREARM_PANEL_ID);
	LrgEditorFirearmPanel *self = panel != NULL ? LRG_EDITOR_FIREARM_PANEL (lrg_dock_panel_get_child (panel)) : NULL;

	if (self == NULL)
		return;
	editor_app_show_panel (LRG_EDITOR_APP (data), LRG_EDITOR_FIREARM_PANEL_ID);
	on_against (self->against, self);
}

static void
a_fire (gpointer data)
{
	LrgDockPanel *panel = lrg_dock_area_get_panel (lrg_editor_app_get_dock (LRG_EDITOR_APP (data)), LRG_EDITOR_FIREARM_PANEL_ID);

	if (panel != NULL && !lrg_editor_firearm_panel_fire (LRG_EDITOR_FIREARM_PANEL (lrg_dock_panel_get_child (panel)), SERIES))
		editor_app_notify (LRG_EDITOR_APP (data), EDITOR_NOTIFY_ERROR, "Select a gun first: a node with a firearm3d");
}

LrgEditorFirearmPanel *
lrg_editor_firearm_panel_new (LrgEditorApp *app)
{
	LrgEditorFirearmPanel *self;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);
	self = g_object_new (LRG_TYPE_EDITOR_FIREARM_PANEL, NULL);
	g_set_weak_pointer (&self->app, app);
	lrg_editor_actions_add (lrg_editor_app_get_actions (app), "firearm.show-panel", "Firearms Panel", "People", NULL, a_show, NULL, NULL, app);
	lrg_editor_actions_add (lrg_editor_app_get_actions (app), "firearm.fire", "Fire a Series of Ten", "People", NULL, a_fire, NULL, NULL, app);
	lrg_editor_actions_add (lrg_editor_app_get_actions (app), "firearm.targets", "What a Gun Goes Through", "People", NULL, a_against, NULL, NULL, app);
	return self;
}

gboolean
lrg_editor_firearm_panel_give (LrgEditorFirearmPanel  *self,
                               const gchar            *firearm,
                               GError                **error)
{
	g_autoptr(LrgFirearm) gun = NULL;

	g_return_val_if_fail (LRG_IS_EDITOR_FIREARM_PANEL (self), FALSE);
	g_return_val_if_fail (firearm != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	gun = self->app != NULL ? editor_firearm_load (lrg_editor_app_get_project_dir (self->app), firearm, error) : NULL;
	if (gun == NULL || !editor_firearm_give (editor_of (self), current (self), firearm, error))
		return FALSE;
	self->stale = TRUE;
	return TRUE;
}

gboolean
lrg_editor_firearm_panel_fire (LrgEditorFirearmPanel *self,
                               guint                  shots)
{
	LrgFirearmHandling  handling;
	EditorFirearmSeries series;

	g_return_val_if_fail (LRG_IS_EDITOR_FIREARM_PANEL (self), FALSE);
	follow (self, 1.0f);
	if (self->firearm == NULL || shots == 0)
		return FALSE;
	forget_series (self);
	lrg_firearm_get_handling (self->firearm, &handling);
	self->distance = handling.zero;
	self->hits = editor_firearm_fire (self->firearm, shots, 60.0, self->distance, &series);
	self->told = g_strdup_printf ("%u shots at %.0f m: %.1f cm between the farthest two, %.0f m/s ± %.1f\n%u jams, the barrel is %.0f °C warm after %.0f s", series.shots,
	                              self->distance, 1e2 * series.group, series.speed, series.spread, series.jams, series.hot, series.seconds);
	say (self, current (self));
	return TRUE;
}

const gchar *
lrg_editor_firearm_panel_get_advice (LrgEditorFirearmPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_FIREARM_PANEL (self), NULL);
	follow (self, 1.0f);
	return lrg_label_get_text (self->footer);
}
