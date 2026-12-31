/* lrg-editor-explosives-panel.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 *   +------------------------------------------------------------------+
 *   | [Frag] [Smoke] ... [100 kg] [Well]   [0] s of fire  [Run] ...    |
 *   +--------------------------------+---------------------------------+
 *   | Thing   What    Strength  ...  | Pressure by distance            |
 *   | Charge  charge  10 kg TNT      | \__  | lungs | eardrums | panes |
 *   | Well    well    380 MW         |     \______                     |
 *   +--------------------------------+---------------------------------+
 *   | what the selected one does, or what came of it                   |
 *   +------------------------------------------------------------------+
 */

#include "config.h"

#include <math.h>
#include <string.h>

#define LRG_EDITOR_PANEL_INTERNAL
#include "lrg-editor-explosives-panel.h"
#include "lrg-editor-app-private.h"
#include "../lrg-editor-blast-private.h"
#include "lrg-editor-console-panel.h"
#include "../../ui/lrg-custom-widget.h"
#include "../../ui/lrg-hbox.h"
#include "../../ui/lrg-label.h"
#include "../../ui/lrg-spin-box.h"
#include "../../ui/lrg-table.h"

#define MOST_THINGS (12u)
#define COLUMNS     (6u)
#define POINTS      (72u)       /* of the curve */
#define MOST_MARKS  (4u)
#define MIN_TABLE_H (76.0f)
#define MIN_CHART_W (260.0f)    /* below that there is only the table */

typedef enum
{
	VIEW_THINGS,
	VIEW_EVENTS,
	VIEW_PROBLEMS,
	N_VIEWS
} View;

/* A line of a table. */
#define TYPE_BLAST_ROW (blast_row_get_type ())
G_DECLARE_FINAL_TYPE (BlastRow, blast_row, EDITOR, BLAST_ROW, GObject)

struct _BlastRow
{
	GObject  parent_instance;
	gchar   *cells[COLUMNS];
	gchar   *guid;                /* of the node that it is about, or NULL */
};

G_DEFINE_FINAL_TYPE (BlastRow, blast_row, G_TYPE_OBJECT)

static void
blast_row_finalize (GObject *object)
{
	guint i;

	for (i = 0; i < COLUMNS; i++)
		g_free (EDITOR_BLAST_ROW (object)->cells[i]);
	g_free (EDITOR_BLAST_ROW (object)->guid);
	G_OBJECT_CLASS (blast_row_parent_class)->finalize (object);
}

static void
blast_row_class_init (BlastRowClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = blast_row_finalize;
}

static void
blast_row_init (BlastRow *self)
{
	(void) self;
}

/* What is drawn beside the table */
typedef enum
{
	CURVE_NONE,
	CURVE_PRESSURE,               /* kPa by metres from the charge */
	CURVE_NEEDS                   /* kg of TNT that put a well out, by metres from it */
} Curve;

typedef struct
{
	gdouble      at;              /* m */
	const gchar *name;
} Mark;

struct _LrgEditorExplosivesPanel
{
	LrgContainer      parent_instance;

	LrgEditorApp     *app;        /* weak */
	LrgEditor        *editor;     /* weak: whose signals we hear */
	gulong            hears;
	gulong            hears_level;
	gboolean          stale;
	gboolean          busy;       /* the rows change, nobody clicked */
	gchar            *shown;      /* GUID of the node */
	View              view;
	gfloat            looks;      /* s until the job is asked again */

	guint             job;        /* the last one that was seen */
	guint             forgotten;  /* one of a level that is closed */
	gboolean          running;
	gchar            *told;       /* how far it is, or why it failed */
	JsonNode         *result;     /* of the last run */

	/* of the selected one, worked out when it changes */
	gchar            *facts;      /* NULL for none */
	Curve             curve;
	gdouble           xs[POINTS]; /* m */
	gdouble           ys[POINTS]; /* kPa or kg */
	gdouble           ball;       /* m, 0 for none */
	Mark              marks[MOST_MARKS];
	guint             n_marks;

	LrgWidget        *things;
	LrgWidget        *chips[MOST_THINGS];
	LrgWidget        *doing;
	LrgSpinBox       *burns;
	LrgWidget        *run;
	LrgWidget        *views[N_VIEWS];
	LrgTable         *list;
	GListStore       *rows;       /* BlastRow */
	LrgTable         *words;      /* events or problems */
	GListStore       *lines;      /* BlastRow */
	LrgWidget        *chart;
	LrgLabel         *footer;
};

G_DEFINE_FINAL_TYPE (LrgEditorExplosivesPanel, lrg_editor_explosives_panel, LRG_TYPE_CONTAINER)

static LrgEditor *
editor_of (LrgEditorExplosivesPanel *self)
{
	return self->app != NULL ? lrg_editor_app_get_editor (self->app) : NULL;
}

/* what is meant: the thing at the selected node, or that node */
static LrgNode *
current (LrgEditorExplosivesPanel *self)
{
	LrgEditor *editor = editor_of (self);
	LrgNode   *node = editor != NULL ? lrg_editor_selection_get_primary (lrg_editor_get_selection (editor)) : NULL;
	LrgNode   *thing = editor_blast_of (node);

	return thing != NULL ? thing : node;
}

static gchar *
weight_of (gdouble kilograms)
{
	return kilograms < 0.1 ? g_strdup_printf ("%.1f g", 1e3 * kilograms) : kilograms < 1.0 ? g_strdup_printf ("%.0f g", 1e3 * kilograms)
	       : kilograms < 1000.0 ? g_strdup_printf ("%.3g kg", kilograms) : g_strdup_printf ("%.3g t", 1e-3 * kilograms);
}

static gchar *
metres_of (gdouble metres)
{
	return metres >= 1000.0 ? g_strdup_printf ("%.1f km", 1e-3 * metres) : metres >= 10.0 ? g_strdup_printf ("%.0f m", metres) : g_strdup_printf ("%.1f m", metres);
}

