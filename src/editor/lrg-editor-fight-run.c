/* lrg-editor-fight-run.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What people with guns do when a level is left alone.  As with a blast (lrg-editor-blast-run.c) a
 * job steps a world of a copy of the level on its thread, without a graphics card, and writes down
 * who saw whom, hid, fired, reloaded, was hurt.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-air-private.h"
#include "lrg-editor-fight-private.h"
#include "lrg-editor-fire-private.h"
#include "lrg-editor-server-params-private.h"
#include "../explosive/lrg-grenade-component.h"
#include "../fight/lrg-fighter-component.h"
#include "../firearm/lrg-firearm-component.h"
#include "../level/lrg-level.h"
#include "../level/lrg-level-prepare-private.h"
#include "../life/lrg-creature-component.h"
#include "../world3d/lrg-entity3d.h"

#define STEP        (1.0f / 60.0f)
#define MOST_EVENTS (600u)
#define BURST       (0.7)       /* s without a shot after which the next one is told of anew */
#define AGAIN       (3.0)       /* s before the same is told of the same person again */
#define SORE        (0.5)       /* s over which wounds are one line */
#define THROWN      "Thrown Grenade"
#define SMOKES      "Smoke Grenade"

typedef struct
{
	gdouble time;
	guint   number;             /* in the order of writing */
	gchar  *kind;
	gchar  *text;
	gchar  *guid;
	gchar  *other;              /* GUID of whom it is about, NULL for none */
} Event;

typedef struct
{
	LrgFighterComponent  *fighter;     /* ref */
	LrgCreatureComponent *creature;    /* ref, NULL without one */
	gchar               *name;
	gchar               *guid;
	gchar               *team;
	LrgFirearmComponent *gun;          /* ref, NULL for none */
	struct _Run         *run;

	/* what was so in the step before */
	LrgFighterDoes       does;
	gboolean             sees;
	gboolean             alive;
	gdouble              health;
	gdouble              at[3];
	gdouble              told[LRG_FIGHTER_DOES_FLEE + 1];  /* s when it was told that they did so */
	gchar               *seen_name;
	gdouble              seen_last;    /* s */
	gdouble              panicked;     /* s when they last ran from what a creature fears */

	/* shots that belong together, and wounds */
	guint                burst;
	gdouble              burst_from;
	gdouble              burst_last;
	gchar               *burst_at;
	gdouble              sore;         /* health lost since it was told */
	gdouble              sore_from;

	/* in all */
	guint                shots;
	guint                reloads;
	guint                jams;
	gdouble              saw;          /* s when they first saw a foe, NAN */
	gdouble              died;         /* s, NAN */
	gdouble              fear;
	gdouble              walked;
	gboolean             lived;        /* there was a life in them */
} Fighter;

typedef struct _Run
{
	/* what it takes along; the thread uses it alone until it ends */
	LrgLevel        *level;
	LrgAssetManager *assets;
	gchar           *dir;
	gdouble          seconds;
	gboolean         throws;

	/* on the thread */
	LrgWorld3D      *world;
	gdouble          time;
	GPtrArray       *fighters;
	GArray          *events;
} Run;

static void
run_free (gpointer data)
{
	Run *run = data;

	g_clear_object (&run->level);
	g_clear_object (&run->assets);
	g_free (run->dir);
	g_free (run);
}

static void
fighter_free (gpointer data)
{
	Fighter *one = data;

	if (one->gun != NULL)
		g_signal_handlers_disconnect_by_data (one->gun, one);
	if (one->creature != NULL)
		g_signal_handlers_disconnect_by_data (one->creature, one);
	g_clear_object (&one->gun);
	g_clear_object (&one->creature);
	g_object_unref (one->fighter);
	g_free (one->name);
	g_free (one->guid);
	g_free (one->team);
	g_free (one->seen_name);
	g_free (one->burst_at);
	g_free (one);
}

