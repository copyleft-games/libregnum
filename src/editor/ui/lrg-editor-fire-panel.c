/* lrg-editor-fire-panel.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 *   +------------------------------------------------------------------+
 *   | [Candle] [Torch] ... [Car] [Light]   [- 180 +] [Run] [Fires] ... |
 *   +--------------------------------+---------------------------------+
 *   | Fire    Burns   Heat   Caught  | Heat, up to 6 MW | Hottest room |
 *   | Sofa    foam    1.7 MW  0:00   |        ___       |       ____   |
 *   | Chair   foam    700 kW  1:24   |     __/          |    __/       |
 *   +--------------------------------+---------------------------------+
 *   | what the selected one does, or what came of it                   |
 *   +------------------------------------------------------------------+
 */

#include "config.h"

#include <math.h>
#include <string.h>

#define LRG_EDITOR_PANEL_INTERNAL
#include "lrg-editor-fire-panel.h"
#include "lrg-editor-app-private.h"
#include "../lrg-editor-air-private.h"
#include "../lrg-editor-fire-private.h"
#include "lrg-editor-console-panel.h"
#include "../../ui/lrg-custom-widget.h"
#include "../../ui/lrg-hbox.h"
#include "../../ui/lrg-label.h"
#include "../../ui/lrg-spin-box.h"
#include "../../ui/lrg-table.h"
#include "../../world3d/lrg-entity3d.h"
#include "../../world3d/lrg-world3d.h"

#define MOST_THINGS (8u)
#define COLUMNS     (6u)
#define MIN_TABLE_H (76.0f)
#define MIN_CHART_W (260.0f)    /* below that there is only the table */

typedef enum
{
	VIEW_FIRES,
	VIEW_EVENTS,
	VIEW_PROBLEMS,
	N_VIEWS
} View;

/* A line of a table. */
#define TYPE_FIRE_ROW (fire_row_get_type ())
G_DECLARE_FINAL_TYPE (FireRow, fire_row, EDITOR, FIRE_ROW, GObject)

struct _FireRow
{
	GObject  parent_instance;
	gchar   *cells[COLUMNS];
	gchar   *guid;                /* of the node that it is about, or NULL */
};

G_DEFINE_FINAL_TYPE (FireRow, fire_row, G_TYPE_OBJECT)

static void
fire_row_finalize (GObject *object)
{
	guint i;

	for (i = 0; i < COLUMNS; i++)
		g_free (EDITOR_FIRE_ROW (object)->cells[i]);
	g_free (EDITOR_FIRE_ROW (object)->guid);
	G_OBJECT_CLASS (fire_row_parent_class)->finalize (object);
}

static void
fire_row_class_init (FireRowClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = fire_row_finalize;
}

static void
fire_row_init (FireRow *self)
{
	(void) self;
}

/* A moment of the last run */
typedef struct
{
	gdouble time;                 /* s */
	gdouble watts;
	gdouble hot;                  /* C, in the hottest room; NAN without rooms */
	gdouble oxygen;               /* %, in the worst */
} Moment;

struct _LrgEditorFirePanel
{
	LrgContainer  parent_instance;

	LrgEditorApp *app;            /* weak */
	LrgEditor    *editor;         /* weak: whose signals we hear */
	gulong        hears;
	gulong        hears_level;
	gboolean      stale;
	gboolean      busy;           /* the rows change, nobody clicked */
	gchar        *shown;          /* GUID of the node */
	View          view;
	gfloat        looks;          /* s until the job and the level that plays are asked again */
	gboolean      played;

	guint         job;            /* the last one that was seen */
	guint         forgotten;      /* one of a level that is closed */
	gboolean      running;
	gchar        *told;           /* how far it is, or why it failed */
	JsonNode     *result;         /* of the last run */
	GArray       *moments;        /* Moment */

	LrgWidget    *things;
	LrgWidget    *chips[MOST_THINGS];
	LrgWidget    *light;
	LrgWidget    *doing;
	LrgSpinBox   *seconds;
	LrgWidget    *run;
	LrgWidget    *views[N_VIEWS];
	LrgTable     *fires;
	GListStore   *rows;           /* FireRow */
	LrgTable     *words;          /* events or problems */
	GListStore   *lines;          /* FireRow */
	LrgWidget    *chart;
	LrgLabel     *footer;
};

G_DEFINE_FINAL_TYPE (LrgEditorFirePanel, lrg_editor_fire_panel, LRG_TYPE_CONTAINER)

static LrgEditor *
editor_of (LrgEditorFirePanel *self)
{
	return self->app != NULL ? lrg_editor_app_get_editor (self->app) : NULL;
}

/* what is meant: the fire of the selected node, or that node */
static LrgNode *
current (LrgEditorFirePanel *self)
{
	LrgEditor *editor = editor_of (self);
	LrgNode   *node = editor != NULL ? lrg_editor_selection_get_primary (lrg_editor_get_selection (editor)) : NULL;
	LrgNode   *fire = editor_fire_of (node);

	return fire != NULL ? fire : node;
}

static gchar *
heat_of (gdouble watts)
{
	return watts >= 1e6 ? g_strdup_printf ("%.1f MW", 1e-6 * watts) : watts >= 1e3 ? g_strdup_printf ("%.0f kW", 1e-3 * watts) : g_strdup_printf ("%.0f W", watts);
}

static gchar *
clock_of (gdouble seconds)
{
	const guint s = (guint) MAX (seconds, 0.0);

	return g_strdup_printf ("%u:%02u", s / 60u, s % 60u);
}

/* as long as somebody would say it */
static gchar *
span_of (gdouble seconds)
{
	return !isfinite (seconds) ? g_strdup ("never") : seconds < 90.0 ? g_strdup_printf ("%.0f s", seconds)
	       : seconds < 5400.0 ? g_strdup_printf ("%.0f min", seconds / 60.0) : g_strdup_printf ("%.0f h", seconds / 3600.0);
}

/* ==========================================================================
 * What came of a run
 * ========================================================================== */