/* as long as somebody would say it */
static gchar *
span_of (gdouble seconds)
{
	return seconds < 90.0 ? g_strdup_printf ("%.0f s", seconds) : seconds < 600.0 ? g_strdup_printf ("%.1f min", seconds / 60.0)
	       : seconds < 5400.0 ? g_strdup_printf ("%.0f min", seconds / 60.0) : g_strdup_printf ("%.0f h", seconds / 3600.0);
}

static gchar *
pressure_of (gdouble kilopascals)
{
	return kilopascals >= 1000.0 ? g_strdup_printf ("%.3g MPa", 1e-3 * kilopascals) : g_strdup_printf ("%.3g kPa", kilopascals);
}

/* ==========================================================================
 * What came of a run
 * ========================================================================== */

static void
forget_run (LrgEditorExplosivesPanel *self)
{
	g_clear_pointer (&self->result, json_node_unref);
	g_clear_pointer (&self->told, g_free);
}

static JsonObject *
result_of (LrgEditorExplosivesPanel *self)
{
	return self->result != NULL ? json_node_get_object (self->result) : NULL;
}

/* when the last run says that a node went off; NULL for nothing */
static gchar *
when_of (LrgEditorExplosivesPanel *self,
         const gchar              *guid)
{
	JsonArray *all = self->result != NULL ? json_object_get_array_member (result_of (self), "went_off") : NULL;
	guint      i;

	for (i = 0; all != NULL && i < json_array_get_length (all); i++)
	{
		JsonObject *one = json_array_get_object_element (all, i);

		if (g_strcmp0 (json_object_get_string_member (one, "node"), guid) == 0)
			return g_strdup_printf ("%.2f s", json_object_get_double_member (one, "time"));
	}
	return NULL;
}

/* ==========================================================================
 * The rows
 * ========================================================================== */

static void
fill_things (LrgEditorExplosivesPanel *self,
             const gchar              *selected)
{
	g_autoptr(GPtrArray) all = editor_of (self) != NULL ? editor_blast_in_level (editor_of (self)) : g_ptr_array_new ();
	guint                i;

	g_list_store_remove_all (self->rows);
	for (i = 0; i < all->len; i++)
	{
		LrgNode            *node = g_ptr_array_index (all, i);
		g_autoptr(BlastRow) row = g_object_new (TYPE_BLAST_ROW, NULL);
		EditorBlastThing    thing;

		(void) editor_blast_read (node, &thing);
		editor_blast_work_out (&thing);
		row->guid = g_strdup (lrg_node_get_guid (node));
		row->cells[0] = g_strdup (lrg_node_get_name (node) != NULL ? lrg_node_get_name (node) : "");
		row->cells[1] = g_strdup (editor_blast_say_kind (&thing));
		if (thing.tnt > 0.0)
		{
			g_autofree gchar *much = weight_of (thing.tnt);

			row->cells[2] = g_strdup_printf ("%s TNT", much);
			row->cells[3] = metres_of (thing.windows);
			row->cells[4] = metres_of (editor_blast_reach (thing.tnt, thing.burst, lrg_blast_get_effect_pressure ("eardrum-1")));
		}
		else if (thing.kind == EDITOR_BLAST_WELL)
			row->cells[2] = g_strdup_printf ("%.0f MW", 1e-6 * thing.jet.watts);
		else if (thing.rate > 0.0)
			row->cells[2] = g_strdup_printf ("%.3g g/s", thing.rate);
		row->cells[5] = when_of (self, row->guid);
		g_list_store_append (self->rows, row);
		if (g_strcmp0 (row->guid, selected) == 0)
			lrg_table_select (self->list, i);
	}
}

static void
add_line (LrgEditorExplosivesPanel *self,
          const gchar        *first,
          const gchar        *second,
          const gchar        *guid)
{
	g_autoptr(BlastRow) row = g_object_new (TYPE_BLAST_ROW, NULL);

	row->cells[0] = g_strdup (first);
	row->cells[1] = g_strdup (second);
	row->guid = g_strdup (guid);
	g_list_store_append (self->lines, row);
}

