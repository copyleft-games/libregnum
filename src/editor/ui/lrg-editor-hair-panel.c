/* lrg-editor-hair-panel.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 *   +------------------------------------------------------------------+
 *   | [Bob ......v]  [name of a new one..] [Make My Own] [Give to ...]  |
 *   +-----------------------------+------------------------------------+
 *   | Cut                         |                                    |
 *   |  Cut at     ---o---- 36 cm  |            (the head)              |
 *   | Places  [Sides v] Take Away |                                    |
 *   |  Length     o------- 4 mm   |                                    |
 *   | Ties    [1 v]  Add          | [Turn] [Wind] [Wet] [Their Head]   |
 *   +-----------------------------+------------------------------------+
 *   | Written into hair/styles.hair.yaml                               |
 *   +------------------------------------------------------------------+
 *
 * A slider shows its value on the head at once; the file is written when nothing has moved
 * for a moment, so a drag is one step to undo.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#define LRG_EDITOR_PANEL_INTERNAL
#include "lrg-editor-hair-panel.h"
#include "lrg-editor-hair-panel-private.h"
#include "lrg-editor-app-private.h"
#include "lrg-editor-bench-plot-private.h"
#include "lrg-editor-console-panel.h"
#include "../lrg-editor-hair-head-private.h"
#include "../lrg-editor-hair-private.h"
#include "../lrg-editor-server.h"
#include "../lrg-editor-server-params-private.h"
#include "../lrg-editor-server-private.h"
#include "../../ui/lrg-color-picker.h"
#include "../../ui/lrg-combo-box.h"
#include "../../ui/lrg-hbox.h"
#include "../../ui/lrg-label.h"
#include "../../ui/lrg-scroll-box.h"
#include "../../ui/lrg-slider.h"
#include "../../ui/lrg-text-input.h"
#include "../../ui/lrg-vbox.h"
#include "../../ui/lrg-viewport.h"

#define PANEL_KEY    "lrg-editor-hair-panel"
#define SETTLE       (0.35)      /* s without a change until it is written */
#define LOOK_EVERY   (0.5)       /* s until it is seen that somebody else wrote the file */
#define SIDE_BY_SIDE (520.0f)
#define LABEL_W      (116.0f)
#define NUMBER_W     (76.0f)
#define WIND         (4.0f)      /* m/s: a gentle breeze, leaves and twigs move */

/* ---- what can be changed ---- */

typedef enum { OF_STYLE, OF_PLACE, OF_TIE } Whose;
typedef enum { HEADING, NUMBER, COLOR, CHOICE } Kind;

/* for which way of wearing it the line makes sense */
#define DOWN   (1u << LRG_HAIR_FALL_DOWN)
#define BACK   (1u << LRG_HAIR_FALL_BACK)
#define TAIL   (1u << LRG_HAIR_FALL_TAIL)
#define BRAID  (1u << LRG_HAIR_FALL_BRAID)
#define BUN    (1u << LRG_HAIR_FALL_BUN)
#define BEARD  (1u << LRG_HAIR_FALL_BEARD)
#define BROWS  (1u << LRG_HAIR_FALL_BROWS)
#define TIED   (TAIL | BRAID | BUN)
#define HEAD   (DOWN | BACK | TIED)
#define ALWAYS (0xffffu)

typedef struct
{
	Whose        whose;
	Kind         kind;
	const gchar *key;
	const gchar *label;
	guint        when;
	gdouble      low, high;     /* of the slider, as shown */
	gdouble      times;         /* shown = value * times */
	const gchar *unit;
	guint        digits;
} Line;

/* A slider that goes from a stubble to the hips has its short lengths by the square of its
 * way, or a millimetre would be less than a pixel. */
static gboolean
is_square (const Line *line)
{
	return line->low > 0.0 && line->high >= 30.0 * line->low;
}

static gdouble
to_way (const Line *line,
        gdouble     shown)
{
	return is_square (line) ? sqrt (CLAMP ((shown - line->low) / (line->high - line->low), 0.0, 1.0)) : shown;
}

static gdouble
from_way (const Line *line,
          gdouble     way)
{
	return is_square (line) ? line->low + (line->high - line->low) * way * way : way;
}

static const Line lines[] = {
	{ OF_STYLE, HEADING, NULL, "Cut", ALWAYS, 0, 0, 0, NULL, 0 },
	{ OF_STYLE, CHOICE, "fall", "Worn", ALWAYS, 0, 0, 0, NULL, 0 },
	{ OF_STYLE, NUMBER, "ends", "Cut at", DOWN, 4, 90, 100, "cm", 0 },
	{ OF_STYLE, NUMBER, "ends-round", "Shorter in front", DOWN, -20, 20, 100, "cm", 0 },
	{ OF_STYLE, NUMBER, "top-length", "Length on top", BACK | BEARD, 0.3, 30, 100, "cm", 1 },
	{ OF_STYLE, NUMBER, "side-length", "At the sides", BACK | BEARD, 0.3, 30, 100, "cm", 1 },
	{ OF_STYLE, NUMBER, "moustache", "Moustache", BEARD, 0, 5, 100, "cm", 1 },
	{ OF_STYLE, NUMBER, "layers", "Layers", DOWN, 0, 1, 1, "", 2 },
	{ OF_STYLE, NUMBER, "volume", "Volume", HEAD, 0, 8, 100, "cm", 1 },
	{ OF_STYLE, NUMBER, "lift", "Stands up", ALWAYS, 0, 85, 1, "\302\260", 0 },
	{ OF_STYLE, NUMBER, "tie-height", "Tied at height", TIED, 0, 1, 1, "", 2 },
	{ OF_STYLE, NUMBER, "tail-length", "Tail", TIED, 2, 80, 100, "cm", 0 },
	{ OF_STYLE, NUMBER, "tail-width", "Tail is wide", TIED, 0.5, 15, 100, "cm", 1 },

	{ OF_STYLE, HEADING, NULL, "Parting and fringe", HEAD, 0, 0, 0, NULL, 0 },
	{ OF_STYLE, NUMBER, "part", "Parting", HEAD, -1, 1, 1, "", 2 },
	{ OF_STYLE, NUMBER, "part-slant", "Slants", HEAD, -2, 2, 1, "", 2 },
	{ OF_STYLE, NUMBER, "part-zigzag", "Zigzag", HEAD, 0, 30, 1000, "mm", 0 },
	{ OF_STYLE, NUMBER, "sweep", "Out of the face", HEAD, -1, 1, 1, "", 2 },
	{ OF_STYLE, NUMBER, "fringe", "Fringe", HEAD, 0, 1, 1, "", 2 },
	{ OF_STYLE, NUMBER, "fringe-length", "Its length", HEAD, 1, 20, 100, "cm", 1 },

	{ OF_STYLE, HEADING, NULL, "Locks and waves", ALWAYS, 0, 0, 0, NULL, 0 },
	{ OF_STYLE, NUMBER, "wave", "Waves", ALWAYS, 0, 30, 1000, "mm", 1 },
	{ OF_STYLE, NUMBER, "wave-length", "Wave to wave", ALWAYS, 0.5, 30, 100, "cm", 1 },
	{ OF_STYLE, NUMBER, "wave-random", "Each its own way", ALWAYS, 0, 1, 1, "", 2 },
	{ OF_STYLE, NUMBER, "clump", "Locks", ALWAYS, 0, 1, 1, "", 2 },
	{ OF_STYLE, NUMBER, "clump-size", "Size of locks", ALWAYS, 0, 60, 1000, "mm", 0 },
	{ OF_STYLE, NUMBER, "lock-size", "Large locks", ALWAYS, 0, 100, 1000, "mm", 0 },
	{ OF_STYLE, NUMBER, "tips", "Uneven ends", ALWAYS, 0, 0.9, 1, "", 2 },
	{ OF_STYLE, NUMBER, "stray", "Loose hairs", ALWAYS, 0, 60, 1000, "mm", 0 },
	{ OF_STYLE, NUMBER, "frizz", "Frizz", ALWAYS, 0, 10, 1000, "mm", 1 },
	{ OF_STYLE, NUMBER, "hold", "Hair spray", ALWAYS, 0, 10, 1, "", 1 },

	{ OF_STYLE, HEADING, NULL, "Colour", ALWAYS, 0, 0, 0, NULL, 0 },
	{ OF_STYLE, COLOR, "root-color", "At the root", ALWAYS, 0, 0, 0, NULL, 0 },
	{ OF_STYLE, COLOR, "tip-color", "At the tip", ALWAYS, 0, 0, 0, NULL, 0 },
	{ OF_STYLE, NUMBER, "color-random", "Differs", ALWAYS, 0, 1, 1, "", 2 },
	{ OF_STYLE, NUMBER, "streaks", "Streaks", ALWAYS, 0, 1, 1, "", 2 },
	{ OF_STYLE, COLOR, "streak-color", "Their colour", ALWAYS, 0, 0, 0, NULL, 0 },
	{ OF_STYLE, NUMBER, "roughness", "Dull", ALWAYS, 0.2, 0.9, 1, "", 2 },

	{ OF_PLACE, HEADING, NULL, "One place of the head", HEAD, 0, 0, 0, NULL, 0 },
	{ OF_PLACE, NUMBER, "length", "Length", HEAD, 0.3, 80, 100, "cm", 1 },
	{ OF_PLACE, NUMBER, "volume", "Volume", HEAD, 0, 8, 100, "cm", 1 },
	{ OF_PLACE, NUMBER, "lift", "Stands up", HEAD, 0, 89, 1, "\302\260", 0 },
	{ OF_PLACE, NUMBER, "turn", "Combed back", HEAD, -180, 180, 1, "\302\260", 0 },
	{ OF_PLACE, NUMBER, "color-amount", "Coloured", HEAD, 0, 1, 1, "", 2 },
	{ OF_PLACE, COLOR, "color", "Colour", HEAD, 0, 0, 0, NULL, 0 },
	{ OF_PLACE, NUMBER, "soft", "Soft border", HEAD, 0, 60, 1, "\302\260", 0 },

	{ OF_TIE, HEADING, NULL, "Tied up", DOWN | BACK, 0, 0, 0, NULL, 0 },
	{ OF_TIE, CHOICE, "takes", "Holds", DOWN | BACK, 0, 0, 0, NULL, 0 },
	{ OF_TIE, CHOICE, "kind", "As", DOWN | BACK, 0, 0, 0, NULL, 0 },
	{ OF_TIE, NUMBER, "height", "At height", DOWN | BACK, 0, 1, 1, "", 2 },
	{ OF_TIE, NUMBER, "side", "Right or left", DOWN | BACK, -150, 150, 1, "\302\260", 0 },
	{ OF_TIE, NUMBER, "length", "Length", DOWN | BACK, 2, 80, 100, "cm", 0 },
	{ OF_TIE, NUMBER, "width", "Wide", DOWN | BACK, 0.5, 15, 100, "cm", 1 },
	{ OF_TIE, NUMBER, "band-width", "Band", DOWN | BACK, 0, 30, 1000, "mm", 0 },
	{ OF_TIE, COLOR, "band-color", "Its colour", DOWN | BACK, 0, 0, 0, NULL, 0 },
};