static void
forget_run (LrgEditorFirePanel *self)
{
	g_clear_pointer (&self->result, json_node_unref);
	g_clear_pointer (&self->told, g_free);
	g_array_set_size (self->moments, 0);
}

static JsonObject *
result_of (LrgEditorFirePanel *self)
{
	return self->result != NULL ? json_node_get_object (self->result) : NULL;
}

static void
read_moments (LrgEditorFirePanel *self)
{
	JsonArray *all = json_object_get_array_member (result_of (self), "samples");
	guint      i, k;

	for (i = 0; i < json_array_get_length (all); i++)
	{
		JsonObject *one = json_array_get_object_element (all, i);
		JsonArray  *rooms = json_object_get_array_member (one, "rooms");
		Moment      moment = { json_object_get_double_member (one, "time"), json_object_get_double_member (one, "watts"), NAN, NAN };

		for (k = 0; k < json_array_get_length (rooms); k++)
		{
			JsonObject *room = json_array_get_object_element (rooms, k);

			/* fmax() and fmin() leave out what is no number */
			moment.hot = fmax (moment.hot, json_object_get_double_member_with_default (room, "high", NAN));
			moment.oxygen = fmin (moment.oxygen, json_object_get_double_member_with_default (room, "oxygen", NAN));
		}
		g_array_append_val (self->moments, moment);
	}
}

/* what the last run says of a node; NULL for nothing */
static JsonObject *
fate_of (LrgEditorFirePanel *self,
         const gchar        *guid)
{
	JsonArray *all = self->result != NULL ? json_object_get_array_member (result_of (self), "fires") : NULL;
	guint      i;

	for (i = 0; all != NULL && i < json_array_get_length (all); i++)
		if (g_strcmp0 (json_object_get_string_member (json_array_get_object_element (all, i), "node"), guid) == 0)
			return json_array_get_object_element (all, i);
	return NULL;
}

/* ==========================================================================
 * The rows
 * ========================================================================== */

static void
fill_fires (LrgEditorFirePanel *self,
            const gchar        *selected)
{
	g_autoptr(GPtrArray) all = editor_of (self) != NULL ? editor_fire_in_level (editor_of (self), "flame3d") : g_ptr_array_new ();
	guint                i;

	g_list_store_remove_all (self->rows);
	for (i = 0; i < all->len; i++)
	{
		LrgNode          *node = g_ptr_array_index (all, i);
		LrgComponentDesc *desc = editor_fire_desc (node);
		JsonObject       *fate = fate_of (self, lrg_node_get_guid (node));
		g_autoptr(FireRow) row = g_object_new (TYPE_FIRE_ROW, NULL);
		EditorFireThing   thing;

		editor_fire_read (desc, &thing);
		row->guid = g_strdup (lrg_node_get_guid (node));
		row->cells[0] = g_strdup (lrg_node_get_name (node) != NULL ? lrg_node_get_name (node) : "");
		row->cells[1] = g_strdup (*thing.material != '\0' ? thing.material : editor_air_word (desc, "kind", "wood"));
		row->cells[2] = heat_of (thing.watts);
		row->cells[3] = g_strdup (editor_fire_is_on (desc, "lit") ? "lit" : editor_fire_is_on (desc, "catches") ? "catches" : "out");
		row->cells[4] = fate != NULL && json_object_has_member (fate, "caught") ? clock_of (json_object_get_double_member (fate, "caught")) : g_strdup (fate != NULL ? "no" : "");
		row->cells[5] = fate != NULL && json_object_has_member (fate, "caught") ? heat_of (json_object_get_double_member_with_default (fate, "peak_watts", 0.0)) : g_strdup ("");
		g_list_store_append (self->rows, row);
		if (g_strcmp0 (row->guid, selected) == 0)
			lrg_table_select (self->fires, i);
	}
}

static void
add_line (LrgEditorFirePanel *self,
          const gchar        *first,
          const gchar        *second,
          const gchar        *guid)
{
	g_autoptr(FireRow) row = g_object_new (TYPE_FIRE_ROW, NULL);

	row->cells[0] = g_strdup (first);
	row->cells[1] = g_strdup (second);
	row->guid = g_strdup (guid);
	g_list_store_append (self->lines, row);
}

static void
fill_words (LrgEditorFirePanel *self)
{
	static const gchar *const weights[] = { "Good to know", "Warning", "Error" };
	guint                     i;

	g_list_store_remove_all (self->lines);
	if (self->view == VIEW_EVENTS && self->result != NULL)
	{
		JsonArray *all = json_object_get_array_member (result_of (self), "events");

		for (i = 0; i < json_array_get_length (all); i++)
		{
			JsonObject       *event = json_array_get_object_element (all, i);
			g_autofree gchar *when = clock_of (json_object_get_double_member (event, "time"));

			add_line (self, when, json_object_get_string_member (event, "text"), json_object_get_string_member_with_default (event, "node", NULL));
		}
	}
	else if (self->view == VIEW_PROBLEMS && editor_of (self) != NULL)
	{
		g_autoptr(GArray) findings = editor_fire_check (editor_of (self), lrg_editor_app_get_project_dir (self->app), NULL);

		for (i = 0; i < findings->len; i++)
		{
			const EditorVehicleFinding *finding = &g_array_index (findings, EditorVehicleFinding, i);

			add_line (self, weights[finding->weight], finding->text, *finding->guid != '\0' ? finding->guid : NULL);
		}
	}
	lrg_table_set_column_title (self->words, 0, self->view == VIEW_PROBLEMS ? "Severity" : "Time");
	lrg_table_set_column_title (self->words, 1, self->view == VIEW_PROBLEMS ? "What will not work" : "What happens");
}

/* ==========================================================================
 * The words under them
 * ========================================================================== */

