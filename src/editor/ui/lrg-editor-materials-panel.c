/* lrg-editor-materials-panel.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 *   +------------------------------------------------------------------+
 *   | [search....................]  [new name......] [Make one like it] |
 *   +---------------------------+--------------------------------------+
 *   | Material         Class    |  Property   Value    ?  Where from    |
 *   | Mild steel       metal    |  density    7850 ..     EN 1991-1-1   |
 *   | Oak, white ..    wood     |  damping    0.002    ?  metal         |
 *   +---------------------------+--------------------------------------+
 *   | On in this level  [weight, decay: 10..........................]  |
 *   | 118 materials; /.../mild-steel.material.yaml                      |
 *   +------------------------------------------------------------------+
 */

#include "config.h"

#include <string.h>

#define LRG_EDITOR_PANEL_INTERNAL
#include "lrg-editor-materials-panel.h"
#include "lrg-editor-app-private.h"
#include "lrg-editor-console-panel.h"
#include "lrg-editor-bench-panel.h"
#include "../lrg-editor-bench-private.h"
#include "../../substance/lrg-substance-private.h"
#include "../../ui/lrg-label.h"
#include "../../ui/lrg-hbox.h"
#include "../../ui/lrg-text-input.h"
#include "../../ui/lrg-table.h"

/* Below this width the values go under the list */
#define SIDE_BY_SIDE_W (520.0f)
#define MIN_TABLE_H    (110.0f)

/* A line of the table of values. */
#define TYPE_VALUE_LINE (value_line_get_type ())
G_DECLARE_FINAL_TYPE (ValueLine, value_line, EDITOR, VALUE_LINE, GObject)

struct _ValueLine
{
	GObject  parent_instance;
	gchar   *name;
	gchar   *value;
	gchar   *from;
	gboolean guess;
};

G_DEFINE_FINAL_TYPE (ValueLine, value_line, G_TYPE_OBJECT)

static void
value_line_finalize (GObject *object)
{
	ValueLine *self = EDITOR_VALUE_LINE (object);

	g_free (self->name);
	g_free (self->value);
	g_free (self->from);
	G_OBJECT_CLASS (value_line_parent_class)->finalize (object);
}

static void
value_line_class_init (ValueLineClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = value_line_finalize;
}

static void
value_line_init (ValueLine *self)
{
}

struct _LrgEditorMaterialsPanel
{
	LrgContainer         parent_instance;

	LrgEditorApp        *app;           /* weak */
	LrgSubstanceLibrary *library;       /* NULL until the panel is seen */
	gchar               *project;
	gchar               *search;
	gchar               *selected;
	GListStore          *materials;     /* LrgSubstance, what is shown */
	GListStore          *values;        /* ValueLine */
	gboolean             stale;         /* a file has changed */
	gboolean             syncing;
	guint                n_all;
	LrgLevel            *level;         /* weak: whose parts are shown */
	guint                generation;    /* of what is said of parts */

	LrgWidget           *row;
	LrgWidget           *parts_row;
	LrgTextInput        *parts_input;
	LrgTextInput        *search_input;
	LrgTextInput        *name_input;
	LrgWidget           *make_chip;
	LrgTable            *list;
	LrgTable            *table;
	LrgLabel            *footer;
};

G_DEFINE_FINAL_TYPE (LrgEditorMaterialsPanel, lrg_editor_materials_panel, LRG_TYPE_CONTAINER)

/* ==========================================================================
 * Model -> widgets
 * ========================================================================== */

static gboolean
is_wanted (LrgEditorMaterialsPanel *self,
           LrgSubstance            *substance)
{
	g_autofree gchar *all = NULL;
	g_autofree gchar *lower = NULL;
	g_auto(GStrv)     words = NULL;
	guint             i;

	if (self->search == NULL || *self->search == '\0')
		return TRUE;
	all = g_strjoin (" ", lrg_substance_get_name (substance), lrg_substance_get_title (substance), lrg_substance_get_class_name (substance), NULL);
	lower = g_utf8_strdown (all, -1);
	words = g_strsplit (self->search, " ", -1);
	for (i = 0; words[i] != NULL; i++)
	{
		g_autofree gchar *word = g_utf8_strdown (words[i], -1);

		if (strstr (lower, word) == NULL)
			return FALSE;
	}
	return TRUE;
}

