/* lrg-life-senses.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a creature sees, hears and smells.  It has room for sixteen things; what matters
 * least to it goes first.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-life-private.h"

#define DAYLIGHT 40.0      /* W/m2 from which on it is as bright as day */
#define STILL    0.4       /* a guess: how much of the distance is left at which it sees who does not move */
#define LOW      0.4       /* the same for who hides */
#define WALL     25.0      /* dB that a wall takes, a guess for a light one with a door */
#define AIR      0.005     /* dB/m, at 1 kHz (ISO 9613-1, 10 degC, 70 %) */
#define SOFTENS  12.0      /* s in which half of what it noticed is no news any more */
#define GONE     0.02      /* so little certainty is none */

/* ==========================================================================
 * What it has noticed
 * ========================================================================== */

/* How near it lets something come before that is all it can think of, m: larger for the
 * shy.  Deer run from walkers at 50 to 150 m. */
static gdouble
find_fear (const gdouble *numbers,
           gdouble        fear,
           gdouble        far,
           gdouble        certainty)
{
	const gdouble flight = 15.0 + 120.0 * numbers[SPECIES_SHY];

	return CLAMP (fear * certainty * CLAMP (2.0 - far / flight, 0.0, 1.0), 0.0, 1.0);
}

gdouble
_lrg_life_get_fear (Creature *c)
{
	gdouble most = 0.0;
	guint   i;

	for (i = 0; i < c->n_percepts; i++)
		most = MAX (most, c->percepts[i].fear);
	return most;
}

static gdouble
matters (LrgLife           *self,
         const Creature    *c,
         const LifePercept *p)
{
	const Bond *bond = _lrg_life_get_bond (self, c->species, p->kind);

	return p->fear * 4.0 + p->certainty * (bond->eats ? 2.0 : 1.0);
}

void
_lrg_life_perceive (LrgLife       *self,
                    Creature      *c,
                    guint          kind,
                    guint          who,
                    LrgLifeSense   how,
                    const gdouble *at,
                    gdouble        certainty)
{
	LifePercept *p = NULL;
	LifePercept  now;
	guint        i;

	if (!(certainty > GONE))
		return;
	certainty = MIN (certainty, 1.0);
	/* the same one, or one of which it knew no more than what it is */
	for (i = 0; i < c->n_percepts && p == NULL; i++)
		if (c->percepts[i].kind == kind && c->percepts[i].who == who)
			p = &c->percepts[i];
	memset (&now, 0, sizeof now);
	if (p != NULL)
		now = *p;
	now.kind = kind;
	now.who = who;
	/* eyes know best where it is */
	if (p == NULL || now.fresh == 0 || how < (LrgLifeSense) (now.fresh & -now.fresh))
		memcpy (now.at, at, sizeof now.at);
	now.how = now.fresh == 0 ? (guint32) how : now.how | (guint32) how;
	now.fresh |= (guint32) how;
	now.certainty = now.age == 0.0 ? MAX (now.certainty, certainty) : MAX (certainty, 0.5 * now.certainty);
	now.age = 0.0;
	now.fear = find_fear (LIFE_NUMBERS (self, c), _lrg_life_get_dread (self, c, kind, who), life_far (c->at, now.at), now.certainty);
	if (p == NULL && c->n_percepts < LIFE_PERCEPTS)
		p = &c->percepts[c->n_percepts++];
	else if (p == NULL)
	{
		p = &c->percepts[0];
		for (i = 1; i < LIFE_PERCEPTS; i++)
			if (matters (self, c, &c->percepts[i]) < matters (self, c, p))
				p = &c->percepts[i];
		if (matters (self, c, p) >= matters (self, c, &now))
			return;
	}
	*p = now;
}

