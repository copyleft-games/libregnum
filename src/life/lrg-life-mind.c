/* lrg-life-mind.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a creature needs, what it does about it, and how it goes there.  Each need is a
 * number from 0 to 1; what can be done about the most urgent one is done.  What it does
 * already has a start over the others, or it would run to and fro between food and water.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-life-private.h"

#define DRIZZLE   1.4e-7   /* m/s, half a millimetre an hour: less does not send anybody in */
#define SATED     0.03     /* so far a need is stilled once it is about it */
#define STAYS     0.15     /* the start of what it does already */
#define ALARMED   0.4      /* fear from which on it runs */
#define PASTURE   25.0     /* m: a place that large is all the same */
#define CALM      0.12     /* fear below which it stops running */
#define SPEEDS_UP 5.0      /* m/s2, a guess */
#define BRAKES    8.0      /* m/s2, a guess: about what grip gives */
#define TURNS     5.0      /* rad/s, a guess */
#define BITES     1.0      /* s between two bites, a guess */
#define TOUGH     10.0     /* J of a bite for each kg that kill, a guess */
#define CALLS     150.0    /* m that a cry of alarm carries, a guess */
#define FOLLOWS   500.0    /* m from which it finds a carcass or its like without a trail */
#define MENDS     (14.0 * 24.0) /* h from near death to well, a guess */

/* ==========================================================================
 * Needs
 * ========================================================================== */

/* A half when it would like to, near 1 when it is a third of the way from there to
 * death. */
static gdouble
find_urgency (gdouble hours,
              gdouble wants,
              gdouble dies)
{
	const gdouble x = hours / wants;

	if (x <= 1.0)
		return 0.5 * x * x;
	return MIN (0.5 + 0.45 * (hours - wants) / MAX (0.33 * (dies - wants), 0.01), 0.95);
}

static gdouble
find_flat (const gdouble *a,
           const gdouble *b)
{
	const gdouble x = a[0] - b[0];
	const gdouble z = a[2] - b[2];

	return sqrt (x * x + z * z);
}

/* ==========================================================================
 * Herds
 *
 * There is no list of herds.  Each creature follows one of its kind, or itself: those who
 * follow the same are a herd.  Who leads joins a herd that is larger, or as large and led
 * by an older number, when it comes near one and there is room; who has lost whom it
 * follows leads itself until it finds the next.  So herds part, meet and outlive their
 * leaders without anybody keeping books.
 * ========================================================================== */

#define JOINS  20.0        /* spacings from which on two herds become one, a guess */
#define LOSES  60.0        /* spacings from its leader at which it is lost, a guess */

/* What a creature sees of its like in one look round. */
typedef struct
{
	const Creature *leader;      /* whom it follows, NULL when it leads */
	const Creature *nearest;     /* of its kind */
	const Creature *stranger;    /* the nearest of another herd */
	gdouble         near;
	gdouble         stranger_near;
	guint           size;        /* of its herd, with itself */
} Company;

/* How far a herd of so many spreads. */
static gdouble
find_spread (const gdouble *numbers,
             guint          size)
{
	return numbers[SPECIES_SPACING] * (1.0 + sqrt ((gdouble) size));
}

static guint
count_herd (LrgLife *self,
            guint    leader)
{
	guint n = 0;
	guint i;

	for (i = 0; i < self->creatures->len; i++)
		n += LIFE_CREATURE (self, i)->herd == leader && LIFE_CREATURE (self, i)->alive ? 1 : 0;
	return n;
}

static gboolean
leads (const Creature *c)
{
	/* who has a routine goes alone */
	return c != NULL && c->alive && c->herd == c->id && c->routine == 0;
}

static void
look_round (LrgLife       *self,
            Creature      *c,
            const gdouble *numbers,
            Company       *out)
{
	/* one that goes keeps its distance, one that stands only does not stand in another */
	const gdouble room = c->pace > 0.0 ? MAX (numbers[SPECIES_SPACING], 0.7 * numbers[SPECIES_LENGTH]) : 0.7 * numbers[SPECIES_LENGTH];
	guint         i;

	memset (out, 0, sizeof *out);
	out->near = G_MAXDOUBLE;
	out->stranger_near = G_MAXDOUBLE;
	out->size = 1;
	c->aside[0] = 0.0;
	c->aside[1] = 0.0;
	for (i = 0; i < self->creatures->len; i++)
	{
		const Creature *other = LIFE_CREATURE (self, i);
		gdouble         far;

		if (other->species != c->species || other == c || !other->alive)
			continue;
		far = find_flat (other->at, c->at);
		if (far < out->near)
		{
			out->near = far;
			out->nearest = other;
		}
		if (other->herd == c->herd)
			out->size++;
		else if (far < out->stranger_near)
		{
			out->stranger_near = far;
			out->stranger = other;
		}
		if (far < room)
		{
			const gdouble push = MIN (room / MAX (far, 1e-3) - 1.0, 3.0);

			/* two in one spot part by their numbers */
			c->aside[0] += far > 1e-6 ? (c->at[0] - other->at[0]) / far * push : (c->id < other->id ? -1.0 : 1.0);
			c->aside[1] += far > 1e-6 ? (c->at[2] - other->at[2]) / far * push : 0.0;
		}
	}
	/* never faster than one who goes */
	{
		const gdouble long_ = sqrt (c->aside[0] * c->aside[0] + c->aside[1] * c->aside[1]);

		if (long_ > 1.0)
		{
			c->aside[0] /= long_;
			c->aside[1] /= long_;
		}
	}
}

