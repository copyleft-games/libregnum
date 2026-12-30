/* lrg-editor-ground-panel.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorGroundPanel.
 *
 * All that is done to the ground is in lrg-editor-ground.c, which the ground.* methods use
 * too.  Here is what a hand needs: tools, a ring under the pointer, a stroke that goes on
 * while the button is held, and lists.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#define LRG_EDITOR_PANEL_INTERNAL
#include "lrg-editor-ground-panel.h"
#include "lrg-editor-app-private.h"
#include "lrg-editor-console-panel.h"
#include "lrg-editor-rows-private.h"
#include "../lrg-editor-ground-private.h"
#include "../lrg-editor-server-params-private.h"
#include "../lrg-editor-server-private.h"
#include "../../ui/lrg-hbox.h"
#include "../../ui/lrg-property-grid.h"
#include "../../ui/lrg-scroll-box.h"
#include "../../ui/lrg-vbox.h"

#define PANEL_KEY "lrg-editor-ground-panel"
#define N_PAGES   5
#define N_TOOLS   10
#define N_SOILS   6
#define STILL_FOR (200000)       /* us without a change before the lists are made again */
#define EVERY     (0.1)          /* s between two dabs of a brush that rests */
#define RING      48             /* corners of the ring */
#define EDGE      16             /* pieces of a side of a bed */

static const gchar *const page_names[N_PAGES] = { "brush", "here", "try", "ground", "check" };
static const gchar *const page_labels[N_PAGES] = { "Brush", "Here", "Try", "Ground", "Check" };
static const gchar *const tool_names[N_TOOLS] = { "select", "raise", "pour", "dig", "flatten", "smooth", "paint", "restore", "charge", "wheel" };
static const gchar *const tool_labels[N_TOOLS] = { "Select", "Raise", "Pour", "Dig", "Flatten", "Smooth", "Paint", "Restore", "Charge", "Wheel" };
static const gchar *const tool_hints[N_TOOLS] = {
	"Pick a tool, then paint on the ground in the viewport.",
	"Lays soil on the ground. Ctrl digs, Shift smooths.",
	"Pours loose soil: it runs into a heap as steep as it can stand.",
	"Takes soil away, down to the hard floor. Ctrl raises, Shift smooths.",
	"Makes it as high as where the stroke began. Shift smooths.",
	"Evens out what lies side by side.",
	"Makes the top another soil, as thick as Depth. Its height stays.",
	"Makes it as its component and its beds say.",
	"Click to fire a charge. Nothing is kept: Escape drops it.",
	"Drag to roll a wheel over the ground. Nothing is kept: Escape drops it."
};

/* ==========================================================================
 * What the tools are set to
 * ========================================================================== */

#define GROUND_TYPE_SETTINGS (ground_settings_get_type ())
G_DECLARE_FINAL_TYPE (GroundSettings, ground_settings, GROUND, SETTINGS, GObject)

enum
{
	SET_0,
	SET_SOIL,
	SET_RADIUS,
	SET_STRENGTH,
	SET_DEPTH,
	SET_SETTLE,
	SET_CHARGE,
	SET_BURIED,
	SET_LOAD,
	SET_WIDTH,
	SET_PRESSURE,
	SET_PASSES,
	N_SET
};

struct _GroundSettings
{
	GObject           parent_instance;

	LrgGroundSoilKind soil;
	gdouble           v[N_SET];  /* of those that are numbers */
	gboolean          settle;
	gint              passes;
};

G_DEFINE_FINAL_TYPE (GroundSettings, ground_settings, G_TYPE_OBJECT)

