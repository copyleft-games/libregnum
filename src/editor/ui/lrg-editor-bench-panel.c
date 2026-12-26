/* lrg-editor-bench-panel.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorBenchPanel.
 *
 *   +--------------------------------------------------------------------+
 *   | [Tests] [Values] [Chart] [Switches]          [Play] [Hear It]       |
 *   +----------------+---------------------------------------------------+
 *   | [search......] | (o) Sea glass  (o) Window glass  [+ Beside]       |
 *   | Material  Class|  the page: pictures, curves, sentences            |
 *   | ...            |                                                   |
 *   | [new name....] |                                                   |
 *   | [Make one like]|                                                   |
 *   +----------------+---------------------------------------------------+
 *
 * Nothing is made before the panel is seen: neither its widgets nor a library.  What is
 * tested is LrgSubstanceBench's; files are changed by lrg-editor-bench.c, which the
 * substance.* methods use too.  While a slider or a point is held, a copy of the material
 * with the new value stands in its place (Slot.preview), and the file is written when it
 * is let go.
 *
 * Tests and the search for guesses that matter are jobs (lrg-editor-bench-work.h).  A
 * frame starts them, looks whether they are done (attend()) and shows what came of them;
 * whatever they hang on that changes meanwhile (the stale flags, the serial, a material)
 * drops them, and they begin anew.
 */

#include "config.h"

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#define LRG_EDITOR_PANEL_INTERNAL
#include "lrg-editor-bench-panel.h"
#include "lrg-editor-app-private.h"
#include "lrg-editor-bench-plot-private.h"
#include "lrg-editor-console-panel.h"
#include "../lrg-editor-bench-private.h"
#include "../lrg-editor-bench-work-private.h"
#include "../lrg-editor-server-params-private.h"
#include "../lrg-editor-server-private.h"
#include "../../substance/lrg-substance-bench-private.h"
#include "../../substance/lrg-substance-private.h"
#include "../../ui/lrg-combo-box.h"
#include "../../ui/lrg-hbox.h"
#include "../../ui/lrg-label.h"
#include "../../ui/lrg-scroll-box.h"
#include "../../ui/lrg-slider.h"
#include "../../ui/lrg-table.h"
#include "../../ui/lrg-text-input.h"
#include "../../ui/lrg-vbox.h"
#include "../../ui/lrg-wrap-box.h"

#define PANEL_KEY  "lrg-editor-bench-panel"
#define N_PAGES    (5u)
#define SOFT       "soft"
#define MOST_USERS (6u)
#define SIDE_FROM  (560.0f)       /* from this width on the list stands beside the page */
#define TWO_FROM   (680.0f)       /* and from this width of a page it has two columns */
#define SETTLE     (0.35)         /* s without a change until a slider's value is written */
#define IN_FRAME   (0.008)        /* s a frame waits for a test: most are done by then, and nothing flickers */
#define SAY_FROM   (0.3)          /* s until it is said that something is worked out */

static const gchar *const page_names[N_PAGES] = { "tests", "values", "chart", "switches", "soft" };
static const gchar *const page_labels[N_PAGES] = { "Tests", "Values", "Chart", "Switches", "Soft Things" };
/* as they stand in a row: soft things beside the other tests, whose widgets they use */
static const guint page_order[N_PAGES] = { LRG_EDITOR_BENCH_PAGE_TESTS, LRG_EDITOR_BENCH_PAGE_SOFT, LRG_EDITOR_BENCH_PAGE_VALUES, LRG_EDITOR_BENCH_PAGE_CHART, LRG_EDITOR_BENCH_PAGE_SWITCHES };

/* Pairs of properties that say something together, after M. F. Ashby's charts. */
static const struct
{
	const gchar *label;
	const gchar *x;
	const gchar *y;
} charts[] = {
	{ "Stiffness by weight", "density", "stiffness" },
	{ "Strength by weight", "density", "tensile-strength" },
	{ "Toughness by strength", "tensile-strength", "toughness" },
	{ "Heat", "heat-capacity", "conductivity" },
	{ "Hardness by weight", "density", "hardness" },
	{ "Ringing by stiffness", "stiffness", "damping" }
};

/* ---- a line of the table of values ---- */

#define TYPE_BENCH_LINE (bench_line_get_type ())
G_DECLARE_FINAL_TYPE (BenchLine, bench_line, EDITOR, BENCH_LINE, GObject)

struct _BenchLine
{
	GObject  parent_instance;
	guint    property;
	gchar   *value;
	gchar   *mark;                /* "guess", "guess, matters" */
	gchar   *from;
};

G_DEFINE_FINAL_TYPE (BenchLine, bench_line, G_TYPE_OBJECT)

static void
bench_line_finalize (GObject *object)
{
	BenchLine *self = EDITOR_BENCH_LINE (object);

	g_free (self->value);
	g_free (self->mark);
	g_free (self->from);
	G_OBJECT_CLASS (bench_line_parent_class)->finalize (object);
}

static void
bench_line_class_init (BenchLineClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = bench_line_finalize;
}

static void
bench_line_init (BenchLine *self)
{
}

/* ---- the panel ---- */

typedef enum
{
	SHOW_ALL,
	SHOW_OWN,                     /* what its own file says */
	SHOW_GUESSES,
	SHOW_DOUBTS,                  /* guesses a test hangs on, the worst first */
	N_SHOWS
} Show;

typedef struct
{
	gchar            *name;
	gchar            *path;       /* where it was read from last; nullable */
	LrgSubstance     *preview;    /* nullable: while something is held */
	LrgSubstanceTest *test;       /* nullable */
	gchar            *problem;    /* why there is none */
	EditorPiece      *piece;      /* its widget's */
	LrgWidget        *note;
	LrgWidget        *chip;
} Slot;

struct _LrgEditorBenchPanel
{
	LrgContainer         parent_instance;

	LrgEditorApp        *app;             /* weak */
	LrgSubstanceLibrary *library;         /* NULL until the panel is seen */
	LrgSubstanceBench   *bench;
	gchar               *project;
	LrgEditorBenchPage   page;
	gboolean             built;
	gboolean             syncing;

	Slot                 slots[EDITOR_BENCH_MOST];
	guint                n_slots;
	guint                current;
	gchar               *kind;            /* of the test */
	gchar               *kept_kind[2];    /* of the pages Tests and Soft Things while they are not seen */
	gchar              **kept[2];         /* and what lay there; nullable */
	gchar               *preset;          /* that was chosen last and still holds; nullable */
	gchar               *kind_of_options; /* whose options are shown */
	gdouble              tested_at;       /* K, as the field for it says */

	/* what has to be done again */
	gboolean             stale_list;
	gboolean             stale_tests;
	gboolean             stale_values;
	gboolean             stale_chart;
	gboolean             play;            /* the pictures, from the beginning */
	guint                generation;      /* of the parts */

	/* what is worked out beside the window; each nullable */
	EditorBenchWork     *testing;         /* the test, of all that lie on the bench */
	EditorBenchWork     *searching;       /* guesses that matter, of @searching_of */
	EditorBenchWork     *following;       /* the test on the page of values */
	gchar               *searching_of;
	guint                searching_at;    /* the serial then */
	gboolean             waiting_said;    /* the notes say that it is tested */
	guint                serial;          /* another one when a material or an option is */
	gchar               *shown;           /* the test and materials the pictures are of */
	gchar               *followed;        /* the test and material the words on the page of values are of */
	gfloat               since_look;      /* s since the project's file was looked at */
	gint64               project_seen;    /* its date and size then */
	gchar               *of_node;         /* GUID the switches are shown of */
	gchar               *refused;         /* why the value that was typed last is not there; nullable */

	/* values */
	Show                 show;
	guint                property;        /* that is changed; 0: none */
	LrgSubstanceAxis     axis;            /* of its curve */
	GPtrArray           *doubts;          /* LrgSubstanceDoubt, of @doubts_of */
	gchar               *doubts_of;
	guint                doubts_at;       /* the serial they are from */
	gboolean             doubts_cut;      /* somebody stopped the search */
	gchar               *held_value;      /* what the preview has, to be written; nullable */
	gdouble              held_for;        /* s since it changed */
	gboolean             held_down;       /* a point of the curve is under the pointer */

	/* chart */
	guint                chart_x;
	guint                chart_y;
	gchar               *chart_class;     /* nullable: the class that stands out */

	GListStore          *materials;       /* LrgSubstance */
	GListStore          *lines;           /* BenchLine */
	GrlSound            *sound;

	/* widgets */
	LrgWidget           *top;
	LrgWidget           *page_chips[N_PAGES];
	LrgWidget           *play_chip;
	LrgWidget           *hear_chip;
	LrgWidget           *stop_chip;
	LrgWidget           *side;
	LrgTextInput        *search;
	LrgTable            *list;
	LrgTextInput        *title;
	LrgWidget           *make_chip;
	LrgWidget           *slots_row;
	LrgWidget           *beside_chip;
	LrgWidget           *remove_chip;
	LrgWidget           *give_chip;     /* makes the selected thing of it */
	gchar               *give_label;
	LrgWidget           *scroll;
	LrgWidget           *content;
	LrgWidget           *pages[N_PAGES];

	LrgWidget           *columns[2];      /* of tests and values: what holds both */
	LrgWidget           *second[2];       /* the second column, or what comes below */
	gboolean             two;
	gboolean             low;             /* there is little height: only what is needed most */
	gboolean             more_options;
	gboolean             narrow;          /* the tests are a list, not a row of chips */
	gboolean             own;             /* the material that is marked can be changed */
	gfloat               list_width;      /* the lines of the tables were made for */
	gfloat               from_width;
	gfloat               scale;           /* the widths were made for */
	gfloat               laid[4];         /* width, height, scale and text size of the last layout */
	guint                passes;          /* of layout that are still to be done */
	LrgWidget           *room_chip;

	LrgWidget           *kinds_row;
	GPtrArray           *kind_chips;      /* borrowed, in the order of the kinds */
	LrgWidget           *kind_note;
	LrgWidget           *options;
	LrgWidget           *pieces_row;
	LrgWidget           *notes_row;
	EditorPlot          *plot;
	LrgWidget           *curves_row;
	guint                curve;           /* of the test that is shown */
	LrgWidget           *measured;
	LrgWidget           *numbers;

	LrgWidget           *show_chips[N_SHOWS];
	LrgTable            *values;
	LrgWidget           *about;
	LrgWidget           *edit_row;
	LrgWidget           *refusal;
	LrgSlider           *slider;
	LrgTextInput        *value;
	LrgTextInput        *source;
	LrgWidget           *reset_chip;
	LrgWidget           *axis_row;
	EditorPlot          *curve_plot;
	LrgWidget           *follows;
	LrgWidget           *file_note;
	LrgWidget           *users_note;
	LrgWidget           *users_row;

	LrgWidget           *charts_row;
	LrgComboBox         *x_box;
	LrgComboBox         *y_box;
	LrgComboBox         *class_box;
	EditorPlot          *chart;
	LrgWidget           *chart_note;

	LrgWidget           *switch_notes;
	GPtrArray           *switch_chips;    /* borrowed: three for each part */
	GPtrArray           *switch_ends;     /* borrowed: what counts, one for each part */
	LrgWidget           *switch_heads[4];
	LrgTextInput        *said[3];
	LrgWidget           *said_labels[3];
	LrgWidget           *switch_problem;
};

G_DEFINE_FINAL_TYPE (LrgEditorBenchPanel, lrg_editor_bench_panel, LRG_TYPE_CONTAINER)

GType
lrg_editor_bench_page_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_EDITOR_BENCH_PAGE_TESTS, "LRG_EDITOR_BENCH_PAGE_TESTS", "tests" },
			{ LRG_EDITOR_BENCH_PAGE_VALUES, "LRG_EDITOR_BENCH_PAGE_VALUES", "values" },
			{ LRG_EDITOR_BENCH_PAGE_CHART, "LRG_EDITOR_BENCH_PAGE_CHART", "chart" },
			{ LRG_EDITOR_BENCH_PAGE_SWITCHES, "LRG_EDITOR_BENCH_PAGE_SWITCHES", "switches" },
			{ LRG_EDITOR_BENCH_PAGE_SOFT, "LRG_EDITOR_BENCH_PAGE_SOFT", "soft" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgEditorBenchPage", values));
	}
	return type;
}

static void on_point (EditorPlot *plot,
                      guint       index,
                      gdouble     x,
                      gdouble     y,
                      gboolean    done,
                      gpointer    user_data);

/* ==========================================================================
 * What is on the bench
 * ========================================================================== */

static gboolean
is_soft (LrgEditorBenchPanel *self)
{
	return g_strcmp0 (lrg_substance_test_get_group (self->kind), SOFT) == 0;
}

/* the tests that stand beside the one that is chosen */
static gchar **
list_beside (LrgEditorBenchPanel *self)
{
	return is_soft (self) ? lrg_substance_test_list_group (SOFT) : lrg_substance_test_list_kinds ();
}

/* the pages that share the widgets of the tests */
static gboolean
shows_tests (LrgEditorBenchPanel *self)
{
	return self->page == LRG_EDITOR_BENCH_PAGE_TESTS || self->page == LRG_EDITOR_BENCH_PAGE_SOFT;
}

/* "Window glass (float, soda-lime)" is "Window glass" on a button */
static gchar *
short_title (const gchar *title)
{
	const gchar *end = strpbrk (title, "(,");
	gchar       *all = g_strchomp (end != NULL && end > title + 2 ? g_strndup (title, (gsize) (end - title)) : g_strdup (title));

	if (g_utf8_strlen (all, -1) > 26)
	{
		g_autofree gchar *whole = all;
		g_autofree gchar *head = g_utf8_substring (whole, 0, 25);

		all = g_strconcat (head, "\342\200\246", NULL);
	}
	return all;
}

static LrgEditor *
editor_of (LrgEditorBenchPanel *self)
{
	return self->app != NULL ? lrg_editor_app_get_editor (self->app) : NULL;
}

/* the material at a place as it is seen: with what is held just now */
static LrgSubstance *
substance_at (LrgEditorBenchPanel *self,
              guint                slot)
{
	if (slot >= self->n_slots)
		return NULL;
	return self->slots[slot].preview != NULL ? self->slots[slot].preview : lrg_substance_library_get (self->library, self->slots[slot].name, NULL);
}

static LrgSubstance *
current_of_library (LrgEditorBenchPanel *self)
{
	return self->current < self->n_slots ? lrg_substance_library_get (self->library, self->slots[self->current].name, NULL) : NULL;
}

static void
all_stale (LrgEditorBenchPanel *self)
{
	self->stale_list = self->stale_tests = self->stale_values = self->stale_chart = TRUE;
}

static void
drop_preview (LrgEditorBenchPanel *self)
{
	guint i;

	for (i = 0; i < EDITOR_BENCH_MOST; i++)
		g_clear_object (&self->slots[i].preview);
	g_clear_pointer (&self->held_value, g_free);
	self->held_down = FALSE;
}

/* Nobody waits for it any more: it is cancelled, and what it says never comes here. */
static void
drop_work (LrgEditorBenchPanel *self)
{
	g_clear_pointer (&self->testing, editor_bench_work_free);
	g_clear_pointer (&self->searching, editor_bench_work_free);
	g_clear_pointer (&self->following, editor_bench_work_free);
}

static void write_held (LrgEditorBenchPanel *self);

/* Another value or material is looked at from here on.  What the slider or a point of the
 * curve has set is written first: it would be a moment later anyway. */
static void
leave_value (LrgEditorBenchPanel *self)
{
	write_held (self);
	drop_preview (self);
}

static void
on_library_changed (LrgEditorBenchPanel *self)
{
	self->serial++;
	/* what was held is of another file now */
	if (self->held_value == NULL)
		drop_preview (self);
	all_stale (self);
}

static void
on_problem (LrgEditorBenchPanel *self)
{
	self->stale_values = TRUE;
}

/* A material whose file has gone, by an undo or by hand, leaves the bench; one whose file
 * is only broken stays, for it will be mended. */
static void
drop_gone (LrgEditorBenchPanel *self)
{
	guint i;
	guint k;

	for (i = 0; i < self->n_slots; i++)
	{
		LrgSubstance *s = lrg_substance_library_get (self->library, self->slots[i].name, NULL);

		if (s != NULL)
		{
			g_free (self->slots[i].path);
			self->slots[i].path = lrg_substance_get_path (s);
			continue;
		}
		if (self->slots[i].path == NULL || g_file_test (self->slots[i].path, G_FILE_TEST_EXISTS))
			continue;
		drop_preview (self);
		g_clear_pointer (&self->slots[i].path, g_free);
		if (self->n_slots == 1)
		{
			g_set_str (&self->slots[0].name, "window-glass");
			break;
		}
		g_free (self->slots[i].name);
		for (k = i; k + 1 < self->n_slots; k++)
		{
			self->slots[k].name = self->slots[k + 1].name;
			self->slots[k].path = self->slots[k + 1].path;
		}
		self->n_slots--;
		self->slots[self->n_slots].name = NULL;
		self->slots[self->n_slots].path = NULL;
		if (self->current > i || self->current >= self->n_slots)
			self->current--;
		i--;
	}
}

/* The library is asked for when the panel is first seen, or first asked something. */
static void
follow_project (LrgEditorBenchPanel *self)
{
	const gchar *project = self->app != NULL ? lrg_editor_app_get_project_dir (self->app) : NULL;

	if (self->library == NULL)
	{
		self->library = g_object_ref (editor_bench_library (project));
		g_set_str (&self->project, project);
		g_signal_connect_object (self->library, "changed", G_CALLBACK (on_library_changed), self, G_CONNECT_SWAPPED);
		g_signal_connect_object (self->library, "pairs-changed", G_CALLBACK (on_library_changed), self, G_CONNECT_SWAPPED);
		g_signal_connect_object (self->library, "problem", G_CALLBACK (on_problem), self, G_CONNECT_SWAPPED);
		lrg_substance_library_set_watching (self->library, TRUE);
		self->bench = lrg_substance_bench_new ();
		self->kind = g_strdup ("bend");
		self->slots[0].name = g_strdup ("window-glass");
		if (lrg_substance_library_get (self->library, "window-glass", NULL) == NULL)
		{
			/* a library of somebody's own: the first there is */
			g_auto(GStrv) names = lrg_substance_library_list (self->library);

			g_set_str (&self->slots[0].name, names[0] != NULL ? names[0] : "window-glass");
		}
		self->n_slots = 1;
		all_stale (self);
	}
	else if (g_strcmp0 (project, self->project) != 0)
	{
		guint i;
		guint n = 0;

		g_set_str (&self->project, project);
		drop_work (self);
		self->serial++;
		drop_preview (self);
		(void) editor_bench_library (project);
		/* materials of the old project are gone with it */
		for (i = 0; i < self->n_slots; i++)
			if (lrg_substance_library_get (self->library, self->slots[i].name, NULL) != NULL)
			{
				gchar *name = g_steal_pointer (&self->slots[i].name);

				g_clear_pointer (&self->slots[n].name, g_free);
				self->slots[n++].name = name;
			}
		if (n == 0)
		{
			g_set_str (&self->slots[0].name, "window-glass");
			n = 1;
		}
		self->n_slots = n;
		self->current = MIN (self->current, n - 1u);
		all_stale (self);
	}
}

static void
put_at (LrgEditorBenchPanel *self,
        guint                slot,
        const gchar         *name)
{
	leave_value (self);
	g_clear_pointer (&self->refused, g_free);
	g_set_str (&self->slots[slot].name, name);
	g_clear_pointer (&self->slots[slot].path, g_free);
	self->n_slots = MAX (self->n_slots, slot + 1u);
	self->current = slot;
	self->stale_tests = self->stale_values = self->stale_chart = TRUE;
	self->play = TRUE;
}

static void
on_told (const gchar *words,
         gpointer     app)
{
	editor_app_notify (LRG_EDITOR_APP (app), EDITOR_NOTIFY_WARNING, "%s", words);
}

/* Who types 25 over "45 MPa" means 25 MPa, not 25 Pa: a number alone has the unit that
 * stood there. */
static gchar *
with_unit (const gchar *typed,
           const gchar *before)
{
	g_autofree gchar *clean = g_strstrip (g_strdup (typed != NULL ? typed : ""));
	const gchar      *unit = before != NULL ? strchr (before, ' ') : NULL;
	gchar            *end = NULL;

	if (unit == NULL || *clean == '\0' || !(g_ascii_isdigit (before[0]) || strchr ("-.", before[0]) != NULL))
		return g_steal_pointer (&clean);
	(void) g_ascii_strtod (clean, &end);
	if (end == clean || *end != '\0' || !g_ascii_isdigit (clean[strlen (clean) - 1]))
		return g_steal_pointer (&clean);
	return g_strconcat (clean, unit, NULL);
}

