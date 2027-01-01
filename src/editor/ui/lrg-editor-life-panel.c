/* lrg-editor-life-panel.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorLifePanel.
 *
 * What the panel knows is a look (lrg-editor-life.c): of a small copy of the level in
 * which two seconds have passed, made again when the level has been still for a moment,
 * or of the world that plays, four times a second.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#define LRG_EDITOR_PANEL_INTERNAL
#include "lrg-editor-life-panel.h"
#include "lrg-editor-app-private.h"
#include "lrg-editor-console-panel.h"
#include "lrg-editor-fight-view-private.h"
#include "lrg-editor-rows-private.h"
#include "../lrg-editor-life-private.h"
#include "../lrg-editor-server-life-private.h"
#include "../lrg-editor-server-params-private.h"
#include "../lrg-editor-server-private.h"
#include "../../life/lrg-life-component.h"
#include "../../ui/lrg-combo-box.h"
#include "../../ui/lrg-hbox.h"
#include "../../ui/lrg-label.h"
#include "../../ui/lrg-scroll-box.h"
#include "../../ui/lrg-slider.h"
#include "../../ui/lrg-vbox.h"

#define PANEL_KEY  "lrg-editor-life-panel"
#define N_PAGES    6
#define N_OVERLAYS 6
#define STILL_FOR  (600000)      /* us without a change before the level is looked at again */
#define RESTED     (300000)      /* us that the time slider rests before it counts */
#define PATIENCE   (0.15)        /* s: a level that takes longer to read is only looked at when asked */
#define READ_US    (250000)      /* as often as anybody reads a number */
#define SETTLE     (2.0)         /* s that pass in a copy: all have looked round and chosen */
#define LABELS     48u           /* more readings than that hide the level */
#define SCENTS     4000u         /* more circles than that are only a blur */

static const gchar *const page_names[N_PAGES] = { "level", "creatures", "places", "land", "check", "fighters" };
static const gchar *const page_labels[N_PAGES] = { "Level", "Creatures", "Places", "Land", "Check", "Fighters" };
static const gchar *const overlay_labels[N_OVERLAYS] = { "Nothing", "Wants", "Senses", "Scent", "Land", "Fight" };

/* s that a day takes; the last is what the level says itself, when it is none of them */
static const struct { const gchar *label; gdouble seconds; } day_lengths[] = {
	{ "24 hours", 86400.0 }, { "2 hours", 7200.0 }, { "20 minutes", 1200.0 }, { "2 minutes", 120.0 }
};

struct _LrgEditorLifePanel
{
	LrgContainer          parent_instance;

	LrgEditorApp         *app;           /* weak */
	LrgWorld3DRenderer   *runtime;       /* weak */
	gulong                overlay_id;
	LrgDebugDraw         *draw;

	LrgEditorLifePage     page;
	LrgEditorLifeOverlay  overlay;
	EditorFightView      *fight;         /* the page Fighters, NULL while it is not made */
	EditorLifeLook       *look;          /* NULL: nothing is known */
	gboolean              of_play;       /* it is of the world that plays */
	guint                 changed;       /* counts changes of the level */
	guint                 look_of;       /* the one it is of, 0 for none */
	gint64                since;         /* us: when it changed last */
	gint64                read_at;       /* us: when the playing world was read */
	gdouble               took;          /* s the last look took */
	gboolean              asked;         /* for a look, however long it takes */
	gboolean              filled;        /* the lists show the look */

	guint                 chosen;        /* a creature by its number, 0 for that of the node */
	gchar                *node;          /* that was selected last */

	/* the time */
	gdouble               hour;          /* that is looked at instead of the level's own; < 0 for that */
	gdouble               wanted;        /* the hour the slider was moved to, < 0 for none */
	gint64                moved_at;      /* us */
	gboolean              syncing;       /* the widgets are set, not moved by anybody */

	/* widgets */
	LrgWidget            *top;
	LrgWidget            *note;
	LrgWidget            *page_chips[N_PAGES];
	LrgWidget            *scroll;
	LrgWidget            *pages[N_PAGES];
	LrgWidget            *summary;
	LrgWidget            *weather;
	LrgSlider            *time;
	LrgWidget            *time_text;
	LrgWidget            *begin_chip;
	LrgWidget            *pause_chip;
	LrgComboBox          *day;
	LrgWidget            *overlay_chips[N_OVERLAYS];
	LrgWidget            *legend;
	LrgWidget            *why;
	LrgWidget            *needs;
	LrgWidget            *senses;
	LrgWidget            *memories;
	LrgWidget            *ties;
	LrgWidget            *creatures;
	LrgWidget            *places;
	LrgWidget            *regions;
	LrgWidget            *findings;
	LrgWidget            *details[7];    /* what there is only with a selected creature */
};

G_DEFINE_FINAL_TYPE (LrgEditorLifePanel, lrg_editor_life_panel, LRG_TYPE_CONTAINER)

GType
lrg_editor_life_page_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_EDITOR_LIFE_PAGE_LEVEL, "LRG_EDITOR_LIFE_PAGE_LEVEL", "level" },
			{ LRG_EDITOR_LIFE_PAGE_CREATURES, "LRG_EDITOR_LIFE_PAGE_CREATURES", "creatures" },
			{ LRG_EDITOR_LIFE_PAGE_PLACES, "LRG_EDITOR_LIFE_PAGE_PLACES", "places" },
			{ LRG_EDITOR_LIFE_PAGE_LAND, "LRG_EDITOR_LIFE_PAGE_LAND", "land" },
			{ LRG_EDITOR_LIFE_PAGE_CHECK, "LRG_EDITOR_LIFE_PAGE_CHECK", "check" },
			{ LRG_EDITOR_LIFE_PAGE_FIGHTERS, "LRG_EDITOR_LIFE_PAGE_FIGHTERS", "fighters" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgEditorLifePage", values));
	}
	return (GType) type;
}

GType
lrg_editor_life_overlay_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_EDITOR_LIFE_OVERLAY_NONE, "LRG_EDITOR_LIFE_OVERLAY_NONE", "none" },
			{ LRG_EDITOR_LIFE_OVERLAY_WANTS, "LRG_EDITOR_LIFE_OVERLAY_WANTS", "wants" },
			{ LRG_EDITOR_LIFE_OVERLAY_SENSES, "LRG_EDITOR_LIFE_OVERLAY_SENSES", "senses" },
			{ LRG_EDITOR_LIFE_OVERLAY_SCENT, "LRG_EDITOR_LIFE_OVERLAY_SCENT", "scent" },
			{ LRG_EDITOR_LIFE_OVERLAY_LAND, "LRG_EDITOR_LIFE_OVERLAY_LAND", "land" },
			{ LRG_EDITOR_LIFE_OVERLAY_FIGHT, "LRG_EDITOR_LIFE_OVERLAY_FIGHT", "fight" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgEditorLifeOverlay", values));
	}
	return (GType) type;
}

/* ==========================================================================
 * The level
 * ========================================================================== */

static LrgEditor *
editor_of (LrgEditorLifePanel *self)
{
	return self->app != NULL ? self->app->editor : NULL;
}

static LrgWorld3D *
playing_world (LrgEditorLifePanel *self)
{
	if (self->app == NULL || self->app->play == NULL || !lrg_editor_play_session_is_playing (self->app->play))
		return NULL;
	return lrg_editor_play_session_get_world3d (self->app->play);
}

/* What lives in the world that plays; NULL for none. */
static LrgLifeComponent *
playing_life (LrgEditorLifePanel *self)
{
	LrgWorld3D *world = playing_world (self);

	return world != NULL ? lrg_life_component_find (world) : NULL;
}

static LrgNode *
selected_node (LrgEditorLifePanel *self)
{
	return editor_of (self) != NULL ? lrg_editor_selection_get_primary (lrg_editor_get_selection (editor_of (self))) : NULL;
}

static void
queue_viewports (LrgEditorLifePanel *self)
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

/* The one that was picked in the list, else that of the selected node. */
static const EditorLifeCreature *
selected_creature (LrgEditorLifePanel *self)
{
	guint i;

	if (self->look == NULL)
		return NULL;
	for (i = 0; self->chosen != 0 && i < self->look->creatures->len; i++)
		if (g_array_index (self->look->creatures, EditorLifeCreature, i).id == self->chosen)
			return &g_array_index (self->look->creatures, EditorLifeCreature, i);
	return self->node != NULL ? editor_life_look_find (self->look, self->node) : NULL;
}

static void
take_look (LrgEditorLifePanel *self,
           EditorLifeLook     *look,
           gboolean            of_play)
{
	g_autofree gchar *guid = NULL;
	guint             i;

	/* a copy of a level that was changed counts its creatures anew */
	for (i = 0; self->look != NULL && self->chosen != 0 && i < self->look->creatures->len; i++)
	{
		const EditorLifeCreature *c = &g_array_index (self->look->creatures, EditorLifeCreature, i);

		if (c->id == self->chosen && *c->guid != '\0')
			guid = g_strdup (c->guid);
	}
	if (guid != NULL && !of_play && !self->of_play)
	{
		const EditorLifeCreature *c = editor_life_look_find (look, guid);

		self->chosen = c != NULL ? c->id : 0;
	}
	g_clear_pointer (&self->look, editor_life_look_free);
	self->look = look;
	/* the numbers are those of another world */
	if (of_play != self->of_play)
		self->chosen = 0;
	self->of_play = of_play;
	self->filled = FALSE;
	queue_viewports (self);
}