static void
keep_company (LrgLife       *self,
              Creature      *c,
              const gdouble *numbers,
              Company       *out)
{
	const Creature *leader;

	look_round (self, c, numbers, out);
	leader = c->herd != c->id ? _lrg_life_find_creature (self, c->herd) : NULL;
	/* whom it follows may follow somebody by now */
	if (leader != NULL && leader->alive && leader->herd != leader->id)
	{
		c->herd = leader->herd;
		leader = _lrg_life_find_creature (self, c->herd);
	}
	if (c->routine != 0 || !leads (leader) || leader->species != c->species || !(numbers[SPECIES_COMPANY] > 0.0) ||
	    find_flat (leader->at, c->at) > LOSES * numbers[SPECIES_SPACING])
	{
		leader = NULL;
		if (c->herd != c->id)
		{
			c->herd = c->id;
			out->size = count_herd (self, c->id);
		}
	}
	if (leader == NULL && c->routine == 0 && out->stranger != NULL && numbers[SPECIES_COMPANY] > 0.0 && out->stranger_near < JOINS * numbers[SPECIES_SPACING])
	{
		const Creature *other = _lrg_life_find_creature (self, out->stranger->herd);

		if (other != c && leads (other) && other->species == c->species && find_flat (other->at, c->at) <= LOSES * numbers[SPECIES_SPACING])
		{
			const guint theirs = count_herd (self, other->id);

			if ((gdouble) (theirs + out->size) <= numbers[SPECIES_GROUP] && (theirs > out->size || (theirs == out->size && other->id < c->id)))
			{
				c->herd = other->id;
				leader = other;
				out->size += theirs;
			}
		}
	}
	out->leader = leader;
}

/* Where it goes in a herd that is about @middle: always the same way from it. */
static void
find_stand (LrgLife        *self,
            const Creature *c,
            const Company  *company,
            const gdouble  *middle,
            gdouble        *out)
{
	const gdouble spread = find_spread (LIFE_NUMBERS (self, c), company->size);
	const gdouble around = 2.0 * LRG_DET_PI * _lrg_life_chance (self, c->id, c->herd, 6);
	const gdouble out_by = spread * sqrt (0.1 + 0.9 * _lrg_life_chance (self, c->id, c->herd, 7));

	out[0] = middle[0] + out_by * lrg_det_cos (around);
	out[1] = middle[1];
	out[2] = middle[2] + out_by * lrg_det_sin (around);
}

/* ==========================================================================
 * Needs, weighed
 * ========================================================================== */

static void
weigh_needs (LrgLife         *self,
             Creature        *c,
             const gdouble   *numbers,
             Company         *company)
{
	LrgWarmBody   body;
	const gdouble hours = lrg_world_clock_get_hours (lrg_outdoors_get_clock (self->outdoors));
	const gdouble round = 0.5 + 0.5 * lrg_det_cos ((hours - numbers[SPECIES_BED]) * LRG_DET_PI / 12.0);
	gdouble       critical;
	gdouble       cold;
	gdouble       hot;
	gdouble       far;

	c->needs[LRG_LIFE_NEED_FOOD] = find_urgency (c->unfed, numbers[SPECIES_HUNGRY], numbers[SPECIES_STARVES]);
	c->needs[LRG_LIFE_NEED_WATER] = find_urgency (c->undrunk, numbers[SPECIES_THIRSTY], numbers[SPECIES_PARCHES]);
	c->needs[LRG_LIFE_NEED_SLEEP] = numbers[SPECIES_SLEEPS] > 0.0 ? CLAMP (c->sleepless / numbers[SPECIES_SLEEPS] * (0.3 + 0.6 * round), 0.0, 0.9) : 0.0;

	_lrg_species_get_warm_body (g_array_index (self->species, Kind, c->species).species, &body);
	critical = lrg_warm_body_get_critical (&body, &c->there, c->warmth.wet);
	/* below what its coat is good for it burns more; from two degrees off its normal it is
	 * in danger */
	cold = CLAMP ((critical - c->there.temperature) / 30.0, 0.0, 0.6) + CLAMP ((body.normal - 0.5 - c->warmth.core) / 2.0, 0.0, 0.9);
	hot = CLAMP ((c->warmth.core - body.normal - 0.5) / 2.0, 0.0, 0.9);
	c->needs[LRG_LIFE_NEED_WARMTH] = MIN (MAX (cold, hot), 0.95);

	c->needs[LRG_LIFE_NEED_SAFETY] = MAX (_lrg_life_get_fear (c), 0.3 * (1.0 - c->health));
	keep_company (self, c, numbers, company);
	/* in a herd it wants to its place in there; alone it wants to whoever is nearest, and
	 * a leader waits for nobody */
	if (company->leader != NULL)
		far = find_flat (company->leader->at, c->at) - 2.0 * find_spread (numbers, company->size);
	else
		far = company->nearest != NULL && company->size == 1 ? company->near - 3.0 * numbers[SPECIES_SPACING] : 0.0;
	c->needs[LRG_LIFE_NEED_COMPANY] = numbers[SPECIES_COMPANY] * CLAMP (far / (20.0 * numbers[SPECIES_SPACING] + 1.0), 0.0, 1.0);
	c->needs[LRG_LIFE_NEED_DUTY] = c->sent ? 0.95 : c->due ? 0.5 : 0.0;
}

/* ==========================================================================
 * The body
 * ========================================================================== */

