/* lrg-editor-fight-view.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What it knows is a look (lrg-editor-fight.c): of a small copy of the level in which two seconds
 * have passed, made again when the level has been still for a moment, or of the world that plays,
 * four times a second.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#define LRG_EDITOR_PANEL_INTERNAL
#include "lrg-editor-fight-view-private.h"
#include "lrg-editor-app-private.h"
#include "lrg-editor-console-panel.h"
#include "lrg-editor-rows-private.h"
#include "../lrg-editor-fight-private.h"
#include "../lrg-editor-server-params-private.h"
#include "../lrg-editor-server-private.h"
#include "../../ui/lrg-hbox.h"
#include "../../ui/lrg-vbox.h"

#define N_PARTS   (3u)
#define STILL_FOR (600000)       /* us without a change before the level is looked at again */
#define READ_US   (250000)       /* as often as anybody reads a number */
#define PATIENCE  (0.15)         /* s: a level that takes longer is only looked at when asked */
#define PRINTS    (800u)         /* more than that are only a blur */
#define TALL      (1.75)         /* m, somebody in the viewport */
#define SIDES     (G_PI / 4.0)   /* to each side of where they look, for their range */

typedef enum
{
	PART_PEOPLE,
	PART_EVENTS,
	PART_PROBLEMS
} Part;

typedef struct
{
	EditorFightView *view;
	const gchar     *preset;
	gchar           *action;
	gchar           *label;
} Giver;

struct _EditorFightView
{
	LrgEditorApp         *app;         /* weak */
	EditorFightViewFuncs  funcs;
	gpointer              data;

	EditorFightLook      *look;        /* NULL: nothing is known */
	gboolean              of_play;
	guint                 changed;
	guint                 look_of;     /* the change it is of, 0 for none */
	gint64                read_at;     /* us */
	gdouble               took;        /* s */
	gboolean              asked;       /* for a look, however long it takes */
	gchar                *chosen;      /* GUID of the fighter that is selected */
	gboolean              filled;      /* the lists show the look */
	guint                 checked;     /* the change that the problems are of */

	Part                  part;
	guint                 job;         /* the last run, whoever started it */
	gboolean              running;
	gboolean              stopping;
	gchar                *stage;
	JsonNode             *result;      /* of the last run */

	Giver                *givers;
	guint                 n_givers;
	LrgWidget            *part_chips[N_PARTS];
	LrgWidget            *parts[N_PARTS];
	LrgWidget            *drawn;
	LrgWidget            *note;
	LrgWidget            *why;
	LrgWidget            *cover;
	LrgWidget            *facts;
	LrgWidget            *people;
	LrgWidget            *run;
	LrgWidget            *told;
	LrgWidget            *totals;
	LrgWidget            *events;
	LrgWidget            *problems;
};

static LrgEditor *
editor_of (EditorFightView *self)
{
	return self->app != NULL ? self->app->editor : NULL;
}

static LrgNode *
selected (EditorFightView *self)
{
	return editor_of (self) != NULL ? lrg_editor_selection_get_primary (lrg_editor_get_selection (editor_of (self))) : NULL;
}

static const EditorFighter *
chosen (EditorFightView *self)
{
	return editor_fight_look_find (self->look, self->chosen);
}

/* ==========================================================================
 * Words and colours
 * ========================================================================== */

/* One for each thing that they do, told apart on grass and on asphalt */
static GrlColor
color_of (const EditorFighter *one)
{
	static const guint8 colors[][3] = {
		{ 150, 155, 165 }, { 235, 215, 90 }, { 245, 160, 50 }, { 180, 130, 240 }, { 245, 70, 60 }, { 80, 150, 255 }, { 70, 205, 205 }, { 60, 200, 140 }, { 245, 120, 200 }
	};
	GrlColor c = { 90, 90, 95, 255 };

	if (one->id != 0 && one->now.alive && (guint) one->mind.does < G_N_ELEMENTS (colors))
	{
		c.r = colors[one->mind.does][0];
		c.g = colors[one->mind.does][1];
		c.b = colors[one->mind.does][2];
	}
	return c;
}

static gdouble
apart (const gdouble *a,
       const gdouble *b)
{
	return hypot (a[0] - b[0], a[2] - b[2]);
}

static const gchar *
say_state (const EditorFighter *one)
{
	return one->id == 0 ? "is not alive in here" : !one->now.alive ? "dead" : one->now.action == LRG_LIFE_ACTION_FLEE ? "runs away" : editor_fight_say_does (one->mind.does);
}