/* The fire in the level that plays; NULL when there is none */
static LrgFlameComponent *
playing (LrgEditorFirePanel *self,
         LrgNode            *node)
{
	LrgWorld3D   *world = self->app != NULL && self->app->play != NULL && lrg_editor_play_session_is_playing (self->app->play)
	                        ? lrg_editor_play_session_get_world3d (self->app->play) : NULL;
	LrgEntity3D  *entity = world != NULL && node != NULL ? lrg_world3d_find_by_guid (world, lrg_node_get_guid (node)) : NULL;
	LrgComponent *found = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_FLAME_COMPONENT) : NULL;

	return found != NULL ? LRG_FLAME_COMPONENT (found) : NULL;
}

static gchar *
describe_playing (LrgFlameComponent *flame)
{
	static const gchar *const phases[] = { "It does not burn", "It burns", "It glows without flames, for want of air", "It is burnt out" };
	gdouble                   flux, air, burnt;
	const gdouble             watts = lrg_flame_component_get_heat (flame, &flux, &air, &burnt);
	g_autofree gchar         *heat = heat_of (watts);

	return g_strdup_printf ("%s: %s, with air for %.0f %% of its gas\n%.1f kW/m2 shine on it from what is hot round it, %.2f kg are gone", phases[MIN ((guint) lrg_flame_component_get_phase (flame), 3u)],
	                        heat, 100.0 * air, 1e-3 * flux, burnt);
}

static gchar *
describe_facts (LrgNode *node)
{
	EditorFireThing   thing;
	EditorFireFacts   facts;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *at_20 = NULL, *at_50 = NULL, *ends = NULL, *burns = NULL;

	editor_fire_read (editor_fire_desc (node), &thing);
	if (!editor_fire_work_out (&thing, &facts, &error))
		return g_strdup_printf ("It burns as wood: %s", error->message);
	at_20 = span_of (facts.ignition[1]);
	at_50 = span_of (facts.ignition[3]);
	ends = span_of (facts.lasts);
	burns = isfinite (facts.lasts) ? g_strdup_printf ("it burns for %s", ends) : g_strdup ("it burns without end");
	return g_strdup_printf ("%.1f MJ/kg, %.1f %% of it soot. Flames of %.1f m, %.2g MW from each m2; %s\n"
	                        "Catches fire above %.0f kW/m2, at 20 after %s, at 50 after %s. Shines %.1f kW/m2 at 1 m, %.1f at 2 m, %.1f at 4 m",
	                        1e-6 * facts.fuel.heat, 100.0 * facts.fuel.smoke, facts.height, 1e-6 * thing.watts / MAX (facts.area, 1e-9), burns, 1e-3 * facts.spec.critical, at_20, at_50,
	                        1e-3 * facts.flux[1], 1e-3 * facts.flux[2], 1e-3 * facts.flux[3]);
}

static gchar *
describe_run (LrgEditorFirePanel *self)
{
	JsonObject       *o = result_of (self);
	g_autofree gchar *when = NULL;

	if (o == NULL)
		return g_strdup ("Nothing was lit yet: select a fire and press Run.");
	if (!json_object_has_member (o, "flashover"))
		return g_strdup (json_object_get_string_member (o, "no_flashover"));
	when = clock_of (json_object_get_double_member (o, "flashover"));
	return g_strdup_printf ("Flashover at %s: hot smoke lights all that can burn. Nobody gets out of that room after it.", when);
}

/* the text of the row that is selected among events and problems, else NULL */
static const gchar *
chosen_line (LrgEditorFirePanel *self)
{
	const guint        at = lrg_table_get_selected (self->words);
	g_autoptr(FireRow) row = at < g_list_model_get_n_items (G_LIST_MODEL (self->lines)) ? g_list_model_get_item (G_LIST_MODEL (self->lines), at) : NULL;

	/* the list holds it */
	return row != NULL ? row->cells[1] : NULL;
}