static void
show_values (LrgEditorMaterialsPanel *self)
{
	LrgSubstance     *s = lrg_editor_materials_panel_get_selected (self);
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_auto(GStrv)     problems = NULL;
	guint             i;

	g_list_store_remove_all (self->values);
	for (i = 1; s != NULL && i <= lrg_substance_property_get_count (); i++)
	{
		const LrgSubstanceProperty *p = lrg_substance_property_get (i);
		const LrgSubstanceOrigin    origin = lrg_substance_get_origin (s, i);
		const gchar                *source = lrg_substance_get_source (s, i);
		const gchar                *giver = lrg_substance_get_giver (s, i);
		g_autoptr(ValueLine)        line = NULL;
		gfloat                      color[4];

		if (origin == LRG_SUBSTANCE_ORIGIN_UNKNOWN)
			continue;
		line = g_object_new (TYPE_VALUE_LINE, NULL);
		line->name = g_strdup (p->name);
		line->guess = lrg_substance_is_guess (s, i);
		if (lrg_substance_get_text (s, i) != NULL)
			line->value = g_strdup (lrg_substance_get_text (s, i));
		else if (lrg_substance_get_color (s, i, color))
			line->value = g_strdup_printf ("#%02x%02x%02x", (guint) (color[0] * 255.0f + 0.5f), (guint) (color[1] * 255.0f + 0.5f),
			                               (guint) (color[2] * 255.0f + 0.5f));
		else
		{
			static const gchar *const by[] = { "heat", "water", "speed", "pitch" };
			GString                  *value = g_string_new (NULL);
			g_autofree gchar         *number = lrg_substance_format_number (lrg_substance_get (s, i), p->unit);
			guint                     a;
			gboolean                  first = TRUE;

			g_string_append (value, number);
			/* there is a curve behind it */
			for (a = 0; a < G_N_ELEMENTS (by); a++)
				if (lrg_substance_has_curve (s, i, (LrgSubstanceAxis) a))
				{
					g_string_append_printf (value, "%s%s", first ? "  by " : ", ", by[a]);
					first = FALSE;
				}
			line->value = g_string_free (value, FALSE);
		}
		switch (origin)
		{
		case LRG_SUBSTANCE_ORIGIN_GIVEN: line->from = g_strdup (source != NULL ? source : "this file"); break;
		case LRG_SUBSTANCE_ORIGIN_TAKEN_OVER:
			line->from = g_strdup_printf ("%s%s%s", giver != NULL ? giver : "", source != NULL ? ": " : "", source != NULL ? source : "");
			break;
		case LRG_SUBSTANCE_ORIGIN_WORKED_OUT: line->from = g_strdup_printf ("= %s", source != NULL ? source : ""); break;
		case LRG_SUBSTANCE_ORIGIN_GUESSED: line->from = g_strdup_printf ("usual for %s", giver != NULL ? giver : "anything"); break;
		case LRG_SUBSTANCE_ORIGIN_UNKNOWN:
		default: line->from = g_strdup (""); break;
		}
		g_list_store_append (self->values, line);
	}
	path = s != NULL ? lrg_substance_get_path (s) : NULL;
	problems = self->library != NULL ? lrg_substance_library_get_problems (self->library) : NULL;
	if (problems != NULL && problems[0] != NULL)
		text = g_strdup_printf ("%u of %u materials.  %s", g_list_model_get_n_items (G_LIST_MODEL (self->materials)), self->n_all, problems[0]);
	else
		text = g_strdup_printf ("%u of %u materials%s%s", g_list_model_get_n_items (G_LIST_MODEL (self->materials)), self->n_all,
		                        path != NULL ? ";  " : "", path != NULL ? path : "");
	lrg_label_set_text (self->footer, text);
	lrg_widget_set_enabled (self->make_chip, s != NULL);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

static void
show_all (LrgEditorMaterialsPanel *self)
{
	g_auto(GStrv) names = NULL;
	gint          at = -1;
	guint         i;

	if (self->library == NULL)
		return;
	self->stale = FALSE;
	names = lrg_substance_library_list (self->library);
	self->n_all = g_strv_length (names);
	self->syncing = TRUE;
	g_list_store_remove_all (self->materials);
	for (i = 0; names[i] != NULL; i++)
	{
		/* one that makes no sense is told of in the footer and the log */
		LrgSubstance *s = lrg_substance_library_get (self->library, names[i], NULL);

		if (s == NULL || !is_wanted (self, s))
			continue;
		if (g_strcmp0 (names[i], self->selected) == 0)
			at = (gint) g_list_model_get_n_items (G_LIST_MODEL (self->materials));
		g_list_store_append (self->materials, s);
	}
	lrg_table_unselect_all (self->list);
	if (at >= 0)
		lrg_table_select (self->list, (guint) at);
	self->syncing = FALSE;
	show_values (self);
}

static void
on_stale (LrgEditorMaterialsPanel *self)
{
	self->stale = TRUE;
}

/* The library is asked for when the panel is first seen, and told of the project
 * that is open. */
static void
follow (LrgEditorMaterialsPanel *self)
{
	const gchar *project = self->app != NULL ? lrg_editor_app_get_project_dir (self->app) : NULL;

	if (g_strcmp0 (project, self->project) != 0)
	{
		g_set_str (&self->project, project);
		(void) editor_bench_library (project);
		self->stale = TRUE;
	}
	if (self->library == NULL)
	{
		self->library = g_object_ref (editor_bench_library (project));
		g_signal_connect_object (self->library, "changed", G_CALLBACK (on_stale), self, G_CONNECT_SWAPPED);
		g_signal_connect_object (self->library, "problem", G_CALLBACK (on_stale), self, G_CONNECT_SWAPPED);
		lrg_substance_library_set_watching (self->library, TRUE);
		self->stale = TRUE;
	}
	if (self->stale)
		show_all (self);
}

/* What the level that is open says of the parts of the material system. */
static void
follow_level (LrgEditorMaterialsPanel *self)
{
	LrgEditor        *editor = self->app != NULL ? lrg_editor_app_get_editor (self->app) : NULL;
	LrgLevel         *level = editor != NULL ? lrg_editor_get_level (editor) : NULL;
	const guint       generation = lrg_substance_parts_get_generation ();
	g_autofree gchar *text = NULL;

	if (level == self->level && generation == self->generation)
		return;
	g_set_weak_pointer (&self->level, level);
	self->generation = generation;
	text = level != NULL ? lrg_substance_parts_get_text (lrg_level_get_material_parts (level)) : g_strdup ("");
	lrg_text_input_set_text (self->parts_input, text);
	lrg_widget_set_enabled (LRG_WIDGET (self->parts_input), level != NULL);
}

/* ==========================================================================
 * Widgets -> model
 * ========================================================================== */

gboolean
lrg_editor_materials_panel_set_level_parts (LrgEditorMaterialsPanel  *self,
                                            const gchar              *text,
                                            GError                  **error)
{
	g_autoptr(LrgSubstanceParts) tried = lrg_substance_parts_new ();
	LrgSubstanceParts           *parts;
	LrgEditor                   *editor;
	LrgEditorCommand            *command;
	g_auto(GValue)               before = G_VALUE_INIT;
	g_auto(GValue)               after = G_VALUE_INIT;

	g_return_val_if_fail (LRG_IS_EDITOR_MATERIALS_PANEL (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	editor = self->app != NULL ? lrg_editor_app_get_editor (self->app) : NULL;
	if (editor == NULL || lrg_editor_get_level (editor) == NULL)
	{
		g_set_error_literal (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "open a level first, it is written there");
		return FALSE;
	}
	if (!lrg_substance_parts_set_text (tried, text, error))
		return FALSE;
	parts = lrg_level_get_material_parts (lrg_editor_get_level (editor));
	g_value_init (&before, G_TYPE_STRING);
	g_value_take_string (&before, lrg_substance_parts_get_text (parts));
	g_value_init (&after, G_TYPE_STRING);
	g_value_take_string (&after, lrg_substance_parts_get_text (tried));
	if (strcmp (g_value_get_string (&before), g_value_get_string (&after)) == 0)
		return TRUE;
	command = lrg_editor_command_new_set_property (G_OBJECT (parts), "text", &before, &after);
	lrg_editor_command_set_label (command, "Parts of the material system");
	lrg_editor_execute (editor, command);
	return TRUE;
}

static void
on_parts (LrgTextInput *input,
          gpointer      user_data)
{
	LrgEditorMaterialsPanel *self = user_data;
	g_autoptr(GError)        error = NULL;

	if (!lrg_editor_materials_panel_set_level_parts (self, lrg_text_input_get_text (input), &error) && self->app != NULL)
		editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "%s", error->message);
}

static void
on_search_changed (LrgTextInput *input,
                   gpointer      user_data)
{
	LrgEditorMaterialsPanel *self = user_data;

	if (!self->syncing)
		lrg_editor_materials_panel_set_search (self, lrg_text_input_get_text (input));
}

static void
on_selection_changed (LrgWidget *table,
                      gpointer   user_data)
{
	LrgEditorMaterialsPanel *self = user_data;
	g_autoptr(LrgSubstance)  s = NULL;
	guint                    at;

	if (self->syncing)
		return;
	at = lrg_table_get_selected (self->list);
	s = at != LRG_TABLE_INVALID_POSITION ? g_list_model_get_item (G_LIST_MODEL (self->materials), at) : NULL;
	g_set_str (&self->selected, s != NULL ? lrg_substance_get_name (s) : NULL);
	show_values (self);
}

static void
on_make (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorMaterialsPanel *self = user_data;
	g_autoptr(GError)        error = NULL;
	g_autofree gchar        *path = lrg_editor_materials_panel_make_like (self, lrg_text_input_get_text (self->name_input), &error);

	if (self->app == NULL)
		return;
	if (path == NULL)
	{
		editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "No new material: %s", error->message);
		return;
	}
	lrg_text_input_set_text (self->name_input, "");
	editor_app_notify (self->app, EDITOR_NOTIFY_SUCCESS, "Written: %s", path);
}

static void
on_bench (LrgWidget *chip,
          gpointer   user_data)
{
	LrgEditorMaterialsPanel *self = user_data;

	if (self->app != NULL)
		editor_bench_panel_open (self->app, LRG_EDITOR_BENCH_PAGE_TESTS, self->selected);
}

static void
on_switches (LrgWidget *chip,
             gpointer   user_data)
{
	LrgEditorMaterialsPanel *self = user_data;

	if (self->app != NULL)
		editor_bench_panel_open (self->app, LRG_EDITOR_BENCH_PAGE_SWITCHES, NULL);
}

/* ---- cells ---- */

static gchar *
cell_title (LrgTable  *table,
            LrgWidget *cell,
            GObject   *item,
            guint      position,
            gpointer   user_data)
{
	return g_strdup (lrg_substance_get_title (LRG_SUBSTANCE (item)));
}

static gchar *
cell_class (LrgTable  *table,
            LrgWidget *cell,
            GObject   *item,
            guint      position,
            gpointer   user_data)
{
	return g_strdup (lrg_substance_get_class_name (LRG_SUBSTANCE (item)));
}

static gchar *
cell_property (LrgTable  *table,
               LrgWidget *cell,
               GObject   *item,
               guint      position,
               gpointer   user_data)
{
	return g_strdup (EDITOR_VALUE_LINE (item)->name);
}

static gchar *
cell_value (LrgTable  *table,
            LrgWidget *cell,
            GObject   *item,
            guint      position,
            gpointer   user_data)
{
	return g_strdup (EDITOR_VALUE_LINE (item)->value);
}

static gchar *
cell_guess (LrgTable  *table,
            LrgWidget *cell,
            GObject   *item,
            guint      position,
            gpointer   user_data)
{
	return g_strdup (EDITOR_VALUE_LINE (item)->guess ? "guess" : "");
}

static gchar *
cell_from (LrgTable  *table,
           LrgWidget *cell,
           GObject   *item,
           guint      position,
           gpointer   user_data)
{
	return g_strdup (EDITOR_VALUE_LINE (item)->from);
}

/* ==========================================================================
 * LrgWidget / LrgContainer
 * ========================================================================== */

static gboolean
lrg_editor_materials_panel_step (LrgWidget *widget,
                                 gfloat     delta_time)
{
	LrgEditorMaterialsPanel *self = LRG_EDITOR_MATERIALS_PANEL (widget);

	if (lrg_widget_get_width (widget) > 0.0f && lrg_widget_get_height (widget) > 0.0f)
	{
		follow (self);
		follow_level (self);
	}
	return FALSE;
}

static void
lrg_editor_materials_panel_layout_children (LrgContainer *container)
{
	LrgEditorMaterialsPanel *self = LRG_EDITOR_MATERIALS_PANEL (container);
	const gfloat             pad = 6.0f;
	const gfloat             gap = 6.0f;
	const gfloat             w = lrg_widget_get_width (LRG_WIDGET (self));
	const gfloat             inner = MAX (0.0f, w - 2.0f * pad);
	gfloat                   bottom = lrg_widget_get_height (LRG_WIDGET (self)) - pad;
	gfloat                   y = pad;
	gfloat                   room;
	gfloat                   pw;
	gfloat                   ph;

	/* children are added one by one in init(): the footer is the last */
	if (self->footer == NULL)
		return;
	lrg_widget_get_preferred_size (self->row, &pw, &ph);
	lrg_widget_place_in_slot (self->row, pad, y, inner, ph);
	y += ph + gap;
	lrg_widget_get_preferred_size (LRG_WIDGET (self->footer), &pw, &ph);
	lrg_widget_place_in_slot (LRG_WIDGET (self->footer), pad, MAX (y, bottom - ph), inner, ph);
	bottom = MAX (y, bottom - ph - gap);
	lrg_widget_get_preferred_size (self->parts_row, &pw, &ph);
	/* in a low panel the tables come first */
	if (bottom - y - ph - gap < MIN_TABLE_H)
		ph = 0.0f;
	if (lrg_widget_get_visible (self->parts_row) != (ph > 0.0f))
		lrg_widget_set_visible (self->parts_row, ph > 0.0f);
	if (ph > 0.0f)
	{
		lrg_widget_place_in_slot (self->parts_row, pad, bottom - ph, inner, ph);
		bottom -= ph + gap;
	}
	room = bottom - y;
	if (w >= SIDE_BY_SIDE_W)
	{
		const gfloat left = CLAMP (inner * 0.32f, 180.0f, 320.0f);

		lrg_widget_place_in_slot (LRG_WIDGET (self->list), pad, y, left, room);
		lrg_widget_place_in_slot (LRG_WIDGET (self->table), pad + left + gap, y, MAX (0.0f, inner - left - gap), room);
	}
	else
	{
		const gfloat upper = room * 0.4f;

		lrg_widget_place_in_slot (LRG_WIDGET (self->list), pad, y, inner, upper);
		lrg_widget_place_in_slot (LRG_WIDGET (self->table), pad, y + upper + gap, inner, MAX (0.0f, room - upper - gap));
	}
}

static void
lrg_editor_materials_panel_dispose (GObject *object)
{
	LrgEditorMaterialsPanel *self = LRG_EDITOR_MATERIALS_PANEL (object);

	g_clear_weak_pointer (&self->app);
	g_clear_weak_pointer (&self->level);
	g_clear_object (&self->library);
	g_clear_object (&self->materials);
	g_clear_object (&self->values);
	G_OBJECT_CLASS (lrg_editor_materials_panel_parent_class)->dispose (object);
}

static void
lrg_editor_materials_panel_finalize (GObject *object)
{
	LrgEditorMaterialsPanel *self = LRG_EDITOR_MATERIALS_PANEL (object);

	g_free (self->project);
	g_free (self->search);
	g_free (self->selected);
	G_OBJECT_CLASS (lrg_editor_materials_panel_parent_class)->finalize (object);
}

static void
lrg_editor_materials_panel_class_init (LrgEditorMaterialsPanelClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_editor_materials_panel_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_editor_materials_panel_finalize;
	LRG_WIDGET_CLASS (klass)->step = lrg_editor_materials_panel_step;
	LRG_CONTAINER_CLASS (klass)->layout_children = lrg_editor_materials_panel_layout_children;
}

static void
add_to (LrgContainer *box,
        LrgWidget    *child)
{
	lrg_container_add_child (box, child);
	g_object_unref (child);
}

static void
lrg_editor_materials_panel_init (LrgEditorMaterialsPanel *self)
{
	const LrgTableColumnFlags wide = LRG_TABLE_COLUMN_RESIZABLE | LRG_TABLE_COLUMN_EXPAND;
	LrgContainer             *c = LRG_CONTAINER (self);
	LrgLabel                 *footer;

	self->materials = g_list_store_new (LRG_TYPE_SUBSTANCE);
	self->values = g_list_store_new (TYPE_VALUE_LINE);
	lrg_widget_set_name (LRG_WIDGET (self), "materials-panel");

	self->row = LRG_WIDGET (lrg_hbox_new ());
	lrg_widget_set_name (self->row, "materials-row");
	lrg_container_set_spacing (LRG_CONTAINER (self->row), 6.0f);
	self->search_input = lrg_text_input_new_with_placeholder ("Search materials");
	lrg_widget_set_name (LRG_WIDGET (self->search_input), "materials-search");
	lrg_widget_set_fill_weight (LRG_WIDGET (self->search_input), 1.0f);
	g_signal_connect (self->search_input, "text-changed", G_CALLBACK (on_search_changed), self);
	add_to (LRG_CONTAINER (self->row), LRG_WIDGET (self->search_input));
	self->name_input = lrg_text_input_new_with_placeholder ("Name of a new one");
	lrg_widget_set_name (LRG_WIDGET (self->name_input), "materials-name");
	lrg_widget_set_fill_weight (LRG_WIDGET (self->name_input), 1.0f);
	add_to (LRG_CONTAINER (self->row), LRG_WIDGET (self->name_input));
	self->make_chip = editor_chip_new ("materials-make", LRG_ICON_PLUS, "Make one like this", on_make, self);
	add_to (LRG_CONTAINER (self->row), self->make_chip);
	add_to (LRG_CONTAINER (self->row), editor_chip_new ("materials-bench", LRG_ICON_PLAY, "Test and Change", on_bench, self));
	add_to (c, self->row);

	self->list = lrg_table_new ();
	lrg_widget_set_name (LRG_WIDGET (self->list), "materials-list");
	lrg_table_set_selection_mode (self->list, LRG_SELECTION_MODE_SINGLE);
	lrg_table_add_column (self->list, "Material", cell_title, NULL, NULL, 170.0f, wide);
	lrg_table_add_column (self->list, "Class", cell_class, NULL, NULL, 70.0f, LRG_TABLE_COLUMN_RESIZABLE);
	lrg_table_set_model (self->list, G_LIST_MODEL (self->materials));
	g_signal_connect (self->list, "selection-changed", G_CALLBACK (on_selection_changed), self);
	add_to (c, LRG_WIDGET (self->list));

	self->table = lrg_table_new ();
	lrg_widget_set_name (LRG_WIDGET (self->table), "materials-values");
	lrg_table_set_selection_mode (self->table, LRG_SELECTION_MODE_NONE);
	lrg_table_add_column (self->table, "Property", cell_property, NULL, NULL, 150.0f, LRG_TABLE_COLUMN_RESIZABLE);
	lrg_table_add_column (self->table, "Value", cell_value, NULL, NULL, 160.0f, LRG_TABLE_COLUMN_RESIZABLE);
	lrg_table_add_column (self->table, "", cell_guess, NULL, NULL, 64.0f, LRG_TABLE_COLUMN_RESIZABLE);
	lrg_table_add_column (self->table, "Where from", cell_from, NULL, NULL, 220.0f, wide);
	lrg_table_set_model (self->table, G_LIST_MODEL (self->values));
	add_to (c, LRG_WIDGET (self->table));

	self->parts_row = LRG_WIDGET (lrg_hbox_new ());
	lrg_widget_set_name (self->parts_row, "materials-parts-row");
	lrg_container_set_spacing (LRG_CONTAINER (self->parts_row), 6.0f);
	add_to (LRG_CONTAINER (self->parts_row), LRG_WIDGET (lrg_label_new ("On in this level")));
	self->parts_input = lrg_text_input_new_with_placeholder ("nothing; weight, decay: 10, heat: off, or on for all");
	lrg_widget_set_name (LRG_WIDGET (self->parts_input), "materials-parts");
	lrg_widget_set_fill_weight (LRG_WIDGET (self->parts_input), 1.0f);
	g_signal_connect (self->parts_input, "submitted", G_CALLBACK (on_parts), self);
	add_to (LRG_CONTAINER (self->parts_row), LRG_WIDGET (self->parts_input));
	add_to (LRG_CONTAINER (self->parts_row), editor_chip_new ("materials-switches", LRG_ICON_GEAR, "All Switches", on_switches, self));
	add_to (c, self->parts_row);

	footer = lrg_label_new ("");
	lrg_widget_set_name (LRG_WIDGET (footer), "materials-footer");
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
	editor_app_show_panel (LRG_EDITOR_APP (data), LRG_EDITOR_MATERIALS_PANEL_ID);
}

LrgEditorMaterialsPanel *
lrg_editor_materials_panel_new (LrgEditorApp *app)
{
	LrgEditorMaterialsPanel *self;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);
	self = g_object_new (LRG_TYPE_EDITOR_MATERIALS_PANEL, NULL);
	g_set_weak_pointer (&self->app, app);
	lrg_editor_actions_add (lrg_editor_app_get_actions (app), "materials.show-panel", "Materials Panel", "Materials", NULL, a_show, NULL,
	                        NULL, app);
	return self;
}