/* ==========================================================================
 * The lists
 * ========================================================================== */

static void
fill_facts (EditorFightView *self)
{
	const EditorFighter *one = chosen (self);
	LrgNode             *node = one != NULL ? lrg_editor_find_node (editor_of (self), one->guid) : NULL;
	EditorFightSpec      spec;
	g_autofree gchar    *why = NULL;
	g_autofree gchar    *cover = NULL;

	lrg_widget_set_visible (self->facts, one != NULL);
	if (one == NULL)
	{
		editor_note_set (self->why, self->look != NULL && self->look->fighters->len > 0 ? "Select somebody to read their mind" : "");
		editor_note_set (self->cover, "");
		return;
	}
	why = g_strdup_printf ("%s %s.", one->name, one->why);
	editor_note_set (self->why, why);
	cover = editor_fight_say_cover (one);
	editor_note_set (self->cover, cover);
	editor_rows_begin (self->facts);
	if (one->id != 0)
	{
		EditorRow *row = editor_rows_add (self->facts, "Fear", NULL, "%.0f %%", 100.0 * one->mind.fear);

		row->bar = (gfloat) one->mind.fear;
		row->dot = editor_ramp (one->mind.fear);
		editor_rows_add (self->facts, "Health", NULL, "%.0f %%", 100.0 * one->now.health)->dot = editor_ramp (1.0 - one->now.health);
		if (one->view.sees)
			(void) editor_rows_add (self->facts, "Sees", one->foe_guid, "%s, %.0f m", one->foe != NULL ? one->foe : "somebody", apart (one->now.position, one->view.foe));
		else if (one->mind.knows)
			(void) editor_rows_add (self->facts, "Remembers", one->foe_guid, "%s, %.0f s ago", one->foe != NULL ? one->foe : "somebody", one->mind.age);
		if (one->heard != NULL)
			(void) editor_rows_add (self->facts, "Hears", NULL, "%s, %.0f m", one->heard, apart (one->now.position, one->view.heard));
		if (one->danger != NULL)
			(void) editor_rows_add (self->facts, "Runs from", NULL, "%s, %.0f m", one->danger, apart (one->now.position, one->view.danger_at));
	}
	(void) editor_fight_read_node (editor_of (self), node, &spec);
	(void) editor_rows_add (self->facts, "Team", NULL, "%s%s%s", *one->team != '\0' ? one->team : "none", *spec.foes != '\0' ? ", fights also " : "", spec.foes);
	if (spec.gun != NULL && self->of_play)
		(void) editor_rows_add (self->facts, "Gun", lrg_node_get_guid (spec.gun), "%s, %u rounds%s%s", spec.firearm, one->rounds, one->jam != NULL ? ", " : "", one->jam != NULL ? one->jam : "");
	else
		(void) editor_rows_add (self->facts, "Gun", spec.gun != NULL ? lrg_node_get_guid (spec.gun) : NULL, "%s", spec.gun != NULL ? spec.firearm : "none");
	(void) editor_rows_add (self->facts, "Acts after", NULL, "%.2g s", one->nature.reaction);
	(void) editor_rows_add (self->facts, "Courage", NULL, "%.0f %%", 100.0 * one->nature.courage);
	(void) editor_rows_add (self->facts, "Searches for", NULL, "%.0f s", one->nature.patience);
	(void) editor_rows_add (self->facts, "Shoots up to", NULL, "%.0f m", one->nature.range);
	editor_rows_end (self->facts);
}

static void
fill_people (EditorFightView *self)
{
	const EditorFighter *picked = chosen (self);
	guint                i;

	editor_rows_begin (self->people);
	for (i = 0; self->look != NULL && i < self->look->fighters->len; i++)
	{
		const EditorFighter *one = &g_array_index (self->look->fighters, EditorFighter, i);
		g_autofree gchar    *text = g_strdup_printf ("%s%s%s%s", one == picked ? "▸ " : "", one->name, *one->team != '\0' ? ", " : "", one->team);
		EditorRow           *row = editor_rows_add (self->people, text, one->guid, "%s", say_state (one));

		row->dot = color_of (one);
		row->bar = one->id != 0 && one->now.alive ? (gfloat) one->mind.fear : -1.0f;
	}
	editor_rows_end (self->people);
}