static void
event_clear (gpointer data)
{
	Event *event = data;

	g_free (event->kind);
	g_free (event->text);
	g_free (event->guid);
	g_free (event->other);
}

LrgEditorJob *
editor_fight_last_run (LrgEditor *editor)
{
	g_autoptr(GList) all = lrg_editor_job_list (editor);
	GList           *l;

	for (l = g_list_last (all); l != NULL; l = l->prev)
		if (g_strcmp0 (lrg_editor_job_get_kind (l->data), EDITOR_FIGHT_RUN) == 0)
			return l->data;
	return NULL;
}

/* ==========================================================================
 * Writing it down
 * ========================================================================== */

static void tell (Run         *run,
                  gdouble      time,
                  const gchar *kind,
                  const gchar *guid,
                  const gchar *other,
                  const gchar *format,
                  ...) G_GNUC_PRINTF (6, 7);

static void
tell (Run         *run,
      gdouble      time,
      const gchar *kind,
      const gchar *guid,
      const gchar *other,
      const gchar *format,
      ...)
{
	Event   event;
	va_list args;

	if (run->events->len >= MOST_EVENTS)
		return;
	event.time = time;
	event.number = run->events->len;
	event.kind = g_strdup (kind);
	va_start (args, format);
	event.text = g_strdup_vprintf (format, args);
	va_end (args);
	event.guid = g_strdup (guid);
	event.other = g_strdup (other);
	g_array_append_val (run->events, event);
}

static gdouble
apart (const gdouble *a,
       const gdouble *b)
{
	return hypot (a[0] - b[0], a[2] - b[2]);
}

/* A burst is told of when it is over, with the time of its first shot */
static void
end_burst (Fighter *one)
{
	if (one->burst == 0)
		return;
	if (one->burst_at != NULL)
		tell (one->run, one->burst_from, "fires", one->guid, NULL, "%s fires %u %s at %s", one->name, one->burst, one->burst == 1 ? "round" : "rounds", one->burst_at);
	else
		tell (one->run, one->burst_from, "fires", one->guid, NULL, "%s fires %u %s", one->name, one->burst, one->burst == 1 ? "round" : "rounds");
	one->burst = 0;
	g_clear_pointer (&one->burst_at, g_free);
}

static void
end_sore (Fighter *one)
{
	if (one->sore > 0.005)
		tell (one->run, one->sore_from, "hurt", one->guid, NULL, "%s is hurt: %.0f %% of their health is left", one->name, 100.0 * one->health);
	one->sore = 0.0;
}

static void
on_fired (LrgFirearmComponent *gun,
          gdouble              speed,
          gdouble              energy,
          Fighter             *one)
{
	(void) gun;
	(void) speed;
	(void) energy;
	if (one->burst == 0)
	{
		one->burst_from = one->run->time;
		one->burst_at = g_strdup (one->sees ? one->seen_name : NULL);
	}
	one->burst++;
	one->burst_last = one->run->time;
	one->shots++;
}

static void
on_jammed (LrgFirearmComponent *gun,
           LrgActionJam         jam,
           Fighter             *one)
{
	(void) gun;
	one->jams++;
	tell (one->run, one->run->time, "jammed", one->guid, NULL, "The gun of %s jams: %s", one->name, sp_nick (LRG_TYPE_ACTION_JAM, (gint) jam));
}

static void
on_died (LrgCreatureComponent *creature,
         const gchar          *cause,
         Fighter              *one)
{
	(void) creature;
	end_burst (one);
	one->sore = 0.0;
	one->died = one->run->time;
	tell (one->run, one->run->time, "died", one->guid, NULL, "%s dies: %s", one->name, cause != NULL && *cause != '\0' ? cause : "nobody knows why");
}

/* ==========================================================================
 * On the thread
 * ========================================================================== */

