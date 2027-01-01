/* lrg-fighter-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Collects what somebody knows, lets lrg_fighter_think() decide, and has creature3d walk and
 * shooter3d aim.  Seeing and hearing are the creature's own: walls, darkness, distance, smoke.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-gun-component.h"
#include "../core/lrg-detmath-private.h"
#include "../destruction/lrg-destruction-private.h"
#include "../explosive/lrg-grenade-component.h"
#include "../explosive/lrg-save-by-state-private.h"
#include "../firearm/lrg-firearm-component.h"
#include "../firearm/lrg-shooter-component.h"
#include "../life/lrg-creature-component.h"
#include "../life/lrg-life-private.h"
#include "../physics/lrg-dynamics.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../replay/lrg-replay.h"
#include "../substance/lrg-failure.h"
#include "../substance/lrg-flight.h"
#include "../substance/lrg-made-of.h"
#include "../substance/lrg-substance-parts.h"
#include "../world3d/components/lrg-nav-agent-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-fight-private.h"
#include "lrg-fighter-component.h"
#include "lrg-trail.h"

#define VERSION   1u
#define CHEST     1.25f       /* m above the feet, standing */
#define LOW       0.55f       /* and of who kneels behind something */
#define FRIGHT    5.0         /* m at which a bullet that goes by frightens nobody */
#define LOOKS     30u         /* steps from one search for cover or prints to the next */
#define WAYS      16u         /* directions in which they look for cover */
#define PRINT_SEEN 6.0        /* m from which a clear footprint is seen */
#define TURNS     3.5         /* radians a second */
#define PULLS     0.13        /* s from one shot to the next of who has to pull each time: a guess */

struct _LrgFighterComponent
{
	LrgComponent     parent_instance;

	gchar           *team;
	gchar           *foes;
	gchar          **kinds;
	LrgFighterNature nature;

	LrgFighterMind   mind;
	LrgFighterView   view;
	gboolean         begun;
	gboolean         rounds;       /* they go round something */
	gboolean         left_round;   /* the side on which they went round something */
	gboolean         has_post;     /* somebody said where */
	gdouble          health;
	gdouble          misses;       /* since the last step */
	gboolean         told;
	gdouble          told_at[3];
	guint            wait;         /* steps until they look for cover and prints */
	gboolean         has_cover;
	gdouble          cover[3];
	gboolean         covered;
	LrgTrailPrint    print;        /* the last one they went by; number 0 for none */
	gdouble          pulled;       /* s since the trigger was let go */
	gdouble          bare;         /* s that nothing is in the chamber */
	gboolean         pulls;
	gchar           *save_id;

	GHashTable      *stops;        /* of what is where: how thick a thing has to be to stop a bullet, mm */
};

enum
{
	PROP_0,
	PROP_TEAM,
	PROP_FOES,
	PROP_REACTION,
	PROP_COURAGE,
	PROP_PATIENCE,
	PROP_RANGE,
	PROP_DOES,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void stateful_init (LrgSimStatefulInterface *iface);
static void saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgFighterComponent, lrg_fighter_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, saveable_init))

/* ==========================================================================
 * Cover
 * ========================================================================== */

/* mm of @made that stop a common bullet of a rifle, 9.5 g at 800 m/s; tried out with the laws for
 * panels, once for each material */
static guint
find_stopping (LrgFighterComponent *self,
               LrgSubstance        *made)
{
	gpointer had = NULL;
	guint    low = 1u, high = 1024u;

	if (g_hash_table_lookup_extended (self->stops, made, NULL, &had))
		return GPOINTER_TO_UINT (had);
	while (low < high)
	{
		const guint                middle = (low + high) / 2u;
		g_autoptr(LrgFailurePanel) panel = lrg_failure_panel_new (1.0, 1.0, TRUE);
		g_autoptr(GArray)          marks = NULL;
		LrgLoad                    load;

		lrg_load_init_projectile (&load, LRG_LOAD_NOSE_POINTED, 0.0095, 0.00782, 800.0, 2e8);
		(void) lrg_failure_panel_add_layer (panel, (LrgSubstanceAskFunc) lrg_substance_ask, made, 1e-3 * middle, 0.0);
		marks = lrg_failure_panel_strike (panel, &load);
		if (marks->len > 0 && g_array_index (marks, LrgFailureMark, 0).through)
			low = middle + 1u;
		else
			high = middle;
	}
	g_hash_table_insert (self->stops, g_object_ref (made), GUINT_TO_POINTER (low));
	return low;
}

/* the stronger of two that both do not stop it */
static void
keep_stronger (FighterShield       *best,
               const FighterShield *one)
{
	if (best->what == NULL || one->thick * best->needs > best->thick * one->needs)
		*best = *one;
}

