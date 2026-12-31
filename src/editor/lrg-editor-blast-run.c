/* lrg-editor-blast-run.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What happens when something in the level is set off.  As with a fire (lrg-editor-fire-run.c) a
 * copy of the level is cut down to what a blast has to do with, and a job steps a world of it on its
 * thread, without a graphics card.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-air-private.h"
#include "lrg-editor-blast-private.h"
#include "lrg-editor-fire-private.h"
#include "lrg-editor-server-params-private.h"
#include "../air/lrg-air-charge-component.h"
#include "../air/lrg-air-pane-component.h"
#include "../destruction/lrg-fire-component.h"
#include "../explosive/lrg-blowout-component.h"
#include "../explosive/lrg-smoke-component.h"
#include "../level/lrg-level-prepare-private.h"
#include "../substance/lrg-failure-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-entity3d.h"

#define STEP        (1.0f / 60.0f)
#define MOST_EVENTS (400u)
#define THROWS      (0.5f)         /* m/s that a body gets in one step: a wave, a piece or a blow */
#define THROWN      (1.0f)         /* m/s: what is slower was only shaken */
#define LINGERS     (6.0)          /* s that are looked at after a fuse has burnt */

/* An air-charge3d, a grenade3d, a smoke3d */
typedef struct
{
	LrgComponent *part;            /* ref */
	gchar        *name;
	gchar        *guid;
	gdouble       off;             /* s, NAN when it did not go off */
	gdouble       tnt;             /* kg */
} Thing;

typedef struct
{
	LrgAirPaneComponent *pane;     /* ref */
	gchar               *name;
	gchar               *guid;
	gdouble              broke;
} Pane;

/* A flame3d or a blowout3d */
typedef struct
{
	LrgComponent *fire;            /* ref */
	gchar        *name;
	gchar        *guid;
	gboolean      burnt;           /* when it was set off */
	gdouble       out;             /* s when it last went out, and when it last burnt again */
	gdouble       again;
	gdouble       caught;
} Fire;

/* A panel that breaks */
typedef struct
{
	LrgFailureComponent *panel;    /* ref */
	gchar               *name;
	gchar               *guid;
	guint                hits;
	guint                through;
	gdouble              first;
	guint                now;      /* in this step */
	guint                now_through;
} Panel;

typedef struct
{
	LrgRigidBodyComponent *body;   /* ref */
	gchar                 *name;
	gchar                 *guid;
	gfloat                 was[3]; /* m/s in the step before */
	gdouble                thrown; /* s */
	gdouble                fastest;
} Body;

typedef struct
{
	/* what it takes along; the thread uses it alone until it ends */
	LrgLevel        *level;
	LrgAssetManager *assets;
	gchar           *dir;
	gchar           *what;         /* GUID */
	gboolean         throws;
	gfloat           velocity[3];
	gdouble          burns;
	gdouble          seconds;

	/* on the thread */
	LrgWorld3D      *world;
	gdouble          time;         /* s since it was set off, below 0 before */
	GPtrArray       *things;
	GPtrArray       *panes;
	GPtrArray       *fires;
	GPtrArray       *panels;
	GPtrArray       *bodies;
	JsonArray       *events;
	guint            told;         /* how many of them there were before this step */
	guint            debris;       /* pieces that came off what is destructible */
	guint            debris_now;
	LrgDestructionWorld *breaks;   /* ref; whose signals are heard */
} Run;

/* All of these begin with an object that is held and two words */
typedef struct
{
	GObject *object;
	gchar   *name;
	gchar   *guid;
} Named;

static void
named_free (gpointer data)
{
	Named *one = data;

	g_object_unref (one->object);
	g_free (one->name);
	g_free (one->guid);
	g_free (one);
}

static void
run_free (gpointer data)
{
	Run *run = data;

	g_clear_object (&run->level);
	g_clear_object (&run->assets);
	g_free (run->dir);
	g_free (run->what);
	g_free (run);
}

/* ==========================================================================
 * Words and numbers
 * ========================================================================== */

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