/* Guns are found in the first steps, for a shooter3d takes hold of its own then */
static void
hold_guns (Run *run)
{
	guint i;

	for (i = 0; i < run->fighters->len; i++)
	{
		Fighter             *one = g_ptr_array_index (run->fighters, i);
		LrgEntity3D         *entity = lrg_component_get_entity (LRG_COMPONENT (one->fighter));
		LrgFirearmComponent *gun = entity != NULL ? editor_fight_gun_of (entity) : NULL;

		if (gun == NULL || one->gun == gun)
			continue;
		if (one->gun != NULL)
			g_signal_handlers_disconnect_by_data (one->gun, one);
		g_set_object (&one->gun, gun);
		g_signal_connect (gun, "fired", G_CALLBACK (on_fired), one);
		g_signal_connect (gun, "jammed", G_CALLBACK (on_jammed), one);
	}
}

static void
find_fighters (Run *run)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (run->world, LRG_TYPE_FIGHTER_COMPONENT);
	guint                i, k;

	for (i = 0; i < all->len; i++)
	{
		LrgComponent *is = g_ptr_array_index (all, i);
		LrgEntity3D  *entity = lrg_component_get_entity (is);
		LrgComponent *creature = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_CREATURE_COMPONENT) : NULL;
		const gchar  *name = entity != NULL ? lrg_entity3d_get_name (entity) : NULL;
		Fighter      *one;

		if (entity == NULL)
			continue;
		one = g_new0 (Fighter, 1);
		one->run = run;
		one->fighter = g_object_ref (LRG_FIGHTER_COMPONENT (is));
		one->name = g_strdup (name != NULL && *name != '\0' ? name : "Somebody");
		one->guid = g_strdup (lrg_entity3d_ensure_guid (entity));
		g_object_get (is, "team", &one->team, NULL);
		one->saw = one->died = NAN;
		one->seen_last = one->panicked = -G_MAXDOUBLE;
		one->health = 1.0;
		for (k = 0; k < G_N_ELEMENTS (one->told); k++)
			one->told[k] = -G_MAXDOUBLE;
		if (creature != NULL)
		{
			one->creature = g_object_ref (LRG_CREATURE_COMPONENT (creature));
			g_signal_connect (creature, "died", G_CALLBACK (on_died), one);
		}
		g_ptr_array_add (run->fighters, one);
	}
}

/* What they have begun to do in this step */
static void
tell_does (Run                 *run,
           Fighter             *one,
           const EditorFighter *now)
{
	const LrgFighterDoes does = now->mind.does;
	const LrgFighterDoes did = one->does;
	const gdouble        foe = apart (now->now.position, now->mind.last);

	one->does = does;
	if (does == did)
		return;
	if (does == LRG_FIGHTER_DOES_RELOAD)
	{
		end_burst (one);
		one->reloads++;
	}
	/* what they did a moment ago already is no news: a head goes up and down */
	if (run->time - one->told[does] < AGAIN && does != LRG_FIGHTER_DOES_RELOAD)
		return;
	one->told[does] = run->time;
	switch (does)
	{
	case LRG_FIGHTER_DOES_HIDE:
		tell (run, run->time, "hides", one->guid, NULL, now->view.covered ? "%s stays down behind cover: fear %.0f %%" : now->view.has_cover ? "%s runs for cover: fear %.0f %%" : "%s lies down flat, for there is no cover: fear %.0f %%",
		      one->name, 100.0 * now->mind.fear);
		break;
	case LRG_FIGHTER_DOES_RELOAD:
		tell (run, run->time, "reloads", one->guid, NULL, "%s changes the magazine", one->name);
		break;
	case LRG_FIGHTER_DOES_CLEAR:
		tell (run, run->time, "clears", one->guid, NULL, "%s clears the jam", one->name);
		break;
	case LRG_FIGHTER_DOES_FLEE:
		tell (run, run->time, "flees", one->guid, NULL, "%s runs from a %s, %.0f m away", one->name, now->danger != NULL ? now->danger : "danger", apart (now->now.position, now->view.danger_at));
		break;
	case LRG_FIGHTER_DOES_TRACK:
		tell (run, run->time, "tracks", one->guid, NULL, "%s follows footprints", one->name);
		break;
	case LRG_FIGHTER_DOES_SEARCH:
		tell (run, run->time, "searches", one->guid, now->foe_guid, "%s goes to look where %s was, %.0f m away", one->name, now->foe != NULL ? now->foe : one->seen_name != NULL ? one->seen_name : "somebody", foe);
		break;
	case LRG_FIGHTER_DOES_WAIT:
		if (did == LRG_FIGHTER_DOES_SEARCH || did == LRG_FIGHTER_DOES_TRACK)
			tell (run, run->time, "gives-up", one->guid, NULL, "%s gives up and goes back to their post", one->name);
		break;
	case LRG_FIGHTER_DOES_WATCH:
		if (!now->view.sees && now->heard != NULL)
			tell (run, run->time, "hears", one->guid, NULL, "%s hears something: %s, %.0f m away", one->name, now->heard, apart (now->now.position, now->view.heard));
		break;
	default:
		break;
	}
}