static void
fill_events (EditorFightView *self)
{
	JsonObject *o = self->result != NULL ? json_node_get_object (self->result) : NULL;
	JsonArray  *all = o != NULL ? json_object_get_array_member (o, "events") : NULL;
	JsonArray  *people = o != NULL ? json_object_get_array_member (o, "fighters") : NULL;
	guint       i;

	editor_rows_begin (self->totals);
	for (i = 0; people != NULL && i < json_array_get_length (people); i++)
	{
		JsonObject       *r = json_array_get_object_element (people, i);
		const gboolean    alive = json_object_get_boolean_member (r, "alive");
		const gdouble     health = json_object_has_member (r, "health") ? json_object_get_double_member (r, "health") : 0.0;
		g_autofree gchar *left = alive ? g_strdup_printf ("%.0f %%", 100.0 * health) : g_strdup ("dead");
		EditorRow        *row = editor_rows_add (self->totals, json_object_get_string_member (r, "name"), json_object_get_string_member (r, "node"), "%d rounds, %s",
		                                         (gint) json_object_get_int_member (r, "shots"), left);

		/* how badly they are hurt: nobody has to be told of who is well */
		if (!alive || health < 1.0)
			row->bar = (gfloat) (alive ? 1.0 - health : 1.0);
		row->dot = editor_ramp (alive ? 1.0 - health : 1.0);
	}
	editor_rows_end (self->totals);
	editor_rows_begin (self->events);
	for (i = 0; all != NULL && i < json_array_get_length (all); i++)
	{
		static const struct { const gchar *kind; gdouble hue; } hues[] = {
			{ "died", 1.0 }, { "hurt", 0.9 }, { "fires", 0.7 }, { "panics", 0.7 }, { "flees", 0.7 }, { "jammed", 0.6 }, { "hides", 0.5 }, { "sees", 0.3 }
		};
		JsonObject       *r = json_array_get_object_element (all, i);
		g_autofree gchar *text = g_strdup_printf ("%.1f s  %s", json_object_get_double_member (r, "time"), json_object_get_string_member (r, "text"));
		EditorRow        *row = editor_rows_add (self->events, text, json_object_has_member (r, "node") ? json_object_get_string_member (r, "node") : NULL, "%s", "");
		guint             k;

		row->dot = editor_ramp (0.0);
		for (k = 0; k < G_N_ELEMENTS (hues); k++)
			if (strcmp (hues[k].kind, json_object_get_string_member (r, "kind")) == 0)
				row->dot = editor_ramp (hues[k].hue);
	}
	editor_rows_end (self->events);
}

/* They follow from what the level says, not from a look: found again with each change */
static void
fill_problems (EditorFightView *self)
{
	static const gdouble hues[] = { 0.0, 0.66, 1.0 };
	g_autoptr(GArray)    findings = NULL;
	g_autofree gchar    *badge = NULL;
	guint                i, n = 0;

	self->checked = self->changed;
	if (lrg_editor_get_level (editor_of (self)) != NULL)
		findings = editor_fight_check (editor_of (self), editor_app_base_dir (self->app), NULL);
	editor_rows_begin (self->problems);
	for (i = 0; findings != NULL && i < findings->len; i++)
	{
		const EditorVehicleFinding *finding = &g_array_index (findings, EditorVehicleFinding, i);

		editor_rows_add (self->problems, finding->text, finding->guid, "%s", "")->dot = editor_ramp (hues[finding->weight]);
		n += finding->weight > EDITOR_VEHICLE_INFO ? 1u : 0u;
	}
	editor_rows_end (self->problems);
	badge = n > 0 ? g_strdup_printf ("%u", n) : NULL;
	editor_chip_set_badge (self->part_chips[PART_PROBLEMS], badge);
}

static void
show_part (EditorFightView *self,
           Part             part)
{
	guint i;

	self->part = part;
	for (i = 0; i < N_PARTS; i++)
	{
		editor_chip_set_checked (self->part_chips[i], i == (guint) part);
		lrg_widget_set_visible (self->parts[i], i == (guint) part);
	}
}

/* ==========================================================================
 * What is known
 * ========================================================================== */

static void
take_look (EditorFightView *self,
           EditorFightLook *look,
           gboolean         of_play)
{
	g_clear_pointer (&self->look, editor_fight_look_free);
	self->look = look;
	self->of_play = of_play;
	self->filled = FALSE;
	if (self->funcs.drawn (self->data))
		self->funcs.redraw (self->data);
}