static void tell (Run         *run,
                  const gchar *kind,
                  const gchar *guid,
                  const gchar *format,
                  ...) G_GNUC_PRINTF (4, 5);

static void
tell (Run         *run,
      const gchar *kind,
      const gchar *guid,
      const gchar *format,
      ...)
{
	JsonObject       *o;
	g_autofree gchar *text = NULL;
	va_list           args;

	if (json_array_get_length (run->events) >= MOST_EVENTS)
		return;
	va_start (args, format);
	text = g_strdup_vprintf (format, args);
	va_end (args);
	o = json_object_new ();
	/* a wave needs thousandths */
	set_rounded (o, "time", run->time, 1000.0);
	json_object_set_string_member (o, "kind", kind);
	json_object_set_string_member (o, "text", text);
	if (guid != NULL)
		json_object_set_string_member (o, "node", guid);
	json_array_add_object_element (run->events, o);
}

static gchar *
weight_of (gdouble kilograms)
{
	return kilograms < 0.1 ? g_strdup_printf ("%.1f g", 1e3 * kilograms) : kilograms < 1.0 ? g_strdup_printf ("%.0f g", 1e3 * kilograms) : g_strdup_printf ("%.3g kg", kilograms);
}

LrgEditorJob *
editor_blast_last_run (LrgEditor *editor)
{
	g_autoptr(GList) all = lrg_editor_job_list (editor);
	GList           *l;

	for (l = g_list_last (all); l != NULL; l = l->prev)
		if (g_strcmp0 (lrg_editor_job_get_kind (l->data), EDITOR_BLAST_RUN) == 0)
			return l->data;
	return NULL;
}

/* ==========================================================================
 * What is heard of
 * ========================================================================== */

/* The one of @all that is about @object; NULL for none */
static gpointer
find (GPtrArray *all,
      gpointer   object)
{
	guint i;

	for (i = 0; i < all->len; i++)
		if ((gpointer) ((Named *) g_ptr_array_index (all, i))->object == object)
			return g_ptr_array_index (all, i);
	return NULL;
}

static void
on_exploded (LrgAirChargeComponent *charge,
             gdouble                tnt,
             gdouble                when,
             Run                   *run)
{
	Thing            *thing = find (run->things, charge);
	g_autofree gchar *much = weight_of (tnt);

	(void) when;
	if (thing == NULL)
		return;
	thing->off = run->time;
	thing->tnt = tnt;
	tell (run, "exploded", thing->guid, "%s goes off, worth %s of TNT", thing->name, much);
	/* it says so when it is done with the fires, but it was the first of all that */
	if (json_array_get_length (run->events) > run->told + 1u)
	{
		JsonArray  *old = run->events;
		const guint n = json_array_get_length (old);
		guint       i;

		run->events = json_array_new ();
		for (i = 0; i < run->told; i++)
			json_array_add_element (run->events, json_array_dup_element (old, i));
		json_array_add_element (run->events, json_array_dup_element (old, n - 1u));
		for (i = run->told; i + 1u < n; i++)
			json_array_add_element (run->events, json_array_dup_element (old, i));
		json_array_unref (old);
	}
}

static void
on_goes_off (LrgGrenadeComponent *grenade,
             Run                 *run)
{
	static const gchar *const does[] = { NULL, "gives off smoke", NULL, "burns white", "breaks and throws burning liquid about" };
	Thing                    *thing = find (run->things, grenade);
	LrgGrenadeKind            kind = LRG_GRENADE_KIND_FRAGMENTATION;

	if (thing == NULL)
		return;
	thing->off = run->time;
	g_object_get (grenade, "kind", &kind, NULL);
	/* one with a charge is told of when that explodes */
	if ((guint) kind < G_N_ELEMENTS (does) && does[kind] != NULL)
		tell (run, "goes-off", thing->guid, "%s %s", thing->name, does[kind]);
}