/* What was noticed gets old. */
static void
forget (LrgLife  *self,
        Creature *c,
        gdouble   dt)
{
	const gdouble left = lrg_det_exp (-0.6931471805599453 * dt / SOFTENS);
	guint         i;
	guint         n = 0;

	for (i = 0; i < c->n_percepts; i++)
	{
		LifePercept p = c->percepts[i];

		p.age += dt;
		p.fresh = 0;
		p.certainty *= left;
		if (!(p.certainty > GONE))
			continue;
		p.how = LRG_LIFE_SENSE_NONE;
		p.fear = find_fear (LIFE_NUMBERS (self, c), _lrg_life_get_dread (self, c, p.kind, p.who), life_far (c->at, p.at), p.certainty);
		c->percepts[n++] = p;
	}
	c->n_percepts = n;
}

/* ==========================================================================
 * Eyes
 * ========================================================================== */

static void
get_eyes (const Creature *c,
          const gdouble  *numbers,
          gdouble        *out)
{
	out[0] = c->at[0];
	out[1] = c->at[1] + numbers[SPECIES_HEIGHT] * (c->action == LRG_LIFE_ACTION_SLEEP && c->busy ? 0.3 : 1.0);
	out[2] = c->at[2];
}

/* How sure it is by sight of something of @size that goes at @speed there; 0 for not at
 * all. */
static gdouble
see (LrgLife        *self,
     const Creature *c,
     const gdouble  *numbers,
     const gdouble  *at,
     gdouble         size,
     gdouble         speed,
     gdouble         shows)
{
	gdouble       light = CLAMP (c->there.sun / DAYLIGHT, 0.0, 1.0);
	gdouble       eyes[3];
	gdouble       far;
	gdouble       reach;       /* by day */
	gdouble       along;

	if (c->action == LRG_LIFE_ACTION_SLEEP && c->busy)
		return 0.0;
	get_eyes (c, numbers, eyes);
	far = life_far (eyes, at);
	/* a deer that moves, 1.6 m long, is what the number is for */
	reach = numbers[SPECIES_SIGHT] * MIN (size / 1.6, 10.0) * shows;
	reach *= STILL + (1.0 - STILL) * CLAMP (speed / 1.0, 0.0, 1.0);
	/* heavy rain hides like fog */
	reach /= 1.0 + 1.0e5 * MAX (c->there.rain, 0.0);
	if (!(far < reach))
		return 0.0;
	along = far > 1e-6 ? ((at[0] - eyes[0]) * c->heading[0] + (at[2] - eyes[2]) * c->heading[2]) / far : 1.0;
	/* right beside it, it notices all the same */
	if (numbers[SPECIES_FIELD] < 360.0 && far > 2.0 && along < lrg_det_cos (numbers[SPECIES_FIELD] * G_PI / 360.0))
		return 0.0;
	/* at night it is its own light that counts: a lamp shows who stands below it */
	if (light < 1.0 && self->light != NULL)
		light = MAX (light, CLAMP (self->light (at, self->light_data), 0.0, 1.0));
	reach *= numbers[SPECIES_NIGHT] + (1.0 - numbers[SPECIES_NIGHT]) * light;
	if (!(far < reach) || _lrg_life_is_between (self, eyes, at))
		return 0.0;
	return CLAMP (2.0 * (1.0 - far / reach), 0.05, 1.0);
}

/* ==========================================================================
 * Ears
 * ========================================================================== */

/* What is heard all the time, dB: 20 on a still night, 40 in a fresh breeze, 55 in heavy
 * rain (a guess by common tables of outdoor noise). */
static gdouble
find_din (const Creature *c)
{
	const gdouble wind = sqrt (c->there.wind[0] * c->there.wind[0] + c->there.wind[2] * c->there.wind[2]);
	const gdouble blows = 20.0 + 45.0 * lrg_det_log (1.0 + wind / 3.0) / 2.302585092994046;
	const gdouble rains = c->there.rain > 0.0 ? 55.0 + 4.342944819032518 * lrg_det_log (c->there.rain / 1.4e-5) : 0.0;

	return MIN (MAX (blows, rains), 90.0);
}