/* Looks after the last run, whoever started it */
static void
follow_job (EditorFightView *self)
{
	LrgEditorJob     *job = editor_of (self) != NULL ? editor_fight_last_run (editor_of (self)) : NULL;
	const guint       id = job != NULL ? lrg_editor_job_get_id (job) : 0;
	LrgEditorJobState state;

	if (job == NULL || (id == self->job && !self->running))
		return;
	state = lrg_editor_job_get_state (job);
	if (id != self->job)
	{
		self->job = id;
		self->running = TRUE;
		g_clear_pointer (&self->result, json_node_unref);
		fill_events (self);
	}
	g_clear_pointer (&self->stage, g_free);
	if (state == LRG_EDITOR_JOB_RUNNING)
	{
		self->stage = lrg_editor_job_dup_stage (job);
		return;
	}
	self->running = FALSE;
	if (state == LRG_EDITOR_JOB_DONE)
	{
		self->result = lrg_editor_job_dup_result (job);
		fill_events (self);
		show_part (self, PART_EVENTS);
	}
	else
		self->stage = g_strdup (state == LRG_EDITOR_JOB_CANCELLED ? "It was stopped." : lrg_editor_job_get_error (job));
}

void
editor_fight_view_tick (EditorFightView *self,
                        LrgWorld3D      *world,
                        guint            changed,
                        gint64           still,
                        gboolean         wanted)
{
	const gint64  now = g_get_monotonic_time ();
	LrgNode      *fighter;
	const gchar  *guid;

	if (editor_of (self) == NULL)
		return;
	self->changed = changed;
	if (lrg_editor_get_level (editor_of (self)) == NULL)
	{
		if (self->look != NULL)
			take_look (self, NULL, FALSE);
		return;
	}
	follow_job (self);
	fighter = editor_fight_of (selected (self));
	guid = fighter != NULL ? lrg_node_get_guid (fighter) : NULL;
	if (g_strcmp0 (guid, self->chosen) != 0)
	{
		g_free (self->chosen);
		self->chosen = g_strdup (guid);
		self->filled = FALSE;
		/* only the cover of who was selected is known of a world that plays */
		self->read_at = 0;
		if (self->funcs.drawn (self->data))
			self->funcs.redraw (self->data);
	}
	if (world != NULL)
	{
		if (wanted && (!self->of_play || now - self->read_at >= READ_US))
		{
			self->read_at = now;
			self->asked = FALSE;
			take_look (self, editor_fight_read (world, self->chosen != NULL ? self->chosen : ""), TRUE);
		}
		return;
	}
	if (self->of_play)
	{
		/* the play is over: what it left is not true any more */
		take_look (self, NULL, FALSE);
		self->look_of = 0;
	}
	if (self->look_of == changed && !self->asked)
		return;
	if (wanted && (self->asked || (still >= STILL_FOR && self->took <= PATIENCE)))
	{
		g_autoptr(GPtrArray) all = editor_fight_in_level (editor_of (self));
		g_autoptr(GError)    error = NULL;
		const gboolean       asked = self->asked;
		EditorFightLook     *look = NULL;

		self->look_of = changed;
		self->asked = FALSE;
		if (all->len > 0)
		{
			look = editor_fight_look (editor_of (self), editor_app_base_dir (self->app), &error);
			self->took = 1e-6 * (gdouble) (g_get_monotonic_time () - now);
		}
		take_look (self, look, FALSE);
		if (error != NULL && asked)
			editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "%s", error->message);
	}
}

