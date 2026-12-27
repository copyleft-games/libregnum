/* lrg-editor-power-panel.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorPowerPanel.
 *
 * What the panel knows is a look (lrg-editor-power.c): of a small copy of the level in
 * which a second has passed, made again when the level has been still for a moment, or
 * of the world that plays, four times a second.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#define LRG_EDITOR_PANEL_INTERNAL
#include "lrg-editor-power-panel.h"
#include "lrg-editor-app-private.h"
#include "lrg-editor-console-panel.h"
#include "lrg-editor-rows-private.h"
#include "../lrg-editor-power-private.h"
#include "../lrg-editor-server-params-private.h"
#include "../lrg-editor-server-power-private.h"
#include "../lrg-editor-server-private.h"
#include "../../electric/lrg-control-component.h"
#include "../../electric/lrg-electric-part.h"
#include "../../ui/lrg-combo-box.h"
#include "../../ui/lrg-custom-widget.h"
#include "../../ui/lrg-hbox.h"
#include "../../ui/lrg-label.h"
#include "../../ui/lrg-scroll-box.h"
#include "../../ui/lrg-vbox.h"

#define PANEL_KEY "lrg-editor-power-panel"
#define N_PAGES   5
#define N_COLORS  4
#define STILL_FOR (600000)       /* us without a change before the level is looked at again */
#define PATIENCE  (0.15)         /* s: a level that takes longer to read is only looked at when asked */
#define READ_US   (250000)       /* as often as anybody reads a number */
#define HISTORY   120u           /* readings: half a minute */
#define LABELS    48u            /* more readings than that hide the level */
#define REACH     (16.0f)        /* pixels from the middle of a part that still mean it */
#define PVC_HOT   (343.15)       /* K that PVC bears for ever, IEC 60364-5-52 */
#define USUAL     (16.0)         /* A of a circuit of sockets, when nobody says what will be on it */

static const gchar *const page_names[N_PAGES] = { "level", "circuit", "logic", "machines", "check" };
static const gchar *const page_labels[N_PAGES] = { "Level", "Circuit", "Logic", "Machines", "Check" };
static const gchar *const color_labels[N_COLORS] = { "Nothing", "Volts", "Amperes", "Heat" };
/* mm2; the first is chosen by what the cable leads to */
static const gdouble      sizes[] = { 0.0, 1.5, 2.5, 4.0, 6.0, 10.0, 16.0, 25.0, 35.0, 50.0, 70.0, 95.0, 120.0 };

struct _LrgEditorPowerPanel
{
	LrgContainer           parent_instance;

	LrgEditorApp          *app;          /* weak */
	LrgWorld3DRenderer    *runtime;      /* weak */
	gulong                 overlay_id;
	LrgDebugDraw          *draw;

	LrgEditorPowerPage     page;
	LrgEditorPowerOverlay  overlay;
	EditorPowerLook       *look;         /* NULL: nothing is known */
	gboolean               of_play;      /* it is of the world that plays */
	guint                  changed;      /* counts changes of the level */
	guint                  look_of;      /* the one it is of, 0 for none */
	gint64                 since;        /* us: when it changed last */
	gint64                 read_at;      /* us: when the playing world was read */
	gdouble                took;         /* s the last look took */
	gboolean               asked;        /* for a look, however long it takes */
	gboolean               filled;       /* the lists show the look */
	gchar                 *shown;        /* the node the meter is of */

	/* the meter */
	gfloat                 past[HISTORY];    /* W */
	guint                  n_past;

	/* the cable that is laid */
	gboolean               drawing;
	gchar                 *from;         /* the node it begins at, NULL for none */
	GArray                *via;          /* gfloat, 3 each */
	gfloat                 tip[3];       /* where the pointer is */
	gboolean               has_tip;

	/* widgets */
	LrgWidget             *top;
	LrgWidget             *note;
	LrgWidget             *page_chips[N_PAGES];
	LrgWidget             *scroll;
	LrgWidget             *pages[N_PAGES];
	LrgWidget             *summary;
	LrgWidget             *color_chips[N_COLORS];
	LrgWidget             *legend;
	LrgWidget             *draw_chip;
	LrgComboBox           *size;
	LrgComboBox           *cores;
	LrgWidget             *takers;
	LrgWidget             *meter;
	LrgWidget             *plot;
	LrgWidget             *parts;
	LrgWidget             *blocks;
	LrgWidget             *shafts;
	LrgWidget             *findings;
};

G_DEFINE_FINAL_TYPE (LrgEditorPowerPanel, lrg_editor_power_panel, LRG_TYPE_CONTAINER)

GType
lrg_editor_power_page_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_EDITOR_POWER_PAGE_LEVEL, "LRG_EDITOR_POWER_PAGE_LEVEL", "level" },
			{ LRG_EDITOR_POWER_PAGE_CIRCUIT, "LRG_EDITOR_POWER_PAGE_CIRCUIT", "circuit" },
			{ LRG_EDITOR_POWER_PAGE_LOGIC, "LRG_EDITOR_POWER_PAGE_LOGIC", "logic" },
			{ LRG_EDITOR_POWER_PAGE_MACHINES, "LRG_EDITOR_POWER_PAGE_MACHINES", "machines" },
			{ LRG_EDITOR_POWER_PAGE_CHECK, "LRG_EDITOR_POWER_PAGE_CHECK", "check" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgEditorPowerPage", values));
	}
	return (GType) type;
}

GType
lrg_editor_power_overlay_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_EDITOR_POWER_OVERLAY_NONE, "LRG_EDITOR_POWER_OVERLAY_NONE", "none" },
			{ LRG_EDITOR_POWER_OVERLAY_VOLTS, "LRG_EDITOR_POWER_OVERLAY_VOLTS", "volts" },
			{ LRG_EDITOR_POWER_OVERLAY_AMPS, "LRG_EDITOR_POWER_OVERLAY_AMPS", "amps" },
			{ LRG_EDITOR_POWER_OVERLAY_HEAT, "LRG_EDITOR_POWER_OVERLAY_HEAT", "heat" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgEditorPowerOverlay", values));
	}
	return (GType) type;
}

/* ==========================================================================
 * The level
 * ========================================================================== */

static LrgEditor *
editor_of (LrgEditorPowerPanel *self)
{
	return self->app != NULL ? self->app->editor : NULL;
}

static LrgWorld3D *
playing_world (LrgEditorPowerPanel *self)
{
	if (self->app == NULL || self->app->play == NULL || !lrg_editor_play_session_is_playing (self->app->play))
		return NULL;
	return lrg_editor_play_session_get_world3d (self->app->play);
}

static LrgNode *
selected_node (LrgEditorPowerPanel *self)
{
	return editor_of (self) != NULL ? lrg_editor_selection_get_primary (lrg_editor_get_selection (editor_of (self))) : NULL;
}

static void
queue_viewports (LrgEditorPowerPanel *self)
{
	guint i;

	if (self->app == NULL || self->app->viewport_split == NULL)
		return;
	for (i = 0; i < LRG_EDITOR_VIEW_MAX_VIEWPORTS; i++)
	{
		LrgEditorViewportPanel *vp = lrg_editor_viewport_split_get_panel (self->app->viewport_split, i);

		if (vp != NULL)
			lrg_editor_viewport_panel_queue_render (vp);
	}
}

static const EditorPowerPart *
selected_part (LrgEditorPowerPanel *self)
{
	LrgNode *node = selected_node (self);

	return node != NULL && self->look != NULL ? editor_power_look_find (self->look, lrg_node_get_guid (node)) : NULL;
}