gboolean
_lrg_fighter_component_ask_shield (LrgFighterComponent *self,
                                   const gfloat        *from,
                                   const gfloat        *to,
                                   FighterShield       *out)
{
	LrgWorld3D        *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgDynamicsWorld  *physics = world != NULL ? lrg_world3d_get_physics (world) : NULL;
	g_autoptr(GArray)  there = NULL, back = NULL;
	gfloat             way[3], home[3];
	guint              i, j, k;

	memset (out, 0, sizeof *out);
	if (physics == NULL)
		return FALSE;
	for (k = 0; k < 3; k++)
	{
		way[k] = to[k] - from[k];
		home[k] = -way[k];
	}
	there = lrg_dynamics_world_raycast_all (physics, from, way, 1.0f, G_MAXUINT32, G_MAXUINT);
	if (there == NULL || there->len == 0)
		return FALSE;
	back = lrg_dynamics_world_raycast_all (physics, to, home, 1.0f, G_MAXUINT32, G_MAXUINT);
	for (i = 0; i < there->len; i++)
	{
		const LrgRayHit     *in = &g_array_index (there, LrgRayHit, i);
		LrgEntity3D         *what = lrg_world3d_find_body_entity (world, in->body);
		g_autoptr(LrgMadeOf) made = NULL;
		gdouble              thick = -1.0;
		FighterShield        one;

		/* people are no cover */
		if (what == NULL || lrg_entity3d_get_component (what, LRG_TYPE_CREATURE_COMPONENT) != NULL)
			continue;
		for (j = 0; back != NULL && j < back->len; j++)
		{
			const LrgRayHit *far = &g_array_index (back, LrgRayHit, j);
			gdouble          square = 0.0;

			if (far->body != in->body)
				continue;
			for (k = 0; k < 3; k++)
				square += (gdouble) ((far->point[k] - in->point[k]) * (far->point[k] - in->point[k]));
			thick = MAX (thick, sqrt (square));
		}
		one.what = what;
		one.made = NULL;
		/* ground goes on */
		if (thick < 0.0)
		{
			one.thick = INFINITY;
			one.needs = 0.0;
			*out = one;
			return TRUE;
		}
		made = lrg_made_of_find (what);
		one.made = made != NULL ? lrg_made_of_get_main (made) : NULL;
		one.thick = 1e3 * thick;
		/* of what nobody has said what it is: as a wall of brick would */
		one.needs = one.made == NULL ? 120.0 : (gdouble) find_stopping (self, one.made);
		if (one.made == NULL ? thick > 0.12 : one.thick >= one.needs)
		{
			*out = one;
			return TRUE;
		}
		keep_stronger (out, &one);
	}
	return FALSE;
}

gboolean
lrg_fighter_component_stops (LrgFighterComponent *self,
                             const gfloat        *from,
                             const gfloat        *to)
{
	FighterShield shield;

	g_return_val_if_fail (LRG_IS_FIGHTER_COMPONENT (self) && from != NULL && to != NULL, FALSE);
	return _lrg_fighter_component_ask_shield (self, from, to, &shield);
}

/* The nearest place where, low down, something is between them and @foe, and that one can walk to. */
void
_lrg_fighter_component_find_cover (LrgFighterComponent *self,
                                   const gdouble       *at,
                                   const gdouble       *foe,
                                   FighterCover        *out)
{
	static const gfloat rings[] = { 1.5f, 3.0f, 5.0f, 8.0f };
	LrgEntity3D        *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgWorld3D         *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgDynamicsWorld   *physics = world != NULL ? lrg_world3d_get_physics (world) : NULL;
	LrgComponent       *part = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT) : NULL;
	const guint         body = part != NULL ? lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (part)) : G_MAXUINT;
	const gfloat        eye[3] = { (gfloat) foe[0], (gfloat) foe[1] + 0.3f, (gfloat) foe[2] };
	const gfloat        here[3] = { (gfloat) at[0], (gfloat) at[1] + LOW, (gfloat) at[2] };
	guint               r, i;

	memset (out, 0, sizeof *out);
	out->covered = _lrg_fighter_component_ask_shield (self, eye, here, &out->shield);
	if (physics == NULL || out->covered)
		return;
	out->weak = out->shield;
	memset (&out->shield, 0, sizeof out->shield);
	for (r = 0; r < G_N_ELEMENTS (rings) && !out->has; r++)
	{
		gdouble best = -G_MAXDOUBLE;

		for (i = 0; i < WAYS; i++)
		{
			const gdouble round = 2.0 * LRG_DET_PI * i / WAYS;
			const gfloat  step[3] = { rings[r] * (gfloat) lrg_det_cos (round), 0.0f, rings[r] * (gfloat) lrg_det_sin (round) };
			const gfloat  place[3] = { here[0] + step[0], here[1], here[2] + step[2] };
			FighterShield shield;
			gdouble       away;
			LrgRayHit     hit;

			/* with room for the shoulders */
			if (lrg_dynamics_world_raycast (physics, here, step, 1.0f + 0.3f / rings[r], G_MAXUINT32, body, &hit))
				continue;
			if (!_lrg_fighter_component_ask_shield (self, eye, place, &shield))
			{
				if (shield.what != NULL)
					keep_stronger (&out->weak, &shield);
				continue;
			}
			away = hypot ((gdouble) place[0] - foe[0], (gdouble) place[2] - foe[2]);
			if (away <= best || away < 3.0)
				continue;
			best = away;
			out->has = TRUE;
			out->shield = shield;
			out->place[0] = (gdouble) place[0];
			out->place[1] = at[1];
			out->place[2] = (gdouble) place[2];
		}
	}
}

static void
look_for_cover (LrgFighterComponent *self,
                const gdouble       *foe)
{
	const gfloat eye[3] = { (gfloat) foe[0], (gfloat) foe[1] + 0.3f, (gfloat) foe[2] };
	const gfloat here[3] = { (gfloat) self->view.at[0], (gfloat) self->view.at[1] + LOW, (gfloat) self->view.at[2] };
	const gfloat there[3] = { (gfloat) self->cover[0], (gfloat) self->cover[1] + LOW, (gfloat) self->cover[2] };
	FighterCover cover;

	/* who has chosen a place gets there, as long as it is still good */
	if (self->has_cover && hypot (self->cover[0] - self->view.at[0], self->cover[2] - self->view.at[2]) < 12.0 && !lrg_fighter_component_stops (self, eye, here)
	    && lrg_fighter_component_stops (self, eye, there))
	{
		self->covered = FALSE;
		return;
	}
	_lrg_fighter_component_find_cover (self, self->view.at, foe, &cover);
	self->covered = cover.covered;
	self->has_cover = cover.has;
	if (cover.has)
		memcpy (self->cover, cover.place, sizeof self->cover);
}