static void
look_at (Run                 *run,
         Fighter             *one,
         const EditorFighter *now)
{
	const gboolean first = !one->lived;

	if (now == NULL || now->id == 0)
		return;
	if (!first)
		one->walked += apart (now->now.position, one->at);
	memcpy (one->at, now->now.position, sizeof one->at);
	one->lived = TRUE;
	one->alive = now->now.alive;
	one->fear = MAX (one->fear, now->mind.fear);
	if (!first && now->now.health < one->health - 1e-6)
	{
		if (one->sore == 0.0)
			one->sore_from = run->time;
		one->sore += one->health - now->now.health;
	}
	one->health = now->now.health;
	if (one->sore > 0.0 && run->time - one->sore_from >= SORE)
		end_sore (one);
	if (one->burst > 0 && run->time - one->burst_last >= BURST)
		end_burst (one);
	if (!one->alive)
		return;
	if (now->view.sees)
	{
		const gchar *who = now->foe != NULL ? now->foe : "somebody";

		if (isnan (one->saw))
			one->saw = run->time;
		if (g_strcmp0 (one->seen_name, who) != 0 || run->time - one->seen_last > AGAIN)
			tell (run, run->time, "sees", one->guid, now->foe_guid, "%s sees %s, %.0f m away", one->name, who, apart (now->now.position, now->view.foe));
		if (g_strcmp0 (one->seen_name, who) != 0)
		{
			g_free (one->seen_name);
			one->seen_name = g_strdup (who);
		}
		one->seen_last = run->time;
	}
	one->sees = now->view.sees;
	if (now->now.action == LRG_LIFE_ACTION_FLEE)
	{
		if (run->time - one->panicked > AGAIN)
			tell (run, run->time, "panics", one->guid, NULL, "%s runs away in fear of %s", one->name, now->dread != NULL ? now->dread : "something");
		one->panicked = run->time;
		return;
	}
	tell_does (run, one, now);
}

static gint
by_time (gconstpointer a,
         gconstpointer b)
{
	const Event *x = a, *y = b;

	return x->time < y->time ? -1 : x->time > y->time ? 1 : x->number < y->number ? -1 : 1;
}

static void
set_rounded (JsonObject  *o,
             const gchar *key,
             gdouble      v,
             gdouble      parts)
{
	/* JSON has no numbers that are none: what did not happen is left out */
	if (isfinite (v))
		json_object_set_double_member (o, key, round (v * parts) / parts);
}