/* The meter begins anew when it is held to something else. */
static void
remember (LrgEditorPowerPanel *self)
{
	const EditorPowerPart *part = selected_part (self);
	const gchar           *guid = part != NULL ? part->guid : NULL;

	if (g_strcmp0 (guid, self->shown) != 0)
	{
		g_free (self->shown);
		self->shown = g_strdup (guid);
		self->n_past = 0;
	}
	if (part == NULL || !self->of_play)
		return;
	if (self->n_past == HISTORY)
	{
		memmove (self->past, self->past + 1, (HISTORY - 1u) * sizeof (gfloat));
		self->n_past--;
	}
	self->past[self->n_past++] = (gfloat) part->now.watts;
}

static void
take_look (LrgEditorPowerPanel *self,
           EditorPowerLook     *look,
           gboolean             of_play)
{
	g_clear_pointer (&self->look, editor_power_look_free);
	self->look = look;
	if (of_play != self->of_play)
		self->n_past = 0;
	self->of_play = of_play;
	self->filled = FALSE;
	remember (self);
	queue_viewports (self);
}

static gboolean
look_now (LrgEditorPowerPanel  *self,
          GError              **error)
{
	const gint64     began = g_get_monotonic_time ();
	EditorPowerLook *look;

	self->look_of = self->changed;
	self->asked = FALSE;
	look = editor_power_look (editor_of (self), editor_app_base_dir (self->app), 1.0, error);
	self->took = (gdouble) (g_get_monotonic_time () - began) * 1e-6;
	take_look (self, look, FALSE);
	return look != NULL;
}

/* Swapped: the signals it hears have different arguments. */
static void
on_level_changed (LrgEditorPowerPanel *self)
{
	self->changed++;
	self->since = g_get_monotonic_time ();
}

/* Once a frame, whichever panel is shown. */
void
editor_power_panel_tick (LrgEditorApp *app)
{
	LrgEditorPowerPanel *self = lrg_editor_power_panel_find (app);
	const gint64         now = g_get_monotonic_time ();
	gboolean             wanted;
	LrgWorld3D          *world;

	if (self == NULL)
		return;
	if (lrg_editor_get_level (app->editor) == NULL)
	{
		if (self->look != NULL)
			take_look (self, NULL, FALSE);
		return;
	}
	wanted = self->asked || self->overlay != LRG_EDITOR_POWER_OVERLAY_NONE || editor_app_panel_is_shown (app, LRG_EDITOR_POWER_PANEL_ID);
	world = playing_world (self);
	if (world != NULL)
	{
		if (wanted && (!self->of_play || now - self->read_at >= READ_US))
		{
			self->read_at = now;
			self->asked = FALSE;
			take_look (self, editor_power_read (world, NULL), TRUE);
		}
		return;
	}
	if (self->of_play)
	{
		/* the play is over: what it left is not true any more */
		take_look (self, NULL, FALSE);
		self->look_of = 0;
	}
	/* one that could not be read is not read again before it changes */
	if (self->look_of == self->changed && !self->asked)
		return;
	if (wanted && (self->asked || (now - self->since >= STILL_FOR && self->took <= PATIENCE)))
	{
		g_autoptr(GError) error = NULL;
		const gboolean    asked = self->asked;

		if (!look_now (self, &error) && asked)
			editor_app_notify (app, EDITOR_NOTIFY_ERROR, "%s", error->message);
	}
}

/* ==========================================================================
 * Colours
 * ========================================================================== */

/* Blue, green, yellow, red. */
static GrlColor
ramp (gdouble t)
{
	static const guint8 stops[4][3] = { { 70, 130, 255 }, { 70, 210, 130 }, { 250, 200, 60 }, { 245, 65, 55 } };
	const gdouble       at = CLAMP (t, 0.0, 1.0) * 3.0;
	const guint         i = MIN ((guint) at, 2u);
	const gdouble       f = at - (gdouble) i;
	GrlColor            c;

	c.r = (guint8) (stops[i][0] + f * (stops[i + 1u][0] - stops[i][0]));
	c.g = (guint8) (stops[i][1] + f * (stops[i + 1u][1] - stops[i][1]));
	c.b = (guint8) (stops[i][2] + f * (stops[i + 1u][2] - stops[i][2]));
	c.a = 255;
	return c;
}

static GrlColor
gray (void)
{
	GrlColor c = { 130, 130, 140, 255 };

	return c;
}

/* There is current, and nothing says how much would be too much. */
static GrlColor
white (void)
{
	GrlColor c = { 225, 225, 235, 255 };

	return c;
}

/* What is left of a reckoning is nothing to anybody who reads it. */
static gdouble
tidy (gdouble v)
{
	return fabs (v) < 0.0005 ? 0.0 : v;
}

static gdouble
most_volts (EditorPowerLook *look)
{
	gdouble most = 1.0;
	guint   i;

	for (i = 0; i < look->parts->len; i++)
		most = MAX (most, g_array_index (look->parts, EditorPowerPart, i).now.volts);
	return most;
}

static GrlColor
color_of (LrgEditorPowerPanel   *self,
          const EditorPowerPart *part,
          gdouble                highest)
{
	switch (self->overlay)
	{
	case LRG_EDITOR_POWER_OVERLAY_VOLTS:
		return part->now.volts < 0.5 ? gray () : ramp (part->now.volts / highest);
	case LRG_EDITOR_POWER_OVERLAY_AMPS:
		return part->now.amps < 0.001 ? gray () : part->most > 0.0 ? ramp (part->now.amps / part->most) : white ();
	case LRG_EDITOR_POWER_OVERLAY_HEAT:
		return part->now.kelvin <= 0.0 ? gray () : ramp ((part->now.kelvin - 293.15) / (PVC_HOT - 293.15));
	default:
		return part->now.volts < 0.5 ? gray () : ramp (part->now.closed ? 0.33 : 0.66);
	}
}

/* The number that the overlay is about; FALSE when the part has none. */
static gboolean
reading_text (LrgEditorPowerPanel   *self,
              const EditorPowerPart *part,
              gchar                 *out,
              gsize                  size)
{
	switch (self->overlay)
	{
	case LRG_EDITOR_POWER_OVERLAY_VOLTS:
		g_snprintf (out, size, "%.3g V", tidy (part->now.volts));
		return part->now.volts >= 0.5;
	case LRG_EDITOR_POWER_OVERLAY_AMPS:
		g_snprintf (out, size, "%.3g A", tidy (part->now.amps));
		return part->now.amps >= 0.001;
	case LRG_EDITOR_POWER_OVERLAY_HEAT:
		g_snprintf (out, size, "%.0f °C", part->now.kelvin - 273.15);
		return part->now.kelvin > 0.0;
	default:
		return FALSE;
	}
}

/* ==========================================================================
 * The lists
 * ========================================================================== */

static const gchar *
kind_of (const EditorPowerPart *part)
{
	return sp_nick (LRG_TYPE_WIRING_KIND, (gint) part->is.kind);
}

static void
fill_meter (LrgEditorPowerPanel *self)
{
	const EditorPowerPart *part = selected_part (self);

	editor_rows_begin (self->meter);
	if (part != NULL)
	{
		EditorRow *row = editor_rows_add (self->meter, part->name, NULL, "%s%s", kind_of (part),
		                                  part->now.broken ? ", broken" : part->now.closed ? "" : ", open");

		row->dot = color_of (self, part, most_volts (self->look));
		(void) editor_rows_add (self->meter, "Voltage", NULL, "%.4g V", tidy (part->now.volts));
		row = editor_rows_add (self->meter, "Current", NULL, part->most > 0.0 ? "%.3g A of %.3g A" : "%.3g A", tidy (part->now.amps), part->most);
		if (part->most > 0.0)
			row->bar = (gfloat) (part->now.amps / part->most);
		(void) editor_rows_add (self->meter, "Power", NULL, "%.4g W", tidy (part->now.watts));
		if (part->now.kelvin > 0.0)
			(void) editor_rows_add (self->meter, "Temperature", NULL, "%.0f °C", part->now.kelvin - 273.15);
		if (part->is.kind == LRG_WIRING_KIND_BATTERY)
		{
			row = editor_rows_add (self->meter, "Charge", NULL, "%.0f %%", 100.0 * part->now.level);
			row->bar = (gfloat) part->now.level;
		}
		if (part->now.astray > 0.0)
			(void) editor_rows_add (self->meter, "Goes astray", NULL, "%.3g mA", 1000.0 * part->now.astray);
		if (part->from != NULL && *part->from != '\0')
			(void) editor_rows_add (self->meter, "Fed by", NULL, "%s", part->from);
		if (part->control != NULL && *part->control != '\0')
			(void) editor_rows_add (self->meter, "Switched by", NULL, "%s", part->control);
	}
	editor_rows_end (self->meter);
	lrg_widget_set_visible (self->plot, part != NULL && self->of_play);
}