/* ==========================================================================
 * What they know
 * ========================================================================== */

static LrgFirearmComponent *
find_gun (LrgEntity3D *entity)
{
	LrgComponent *shooter = lrg_entity3d_get_component (entity, LRG_TYPE_SHOOTER_COMPONENT);
	LrgComponent *gun = lrg_entity3d_get_component (entity, LRG_TYPE_FIREARM_COMPONENT);
	g_autoptr(GPtrArray) all = NULL;
	guint         i;

	if (shooter != NULL && lrg_shooter_component_get_gun (LRG_SHOOTER_COMPONENT (shooter)) != NULL)
		return lrg_shooter_component_get_gun (LRG_SHOOTER_COMPONENT (shooter));
	if (gun != NULL)
		return LRG_FIREARM_COMPONENT (gun);
	all = lrg_entity3d_get_children (entity);
	for (i = 0; all != NULL && i < all->len && gun == NULL; i++)
		gun = (LrgComponent *) find_gun (g_ptr_array_index (all, i));
	return (LrgFirearmComponent *) gun;
}

/* By how near it goes by their head, and only when it comes from somebody else. */
static void
on_flies (LrgAirGunComponent *gun,
          const LrgFlight    *flight,
          const gfloat       *from,
          gdouble             length,
          gdouble             time,
          gpointer            user_data)
{
	LrgFighterComponent *self = user_data;
	LrgEntity3D         *mine = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgEntity3D         *entity;
	LrgFirearmComponent *held;
	gdouble              off[3], along = 0.0, square = 0.0;
	guint                k;

	(void) time;
	if (mine == NULL)
		return;
	/* what a shooter3d holds hangs on nobody */
	held = find_gun (mine);
	for (entity = lrg_component_get_entity (LRG_COMPONENT (gun)); entity != NULL; entity = lrg_entity3d_get_parent (entity))
		if (entity == mine || (held != NULL && entity == lrg_component_get_entity (LRG_COMPONENT (held))))
			return;
	if (flight->load.speed < 60.0)
		return;
	for (k = 0; k < 3; k++)
	{
		off[k] = self->view.at[k] + (k == 1u ? (gdouble) CHEST : 0.0) - (gdouble) from[k];
		along += off[k] * flight->way[k];
	}
	/* a stretch begins where the one before ended: each place counts once */
	if (along < 0.0 || along >= length)
		return;
	for (k = 0; k < 3; k++)
		square += (off[k] - along * flight->way[k]) * (off[k] - along * flight->way[k]);
	if (square < FRIGHT * FRIGHT)
	{
		const gdouble near = 1.0 - sqrt (square) / FRIGHT;

		self->misses += near * near;
	}
}

static void
listen (LrgFighterComponent *self,
        LrgWorld3D          *world)
{
	g_autoptr(GPtrArray) guns = lrg_world3d_get_components_of_type (world, LRG_TYPE_AIR_GUN_COMPONENT);
	guint                i;

	for (i = 0; i < guns->len; i++)
	{
		GObject *gun = g_ptr_array_index (guns, i);

		if (g_signal_handler_find (gun, G_SIGNAL_MATCH_FUNC | G_SIGNAL_MATCH_DATA, 0, 0, NULL, (gpointer) on_flies, self) == 0)
			(void) g_signal_connect_object (gun, "flies", G_CALLBACK (on_flies), self, 0);
	}
}

static LrgFighterComponent *
find_fighter (LrgWorld3D *world,
              guint       creature)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_FIGHTER_COMPONENT);
	guint                i;

	for (i = 0; creature != 0 && i < all->len; i++)
	{
		LrgEntity3D  *entity = lrg_component_get_entity (g_ptr_array_index (all, i));
		LrgComponent *one = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_CREATURE_COMPONENT) : NULL;

		if (one != NULL && lrg_creature_component_get_id (LRG_CREATURE_COMPONENT (one)) == creature)
			return g_ptr_array_index (all, i);
	}
	return NULL;
}

/* Creatures look far off only for those who are something to them.  So whom they fight is that; up to
 * as many as a creature keeps in mind. */
static void
mind_foes (LrgFighterComponent *self,
           LrgWorld3D          *world,
           LrgLife             *life,
           guint                id)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_FIGHTER_COMPONENT);
	guint                i, n = 0;

	for (i = 0; i < all->len && n < 8u; i++)
	{
		LrgFighterComponent *other = g_ptr_array_index (all, i);
		LrgEntity3D         *entity = lrg_component_get_entity (LRG_COMPONENT (other));
		LrgComponent        *one = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_CREATURE_COMPONENT) : NULL;
		guint                who;

		if (one == NULL || g_strcmp0 (other->team, self->team) == 0 || lrg_creature_component_get_life (LRG_CREATURE_COMPONENT (one)) != life)
			continue;
		who = lrg_creature_component_get_id (LRG_CREATURE_COMPONENT (one));
		n++;
		if (who != 0 && !(lrg_life_get_opinion (life, id, who) < 0.0))
			(void) lrg_life_change_opinion (life, id, who, -1.0);
	}
}

/* 1 a foe, -1 a friend, 0 nobody knows */
static gint
judge (LrgFighterComponent  *self,
       LrgWorld3D           *world,
       const LrgLifePercept *one)
{
	LrgFighterComponent *other = find_fighter (world, one->who);

	if (other != NULL)
		return g_strcmp0 (other->team, self->team) == 0 ? -1 : 1;
	return self->kinds != NULL && g_strv_contains ((const gchar * const *) self->kinds, one->kind) ? 1 : 0;
}