typedef struct
{
	LrgEditorHairPanel *panel;
	const Line         *line;
	LrgWidget          *box;
	LrgWidget          *control;     /* slider, picker or combo box; NULL for a heading */
	LrgTextInput       *number;
} Row;

struct _LrgEditorHairPanel
{
	LrgContainer    parent_instance;

	LrgEditorApp   *app;             /* weak */
	EditorHairHead *head;            /* NULL until the panel is seen */
	GPtrArray      *entries;         /* EditorHairEntry, as in the combo box */
	gchar          *project;
	gchar          *file;            /* text of the styles of the project as last read or written */
	gchar          *name;
	gboolean        own;
	gchar          *gone;            /* one of the project that an undo took; it is opened again when it is back */
	LrgHairStyle   *style;
	GPtrArray      *changes;         /* key, value, key, value: of a preset, not written */
	gdouble         unwritten;       /* s since the last change that is not in the file, < 0: none */
	gdouble         looked;
	gchar          *label;           /* of the step to be written */
	gint            place;
	guint           place_until;     /* the last line about a place */
	guint           tie;
	gboolean        syncing;
	gboolean        turning, windy, wet, theirs;
	gdouble         moving;          /* s that hair goes on after something was changed */

	/* the picture */
	gfloat          yaw, pitch, near;
	gboolean        orbiting;

	LrgWidget      *top;
	LrgWidget      *scroll;
	LrgWidget      *viewport;
	LrgWidget      *chips;
	LrgWidget      *note;
	LrgComboBox    *style_box;
	LrgTextInput   *name_input;
	LrgWidget      *make_chip;
	LrgWidget      *use_chip;
	LrgWidget      *turn_chip, *wind_chip, *wet_chip, *their_chip;
	LrgComboBox    *place_box;
	LrgWidget      *place_row, *place_away;
	LrgComboBox    *tie_box;
	LrgWidget      *tie_row, *tie_away;
	Row             rows[G_N_ELEMENTS (lines)];
};

G_DEFINE_FINAL_TYPE (LrgEditorHairPanel, lrg_editor_hair_panel, LRG_TYPE_CONTAINER)

static void show_values (LrgEditorHairPanel *self);
static void say (LrgEditorHairPanel *self, LrgThemeColor role, const gchar *format, ...) G_GNUC_PRINTF (3, 4);

static LrgEditorHairPanel *
panel_of (LrgEditorApp *app)
{
	return g_object_get_data (G_OBJECT (app), PANEL_KEY);
}

static LrgEditor *
editor_of (LrgEditorHairPanel *self)
{
	return self->app != NULL ? lrg_editor_app_get_editor (self->app) : NULL;
}