static void
on_ended (LrgSmokeComponent *smoke,
          Run               *run)
{
	Thing *thing = find (run->things, smoke);

	if (thing != NULL)
		tell (run, "ended", thing->guid, "%s gives no more smoke", thing->name);
}

static void
on_broke (LrgAirPaneComponent *part,
          gdouble              pressure,
          Run                 *run)
{
	Pane *pane = find (run->panes, part);

	if (pane == NULL)
		return;
	pane->broke = run->time;
	tell (run, "broke", pane->guid, "%s breaks at %.1f kPa", pane->name, 1e-3 * fabs (pressure));
}

static void
burn_again (Run      *run,
            gpointer  part,
            gboolean  by_steel)
{
	Fire *fire = find (run->fires, part);

	if (fire == NULL)
		return;
	if (isnan (fire->out))
	{
		fire->caught = run->time;
		tell (run, "caught", fire->guid, "%s burns", fire->name);
		return;
	}
	fire->again = run->time;
	tell (run, "again", fire->guid, by_steel ? "The hot steel of %s lights it again" : "%s burns again", fire->name);
}

static void
on_caught (LrgFlameComponent *flame,
           Run               *run)
{
	burn_again (run, flame, FALSE);
}

static void
on_well_caught (LrgBlowoutComponent *well,
                gboolean             again,
                Run                 *run)
{
	burn_again (run, well, again);
}

static void
on_out (LrgFlameComponent *flame,
        gboolean           burnt,
        Run               *run)
{
	Fire *fire = find (run->fires, flame);

	if (fire == NULL)
		return;
	/* put_out() makes it cold; what has no air glows on */
	if (burnt || lrg_flame_component_get_phase (flame) == LRG_BURN_PHASE_STARVED)
	{
		tell (run, burnt ? "burnt-out" : "starved", fire->guid, burnt ? "%s is burnt out" : "%s has no air left for flames", fire->name);
		return;
	}
	fire->out = run->time;
	fire->again = NAN;
	tell (run, "out", fire->guid, "%s is blown out", fire->name);
}

static void
on_well_out (LrgBlowoutComponent *well,
             Run                 *run)
{
	Fire *fire = find (run->fires, well);

	if (fire == NULL)
		return;
	fire->out = run->time;
	fire->again = NAN;
	tell (run, "out", fire->guid, "%s is blown out, and gushes on", fire->name);
}

static void
on_struck (LrgFailureComponent  *part,
           const LrgFailureMark *mark,
           gpointer              point,
           gpointer              direction,
           Run                  *run)
{
	Panel *panel = find (run->panels, part);

	(void) point;
	(void) direction;
	if (panel == NULL)
		return;
	panel->now++;
	panel->now_through += mark->through ? 1u : 0u;
}

static void
on_debris (LrgDestructionWorld *breaks,
           LrgDestructible     *destructible,
           guint                body,
           gdouble              volume,
           guint                piece,
           Run                 *run)
{
	(void) breaks;
	(void) destructible;
	(void) body;
	(void) volume;
	(void) piece;
	run->debris_now++;
}

/* ==========================================================================
 * On the thread
 * ========================================================================== */

/* A new one for @part unless there is one already */
static gpointer
note (GPtrArray    *all,
      LrgComponent *part,
      gsize         size)
{
	LrgEntity3D *entity = lrg_component_get_entity (part);
	const gchar *name;
	Named       *one;

	if (entity == NULL || find (all, part) != NULL)
		return NULL;
	one = g_malloc0 (size);
	name = lrg_entity3d_get_name (entity);
	one->object = g_object_ref (G_OBJECT (part));
	one->name = g_strdup (name != NULL && *name != '\0' ? name : "Something");
	one->guid = g_strdup (lrg_entity3d_ensure_guid (entity));
	g_ptr_array_add (all, one);
	return one;
}

static void
note_things (Run       *run,
             GType      type,
             GCallback  heard,
             const gchar *signal_name)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (run->world, type);
	guint                i;

	for (i = 0; i < all->len; i++)
	{
		Thing *thing = note (run->things, g_ptr_array_index (all, i), sizeof (Thing));

		if (thing == NULL)
			continue;
		thing->off = NAN;
		g_signal_connect (thing->part, signal_name, heard, run);
	}
}