static void
tell_error (LrgEditorBenchPanel *self,
            GError              *error)
{
	if (self->app != NULL && error != NULL)
		editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "%s", error->message);
}

/* ==========================================================================
 * Helpers for widgets
 * ========================================================================== */

static gpointer
add_to (gpointer box,
        gpointer child)
{
	lrg_container_add_child (LRG_CONTAINER (box), LRG_WIDGET (child));
	g_object_unref (child);
	return child;
}

static LrgWidget *
new_box (LrgWidget   *box,
         const gchar *name)
{
	lrg_widget_set_name (box, name);
	lrg_container_set_spacing (LRG_CONTAINER (box), 6.0f);
	if (LRG_IS_WRAP_BOX (box))
		lrg_wrap_box_set_line_spacing (LRG_WRAP_BOX (box), 6.0f);
	return box;
}

/* a chip whose words are to be read, not only found */
static LrgWidget *
new_chip (const gchar    *name,
          LrgIcon         icon,
          const gchar    *label,
          EditorChipFunc  func,
          gpointer        user_data)
{
	LrgWidget *chip = editor_chip_new (name, icon, label, func, user_data);

	editor_chip_set_large (chip, TRUE);
	return chip;
}

static LrgWidget *
new_label (const gchar *text)
{
	LrgWidget *label = LRG_WIDGET (lrg_label_new (text));

	lrg_widget_set_valign (label, LRG_ALIGN_CENTER);
	return label;
}

static LrgTextInput *
new_input (const gchar *name,
           const gchar *placeholder,
           gfloat       width)
{
	LrgTextInput *input = lrg_text_input_new_with_placeholder (placeholder);

	lrg_widget_set_name (LRG_WIDGET (input), name);
	if (width > 0.0f)
	{
		lrg_widget_set_min_size (LRG_WIDGET (input), width, 0.0f);
		lrg_widget_set_max_size (LRG_WIDGET (input), width, 0.0f);
	}
	else
		lrg_widget_set_fill_weight (LRG_WIDGET (input), 1.0f);
	return input;
}

static void
set_text (LrgTextInput *input,
          const gchar  *text)
{
	if (g_strcmp0 (lrg_text_input_get_text (input), text) != 0)
		lrg_text_input_set_text (input, text != NULL ? text : "");
}

static void
show (gpointer widget,
      gboolean shown)
{
	if (lrg_widget_get_visible (LRG_WIDGET (widget)) != shown)
		lrg_widget_set_visible (LRG_WIDGET (widget), shown);
}

/* so high it is to be; a layout only when that is another height */
static void
set_height (LrgWidget *widget,
            gfloat     height)
{
	gfloat w = 0.0f;
	gfloat h = 0.0f;

	lrg_widget_get_min_size (widget, &w, &h);
	if (fabsf (h - height) > 0.5f)
	{
		lrg_widget_set_min_size (widget, w, height);
		lrg_widget_set_max_size (widget, 0.0f, height);
	}
}

/* how large the editor's user has everything: 1, 1.5, 2 */
static gfloat
scale_of (LrgEditorBenchPanel *self)
{
	return self->app != NULL && self->app->applied_scale > 0.0 ? (gfloat) self->app->applied_scale : 1.0f;
}

/* so wide it is to be; 0: as it likes */
static void
set_width (LrgWidget *widget,
           gfloat     width)
{
	gfloat w = 0.0f;
	gfloat h = 0.0f;

	lrg_widget_get_min_size (widget, &w, &h);
	if (fabsf (w - width) > 0.5f)
	{
		lrg_widget_set_min_size (widget, width, h);
		lrg_widget_set_max_size (widget, width, 0.0f);
	}
}

/* ==========================================================================
 * The list, and what lies side by side
 * ========================================================================== */

static gint
by_title (gconstpointer a,
          gconstpointer b)
{
	return g_utf8_collate (lrg_substance_get_title (*(LrgSubstance *const *) a), lrg_substance_get_title (*(LrgSubstance *const *) b));
}

static void
show_list (LrgEditorBenchPanel *self)
{
	g_autoptr(GPtrArray) all_there = g_ptr_array_new ();
	const gchar  *search = lrg_text_input_get_text (self->search);
	g_auto(GStrv) names = lrg_substance_library_list (self->library);
	gint          at = -1;
	guint         i;

	self->stale_list = FALSE;
	self->syncing = TRUE;
	g_list_store_remove_all (self->materials);
	for (i = 0; names[i] != NULL; i++)
	{
		LrgSubstance     *s = lrg_substance_library_get (self->library, names[i], NULL);
		g_autofree gchar *all = NULL;

		if (s == NULL)
			continue;
		all = g_strjoin (" ", names[i], lrg_substance_get_title (s), lrg_substance_get_class_name (s), NULL);
		if (search != NULL && *search != '\0' && strstr (names[i], search) == NULL && !g_str_match_string (search, all, TRUE))
			continue;
		g_ptr_array_add (all_there, s);
	}
	g_ptr_array_sort (all_there, by_title);
	for (i = 0; i < all_there->len; i++)
	{
		LrgSubstance *s = g_ptr_array_index (all_there, i);

		if (self->current < self->n_slots && strcmp (lrg_substance_get_name (s), self->slots[self->current].name) == 0)
			at = (gint) i;
		g_list_store_append (self->materials, s);
	}
	lrg_table_unselect_all (self->list);
	if (at >= 0)
	{
		lrg_table_select (self->list, (guint) at);
		lrg_table_scroll_to (self->list, (guint) at, FALSE);
	}
	else if (all_there->len > 0)
		lrg_table_scroll_to (self->list, 0, FALSE);
	self->syncing = FALSE;
}

static void
on_search (LrgTextInput *input,
           gpointer      user_data)
{
	LrgEditorBenchPanel *self = user_data;

	if (!self->syncing)
		self->stale_list = TRUE;
}

static void
on_chosen (LrgWidget *table,
           gpointer   user_data)
{
	LrgEditorBenchPanel     *self = user_data;
	const guint              at = lrg_table_get_selected (self->list);
	g_autoptr(LrgSubstance)  s = NULL;

	if (self->syncing || at == LRG_TABLE_INVALID_POSITION)
		return;
	s = g_list_model_get_item (G_LIST_MODEL (self->materials), at);
	if (s != NULL)
		put_at (self, self->current, lrg_substance_get_name (s));
}

/* what a column has for text: the last one has all that the others leave */
static gfloat
column_room (LrgTable *table,
             guint     column)
{
	const guint n = lrg_table_get_n_columns (table);
	gfloat      room = lrg_widget_get_width (LRG_WIDGET (table));
	guint       i;

	if (column + 1 < n)
		return lrg_table_get_column_width (table, column) - 18.0f;
	for (i = 0; i + 1 < n; i++)
		room -= lrg_table_get_column_width (table, i);
	return MAX (room, lrg_table_get_column_width (table, column)) - 26.0f;
}

/* so much of @text as a column has room for, with dots when that is not all of it */
static gchar *
fit_cell (LrgTable    *table,
          guint        column,
          const gchar *text)
{
	LrgTheme    *theme = lrg_widget_get_theme (LRG_WIDGET (table));
	const gfloat room = column_room (table, column);
	const gfloat size = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE);
	const gfloat spacing = 1.0f;      /* that of LrgLabel, which the table is made of */
	glong        n = g_utf8_strlen (text, -1);
	gfloat       w = 0.0f;

	lrg_paint_measure_text (lrg_theme_get_ui_font (theme), text, size, spacing, &w, NULL);
	if (w <= room || room < 20.0f)
		return g_strdup (text);
	for (n = MIN (n - 1, (glong) ((gfloat) n * room / w) + 2); n > 1; n--)
	{
		g_autofree gchar *head = g_utf8_substring (text, 0, n);
		g_autofree gchar *all = g_strconcat (g_strchomp (head), "\342\200\246", NULL);

		lrg_paint_measure_text (lrg_theme_get_ui_font (theme), all, size, spacing, &w, NULL);
		if (w <= room)
			return g_steal_pointer (&all);
	}
	return g_strdup (text);
}

static gchar *
cell_title (LrgTable  *table,
            LrgWidget *cell,
            GObject   *item,
            guint      position,
            gpointer   user_data)
{
	return fit_cell (table, 0, lrg_substance_get_title (LRG_SUBSTANCE (item)));
}

static void
on_make (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorBenchPanel *self = user_data;
	g_autoptr(GError)    error = NULL;
	g_autofree gchar    *path = lrg_editor_bench_panel_make_like (self, lrg_text_input_get_text (self->title), &error);

	if (path == NULL)
	{
		tell_error (self, error);
		return;
	}
	set_text (self->title, "");
	if (self->app != NULL)
		editor_app_notify (self->app, EDITOR_NOTIFY_SUCCESS, "Three lines are written: %s. Its numbers are on the page Values.", path);
}

static void
on_title_submitted (LrgTextInput *input,
                    gpointer      user_data)
{
	on_make (NULL, user_data);
}

static void
on_slot (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorBenchPanel *self = user_data;
	guint                i;

	for (i = 0; i < self->n_slots; i++)
		if (self->slots[i].chip == chip && self->current != i)
		{
			leave_value (self);
			self->current = i;
			self->stale_list = self->stale_values = self->stale_tests = self->stale_chart = TRUE;
		}
}

/* another place, for the material that is chosen next */
static void
on_beside (LrgWidget *chip,
           gpointer   user_data)
{
	LrgEditorBenchPanel *self = user_data;

	if (self->n_slots < EDITOR_BENCH_MOST)
		put_at (self, self->n_slots, self->slots[self->current].name);
	self->stale_list = TRUE;
}

static void
on_remove (LrgWidget *chip,
           gpointer   user_data)
{
	LrgEditorBenchPanel *self = user_data;
	guint                i;

	if (self->n_slots < 2)
		return;
	leave_value (self);
	g_free (self->slots[self->current].name);
	for (i = self->current; i + 1 < self->n_slots; i++)
	{
		self->slots[i].name = self->slots[i + 1].name;
		g_clear_pointer (&self->slots[i].path, g_free);
	}
	self->slots[--self->n_slots].name = NULL;
	self->current = MIN (self->current, self->n_slots - 1u);
	all_stale (self);
}

/* the thing in the level that is selected; not the level itself */
static LrgNode *
selected_thing (LrgEditorBenchPanel *self)
{
	LrgEditor *editor = editor_of (self);
	LrgNode   *node = editor != NULL ? lrg_editor_selection_get_primary (lrg_editor_get_selection (editor)) : NULL;
	LrgLevel  *level = editor != NULL ? lrg_editor_get_level (editor) : NULL;

	return node != NULL && level != NULL && node != lrg_level_get_root (level) ? node : NULL;
}

static void
on_give (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorBenchPanel          *self = user_data;
	const gchar                  *name = self->slots[self->current].name;
	LrgNode                      *node = selected_thing (self);
	g_autoptr(LrgSubstanceParts)  level = NULL;
	g_autoptr(LrgSubstanceParts)  project = NULL;
	g_autoptr(GError)             error = NULL;
	gboolean                      on;

	if (node == NULL || name == NULL)
		return;
	if (!editor_bench_give (editor_of (self), node, name, &error))
	{
		tell_error (self, error);
		return;
	}
	self->stale_values = TRUE;
	level = editor_bench_get_parts (editor_of (self), self->project, EDITOR_BENCH_LEVEL, NULL, NULL);
	project = editor_bench_get_parts (editor_of (self), self->project, EDITOR_BENCH_PROJECT, NULL, NULL);
	on = (level != NULL && lrg_substance_parts_get (level, "weight") == LRG_SUBSTANCE_SWITCH_ON) || (project != NULL && lrg_substance_parts_get (project, "weight") == LRG_SUBSTANCE_SWITCH_ON);
	if (self->app != NULL)
		editor_app_notify (self->app, EDITOR_NOTIFY_SUCCESS, "%s is made of %s.%s", lrg_node_get_name (node) != NULL ? lrg_node_get_name (node) : "It", name,
		                   on ? "" : " It weighs and breaks like that once the parts Weight and Breaking are on: page Switches.");
}

static void
sync_slots (LrgEditorBenchPanel *self)
{
	guint i;

	for (i = 0; i < EDITOR_BENCH_MOST; i++)
	{
		LrgSubstance *s = substance_at (self, i);

		show (self->slots[i].chip, i < self->n_slots);
		if (i >= self->n_slots)
			continue;
		if (self->slots[i].path == NULL && s != NULL)
			self->slots[i].path = lrg_substance_get_path (s);
		{
			g_autofree gchar *shown = short_title (s != NULL ? lrg_substance_get_title (s) : self->slots[i].name);

			editor_chip_set_label (self->slots[i].chip, shown);
		}
		editor_chip_set_checked (self->slots[i].chip, self->n_slots > 1 && i == self->current);
	}
	lrg_widget_set_enabled (self->beside_chip, self->n_slots < EDITOR_BENCH_MOST);
	show (self->remove_chip, self->n_slots > 1);
	{
		LrgNode          *node = selected_thing (self);
		LrgSubstance     *s = substance_at (self, self->current);
		g_autofree gchar *title = short_title (s != NULL ? lrg_substance_get_title (s) : "This Material");
		g_autofree gchar *label = NULL;

		if (node != NULL)
		{
			const gchar      *name = lrg_node_get_name (node) != NULL ? lrg_node_get_name (node) : "";
			g_autofree gchar *shown = g_utf8_strlen (name, -1) > 18 ? g_utf8_substring (name, 0, 17) : NULL;

			/* both are named: what gets it, and what it gets */
			label = g_strdup_printf ("Make %s%s from %s", *name == '\0' ? "the Selected Thing" : shown != NULL ? shown : name, shown != NULL ? "\342\200\246" : "", title);
		}
		else
			label = g_strdup_printf ("Select a Thing in the Level to Make It from %s", title);
		if (g_strcmp0 (label, self->give_label) != 0)
		{
			g_set_str (&self->give_label, label);
			editor_chip_set_label (self->give_chip, label);
		}
		lrg_widget_set_enabled (self->give_chip, node != NULL);
		/* where there is no room for a hint only what can be pressed is there */
		show (self->give_chip, node != NULL || (!self->low && lrg_widget_get_width (self->slots_row) > scale_of (self) * 420.0f));
	}
}

/* ==========================================================================
 * Tests
 * ========================================================================== */

/* Another test of the same page.  What lies under a pillow test is no floor to push somebody
 * on: a soft test that cannot be done with what is there begins with its first preset. */
static void
choose_kind (LrgEditorBenchPanel *self,
             const gchar         *kind)
{
	g_auto(GStrv) presets = lrg_substance_test_list_presets (kind);

	g_set_str (&self->kind, kind);
	g_clear_pointer (&self->preset, g_free);
	if (is_soft (self) && presets[0] != NULL)
		(void) lrg_editor_bench_panel_use_preset (self, presets[0], NULL);
}

static void
on_kind (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorBenchPanel *self = user_data;
	const gchar         *kind = g_object_get_data (G_OBJECT (chip), "bench-kind");

	if (g_strcmp0 (kind, self->kind) == 0)
		return;
	choose_kind (self, kind);
	self->curve = 0;
	self->stale_tests = TRUE;
	self->play = TRUE;
}

static void
take_option (LrgEditorBenchPanel *self,
             const gchar         *option,
             const gchar         *value)
{
	g_autoptr(GError)  error = NULL;
	const gchar       *unit = NULL;
	g_autofree gchar  *meant = NULL;

	(void) lrg_substance_test_describe_option (self->kind, option, &unit, NULL, NULL, NULL);
	/* what stands there rounded is not what was typed */
	{
		g_autofree gchar *now = strcmp (option, "temperature") == 0 ? _lrg_substance_say (self->tested_at, "K") : lrg_substance_bench_get_word (self->bench, self->kind, option);

		if (g_strcmp0 (now, value) == 0)
			return;
		/* the gun's own speed is shown as an empty field */
		if ((value == NULL || *value == '\0') && unit != NULL && lrg_substance_bench_get_number (self->bench, self->kind, option) == 0.0)
			return;
		meant = with_unit (value, now);
	}
	if (!lrg_editor_bench_panel_set_option (self, option, *meant != '\0' ? meant : NULL, &error))
		tell_error (self, error);
	/* the field says again what holds */
	g_clear_pointer (&self->kind_of_options, g_free);
	self->stale_tests = TRUE;
}

static void
on_option_submitted (LrgTextInput *input,
                     gpointer      user_data)
{
	take_option (LRG_EDITOR_BENCH_PANEL (user_data), g_object_get_data (G_OBJECT (input), "bench-option"), lrg_text_input_get_text (input));
}

/* leaving a field takes it too */
static void
on_option_state (LrgTextInput *input,
                 GParamSpec   *pspec,
                 gpointer      user_data)
{
	LrgEditorBenchPanel *self = LRG_EDITOR_BENCH_PANEL (user_data);

	if (!self->syncing && !lrg_text_input_get_focused (input))
		take_option (self, g_object_get_data (G_OBJECT (input), "bench-option"), lrg_text_input_get_text (input));
}

static void
on_option_chosen (LrgComboBox *box,
                  gpointer     user_data)
{
	LrgEditorBenchPanel *self = LRG_EDITOR_BENCH_PANEL (user_data);

	if (!self->syncing && lrg_combo_box_get_selected (box) >= 0)
		take_option (self, g_object_get_data (G_OBJECT (box), "bench-option"), lrg_combo_box_get_selected_text (box));
}

/* "under-water" -> "Under water" */
static gchar *
nice_name (const gchar *name)
{
	gchar *nice = g_strdup (name);

	g_strdelimit (nice, "-", ' ');
	*nice = g_ascii_toupper (*nice);
	return nice;
}

static void
on_kind_listed (LrgComboBox *box,
                gpointer     user_data)
{
	LrgEditorBenchPanel *self = user_data;
	g_auto(GStrv)        kinds = list_beside (self);
	const gint           at = lrg_combo_box_get_selected (box);

	if (self->syncing || at < 0 || (guint) at >= g_strv_length (kinds) || strcmp (kinds[at], self->kind) == 0)
		return;
	(void) lrg_editor_bench_panel_set_test (self, kinds[at], NULL);
}

static void
on_more_options (LrgWidget *chip,
                 gpointer   user_data)
{
	LrgEditorBenchPanel *self = user_data;

	self->more_options = !self->more_options;
	g_clear_pointer (&self->kind_of_options, g_free);
	self->stale_tests = TRUE;
}

static void
on_preset (LrgComboBox *box,
           gpointer     user_data)
{
	LrgEditorBenchPanel *self = user_data;
	g_autoptr(GError)    error = NULL;

	if (self->syncing || lrg_combo_box_get_selected (box) < 1)
		return;
	if (!lrg_editor_bench_panel_use_preset (self, lrg_combo_box_get_selected_text (box), &error))
		tell_error (self, error);
}

