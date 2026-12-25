/* lrg-editor-weight-panel.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 *   +------------------------------------------------------------------+
 *   | Level    [Weight] [Friction] [Fillings] [Pushing] [Sinking] ...   |
 *   | Project  [Weight] [Friction] [Fillings] [Pushing] [Sinking] ...   |
 *   +------------------------------------------------------------------+
 *   | What             kg       litres    kg/m3     mm thick            |
 *   | Drum             143.6    128.4     1119                          |
 *   |   mild-steel     17.7     2.255     7850      1                   |
 *   |   water          125.9    126.1     998                           |
 *   +------------------------------------------------------------------+
 *   | 143.6 kg.  It slides when pushed with 620 N; a person can do 200. |
 *   +------------------------------------------------------------------+
 *
 * The thing is made for itself alone in a world nobody sees, as the game will make it,
 * and asked there.  A click on a switch goes round: unsaid, on, off.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#define LRG_EDITOR_PANEL_INTERNAL
#include "lrg-editor-weight-panel.h"
#include "lrg-editor-app-private.h"
#include "lrg-editor-console-panel.h"
#include "lrg-editor-bench-panel.h"
#include "../lrg-project.h"
#include "../../core/lrg-engine.h"
#include "../../level/lrg-level-instantiate.h"
#include "../../substance/lrg-handling.h"
#include "../../substance/lrg-substance-private.h"
#include "../../substance/lrg-weight-component.h"
#include "../../substance/lrg-weight-settings-private.h"
#include "../../ui/lrg-hbox.h"
#include "../../ui/lrg-label.h"
#include "../../ui/lrg-table.h"
#include "../../world3d/lrg-entity3d.h"
#include "../../world3d/lrg-world3d.h"

#define N_SWITCHES (6u)
#define MIN_TABLE_H (76.0f)

static const struct
{
	const gchar *part;
	const gchar *label;
} switches[N_SWITCHES] = {
	{ "weight", "Weight" },
	{ "friction", "Friction" },
	{ "fillings", "Fillings" },
	{ "pushing", "Pushing" },
	{ "sinking", "Sinking" },
	{ "impacts", "Sounds" }
};

/* A line of the table. */
#define TYPE_WEIGHT_ROW (weight_row_get_type ())
G_DECLARE_FINAL_TYPE (WeightRow, weight_row, EDITOR, WEIGHT_ROW, GObject)

struct _WeightRow
{
	GObject  parent_instance;
	gchar   *cells[5];
};

G_DEFINE_FINAL_TYPE (WeightRow, weight_row, G_TYPE_OBJECT)

static void
weight_row_finalize (GObject *object)
{
	guint i;

	for (i = 0; i < 5; i++)
		g_free (EDITOR_WEIGHT_ROW (object)->cells[i]);
	G_OBJECT_CLASS (weight_row_parent_class)->finalize (object);
}

static void
weight_row_class_init (WeightRowClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = weight_row_finalize;
}

static void
weight_row_init (WeightRow *self)
{
}

struct _LrgEditorWeightPanel
{
	LrgContainer  parent_instance;

	LrgEditorApp *app;            /* weak */
	LrgEditor    *editor;         /* weak: whose "changed" we hear */
	gulong        hears;
	gboolean      stale;
	gchar        *shown;          /* GUID of the node that was weighed */
	guint         generation;     /* of what is said of the parts */
	guint         changes;        /* of the materials */
	gdouble       mass;
	GPtrArray    *lines;          /* LrgWeightLine */
	GListStore   *rows;           /* WeightRow */

	LrgWidget    *bars[2];        /* the level, the project */
	LrgWidget    *chips[2][N_SWITCHES];
	LrgTable     *table;
	LrgLabel     *footer;
};

G_DEFINE_FINAL_TYPE (LrgEditorWeightPanel, lrg_editor_weight_panel, LRG_TYPE_CONTAINER)

/* ==========================================================================
 * What it weighs
 * ========================================================================== */

static LrgLevel *
level_of (LrgEditorWeightPanel *self)
{
	LrgEditor *editor = self->app != NULL ? lrg_editor_app_get_editor (self->app) : NULL;

	return editor != NULL ? lrg_editor_get_level (editor) : NULL;
}