static void
ground_settings_get_property (GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
	GroundSettings *self = GROUND_SETTINGS (object);

	if (prop_id == SET_SOIL)
		g_value_set_enum (value, self->soil);
	else if (prop_id == SET_SETTLE)
		g_value_set_boolean (value, self->settle);
	else if (prop_id == SET_PASSES)
		g_value_set_int (value, self->passes);
	else if (prop_id < N_SET)
		g_value_set_double (value, self->v[prop_id]);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
ground_settings_set_property (GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
	GroundSettings *self = GROUND_SETTINGS (object);

	if (prop_id == SET_SOIL)
		self->soil = g_value_get_enum (value);
	else if (prop_id == SET_SETTLE)
		self->settle = g_value_get_boolean (value);
	else if (prop_id == SET_PASSES)
		self->passes = g_value_get_int (value);
	else if (prop_id < N_SET)
		self->v[prop_id] = g_value_get_double (value);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
ground_settings_class_init (GroundSettingsClass *klass)
{
	static const struct { guint id; const gchar *name; const gchar *nick; gdouble low; gdouble high; gdouble is; const gchar *hint; } numbers[] = {
		{ SET_RADIUS, "radius", "Radius (m)", 0.05, 50.0, 1.0, "range:0.1,20,0.1" },
		{ SET_STRENGTH, "strength", "Strength", 0.01, 1.0, 0.3, "range:0.01,1,0.01" },
		{ SET_DEPTH, "depth", "Depth (m)", 0.001, 10.0, 0.1, "range:0.01,2,0.01" },
		{ SET_CHARGE, "charge", "TNT (kg)", 0.001, 10000.0, 1.0, "range:0.1,100,0.1" },
		{ SET_BURIED, "buried", "Buried (m)", -100.0, 100.0, 0.3, "range:-2,5,0.05" },
		{ SET_LOAD, "load", "Stands on it (kg)", 1.0, 1e6, 400.0, "range:10,10000,10" },
		{ SET_WIDTH, "width", "Tire width (m)", 0.02, 5.0, 0.2, "range:0.02,2,0.01" },
		{ SET_PRESSURE, "pressure", "Tire pressure (bar)", 0.05, 50.0, 2.0, "range:0.2,10,0.1" }
	};
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS;
	guint             i;

	object_class->get_property = ground_settings_get_property;
	object_class->set_property = ground_settings_set_property;
	g_object_class_install_property (object_class, SET_SOIL, g_param_spec_enum ("soil", "Soil", NULL, LRG_TYPE_GROUND_SOIL_KIND, LRG_GROUND_SOIL_LOAM, rw));
	for (i = 0; i < G_N_ELEMENTS (numbers); i++)
	{
		GParamSpec *spec = g_param_spec_double (numbers[i].name, numbers[i].nick, NULL, numbers[i].low, numbers[i].high, numbers[i].is, rw);

		g_param_spec_set_qdata (spec, lrg_property_hint_quark (), (gpointer) numbers[i].hint);
		g_object_class_install_property (object_class, numbers[i].id, spec);
	}
	g_object_class_install_property (object_class, SET_SETTLE, g_param_spec_boolean ("settle", "Slides to rest", NULL, TRUE, rw));
	g_object_class_install_property (object_class, SET_PASSES, g_param_spec_int ("passes", "Passes", NULL, 1, 100, 1, rw));
}

static void
ground_settings_init (GroundSettings *self)
{
}

/* ==========================================================================
 * The panel
 * ========================================================================== */

struct _LrgEditorGroundPanel
{
	LrgContainer         parent_instance;

	LrgEditorApp        *app;            /* weak */
	GroundSettings      *settings;
	LrgEditorGroundPage  page;
	LrgEditorGroundTool  tool;
	gboolean             lines;

	/* the pointer */
	gboolean             over;           /* it is over the ground */
	gdouble              at[3];
	LrgInputModifiers    mods;
	gboolean             held;           /* the button is down for a tool */
	gdouble              since_dab;      /* s */
	gdouble              from[3];        /* where a wheel begins to roll */

	guint                seen;           /* the ground that the viewports show */
	guint                changed;
	guint                known_of;
	gint64               since;
	gboolean             filled;

	LrgWidget           *top;
	LrgWidget           *title;
	LrgWidget           *page_chips[N_PAGES];
	LrgWidget           *tool_chips[N_TOOLS];
	LrgWidget           *soil_chips[N_SOILS];
	LrgWidget           *lines_chip;
	LrgWidget           *scroll;
	LrgWidget           *pages[N_PAGES];
	LrgPropertyGrid     *grids[2];
	LrgWidget           *layers;
	LrgWidget           *here;
	LrgWidget           *trial;
	LrgWidget           *facts;
	LrgWidget           *masses;
	LrgWidget           *problems;
};

G_DEFINE_FINAL_TYPE (LrgEditorGroundPanel, lrg_editor_ground_panel, LRG_TYPE_CONTAINER)

G_DEFINE_ENUM_TYPE (LrgEditorGroundPage, lrg_editor_ground_page,
                    G_DEFINE_ENUM_VALUE (LRG_EDITOR_GROUND_PAGE_BRUSH, "brush"),
                    G_DEFINE_ENUM_VALUE (LRG_EDITOR_GROUND_PAGE_HERE, "here"),
                    G_DEFINE_ENUM_VALUE (LRG_EDITOR_GROUND_PAGE_TRY, "try"),
                    G_DEFINE_ENUM_VALUE (LRG_EDITOR_GROUND_PAGE_GROUND, "ground"),
                    G_DEFINE_ENUM_VALUE (LRG_EDITOR_GROUND_PAGE_CHECK, "check"))

G_DEFINE_ENUM_TYPE (LrgEditorGroundTool, lrg_editor_ground_tool,
                    G_DEFINE_ENUM_VALUE (LRG_EDITOR_GROUND_TOOL_SELECT, "select"),
                    G_DEFINE_ENUM_VALUE (LRG_EDITOR_GROUND_TOOL_RAISE, "raise"),
                    G_DEFINE_ENUM_VALUE (LRG_EDITOR_GROUND_TOOL_POUR, "pour"),
                    G_DEFINE_ENUM_VALUE (LRG_EDITOR_GROUND_TOOL_DIG, "dig"),
                    G_DEFINE_ENUM_VALUE (LRG_EDITOR_GROUND_TOOL_FLATTEN, "flatten"),
                    G_DEFINE_ENUM_VALUE (LRG_EDITOR_GROUND_TOOL_SMOOTH, "smooth"),
                    G_DEFINE_ENUM_VALUE (LRG_EDITOR_GROUND_TOOL_PAINT, "paint"),
                    G_DEFINE_ENUM_VALUE (LRG_EDITOR_GROUND_TOOL_RESTORE, "restore"),
                    G_DEFINE_ENUM_VALUE (LRG_EDITOR_GROUND_TOOL_CHARGE, "charge"),
                    G_DEFINE_ENUM_VALUE (LRG_EDITOR_GROUND_TOOL_WHEEL, "wheel"))

static void sync_widgets (LrgEditorGroundPanel *self);

static LrgEditor *
editor_of (LrgEditorGroundPanel *self)
{
	return self->app != NULL ? self->app->editor : NULL;
}

static LrgNode *
ground_node (LrgEditorGroundPanel *self)
{
	return editor_of (self) != NULL ? editor_ground_node (editor_of (self)) : NULL;
}

static LrgNode *
primary (LrgEditorGroundPanel *self)
{
	return editor_of (self) != NULL ? lrg_editor_selection_get_primary (lrg_editor_get_selection (editor_of (self))) : NULL;
}

static gboolean
is_playing (LrgEditorGroundPanel *self)
{
	return self->app != NULL && self->app->play != NULL && lrg_editor_play_session_is_playing (self->app->play);
}

static void
queue_viewports (LrgEditorGroundPanel *self)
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

static void
on_level_changed (LrgEditorGroundPanel *self)
{
	self->changed++;
	self->since = g_get_monotonic_time ();
}

static GrlColor
soil_color (guint soil)
{
	static const GrlColor colors[N_SOILS] = {
		{ 226, 186, 106, 255 }, { 160, 164, 172, 255 }, { 176, 122, 78, 255 }, { 214, 110, 70, 255 }, { 124, 98, 92, 255 }, { 150, 200, 235, 255 }
	};

	return colors[soil < N_SOILS ? soil : 0];
}

/* "Loam" */
static const gchar *
soil_title (guint soil)
{
	static const gchar *const titles[N_SOILS] = { "Sand", "Gravel", "Loam", "Clay", "Mud", "Snow" };

	return titles[soil < N_SOILS ? soil : 0];
}

/* ==========================================================================
 * The tools
 * ========================================================================== */

/* What a stroke does with these keys held */
static LrgEditorGroundTool
turned (LrgEditorGroundTool tool,
        LrgInputModifiers   mods)
{
	if (tool == LRG_EDITOR_GROUND_TOOL_SELECT || tool >= LRG_EDITOR_GROUND_TOOL_CHARGE)
		return tool;
	if (mods & LRG_INPUT_MODIFIER_SHIFT)
		return LRG_EDITOR_GROUND_TOOL_SMOOTH;
	if (mods & LRG_INPUT_MODIFIER_CTRL)
		return tool == LRG_EDITOR_GROUND_TOOL_DIG ? LRG_EDITOR_GROUND_TOOL_RAISE
		       : tool == LRG_EDITOR_GROUND_TOOL_RAISE || tool == LRG_EDITOR_GROUND_TOOL_POUR ? LRG_EDITOR_GROUND_TOOL_DIG : tool;
	return tool;
}

/* Whether the left button belongs to it */
gboolean
editor_ground_panel_is_active (LrgEditorApp *app)
{
	LrgEditorGroundPanel *self = lrg_editor_ground_panel_find (app);

	return self != NULL && self->tool != LRG_EDITOR_GROUND_TOOL_SELECT && !is_playing (self);
}

static void
pick (LrgEditorGroundPanel *self,
      const LrgEditorView  *view,
      gfloat                u,
      gfloat                v)
{
	gfloat from[3];
	gfloat way[3];

	lrg_editor_view_get_ray (view, u, v, from, way);
	self->over = editor_ground_pick (editor_of (self), from, way, self->at);
}

gboolean
editor_ground_panel_press (LrgEditorApp        *app,
                           const LrgEditorView *view,
                           gfloat               u,
                           gfloat               v,
                           LrgInputModifiers    mods)
{
	LrgEditorGroundPanel *self = lrg_editor_ground_panel_find (app);
	g_autoptr(GError)     error = NULL;
	LrgGroundBrush        brush;
	LrgEditorGroundTool   tool;

	if (!editor_ground_panel_is_active (app))
		return FALSE;
	pick (self, view, u, v);
	self->mods = mods;
	/* beside the ground it is still the tool's: nothing is to be selected by mistake */
	if (!self->over)
		return TRUE;
	tool = turned (self->tool, mods);
	if (tool == LRG_EDITOR_GROUND_TOOL_CHARGE)
	{
		if (!editor_ground_try_charge (app->editor, self->at[0], self->at[2], self->settings->v[SET_CHARGE], self->settings->v[SET_BURIED], FALSE, &error))
			editor_app_notify (app, EDITOR_NOTIFY_WARNING, "%s", error->message);
		return TRUE;
	}
	if (tool == LRG_EDITOR_GROUND_TOOL_WHEEL)
	{
		memcpy (self->from, self->at, sizeof self->from);
		self->held = TRUE;
		return TRUE;
	}
	lrg_ground_brush_init (&brush);
	brush.mode = (LrgGroundBrushMode) (tool - LRG_EDITOR_GROUND_TOOL_RAISE);
	brush.soil = (guint) self->settings->soil;
	brush.radius = self->settings->v[SET_RADIUS];
	brush.strength = self->settings->v[SET_STRENGTH];
	brush.depth = self->settings->v[SET_DEPTH];
	brush.height = NAN;
	if (!editor_ground_begin_stroke (app->editor, &brush, &error))
	{
		editor_app_notify (app, EDITOR_NOTIFY_ERROR, "%s", error->message);
		return TRUE;
	}
	self->held = TRUE;
	self->since_dab = 0.0;
	(void) editor_ground_stroke_to (app->editor, self->at[0], self->at[2], TRUE);
	return TRUE;
}

/* Returns whether something is to be drawn again */
gboolean
editor_ground_panel_move (LrgEditorApp        *app,
                          const LrgEditorView *view,
                          gfloat               u,
                          gfloat               v,
                          LrgInputModifiers    mods)
{
	LrgEditorGroundPanel *self = lrg_editor_ground_panel_find (app);
	const gboolean        active = editor_ground_panel_is_active (app);

	if (self == NULL || is_playing (self) || (!active && !(editor_app_panel_is_shown (app, LRG_EDITOR_GROUND_PANEL_ID) && ground_node (self) != NULL)))
		return FALSE;
	pick (self, view, u, v);
	self->mods = mods;
	if (self->held && self->over && editor_ground_is_stroking (app->editor) && editor_ground_stroke_to (app->editor, self->at[0], self->at[2], FALSE) > 0)
		self->since_dab = 0.0;
	return active;
}

gboolean
editor_ground_panel_is_held (LrgEditorApp *app)
{
	LrgEditorGroundPanel *self = lrg_editor_ground_panel_find (app);

	return self != NULL && self->held;
}

void
editor_ground_panel_release (LrgEditorApp *app,
                             gboolean      keep)
{
	LrgEditorGroundPanel *self = lrg_editor_ground_panel_find (app);
	g_autoptr(GError)     error = NULL;

	if (self == NULL || !self->held)
		return;
	self->held = FALSE;
	if (self->tool == LRG_EDITOR_GROUND_TOOL_WHEEL)
	{
		const gdouble a[2] = { self->from[0], self->from[2] };
		gdouble       b[2] = { self->at[0], self->at[2] };

		if (!keep)
			return;
		/* a click rolls it a little way too */
		if (!self->over || hypot (b[0] - a[0], b[1] - a[1]) < 0.2)
		{
			b[0] = a[0] + 2.0;
			b[1] = a[1];
		}
		if (!editor_ground_try_wheel (app->editor, a, b, self->settings->v[SET_LOAD] * 9.81, self->settings->v[SET_WIDTH], self->settings->v[SET_PRESSURE] * 1e5,
		                              (guint) self->settings->passes, FALSE, &error))
			editor_app_notify (app, EDITOR_NOTIFY_WARNING, "%s", error->message);
		return;
	}
	(void) editor_ground_end_stroke (app->editor, keep, self->settings->settle, NULL, &error);
	if (error != NULL)
		editor_app_notify (app, EDITOR_NOTIFY_ERROR, "The ground is not shaped: %s", error->message);
}

void
editor_ground_panel_leave (LrgEditorApp *app)
{
	LrgEditorGroundPanel *self = lrg_editor_ground_panel_find (app);

	if (self != NULL && !self->held)
		self->over = FALSE;
}

gboolean
editor_ground_panel_key (LrgEditorApp      *app,
                         GrlKey             key,
                         LrgInputModifiers  mods)
{
	LrgEditorGroundPanel *self = lrg_editor_ground_panel_find (app);

	if (self == NULL)
		return FALSE;
	if (key == GRL_KEY_ESCAPE)
	{
		if (self->held)
		{
			editor_ground_panel_release (app, FALSE);
			editor_app_set_status (app, "Ground: cancelled");
			return TRUE;
		}
		if (editor_ground_is_tried (app->editor))
		{
			editor_ground_drop (app->editor);
			editor_app_set_status (app, "Ground: as it was");
			return TRUE;
		}
		if (!editor_ground_panel_is_active (app))
			return FALSE;
		lrg_editor_ground_panel_set_tool (self, LRG_EDITOR_GROUND_TOOL_SELECT);
		return TRUE;
	}
	if (editor_ground_panel_is_active (app) && self->tool < LRG_EDITOR_GROUND_TOOL_CHARGE && (key == GRL_KEY_LEFT_BRACKET || key == GRL_KEY_RIGHT_BRACKET))
	{
		const gboolean strength = (mods & LRG_INPUT_MODIFIER_SHIFT) != 0;
		const guint    which = strength ? SET_STRENGTH : SET_RADIUS;
		const gdouble  v = self->settings->v[which] * (key == GRL_KEY_RIGHT_BRACKET ? 1.1 : 1.0 / 1.1);

		g_object_set (self->settings, strength ? "strength" : "radius", strength ? CLAMP (v, 0.01, 1.0) : CLAMP (v, 0.05, 50.0), NULL);
		editor_app_set_status (app, strength ? "Ground: strength %.2f" : "Ground: radius %.2f m", self->settings->v[which]);
		return TRUE;
	}
	return FALSE;
}

/* Once a frame, whichever panel is shown. */
void
editor_ground_panel_tick (LrgEditorApp *app,
                          gfloat        dt)
{
	LrgEditorGroundPanel *self = lrg_editor_ground_panel_find (app);
	const gdouble         seconds = CLAMP ((gdouble) dt, 0.0, 0.1);

	if (self == NULL || lrg_editor_get_level (app->editor) == NULL)
		return;
	/* the tool is for the ground: something else that is selected puts it away */
	if (self->tool != LRG_EDITOR_GROUND_TOOL_SELECT && !self->held && (ground_node (self) == NULL || primary (self) != ground_node (self)))
		lrg_editor_ground_panel_set_tool (self, LRG_EDITOR_GROUND_TOOL_SELECT);
	if (self->held && editor_ground_is_stroking (app->editor))
	{
		self->since_dab += seconds;
		if (self->since_dab >= EVERY && self->over)
		{
			self->since_dab = 0.0;
			(void) editor_ground_stroke_to (app->editor, self->at[0], self->at[2], TRUE);
		}
		if (self->settings->settle)
			(void) editor_ground_stroke_step (app->editor, seconds);
	}
	else if (self->held && self->tool != LRG_EDITOR_GROUND_TOOL_WHEEL)
		/* the ground was changed by somebody else */
		self->held = FALSE;
	(void) editor_ground_try_step (app->editor, seconds);
	if (self->seen != editor_ground_get_revision (app->editor) || editor_ground_is_waiting (app->editor))
	{
		self->seen = editor_ground_get_revision (app->editor);
		self->filled = FALSE;
		queue_viewports (self);
	}
}

LrgEditorGroundTool
lrg_editor_ground_panel_get_tool (LrgEditorGroundPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_GROUND_PANEL (self), LRG_EDITOR_GROUND_TOOL_SELECT);
	return self->tool;
}

void
lrg_editor_ground_panel_set_tool (LrgEditorGroundPanel *self,
                                  LrgEditorGroundTool   tool)
{
	LrgNode *node = NULL;

	g_return_if_fail (LRG_IS_EDITOR_GROUND_PANEL (self));
	g_return_if_fail ((guint) tool < N_TOOLS);

	if (self->held)
		editor_ground_panel_release (self->app, FALSE);
	if (tool != LRG_EDITOR_GROUND_TOOL_SELECT)
	{
		node = ground_node (self);
		if (node == NULL)
			tool = LRG_EDITOR_GROUND_TOOL_SELECT;
		else if (primary (self) != node)
			lrg_editor_select (editor_of (self), node, FALSE);
	}
	self->tool = tool;
	if (tool >= LRG_EDITOR_GROUND_TOOL_CHARGE)
		self->page = LRG_EDITOR_GROUND_PAGE_TRY;
	else if (tool != LRG_EDITOR_GROUND_TOOL_SELECT && self->page == LRG_EDITOR_GROUND_PAGE_TRY)
		self->page = LRG_EDITOR_GROUND_PAGE_BRUSH;
	sync_widgets (self);
	queue_viewports (self);
}

/* ==========================================================================
 * In the viewports
 * ========================================================================== */

typedef struct
{
	LrgPaintList        *list;
	const LrgEditorView *view;
	LrgGround           *ground;
	gfloat               ox;
	gfloat               oy;
	gfloat               scale;
	gfloat               thick;
	GrlColor             color;
	gboolean             has;
	gfloat               last[2];
} Pen;

/* On the ground, from where it was */
static void
pen_to (Pen     *pen,
        gdouble  x,
        gdouble  z)
{
	const gfloat at[3] = { (gfloat) x, (gfloat) lrg_ground_get_height (pen->ground, x, z) + 0.02f, (gfloat) z };
	gfloat       u;
	gfloat       v;
	gboolean     seen = lrg_editor_view_project (pen->view, at, &u, &v, NULL);

	if (seen)
	{
		u = pen->ox + u * pen->scale;
		v = pen->oy + v * pen->scale;
		if (pen->has)
			lrg_paint_list_line (pen->list, pen->last[0], pen->last[1], u, v, pen->thick, &pen->color);
		pen->last[0] = u;
		pen->last[1] = v;
	}
	pen->has = seen;
}

static void
paint_box (Pen           *pen,
           const gdouble *corners)
{
	guint i;

	pen->has = FALSE;
	for (i = 0; i <= 4u * EDGE; i++)
	{
		const gdouble *a = &corners[2u * ((i / EDGE) & 3u)];
		const gdouble *b = &corners[2u * ((i / EDGE + 1u) & 3u)];
		const gdouble  t = (gdouble) (i % EDGE) / EDGE;

		pen_to (pen, a[0] + t * (b[0] - a[0]), a[1] + t * (b[1] - a[1]));
	}
}

static void
paint_ring (Pen     *pen,
            gdouble  x,
            gdouble  z,
            gdouble  radius)
{
	guint i;

	pen->has = FALSE;
	for (i = 0; i <= RING; i++)
		pen_to (pen, x + radius * cos (2.0 * G_PI * i / RING), z + radius * sin (2.0 * G_PI * i / RING));
}

/* Where the ground and its beds end.  Returns how many. */
static guint
paint_lines (LrgEditorGroundPanel *self,
             Pen                  *pen)
{
	g_autoptr(GPtrArray) beds = editor_ground_find_all (editor_of (self), EDITOR_GROUND_PATCH);
	LrgGroundComponent  *component = editor_ground_get_component (editor_of (self));
	LrgEditorSelection  *selection = lrg_editor_get_selection (editor_of (self));
	gdouble              low[2];
	gdouble              high[2];
	guint                n = 0;
	guint                i;
	guint                k;
	guint                c;

	if (component != NULL && lrg_ground_component_get_area (component, &low[0], &low[1], &high[0], &high[1]))
	{
		const gdouble all[8] = { low[0], low[1], high[0], low[1], high[0], high[1], low[0], high[1] };
		const GrlColor edge = { 235, 235, 240, 170 };

		pen->color = edge;
		pen->thick = 1.5f * pen->scale;
		paint_box (pen, all);
		n++;
	}
	for (i = 0; i < beds->len; i++)
	{
		LrgNode          *node = g_ptr_array_index (beds, i);
		LrgComponentDesc *desc = NULL;
		gfloat            m[16];
		gdouble           half[2];
		gdouble           blend;
		gdouble           corners[8];

		for (c = 0; c < lrg_node_get_components (node)->len; c++)
			if (g_strcmp0 (lrg_component_desc_get_type_name (g_ptr_array_index (lrg_node_get_components (node), c)), EDITOR_GROUND_PATCH) == 0)
				desc = g_ptr_array_index (lrg_node_get_components (node), c);
		if (desc == NULL || !lrg_node_get_visible (node))
			continue;
		half[0] = 0.5 * editor_air_number (desc, "size-x");
		half[1] = 0.5 * editor_air_number (desc, "size-z");
		blend = editor_air_number (desc, "blend");
		lrg_editor_node_get_world_matrix (node, m);
		pen->color = soil_color (LRG_GROUND_SOIL_MUD);
		for (c = 0; c < N_SOILS; c++)
			if (strcmp (editor_air_word (desc, "soil", "mud"), editor_ground_soil_name (c)) == 0)
				pen->color = soil_color (c);
		pen->thick = (lrg_editor_selection_contains (selection, node) ? 3.0f : 1.5f) * pen->scale;
		/* its edge, and, for one that is selected, where it is as thick as it gets */
		for (k = 0; k < (lrg_editor_selection_contains (selection, node) && blend > 0.0 && blend < MIN (half[0], half[1]) ? 2u : 1u); k++)
		{
			for (c = 0; c < 4u; c++)
			{
				const gdouble x = (c == 0 || c == 3u ? -1.0 : 1.0) * (half[0] - (k == 1u ? blend : 0.0));
				const gdouble z = (c < 2u ? -1.0 : 1.0) * (half[1] - (k == 1u ? blend : 0.0));

				corners[2u * c] = x * m[0] + z * m[8] + m[12];
				corners[2u * c + 1u] = x * m[2] + z * m[10] + m[14];
			}
			if (k == 1u)
			{
				pen->color.a = 130;
				pen->thick = 1.0f * pen->scale;
			}
			paint_box (pen, corners);
		}
		n++;
	}
	return n;
}

/* "0.20 m sand on 0.50 m loam" */
static gchar *
say_layers (const EditorGroundProbe *is)
{
	GString *out = g_string_new (NULL);
	guint    i;

	for (i = is->n; i-- > 0;)
		g_string_append_printf (out, "%s%.2f m %s", out->len > 0 ? " on " : "", is->layers[i].thickness, editor_ground_soil_name (is->layers[i].soil));
	return g_string_free (out->len > 0 ? out : g_string_append (out, "firm"), FALSE);
}

guint
editor_ground_panel_paint (LrgEditorApp        *app,
                           LrgPaintList        *list,
                           LrgTheme            *theme,
                           const LrgEditorView *view,
                           gfloat               ox,
                           gfloat               oy,
                           gfloat               scale)
{
	LrgEditorGroundPanel *self = lrg_editor_ground_panel_find (app);
	const gboolean        active = editor_ground_panel_is_active (app);
	const GrlColor        ink = { 245, 245, 250, 255 };
	const GrlColor        warm = { 250, 179, 80, 255 };
	const GrlColor        cold = { 110, 190, 255, 255 };
	LrgEditorGroundTool   tool;
	EditorGroundProbe     is;
	LrgNode              *node;
	Pen                   pen;
	guint                 n = 0;

	if (self == NULL || is_playing (self) || lrg_editor_get_level (app->editor) == NULL)
		return 0;
	node = primary (self);
	if (!active && !(self->lines && node != NULL && (node == ground_node (self) || lrg_node_find_component (node, EDITOR_GROUND_PATCH) != NULL ||
	                                                lrg_node_find_component (node, EDITOR_GROUND_TYPE) != NULL)) &&
	    !(self->lines && editor_app_panel_is_shown (app, LRG_EDITOR_GROUND_PANEL_ID)))
		return 0;
	memset (&pen, 0, sizeof pen);
	pen.list = list;
	pen.view = view;
	pen.ox = ox;
	pen.oy = oy;
	pen.scale = scale;
	pen.ground = editor_ground_get (app->editor);
	if (pen.ground == NULL)
		return 0;
	if (self->lines)
		n += paint_lines (self, &pen);
	if (!active || !self->over)
		return n;
	tool = turned (self->tool, self->mods);
	pen.thick = 2.0f * scale;
	pen.color = tool == LRG_EDITOR_GROUND_TOOL_DIG || tool >= LRG_EDITOR_GROUND_TOOL_CHARGE ? warm : cold;
	if (tool == LRG_EDITOR_GROUND_TOOL_RAISE || tool == LRG_EDITOR_GROUND_TOOL_POUR || tool == LRG_EDITOR_GROUND_TOOL_PAINT)
		pen.color = soil_color ((guint) self->settings->soil);
	if (tool == LRG_EDITOR_GROUND_TOOL_WHEEL)
	{
		if (self->held)
		{
			guint i;

			pen.has = FALSE;
			for (i = 0; i <= EDGE; i++)
				pen_to (&pen, self->from[0] + (self->at[0] - self->from[0]) * i / EDGE, self->from[2] + (self->at[2] - self->from[2]) * i / EDGE);
		}
		paint_ring (&pen, self->at[0], self->at[2], MAX (0.5 * self->settings->v[SET_WIDTH], 0.1));
	}
	else if (tool == LRG_EDITOR_GROUND_TOOL_CHARGE)
		paint_ring (&pen, self->at[0], self->at[2], 0.25);
	else
	{
		paint_ring (&pen, self->at[0], self->at[2], self->settings->v[SET_RADIUS]);
		pen.color.a = 120;
		pen.thick = 1.0f * scale;
		paint_ring (&pen, self->at[0], self->at[2], 0.5 * self->settings->v[SET_RADIUS]);
	}
	n++;
	if (editor_ground_probe (app->editor, self->at[0], self->at[2], &is))
	{
		g_autofree gchar *text = say_layers (&is);
		const gfloat      at[3] = { (gfloat) self->at[0], (gfloat) self->at[1], (gfloat) self->at[2] };
		gfloat            u;
		gfloat            v;

		if (lrg_editor_view_project (view, at, &u, &v, NULL) && editor_paint_reading (list, theme, text, &ink, ox + u * scale, oy + (v - 26.0f) * scale, NULL))
			n++;
	}
	return n;
}

/* ==========================================================================
 * The lists
 * ========================================================================== */

static void
fill_here (LrgEditorGroundPanel *self)
{
	EditorGroundProbe is;
	guint             i;

	editor_rows_begin (self->layers);
	editor_rows_begin (self->here);
	if (self->over && editor_ground_probe (editor_of (self), self->at[0], self->at[2], &is))
	{
		for (i = is.n; i-- > 0;)
		{
			EditorRow *row = editor_rows_add (self->layers, soil_title (is.layers[i].soil), NULL, "%.2f m, %.0f kg/m3", is.layers[i].thickness, is.layers[i].density);

			row->dot = soil_color (is.layers[i].soil);
		}
		(void) editor_rows_add (self->layers, "Hard floor", NULL, "at %.2f m", is.floor);
		(void) editor_rows_add (self->here, "Place", NULL, "%.1f, %.1f", is.at[0], is.at[1]);
		(void) editor_rows_add (self->here, "Height", NULL, "%.2f m%s", is.height, is.shaped ? ", shaped" : "");
		if (is.bears > 0.0)
			(void) editor_rows_add (self->here, "Gives way at", NULL, "%.*f kPa", is.bears < 1e4 ? 1 : 0, is.bears / 1000.0);
		else
			(void) editor_rows_add (self->here, "Gives way at", NULL, "firm");
		(void) editor_rows_add (self->here, "A foot sinks", NULL, "%.1f cm", 100.0 * is.foot);
		(void) editor_rows_add (self->here, "A car's wheel sinks", NULL, "%.1f cm", 100.0 * is.wheel);
	}
	editor_rows_end (self->layers);
	editor_rows_end (self->here);
}

static void
fill_trial (LrgEditorGroundPanel *self)
{
	editor_rows_begin (self->trial);
	if (editor_of (self) != NULL && editor_ground_is_tried (editor_of (self)))
	{
		EditorGroundTrial is;

		editor_ground_measure (editor_of (self), &is);
		(void) editor_rows_add (self->trial, "Deepest", NULL, "%.*f cm", is.deepest < 0.1 ? 1 : 0, 100.0 * is.deepest);
		(void) editor_rows_add (self->trial, "Rim", NULL, "%.*f cm", is.highest < 0.1 ? 1 : 0, 100.0 * is.highest);
		(void) editor_rows_add (self->trial, "Hole", NULL, "%.2f x %.2f m", is.width, is.length);
		(void) editor_rows_add (self->trial, "Went down", NULL, "%.3f m3", is.gone);
		(void) editor_rows_add (self->trial, "Came up", NULL, "%.3f m3", is.risen);
		(void) editor_rows_add (self->trial, "Now", NULL, "%s", is.rests ? "at rest" : "still moving");
	}
	editor_rows_end (self->trial);
}

/* "1.3 t" */
static gchar *
say_mass (gdouble kg)
{
	return fabs (kg) >= 1000.0 ? g_strdup_printf ("%.1f t", kg / 1000.0) : g_strdup_printf ("%.0f kg", kg);
}

static void
fill_ground (LrgEditorGroundPanel *self)
{
	LrgEditor            *editor = editor_of (self);
	LrgNode              *node = ground_node (self);
	EditorGroundCost      cost;
	const gchar          *name;
	gboolean              unsaved;
	guint                 i;

	editor_rows_begin (self->facts);
	editor_rows_begin (self->masses);
	if (node != NULL && editor_ground_weigh (editor, &cost))
	{
		g_autoptr(GPtrArray) beds = editor_ground_find_all (editor, EDITOR_GROUND_PATCH);

		(void) editor_rows_add (self->facts, "Area", NULL, "%.0f m2", cost.area);
		(void) editor_rows_add (self->facts, "Columns", NULL, "%.0f thousand", (gdouble) cost.columns / 1000.0);
		(void) editor_rows_add (self->facts, "In use now", NULL, "%u tiles, %.1f MB", cost.tiles, (gdouble) cost.tiles * (gdouble) cost.tile_bytes / 1e6);
		(void) editor_rows_add (self->facts, "All driven on", NULL, "%.0f MB", (gdouble) cost.columns / (LRG_GROUND_TILE * LRG_GROUND_TILE) * (gdouble) cost.tile_bytes / 1e6);
		(void) editor_ground_get_shape (editor, &name, &unsaved, NULL);
		if (name != NULL)
		{
			(void) editor_rows_add (self->facts, "Shaped by", NULL, "%s%s", name, unsaved ? " *" : "");
			(void) editor_rows_add (self->facts, "Shaped", NULL, "%.1f m2, %.0f KB", cost.shaped * cost.area / (gdouble) MAX (cost.columns, 1u), (gdouble) cost.file_bytes / 1000.0);
		}
		else
			(void) editor_rows_add (self->facts, "Shaped by", NULL, "nothing yet");
		for (i = 0; i < beds->len; i++)
		{
			LrgNode          *bed = g_ptr_array_index (beds, i);
			LrgComponentDesc *desc = lrg_node_find_component (bed, EDITOR_GROUND_PATCH);

			(void) editor_rows_add (self->facts, lrg_node_get_name (bed), lrg_node_get_guid (bed), "%s, %.2f m", editor_air_word (desc, "soil", "mud"), editor_air_number (desc, "depth"));
		}
		for (i = 0; i < N_SOILS; i++)
		{
			g_autofree gchar *was = say_mass (cost.before[i]);
			g_autofree gchar *is = say_mass (cost.now[i]);

			if (cost.before[i] < 0.5 && cost.now[i] < 0.5)
				continue;
			editor_rows_add (self->masses, soil_title (i), NULL, "%s, was %s", is, was)->dot = soil_color (i);
		}
		if (!cost.balances)
			(void) editor_rows_add (self->masses, "Books", NULL, "do not balance");
	}
	editor_rows_end (self->facts);
	editor_rows_end (self->masses);
}

static void
fill_problems (LrgEditorGroundPanel *self)
{
	static const GrlColor colors[] = { { 110, 170, 235, 255 }, { 250, 179, 80, 255 }, { 235, 90, 90, 255 } };
	g_autoptr(GArray)     findings = NULL;
	guint                 i;

	editor_rows_begin (self->problems);
	if (editor_of (self) != NULL && lrg_editor_get_level (editor_of (self)) != NULL)
	{
		findings = editor_ground_check (editor_of (self), editor_app_base_dir (self->app));
		for (i = 0; i < findings->len; i++)
		{
			const EditorGroundFinding *finding = &g_array_index (findings, EditorGroundFinding, i);

			editor_rows_add (self->problems, finding->text, finding->guid, "%s", "")->dot = colors[finding->weight];
		}
	}
	editor_rows_end (self->problems);
	editor_chip_set_badge (self->page_chips[LRG_EDITOR_GROUND_PAGE_CHECK], NULL);
	if (findings != NULL && findings->len > 0)
	{
		g_autofree gchar *n = g_strdup_printf ("%u", findings->len);

		editor_chip_set_badge (self->page_chips[LRG_EDITOR_GROUND_PAGE_CHECK], n);
	}
}

static void
sync_widgets (LrgEditorGroundPanel *self)
{
	LrgNode *node;
	guint    i;

	if (self->scroll == NULL || self->app == NULL)
		return;
	node = ground_node (self);
	for (i = 0; i < N_PAGES; i++)
	{
		editor_chip_set_checked (self->page_chips[i], (guint) self->page == i);
		lrg_widget_set_visible (self->pages[i], (guint) self->page == i);
	}
	for (i = 0; i < N_TOOLS; i++)
		editor_chip_set_checked (self->tool_chips[i], (guint) self->tool == i);
	for (i = 0; i < N_SOILS; i++)
		editor_chip_set_checked (self->soil_chips[i], (guint) self->settings->soil == i);
	editor_chip_set_checked (self->lines_chip, self->lines);
	if (node == NULL)
		editor_note_set (self->title, "No ground that gives in this level. Create > Ground adds it.");
	else
	{
		const gchar      *trouble = editor_ground_get_trouble (editor_of (self));
		g_autofree gchar *title = trouble != NULL ? g_strdup_printf ("%s: %s", lrg_node_get_name (node), trouble)
		                          : g_strdup_printf ("%s: %s", lrg_node_get_name (node), tool_hints[self->tool]);

		editor_note_set (self->title, title);
	}
	if (self->page == LRG_EDITOR_GROUND_PAGE_HERE)
		fill_here (self);
	if (!self->filled || (self->known_of != self->changed && g_get_monotonic_time () - self->since >= STILL_FOR))
	{
		self->filled = TRUE;
		self->known_of = self->changed;
		fill_trial (self);
		/* these weigh all that was shaped: not while it is being shaped */
		if (!self->held)
		{
			fill_ground (self);
			fill_problems (self);
		}
	}
}

/* ==========================================================================
 * Pages and actions
 * ========================================================================== */

LrgEditorGroundPage
lrg_editor_ground_panel_get_page (LrgEditorGroundPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_GROUND_PANEL (self), LRG_EDITOR_GROUND_PAGE_BRUSH);
	return self->page;
}