static gboolean
look_now (LrgEditorLifePanel  *self,
          GError             **error)
{
	const gint64    began = g_get_monotonic_time ();
	EditorLifeLook *look;

	self->look_of = self->changed;
	self->asked = FALSE;
	look = editor_life_look (editor_of (self), editor_app_base_dir (self->app), self->hour, SETTLE, error);
	self->took = (gdouble) (g_get_monotonic_time () - began) * 1e-6;
	take_look (self, look, FALSE);
	return look != NULL;
}

/* Swapped: the signals it hears have different arguments. */
static void
on_level_changed (LrgEditorLifePanel *self)
{
	self->changed++;
	self->since = g_get_monotonic_time ();
}

static void
on_level_replaced (LrgEditorLifePanel *self)
{
	self->hour = -1.0;
	self->wanted = -1.0;
	self->chosen = 0;
	on_level_changed (self);
}

/* Goes on to the next time that it is @hour: the time only runs forward. */
static void
skip_to (LrgEditorLifePanel *self,
         gdouble             hour)
{
	LrgLifeComponent *life = playing_life (self);
	LrgWorldClock    *clock = life != NULL ? lrg_life_component_get_clock (life) : NULL;
	gdouble           ahead;

	if (clock == NULL)
		return;
	ahead = hour - lrg_world_clock_get_hours (clock);
	if (ahead < 0.0)
		ahead += 24.0;
	lrg_world_clock_skip (clock, ahead * 3600.0);
}

/* What the slider was moved to counts once it rests. */
static void
use_slider (LrgEditorLifePanel *self,
            gint64              now)
{
	if (self->wanted < 0.0 || now - self->moved_at < RESTED)
		return;
	if (playing_world (self) != NULL)
	{
		skip_to (self, self->wanted);
		self->read_at = 0;
	}
	else
	{
		self->hour = self->wanted;
		self->asked = TRUE;
	}
	self->wanted = -1.0;
}

