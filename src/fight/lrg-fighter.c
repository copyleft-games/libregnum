/* lrg-fighter.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One question after the other, the most pressing first; the first that has an answer decides.
 * All times and shares in here are guesses after how such people are told to behave.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../destruction/lrg-destruction-private.h"
#include "lrg-fighter.h"

#define FEAR_HALVES 2.5     /* s in which half of the fear is gone */
#define CLOSE_BY    9.0     /* m from a danger that is far enough */
#define RECENT      4.0     /* s for which somebody who was seen is still there */
#define THERE       1.2     /* m */

GType
lrg_fighter_does_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_FIGHTER_DOES_WAIT, "LRG_FIGHTER_DOES_WAIT", "wait" },
			{ LRG_FIGHTER_DOES_WATCH, "LRG_FIGHTER_DOES_WATCH", "watch" },
			{ LRG_FIGHTER_DOES_SEARCH, "LRG_FIGHTER_DOES_SEARCH", "search" },
			{ LRG_FIGHTER_DOES_TRACK, "LRG_FIGHTER_DOES_TRACK", "track" },
			{ LRG_FIGHTER_DOES_FIGHT, "LRG_FIGHTER_DOES_FIGHT", "fight" },
			{ LRG_FIGHTER_DOES_HIDE, "LRG_FIGHTER_DOES_HIDE", "hide" },
			{ LRG_FIGHTER_DOES_RELOAD, "LRG_FIGHTER_DOES_RELOAD", "reload" },
			{ LRG_FIGHTER_DOES_CLEAR, "LRG_FIGHTER_DOES_CLEAR", "clear" },
			{ LRG_FIGHTER_DOES_FLEE, "LRG_FIGHTER_DOES_FLEE", "flee" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgFighterDoes", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

void
lrg_fighter_nature_init (LrgFighterNature *self)
{
	g_return_if_fail (self != NULL);
	self->reaction = 0.4;
	self->courage = 0.5;
	self->patience = 25.0;
	self->walk = 1.4;
	self->run = 4.5;
	self->range = 300.0;
}

void
lrg_fighter_mind_init (LrgFighterMind *self,
                       guint64         seed)
{
	g_return_if_fail (self != NULL);
	memset (self, 0, sizeof *self);
	self->luck = lrg_destruction_mix64 (seed + 0x9e3779b97f4a7c15u);
}

static gdouble
roll (LrgFighterMind *self)
{
	self->luck = lrg_destruction_mix64 (self->luck + 0x9e3779b97f4a7c15u);
	return (gdouble) (self->luck >> 11) / 9007199254740992.0;
}

static gdouble
apart (const gdouble *a,
       const gdouble *b)
{
	const gdouble x = a[0] - b[0], z = a[2] - b[2];

	return sqrt (x * x + z * z);
}

static void
go (LrgFighterOrder *out,
    const gdouble   *goal,
    gdouble          pace)
{
	out->goes = TRUE;
	memcpy (out->goal, goal, sizeof out->goal);
	out->pace = pace;
}

static void
look (LrgFighterOrder *out,
      const gdouble   *at,
      gboolean         aims)
{
	out->looks = TRUE;
	memcpy (out->look, at, sizeof out->look);
	out->aims = aims;
}

/* Into cover if there is any, else flat on the ground. */
static void
hide (const LrgFighterNature *nature,
      const LrgFighterView   *view,
      LrgFighterOrder        *out)
{
	out->stance = LRG_AIM_STANCE_KNEELING;
	if (view->covered)
		return;
	if (view->has_cover)
	{
		out->stance = LRG_AIM_STANCE_HIP;
		go (out, view->cover, nature->run);
	}
	else
		out->stance = LRG_AIM_STANCE_PRONE;
}

/* When to pull the trigger: some rounds, and a pause to aim again; fewer the farther it is. */
static void
shoot (LrgFighterMind         *self,
       const LrgFighterNature *nature,
       const LrgFighterView   *view,
       gdouble                 dt,
       LrgFighterOrder        *out)
{
	const gdouble far = apart (view->at, view->foe);
	const guint   fired = self->left > view->rounds ? self->left - view->rounds : 0u;

	self->burst -= MIN (fired, self->burst);
	if (fired > 0 && self->burst == 0)
		self->pause = 0.25 + 0.35 * roll (self) + 0.004 * far;
	else if (self->pause > 0.0)
	{
		self->pause = MAX (self->pause - dt, 0.0);
		if (self->pause > 0.0)
			return;
	}
	if (far > nature->range || !view->steady || view->busy)
		return;
	if (self->burst == 0)
		self->burst = far < 15.0 ? 2u + (guint) (3.0 * roll (self)) : far < 60.0 ? 1u + (guint) (2.0 * roll (self)) : 1u;
	out->fires = TRUE;
}

void
lrg_fighter_think (LrgFighterMind         *self,
                   const LrgFighterNature *nature,
                   const LrgFighterView   *view,
                   gdouble                 dt,
                   LrgFighterOrder        *out)
{
	LrgFighterDoes does = LRG_FIGHTER_DOES_WAIT;
	gboolean       hot;

	g_return_if_fail (self != NULL && nature != NULL && view != NULL && out != NULL);
	memset (out, 0, sizeof *out);
	out->stance = LRG_AIM_STANCE_STANDING;
	if (!(dt > 0.0) || !isfinite (dt))
		return;
	self->since += dt;

	/* what they know */
	self->fear *= lrg_det_exp (-0.6931471805599453 * dt / FEAR_HALVES);
	self->fear = CLAMP (self->fear + (0.45 - 0.33 * nature->courage) * MAX (view->misses, 0.0) + 3.0 * MAX (view->hurt, 0.0), 0.0, 1.0);
	/* who is down gets up later than they went down */
	self->down = self->fear > (self->down ? 0.25 : 0.60);
	if (view->sees)
	{
		self->seen += dt;
		self->knows = TRUE;
		self->age = 0.0;
		memcpy (self->last, view->foe, sizeof self->last);
	}
	else
	{
		self->seen = 0.0;
		self->age += dt;
		if (view->hears)
		{
			self->knows = TRUE;
			self->age = 0.0;
			memcpy (self->last, view->heard, sizeof self->last);
		}
		else if (self->age > nature->patience)
			self->knows = FALSE;
	}
	hot = self->knows && self->age < RECENT;

	if (view->danger)
	{
		/* straight away from it */
		const gdouble far = apart (view->at, view->danger_at);
		gdouble       goal[3] = { view->at[0] + CLOSE_BY, view->at[1], view->at[2] };

		if (far > 0.05)
		{
			goal[0] = view->danger_at[0] + (view->at[0] - view->danger_at[0]) / far * (CLOSE_BY + 2.0);
			goal[2] = view->danger_at[2] + (view->at[2] - view->danger_at[2]) / far * (CLOSE_BY + 2.0);
		}
		does = LRG_FIGHTER_DOES_FLEE;
		/* and flat on the ground until it is over: who went back would run into it */
		if (far < CLOSE_BY)
		{
			out->stance = LRG_AIM_STANCE_HIP;
			go (out, goal, nature->run);
		}
		else
			out->stance = LRG_AIM_STANCE_PRONE;
	}
	else if (view->jammed || view->rounds == 0)
	{
		/* not in the open while somebody shoots at them; but on the way hands are not idle */
		does = view->jammed ? LRG_FIGHTER_DOES_CLEAR : LRG_FIGHTER_DOES_RELOAD;
		out->hands = TRUE;
		if (hot || self->down)
			hide (nature, view, out);
	}
	else if (self->down)
	{
		does = LRG_FIGHTER_DOES_HIDE;
		hide (nature, view, out);
	}
	else if (view->sees && self->seen >= nature->reaction)
	{
		gdouble at[3];
		guint   k;

		does = LRG_FIGHTER_DOES_FIGHT;
		/* the gun knows how its bullets drop; how somebody runs it does not: some 750 m/s */
		for (k = 0; k < 3; k++)
			at[k] = view->foe[k] + view->foe_speed[k] * apart (view->at, view->foe) / 750.0;
		look (out, at, TRUE);
		out->stance = view->covered ? LRG_AIM_STANCE_REST : LRG_AIM_STANCE_KNEELING;
		shoot (self, nature, view, dt, out);
	}
	else if (self->knows && (view->sees || self->does == LRG_FIGHTER_DOES_WAIT || (self->does == LRG_FIGHTER_DOES_WATCH && self->since < 1.2)))
	{
		/* a moment to make sure */
		does = LRG_FIGHTER_DOES_WATCH;
		look (out, self->last, TRUE);
	}
	else if (view->has_print && (!self->knows || apart (view->at, self->last) < 2.0 * THERE || self->does == LRG_FIGHTER_DOES_TRACK) && !hot)
	{
		does = LRG_FIGHTER_DOES_TRACK;
		look (out, view->print, FALSE);
		go (out, view->print, 1.2 * nature->walk);
	}
	else if (self->knows)
	{
		does = LRG_FIGHTER_DOES_SEARCH;
		look (out, self->last, TRUE);
		if (apart (view->at, self->last) > THERE)
			go (out, self->last, 1.4 * nature->walk);
	}
	else if (apart (view->at, view->post) > THERE)
		go (out, view->post, nature->walk);
	/* who does nothing else keeps an eye on where they were last shot at from */
	if (!out->looks && hot)
		look (out, self->last, FALSE);
	self->left = view->rounds;
	if (does != self->does)
	{
		self->does = does;
		self->since = 0.0;
		self->burst = 0;
	}
}