static void
perceive (LrgFighterComponent *self,
          LrgWorld3D          *world,
          LrgLife             *life,
          guint                id)
{
	LrgFighterView *view = &self->view;
	LrgLifePercept  all[16];
	const guint     n = MIN (lrg_life_get_percepts (life, id, all, G_N_ELEMENTS (all)), G_N_ELEMENTS (all));
	gdouble         nearest = G_MAXDOUBLE, freshest = 0.5;
	guint           i, k;

	for (i = 0; i < n; i++)
	{
		const LrgLifePercept *one = &all[i];
		const gdouble         far = hypot (one->position[0] - view->at[0], one->position[2] - view->at[2]);
		const gint            is = judge (self, world, one);

		if ((g_strcmp0 (one->kind, "fire") == 0 || g_strcmp0 (one->kind, "gas") == 0) && far < 3.5 && one->age < 1.0)
		{
			view->danger = TRUE;
			memcpy (view->danger_at, one->position, sizeof view->danger_at);
		}
		if (is < 0 || one->certainty < 0.3)
			continue;
		if (is > 0 && one->how == LRG_LIFE_SENSE_SIGHT && one->age < 0.35)
		{
			LrgLifeReading them;

			if (one->who != 0 && lrg_life_read (life, one->who, &them) && !them.alive)
				continue;
			if (far >= nearest)
				continue;
			nearest = far;
			view->sees = TRUE;
			memcpy (view->foe, one->position, sizeof view->foe);
			/* a creature is seen at the middle of its body, a thing where somebody put it */
			if (one->who == 0 || !lrg_life_read (life, one->who, &them))
				view->foe[1] += (gdouble) CHEST;
			if (one->who != 0 && lrg_life_read (life, one->who, &them))
				memcpy (view->foe_speed, them.velocity, sizeof view->foe_speed);
		}
		/* a shot or a step of nobody whom they know is somebody whom they do not know */
		else if (one->age < freshest && far > 1.5 && (is > 0 || g_strcmp0 (one->kind, "shot") == 0 || g_strcmp0 (one->kind, "step") == 0))
		{
			freshest = one->age;
			view->hears = TRUE;
			for (k = 0; k < 3; k++)
				view->heard[k] = one->position[k];
			view->heard[1] += (gdouble) CHEST;
		}
	}
}

static void
look_for_grenades (LrgFighterComponent *self,
                   LrgWorld3D          *world)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_GRENADE_COMPONENT);
	guint                i, k;

	for (i = 0; i < all->len; i++)
	{
		LrgEntity3D    *entity = lrg_component_get_entity (g_ptr_array_index (all, i));
		gboolean        armed = FALSE;
		LrgGrenadeKind  kind = LRG_GRENADE_KIND_SMOKE;
		gfloat          at[3];

		if (entity == NULL)
			continue;
		g_object_get (g_ptr_array_index (all, i), "armed", &armed, "kind", &kind, NULL);
		lrg_entity3d_get_world_position (entity, at);
		if (!armed || kind == LRG_GRENADE_KIND_SMOKE || hypot ((gdouble) at[0] - self->view.at[0], (gdouble) at[2] - self->view.at[2]) > 14.0)
			continue;
		self->view.danger = TRUE;
		for (k = 0; k < 3; k++)
			self->view.danger_at[k] = (gdouble) at[k];
	}
}

/* Not their own, nor those of their friends; nor any that they went by already. */
static gboolean
is_wanted (const LrgTrailPrint *print,
           gpointer             user_data)
{
	LrgFighterComponent *self = user_data;
	LrgWorld3D          *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgFighterComponent *other = print->who < 0x80000000u ? find_fighter (world, print->who) : NULL;

	return other == NULL || (other != self && g_strcmp0 (other->team, self->team) != 0);
}

static void
look_for_prints (LrgFighterComponent *self,
                 LrgWorld3D          *world)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const gdouble now = lrg_world3d_get_fixed_time (world);
	LrgTrailPrint next;

	if (lrg_substance_part_get_state (G_OBJECT (entity), LRG_FIGHT_SYSTEM_TRACKING) != LRG_SUBSTANCE_SWITCH_ON)
		return;
	if (self->print.number != 0)
	{
		if (hypot (self->print.at[0] - self->view.at[0], self->print.at[2] - self->view.at[2]) > 1.5)
			return;
		if (lrg_trail_follow (lrg_trail_of (world), &self->print, PRINT_SEEN, now, is_wanted, self, &next))
		{
			self->print = next;
			return;
		}
	}
	/* where it ends they look for another one that is fresher */
	if (lrg_trail_find (lrg_trail_of (world), self->view.at, PRINT_SEEN, now, is_wanted, self, &next) && next.number > self->print.number)
		self->print = next;
}

/* ==========================================================================
 * What they do
 * ========================================================================== */

static void
look_at_gun (LrgFighterComponent *self,
             LrgFirearmComponent *gun,
             LrgShooterComponent *shooter,
             gdouble              step)
{
	LrgAction       *action = gun != NULL ? lrg_firearm_component_get_action (gun) : NULL;
	LrgActionReading now;
	LrgActionSpec    spec;

	self->view.steady = TRUE;
	if (shooter != NULL)
	{
		const gdouble far = MAX (hypot (self->view.foe[0] - self->view.at[0], self->view.foe[2] - self->view.at[2]), 1.0);
		LrgAim        aim;

		lrg_shooter_component_get_aim (shooter, &aim);
		/* on somebody who is half a metre wide */
		self->view.steady = hypot (aim.up, aim.left) < 0.22 / far + 0.0015;
	}
	/* no gun: nothing to do about that */
	if (action == NULL)
	{
		self->view.rounds = 1;
		self->view.steady = FALSE;
		return;
	}
	lrg_action_get_spec (action, &spec);
	lrg_action_read (action, &now);
	self->view.busy = now.hand != LRG_ACTION_HAND_NONE;
	self->view.jammed = now.jam != LRG_ACTION_JAM_NONE;
	self->view.rounds = now.left + (now.loaded && spec.kind != LRG_ACTION_KIND_REVOLVER ? 1u : 0u);
	/* an action that works by itself is empty for a moment after each shot; one that stays so, or
	 * that hands have to work, needs a hand.  With an open bolt nothing is ever in there. */
	self->bare = now.loaded || spec.kind == LRG_ACTION_KIND_REVOLVER || spec.open_bolt || self->view.jammed || self->view.busy ? 0.0 : self->bare + step;
	if (now.left > 0 && self->bare > (spec.kind == LRG_ACTION_KIND_BOLT || spec.kind == LRG_ACTION_KIND_PUMP ? 0.02 : 0.3))
	{
		(void) lrg_action_do (action, now.held_open ? LRG_ACTION_HAND_RELEASE : LRG_ACTION_HAND_RACK);
		self->view.busy = TRUE;
	}
}