/* Once a frame, whichever panel is shown. */
void
editor_life_panel_tick (LrgEditorApp *app)
{
	LrgEditorLifePanel *self = lrg_editor_life_panel_find (app);
	const gint64        now = g_get_monotonic_time ();
	LrgNode            *node;
	gboolean            wanted;
	gboolean            shown;
	LrgWorld3D         *world;

	if (self == NULL)
		return;
	shown = editor_app_panel_is_shown (app, LRG_EDITOR_LIFE_PANEL_ID);
	world = lrg_editor_get_level (app->editor) != NULL ? playing_world (self) : NULL;
	editor_fight_view_tick (self->fight, world, self->changed, now - self->since,
	                        self->overlay == LRG_EDITOR_LIFE_OVERLAY_FIGHT || (shown && self->page == LRG_EDITOR_LIFE_PAGE_FIGHTERS));
	if (lrg_editor_get_level (app->editor) == NULL)
	{
		if (self->look != NULL)
			take_look (self, NULL, FALSE);
		return;
	}
	/* whoever selects a node means that, not what was picked in the list before */
	node = selected_node (self);
	if (g_strcmp0 (self->node, node != NULL ? lrg_node_get_guid (node) : NULL) != 0)
	{
		g_free (self->node);
		self->node = g_strdup (node != NULL ? lrg_node_get_guid (node) : NULL);
		self->chosen = 0;
		self->filled = FALSE;
		if (self->overlay != LRG_EDITOR_LIFE_OVERLAY_NONE)
			queue_viewports (self);
	}
	use_slider (self, now);
	/* the page Fighters has a look of its own */
	wanted = self->asked || (self->overlay != LRG_EDITOR_LIFE_OVERLAY_NONE && self->overlay != LRG_EDITOR_LIFE_OVERLAY_FIGHT) || (shown && self->page != LRG_EDITOR_LIFE_PAGE_FIGHTERS);
	if (world != NULL)
	{
		if (wanted && (!self->of_play || now - self->read_at >= READ_US))
		{
			self->read_at = now;
			self->asked = FALSE;
			take_look (self, editor_life_read (world), TRUE);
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
 * Words and colours
 * ========================================================================== */

static const gchar *const need_names[LRG_LIFE_N_NEEDS] = { "Food", "Water", "Sleep", "Warmth", "Safety", "Company", "Duty" };

/* One for each need, told apart on grass and on asphalt. */
static GrlColor
color_of_need (LrgLifeNeed need)
{
	static const guint8 colors[LRG_LIFE_N_NEEDS][3] = {
		{ 120, 200, 80 }, { 70, 150, 255 }, { 160, 130, 235 }, { 250, 160, 50 }, { 245, 65, 55 }, { 240, 130, 200 }, { 230, 220, 120 }
	};
	GrlColor c;

	c.r = colors[need][0];
	c.g = colors[need][1];
	c.b = colors[need][2];
	c.a = 255;
	return c;
}

static GrlColor
gray (void)
{
	GrlColor c = { 140, 140, 150, 255 };

	return c;
}

static GrlColor
color_of_place (const gchar *kind)
{
	static const struct { const gchar *kind; LrgLifeNeed need; } known[] = {
		{ "water", LRG_LIFE_NEED_WATER }, { "bed", LRG_LIFE_NEED_SLEEP }, { "shelter", LRG_LIFE_NEED_WARMTH }, { "work", LRG_LIFE_NEED_DUTY }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (known); i++)
		if (g_strcmp0 (known[i].kind, kind) == 0)
			return color_of_need (known[i].need);
	/* anything else is somebody's food */
	return color_of_need (LRG_LIFE_NEED_FOOD);
}

static GrlColor
color_of_creature (const EditorLifeCreature *c)
{
	return !c->now.alive || c->now.action == LRG_LIFE_ACTION_STAND || c->now.action == LRG_LIFE_ACTION_WANDER ? gray () : color_of_need (c->now.need);
}

static gdouble
distance (const gdouble *a,
          const gdouble *b)
{
	return sqrt ((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

static gchar *
senses_text (LrgLifeSense how)
{
	static const gchar *const words[] = { "sees", "hears", "smells", "feels", "was told" };
	g_autoptr(GString)        text = g_string_new (NULL);
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (words); i++)
		if (((guint) how & (1u << i)) != 0)
			g_string_append_printf (text, "%s%s", text->len > 0 ? ", " : "", words[i]);
	return g_strdup (text->len > 0 ? text->str : "remembers");
}

static gchar *
clock_text (gdouble hours)
{
	const guint minutes = (guint) floor (CLAMP (hours, 0.0, 23.9999) * 60.0 + 1e-6);

	return g_strdup_printf ("%02u:%02u", minutes / 60u, minutes % 60u);
}

/* ==========================================================================
 * The lists
 * ========================================================================== */

static void
fill_creature (LrgEditorLifePanel *self)
{
	const EditorLifeCreature *c = selected_creature (self);
	g_autofree gchar         *text = NULL;
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (self->details); i++)
		lrg_widget_set_visible (self->details[i], c != NULL);
	if (c == NULL)
	{
		editor_note_set (self->why, self->look != NULL && self->look->creatures->len > 0 ? "Select a creature to read its mind" : "");
		return;
	}
	text = g_strdup_printf ("%s %s.", c->name, c->why != NULL ? c->why : "is there");
	editor_note_set (self->why, text);
	editor_rows_begin (self->needs);
	for (i = 0; i < LRG_LIFE_N_NEEDS; i++)
	{
		EditorRow *row = editor_rows_add (self->needs, need_names[i], NULL, "%.0f %%", 100.0 * c->now.needs[i]);

		row->bar = (gfloat) c->now.needs[i];
		row->dot = color_of_need ((LrgLifeNeed) i);
	}
	editor_rows_add (self->needs, "Health", NULL, "%.0f %%", 100.0 * c->now.health)->dot = editor_ramp (1.0 - c->now.health);
	editor_rows_add (self->needs, "Breath", NULL, "%.0f %%", 100.0 * c->now.breath)->dot = editor_ramp (1.0 - c->now.breath);
	(void) editor_rows_add (self->needs, "Speed", NULL, "%.1f m/s", hypot (c->now.velocity[0], c->now.velocity[2]));
	(void) editor_rows_add (self->needs, "Air around it", NULL, "%.1f °C", c->now.there.temperature - 273.15);
	if (c->place != NULL)
		(void) editor_rows_add (self->needs, "Place", NULL, "%s, %.0f m", c->place, distance (c->now.position, c->now.goal));
	if (c->leader != NULL)
		(void) editor_rows_add (self->needs, "Follows", NULL, "%s", c->leader);
	if (c->now.routine != NULL)
		(void) editor_rows_add (self->needs, "Routine", NULL, "%s: %s", c->now.routine, c->now.task != NULL ? c->now.task : "what it needs");
	editor_rows_end (self->needs);

	editor_rows_begin (self->senses);
	for (i = 0; i < c->n_percepts; i++)
	{
		const LrgLifePercept *is = &c->percepts[i].is;
		g_autofree gchar     *how = senses_text (is->how);
		EditorRow            *row = editor_rows_add (self->senses, c->percepts[i].name, NULL, "%s  %.0f m  %.0f %%", how,
		                                             distance (c->now.position, is->position), 100.0 * is->certainty);

		row->dot = editor_ramp (is->fear);
		row->id = is->who;
	}
	editor_rows_end (self->senses);

	editor_rows_begin (self->memories);
	for (i = 0; i < c->n_memories; i++)
	{
		const EditorLifeMemory *m = &c->memories[i];
		g_autofree gchar       *what = m->name != NULL && strcmp (m->name, m->is.kind) != 0 ? g_strdup_printf ("%s: %s", m->is.kind, m->name)
		                               : m->place != NULL && strcmp (m->place, m->is.kind) != 0 ? g_strdup_printf ("%s: %s", m->is.kind, m->place)
		                               : g_strdup (m->is.kind);
		EditorRow              *row = editor_rows_add (self->memories, what, NULL, "%s%.1f h ago", m->is.told ? "was told, " : "", m->is.age);

		row->bar = (gfloat) m->is.strength;
	}
	editor_rows_end (self->memories);

	editor_rows_begin (self->ties);
	for (i = 0; i < c->n_ties; i++)
		editor_rows_add (self->ties, c->ties[i].name, NULL, "%s  %+.2f", c->ties[i].opinion > 0.5 ? "friend" : c->ties[i].opinion < -0.5 ? "grudge" : "knows",
		                 c->ties[i].opinion)->dot = editor_ramp (0.5 - 0.5 * c->ties[i].opinion);
	editor_rows_end (self->ties);
}

static void
fill_lists (LrgEditorLifePanel *self)
{
	EditorLifeLook           *look = self->look;
	const gboolean            known = look != NULL;
	const EditorLifeCreature *chosen = selected_creature (self);
	g_autofree gchar         *summary = NULL;
	g_autofree gchar         *weather = NULL;
	guint                     i;
	guint                     k;

	editor_rows_begin (self->creatures);
	for (i = 0; known && i < look->creatures->len; i++)
	{
		const EditorLifeCreature *c = &g_array_index (look->creatures, EditorLifeCreature, i);
		g_autofree gchar         *text = g_strdup_printf ("%s%s", c == chosen ? "▸ " : "", c->name);
		EditorRow                *row = editor_rows_add (self->creatures, text, c->guid, "%s", c->now.alive ? sp_nick (LRG_TYPE_LIFE_ACTION, (gint) c->now.action) : "dead");

		row->id = c->id;
		row->dot = color_of_creature (c);
		row->bar = c->now.alive ? (gfloat) c->now.needs[c->now.need] : -1.0f;
	}
	editor_rows_end (self->creatures);

	editor_rows_begin (self->places);
	for (i = 0; known && i < look->places->len; i++)
	{
		const EditorLifePlace *place = &g_array_index (look->places, EditorLifePlace, i);
		g_autofree gchar      *seats = place->is.seats > 0 ? g_strdup_printf ("%u of %u", place->users, place->is.seats) : g_strdup_printf ("%u there", place->users);
		g_autofree gchar      *amount = place->is.amount >= 0.0 ? g_strdup_printf ("  %.3g kg", place->is.amount) : g_strdup ("");
		EditorRow             *row = editor_rows_add (self->places, place->name, place->guid, "%s%s%s%s  %s%s", strcmp (place->name, place->is.kind) != 0 ? place->is.kind : "",
		                                              place->is.owner != NULL ? " of " : "", place->is.owner != NULL ? place->is.owner : "",
		                                              "", seats, amount);

		row->dot = color_of_place (place->is.kind);
		if (place->is.amount >= 0.0 && place->is.most > 0.0)
			row->bar = (gfloat) MIN (place->is.amount / place->is.most, 1.0);
	}
	editor_rows_end (self->places);

	editor_rows_begin (self->regions);
	for (i = 0; known && i < look->regions->len; i++)
	{
		const EditorLifeRegion *region = &g_array_index (look->regions, EditorLifeRegion, i);
		EditorRow              *row = editor_rows_add (self->regions, region->is.name, region->guid, "%.0f of %.0f kg %s%s", region->is.amount, region->is.most,
		                                               region->is.food != NULL ? region->is.food : "", region->near_by ? "" : "  far");

		row->dot = region->near_by ? color_of_need (LRG_LIFE_NEED_FOOD) : gray ();
		if (region->is.most > 0.0)
			row->bar = (gfloat) MIN (region->is.amount / region->is.most, 1.0);
		for (k = 0; k < region->n_herds; k++)
		{
			g_autofree gchar *text = g_strdup_printf ("    %s", region->herds[k].species);

			editor_rows_add (self->regions, text, region->guid, "%u, fed %.0f %%", region->herds[k].n, 100.0 * region->herds[k].fed)->dot
				= editor_ramp (1.0 - region->herds[k].fed);
		}
	}
	editor_rows_end (self->regions);

	editor_rows_begin (self->findings);
	for (i = 0; known && i < look->findings->len; i++)
	{
		static const gdouble     hues[] = { 0.0, 0.66, 1.0 };
		const EditorLifeFinding *finding = &g_array_index (look->findings, EditorLifeFinding, i);

		editor_rows_add (self->findings, finding->text, finding->guid, "%s", "")->dot = editor_ramp (hues[finding->weight]);
	}
	editor_rows_end (self->findings);

	if (!known)
		summary = g_strdup ("");
	else if (!look->has_life)
		summary = g_strdup ("Nothing lives in this level yet. Create > Living World adds the first creature.");
	else
	{
		guint alive = 0;
		guint bred = 0;

		for (i = 0; i < look->creatures->len; i++)
		{
			alive += g_array_index (look->creatures, EditorLifeCreature, i).now.alive ? 1u : 0u;
			bred += *g_array_index (look->creatures, EditorLifeCreature, i).guid == '\0' ? 1u : 0u;
		}
		summary = g_strdup_printf ("%u creatures live here, %u of them from regions. %u places, %u regions.%s", alive, bred, look->places->len, look->regions->len,
		                           self->of_play ? "" : " This is two seconds after the level begins; play it to see the rest.");
	}
	editor_note_set (self->summary, summary);
	if (known && look->has_life)
	{
		static const gchar *const days[7] = { "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday" };

		weather = g_strdup_printf ("%s, %04u-%02u-%02u. %.1f °C, wind %.1f m/s, rain %.1f mm an hour.", days[(look->weekday + 6u) % 7u], look->year, look->month, look->day,
		                           look->weather.temperature - 273.15, hypot (look->weather.wind[0], look->weather.wind[2]), look->weather.rain * 3.6e6);
	}
	editor_note_set (self->weather, weather != NULL ? weather : "");
	fill_creature (self);
}

static void
sync_time (LrgEditorLifePanel *self)
{
	const gboolean    known = self->look != NULL && self->look->has_life;
	const gdouble     hours = self->wanted >= 0.0 ? self->wanted : known ? self->look->hours : 0.0;
	g_autofree gchar *clock = clock_text (hours);
	g_autofree gchar *text = NULL;
	guint             i;

	self->syncing = TRUE;
	/* a slider that somebody holds is not pulled out of the hand */
	if (self->wanted < 0.0)
		lrg_slider_set_value (self->time, hours);
	for (i = 0; known && i < G_N_ELEMENTS (day_lengths); i++)
		if (fabs (self->look->day_length - day_lengths[i].seconds) < 0.5)
			break;
	if (known && lrg_combo_box_get_selected (self->day) != (i < G_N_ELEMENTS (day_lengths) ? (gint) i : -1))
		lrg_combo_box_set_selected (self->day, i < G_N_ELEMENTS (day_lengths) ? (gint) i : -1);
	self->syncing = FALSE;
	text = g_strdup_printf ("%s%s", clock, self->of_play ? self->look != NULL && self->look->paused ? ", stands still" : ", plays" : self->hour >= 0.0 ? ", only looked at" : "");
	editor_note_set (self->time_text, text);
	lrg_widget_set_visible (self->begin_chip, !self->of_play && self->hour >= 0.0);
	lrg_widget_set_visible (self->pause_chip, self->of_play);
	editor_chip_set_checked (self->pause_chip, self->look != NULL && self->look->paused);
}

static void
sync_widgets (LrgEditorLifePanel *self)
{
	static const gchar *const legends[N_OVERLAYS] = {
		"", "What each does, and a line to where it goes. The colour is the need behind it, as in the list of one creature.",
		"Lines to what each has noticed, from blue, harmless, to red, feared. The selected one shows how far it sees by day.",
		"Circles are puffs in the air, crosses are marks on the ground; from blue, faint, to red, the strongest here.",
		"Places, regions, lines from each creature to its home, and rings around herds.",
		"Who fights, coloured by what they do, footprints, and rings for smoke. Of the selected one: red to whom they see, orange how far they shoot, green their cover."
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
	for (i = 0; i < N_OVERLAYS; i++)
		editor_chip_set_checked (self->overlay_chips[i], (guint) self->overlay == i);
	editor_note_set (self->legend, legends[self->overlay]);
	behind = self->page != LRG_EDITOR_LIFE_PAGE_FIGHTERS && !self->of_play && lrg_editor_get_level (editor_of (self)) != NULL && self->look_of != self->changed;
	editor_note_set (self->note, behind && self->took > PATIENCE ? "The level has changed. It takes long to read, so it is read when asked: Check" : "");
	if (!self->filled)
	{
		self->filled = TRUE;
		fill_lists (self);
	}
	sync_time (self);
}

/* ==========================================================================
 * In the viewports
 * ========================================================================== */

static GrlVector3
vec (const gdouble *at,
     gdouble        up)
{
	GrlVector3 v;

	v.x = (gfloat) at[0];
	v.y = (gfloat) (at[1] + up);
	v.z = (gfloat) at[2];
	return v;
}

/* A box as large as it is, and where it looks: while a level is edited nobody else
 * draws an animal. */
static void
draw_body (LrgDebugDraw             *draw,
           const EditorLifeCreature *c,
           const GrlColor           *color)
{
	const gdouble *look = c->now.heading;
	const gdouble  length = MAX (c->length, 0.1);
	const gdouble  height = MAX (c->height, 0.1);
	GrlVector3     half;
	GrlVector3     from = vec (c->now.position, height);
	GrlVector3     to;
	gfloat         m[16];

	/* its x is where it looks */
	memset (m, 0, sizeof m);
	m[0] = (gfloat) look[0];
	m[2] = (gfloat) look[2];
	m[5] = 1.0f;
	m[8] = (gfloat) -look[2];
	m[10] = (gfloat) look[0];
	m[12] = (gfloat) c->now.position[0];
	m[13] = (gfloat) (c->now.position[1] + 0.5 * height);
	m[14] = (gfloat) c->now.position[2];
	m[15] = 1.0f;
	half.x = (gfloat) (0.5 * length);
	half.y = (gfloat) (0.5 * height);
	/* its width is not known: a third of its length is about right for four legs and two */
	half.z = (gfloat) MAX (length / 6.0, 0.05);
	lrg_debug_draw_oriented_box (draw, m, &half, color, 0.0f);
	to = from;
	to.x += (gfloat) (look[0] * length);
	to.z += (gfloat) (look[2] * length);
	lrg_debug_draw_line (draw, &from, &to, color, 0.0f);
}

static void
draw_circle (LrgDebugDraw   *draw,
             const gdouble  *at,
             gdouble         radius,
             const GrlColor *color)
{
	const GrlVector3 up = { 0.0f, 1.0f, 0.0f };
	const GrlVector3 center = vec (at, 0.05);

	lrg_debug_draw_circle (draw, &center, &up, (gfloat) radius, color, 0.0f);
}

/* What it can see by day, on the ground. */
static void
draw_sight (LrgDebugDraw             *draw,
            const EditorLifeCreature *c)
{
	const GrlColor color = { 235, 235, 160, 255 };
	const gdouble  half = 0.5 * MIN (c->field, 360.0) * G_PI / 180.0;
	const gdouble  middle = atan2 (c->now.heading[2], c->now.heading[0]);
	GrlVector3     points[34];
	guint          n = 0;
	guint          i;

	if (c->field < 360.0)
		points[n++] = vec (c->now.position, 0.05);
	for (i = 0; i <= 32; i++)
	{
		const gdouble a = middle + half * ((gdouble) i / 16.0 - 1.0);

		points[n] = vec (c->now.position, 0.05);
		points[n].x += (gfloat) (c->sight * cos (a));
		points[n++].z += (gfloat) (c->sight * sin (a));
	}
	lrg_debug_draw_polyline (draw, points, n, TRUE, &color, 0.0f);
}

static void
draw_wants (LrgDebugDraw             *draw,
            const EditorLifeCreature *c)
{
	const GrlColor color = color_of_creature (c);
	GrlVector3     from = vec (c->now.position, 0.5 * c->height);
	GrlVector3     to = vec (c->now.goal, 0.05);

	if (c->now.alive && c->now.pace > 0.0 && distance (c->now.position, c->now.goal) > 0.3)
		lrg_debug_draw_arrow (draw, &from, &to, 0.3f, &color, 0.0f);
}

static void
draw_senses (LrgDebugDraw             *draw,
             const EditorLifeCreature *c)
{
	guint i;

	for (i = 0; i < c->n_percepts; i++)
	{
		const LrgLifePercept *is = &c->percepts[i].is;
		const GrlColor        color = editor_ramp (is->fear);
		GrlVector3            from = vec (c->now.position, 0.9 * c->height);
		GrlVector3            to = vec (is->position, 0.5);

		lrg_debug_draw_line (draw, &from, &to, &color, 0.0f);
		lrg_debug_draw_point (draw, &to, 0.4f, &color, 0.0f);
	}
}

static void
draw_scents (LrgEditorLifePanel *self,
             LrgDebugDraw       *draw)
{
	GArray *lists[2];
	guint   k;
	guint   i;

	lists[0] = self->look->puffs;
	lists[1] = self->look->marks;
	for (k = 0; k < 2; k++)
	{
		const guint every = lists[k]->len / SCENTS + 1u;
		gfloat      most = 1e-20f;

		for (i = 0; i < lists[k]->len; i++)
			most = MAX (most, g_array_index (lists[k], EditorLifeScent, i).strength);
		for (i = 0; i < lists[k]->len; i += every)
		{
			const EditorLifeScent *scent = &g_array_index (lists[k], EditorLifeScent, i);
			/* noses go by powers of ten: three of them from the first colour to the last */
			const GrlColor         color = editor_ramp (1.0 + log10 (MAX (scent->strength / most, 1e-3f)) / 3.0);
			const gdouble          at[3] = { scent->at[0], scent->at[1], scent->at[2] };
			const GrlVector3       point = vec (at, 0.05);

			if (k == 0)
				draw_circle (draw, at, MAX (scent->width, 0.1f), &color);
			else
				lrg_debug_draw_point (draw, &point, 0.3f, &color, 0.0f);
		}
	}
}

static void
draw_land (LrgEditorLifePanel *self,
           LrgDebugDraw       *draw)
{
	const GrlColor pale = { 200, 200, 210, 255 };
	GArray        *all = self->look->creatures;
	guint          i;
	guint          k;

	for (i = 0; i < self->look->places->len; i++)
	{
		const EditorLifePlace *place = &g_array_index (self->look->places, EditorLifePlace, i);
		const GrlColor         color = color_of_place (place->is.kind);

		draw_circle (draw, place->is.position, place->is.radius, &color);
	}
	for (i = 0; i < self->look->regions->len; i++)
	{
		const EditorLifeRegion *region = &g_array_index (self->look->regions, EditorLifeRegion, i);

		draw_circle (draw, region->is.position, region->is.radius, &pale);
	}
	for (i = 0; i < all->len; i++)
	{
		const EditorLifeCreature *c = &g_array_index (all, EditorLifeCreature, i);
		const GrlColor            home = color_of_need (LRG_LIFE_NEED_COMPANY);
		GrlVector3                from = vec (c->now.position, 0.05);
		GrlVector3                to = vec (c->home, 0.05);
		gdouble                   middle[3] = { 0.0, 0.0, 0.0 };
		gdouble                   radius = 0.0;
		guint                     n = 0;

		if (!c->now.alive)
			continue;
		if (distance (c->now.position, c->home) > 1.0)
			lrg_debug_draw_line (draw, &from, &to, &pale, 0.0f);
		/* a ring for each herd, drawn for the one that leads it */
		if (c->now.herd != c->id)
			continue;
		for (k = 0; k < all->len; k++)
		{
			const EditorLifeCreature *m = &g_array_index (all, EditorLifeCreature, k);

			if (m->now.herd != c->id || !m->now.alive)
				continue;
			middle[0] += m->now.position[0];
			middle[1] += m->now.position[1];
			middle[2] += m->now.position[2];
			n++;
		}
		if (n < 2)
			continue;
		middle[0] /= n;
		middle[1] /= n;
		middle[2] /= n;
		for (k = 0; k < all->len; k++)
		{
			const EditorLifeCreature *m = &g_array_index (all, EditorLifeCreature, k);

			if (m->now.herd == c->id && m->now.alive)
				radius = MAX (radius, distance (middle, m->now.position));
		}
		draw_circle (draw, middle, radius + 1.0, &home);
	}
}

guint
lrg_editor_life_panel_record_overlay (LrgEditorLifePanel *self,
                                      LrgDebugDraw       *draw)
{
	const EditorLifeCreature *chosen;
	guint                     i;

	g_return_val_if_fail (LRG_IS_EDITOR_LIFE_PANEL (self), 0);
	g_return_val_if_fail (LRG_IS_DEBUG_DRAW (draw), 0);

	lrg_debug_draw_clear (draw);
	if (self->overlay == LRG_EDITOR_LIFE_OVERLAY_FIGHT)
		return editor_fight_view_draw (self->fight, draw);
	if (self->overlay == LRG_EDITOR_LIFE_OVERLAY_NONE || self->look == NULL)
		return 0;
	chosen = selected_creature (self);
	lrg_debug_draw_push (draw);
	/* grass and hills hide what is wanted most */
	lrg_debug_draw_set_depth_test (draw, FALSE);
	lrg_debug_draw_set_thickness (draw, 2.0f);
	for (i = 0; i < self->look->creatures->len; i++)
	{
		const EditorLifeCreature *c = &g_array_index (self->look->creatures, EditorLifeCreature, i);
		const GrlColor            color = color_of_creature (c);

		draw_body (draw, c, &color);
		if (self->overlay == LRG_EDITOR_LIFE_OVERLAY_WANTS)
			draw_wants (draw, c);
		else if (self->overlay == LRG_EDITOR_LIFE_OVERLAY_SENSES && (chosen == NULL || chosen == c))
			draw_senses (draw, c);
	}
	if (self->overlay == LRG_EDITOR_LIFE_OVERLAY_SENSES && chosen != NULL)
		draw_sight (draw, chosen);
	else if (self->overlay == LRG_EDITOR_LIFE_OVERLAY_SCENT)
		draw_scents (self, draw);
	else if (self->overlay == LRG_EDITOR_LIFE_OVERLAY_LAND)
		draw_land (self, draw);
	lrg_debug_draw_pop (draw);
	return lrg_debug_draw_get_count (draw);
}

static void
on_runtime_draw_overlay (GObject  *runtime,
                         gpointer  view,
                         gpointer  user_data)
{
	LrgEditorLifePanel *self = LRG_EDITOR_LIFE_PANEL (user_data);

	if (self->overlay == LRG_EDITOR_LIFE_OVERLAY_NONE)
		return;
	if (lrg_editor_life_panel_record_overlay (self, self->draw) > 0)
		lrg_debug_draw_draw_3d (self->draw);
	lrg_debug_draw_end_frame (self->draw);
}

typedef struct
{
	LrgPaintList        *list;
	LrgTheme            *theme;
	const LrgEditorView *view;
	gfloat               ox;
	gfloat               oy;
	gfloat               scale;
	GArray              *taken;
	guint                n;
} Labels;

static void
label (Labels         *labels,
       const gdouble  *at,
       gdouble         up,
       const GrlColor *color,
       const gchar    *text)
{
	gfloat point[3];
	gfloat x;
	gfloat y;

	point[0] = (gfloat) at[0];
	point[1] = (gfloat) (at[1] + up);
	point[2] = (gfloat) at[2];
	if (labels->n >= LABELS || !lrg_editor_view_project (labels->view, point, &x, &y, NULL))
		return;
	if (editor_paint_reading (labels->list, labels->theme, text, color, labels->ox + x * labels->scale, labels->oy + y * labels->scale, labels->taken))
		labels->n++;
}

guint
lrg_editor_life_panel_paint (LrgEditorLifePanel  *self,
                             LrgPaintList        *list,
                             LrgTheme            *theme,
                             const LrgEditorView *view,
                             gfloat               ox,
                             gfloat               oy,
                             gfloat               scale)
{
	const EditorLifeCreature *chosen;
	g_autoptr(GArray)         taken = NULL;
	Labels                    labels;
	guint                     i;

	g_return_val_if_fail (LRG_IS_EDITOR_LIFE_PANEL (self), 0);
	g_return_val_if_fail (list != NULL && theme != NULL && view != NULL, 0);

	if (self->overlay == LRG_EDITOR_LIFE_OVERLAY_FIGHT)
		return editor_fight_view_paint (self->fight, list, theme, view, ox, oy, scale);
	if (self->overlay == LRG_EDITOR_LIFE_OVERLAY_NONE || self->look == NULL)
		return 0;
	taken = g_array_new (FALSE, FALSE, sizeof (gfloat));
	labels.list = list;
	labels.theme = theme;
	labels.view = view;
	labels.ox = ox;
	labels.oy = oy;
	labels.scale = scale;
	labels.taken = taken;
	labels.n = 0;
	chosen = selected_creature (self);
	/* what is selected first, for it is always to be read */
	if (chosen != NULL)
	{
		const GrlColor    color = color_of_creature (chosen);
		g_autofree gchar *text = g_strdup_printf ("%s %s", chosen->name, chosen->why != NULL ? chosen->why : "");

		label (&labels, chosen->now.position, chosen->height, &color, text);
		for (i = 0; self->overlay == LRG_EDITOR_LIFE_OVERLAY_SENSES && i < chosen->n_percepts; i++)
		{
			const LrgLifePercept *is = &chosen->percepts[i].is;
			const GrlColor        fear = editor_ramp (is->fear);
			g_autofree gchar     *how = senses_text (is->how);
			g_autofree gchar     *line = g_strdup_printf ("%s %s", how, chosen->percepts[i].name);

			label (&labels, is->position, 0.5, &fear, line);
		}
	}
	for (i = 0; self->overlay == LRG_EDITOR_LIFE_OVERLAY_LAND && i < self->look->places->len; i++)
	{
		const EditorLifePlace *place = &g_array_index (self->look->places, EditorLifePlace, i);
		const GrlColor         color = color_of_place (place->is.kind);

		label (&labels, place->is.position, 0.0, &color, place->name);
	}
	for (i = 0; self->overlay == LRG_EDITOR_LIFE_OVERLAY_LAND && i < self->look->regions->len; i++)
	{
		const GrlColor pale = { 200, 200, 210, 255 };

		label (&labels, g_array_index (self->look->regions, EditorLifeRegion, i).is.position, 0.0, &pale, g_array_index (self->look->regions, EditorLifeRegion, i).is.name);
	}
	for (i = 0; self->overlay != LRG_EDITOR_LIFE_OVERLAY_SCENT && i < self->look->creatures->len; i++)
	{
		const EditorLifeCreature *c = &g_array_index (self->look->creatures, EditorLifeCreature, i);
		const GrlColor            color = color_of_creature (c);
		g_autofree gchar         *text = NULL;

		if (c == chosen)
			continue;
		text = self->overlay == LRG_EDITOR_LIFE_OVERLAY_WANTS
		       ? g_strdup_printf ("%s: %s", c->name, c->now.alive ? sp_nick (LRG_TYPE_LIFE_ACTION, (gint) c->now.action) : "dead") : g_strdup (c->name);
		label (&labels, c->now.position, c->height, &color, text);
	}
	return labels.n;
}

/* ==========================================================================
 * Pages, overlays, actions
 * ========================================================================== */

LrgEditorLifePage
lrg_editor_life_panel_get_page (LrgEditorLifePanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_LIFE_PANEL (self), LRG_EDITOR_LIFE_PAGE_LEVEL);
	return self->page;
}

void
lrg_editor_life_panel_set_page (LrgEditorLifePanel *self,
                                LrgEditorLifePage   page)
{
	g_return_if_fail (LRG_IS_EDITOR_LIFE_PANEL (self));
	g_return_if_fail ((guint) page < N_PAGES);

	self->page = page;
	sync_widgets (self);
}

LrgEditorLifeOverlay
lrg_editor_life_panel_get_overlay (LrgEditorLifePanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_LIFE_PANEL (self), LRG_EDITOR_LIFE_OVERLAY_NONE);
	return self->overlay;
}

void
lrg_editor_life_panel_set_overlay (LrgEditorLifePanel   *self,
                                   LrgEditorLifeOverlay  overlay)
{
	g_return_if_fail (LRG_IS_EDITOR_LIFE_PANEL (self));
	g_return_if_fail ((guint) overlay < N_OVERLAYS);

	self->overlay = overlay;
	sync_widgets (self);
	queue_viewports (self);
}

static void
on_page (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorLifePanel *self = user_data;
	guint               i;

	for (i = 0; i < N_PAGES; i++)
		if (self->page_chips[i] == chip)
			lrg_editor_life_panel_set_page (self, (LrgEditorLifePage) i);
}

static void
on_overlay (LrgWidget *chip,
            gpointer   user_data)
{
	LrgEditorLifePanel *self = user_data;
	guint               i;

	for (i = 0; i < N_OVERLAYS; i++)
		if (self->overlay_chips[i] == chip)
			lrg_editor_life_panel_set_overlay (self, (LrgEditorLifeOverlay) i);
}

static void
choose (LrgEditorLifePanel *self,
        guint               id)
{
	LrgNode *node = selected_node (self);

	/* the click has selected its node already, which is not to undo the choice */
	g_free (self->node);
	self->node = g_strdup (node != NULL ? lrg_node_get_guid (node) : NULL);
	self->chosen = id;
	self->filled = FALSE;
	queue_viewports (self);
}

static void
on_creature (guint    id,
             gpointer user_data)
{
	LrgEditorLifePanel *self = user_data;
	guint               i;

	/* what was noticed may be no creature, and somebody told of may be gone */
	for (i = 0; self->look != NULL && i < self->look->creatures->len; i++)
		if (g_array_index (self->look->creatures, EditorLifeCreature, i).id == id)
			choose (self, id);
}

static void
on_time (LrgSlider *slider,
         gpointer   user_data)
{
	LrgEditorLifePanel *self = user_data;

	if (self->syncing || self->look == NULL || !self->look->has_life)
		return;
	self->wanted = CLAMP (lrg_slider_get_value (slider), 0.0, 23.9999);
	self->moved_at = g_get_monotonic_time ();
}

/* One property of the life3d of the level, as one step to undo. */
static gboolean
set_of_life (LrgEditorLifePanel *self,
             const gchar        *property,
             gdouble             number)
{
	guint          component = 0;
	LrgNode       *node = editor_of (self) != NULL ? editor_life_find_node (editor_of (self), &component) : NULL;
	g_auto(GValue) value = G_VALUE_INIT;

	if (node == NULL)
		return FALSE;
	g_value_init (&value, G_TYPE_FLOAT);
	g_value_set_float (&value, (gfloat) number);
	(void) lrg_editor_set_component_value (editor_of (self), node, component, property, &value, FALSE);
	return TRUE;
}

static void
on_begin (LrgWidget *chip,
          gpointer   user_data)
{
	LrgEditorLifePanel *self = user_data;

	/* a quarter of an hour is as fine as the slider can be set */
	if (self->hour >= 0.0 && set_of_life (self, "hour", MIN (self->hour, 23.99)))
		self->hour = -1.0;
}

static void
on_pause (LrgWidget *chip,
          gpointer   user_data)
{
	LrgEditorLifePanel *self = user_data;
	LrgLifeComponent   *life = playing_life (self);

	if (life == NULL)
		return;
	lrg_world_clock_set_paused (lrg_life_component_get_clock (life), !lrg_world_clock_get_paused (lrg_life_component_get_clock (life)));
	self->read_at = 0;
}

static void
set_day_length (LrgEditorLifePanel *self,
                gdouble             seconds)
{
	LrgLifeComponent *life = playing_life (self);

	if (life != NULL)
		lrg_world_clock_set_day_length (lrg_life_component_get_clock (life), seconds);
	else if (playing_world (self) == NULL)
		(void) set_of_life (self, "day-length", seconds);
	self->read_at = 0;
}

static void
on_day (LrgComboBox *combo,
        gpointer     user_data)
{
	LrgEditorLifePanel *self = user_data;
	const gint          selected = lrg_combo_box_get_selected (combo);

	if (!self->syncing && selected >= 0 && selected < (gint) G_N_ELEMENTS (day_lengths))
		set_day_length (self, day_lengths[selected].seconds);
}

static void
on_check (LrgWidget *chip,
          gpointer   user_data)
{
	((LrgEditorLifePanel *) user_data)->asked = TRUE;
	lrg_editor_life_panel_set_page (user_data, LRG_EDITOR_LIFE_PAGE_CHECK);
}

static void
a_show (gpointer data)
{
	LrgEditorLifePanel *self = data;

	if (self->app != NULL)
		editor_app_show_panel (self->app, LRG_EDITOR_LIFE_PANEL_ID);
}

static void
a_check (gpointer data)
{
	a_show (data);
	on_check (NULL, data);
}

typedef struct
{
	LrgEditorLifePanel   *panel;
	LrgEditorLifeOverlay  overlay;
} Toggle;

static void
a_overlay (gpointer data)
{
	Toggle *t = data;

	lrg_editor_life_panel_set_overlay (t->panel, t->panel->overlay == t->overlay ? LRG_EDITOR_LIFE_OVERLAY_NONE : t->overlay);
}

static gboolean
overlay_checked (gpointer data)
{
	return ((Toggle *) data)->panel->overlay == ((Toggle *) data)->overlay;
}

/* ==========================================================================
 * Methods
 * ========================================================================== */

static LrgEditorLifePanel *
panel_of (gpointer   user_data,
          GError   **error)
{
	LrgEditorLifePanel *self = lrg_editor_life_panel_find (LRG_EDITOR_APP (user_data));

	if (self == NULL)
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "No Life panel");
	return self;
}

/* The life of the playing level, for methods that change something in it. */
static LrgLifeComponent *
must_play (LrgEditorLifePanel  *self,
           GError             **error)
{
	LrgLifeComponent *life = playing_life (self);

	if (life == NULL)
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
		                     playing_world (self) != NULL ? "Nothing lives in this level: it has no life3d" : "The level does not play: play.start first");
	return life;
}

static EditorLifeLook *
fresh_look (LrgEditorLifePanel  *self,
            GError             **error)
{
	if (playing_world (self) != NULL)
		return editor_life_read (playing_world (self));
	return editor_life_look (editor_of (self), editor_app_base_dir (self->app), self->hour, SETTLE, error);
}

/* The one that "creature" names: its name, "#12", or a path or GUID of its node. */
static const EditorLifeCreature *
creature_of (LrgEditorLifePanel  *self,
             EditorLifeLook      *look,
             JsonObject          *params,
             GError             **error)
{
	const gchar              *ref;
	const EditorLifeCreature *c;
	LrgNode                  *node;

	if (!sp_str (params, "creature", TRUE, &ref, error))
		return NULL;
	c = editor_life_look_find (look, ref);
	if (c != NULL)
		return c;
	node = lrg_editor_find_node (editor_of (self), ref);
	c = node != NULL ? editor_life_look_find (look, lrg_node_get_guid (node)) : NULL;
	if (c == NULL)
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No creature '%s'", ref);
	return c;
}

/* life.show {page?, overlay?, creature?, hour?} */
static JsonNode *
m_show (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorLifePanel *self = panel_of (user_data, error);
	gint                page = self != NULL ? (gint) self->page : 0;
	gint                overlay = self != NULL ? (gint) self->overlay : 0;
	gdouble             hour = -1.0;
	JsonObject         *o;

	if (self == NULL || !sp_enum (params, "page", LRG_TYPE_EDITOR_LIFE_PAGE, &page, error)
	    || !sp_enum (params, "overlay", LRG_TYPE_EDITOR_LIFE_OVERLAY, &overlay, error) || !sp_num (params, "hour", 0.0, 24.0, &hour, error))
		return NULL;
	if (hour >= 0.0 && playing_world (self) != NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "The level plays: life.time sets its time");
		return NULL;
	}
	if (sp_has (params, "creature"))
	{
		EditorLifeLook           *look = fresh_look (self, error);
		const EditorLifeCreature *c;

		if (look == NULL)
			return NULL;
		take_look (self, look, playing_world (self) != NULL);
		c = creature_of (self, look, params, error);
		if (c == NULL)
			return NULL;
		/* its node too, as a click in the list does; those of a region have none */
		if (lrg_editor_find_node (editor_of (self), c->guid) != NULL)
			lrg_editor_select (editor_of (self), lrg_editor_find_node (editor_of (self), c->guid), FALSE);
		choose (self, c->id);
	}
	if (hour >= 0.0)
		self->hour = hour;
	lrg_editor_life_panel_set_page (self, (LrgEditorLifePage) page);
	lrg_editor_life_panel_set_overlay (self, (LrgEditorLifeOverlay) overlay);
	editor_app_show_panel (LRG_EDITOR_APP (user_data), LRG_EDITOR_LIFE_PANEL_ID);
	/* what is shown next is true */
	self->asked = TRUE;
	o = json_object_new ();
	json_object_set_string_member (o, "page", page_names[self->page]);
	json_object_set_string_member (o, "overlay", sp_nick (LRG_TYPE_EDITOR_LIFE_OVERLAY, (gint) self->overlay));
	json_object_set_int_member (o, "creature", self->chosen);
	return sp_node (o);
}