gboolean
editor_fight_view_sync (EditorFightView *self)
{
	gboolean behind;

	if (editor_of (self) == NULL)
		return FALSE;
	if (self->checked != self->changed)
		fill_problems (self);
	if (!self->filled)
	{
		self->filled = TRUE;
		fill_people (self);
		fill_facts (self);
	}
	behind = !self->of_play && self->look_of != self->changed && self->took > PATIENCE;
	editor_note_set (self->note, behind ? "The level has changed. It takes long to read, so it is read when asked: Look Again"
	                             : self->of_play || self->look == NULL ? "" : "Two seconds after the level begins, with no shot fired. Play it, or run a fight, to see the rest.");
	editor_chip_set_checked (self->drawn, self->funcs.drawn (self->data));
	editor_chip_set_icon (self->run, self->running ? LRG_ICON_STOP : LRG_ICON_PLAY);
	editor_chip_set_label (self->run, self->running ? "Stop" : "Run 30 s");
	if (self->running || self->stage != NULL)
		editor_note_set (self->told, self->stage != NULL ? self->stage : "Making the level");
	else
		editor_note_set (self->told, self->result != NULL ? "" : "Run lets a copy of the level go on for 30 s and tells who saw whom, hid, fired and was hurt.");
	return self->running;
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

static GrlColor
rgba (guint8  r,
      guint8  g,
      guint8  b,
      gdouble a)
{
	GrlColor c;

	c.r = r;
	c.g = g;
	c.b = b;
	c.a = (guint8) (255.0 * CLAMP (a, 0.0, 1.0));
	return c;
}

/* As tall as they are, and where they look; nobody else draws them while a level is edited */
static void
draw_body (LrgDebugDraw        *draw,
           const EditorFighter *one)
{
	const GrlColor color = color_of (one);
	const gdouble *look = one->now.heading;
	const gdouble  tall = one->now.alive ? TALL : 0.3;
	GrlVector3     half, from = vec (one->now.position, 0.85 * tall), to = from;
	gfloat         m[16];

	memset (m, 0, sizeof m);
	m[0] = (gfloat) look[0];
	m[2] = (gfloat) look[2];
	m[5] = 1.0f;
	m[8] = (gfloat) -look[2];
	m[10] = (gfloat) look[0];
	m[12] = (gfloat) one->now.position[0];
	m[13] = (gfloat) (one->now.position[1] + 0.5 * tall);
	m[14] = (gfloat) one->now.position[2];
	m[15] = 1.0f;
	half.x = one->now.alive ? 0.2f : 0.85f;
	half.y = (gfloat) (0.5 * tall);
	half.z = 0.28f;
	lrg_debug_draw_oriented_box (draw, m, &half, &color, 0.0f);
	to.x += (gfloat) (0.8 * look[0]);
	to.z += (gfloat) (0.8 * look[2]);
	lrg_debug_draw_line (draw, &from, &to, &color, 0.0f);
}

/* How far they shoot, before them on the ground */
static void
draw_range (LrgDebugDraw        *draw,
            const EditorFighter *one)
{
	const GrlColor color = rgba (245, 160, 50, 0.8);
	const gdouble  middle = atan2 (one->now.heading[2], one->now.heading[0]);
	GrlVector3     points[34];
	guint          i;

	points[0] = vec (one->now.position, 0.05);
	for (i = 0; i <= 32; i++)
	{
		const gdouble a = middle + SIDES * ((gdouble) i / 16.0 - 1.0);

		points[i + 1u] = points[0];
		points[i + 1u].x += (gfloat) (one->nature.range * cos (a));
		points[i + 1u].z += (gfloat) (one->nature.range * sin (a));
	}
	lrg_debug_draw_polyline (draw, points, 34, TRUE, &color, 0.0f);
}

static void
draw_chosen (LrgDebugDraw        *draw,
             const EditorFighter *one)
{
	const GrlVector3 up = { 0.0f, 1.0f, 0.0f };
	const GrlVector3 eyes = vec (one->now.position, 1.6), feet = vec (one->now.position, 0.05);

	draw_range (draw, one);
	if (one->view.sees || one->mind.knows)
	{
		/* red for whom they see, pale for where they think that somebody is */
		const GrlColor   color = one->view.sees ? rgba (255, 60, 50, 1.0) : rgba (255, 170, 160, 0.7);
		const GrlVector3 foe = vec (one->view.sees ? one->view.foe : one->mind.last, 0.0);

		lrg_debug_draw_line (draw, &eyes, &foe, &color, 0.0f);
		lrg_debug_draw_point (draw, &foe, 0.4f, &color, 0.0f);
	}
	if (one->covered || one->has_cover)
	{
		const GrlColor   color = rgba (90, 230, 120, 1.0);
		const GrlVector3 place = vec (one->cover, 0.05), high = vec (one->cover, 0.9);

		lrg_debug_draw_circle (draw, &place, &up, 0.4f, &color, 0.0f);
		lrg_debug_draw_circle (draw, &high, &up, 0.4f, &color, 0.0f);
		lrg_debug_draw_line (draw, &place, &high, &color, 0.0f);
		if (!one->covered)
			lrg_debug_draw_arrow (draw, &feet, &place, 0.25f, &color, 0.0f);
	}
	if (one->now.pace > 0.0 && apart (one->now.position, one->now.goal) > 0.3)
	{
		const GrlColor   color = color_of (one);
		const GrlVector3 goal = vec (one->now.goal, 0.1);

		lrg_debug_draw_arrow (draw, &feet, &goal, 0.3f, &color, 0.0f);
	}
}

/* As long as a foot, where the toes point, and fainter the less is left of it */
static void
draw_prints (LrgDebugDraw *draw,
             GArray       *prints)
{
	guint i;

	for (i = prints->len > PRINTS ? prints->len - PRINTS : 0; i < prints->len; i++)
	{
		const EditorFightPrint *one = &g_array_index (prints, EditorFightPrint, i);
		const GrlColor          color = rgba (180, 130, 240, 0.15 + 0.85 * one->clear);
		GrlVector3              heel = vec (one->at, 0.03), toe = heel;

		if (one->clear < 0.02)
			continue;
		heel.x -= (gfloat) (0.15 * cos (one->way));
		heel.z -= (gfloat) (0.15 * sin (one->way));
		toe.x += (gfloat) (0.15 * cos (one->way));
		toe.z += (gfloat) (0.15 * sin (one->way));
		lrg_debug_draw_line (draw, &heel, &toe, &color, 0.0f);
		lrg_debug_draw_point (draw, &toe, 0.08f, &color, 0.0f);
	}
}

/* Two rings at one and a half sigma: most of a puff is within */
static void
draw_puffs (LrgDebugDraw *draw,
            GArray       *puffs)
{
	const GrlVector3 up = { 0.0f, 1.0f, 0.0f }, side = { 1.0f, 0.0f, 0.0f };
	guint            i;

	for (i = 0; i < puffs->len; i++)
	{
		const EditorFightPuff *one = &g_array_index (puffs, EditorFightPuff, i);
		/* 3 is where nobody sees through */
		const GrlColor         color = rgba (225, 230, 240, 0.2 + 0.8 * one->depth / 3.0);
		const GrlVector3       at = vec (one->at, 0.0);

		lrg_debug_draw_circle (draw, &at, &up, (gfloat) (1.5 * one->radius), &color, 0.0f);
		lrg_debug_draw_circle (draw, &at, &side, (gfloat) (1.5 * one->radius), &color, 0.0f);
	}
}

guint
editor_fight_view_draw (EditorFightView *self,
                        LrgDebugDraw    *draw)
{
	const EditorFighter *one = chosen (self);
	guint                i;

	if (self->look == NULL)
		return 0;
	lrg_debug_draw_push (draw);
	/* walls hide what is wanted most */
	lrg_debug_draw_set_depth_test (draw, FALSE);
	lrg_debug_draw_set_thickness (draw, 2.0f);
	for (i = 0; i < self->look->fighters->len; i++)
		if (g_array_index (self->look->fighters, EditorFighter, i).id != 0)
			draw_body (draw, &g_array_index (self->look->fighters, EditorFighter, i));
	draw_prints (draw, self->look->prints);
	draw_puffs (draw, self->look->puffs);
	if (one != NULL && one->id != 0 && one->now.alive)
		draw_chosen (draw, one);
	lrg_debug_draw_pop (draw);
	return lrg_debug_draw_get_count (draw);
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
	const gfloat point[3] = { (gfloat) at[0], (gfloat) (at[1] + up), (gfloat) at[2] };
	gfloat       x, y;

	if (!lrg_editor_view_project (labels->view, point, &x, &y, NULL))
		return;
	if (editor_paint_reading (labels->list, labels->theme, text, color, labels->ox + x * labels->scale, labels->oy + y * labels->scale, labels->taken))
		labels->n++;
}

guint
editor_fight_view_paint (EditorFightView     *self,
                         LrgPaintList        *list,
                         LrgTheme            *theme,
                         const LrgEditorView *view,
                         gfloat               ox,
                         gfloat               oy,
                         gfloat               scale)
{
	const EditorFighter *one = chosen (self);
	g_autoptr(GArray)    taken = NULL;
	Labels               labels;
	guint                i;

	if (self->look == NULL)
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
	/* what is selected first, for it is always to be read */
	if (one != NULL && one->id != 0)
	{
		const GrlColor    color = color_of (one), green = rgba (90, 230, 120, 1.0);
		g_autofree gchar *text = g_strdup_printf ("%s %s", one->name, one->why);

		label (&labels, one->now.position, TALL + 0.15, &color, text);
		if (one->covered || one->has_cover)
		{
			g_autofree gchar *made = isinf (one->shield.thick) ? g_strdup_printf ("cover: %s", one->shield.name)
			                         : g_strdup_printf ("cover: %.0f mm of %s", one->shield.thick, one->shield.made != NULL ? one->shield.made : "something");

			label (&labels, one->cover, 0.9, &green, made);
		}
	}
	for (i = 0; i < self->look->fighters->len; i++)
	{
		const EditorFighter *other = &g_array_index (self->look->fighters, EditorFighter, i);
		const GrlColor       color = color_of (other);
		g_autofree gchar    *text = NULL;

		if (other == one || other->id == 0)
			continue;
		text = g_strdup_printf ("%s: %s", other->name, say_state (other));
		label (&labels, other->now.position, TALL + 0.15, &color, text);
	}
	return labels.n;
}

/* ==========================================================================
 * Chips, actions, methods
 * ========================================================================== */

static void
give (Giver *giver)
{
	EditorFightView  *self = giver->view;
	g_autoptr(GError) error = NULL;

	if (editor_of (self) != NULL && !editor_fight_give (editor_of (self), selected (self), giver->preset, NULL, &error))
		editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "%s", error->message);
}