void
lrg_editor_ground_panel_set_page (LrgEditorGroundPanel *self,
                                  LrgEditorGroundPage   page)
{
	g_return_if_fail (LRG_IS_EDITOR_GROUND_PANEL (self));
	g_return_if_fail ((guint) page < N_PAGES);

	self->page = page;
	sync_widgets (self);
}

gboolean
lrg_editor_ground_panel_get_lines (LrgEditorGroundPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_GROUND_PANEL (self), FALSE);
	return self->lines;
}

void
lrg_editor_ground_panel_set_lines (LrgEditorGroundPanel *self,
                                   gboolean              lines)
{
	g_return_if_fail (LRG_IS_EDITOR_GROUND_PANEL (self));

	self->lines = lines ? TRUE : FALSE;
	sync_widgets (self);
	queue_viewports (self);
}

static void
on_page (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorGroundPanel *self = user_data;
	guint                 i;

	for (i = 0; i < N_PAGES; i++)
		if (self->page_chips[i] == chip)
			lrg_editor_ground_panel_set_page (self, (LrgEditorGroundPage) i);
}

static void
on_tool (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorGroundPanel *self = user_data;
	guint                 i;

	for (i = 0; i < N_TOOLS; i++)
		if (self->tool_chips[i] == chip)
			lrg_editor_ground_panel_set_tool (self, (LrgEditorGroundTool) i);
}