/* Everything that is not known yet: some of it is made in the first steps.  With @bodies, those
 * too: they are looked for once, before it is set off, for afterwards there are only pieces. */
static void
find_all (Run      *run,
          gboolean  bodies)
{
	static const struct { GType (*type) (void); } burns[] = { { lrg_flame_component_get_type }, { lrg_blowout_component_get_type } };
	g_autoptr(GPtrArray) panes = lrg_world3d_get_components_of_type (run->world, LRG_TYPE_AIR_PANE_COMPONENT);
	g_autoptr(GPtrArray) panels = lrg_world3d_get_components_of_type (run->world, LRG_TYPE_FAILURE_COMPONENT);
	g_autoptr(GPtrArray) moves = NULL;
	guint                i, k;

	note_things (run, LRG_TYPE_AIR_CHARGE_COMPONENT, G_CALLBACK (on_exploded), "exploded");
	note_things (run, LRG_TYPE_GRENADE_COMPONENT, G_CALLBACK (on_goes_off), "goes-off");
	note_things (run, LRG_TYPE_SMOKE_COMPONENT, G_CALLBACK (on_ended), "ended");
	for (i = 0; i < panes->len; i++)
	{
		Pane *pane = note (run->panes, g_ptr_array_index (panes, i), sizeof (Pane));

		if (pane == NULL)
			continue;
		pane->broke = NAN;
		g_signal_connect (pane->pane, "broke", G_CALLBACK (on_broke), run);
	}
	for (k = 0; k < G_N_ELEMENTS (burns); k++)
	{
		g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (run->world, burns[k].type ());

		for (i = 0; i < all->len; i++)
		{
			Fire *fire = note (run->fires, g_ptr_array_index (all, i), sizeof (Fire));

			if (fire == NULL)
				continue;
			fire->out = fire->again = fire->caught = NAN;
			g_signal_connect (fire->fire, "caught", k == 0 ? G_CALLBACK (on_caught) : G_CALLBACK (on_well_caught), run);
			g_signal_connect (fire->fire, "went-out", k == 0 ? G_CALLBACK (on_out) : G_CALLBACK (on_well_out), run);
		}
	}
	for (i = 0; i < panels->len; i++)
	{
		Panel *panel = note (run->panels, g_ptr_array_index (panels, i), sizeof (Panel));

		if (panel == NULL)
			continue;
		panel->first = NAN;
		g_signal_connect (panel->panel, "struck", G_CALLBACK (on_struck), run);
	}
	if (run->breaks == NULL && lrg_world3d_has_destruction (run->world))
	{
		run->breaks = g_object_ref (lrg_world3d_get_destruction (run->world));
		g_signal_connect (run->breaks, "debris-spawned", G_CALLBACK (on_debris), run);
	}
	if (!bodies)
		return;
	moves = lrg_world3d_get_components_of_type (run->world, LRG_TYPE_RIGID_BODY_COMPONENT);
	for (i = 0; i < moves->len; i++)
	{
		LrgRigidBodyComponent *is = g_ptr_array_index (moves, i);
		LrgDynamicsBodyKind    kind = LRG_DYNAMICS_BODY_STATIC;
		LrgEntity3D           *entity = lrg_component_get_entity (LRG_COMPONENT (is));
		Body                  *body;

		g_object_get (is, "body-kind", &kind, NULL);
		/* what goes off itself is no witness */
		if (kind != LRG_DYNAMICS_BODY_DYNAMIC || entity == NULL || lrg_entity3d_get_component (entity, LRG_TYPE_AIR_CHARGE_COMPONENT) != NULL ||
		    lrg_entity3d_get_component (entity, LRG_TYPE_GRENADE_COMPONENT) != NULL)
			continue;
		body = note (run->bodies, LRG_COMPONENT (is), sizeof (Body));
		if (body == NULL)
			continue;
		body->thrown = NAN;
		lrg_rigid_body_component_get_linear_velocity (is, body->was);
	}
}