static gint
thirstiest_first (gconstpointer a,
                  gconstpointer b)
{
	const EditorPowerPart *p = *(const EditorPowerPart *const *) a;
	const EditorPowerPart *q = *(const EditorPowerPart *const *) b;

	if (p->now.watts != q->now.watts)
		return p->now.watts > q->now.watts ? -1 : 1;
	return strcmp (p->name, q->name);
}

static gboolean
takes (const EditorPowerPart *part)
{
	return part->is.kind == LRG_WIRING_KIND_LAMP || part->is.kind == LRG_WIRING_KIND_LOAD || part->is.kind == LRG_WIRING_KIND_HEATER
	       || part->is.kind == LRG_WIRING_KIND_MOTOR;
}

static void
fill_lists (LrgEditorPowerPanel *self)
{
	EditorPowerLook     *look = self->look;
	g_autoptr(GPtrArray) takers = g_ptr_array_new ();
	g_autofree gchar    *summary = NULL;
	const gboolean       known = look != NULL;
	const gdouble        highest = known ? most_volts (look) : 1.0;
	guint                i;

	editor_rows_begin (self->parts);
	for (i = 0; known && i < look->parts->len; i++)
	{
		EditorPowerPart *part = &g_array_index (look->parts, EditorPowerPart, i);
		EditorRow       *row = editor_rows_add (self->parts, part->name, part->guid, "%.3g V  %.3g A", tidy (part->now.volts), tidy (part->now.amps));

		row->dot = color_of (self, part, highest);
		if (part->most > 0.0)
			row->bar = (gfloat) (part->now.amps / part->most);
		if (takes (part) && part->now.watts >= 0.05)
			g_ptr_array_add (takers, part);
	}
	editor_rows_end (self->parts);

	g_ptr_array_sort (takers, thirstiest_first);
	editor_rows_begin (self->takers);
	for (i = 0; i < takers->len && i < 12; i++)
	{
		const EditorPowerPart *part = g_ptr_array_index (takers, i);
		EditorRow             *row = editor_rows_add (self->takers, part->name, part->guid, "%.4g W", part->now.watts);

		row->dot = color_of (self, part, highest);
		row->bar = (gfloat) (part->now.watts / ((const EditorPowerPart *) g_ptr_array_index (takers, 0))->now.watts);
	}
	editor_rows_end (self->takers);

	editor_rows_begin (self->blocks);
	for (i = 0; known && i < look->blocks->len; i++)
	{
		const EditorPowerBlock *block = &g_array_index (look->blocks, EditorPowerBlock, i);
		EditorRow              *row = editor_rows_add (self->blocks, block->name, block->guid, "%s  %.4g", block->kind, block->value);

		row->dot = block->value >= 0.5 ? ramp (0.33) : gray ();
	}
	editor_rows_end (self->blocks);

	editor_rows_begin (self->shafts);
	for (i = 0; known && i < look->shafts->len; i++)
	{
		const EditorPowerShaft *shaft = &g_array_index (look->shafts, EditorPowerShaft, i);
		EditorRow              *row = editor_rows_add (self->shafts, shaft->name, shaft->guid, "%.0f rpm  %.3g Nm%s", shaft->now.speed * 30.0 / G_PI,
		                                               shaft->now.torque, shaft->now.slips ? "  slips" : "");

		row->dot = fabs (shaft->now.speed) > 0.01 ? ramp (shaft->now.slips ? 0.66 : 0.33) : gray ();
	}
	editor_rows_end (self->shafts);

	editor_rows_begin (self->findings);
	for (i = 0; known && i < look->findings->len; i++)
	{
		static const gdouble      hues[] = { 0.0, 0.66, 1.0 };
		const EditorPowerFinding *finding = &g_array_index (look->findings, EditorPowerFinding, i);

		editor_rows_add (self->findings, finding->text, finding->guid, "%s", "")->dot = ramp (hues[finding->weight]);
	}
	editor_rows_end (self->findings);

	if (!known)
		summary = g_strdup ("");
	else if (!look->has_electric && !look->has_machine)
		summary = g_strdup ("Nothing in this level needs electricity yet. Create > Electricity and Machines adds the first part.");
	else
		summary = g_strdup_printf ("%u parts take %.4g W. %.3g W become heat in cables.%s", look->parts->len, look->taken, look->lost,
		                           self->of_play ? "" : " This is one second after the level begins; play it to see the rest.");
	editor_note_set (self->summary, summary);
}

static void
sync_widgets (LrgEditorPowerPanel *self)
{
	static const gchar *const legends[N_COLORS] = {
		"", "From blue, no volts, to red, the most in this level. Gray has none.",
		"From blue, no current, to red, all that it bears. White has current and no limit is known, gray has none.", "From blue, 20 °C, to red, 70 °C, which is all that PVC bears."
	};
	gboolean behind;
	guint    i;

	if (self->scroll == NULL || self->app == NULL)
		return;
	for (i = 0; i < N_PAGES; i++)
	{
		editor_chip_set_checked (self->page_chips[i], (guint) self->page == i);
		lrg_widget_set_visible (self->pages[i], (guint) self->page == i);
	}
	for (i = 0; i < N_COLORS; i++)
		editor_chip_set_checked (self->color_chips[i], (guint) self->overlay == i);
	editor_note_set (self->legend, legends[self->overlay]);
	editor_chip_set_checked (self->draw_chip, self->drawing);
	behind = !self->of_play && lrg_editor_get_level (editor_of (self)) != NULL && self->look_of != self->changed;
	editor_note_set (self->note, self->drawing
	                             ? self->from == NULL ? "Click the part the cable begins at. Escape ends."
	                                                  : "Click where it goes by, then the part it leads to. Backspace takes a point back."
	                             : behind && self->took > PATIENCE ? "The level has changed. It takes long to read, so it is read when asked: Check" : "");
	if (!self->filled)
	{
		self->filled = TRUE;
		fill_lists (self);
	}
	if (g_strcmp0 (self->shown, selected_part (self) != NULL ? selected_part (self)->guid : NULL) != 0)
		remember (self);
	fill_meter (self);
}

/* ==========================================================================
 * The curve of the meter
 * ========================================================================== */

static void
plot_measure (LrgCustomWidget     *widget,
              gfloat               avail_width,
              gfloat               avail_height,
              LrgCustomWidgetSize *size,
              gpointer             user_data)
{
	size->width = 160.0f;
	size->height = 72.0f;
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
	LrgEditorPowerPanel *self = user_data;
	LrgTheme            *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	const gfloat         fs = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL);
	GrlColor             track = *lrg_theme_get_color (theme, LRG_THEME_COLOR_TRACK);
	g_autofree gchar    *text = NULL;
	gfloat               most = 1.0f;
	guint                i;

	track.a = (guint8) (track.a / 2);
	lrg_paint_list_rect (list, x, y, width, height, lrg_theme_get_metric (theme, LRG_THEME_METRIC_CORNER_RADIUS), &track);
	for (i = 0; i < self->n_past; i++)
		most = MAX (most, self->past[i]);
	for (i = 1; i < self->n_past; i++)
		lrg_paint_list_line (list, x + 4.0f + (width - 8.0f) * (gfloat) (i - 1u) / (gfloat) (HISTORY - 1u),
		                     y + height - 4.0f - (height - 12.0f - fs) * self->past[i - 1u] / most,
		                     x + 4.0f + (width - 8.0f) * (gfloat) i / (gfloat) (HISTORY - 1u),
		                     y + height - 4.0f - (height - 12.0f - fs) * self->past[i] / most, 1.5f, lrg_theme_get_color (theme, LRG_THEME_COLOR_ACCENT));
	text = g_strdup_printf ("Power, half a minute, up to %.3g W", most);
	lrg_paint_list_text (list, lrg_theme_get_ui_font (theme), text, x + 6.0f, y + 3.0f, fs, 0.0f, lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT_MUTED));
}