static void
fill_words (LrgEditorExplosivesPanel *self)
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
			const gdouble     time = json_object_get_double_member (event, "time");
			/* a wave is quick, a fire before it is not */
			g_autofree gchar *when = time < 0.0 ? g_strdup_printf ("%.0f s", time) : g_strdup_printf ("%.2f s", time);

			add_line (self, when, json_object_get_string_member (event, "text"), json_object_get_string_member_with_default (event, "node", NULL));
		}
	}
	else if (self->view == VIEW_PROBLEMS && editor_of (self) != NULL)
	{
		g_autoptr(GArray) findings = editor_blast_check (editor_of (self), lrg_editor_app_get_project_dir (self->app), NULL);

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
 * The selected one
 * ========================================================================== */

static void
add_mark (LrgEditorExplosivesPanel *self,
          gdouble                   at,
          const gchar              *name)
{
	if (!(at > 0.0) || !isfinite (at) || self->n_marks >= MOST_MARKS)
		return;
	self->marks[self->n_marks].at = at;
	self->marks[self->n_marks].name = name;
	self->n_marks++;
}

static void
say_blast (LrgEditorExplosivesPanel *self,
           LrgNode                  *node,
           const EditorBlastThing   *thing,
           GString                  *out)
{
	const gdouble     ears = editor_blast_reach (thing->tnt, thing->burst, lrg_blast_get_effect_pressure ("eardrum-1"));
	const gdouble     lungs = editor_blast_reach (thing->tnt, thing->burst, lrg_blast_get_effect_pressure ("lung"));
	g_autoptr(GArray) fires = editor_blast_fires (editor_of (self), node, thing);
	g_autofree gchar *worth = weight_of (thing->tnt), *panes = metres_of (thing->windows), *first = metres_of (ears), *second = metres_of (lungs), *ball = metres_of (thing->ball);
	const gdouble     from = 0.5 * thing->ball, to = 2.5 * thing->windows;
	guint             i;

	g_string_append_printf (out, "Worth %s of TNT. Half of all windows break to %s, eardrums to %s, lungs are harmed to %s; ball of fire of %s", worth, panes, first, second, ball);
	if (thing->blinds_to > 0.0)
		g_string_append_printf (out, "\nWho looks at it is blinded to %.0f m and deafened to %.0f m", thing->blinds_to, thing->deafens_to);
	if (thing->pieces > 0)
		g_string_append_printf (out, "\n%u pieces with %.0f m/s, %u of them followed: likely to hit within %.1f m, the heaviest harms to %.0f m", thing->pieces, thing->piece_speed, thing->flying,
		                        thing->likely_to, thing->harms_to);
	for (i = 0; i < fires->len && i < 3u; i++)
	{
		const EditorBlastFire *fire = &g_array_index (fires, EditorBlastFire, i);
		g_autofree gchar      *needs = weight_of (fire->needs), *off = metres_of (fire->distance), *spare = weight_of (fabs (thing->tnt - fire->needs));

		g_string_append_printf (out, "%s%s, %s off, ", i == 0 ? "\n" : "; ", lrg_node_get_name (fire->node) != NULL ? lrg_node_get_name (fire->node) : "a fire", off);
		if (fire->what.out)
			g_string_append_printf (out, "goes out: %s would do", needs);
		else if (fire->needs > 0.0)
			g_string_append_printf (out, "burns on: %s more would do", spare);
		else
			g_string_append (out, "burns on: 10 t would not do");
		if (fire->what.out && isfinite (fire->hot_after))
		{
			g_autofree gchar *hot = span_of (fire->hot_after);

			g_string_append_printf (out, ", but its steel lights it again after %s of fire", hot);
		}
	}
	if (fires->len > 3u)
		g_string_append_printf (out, "; and %u more", fires->len - 3u);
	/* the curve */
	self->curve = CURVE_PRESSURE;
	self->ball = thing->ball;
	for (i = 0; i < POINTS; i++)
	{
		LrgBlastWave wave;

		self->xs[i] = from * pow (to / from, (gdouble) i / (gdouble) (POINTS - 1u));
		(void) lrg_blast_wave_init (&wave, thing->tnt, self->xs[i], thing->burst);
		self->ys[i] = 1e-3 * wave.peak;
	}
	add_mark (self, lungs, "lungs");
	add_mark (self, ears, "eardrums");
	add_mark (self, editor_blast_reach (thing->tnt, thing->burst, lrg_blast_get_effect_pressure ("house-damaged")), "houses");
	add_mark (self, thing->windows, "windows");
}

static void
say_well (LrgEditorExplosivesPanel *self,
          const EditorBlastThing   *thing,
          GString                  *out)
{
	const LrgBlowoutJet *jet = &thing->jet;
	LrgSnuffFire         fire;
	guint                i;

	if (!(jet->oil > 0.0))
	{
		g_string_append (out, "Nothing comes out of it: say its barrels.");
		return;
	}
	g_string_append_printf (out, "%.1f kg/s of oil and %.1f of gas with %.0f m/s: a column of %.0f m. Lit, %.0f MW and flames of %.0f m", jet->oil, jet->gas, jet->speed, jet->height,
	                        1e-6 * jet->watts, jet->flame);
	if (thing->tnt_needed > 0.0)
	{
		g_autofree gchar *needs = weight_of (thing->tnt_needed);

		g_string_append_printf (out, "\n%s of TNT put it out from %.0f m", needs, EDITOR_BLAST_WELL_AWAY);
	}
	if (isfinite (thing->hot_after))
	{
		g_autofree gchar *hot = span_of (thing->hot_after), *cools = span_of (thing->cools_in);

		g_string_append_printf (out, "%sAfter %s of fire its steel lights it again; without water it takes %s to cool", thing->tnt_needed > 0.0 ? ". " : "\n", hot, cools);
	}
	self->curve = CURVE_NEEDS;
	lrg_snuff_fire_init (&fire, jet->watts, thing->well.bore);
	for (i = 0; i < POINTS; i++)
	{
		const gdouble needs = lrg_snuff_get_charge (&fire, self->xs[i] = 0.5 * pow (40.0, (gdouble) i / (gdouble) (POINTS - 1u)), LRG_BLAST_BURST_GROUND);

		self->ys[i] = needs > 0.0 ? needs : NAN;
	}
}

/* Works out what is said and drawn of @node, which takes some milliseconds. */
static void
study (LrgEditorExplosivesPanel *self,
       LrgNode                  *node)
{
	g_autoptr(GString) out = g_string_new (NULL);
	EditorBlastThing   thing;

	g_clear_pointer (&self->facts, g_free);
	self->curve = CURVE_NONE;
	self->n_marks = 0;
	self->ball = 0.0;
	if (node == NULL || !editor_blast_read (node, &thing))
		return;
	editor_blast_work_out (&thing);
	if (thing.tnt > 0.0)
		say_blast (self, node, &thing, out);
	else if (thing.kind == EDITOR_BLAST_WELL)
		say_well (self, &thing, out);
	else if (thing.rate > 0.0 && thing.lasts > 0.0)
		g_string_append_printf (out, "%.3g g/s of smoke for %.0f s: %.0f g in all", thing.rate, thing.lasts, thing.rate * thing.lasts);
	else if (thing.rate > 0.0)
		g_string_append_printf (out, "%.3g g/s of smoke without end", thing.rate);
	else if (thing.grenade == LRG_GRENADE_KIND_THERMITE)
		g_string_append (out, "It burns white for half a minute, and lights what can burn there");
	else if (thing.grenade == LRG_GRENADE_KIND_INCENDIARY)
		g_string_append (out, "It breaks where it hits, and leaves puddles that burn for some twenty seconds");
	else
		g_string_append (out, "Nothing comes of it: it has no charge and gives no smoke");
	if (thing.kind == EDITOR_BLAST_GRENADE)
	{
		/* in the first line: the table needs the room */
		const gchar      *end = strchr (out->str, '\n');
		g_autofree gchar *fuse = g_strdup_printf (". Its fuse burns for %.1f s", thing.fuse);

		g_string_insert (out, end != NULL ? (gssize) (end - out->str) : -1, fuse);
	}
	self->facts = g_string_free (g_steal_pointer (&out), FALSE);
}

/* How many of @list have @key */
static guint
count (JsonObject  *o,
       const gchar *list,
       const gchar *key,
       guint       *out_all)
{
	JsonArray *all = json_object_get_array_member (o, list);
	guint      i, n = 0;

	for (i = 0; i < json_array_get_length (all); i++)
		n += json_object_has_member (json_array_get_object_element (all, i), key) ? 1u : 0u;
	if (out_all != NULL)
		*out_all = json_array_get_length (all);
	return n;
}

static gchar *
describe_run (LrgEditorExplosivesPanel *self)
{
	JsonObject        *o = result_of (self);
	g_autoptr(GString) out = NULL;
	JsonArray         *thrown, *struck;
	guint              n, all, i, hits = 0;

	if (o == NULL)
		return g_strdup ("Nothing was set off yet: select one and press Run.");
	out = g_string_new (NULL);
	n = count (o, "went_off", "time", NULL);
	g_string_append_printf (out, "%u went off", n);
	n = count (o, "panes", "broke", &all);
	if (all > 0)
		g_string_append_printf (out, all == 1 ? ". %u of %u pane broke" : ". %u of %u panes broke", n, all);
	struck = json_object_get_array_member (o, "struck");
	for (i = 0; i < json_array_get_length (struck); i++)
		hits += (guint) json_object_get_int_member (json_array_get_object_element (struck, i), "hits");
	if (json_array_get_length (struck) > 0)
		g_string_append_printf (out, hits == 1 ? ". %u of %u panels struck, %u time" : ". %u of %u panels struck, %u times in all", count (o, "struck", "first", NULL), json_array_get_length (struck), hits);
	n = count (o, "fires", "out", &all);
	if (all > 0)
	{
		const guint again = count (o, "fires", "again", NULL);

		g_string_append_printf (out, all == 1 ? ". %u of %u fire went out" : ". %u of %u fires went out", n, all);
		if (again > 0)
			g_string_append_printf (out, ", %u burnt again", again);
	}
	thrown = json_object_get_array_member (o, "thrown");
	if (json_array_get_length (thrown) > 0)
	{
		gdouble      fast = 0.0;
		const gchar *who = "";

		for (i = 0; i < json_array_get_length (thrown); i++)
		{
			JsonObject   *one = json_array_get_object_element (thrown, i);
			const gdouble speed = json_object_get_double_member (one, "speed");

			if (speed <= fast)
				continue;
			fast = speed;
			who = json_object_get_string_member (one, "name");
		}
		g_string_append_printf (out, json_array_get_length (thrown) == 1 ? ". %u body was thrown, %s with %.0f m/s" : ". %u bodies were thrown, the fastest %s with %.0f m/s", json_array_get_length (thrown), who, fast);
	}
	g_string_append (out, ".");
	return g_string_free (g_steal_pointer (&out), FALSE);
}

/* the text of the row that is selected among events and problems, else NULL */
static const gchar *
chosen_line (LrgEditorExplosivesPanel *self)
{
	const guint        at = lrg_table_get_selected (self->words);
	g_autoptr(BlastRow) row = at < g_list_model_get_n_items (G_LIST_MODEL (self->lines)) ? g_list_model_get_item (G_LIST_MODEL (self->lines), at) : NULL;

	/* the list holds it */
	return row != NULL ? row->cells[1] : NULL;
}

static void
say (LrgEditorExplosivesPanel *self,
     LrgNode                  *node)
{
	g_autofree gchar *text = NULL;

	if (self->told != NULL)
		text = g_strdup (self->told);
	else if (self->view == VIEW_EVENTS)
		text = describe_run (self);
	else if (self->view == VIEW_PROBLEMS)
	{
		text = g_strdup (chosen_line (self));
		if (text == NULL)
			text = g_list_model_get_n_items (G_LIST_MODEL (self->lines)) == 0 ? g_strdup ("Nothing is wrong.") : g_strdup ("Click one to select its node.");
	}
	else if (self->facts != NULL)
		text = g_strdup (self->facts);
	else
		text = g_strdup (node != NULL && lrg_node_get_parent (node) != NULL ? "Nothing that goes off yet: choose a thing, and the node becomes one."
		                                                                  : "Select what goes off, or a node that shall.");
	if (g_strcmp0 (lrg_label_get_text (self->footer), text) == 0)
		return;
	lrg_label_set_text (self->footer, text);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

static void
look (LrgEditorExplosivesPanel *self)
{
	LrgNode       *node = current (self);
	LrgNode       *thing = editor_blast_of (node);
	const gboolean some = node != NULL && lrg_node_get_parent (node) != NULL;
	guint          i;

	study (self, thing);
	self->busy = TRUE;
	fill_things (self, thing != NULL ? lrg_node_get_guid (thing) : NULL);
	if (self->view != VIEW_THINGS)
		fill_words (self);
	self->busy = FALSE;
	for (i = 0; self->chips[i] != NULL; i++)
		lrg_widget_set_enabled (self->chips[i], some);
	say (self, node);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

static void
show_view (LrgEditorExplosivesPanel *self,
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
say_run (LrgEditorExplosivesPanel *self,
         gboolean            running)
{
	editor_chip_set_icon (self->run, running ? LRG_ICON_STOP : LRG_ICON_PLAY);
	editor_chip_set_label (self->run, running ? "Stop" : "Run");
}

/* Looks after the last run, whoever started it. */
static void
follow_job (LrgEditorExplosivesPanel *self)
{
	LrgEditorJob     *job = editor_of (self) != NULL ? editor_blast_last_run (editor_of (self)) : NULL;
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
		show_view (self, VIEW_EVENTS);
		return;
	}
	self->told = state == LRG_EDITOR_JOB_CANCELLED ? g_strdup ("It was stopped.") : g_strdup (lrg_editor_job_get_error (job));
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

/* ==========================================================================
 * The chart
 * ========================================================================== */

/* Where things are in it: both scales are logarithms */
typedef struct
{
	gfloat  left, top, wide, high;
	gdouble x[2];
	gdouble y[2];
} Plot;

static gfloat
place_x (const Plot *plot,
         gdouble     metres)
{
	return plot->left + plot->wide * (gfloat) (log (metres / plot->x[0]) / log (plot->x[1] / plot->x[0]));
}

static gfloat
place_y (const Plot *plot,
         gdouble     value)
{
	return plot->top + plot->high * (gfloat) (1.0 - CLAMP (log (value / plot->y[0]) / log (plot->y[1] / plot->y[0]), 0.0, 1.0));
}

static gchar *
value_of (LrgEditorExplosivesPanel *self,
          gdouble                   value)
{
	return self->curve == CURVE_PRESSURE ? pressure_of (value) : weight_of (value);
}

/* Lines at 1, 2 and 5 of each ten, with words where there is room */
static void
paint_grid (LrgEditorExplosivesPanel *self,
            LrgPaintList             *list,
            GrlFont                  *font,
            gfloat                    fs,
            const Plot               *plot,
            const GrlColor           *muted)
{
	static const gdouble steps[] = { 1.0, 2.0, 5.0 };
	GrlColor             grid = *muted;
	gfloat               last = -1e6f;
	gdouble              ten;
	guint                i;

	grid.a = (guint8) (grid.a / 5);
	for (ten = pow (10.0, floor (log10 (plot->x[0]))); ten <= plot->x[1]; ten *= 10.0)
		for (i = 0; i < G_N_ELEMENTS (steps); i++)
		{
			const gdouble     at = steps[i] * ten;
			const gfloat      x = at >= plot->x[0] && at <= plot->x[1] ? place_x (plot, at) : -1.0f;
			g_autofree gchar *text = g_strdup_printf (at >= 1000.0 ? "%.0f km" : "%g m", at >= 1000.0 ? 1e-3 * at : at);

			if (x < 0.0f)
				continue;
			lrg_paint_list_line (list, x, plot->top, x, plot->top + plot->high, 1.0f, &grid);
			if (x - last < 4.2f * fs || x + 2.8f * fs > plot->left + plot->wide)
				continue;
			lrg_paint_list_text (list, font, text, x + 2.0f, plot->top + plot->high + 3.0f, fs, 0.0f, muted);
			last = x;
		}
	last = plot->top + plot->high + 1e6f;
	for (ten = pow (10.0, floor (log10 (plot->y[0]))); ten <= plot->y[1]; ten *= 10.0)
	{
		const gfloat      y = ten >= plot->y[0] ? place_y (plot, ten) : -1.0f;
		g_autofree gchar *text = value_of (self, ten);

		if (y < 0.0f)
			continue;
		lrg_paint_list_line (list, plot->left, y, plot->left + plot->wide, y, 1.0f, &grid);
		if (last - y < 1.6f * fs || y > plot->top + plot->high - 1.2f * fs)
			continue;
		lrg_paint_list_text (list, font, text, plot->left + 3.0f, y + 1.0f, fs, 0.0f, muted);
		last = y;
	}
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
	LrgEditorExplosivesPanel *self = user_data;
	LrgTheme                 *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	const gfloat              fs = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL);
	const GrlColor           *muted = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT_MUTED);
	const GrlColor           *warns = lrg_theme_get_color (theme, LRG_THEME_COLOR_WARNING);
	const GrlColor           *line = lrg_theme_get_color (theme, self->curve == CURVE_NEEDS ? LRG_THEME_COLOR_ACCENT : LRG_THEME_COLOR_DANGER);
	GrlFont                  *font = lrg_theme_get_ui_font (theme);
	GrlColor                  back = *lrg_theme_get_color (theme, LRG_THEME_COLOR_TRACK);
	GrlColor                  fire = *warns;
	Plot                      plot = { x + 8.0f, y + fs + 12.0f, width - 16.0f, height - 2.0f * fs - 22.0f, { 0.0, 0.0 }, { INFINITY, 0.0 } };
	g_autofree gchar         *title = NULL;
	gfloat                    px, py;
	guint                     i;

	back.a = (guint8) (back.a / 2);
	fire.a = (guint8) (fire.a / 5);
	lrg_paint_list_rect (list, x, y, width, height, lrg_theme_get_metric (theme, LRG_THEME_METRIC_CORNER_RADIUS), &back);
	if (plot.high < 8.0f || plot.wide < 40.0f)
		return;
	for (i = 0; self->curve != CURVE_NONE && i < POINTS; i++)
		if (isfinite (self->ys[i]) && self->ys[i] > 0.0)
		{
			plot.y[0] = fmin (plot.y[0], self->ys[i]);
			plot.y[1] = fmax (plot.y[1], self->ys[i]);
		}
	if (!(plot.y[1] > plot.y[0]))
	{
		lrg_paint_list_text (list, font, "Pressure by distance, for what explodes", plot.left, y + 5.0f, fs, 0.0f, muted);
		return;
	}
	plot.x[0] = self->xs[0];
	plot.x[1] = self->xs[POINTS - 1u];
	plot.y[0] *= 0.9;
	plot.y[1] *= 1.2;
	lrg_paint_list_push_clip (list, x, y, width, height);
	if (self->ball > plot.x[0])
	{
		lrg_paint_list_rect (list, plot.left, plot.top, place_x (&plot, self->ball) - plot.left, plot.high, 0.0f, &fire);
		if (plot.high > 6.0f * fs)
			lrg_paint_list_text (list, font, "fire", place_x (&plot, self->ball) - 2.2f * fs, plot.top + plot.high - 1.4f * fs, fs, 0.0f, warns);
	}
	paint_grid (self, list, font, fs, &plot, muted);
	for (i = 0; i < self->n_marks; i++)
	{
		const gfloat      at = place_x (&plot, self->marks[i].at);
		/* one under the other: they stand close together */
		const gfloat      down = plot.top + 2.0f + (gfloat) i * (fs + 3.0f);
		g_autofree gchar *far = metres_of (self->marks[i].at);
		g_autofree gchar *text = g_strdup_printf ("%s %s", self->marks[i].name, far);
		gfloat            w = 0.0f, h = 0.0f, after;

		lrg_paint_list_line (list, at, plot.top, at, plot.top + plot.high, 1.5f, warns);
		if (down + fs > plot.top + plot.high)
			continue;
		lrg_paint_measure_text (font, text, fs, 0.0f, &w, &h);
		/* on its left where the next line would go through the words */
		after = i + 1u < self->n_marks ? place_x (&plot, self->marks[i + 1u].at) : x + width;
		lrg_paint_list_text (list, font, text, at + 4.0f + w > after && at - w - 4.0f > plot.left ? at - w - 4.0f : at + 4.0f, down, fs, 0.0f, lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT));
	}
	for (i = 1; i < POINTS; i++)
		if (isfinite (self->ys[i - 1u]) && isfinite (self->ys[i]))
			lrg_paint_list_line (list, place_x (&plot, self->xs[i - 1u]), place_y (&plot, self->ys[i - 1u]), place_x (&plot, self->xs[i]), place_y (&plot, self->ys[i]), 2.0f, line);
	/* what it is where one points */
	if (lrg_paint_list_get_pointer (list, &px, &py) && px >= plot.left && px <= plot.left + plot.wide && py >= y && py <= y + height)
	{
		const guint       near = MIN ((guint) ((px - plot.left) / plot.wide * (gfloat) (POINTS - 1u) + 0.5f), POINTS - 1u);
		g_autofree gchar *far = metres_of (self->xs[near]);
		g_autofree gchar *much = isfinite (self->ys[near]) ? value_of (self, self->ys[near]) : g_strdup ("no charge does it");

		if (isfinite (self->ys[near]))
			lrg_paint_list_circle (list, place_x (&plot, self->xs[near]), place_y (&plot, self->ys[near]), 3.5f, line);
		title = g_strdup_printf ("%s: %s", far, much);
	}
	else
		title = g_strdup (self->curve == CURVE_PRESSURE ? "Pressure of the front by distance" : "TNT that puts it out, by distance");
	lrg_paint_list_text (list, font, title, plot.left, y + 5.0f, fs, 0.0f, line);
	lrg_paint_list_pop_clip (list);
}

/* ==========================================================================
 * Widget
 * ========================================================================== */

static void
complain (LrgEditorExplosivesPanel *self,
          const GError       *error)
{
	if (self->app != NULL && error != NULL)
		editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "%s", error->message);
}