static gboolean
burns_now (Fire *fire)
{
	LrgBlowoutState state;

	if (LRG_IS_FLAME_COMPONENT (fire->fire))
		return lrg_flame_component_get_phase (LRG_FLAME_COMPONENT (fire->fire)) == LRG_BURN_PHASE_BURNING;
	lrg_blowout_component_get_state (LRG_BLOWOUT_COMPONENT (fire->fire), &state);
	return state.lit;
}

/* What was struck, came off or was thrown in this step */
static void
look (Run *run)
{
	guint i, k;

	for (i = 0; i < run->panels->len; i++)
	{
		Panel *panel = g_ptr_array_index (run->panels, i);

		if (panel->now == 0)
			continue;
		if (isnan (panel->first))
			panel->first = run->time;
		if (panel->now == 1)
			tell (run, "struck", panel->guid, panel->now_through > 0 ? "%s is struck and broken through" : "%s is struck and holds", panel->name);
		else
			tell (run, "struck", panel->guid, "%s is struck %u times, %u of them go through", panel->name, panel->now, panel->now_through);
		panel->hits += panel->now;
		panel->through += panel->now_through;
		panel->now = panel->now_through = 0;
	}
	if (run->debris_now > 0)
	{
		run->debris += run->debris_now;
		tell (run, "debris", NULL, run->debris_now == 1 ? "%u piece comes off what is destructible" : "%u pieces come off what is destructible", run->debris_now);
		run->debris_now = 0;
	}
	for (i = 0; i < run->bodies->len; i++)
	{
		Body   *body = g_ptr_array_index (run->bodies, i);
		gfloat  now[3], change = 0.0f, speed = 0.0f, before = 0.0f;

		if (lrg_component_get_entity (LRG_COMPONENT (body->body)) == NULL)
			continue;
		lrg_rigid_body_component_get_linear_velocity (body->body, now);
		for (k = 0; k < 3; k++)
		{
			change += (now[k] - body->was[k]) * (now[k] - body->was[k]);
			speed += now[k] * now[k];
			before += body->was[k] * body->was[k];
		}
		memcpy (body->was, now, sizeof now);
		/* what lands gets slower, and what falls gets faster by little at a time */
		if (isnan (body->thrown) && change > THROWS * THROWS && speed > before && speed > THROWN * THROWN)
		{
			body->thrown = run->time;
			tell (run, "thrown", body->guid, "%s is thrown with %.1f m/s", body->name, (gdouble) sqrtf (speed));
		}
		if (!isnan (body->thrown))
			body->fastest = MAX (body->fastest, (gdouble) sqrtf (speed));
	}
}

/* One step, and what is told of it.  Cells of a fire3d have no signal: they are counted. */
static void
go_on (Run *run)
{
	LrgFireSystem *cells = lrg_fire_component_find (run->world);
	const guint    burnt = cells != NULL ? lrg_fire_system_get_burning_count (cells) : 0;
	guint          left, i;
	gboolean       bang = FALSE;

	run->told = json_array_get_length (run->events);
	lrg_world3d_step (run->world, STEP);
	look (run);
	for (i = run->told; i < json_array_get_length (run->events); i++)
		bang = bang || strcmp (json_object_get_string_member (json_array_get_object_element (run->events, i), "kind"), "exploded") == 0;
	cells = bang ? lrg_fire_component_find (run->world) : NULL;
	left = cells != NULL ? lrg_fire_system_get_burning_count (cells) : burnt;
	if (left < burnt)
		tell (run, "cells", NULL, "%u of %u burning cells go out", burnt - left, burnt);
}