static void
set_soil (LrgEditorGroundPanel *self,
          guint                 soil)
{
	g_object_set (self->settings, "soil", (gint) soil, NULL);
	sync_widgets (self);
	queue_viewports (self);
}

static void
on_soil (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorGroundPanel *self = user_data;
	guint                 i;

	for (i = 0; i < N_SOILS; i++)
		if (self->soil_chips[i] == chip)
			set_soil (self, i);
}

static void
on_lines (LrgWidget *chip,
          gpointer   user_data)
{
	lrg_editor_ground_panel_set_lines (user_data, !((LrgEditorGroundPanel *) user_data)->lines);
}

static void
on_check (LrgWidget *chip,
          gpointer   user_data)
{
	((LrgEditorGroundPanel *) user_data)->filled = FALSE;
	lrg_editor_ground_panel_set_page (user_data, LRG_EDITOR_GROUND_PAGE_CHECK);
}

static void
on_drop (LrgWidget *chip,
         gpointer   user_data)
{
	if (editor_of (user_data) != NULL)
		editor_ground_drop (editor_of (user_data));
}

static void
on_clear (LrgWidget *chip,
          gpointer   user_data)
{
	LrgEditorGroundPanel *self = user_data;

	if (editor_of (self) != NULL && editor_ground_clear_shape (editor_of (self)))
		editor_app_set_status (self->app, "Ground: as its component says. Undo brings its shape back");
}