/* ==========================================================================
 * In the viewports
 * ========================================================================== */

static GrlVector3
vec (const gfloat *at)
{
	GrlVector3 v;

	v.x = at[0];
	v.y = at[1];
	v.z = at[2];
	return v;
}

guint
lrg_editor_power_panel_record_overlay (LrgEditorPowerPanel *self,
                                       LrgDebugDraw        *draw)
{
	gdouble highest;
	guint   i;
	guint   k;

	g_return_val_if_fail (LRG_IS_EDITOR_POWER_PANEL (self), 0);
	g_return_val_if_fail (LRG_IS_DEBUG_DRAW (draw), 0);

	lrg_debug_draw_clear (draw);
	if (self->overlay == LRG_EDITOR_POWER_OVERLAY_NONE || self->look == NULL)
		return 0;
	highest = most_volts (self->look);
	lrg_debug_draw_push (draw);
	/* cables are in walls */
	lrg_debug_draw_set_depth_test (draw, FALSE);
	lrg_debug_draw_set_thickness (draw, 3.0f);
	for (i = 0; i < self->look->parts->len; i++)
	{
		const EditorPowerPart *part = &g_array_index (self->look->parts, EditorPowerPart, i);
		const GrlColor         color = color_of (self, part, highest);
		GrlVector3             a = vec (part->at);

		for (k = 0; k + 1u < part->n_way; k++)
		{
			GrlVector3 b;

			a = vec (part->way[k]);
			b = vec (part->way[k + 1u]);
			lrg_debug_draw_line (draw, &a, &b, &color, 0.0f);
		}
		if (part->n_way == 0 && *part->guid != '\0')
			lrg_debug_draw_sphere (draw, &a, 0.06f, &color, 0.0f);
	}
	lrg_debug_draw_pop (draw);
	return lrg_debug_draw_get_count (draw);
}

static void
on_runtime_draw_overlay (GObject  *runtime,
                         gpointer  view,
                         gpointer  user_data)
{
	LrgEditorPowerPanel *self = LRG_EDITOR_POWER_PANEL (user_data);

	if (self->overlay == LRG_EDITOR_POWER_OVERLAY_NONE)
		return;
	if (lrg_editor_power_panel_record_overlay (self, self->draw) > 0)
		lrg_debug_draw_draw_3d (self->draw);
	lrg_debug_draw_end_frame (self->draw);
}

/* @taken: the places of those before, 4 numbers each; one that would cover them is left
 * out.  Returns whether it was painted. */
static gboolean
paint_reading (LrgPaintList        *list,
               LrgTheme            *theme,
               const gchar         *text,
               const GrlColor      *color,
               gfloat               x,
               gfloat               y,
               GArray              *taken)
{
	GrlFont     *font = lrg_theme_get_ui_font (theme);
	const gfloat fs = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL);
	GrlColor     back = { 0, 0, 0, 190 };
	GrlColor     ink = *color;
	gfloat       w = 0.0f;
	gfloat       h = 0.0f;
	gfloat       place[4];
	guint        i;

	lrg_paint_measure_text (font, text, fs, 0.0f, &w, &h);
	x = roundf (x - 0.5f * w);
	y = roundf (y - fs - 12.0f);
	place[0] = x - 5.0f;
	place[1] = y - 2.0f;
	place[2] = w + 10.0f;
	place[3] = fs + 6.0f;
	for (i = 0; taken != NULL && i < taken->len; i += 4)
	{
		const gfloat *other = &g_array_index (taken, gfloat, i);

		if (place[0] < other[0] + other[2] && other[0] < place[0] + place[2] && place[1] < other[1] + other[3] && other[1] < place[1] + place[3])
			return FALSE;
	}
	if (taken != NULL)
		g_array_append_vals (taken, place, 4);
	/* pure blue is hard to read on black */
	ink.r = (guint8) ((ink.r + 255) / 2);
	ink.g = (guint8) ((ink.g + 255) / 2);
	ink.b = (guint8) ((ink.b + 255) / 2);
	lrg_paint_list_rect (list, place[0], place[1], place[2], place[3], 4.0f, &back);
	lrg_paint_list_text (list, font, text, x, y, fs, 0.0f, &ink);
	return TRUE;
}

/* The points of the cable that is laid: where it begins, goes by, and the pointer. */
static guint
cable_points (LrgEditorPowerPanel *self,
              GArray              *out,
              gboolean             with_tip)
{
	LrgNode *from = self->from != NULL ? lrg_editor_find_node (editor_of (self), self->from) : NULL;
	gfloat   at[3];

	if (from == NULL)
		return 0;
	lrg_editor_node_get_world_position (from, at);
	g_array_append_vals (out, at, 3);
	g_array_append_vals (out, self->via->data, self->via->len);
	if (with_tip && self->has_tip)
		g_array_append_vals (out, self->tip, 3);
	return out->len / 3u;
}

static gdouble
length_of (GArray *points)
{
	const gfloat *p = (const gfloat *) points->data;
	gdouble       length = 0.0;
	guint         i;

	for (i = 3; i + 2u < points->len; i += 3)
		length += sqrt ((p[i] - p[i - 3u]) * (p[i] - p[i - 3u]) + (p[i + 1u] - p[i - 2u]) * (p[i + 1u] - p[i - 2u])
		                + (p[i + 2u] - p[i - 1u]) * (p[i + 2u] - p[i - 1u]));
	return length;
}

guint
lrg_editor_power_panel_paint (LrgEditorPowerPanel *self,
                              LrgPaintList        *list,
                              LrgTheme            *theme,
                              const LrgEditorView *view,
                              gfloat               ox,
                              gfloat               oy,
                              gfloat               scale)
{
	const EditorPowerPart *chosen;
	g_autoptr(GArray)      points = NULL;
	g_autoptr(GArray)      taken = g_array_new (FALSE, FALSE, sizeof (gfloat));
	guint                  count;
	guint                  n = 0;
	guint                  i;

	g_return_val_if_fail (LRG_IS_EDITOR_POWER_PANEL (self), 0);
	g_return_val_if_fail (list != NULL && theme != NULL && view != NULL, 0);

	chosen = selected_part (self);
	count = self->overlay != LRG_EDITOR_POWER_OVERLAY_NONE && self->look != NULL ? self->look->parts->len : 0;
	/* what is selected first, for it is always to be read */
	for (i = 0; i <= count; i++)
	{
		const EditorPowerPart *part = i == 0 ? chosen : &g_array_index (self->look->parts, EditorPowerPart, i - 1u);
		GrlColor               ink;
		gchar                  text[48];
		gfloat                 x;
		gfloat                 y;

		/* what is in a box from a file is told by the box */
		if (count == 0 || part == NULL || (i > 0 && (part == chosen || count > LABELS)) || *part->guid == '\0'
		    || !reading_text (self, part, text, sizeof text)
		    || !lrg_editor_view_project (view, part->n_way > 1u ? part->way[part->n_way / 2u] : part->at, &x, &y, NULL))
			continue;
		ink = color_of (self, part, most_volts (self->look));
		if (paint_reading (list, theme, text, &ink, ox + x * scale, oy + y * scale, taken))
			n++;
	}

	points = g_array_new (FALSE, FALSE, sizeof (gfloat));
	if (self->drawing && cable_points (self, points, TRUE) > 0)
	{
		const GrlColor *accent = lrg_theme_get_color (theme, LRG_THEME_COLOR_ACCENT);
		gfloat          last[2] = { 0.0f, 0.0f };
		gboolean        had = FALSE;
		gfloat          x;
		gfloat          y;

		for (i = 0; i < points->len; i += 3)
		{
			const gboolean seen = lrg_editor_view_project (view, &g_array_index (points, gfloat, i), &x, &y, NULL);

			x = ox + x * scale;
			y = oy + y * scale;
			if (seen && had)
				lrg_paint_list_line (list, last[0], last[1], x, y, 2.5f, accent);
			if (seen)
				lrg_paint_list_circle (list, x, y, 4.0f, accent);
			had = seen;
			last[0] = x;
			last[1] = y;
		}
		if (had && points->len > 3)
		{
			g_autofree gchar *text = g_strdup_printf ("%.1f m", length_of (points));

			(void) paint_reading (list, theme, text, accent, last[0], last[1], NULL);
		}
	}
	return n;
}