static void
build_options (LrgEditorBenchPanel *self)
{
	g_auto(GStrv)     names = NULL;
	g_autoptr(GList)  old = NULL;
	guint             i;
	const gdouble     warmth = _lrg_substance_bench_get_warmth (self->bench, self->kind, substance_at (self, self->current), NULL);

	const gboolean    few = self->low && !self->more_options;
	guint             own = 0;
	guint             hidden = 0;

	if (g_strcmp0 (self->kind, self->kind_of_options) == 0 && (warmth == self->tested_at || isnan (warmth)))
		return;
	self->tested_at = warmth;
	g_set_str (&self->kind_of_options, self->kind);
	self->syncing = TRUE;
	lrg_container_remove_all (LRG_CONTAINER (self->options));
	if (self->narrow)
	{
		/* the tests in one line instead of two or three */
		LrgComboBox   *box = lrg_combo_box_new ();
		g_auto(GStrv)  kinds = list_beside (self);

		lrg_widget_set_name (LRG_WIDGET (box), "bench-kind-list");
		for (i = 0; kinds[i] != NULL; i++)
		{
			lrg_combo_box_append (box, lrg_substance_test_describe_kind (kinds[i], NULL));
			if (strcmp (kinds[i], self->kind) == 0)
				lrg_combo_box_set_selected (box, (gint) i);
		}
		g_signal_connect (box, "changed", G_CALLBACK (on_kind_listed), self);
		add_to (self->options, box);
	}
	{
		g_auto(GStrv) presets = lrg_substance_test_list_presets (self->kind);

		if (presets[0] != NULL)
		{
			LrgComboBox *box = lrg_combo_box_new ();
			LrgWidget   *pair = add_to (self->options, new_box (LRG_WIDGET (lrg_hbox_new ()), "bench-pair"));

			lrg_widget_set_name (LRG_WIDGET (box), "bench-preset");
			lrg_widget_set_min_size (LRG_WIDGET (box), scale_of (self) * 210.0f, 0.0f);
			/* what was changed by hand is none of them */
			lrg_combo_box_append (box, "...");
			lrg_combo_box_set_selected (box, 0);
			for (i = 0; presets[i] != NULL; i++)
			{
				lrg_combo_box_append (box, presets[i]);
				if (g_strcmp0 (presets[i], self->preset) == 0)
					lrg_combo_box_set_selected (box, (gint) i + 1);
			}
			g_signal_connect (box, "changed", G_CALLBACK (on_preset), self);
			add_to (pair, new_label ("Begin with"));
			add_to (pair, box);
		}
	}
	names = lrg_substance_test_list_options (self->kind);
	for (i = 0; names[i] != NULL; i++)
	{
		const gboolean    common = strcmp (names[i], "temperature") == 0 || strcmp (names[i], "wetness") == 0 || strcmp (names[i], "laws") == 0;
		const gchar      *unit;
		const gchar      *choices;
		g_autofree gchar *value = lrg_substance_bench_get_word (self->bench, self->kind, names[i]);
		g_autofree gchar *widget = g_strdup_printf ("bench-option-%s", names[i]);
		g_autofree gchar *label = nice_name (names[i]);
		LrgWidget        *pair = add_to (self->options, new_box (LRG_WIDGET (lrg_hbox_new ()), "bench-pair"));

		/* where it is low: its thickness and the first two that are of this test alone */
		if (!common && strcmp (names[i], "thickness") != 0)
			own++;
		if (few && (common || own > 2))
		{
			lrg_widget_set_visible (pair, FALSE);
			hidden++;
		}
		(void) lrg_substance_test_describe_option (self->kind, names[i], &unit, NULL, NULL, &choices);
		if (strcmp (names[i], "temperature") == 0)
		{
			/* ice is tested colder than a room, and the field is to say so */
			g_free (value);
			value = _lrg_substance_say (self->tested_at, "K");
		}
		add_to (pair, new_label (label));
		if (unit == NULL && choices != NULL)
		{
			LrgComboBox  *box = lrg_combo_box_new ();
			g_auto(GStrv) words = g_strsplit (choices, " ", -1);
			guint         k;

			lrg_widget_set_name (LRG_WIDGET (box), widget);
			for (k = 0; words[k] != NULL; k++)
			{
				lrg_combo_box_append (box, words[k]);
				if (g_strcmp0 (words[k], value) == 0)
					lrg_combo_box_set_selected (box, (gint) k);
			}
			g_object_set_data_full (G_OBJECT (box), "bench-option", g_strdup (names[i]), g_free);
			g_signal_connect (box, "changed", G_CALLBACK (on_option_chosen), self);
			add_to (pair, box);
		}
		else
		{
			/* a speed of 0 stands for that of the gun */
			const gboolean own_speed = unit != NULL && strcmp (names[i], "speed") == 0 && strcmp (self->kind, "shoot") == 0 && lrg_substance_bench_get_number (self->bench, self->kind, names[i]) == 0.0;
			LrgTextInput  *input = new_input (widget, own_speed ? "as shot" : unit != NULL ? "a number" : "a material", scale_of (self) * (unit != NULL ? 78.0f : 100.0f));

			lrg_text_input_set_text (input, own_speed ? "" : value);
			g_object_set_data_full (G_OBJECT (input), "bench-option", g_strdup (names[i]), g_free);
			g_signal_connect (input, "submitted", G_CALLBACK (on_option_submitted), self);
			g_signal_connect (input, "notify::focused", G_CALLBACK (on_option_state), self);
			add_to (pair, input);
		}
	}
	if (hidden > 0 || (self->low && self->more_options))
	{
		LrgWidget *chip = add_to (self->options, new_chip ("bench-more-options", hidden > 0 ? LRG_ICON_PLUS : LRG_ICON_MINUS, hidden > 0 ? "More" : "Fewer", on_more_options, self));

		lrg_widget_set_valign (chip, LRG_ALIGN_CENTER);
	}
	self->syncing = FALSE;
}

static void
piece_color (LrgSubstance *s,
             GrlColor     *out)
{
	gfloat color[4];

	out->r = out->g = out->b = 0x90;
	out->a = 255;
	if (s == NULL || !lrg_substance_get_color (s, lrg_substance_property_find ("color"), color))
		return;
	out->r = (guint8) (color[0] * 255.0f + 0.5f);
	out->g = (guint8) (color[1] * 255.0f + 0.5f);
	out->b = (guint8) (color[2] * 255.0f + 0.5f);
}

static void
on_curve (LrgWidget *chip,
          gpointer   user_data)
{
	LrgEditorBenchPanel *self = user_data;

	self->curve = GPOINTER_TO_UINT (g_object_get_data (G_OBJECT (chip), "bench-curve"));
	self->stale_tests = TRUE;
}

/* the curves of the tests, and what was measured of the one that is shown */
static void
show_curves (LrgEditorBenchPanel *self)
{
	g_autoptr(GString)  words = g_string_new (NULL);
	LrgSubstanceTest   *first = NULL;
	const gchar        *name = NULL;
	guint               i;
	guint               k;

	editor_plot_clear (self->plot, "No curve: see above why.");
	for (i = 0; i < self->n_slots && first == NULL; i++)
		first = self->slots[i].test;
	lrg_container_remove_all (LRG_CONTAINER (self->curves_row));
	if (first != NULL && self->curve >= lrg_substance_test_get_n_curves (first))
		self->curve = 0;
	for (i = 0; first != NULL && lrg_substance_test_get_n_curves (first) > 1 && i < lrg_substance_test_get_n_curves (first); i++)
	{
		g_autofree gchar *widget = g_strdup_printf ("bench-curve-%u", i);
		g_autofree gchar *label = nice_name (lrg_substance_test_describe_curve (first, i, NULL, NULL, NULL, NULL));
		LrgWidget        *chip = new_chip (widget, LRG_ICON_NONE, label, on_curve, self);

		g_object_set_data (G_OBJECT (chip), "bench-curve", GUINT_TO_POINTER (i));
		editor_chip_set_checked (chip, i == self->curve);
		add_to (self->curves_row, chip);
	}
	show (self->curves_row, first != NULL && lrg_substance_test_get_n_curves (first) > 1);
	if (first != NULL)
	{
		const gchar *x;
		const gchar *x_unit;
		const gchar *y;
		const gchar *y_unit;

		name = lrg_substance_test_describe_curve (first, self->curve, &x, &x_unit, &y, &y_unit);
		if (name != NULL)
			editor_plot_set_axes (self->plot, x, x_unit, FALSE, y, y_unit, FALSE);
	}
	for (i = 0; name != NULL && i < self->n_slots; i++)
	{
		LrgSubstance            *s = substance_at (self, i);
		LrgSubstanceTest        *test = self->slots[i].test;
		const LrgSubstancePoint *points;
		guint                    curve;
		guint                    series;
		guint                    n;

		if (test == NULL || s == NULL)
			continue;
		/* the same curve, which may have another number where one is left out */
		for (curve = 0; curve < lrg_substance_test_get_n_curves (test); curve++)
			if (strcmp (lrg_substance_test_describe_curve (test, curve, NULL, NULL, NULL, NULL), name) == 0)
				break;
		points = lrg_substance_test_get_curve (test, curve, &n);
		if (points == NULL)
			continue;
		series = editor_plot_add_series (self->plot, EDITOR_PLOT_LINE, lrg_substance_get_title (s), i);
		for (k = 0; k < n; k++)
			editor_plot_add_point (self->plot, series, points[k].x, points[k].y, NULL);
		for (k = 0; k < lrg_substance_test_get_n_marks (test); k++)
		{
			guint        of;
			gdouble      x;
			gdouble      y;
			const gchar *text = lrg_substance_test_get_mark (test, k, &of, &x, &y);

			if (of == curve)
				editor_plot_add_mark (self->plot, series, x, y, text);
		}
	}
	for (i = 0; name != NULL && i < self->n_slots; i++)
	{
		LrgSubstance        *s = substance_at (self, i);
		g_autoptr(GPtrArray) curves = NULL;

		if (self->slots[i].test == NULL || s == NULL)
			continue;
		curves = lrg_substance_bench_find_curves (self->bench, self->kind, s);
		for (k = 0; k < curves->len; k++)
		{
			LrgMeasuredCurve        *curve = g_ptr_array_index (curves, k);
			const LrgSubstancePoint *points;
			gdouble                  scale[4];
			const gint               which = _lrg_substance_bench_match (self->slots[i].test, curve, scale);
			const gdouble            apart = lrg_substance_bench_compare (self->bench, self->slots[i].test, curve);
			guint                    series;
			guint                    n;
			guint                    j;

			if (which < 0 || strstr (words->str, lrg_measured_curve_get_source (curve)) != NULL)
				continue;
			if (strcmp (lrg_substance_test_describe_curve (self->slots[i].test, (guint) which, NULL, NULL, NULL, NULL), name) == 0)
			{
				/* only so far as the curves here go would be flattery */
				points = lrg_measured_curve_get_points (curve, &n, NULL, NULL, NULL, NULL);
				series = editor_plot_add_series (self->plot, EDITOR_PLOT_RINGS, "measured", G_MAXUINT);
				for (j = 0; j < n; j++)
					editor_plot_add_point (self->plot, series, points[j].x * scale[0] + scale[1], points[j].y * scale[2] + scale[3], lrg_measured_curve_get_title (curve));
			}
			g_string_append_printf (words, "%sMeasured (%s): %s. %s.", words->len > 0 ? "\n" : "",
			                        lrg_substance_test_describe_curve (self->slots[i].test, (guint) which, NULL, NULL, NULL, NULL), lrg_measured_curve_get_title (curve),
			                        lrg_measured_curve_get_source (curve));
			if (isfinite (apart))
				g_string_append_printf (words, " The curve here is %.0f %% off on the mean.", 100.0 * apart);
		}
	}
	editor_bench_note_set (self->measured, words->str, LRG_THEME_COLOR_TEXT_MUTED);
}

/* the numbers as a table: what cannot be read off a curve, and for whoever cannot see it */
static void
show_numbers (LrgEditorBenchPanel *self)
{
	g_autoptr(GString) text = g_string_new (NULL);
	LrgSubstanceTest  *first = NULL;
	g_auto(GStrv)      names = NULL;
	guint              i;
	guint              k;

	for (i = 0; i < self->n_slots && first == NULL; i++)
		first = self->slots[i].test;
	names = first != NULL ? lrg_substance_test_list_numbers (first) : g_new0 (gchar *, 1);
	for (k = 0; names[k] != NULL; k++)
	{
		const gchar      *meaning = NULL;
		g_autofree gchar *label = nice_name (names[k]);
		g_autofree gchar *any = lrg_substance_test_describe_number (first, names[k], NULL, &meaning);

		g_string_append_printf (text, "%s%s: ", k > 0 ? "\n" : "", label);
		for (i = 0; i < self->n_slots; i++)
		{
			g_autofree gchar *number = self->slots[i].test != NULL ? lrg_substance_test_describe_number (self->slots[i].test, names[k], NULL, NULL) : NULL;

			g_string_append_printf (text, "%s%s", i > 0 ? "  |  " : "", number != NULL ? number : "-");
		}
		g_string_append_printf (text, "  (%s)", meaning != NULL ? meaning : "");
	}
	editor_bench_note_set (self->numbers, text->str, LRG_THEME_COLOR_TEXT_MUTED);
}

/* what the pictures are of; another option leaves them where they are for a moment */
static gchar *
what_lies_there (LrgEditorBenchPanel *self)
{
	GString *text = g_string_new (self->kind);
	guint    i;

	for (i = 0; i < self->n_slots; i++)
		g_string_append_printf (text, "|%s", self->slots[i].name);
	return g_string_free (text, FALSE);
}

/* Shows the results of all places, or @waiting in the place of all, and why there is none. */
static void
show_tests (LrgEditorBenchPanel *self,
            const gchar         *waiting)
{
	guint i;

	for (i = 0; i < EDITOR_BENCH_MOST; i++)
	{
		Slot         *slot = &self->slots[i];
		LrgSubstance *s = substance_at (self, i);
		const GError *error = NULL;
		GrlColor      color;

		g_clear_object (&slot->test);
		g_clear_pointer (&slot->problem, g_free);
		show (editor_piece_get_widget (slot->piece), i < self->n_slots);
		show (slot->note, i < self->n_slots);
		if (i >= self->n_slots)
			continue;
		if (waiting == NULL)
			g_set_object (&slot->test, editor_bench_work_get_test (self->testing, i, &error));
		if (slot->test == NULL)
			slot->problem = g_strdup (waiting != NULL                                                  ? waiting :
			                          g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED) ? "the test was stopped. Again does it from the beginning." :
			                          error != NULL                                                    ? error->message : "this material is not there any more");
		piece_color (s, &color);
		editor_piece_set_test (slot->piece, slot->test, &color, self->play);
		editor_piece_set_look (slot->piece, s != NULL ? lrg_substance_get_class_name (s) : NULL);
		{
			g_autofree gchar *words = NULL;
			g_autofree gchar *title = short_title (s != NULL ? lrg_substance_get_title (s) : "");

			words = g_strdup_printf ("%s%s%s", self->n_slots > 1 && s != NULL ? title : "", self->n_slots > 1 && s != NULL ? ": " : "",
			                         slot->test != NULL ? lrg_substance_test_get_sentence (slot->test) : slot->problem);
			editor_bench_note_set (slot->note, words, slot->test != NULL ? LRG_THEME_COLOR_TEXT : waiting != NULL ? LRG_THEME_COLOR_TEXT_MUTED : LRG_THEME_COLOR_WARNING);
		}
	}
	if (waiting == NULL)
		self->play = FALSE;
	show_curves (self);
	show_numbers (self);
	lrg_widget_set_enabled (self->hear_chip, self->slots[self->current].test != NULL && lrg_substance_test_get_sound (self->slots[self->current].test) != NULL);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

/* Takes what the test has come to: FALSE when it is still at it.  What is outdated is
 * dropped, and to be done again. */
static gboolean
take_tests (LrgEditorBenchPanel *self,
            gdouble              seconds)
{
	if (self->testing == NULL)
		return TRUE;
	if (self->stale_tests || editor_bench_work_is_outdated (self->testing))
	{
		self->stale_tests = TRUE;
		g_clear_pointer (&self->testing, editor_bench_work_free);
		return TRUE;
	}
	if (!editor_bench_work_wait (self->testing, seconds))
		return FALSE;
	show_tests (self, NULL);
	g_free (self->shown);
	self->shown = what_lies_there (self);
	g_clear_pointer (&self->testing, editor_bench_work_free);
	return TRUE;
}

static const gchar being_tested[] = "It is being tested\342\200\246";

/* Begins the tests that are due.  Most are done within this frame; for others the window
 * goes on, and attend() shows them. */
static void
run_tests (LrgEditorBenchPanel *self)
{
	LrgSubstance     *all[EDITOR_BENCH_MOST];
	g_autofree gchar *there = NULL;
	const gchar      *meaning = NULL;
	guint             i;

	g_clear_pointer (&self->testing, editor_bench_work_free);
	self->stale_tests = FALSE;
	if (lrg_substance_test_describe_kind (self->kind, &meaning) == NULL)
	{
		/* a game took it away */
		g_auto(GStrv) kinds = self->page == LRG_EDITOR_BENCH_PAGE_SOFT ? lrg_substance_test_list_group (SOFT) : lrg_substance_test_list_kinds ();

		g_set_str (&self->kind, kinds[0] != NULL ? kinds[0] : "bend");
		(void) lrg_substance_test_describe_kind (self->kind, &meaning);
	}
	build_options (self);
	for (i = 0; i < self->kind_chips->len; i++)
	{
		LrgWidget   *chip = g_ptr_array_index (self->kind_chips, i);
		const gchar *kind = g_object_get_data (G_OBJECT (chip), "bench-kind");

		editor_chip_set_checked (chip, g_strcmp0 (kind, self->kind) == 0);
		show (chip, (g_strcmp0 (lrg_substance_test_get_group (kind), SOFT) == 0) == is_soft (self));
	}
	editor_bench_note_set (self->kind_note, meaning != NULL ? meaning : "", LRG_THEME_COLOR_TEXT_MUTED);
	for (i = 0; i < self->n_slots; i++)
		all[i] = substance_at (self, i);
	self->waiting_said = FALSE;
	self->testing = editor_bench_work_start (editor_of (self), self->bench, EDITOR_BENCH_TESTS, self->kind, all, self->n_slots, FALSE, NULL);
	/* what was cancelled is not out of the way yet: the next frame tries again */
	if (self->testing == NULL)
		self->stale_tests = TRUE;
	else if (take_tests (self, IN_FRAME))
		return;
	/* the pictures of other materials, or of another test, would be a lie */
	there = what_lies_there (self);
	if (g_strcmp0 (there, self->shown) != 0)
	{
		show_tests (self, being_tested);
		g_clear_pointer (&self->shown, g_free);
		self->waiting_said = TRUE;
	}
}

/* The tests as they are now, for one who cannot wait for a frame. */
static void
finish_tests (LrgEditorBenchPanel *self)
{
	guint tries;

	/* a material may change under it; not for ever */
	for (tries = 0; tries < 5 && (self->stale_tests || self->testing != NULL); tries++)
	{
		if (self->stale_tests)
			run_tests (self);
		(void) take_tests (self, INFINITY);
	}
}

static void
on_play (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorBenchPanel *self = user_data;
	guint                i;

	for (i = 0; i < self->n_slots; i++)
	{
		editor_piece_play (self->slots[i].piece);
		/* one that was stopped, or that nobody could do */
		if (self->slots[i].test == NULL && self->testing == NULL)
			self->stale_tests = self->play = TRUE;
	}
}

/* Stops what is worked out; what a search has found by then stays. */
static void
on_stop (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorBenchPanel *self = user_data;

	if (self->testing != NULL)
		editor_bench_work_stop (self->testing);
	if (self->searching != NULL)
		editor_bench_work_stop (self->searching);
	if (self->following != NULL)
		editor_bench_work_stop (self->following);
}

/* Only a click makes a sound, and only then is the device opened. */
static void
on_hear (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorBenchPanel *self = user_data;
	LrgSubstanceTest    *test = self->slots[self->current].test;
	g_autoptr(GError)    error = NULL;
	g_autofree gchar    *path = NULL;
	GrlAudioDevice      *device;

	if (test == NULL || lrg_substance_test_get_sound (test) == NULL)
		return;
	path = g_build_filename (g_get_user_cache_dir (), "libregnum", "bench.wav", NULL);
	{
		g_autofree gchar *folder = g_path_get_dirname (path);

		g_mkdir_with_parents (folder, 0755);
	}
	if (!lrg_substance_test_save_sound (test, path, 0.6, &error))
	{
		tell_error (self, error);
		return;
	}
	device = grl_audio_device_get_default ();
	if (device == NULL || (!grl_audio_device_is_ready (device) && !grl_audio_device_init_audio (device)))
	{
		if (self->app != NULL)
			editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "There is no sound device here; the sound is in %s", path);
		return;
	}
	if (self->sound != NULL)
		grl_sound_stop (self->sound);
	g_clear_object (&self->sound);
	self->sound = grl_sound_new_from_file (path, &error);
	if (self->sound == NULL)
		tell_error (self, error);
	else
		grl_sound_play (self->sound);
}

/* ==========================================================================
 * Values
 * ========================================================================== */

static gchar *
value_text (LrgSubstance *s,
            guint         property)
{
	gfloat color[4];

	if (lrg_substance_get_text (s, property) != NULL)
		return g_strdup (lrg_substance_get_text (s, property));
	if (lrg_substance_get_color (s, property, color))
		return g_strdup_printf ("#%02x%02x%02x", (guint) (color[0] * 255.0f + 0.5f), (guint) (color[1] * 255.0f + 0.5f), (guint) (color[2] * 255.0f + 0.5f));
	return lrg_substance_format_number (lrg_substance_get (s, property), lrg_substance_property_get (property)->unit);
}