static gboolean
set_off (Run     *run,
         GError **error)
{
	LrgEntity3D  *entity = lrg_world3d_find_by_guid (run->world, run->what);
	LrgComponent *part;

	/* a grenade has got a charge of its own by now, which is for its fuse */
	if (entity != NULL && (part = lrg_entity3d_get_component (entity, LRG_TYPE_GRENADE_COMPONENT)) != NULL)
	{
		gdouble fuse = 0.0;
		Thing  *thing = find (run->things, part);

		if (run->throws)
			(void) lrg_grenade_component_throw (LRG_GRENADE_COMPONENT (part), run->velocity);
		else
			(void) lrg_grenade_component_arm (LRG_GRENADE_COMPONENT (part));
		g_object_get (part, "fuse", &fuse, NULL);
		tell (run, "armed", run->what, run->throws ? "%s is thrown, its fuse burns for %.1f s" : "The fuse of %s burns for %.1f s", thing != NULL ? thing->name : "It", fuse);
		return TRUE;
	}
	if (entity != NULL && (part = lrg_entity3d_get_component (entity, LRG_TYPE_AIR_CHARGE_COMPONENT)) != NULL)
	{
		(void) lrg_air_charge_component_detonate (LRG_AIR_CHARGE_COMPONENT (part), 0.0);
		return TRUE;
	}
	if (entity != NULL && (part = lrg_entity3d_get_component (entity, LRG_TYPE_SMOKE_COMPONENT)) != NULL)
	{
		Thing *thing = find (run->things, part);

		lrg_smoke_component_start (LRG_SMOKE_COMPONENT (part));
		if (thing != NULL)
			thing->off = run->time;
		tell (run, "goes-off", run->what, "%s gives off smoke", thing != NULL ? thing->name : "It");
		return TRUE;
	}
	if (entity != NULL && (part = lrg_entity3d_get_component (entity, LRG_TYPE_BLOWOUT_COMPONENT)) != NULL)
	{
		(void) lrg_blowout_component_light (LRG_BLOWOUT_COMPONENT (part));
		return TRUE;
	}
	g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "What was to be set off is not in the level that was made of it: is it hidden or switched off?");
	return FALSE;
}

/* All that can burn, for the time before */
static void
light_all (Run *run)
{
	guint i;

	for (i = 0; i < run->fires->len; i++)
	{
		Fire *fire = g_ptr_array_index (run->fires, i);

		if (burns_now (fire))
			continue;
		if (LRG_IS_BLOWOUT_COMPONENT (fire->fire))
			(void) lrg_blowout_component_light (LRG_BLOWOUT_COMPONENT (fire->fire));
		else if (lrg_flame_component_light (LRG_FLAME_COMPONENT (fire->fire)) && isnan (fire->caught))
			burn_again (run, fire->fire, FALSE);
	}
}