static gdouble
hear (LrgLife        *self,
      const Creature *c,
      const gdouble  *numbers,
      const gdouble  *at,
      gdouble         loudness)
{
	/* a sound that is known is found some 10 dB below the din */
	const gdouble needs = MAX (numbers[SPECIES_HEARING], find_din (c) - 10.0) + (c->action == LRG_LIFE_ACTION_SLEEP && c->busy ? 20.0 : 0.0);
	gdouble       eyes[3];
	gdouble       far;
	gdouble       level;

	get_eyes (c, numbers, eyes);
	far = MAX (life_far (eyes, at), 1.0);
	/* before the logarithm, which is dearer */
	if (loudness - far * AIR <= needs)
		return 0.0;
	level = loudness - 8.685889638065035 * lrg_det_log (far) - far * AIR;
	if (level <= needs)
		return 0.0;
	if (_lrg_life_is_between (self, eyes, at))
		level -= WALL;
	return level > needs ? CLAMP ((level - needs) / 20.0, 0.05, 0.9) : 0.0;
}

/* ==========================================================================
 * All of them
 * ========================================================================== */

static void
sniff (LrgLife       *self,
       Creature      *c,
       const gdouble *numbers)
{
	const gdouble nose[3] = { c->at[0], c->at[1] + 0.5 * numbers[SPECIES_HEIGHT], c->at[2] };
	guint         kind;

	if (!(numbers[SPECIES_NOSE] > 0.0))
		return;
	for (kind = 1; kind <= self->kinds->len; kind++)
	{
		const Bond   *bond = _lrg_life_get_bond (self, c->species, kind);
		LrgScentTrace trace;
		gdouble       at[3];
		gdouble       sure;
		gdouble       guess;
		guint         k;

		if (!(_lrg_life_get_dread (self, c, kind, 0) > 0.0 || bond->eats) || !lrg_scent_field_smell (self->scent, kind, c->id, nose, 0.5 * numbers[SPECIES_HEIGHT], &trace) ||
		    !(trace.strength > numbers[SPECIES_NOSE]))
			continue;
		/* ten times what it needs is as sure as a nose gets; how far off it is, it can
		 * only guess by that */
		sure = CLAMP (0.15 + 0.5 * lrg_det_log (trace.strength / numbers[SPECIES_NOSE]) / 2.302585092994046, 0.0, 0.65);
		guess = CLAMP (120.0 * (1.0 - sure), 20.0, 120.0);
		for (k = 0; k < 3; k++)
			at[k] = c->at[k] + trace.toward[k] * guess;
		/* one that it sees is not another one that it smells */
		for (k = 0; k < c->n_percepts; k++)
			if (c->percepts[k].kind == kind && c->percepts[k].who == trace.source && c->percepts[k].fresh != 0)
				break;
		if (k < c->n_percepts)
		{
			c->percepts[k].how |= LRG_LIFE_SENSE_SMELL;
			c->percepts[k].fresh |= LRG_LIFE_SENSE_SMELL;
			continue;
		}
		_lrg_life_perceive (self, c, kind, trace.source, LRG_LIFE_SENSE_SMELL, at, sure);
	}
}

/* One of its own that runs away has a reason. */
void
_lrg_life_take_fright (LrgLife        *self,
                       Creature       *c,
                       const Creature *other)
{
	const LifePercept *most = NULL;
	guint              i;

	for (i = 0; i < other->n_percepts; i++)
		if (most == NULL || other->percepts[i].fear > most->fear)
			most = &other->percepts[i];
	if (most == NULL || !(most->fear > 0.0))
		return;
	for (i = 0; i < c->n_percepts; i++)
		if (c->percepts[i].kind == most->kind && c->percepts[i].who == most->who && c->percepts[i].certainty >= 0.8 * most->certainty)
			return;
	_lrg_life_perceive (self, c, most->kind, most->who, LRG_LIFE_SENSE_WORD, most->at, 0.8 * most->certainty);
}