static gchar *
origin_text (LrgSubstance *s,
             guint         property)
{
	const gchar *source = lrg_substance_get_source (s, property);
	const gchar *giver = lrg_substance_get_giver (s, property);

	switch (lrg_substance_get_origin (s, property))
	{
	case LRG_SUBSTANCE_ORIGIN_GIVEN:
		return g_strdup (source != NULL ? source : "its own file, without a source");
	case LRG_SUBSTANCE_ORIGIN_TAKEN_OVER:
		return g_strdup_printf ("from %s%s%s", giver != NULL ? giver : "what it is like", source != NULL ? ": " : "", source != NULL ? source : "");
	case LRG_SUBSTANCE_ORIGIN_WORKED_OUT:
		return g_strdup_printf ("= %s", source != NULL ? source : "");
	case LRG_SUBSTANCE_ORIGIN_GUESSED:
		return g_strdup_printf ("usual for %s", giver != NULL ? giver : "anything");
	case LRG_SUBSTANCE_ORIGIN_UNKNOWN:
	default:
		return g_strdup ("");
	}
}

static const LrgSubstanceDoubt *
doubt_about (LrgEditorBenchPanel *self,
             const gchar         *property)
{
	guint i;

	for (i = 0; self->doubts != NULL && i < self->doubts->len; i++)
		if (strcmp (((LrgSubstanceDoubt *) g_ptr_array_index (self->doubts, i))->property, property) == 0)
			return g_ptr_array_index (self->doubts, i);
	return NULL;
}

/* Takes what the search has found: FALSE when it is still at it. */
static gboolean
take_doubts (LrgEditorBenchPanel *self,
             gdouble              seconds)
{
	gboolean   complete;
	GPtrArray *found;

	if (self->searching == NULL)
		return TRUE;
	if (self->searching_at == self->serial && !editor_bench_work_is_outdated (self->searching))
	{
		if (!editor_bench_work_wait (self->searching, seconds))
			return FALSE;
		found = editor_bench_work_get_doubts (self->searching, &complete);
		g_clear_pointer (&self->doubts, g_ptr_array_unref);
		self->doubts = g_ptr_array_ref (found);
		self->doubts_cut = !complete;
		self->doubts_at = self->searching_at;
		g_set_str (&self->doubts_of, self->searching_of);
	}
	g_clear_pointer (&self->searching, editor_bench_work_free);
	return TRUE;
}

/* Worked out once for a material and its state: a second or two, for a thick piece in a
 * fire much longer.  The lines are empty until then. */
static void
find_doubts (LrgEditorBenchPanel *self)
{
	LrgSubstance *s = current_of_library (self);
	const gchar  *name = s != NULL ? lrg_substance_get_name (s) : NULL;

	if (s != NULL && self->doubts != NULL && self->doubts_at == self->serial && g_strcmp0 (self->doubts_of, name) == 0)
		return;
	g_clear_pointer (&self->doubts, g_ptr_array_unref);
	if (s != NULL && self->searching != NULL && self->searching_at == self->serial && g_strcmp0 (self->searching_of, name) == 0)
		return;
	g_clear_pointer (&self->searching, editor_bench_work_free);
	if (s == NULL)
		return;
	self->searching = editor_bench_work_start (editor_of (self), self->bench, EDITOR_BENCH_GUESSES, NULL, &s, 1, FALSE, NULL);
	self->searching_at = self->serial;
	g_set_str (&self->searching_of, name);
	/* no room yet: the next frame tries again */
	if (self->searching == NULL)
		self->stale_values = TRUE;
	else
		(void) take_doubts (self, IN_FRAME);
}

static void
add_line (LrgEditorBenchPanel *self,
          LrgSubstance        *s,
          guint                property,
          gint                *at)
{
	const LrgSubstanceProperty *p = lrg_substance_property_get (property);
	const LrgSubstanceDoubt    *doubt = doubt_about (self, p->name);
	g_autoptr(BenchLine)        line = g_object_new (TYPE_BENCH_LINE, NULL);

	line->property = property;
	/* to three digits here; all of them stand in the field where it is changed */
	line->value = p->kind == LRG_SUBSTANCE_KIND_NUMBER ? _lrg_substance_say (lrg_substance_get (s, property), p->unit) : value_text (s, property);
	if (doubt != NULL)
		line->mark = g_strdup_printf ("guess, %.0f %%", 100.0 * doubt->effect);
	else
		line->mark = g_strdup (lrg_substance_is_guess (s, property) ? "guess" : "");
	line->from = origin_text (s, property);
	if (self->show == SHOW_DOUBTS && doubt != NULL)
	{
		g_autofree gchar *why = g_strdup_printf ("a fifth more or less changes %s of %s by %.0f %%", doubt->number, doubt->kind, 100.0 * doubt->effect);

		g_set_str (&line->from, why);
	}
	if (property == self->property)
		*at = (gint) g_list_model_get_n_items (G_LIST_MODEL (self->lines));
	g_list_store_append (self->lines, line);
}

static void
show_lines (LrgEditorBenchPanel *self)
{
	LrgSubstance *s = substance_at (self, self->current);
	gint          at = -1;
	guint         i;

	self->syncing = TRUE;
	g_list_store_remove_all (self->lines);
	if (self->show == SHOW_DOUBTS)
	{
		find_doubts (self);
		for (i = 0; s != NULL && self->doubts != NULL && i < self->doubts->len; i++)
			add_line (self, s, lrg_substance_property_find (((LrgSubstanceDoubt *) g_ptr_array_index (self->doubts, i))->property), &at);
	}
	else
	{
		g_clear_pointer (&self->doubts, g_ptr_array_unref);
		g_clear_pointer (&self->searching, editor_bench_work_free);
		for (i = 1; s != NULL && i <= lrg_substance_property_get_count (); i++)
		{
			const LrgSubstanceOrigin origin = lrg_substance_get_origin (s, i);

			if (origin == LRG_SUBSTANCE_ORIGIN_UNKNOWN || (self->show == SHOW_OWN && origin != LRG_SUBSTANCE_ORIGIN_GIVEN) ||
			    (self->show == SHOW_GUESSES && !lrg_substance_is_guess (s, i)))
				continue;
			add_line (self, s, i, &at);
		}
	}
	lrg_table_unselect_all (self->values);
	if (at >= 0)
		lrg_table_select (self->values, (guint) at);
	self->syncing = FALSE;
	for (i = 0; i < N_SHOWS; i++)
		editor_chip_set_checked (self->show_chips[i], i == self->show);
}

/* the scale of the slider: from the least to the most that is usual, by the logarithm
 * where that is more than twenty times */
static gboolean
slider_scale (const LrgSubstanceProperty *p,
              gdouble                     value,
              gdouble                    *out_low,
              gdouble                    *out_high,
              gboolean                   *out_logs)
{
	gdouble low = p->usual_minimum;
	gdouble high = p->usual_maximum;

	if (p->kind != LRG_SUBSTANCE_KIND_NUMBER || !isfinite (value) || p->worked_out)
		return FALSE;
	if (!isfinite (low) || !isfinite (high) || high <= low || fabs (low) > 1e25 || fabs (high) > 1e25)
	{
		low = value > 0.0 ? 0.1 * value : 0.0;
		high = value > 0.0 ? 10.0 * value : 1.0;
	}
	low = MIN (low, value);
	high = MAX (high, value);
	*out_logs = low > 0.0 && high > 20.0 * low;
	/* where little is usual, zero is in it: from a ten-thousandth on by the logarithm */
	if (low <= 0.0 && value > 0.0 && high > 200.0 * value)
	{
		low = 1e-4 * high;
		low = MIN (low, 0.1 * value);
		*out_logs = TRUE;
	}
	*out_low = low;
	*out_high = high;
	return TRUE;
}

static void
show_curve_of_value (LrgEditorBenchPanel *self,
                     LrgSubstance        *s)
{
	static const gchar *const axes[SUBSTANCE_AXES] = { "warmth", "water", "speed of loading", "pitch" };
	static const gchar *const units[SUBSTANCE_AXES] = { "K", "1", "1/s", "Hz" };
	const LrgSubstanceProperty *p = lrg_substance_property_get (self->property);
	const SubstanceData        *data;
	const SubstanceValue       *v = NULL;
	const SubstanceCurve       *curve = NULL;
	gpointer                    reader;
	guint                       a;
	guint                       i;

	lrg_container_remove_all (LRG_CONTAINER (self->axis_row));
	reader = _lrg_substance_enter ();
	data = _lrg_substance_get_data (s);
	if (self->property < data->n_slots && data->slots[self->property] != 0)
		v = &data->values[data->slots[self->property] - 1u];
	if (v != NULL && v->curves[self->axis] == NULL)
		for (a = 0; a < SUBSTANCE_AXES; a++)
			if (v->curves[a] != NULL)
			{
				self->axis = (LrgSubstanceAxis) a;
				break;
			}
	curve = v != NULL ? v->curves[self->axis] : NULL;
	if (!self->held_down)
		editor_plot_clear (self->curve_plot, "");
	if (curve != NULL && !self->held_down)
	{
		const guint series = editor_plot_add_series (self->curve_plot, EDITOR_PLOT_LINE, "", 0);

		editor_plot_set_axes (self->curve_plot, axes[self->axis], units[self->axis], curve->logarithmic, p->name, p->unit, FALSE);
		for (i = 0; i < curve->n; i++)
			editor_plot_add_point (self->curve_plot, series, curve->x[i], curve->y[i] * v->base, NULL);
	}
	_lrg_substance_leave (reader);
	show (editor_plot_get_widget (self->curve_plot), curve != NULL);
	{
		guint n = 0;

		for (a = 0; a < SUBSTANCE_AXES; a++)
			n += lrg_substance_has_curve (s, self->property, (LrgSubstanceAxis) a) ? 1 : 0;
		show (self->axis_row, n > 1);
	}
}

static void
on_axis (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorBenchPanel *self = user_data;

	self->axis = (LrgSubstanceAxis) GPOINTER_TO_INT (g_object_get_data (G_OBJECT (chip), "bench-axis"));
	self->stale_values = TRUE;
}

static void
show_axes (LrgEditorBenchPanel *self,
           LrgSubstance        *s)
{
	static const gchar *const by[SUBSTANCE_AXES] = { "By Warmth", "By Water", "By Speed", "By Pitch" };
	guint                     a;

	for (a = 0; a < SUBSTANCE_AXES; a++)
	{
		g_autofree gchar *name = g_strdup_printf ("bench-axis-%u", a);
		LrgWidget        *chip;

		if (!lrg_substance_has_curve (s, self->property, (LrgSubstanceAxis) a))
			continue;
		chip = new_chip (name, LRG_ICON_NONE, by[a], on_axis, self);
		g_object_set_data (G_OBJECT (chip), "bench-axis", GUINT_TO_POINTER (a));
		editor_chip_set_checked (chip, a == (guint) self->axis);
		add_to (self->axis_row, chip);
	}
}

static void
show_editor (LrgEditorBenchPanel *self)
{
	LrgSubstance               *s = substance_at (self, self->current);
	LrgSubstance               *mine = current_of_library (self);
	const LrgSubstanceProperty *p = self->property != 0 ? lrg_substance_property_get (self->property) : NULL;
	const gboolean              on = s != NULL && mine != NULL && p != NULL;
	g_autofree gchar           *path = mine != NULL ? lrg_substance_get_path (mine) : NULL;
	const gboolean              foreign = path == NULL || _lrg_substance_library_is_foreign (self->library, path);
	const gboolean              can = on && !foreign && !p->worked_out && strcmp (p->name, "class") != 0;
	gdouble                     low = 0.0;
	gdouble                     high = 1.0;
	gboolean                    logs = FALSE;
	gboolean                    slides;

	self->syncing = TRUE;
	self->own = mine != NULL && !foreign;
	show (self->edit_row, can);
	slides = can && slider_scale (p, lrg_substance_get (s, self->property), &low, &high, &logs);
	show (self->slider, slides);
	if (on)
	{
		g_autofree gchar *text = value_text (s, self->property);
		g_autofree gchar *words = NULL;
		const gdouble     value = lrg_substance_get (s, self->property);

		if (!lrg_text_input_get_focused (self->value) || self->held_value != NULL)
			set_text (self->value, text);
		if (!lrg_text_input_get_focused (self->source))
			set_text (self->source, lrg_substance_get_origin (s, self->property) == LRG_SUBSTANCE_ORIGIN_GIVEN ? lrg_substance_get_source (s, self->property) : "");
		if (slides && self->held_value == NULL)
			lrg_slider_set_value (self->slider, logs ? log (MAX (value, low) / low) / log (high / low) : (value - low) / (high - low));
		words = g_strdup_printf ("%s: %s%s%s%s", p->name, p->meaning != NULL && *p->meaning != '\0' ? p->meaning : "a property of this game", strcmp (p->unit, "1") != 0 ? ", in " : "",
		                         strcmp (p->unit, "1") != 0 ? p->unit : "",
		                         p->worked_out ? ". It always follows from the others." :
		                         foreign       ? ". This material belongs to the engine and stays as it is: type a name under the list and press Make One Like It." : "");
		{
			const LrgSubstanceDoubt *doubt = doubt_about (self, p->name);
			g_autofree gchar        *from = origin_text (s, self->property);
			g_autofree gchar        *why = doubt != NULL ? g_strdup_printf (" A fifth more or less changes %s of %s by %.0f %%.", doubt->number, doubt->kind, 100.0 * doubt->effect) : g_strdup ("");
			g_autofree gchar        *all = g_strdup_printf ("%s\nNow %s, %s%s.%s", words, text, lrg_substance_is_guess (s, self->property) && strstr (from, "guess") == NULL ? "a guess: " : "", from, why);

			editor_bench_note_set (self->about, all, LRG_THEME_COLOR_TEXT);
			editor_bench_note_set (self->refusal, self->refused != NULL ? self->refused : "", LRG_THEME_COLOR_WARNING);
		}
		show (self->reset_chip, lrg_substance_get_origin (mine, self->property) == LRG_SUBSTANCE_ORIGIN_GIVEN);
		show_curve_of_value (self, s);
		show_axes (self, s);
	}
	else
	{
		editor_bench_note_set (self->about, foreign ? "This material belongs to the engine and stays as it is. To change something, type a name under the list and press Make One Like It; then choose a line here."
		                                            : "Choose a line to change it.", LRG_THEME_COLOR_TEXT_MUTED);
		show (editor_plot_get_widget (self->curve_plot), FALSE);
		show (self->axis_row, FALSE);
	}
	editor_plot_set_drag (self->curve_plot, can ? on_point : NULL, self);
	self->syncing = FALSE;
}

/* the text of its file, for that is all there is to it */
static void
show_file (LrgEditorBenchPanel *self)
{
	LrgSubstance     *mine = current_of_library (self);
	g_autofree gchar *path = mine != NULL ? lrg_substance_get_path (mine) : NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *shown = NULL;
	g_auto(GStrv)     problems = lrg_substance_library_get_problems (self->library);

	if (problems[0] != NULL)
	{
		shown = g_strdup_printf ("Something is wrong in a file: %s", problems[0]);
		editor_bench_note_set (self->file_note, shown, LRG_THEME_COLOR_WARNING);
		return;
	}
	if (path != NULL && !_lrg_substance_library_is_foreign (self->library, path) && g_file_get_contents (path, &text, NULL, NULL) && g_utf8_validate (text, -1, NULL))
	{
		g_autofree gchar *name = g_path_get_basename (path);
		guint             n = 0;
		gchar            *c;

		for (c = text; *c != '\0'; c++)
			if (*c == '\n' && ++n == 14)
			{
				c[1] = '\0';
				break;
			}
		g_strchomp (text);
		shown = g_strdup_printf ("%s, all of it%s:\n%s", name, n >= 14 ? " but for the end" : "", text);
	}
	editor_bench_note_set (self->file_note, shown != NULL ? shown : "", LRG_THEME_COLOR_TEXT_MUTED);
}

static void
on_user (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorBenchPanel *self = user_data;
	const gchar         *guid = g_object_get_data (G_OBJECT (chip), "bench-guid");
	const gchar         *name = g_object_get_data (G_OBJECT (chip), "bench-name");
	LrgNode             *node = guid != NULL && editor_of (self) != NULL ? lrg_editor_find_node (editor_of (self), guid) : NULL;

	if (node != NULL)
		lrg_editor_select (editor_of (self), node, FALSE);
	else if (guid == NULL && name != NULL)
	{
		g_autofree gchar *keep = g_strdup (name);

		put_at (self, self->current, keep);
		self->stale_list = TRUE;
	}
}

static void
show_users (LrgEditorBenchPanel *self)
{
	LrgSubstance         *mine = current_of_library (self);
	g_autoptr(GPtrArray)  users = mine != NULL ? editor_bench_find_users (editor_of (self), lrg_substance_get_name (mine)) : NULL;
	g_autofree gchar     *words = NULL;
	guint                 i;

	lrg_container_remove_all (LRG_CONTAINER (self->users_row));
	if (users == NULL || users->len == 0)
		words = g_strdup ("Nothing in the open level is made of it, and no material is based on it.");
	else if (users->len > MOST_USERS)
		words = g_strdup_printf ("%u things and materials use it; the first of them:", users->len);
	else
		words = g_strdup ("These use it and change with it:");
	editor_bench_note_set (self->users_note, words, LRG_THEME_COLOR_TEXT_MUTED);
	for (i = 0; users != NULL && i < MIN (users->len, MOST_USERS); i++)
	{
		const EditorBenchUser *user = g_ptr_array_index (users, i);
		g_autofree gchar      *name = g_strdup_printf ("bench-user-%u", i);
		LrgWidget             *chip = new_chip (name, user->guid != NULL ? LRG_ICON_EYE : LRG_ICON_FILE, user->name, on_user, self);

		g_object_set_data_full (G_OBJECT (chip), "bench-guid", g_strdup (user->guid), g_free);
		g_object_set_data_full (G_OBJECT (chip), "bench-name", g_strdup (user->name), g_free);
		add_to (self->users_row, chip);
	}
	show (self->users_row, users != NULL && users->len > 0);
}

/* @says: of the test that is chosen; and how far the search is */
static void
say_follows (LrgEditorBenchPanel *self,
             const gchar         *says)
{
	const gchar      *title = lrg_substance_test_describe_kind (self->kind, NULL);
	const gchar      *search = self->show != SHOW_DOUBTS                    ? "" :
	                           self->searching != NULL                      ? " Looking for guesses that matter\342\200\246" :
	                           self->doubts != NULL && self->doubts_cut     ? " The search for guesses that matter was stopped; others may matter too." : "";
	g_autofree gchar *words = g_strdup_printf ("%s: %s%s", title != NULL ? title : "", says, search);

	editor_bench_note_set (self->follows, words, LRG_THEME_COLOR_TEXT);
}

static gboolean
take_follows (LrgEditorBenchPanel *self,
              gdouble              seconds)
{
	const GError     *error = NULL;
	LrgSubstanceTest *test;

	if (self->following == NULL)
		return TRUE;
	if (editor_bench_work_is_outdated (self->following))
		self->stale_values = TRUE;
	else
	{
		if (!editor_bench_work_wait (self->following, seconds))
			return FALSE;
		test = editor_bench_work_get_test (self->following, 0, &error);
		say_follows (self, test != NULL                                                    ? lrg_substance_test_get_sentence (test) :
		                   g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED) ? "the test was stopped." :
		                   error != NULL                                                   ? error->message : "");
		lrg_widget_queue_layout (LRG_WIDGET (self));
	}
	g_clear_pointer (&self->following, editor_bench_work_free);
	return TRUE;
}

/* what the change does, in the words of the test that is chosen */
static void
show_follows (LrgEditorBenchPanel *self)
{
	LrgSubstance     *s = substance_at (self, self->current);
	g_autofree gchar *of = s != NULL ? g_strdup_printf ("%s|%s", self->kind, lrg_substance_get_name (s)) : NULL;
	gboolean          same = self->show != SHOW_DOUBTS && g_strcmp0 (of, self->followed) == 0;

	g_clear_pointer (&self->following, editor_bench_work_free);
	if (s == NULL)
	{
		say_follows (self, "");
		return;
	}
	self->following = editor_bench_work_start (editor_of (self), self->bench, EDITOR_BENCH_TESTS, self->kind, &s, 1, FALSE, NULL);
	if (self->following == NULL)
		self->stale_values = TRUE;
	else if (take_follows (self, IN_FRAME))
		same = TRUE;
	/* of the same thing the last words stay for a moment, while a slider is moved */
	if (!same)
		say_follows (self, being_tested);
	g_free (self->followed);
	self->followed = g_steal_pointer (&of);
}