/* life.read {creature}: all about one, in the playing level or two seconds after its beginning */
static JsonNode *
m_read (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorLifePanel        *self = panel_of (user_data, error);
	g_autoptr(EditorLifeLook)  look = self != NULL ? fresh_look (self, error) : NULL;
	const EditorLifeCreature  *c = look != NULL ? creature_of (self, look, params, error) : NULL;
	JsonObject                *o;

	if (c == NULL)
		return NULL;
	o = editor_life_creature_to_json (c, TRUE);
	json_object_set_boolean_member (o, "playing", playing_world (self) != NULL);
	return sp_node (o);
}

/* life.time {hour?, skip?, paused?, day_length?} */
static JsonNode *
m_time (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorLifePanel *self = panel_of (user_data, error);
	const gboolean      plays = self != NULL && playing_world (self) != NULL;
	LrgLifeComponent   *life;
	LrgWorldClock      *clock;
	gdouble             hour = -1.0;
	gdouble             skip = 0.0;
	gdouble             day = 0.0;
	gboolean            paused = FALSE;
	JsonObject         *o;

	if (self == NULL || !sp_num (params, "hour", 0.0, 23.9999, &hour, error) || !sp_num (params, "skip", 0.0, 8784.0, &skip, error)
	    || !sp_num (params, "day_length", 1.0, 8640000.0, &day, error) || !sp_bool (params, "paused", &paused, error))
		return NULL;
	o = json_object_new ();
	if (!plays && !sp_has (params, "skip") && !sp_has (params, "paused"))
	{
		guint             component = 0;
		LrgNode          *node = editor_life_find_node (editor_of (self), &component);
		LrgComponentDesc *desc = node != NULL ? g_ptr_array_index (lrg_node_get_components (node), component) : NULL;

		if (desc == NULL)
		{
			json_object_unref (o);
			g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "Nothing lives in this level: it has no life3d");
			return NULL;
		}
		lrg_editor_begin_group (editor_of (self), "Set the Time");
		if (hour >= 0.0)
			(void) set_of_life (self, "hour", hour);
		if (day > 0.0)
			(void) set_of_life (self, "day-length", day);
		lrg_editor_end_group (editor_of (self));
		self->hour = -1.0;
		/* each of these edits put a new description in the place of the old one */
		desc = g_ptr_array_index (lrg_node_get_components (node), component);
		json_object_set_double_member (o, "hour", editor_air_number (desc, "hour"));
		json_object_set_double_member (o, "day_length", editor_air_number (desc, "day-length"));
		json_object_set_boolean_member (o, "playing", FALSE);
		return sp_node (o);
	}
	life = must_play (self, error);
	if (life == NULL)
	{
		json_object_unref (o);
		return NULL;
	}
	clock = lrg_life_component_get_clock (life);
	if (hour >= 0.0)
		skip_to (self, hour);
	if (skip > 0.0)
		lrg_world_clock_skip (clock, skip * 3600.0);
	if (day > 0.0)
		lrg_world_clock_set_day_length (clock, day);
	if (sp_has (params, "paused"))
		lrg_world_clock_set_paused (clock, paused);
	self->read_at = 0;
	json_object_set_double_member (o, "hour", lrg_world_clock_get_hours (clock));
	json_object_set_double_member (o, "day_length", lrg_world_clock_get_day_length (clock));
	json_object_set_boolean_member (o, "paused", lrg_world_clock_get_paused (clock));
	json_object_set_boolean_member (o, "playing", TRUE);
	return sp_node (o);
}