static void
say (LrgEditorFirePanel *self,
     LrgNode            *node)
{
	LrgFlameComponent *flame = playing (self, node);
	g_autofree gchar  *text = NULL;

	self->played = flame != NULL;
	if (flame != NULL)
		text = describe_playing (flame);
	else if (self->told != NULL)
		text = g_strdup (self->told);
	else if (self->view == VIEW_EVENTS)
		text = describe_run (self);
	else if (self->view == VIEW_PROBLEMS)
	{
		text = g_strdup (chosen_line (self));
		if (text == NULL)
			text = g_list_model_get_n_items (G_LIST_MODEL (self->lines)) == 0 ? g_strdup ("Nothing is wrong.") : g_strdup ("Click one to select its node.");
	}
	else if (editor_fire_of (node) != NULL)
		text = describe_facts (node);
	else
		text = g_strdup (node != NULL && lrg_node_get_parent (node) != NULL ? "No flame3d yet: choose a thing, and the node burns like one." : "Select a fire, or a node that shall be one.");
	if (g_strcmp0 (lrg_label_get_text (self->footer), text) == 0)
		return;
	lrg_label_set_text (self->footer, text);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

static void
look (LrgEditorFirePanel *self)
{
	LrgNode       *node = current (self);
	LrgNode       *fire = editor_fire_of (node);
	const gboolean thing = node != NULL && lrg_node_get_parent (node) != NULL;
	guint          i;

	self->busy = TRUE;
	fill_fires (self, fire != NULL ? lrg_node_get_guid (fire) : NULL);
	if (self->view != VIEW_FIRES)
		fill_words (self);
	self->busy = FALSE;
	for (i = 0; self->chips[i] != NULL; i++)
		lrg_widget_set_enabled (self->chips[i], thing);
	lrg_widget_set_enabled (self->light, fire != NULL);
	editor_chip_set_checked (self->light, fire != NULL && editor_fire_is_on (editor_fire_desc (fire), "lit"));
	say (self, node);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

static void
show_view (LrgEditorFirePanel *self,
           View                view)
{
	guint i;

	self->view = view;
	for (i = 0; i < N_VIEWS; i++)
		editor_chip_set_checked (self->views[i], i == (guint) view);
	look (self);
}

/* ==========================================================================
 * The job
 * ========================================================================== */

/* What its button does next */
static void
say_run (LrgEditorFirePanel *self,
         gboolean            running)
{
	editor_chip_set_icon (self->run, running ? LRG_ICON_STOP : LRG_ICON_PLAY);
	editor_chip_set_label (self->run, running ? "Stop" : "Run");
}

/* Looks after the last run, whoever started it. */
static void
follow_job (LrgEditorFirePanel *self)
{
	LrgEditorJob     *job = editor_of (self) != NULL ? editor_fire_last_run (editor_of (self)) : NULL;
	const guint       id = job != NULL ? lrg_editor_job_get_id (job) : 0;
	LrgEditorJobState state;

	if (job == NULL || id == self->forgotten || (id == self->job && !self->running))
		return;
	state = lrg_editor_job_get_state (job);
	if (id != self->job)
	{
		forget_run (self);
		self->job = id;
		self->running = TRUE;
		say_run (self, TRUE);
		look (self);
	}
	g_clear_pointer (&self->told, g_free);
	if (state == LRG_EDITOR_JOB_RUNNING)
	{
		g_autofree gchar *stage = lrg_editor_job_dup_stage (job);

		self->told = g_strdup (stage != NULL ? stage : "Making the level");
		return;
	}
	self->running = FALSE;
	say_run (self, FALSE);
	if (state == LRG_EDITOR_JOB_DONE)
	{
		self->result = lrg_editor_job_dup_result (job);
		if (self->result != NULL)
			read_moments (self);
		show_view (self, VIEW_EVENTS);
		return;
	}
	self->told = state == LRG_EDITOR_JOB_CANCELLED ? g_strdup ("It was stopped.") : g_strdup (lrg_editor_job_get_error (job));
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

/* ==========================================================================
 * The chart
 * ========================================================================== */

/* round numbers for the top of a scale */
static gdouble
round_up (gdouble x)
{
	static const gdouble steps[] = { 1.0, 1.5, 2.0, 3.0, 4.0, 5.0, 6.0, 8.0, 10.0 };
	const gdouble        ten = pow (10.0, floor (log10 (MAX (x, 1e-3))));
	guint                i;

	for (i = 0; i + 1u < G_N_ELEMENTS (steps) && steps[i] * ten < x; i++)
		;
	return steps[i] * ten;
}

static gdouble
value_of (const Moment *moment,
          gboolean      heat)
{
	return heat ? moment->watts : moment->hot;
}

/* One of the two: heat, or the hottest room.  Each has a scale of its own. */
static void
paint_one (LrgEditorFirePanel *self,
           LrgTheme           *theme,
           LrgPaintList       *list,
           gboolean            heat,
           gfloat              x,
           gfloat              y,
           gfloat              width,
           gfloat              height)
{
	const gfloat      fs = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL);
	const GrlColor   *muted = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT_MUTED);
	const GrlColor   *line = lrg_theme_get_color (theme, heat ? LRG_THEME_COLOR_ACCENT : LRG_THEME_COLOR_DANGER);
	GrlFont          *font = lrg_theme_get_ui_font (theme);
	GrlColor          back = *lrg_theme_get_color (theme, LRG_THEME_COLOR_TRACK);
	GrlColor          grid = *muted;
	const Moment     *all = (const Moment *) (gconstpointer) self->moments->data;
	const guint       n = self->moments->len;
	const gfloat      left = x + 8.0f, wide = width - 16.0f, top = y + fs + 12.0f, high = height - 2.0f * fs - 22.0f;
	gdouble           most = 0.0, scale, end, every;
	g_autofree gchar *title = NULL;
	gfloat            px, py;
	guint             i;

	back.a = (guint8) (back.a / 2);
	grid.a = (guint8) (grid.a / 4);
	lrg_paint_list_rect (list, x, y, width, height, lrg_theme_get_metric (theme, LRG_THEME_METRIC_CORNER_RADIUS), &back);
	if (high < 8.0f || wide < 40.0f)
		return;
	for (i = 0; i < n; i++)
		most = fmax (most, value_of (&all[i], heat));
	if (n < 2u || !(most > 0.0))
	{
		lrg_paint_list_text (list, font, n < 2u ? heat ? "Heat over time" : "Hottest room over time" : heat ? "No heat" : "No room that gets hot", left, y + 5.0f, fs, 0.0f, muted);
		return;
	}
	scale = round_up (most);
	end = MAX (all[n - 1u].time, 1e-3);
	/* a line for each so many seconds, no more than there is room for */
	for (every = 15.0; end / every > (gdouble) wide / 48.0; every *= 2.0)
		;
	for (i = 0; i * every <= end; i++)
	{
		const gfloat      at = left + wide * (gfloat) (i * every / end);
		g_autofree gchar *when = clock_of (i * every);

		lrg_paint_list_line (list, at, top, at, top + high, 1.0f, &grid);
		if (at + 2.2f * fs < x + width)
			lrg_paint_list_text (list, font, when, at + 2.0f, top + high + 3.0f, fs, 0.0f, muted);
	}
	lrg_paint_list_line (list, left, top + high, left + wide, top + high, 1.0f, &grid);
	/* the top of the scale and half of it, where that can be read */
	for (i = 1; high > 5.0f * fs && i <= 2u; i++)
	{
		const gdouble     value = 0.5 * i * scale;
		const gfloat      at = top + high * (1.0f - 0.5f * (gfloat) i);
		g_autofree gchar *much = heat ? heat_of (value) : g_strdup_printf ("%.0f °C", value);

		lrg_paint_list_line (list, left, at, left + wide, at, 1.0f, &grid);
		lrg_paint_list_text (list, font, much, left + 3.0f, at + 1.0f, fs, 0.0f, muted);
	}
	/* the flashover, for both */
	if (json_object_has_member (result_of (self), "flashover"))
	{
		const gfloat at = left + wide * (gfloat) (json_object_get_double_member (result_of (self), "flashover") / end);

		lrg_paint_list_line (list, at, top, at, top + high, 1.5f, lrg_theme_get_color (theme, LRG_THEME_COLOR_WARNING));
	}
	for (i = 1; i < n; i++)
	{
		const gdouble a = value_of (&all[i - 1u], heat), b = value_of (&all[i], heat);

		if (isfinite (a) && isfinite (b))
			lrg_paint_list_line (list, left + wide * (gfloat) (all[i - 1u].time / end), top + high * (gfloat) (1.0 - MAX (a, 0.0) / scale), left + wide * (gfloat) (all[i].time / end),
			                     top + high * (gfloat) (1.0 - MAX (b, 0.0) / scale), 2.0f, line);
	}
	/* what it was where one points */
	if (lrg_paint_list_get_pointer (list, &px, &py) && px >= left && px <= left + wide && py >= y && py <= y + height)
	{
		const Moment     *near = &all[MIN ((guint) ((px - left) / wide * (gfloat) (n - 1u) + 0.5f), n - 1u)];
		const gdouble     value = value_of (near, heat);
		g_autofree gchar *when = clock_of (near->time);
		g_autofree gchar *much = heat_of (near->watts);

		if (isfinite (value))
			lrg_paint_list_circle (list, left + wide * (gfloat) (near->time / end), top + high * (gfloat) (1.0 - MAX (value, 0.0) / scale), 3.5f, line);
		title = heat || !isfinite (value) ? g_strdup_printf ("%s: %s", when, much) : g_strdup_printf ("%s: %.0f °C, %.0f %% oxygen", when, near->hot, near->oxygen);
	}
	else
	{
		g_autofree gchar *much = heat_of (most);

		title = heat ? g_strdup_printf ("Heat, up to %s", much) : g_strdup_printf ("Hottest room, up to %.0f °C", most);
	}
	lrg_paint_list_push_clip (list, x, y, width, height);
	lrg_paint_list_text (list, font, title, left, y + 5.0f, fs, 0.0f, line);
	lrg_paint_list_pop_clip (list);
}

static void
paint_chart (LrgCustomWidget *widget,
             LrgPaintList    *list,
             gfloat           x,
             gfloat           y,
             gfloat           width,
             gfloat           height,
             gpointer         user_data)
{
	LrgEditorFirePanel *self = user_data;
	LrgTheme           *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	const gfloat        gap = 6.0f;
	const gfloat        half = 0.5f * (width - gap);

	paint_one (self, theme, list, TRUE, x, y, half, height);
	paint_one (self, theme, list, FALSE, x + half + gap, y, half, height);
}

/* ==========================================================================
 * Widget
 * ========================================================================== */

static void
complain (LrgEditorFirePanel *self,
          const GError       *error)
{
	if (self->app != NULL && error != NULL)
		editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "%s", error->message);
}