void
_lrg_life_live (LrgLife  *self,
                Creature *c,
                gdouble   dt,
                gdouble   aged)
{
	const gdouble *numbers = LIFE_NUMBERS (self, c);
	const gdouble  h = aged / 3600.0;
	const gboolean asleep = c->busy && c->action == LRG_LIFE_ACTION_SLEEP;
	const gdouble  speed = find_flat (c->velocity, (const gdouble[3]) { 0.0, 0.0, 0.0 });
	const gdouble  height = 0.7 * numbers[SPECIES_HEIGHT];
	LrgWarmBody    body;
	guint          k;

	if (c->thoughts % 4 == 0)
	{
		const gdouble point[3] = { c->at[0], c->at[1] + height, c->at[2] };

		lrg_outdoors_sample (self->outdoors, point, height, &c->there);
	}
	c->there.water = c->water;
	if (!(aged > 0.0))
		return;

	for (k = 0; k < LIFE_SHUT; k++)
	{
		c->shut_for[k] = MAX (c->shut_for[k] - h, 0.0);
		if (!(c->shut_for[k] > 0.0))
			c->shut[k] = 0;
	}
	c->unfed += h;
	c->undrunk += h;
	if (asleep)
		c->sleepless = MAX (c->sleepless - h, 0.0);
	else if (numbers[SPECIES_SLEEPS] < 24.0)
		c->sleepless = MIN (c->sleepless + h * numbers[SPECIES_SLEEPS] / (24.0 - numbers[SPECIES_SLEEPS]), 2.0 * numbers[SPECIES_SLEEPS]);
	if (c->busy && c->action == LRG_LIFE_ACTION_EAT)
	{
		Place *place = _lrg_life_find_place (self, c->place);

		if (place != NULL)
		{
			/* an hour without food is a twenty-fourth of what it eats in a day */
			const gdouble each = numbers[SPECIES_RATION] / 24.0;
			gdouble       gets = MIN (h * (numbers[SPECIES_HUNGRY] / numbers[SPECIES_EATS] + 1.0), c->unfed);

			if (place->amount >= 0.0 && each > 0.0)
			{
				gets = MIN (gets, place->amount / each);
				place->amount = MAX (place->amount - gets * each, 0.0);
			}
			c->unfed -= gets;
		}
	}
	else if (c->busy && c->action == LRG_LIFE_ACTION_DRINK && _lrg_life_find_place (self, c->place) != NULL)
		c->undrunk = MAX (c->undrunk - h * (numbers[SPECIES_THIRSTY] / numbers[SPECIES_DRINKS] + 1.0), 0.0);

	/* What going costs over standing: 10.7 M^0.684 v watts (Taylor, Heglund and Maloiy
	 * 1982).  It goes for the player's seconds, though more of the day has gone by. */
	_lrg_species_get_warm_body (g_array_index (self->species, Kind, c->species).species, &body);
	lrg_warm_body_step (&body, &c->warmth, &c->there, speed > 0.01 ? 10.7 * lrg_det_pow (body.mass, 0.684) * speed * MIN (dt / aged, 1.0) : 0.0, MIN (aged, 10.0 * 86400.0));

	if (c->unfed >= numbers[SPECIES_STARVES])
		_lrg_life_lose_health (self, c, 2.0, KIND_HUNGER, 0, NULL);
	else if (c->undrunk >= numbers[SPECIES_PARCHES])
		_lrg_life_lose_health (self, c, 2.0, KIND_THIRST, 0, NULL);
	/* people seldom live below 24 degC inside or above 42 */
	else if (c->warmth.core < body.normal - 13.0)
		_lrg_life_lose_health (self, c, 2.0, KIND_COLD, 0, NULL);
	else if (c->warmth.core > body.normal + 5.0)
		_lrg_life_lose_health (self, c, 2.0, KIND_HEAT, 0, NULL);
	else
		c->health = MIN (c->health + h / MENDS, 1.0);
}

/* ==========================================================================
 * What to do
 * ========================================================================== */

typedef struct
{
	LrgLifeAction action;
	LrgLifeNeed   need;
	gdouble       score;
	guint         place;
	guint         target;
	gdouble       goal[3];
	gdouble       pace;
} Choice;

static gboolean
may_use (LrgLife        *self,
         const Creature *c,
         const Place    *place)
{
	guint users = 0;
	guint i;

	if (place->amount == 0.0)
		return FALSE;
	for (i = 0; i < LIFE_SHUT; i++)
		if (c->shut[i] == place->id)
			return FALSE;
	if (place->owner != 0 && place->owner != g_array_index (self->species, Kind, c->species).kind &&
	    (c->name == NULL || strcmp (c->name, g_ptr_array_index (self->kinds, place->owner - 1)) != 0))
		return FALSE;
	if (place->seats == 0 || c->place == place->id)
		return TRUE;
	for (i = 0; i < self->creatures->len; i++)
		if (LIFE_CREATURE (self, i)->place == place->id && LIFE_CREATURE (self, i)->alive)
			users++;
	return users < place->seats;
}

/* The nearest place of a kind, or of anything it eats; what it has already it keeps, and
 * where something fearsome is it does not go. */
static const Place *
find_place (LrgLife  *self,
            Creature *c,
            guint     kind)
{
	const Place *best = NULL;
	gdouble      least = G_MAXDOUBLE;
	guint        i;

	for (i = 0; i < self->places->len; i++)
	{
		const Place *place = LIFE_PLACE (self, i);
		gdouble      far;
		guint        k;

		if (kind != 0 ? place->kind != kind && place->name != kind : !_lrg_life_get_bond (self, c->species, place->kind)->eats)
			continue;
		far = MAX (find_flat (place->at, c->at) - place->radius, 0.0);
		if (place->carcass && far > FOLLOWS)
			continue;
		if (!place->carcass && place->owner == 0 && LIFE_NUMBERS (self, c)[SPECIES_KNOWS] < 0.5 && !_lrg_life_knows_place (c, place->id))
			continue;
		if (place->id == c->place)
			far *= 0.5;
		/* rather its own than one that is for all */
		if (place->owner != 0)
			far *= 0.1;
		/* nor where something was */
		far += 300.0 * _lrg_life_get_misgiving (self, c, place->at);
		for (k = 0; k < c->n_percepts; k++)
			if (c->percepts[k].fear > CALM && find_flat (place->at, c->percepts[k].at) < 60.0)
				far += 1000.0 * c->percepts[k].fear;
		if (far < least && may_use (self, c, place))
		{
			least = far;
			best = place;
		}
	}
	return best;
}