/* The next thing that hands have to do so that it shoots again. */
static void
use_hands (LrgFirearmComponent *gun)
{
	LrgAction       *action = lrg_firearm_component_get_action (gun);
	LrgActionReading now;

	if (action == NULL)
		return;
	lrg_action_read (action, &now);
	if (now.hand != LRG_ACTION_HAND_NONE)
		return;
	if (now.jam != LRG_ACTION_JAM_NONE)
		(void) lrg_action_do (action, lrg_action_get_remedy (action));
	else if (now.magazine && now.left == 0)
		(void) lrg_action_do (action, LRG_ACTION_HAND_DROP);
	else if (!now.magazine)
		(void) lrg_action_do (action, LRG_ACTION_HAND_INSERT);
	else if (now.held_open)
		(void) lrg_action_do (action, LRG_ACTION_HAND_RELEASE);
	else if (!now.loaded)
		(void) lrg_action_do (action, LRG_ACTION_HAND_RACK);
}

/* Who has no automatic gun lets go of the trigger between two shots. */
static void
pull (LrgFighterComponent *self,
      LrgFirearmComponent *gun,
      gboolean             fires,
      gdouble              step)
{
	LrgAction    *action = lrg_firearm_component_get_action (gun);
	LrgActionSpec spec;

	if (action == NULL)
		return;
	lrg_action_get_spec (action, &spec);
	self->pulled += step;
	if (!fires)
		self->pulls = FALSE;
	else if (spec.full_auto)
		self->pulls = TRUE;
	else if (self->pulls ? self->pulled > 0.06 : self->pulled > PULLS)
	{
		self->pulls = !self->pulls;
		self->pulled = 0.0;
	}
	lrg_firearm_component_set_trigger (gun, self->pulls);
}

static void
turn_to (LrgLife       *life,
         guint          id,
         const gdouble *heading,
         const gdouble *at,
         const gdouble *to,
         gdouble        step)
{
	const gdouble x = to[0] - at[0], z = to[2] - at[2], far = sqrt (x * x + z * z);
	gdouble       angle, new_[3] = { 0.0, 0.0, 0.0 }, one;

	if (!(far > 0.05))
		return;
	angle = lrg_det_atan2 (heading[0] * z / far - heading[2] * x / far, heading[0] * x / far + heading[2] * z / far);
	angle = CLAMP (angle, -TURNS * step, TURNS * step);
	new_[0] = heading[0] * lrg_det_cos (angle) - heading[2] * lrg_det_sin (angle);
	new_[2] = heading[0] * lrg_det_sin (angle) + heading[2] * lrg_det_cos (angle);
	one = sqrt (new_[0] * new_[0] + new_[2] * new_[2]);
	new_[0] /= one;
	new_[2] /= one;
	_lrg_life_set_heading (life, id, new_);
}

/* Round what stands in the way, for who has no nav-agent to find one: the direction that is free
 * and turns off least, on the side that was taken before. */
static void
steer (LrgFighterComponent *self,
       LrgWorld3D          *world,
       guint                body,
       gdouble             *goal)
{
	static const gdouble turns[] = { 0.0, 0.45, 0.9, 1.35, 1.8, 2.3 };
	LrgDynamicsWorld    *physics = lrg_world3d_get_physics (world);
	const gdouble       *at = self->view.at;
	const gdouble        x = goal[0] - at[0], z = goal[2] - at[2], far = sqrt (x * x + z * z), look = MIN (far, 2.0);
	guint                n, i, k;

	if (physics == NULL || !(far > 0.3))
		return;
	/* who goes round something stays on that side until the way is free: straight on first, then all
	 * turns to that side, and only then the others.  Who begins takes the smaller turn. */
	for (n = 0; n < 2u * G_N_ELEMENTS (turns); n++)
	{
		i = self->rounds ? n % G_N_ELEMENTS (turns) : n / 2u;
		k = self->rounds ? n / G_N_ELEMENTS (turns) : n % 2u;
		{
			const gdouble side = (k == 0) == self->left_round ? 1.0 : -1.0;
			const gdouble c = lrg_det_cos (turns[i]), s = side * lrg_det_sin (turns[i]);
			const gdouble way[2] = { (x * c - z * s) / far, (x * s + z * c) / far };
			gboolean      free_ = TRUE;
			gint          edge;

			/* both shoulders, below the hips: a low wall is in the way, too */
			for (edge = -1; edge <= 1 && free_; edge += 2)
			{
				const gfloat from[3] = { (gfloat) (at[0] - 0.3 * edge * way[1]), (gfloat) at[1] + 0.6f, (gfloat) (at[2] + 0.3 * edge * way[0]) };
				const gfloat to[3] = { (gfloat) (way[0] * look), 0.0f, (gfloat) (way[1] * look) };
				LrgRayHit    hit;
				LrgEntity3D *what;

				if (!lrg_dynamics_world_raycast (physics, from, to, 1.0f, G_MAXUINT32, body, &hit))
					continue;
				what = lrg_world3d_find_body_entity (world, hit.body);
				free_ = what != NULL && lrg_entity3d_get_component (what, LRG_TYPE_CREATURE_COMPONENT) != NULL;
			}
			if (!free_)
				continue;
			self->rounds = i > 0;
			if (i > 0)
			{
				self->left_round = side > 0.0;
				goal[0] = at[0] + way[0] * look;
				goal[2] = at[2] + way[1] * look;
			}
			return;
		}
	}
}