/* ==========================================================================
 * Laying cables
 * ========================================================================== */

typedef struct
{
	const LrgEditorView *view;
	gfloat               x;
	gfloat               y;
	gfloat               best;
	LrgNode             *node;
} Near;

static gboolean
nearer (LrgNode  *node,
        gpointer  data)
{
	Near   *near = data;
	gfloat  at[3];
	gfloat  x;
	gfloat  y;
	gfloat  d;

	if (!editor_power_is_joinable (node))
		return TRUE;
	lrg_editor_node_get_world_position (node, at);
	if (!lrg_editor_view_project (near->view, at, &x, &y, NULL))
		return TRUE;
	d = hypotf (x - near->x, y - near->y);
	if (d < near->best)
	{
		near->best = d;
		near->node = node;
	}
	return TRUE;
}

/* The part under the pointer.  Parts are small, may have no body, and are often
 * inside of something, so the nearest middle counts first. */
static LrgNode *
part_at (LrgEditorPowerPanel *self,
         const LrgEditorView *view,
         gfloat               x,
         gfloat               y,
         gfloat              *out_at,
         gboolean            *out_hit)
{
	LrgLevel *level = lrg_editor_get_level (editor_of (self));
	Near      near = { view, x, y, REACH, NULL };
	LrgNode  *node;
	gfloat    origin[3];
	gfloat    direction[3];
	gfloat    distance = 0.0f;
	guint     k;

	lrg_editor_view_get_ray (view, x, y, origin, direction);
	node = lrg_editor_pick (level, origin, direction, TRUE, &distance);
	*out_hit = node != NULL;
	if (node == NULL && direction[1] < -1e-3f && origin[1] > 0.0f)
	{
		/* the ground */
		distance = -origin[1] / direction[1];
		*out_hit = distance < 1000.0f;
	}
	for (k = 0; k < 3; k++)
		out_at[k] = origin[k] + distance * direction[k];
	lrg_node_foreach (lrg_level_get_root (level), nearer, &near);
	if (near.node != NULL)
		return near.node;
	return node != NULL && editor_power_is_joinable (node) ? node : NULL;
}

static void
drop_cable (LrgEditorPowerPanel *self)
{
	g_clear_pointer (&self->from, g_free);
	g_array_set_size (self->via, 0);
	self->has_tip = FALSE;
	queue_viewports (self);
}

/* The amperes and volts that a part will take, as far as it says so itself. */
static gdouble
load_of (LrgNode *node,
         gdouble *volts)
{
	static const gchar *const takers[] = { "appliance3d", "motor3d" };
	guint                     i;

	*volts = 230.0;
	for (i = 0; i < G_N_ELEMENTS (takers); i++)
	{
		LrgComponentDesc *desc = lrg_node_find_component (node, takers[i]);

		if (desc == NULL)
			continue;
		*volts = MAX (editor_air_number (desc, "volts"), 1.0);
		return MAX (editor_air_number (desc, "watts") / *volts, 0.01);
	}
	return USUAL;
}

static void
lay_cable (LrgEditorPowerPanel *self,
           LrgNode             *to)
{
	EditorPowerCable  cable = { 2.5, 3, NULL, NULL, 0 };
	LrgNode          *from = lrg_editor_find_node (editor_of (self), self->from);
	LrgNode          *made;
	g_autoptr(GArray) points = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GError) error = NULL;
	const gint        size = lrg_combo_box_get_selected (self->size);
	gfloat            at[3];

	if (from == NULL)
	{
		drop_cable (self);
		return;
	}
	(void) cable_points (self, points, FALSE);
	lrg_editor_node_get_world_position (to, at);
	g_array_append_vals (points, at, 3);
	if (size > 0 && size < (gint) G_N_ELEMENTS (sizes))
		cable.area = sizes[size];
	else
	{
		gdouble       volts;
		gdouble       bears;
		gdouble       loses;
		const gdouble amps = load_of (to, &volts);

		cable.area = editor_power_choose_cable (amps, volts, length_of (points), 0.05, 1.0, &bears, &loses);
		if (cable.area == 0.0)
		{
			/* the thickest there is; Check says the rest */
			cable.area = 300.0;
			editor_app_notify (self->app, EDITOR_NOTIFY_WARNING, "No usual cable does for %.3g A over %.0f m", amps, length_of (points));
		}
	}
	cable.cores = CLAMP (lrg_combo_box_get_selected (self->cores), 0, 2) + 1;
	cable.via = (const gfloat *) self->via->data;
	cable.n_via = self->via->len / 3u;
	made = editor_power_connect (editor_of (self), from, to, &cable, &error);
	if (made == NULL)
	{
		editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "%s", error->message);
		return;
	}
	lrg_editor_select (editor_of (self), made, FALSE);
	editor_app_set_status (self->app, "A cable of %g mm² from %s to %s, %.1f m", cable.area, lrg_node_get_name (from), lrg_node_get_name (to),
	                       length_of (points));
	drop_cable (self);
}

gboolean
lrg_editor_power_panel_get_drawing (LrgEditorPowerPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_POWER_PANEL (self), FALSE);
	return self->drawing;
}

void
lrg_editor_power_panel_set_drawing (LrgEditorPowerPanel *self,
                                    gboolean             drawing)
{
	g_return_if_fail (LRG_IS_EDITOR_POWER_PANEL (self));

	self->drawing = drawing ? TRUE : FALSE;
	drop_cable (self);
}

gboolean
lrg_editor_power_panel_handle_press (LrgEditorPowerPanel *self,
                                     const LrgEditorView *view,
                                     gint                 button,
                                     gfloat               x,
                                     gfloat               y)
{
	LrgNode  *node;
	gfloat    at[3];
	gboolean  hit;

	g_return_val_if_fail (LRG_IS_EDITOR_POWER_PANEL (self), FALSE);
	g_return_val_if_fail (view != NULL, FALSE);

	if (!self->drawing || button != (gint) GRL_MOUSE_BUTTON_LEFT || self->app == NULL || lrg_editor_get_level (editor_of (self)) == NULL)
		return FALSE;
	node = part_at (self, view, x, y, at, &hit);
	if (self->from != NULL && lrg_editor_find_node (editor_of (self), self->from) == NULL)
		drop_cable (self);
	if (self->from == NULL)
	{
		if (node != NULL)
			self->from = g_strdup (lrg_node_get_guid (node));
		else
			editor_app_set_status (self->app, "%s", "A cable begins at a socket, a breaker, a source or another part of a circuit");
	}
	else if (node != NULL && g_strcmp0 (lrg_node_get_guid (node), self->from) != 0)
		lay_cable (self, node);
	else if (node == NULL && hit && self->via->len / 3u + 2u < EDITOR_POWER_WAY)
		g_array_append_vals (self->via, at, 3);
	else if (node == NULL && hit)
		editor_app_set_status (self->app, "A cable goes by %u points at most", EDITOR_POWER_WAY - 2u);
	queue_viewports (self);
	return TRUE;
}