static void
on_give (LrgWidget *chip,
         gpointer   user_data)
{
	(void) chip;
	give (user_data);
}

static void
a_give (gpointer data)
{
	give (data);
}

static void
on_part (LrgWidget *chip,
         gpointer   user_data)
{
	EditorFightView *self = user_data;
	guint            i;

	for (i = 0; i < N_PARTS; i++)
		if (self->part_chips[i] == chip)
			show_part (self, (Part) i);
}

static void
on_look (LrgWidget *chip,
         gpointer   user_data)
{
	(void) chip;
	((EditorFightView *) user_data)->asked = TRUE;
}

static void
on_drawn (LrgWidget *chip,
          gpointer   user_data)
{
	EditorFightView *self = user_data;

	(void) chip;
	self->funcs.overlay (self->data);
}

static void
on_run (LrgWidget *chip,
        gpointer   user_data)
{
	EditorFightView  *self = user_data;
	LrgEditorJob     *job = editor_of (self) != NULL ? lrg_editor_job_find_running (editor_of (self), EDITOR_FIGHT_RUN) : NULL;
	g_autoptr(GError) error = NULL;

	(void) chip;
	if (editor_of (self) == NULL)
		return;
	if (job != NULL)
		(void) lrg_editor_job_cancel (job);
	else if (editor_fight_run (editor_of (self), lrg_editor_app_get_project_dir (self->app), NULL, NULL, EDITOR_FIGHT_SECONDS, &error) == NULL)
		editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "%s", error->message);
}