static void
on_create (LrgWidget *chip,
           gpointer   user_data)
{
	LrgEditorGroundPanel *self = user_data;

	if (self->app != NULL && lrg_editor_get_level (editor_of (self)) != NULL)
		(void) editor_app_create_node_kind (self->app, ground_node (self) == NULL ? "ground-yard" : "ground-bed-sand", NULL);
}

static void
a_show (gpointer data)
{
	LrgEditorGroundPanel *self = data;

	if (self->app != NULL)
		editor_app_show_panel (self->app, LRG_EDITOR_GROUND_PANEL_ID);
}

static void
a_check (gpointer data)
{
	a_show (data);
	on_check (NULL, data);
}

static void
a_lines (gpointer data)
{
	on_lines (NULL, data);
}

static void
a_drop (gpointer data)
{
	on_drop (NULL, data);
}

static void
a_clear (gpointer data)
{
	on_clear (NULL, data);
}

static void
a_settle (gpointer data)
{
	LrgEditorGroundPanel *self = data;

	g_object_set (self->settings, "settle", !self->settings->settle, NULL);
}

static gboolean
settle_checked (gpointer data)
{
	return ((LrgEditorGroundPanel *) data)->settings->settle;
}

static gboolean
lines_checked (gpointer data)
{
	return ((LrgEditorGroundPanel *) data)->lines;
}