static void
lrg_fighter_component_fixed_update (LrgComponent *component,
                                    gfloat        step)
{
	LrgFighterComponent *self = LRG_FIGHTER_COMPONENT (component);
	LrgWorld3D          *world = lrg_component_get_world3d (component);
	LrgEntity3D         *entity = lrg_component_get_entity (component);
	LrgComponent        *creature = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_CREATURE_COMPONENT) : NULL;
	LrgComponent        *shooter;
	LrgFirearmComponent *gun;
	LrgFighterDoes       did = self->mind.does;
	LrgFighterOrder      order;
	LrgLifeReading       now;
	LrgLife             *life;
	guint                id;

	if (world == NULL || creature == NULL || !lrg_component_get_enabled (component))
		return;
	life = lrg_creature_component_get_life (LRG_CREATURE_COMPONENT (creature));
	id = lrg_creature_component_get_id (LRG_CREATURE_COMPONENT (creature));
	if (life == NULL || id == 0 || !lrg_life_read (life, id, &now))
		return;
	gun = find_gun (entity);
	if (!now.alive)
	{
		if (gun != NULL)
			lrg_firearm_component_set_trigger (gun, FALSE);
		return;
	}
	shooter = lrg_entity3d_get_component (entity, LRG_TYPE_SHOOTER_COMPONENT);
	listen (self, world);

	{
		gdouble post[3];

		memcpy (post, self->view.post, sizeof post);
		memset (&self->view, 0, sizeof self->view);
		memcpy (self->view.at, now.position, sizeof self->view.at);
		if (!self->begun)
		{
			lrg_fighter_mind_init (&self->mind, id);
			self->health = now.health;
			if (!self->has_post)
				memcpy (post, now.position, sizeof post);
			self->begun = TRUE;
			/* not all look in the same step */
			self->wait = id % LOOKS;
		}
		memcpy (self->view.post, post, sizeof post);
	}
	perceive (self, world, life, id);
	look_for_grenades (self, world);
	if (self->told && !self->view.hears)
	{
		self->view.hears = TRUE;
		memcpy (self->view.heard, self->told_at, sizeof self->view.heard);
	}
	self->told = FALSE;
	self->view.misses = self->misses;
	self->misses = 0.0;
	self->view.hurt = MAX (self->health - now.health, 0.0);
	self->health = now.health;
	look_at_gun (self, gun, (LrgShooterComponent *) shooter, (gdouble) step);
	if (self->wait > 0)
		self->wait--;
	else
	{
		self->wait = LOOKS;
		if (self->mind.knows || self->view.sees)
			look_for_cover (self, self->view.sees ? self->view.foe : self->mind.last);
		else
			self->has_cover = self->covered = FALSE;
		look_for_prints (self, world);
		mind_foes (self, world, life, id);
	}
	self->view.has_cover = self->has_cover;
	self->view.covered = self->covered;
	memcpy (self->view.cover, self->cover, sizeof self->cover);
	self->view.has_print = self->print.number != 0 && lrg_trail_get_clearness (&self->print, lrg_world3d_get_fixed_time (world)) > 0.08;
	memcpy (self->view.print, self->print.at, sizeof self->view.print);

	lrg_fighter_think (&self->mind, &self->nature, &self->view, (gdouble) step, &order);

	if (order.goes && lrg_entity3d_get_component (entity, LRG_TYPE_NAV_AGENT_COMPONENT) == NULL)
	{
		LrgComponent *body = lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);

		steer (self, world, body != NULL ? lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body)) : G_MAXUINT, order.goal);
	}
	(void) lrg_life_send (life, id, order.goes ? order.goal : self->view.at, order.goes ? order.pace : 0.0);
	if (order.looks && !order.goes)
		turn_to (life, id, now.heading, now.position, order.look, (gdouble) step);
	if (shooter != NULL)
	{
		g_object_set (shooter, "raised", order.aims, "stance", order.stance, NULL);
		if (order.looks)
		{
			const gfloat at[3] = { (gfloat) order.look[0], (gfloat) order.look[1], (gfloat) order.look[2] };

			lrg_shooter_component_aim_at (LRG_SHOOTER_COMPONENT (shooter), at);
		}
	}
	if (gun != NULL)
	{
		pull (self, gun, order.fires, (gdouble) step);
		if (order.hands)
			use_hands (gun);
	}
	if (self->mind.does != did)
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_DOES]);
}

/* ==========================================================================
 * Asking and telling
 * ========================================================================== */

LrgFighterNature *
lrg_fighter_component_get_nature (LrgFighterComponent *self)
{
	g_return_val_if_fail (LRG_IS_FIGHTER_COMPONENT (self), NULL);
	return &self->nature;
}

void
lrg_fighter_component_get_mind (LrgFighterComponent *self,
                                LrgFighterMind      *out)
{
	g_return_if_fail (LRG_IS_FIGHTER_COMPONENT (self) && out != NULL);
	*out = self->mind;
}

void
lrg_fighter_component_get_view (LrgFighterComponent *self,
                                LrgFighterView      *out)
{
	g_return_if_fail (LRG_IS_FIGHTER_COMPONENT (self) && out != NULL);
	*out = self->view;
}