/* Its own spot in a place: always the same one, so that not all stand in the middle. */
static void
find_spot (LrgLife        *self,
           const Creature *c,
           const Place    *place,
           gdouble        *out)
{
	const gdouble around = 2.0 * LRG_DET_PI * _lrg_life_chance (self, c->id, place->id, 1);
	const gdouble out_by = 0.8 * place->radius * sqrt (_lrg_life_chance (self, c->id, place->id, 2));

	/* in a pasture it is good wherever it is */
	if (place->radius > PASTURE)
	{
		const gdouble *from = c->place == place->id ? c->goal : c->at;
		const gdouble  far = find_flat (from, place->at);
		const gdouble  by = far > 0.9 * place->radius ? 0.9 * place->radius / far : 1.0;

		out[0] = place->at[0] + by * (from[0] - place->at[0]);
		out[1] = by < 1.0 ? place->at[1] : from[1];
		out[2] = place->at[2] + by * (from[2] - place->at[2]);
		return;
	}
	out[0] = place->at[0] + out_by * lrg_det_cos (around);
	out[1] = place->at[1];
	out[2] = place->at[2] + out_by * lrg_det_sin (around);
}

static void
offer (const Creature *c,
       Choice         *best,
       const Choice   *one)
{
	Choice now = *one;

	if (c->action == (guint32) now.action)
		now.score += STAYS;
	if (now.score > best->score)
		*best = now;
}

/* Once it is about it, it goes on until the need is stilled. */
static gboolean
wants (LrgLife        *self,
       const Creature *c,
       LrgLifeNeed     need,
       LrgLifeAction   action)
{
	/* a nap in its free time ends when it has something to do */
	const gboolean at_it = c->action == (guint32) action && c->busy && !c->on_duty && !c->begins;
	const gdouble  above = at_it ? SATED : ACTS;

	/* whoever has something to do drops it only for what cannot wait */
	if (c->due && !at_it)
		return c->needs[need] > MAX (lrg_routine_get_break (g_ptr_array_index (self->routines, c->routine - 1), need), above);
	return c->needs[need] > above;
}

static void
offer_place (LrgLife       *self,
             Creature      *c,
             Choice        *best,
             LrgLifeNeed    need,
             LrgLifeAction  action,
             guint          kind)
{
	const gdouble *numbers = LIFE_NUMBERS (self, c);
	const Place   *place;
	Choice         now;

	if (!wants (self, c, need, action))
		return;
	memset (&now, 0, sizeof now);
	now.need = need;
	now.score = c->needs[need];
	now.pace = now.score > 0.7 ? numbers[SPECIES_TROT] : numbers[SPECIES_WALK];
	place = find_place (self, c, kind);
	if (place != NULL)
	{
		now.action = action;
		now.place = place->id;
		find_spot (self, c, place, now.goal);
	}
	else if (action == LRG_LIFE_ACTION_SLEEP)
	{
		/* where it is */
		now.action = action;
		memcpy (now.goal, c->at, sizeof now.goal);
	}
	else if (need == LRG_LIFE_NEED_WARMTH)
		return;
	else
	{
		/* it has to look for it */
		now.action = LRG_LIFE_ACTION_WANDER;
		now.score *= 0.8;
	}
	offer (c, best, &now);
}

static void
offer_hunt (LrgLife       *self,
            Creature      *c,
            const Company *company,
            Choice        *best)
{
	const gdouble *numbers = LIFE_NUMBERS (self, c);
	/* a pack goes after one */
	const guint    theirs = company->leader != NULL && company->leader->action == LRG_LIFE_ACTION_HUNT ? company->leader->target : 0;
	Choice         now;
	gdouble        nearest = G_MAXDOUBLE;
	guint          i;

	if (!(numbers[SPECIES_BITE] > 0.0) || !wants (self, c, LRG_LIFE_NEED_FOOD, LRG_LIFE_ACTION_HUNT))
		return;
	memset (&now, 0, sizeof now);
	for (i = 0; i < c->n_percepts; i++)
	{
		const LifePercept *p = &c->percepts[i];
		const Creature    *prey = p->who != 0 ? _lrg_life_find_creature (self, p->who) : NULL;
		gdouble            far = find_flat (p->at, c->at);

		if (prey == NULL || !prey->alive || !_lrg_life_get_bond (self, c->species, p->kind)->eats || p->fear > ALARMED)
			continue;
		/* the one it is after already, and the weak one */
		far *= (p->who == c->target ? 0.5 : 1.0) * (p->who == theirs ? 0.4 : 1.0) * (0.4 + 0.6 * prey->health) / MAX (p->certainty, 0.05);
		if (far >= nearest)
			continue;
		nearest = far;
		now.target = p->who;
		memcpy (now.goal, p->at, sizeof now.goal);
		/* it creeps up until it is noticed, and does not run past what it has caught up
		 * with */
		far = find_flat (p->at, c->at);
		now.pace = far > 40.0 && prey->action != LRG_LIFE_ACTION_FLEE ? numbers[SPECIES_WALK] : numbers[SPECIES_RUN];
		now.pace = MIN (now.pace, find_flat (prey->velocity, (const gdouble[3]) { 0.0, 0.0, 0.0 }) + sqrt (2.0 * BRAKES * far));
		/* and from two sides */
		if (p->who == theirs && far > 15.0)
		{
			const gdouble side = (_lrg_life_chance (self, c->id, c->herd, 8) < 0.5 ? -1.0 : 1.0) * MIN (0.4 * far, 40.0);

			now.goal[0] += side * (p->at[2] - c->at[2]) / far;
			now.goal[2] -= side * (p->at[0] - c->at[0]) / far;
		}
	}
	if (now.target == 0 || (c->winded && nearest > 15.0))
		return;
	now.action = LRG_LIFE_ACTION_HUNT;
	now.need = LRG_LIFE_NEED_FOOD;
	/* rather what it need not run after */
	now.score = c->needs[LRG_LIFE_NEED_FOOD] - 0.02;
	offer (c, best, &now);
}