static void
a_show (gpointer data)
{
	EditorFightView *self = data;

	self->funcs.show (self->data);
	show_part (self, PART_PEOPLE);
}

static void
a_run (gpointer data)
{
	EditorFightView *self = data;

	self->funcs.show (self->data);
	show_part (self, PART_EVENTS);
	on_run (NULL, self);
}

static void
a_problems (gpointer data)
{
	EditorFightView *self = data;

	self->funcs.show (self->data);
	show_part (self, PART_PROBLEMS);
}

/* fight.info of a level that plays is about now */
static JsonNode *
m_info (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorApp *app = LRG_EDITOR_APP (user_data);
	LrgWorld3D   *world = app->play != NULL && lrg_editor_play_session_is_playing (app->play) ? lrg_editor_play_session_get_world3d (app->play) : NULL;

	(void) server;
	return editor_fight_info (app->editor, editor_app_base_dir (app), world, params, error);
}

/* ==========================================================================
 * Making it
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
new_row (gpointer box)
{
	LrgWidget *row = LRG_WIDGET (lrg_hbox_new ());

	lrg_container_set_spacing (LRG_CONTAINER (row), 2.0f);
	return add_to (box, row);
}

static void
build (EditorFightView *self,
       LrgWidget       *page)
{
	static const struct { const gchar *name; const gchar *label; } parts[N_PARTS] = {
		{ "fight-part-people", "People" }, { "fight-part-events", "A Fight" }, { "fight-part-problems", "Problems" }
	};
	LrgWidget *row = new_row (page);
	guint      i;

	for (i = 0; i < N_PARTS; i++)
		self->part_chips[i] = add_to (row, editor_chip_new (parts[i].name, LRG_ICON_NONE, parts[i].label, on_part, self));
	self->drawn = add_to (row, editor_chip_new ("fight-drawn", LRG_ICON_EYE, "In View", on_drawn, self));
	for (i = 0; i < N_PARTS; i++)
	{
		self->parts[i] = add_to (page, lrg_vbox_new ());
		lrg_container_set_spacing (LRG_CONTAINER (self->parts[i]), 6.0f);
	}

	/* who they are */
	self->why = add_to (self->parts[PART_PEOPLE], editor_note_new ("fight-why", ""));
	self->cover = add_to (self->parts[PART_PEOPLE], editor_note_new ("fight-cover", ""));
	self->people = add_to (self->parts[PART_PEOPLE], editor_rows_new (self->app, "fight-people", "Nobody fights here: select a node and make it one of these", FALSE));
	self->facts = add_to (self->parts[PART_PEOPLE], editor_rows_new (self->app, "fight-facts", "", FALSE));
	(void) add_to (self->parts[PART_PEOPLE], editor_note_new ("fight-give-title", "Make the selected node a"));
	row = new_row (self->parts[PART_PEOPLE]);
	for (i = 0; i < self->n_givers; i++)
	{
		const EditorFightPreset *preset = &editor_fight_presets (&self->n_givers)[i];
		g_autofree gchar        *name = g_strconcat ("fight-give-", preset->name, NULL);

		(void) add_to (row, editor_chip_new (name, LRG_ICON_NONE, preset->label, on_give, &self->givers[i]));
	}
	row = new_row (self->parts[PART_PEOPLE]);
	(void) add_to (row, editor_chip_new ("fight-look", LRG_ICON_REFRESH, "Look Again", on_look, self));
	self->note = add_to (self->parts[PART_PEOPLE], editor_note_new ("fight-note", ""));

	/* what came of it */
	row = new_row (self->parts[PART_EVENTS]);
	self->run = add_to (row, editor_chip_new ("fight-run", LRG_ICON_PLAY, "Run 30 s", on_run, self));
	self->told = add_to (self->parts[PART_EVENTS], editor_note_new ("fight-told", ""));
	self->totals = add_to (self->parts[PART_EVENTS], editor_rows_new (self->app, "fight-totals", "", FALSE));
	self->events = add_to (self->parts[PART_EVENTS], editor_rows_new (self->app, "fight-events", "Nothing has happened yet", TRUE));

	self->problems = add_to (self->parts[PART_PROBLEMS], editor_rows_new (self->app, "fight-problems", "Nothing is wrong", TRUE));
}