void
lrg_fighter_component_tell (LrgFighterComponent *self,
                            const gdouble       *place)
{
	g_return_if_fail (LRG_IS_FIGHTER_COMPONENT (self) && place != NULL);
	if (!isfinite (place[0] + place[1] + place[2]))
		return;
	self->told = TRUE;
	memcpy (self->told_at, place, sizeof self->told_at);
}

void
lrg_fighter_component_set_post (LrgFighterComponent *self,
                                const gdouble       *place)
{
	g_return_if_fail (LRG_IS_FIGHTER_COMPONENT (self) && place != NULL);
	if (!isfinite (place[0] + place[1] + place[2]))
		return;
	memcpy (self->view.post, place, sizeof self->view.post);
	self->has_post = TRUE;
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

#define NUMBERS 29u

static void
list_numbers (LrgFighterComponent  *self,
              gdouble             **out)
{
	guint i = 0, k;

	out[i++] = &self->mind.since;
	out[i++] = &self->mind.seen;
	out[i++] = &self->mind.age;
	out[i++] = &self->mind.fear;
	out[i++] = &self->mind.pause;
	out[i++] = &self->health;
	out[i++] = &self->misses;
	out[i++] = &self->pulled;
	out[i++] = &self->bare;
	for (k = 0; k < 3; k++)
	{
		out[i++] = &self->mind.last[k];
		out[i++] = &self->view.post[k];
		out[i++] = &self->view.at[k];
		out[i++] = &self->told_at[k];
		out[i++] = &self->cover[k];
		out[i++] = &self->print.at[k];
	}
	out[i++] = &self->print.clear;
	out[i] = &self->print.fades;
}

static const gchar *
get_state_id (LrgSimStateful *stateful)
{
	LrgFighterComponent *self = LRG_FIGHTER_COMPONENT (stateful);

	return save_by_state_get_id (LRG_COMPONENT (stateful), "fighter3d", &self->save_id);
}

static void
save_state (LrgSimStateful *stateful,
            LrgStateBuffer *buffer)
{
	LrgFighterComponent *self = LRG_FIGHTER_COMPONENT (stateful);
	gdouble             *numbers[NUMBERS];
	guint                i;

	list_numbers (self, numbers);
	lrg_state_buffer_write_uint32 (buffer, VERSION);
	lrg_state_buffer_write_uint8 (buffer, (guint8) self->mind.does);
	lrg_state_buffer_write_uint32 (buffer, ((self->begun ? 1u : 0u) | (self->mind.knows ? 2u : 0u) | (self->mind.down ? 4u : 0u) | (self->told ? 8u : 0u) | (self->has_cover ? 16u : 0u) | (self->covered ? 32u : 0u)
	                                                | (self->pulls ? 64u : 0u) | (self->left_round ? 128u : 0u) | (self->rounds ? 256u : 0u)));
	lrg_state_buffer_write_uint32 (buffer, self->mind.burst);
	lrg_state_buffer_write_uint32 (buffer, self->mind.left);
	lrg_state_buffer_write_uint32 (buffer, self->wait);
	lrg_state_buffer_write_uint32 (buffer, self->print.number);
	lrg_state_buffer_write_uint32 (buffer, self->print.who);
	lrg_state_buffer_write_uint32 (buffer, self->print.sole);
	lrg_state_buffer_write_uint64 (buffer, self->mind.luck);
	for (i = 0; i < NUMBERS; i++)
		lrg_state_buffer_write_double (buffer, *numbers[i]);
	lrg_state_buffer_write_double (buffer, self->print.time);
}

static gboolean
load_state (LrgSimStateful  *stateful,
            LrgStateBuffer  *buffer,
            GError         **error)
{
	LrgFighterComponent *self = LRG_FIGHTER_COMPONENT (stateful);
	const guint32        version = lrg_state_buffer_read_uint32 (buffer);
	const guint8         does = lrg_state_buffer_read_uint8 (buffer);
	const guint32        flags = lrg_state_buffer_read_uint32 (buffer);
	guint32              counts[6];
	guint64              luck;
	gdouble              values[NUMBERS + 1u];
	gdouble             *numbers[NUMBERS];
	gboolean             good = version == VERSION && does <= LRG_FIGHTER_DOES_FLEE && flags < 512u;
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (counts); i++)
		counts[i] = lrg_state_buffer_read_uint32 (buffer);
	luck = lrg_state_buffer_read_uint64 (buffer);
	for (i = 0; i <= NUMBERS; i++)
		good = isfinite (values[i] = lrg_state_buffer_read_double (buffer)) && good;
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	/* fear is a share; how clear a print is, too, and it fades in some time */
	good = good && counts[2] <= LOOKS && values[3] >= 0.0 && values[3] <= 1.0 && values[NUMBERS - 2u] >= 0.0 && values[NUMBERS - 2u] <= 1.0 && (counts[3] == 0 || values[NUMBERS - 1u] > 0.0);
	if (!good)
	{
		g_set_error (error, LRG_REPLAY_ERROR, version == VERSION ? LRG_REPLAY_ERROR_PARSE : LRG_REPLAY_ERROR_VERSION, "this is no state of a fighter3d");
		return FALSE;
	}
	list_numbers (self, numbers);
	for (i = 0; i < NUMBERS; i++)
		*numbers[i] = values[i];
	self->print.time = values[NUMBERS];
	self->mind.does = (LrgFighterDoes) does;
	self->begun = (flags & 1u) != 0;
	self->mind.knows = (flags & 2u) != 0;
	self->mind.down = (flags & 4u) != 0;
	self->told = (flags & 8u) != 0;
	self->has_cover = (flags & 16u) != 0;
	self->covered = (flags & 32u) != 0;
	self->pulls = (flags & 64u) != 0;
	self->left_round = (flags & 128u) != 0;
	self->rounds = (flags & 256u) != 0;
	self->mind.burst = counts[0];
	self->mind.left = counts[1];
	self->wait = counts[2];
	self->print.number = counts[3];
	self->print.who = counts[4];
	self->print.sole = counts[5];
	self->mind.luck = luck;
	return TRUE;
}