/* One that can bite goes for whoever it has a grudge against, as long as it is not afraid. */
static void
offer_revenge (LrgLife  *self,
               Creature *c,
               Choice   *best)
{
	const gdouble *numbers = LIFE_NUMBERS (self, c);
	Choice         now;
	gdouble        nearest = 60.0;
	guint          i;

	if (!(numbers[SPECIES_BITE] > 0.0) || c->health < 0.5 || c->winded)
		return;
	memset (&now, 0, sizeof now);
	for (i = 0; i < c->n_percepts; i++)
	{
		const LifePercept *p = &c->percepts[i];
		const Creature    *who = _lrg_life_find_creature (self, p->who);
		const gdouble      far = find_flat (p->at, c->at);

		if (who == NULL || !who->alive || !(far < nearest) || p->fear > ALARMED || !(_lrg_life_get_opinion (c, p->who) < -0.5))
			continue;
		nearest = far;
		now.target = p->who;
		memcpy (now.goal, p->at, sizeof now.goal);
	}
	if (now.target == 0)
		return;
	now.action = LRG_LIFE_ACTION_HUNT;
	now.need = LRG_LIFE_NEED_SAFETY;
	now.score = 0.8;
	now.pace = MIN (numbers[SPECIES_RUN], sqrt (2.0 * BRAKES * nearest) + 1.0);
	offer (c, best, &now);
}

/* A herd that runs stays one: @way, of length 1, turns towards where its mates run and
 * where they are, but never back to what it runs from. */
static void
flee_together (LrgLife        *self,
               const Creature *c,
               gdouble        *way)
{
	gdouble run[2] = { 0.0, 0.0 };
	gdouble middle[2] = { 0.0, 0.0 };
	gdouble long_;
	guint   n = 0;
	guint   i;

	for (i = 0; i < self->creatures->len; i++)
	{
		const Creature *other = LIFE_CREATURE (self, i);

		if (other == c || other->herd != c->herd || !other->alive || other->action != LRG_LIFE_ACTION_FLEE)
			continue;
		run[0] += other->velocity[0];
		run[1] += other->velocity[2];
		middle[0] += other->at[0] - c->at[0];
		middle[1] += other->at[2] - c->at[2];
		n++;
	}
	if (n == 0)
		return;
	long_ = sqrt (run[0] * run[0] + run[1] * run[1]);
	for (i = 0; i < 2 && long_ > 0.1; i++)
		way[i] += 0.5 * run[i] / long_;
	long_ = sqrt (middle[0] * middle[0] + middle[1] * middle[1]);
	/* those close by need not come closer */
	for (i = 0; i < 2 && long_ > find_spread (LIFE_NUMBERS (self, c), n + 1) * (gdouble) n; i++)
		way[i] += 0.4 * middle[i] / long_;
	long_ = sqrt (way[0] * way[0] + way[1] * way[1]);
	way[0] /= long_;
	way[1] /= long_;
}

/* Away from all it fears, the nearest most. */
static gboolean
choose_flight (LrgLife  *self,
               Creature *c,
               Choice   *out)
{
	const gdouble *numbers = LIFE_NUMBERS (self, c);
	const gdouble  fear = _lrg_life_get_fear (c);
	gdouble        way[2] = { 0.0, 0.0 };
	gdouble        long_;
	gdouble        near = G_MAXDOUBLE;
	gboolean       seen = FALSE;
	guint          i;

	/* who cares nothing for its safety and was sent somewhere goes there: fighter3d decides for it */
	if (c->sent && !(LIFE_NUMBERS (self, c)[SPECIES_SHY] > 0.0))
		return FALSE;
	if (!(fear >= (c->action == LRG_LIFE_ACTION_FLEE || c->action == LRG_LIFE_ACTION_HIDE ? CALM : ALARMED)))
		return FALSE;
	for (i = 0; i < c->n_percepts; i++)
	{
		const LifePercept *p = &c->percepts[i];
		const gdouble      far = MAX (find_flat (p->at, c->at), 0.1);

		if (!(p->fear > 0.0))
			continue;
		way[0] += (c->at[0] - p->at[0]) / (far * far) * p->fear;
		way[1] += (c->at[2] - p->at[2]) / (far * far) * p->fear;
		if (p->fear >= 0.5 * fear)
			near = MIN (near, far);
		seen = seen || (p->fresh & LRG_LIFE_SENSE_SIGHT) != 0;
	}
	long_ = sqrt (way[0] * way[0] + way[1] * way[1]);
	if (!(long_ > 1e-12))
	{
		way[0] = c->heading[0];
		way[1] = c->heading[2];
		long_ = 1.0;
	}
	way[0] /= long_;
	way[1] /= long_;
	flee_together (self, c, way);
	memset (out, 0, sizeof *out);
	out->need = LRG_LIFE_NEED_SAFETY;
	out->score = 1.0 + fear;
	if ((c->winded || c->health < 0.5) && !seen && near > 20.0)
	{
		out->action = LRG_LIFE_ACTION_HIDE;
		memcpy (out->goal, c->at, sizeof out->goal);
		return TRUE;
	}
	out->action = LRG_LIFE_ACTION_FLEE;
	out->goal[0] = c->at[0] + way[0] * 60.0;
	out->goal[1] = c->at[1];
	out->goal[2] = c->at[2] + way[1] * 60.0;
	out->pace = numbers[SPECIES_RUN];
	return TRUE;
}

/* Whether it goes somewhere the others go too: anywhere but after prey, away from danger
 * or to somebody. */
static gboolean
leads_on (const Creature *leader)
{
	if (leader == NULL || leader->busy || !(leader->pace > 0.0))
		return FALSE;
	switch (leader->action)
	{
	case LRG_LIFE_ACTION_WANDER:
	case LRG_LIFE_ACTION_EAT:
	case LRG_LIFE_ACTION_DRINK:
	case LRG_LIFE_ACTION_SHELTER:
	case LRG_LIFE_ACTION_GO:
		return TRUE;
	default:
		return FALSE;
	}
}

#define ALONE 0.85        /* how urgent a need is that one leaves its herd for, a guess */