static void
on_chip (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorFirePanel     *self = user_data;
	g_autoptr(GError)       error = NULL;
	guint                   i, n;
	const EditorFirePreset *presets = editor_fire_presets (&n);

	for (i = 0; i < MIN (n, MOST_THINGS - 1u); i++)
		if (self->chips[i] == chip && !lrg_editor_fire_panel_give (self, presets[i].name, &error))
			complain (self, error);
}

/* Lights the selected one or puts it out: in the level that plays, else in the one that is made */
static void
on_light (LrgWidget *chip,
          gpointer   user_data)
{
	LrgEditorFirePanel *self = user_data;
	LrgNode            *node = editor_fire_of (current (self));
	LrgFlameComponent  *flame = playing (self, node);
	guint               index = 0;
	g_auto(GValue)      lit = G_VALUE_INIT;

	(void) chip;
	if (node == NULL)
	{
		if (self->app != NULL)
			editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "Select a fire first: a node with a flame3d");
		return;
	}
	if (flame != NULL)
	{
		if (lrg_flame_component_get_phase (flame) == LRG_BURN_PHASE_BURNING)
			lrg_flame_component_put_out (flame);
		else if (!lrg_flame_component_light (flame))
			editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "Nothing is left of it that could burn");
		return;
	}
	(void) g_ptr_array_find (lrg_node_get_components (node), editor_fire_desc (node), &index);
	g_value_init (&lit, G_TYPE_BOOLEAN);
	g_value_set_boolean (&lit, !editor_fire_is_on (editor_fire_desc (node), "lit"));
	(void) lrg_editor_set_component_value (editor_of (self), node, index, "lit", &lit, FALSE);
	self->stale = TRUE;
}

static void
on_run (LrgWidget *button,
        gpointer   user_data)
{
	LrgEditorFirePanel *self = user_data;
	LrgEditorJob       *job = editor_of (self) != NULL ? lrg_editor_job_find_running (editor_of (self), EDITOR_FIRE_RUN) : NULL;
	g_autoptr(GError)   error = NULL;

	(void) button;
	if (job != NULL)
		(void) lrg_editor_job_cancel (job);
	else if (!lrg_editor_fire_panel_run (self, 0.0, &error))
		complain (self, error);
}

static void
on_view (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorFirePanel *self = user_data;
	guint               i;

	for (i = 0; i < N_VIEWS; i++)
		if (self->views[i] == chip)
			show_view (self, (View) i);
}

/* who clicks a line means its node */
static void
on_row (LrgEditorFirePanel *self,
        LrgTable           *table)
{
	GListModel        *model = lrg_table_get_model (table);
	const guint        at = lrg_table_get_selected (table);
	LrgEditor         *editor = editor_of (self);
	g_autoptr(FireRow) row = NULL;
	LrgNode           *node;

	if (self->busy || editor == NULL || at >= g_list_model_get_n_items (model))
		return;
	row = g_list_model_get_item (model, at);
	node = row->guid != NULL ? lrg_editor_find_node (editor, row->guid) : NULL;
	if (node != NULL)
		lrg_editor_select (editor, node, FALSE);
	say (self, current (self));
}

static void
on_changed (LrgEditorFirePanel *self)
{
	self->stale = TRUE;
}

/* what came of another level says nothing of this one */
static void
on_replaced (LrgEditorFirePanel *self)
{
	self->forgotten = self->job;
	self->running = FALSE;
	say_run (self, FALSE);
	forget_run (self);
	self->stale = TRUE;
}