gboolean
lrg_editor_power_panel_handle_motion (LrgEditorPowerPanel *self,
                                      const LrgEditorView *view,
                                      gfloat               x,
                                      gfloat               y)
{
	LrgNode *node;

	g_return_val_if_fail (LRG_IS_EDITOR_POWER_PANEL (self), FALSE);
	g_return_val_if_fail (view != NULL, FALSE);

	if (!self->drawing || self->from == NULL || self->app == NULL || lrg_editor_get_level (editor_of (self)) == NULL)
		return FALSE;
	node = part_at (self, view, x, y, self->tip, &self->has_tip);
	if (node != NULL)
	{
		/* it jumps to what it would end at */
		lrg_editor_node_get_world_position (node, self->tip);
		self->has_tip = TRUE;
	}
	return TRUE;
}

gboolean
lrg_editor_power_panel_handle_key (LrgEditorPowerPanel *self,
                                   GrlKey               key)
{
	g_return_val_if_fail (LRG_IS_EDITOR_POWER_PANEL (self), FALSE);

	if (!self->drawing || (key != GRL_KEY_ESCAPE && key != GRL_KEY_BACKSPACE))
		return FALSE;
	if (key == GRL_KEY_BACKSPACE && self->via->len >= 3)
	{
		g_array_set_size (self->via, self->via->len - 3u);
		queue_viewports (self);
	}
	else if (self->from != NULL)
		drop_cable (self);
	else if (key == GRL_KEY_ESCAPE)
		lrg_editor_power_panel_set_drawing (self, FALSE);
	return TRUE;
}

/* ==========================================================================
 * Pages, colours, actions
 * ========================================================================== */

LrgEditorPowerPage
lrg_editor_power_panel_get_page (LrgEditorPowerPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_POWER_PANEL (self), LRG_EDITOR_POWER_PAGE_LEVEL);
	return self->page;
}

void
lrg_editor_power_panel_set_page (LrgEditorPowerPanel *self,
                                 LrgEditorPowerPage   page)
{
	g_return_if_fail (LRG_IS_EDITOR_POWER_PANEL (self));
	g_return_if_fail ((guint) page < N_PAGES);

	self->page = page;
	sync_widgets (self);
}

LrgEditorPowerOverlay
lrg_editor_power_panel_get_overlay (LrgEditorPowerPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_POWER_PANEL (self), LRG_EDITOR_POWER_OVERLAY_NONE);
	return self->overlay;
}

void
lrg_editor_power_panel_set_overlay (LrgEditorPowerPanel   *self,
                                    LrgEditorPowerOverlay  overlay)
{
	g_return_if_fail (LRG_IS_EDITOR_POWER_PANEL (self));
	g_return_if_fail ((guint) overlay < N_COLORS);

	self->overlay = overlay;
	/* the dots of the lists have its colours */
	self->filled = FALSE;
	sync_widgets (self);
	queue_viewports (self);
}

static void
on_page (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorPowerPanel *self = user_data;
	guint                i;

	for (i = 0; i < N_PAGES; i++)
		if (self->page_chips[i] == chip)
			lrg_editor_power_panel_set_page (self, (LrgEditorPowerPage) i);
}

static void
on_color (LrgWidget *chip,
          gpointer   user_data)
{
	LrgEditorPowerPanel *self = user_data;
	guint                i;

	for (i = 0; i < N_COLORS; i++)
		if (self->color_chips[i] == chip)
			lrg_editor_power_panel_set_overlay (self, (LrgEditorPowerOverlay) i);
}

static void
on_draw (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorPowerPanel *self = user_data;

	lrg_editor_power_panel_set_drawing (self, !self->drawing);
	sync_widgets (self);
}

static void
on_check (LrgWidget *chip,
          gpointer   user_data)
{
	((LrgEditorPowerPanel *) user_data)->asked = TRUE;
	lrg_editor_power_panel_set_page (user_data, LRG_EDITOR_POWER_PAGE_CHECK);
}

static void
a_show (gpointer data)
{
	LrgEditorPowerPanel *self = data;

	if (self->app != NULL)
		editor_app_show_panel (self->app, LRG_EDITOR_POWER_PANEL_ID);
}

static void
a_check (gpointer data)
{
	a_show (data);
	on_check (NULL, data);
}

static void
a_draw (gpointer data)
{
	a_show (data);
	on_draw (NULL, data);
}

static gboolean
draw_checked (gpointer data)
{
	return ((LrgEditorPowerPanel *) data)->drawing;
}

typedef struct
{
	LrgEditorPowerPanel   *panel;
	LrgEditorPowerOverlay  overlay;
} Toggle;

static void
a_overlay (gpointer data)
{
	Toggle *t = data;

	lrg_editor_power_panel_set_overlay (t->panel, t->panel->overlay == t->overlay ? LRG_EDITOR_POWER_OVERLAY_NONE : t->overlay);
}

static gboolean
overlay_checked (gpointer data)
{
	return ((Toggle *) data)->panel->overlay == ((Toggle *) data)->overlay;
}

/* ==========================================================================
 * Methods
 * ========================================================================== */

static LrgEditorPowerPanel *
panel_of (gpointer   user_data,
          GError   **error)
{
	LrgEditorPowerPanel *self = lrg_editor_power_panel_find (LRG_EDITOR_APP (user_data));

	if (self == NULL)
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "No Power panel");
	return self;
}

static LrgNode *
node_of (LrgEditorPowerPanel  *self,
         JsonObject           *params,
         GError              **error)
{
	const gchar *ref;
	LrgNode     *node;

	if (!sp_str (params, "node", TRUE, &ref, error))
		return NULL;
	node = lrg_editor_find_node (editor_of (self), ref);
	if (node == NULL)
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No node '%s'", ref);
	return node;
}

/* power.show {page?, overlay?, draw_cable?} */
static JsonNode *
m_show (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorPowerPanel *self = panel_of (user_data, error);
	gint                 page = self != NULL ? (gint) self->page : 0;
	gint                 overlay = self != NULL ? (gint) self->overlay : 0;
	gboolean             drawing = self != NULL && self->drawing;
	JsonObject          *o;

	if (self == NULL || !sp_enum (params, "page", LRG_TYPE_EDITOR_POWER_PAGE, &page, error)
	    || !sp_enum (params, "overlay", LRG_TYPE_EDITOR_POWER_OVERLAY, &overlay, error) || !sp_bool (params, "draw_cable", &drawing, error))
		return NULL;
	if (drawing != self->drawing)
		lrg_editor_power_panel_set_drawing (self, drawing);
	lrg_editor_power_panel_set_page (self, (LrgEditorPowerPage) page);
	lrg_editor_power_panel_set_overlay (self, (LrgEditorPowerOverlay) overlay);
	editor_app_show_panel (LRG_EDITOR_APP (user_data), LRG_EDITOR_POWER_PANEL_ID);
	/* what is shown next is true */
	self->asked = TRUE;
	o = json_object_new ();
	json_object_set_string_member (o, "page", page_names[self->page]);
	json_object_set_string_member (o, "overlay", sp_nick (LRG_TYPE_EDITOR_POWER_OVERLAY, (gint) self->overlay));
	json_object_set_boolean_member (o, "draw_cable", self->drawing);
	return sp_node (o);
}