static JsonNode *
say_all (Run    *run,
         gint64  began)
{
	JsonObject            *o = json_object_new ();
	JsonArray             *a = json_array_new ();
	g_autoptr(GHashTable)  sides = g_hash_table_new (g_str_hash, g_str_equal);
	guint                  i;

	set_rounded (o, "seconds", run->time, 100.0);
	for (i = 0; i < run->fighters->len; i++)
	{
		Fighter    *one = g_ptr_array_index (run->fighters, i);
		JsonObject *r = json_object_new ();

		end_burst (one);
		end_sore (one);
		json_object_set_string_member (r, "node", one->guid);
		json_object_set_string_member (r, "name", one->name);
		json_object_set_string_member (r, "team", one->team != NULL ? one->team : "");
		json_object_set_boolean_member (r, "alive", one->lived && one->alive);
		set_rounded (r, "health", one->lived ? one->health : NAN, 1000.0);
		set_rounded (r, "saw", one->saw, 100.0);
		set_rounded (r, "died", one->died, 100.0);
		json_object_set_int_member (r, "shots", one->shots);
		json_object_set_int_member (r, "reloads", one->reloads);
		json_object_set_int_member (r, "jams", one->jams);
		set_rounded (r, "fear", one->fear, 100.0);
		set_rounded (r, "walked", one->walked, 10.0);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "fighters", a);
	a = json_array_new ();
	for (i = 0; i < run->fighters->len; i++)
	{
		const Fighter *one = g_ptr_array_index (run->fighters, i);
		const gchar   *team = one->team != NULL ? one->team : "";
		JsonObject    *side;
		guint          k, all = 0, alive = 0;

		if (!g_hash_table_add (sides, (gpointer) team))
			continue;
		for (k = 0; k < run->fighters->len; k++)
		{
			const Fighter *other = g_ptr_array_index (run->fighters, k);

			if (strcmp (other->team != NULL ? other->team : "", team) != 0)
				continue;
			all++;
			alive += other->lived && other->alive ? 1u : 0u;
		}
		side = json_object_new ();
		json_object_set_string_member (side, "team", team);
		json_object_set_int_member (side, "alive", alive);
		json_object_set_int_member (side, "of", all);
		json_array_add_object_element (a, side);
	}
	json_object_set_array_member (o, "sides", a);
	a = json_array_new ();
	g_array_sort (run->events, by_time);
	for (i = 0; i < run->events->len; i++)
	{
		const Event *event = &g_array_index (run->events, Event, i);
		JsonObject  *r = json_object_new ();

		set_rounded (r, "time", event->time, 100.0);
		json_object_set_string_member (r, "kind", event->kind);
		json_object_set_string_member (r, "text", event->text);
		if (event->guid != NULL)
			json_object_set_string_member (r, "node", event->guid);
		if (event->other != NULL)
			json_object_set_string_member (r, "other", event->other);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "events", a);
	set_rounded (o, "took", 1e-6 * (gdouble) (g_get_monotonic_time () - began), 100.0);
	return sp_node (o);
}

static void
arm_thrown (Run *run)
{
	LrgEntity3D  *entity = lrg_world3d_find_by_name (run->world, THROWN);
	LrgComponent *grenade = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_GRENADE_COMPONENT) : NULL;

	if (grenade != NULL && lrg_grenade_component_arm (LRG_GRENADE_COMPONENT (grenade)))
		tell (run, run->time, "grenade", NULL, NULL, "A grenade lands");
}

static gboolean
go_on (Run           *run,
       LrgEditorJob  *job,
       GCancellable  *cancellable,
       GError       **error)
{
	const guint steps = MAX ((guint) (run->seconds * 60.0 + 0.5), 1u);
	guint       i, k;

	lrg_editor_job_report (job, 0.0, "Making the level");
	if (!_lrg_level_instantiate_3d_aside (run->level, run->world, run->assets, run->dir, error))
		return FALSE;
	(void) lrg_world3d_ensure_physics (run->world);
	find_fighters (run);
	for (i = 0; i < steps; i++)
	{
		g_autoptr(EditorFightLook) look = NULL;

		if (g_cancellable_set_error_if_cancelled (cancellable, error))
			return FALSE;
		/* what a signal tells of has the time of the end of its step, as all else */
		run->time = (gdouble) (i + 1u) / 60.0;
		lrg_world3d_step (run->world, STEP);
		if (i < 4u || i % 60u == 0)
			hold_guns (run);
		/* the first step gives a grenade what is in it */
		if (i == 1u && run->throws)
			arm_thrown (run);
		/* nobody's cover is asked for, which is most of the work */
		look = editor_fight_read (run->world, "");
		for (k = 0; k < run->fighters->len; k++)
			look_at (run, g_ptr_array_index (run->fighters, k), editor_fight_look_find (look, ((Fighter *) g_ptr_array_index (run->fighters, k))->guid));
		if (i % 30u == 0)
		{
			g_autofree gchar *stage = g_strdup_printf ("%.1f of %.1f s", run->time, run->seconds);

			lrg_editor_job_report (job, 0.99 * i / steps, stage);
		}
	}
	return TRUE;
}