/* life.send {creature, location?, pace?}: without a location it does what it wants again */
static JsonNode *
m_send (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorLifePanel        *self = panel_of (user_data, error);
	LrgLifeComponent          *life = self != NULL ? must_play (self, error) : NULL;
	g_autoptr(EditorLifeLook)  look = life != NULL ? fresh_look (self, error) : NULL;
	const EditorLifeCreature  *c = look != NULL ? creature_of (self, look, params, error) : NULL;
	gfloat                     to[3] = { 0.0f, 0.0f, 0.0f };
	gdouble                    goal[3];
	gdouble                    pace = 0.0;
	gboolean                   given = FALSE;
	JsonObject                *o;
	guint                      k;

	if (c == NULL || !sp_vec (params, "location", 3, to, &given, error) || !sp_num (params, "pace", 0.0, 100.0, &pace, error))
		return NULL;
	for (k = 0; k < 3; k++)
		goal[k] = to[k];
	if (!lrg_life_send (lrg_life_component_get_life (life), c->id, given ? goal : NULL, pace))
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "%s cannot be sent anywhere", c->name);
		return NULL;
	}
	o = json_object_new ();
	json_object_set_int_member (o, "id", c->id);
	json_object_set_boolean_member (o, "sent", given);
	return sp_node (o);
}