/* Goes about: a goal by chance, and when it is there it stands for a while. */
static void
choose_idle (LrgLife       *self,
             Creature      *c,
             const Company *company,
             Choice        *out,
             gboolean       looks_for)
{
	const Creature *leader = company->leader;
	const gdouble *numbers = LIFE_NUMBERS (self, c);
	const gdouble  chance = _lrg_life_chance (self, c->id, self->steps, 3);
	const gboolean on_its_way = c->action == LRG_LIFE_ACTION_WANDER && !c->busy && c->doing < 300.0;

	out->pace = looks_for && c->needs[out->need] > 0.7 ? numbers[SPECIES_TROT] : numbers[SPECIES_WALK];
	/* all of them move on, and look for grass or water together: a creature that lacks
	 * something goes its own way only when it cannot wait any longer */
	if (leads_on (leader) && (!looks_for || c->needs[out->need] < ALONE))
	{
		out->action = LRG_LIFE_ACTION_WANDER;
		out->pace = CLAMP (leader->pace, out->pace, numbers[SPECIES_RUN]);
		find_stand (self, c, company, leader->goal, out->goal);
	}
	else if (on_its_way)
	{
		out->action = LRG_LIFE_ACTION_WANDER;
		memcpy (out->goal, c->goal, sizeof out->goal);
	}
	else if (!looks_for && (c->action != LRG_LIFE_ACTION_STAND || c->doing < 5.0 + 25.0 * _lrg_life_chance (self, c->id, 0, 4)))
	{
		out->action = LRG_LIFE_ACTION_STAND;
		memcpy (out->goal, c->at, sizeof out->goal);
		out->pace = 0.0;
	}
	else
	{
		const gdouble  around = 2.0 * LRG_DET_PI * chance;
		/* one of a herd goes about in the herd */
		const gdouble  wide = leader != NULL ? find_spread (numbers, company->size) : 25.0;
		const gboolean own_way = looks_for && (leader == NULL || c->needs[out->need] >= ALONE);
		const gdouble  far = (own_way ? 150.0 : wide) * (0.3 + 0.7 * _lrg_life_chance (self, c->id, self->steps, 5));
		const gdouble *from = own_way ? c->at : leader != NULL ? leader->at : c->home;

		out->action = LRG_LIFE_ACTION_WANDER;
		out->goal[0] = from[0] + far * lrg_det_cos (around);
		out->goal[1] = c->at[1];
		out->goal[2] = from[2] + far * lrg_det_sin (around);
		/* rather the other way than to where it had a fright */
		if (_lrg_life_get_misgiving (self, c, out->goal) > 0.2)
		{
			out->goal[0] = 2.0 * from[0] - out->goal[0];
			out->goal[2] = 2.0 * from[2] - out->goal[2];
		}
	}
}

/* Whether it has got to where it wanted. */
static gboolean
is_there (LrgLife        *self,
          const Creature *c)
{
	const Place *place = c->place != 0 ? _lrg_life_find_place (self, c->place) : NULL;

	if (place != NULL && find_flat (place->at, c->at) <= place->radius)
		return TRUE;
	return find_flat (c->goal, c->at) <= 0.5 + 0.5 * LIFE_NUMBERS (self, c)[SPECIES_LENGTH];
}

static void
bite (LrgLife  *self,
      Creature *c)
{
	const gdouble *numbers = LIFE_NUMBERS (self, c);
	Creature      *prey = _lrg_life_find_creature (self, c->target);
	const gdouble *its;
	gdouble        share;

	if (prey == NULL || !prey->alive || c->bit < BITES)
		return;
	its = LIFE_NUMBERS (self, prey);
	if (life_far (prey->at, c->at) > 0.5 * (numbers[SPECIES_LENGTH] + its[SPECIES_LENGTH]) + 0.3)
		return;
	share = numbers[SPECIES_BITE] / (TOUGH * its[SPECIES_MASS]);
	c->bit = 0.0;
	_lrg_life_tell (self, NEWS_BIT, c->id, prey->id, share, 0);
	_lrg_life_lose_health (self, prey, share, g_array_index (self->species, Kind, c->species).kind, c->id, c->at);
}

/* It cries out: its like know of it at once. */
static void
cry (LrgLife  *self,
     Creature *c)
{
	const Kind *kind = &g_array_index (self->species, Kind, c->species);
	guint       i;

	if (lrg_species_get_text (kind->species, "call") == NULL)
		return;
	_lrg_life_tell (self, NEWS_CALLED, c->id, 0, 0.0, 0);
	for (i = 0; i < self->creatures->len; i++)
	{
		Creature *other = LIFE_CREATURE (self, i);

		if (other != c && other->alive && other->species == c->species && find_flat (other->at, c->at) < CALLS)
			_lrg_life_take_fright (self, other, c);
	}
}

/* What its routine says for now; nothing in its free time. */
static gboolean
find_duty (LrgLife        *self,
           const Creature *c,
           LrgRoutineHour *out)
{
	return c->routine != 0 && lrg_routine_look_up (g_ptr_array_index (self->routines, c->routine - 1), lrg_outdoors_get_clock (self->outdoors), out) &&
	       strcmp (out->task, "free") != 0;
}

/* Goes where the task is done.  FALSE when there is no place for it: then it has its time to
 * itself, and looks again at the next thought. */