static void
stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = get_state_id;
	iface->save_state = save_state;
	iface->load_state = load_state;
}

SAVE_BY_STATE (LrgFighterComponent, LRG_FIGHTER_COMPONENT, "fighter3d")

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_fighter_component_get_property (GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgFighterComponent *self = LRG_FIGHTER_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_TEAM:     g_value_set_string (value, self->team); break;
	case PROP_FOES:     g_value_set_string (value, self->foes); break;
	case PROP_REACTION: g_value_set_double (value, self->nature.reaction); break;
	case PROP_COURAGE:  g_value_set_double (value, self->nature.courage); break;
	case PROP_PATIENCE: g_value_set_double (value, self->nature.patience); break;
	case PROP_RANGE:    g_value_set_double (value, self->nature.range); break;
	case PROP_DOES:     g_value_set_enum (value, self->mind.does); break;
	default:            G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_fighter_component_set_property (GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgFighterComponent *self = LRG_FIGHTER_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_TEAM:
		g_free (self->team);
		self->team = g_value_dup_string (value);
		break;
	case PROP_FOES:
	{
		guint i;

		g_free (self->foes);
		g_strfreev (self->kinds);
		self->foes = g_value_dup_string (value);
		self->kinds = self->foes != NULL ? g_strsplit (self->foes, ",", -1) : NULL;
		for (i = 0; self->kinds != NULL && self->kinds[i] != NULL; i++)
			g_strstrip (self->kinds[i]);
		break;
	}
	case PROP_REACTION: self->nature.reaction = g_value_get_double (value); break;
	case PROP_COURAGE:  self->nature.courage = g_value_get_double (value); break;
	case PROP_PATIENCE: self->nature.patience = g_value_get_double (value); break;
	case PROP_RANGE:    self->nature.range = g_value_get_double (value); break;
	default:            G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_fighter_component_finalize (GObject *object)
{
	LrgFighterComponent *self = LRG_FIGHTER_COMPONENT (object);

	g_free (self->team);
	g_free (self->foes);
	g_strfreev (self->kinds);
	g_free (self->save_id);
	g_hash_table_unref (self->stops);
	G_OBJECT_CLASS (lrg_fighter_component_parent_class)->finalize (object);
}

static void
lrg_fighter_component_class_init (LrgFighterComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_fighter_component_get_property;
	object_class->set_property = lrg_fighter_component_set_property;
	object_class->finalize = lrg_fighter_component_finalize;
	LRG_COMPONENT_CLASS (klass)->fixed_update = lrg_fighter_component_fixed_update;

	/**
	 * LrgFighterComponent:team:
	 *
	 * Whom they belong to: they fight every fighter3d of another one.
	 *
	 * Since: 0.56
	 */
	properties[PROP_TEAM] = g_param_spec_string ("team", NULL, "Whom they belong to", NULL, rw);
	/**
	 * LrgFighterComponent:foes:
	 *
	 * Kinds of creatures and things that they fight besides, with commas between them: "wolf,
	 * player".  A kind is a species, or what lrg_life_set_thing() was told.
	 *
	 * Since: 0.56
	 */
	properties[PROP_FOES] = g_param_spec_string ("foes", NULL, "Kinds that they fight besides", NULL, rw);
	/**
	 * LrgFighterComponent:reaction:
	 *
	 * Seconds from seeing somebody to doing something about it.
	 *
	 * Since: 0.56
	 */
	properties[PROP_REACTION] = g_param_spec_double ("reaction", NULL, "s until they act on what they see", 0.0, 10.0, 0.4, rw);
	/**
	 * LrgFighterComponent:courage:
	 *
	 * How much it takes to keep them down: 0 for two bullets close by their head, 1 for five.
	 *
	 * Since: 0.56
	 */
	properties[PROP_COURAGE] = g_param_spec_double ("courage", NULL, "How much it takes to keep them down", 0.0, 1.0, 0.5, rw);
	/**
	 * LrgFighterComponent:patience:
	 *
	 * Seconds that they look for somebody whom they have lost.
	 *
	 * Since: 0.56
	 */
	properties[PROP_PATIENCE] = g_param_spec_double ("patience", NULL, "s that they look for somebody", 0.0, 36000.0, 25.0, rw);
	/**
	 * LrgFighterComponent:range:
	 *
	 * Metres from which on they do not shoot.
	 *
	 * Since: 0.56
	 */
	properties[PROP_RANGE] = g_param_spec_double ("range", NULL, "m from which on they do not shoot", 0.0, 5000.0, 300.0, rw);
	/**
	 * LrgFighterComponent:does:
	 *
	 * What they do just now.
	 *
	 * Since: 0.56
	 */
	properties[PROP_DOES] = g_param_spec_enum ("does", NULL, "What they do just now", LRG_TYPE_FIGHTER_DOES, LRG_FIGHTER_DOES_WAIT, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_fighter_component_init (LrgFighterComponent *self)
{
	lrg_fighter_nature_init (&self->nature);
	lrg_fighter_mind_init (&self->mind, 0);
	self->stops = g_hash_table_new_full (NULL, NULL, g_object_unref, NULL);
}

LrgFighterComponent *
lrg_fighter_component_new (const gchar *team)
{
	return g_object_new (LRG_TYPE_FIGHTER_COMPONENT, "team", team, NULL);
}