static void
on_chip (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorExplosivesPanel     *self = user_data;
	g_autoptr(GError)       error = NULL;
	guint                   i, n;
	const EditorBlastPreset *presets = editor_blast_presets (&n);

	for (i = 0; i < MIN (n, MOST_THINGS - 1u); i++)
		if (self->chips[i] == chip && !lrg_editor_explosives_panel_give (self, presets[i].name, &error))
			complain (self, error);
}

static void
on_run (LrgWidget *button,
        gpointer   user_data)
{
	LrgEditorExplosivesPanel *self = user_data;
	LrgEditorJob       *job = editor_of (self) != NULL ? lrg_editor_job_find_running (editor_of (self), EDITOR_BLAST_RUN) : NULL;
	g_autoptr(GError)   error = NULL;

	(void) button;
	if (job != NULL)
		(void) lrg_editor_job_cancel (job);
	else if (!lrg_editor_explosives_panel_run (self, -1.0, &error))
		complain (self, error);
}

static void
on_view (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorExplosivesPanel *self = user_data;
	guint               i;

	for (i = 0; i < N_VIEWS; i++)
		if (self->views[i] == chip)
			show_view (self, (View) i);
}

/* who clicks a line means its node */
static void
on_row (LrgEditorExplosivesPanel *self,
        LrgTable           *table)
{
	GListModel        *model = lrg_table_get_model (table);
	const guint        at = lrg_table_get_selected (table);
	LrgEditor         *editor = editor_of (self);
	g_autoptr(BlastRow) row = NULL;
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
on_changed (LrgEditorExplosivesPanel *self)
{
	self->stale = TRUE;
}

/* what came of another level says nothing of this one */
static void
on_replaced (LrgEditorExplosivesPanel *self)
{
	self->forgotten = self->job;
	self->running = FALSE;
	say_run (self, FALSE);
	forget_run (self);
	self->stale = TRUE;
}

static void
follow (LrgEditorExplosivesPanel *self,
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
		if (self->view == VIEW_THINGS)
			look (self);
		else
			study (self, editor_blast_of (node));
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
lrg_editor_explosives_panel_step (LrgWidget *widget,
                            gfloat     delta)
{
	if (lrg_widget_get_width (widget) > 0.0f && lrg_widget_get_height (widget) > 0.0f)
		follow (LRG_EDITOR_EXPLOSIVES_PANEL (widget), delta);
	return FALSE;
}

static void
lrg_editor_explosives_panel_layout_children (LrgContainer *container)
{
	LrgEditorExplosivesPanel *self = LRG_EDITOR_EXPLOSIVES_PANEL (container);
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
	/* problems are long lines */
	table = LRG_WIDGET (self->view == VIEW_THINGS ? self->list : self->words);
	left = self->view == VIEW_PROBLEMS ? inner : floorf (0.48f * inner);
	wide = inner - left - gap >= MIN_CHART_W;
	if (!wide)
		left = inner;
	lrg_widget_set_visible (LRG_WIDGET (self->list), self->view == VIEW_THINGS);
	lrg_widget_set_visible (LRG_WIDGET (self->words), self->view != VIEW_THINGS);
	lrg_widget_set_visible (self->chart, wide);
	lrg_widget_place_in_slot (table, pad, y, left, MAX (0.0f, bottom - y));
	if (wide)
		lrg_widget_place_in_slot (self->chart, pad + left + gap, y, inner - left - gap, MAX (0.0f, bottom - y));
}

static void
lrg_editor_explosives_panel_dispose (GObject *object)
{
	LrgEditorExplosivesPanel *self = LRG_EDITOR_EXPLOSIVES_PANEL (object);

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
	G_OBJECT_CLASS (lrg_editor_explosives_panel_parent_class)->dispose (object);
}

static void
lrg_editor_explosives_panel_finalize (GObject *object)
{
	LrgEditorExplosivesPanel *self = LRG_EDITOR_EXPLOSIVES_PANEL (object);

	g_free (self->shown);
	g_free (self->told);
	g_free (self->facts);
	G_OBJECT_CLASS (lrg_editor_explosives_panel_parent_class)->finalize (object);
}

static void
lrg_editor_explosives_panel_class_init (LrgEditorExplosivesPanelClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_editor_explosives_panel_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_editor_explosives_panel_finalize;
	LRG_WIDGET_CLASS (klass)->step = lrg_editor_explosives_panel_step;
	LRG_CONTAINER_CLASS (klass)->layout_children = lrg_editor_explosives_panel_layout_children;
}

static void
add_to (LrgContainer *box,
        LrgWidget    *child)
{
	lrg_container_add_child (box, child);
	g_object_unref (child);
}

static LrgWidget *
new_bar (LrgEditorExplosivesPanel *self,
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
	return g_strdup (EDITOR_BLAST_ROW (item)->cells[GPOINTER_TO_UINT (user_data)]);
}

static LrgTable *
new_table (LrgEditorExplosivesPanel *self,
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
lrg_editor_explosives_panel_init (LrgEditorExplosivesPanel *self)
{
	static const gchar *const  titles[COLUMNS] = { "Thing", "What", "Strength", "Windows", "Eardrums", "Went off" };
	static const gfloat        widths[COLUMNS] = { 80.0f, 108.0f, 90.0f, 80.0f, 82.0f, 76.0f };
	static const gchar *const  views[N_VIEWS] = { "Things", "Events", "Problems" };
	static const gchar *const  view_names[N_VIEWS] = { "blast-view-things", "blast-view-events", "blast-view-problems" };
	const LrgCustomWidgetFuncs funcs = { .paint = paint_chart };
	const EditorBlastPreset   *presets;
	LrgLabel                  *footer;
	LrgWidget                 *label;
	guint                      i, n;

	self->rows = g_list_store_new (TYPE_BLAST_ROW);
	self->lines = g_list_store_new (TYPE_BLAST_ROW);
	self->stale = TRUE;
	lrg_widget_set_name (LRG_WIDGET (self), "explosives-panel");
	self->things = new_bar (self, "blast-things");
	presets = editor_blast_presets (&n);
	for (i = 0; i < MIN (n, MOST_THINGS - 1u); i++)
	{
		g_autofree gchar *name = g_strdup_printf ("blast-is-%s", presets[i].name);

		self->chips[i] = editor_chip_new (name, LRG_ICON_NONE, presets[i].label, on_chip, self);
		add_to (LRG_CONTAINER (self->things), self->chips[i]);
	}
	self->doing = new_bar (self, "blast-doing");
	self->burns = lrg_spin_box_new_with_range (0.0, EDITOR_BLAST_MOST_BURNS, 10.0);
	lrg_spin_box_set_digits (self->burns, 0);
	lrg_widget_set_name (LRG_WIDGET (self->burns), "blast-burns");
	lrg_widget_set_min_size (LRG_WIDGET (self->burns), 112.0f, 0.0f);
	add_to (LRG_CONTAINER (self->doing), LRG_WIDGET (self->burns));
	label = LRG_WIDGET (lrg_label_new ("s of fire first"));
	lrg_widget_set_valign (label, LRG_ALIGN_CENTER);
	add_to (LRG_CONTAINER (self->doing), label);
	self->run = editor_chip_new ("blast-run", LRG_ICON_PLAY, "Run", on_run, self);
	add_to (LRG_CONTAINER (self->doing), self->run);
	for (i = 0; i < N_VIEWS; i++)
	{
		self->views[i] = editor_chip_new (view_names[i], LRG_ICON_NONE, views[i], on_view, self);
		add_to (LRG_CONTAINER (self->doing), self->views[i]);
	}
	editor_chip_set_checked (self->views[VIEW_THINGS], TRUE);
	self->list = new_table (self, "blast-table", self->rows);
	for (i = 0; i < COLUMNS; i++)
		lrg_table_add_column (self->list, titles[i], cell, GUINT_TO_POINTER (i), NULL, widths[i],
		                      i == 0 ? LRG_TABLE_COLUMN_RESIZABLE | LRG_TABLE_COLUMN_EXPAND : LRG_TABLE_COLUMN_RESIZABLE);
	self->words = new_table (self, "blast-words", self->lines);
	lrg_table_add_column (self->words, "Time", cell, GUINT_TO_POINTER (0u), NULL, 118.0f, LRG_TABLE_COLUMN_RESIZABLE);
	lrg_table_add_column (self->words, "What happens", cell, GUINT_TO_POINTER (1u), NULL, 200.0f, LRG_TABLE_COLUMN_RESIZABLE | LRG_TABLE_COLUMN_EXPAND);
	lrg_widget_set_visible (LRG_WIDGET (self->words), FALSE);
	self->chart = LRG_WIDGET (lrg_custom_widget_new ());
	lrg_widget_set_name (self->chart, "blast-chart");
	lrg_custom_widget_set_funcs (LRG_CUSTOM_WIDGET (self->chart), &funcs, self, NULL);
	add_to (LRG_CONTAINER (self), self->chart);
	footer = lrg_label_new ("");
	lrg_widget_set_name (LRG_WIDGET (footer), "blast-advice");
	lrg_widget_add_class (LRG_WIDGET (footer), "dim-label");
	add_to (LRG_CONTAINER (self), LRG_WIDGET (footer));
	self->footer = footer;
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

/* The one that is docked in @app, raised; NULL for none */
static LrgEditorExplosivesPanel *
raise_panel (gpointer app)
{
	LrgDockPanel *panel = lrg_dock_area_get_panel (lrg_editor_app_get_dock (LRG_EDITOR_APP (app)), LRG_EDITOR_EXPLOSIVES_PANEL_ID);

	editor_app_show_panel (LRG_EDITOR_APP (app), LRG_EDITOR_EXPLOSIVES_PANEL_ID);
	return panel != NULL ? LRG_EDITOR_EXPLOSIVES_PANEL (lrg_dock_panel_get_child (panel)) : NULL;
}

static void
a_show (gpointer data)
{
	(void) raise_panel (data);
}

static void
a_run (gpointer data)
{
	LrgEditorExplosivesPanel *self = raise_panel (data);

	if (self != NULL)
		on_run (self->run, self);
}

static void
a_things (gpointer data)
{
	LrgEditorExplosivesPanel *self = raise_panel (data);

	if (self != NULL)
		show_view (self, VIEW_THINGS);
}

static void
a_events (gpointer data)
{
	LrgEditorExplosivesPanel *self = raise_panel (data);

	if (self != NULL)
		show_view (self, VIEW_EVENTS);
}

static void
a_problems (gpointer data)
{
	LrgEditorExplosivesPanel *self = raise_panel (data);

	if (self != NULL)
		show_view (self, VIEW_PROBLEMS);
}

static void
give_by_action (gpointer     data,
                const gchar *thing)
{
	LrgEditorExplosivesPanel *self = raise_panel (data);
	g_autoptr(GError)   error = NULL;

	if (self != NULL && !lrg_editor_explosives_panel_give (self, thing, &error))
		complain (self, error);
}

/* an action brings nothing along but the application */
static void a_frag         (gpointer data) { give_by_action (data, "frag"); }
static void a_smoke        (gpointer data) { give_by_action (data, "smoke"); }
static void a_smoke_red    (gpointer data) { give_by_action (data, "smoke-red"); }
static void a_smoke_green  (gpointer data) { give_by_action (data, "smoke-green"); }
static void a_flash        (gpointer data) { give_by_action (data, "flash"); }
static void a_thermite     (gpointer data) { give_by_action (data, "thermite"); }
static void a_incendiary   (gpointer data) { give_by_action (data, "incendiary"); }
static void a_charge_1kg   (gpointer data) { give_by_action (data, "charge-1kg"); }
static void a_charge_10kg  (gpointer data) { give_by_action (data, "charge-10kg"); }
static void a_charge_100kg (gpointer data) { give_by_action (data, "charge-100kg"); }
static void a_well         (gpointer data) { give_by_action (data, "well"); }

LrgEditorExplosivesPanel *
lrg_editor_explosives_panel_new (LrgEditorApp *app)
{
	static const struct { const gchar *id; const gchar *label; void (*does) (gpointer data); } all[] = {
		{ "blast.show-panel", "Explosives Panel", a_show },
		{ "blast.run", "What Happens If This Goes Off", a_run },
		{ "blast.things", "What Goes Off in the Level", a_things },
		{ "blast.events", "What Happened When It Went Off", a_events },
		{ "blast.problems", "What Is Wrong with the Explosives", a_problems },
		{ "blast.give-frag", "Make It a Frag Grenade", a_frag },
		{ "blast.give-smoke", "Make It a Smoke Grenade", a_smoke },
		{ "blast.give-smoke-red", "Make It a Red Smoke Grenade", a_smoke_red },
		{ "blast.give-smoke-green", "Make It a Green Smoke Grenade", a_smoke_green },
		{ "blast.give-flash", "Make It a Flash Grenade", a_flash },
		{ "blast.give-thermite", "Make It a Thermite Grenade", a_thermite },
		{ "blast.give-incendiary", "Make It a Fire Bottle", a_incendiary },
		{ "blast.give-charge-1kg", "Make It a Charge of 1 kg", a_charge_1kg },
		{ "blast.give-charge-10kg", "Make It a Charge of 10 kg", a_charge_10kg },
		{ "blast.give-charge-100kg", "Make It a Charge of 100 kg", a_charge_100kg },
		{ "blast.give-well", "Make It a Well That Burns", a_well }
	};
	LrgEditorActions         *actions;
	LrgEditorExplosivesPanel *self;
	guint                     i;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);
	self = g_object_new (LRG_TYPE_EDITOR_EXPLOSIVES_PANEL, NULL);
	g_set_weak_pointer (&self->app, app);
	actions = lrg_editor_app_get_actions (app);
	for (i = 0; i < G_N_ELEMENTS (all); i++)
		lrg_editor_actions_add (actions, all[i].id, all[i].label, "Explosives", NULL, all[i].does, NULL, NULL, app);
	return self;
}

gboolean
lrg_editor_explosives_panel_give (LrgEditorExplosivesPanel  *self,
                            const gchar         *thing,
                            GError             **error)
{
	g_return_val_if_fail (LRG_IS_EDITOR_EXPLOSIVES_PANEL (self), FALSE);
	g_return_val_if_fail (thing != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (editor_of (self) == NULL || !editor_blast_give (editor_of (self), current (self), thing, error))
		return FALSE;
	self->stale = TRUE;
	return TRUE;
}

gboolean
lrg_editor_explosives_panel_run (LrgEditorExplosivesPanel  *self,
                                 gdouble                    burns,
                                 GError                   **error)
{
	g_return_val_if_fail (LRG_IS_EDITOR_EXPLOSIVES_PANEL (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	if (editor_of (self) == NULL)
		return FALSE;
	if (!(burns >= 0.0))
		burns = lrg_spin_box_get_value (self->burns);
	if (editor_blast_run (editor_of (self), lrg_editor_app_get_project_dir (self->app), current (self), NULL, burns, -1.0, error) == NULL)
		return FALSE;
	self->looks = 0.0f;
	return TRUE;
}

const gchar *
lrg_editor_explosives_panel_get_advice (LrgEditorExplosivesPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_EXPLOSIVES_PANEL (self), NULL);
	follow (self, 1.0f);
	return lrg_label_get_text (self->footer);
}