/* life.need {creature, need, hours}: as if that long had passed since it had enough */
static JsonNode *
m_need (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorLifePanel        *self = panel_of (user_data, error);
	LrgLifeComponent          *life = self != NULL ? must_play (self, error) : NULL;
	g_autoptr(EditorLifeLook)  look = life != NULL ? fresh_look (self, error) : NULL;
	const EditorLifeCreature  *c = look != NULL ? creature_of (self, look, params, error) : NULL;
	gint                       need = 0;
	gdouble                    hours = 0.0;
	JsonObject                *o;

	if (c == NULL)
		return NULL;
	if (!sp_has (params, "need") || !sp_has (params, "hours"))
	{
		sp_bad (error, sp_has (params, "need") ? "hours" : "need", "given");
		return NULL;
	}
	if (!sp_enum (params, "need", LRG_TYPE_LIFE_NEED, &need, error) || !sp_num (params, "hours", 0.0, 10000.0, &hours, error))
		return NULL;
	if (!lrg_life_set_need (lrg_life_component_get_life (life), c->id, (LrgLifeNeed) need, hours))
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "The %s of %s does not go by hours", sp_nick (LRG_TYPE_LIFE_NEED, need), c->name);
		return NULL;
	}
	o = json_object_new ();
	json_object_set_int_member (o, "id", c->id);
	json_object_set_string_member (o, "need", sp_nick (LRG_TYPE_LIFE_NEED, need));
	json_object_set_double_member (o, "hours", hours);
	return sp_node (o);
}