static LrgNode *
selected_node (LrgEditorWeightPanel *self)
{
	LrgEditor *editor = self->app != NULL ? lrg_editor_app_get_editor (self->app) : NULL;

	return editor != NULL ? lrg_editor_selection_get_primary (lrg_editor_get_selection (editor)) : NULL;
}

static LrgProject *
open_project (LrgEditorWeightPanel  *self,
              GError               **error)
{
	const gchar *dir = self->app != NULL ? lrg_editor_app_get_project_dir (self->app) : NULL;

	if (dir == NULL)
	{
		g_set_error_literal (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "open a project first, it is written there");
		return NULL;
	}
	return lrg_project_open (dir, error);
}

static void
add_row (LrgEditorWeightPanel *self,
         const LrgWeightLine  *line)
{
	g_autoptr(WeightRow) row = g_object_new (TYPE_WEIGHT_ROW, NULL);
	const gboolean       part = line->kind == LRG_WEIGHT_LINE_PART;

	if (line->kind == LRG_WEIGHT_LINE_WARNING)
	{
		row->cells[0] = g_strdup_printf ("! %s", line->text);
		g_list_store_append (self->rows, row);
		return;
	}
	row->cells[0] = g_strdup_printf ("%s%s", part ? "" : "    ", line->text);
	row->cells[1] = g_strdup_printf ("%.4g", line->mass);
	if (line->volume > 0.0)
		row->cells[2] = g_strdup_printf ("%.4g", line->volume * 1000.0);
	if (line->density > 0.0)
		row->cells[3] = g_strdup_printf ("%.4g", line->density);
	if (line->thickness > 0.0 && isfinite (line->thickness))
		row->cells[4] = g_strdup_printf ("%.4g", line->thickness * 1000.0);
	g_list_store_append (self->rows, row);
}

/* what it takes to move it, in words */
static gchar *
advise (LrgWeightComponent *weight,
        gdouble             mass)
{
	const gfloat  way[3] = { 1.0f, 0.0f, 0.0f };
	LrgHandling   takes;
	const gdouble push = lrg_handling_get_push_force (0.6, FALSE, 75.0);
	GString      *text = g_string_new (NULL);

	g_string_append_printf (text, "%.4g kg, %.4g N.", mass, mass * 9.80665);
	if (lrg_weight_component_get_handling (weight, way, 1.1, NAN, &takes))
	{
		if (takes.tips && isfinite (takes.tip))
			g_string_append_printf (text, "\nPushed at the height of hands it tips over at %.3g N,", takes.tip);
		else
			g_string_append_printf (text, "\nIt slides when pushed with %.3g N,", takes.push);
		g_string_append (text, (takes.tips ? takes.tip : takes.push) <= push ? " which one person can do." : " more than one person can do.");
	}
	g_string_append (text, mass <= lrg_handling_get_lift_limit (0.25, 0.5, 0.5, 0.0) ? "  One person can lift it." : "  Too heavy to lift for one.");
	return g_string_free (text, FALSE);
}