static gboolean
choose_duty (LrgLife              *self,
             Creature             *c,
             const LrgRoutineHour *hour,
             Choice               *out)
{
	static const struct
	{
		const gchar   *task;
		LrgLifeAction  action;
		guint          kind;
	} usual[] = {
		{ "sleep", LRG_LIFE_ACTION_SLEEP, KIND_BED },
		{ "eat", LRG_LIFE_ACTION_EAT, 0 },
		{ "drink", LRG_LIFE_ACTION_DRINK, KIND_WATER },
		{ "shelter", LRG_LIFE_ACTION_SHELTER, KIND_SHELTER },
	};
	LrgLifeAction action = LRG_LIFE_ACTION_WORK;
	guint         kind = KIND_WORK;
	const Place  *place;
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (usual); i++)
		if (strcmp (usual[i].task, hour->task) == 0)
		{
			action = usual[i].action;
			kind = usual[i].kind;
		}
	if (hour->place != NULL)
		kind = lrg_life_find_kind (self, hour->place);
	/* the rain where it is under a roof is that of outside, or it would go in and out */
	if (hour->dry && _lrg_outdoors_find_open_rain (self->outdoors, c->at) > DRIZZLE)
	{
		action = LRG_LIFE_ACTION_SHELTER;
		kind = KIND_SHELTER;
	}
	place = find_place (self, c, kind);
	if (place == NULL && action != LRG_LIFE_ACTION_SLEEP)
		return FALSE;
	memset (out, 0, sizeof *out);
	out->action = action;
	out->need = LRG_LIFE_NEED_DUTY;
	out->score = 0.5;
	out->pace = LIFE_NUMBERS (self, c)[SPECIES_WALK];
	if (place != NULL)
	{
		out->place = place->id;
		find_spot (self, c, place, out->goal);
	}
	else
		memcpy (out->goal, c->at, sizeof out->goal);
	return TRUE;
}

void
_lrg_life_decide (LrgLife  *self,
                  Creature *c,
                  gdouble   dt,
                  gdouble   aged)
{
	const gdouble  *numbers = LIFE_NUMBERS (self, c);
	const gdouble   fear = _lrg_life_get_fear (c);
	const Creature *like;
	Company         company;
	Choice          best;
	LrgRoutineHour  hour;
	gboolean        on_duty = FALSE;
	guint           task = 0;

	(void) aged;
	c->busy = is_there (self, c);
	c->begins = !c->due;
	c->due = find_duty (self, c, &hour);
	c->begins = c->begins && c->due;
	weigh_needs (self, c, numbers, &company);
	like = company.leader != NULL ? company.leader : company.nearest;
	memset (&best, 0, sizeof best);
	best.score = -1.0;
	if (choose_flight (self, c, &best))
		;
	else if (c->sent)
	{
		best.action = LRG_LIFE_ACTION_GO;
		best.need = LRG_LIFE_NEED_DUTY;
		best.pace = c->sent_pace;
		memcpy (best.goal, c->sent_to, sizeof best.goal);
	}
	else
	{
		offer_place (self, c, &best, LRG_LIFE_NEED_FOOD, LRG_LIFE_ACTION_EAT, 0);
		offer_hunt (self, c, &company, &best);
		offer_revenge (self, c, &best);
		offer_place (self, c, &best, LRG_LIFE_NEED_WATER, LRG_LIFE_ACTION_DRINK, KIND_WATER);
		offer_place (self, c, &best, LRG_LIFE_NEED_SLEEP, LRG_LIFE_ACTION_SLEEP, KIND_BED);
		offer_place (self, c, &best, LRG_LIFE_NEED_WARMTH, LRG_LIFE_ACTION_SHELTER, KIND_SHELTER);
		if (like != NULL && wants (self, c, LRG_LIFE_NEED_COMPANY, LRG_LIFE_ACTION_JOIN))
		{
			Choice now;

			memset (&now, 0, sizeof now);
			now.action = LRG_LIFE_ACTION_JOIN;
			now.need = LRG_LIFE_NEED_COMPANY;
			now.score = c->needs[LRG_LIFE_NEED_COMPANY];
			now.target = like->id;
			now.pace = find_flat (like->at, c->at) > 50.0 ? numbers[SPECIES_TROT] : numbers[SPECIES_WALK];
			memcpy (now.goal, like->at, sizeof now.goal);
			if (company.leader != NULL)
			{
				find_stand (self, c, &company, like->at, now.goal);
				/* a herd that runs is not caught up with at a trot */
				now.pace = MIN (MAX (now.pace, 1.2 * find_flat (like->velocity, (const gdouble[3]) { 0.0, 0.0, 0.0 })), numbers[SPECIES_RUN]);
			}
			offer (c, &best, &now);
		}
		/* it looks for a while; what stays there and does nothing is no news */
		if (fear > CALM && !(c->action == LRG_LIFE_ACTION_WATCH && c->doing > 20.0))
		{
			Choice now;
			guint  i;

			memset (&now, 0, sizeof now);
			now.action = LRG_LIFE_ACTION_WATCH;
			now.need = LRG_LIFE_NEED_SAFETY;
			now.score = 0.2 + fear;
			for (i = 0; i < c->n_percepts; i++)
				if (c->percepts[i].fear == fear)
				{
					now.target = c->percepts[i].who;
					memcpy (now.goal, c->percepts[i].at, sizeof now.goal);
				}
			offer (c, &best, &now);
		}
		if (c->due && best.score < 0.0)
		{
			on_duty = choose_duty (self, c, &hour, &best);
			task = on_duty ? lrg_life_find_kind (self, hour.task) : 0;
		}
		if (best.score < 0.0 || best.action == LRG_LIFE_ACTION_WANDER)
			choose_idle (self, c, &company, &best, best.score >= 0.0);
	}

	/* another task is news too, though both are work */
	if (c->action != (guint32) best.action || c->on_duty != on_duty || (on_duty && c->task != task))
	{
		const gboolean runs = best.action == LRG_LIFE_ACTION_FLEE && c->action != LRG_LIFE_ACTION_HIDE;

		c->action = best.action;
		c->doing = 0.0;
		_lrg_life_tell (self, NEWS_ACTION, c->id, 0, 0.0, best.action);
		if (runs)
			cry (self, c);
	}
	else
		c->doing += dt;
	c->on_duty = on_duty;
	c->task = on_duty ? task : 0;
	c->need = best.need;
	c->place = best.place;
	c->target = best.target;
	c->pace = best.pace;
	memcpy (c->goal, best.goal, sizeof c->goal);
	c->busy = is_there (self, c);
	/* its like need not be stepped on */
	if (c->action == LRG_LIFE_ACTION_JOIN)
		c->busy = find_flat (c->goal, c->at) <= 2.0 * numbers[SPECIES_SPACING] + numbers[SPECIES_LENGTH];
	if (c->action == LRG_LIFE_ACTION_WATCH || c->action == LRG_LIFE_ACTION_HIDE || c->action == LRG_LIFE_ACTION_STAND)
		c->busy = TRUE;
	if (c->busy && c->action != LRG_LIFE_ACTION_HUNT)
		c->pace = 0.0;
	/* a hurt one limps, and one out of breath cannot run */
	if (c->winded)
		c->pace = MIN (c->pace, numbers[SPECIES_TROT]);
	c->pace *= MAX (c->health, 0.05);
	if (c->action == LRG_LIFE_ACTION_HUNT)
		bite (self, c);
}