/* power.read {node}: a meter at one part, in the playing level or a second after its beginning */
static JsonNode *
m_read (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorPowerPanel        *self = panel_of (user_data, error);
	LrgNode                    *node = self != NULL ? node_of (self, params, error) : NULL;
	g_autoptr(EditorPowerLook)  look = NULL;
	g_autoptr(GError)           local = NULL;
	const EditorPowerPart      *part;
	JsonObject                 *o;

	if (node == NULL)
		return NULL;
	if (playing_world (self) != NULL)
		look = editor_power_read (playing_world (self), NULL);
	else
		look = editor_power_look (editor_of (self), editor_app_base_dir (self->app), 1.0, &local);
	if (look == NULL)
		return sp_fail (error, local);
	part = editor_power_look_find (look, lrg_node_get_guid (node));
	if (part == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "'%s' is no part of a circuit", lrg_node_get_name (node));
		return NULL;
	}
	o = editor_power_part_to_json (part);
	json_object_set_boolean_member (o, "playing", playing_world (self) != NULL);
	return sp_node (o);
}

/* The component of an entity that can be switched. */
static LrgComponent *
switched_in (LrgWorld3D  *world,
             const gchar *guid)
{
	const GType          types[2] = { LRG_TYPE_ELECTRIC_PART_COMPONENT, LRG_TYPE_CONTROL_COMPONENT };
	guint                t;
	guint                i;

	for (t = 0; t < 2; t++)
	{
		g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, types[t]);

		for (i = 0; i < all->len; i++)
		{
			LrgEntity3D *entity = lrg_component_get_entity (g_ptr_array_index (all, i));

			if (entity != NULL && g_strcmp0 (lrg_entity3d_get_guid (entity), guid) == 0)
				return g_ptr_array_index (all, i);
		}
	}
	return NULL;
}

/* In the level: "closed" of a part, "value" of a control block that is an input. */
static gboolean
switch_level (LrgEditorPowerPanel *self,
              LrgNode             *node,
              gboolean             closed)
{
	GPtrArray *components = lrg_node_get_components (node);
	guint      i;

	for (i = 0; i < components->len; i++)
	{
		LrgComponentDesc *desc = g_ptr_array_index (components, i);
		const gchar      *type = lrg_component_desc_get_type_name (desc);
		const gboolean    block = g_strcmp0 (type, "control3d") == 0;
		g_auto(GValue)    value = G_VALUE_INIT;

		if (block ? strcmp (editor_air_word (desc, "kind", "input"), "input") != 0
		          : g_strcmp0 (type, "switch3d") != 0 && g_strcmp0 (type, "breaker3d") != 0 && g_strcmp0 (type, "appliance3d") != 0)
			continue;
		if (block)
		{
			g_value_init (&value, G_TYPE_DOUBLE);
			g_value_set_double (&value, closed ? 1.0 : 0.0);
		}
		else
		{
			g_value_init (&value, G_TYPE_BOOLEAN);
			g_value_set_boolean (&value, closed);
		}
		(void) lrg_editor_set_component_value (editor_of (self), node, i, block ? "value" : "closed", &value, FALSE);
		return TRUE;
	}
	return FALSE;
}

/* power.switch {node, closed} */
static JsonNode *
m_switch (LrgEditorServer  *server,
          JsonObject       *params,
          gpointer          user_data,
          GError          **error)
{
	LrgEditorPowerPanel *self = panel_of (user_data, error);
	LrgNode             *node = self != NULL ? node_of (self, params, error) : NULL;
	LrgWorld3D          *world;
	gboolean             closed = FALSE;
	gboolean             done;
	JsonObject          *o;

	if (node == NULL)
		return NULL;
	if (!sp_has (params, "closed"))
	{
		sp_bad (error, "closed", "true or false");
		return NULL;
	}
	if (!sp_bool (params, "closed", &closed, error))
		return NULL;
	world = playing_world (self);
	if (world != NULL)
	{
		LrgComponent *component = switched_in (world, lrg_node_get_guid (node));

		done = LRG_IS_CONTROL_COMPONENT (component) ? lrg_control_component_set (LRG_CONTROL_COMPONENT (component), closed ? 1.0 : 0.0)
		       : component != NULL && lrg_electric_part_component_set_closed (LRG_ELECTRIC_PART_COMPONENT (component), closed);
	}
	else
		done = switch_level (self, node, closed);
	if (!done)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "'%s' cannot be switched", lrg_node_get_name (node));
		return NULL;
	}
	o = json_object_new ();
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_boolean_member (o, "closed", closed);
	json_object_set_boolean_member (o, "playing", world != NULL);
	return sp_node (o);
}

/* ==========================================================================
 * Widget
 * ========================================================================== */

static gboolean
lrg_editor_power_panel_step (LrgWidget *widget,
                             gfloat     delta_time)
{
	LrgEditorPowerPanel *self = LRG_EDITOR_POWER_PANEL (widget);
	LrgWidgetClass      *parent = LRG_WIDGET_CLASS (lrg_editor_power_panel_parent_class);
	const gboolean       busy = parent->step != NULL && parent->step (widget, delta_time);

	sync_widgets (self);
	return busy || playing_world (self) != NULL;
}

static void
lrg_editor_power_panel_layout_children (LrgContainer *container)
{
	LrgEditorPowerPanel *self = LRG_EDITOR_POWER_PANEL (container);

	if (self->scroll != NULL)
		editor_panel_place_column (container, self->top, self->scroll, NULL);
}

static void
lrg_editor_power_panel_dispose (GObject *object)
{
	LrgEditorPowerPanel *self = LRG_EDITOR_POWER_PANEL (object);

	if (self->app != NULL && g_object_get_data (G_OBJECT (self->app), PANEL_KEY) == self)
		g_object_set_data (G_OBJECT (self->app), PANEL_KEY, NULL);
	if (self->runtime != NULL && self->overlay_id != 0)
		g_signal_handler_disconnect (self->runtime, self->overlay_id);
	self->overlay_id = 0;
	g_clear_weak_pointer (&self->runtime);
	g_clear_weak_pointer (&self->app);
	g_clear_object (&self->draw);
	g_clear_pointer (&self->look, editor_power_look_free);
	self->scroll = NULL;
	G_OBJECT_CLASS (lrg_editor_power_panel_parent_class)->dispose (object);
}

static void
lrg_editor_power_panel_finalize (GObject *object)
{
	LrgEditorPowerPanel *self = LRG_EDITOR_POWER_PANEL (object);

	g_free (self->shown);
	g_free (self->from);
	g_array_unref (self->via);
	G_OBJECT_CLASS (lrg_editor_power_panel_parent_class)->finalize (object);
}

static void
lrg_editor_power_panel_class_init (LrgEditorPowerPanelClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_editor_power_panel_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_editor_power_panel_finalize;
	LRG_WIDGET_CLASS (klass)->step = lrg_editor_power_panel_step;
	LRG_CONTAINER_CLASS (klass)->layout_children = lrg_editor_power_panel_layout_children;
}