static gboolean
has_level (gpointer data)
{
	return editor_of (data) != NULL && lrg_editor_get_level (editor_of (data)) != NULL;
}

static gboolean
has_ground (gpointer data)
{
	return ground_node (data) != NULL;
}

static gboolean
has_shape (gpointer data)
{
	const gchar *name = NULL;

	if (!has_ground (data))
		return FALSE;
	(void) editor_ground_get_shape (editor_of (data), &name, NULL, NULL);
	return name != NULL;
}

static gboolean
is_tried (gpointer data)
{
	return editor_of (data) != NULL && editor_ground_is_tried (editor_of (data));
}

/* An action with something to say beside the panel. */
typedef struct
{
	LrgEditorGroundPanel *panel;
	const gchar          *item;      /* to create */
	guint                 which;     /* tool or soil */
} Doing;

static gboolean
doing_has_level (gpointer data)
{
	return has_level (((Doing *) data)->panel);
}

static gboolean
doing_has_ground (gpointer data)
{
	return has_ground (((Doing *) data)->panel);
}

static void
a_create (gpointer data)
{
	Doing *doing = data;

	if (doing->panel->app != NULL)
		(void) editor_app_create_node_kind (doing->panel->app, doing->item, NULL);
}

static void
a_tool (gpointer data)
{
	Doing *doing = data;

	a_show (doing->panel);
	lrg_editor_ground_panel_set_tool (doing->panel, (LrgEditorGroundTool) doing->which);
}