/* ==========================================================================
 * Going
 * ========================================================================== */

/* What of its way out of the others' is left for one that goes @want, 1 long or 0: that
 * straight back becomes a step to the side on which there is more room, or to its right. */
static void
swerve (const Creature *c,
        const gdouble  *want,
        gdouble        *out)
{
	const gdouble back = -(c->aside[0] * want[0] + c->aside[1] * want[2]);
	const gdouble right = -c->aside[0] * want[2] + c->aside[1] * want[0];

	out[0] = c->aside[0];
	out[1] = c->aside[1];
	if (!(back > 0.0))
		return;
	out[0] += back * (0.8 * want[0] - (right >= 0.0 ? 1.0 : -1.0) * want[2]);
	out[1] += back * (0.8 * want[2] + (right >= 0.0 ? 1.0 : -1.0) * want[0]);
}

void
_lrg_life_go (LrgLife  *self,
              Creature *c,
              gdouble   dt)
{
	const gdouble *numbers = LIFE_NUMBERS (self, c);
	gdouble        speed;
	guint          k;

	c->bit = MIN (c->bit + dt, 1e6);
	if (c->held > 0.0)
	{
		c->held = MAX (c->held - dt, 0.0);
		if (!c->guided)
			memset (c->velocity, 0, sizeof c->velocity);
	}
	else if (!c->guided)
	{
		const gdouble far = find_flat (c->goal, c->at);
		/* as fast as it can still stop there, unless what it is after runs on */
		const gdouble stops = c->action == LRG_LIFE_ACTION_HUNT ? c->pace : sqrt (2.0 * BRAKES * far);
		const gdouble pace = c->pace > 0.0 ? MIN (MIN (c->pace, stops), far / dt) : 0.0;
		const gdouble had = c->velocity[0] * c->velocity[0] + c->velocity[2] * c->velocity[2];
		const gdouble grip = (pace * pace < had ? BRAKES : SPEEDS_UP) * dt;
		gdouble       want[3] = { 0.0, 0.0, 0.0 };
		gdouble       to[3] = { 0.0, 0.0, 0.0 };
		gdouble       by[2];
		gdouble       turn;
		gdouble       off;

		if (far > 1e-6)
		{
			want[0] = (c->goal[0] - c->at[0]) / far;
			want[2] = (c->goal[2] - c->at[2]) / far;
		}
		/* and out of the way of the next of its herd: round one that stands before it, not
		 * back from it, or it would never get by */
		swerve (c, want, by);
		off = 0.0;
		for (k = 0; k < 3; k += 2)
		{
			to[k] = want[k] * pace + by[k / 2] * MAX (pace, c->alive ? 0.4 * numbers[SPECIES_WALK] : 0.0);
			off += (to[k] - c->velocity[k]) * (to[k] - c->velocity[k]);
		}
		off = sqrt (off);
		turn = off > grip ? grip / off : 1.0;
		for (k = 0; k < 3; k += 2)
		{
			c->velocity[k] += (to[k] - c->velocity[k]) * turn;
			c->at[k] += c->velocity[k] * dt;
		}
		c->velocity[1] = 0.0;
		/* it looks where it goes, or at what it watches */
		if (far > 0.1 && (c->pace > 0.0 || c->action == LRG_LIFE_ACTION_WATCH))
		{
			const gdouble dot = CLAMP (c->heading[0] * want[0] + c->heading[2] * want[2], -1.0, 1.0);
			const gdouble cross = c->heading[0] * want[2] - c->heading[2] * want[0];
			const gdouble angle = CLAMP (lrg_det_atan2 (cross, dot), -TURNS * dt, TURNS * dt);
			const gdouble x = c->heading[0] * lrg_det_cos (angle) - c->heading[2] * lrg_det_sin (angle);
			const gdouble z = c->heading[0] * lrg_det_sin (angle) + c->heading[2] * lrg_det_cos (angle);
			const gdouble one = sqrt (x * x + z * z);

			c->heading[0] = x / one;
			c->heading[2] = z / one;
		}
	}
	speed = find_flat (c->velocity, (const gdouble[3]) { 0.0, 0.0, 0.0 });
	/* breath: what is over a trot costs it, and it comes back in twice the time */
	if (speed > numbers[SPECIES_TROT] * 1.05)
		c->breath -= dt / numbers[SPECIES_ENDURANCE] * MIN ((speed - numbers[SPECIES_TROT]) / MAX (numbers[SPECIES_RUN] - numbers[SPECIES_TROT], 0.1), 2.0);
	else
		c->breath += 0.5 * dt / numbers[SPECIES_ENDURANCE];
	c->breath = CLAMP (c->breath, 0.0, 1.0);
	if (c->breath <= 0.0)
		c->winded = TRUE;
	else if (c->breath > 0.4)
		c->winded = FALSE;
	/* a mark on the ground every other metre; blood smells more */
	c->walked += speed * dt;
	if (c->walked >= 2.0)
	{
		c->walked = 0.0;
		if (numbers[SPECIES_SCENT] > 0.0)
			lrg_scent_field_mark (self->scent, g_array_index (self->species, Kind, c->species).kind, c->id, c->at,
			                      numbers[SPECIES_SCENT] * (1.0 + 10.0 * (1.0 - c->health)));
	}
}