static void
follow (LrgEditorFirePanel *self,
        gfloat              delta)
{
	LrgEditor   *editor = editor_of (self);
	LrgNode     *node = current (self);
	const gchar *guid = node != NULL ? lrg_node_get_guid (node) : NULL;

	if (editor != self->editor)
	{
		if (self->editor != NULL)
		{
			g_signal_handler_disconnect (self->editor, self->hears);
			g_signal_handler_disconnect (self->editor, self->hears_level);
		}
		g_set_weak_pointer (&self->editor, editor);
		if (editor != NULL)
		{
			self->hears = g_signal_connect_object (editor, "changed", G_CALLBACK (on_changed), self, G_CONNECT_SWAPPED);
			self->hears_level = g_signal_connect_object (editor, "level-replaced", G_CALLBACK (on_replaced), self, G_CONNECT_SWAPPED);
		}
		self->stale = TRUE;
	}
	if (self->stale)
	{
		self->stale = FALSE;
		g_set_str (&self->shown, guid);
		look (self);
	}
	else if (g_strcmp0 (guid, self->shown) != 0)
	{
		g_set_str (&self->shown, guid);
		/* a line of events or problems stays selected when its node is */
		if (self->view == VIEW_FIRES)
			look (self);
	}
	/* four times a second is as fast as one reads */
	self->looks -= delta;
	if (self->looks > 0.0f)
		return;
	self->looks = 0.25f;
	follow_job (self);
	say (self, current (self));
}

static gboolean
lrg_editor_fire_panel_step (LrgWidget *widget,
                            gfloat     delta)
{
	if (lrg_widget_get_width (widget) > 0.0f && lrg_widget_get_height (widget) > 0.0f)
		follow (LRG_EDITOR_FIRE_PANEL (widget), delta);
	return FALSE;
}

static void
lrg_editor_fire_panel_layout_children (LrgContainer *container)
{
	LrgEditorFirePanel *self = LRG_EDITOR_FIRE_PANEL (container);
	const gfloat        pad = 8.0f;
	const gfloat        gap = 6.0f;
	const gfloat        inner = MAX (0.0f, lrg_widget_get_width (LRG_WIDGET (self)) - 2.0f * pad);
	LrgWidget          *table;
	gfloat              bottom = lrg_widget_get_height (LRG_WIDGET (self)) - pad;
	gfloat              y = pad;
	gfloat              tw, th, dw, dh, left;
	gboolean            room, wide;

	/* children are added one by one in init(): the footer is the last */
	if (self->footer == NULL)
		return;
	/* both bars side by side, or one under the other */
	lrg_widget_get_preferred_size (self->things, &tw, &th);
	lrg_widget_get_preferred_size (self->doing, &dw, &dh);
	if (tw + 2.0f * gap + dw <= inner)
	{
		const gfloat high = MAX (th, dh);

		lrg_widget_place_in_slot (self->things, pad, y, tw, high);
		lrg_widget_place_in_slot (self->doing, pad + inner - dw, y, dw, high);
		y += high + gap;
	}
	else
	{
		lrg_widget_place_in_slot (self->things, pad, y, MIN (tw, inner), th);
		y += th + gap;
		lrg_widget_place_in_slot (self->doing, pad, y, MIN (dw, inner), dh);
		y += dh + gap;
	}
	lrg_widget_get_preferred_size (LRG_WIDGET (self->footer), &tw, &th);
	/* in a low panel the table comes first */
	room = bottom - y - th - gap >= MIN_TABLE_H;
	lrg_widget_set_visible (LRG_WIDGET (self->footer), room);
	if (room)
	{
		lrg_widget_place_in_slot (LRG_WIDGET (self->footer), pad, bottom - th, inner, th);
		bottom -= th + gap;
	}
	/* problems are long lines, and nothing of them is in the chart */
	table = LRG_WIDGET (self->view == VIEW_FIRES ? self->fires : self->words);
	left = self->view == VIEW_PROBLEMS ? inner : floorf (0.48f * inner);
	wide = inner - left - gap >= MIN_CHART_W;
	if (!wide)
		left = inner;
	lrg_widget_set_visible (LRG_WIDGET (self->fires), self->view == VIEW_FIRES);
	lrg_widget_set_visible (LRG_WIDGET (self->words), self->view != VIEW_FIRES);
	lrg_widget_set_visible (self->chart, wide);
	lrg_widget_place_in_slot (table, pad, y, left, MAX (0.0f, bottom - y));
	if (wide)
		lrg_widget_place_in_slot (self->chart, pad + left + gap, y, inner - left - gap, MAX (0.0f, bottom - y));
}

static void
lrg_editor_fire_panel_dispose (GObject *object)
{
	LrgEditorFirePanel *self = LRG_EDITOR_FIRE_PANEL (object);

	if (self->editor != NULL)
	{
		g_signal_handler_disconnect (self->editor, self->hears);
		g_signal_handler_disconnect (self->editor, self->hears_level);
	}
	g_clear_weak_pointer (&self->editor);
	g_clear_weak_pointer (&self->app);
	self->busy = TRUE;
	g_clear_object (&self->rows);
	g_clear_object (&self->lines);
	g_clear_pointer (&self->result, json_node_unref);
	G_OBJECT_CLASS (lrg_editor_fire_panel_parent_class)->dispose (object);
}

static void
lrg_editor_fire_panel_finalize (GObject *object)
{
	LrgEditorFirePanel *self = LRG_EDITOR_FIRE_PANEL (object);

	g_free (self->shown);
	g_free (self->told);
	g_array_unref (self->moments);
	G_OBJECT_CLASS (lrg_editor_fire_panel_parent_class)->finalize (object);
}

static void
lrg_editor_fire_panel_class_init (LrgEditorFirePanelClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_editor_fire_panel_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_editor_fire_panel_finalize;
	LRG_WIDGET_CLASS (klass)->step = lrg_editor_fire_panel_step;
	LRG_CONTAINER_CLASS (klass)->layout_children = lrg_editor_fire_panel_layout_children;
}

static void
add_to (LrgContainer *box,
        LrgWidget    *child)
{
	lrg_container_add_child (box, child);
	g_object_unref (child);
}