static gboolean
tool_checked (gpointer data)
{
	return (guint) ((Doing *) data)->panel->tool == ((Doing *) data)->which;
}

static void
a_soil (gpointer data)
{
	set_soil (((Doing *) data)->panel, ((Doing *) data)->which);
}

static gboolean
soil_checked (gpointer data)
{
	return (guint) ((Doing *) data)->panel->settings->soil == ((Doing *) data)->which;
}

/* ground.show {page?, tool?, lines?, soil?, radius?, strength?, depth?} */
static JsonNode *
m_show (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorApp         *app = LRG_EDITOR_APP (user_data);
	LrgEditorGroundPanel *self = lrg_editor_ground_panel_find (app);
	JsonObject           *o;
	gint                  page;
	gint                  tool;
	gint                  soil;
	gboolean              lines;
	gdouble               radius;
	gdouble               strength;
	gdouble               depth;

	if (self == NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "No Ground panel");
		return NULL;
	}
	page = (gint) self->page;
	tool = (gint) self->tool;
	soil = (gint) self->settings->soil;
	lines = self->lines;
	radius = self->settings->v[SET_RADIUS];
	strength = self->settings->v[SET_STRENGTH];
	depth = self->settings->v[SET_DEPTH];
	if (!sp_enum (params, "page", LRG_TYPE_EDITOR_GROUND_PAGE, &page, error) || !sp_enum (params, "tool", LRG_TYPE_EDITOR_GROUND_TOOL, &tool, error) ||
	    !sp_enum (params, "soil", LRG_TYPE_GROUND_SOIL_KIND, &soil, error) || !sp_bool (params, "lines", &lines, error) ||
	    !sp_num (params, "radius", 0.05, 50.0, &radius, error) || !sp_num (params, "strength", 0.01, 1.0, &strength, error) ||
	    !sp_num (params, "depth", 0.001, 10.0, &depth, error))
		return NULL;
	if (sp_has (params, "tool") && tool != LRG_EDITOR_GROUND_TOOL_SELECT && ground_node (self) == NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "There is no ground3d in this level (ground.create)");
		return NULL;
	}
	g_object_set (self->settings, "soil", soil, "radius", radius, "strength", strength, "depth", depth, NULL);
	if (sp_has (params, "tool"))
		lrg_editor_ground_panel_set_tool (self, (LrgEditorGroundTool) tool);
	lrg_editor_ground_panel_set_lines (self, lines);
	if (sp_has (params, "page"))
		lrg_editor_ground_panel_set_page (self, (LrgEditorGroundPage) page);
	/* what is shown next is true */
	self->filled = FALSE;
	editor_app_show_panel (app, LRG_EDITOR_GROUND_PANEL_ID);
	o = json_object_new ();
	json_object_set_string_member (o, "page", page_names[self->page]);
	json_object_set_string_member (o, "tool", tool_names[self->tool]);
	json_object_set_string_member (o, "soil", editor_ground_soil_name ((guint) self->settings->soil));
	json_object_set_double_member (o, "radius", self->settings->v[SET_RADIUS]);
	json_object_set_double_member (o, "strength", self->settings->v[SET_STRENGTH]);
	json_object_set_double_member (o, "depth", self->settings->v[SET_DEPTH]);
	json_object_set_boolean_member (o, "lines", self->lines);
	return sp_node (o);
}

/* ==========================================================================
 * Widget
 * ========================================================================== */

static gboolean
lrg_editor_ground_panel_step (LrgWidget *widget,
                              gfloat     delta_time)
{
	LrgEditorGroundPanel *self = LRG_EDITOR_GROUND_PANEL (widget);
	LrgWidgetClass       *parent = LRG_WIDGET_CLASS (lrg_editor_ground_panel_parent_class);
	const gboolean        busy = parent->step != NULL && parent->step (widget, delta_time);

	sync_widgets (self);
	return busy;
}

static void
lrg_editor_ground_panel_layout_children (LrgContainer *container)
{
	LrgEditorGroundPanel *self = LRG_EDITOR_GROUND_PANEL (container);

	if (self->scroll != NULL)
		editor_panel_place_column (container, self->top, self->scroll, NULL);
}

static void
lrg_editor_ground_panel_dispose (GObject *object)
{
	LrgEditorGroundPanel *self = LRG_EDITOR_GROUND_PANEL (object);

	if (self->app != NULL && g_object_get_data (G_OBJECT (self->app), PANEL_KEY) == self)
		g_object_set_data (G_OBJECT (self->app), PANEL_KEY, NULL);
	g_clear_weak_pointer (&self->app);
	self->scroll = NULL;
	G_OBJECT_CLASS (lrg_editor_ground_panel_parent_class)->dispose (object);
}

static void
lrg_editor_ground_panel_finalize (GObject *object)
{
	g_object_unref (LRG_EDITOR_GROUND_PANEL (object)->settings);
	G_OBJECT_CLASS (lrg_editor_ground_panel_parent_class)->finalize (object);
}

static void
lrg_editor_ground_panel_class_init (LrgEditorGroundPanelClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_editor_ground_panel_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_editor_ground_panel_finalize;
	LRG_WIDGET_CLASS (klass)->step = lrg_editor_ground_panel_step;
	LRG_CONTAINER_CLASS (klass)->layout_children = lrg_editor_ground_panel_layout_children;
}