void
_lrg_life_notice (LrgLife  *self,
                  Creature *c,
                  gdouble   dt)
{
	const gdouble *numbers = LIFE_NUMBERS (self, c);
	/* a hundred times as loud as a walk is still heard no further */
	const gdouble  most = MAX (numbers[SPECIES_SIGHT] * 10.0, 100.0);
	g_autofree gboolean *minds = g_new (gboolean, self->species->len);
	guint          i;

	forget (self, c, dt);
	/* which species it cares for at all; of most of those around it does not */
	for (i = 0; i < self->species->len; i++)
	{
		const guint kind = g_array_index (self->species, Kind, i).kind;

		minds[i] = _lrg_life_get_dread (self, c, kind, 0) > 0.0 || _lrg_life_get_bond (self, c->species, kind)->eats;
	}
	for (i = 0; i < self->creatures->len; i++)
	{
		const Creature *other = LIFE_CREATURE (self, i);
		const gdouble   x = other->at[0] - c->at[0];
		const gdouble   z = other->at[2] - c->at[2];
		const gdouble  *is;
		guint           kind;
		gdouble         speed;
		gdouble         sure;
		gdouble         mid[3];

		if (other == c || !other->alive || x * x + z * z > most * most)
			continue;
		/* who is nothing to it is not looked at, but for its like */
		if (!minds[other->species] && (other->species != c->species || x * x + z * z > 60.0 * 60.0) && _lrg_life_get_opinion (c, other->id) == 0.0)
			continue;
		kind = g_array_index (self->species, Kind, other->species).kind;
		is = LIFE_NUMBERS (self, other);
		speed = sqrt (other->velocity[0] * other->velocity[0] + other->velocity[2] * other->velocity[2]);
		mid[0] = other->at[0];
		mid[1] = other->at[1] + 0.7 * is[SPECIES_HEIGHT];
		mid[2] = other->at[2];
		sure = see (self, c, numbers, mid, is[SPECIES_LENGTH], speed, other->action == LRG_LIFE_ACTION_HIDE && other->busy ? LOW : 1.0);
		if (sure > 0.0)
		{
			_lrg_life_perceive (self, c, kind, other->id, LRG_LIFE_SENSE_SIGHT, mid, sure);
			if (other->species == c->species && other->action == LRG_LIFE_ACTION_FLEE)
				_lrg_life_take_fright (self, c, other);
		}
		else if (speed > 0.05 && other->species != c->species)
		{
			sure = hear (self, c, numbers, mid,
			             is[SPECIES_LOUD] + 8.685889638065035 * lrg_det_log (MAX (speed, 0.05) / MAX (is[SPECIES_WALK], 0.05)));
			_lrg_life_perceive (self, c, kind, other->id, LRG_LIFE_SENSE_HEARING, mid, sure);
		}
	}
	for (i = 0; i < self->things->len; i++)
	{
		const Thing *thing = LIFE_THING (self, i);
		gdouble      sure;

		if (!(_lrg_life_get_dread (self, c, thing->kind, thing->id) > 0.0) && _lrg_life_get_opinion (c, thing->id) == 0.0 && !_lrg_life_get_bond (self, c->species, thing->kind)->eats)
			continue;
		sure = see (self, c, numbers, thing->at, thing->size, 1.0, 1.0);
		_lrg_life_perceive (self, c, thing->kind, thing->id, LRG_LIFE_SENSE_SIGHT, thing->at, sure);
		if (!(sure > 0.0) && thing->loudness > 0.0)
			_lrg_life_perceive (self, c, thing->kind, thing->id, LRG_LIFE_SENSE_HEARING, thing->at, hear (self, c, numbers, thing->at, thing->loudness));
	}
	/* noses are asked every other time: scent does not come and go so fast */
	if (c->thoughts % 2 == 0)
		sniff (self, c, numbers);
}

void
_lrg_life_notice_moment (LrgLife      *self,
                         Creature     *c,
                         const Moment *moment)
{
	const gdouble *numbers = LIFE_NUMBERS (self, c);
	gdouble        sure;

	if (moment->who == c->id && moment->who != 0)
		return;
	if (moment->size > 0.0)
	{
		sure = see (self, c, numbers, moment->at, moment->size, 1.0, 1.0);
		_lrg_life_perceive (self, c, moment->kind, moment->who, LRG_LIFE_SENSE_SIGHT, moment->at, sure);
	}
	else
	{
		sure = hear (self, c, numbers, moment->at, moment->loudness);
		_lrg_life_perceive (self, c, moment->kind, moment->who, LRG_LIFE_SENSE_HEARING, moment->at, sure);
	}
}