/* Each frame: shows what has been worked out meanwhile, and says what takes long. */
static void
attend (LrgEditorBenchPanel *self)
{
	if (!take_tests (self, 0.0) && !self->waiting_said && editor_bench_work_get_age (self->testing) >= SAY_FROM)
	{
		show_tests (self, being_tested);
		g_clear_pointer (&self->shown, g_free);
		self->waiting_said = TRUE;
	}
	if (self->searching != NULL && take_doubts (self, 0.0))
		self->stale_values = TRUE;
	if (!take_follows (self, 0.0) && editor_bench_work_get_age (self->following) >= SAY_FROM)
		say_follows (self, being_tested);
	{
		const EditorBenchWork *slow = NULL;
		EditorBenchWork *const all[3] = { self->testing, self->searching, self->following };
		guint                  i;

		for (i = 0; i < G_N_ELEMENTS (all) && slow == NULL; i++)
			if (all[i] != NULL && editor_bench_work_get_age (all[i]) >= SAY_FROM)
				slow = all[i];
		show (self->stop_chip, slow != NULL);
	}
}

static void
show_values (LrgEditorBenchPanel *self)
{
	self->stale_values = FALSE;
	show_lines (self);
	show_editor (self);
	show_file (self);
	if (self->held_value == NULL)
		show_users (self);
	show_follows (self);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

static void
on_show (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorBenchPanel *self = user_data;
	guint                i;

	for (i = 0; i < N_SHOWS; i++)
		if (self->show_chips[i] == chip)
			self->show = (Show) i;
	/* one that was stopped goes on: it is looked for again */
	if (self->doubts_cut)
		g_clear_pointer (&self->doubts, g_ptr_array_unref);
	self->stale_values = TRUE;
}

static void
on_line (LrgWidget *table,
         gpointer   user_data)
{
	LrgEditorBenchPanel  *self = user_data;
	const guint           at = lrg_table_get_selected (self->values);
	g_autoptr(BenchLine)  line = NULL;

	if (self->syncing || at == LRG_TABLE_INVALID_POSITION)
		return;
	line = g_list_model_get_item (G_LIST_MODEL (self->lines), at);
	if (line == NULL || line->property == self->property)
		return;
	leave_value (self);
	g_clear_pointer (&self->refused, g_free);
	self->property = line->property;
	show_editor (self);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

static gchar *
cell_line (LrgTable  *table,
           LrgWidget *cell,
           GObject   *item,
           guint      position,
           gpointer   user_data)
{
	BenchLine *line = EDITOR_BENCH_LINE (item);

	switch (GPOINTER_TO_INT (user_data))
	{
	case 0: return fit_cell (table, 0, lrg_substance_property_get (line->property)->name);
	case 1: return fit_cell (table, 1, line->value);
	case 2: return g_strdup (line->mark);
	default: return fit_cell (table, 3, line->from);
	}
}

/* ---- changing ---- */

/* From now on the material is seen with @value (as a file has it); written later. */
static void
hold (LrgEditorBenchPanel *self,
      const gchar         *value)
{
	LrgSubstance *mine = current_of_library (self);
	LrgSubstance *made;

	if (mine == NULL || self->property == 0)
		return;
	made = _lrg_substance_new_with (mine, lrg_substance_property_get (self->property)->name, value);
	/* beyond what any material can have: the last one that made sense stays */
	if (made == NULL)
		return;
	g_clear_object (&self->slots[self->current].preview);
	self->slots[self->current].preview = made;
	g_set_str (&self->held_value, value);
	self->held_for = 0.0;
	self->stale_tests = self->stale_values = self->stale_chart = TRUE;
}

static void
write_held (LrgEditorBenchPanel *self)
{
	g_autofree gchar  *value = g_steal_pointer (&self->held_value);
	g_autoptr(GError)  error = NULL;

	if (value == NULL)
		return;
	drop_preview (self);
	all_stale (self);
	if (self->property != 0 && !lrg_editor_bench_panel_set_value (self, lrg_substance_property_get (self->property)->name, value, NULL, &error))
		tell_error (self, error);
}

static void
on_slider (LrgSlider *slider,
           gpointer   user_data)
{
	LrgEditorBenchPanel        *self = user_data;
	LrgSubstance               *mine = current_of_library (self);
	const LrgSubstanceProperty *p = self->property != 0 ? lrg_substance_property_get (self->property) : NULL;
	g_autofree gchar           *text = NULL;
	gdouble                     low;
	gdouble                     high;
	gdouble                     fraction;
	gboolean                    logs;
	gdouble                     value;

	if (self->syncing || mine == NULL || p == NULL || !slider_scale (p, lrg_substance_get (mine, self->property), &low, &high, &logs))
		return;
	fraction = lrg_slider_get_value (slider);
	value = logs ? low * pow (high / low, fraction) : low + fraction * (high - low);
	/* three digits: nobody means 2437.18 with a slider */
	if (value != 0.0)
	{
		const gdouble step = pow (10.0, floor (log10 (fabs (value))) - 2.0);

		value = rint (value / step) * step;
	}
	text = lrg_substance_format_number (value, p->unit);
	hold (self, text);
}

static void
take_value (LrgEditorBenchPanel *self)
{
	const gchar       *source = lrg_text_input_get_text (self->source);
	g_autofree gchar  *text = NULL;
	LrgSubstance      *mine = current_of_library (self);
	g_autoptr(GError)  error = NULL;

	if (self->property == 0 || mine == NULL)
		return;
	{
		g_autofree gchar *now = value_text (mine, self->property);
		const gchar      *was;

		text = with_unit (lrg_text_input_get_text (self->value), now);
		was = lrg_substance_get_origin (mine, self->property) == LRG_SUBSTANCE_ORIGIN_GIVEN ? lrg_substance_get_source (mine, self->property) : NULL;

		if (g_strcmp0 (now, text) == 0 && g_strcmp0 (was != NULL ? was : "", source) == 0)
			return;
		/* another number has no longer the old one's source */
		if (g_strcmp0 (now, text) != 0 && was != NULL && g_strcmp0 (was, source) == 0)
			source = NULL;
	}
	drop_preview (self);
	g_clear_pointer (&self->refused, g_free);
	if (!lrg_editor_bench_panel_set_value (self, lrg_substance_property_get (self->property)->name, *text != '\0' ? text : NULL, source, &error))
	{
		/* beside the field it stays, which a note in the corner does not */
		self->refused = g_strdup_printf ("\"%s\" was not taken: %s", text, error->message);
		tell_error (self, error);
	}
	self->stale_values = TRUE;
}

static void
on_value_submitted (LrgTextInput *input,
                    gpointer      user_data)
{
	take_value (LRG_EDITOR_BENCH_PANEL (user_data));
}

static void
on_reset (LrgWidget *chip,
          gpointer   user_data)
{
	LrgEditorBenchPanel *self = user_data;
	g_autoptr(GError)    error = NULL;

	drop_preview (self);
	if (self->property != 0 && !lrg_editor_bench_panel_set_value (self, lrg_substance_property_get (self->property)->name, NULL, NULL, &error))
		tell_error (self, error);
	self->stale_values = TRUE;
}

/* A point of the curve goes: the value as a file has it, with all curves it has. */
static void
on_point (EditorPlot *plot,
          guint       index,
          gdouble     x,
          gdouble     y,
          gboolean    done,
          gpointer    user_data)
{
	static const gchar *const names[SUBSTANCE_AXES] = { "temperature", "wetness", "rate", "frequency" };
	static const gchar *const units[SUBSTANCE_AXES] = { "K", "1", "1/s", "Hz" };
	LrgEditorBenchPanel        *self = user_data;
	LrgSubstance               *s = substance_at (self, self->current);
	const LrgSubstanceProperty *p = self->property != 0 ? lrg_substance_property_get (self->property) : NULL;
	const SubstanceData        *data;
	const SubstanceValue       *v = NULL;
	gpointer                    reader;
	GString                    *text;
	g_autofree gchar           *made = NULL;
	gdouble                     base_now;
	guint                       a;
	guint                       i;

	if (s == NULL || p == NULL)
		return;
	reader = _lrg_substance_enter ();
	data = _lrg_substance_get_data (s);
	if (self->property < data->n_slots && data->slots[self->property] != 0)
		v = &data->values[data->slots[self->property] - 1u];
	if (v == NULL || v->curves[self->axis] == NULL || index >= v->curves[self->axis]->n || v->base == 0.0)
	{
		_lrg_substance_leave (reader);
		return;
	}
	/* the point that is the value itself takes the value along, and the others of the
	 * curve stay where they are */
	base_now = fabs (v->curves[self->axis]->y[index] - 1.0) < 1e-6 && y / v->base > 1e-9 ? y : v->base;
	text = g_string_new ("{ value: ");
	{
		g_autofree gchar *base = lrg_substance_format_number (base_now, p->unit);

		_lrg_substance_append_text (text, base, TRUE);
	}
	for (a = 0; a < SUBSTANCE_AXES; a++)
	{
		const SubstanceCurve *curve = v->curves[a];

		if (curve == NULL)
			continue;
		g_string_append_printf (text, ", %s: { ", names[a]);
		for (i = 0; i < curve->n; i++)
		{
			const gboolean    moved = a == (guint) self->axis && i == index;
			g_autofree gchar *at = lrg_substance_format_number (moved ? x : curve->x[i], units[a]);
			gchar             share[G_ASCII_DTOSTR_BUF_SIZE];

			if (i > 0)
				g_string_append (text, ", ");
			_lrg_substance_append_text (text, at, TRUE);
			g_string_append_printf (text, ": %s", g_ascii_formatd (share, sizeof share, "%.4g", MAX (moved ? y / base_now : a == (guint) self->axis ? curve->y[i] * v->base / base_now : curve->y[i], 0.0)));
		}
		g_string_append (text, " }");
	}
	_lrg_substance_leave (reader);
	g_string_append (text, " }");
	made = g_string_free (text, FALSE);
	self->held_down = !done;
	/* written a moment after the last of it, so that steps by key are one step back */
	hold (self, made);
}

/* ==========================================================================
 * The chart of all
 * ========================================================================== */

static void
on_dot (EditorPlot  *plot,
        const gchar *name,
        gpointer     user_data)
{
	LrgEditorBenchPanel *self = user_data;

	if (lrg_substance_library_get (self->library, name, NULL) == NULL)
		return;
	put_at (self, self->current, name);
	self->stale_list = TRUE;
}

static guint
slot_of (LrgEditorBenchPanel *self,
         const gchar         *name)
{
	guint i;

	for (i = 0; i < self->n_slots; i++)
		if (strcmp (self->slots[i].name, name) == 0)
			return i;
	return G_MAXUINT;
}

static gint
by_value (gconstpointer a,
          gconstpointer b)
{
	const gdouble x = *(const gdouble *) a;
	const gdouble y = *(const gdouble *) b;

	return x < y ? -1 : x > y;
}

static void
show_chart (LrgEditorBenchPanel *self)
{
	const LrgSubstanceProperty *px = lrg_substance_property_get (self->chart_x);
	const LrgSubstanceProperty *py = lrg_substance_property_get (self->chart_y);
	g_auto(GStrv)               names = lrg_substance_library_list (self->library);
	g_auto(GStrv)               classes = lrg_substance_library_list_classes (self->library);
	guint                       others;
	guint                       n = 0;
	guint                       i;
	guint                       k;

	self->stale_chart = FALSE;
	editor_plot_clear (self->chart, "No material has both.");
	if (px == NULL || py == NULL)
		return;
	editor_plot_set_axes (self->chart, px->name, px->unit, TRUE, py->name, py->unit, TRUE);
	others = editor_plot_add_series (self->chart, EDITOR_PLOT_DOTS, NULL, G_MAXUINT);
	for (i = 0; names[i] != NULL; i++)
	{
		LrgSubstance *s = lrg_substance_library_get (self->library, names[i], NULL);

		if (s == NULL || slot_of (self, names[i]) != G_MAXUINT ||
		    (self->chart_class != NULL && strcmp (self->chart_class, lrg_substance_get_class_name (s)) != 0))
			continue;
		editor_plot_add_point (self->chart, others, lrg_substance_get (s, self->chart_x), lrg_substance_get (s, self->chart_y), names[i]);
		n++;
	}
	/* those on the bench, on top and by name */
	for (i = 0; i < self->n_slots; i++)
	{
		LrgSubstance *s = substance_at (self, i);
		guint         series;

		if (s == NULL)
			continue;
		series = editor_plot_add_series (self->chart, EDITOR_PLOT_DOTS, lrg_substance_get_title (s), i);
		editor_plot_add_point (self->chart, series, lrg_substance_get (s, self->chart_x), lrg_substance_get (s, self->chart_y), self->slots[i].name);
	}
	/* where each class lies, at the middle one of it both ways */
	for (k = 0; self->chart_class == NULL && classes[k] != NULL; k++)
	{
		g_autoptr(GArray) x = g_array_new (FALSE, FALSE, sizeof (gdouble));
		g_autoptr(GArray) y = g_array_new (FALSE, FALSE, sizeof (gdouble));

		for (i = 0; names[i] != NULL; i++)
		{
			LrgSubstance *s = lrg_substance_library_get (self->library, names[i], NULL);
			gdouble       u;
			gdouble       v;

			if (s == NULL || strcmp (classes[k], lrg_substance_get_class_name (s)) != 0)
				continue;
			u = lrg_substance_get (s, self->chart_x);
			v = lrg_substance_get (s, self->chart_y);
			if (!(u > 0.0) || !(v > 0.0) || !isfinite (u) || !isfinite (v))
				continue;
			g_array_append_val (x, u);
			g_array_append_val (y, v);
		}
		if (x->len < 3)
			continue;
		g_array_sort (x, by_value);
		g_array_sort (y, by_value);
		editor_plot_add_word (self->chart, g_array_index (x, gdouble, x->len / 2), g_array_index (y, gdouble, y->len / 2), classes[k]);
	}
	{
		g_autofree gchar *words = g_strdup_printf ("%u materials. A dot far from its like is worth a second look: click it, or walk there with the arrow keys and press Enter.",
		                                           n + self->n_slots);

		editor_bench_note_set (self->chart_note, words, LRG_THEME_COLOR_TEXT_MUTED);
	}
}

static void
on_chart_preset (LrgWidget *chip,
                 gpointer   user_data)
{
	LrgEditorBenchPanel *self = user_data;
	const guint          i = GPOINTER_TO_UINT (g_object_get_data (G_OBJECT (chip), "bench-chart"));

	self->chart_x = lrg_substance_property_find (charts[i].x);
	self->chart_y = lrg_substance_property_find (charts[i].y);
	self->stale_chart = TRUE;
}

static void
on_chart_box (LrgComboBox *box,
              gpointer     user_data)
{
	LrgEditorBenchPanel *self = user_data;
	const gchar         *text = lrg_combo_box_get_selected_text (box);

	if (self->syncing || text == NULL)
		return;
	if (box == self->class_box)
		g_set_str (&self->chart_class, lrg_combo_box_get_selected (box) == 0 ? NULL : text);
	else if (box == self->x_box)
		self->chart_x = lrg_substance_property_find (text);
	else
		self->chart_y = lrg_substance_property_find (text);
	self->stale_chart = TRUE;
}

static void
select_text (LrgComboBox *box,
             const gchar *text)
{
	guint i;

	for (i = 0; i < lrg_combo_box_get_n_items (box); i++)
		if (g_strcmp0 (lrg_combo_box_get_item_text (box, i), text) == 0)
		{
			if (lrg_combo_box_get_selected (box) != (gint) i)
				lrg_combo_box_set_selected (box, (gint) i);
			return;
		}
}

static void
sync_chart (LrgEditorBenchPanel *self)
{
	guint i;

	self->syncing = TRUE;
	/* properties come with files: those there are now */
	if (lrg_combo_box_get_n_items (self->x_box) == 0)
	{
		g_auto(GStrv) classes = lrg_substance_library_list_classes (self->library);

		for (i = 1; i <= lrg_substance_property_get_count (); i++)
			if (lrg_substance_property_get (i)->kind == LRG_SUBSTANCE_KIND_NUMBER)
			{
				lrg_combo_box_append (self->x_box, lrg_substance_property_get (i)->name);
				lrg_combo_box_append (self->y_box, lrg_substance_property_get (i)->name);
			}
		lrg_combo_box_append (self->class_box, "all classes");
		for (i = 0; classes[i] != NULL; i++)
			lrg_combo_box_append (self->class_box, classes[i]);
		lrg_combo_box_set_selected (self->class_box, 0);
	}
	select_text (self->x_box, lrg_substance_property_get (self->chart_x)->name);
	select_text (self->y_box, lrg_substance_property_get (self->chart_y)->name);
	for (i = 0; i < G_N_ELEMENTS (charts); i++)
	{
		LrgWidget *chip = lrg_container_get_child (LRG_CONTAINER (self->charts_row), i);

		editor_chip_set_checked (chip, self->chart_x == lrg_substance_property_find (charts[i].x) && self->chart_y == lrg_substance_property_find (charts[i].y));
	}
	self->syncing = FALSE;
}

/* ==========================================================================
 * Switches
 * ========================================================================== */

static const gchar *const whose_labels[3] = { "Project", "Level", "Thing" };

/* A state is a word and a sign, never a colour alone. */
static void
show_state (LrgWidget          *chip,
            LrgSubstanceSwitch  state,
            const gchar        *unsaid)
{
	editor_chip_set_checked (chip, state == LRG_SUBSTANCE_SWITCH_ON);
	editor_chip_set_icon (chip, state == LRG_SUBSTANCE_SWITCH_ON ? LRG_ICON_CHECK : state == LRG_SUBSTANCE_SWITCH_OFF ? LRG_ICON_CLOSE : LRG_ICON_NONE);
	editor_chip_set_label (chip, state == LRG_SUBSTANCE_SWITCH_ON ? "On" : state == LRG_SUBSTANCE_SWITCH_OFF ? "Off" : unsaid);
}

static void
show_switches (LrgEditorBenchPanel *self)
{
	g_auto(GStrv) parts = lrg_substance_part_list ();
	LrgNode      *node = selected_thing (self);
	guint         w;
	guint         i;

	g_set_str (&self->of_node, node != NULL ? lrg_node_get_guid (node) : NULL);
	self->syncing = TRUE;
	for (w = 0; w < 3; w++)
	{
		g_autoptr(GError)            error = NULL;
		g_autoptr(LrgSubstanceParts) said = editor_of (self) != NULL ? editor_bench_get_parts (editor_of (self), self->project, (EditorBenchWhose) w, NULL, &error) : NULL;
		g_autofree gchar            *text = said != NULL ? lrg_substance_parts_get_text (said) : g_strdup ("");
		const LrgSubstanceSwitch     all = said != NULL ? lrg_substance_parts_get (said, LRG_SUBSTANCE_PARTS_ALL) : LRG_SUBSTANCE_SWITCH_UNSAID;

		for (i = 0; parts[i] != NULL && 3 * i + w < self->switch_chips->len; i++)
		{
			LrgWidget               *chip = g_ptr_array_index (self->switch_chips, 3 * i + w);
			const LrgSubstanceSwitch state = said != NULL ? lrg_substance_parts_get (said, parts[i]) : LRG_SUBSTANCE_SWITCH_UNSAID;

			show_state (chip, state != LRG_SUBSTANCE_SWITCH_UNSAID ? state : all, said != NULL ? "Not said" : "-");
			lrg_widget_set_enabled (chip, said != NULL);
		}
		if (!lrg_text_input_get_focused (self->said[w]))
			set_text (self->said[w], text);
		lrg_text_input_set_placeholder (self->said[w], said != NULL ? "says nothing; weight, decay: 10, heat: off" : error != NULL ? error->message : "");
		lrg_widget_set_enabled (LRG_WIDGET (self->said[w]), said != NULL);
	}
	for (i = 0; parts[i] != NULL && i < self->switch_ends->len; i++)
	{
		const gchar             *who = "";
		const LrgSubstanceSwitch state = editor_of (self) != NULL ? editor_bench_decide (editor_of (self), self->project, node, parts[i], &who) : LRG_SUBSTANCE_SWITCH_UNSAID;
		g_autofree gchar        *words = NULL;

		words = *who != '\0' ? g_strdup_printf ("%s, by %s", state == LRG_SUBSTANCE_SWITCH_ON ? "On" : "Off", who) : g_strdup ("Off");
		editor_bench_note_set (g_ptr_array_index (self->switch_ends, i), words, state == LRG_SUBSTANCE_SWITCH_ON ? LRG_THEME_COLOR_SUCCESS : LRG_THEME_COLOR_TEXT_MUTED);
	}
	{
		const gchar      *name = node != NULL ? lrg_node_get_name (node) : NULL;
		g_autofree gchar *counts = node != NULL ? g_strdup ("Counts for it") : g_strdup ("Counts here");
		g_autofree gchar *thing = g_strdup (name != NULL ? name : "Thing");

		editor_bench_note_set (self->switch_heads[2], thing, LRG_THEME_COLOR_TEXT_MUTED);
		editor_bench_note_set (self->switch_heads[3], counts, LRG_THEME_COLOR_TEXT_MUTED);
	}
	self->syncing = FALSE;
	/* reading them is no news */
	self->generation = lrg_substance_parts_get_generation ();
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

static void
on_switch (LrgWidget *chip,
           gpointer   user_data)
{
	LrgEditorBenchPanel          *self = user_data;
	const gchar                  *part = g_object_get_data (G_OBJECT (chip), "bench-part");
	const EditorBenchWhose        whose = (EditorBenchWhose) GPOINTER_TO_INT (g_object_get_data (G_OBJECT (chip), "bench-whose"));
	g_autoptr(LrgSubstanceParts)  said = NULL;
	g_autoptr(GError)             error = NULL;

	if (editor_of (self) == NULL)
		return;
	said = editor_bench_get_parts (editor_of (self), self->project, whose, NULL, &error);
	if (said != NULL)
	{
		/* round: nothing said, on, off */
		const LrgSubstanceSwitch now = lrg_substance_parts_get (said, part);
		const LrgSubstanceSwitch all = lrg_substance_parts_get (said, LRG_SUBSTANCE_PARTS_ALL);

		/* where all are on it is off that somebody wants first */
		if (now == LRG_SUBSTANCE_SWITCH_UNSAID && all == LRG_SUBSTANCE_SWITCH_ON)
			lrg_substance_parts_set (said, part, LRG_SUBSTANCE_SWITCH_OFF);
		else
			lrg_substance_parts_set (said, part, now == LRG_SUBSTANCE_SWITCH_UNSAID ? LRG_SUBSTANCE_SWITCH_ON : now == LRG_SUBSTANCE_SWITCH_ON ? LRG_SUBSTANCE_SWITCH_OFF : LRG_SUBSTANCE_SWITCH_UNSAID);
	}
	if (said == NULL || !editor_bench_set_parts (editor_of (self), self->project, whose, NULL, said, &error))
		tell_error (self, error);
	show_switches (self);
}

static void
on_said (LrgTextInput *input,
         gpointer      user_data)
{
	LrgEditorBenchPanel          *self = user_data;
	g_autoptr(LrgSubstanceParts)  parts = lrg_substance_parts_new ();
	g_autoptr(GError)             error = NULL;
	guint                         w;

	for (w = 0; w < 3 && self->said[w] != input; w++)
		;
	if (w == 3 || editor_of (self) == NULL)
		return;
	if (!lrg_substance_parts_set_text (parts, lrg_text_input_get_text (input), &error) ||
	    !editor_bench_set_parts (editor_of (self), self->project, (EditorBenchWhose) w, NULL, parts, &error))
		tell_error (self, error);
	else
		show_switches (self);
}

/* ==========================================================================
 * Building it
 * ========================================================================== */

/* Two columns of a page: returns the first, the other is in second[@which]. */
static LrgWidget *
new_columns (LrgEditorBenchPanel *self,
             guint                which,
             LrgWidget           *page)
{
	LrgWidget *first;

	self->columns[which] = add_to (page, new_box (LRG_WIDGET (lrg_hbox_new ()), "bench-columns"));
	lrg_container_set_spacing (LRG_CONTAINER (self->columns[which]), 12.0f);
	first = add_to (self->columns[which], new_box (LRG_WIDGET (lrg_vbox_new ()), "bench-first"));
	lrg_container_set_spacing (LRG_CONTAINER (first), 8.0f);
	lrg_widget_set_fill_weight (first, 1.0f);
	self->second[which] = add_to (page, new_box (LRG_WIDGET (lrg_vbox_new ()), "bench-second"));
	lrg_container_set_spacing (LRG_CONTAINER (self->second[which]), 8.0f);
	return first;
}

/* puts the second columns beside the first, or below it */
static void
arrange (LrgEditorBenchPanel *self,
         gboolean             two)
{
	guint i;

	if (self->two == two)
		return;
	self->two = two;
	for (i = 0; i < 2; i++)
	{
		LrgWidget *second = g_object_ref (self->second[i]);
		LrgWidget *page = self->pages[i];

		lrg_container_remove_child (LRG_CONTAINER (two ? page : self->columns[i]), second);
		lrg_widget_set_fill_weight (second, two ? 1.0f : 0.0f);
		lrg_container_add_child (LRG_CONTAINER (two ? self->columns[i] : page), second);
		g_object_unref (second);
	}
}

/* over the whole window, and back */
static void
on_room (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorBenchPanel *self = user_data;
	LrgDockArea         *dock = self->app != NULL ? lrg_editor_app_get_dock (self->app) : NULL;
	LrgDockPanel        *panel = dock != NULL ? lrg_dock_area_get_panel (dock, LRG_EDITOR_BENCH_PANEL_ID) : NULL;
	LrgWidget           *area = LRG_WIDGET (dock);

	if (panel == NULL || lrg_dock_panel_get_child (panel) != LRG_WIDGET (self))
		return;
	if (lrg_dock_area_is_panel_floating (dock, panel))
	{
		LrgDockPanel *view = lrg_dock_area_get_panel (dock, "viewport");

		g_object_ref (panel);
		lrg_dock_area_remove_panel (dock, panel);
		lrg_dock_area_add_panel (dock, panel, view, LRG_DOCK_POSITION_CENTER);
		lrg_dock_area_present_panel (dock, panel);
		g_object_unref (panel);
	}
	else if (!lrg_dock_area_float_panel (dock, panel, lrg_widget_get_world_x (area), lrg_widget_get_world_y (area), lrg_widget_get_width (area), lrg_widget_get_height (area)) &&
	         self->app != NULL)
		editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "There is no window to have more room in");
}

static void
on_page (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorBenchPanel *self = user_data;
	guint                i;

	for (i = 0; i < N_PAGES; i++)
		if (self->page_chips[i] == chip)
			lrg_editor_bench_panel_set_page (self, (LrgEditorBenchPage) i);
}

static void
build_tests (LrgEditorBenchPanel *self,
             LrgWidget           *page)
{
	g_auto(GStrv) kinds = lrg_substance_test_list_group (NULL);
	LrgWidget    *first;
	LrgWidget    *says;
	guint         i;

	self->kinds_row = add_to (page, new_box (LRG_WIDGET (lrg_wrap_box_new ()), "bench-kinds"));
	self->kind_chips = g_ptr_array_new ();
	for (i = 0; kinds[i] != NULL; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("bench-kind-%s", kinds[i]);
		LrgWidget        *chip = new_chip (name, LRG_ICON_NONE, lrg_substance_test_describe_kind (kinds[i], NULL), on_kind, self);

		g_object_set_data_full (G_OBJECT (chip), "bench-kind", g_strdup (kinds[i]), g_free);
		g_ptr_array_add (self->kind_chips, add_to (self->kinds_row, chip));
	}
	self->kind_note = add_to (page, editor_bench_note_new ("bench-kind-note", ""));
	/* what is set stands before what follows from it, where nothing pushes it away */
	self->options = add_to (page, new_box (LRG_WIDGET (lrg_wrap_box_new ()), "bench-options"));
	lrg_container_set_spacing (LRG_CONTAINER (self->options), 12.0f);
	first = new_columns (self, 0, page);
	/* what happened comes first, then how it looked */
	says = add_to (first, new_box (LRG_WIDGET (lrg_vbox_new ()), "bench-says"));
	self->pieces_row = add_to (first, new_box (LRG_WIDGET (lrg_hbox_new ()), "bench-pieces"));
	for (i = 0; i < EDITOR_BENCH_MOST; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("bench-piece-%u", i);
		g_autofree gchar *note = g_strdup_printf ("bench-sentence-%u", i);

		self->slots[i].piece = editor_piece_new (name);
		lrg_widget_set_fill_weight (editor_piece_get_widget (self->slots[i].piece), 1.0f);
		add_to (self->pieces_row, editor_piece_get_widget (self->slots[i].piece));
		self->slots[i].note = add_to (says, editor_bench_note_new (note, ""));
		editor_bench_note_set_large (self->slots[i].note, TRUE);
	}
	self->curves_row = add_to (self->second[0], new_box (LRG_WIDGET (lrg_wrap_box_new ()), "bench-curves"));
	self->plot = editor_plot_new ("bench-plot");
	add_to (self->second[0], editor_plot_get_widget (self->plot));
	self->measured = add_to (self->second[0], editor_bench_note_new ("bench-measured", ""));
	self->numbers = add_to (first, editor_bench_note_new ("bench-numbers", ""));
}

static void
build_values (LrgEditorBenchPanel *self,
              LrgWidget           *page)
{
	static const gchar *const labels[N_SHOWS] = { "All", "Its Own", "Guesses", "Guesses That Matter" };
	static const gchar *const titles[4] = { "Property", "Value", "Guess", "Where from" };
	static const gfloat       widths[4] = { 160.0f, 120.0f, 110.0f, 120.0f };
	LrgWidget                *first = new_columns (self, 1, page);
	LrgWidget                *row = add_to (first, new_box (LRG_WIDGET (lrg_wrap_box_new ()), "bench-shows"));
	guint                     i;

	for (i = 0; i < N_SHOWS; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("bench-show-%u", i);

		self->show_chips[i] = add_to (row, new_chip (name, LRG_ICON_NONE, labels[i], on_show, self));
	}
	self->values = lrg_table_new ();
	lrg_widget_set_name (LRG_WIDGET (self->values), "bench-values");
	lrg_table_set_selection_mode (self->values, LRG_SELECTION_MODE_SINGLE);
	for (i = 0; i < 4; i++)
		lrg_table_add_column (self->values, titles[i], cell_line, GUINT_TO_POINTER (i), NULL, widths[i],
		                      i == 3 ? LRG_TABLE_COLUMN_RESIZABLE | LRG_TABLE_COLUMN_EXPAND : LRG_TABLE_COLUMN_RESIZABLE);
	lrg_table_set_model (self->values, G_LIST_MODEL (self->lines));
	g_signal_connect (self->values, "selection-changed", G_CALLBACK (on_line), self);
	add_to (first, self->values);
	self->about = add_to (self->second[1], editor_bench_note_new ("bench-about", ""));
	self->edit_row = add_to (self->second[1], new_box (LRG_WIDGET (lrg_wrap_box_new ()), "bench-edit"));
	self->slider = lrg_slider_new_with_range (0.0, 1.0, 0.0);
	lrg_widget_set_name (LRG_WIDGET (self->slider), "bench-slider");
	lrg_widget_set_min_size (LRG_WIDGET (self->slider), 170.0f, 0.0f);
	lrg_widget_set_valign (LRG_WIDGET (self->slider), LRG_ALIGN_CENTER);
	g_signal_connect (self->slider, "value-changed", G_CALLBACK (on_slider), self);
	add_to (self->edit_row, self->slider);
	self->value = new_input ("bench-value", "7.85 g/cm3", 130.0f);
	g_signal_connect (self->value, "submitted", G_CALLBACK (on_value_submitted), self);
	add_to (self->edit_row, self->value);
	self->source = new_input ("bench-source", "its source, or: guess", 190.0f);
	g_signal_connect (self->source, "submitted", G_CALLBACK (on_value_submitted), self);
	add_to (self->edit_row, self->source);
	self->reset_chip = add_to (self->edit_row, new_chip ("bench-reset", LRG_ICON_REFRESH, "Take Over Again", on_reset, self));
	self->refusal = add_to (self->second[1], editor_bench_note_new ("bench-refusal", ""));
	self->axis_row = add_to (self->second[1], new_box (LRG_WIDGET (lrg_wrap_box_new ()), "bench-axes"));
	self->curve_plot = editor_plot_new ("bench-value-curve");
	editor_plot_set_drag (self->curve_plot, on_point, self);
	add_to (self->second[1], editor_plot_get_widget (self->curve_plot));
	self->follows = add_to (self->second[1], editor_bench_note_new ("bench-follows", ""));
	editor_bench_note_set_large (self->follows, TRUE);
	self->file_note = add_to (self->second[1], editor_bench_note_new ("bench-file", ""));
	self->users_note = add_to (self->second[1], editor_bench_note_new ("bench-users-note", ""));
	self->users_row = add_to (self->second[1], new_box (LRG_WIDGET (lrg_wrap_box_new ()), "bench-users"));
}

static LrgComboBox *
new_combo (LrgEditorBenchPanel *self,
           LrgWidget           *row,
           const gchar         *label,
           const gchar         *name)
{
	LrgWidget   *pair = add_to (row, new_box (LRG_WIDGET (lrg_hbox_new ()), "bench-pair"));
	LrgComboBox *box = lrg_combo_box_new ();

	add_to (pair, new_label (label));
	lrg_widget_set_name (LRG_WIDGET (box), name);
	lrg_widget_set_min_size (LRG_WIDGET (box), 150.0f, 0.0f);
	g_signal_connect (box, "changed", G_CALLBACK (on_chart_box), self);
	return add_to (pair, box);
}

static void
build_chart (LrgEditorBenchPanel *self,
             LrgWidget           *page)
{
	LrgWidget *row;
	guint      i;

	self->charts_row = add_to (page, new_box (LRG_WIDGET (lrg_wrap_box_new ()), "bench-charts"));
	for (i = 0; i < G_N_ELEMENTS (charts); i++)
	{
		g_autofree gchar *name = g_strdup_printf ("bench-chart-%u", i);
		LrgWidget        *chip = new_chip (name, LRG_ICON_NONE, charts[i].label, on_chart_preset, self);

		g_object_set_data (G_OBJECT (chip), "bench-chart", GUINT_TO_POINTER (i));
		add_to (self->charts_row, chip);
	}
	self->chart = editor_plot_new ("bench-chart");
	editor_plot_set_pick (self->chart, on_dot, self);
	add_to (page, editor_plot_get_widget (self->chart));
	row = add_to (page, new_box (LRG_WIDGET (lrg_wrap_box_new ()), "bench-chart-axes"));
	lrg_container_set_spacing (LRG_CONTAINER (row), 12.0f);
	self->y_box = new_combo (self, row, "Up", "bench-chart-y");
	self->x_box = new_combo (self, row, "Along", "bench-chart-x");
	self->class_box = new_combo (self, row, "Of", "bench-chart-class");
	self->chart_note = add_to (page, editor_bench_note_new ("bench-chart-note", ""));
	self->chart_x = lrg_substance_property_find ("density");
	self->chart_y = lrg_substance_property_find ("stiffness");
}

static void
build_switches (LrgEditorBenchPanel *self,
                LrgWidget           *page)
{
	g_auto(GStrv) parts = lrg_substance_part_list ();
	guint         i;
	guint         w;

	add_to (page, editor_bench_note_new ("bench-switches-note",
	                                     "Every part is off until somebody switches it on. A click goes round: On, Off, Not said. The nearest that says something counts: the selected thing, "
	                                     "what it stands in, the level, the project."));
	self->switch_chips = g_ptr_array_new ();
	self->switch_ends = g_ptr_array_new ();
	{
		LrgWidget *row = add_to (page, new_box (LRG_WIDGET (lrg_hbox_new ()), "bench-part-row"));

		lrg_widget_set_fill_weight (add_to (row, editor_bench_note_new ("bench-switch-head", "Part")), 1.0f);
		for (w = 0; w < 4; w++)
			self->switch_heads[w] = add_to (row, editor_bench_note_new ("bench-switch-head", w < 3 ? whose_labels[w] : ""));
	}
	for (i = 0; parts[i] != NULL; i++)
	{
		g_autofree gchar *does = lrg_substance_part_describe (parts[i], NULL);
		g_autofree gchar *costs = lrg_substance_part_describe_cost (parts[i]);
		g_autofree gchar *name = nice_name (parts[i]);
		g_autofree gchar *words = g_strdup_printf ("%s: %s.", name, does != NULL ? does : "a part of this game");
		g_autofree gchar *costs_words = g_strdup_printf ("Costs %s.", costs != NULL ? costs : "nobody has said what");
		g_autofree gchar *note = g_strdup_printf ("bench-part-%s", parts[i]);
		g_autofree gchar *end = g_strdup_printf ("bench-counts-%s", parts[i]);
		LrgWidget        *row = add_to (page, new_box (LRG_WIDGET (lrg_hbox_new ()), "bench-part-row"));
		LrgWidget        *text = new_box (LRG_WIDGET (lrg_vbox_new ()), "bench-part-text");
		LrgWidget        *what;

		lrg_container_set_spacing (LRG_CONTAINER (text), 1.0f);
		what = add_to (text, editor_bench_note_new (note, ""));
		editor_bench_note_set (what, words, LRG_THEME_COLOR_TEXT);
		add_to (text, editor_bench_note_new ("bench-part-cost", costs_words));
		lrg_widget_set_fill_weight (text, 1.0f);
		lrg_widget_set_valign (text, LRG_ALIGN_CENTER);
		add_to (row, text);
		for (w = 0; w < 3; w++)
		{
			g_autofree gchar *chip_name = g_strdup_printf ("bench-switch-%s-%s", w == 0 ? "project" : w == 1 ? "level" : "thing", parts[i]);
			LrgWidget        *chip = new_chip (chip_name, LRG_ICON_NONE, "Not said", on_switch, self);

			g_object_set_data_full (G_OBJECT (chip), "bench-part", g_strdup (parts[i]), g_free);
			g_object_set_data (G_OBJECT (chip), "bench-whose", GUINT_TO_POINTER (w));
			lrg_widget_set_valign (chip, LRG_ALIGN_CENTER);
			g_ptr_array_add (self->switch_chips, add_to (row, chip));
		}
		g_ptr_array_add (self->switch_ends, add_to (row, editor_bench_note_new (end, "")));
		lrg_widget_set_valign (g_ptr_array_index (self->switch_ends, i), LRG_ALIGN_CENTER);
	}
	add_to (page, editor_bench_note_new ("bench-said-note", "The same as text, with factors and settings: \"decay: 10\" is on and ten times as fast, \"breaking: { dust: 0 }\" is on without dust. Enter takes it."));
	for (w = 0; w < 3; w++)
	{
		g_autofree gchar *name = g_strdup_printf ("bench-said-%s", w == 0 ? "project" : w == 1 ? "level" : "thing");
		LrgWidget        *row = add_to (page, new_box (LRG_WIDGET (lrg_hbox_new ()), "bench-said-row"));
		LrgWidget        *label = new_label (whose_labels[w]);

		self->said_labels[w] = add_to (row, label);
		self->said[w] = new_input (name, "", 0.0f);
		g_signal_connect (self->said[w], "submitted", G_CALLBACK (on_said), self);
		add_to (row, self->said[w]);
	}
}

/* put away with something in the hand: it is written, not lost */
static void
on_tab_seen (GObject    *tab,
             GParamSpec *pspec,
             gpointer    user_data)
{
	LrgEditorBenchPanel *self = user_data;

	if (!lrg_widget_get_visible (LRG_WIDGET (tab)) && self->held_value != NULL)
		write_held (self);
	self->passes = 4;
}

static void
build (LrgEditorBenchPanel *self)
{
	LrgContainer *c = LRG_CONTAINER (self);
	guint         i;

	if (self->built)
		return;
	self->materials = g_list_store_new (LRG_TYPE_SUBSTANCE);
	self->lines = g_list_store_new (TYPE_BENCH_LINE);

	self->top = new_box (LRG_WIDGET (lrg_hbox_new ()), "bench-top");
	for (i = 0; i < N_PAGES; i++)
	{
		const guint       page = page_order[i];
		g_autofree gchar *name = g_strdup_printf ("bench-page-%s", page_names[page]);

		self->page_chips[page] = add_to (self->top, new_chip (name, LRG_ICON_NONE, page_labels[page], on_page, self));
	}
	self->play_chip = add_to (self->top, new_chip ("bench-play", LRG_ICON_PLAY, "Again", on_play, self));
	self->hear_chip = add_to (self->top, new_chip ("bench-hear", LRG_ICON_INFO, "Hear It", on_hear, self));
	self->stop_chip = add_to (self->top, new_chip ("bench-stop", LRG_ICON_STOP, "Stop", on_stop, self));
	self->room_chip = add_to (self->top, new_chip ("bench-room", LRG_ICON_PLUS, "More Room", on_room, self));
	add_to (c, self->top);

	self->side = new_box (LRG_WIDGET (lrg_vbox_new ()), "bench-side");
	self->search = lrg_text_input_new_with_placeholder ("Search materials");
	lrg_widget_set_name (LRG_WIDGET (self->search), "bench-search");
	g_signal_connect (self->search, "text-changed", G_CALLBACK (on_search), self);
	add_to (self->side, self->search);
	self->list = lrg_table_new ();
	lrg_widget_set_name (LRG_WIDGET (self->list), "bench-list");
	lrg_table_set_selection_mode (self->list, LRG_SELECTION_MODE_SINGLE);
	lrg_table_add_column (self->list, "Material", cell_title, NULL, NULL, 130.0f, LRG_TABLE_COLUMN_EXPAND);
	lrg_table_set_model (self->list, G_LIST_MODEL (self->materials));
	g_signal_connect (self->list, "selection-changed", G_CALLBACK (on_chosen), self);
	lrg_widget_set_fill_weight (LRG_WIDGET (self->list), 1.0f);
	add_to (self->side, self->list);
	self->title = lrg_text_input_new_with_placeholder ("New name");
	lrg_widget_set_name (LRG_WIDGET (self->title), "bench-title");
	g_signal_connect (self->title, "submitted", G_CALLBACK (on_title_submitted), self);
	{
		LrgWidget *row = add_to (self->side, new_box (LRG_WIDGET (lrg_wrap_box_new ()), "bench-new"));

		add_to (row, self->title);
		self->make_chip = add_to (row, new_chip ("bench-make", LRG_ICON_PLUS, "Make One Like It", on_make, self));
	}
	add_to (c, self->side);

	self->slots_row = new_box (LRG_WIDGET (lrg_wrap_box_new ()), "bench-slots");
	for (i = 0; i < EDITOR_BENCH_MOST; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("bench-slot-%u", i);

		self->slots[i].chip = add_to (self->slots_row, new_chip (name, LRG_ICON_NONE, "", on_slot, self));
	}
	self->beside_chip = add_to (self->slots_row, new_chip ("bench-beside", LRG_ICON_PLUS, "Another Beside It", on_beside, self));
	self->remove_chip = add_to (self->slots_row, new_chip ("bench-remove", LRG_ICON_MINUS, "Take It Away", on_remove, self));
	self->give_chip = add_to (self->slots_row, new_chip ("bench-give", LRG_ICON_CHECK, "", on_give, self));
	add_to (c, self->slots_row);

	self->scroll = LRG_WIDGET (lrg_scroll_box_new ());
	lrg_widget_set_name (self->scroll, "bench-scroll");
	lrg_scroll_box_set_hscroll (LRG_SCROLL_BOX (self->scroll), FALSE);
	self->content = new_box (LRG_WIDGET (lrg_vbox_new ()), "bench-content");
	for (i = 0; i < LRG_EDITOR_BENCH_PAGE_SOFT; i++)
	{
		self->pages[i] = add_to (self->content, new_box (LRG_WIDGET (lrg_vbox_new ()), page_names[i]));
		lrg_container_set_spacing (LRG_CONTAINER (self->pages[i]), 8.0f);
	}
	self->pages[LRG_EDITOR_BENCH_PAGE_SOFT] = self->pages[LRG_EDITOR_BENCH_PAGE_TESTS];
	build_tests (self, self->pages[0]);
	build_values (self, self->pages[1]);
	build_chart (self, self->pages[2]);
	build_switches (self, self->pages[3]);
	lrg_scroll_box_set_child (LRG_SCROLL_BOX (self->scroll), self->content);
	g_object_unref (self->content);
	/* the tab it is in: nobody steps what is behind another one */
	if (lrg_widget_get_parent (LRG_WIDGET (self)) != NULL)
		g_signal_connect_object (lrg_widget_get_parent (LRG_WIDGET (self)), "notify::visible", G_CALLBACK (on_tab_seen), self, 0);
	/* the last one: from now on there is something to lay out */
	self->built = TRUE;
	add_to (c, self->scroll);
}

/* ==========================================================================
 * LrgWidget / LrgContainer
 * ========================================================================== */

/* widths that are said in numbers go with the scale of the editor */
static void
follow_scale (LrgEditorBenchPanel *self)
{
	const gfloat k = scale_of (self);
	guint        i;

	if (k == self->scale)
		return;
	self->scale = k;
	self->from_width = 0.0f;
	set_width (LRG_WIDGET (self->slider), k * 170.0f);
	set_width (LRG_WIDGET (self->value), k * 130.0f);
	set_width (LRG_WIDGET (self->source), k * 200.0f);
	lrg_widget_set_min_size (LRG_WIDGET (self->x_box), k * 150.0f, 0.0f);
	lrg_widget_set_min_size (LRG_WIDGET (self->y_box), k * 150.0f, 0.0f);
	lrg_widget_set_min_size (LRG_WIDGET (self->class_box), k * 110.0f, 0.0f);
	for (i = 0; i < 3; i++)
		lrg_widget_set_min_size (self->said_labels[i], k * 60.0f, 0.0f);
	/* the options are made anew */
	g_clear_pointer (&self->kind_of_options, g_free);
	all_stale (self);
}

/* brings the page that is seen up to date */
static void
refresh (LrgEditorBenchPanel *self)
{
	guint i;

	follow_project (self);
	build (self);
	follow_scale (self);
	if (self->stale_list)
		drop_gone (self);
	for (i = 0; i < N_PAGES; i++)
	{
		if (i != LRG_EDITOR_BENCH_PAGE_SOFT)
			show (self->pages[i], self->pages[i] == self->pages[self->page]);
		editor_chip_set_checked (self->page_chips[i], i == (guint) self->page);
	}
	show (self->play_chip, shows_tests (self));
	show (self->hear_chip, self->page == LRG_EDITOR_BENCH_PAGE_TESTS);
	show (self->slots_row, self->page != LRG_EDITOR_BENCH_PAGE_SWITCHES);
	{
		LrgDockArea  *dock = self->app != NULL ? lrg_editor_app_get_dock (self->app) : NULL;
		LrgDockPanel *panel = dock != NULL ? lrg_dock_area_get_panel (dock, LRG_EDITOR_BENCH_PANEL_ID) : NULL;
		const gboolean large = panel != NULL && lrg_dock_area_is_panel_floating (dock, panel);

		editor_chip_set_label (self->room_chip, large ? "Back to Its Place" : "More Room");
		editor_chip_set_icon (self->room_chip, large ? LRG_ICON_MINUS : LRG_ICON_PLUS);
	}
	arrange (self, lrg_widget_get_width (self->scroll) >= scale_of (self) * TWO_FROM);
	/* texts are cut to the columns they stand in */
	if (fabsf (self->list_width - column_room (self->list, 0)) > 1.0f)
	{
		self->list_width = column_room (self->list, 0);
		self->stale_list = TRUE;
	}
	if (fabsf (self->from_width - lrg_widget_get_width (LRG_WIDGET (self->values))) > 1.0f)
	{
		static const gfloat shares[4] = { 0.32f, 0.27f, 0.16f, 0.25f };
		static const gfloat most[4] = { 200.0f, 150.0f, 120.0f, 4000.0f };
		guint               k;

		self->from_width = lrg_widget_get_width (LRG_WIDGET (self->values));
		for (k = 0; k < 4; k++)
			lrg_table_set_column_width (self->values, k, MIN (shares[k] * (self->from_width - 4.0f), scale_of (self) * most[k]));
		self->stale_values = TRUE;
	}
	if (self->stale_list)
		show_list (self);
	sync_slots (self);
	attend (self);
	switch (self->page)
	{
	case LRG_EDITOR_BENCH_PAGE_TESTS:
	case LRG_EDITOR_BENCH_PAGE_SOFT:
		if (self->stale_tests)
			run_tests (self);
		break;
	case LRG_EDITOR_BENCH_PAGE_VALUES:
		if (self->stale_values)
			show_values (self);
		break;
	case LRG_EDITOR_BENCH_PAGE_CHART:
		if (self->stale_chart)
		{
			sync_chart (self);
			show_chart (self);
		}
		break;
	case LRG_EDITOR_BENCH_PAGE_SWITCHES:
	default:
	{
		LrgNode *node = selected_thing (self);

		if (self->generation != lrg_substance_parts_get_generation () || self->generation == 0 || g_strcmp0 (self->of_node, node != NULL ? lrg_node_get_guid (node) : NULL) != 0)
			show_switches (self);
		break;
	}
	}
}

static gboolean
lrg_editor_bench_panel_step (LrgWidget *widget,
                             gfloat     delta_time)
{
	LrgEditorBenchPanel *self = LRG_EDITOR_BENCH_PANEL (widget);

	if (!(lrg_widget_get_width (widget) > 0.0f) || !(lrg_widget_get_height (widget) > 0.0f))
		return FALSE;
	if (self->held_value != NULL && !self->held_down)
	{
		/* a slider that is held still is held all the same */
		if (self->app != NULL && self->app->last_input.buttons_down != 0)
			self->held_for = 0.0;
		else if (delta_time > 0.0f)
			self->held_for += delta_time;
		if (self->held_for >= SETTLE)
			write_held (self);
	}
	/* a second editor, or a hand, may switch parts of the project too: a look at the date
	 * of its file once a second, and only on that page */
	if (self->page == LRG_EDITOR_BENCH_PAGE_SWITCHES && self->project != NULL && delta_time > 0.0f && (self->since_look += delta_time) >= 1.0f)
	{
		g_autofree gchar *path = g_build_filename (self->project, "project.ryaml", NULL);
		GStatBuf          info;
		gint64            now = 0;

		self->since_look = 0.0f;
		if (g_stat (path, &info) == 0)
			now = (gint64) info.st_mtime * 31 + (gint64) info.st_size;
		if (now != self->project_seen)
			self->generation = 0;
		self->project_seen = now;
	}
	refresh (self);
	if (shows_tests (self) && self->curve == 0)
		editor_plot_set_playhead (self->plot, editor_piece_get_at (self->slots[self->current].piece));
	else
		editor_plot_set_playhead (self->plot, NAN);
	return FALSE;
}

/* where it is low the name of a new one and its button share a line */
static void
fit_side (LrgEditorBenchPanel *self,
          gfloat               width,
          gfloat               height)
{
	const gfloat   k = scale_of (self);
	const gboolean low = height < k * 260.0f;

	editor_chip_set_compact (self->make_chip, low);
	set_width (LRG_WIDGET (self->title), low ? MAX (width - k * 48.0f, k * 60.0f) : width);
}

static void
lrg_editor_bench_panel_layout_children (LrgContainer *container)
{
	LrgEditorBenchPanel *self = LRG_EDITOR_BENCH_PANEL (container);
	const gfloat         pad = 8.0f;
	const gfloat         gap = 8.0f;
	const gfloat         w = lrg_widget_get_width (LRG_WIDGET (self));
	const gfloat         h = lrg_widget_get_height (LRG_WIDGET (self));
	gfloat               inner = MAX (0.0f, w - 2.0f * pad);
	gfloat               x = pad;
	gfloat               y = pad;
	gfloat               pw;
	gfloat               ph;
	gfloat               room;
	const gfloat         k = scale_of (self);
	const gboolean       beside = w >= k * SIDE_FROM;
	/* Where there is little width the numbers of one's own material get all of it.  One of
	 * the engine keeps the list and the field for a new name, for that is the next step. */
	const gboolean       narrow = self->page == LRG_EDITOR_BENCH_PAGE_VALUES && w < k * 900.0f && w >= k * TWO_FROM && self->own;
	const gboolean       chooses = self->page != LRG_EDITOR_BENCH_PAGE_SWITCHES && !narrow;

	if (!self->built)
		return;
	/* The editor lays out all of its window in most frames, for a clock in the corner.  With
	 * nothing new in here all stands where it stood; widths that are set below ask for a
	 * pass more or two, which are given.  Behind another tab nothing is worked out. */
	{
		LrgContainer *tab = lrg_widget_get_parent (LRG_WIDGET (self));
		const gfloat  text = editor_bench_text_size (lrg_widget_get_theme (LRG_WIDGET (self)), TRUE);

		if (tab != NULL && !lrg_widget_get_visible (LRG_WIDGET (tab)))
			return;
		if (lrg_widget_get_needs_layout (LRG_WIDGET (self)) || w != self->laid[0] || h != self->laid[1] || k != self->laid[2] || text != self->laid[3])
			self->passes = 4;
		if (self->passes == 0)
			return;
		self->passes--;
		self->laid[0] = w;
		self->laid[1] = h;
		self->laid[2] = k;
		self->laid[3] = text;
	}
	editor_panel_fit_toolbar (self->top, inner);
	lrg_widget_get_preferred_size (self->top, &pw, &ph);
	lrg_widget_place_in_slot (self->top, x, y, inner, ph);
	y += ph + gap;
	show (self->side, chooses);
	if (chooses && beside)
	{
		const gfloat side = CLAMP (0.26f * w, k * 180.0f, k * 290.0f);

		fit_side (self, side, h - pad - y);
		lrg_widget_place_in_slot (self->side, x, y, side, MAX (0.0f, h - pad - y));
		x += side + gap + 2.0f;
		inner = MAX (0.0f, w - pad - x);
	}
	else if (chooses)
	{
		/* a narrow panel has it above, as high as it can spare */
		const gfloat upper = CLAMP (0.34f * (h - y), k * 96.0f, k * 190.0f);

		fit_side (self, inner, upper);
		lrg_widget_place_in_slot (self->side, x, y, inner, upper);
		y += upper + gap;
	}
	if (lrg_widget_get_visible (self->slots_row))
	{
		/* its height is that of the width it has, so it gets that first */
		lrg_widget_place_in_slot (self->slots_row, x, y, inner, lrg_widget_get_height (self->slots_row));
		lrg_widget_get_preferred_size (self->slots_row, &pw, &ph);
		lrg_widget_place_in_slot (self->slots_row, x, y, inner, ph);
		y += ph + gap;
	}
	room = MAX (0.0f, h - pad - y);
	if (self->low != (h < k * 460.0f) || self->narrow != (inner < k * 520.0f && h < k * 460.0f))
	{
		self->low = h < k * 460.0f;
		self->narrow = self->low && inner < k * 520.0f;
		show (self->kinds_row, !self->narrow);
		editor_chip_set_compact (self->beside_chip, self->narrow);
		editor_chip_set_compact (self->remove_chip, self->narrow);
		g_clear_pointer (&self->kind_of_options, g_free);
		self->stale_tests = TRUE;
	}
	{
		/* two columns share the width in the same way whatever stands in them */
		const gfloat both = inner - 16.0f;
		guint        i;

		for (i = 0; i < 2; i++)
		{
			const gfloat first = self->two ? floorf ((i == 0 ? 0.5f : 0.58f) * both) : MAX (inner - 2.0f, 0.0f);

			set_width (lrg_container_get_child (LRG_CONTAINER (self->columns[i]), 0), first);
			set_width (self->second[i], self->two ? both - first : 0.0f);
		}
	}
	/* pictures and charts take what the words leave, and the page scrolls below that */
	switch (self->page)
	{
	case LRG_EDITOR_BENCH_PAGE_TESTS:
	case LRG_EDITOR_BENCH_PAGE_SOFT:
	{
		/* above both are the tests and their options, some 120 high.  A picture is as high
		 * as it is when it fills its width: a bar is long and low, and what is empty above
		 * and below it is worth more to the words. */
		/* what the settings and sentences above it leave of the page, as they stood last */
		const gfloat above = lrg_widget_get_world_y (self->pieces_row) - lrg_widget_get_world_y (self->pages[0]);
		const gfloat most = self->two ? CLAMP (room - above - 6.0f, k * 130.0f, k * 420.0f) : CLAMP (MAX (0.32f * room, room - above - 6.0f), k * 96.0f, k * 300.0f);
		const gfloat each = (lrg_widget_get_width (self->pieces_row) - 6.0f * (gfloat) (self->n_slots - 1u)) / (gfloat) MAX (self->n_slots, 1u);
		gfloat       wanted = 0.0f;
		guint        i;

		for (i = 0; i < self->n_slots; i++)
			wanted = MAX (wanted, editor_piece_get_height (self->slots[i].piece, each));
		/* where it is low the line that says what the test is gives its place away */
		show (self->kind_note, !self->low);
		set_height (self->pieces_row, wanted > 0.0f && each > 40.0f ? CLAMP (wanted, MIN (k * 96.0f, most), most) : most);
		set_height (editor_plot_get_widget (self->plot), self->two ? CLAMP (room - k * 190.0f, k * 190.0f, k * 560.0f) : CLAMP (0.40f * room, k * 170.0f, k * 420.0f));
		break;
	}
	case LRG_EDITOR_BENCH_PAGE_VALUES:
		set_height (LRG_WIDGET (self->values), self->two ? MAX (room - k * 46.0f, k * 130.0f) : CLAMP (0.42f * room, k * 130.0f, k * 460.0f));
		set_height (editor_plot_get_widget (self->curve_plot), CLAMP (0.30f * room, k * 150.0f, k * 260.0f));
		break;
	case LRG_EDITOR_BENCH_PAGE_CHART:
		set_height (editor_plot_get_widget (self->chart), CLAMP (room - k * 120.0f, k * 200.0f, k * 900.0f));
		break;
	case LRG_EDITOR_BENCH_PAGE_SWITCHES:
	default:
	{
		/* what a part does needs the width more than its switches do */
		const gboolean tight = inner < k * 640.0f;
		const gfloat   one = k * (tight ? 80.0f : 88.0f);
		const gfloat   end = k * (tight ? 78.0f : 124.0f);
		guint          i;

		for (i = 0; i < self->switch_chips->len; i++)
			set_width (g_ptr_array_index (self->switch_chips, i), one);
		for (i = 0; i < self->switch_ends->len; i++)
			set_width (g_ptr_array_index (self->switch_ends, i), end);
		for (i = 0; i < 4; i++)
			set_width (self->switch_heads[i], i < 3 ? one : end);
		break;
	}
	}
	lrg_widget_place_in_slot (self->scroll, x, y, inner, room);
}

static void
lrg_editor_bench_panel_dispose (GObject *object)
{
	LrgEditorBenchPanel *self = LRG_EDITOR_BENCH_PANEL (object);
	guint                i;

	/* what widgets call us with is not to come any more */
	self->syncing = TRUE;
	drop_work (self);
	if (self->app != NULL && g_object_get_data (G_OBJECT (self->app), PANEL_KEY) == (gpointer) self)
		g_object_set_data (G_OBJECT (self->app), PANEL_KEY, NULL);
	g_clear_weak_pointer (&self->app);
	g_clear_object (&self->sound);
	for (i = 0; i < EDITOR_BENCH_MOST; i++)
	{
		g_clear_object (&self->slots[i].preview);
		g_clear_object (&self->slots[i].test);
	}
	g_clear_object (&self->library);
	g_clear_object (&self->bench);
	g_clear_object (&self->materials);
	g_clear_object (&self->lines);
	g_clear_pointer (&self->doubts, g_ptr_array_unref);
	g_clear_pointer (&self->kind_chips, g_ptr_array_unref);
	g_clear_pointer (&self->switch_chips, g_ptr_array_unref);
	g_clear_pointer (&self->switch_ends, g_ptr_array_unref);
	G_OBJECT_CLASS (lrg_editor_bench_panel_parent_class)->dispose (object);
}

static void
lrg_editor_bench_panel_finalize (GObject *object)
{
	LrgEditorBenchPanel *self = LRG_EDITOR_BENCH_PANEL (object);
	guint                i;

	for (i = 0; i < EDITOR_BENCH_MOST; i++)
	{
		g_free (self->slots[i].name);
		g_free (self->slots[i].path);
		g_free (self->slots[i].problem);
	}
	g_free (self->project);
	g_free (self->kind);
	for (i = 0; i < 2; i++)
	{
		g_free (self->kept_kind[i]);
		g_strfreev (self->kept[i]);
	}
	g_free (self->preset);
	g_free (self->kind_of_options);
	g_free (self->of_node);
	g_free (self->refused);
	g_free (self->give_label);
	g_free (self->doubts_of);
	g_free (self->searching_of);
	g_free (self->followed);
	g_free (self->shown);
	g_free (self->held_value);
	g_free (self->chart_class);
	G_OBJECT_CLASS (lrg_editor_bench_panel_parent_class)->finalize (object);
}

static void
lrg_editor_bench_panel_class_init (LrgEditorBenchPanelClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_editor_bench_panel_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_editor_bench_panel_finalize;
	LRG_WIDGET_CLASS (klass)->step = lrg_editor_bench_panel_step;
	LRG_CONTAINER_CLASS (klass)->layout_children = lrg_editor_bench_panel_layout_children;
}

static void
lrg_editor_bench_panel_init (LrgEditorBenchPanel *self)
{
	lrg_widget_set_name (LRG_WIDGET (self), "bench-panel");
}

/* ==========================================================================
 * Actions and IPC
 * ========================================================================== */

static LrgEditorBenchPanel *
panel_of (LrgEditorApp *app)
{
	return app != NULL ? g_object_get_data (G_OBJECT (app), PANEL_KEY) : NULL;
}

static void
a_show (gpointer data)
{
	editor_app_show_panel (LRG_EDITOR_APP (data), LRG_EDITOR_BENCH_PANEL_ID);
}

static void
a_switches (gpointer data)
{
	editor_bench_panel_open (LRG_EDITOR_APP (data), LRG_EDITOR_BENCH_PAGE_SWITCHES, NULL);
}

static void
a_room (gpointer data)
{
	LrgEditorBenchPanel *self = panel_of (LRG_EDITOR_APP (data));

	editor_app_show_panel (LRG_EDITOR_APP (data), LRG_EDITOR_BENCH_PANEL_ID);
	if (self != NULL)
		on_room (NULL, self);
}

static void
a_play (gpointer data)
{
	LrgEditorBenchPanel *self = panel_of (LRG_EDITOR_APP (data));

	if (self != NULL && self->built)
		on_play (NULL, self);
}

static void
a_hear (gpointer data)
{
	LrgEditorBenchPanel *self = panel_of (LRG_EDITOR_APP (data));

	if (self != NULL && self->built)
		on_hear (NULL, self);
}

/* An answer to substance.show that waits for what is shown. */
typedef struct
{
	LrgEditorBenchPanel *panel;           /* weak */
	gint64               begun;
} Showing;

static void
showing_free (gpointer data)
{
	Showing *self = data;

	g_clear_weak_pointer (&self->panel);
	g_free (self);
}

/* EditorServerTurn: what the bench says once the tests are done.  Guesses that matter are
 * waited for as well, but not for long: the search goes on without the answer. */
static gboolean
show_turn (LrgEditorServer  *server,
           gpointer          data,
           gboolean          wait,
           JsonNode        **result,
           GError          **error)
{
	Showing             *showing = data;
	LrgEditorBenchPanel *self = showing->panel;
	JsonObject          *o;
	JsonArray           *a;
	guint                i;

	if (self == NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "The bench was closed");
		return TRUE;
	}
	if (wait)
	{
		finish_tests (self);
		(void) take_follows (self, INFINITY);
		(void) take_doubts (self, EDITOR_BENCH_PATIENCE);
	}
	/* behind another tab no frame looks after it */
	attend (self);
	if (self->stale_tests)
		run_tests (self);
	if (self->stale_values && self->page == LRG_EDITOR_BENCH_PAGE_VALUES)
		show_values (self);
	if (!wait && (self->stale_tests || self->testing != NULL || self->following != NULL ||
	              (self->searching != NULL && g_get_monotonic_time () - showing->begun < (gint64) (EDITOR_BENCH_PATIENCE * G_USEC_PER_SEC))))
		return FALSE;
	o = json_object_new ();
	json_object_set_string_member (o, "page", page_names[self->page]);
	json_object_set_string_member (o, "test", self->kind);
	a = json_array_new ();
	for (i = 0; i < self->n_slots; i++)
	{
		JsonObject *r = json_object_new ();

		json_object_set_string_member (r, "material", self->slots[i].name);
		json_object_set_string_member (r, "says", editor_bench_note_get (self->slots[i].note));
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "materials", a);
	if (self->searching != NULL)
		json_object_set_boolean_member (o, "searching", TRUE);
	*result = sp_node (o);
	return TRUE;
}

/* substance.show {page?, material? (up to four, with commas), test?, curve?, property?, shows?, chart?, OPTION: ...} */
static JsonNode *
m_show (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	static const gchar *const  known[] = { "page", "material", "test", "preset", "curve", "property", "shows", "x", "y", "scroll", NULL };
	LrgEditorApp              *app = LRG_EDITOR_APP (user_data);
	LrgEditorBenchPanel       *self = panel_of (app);
	const gchar               *materials = NULL;
	const gchar               *test = NULL;
	const gchar               *preset = NULL;
	const gchar               *property = NULL;
	const gchar               *shows = NULL;
	const gchar               *axes[2] = { NULL, NULL };
	gint                       page = -1;
	gint                       curve = -1;
	gdouble                    scroll = NAN;
	g_autoptr(GError)          local = NULL;
	g_autoptr(GList)           members = NULL;
	GList                     *m;
	Showing                   *showing;
	guint                      i;

	if (self == NULL)
	{
		sp_bad (error, "page", "of a bench, which is not there");
		return NULL;
	}
	if (!sp_enum (params, "page", LRG_TYPE_EDITOR_BENCH_PAGE, &page, error) || !sp_str (params, "material", FALSE, &materials, error) || !sp_str (params, "test", FALSE, &test, error) || !sp_str (params, "preset", FALSE, &preset, error)
	    || !sp_int (params, "curve", 0, 64, &curve, error) || !sp_str (params, "property", FALSE, &property, error) || !sp_str (params, "shows", FALSE, &shows, error)
	    || !sp_str (params, "x", FALSE, &axes[0], error) || !sp_str (params, "y", FALSE, &axes[1], error) || !sp_num (params, "scroll", 0.0, 1e6, &scroll, error))
		return NULL;
	follow_project (self);
	/* the page and the test first: they bring materials of their own */
	if (page >= 0)
		lrg_editor_bench_panel_set_page (self, (LrgEditorBenchPage) page);
	if (test != NULL && !lrg_editor_bench_panel_set_test (self, test, &local))
		return sp_fail (error, local) ? NULL : NULL;
	if (preset != NULL && !lrg_editor_bench_panel_use_preset (self, preset, &local))
		return sp_fail (error, local) ? NULL : NULL;
	if (materials != NULL)
	{
		g_auto(GStrv) names = g_strsplit (materials, ",", -1);

		for (i = 0; names[i] != NULL; i++)
			g_strstrip (names[i]);
		if (!lrg_editor_bench_panel_set_materials (self, (const gchar *const *) names, &local))
			return sp_fail (error, local) ? NULL : NULL;
	}
	members = params != NULL ? json_object_get_members (params) : NULL;
	for (m = members; m != NULL; m = m->next)
	{
		JsonNode         *node = json_object_get_member (params, m->data);
		g_autofree gchar *text = NULL;

		if (g_strv_contains (known, m->data))
			continue;
		if (JSON_NODE_HOLDS_VALUE (node) && json_node_get_value_type (node) == G_TYPE_STRING)
			text = json_node_dup_string (node);
		else if (JSON_NODE_HOLDS_VALUE (node))
			text = g_strdup_printf ("%g", json_node_get_double (node));
		if (text == NULL || !lrg_editor_bench_panel_set_option (self, m->data, text, &local))
		{
			if (local != NULL)
				sp_fail (error, local);
			else
				sp_bad (error, m->data, "a number or a text with a unit");
			return NULL;
		}
	}
	if (property != NULL)
	{
		if (lrg_substance_property_find (property) == 0)
		{
			sp_bad (error, "property", "one there is, like density");
			return NULL;
		}
		leave_value (self);
		self->property = lrg_substance_property_find (property);
		self->stale_values = TRUE;
	}
	for (i = 0; shows != NULL && i < N_SHOWS; i++)
		if (g_strcmp0 (shows, ((const gchar *const[]) { "all", "own", "guesses", "doubts" })[i]) == 0)
		{
			self->show = (Show) i;
			if (self->doubts_cut)
				g_clear_pointer (&self->doubts, g_ptr_array_unref);
			self->stale_values = TRUE;
		}
	if (curve >= 0)
	{
		self->curve = (guint) curve;
		self->stale_tests = TRUE;
	}
	build (self);
	for (i = 0; i < 2; i++)
		if (axes[i] != NULL && lrg_substance_property_find (axes[i]) != 0)
		{
			*(i == 0 ? &self->chart_x : &self->chart_y) = lrg_substance_property_find (axes[i]);
			self->stale_chart = TRUE;
		}
	editor_app_show_panel (app, LRG_EDITOR_BENCH_PANEL_ID);
	refresh (self);
	if (!isnan (scroll))
		lrg_scroll_box_scroll_to (LRG_SCROLL_BOX (self->scroll), 0.0f, (gfloat) scroll, FALSE);
	showing = g_new0 (Showing, 1);
	g_set_weak_pointer (&showing->panel, self);
	showing->begun = g_get_monotonic_time ();
	return editor_server_later (server, show_turn, showing, showing_free, error);
}

gboolean
editor_bench_panel_wants_frame (LrgEditorApp *app)
{
	LrgEditorBenchPanel *self = panel_of (app);
	LrgContainer        *tab = self != NULL ? lrg_widget_get_parent (LRG_WIDGET (self)) : NULL;

	/* what is done is shown by the next frame; behind another tab there is none */
	return self != NULL && (tab == NULL || lrg_widget_get_visible (LRG_WIDGET (tab))) &&
	       (self->testing != NULL || self->searching != NULL || self->following != NULL);
}

void
editor_bench_panel_open (LrgEditorApp       *app,
                         LrgEditorBenchPage  page,
                         const gchar        *material)
{
	LrgEditorBenchPanel *self = panel_of (app);

	if (self == NULL)
		return;
	if (material != NULL)
	{
		const gchar *const names[2] = { material, NULL };

		(void) lrg_editor_bench_panel_set_materials (self, names, NULL);
	}
	lrg_editor_bench_panel_set_page (self, page);
	editor_app_show_panel (app, LRG_EDITOR_BENCH_PANEL_ID);
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgEditorBenchPanel *
lrg_editor_bench_panel_new (LrgEditorApp *app)
{
	LrgEditorBenchPanel *self;
	LrgEditorActions    *actions;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);
	self = g_object_new (LRG_TYPE_EDITOR_BENCH_PANEL, NULL);
	g_set_weak_pointer (&self->app, app);
	if (panel_of (app) != NULL)
		return self;
	editor_bench_set_teller (lrg_editor_app_get_editor (app), on_told, app);
	/* the one actions and scripts mean is the first */
	g_object_set_data (G_OBJECT (app), PANEL_KEY, self);
	actions = lrg_editor_app_get_actions (app);
	lrg_editor_actions_add (actions, "bench.show-panel", "Test Bench for Materials", "Materials", NULL, a_show, NULL, NULL, app);
	lrg_editor_actions_add (actions, "bench.show-switches", "Switches of the Material System", "Materials", NULL, a_switches, NULL, NULL, app);
	lrg_editor_actions_add (actions, "bench.room", "Test Bench: More Room", "Materials", NULL, a_room, NULL, NULL, app);
	lrg_editor_actions_add (actions, "bench.play", "Play the Test Again", "Materials", NULL, a_play, NULL, NULL, app);
	lrg_editor_actions_add (actions, "bench.hear", "Hear the Test", "Materials", NULL, a_hear, NULL, NULL, app);
	lrg_editor_server_register_method (lrg_editor_app_get_server (app), "substance.show", m_show, app, NULL);
	return self;
}

LrgEditorBenchPage
lrg_editor_bench_panel_get_page (LrgEditorBenchPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_BENCH_PANEL (self), LRG_EDITOR_BENCH_PAGE_TESTS);
	return self->page;
}