static void
lrg_editor_power_panel_init (LrgEditorPowerPanel *self)
{
	self->draw = lrg_debug_draw_new ();
	self->via = g_array_new (FALSE, FALSE, sizeof (gfloat));
	self->changed = 1;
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
new_row (gpointer     box,
         const gchar *text)
{
	LrgWidget *row = LRG_WIDGET (lrg_hbox_new ());

	lrg_container_set_spacing (LRG_CONTAINER (row), text != NULL ? 6.0f : 2.0f);
	add_to (box, row);
	if (text != NULL)
	{
		LrgWidget *l = add_to (row, lrg_label_new (text));

		lrg_widget_set_valign (l, LRG_ALIGN_CENTER);
		lrg_widget_set_min_size (l, 74.0f, 0.0f);
	}
	return row;
}

static gpointer
fill (gpointer     row,
      gpointer     widget,
      const gchar *name)
{
	lrg_widget_set_name (LRG_WIDGET (widget), name);
	lrg_widget_set_fill_weight (LRG_WIDGET (widget), 1.0f);
	return add_to (row, widget);
}

static void
build_pages (LrgEditorPowerPanel *self,
             gpointer             content)
{
	static const LrgCustomWidgetFuncs plot_funcs = { plot_measure, plot_paint, NULL, NULL, { NULL } };
	static const gchar *const         core_names[] = { "1: a line", "2: line and neutral", "3: line, neutral and earth" };
	LrgWidget                        *row;
	guint                             i;

	for (i = 0; i < N_PAGES; i++)
	{
		self->pages[i] = add_to (content, lrg_vbox_new ());
		lrg_container_set_spacing (LRG_CONTAINER (self->pages[i]), 6.0f);
	}

	/* the level */
	self->summary = add_to (self->pages[0], editor_note_new ("power-summary", ""));
	(void) add_to (self->pages[0], editor_note_new ("power-colors-title", "The viewport shows"));
	row = new_row (self->pages[0], NULL);
	for (i = 0; i < N_COLORS; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("power-color-%u", i);

		self->color_chips[i] = add_to (row, editor_chip_new (name, LRG_ICON_NONE, color_labels[i], on_color, self));
	}
	self->legend = add_to (self->pages[0], editor_note_new ("power-legend", ""));
	row = new_row (self->pages[0], NULL);
	self->draw_chip = add_to (row, editor_chip_new ("power-draw", LRG_ICON_EDIT, "Draw Cable", on_draw, self));
	row = new_row (self->pages[0], "Size");
	self->size = fill (row, lrg_combo_box_new (), "power-size");
	lrg_combo_box_append (self->size, "By what it leads to");
	for (i = 1; i < G_N_ELEMENTS (sizes); i++)
	{
		g_autofree gchar *text = g_strdup_printf ("%g mm²", sizes[i]);

		lrg_combo_box_append (self->size, text);
	}
	lrg_combo_box_set_selected (self->size, 0);
	row = new_row (self->pages[0], "Cores");
	self->cores = fill (row, lrg_combo_box_new (), "power-cores");
	for (i = 0; i < G_N_ELEMENTS (core_names); i++)
		lrg_combo_box_append (self->cores, core_names[i]);
	lrg_combo_box_set_selected (self->cores, 2);
	(void) add_to (self->pages[0], editor_note_new ("power-takers-title", "What takes the most"));
	self->takers = add_to (self->pages[0], editor_rows_new (self->app, "power-takers", "Nothing takes any", FALSE));

	/* the circuit */
	self->meter = add_to (self->pages[1], editor_rows_new (self->app, "power-meter", "Select a part to measure it", FALSE));
	self->plot = add_to (self->pages[1], lrg_custom_widget_new ());
	lrg_widget_set_name (self->plot, "power-plot");
	lrg_custom_widget_set_funcs (LRG_CUSTOM_WIDGET (self->plot), &plot_funcs, self, NULL);
	(void) add_to (self->pages[1], editor_note_new ("power-parts-title", "Parts; the bar is how much of what it bears goes through"));
	self->parts = add_to (self->pages[1], editor_rows_new (self->app, "power-parts", "No parts", FALSE));

	self->blocks = add_to (self->pages[2], editor_rows_new (self->app, "power-blocks", "No control blocks and no sensors", FALSE));
	self->shafts = add_to (self->pages[3], editor_rows_new (self->app, "power-shafts", "No motors, generators or shafts", FALSE));
	row = new_row (self->pages[4], NULL);
	add_to (row, editor_chip_new ("power-check", LRG_ICON_REFRESH, "Look Again", on_check, self));
	self->findings = add_to (self->pages[4], editor_rows_new (self->app, "power-findings", "Nothing is wrong", TRUE));
}

LrgEditorPowerPanel *
lrg_editor_power_panel_new (LrgEditorApp *app)
{
	static const struct { const gchar *id; const gchar *label; LrgEditorPowerOverlay overlay; } toggles[] = {
		{ "power.overlay-volts", "Show Volts", LRG_EDITOR_POWER_OVERLAY_VOLTS },
		{ "power.overlay-amps", "Show Amperes", LRG_EDITOR_POWER_OVERLAY_AMPS },
		{ "power.overlay-heat", "Show Heat of Cables", LRG_EDITOR_POWER_OVERLAY_HEAT }
	};
	const LrgInsets      pad = { 8.0f, 6.0f, 8.0f, 4.0f };
	LrgEditorPowerPanel *self;
	LrgEditorActions    *actions;
	LrgWidget           *content;
	LrgWidget           *row;
	guint                i;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);

	self = g_object_new (LRG_TYPE_EDITOR_POWER_PANEL, NULL);
	lrg_widget_set_name (LRG_WIDGET (self), "power-panel");
	g_set_weak_pointer (&self->app, app);
	g_object_set_data (G_OBJECT (app), PANEL_KEY, self);

	self->top = LRG_WIDGET (lrg_vbox_new ());
	lrg_container_set_spacing (LRG_CONTAINER (self->top), 4.0f);
	lrg_widget_set_margin (self->top, &pad);
	row = new_row (self->top, NULL);
	for (i = 0; i < N_PAGES; i++)
	{
		g_autofree gchar *name = g_strconcat ("power-page-", page_names[i], NULL);

		self->page_chips[i] = add_to (row, editor_chip_new (name, LRG_ICON_NONE, page_labels[i], on_page, self));
	}
	self->note = add_to (self->top, editor_note_new ("power-note", ""));
	(void) add_to (self, self->top);

	content = LRG_WIDGET (lrg_vbox_new ());
	lrg_widget_set_margin (content, &pad);
	build_pages (self, content);
	self->scroll = LRG_WIDGET (lrg_scroll_box_new ());
	lrg_scroll_box_set_child (LRG_SCROLL_BOX (self->scroll), content);
	g_object_unref (content);
	(void) add_to (self, self->scroll);

	/* the editor may outlive the panel */
	g_signal_connect_object (app->editor, "changed", G_CALLBACK (on_level_changed), self, G_CONNECT_SWAPPED);
	g_signal_connect_object (app->editor, "level-replaced", G_CALLBACK (on_level_changed), self, G_CONNECT_SWAPPED);
	if (app->renderer != NULL && lrg_editor_scene_renderer_get_runtime_renderer (app->renderer) != NULL)
	{
		g_set_weak_pointer (&self->runtime, lrg_editor_scene_renderer_get_runtime_renderer (app->renderer));
		self->overlay_id = g_signal_connect (self->runtime, "draw-overlay", G_CALLBACK (on_runtime_draw_overlay), self);
	}

	actions = lrg_editor_app_get_actions (app);
	lrg_editor_actions_add (actions, "power.show", "Power Panel", "View", NULL, a_show, NULL, NULL, self);
	lrg_editor_actions_add (actions, "power.check", "Check the Electricity", "Level", NULL, a_check, NULL, NULL, self);
	lrg_editor_actions_add (actions, "power.draw-cable", "Draw Cable", "Tools", NULL, a_draw, NULL, draw_checked, self);
	for (i = 0; i < G_N_ELEMENTS (toggles); i++)
	{
		Toggle *t = g_new0 (Toggle, 1);

		t->panel = self;
		t->overlay = toggles[i].overlay;
		/* owned by the panel */
		g_object_set_data_full (G_OBJECT (self), toggles[i].id, t, g_free);
		lrg_editor_actions_add (actions, toggles[i].id, toggles[i].label, "View", NULL, a_overlay, NULL, overlay_checked, t);
	}
	if (app->server != NULL)
	{
		lrg_editor_server_register_method (app->server, "power.show", m_show, app, NULL);
		lrg_editor_server_register_method (app->server, "power.read", m_read, app, NULL);
		lrg_editor_server_register_method (app->server, "power.switch", m_switch, app, NULL);
	}
	sync_widgets (self);
	return self;
}

LrgEditorPowerPanel *
lrg_editor_power_panel_find (LrgEditorApp *app)
{
	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);
	return g_object_get_data (G_OBJECT (app), PANEL_KEY);
}