guint
lrg_editor_materials_panel_set_search (LrgEditorMaterialsPanel *self,
                                       const gchar             *text)
{
	g_return_val_if_fail (LRG_IS_EDITOR_MATERIALS_PANEL (self), 0);
	follow (self);
	g_set_str (&self->search, text);
	if (g_strcmp0 (lrg_text_input_get_text (self->search_input), text != NULL ? text : "") != 0)
	{
		self->syncing = TRUE;
		lrg_text_input_set_text (self->search_input, text != NULL ? text : "");
		self->syncing = FALSE;
	}
	show_all (self);
	return g_list_model_get_n_items (G_LIST_MODEL (self->materials));
}

gboolean
lrg_editor_materials_panel_select (LrgEditorMaterialsPanel *self,
                                   const gchar             *name)
{
	g_return_val_if_fail (LRG_IS_EDITOR_MATERIALS_PANEL (self), FALSE);
	follow (self);
	if (name != NULL && lrg_substance_library_get (self->library, name, NULL) == NULL)
		return FALSE;
	g_set_str (&self->selected, name);
	show_all (self);
	return TRUE;
}

LrgSubstance *
lrg_editor_materials_panel_get_selected (LrgEditorMaterialsPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_MATERIALS_PANEL (self), NULL);
	if (self->selected == NULL || self->library == NULL)
		return NULL;
	return lrg_substance_library_get (self->library, self->selected, NULL);
}

gchar *
lrg_editor_materials_panel_make_like (LrgEditorMaterialsPanel  *self,
                                      const gchar              *name,
                                      GError                  **error)
{
	g_autofree gchar *like = NULL;
	g_autofree gchar *made = NULL;
	gchar            *path;

	g_return_val_if_fail (LRG_IS_EDITOR_MATERIALS_PANEL (self), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);
	follow (self);
	if (self->project == NULL || self->selected == NULL)
	{
		g_set_error_literal (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND,
		                     self->project == NULL ? "open a project first, it is written there" : "choose what it is like first");
		return NULL;
	}
	like = g_strdup (self->selected);
	path = editor_bench_make (lrg_editor_app_get_editor (self->app), self->project, name != NULL ? name : "", like, &made, error);
	if (path == NULL)
		return NULL;
	g_set_str (&self->selected, made);
	lrg_editor_materials_panel_set_search (self, NULL);
	return path;
}