/* What is made of soft materials is tested with other materials than what is not: each of the
 * two pages keeps its own, and its test.  Values, chart and switches go on with what lies
 * there. */
static void
change_page (LrgEditorBenchPanel *self,
             LrgEditorBenchPage   page)
{
	const guint   from = is_soft (self) ? 1u : 0u, to = page == LRG_EDITOR_BENCH_PAGE_SOFT ? 1u : 0u;
	g_auto(GStrv) names = NULL;

	self->page = page;
	if (from == to)
		return;
	g_set_str (&self->kept_kind[from], self->kind);
	g_strfreev (self->kept[from]);
	self->kept[from] = lrg_editor_bench_panel_list_materials (self);
	g_set_str (&self->kind, self->kept_kind[to] != NULL ? self->kept_kind[to] : to == 1u ? "cushion" : "bend");
	self->curve = 0;
	self->serial++;
	g_clear_pointer (&self->kind_of_options, g_free);
	self->stale_tests = self->stale_values = TRUE;
	self->play = TRUE;
	if (page != LRG_EDITOR_BENCH_PAGE_SOFT && page != LRG_EDITOR_BENCH_PAGE_TESTS)
		return;
	names = g_steal_pointer (&self->kept[to]);
	if (names != NULL && names[0] != NULL && lrg_editor_bench_panel_set_materials (self, (const gchar *const *) names, NULL))
		return;
	if (to == 1u)
	{
		g_auto(GStrv) presets = lrg_substance_test_list_presets (self->kind);

		if (presets[0] != NULL)
			(void) lrg_editor_bench_panel_use_preset (self, presets[0], NULL);
	}
}