/* ==========================================================================
 * Widget
 * ========================================================================== */

static gboolean
lrg_editor_life_panel_step (LrgWidget *widget,
                            gfloat     delta_time)
{
	LrgEditorLifePanel *self = LRG_EDITOR_LIFE_PANEL (widget);
	LrgWidgetClass     *parent = LRG_WIDGET_CLASS (lrg_editor_life_panel_parent_class);
	gboolean            busy = parent->step != NULL && parent->step (widget, delta_time);

	sync_widgets (self);
	if (self->page == LRG_EDITOR_LIFE_PAGE_FIGHTERS && self->app != NULL)
		busy = editor_fight_view_sync (self->fight) || busy;
	return busy || self->wanted >= 0.0 || playing_world (self) != NULL;
}

static void
lrg_editor_life_panel_layout_children (LrgContainer *container)
{
	LrgEditorLifePanel *self = LRG_EDITOR_LIFE_PANEL (container);

	if (self->scroll != NULL)
		editor_panel_place_column (container, self->top, self->scroll, NULL);
}

static void
lrg_editor_life_panel_dispose (GObject *object)
{
	LrgEditorLifePanel *self = LRG_EDITOR_LIFE_PANEL (object);

	if (self->app != NULL && g_object_get_data (G_OBJECT (self->app), PANEL_KEY) == self)
		g_object_set_data (G_OBJECT (self->app), PANEL_KEY, NULL);
	if (self->runtime != NULL && self->overlay_id != 0)
		g_signal_handler_disconnect (self->runtime, self->overlay_id);
	self->overlay_id = 0;
	g_clear_weak_pointer (&self->runtime);
	g_clear_weak_pointer (&self->app);
	g_clear_object (&self->draw);
	g_clear_pointer (&self->look, editor_life_look_free);
	g_clear_pointer (&self->fight, editor_fight_view_free);
	self->scroll = NULL;
	G_OBJECT_CLASS (lrg_editor_life_panel_parent_class)->dispose (object);
}

static void
lrg_editor_life_panel_finalize (GObject *object)
{
	g_free (LRG_EDITOR_LIFE_PANEL (object)->node);
	G_OBJECT_CLASS (lrg_editor_life_panel_parent_class)->finalize (object);
}

static void
lrg_editor_life_panel_class_init (LrgEditorLifePanelClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_editor_life_panel_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_editor_life_panel_finalize;
	LRG_WIDGET_CLASS (klass)->step = lrg_editor_life_panel_step;
	LRG_CONTAINER_CLASS (klass)->layout_children = lrg_editor_life_panel_layout_children;
}