static gboolean
run_job (LrgEditorJob  *job,
         GCancellable  *cancellable,
         gpointer       user_data,
         GError       **error)
{
	Run          *run = user_data;
	const gint64  began = g_get_monotonic_time ();
	gboolean      good;

	run->fighters = g_ptr_array_new_with_free_func (fighter_free);
	run->events = g_array_new (FALSE, FALSE, sizeof (Event));
	g_array_set_clear_func (run->events, event_clear);
	run->world = lrg_world3d_new ();
	good = go_on (run, job, cancellable, error);
	if (good)
		lrg_editor_job_set_result (job, say_all (run, began));
	/* the world goes on the thread that made it */
	g_clear_pointer (&run->fighters, g_ptr_array_unref);
	g_clear_pointer (&run->events, g_array_unref);
	g_clear_object (&run->world);
	return good;
}

/* ==========================================================================
 * Starting it
 * ========================================================================== */

static void
add_thing (LrgLevel     *level,
           const gchar  *name,
           const gchar  *parts,
           const gfloat *at)
{
	static const gfloat nothing[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	g_autoptr(LrgNode)  node = editor_air_make_node (name, parts, nothing, nothing);

	lrg_node_set_location_xyz (node, at[0], at[1], at[2]);
	lrg_node_add_child (lrg_level_get_root (level), node);
}

LrgEditorJob *
editor_fight_run (LrgEditor     *editor,
                  const gchar   *project_dir,
                  const gfloat  *smoke,
                  const gfloat  *thrown,
                  gdouble        seconds,
                  GError       **error)
{
	g_autoptr(GPtrArray)  all = editor_fight_in_level (editor);
	g_autofree gchar     *label = NULL;
	Run                  *run;

	if (lrg_editor_job_find_running (editor, EDITOR_FIGHT_RUN) != NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "A fight is being worked out already: wait for it, or cancel its job");
		return NULL;
	}
	if (all->len == 0)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "Nobody in this level has a fighter3d: fight.give makes one");
		return NULL;
	}
	run = g_new0 (Run, 1);
	run->level = editor_air_copy_level (editor, project_dir, &run->dir, error);
	if (run->level == NULL)
	{
		run_free (run);
		return NULL;
	}
	editor_fight_strip (run->level, TRUE);
	/* what the smoke grenade of data/explosives/ gives */
	if (smoke != NULL)
		add_thing (run->level, SMOKES, "smoke3d:rate=8;lasts=75;radius=0.3", smoke);
	if (thrown != NULL)
	{
		add_thing (run->level, THROWN, "grenade3d:kind=fragmentation;fuse=4;impact=false|rigid-body3d:body-kind=dynamic;mass=0.4;linear-damping=0.05;angular-damping=1.8|collider3d:kind=capsule;radius=0.032;half-height=0.006", thrown);
		run->throws = TRUE;
	}
	editor_fire_note_level (run->dir, project_dir);
	run->assets = editor_fire_copy_assets (project_dir);
	run->seconds = CLAMP (seconds, 0.1, EDITOR_FIGHT_MOST_SECONDS);
	label = g_strdup_printf ("Fight for %.0f s", run->seconds);
	return lrg_editor_job_start (editor, EDITOR_FIGHT_RUN, label, run_job, run, run_free, error);
}