static void
weigh (LrgEditorWeightPanel *self)
{
	LrgLevel              *level = level_of (self);
	LrgNode               *node = selected_node (self);
	g_autoptr(LrgWorld3D)  world = NULL;
	g_autoptr(GError)      error = NULL;
	g_autofree gchar      *advice = NULL;
	LrgEntity3D           *entity;
	LrgWeightComponent    *weight = NULL;
	guint                  i;

	g_ptr_array_set_size (self->lines, 0);
	self->mass = 0.0;
	if (level != NULL && node != NULL && node != lrg_level_get_root (level))
	{
		/* the names of components come with the engine, as for the panel Air */
		if (lrg_engine_get_registry (lrg_engine_get_default ()) == NULL)
			lrg_engine_startup (lrg_engine_get_default (), NULL);
		if (lrg_editor_app_get_project_dir (self->app) != NULL)
		{
			g_autofree gchar *path = g_build_filename (lrg_editor_app_get_project_dir (self->app), "project.ryaml", NULL);

			_lrg_substance_parts_read_project (path);
		}
		/* it is only asked for and does not run, so what it would load stays unloaded */
		world = lrg_world3d_new ();
		_lrg_substance_parts_set_of_file (G_OBJECT (world), lrg_level_get_material_parts (level));
		entity = lrg_level_instantiate_node_3d (node, NULL, world, NULL, &error);
		weight = entity != NULL ? (LrgWeightComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_WEIGHT_COMPONENT) : NULL;
	}
	if (weight != NULL && lrg_weight_component_get_weight (weight) != NULL)
	{
		g_autoptr(GPtrArray)         lines = lrg_weight_explain (lrg_weight_component_get_weight (weight));
		g_autoptr(LrgWeightSettings) rules = _lrg_weight_settings_new_for (world, lrg_component_get_entity (LRG_COMPONENT (weight)));

		g_ptr_array_unref (self->lines);
		self->lines = g_steal_pointer (&lines);
		self->mass = lrg_weight_component_get_mass (weight);
		advice = advise (weight, self->mass);
		if (!_lrg_weight_settings_get_rules (rules)->weight)
		{
			g_autofree gchar *with = g_strconcat (advice, "\nWeight is off for it: its body goes on with the mass typed in there.", NULL);

			g_free (advice);
			advice = g_steal_pointer (&with);
		}
	}
	else if (error != NULL)
		advice = g_strdup (error->message);
	else if (node == NULL || level == NULL || node == lrg_level_get_root (level))
		advice = g_strdup ("Select something to see what it weighs.");
	else
		advice = g_strdup_printf ("\"%s\" does not say what it is made of: give it the component weight3d and a made-of, \"oak\" or \"mild-steel 1 mm\".",
		                          lrg_node_get_name (node) != NULL ? lrg_node_get_name (node) : "It");
	g_list_store_remove_all (self->rows);
	for (i = 0; i < self->lines->len; i++)
		add_row (self, g_ptr_array_index (self->lines, i));
	lrg_label_set_text (self->footer, advice);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

/* ==========================================================================
 * Switches
 * ========================================================================== */

/* what the project says, as parts of nobody */
static LrgSubstanceParts *
project_parts (LrgEditorWeightPanel  *self,
               GError               **error)
{
	g_autoptr(LrgProject)        project = open_project (self, error);
	g_autoptr(LrgSubstanceParts) parts = NULL;
	g_autofree gchar            *text = NULL;

	if (project == NULL)
		return NULL;
	parts = lrg_substance_parts_new ();
	text = lrg_project_get_material_parts (project);
	if (!lrg_substance_parts_set_text (parts, text, error))
		return NULL;
	return g_steal_pointer (&parts);
}

LrgSubstanceSwitch
lrg_editor_weight_panel_get_switch (LrgEditorWeightPanel *self,
                                    const gchar          *part,
                                    gboolean              project)
{
	g_autoptr(LrgSubstanceParts) of_project = NULL;

	g_return_val_if_fail (LRG_IS_EDITOR_WEIGHT_PANEL (self) && part != NULL, LRG_SUBSTANCE_SWITCH_UNSAID);
	if (!project)
		return level_of (self) != NULL ? lrg_substance_parts_get (lrg_level_get_material_parts (level_of (self)), part) : LRG_SUBSTANCE_SWITCH_UNSAID;
	of_project = project_parts (self, NULL);
	return of_project != NULL ? lrg_substance_parts_get (of_project, part) : LRG_SUBSTANCE_SWITCH_UNSAID;
}

gboolean
lrg_editor_weight_panel_set_switch (LrgEditorWeightPanel  *self,
                                    const gchar           *part,
                                    gboolean               project,
                                    LrgSubstanceSwitch     state,
                                    GError               **error)
{
	g_autoptr(LrgSubstanceParts) parts = NULL;
	g_autofree gchar            *text = NULL;

	g_return_val_if_fail (LRG_IS_EDITOR_WEIGHT_PANEL (self) && part != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	if (project)
	{
		g_autoptr(LrgProject) file = NULL;
		g_autofree gchar     *path = NULL;

		parts = project_parts (self, error);
		if (parts == NULL)
			return FALSE;
		lrg_substance_parts_set (parts, part, state);
		text = lrg_substance_parts_get_text (parts);
		file = open_project (self, error);
		if (file == NULL || !lrg_project_set_material_parts (file, text, error) || !lrg_project_save (file, error))
			return FALSE;
		path = g_build_filename (lrg_project_get_root (file), "project.ryaml", NULL);
		_lrg_substance_parts_read_project (path);
	}
	else
	{
		LrgEditor        *editor = self->app != NULL ? lrg_editor_app_get_editor (self->app) : NULL;
		LrgEditorCommand *command;
		g_autofree gchar *old = NULL;
		g_auto(GValue)    before = G_VALUE_INIT;
		g_auto(GValue)    after = G_VALUE_INIT;

		if (level_of (self) == NULL)
		{
			g_set_error_literal (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "open a level first, it is written there");
			return FALSE;
		}
		parts = lrg_substance_parts_new ();
		old = lrg_substance_parts_get_text (lrg_level_get_material_parts (level_of (self)));
		if (!lrg_substance_parts_set_text (parts, old, error))
			return FALSE;
		lrg_substance_parts_set (parts, part, state);
		text = lrg_substance_parts_get_text (parts);
		if (strcmp (text, old) == 0)
			return TRUE;
		g_value_init (&before, G_TYPE_STRING);
		g_value_set_string (&before, old);
		g_value_init (&after, G_TYPE_STRING);
		g_value_set_string (&after, text);
		command = lrg_editor_command_new_set_property (G_OBJECT (lrg_level_get_material_parts (level_of (self))), "text", &before, &after);
		lrg_editor_command_set_label (command, "Switch a part of weight");
		lrg_editor_execute (editor, command);
	}
	self->stale = TRUE;
	return TRUE;
}

static void
show_switches (LrgEditorWeightPanel *self)
{
	g_autoptr(LrgSubstanceParts) of_project = project_parts (self, NULL);
	LrgLevel                    *level = level_of (self);
	guint                        which;
	guint                        i;

	for (which = 0; which < 2; which++)
	{
		LrgSubstanceParts *parts = which == 1 ? of_project : level != NULL ? lrg_level_get_material_parts (level) : NULL;

		for (i = 0; i < N_SWITCHES; i++)
		{
			const LrgSubstanceSwitch state = parts != NULL ? lrg_substance_parts_get (parts, switches[i].part) : LRG_SUBSTANCE_SWITCH_UNSAID;

			editor_chip_set_checked (self->chips[which][i], state == LRG_SUBSTANCE_SWITCH_ON);
			editor_chip_set_badge (self->chips[which][i], state == LRG_SUBSTANCE_SWITCH_ON ? "on" : state == LRG_SUBSTANCE_SWITCH_OFF ? "off" : NULL);
			lrg_widget_set_enabled (self->chips[which][i], parts != NULL);
		}
	}
}

static void
on_chip (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorWeightPanel *self = user_data;
	g_autoptr(GError)     error = NULL;
	guint                 which;
	guint                 i;

	for (which = 0; which < 2; which++)
		for (i = 0; i < N_SWITCHES; i++)
		{
			LrgSubstanceSwitch state;

			if (self->chips[which][i] != chip)
				continue;
			state = lrg_editor_weight_panel_get_switch (self, switches[i].part, which == 1);
			state = state == LRG_SUBSTANCE_SWITCH_UNSAID ? LRG_SUBSTANCE_SWITCH_ON :
			        state == LRG_SUBSTANCE_SWITCH_ON     ? LRG_SUBSTANCE_SWITCH_OFF
			                                             : LRG_SUBSTANCE_SWITCH_UNSAID;
			if (!lrg_editor_weight_panel_set_switch (self, switches[i].part, which == 1, state, &error) && self->app != NULL)
				editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "%s", error->message);
			return;
		}
}

static void
on_all_switches (LrgWidget *chip,
                 gpointer   user_data)
{
	LrgEditorWeightPanel *self = user_data;

	if (self->app != NULL)
		editor_bench_panel_open (self->app, LRG_EDITOR_BENCH_PAGE_SWITCHES, NULL);
}

/* ==========================================================================
 * Widget
 * ========================================================================== */

static void
on_changed (LrgEditorWeightPanel *self)
{
	self->stale = TRUE;
}

/* looks again when something is another one now; only while the panel is seen */
static void
follow (LrgEditorWeightPanel *self)
{
	LrgEditor   *editor = self->app != NULL ? lrg_editor_app_get_editor (self->app) : NULL;
	LrgNode     *node = selected_node (self);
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
	if (!self->stale && g_strcmp0 (guid, self->shown) == 0 && self->generation == lrg_substance_parts_get_generation () &&
	    self->changes == _lrg_substance_get_changes ())
		return;
	self->stale = FALSE;
	g_set_str (&self->shown, guid);
	show_switches (self);
	weigh (self);
	/* reading what the switches say is no news */
	self->generation = lrg_substance_parts_get_generation ();
	self->changes = _lrg_substance_get_changes ();
}

static gboolean
lrg_editor_weight_panel_step (LrgWidget *widget,
                              gfloat     delta)
{
	(void) delta;
	if (lrg_widget_get_width (widget) > 0.0f && lrg_widget_get_height (widget) > 0.0f)
		follow (LRG_EDITOR_WEIGHT_PANEL (widget));
	return FALSE;
}

static void
show (LrgWidget *widget,
      gboolean   shown)
{
	if (lrg_widget_get_visible (widget) != shown)
		lrg_widget_set_visible (widget, shown);
}

static void
lrg_editor_weight_panel_layout_children (LrgContainer *container)
{
	LrgEditorWeightPanel *self = LRG_EDITOR_WEIGHT_PANEL (container);
	const gfloat          pad = 8.0f;
	const gfloat          gap = 6.0f;
	const gfloat          inner = MAX (0.0f, lrg_widget_get_width (LRG_WIDGET (self)) - 2.0f * pad);
	gfloat                bottom = lrg_widget_get_height (LRG_WIDGET (self)) - pad;
	gfloat                y = pad;
	gfloat                pw;
	gfloat                ph;
	gfloat                foot;
	guint                 i;

	/* children are added one by one in init(): the footer is the last */
	if (self->footer == NULL)
		return;
	/* in a low panel the table comes first, then the words, then the project */
	lrg_widget_get_preferred_size (LRG_WIDGET (self->footer), &pw, &foot);
	for (i = 0; i < 2; i++)
	{
		editor_panel_fit_toolbar (self->bars[i], inner);
		lrg_widget_get_preferred_size (self->bars[i], &pw, &ph);
		show (self->bars[i], i == 0 || bottom - y - ph - foot - 2.0f * gap >= MIN_TABLE_H);
		if (!lrg_widget_get_visible (self->bars[i]))
			continue;
		lrg_widget_place_in_slot (self->bars[i], pad, y, inner, ph);
		y += ph + gap;
	}
	ph = foot;
	show (LRG_WIDGET (self->footer), bottom - y - ph - gap >= MIN_TABLE_H);
	if (!lrg_widget_get_visible (LRG_WIDGET (self->footer)))
	{
		lrg_widget_place_in_slot (LRG_WIDGET (self->table), pad, y, inner, MAX (0.0f, bottom - y));
		return;
	}
	lrg_widget_place_in_slot (LRG_WIDGET (self->footer), pad, MAX (y, bottom - ph), inner, ph);
	bottom = MAX (y, bottom - ph - gap);
	lrg_widget_place_in_slot (LRG_WIDGET (self->table), pad, y, inner, bottom - y);
}

static void
lrg_editor_weight_panel_dispose (GObject *object)
{
	LrgEditorWeightPanel *self = LRG_EDITOR_WEIGHT_PANEL (object);

	if (self->editor != NULL)
		g_signal_handler_disconnect (self->editor, self->hears);
	g_clear_weak_pointer (&self->editor);
	g_clear_weak_pointer (&self->app);
	g_clear_object (&self->rows);
	g_clear_pointer (&self->lines, g_ptr_array_unref);
	G_OBJECT_CLASS (lrg_editor_weight_panel_parent_class)->dispose (object);
}

static void
lrg_editor_weight_panel_finalize (GObject *object)
{
	g_free (LRG_EDITOR_WEIGHT_PANEL (object)->shown);
	G_OBJECT_CLASS (lrg_editor_weight_panel_parent_class)->finalize (object);
}

static void
lrg_editor_weight_panel_class_init (LrgEditorWeightPanelClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_editor_weight_panel_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_editor_weight_panel_finalize;
	LRG_WIDGET_CLASS (klass)->step = lrg_editor_weight_panel_step;
	LRG_CONTAINER_CLASS (klass)->layout_children = lrg_editor_weight_panel_layout_children;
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
	return g_strdup (EDITOR_WEIGHT_ROW (item)->cells[GPOINTER_TO_UINT (user_data)]);
}

static void
lrg_editor_weight_panel_init (LrgEditorWeightPanel *self)
{
	static const gchar *const titles[5] = { "What", "kg", "litres", "kg/m3", "mm thick" };
	static const gfloat       widths[5] = { 240.0f, 80.0f, 80.0f, 80.0f, 80.0f };
	static const gchar *const whose[2] = { "Level", "Project" };
	LrgContainer             *c = LRG_CONTAINER (self);
	LrgLabel                 *footer;
	guint                     which;
	guint                     i;

	self->rows = g_list_store_new (TYPE_WEIGHT_ROW);
	self->lines = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_weight_line_free);
	self->stale = TRUE;
	lrg_widget_set_name (LRG_WIDGET (self), "weight-panel");
	for (which = 0; which < 2; which++)
	{
		g_autofree gchar *bar = g_strdup_printf ("weight-%s", which == 0 ? "level" : "project");
		LrgLabel         *label = lrg_label_new (whose[which]);

		self->bars[which] = LRG_WIDGET (lrg_hbox_new ());
		lrg_widget_set_name (self->bars[which], bar);
		lrg_container_set_spacing (LRG_CONTAINER (self->bars[which]), 6.0f);
		add_to (LRG_CONTAINER (self->bars[which]), LRG_WIDGET (label));
		for (i = 0; i < N_SWITCHES; i++)
		{
			g_autofree gchar *name = g_strdup_printf ("%s-%s", bar, switches[i].part);

			self->chips[which][i] = editor_chip_new (name, LRG_ICON_NONE, switches[i].label, on_chip, self);
			add_to (LRG_CONTAINER (self->bars[which]), self->chips[which][i]);
		}
		if (which == 0)
			add_to (LRG_CONTAINER (self->bars[which]), editor_chip_new ("weight-all-switches", LRG_ICON_GEAR, "All Switches", on_all_switches, self));
		add_to (c, self->bars[which]);
	}
	self->table = lrg_table_new ();
	lrg_widget_set_name (LRG_WIDGET (self->table), "weight-lines");
	lrg_table_set_selection_mode (self->table, LRG_SELECTION_MODE_NONE);
	for (i = 0; i < 5; i++)
		lrg_table_add_column (self->table, titles[i], cell, GUINT_TO_POINTER (i), NULL, widths[i],
		                      i == 0 ? LRG_TABLE_COLUMN_RESIZABLE | LRG_TABLE_COLUMN_EXPAND : LRG_TABLE_COLUMN_RESIZABLE);
	lrg_table_set_model (self->table, G_LIST_MODEL (self->rows));
	add_to (c, LRG_WIDGET (self->table));
	footer = lrg_label_new ("");
	lrg_widget_set_name (LRG_WIDGET (footer), "weight-advice");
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
	editor_app_show_panel (LRG_EDITOR_APP (data), LRG_EDITOR_WEIGHT_PANEL_ID);
}

LrgEditorWeightPanel *
lrg_editor_weight_panel_new (LrgEditorApp *app)
{
	LrgEditorWeightPanel *self;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);
	self = g_object_new (LRG_TYPE_EDITOR_WEIGHT_PANEL, NULL);
	g_set_weak_pointer (&self->app, app);
	lrg_editor_actions_add (lrg_editor_app_get_actions (app), "weight.show-panel", "Weight Panel", "Materials", NULL, a_show, NULL, NULL, app);
	return self;
}

gdouble
lrg_editor_weight_panel_get_mass (LrgEditorWeightPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_WEIGHT_PANEL (self), 0.0);
	follow (self);
	return self->mass;
}

GPtrArray *
lrg_editor_weight_panel_get_lines (LrgEditorWeightPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_WEIGHT_PANEL (self), NULL);
	follow (self);
	return self->lines;
}

const gchar *
lrg_editor_weight_panel_get_advice (LrgEditorWeightPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_WEIGHT_PANEL (self), NULL);
	follow (self);
	return lrg_label_get_text (self->footer);
}