void
lrg_editor_bench_panel_set_page (LrgEditorBenchPanel *self,
                                 LrgEditorBenchPage   page)
{
	g_return_if_fail (LRG_IS_EDITOR_BENCH_PANEL (self));
	g_return_if_fail ((guint) page < N_PAGES);
	if (self->page == page)
		return;
	if (self->held_value != NULL)
		write_held (self);
	if (page == LRG_EDITOR_BENCH_PAGE_SOFT)
		follow_project (self);
	change_page (self, page);
	self->generation = 0;
	if (self->built)
		lrg_scroll_box_scroll_to (LRG_SCROLL_BOX (self->scroll), 0.0f, 0.0f, FALSE);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

gboolean
lrg_editor_bench_panel_set_materials (LrgEditorBenchPanel  *self,
                                      const gchar *const   *names,
                                      GError              **error)
{
	const guint n = names != NULL ? g_strv_length ((gchar **) names) : 0;
	guint       i;

	g_return_val_if_fail (LRG_IS_EDITOR_BENCH_PANEL (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	follow_project (self);
	if (n == 0 || n > EDITOR_BENCH_MOST)
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE, "one to %u materials can lie side by side", EDITOR_BENCH_MOST);
		return FALSE;
	}
	for (i = 0; i < n; i++)
		if (lrg_substance_library_get (self->library, names[i], error) == NULL)
			return FALSE;
	leave_value (self);
	for (i = 0; i < EDITOR_BENCH_MOST; i++)
	{
		g_set_str (&self->slots[i].name, i < n ? names[i] : NULL);
		g_clear_pointer (&self->slots[i].path, g_free);
		if (i < n)
			self->slots[i].path = lrg_substance_get_path (lrg_substance_library_get (self->library, names[i], NULL));
	}
	self->n_slots = n;
	self->current = 0;
	all_stale (self);
	self->play = TRUE;
	return TRUE;
}

gchar **
lrg_editor_bench_panel_list_materials (LrgEditorBenchPanel *self)
{
	gchar **names;
	guint   i;

	g_return_val_if_fail (LRG_IS_EDITOR_BENCH_PANEL (self), NULL);
	names = g_new0 (gchar *, self->n_slots + 1u);
	for (i = 0; i < self->n_slots; i++)
		names[i] = g_strdup (self->slots[i].name);
	return names;
}

gboolean
lrg_editor_bench_panel_set_test (LrgEditorBenchPanel  *self,
                                 const gchar          *kind,
                                 GError              **error)
{
	g_return_val_if_fail (LRG_IS_EDITOR_BENCH_PANEL (self) && kind != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	follow_project (self);
	if (lrg_substance_test_describe_kind (kind, NULL) == NULL)
	{
		g_auto(GStrv)     kinds = lrg_substance_test_list_group (NULL);
		g_autofree gchar *all = g_strjoinv (", ", kinds);

		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "there is no test \"%s\"; there are %s", kind, all);
		return FALSE;
	}
	/* it is on the other page */
	if ((g_strcmp0 (lrg_substance_test_get_group (kind), SOFT) == 0) != is_soft (self))
		lrg_editor_bench_panel_set_page (self, is_soft (self) ? LRG_EDITOR_BENCH_PAGE_TESTS : LRG_EDITOR_BENCH_PAGE_SOFT);
	if (g_strcmp0 (kind, self->kind) != 0)
		choose_kind (self, kind);
	self->curve = 0;
	self->stale_tests = self->stale_values = TRUE;
	self->play = TRUE;
	return TRUE;
}

gboolean
lrg_editor_bench_panel_use_preset (LrgEditorBenchPanel  *self,
                                   const gchar          *preset,
                                   GError              **error)
{
	LrgSubstance *substance;

	g_return_val_if_fail (LRG_IS_EDITOR_BENCH_PANEL (self) && preset != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	follow_project (self);
	substance = lrg_substance_bench_use_preset (self->bench, self->kind, preset, error);
	if (substance == NULL)
		return FALSE;
	{
		const gchar *const names[2] = { lrg_substance_get_name (substance), NULL };

		if (!lrg_editor_bench_panel_set_materials (self, names, error))
			return FALSE;
	}
	self->serial++;
	g_set_str (&self->preset, preset);
	g_clear_pointer (&self->kind_of_options, g_free);
	self->stale_tests = TRUE;
	return TRUE;
}

gboolean
lrg_editor_bench_panel_set_option (LrgEditorBenchPanel  *self,
                                   const gchar          *option,
                                   const gchar          *value,
                                   GError              **error)
{
	g_return_val_if_fail (LRG_IS_EDITOR_BENCH_PANEL (self) && option != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	follow_project (self);
	{
		/* a preset speaks for one test alone, and what is typed counts more */
		const gboolean    own = strchr (option, '.') == NULL && is_soft (self) && lrg_substance_test_describe_option (self->kind, option, NULL, NULL, NULL, NULL) != NULL;
		g_autofree gchar *name = own ? g_strdup_printf ("%s.%s", self->kind, option) : g_strdup (option);

		if (!lrg_substance_bench_set (self->bench, name, value, error))
			return FALSE;
	}
	g_clear_pointer (&self->preset, g_free);
	g_clear_pointer (&self->kind_of_options, g_free);
	self->serial++;
	self->stale_tests = self->stale_values = TRUE;
	self->play = TRUE;
	return TRUE;
}

LrgSubstanceTest *
lrg_editor_bench_panel_get_result (LrgEditorBenchPanel *self,
                                   guint                place)
{
	g_return_val_if_fail (LRG_IS_EDITOR_BENCH_PANEL (self), NULL);
	follow_project (self);
	build (self);
	finish_tests (self);
	return place < self->n_slots ? self->slots[place].test : NULL;
}

gchar *
lrg_editor_bench_panel_make_like (LrgEditorBenchPanel  *self,
                                  const gchar          *title,
                                  GError              **error)
{
	g_autofree gchar *name = NULL;
	g_autofree gchar *like = NULL;
	gchar            *path;

	g_return_val_if_fail (LRG_IS_EDITOR_BENCH_PANEL (self), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);
	follow_project (self);
	if (editor_of (self) == NULL)
		return NULL;
	like = g_strdup (self->slots[self->current].name);
	path = editor_bench_make (editor_of (self), self->project, title != NULL ? title : "", like, &name, error);
	if (path == NULL)
		return NULL;
	/* a search for the old one would hide the new one */
	set_text (self->search, "");
	/* it goes first, what it is like beside it: that is what one wants to see */
	{
		const gchar *const both[3] = { name, like, NULL };

		(void) lrg_editor_bench_panel_set_materials (self, both, NULL);
	}
	return path;
}

gboolean
lrg_editor_bench_panel_set_value (LrgEditorBenchPanel  *self,
                                  const gchar          *property,
                                  const gchar          *value,
                                  const gchar          *source,
                                  GError              **error)
{
	LrgSubstance *mine;

	g_return_val_if_fail (LRG_IS_EDITOR_BENCH_PANEL (self) && property != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	follow_project (self);
	mine = current_of_library (self);
	if (mine == NULL || editor_of (self) == NULL)
	{
		g_set_error_literal (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "this material is not there any more");
		return FALSE;
	}
	return editor_bench_change (editor_of (self), mine, property, value, source != NULL && *source != '\0' ? source : NULL, error);
}