static JsonNode *
say_all (Run    *run,
         gint64  began)
{
	JsonObject *o = json_object_new ();
	JsonArray  *a = json_array_new ();
	guint       i;

	json_object_set_string_member (o, "node", run->what);
	set_rounded (o, "seconds", run->time, 100.0);
	set_rounded (o, "burns", run->burns, 100.0);
	for (i = 0; i < run->things->len; i++)
	{
		const Thing *thing = g_ptr_array_index (run->things, i);
		JsonObject  *r;

		if (isnan (thing->off))
			continue;
		r = json_object_new ();
		json_object_set_string_member (r, "node", thing->guid);
		json_object_set_string_member (r, "name", thing->name);
		set_rounded (r, "time", thing->off, 1000.0);
		if (thing->tnt > 0.0)
			set_rounded (r, "tnt", thing->tnt, 1e6);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "went_off", a);
	a = json_array_new ();
	for (i = 0; i < run->panes->len; i++)
	{
		const Pane *pane = g_ptr_array_index (run->panes, i);
		JsonObject *r = json_object_new ();

		json_object_set_string_member (r, "node", pane->guid);
		json_object_set_string_member (r, "name", pane->name);
		set_rounded (r, "broke", pane->broke, 1000.0);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "panes", a);
	a = json_array_new ();
	for (i = 0; i < run->panels->len; i++)
	{
		const Panel *panel = g_ptr_array_index (run->panels, i);
		JsonObject  *r = json_object_new ();

		json_object_set_string_member (r, "node", panel->guid);
		json_object_set_string_member (r, "name", panel->name);
		json_object_set_int_member (r, "hits", panel->hits);
		json_object_set_int_member (r, "through", panel->through);
		set_rounded (r, "first", panel->first, 1000.0);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "struck", a);
	a = json_array_new ();
	for (i = 0; i < run->fires->len; i++)
	{
		Fire       *fire = g_ptr_array_index (run->fires, i);
		JsonObject *r = json_object_new ();

		json_object_set_string_member (r, "node", fire->guid);
		json_object_set_string_member (r, "name", fire->name);
		json_object_set_boolean_member (r, "burnt", fire->burnt);
		json_object_set_boolean_member (r, "burns", burns_now (fire));
		set_rounded (r, "out", fire->out, 1000.0);
		set_rounded (r, "again", fire->again, 1000.0);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "fires", a);
	a = json_array_new ();
	for (i = 0; i < run->bodies->len; i++)
	{
		const Body *body = g_ptr_array_index (run->bodies, i);
		JsonObject *r;

		if (isnan (body->thrown))
			continue;
		r = json_object_new ();
		json_object_set_string_member (r, "node", body->guid);
		json_object_set_string_member (r, "name", body->name);
		set_rounded (r, "time", body->thrown, 1000.0);
		set_rounded (r, "speed", body->fastest, 100.0);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "thrown", a);
	json_object_set_int_member (o, "debris", run->debris);
	json_object_set_array_member (o, "events", json_array_ref (run->events));
	set_rounded (o, "took", 1e-6 * (gdouble) (g_get_monotonic_time () - began), 100.0);
	return sp_node (o);
}

static gboolean
blow (Run           *run,
      LrgEditorJob  *job,
      GCancellable  *cancellable,
      GError       **error)
{
	const guint before = (guint) (run->burns * 60.0 + 0.5);
	const guint steps = MAX ((guint) (run->seconds * 60.0 + 0.5), 1u);
	const guint all = before + steps;
	guint       i;

	lrg_editor_job_report (job, 0.0, "Making the level");
	if (!_lrg_level_instantiate_3d_aside (run->level, run->world, run->assets, run->dir, error))
		return FALSE;
	(void) lrg_world3d_ensure_physics (run->world);
	run->time = -run->burns;
	find_all (run, FALSE);
	/* in the first step the level gets its bodies and a grenade what is in it, in the second its air */
	for (i = 0; i < 2; i++)
	{
		if (g_cancellable_set_error_if_cancelled (cancellable, error))
			return FALSE;
		lrg_world3d_step (run->world, STEP);
		find_all (run, FALSE);
	}
	if (before > 0)
		light_all (run);
	for (i = 0; i < all; i++)
	{
		if (g_cancellable_set_error_if_cancelled (cancellable, error))
			return FALSE;
		if (i == before)
		{
			guint k;

			run->time = 0.0;
			find_all (run, TRUE);
			for (k = 0; k < run->fires->len; k++)
				((Fire *) g_ptr_array_index (run->fires, k))->burnt = burns_now (g_ptr_array_index (run->fires, k));
			if (!set_off (run, error))
				return FALSE;
		}
		run->time = ((gdouble) i + 1.0 - (gdouble) before) / 60.0;
		go_on (run);
		if (i % 30u == 0)
		{
			g_autofree gchar *stage = i < before ? g_strdup_printf ("Fires burn for %.0f of %.0f s", (gdouble) i / 60.0, run->burns)
			                                     : g_strdup_printf ("%.1f of %.1f s", run->time, run->seconds);

			lrg_editor_job_report (job, 0.99 * i / all, stage);
		}
	}
	return TRUE;
}