static void
lrg_editor_ground_panel_init (LrgEditorGroundPanel *self)
{
	self->settings = g_object_new (GROUND_TYPE_SETTINGS, NULL);
	self->lines = TRUE;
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
new_row (gpointer box)
{
	LrgWidget *row = LRG_WIDGET (lrg_hbox_new ());

	lrg_container_set_spacing (LRG_CONTAINER (row), 2.0f);
	return add_to (box, row);
}

/* A grid with the settings from @first to @last */
static LrgPropertyGrid *
new_grid (LrgEditorGroundPanel *self,
          gpointer              page,
          const gchar          *name,
          guint                 first,
          guint                 last)
{
	LrgObjectPropertySource *source = lrg_object_property_source_new (G_OBJECT (self->settings));
	LrgPropertyGrid         *grid = lrg_property_grid_new ();
	g_autofree GParamSpec  **specs = NULL;
	guint                    n;
	guint                    i;

	specs = g_object_class_list_properties (G_OBJECT_GET_CLASS (self->settings), &n);
	for (i = 0; i < n; i++)
		if (specs[i]->param_id < first || specs[i]->param_id > last)
			lrg_object_property_source_hide_property (source, specs[i]->name);
	lrg_widget_set_name (LRG_WIDGET (grid), name);
	lrg_property_grid_set_label_width (grid, 120.0f);
	lrg_property_grid_set_show_filter (grid, FALSE);
	lrg_property_grid_set_source (grid, LRG_PROPERTY_SOURCE (source));
	return add_to (page, grid);
}

static void
add_tools (LrgEditorGroundPanel *self,
           gpointer              page,
           guint                 first,
           guint                 last)
{
	LrgWidget *row = NULL;
	guint      i;

	for (i = first; i <= last; i++)
	{
		g_autofree gchar *name = g_strconcat ("ground-tool-", tool_names[i], NULL);

		if ((i - first) % 4u == 0)
			row = new_row (page);
		self->tool_chips[i] = add_to (row, editor_chip_new (name, LRG_ICON_NONE, tool_labels[i], on_tool, self));
	}
}

static void
build_pages (LrgEditorGroundPanel *self,
             gpointer              content)
{
	LrgWidget *row = NULL;
	guint      i;

	for (i = 0; i < N_PAGES; i++)
	{
		self->pages[i] = add_to (content, lrg_vbox_new ());
		lrg_container_set_spacing (LRG_CONTAINER (self->pages[i]), 6.0f);
	}
	add_tools (self, self->pages[0], LRG_EDITOR_GROUND_TOOL_SELECT, LRG_EDITOR_GROUND_TOOL_RESTORE);
	(void) add_to (self->pages[0], editor_note_new ("ground-soil-note", "The soil that is laid:"));
	for (i = 0; i < N_SOILS; i++)
	{
		g_autofree gchar *name = g_strconcat ("ground-soil-", editor_ground_soil_name (i), NULL);

		if (i % 3u == 0)
			row = new_row (self->pages[0]);
		self->soil_chips[i] = add_to (row, editor_chip_new (name, LRG_ICON_NONE, soil_title (i), on_soil, self));
	}
	self->grids[0] = new_grid (self, self->pages[0], "ground-brush", SET_RADIUS, SET_SETTLE);
	(void) add_to (new_row (self->pages[0]), editor_chip_new ("ground-clear", LRG_ICON_TRASH, "Clear Its Shape", on_clear, self));

	self->layers = add_to (self->pages[1], editor_rows_new (self->app, "ground-layers", "Point at the ground in the viewport", FALSE));
	self->here = add_to (self->pages[1], editor_rows_new (self->app, "ground-here", "", FALSE));

	add_tools (self, self->pages[2], LRG_EDITOR_GROUND_TOOL_CHARGE, LRG_EDITOR_GROUND_TOOL_WHEEL);
	self->grids[1] = new_grid (self, self->pages[2], "ground-trial-settings", SET_CHARGE, SET_PASSES);
	self->trial = add_to (self->pages[2], editor_rows_new (self->app, "ground-trial", "Nothing is tried", FALSE));
	(void) add_to (new_row (self->pages[2]), editor_chip_new ("ground-drop", LRG_ICON_TRASH, "Drop It", on_drop, self));

	row = new_row (self->pages[3]);
	(void) add_to (row, editor_chip_new ("ground-create", LRG_ICON_PLUS, "Add", on_create, self));
	self->lines_chip = add_to (row, editor_chip_new ("ground-lines", LRG_ICON_EYE, "Outlines", on_lines, self));
	self->facts = add_to (self->pages[3], editor_rows_new (self->app, "ground-facts", "There is no ground", FALSE));
	(void) add_to (self->pages[3], editor_note_new ("ground-masses-note", "Soil where it was shaped:"));
	self->masses = add_to (self->pages[3], editor_rows_new (self->app, "ground-masses", "It is as its component says", FALSE));

	(void) add_to (new_row (self->pages[4]), editor_chip_new ("ground-check", LRG_ICON_REFRESH, "Look Again", on_check, self));
	self->problems = add_to (self->pages[4], editor_rows_new (self->app, "ground-problems", "Nothing is wrong with the ground", TRUE));
}

/* An action that knows what it is about; the panel owns that */
static void
add_doing (LrgEditorGroundPanel *self,
           const gchar          *id,
           const gchar          *label,
           const gchar          *category,
           void                (*activate) (gpointer),
           gboolean            (*enabled) (gpointer),
           gboolean            (*checked) (gpointer),
           guint                 which,
           const gchar          *item)
{
	Doing *doing = g_new0 (Doing, 1);

	doing->panel = self;
	doing->which = which;
	doing->item = item;
	g_object_set_data_full (G_OBJECT (self), id, doing, g_free);
	lrg_editor_actions_add (lrg_editor_app_get_actions (self->app), id, label, category, NULL, activate, enabled, checked, doing);
}

static void
add_actions (LrgEditorGroundPanel *self,
             LrgEditorActions     *actions)
{
	guint                   n;
	const EditorGroundItem *items = editor_ground_items (&n);
	guint                   i;

	lrg_editor_actions_add (actions, "ground.show", "Ground Panel", "View", NULL, a_show, NULL, NULL, self);
	lrg_editor_actions_add (actions, "ground.check", "Check the Ground", "Level", NULL, a_check, has_level, NULL, self);
	lrg_editor_actions_add (actions, "ground.lines", "Show Outlines of Ground and Beds", "View", NULL, a_lines, NULL, lines_checked, self);
	lrg_editor_actions_add (actions, "ground.settle", "Ground Slides to Rest", "Tools", NULL, a_settle, NULL, settle_checked, self);
	lrg_editor_actions_add (actions, "ground.drop", "Drop What Was Tried on the Ground", "Tools", NULL, a_drop, is_tried, NULL, self);
	lrg_editor_actions_add (actions, "ground.clear", "Clear the Shape of the Ground", "Tools", NULL, a_clear, has_shape, NULL, self);
	for (i = 0; i < N_TOOLS; i++)
	{
		g_autofree gchar *id = g_strconcat ("ground.tool-", tool_names[i], NULL);
		g_autofree gchar *label = g_strconcat (i >= LRG_EDITOR_GROUND_TOOL_CHARGE ? "Try on Ground: " : "Ground: ", tool_labels[i], NULL);

		add_doing (self, id, label, "Tools", a_tool, doing_has_ground, tool_checked, i, NULL);
	}
	for (i = 0; i < N_SOILS; i++)
	{
		g_autofree gchar *id = g_strconcat ("ground.soil-", editor_ground_soil_name (i), NULL);
		g_autofree gchar *label = g_strconcat ("Ground Brush Lays ", soil_title (i), NULL);

		add_doing (self, id, label, "Tools", a_soil, NULL, soil_checked, i, NULL);
	}
	for (i = 0; i < n; i++)
	{
		g_autofree gchar *id = NULL;
		g_autofree gchar *label = NULL;

		if (items[i].id == NULL)
			continue;
		id = g_strconcat ("ground.create-", items[i].id + strlen ("ground-"), NULL);
		label = g_strconcat ("Create ", items[i].label, NULL);
		add_doing (self, id, label, "Create", a_create, doing_has_level, NULL, 0, items[i].id);
	}
}

static void
on_settings (LrgEditorGroundPanel *self)
{
	queue_viewports (self);
}

LrgEditorGroundPanel *
lrg_editor_ground_panel_new (LrgEditorApp *app)
{
	const LrgInsets       pad = { 8.0f, 6.0f, 8.0f, 4.0f };
	LrgEditorGroundPanel *self;
	LrgWidget            *content;
	LrgWidget            *row;
	guint                 i;
	gboolean              first;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);

	self = g_object_new (LRG_TYPE_EDITOR_GROUND_PANEL, NULL);
	lrg_widget_set_name (LRG_WIDGET (self), "ground-panel");
	g_set_weak_pointer (&self->app, app);
	/* the first one is that of the editor: it alone has the actions and the method */
	first = g_object_get_data (G_OBJECT (app), PANEL_KEY) == NULL;
	if (first)
		g_object_set_data (G_OBJECT (app), PANEL_KEY, self);

	self->top = LRG_WIDGET (lrg_vbox_new ());
	lrg_container_set_spacing (LRG_CONTAINER (self->top), 4.0f);
	lrg_widget_set_margin (self->top, &pad);
	row = new_row (self->top);
	for (i = 0; i < N_PAGES; i++)
	{
		g_autofree gchar *name = g_strconcat ("ground-page-", page_names[i], NULL);

		self->page_chips[i] = add_to (row, editor_chip_new (name, LRG_ICON_NONE, page_labels[i], on_page, self));
	}
	self->title = add_to (self->top, editor_note_new ("ground-title", ""));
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
	g_signal_connect_object (self->settings, "notify", G_CALLBACK (on_settings), self, G_CONNECT_SWAPPED);
	if (first && app->renderer != NULL)
		editor_ground_set_resolver (app->editor, lrg_editor_scene_renderer_get_runtime_renderer (app->renderer));
	if (first)
		add_actions (self, lrg_editor_app_get_actions (app));
	if (first && app->server != NULL)
		lrg_editor_server_register_method (app->server, "ground.show", m_show, app, NULL);
	sync_widgets (self);
	return self;
}

LrgEditorGroundPanel *
lrg_editor_ground_panel_find (LrgEditorApp *app)
{
	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);
	return g_object_get_data (G_OBJECT (app), PANEL_KEY);
}