static LrgWidget *
new_bar (LrgEditorFirePanel *self,
         const gchar        *name)
{
	LrgWidget *bar = LRG_WIDGET (lrg_hbox_new ());

	lrg_widget_set_name (bar, name);
	lrg_container_set_spacing (LRG_CONTAINER (bar), 6.0f);
	add_to (LRG_CONTAINER (self), bar);
	return bar;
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
	return g_strdup (EDITOR_FIRE_ROW (item)->cells[GPOINTER_TO_UINT (user_data)]);
}

static LrgTable *
new_table (LrgEditorFirePanel *self,
           const gchar        *name,
           GListStore         *rows)
{
	LrgTable *table = lrg_table_new ();

	lrg_widget_set_name (LRG_WIDGET (table), name);
	lrg_table_set_model (table, G_LIST_MODEL (rows));
	g_signal_connect_object (table, "selection-changed", G_CALLBACK (on_row), self, G_CONNECT_SWAPPED);
	add_to (LRG_CONTAINER (self), LRG_WIDGET (table));
	return table;
}

static void
lrg_editor_fire_panel_init (LrgEditorFirePanel *self)
{
	static const gchar *const  titles[COLUMNS] = { "Fire", "Burns", "Heat", "At first", "Caught", "Peak" };
	static const gfloat        widths[COLUMNS] = { 100.0f, 116.0f, 74.0f, 78.0f, 72.0f, 74.0f };
	static const gchar *const  views[N_VIEWS] = { "Fires", "Events", "Problems" };
	static const gchar *const  view_names[N_VIEWS] = { "fire-view-fires", "fire-view-events", "fire-view-problems" };
	const LrgCustomWidgetFuncs funcs = { .paint = paint_chart };
	const EditorFirePreset    *presets;
	LrgLabel                  *footer;
	LrgWidget                 *label;
	guint                      i, n;

	self->rows = g_list_store_new (TYPE_FIRE_ROW);
	self->lines = g_list_store_new (TYPE_FIRE_ROW);
	self->moments = g_array_new (FALSE, TRUE, sizeof (Moment));
	self->stale = TRUE;
	lrg_widget_set_name (LRG_WIDGET (self), "fire-panel");
	self->things = new_bar (self, "fire-things");
	presets = editor_fire_presets (&n);
	for (i = 0; i < MIN (n, MOST_THINGS - 1u); i++)
	{
		g_autofree gchar *name = g_strdup_printf ("fire-is-%s", presets[i].name);

		self->chips[i] = editor_chip_new (name, LRG_ICON_NONE, presets[i].label, on_chip, self);
		add_to (LRG_CONTAINER (self->things), self->chips[i]);
	}
	self->light = editor_chip_new ("fire-light", LRG_ICON_NONE, "Lit", on_light, self);
	add_to (LRG_CONTAINER (self->things), self->light);
	self->doing = new_bar (self, "fire-doing");
	self->seconds = lrg_spin_box_new_with_range (10.0, EDITOR_FIRE_MOST_SECONDS, 30.0);
	lrg_spin_box_set_digits (self->seconds, 0);
	lrg_spin_box_set_value (self->seconds, EDITOR_FIRE_SECONDS);
	lrg_widget_set_name (LRG_WIDGET (self->seconds), "fire-seconds");
	lrg_widget_set_min_size (LRG_WIDGET (self->seconds), 128.0f, 0.0f);
	add_to (LRG_CONTAINER (self->doing), LRG_WIDGET (self->seconds));
	label = LRG_WIDGET (lrg_label_new ("s"));
	lrg_widget_set_valign (label, LRG_ALIGN_CENTER);
	add_to (LRG_CONTAINER (self->doing), label);
	self->run = editor_chip_new ("fire-run", LRG_ICON_PLAY, "Run", on_run, self);
	add_to (LRG_CONTAINER (self->doing), self->run);
	for (i = 0; i < N_VIEWS; i++)
	{
		self->views[i] = editor_chip_new (view_names[i], LRG_ICON_NONE, views[i], on_view, self);
		add_to (LRG_CONTAINER (self->doing), self->views[i]);
	}
	editor_chip_set_checked (self->views[VIEW_FIRES], TRUE);
	self->fires = new_table (self, "fire-table", self->rows);
	for (i = 0; i < COLUMNS; i++)
		lrg_table_add_column (self->fires, titles[i], cell, GUINT_TO_POINTER (i), NULL, widths[i],
		                      i == 0 ? LRG_TABLE_COLUMN_RESIZABLE | LRG_TABLE_COLUMN_EXPAND : LRG_TABLE_COLUMN_RESIZABLE);
	self->words = new_table (self, "fire-words", self->lines);
	lrg_table_add_column (self->words, "Time", cell, GUINT_TO_POINTER (0u), NULL, 104.0f, LRG_TABLE_COLUMN_RESIZABLE);
	lrg_table_add_column (self->words, "What happens", cell, GUINT_TO_POINTER (1u), NULL, 200.0f, LRG_TABLE_COLUMN_RESIZABLE | LRG_TABLE_COLUMN_EXPAND);
	lrg_widget_set_visible (LRG_WIDGET (self->words), FALSE);
	self->chart = LRG_WIDGET (lrg_custom_widget_new ());
	lrg_widget_set_name (self->chart, "fire-chart");
	lrg_custom_widget_set_funcs (LRG_CUSTOM_WIDGET (self->chart), &funcs, self, NULL);
	add_to (LRG_CONTAINER (self), self->chart);
	footer = lrg_label_new ("");
	lrg_widget_set_name (LRG_WIDGET (footer), "fire-advice");
	lrg_widget_add_class (LRG_WIDGET (footer), "dim-label");
	add_to (LRG_CONTAINER (self), LRG_WIDGET (footer));
	self->footer = footer;
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

/* The one that is docked in @app, raised; NULL for none */
static LrgEditorFirePanel *
raise_panel (gpointer app)
{
	LrgDockPanel *panel = lrg_dock_area_get_panel (lrg_editor_app_get_dock (LRG_EDITOR_APP (app)), LRG_EDITOR_FIRE_PANEL_ID);

	editor_app_show_panel (LRG_EDITOR_APP (app), LRG_EDITOR_FIRE_PANEL_ID);
	return panel != NULL ? LRG_EDITOR_FIRE_PANEL (lrg_dock_panel_get_child (panel)) : NULL;
}

static void
a_show (gpointer data)
{
	(void) raise_panel (data);
}

static void
a_run (gpointer data)
{
	LrgEditorFirePanel *self = raise_panel (data);

	if (self != NULL)
		on_run (self->run, self);
}

static void
a_light (gpointer data)
{
	LrgEditorFirePanel *self = raise_panel (data);

	if (self != NULL)
		on_light (self->light, self);
}

static void
a_fires (gpointer data)
{
	LrgEditorFirePanel *self = raise_panel (data);

	if (self != NULL)
		show_view (self, VIEW_FIRES);
}

static void
a_events (gpointer data)
{
	LrgEditorFirePanel *self = raise_panel (data);

	if (self != NULL)
		show_view (self, VIEW_EVENTS);
}

static void
a_problems (gpointer data)
{
	LrgEditorFirePanel *self = raise_panel (data);

	if (self != NULL)
		show_view (self, VIEW_PROBLEMS);
}

static void
give_by_action (gpointer     data,
                const gchar *thing)
{
	LrgEditorFirePanel *self = raise_panel (data);
	g_autoptr(GError)   error = NULL;

	if (self != NULL && !lrg_editor_fire_panel_give (self, thing, &error))
		complain (self, error);
}

/* an action brings nothing along but the application */
static void a_candle   (gpointer data) { give_by_action (data, "candle"); }
static void a_torch    (gpointer data) { give_by_action (data, "torch"); }
static void a_log      (gpointer data) { give_by_action (data, "log"); }
static void a_dustbin  (gpointer data) { give_by_action (data, "dustbin"); }
static void a_armchair (gpointer data) { give_by_action (data, "armchair"); }
static void a_sofa     (gpointer data) { give_by_action (data, "sofa"); }
static void a_car      (gpointer data) { give_by_action (data, "car"); }

LrgEditorFirePanel *
lrg_editor_fire_panel_new (LrgEditorApp *app)
{
	LrgEditorActions   *actions;
	LrgEditorFirePanel *self;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);
	self = g_object_new (LRG_TYPE_EDITOR_FIRE_PANEL, NULL);
	g_set_weak_pointer (&self->app, app);
	actions = lrg_editor_app_get_actions (app);
	lrg_editor_actions_add (actions, "fire.show-panel", "Fire Panel", "Fire", NULL, a_show, NULL, NULL, app);
	lrg_editor_actions_add (actions, "fire.run", "What Happens If This Is Lit", "Fire", NULL, a_run, NULL, NULL, app);
	lrg_editor_actions_add (actions, "fire.light", "Light It or Put It Out", "Fire", NULL, a_light, NULL, NULL, app);
	lrg_editor_actions_add (actions, "fire.fires", "The Fires of the Level", "Fire", NULL, a_fires, NULL, NULL, app);
	lrg_editor_actions_add (actions, "fire.events", "What Happened in the Fire", "Fire", NULL, a_events, NULL, NULL, app);
	lrg_editor_actions_add (actions, "fire.problems", "What Is Wrong with the Fires", "Fire", NULL, a_problems, NULL, NULL, app);
	lrg_editor_actions_add (actions, "fire.give-candle", "Burn Like a Candle", "Fire", NULL, a_candle, NULL, NULL, app);
	lrg_editor_actions_add (actions, "fire.give-torch", "Burn Like a Torch", "Fire", NULL, a_torch, NULL, NULL, app);
	lrg_editor_actions_add (actions, "fire.give-log", "Burn Like a Log", "Fire", NULL, a_log, NULL, NULL, app);
	lrg_editor_actions_add (actions, "fire.give-dustbin", "Burn Like a Dustbin", "Fire", NULL, a_dustbin, NULL, NULL, app);
	lrg_editor_actions_add (actions, "fire.give-armchair", "Burn Like an Armchair", "Fire", NULL, a_armchair, NULL, NULL, app);
	lrg_editor_actions_add (actions, "fire.give-sofa", "Burn Like a Sofa", "Fire", NULL, a_sofa, NULL, NULL, app);
	lrg_editor_actions_add (actions, "fire.give-car", "Burn Like a Car", "Fire", NULL, a_car, NULL, NULL, app);
	return self;
}