static void
say (LrgEditorHairPanel *self,
     LrgThemeColor       role,
     const gchar        *format,
     ...)
{
	g_autofree gchar *text = NULL;
	va_list           args;

	va_start (args, format);
	text = g_strdup_vprintf (format, args);
	va_end (args);
	editor_bench_note_set (self->note, text, role);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

/* what is right to be said when nothing has happened */
static void
say_state (LrgEditorHairPanel *self)
{
	g_autofree gchar *from = NULL;

	if (self->style == NULL)
		return;
	g_object_get (self->style, "from", &from, NULL);
	if (!self->own)
		say (self, self->changes->len > 0 ? LRG_THEME_COLOR_WARNING : LRG_THEME_COLOR_TEXT_MUTED,
		     self->changes->len > 0 ? "Not written: \"%s\" belongs to the engine. Give it a name of your own and press Make My Own."
		                            : "\"%s\" belongs to the engine. Change what you like, then give it a name and press Make My Own.", self->name);
	else if (self->unwritten >= 0.0)
		say (self, LRG_THEME_COLOR_TEXT_MUTED, "Changed ...");
	else
		say (self, LRG_THEME_COLOR_TEXT_MUTED, "\"%s\" is in hair/styles.hair.yaml of the project%s%s.", self->name, from != NULL ? ", built on " : "", from != NULL ? from : "");
}

/* ==========================================================================
 * Style -> widgets
 * ========================================================================== */

static gchar *
key_of (LrgEditorHairPanel *self,
        const Line         *line)
{
	if (line->whose == OF_STYLE)
		return g_strdup (line->key);
	if (line->whose == OF_TIE)
		return g_strdup_printf ("tie.%u.%s", self->tie + 1, line->key);
	return g_strdup_printf ("%s.%s", sp_nick (LRG_TYPE_HAIR_PLACE, self->place), line->key);
}

/* linear, as files have it, and as it is seen */
static guint8
to_seen (gdouble linear)
{
	const gdouble v = linear <= 0.0031308 ? 12.92 * linear : 1.055 * pow (linear, 1.0 / 2.4) - 0.055;

	return (guint8) (CLAMP (v, 0.0, 1.0) * 255.0 + 0.5);
}

static gdouble
from_seen (guint8 seen)
{
	const gdouble v = seen / 255.0;

	return v <= 0.04045 ? v / 12.92 : pow ((v + 0.055) / 1.055, 2.4);
}

static void
show_row (LrgEditorHairPanel *self,
          Row                *row,
          guint               when)
{
	const Line       *line = row->line;
	GObject          *of = line->whose == OF_STYLE ? G_OBJECT (self->style) : line->whose == OF_PLACE ? editor_hair_find_region (self->style, self->place) : editor_hair_find_tie (self->style, self->tie);
	g_autofree gchar *key = NULL, *text = NULL;
	gboolean          shown = (when & line->when) != 0u;

	if (line->whose == OF_TIE && line->kind != HEADING && of == NULL)
		shown = FALSE;
	if (lrg_widget_get_visible (row->box) != shown)
		lrg_widget_set_visible (row->box, shown);
	if (!shown || line->kind == HEADING)
		return;
	key = key_of (self, line);
	text = of != NULL ? editor_hair_get_text (self->style, key, NULL) : NULL;
	if (line->kind == NUMBER)
	{
		const gdouble value = text != NULL ? g_ascii_strtod (text, NULL) : -1.0;
		/* a place says -1 of what it leaves as the style has it, and so says one that is not there */
		const gboolean unsaid = line->whose == OF_PLACE && (of == NULL || (value < 0.0 && line->low >= 0.0));

		lrg_slider_set_value (LRG_SLIDER (row->control), to_way (line, unsaid ? CLAMP (0.0, line->low, line->high) : value * line->times));
		if (unsaid)
			lrg_text_input_set_text (row->number, "\342\200\223");
		else
		{
			g_autofree gchar *number = g_strdup_printf ("%.*f%s%s", (gint) line->digits, value * line->times, *line->unit != '\0' && line->unit[0] != '\302' ? " " : "", line->unit);

			lrg_text_input_set_text (row->number, number);
		}
	}
	else if (line->kind == COLOR)
	{
		gdouble  v[3] = { 0.25, 0.15, 0.07 };
		GrlColor color;

		if (text != NULL)
		{
			gchar *at = text;
			guint  i;

			for (i = 0; i < 3; i++)
				v[i] = g_ascii_strtod (at, &at);
		}
		color = (GrlColor) { to_seen (v[0]), to_seen (v[1]), to_seen (v[2]), 255 };
		lrg_color_picker_set_color (LRG_COLOR_PICKER (row->control), &color);
	}
	else if (text != NULL)
	{
		guint i;

		for (i = 0; i < lrg_combo_box_get_n_items (LRG_COMBO_BOX (row->control)); i++)
			if (g_strcmp0 (lrg_combo_box_get_item_text (LRG_COMBO_BOX (row->control), i), text) == 0)
				lrg_combo_box_set_selected (LRG_COMBO_BOX (row->control), (gint) i);
	}
}

static void
show_values (LrgEditorHairPanel *self)
{
	gint  fall = 0;
	guint i, n, there;

	if (self->style == NULL)
		return;
	self->syncing = TRUE;
	g_object_get (self->style, "fall", &fall, NULL);
	n = g_list_model_get_n_items (lrg_hair_style_get_ties (self->style));
	self->tie = MIN (self->tie, n > 0 ? n - 1 : 0);
	there = lrg_combo_box_get_n_items (self->tie_box);
	if (there != n)
	{
		lrg_combo_box_remove_all (self->tie_box);
		for (i = 0; i < n; i++)
		{
			g_autofree gchar *text = g_strdup_printf ("Tie %u", i + 1);

			lrg_combo_box_append (self->tie_box, text);
		}
	}
	lrg_combo_box_set_selected (self->tie_box, n > 0 ? (gint) self->tie : -1);
	lrg_widget_set_enabled (self->tie_away, n > 0);
	lrg_widget_set_enabled (self->place_away, editor_hair_find_region (self->style, self->place) != NULL);
	lrg_combo_box_set_selected (self->place_box, self->place);
	for (i = 0; i < G_N_ELEMENTS (lines); i++)
		show_row (self, &self->rows[i], 1u << fall);
	lrg_widget_set_visible (self->place_row, ((1u << fall) & HEAD) != 0u);
	lrg_widget_set_visible (self->tie_row, ((1u << fall) & (DOWN | BACK)) != 0u);
	self->syncing = FALSE;
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

static void
show_styles (LrgEditorHairPanel *self)
{
	g_autofree gchar *problem = NULL;
	guint             i;

	g_clear_pointer (&self->entries, g_ptr_array_unref);
	self->entries = editor_hair_list (self->project, &problem);
	self->syncing = TRUE;
	lrg_combo_box_remove_all (self->style_box);
	for (i = 0; i < self->entries->len; i++)
	{
		const EditorHairEntry *entry = g_ptr_array_index (self->entries, i);
		g_autofree gchar      *text = g_strdup_printf ("%s%s", entry->title != NULL && *entry->title != '\0' ? entry->title : entry->name, entry->own ? "  (yours)" : "");

		lrg_combo_box_append (self->style_box, text);
		if (g_strcmp0 (entry->name, self->name) == 0 && entry->own == self->own)
			lrg_combo_box_set_selected (self->style_box, (gint) i);
	}
	self->syncing = FALSE;
	if (*problem != '\0')
		say (self, LRG_THEME_COLOR_DANGER, "%s", problem);
}

static void
show_on_head (LrgEditorHairPanel *self)
{
	if (self->head == NULL || self->style == NULL)
		return;
	editor_hair_head_set_style (self->head, self->style);
	self->moving = 3.0;
}

/* ==========================================================================
 * The file
 * ========================================================================== */

static gchar *
read_file (LrgEditorHairPanel *self)
{
	g_autofree gchar *path = editor_hair_file (self->project);
	gchar            *text = NULL;

	if (path != NULL)
		(void) g_file_get_contents (path, &text, NULL, NULL);
	return text;
}

static void
note_file (LrgEditorHairPanel *self)
{
	g_free (self->file);
	self->file = read_file (self);
}

/* what waits to be written */
static gboolean
write_now (LrgEditorHairPanel  *self,
           GError             **error)
{
	gboolean done;

	if (self->unwritten < 0.0 || !self->own)
		return TRUE;
	self->unwritten = -1.0;
	done = editor_hair_save (editor_of (self), self->project, self->style, self->label != NULL ? self->label : "Hair Style", error);
	note_file (self);
	return done;
}

/* The style that is shown, read again: somebody undid something, or wrote the file. */
static void
read_again (LrgEditorHairPanel *self)
{
	g_autoptr(LrgHairStyle) style = NULL;
	gboolean                own = FALSE;

	note_file (self);
	if (self->own)
	{
		style = editor_hair_get (self->project, self->name, &own, NULL);
		if (style == NULL)
		{
			/* it was made just now, and that was undone: what it was built on is what is left */
			g_autofree gchar *name = g_strdup (self->name), *from = NULL;

			g_object_get (self->style, "from", &from, NULL);
			if (from == NULL || !lrg_editor_hair_panel_open_style (self, from, NULL))
				(void) lrg_editor_hair_panel_open_style (self, "bob", NULL);
			g_free (self->gone);
			self->gone = g_steal_pointer (&name);
			return;
		}
		g_set_object (&self->style, style);
		self->own = own;
		show_on_head (self);
	}
	else if (self->gone != NULL)
	{
		g_autofree gchar *name = g_strdup (self->gone);

		style = editor_hair_get (self->project, name, &own, NULL);
		if (style != NULL && own && self->changes->len == 0)
		{
			(void) lrg_editor_hair_panel_open_style (self, name, NULL);
			return;
		}
	}
	show_styles (self);
	show_values (self);
	say_state (self);
}

static void
follow (LrgEditorHairPanel *self)
{
	const gchar *project = self->app != NULL ? lrg_editor_app_get_project_dir (self->app) : NULL;

	if (g_strcmp0 (project, self->project) != 0)
	{
		(void) write_now (self, NULL);
		g_set_str (&self->project, project);
		note_file (self);
		/* one of the project that was open before is not there any more */
		if (self->own)
			g_clear_object (&self->style);
		show_styles (self);
	}
	if (self->style == NULL)
		(void) lrg_editor_hair_panel_open_style (self, "bob", NULL);
}

/* ==========================================================================
 * Widgets -> style
 * ========================================================================== */

static void
complain (LrgEditorHairPanel *self,
          const GError       *error)
{
	say (self, LRG_THEME_COLOR_DANGER, "%s", error->message);
	if (self->app != NULL)
		editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "%s", error->message);
}

static void
change (LrgEditorHairPanel *self,
        const gchar        *key,
        const gchar        *value)
{
	g_autoptr(GError) error = NULL;

	if (!lrg_editor_hair_panel_set_value (self, key, value, &error))
	{
		show_values (self);
		complain (self, error);
	}
}

static void
on_slider (LrgSlider *slider,
           gpointer   user_data)
{
	Row              *row = user_data;
	const Line       *line = row->line;
	g_autofree gchar *key = NULL;
	gchar             buffer[G_ASCII_DTOSTR_BUF_SIZE], format[8];

	if (row->panel->syncing)
		return;
	key = key_of (row->panel, line);
	/* no more digits than are shown, but of the value in the file's unit */
	g_snprintf (format, sizeof format, "%%.%uf", line->digits + (line->times > 500.0 ? 3u : line->times > 50.0 ? 2u : 0u));
	change (row->panel, key, g_ascii_formatd (buffer, sizeof buffer, format, from_way (line, lrg_slider_get_value (slider)) / line->times));
}

static void
on_number (LrgTextInput *input,
           gpointer      user_data)
{
	Row              *row = user_data;
	g_autofree gchar *key = NULL;
	g_autofree gchar *clean = g_strstrip (g_strdup (lrg_text_input_get_text (input)));
	gchar             buffer[G_ASCII_DTOSTR_BUF_SIZE];
	gchar            *end = NULL;
	gdouble           value;

	if (row->panel->syncing)
		return;
	g_strdelimit (clean, ",", '.');
	value = g_ascii_strtod (clean, &end);
	if (end == clean)
	{
		show_values (row->panel);
		say (row->panel, LRG_THEME_COLOR_DANGER, "\"%s\" is no number", clean);
		return;
	}
	/* another unit may be typed */
	end = g_strstrip (end);
	if (row->line->times > 50.0)
		value = strcmp (end, "mm") == 0 ? value / 1000.0 : strcmp (end, "cm") == 0 ? value / 100.0 : strcmp (end, "m") == 0 ? value : value / row->line->times;
	key = key_of (row->panel, row->line);
	change (row->panel, key, g_ascii_formatd (buffer, sizeof buffer, "%.5g", value));
}

static void
on_color (LrgColorPicker *picker,
          gpointer        user_data)
{
	Row              *row = user_data;
	g_autofree gchar *key = NULL, *value = NULL;
	gchar             b[3][G_ASCII_DTOSTR_BUF_SIZE];
	GrlColor          c;

	if (row->panel->syncing)
		return;
	lrg_color_picker_get_color (picker, &c);
	key = key_of (row->panel, row->line);
	value = g_strdup_printf ("%s %s %s", g_ascii_formatd (b[0], sizeof b[0], "%.4f", from_seen (c.r)), g_ascii_formatd (b[1], sizeof b[1], "%.4f", from_seen (c.g)),
	                         g_ascii_formatd (b[2], sizeof b[2], "%.4f", from_seen (c.b)));
	change (row->panel, key, value);
	/* a colour that a place does not have at all is not seen */
	if (row->line->whose == OF_PLACE)
	{
		GObject *of = editor_hair_find_region (row->panel->style, row->panel->place);
		gfloat   amount = 0.0f;

		if (of != NULL)
			g_object_get (of, "color-amount", &amount, NULL);
		if (of != NULL && !(amount > 0.0f))
		{
			g_autofree gchar *how_much = g_strdup_printf ("%s.color-amount", sp_nick (LRG_TYPE_HAIR_PLACE, row->panel->place));

			change (row->panel, how_much, "1");
		}
	}
}

static void
on_choice (LrgComboBox *box,
           gpointer     user_data)
{
	Row              *row = user_data;
	g_autofree gchar *key = NULL;

	if (row->panel->syncing || lrg_combo_box_get_selected_text (box) == NULL)
		return;
	key = key_of (row->panel, row->line);
	change (row->panel, key, lrg_combo_box_get_selected_text (box));
}

static void
on_place (LrgComboBox *box,
          gpointer     user_data)
{
	LrgEditorHairPanel *self = user_data;

	if (self->syncing || lrg_combo_box_get_selected (box) < 0)
		return;
	self->place = lrg_combo_box_get_selected (box);
	show_values (self);
}

static void
on_place_away (LrgWidget *chip,
               gpointer   user_data)
{
	LrgEditorHairPanel *self = user_data;

	change (self, sp_nick (LRG_TYPE_HAIR_PLACE, self->place), "none");
}

static void
on_tie (LrgComboBox *box,
        gpointer     user_data)
{
	LrgEditorHairPanel *self = user_data;

	if (self->syncing || lrg_combo_box_get_selected (box) < 0)
		return;
	self->tie = (guint) lrg_combo_box_get_selected (box);
	show_values (self);
}

static void
on_tie_add (LrgWidget *chip,
            gpointer   user_data)
{
	LrgEditorHairPanel *self = user_data;
	const guint         n = self->style != NULL ? g_list_model_get_n_items (lrg_hair_style_get_ties (self->style)) : 0u;
	g_autofree gchar   *key = g_strdup_printf ("tie.%u.kind", n + 1);

	self->tie = n;
	change (self, key, "tail");
}

static void
on_tie_away (LrgWidget *chip,
             gpointer   user_data)
{
	LrgEditorHairPanel *self = user_data;
	g_autofree gchar   *key = g_strdup_printf ("tie.%u", self->tie + 1);

	change (self, key, "none");
}

static void
on_style (LrgComboBox *box,
          gpointer     user_data)
{
	LrgEditorHairPanel *self = user_data;
	const gint          at = lrg_combo_box_get_selected (box);
	const EditorHairEntry *entry;
	g_autofree gchar   *name = NULL;
	g_autoptr(GError)   error = NULL;

	if (self->syncing || at < 0 || (guint) at >= self->entries->len)
		return;
	entry = g_ptr_array_index (self->entries, (guint) at);
	name = entry->own ? g_strdup (entry->name) : g_strconcat ("style:", entry->name, NULL);
	if (!lrg_editor_hair_panel_open_style (self, name, &error))
		complain (self, error);
}

static void
on_make (LrgWidget *widget,
         gpointer   user_data)
{
	LrgEditorHairPanel *self = user_data;
	g_autoptr(GError)   error = NULL;

	if (!lrg_editor_hair_panel_make (self, lrg_text_input_get_text (self->name_input), &error))
		complain (self, error);
}

static void
on_use (LrgWidget *chip,
        gpointer   user_data)
{
	LrgEditorHairPanel *self = user_data;
	g_autoptr(GError)   error = NULL;

	if (!lrg_editor_hair_panel_use (self, &error))
		complain (self, error);
}

/* ---- the head ---- */

static void
show_chips (LrgEditorHairPanel *self)
{
	editor_chip_set_checked (self->turn_chip, self->turning);
	editor_chip_set_checked (self->wind_chip, self->windy);
	editor_chip_set_checked (self->wet_chip, self->wet);
	editor_chip_set_checked (self->their_chip, self->theirs);
	if (self->head != NULL)
	{
		editor_hair_head_set_turns (self->head, self->turning);
		editor_hair_head_set_wind (self->head, self->windy ? WIND : 0.0f);
		editor_hair_head_set_wet (self->head, self->wet);
	}
	self->moving = 3.0;
}

static void
on_turn (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorHairPanel *self = user_data;

	self->turning = !self->turning;
	show_chips (self);
}

static void
on_wind (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorHairPanel *self = user_data;

	self->windy = !self->windy;
	show_chips (self);
}

static void
on_wet (LrgWidget *chip,
        gpointer   user_data)
{
	LrgEditorHairPanel *self = user_data;

	self->wet = !self->wet;
	show_chips (self);
}

static void
on_theirs (LrgWidget *chip,
           gpointer   user_data)
{
	LrgEditorHairPanel *self = user_data;
	g_autoptr(GError)   error = NULL;
	g_autofree gchar   *person = NULL, *mesh = NULL;

	if (self->head == NULL || self->app == NULL)
		return;
	if (!self->theirs)
	{
		person = editor_hair_person_of (editor_of (self), self->project, NULL, &error);
		if (person == NULL)
		{
			complain (self, error);
			return;
		}
		mesh = editor_hair_head_of (person);
		if (mesh == NULL)
		{
			say (self, LRG_THEME_COLOR_DANGER, "%s has no part called head with a mesh", person);
			return;
		}
	}
	self->theirs = !self->theirs;
	editor_hair_head_set_mesh (self->head, mesh);
	show_chips (self);
}

static void
on_render (LrgViewport      *viewport,
           GrlRenderTexture *target,
           gfloat            width,
           gfloat            height,
           gpointer          user_data)
{
	LrgEditorHairPanel *self = user_data;
	const GrlColor     *back = lrg_theme_get_color (lrg_widget_get_theme (LRG_WIDGET (self)), LRG_THEME_COLOR_INPUT);

	if (self->head != NULL)
		editor_hair_head_draw (self->head, width, height, self->yaw, self->pitch, self->near, back);
}

static void
on_press (LrgViewport       *viewport,
          gint               button,
          gfloat             u,
          gfloat             v,
          LrgInputModifiers  mods,
          gpointer           user_data)
{
	LRG_EDITOR_HAIR_PANEL (user_data)->orbiting = TRUE;
}

static void
on_release (LrgViewport       *viewport,
            gint               button,
            gfloat             u,
            gfloat             v,
            LrgInputModifiers  mods,
            gpointer           user_data)
{
	LRG_EDITOR_HAIR_PANEL (user_data)->orbiting = FALSE;
}

static void
on_move (LrgViewport *viewport,
         gfloat       u,
         gfloat       v,
         gfloat       dx,
         gfloat       dy,
         gpointer     user_data)
{
	LrgEditorHairPanel *self = LRG_EDITOR_HAIR_PANEL (user_data);

	if (!self->orbiting)
		return;
	self->yaw += dx * 0.01f;
	self->pitch = CLAMP (self->pitch + dy * 0.01f, -0.6f, 1.45f);
}

static void
on_scroll (LrgViewport *viewport,
           gfloat       u,
           gfloat       v,
           gfloat       sx,
           gfloat       sy,
           gpointer     user_data)
{
	LrgEditorHairPanel *self = LRG_EDITOR_HAIR_PANEL (user_data);

	self->near = CLAMP (self->near * (sy > 0.0f ? 0.92f : 1.087f), 0.3f, 2.5f);
}

/* ==========================================================================
 * LrgWidget / LrgContainer
 * ========================================================================== */

static gboolean
is_seen (LrgEditorHairPanel *self)
{
	LrgContainer *tab = lrg_widget_get_parent (LRG_WIDGET (self));

	return lrg_widget_get_width (LRG_WIDGET (self)) > 0.0f && lrg_widget_get_height (LRG_WIDGET (self)) > 0.0f &&
	       (tab == NULL || lrg_widget_get_visible (LRG_WIDGET (tab)));
}

static gboolean
lrg_editor_hair_panel_step (LrgWidget *widget,
                            gfloat     delta)
{
	LrgEditorHairPanel *self = LRG_EDITOR_HAIR_PANEL (widget);
	g_autoptr(GError)   error = NULL;

	/* what was changed is written, whether it is still looked at or not */
	if (self->unwritten >= 0.0)
	{
		self->unwritten += delta;
		if (self->unwritten >= SETTLE)
		{
			if (!write_now (self, &error))
				complain (self, error);
			else
				say_state (self);
		}
	}
	if (!is_seen (self))
		return FALSE;
	if (self->head == NULL)
	{
		self->head = editor_hair_head_new ();
		show_chips (self);
		if (self->style != NULL)
			show_on_head (self);
	}
	follow (self);
	self->looked += delta;
	if (self->looked >= LOOK_EVERY && self->unwritten < 0.0)
	{
		g_autofree gchar *there = read_file (self);

		self->looked = 0.0;
		if (g_strcmp0 (there, self->file) != 0)
			read_again (self);
	}
	if (*editor_hair_head_get_error (self->head) != '\0')
		say (self, LRG_THEME_COLOR_DANGER, "%s", editor_hair_head_get_error (self->head));
	self->moving = editor_hair_head_is_busy (self->head) ? 3.0 : MAX (self->moving - delta, 0.0);
	editor_hair_head_step (self->head, delta);
	return FALSE;
}

static void
lrg_editor_hair_panel_layout_children (LrgContainer *container)
{
	LrgEditorHairPanel *self = LRG_EDITOR_HAIR_PANEL (container);
	const gfloat        pad = 6.0f, gap = 6.0f;
	const gfloat        w = lrg_widget_get_width (LRG_WIDGET (self)), inner = MAX (0.0f, w - 2.0f * pad);
	gfloat              bottom = lrg_widget_get_height (LRG_WIDGET (self)) - pad, y = pad, pw, ph, chips, room;

	/* children are added one by one in init(): the note is the last */
	if (self->note == NULL)
		return;
	lrg_widget_get_preferred_size (self->top, &pw, &ph);
	lrg_widget_place_in_slot (self->top, pad, y, inner, ph);
	y += ph + gap;
	ph = editor_bench_note_height (self->note, inner);
	lrg_widget_place_in_slot (self->note, pad, MAX (y, bottom - ph), inner, ph);
	bottom = MAX (y, bottom - ph - gap);
	lrg_widget_get_preferred_size (self->chips, &pw, &chips);
	room = MAX (0.0f, bottom - y);
	if (w >= SIDE_BY_SIDE)
	{
		const gfloat left = CLAMP (inner * 0.42f, 290.0f, 400.0f), right = MAX (0.0f, inner - left - gap);

		lrg_widget_place_in_slot (self->scroll, pad, y, left, room);
		lrg_widget_place_in_slot (self->viewport, pad + left + gap, y, right, MAX (0.0f, room - chips - gap));
		lrg_widget_place_in_slot (self->chips, pad + left + gap, bottom - chips, right, chips);
	}
	else
	{
		const gfloat picture = MIN (room * 0.5f, inner);

		lrg_widget_place_in_slot (self->viewport, pad, y, inner, picture);
		lrg_widget_place_in_slot (self->chips, pad, y + picture + gap, inner, chips);
		lrg_widget_place_in_slot (self->scroll, pad, y + picture + chips + 2.0f * gap, inner, MAX (0.0f, room - picture - chips - 2.0f * gap));
	}
}

static void
lrg_editor_hair_panel_dispose (GObject *object)
{
	LrgEditorHairPanel *self = LRG_EDITOR_HAIR_PANEL (object);

	if (self->viewport != NULL)
		lrg_viewport_set_render_func (LRG_VIEWPORT (self->viewport), NULL, NULL, NULL);
	self->viewport = NULL;
	if (self->app != NULL && panel_of (self->app) == self)
		g_object_set_data (G_OBJECT (self->app), PANEL_KEY, NULL);
	g_clear_weak_pointer (&self->app);
	g_clear_pointer (&self->head, editor_hair_head_free);
	g_clear_object (&self->style);
	g_clear_pointer (&self->entries, g_ptr_array_unref);
	g_clear_pointer (&self->changes, g_ptr_array_unref);
	G_OBJECT_CLASS (lrg_editor_hair_panel_parent_class)->dispose (object);
}

static void
lrg_editor_hair_panel_finalize (GObject *object)
{
	LrgEditorHairPanel *self = LRG_EDITOR_HAIR_PANEL (object);

	g_free (self->project);
	g_free (self->file);
	g_free (self->name);
	g_free (self->label);
	g_free (self->gone);
	G_OBJECT_CLASS (lrg_editor_hair_panel_parent_class)->finalize (object);
}

static void
lrg_editor_hair_panel_class_init (LrgEditorHairPanelClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_editor_hair_panel_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_editor_hair_panel_finalize;
	LRG_WIDGET_CLASS (klass)->step = lrg_editor_hair_panel_step;
	LRG_CONTAINER_CLASS (klass)->layout_children = lrg_editor_hair_panel_layout_children;
}

static LrgWidget *
add_to (gpointer   box,
        gpointer   child)
{
	lrg_container_add_child (LRG_CONTAINER (box), LRG_WIDGET (child));
	g_object_unref (child);
	return LRG_WIDGET (child);
}

static LrgWidget *
new_row (gfloat spacing)
{
	LrgWidget *row = LRG_WIDGET (lrg_hbox_new ());

	lrg_container_set_spacing (LRG_CONTAINER (row), spacing);
	return row;
}

static LrgWidget *
new_label (const gchar *text,
           gfloat       width)
{
	LrgWidget *label = LRG_WIDGET (lrg_label_new (text));

	lrg_label_set_ellipsize (LRG_LABEL (label), TRUE);
	lrg_widget_set_min_size (label, width, 0.0f);
	lrg_widget_set_max_size (label, width, 0.0f);
	lrg_widget_set_valign (label, LRG_ALIGN_CENTER);
	return label;
}

static void
fill_choice (LrgComboBox *box,
             GType        type)
{
	GEnumClass *class = g_type_class_ref (type);
	guint       i;

	for (i = 0; i < class->n_values; i++)
		lrg_combo_box_append (box, class->values[i].value_nick);
	g_type_class_unref (class);
}

static LrgWidget *
make_row (LrgEditorHairPanel *self,
          guint               i)
{
	const Line       *line = &lines[i];
	Row              *row = &self->rows[i];
	g_autofree gchar *name = g_strdup_printf ("hair-%s%s", line->whose == OF_PLACE ? "place-" : line->whose == OF_TIE ? "tie-" : "", line->key != NULL ? line->key : line->label);

	row->panel = self;
	row->line = line;
	if (line->kind == HEADING)
	{
		row->box = LRG_WIDGET (lrg_label_new (line->label));
		lrg_widget_add_class (row->box, "heading");
		return row->box;
	}
	row->box = new_row (6.0f);
	add_to (row->box, new_label (line->label, LABEL_W));
	switch (line->kind)
	{
	case NUMBER:
		row->control = LRG_WIDGET (is_square (line) ? lrg_slider_new_with_range (0.0, 1.0, 0.0) : lrg_slider_new_with_range (line->low, line->high, 0.0));
		g_signal_connect (row->control, "value-changed", G_CALLBACK (on_slider), row);
		break;
	case COLOR:
		row->control = LRG_WIDGET (lrg_color_picker_new ());
		lrg_color_picker_set_show_alpha (LRG_COLOR_PICKER (row->control), FALSE);
		lrg_color_picker_set_popup_mode (LRG_COLOR_PICKER (row->control), TRUE);
		g_signal_connect (row->control, "color-changed", G_CALLBACK (on_color), row);
		break;
	case CHOICE:
		row->control = LRG_WIDGET (lrg_combo_box_new ());
		fill_choice (LRG_COMBO_BOX (row->control), strcmp (line->key, "fall") == 0 ? LRG_TYPE_HAIR_FALL : strcmp (line->key, "takes") == 0 ? LRG_TYPE_HAIR_PLACE : LRG_TYPE_GROOM_TIED);
		g_signal_connect (row->control, "changed", G_CALLBACK (on_choice), row);
		break;
	case HEADING:
	default: break;
	}
	lrg_widget_set_name (row->control, name);
	lrg_widget_set_fill_weight (row->control, 1.0f);
	lrg_widget_set_valign (row->control, LRG_ALIGN_CENTER);
	add_to (row->box, row->control);
	if (line->kind == NUMBER)
	{
		g_autofree gchar *typed = g_strconcat (name, "-number", NULL);

		row->number = lrg_text_input_new ();
		lrg_widget_set_name (LRG_WIDGET (row->number), typed);
		lrg_widget_set_min_size (LRG_WIDGET (row->number), NUMBER_W, 0.0f);
		lrg_widget_set_max_size (LRG_WIDGET (row->number), NUMBER_W, 0.0f);
		g_signal_connect (row->number, "submitted", G_CALLBACK (on_number), row);
		add_to (row->box, row->number);
	}
	return row->box;
}

static void
lrg_editor_hair_panel_init (LrgEditorHairPanel *self)
{
	LrgWidget *list, *viewport;
	guint      i;

	self->changes = g_ptr_array_new_with_free_func (g_free);
	self->entries = g_ptr_array_new ();
	self->unwritten = -1.0;
	self->place = LRG_HAIR_PLACE_SIDES;
	/* a little from their right, and from above */
	self->yaw = 0.62f;
	self->pitch = 0.10f;
	self->near = 1.0f;
	lrg_widget_set_name (LRG_WIDGET (self), "hair-panel");

	self->top = new_row (6.0f);
	lrg_widget_set_name (self->top, "hair-top");
	self->style_box = lrg_combo_box_new ();
	lrg_widget_set_name (LRG_WIDGET (self->style_box), "hair-style");
	lrg_widget_set_fill_weight (LRG_WIDGET (self->style_box), 1.2f);
	g_signal_connect (self->style_box, "changed", G_CALLBACK (on_style), self);
	add_to (self->top, self->style_box);
	self->name_input = lrg_text_input_new_with_placeholder ("Name of your own");
	lrg_widget_set_name (LRG_WIDGET (self->name_input), "hair-name");
	lrg_widget_set_fill_weight (LRG_WIDGET (self->name_input), 1.0f);
	g_signal_connect (self->name_input, "submitted", G_CALLBACK (on_make), self);
	add_to (self->top, self->name_input);
	self->make_chip = add_to (self->top, editor_chip_new ("hair-make", LRG_ICON_PLUS, "Make My Own", on_make, self));
	self->use_chip = add_to (self->top, editor_chip_new ("hair-use", LRG_ICON_CHECK, "Give to Person", on_use, self));
	add_to (self, self->top);

	list = LRG_WIDGET (lrg_vbox_new ());
	lrg_widget_set_name (list, "hair-list");
	lrg_container_set_spacing (LRG_CONTAINER (list), 4.0f);
	for (i = 0; i < G_N_ELEMENTS (lines); i++)
	{
		add_to (list, make_row (self, i));
		if (lines[i].whose == OF_PLACE)
			self->place_until = i;
		if (lines[i].kind != HEADING || lines[i].whose == OF_STYLE)
			continue;
		if (lines[i].whose == OF_PLACE)
		{
			self->place_row = new_row (6.0f);
			self->place_box = lrg_combo_box_new ();
			lrg_widget_set_name (LRG_WIDGET (self->place_box), "hair-place");
			lrg_widget_set_fill_weight (LRG_WIDGET (self->place_box), 1.0f);
			fill_choice (self->place_box, LRG_TYPE_HAIR_PLACE);
			g_signal_connect (self->place_box, "changed", G_CALLBACK (on_place), self);
			add_to (self->place_row, self->place_box);
			self->place_away = add_to (self->place_row, editor_chip_new ("hair-place-away", LRG_ICON_CLOSE, "As Elsewhere", on_place_away, self));
			add_to (list, self->place_row);
			continue;
		}
		self->tie_row = new_row (6.0f);
		self->tie_box = lrg_combo_box_new ();
		lrg_combo_box_set_placeholder (self->tie_box, "nothing is tied");
		lrg_widget_set_name (LRG_WIDGET (self->tie_box), "hair-tie");
		lrg_widget_set_fill_weight (LRG_WIDGET (self->tie_box), 1.0f);
		g_signal_connect (self->tie_box, "changed", G_CALLBACK (on_tie), self);
		add_to (self->tie_row, self->tie_box);
		add_to (self->tie_row, editor_chip_new ("hair-tie-add", LRG_ICON_PLUS, "Tie", on_tie_add, self));
		self->tie_away = add_to (self->tie_row, editor_chip_new ("hair-tie-away", LRG_ICON_CLOSE, "Untie", on_tie_away, self));
		add_to (list, self->tie_row);
	}
	self->scroll = LRG_WIDGET (lrg_scroll_box_new ());
	lrg_widget_set_name (self->scroll, "hair-scroll");
	lrg_scroll_box_set_hscroll (LRG_SCROLL_BOX (self->scroll), FALSE);
	lrg_scroll_box_set_child (LRG_SCROLL_BOX (self->scroll), list);
	g_object_unref (list);
	add_to (self, self->scroll);

	viewport = LRG_WIDGET (lrg_viewport_new ());
	lrg_widget_set_name (viewport, "hair-head");
	lrg_viewport_set_auto_clear (LRG_VIEWPORT (viewport), FALSE);
	lrg_viewport_set_continuous (LRG_VIEWPORT (viewport), TRUE);
	/* strands are thinner than a pixel */
	lrg_viewport_set_resolution_scale (LRG_VIEWPORT (viewport), 2.0f);
	lrg_viewport_set_render_func (LRG_VIEWPORT (viewport), on_render, self, NULL);
	g_signal_connect (viewport, "pointer-press", G_CALLBACK (on_press), self);
	g_signal_connect (viewport, "pointer-release", G_CALLBACK (on_release), self);
	g_signal_connect (viewport, "pointer-move", G_CALLBACK (on_move), self);
	g_signal_connect (viewport, "pointer-scroll", G_CALLBACK (on_scroll), self);
	self->viewport = add_to (self, viewport);

	self->chips = new_row (6.0f);
	self->turn_chip = add_to (self->chips, editor_chip_new ("hair-turn", LRG_ICON_REFRESH, "Turn", on_turn, self));
	self->wind_chip = add_to (self->chips, editor_chip_new ("hair-wind", LRG_ICON_ARROW_RIGHT, "Wind", on_wind, self));
	self->wet_chip = add_to (self->chips, editor_chip_new ("hair-wet", LRG_ICON_DOWNLOAD, "Wet", on_wet, self));
	self->their_chip = add_to (self->chips, editor_chip_new ("hair-theirs", LRG_ICON_USER, "Their Head", on_theirs, self));
	add_to (self, self->chips);

	self->note = add_to (self, editor_bench_note_new ("hair-note", ""));
}

/* ==========================================================================
 * For the application
 * ========================================================================== */

static void
a_show (gpointer data)
{
	editor_app_show_panel (LRG_EDITOR_APP (data), LRG_EDITOR_HAIR_PANEL_ID);
}

static void
a_make (gpointer data)
{
	LrgEditorHairPanel *self = panel_of (LRG_EDITOR_APP (data));

	if (self != NULL && self->style != NULL)
		on_make (NULL, self);
}

static void
a_use (gpointer data)
{
	LrgEditorHairPanel *self = panel_of (LRG_EDITOR_APP (data));

	if (self != NULL && self->style != NULL)
		on_use (NULL, self);
}

static void
a_turn (gpointer data)
{
	LrgEditorHairPanel *self = panel_of (LRG_EDITOR_APP (data));

	if (self != NULL && self->style != NULL)
		on_turn (NULL, self);
}

static void
a_wind (gpointer data)
{
	LrgEditorHairPanel *self = panel_of (LRG_EDITOR_APP (data));

	if (self != NULL && self->style != NULL)
		on_wind (NULL, self);
}

static void
a_wet (gpointer data)
{
	LrgEditorHairPanel *self = panel_of (LRG_EDITOR_APP (data));

	if (self != NULL && self->style != NULL)
		on_wet (NULL, self);
}

typedef struct
{
	LrgEditorHairPanel *panel;       /* weak */
	guint               count;
	gint64              begun;
} Showing;

static void
showing_free (gpointer data)
{
	Showing *showing = data;

	g_clear_weak_pointer (&showing->panel);
	g_free (showing);
}

/* whoever asked for the page wants to see the hair on it */
static gboolean
show_turn (LrgEditorServer  *server,
           gpointer          data,
           gboolean          wait,
           JsonNode        **result,
           GError          **error)
{
	Showing            *showing = data;
	LrgEditorHairPanel *self = showing->panel;
	JsonObject         *o;

	/* one who cannot wait gets the panel as it is; the hair comes when it has grown */
	if (!wait && self != NULL && self->app != NULL && !editor_app_is_headless (self->app) && g_get_monotonic_time () - showing->begun < 20 * G_USEC_PER_SEC &&
	    (self->head == NULL || editor_hair_head_is_busy (self->head)))
		return FALSE;
	o = json_object_new ();
	json_object_set_string_member (o, "style", self != NULL && self->name != NULL ? self->name : "");
	json_object_set_boolean_member (o, "own", self != NULL && self->own);
	json_object_set_string_member (o, "says", self != NULL ? editor_bench_note_get (self->note) : "");
	if (self != NULL && self->head != NULL)
	{
		json_object_set_int_member (o, "grown", editor_hair_head_get_count (self->head));
		json_object_set_boolean_member (o, "growing", editor_hair_head_is_busy (self->head));
		json_object_set_int_member (o, "strands", editor_hair_head_get_strands (self->head));
		json_object_set_double_member (o, "grew_s", editor_hair_head_get_took (self->head));
		/* how far the ends are from where they were combed, the mean; and the water in it */
		json_object_set_double_member (o, "sway_mm", 1000.0 * editor_hair_head_get_sway (self->head));
		json_object_set_double_member (o, "water_g", 1000.0 * editor_hair_head_get_water (self->head));
	}
	*result = sp_node (o);
	return TRUE;
}

/* hair.show {style?, turn?, wind?, wet?, yaw?, place?, scroll?} */
static JsonNode *
m_show (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorApp       *app = LRG_EDITOR_APP (user_data);
	LrgEditorHairPanel *self = panel_of (app);
	const gchar        *style = NULL;
	gint                place = -1;
	gdouble             yaw = NAN, scroll = NAN;
	g_autoptr(GError)   local = NULL;
	Showing            *showing;
	gboolean            turning, windy, wet;

	if (self == NULL)
	{
		sp_bad (error, "style", "for a panel, which is not there");
		return NULL;
	}
	turning = self->turning;
	windy = self->windy;
	wet = self->wet;
	if (!sp_str (params, "style", FALSE, &style, error) || !sp_bool (params, "turn", &turning, error) || !sp_bool (params, "wind", &windy, error) ||
	    !sp_bool (params, "wet", &wet, error) || !sp_num (params, "yaw", -360.0, 360.0, &yaw, error) || !sp_enum (params, "place", LRG_TYPE_HAIR_PLACE, &place, error) ||
	    !sp_num (params, "scroll", 0.0, 1e6, &scroll, error))
		return NULL;
	follow (self);
	if (style != NULL && !lrg_editor_hair_panel_open_style (self, style, &local))
		return sp_fail (error, local) ? NULL : NULL;
	/* all of it makes sense: now it counts */
	self->turning = turning;
	self->windy = windy;
	self->wet = wet;
	if (!isnan (yaw))
		self->yaw = (gfloat) (yaw * G_PI / 180.0);
	if (place >= 0)
		self->place = place;
	show_values (self);
	show_chips (self);
	editor_app_show_panel (app, LRG_EDITOR_HAIR_PANEL_ID);
	if (place >= 0)
		lrg_scroll_box_scroll_to_widget (LRG_SCROLL_BOX (self->scroll), self->rows[self->place_until].box);
	if (!isnan (scroll))
		lrg_scroll_box_scroll_to (LRG_SCROLL_BOX (self->scroll), 0.0f, (gfloat) scroll, FALSE);
	showing = g_new0 (Showing, 1);
	g_set_weak_pointer (&showing->panel, self);
	showing->begun = g_get_monotonic_time ();
	return editor_server_later (server, show_turn, showing, showing_free, error);
}

gboolean
editor_hair_panel_wants_frame (LrgEditorApp *app)
{
	LrgEditorHairPanel *self = panel_of (app);

	return self != NULL && (self->unwritten >= 0.0 || (is_seen (self) && (self->turning || self->windy || self->moving > 0.0 || self->orbiting)));
}

void
editor_hair_panel_release_gpu (LrgEditorApp *app)
{
	LrgEditorHairPanel *self = panel_of (app);

	if (self != NULL && self->head != NULL)
		editor_hair_head_drop_gpu (self->head);
}

EditorHairHead *
editor_hair_panel_peek_head (LrgEditorHairPanel *self)
{
	return self->head;
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgEditorHairPanel *
lrg_editor_hair_panel_new (LrgEditorApp *app)
{
	LrgEditorHairPanel *self;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);
	self = g_object_new (LRG_TYPE_EDITOR_HAIR_PANEL, NULL);
	g_set_weak_pointer (&self->app, app);
	if (panel_of (app) != NULL)
		return self;
	g_object_set_data (G_OBJECT (app), PANEL_KEY, self);
	lrg_editor_actions_add (lrg_editor_app_get_actions (app), "hair.show-panel", "Hair Styles", "Studio", NULL, a_show, NULL, NULL, app);
	lrg_editor_actions_add (lrg_editor_app_get_actions (app), "hair.make", "Hair: Make It My Own", "Studio", NULL, a_make, NULL, NULL, app);
	lrg_editor_actions_add (lrg_editor_app_get_actions (app), "hair.use", "Hair: Give to Person", "Studio", NULL, a_use, NULL, NULL, app);
	lrg_editor_actions_add (lrg_editor_app_get_actions (app), "hair.turn", "Hair: Turn the Head", "Studio", NULL, a_turn, NULL, NULL, app);
	lrg_editor_actions_add (lrg_editor_app_get_actions (app), "hair.wind", "Hair: Wind", "Studio", NULL, a_wind, NULL, NULL, app);
	lrg_editor_actions_add (lrg_editor_app_get_actions (app), "hair.wet", "Hair: Wet", "Studio", NULL, a_wet, NULL, NULL, app);
	lrg_editor_server_register_method (lrg_editor_app_get_server (app), "hair.show", m_show, app, NULL);
	return self;
}

gboolean
lrg_editor_hair_panel_open_style (LrgEditorHairPanel  *self,
                                  const gchar         *name,
                                  GError             **error)
{
	LrgHairStyle *style;
	gboolean      own = FALSE;

	g_return_val_if_fail (LRG_IS_EDITOR_HAIR_PANEL (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	if (self->app != NULL)
		g_set_str (&self->project, lrg_editor_app_get_project_dir (self->app));
	if (!write_now (self, error))
		return FALSE;
	style = editor_hair_get (self->project, name, &own, error);
	if (style == NULL)
		return FALSE;
	g_clear_object (&self->style);
	self->style = style;
	self->own = own;
	g_clear_pointer (&self->gone, g_free);
	g_set_str (&self->name, g_str_has_prefix (name, "style:") ? name + strlen ("style:") : name);
	g_ptr_array_set_size (self->changes, 0);
	self->tie = 0;
	note_file (self);
	show_styles (self);
	show_values (self);
	say_state (self);
	show_on_head (self);
	return TRUE;
}

LrgHairStyle *
lrg_editor_hair_panel_get_style (LrgEditorHairPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_HAIR_PANEL (self), NULL);
	return self->style;
}

gboolean
lrg_editor_hair_panel_set_value (LrgEditorHairPanel  *self,
                                 const gchar         *key,
                                 const gchar         *value,
                                 GError             **error)
{
	g_return_val_if_fail (LRG_IS_EDITOR_HAIR_PANEL (self), FALSE);
	g_return_val_if_fail (key != NULL && value != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	if (self->style == NULL)
		follow (self);
	/* the first change since the last look: somebody else may have written the file in between */
	if (self->own && self->unwritten < 0.0)
	{
		g_autofree gchar *there = read_file (self);

		if (g_strcmp0 (there, self->file) != 0)
			read_again (self);
	}
	if (self->style == NULL || !editor_hair_set (self->style, key, value, error))
	{
		if (error != NULL && *error == NULL)
			g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "The hair styles of the engine are not there");
		return FALSE;
	}
	if (self->own)
	{
		self->unwritten = 0.0;
		g_free (self->label);
		self->label = g_strdup_printf ("%s of Hair %s", key, self->name);
	}
	else
	{
		g_ptr_array_add (self->changes, g_strdup (key));
		g_ptr_array_add (self->changes, g_strdup (value));
	}
	show_values (self);
	say_state (self);
	show_on_head (self);
	return TRUE;
}

gboolean
lrg_editor_hair_panel_make (LrgEditorHairPanel  *self,
                            const gchar         *title,
                            GError             **error)
{
	g_autoptr(LrgHairStyle) style = NULL;
	g_autofree gchar       *name = NULL, *from = NULL;

	g_return_val_if_fail (LRG_IS_EDITOR_HAIR_PANEL (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	follow (self);
	if (self->app == NULL || self->style == NULL || !write_now (self, error))
		return FALSE;
	from = self->own ? g_strdup (self->name) : g_strconcat ("style:", self->name, NULL);
	style = editor_hair_make (editor_of (self), self->project, title != NULL ? title : "", from, self->changes, &name, error);
	if (style == NULL)
		return FALSE;
	lrg_text_input_set_text (self->name_input, "");
	return lrg_editor_hair_panel_open_style (self, name, error);
}

gboolean
lrg_editor_hair_panel_use (LrgEditorHairPanel  *self,
                           GError             **error)
{
	g_autofree gchar *path = NULL, *name = NULL;

	g_return_val_if_fail (LRG_IS_EDITOR_HAIR_PANEL (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	follow (self);
	if (self->app == NULL || self->style == NULL || !write_now (self, error))
		return FALSE;
	if (!self->own && self->changes->len > 0)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED, "Make it your own first: what you changed is not written yet");
		return FALSE;
	}
	name = self->own ? g_strdup (self->name) : g_strconcat ("style:", self->name, NULL);
	if (!editor_hair_use (editor_of (self), self->project, NULL, name, &path, error))
		return FALSE;
	say (self, LRG_THEME_COLOR_SUCCESS, "%s wears it now", path);
	return TRUE;
}