static void
lrg_editor_life_panel_init (LrgEditorLifePanel *self)
{
	self->draw = lrg_debug_draw_new ();
	self->changed = 1;
	self->hour = -1.0;
	self->wanted = -1.0;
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

/* What the page Fighters asks for */
static void
show_fighters (gpointer data)
{
	lrg_editor_life_panel_set_page (data, LRG_EDITOR_LIFE_PAGE_FIGHTERS);
	a_show (data);
}

static gboolean
fight_is_drawn (gpointer data)
{
	return ((LrgEditorLifePanel *) data)->overlay == LRG_EDITOR_LIFE_OVERLAY_FIGHT;
}

static void
draw_fight (gpointer data)
{
	lrg_editor_life_panel_set_overlay (data, fight_is_drawn (data) ? LRG_EDITOR_LIFE_OVERLAY_NONE : LRG_EDITOR_LIFE_OVERLAY_FIGHT);
}

static void
redraw_fight (gpointer data)
{
	queue_viewports (data);
}

static LrgWidget *
new_list (LrgEditorLifePanel *self,
          gpointer            box,
          const gchar        *name,
          const gchar        *empty,
          gboolean            wraps)
{
	return add_to (box, editor_rows_new (self->app, name, empty, wraps));
}

static void
build_pages (LrgEditorLifePanel *self,
             gpointer            content)
{
	LrgWidget *row;
	guint      n = 0;
	guint      i;

	for (i = 0; i < N_PAGES; i++)
	{
		self->pages[i] = add_to (content, lrg_vbox_new ());
		lrg_container_set_spacing (LRG_CONTAINER (self->pages[i]), 6.0f);
	}

	/* the level */
	self->summary = add_to (self->pages[0], editor_note_new ("life-summary", ""));
	self->weather = add_to (self->pages[0], editor_note_new ("life-weather", ""));
	row = new_row (self->pages[0], "Time");
	self->time = fill (row, lrg_slider_new_with_range (0.0, 24.0, 0.25), "life-time");
	g_signal_connect (self->time, "value-changed", G_CALLBACK (on_time), self);
	self->time_text = add_to (self->pages[0], editor_note_new ("life-time-text", ""));
	row = new_row (self->pages[0], NULL);
	self->begin_chip = add_to (row, editor_chip_new ("life-begin", LRG_ICON_CLOCK, "Begin the Level Here", on_begin, self));
	self->pause_chip = add_to (row, editor_chip_new ("life-pause", LRG_ICON_PAUSE, "Stop the Clock", on_pause, self));
	row = new_row (self->pages[0], "A day takes");
	self->day = fill (row, lrg_combo_box_new (), "life-day");
	lrg_combo_box_set_placeholder (self->day, "as the level says");
	for (i = 0; i < G_N_ELEMENTS (day_lengths); i++)
		lrg_combo_box_append (self->day, day_lengths[i].label);
	g_signal_connect (self->day, "changed", G_CALLBACK (on_day), self);
	(void) add_to (self->pages[0], editor_note_new ("life-overlay-title", "The viewport shows"));
	row = new_row (self->pages[0], NULL);
	for (i = 0; i < N_OVERLAYS; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("life-overlay-%u", i);

		self->overlay_chips[i] = add_to (row, editor_chip_new (name, LRG_ICON_NONE, overlay_labels[i], on_overlay, self));
	}
	self->legend = add_to (self->pages[0], editor_note_new ("life-legend", ""));

	/* the creatures */
	self->why = add_to (self->pages[1], editor_note_new ("life-why", ""));
	self->details[n++] = self->needs = new_list (self, self->pages[1], "life-needs", "", FALSE);
	self->details[n++] = add_to (self->pages[1], editor_note_new ("life-senses-title", "What it has noticed, how, how far, and how sure it is"));
	self->details[n++] = self->senses = new_list (self, self->pages[1], "life-senses", "Nothing", FALSE);
	self->details[n++] = add_to (self->pages[1], editor_note_new ("life-memories-title", "What it remembers; the bar is how well"));
	self->details[n++] = self->memories = new_list (self, self->pages[1], "life-memories", "Nothing", FALSE);
	self->details[n++] = add_to (self->pages[1], editor_note_new ("life-ties-title", "Whom it knows"));
	self->details[n++] = self->ties = new_list (self, self->pages[1], "life-ties", "Nobody", FALSE);
	g_assert (n == G_N_ELEMENTS (self->details));
	(void) add_to (self->pages[1], editor_note_new ("life-creatures-title", "All of them; the bar is how urgent what they do is"));
	self->creatures = new_list (self, self->pages[1], "life-creatures", "No creatures", FALSE);
	editor_rows_set_clicked (self->creatures, on_creature, self);
	editor_rows_set_clicked (self->senses, on_creature, self);

	self->places = new_list (self, self->pages[2], "life-places", "No places: nobody finds anything to eat or drink", FALSE);
	self->regions = new_list (self, self->pages[3], "life-regions", "No regions: all animals stand in the level", FALSE);
	row = new_row (self->pages[4], NULL);
	add_to (row, editor_chip_new ("life-check", LRG_ICON_REFRESH, "Look Again", on_check, self));
	self->findings = new_list (self, self->pages[4], "life-findings", "Nothing is wrong", TRUE);
}

LrgEditorLifePanel *
lrg_editor_life_panel_new (LrgEditorApp *app)
{
	static const struct { const gchar *id; const gchar *label; LrgEditorLifeOverlay overlay; } toggles[] = {
		{ "life.overlay-wants", "Show What Creatures Do", LRG_EDITOR_LIFE_OVERLAY_WANTS },
		{ "life.overlay-senses", "Show What Creatures Notice", LRG_EDITOR_LIFE_OVERLAY_SENSES },
		{ "life.overlay-scent", "Show Scents", LRG_EDITOR_LIFE_OVERLAY_SCENT },
		{ "life.overlay-land", "Show Places, Herds and Regions", LRG_EDITOR_LIFE_OVERLAY_LAND },
		{ "life.overlay-fight", "Show Who Fights", LRG_EDITOR_LIFE_OVERLAY_FIGHT }
	};
	static const struct { const gchar *name; LrgEditorServerMethod func; } methods[] = {
		{ "life.show", m_show }, { "life.read", m_read }, { "life.time", m_time }, { "life.send", m_send }, { "life.need", m_need }
	};
	static const EditorFightViewFuncs fight = { show_fighters, draw_fight, fight_is_drawn, redraw_fight };
	const LrgInsets     pad = { 8.0f, 6.0f, 8.0f, 4.0f };
	LrgEditorLifePanel *self;
	LrgEditorActions   *actions;
	LrgWidget          *content;
	LrgWidget          *row;
	guint               i;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);

	self = g_object_new (LRG_TYPE_EDITOR_LIFE_PANEL, NULL);
	lrg_widget_set_name (LRG_WIDGET (self), "life-panel");
	g_set_weak_pointer (&self->app, app);
	g_object_set_data (G_OBJECT (app), PANEL_KEY, self);

	self->top = LRG_WIDGET (lrg_vbox_new ());
	lrg_container_set_spacing (LRG_CONTAINER (self->top), 4.0f);
	lrg_widget_set_margin (self->top, &pad);
	row = new_row (self->top, NULL);
	for (i = 0; i < N_PAGES; i++)
	{
		g_autofree gchar *name = g_strconcat ("life-page-", page_names[i], NULL);

		self->page_chips[i] = add_to (row, editor_chip_new (name, LRG_ICON_NONE, page_labels[i], on_page, self));
	}
	self->note = add_to (self->top, editor_note_new ("life-note", ""));
	(void) add_to (self, self->top);

	content = LRG_WIDGET (lrg_vbox_new ());
	lrg_widget_set_margin (content, &pad);
	build_pages (self, content);
	self->fight = editor_fight_view_new (app, self->pages[LRG_EDITOR_LIFE_PAGE_FIGHTERS], &fight, self);
	self->scroll = LRG_WIDGET (lrg_scroll_box_new ());
	lrg_scroll_box_set_child (LRG_SCROLL_BOX (self->scroll), content);
	g_object_unref (content);
	(void) add_to (self, self->scroll);

	/* the editor may outlive the panel */
	g_signal_connect_object (app->editor, "changed", G_CALLBACK (on_level_changed), self, G_CONNECT_SWAPPED);
	g_signal_connect_object (app->editor, "level-replaced", G_CALLBACK (on_level_replaced), self, G_CONNECT_SWAPPED);
	if (app->renderer != NULL && lrg_editor_scene_renderer_get_runtime_renderer (app->renderer) != NULL)
	{
		g_set_weak_pointer (&self->runtime, lrg_editor_scene_renderer_get_runtime_renderer (app->renderer));
		self->overlay_id = g_signal_connect (self->runtime, "draw-overlay", G_CALLBACK (on_runtime_draw_overlay), self);
	}

	actions = lrg_editor_app_get_actions (app);
	lrg_editor_actions_add (actions, "life.show", "Life Panel", "View", NULL, a_show, NULL, NULL, self);
	lrg_editor_actions_add (actions, "life.check", "Check What Lives", "Level", NULL, a_check, NULL, NULL, self);
	for (i = 0; i < G_N_ELEMENTS (toggles); i++)
	{
		Toggle *t = g_new0 (Toggle, 1);

		t->panel = self;
		t->overlay = toggles[i].overlay;
		/* owned by the panel */
		g_object_set_data_full (G_OBJECT (self), toggles[i].id, t, g_free);
		lrg_editor_actions_add (actions, toggles[i].id, toggles[i].label, "View", NULL, a_overlay, NULL, overlay_checked, t);
	}
	for (i = 0; app->server != NULL && i < G_N_ELEMENTS (methods); i++)
		lrg_editor_server_register_method (app->server, methods[i].name, methods[i].func, app, NULL);
	sync_widgets (self);
	return self;
}

LrgEditorLifePanel *
lrg_editor_life_panel_find (LrgEditorApp *app)
{
	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);
	return g_object_get_data (G_OBJECT (app), PANEL_KEY);
}