gboolean
lrg_editor_fire_panel_give (LrgEditorFirePanel  *self,
                            const gchar         *thing,
                            GError             **error)
{
	g_return_val_if_fail (LRG_IS_EDITOR_FIRE_PANEL (self), FALSE);
	g_return_val_if_fail (thing != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (editor_of (self) == NULL || !editor_fire_give (editor_of (self), current (self), thing, error))
		return FALSE;
	self->stale = TRUE;
	return TRUE;
}

gboolean
lrg_editor_fire_panel_run (LrgEditorFirePanel  *self,
                           gdouble              seconds,
                           GError             **error)
{
	LrgNode *node;

	g_return_val_if_fail (LRG_IS_EDITOR_FIRE_PANEL (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	if (editor_of (self) == NULL)
		return FALSE;
	if (!(seconds > 0.0))
		seconds = lrg_spin_box_get_value (self->seconds);
	node = editor_fire_of (current (self));
	/* some sixty points are a curve, and a short fire is looked at closely */
	if (editor_fire_run (editor_of (self), lrg_editor_app_get_project_dir (self->app), node, seconds, CLAMP (ceil (seconds / 60.0), 1.0, 30.0), error) == NULL)
		return FALSE;
	self->looks = 0.0f;
	return TRUE;
}

const gchar *
lrg_editor_fire_panel_get_advice (LrgEditorFirePanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_FIRE_PANEL (self), NULL);
	follow (self, 1.0f);
	return lrg_label_get_text (self->footer);
}