EditorFightView *
editor_fight_view_new (LrgEditorApp               *app,
                       LrgWidget                  *page,
                       const EditorFightViewFuncs *funcs,
                       gpointer                    user_data)
{
	EditorFightView         *self = g_new0 (EditorFightView, 1);
	LrgEditorActions        *actions = lrg_editor_app_get_actions (app);
	const EditorFightPreset *presets = editor_fight_presets (&self->n_givers);
	guint                    i;

	g_set_weak_pointer (&self->app, app);
	self->funcs = *funcs;
	self->data = user_data;
	self->givers = g_new0 (Giver, self->n_givers);
	for (i = 0; i < self->n_givers; i++)
	{
		self->givers[i].view = self;
		self->givers[i].preset = presets[i].name;
		self->givers[i].action = g_strconcat ("fight.give-", presets[i].name, NULL);
		self->givers[i].label = g_strconcat ("Make It a ", presets[i].label, NULL);
	}
	build (self, page);
	show_part (self, PART_PEOPLE);
	lrg_editor_actions_add (actions, "fight.show-page", "Who Fights in the Level", "Fighters", NULL, a_show, NULL, NULL, self);
	lrg_editor_actions_add (actions, "fight.run", "What Comes of a Fight", "Fighters", NULL, a_run, NULL, NULL, self);
	lrg_editor_actions_add (actions, "fight.show-problems", "What Is Wrong with the Fighters", "Fighters", NULL, a_problems, NULL, NULL, self);
	for (i = 0; i < self->n_givers; i++)
		lrg_editor_actions_add (actions, self->givers[i].action, self->givers[i].label, "Fighters", NULL, a_give, NULL, NULL, &self->givers[i]);
	if (app->server != NULL)
		lrg_editor_server_register_method (app->server, "fight.info", m_info, app, NULL);
	return self;
}

void
editor_fight_view_free (EditorFightView *self)
{
	guint i;

	g_clear_weak_pointer (&self->app);
	g_clear_pointer (&self->look, editor_fight_look_free);
	g_clear_pointer (&self->result, json_node_unref);
	for (i = 0; i < self->n_givers; i++)
	{
		g_free (self->givers[i].action);
		g_free (self->givers[i].label);
	}
	g_free (self->givers);
	g_free (self->chosen);
	g_free (self->stage);
	g_free (self);
}