static void
forget (Run        *run,
        GPtrArray **all)
{
	guint i;

	for (i = 0; i < (*all)->len; i++)
		g_signal_handlers_disconnect_by_data (((Named *) g_ptr_array_index (*all, i))->object, run);
	g_clear_pointer (all, g_ptr_array_unref);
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

	run->things = g_ptr_array_new_with_free_func (named_free);
	run->panes = g_ptr_array_new_with_free_func (named_free);
	run->fires = g_ptr_array_new_with_free_func (named_free);
	run->panels = g_ptr_array_new_with_free_func (named_free);
	run->bodies = g_ptr_array_new_with_free_func (named_free);
	run->events = json_array_new ();
	run->world = lrg_world3d_new ();
	good = blow (run, job, cancellable, error);
	if (good)
		lrg_editor_job_set_result (job, say_all (run, began));
	/* the world goes on the thread that made it */
	if (run->breaks != NULL)
		g_signal_handlers_disconnect_by_data (run->breaks, run);
	g_clear_object (&run->breaks);
	forget (run, &run->things);
	forget (run, &run->panes);
	forget (run, &run->fires);
	forget (run, &run->panels);
	forget (run, &run->bodies);
	g_clear_pointer (&run->events, json_array_unref);
	g_clear_object (&run->world);
	return good;
}

/* ==========================================================================
 * Starting it
 * ========================================================================== */

LrgEditorJob *
editor_blast_run (LrgEditor     *editor,
                  const gchar   *project_dir,
                  LrgNode       *node,
                  const gfloat  *velocity,
                  gdouble        burns,
                  gdouble        seconds,
                  GError       **error)
{
	/* What a blast has to do with; nobody walks, shoots or speaks in there */
	static const gchar *const stays[] = {
		"air-charge3d", "grenade3d", "smoke3d", "blowout3d", "flame3d", "fire3d", "air3d", "air-flow3d", "air-pane3d", "air-surface3d", "material-parts3d", "weight3d",
		"failure-panel3d", "failure3d", "rigid-body3d", "collider3d", "joint3d", "landscape3d", "terrain3d", "ground3d", "destructible3d", "destructible-mesh3d",
		"destructible-terrain3d", NULL
	};
	LrgNode          *thing = editor_blast_of (node);
	EditorBlastThing  is;
	g_autofree gchar *label = NULL;
	Run              *run;

	if (lrg_editor_job_find_running (editor, EDITOR_BLAST_RUN) != NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "A blast is being worked out already: wait for it, or cancel its job");
		return NULL;
	}
	if (thing == NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "Select what is to go off: a charge, a grenade, smoke or a well");
		return NULL;
	}
	(void) editor_blast_read (thing, &is);
	if (velocity != NULL && is.kind != EDITOR_BLAST_GRENADE)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS, "'throw' is for grenades, and %s is a %s",
		             lrg_node_get_name (thing) != NULL ? lrg_node_get_name (thing) : "this", editor_blast_say_kind (&is));
		return NULL;
	}
	run = g_new0 (Run, 1);
	run->level = editor_air_copy_level (editor, project_dir, &run->dir, error);
	if (run->level == NULL)
	{
		run_free (run);
		return NULL;
	}
	editor_fire_strip (run->level, stays);
	editor_fire_note_level (run->dir, project_dir);
	run->assets = editor_fire_copy_assets (project_dir);
	run->what = g_strdup (lrg_node_get_guid (thing));
	if (velocity != NULL)
	{
		run->throws = TRUE;
		memcpy (run->velocity, velocity, sizeof run->velocity);
	}
	run->burns = CLAMP (burns, 0.0, EDITOR_BLAST_MOST_BURNS);
	if (!(seconds > 0.0))
		seconds = MAX (EDITOR_BLAST_SECONDS, is.kind == EDITOR_BLAST_GRENADE ? is.fuse + LINGERS : 0.0);
	run->seconds = MIN (seconds, EDITOR_BLAST_MOST_SECONDS);
	label = g_strdup_printf ("Set off %s", lrg_node_get_name (thing) != NULL ? lrg_node_get_name (thing) : "it");
	return lrg_editor_job_start (editor, EDITOR_BLAST_RUN, label, run_job, run, run_free, error);
}
