/* lrg-life-memory.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a creature remembers: sixteen things that were somewhere, and what it thinks of eight
 * others.  Both fade.  News goes from one to the next only where two of a kind that talks
 * meet, and each time it is worth less, so a rumour dies out after five.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-life-private.h"

#define SAME     30.0      /* m: two memories of a kind that near are of one thing */
#define FADED    0.05      /* so weak a memory is gone */
#define INDIFF   0.02      /* the same of an opinion */
#define LASTS    4.0       /* so much longer it knows what it thinks of somebody */
#define HEARSAY  0.7       /* what is left of a memory that is told */
#define TELLS    0.2       /* a weaker one is not told */
#define GOSSIP   0.3       /* what is left of an opinion that is told */
#define FAMILIAR 0.02      /* what an hour together does for an opinion, */
#define FRIENDLY 0.6       /* up to there */
#define WARY     0.6       /* how much a grudge adds to fear */
/* all of them guesses that look right in play */

/* ==========================================================================
 * Things
 * ========================================================================== */

static LifeMemory *
find_memory (Creature      *c,
             guint          kind,
             guint          who,
             guint          place,
             const gdouble *at)
{
	guint i;

	for (i = 0; i < c->n_memories; i++)
	{
		LifeMemory *m = &c->memories[i];

		if (m->kind != kind || m->who != who || m->place != place)
			continue;
		if (who != 0 || place != 0 || life_far (m->at, at) < SAME)
			return m;
	}
	return NULL;
}

/* Returns whether it is new to it, or worth more than what it knew. */
static gboolean
keep (Creature         *c,
      const LifeMemory *memory)
{
	LifeMemory *slot = find_memory (c, memory->kind, memory->who, memory->place, memory->at);
	guint       i;

	if (slot != NULL)
	{
		if (memory->strength < slot->strength)
			return FALSE;
	}
	else if (c->n_memories < LIFE_MEMORIES)
		slot = &c->memories[c->n_memories++];
	else
	{
		slot = &c->memories[0];
		for (i = 1; i < LIFE_MEMORIES; i++)
			if (c->memories[i].strength < slot->strength)
				slot = &c->memories[i];
		if (slot->strength >= memory->strength)
			return FALSE;
	}
	*slot = *memory;
	return TRUE;
}

void
_lrg_life_remember (LrgLife       *self,
                    Creature      *c,
                    guint          kind,
                    guint          who,
                    guint          place,
                    const gdouble *at,
                    gdouble        strength)
{
	LifeMemory now;

	if (!(LIFE_NUMBERS (self, c)[SPECIES_REMEMBERS] > 0.0) || !(strength > FADED))
		return;
	memset (&now, 0, sizeof now);
	now.kind = kind;
	now.who = who;
	now.place = place;
	memcpy (now.at, at, sizeof now.at);
	now.strength = MIN (strength, 1.0);
	(void) keep (c, &now);
}

gboolean
_lrg_life_knows_place (const Creature *c,
                       guint           place)
{
	guint i;

	for (i = 0; i < c->n_memories; i++)
		if (c->memories[i].place == place)
			return TRUE;
	return FALSE;
}

gdouble
_lrg_life_get_misgiving (LrgLife        *self,
                         const Creature *c,
                         const gdouble  *at)
{
	gdouble most = 0.0;
	guint   i;

	for (i = 0; i < c->n_memories; i++)
	{
		const LifeMemory *m = &c->memories[i];

		if (m->place == 0 && life_far (m->at, at) < 2.0 * SAME)
			most = MAX (most, m->strength * _lrg_life_get_dread (self, c, m->kind, m->who));
	}
	return most;
}

/* ==========================================================================
 * The others
 * ========================================================================== */

gdouble
_lrg_life_get_opinion (const Creature *c,
                       guint           who)
{
	guint i;

	for (i = 0; who != 0 && i < c->n_ties; i++)
		if (c->ties[i].who == who)
			return c->ties[i].opinion;
	return 0.0;
}

static void
set_opinion (Creature *c,
             guint     who,
             gdouble   opinion)
{
	LifeTie *slot = NULL;
	guint    i;

	opinion = CLAMP (opinion, -1.0, 1.0);
	for (i = 0; i < c->n_ties && slot == NULL; i++)
		if (c->ties[i].who == who)
			slot = &c->ties[i];
	if (slot == NULL && c->n_ties < LIFE_TIES)
		slot = &c->ties[c->n_ties++];
	else if (slot == NULL)
	{
		/* whoever it cares least about it forgets */
		slot = &c->ties[0];
		for (i = 1; i < LIFE_TIES; i++)
			if (fabs (c->ties[i].opinion) < fabs (slot->opinion))
				slot = &c->ties[i];
		if (fabs (slot->opinion) >= fabs (opinion))
			return;
	}
	slot->who = who;
	slot->opinion = opinion;
}

void
_lrg_life_change_opinion (LrgLife  *self,
                          Creature *c,
                          guint     who,
                          gdouble   by)
{
	if (who == 0 || who == c->id || !(LIFE_NUMBERS (self, c)[SPECIES_REMEMBERS] > 0.0))
		return;
	set_opinion (c, who, _lrg_life_get_opinion (c, who) + by);
}

gdouble
_lrg_life_mix_fear (LrgLife        *self,
                    const Creature *c,
                    guint           who,
                    gdouble         fear)
{
	const gdouble opinion = _lrg_life_get_opinion (c, who);

	if (opinion > 0.0)
		return fear * (1.0 - opinion);
	/* one that can bite is not made shy by a grudge */
	return LIFE_NUMBERS (self, c)[SPECIES_BITE] > 0.0 ? fear : fear - (1.0 - fear) * opinion * WARY;
}

void
_lrg_life_forget_who (Creature *c,
                      guint     who)
{
	guint n = 0;
	guint i;

	for (i = 0; i < c->n_ties; i++)
		if (c->ties[i].who != who)
			c->ties[n++] = c->ties[i];
	c->n_ties = n;
	/* what happened there it still knows */
	for (i = 0; i < c->n_memories; i++)
		if (c->memories[i].who == who)
			c->memories[i].who = 0;
}

void
_lrg_life_forget_place (Creature *c,
                        guint     place)
{
	guint n = 0;
	guint i;

	for (i = 0; i < c->n_memories; i++)
		if (c->memories[i].place != place)
			c->memories[n++] = c->memories[i];
	c->n_memories = n;
}

/* ==========================================================================
 * Each thought
 * ========================================================================== */

void
_lrg_life_fade (LrgLife  *self,
                Creature *c,
                gdouble   hours)
{
	const gdouble days = LIFE_NUMBERS (self, c)[SPECIES_REMEMBERS];
	const gdouble by = days > 0.0 ? lrg_det_exp (-0.6931471805599453 * hours / (24.0 * days)) : 0.0;
	const gdouble slowly = days > 0.0 ? lrg_det_exp (-0.6931471805599453 * hours / (24.0 * days * LASTS)) : 0.0;
	guint         n = 0;
	guint         i;

	for (i = 0; i < c->n_memories; i++)
	{
		LifeMemory m = c->memories[i];

		m.strength *= by;
		m.age += hours;
		if (m.strength > FADED)
			c->memories[n++] = m;
	}
	c->n_memories = n;
	for (i = 0, n = 0; i < c->n_ties; i++)
	{
		LifeTie t = c->ties[i];

		t.opinion *= slowly;
		if (fabs (t.opinion) > INDIFF)
			c->ties[n++] = t;
	}
	c->n_ties = n;
}

/* Finds out by itself what is there: one that does not know the land. */
static void
see_places (LrgLife  *self,
            Creature *c)
{
	const gdouble *numbers = LIFE_NUMBERS (self, c);
	const gdouble  eyes[3] = { c->at[0], c->at[1] + numbers[SPECIES_HEIGHT], c->at[2] };
	guint          i;

	for (i = 0; i < self->places->len; i++)
	{
		const Place  *place = LIFE_PLACE (self, i);
		const gdouble there[3] = { place->at[0], place->at[1] + 1.0, place->at[2] };

		if (place->carcass || !(life_far (eyes, there) - place->radius < 0.3 * numbers[SPECIES_SIGHT]) || _lrg_life_is_between (self, eyes, there))
			continue;
		_lrg_life_remember (self, c, place->kind, 0, place->id, place->at, 0.7);
	}
}

static void
talk (LrgLife        *self,
      const Creature *c,
      Creature       *to)
{
	guint i;

	for (i = 0; i < c->n_memories; i++)
	{
		LifeMemory        now = c->memories[i];
		const LifeMemory *had = find_memory (to, now.kind, now.who, now.place, now.at);

		/* not to somebody what it is about */
		if (now.strength < TELLS || now.who == to->id)
			continue;
		now.strength *= HEARSAY;
		now.told = TRUE;
		/* the two think at different moments, and one has faded a little more */
		if (had != NULL && had->strength >= 0.9 * now.strength)
			continue;
		if (!(LIFE_NUMBERS (self, to)[SPECIES_REMEMBERS] > 0.0) || !keep (to, &now))
			continue;
		_lrg_life_tell (self, NEWS_TOLD, to->id, c->id, 0.0, now.kind);
	}
	for (i = 0; i < c->n_ties; i++)
	{
		const LifeTie *t = &c->ties[i];
		const gdouble  heard = GOSSIP * t->opinion;

		/* it takes over what others think only of whom it does not know better itself */
		if (t->who != to->id && fabs (heard) > INDIFF && fabs (_lrg_life_get_opinion (to, t->who)) < fabs (heard) && LIFE_NUMBERS (self, to)[SPECIES_REMEMBERS] > 0.0)
			set_opinion (to, t->who, heard);
	}
}

static gboolean
listens (const Creature *c)
{
	return c->alive && !(c->action == LRG_LIFE_ACTION_SLEEP && c->busy) && c->action != LRG_LIFE_ACTION_FLEE && c->action != LRG_LIFE_ACTION_HIDE;
}

static void
meet (LrgLife  *self,
      Creature *c,
      gdouble   hours)
{
	const gdouble near = LIFE_NUMBERS (self, c)[SPECIES_TALKS];
	guint         i;

	if (!(near > 0.0) || !listens (c))
		return;
	for (i = 0; i < self->creatures->len; i++)
	{
		Creature *other = LIFE_CREATURE (self, i);
		gdouble   had;

		if (other == c || other->species != c->species || !listens (other) || life_far (other->at, c->at) > near)
			continue;
		had = _lrg_life_get_opinion (c, other->id);
		/* one it cannot stand does not grow on it, and hears nothing from it */
		if (had < -GOSSIP)
			continue;
		if (had < FRIENDLY)
			_lrg_life_change_opinion (self, c, other->id, MIN (FAMILIAR * hours + (had == 0.0 ? 1.5 * INDIFF : 0.0), FRIENDLY - had));
		talk (self, c, other);
	}
}

void
_lrg_life_recall (LrgLife  *self,
                  Creature *c,
                  gdouble   hours)
{
	const LifePercept *most = NULL;
	guint              i;

	_lrg_life_fade (self, c, hours);
	for (i = 0; i < c->n_percepts; i++)
		if (most == NULL || c->percepts[i].fear > most->fear)
			most = &c->percepts[i];
	/* where it was frightened */
	if (most != NULL && most->fear >= LIFE_ALARMED && most->age == 0.0)
		_lrg_life_remember (self, c, most->kind, most->who, 0, most->at, most->fear);
	/* where it was good */
	if (c->busy && c->place != 0)
	{
		const Place *place = _lrg_life_find_place (self, c->place);

		if (place != NULL && !place->carcass)
			_lrg_life_remember (self, c, place->kind, 0, place->id, place->at, 1.0);
	}
	if (LIFE_NUMBERS (self, c)[SPECIES_KNOWS] < 0.5 && c->thoughts % 4 == 0 && !(c->action == LRG_LIFE_ACTION_SLEEP && c->busy))
		see_places (self, c);
	meet (self, c, hours);
}

/* ==========================================================================
 * For games
 * ========================================================================== */

/* The places of @n strengths, the strongest first, then as they came. */
static void
sort_by_strength (const gdouble *strengths,
                  guint          n,
                  guint         *order)
{
	guint i;
	guint k;

	for (i = 0; i < n; i++)
	{
		for (k = i; k > 0 && strengths[order[k - 1]] < strengths[i]; k--)
			order[k] = order[k - 1];
		order[k] = i;
	}
}

guint
lrg_life_get_memories (LrgLife       *self,
                       guint          id,
                       LrgLifeMemory *out,
                       guint          most)
{
	const Creature *c;
	gdouble         strengths[LIFE_MEMORIES] = { 0.0 };
	guint           order[LIFE_MEMORIES];
	guint           i;

	g_return_val_if_fail (LRG_IS_LIFE (self), 0);
	g_return_val_if_fail (out != NULL || most == 0, 0);

	c = _lrg_life_find_creature (self, id);
	if (c == NULL)
		return 0;
	for (i = 0; i < c->n_memories; i++)
		strengths[i] = c->memories[i].strength;
	sort_by_strength (strengths, c->n_memories, order);
	for (i = 0; i < c->n_memories && i < most; i++)
	{
		const LifeMemory *m = &c->memories[order[i]];

		memset (&out[i], 0, sizeof out[i]);
		out[i].kind = g_ptr_array_index (self->kinds, m->kind - 1);
		out[i].who = m->who;
		out[i].place = m->place;
		memcpy (out[i].position, m->at, sizeof out[i].position);
		out[i].strength = m->strength;
		out[i].age = m->age;
		out[i].told = m->told;
	}
	return c->n_memories;
}

gboolean
lrg_life_remember (LrgLife       *self,
                   guint          id,
                   const gchar   *kind,
                   guint          who,
                   const gdouble *position,
                   gdouble        strength)
{
	Creature *c;

	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);
	g_return_val_if_fail (kind != NULL && *kind != '\0', FALSE);
	g_return_val_if_fail (position != NULL, FALSE);

	c = _lrg_life_find_creature (self, id);
	if (c == NULL || !c->alive || !(strength > FADED && strength <= 1.0) || !(LIFE_NUMBERS (self, c)[SPECIES_REMEMBERS] > 0.0) ||
	    !(fabs (position[0]) <= 1e7) || !(fabs (position[1]) <= 1e7) || !(fabs (position[2]) <= 1e7))
		return FALSE;
	_lrg_life_remember (self, c, lrg_life_find_kind (self, kind), who, 0, position, strength);
	return TRUE;
}

guint
lrg_life_get_ties (LrgLife    *self,
                   guint       id,
                   LrgLifeTie *out,
                   guint       most)
{
	const Creature *c;
	gdouble         strengths[LIFE_TIES] = { 0.0 };
	guint           order[LIFE_TIES];
	guint           i;

	g_return_val_if_fail (LRG_IS_LIFE (self), 0);
	g_return_val_if_fail (out != NULL || most == 0, 0);

	c = _lrg_life_find_creature (self, id);
	if (c == NULL)
		return 0;
	for (i = 0; i < c->n_ties; i++)
		strengths[i] = fabs (c->ties[i].opinion);
	sort_by_strength (strengths, c->n_ties, order);
	for (i = 0; i < c->n_ties && i < most; i++)
	{
		out[i].who = c->ties[order[i]].who;
		out[i].opinion = c->ties[order[i]].opinion;
	}
	return c->n_ties;
}

gdouble
lrg_life_get_opinion (LrgLife *self,
                      guint    id,
                      guint    who)
{
	const Creature *c;

	g_return_val_if_fail (LRG_IS_LIFE (self), 0.0);

	c = _lrg_life_find_creature (self, id);
	return c != NULL ? _lrg_life_get_opinion (c, who) : 0.0;
}

gboolean
lrg_life_change_opinion (LrgLife *self,
                         guint    id,
                         guint    who,
                         gdouble  by)
{
	Creature *c;

	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);

	c = _lrg_life_find_creature (self, id);
	if (c == NULL || !c->alive || who == 0 || who == id || !(fabs (by) <= 2.0) || !(LIFE_NUMBERS (self, c)[SPECIES_REMEMBERS] > 0.0))
		return FALSE;
	_lrg_life_change_opinion (self, c, who, by);
	return TRUE;
}

gboolean
lrg_life_forget (LrgLife *self,
                 guint    id)
{
	Creature *c;

	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);

	c = _lrg_life_find_creature (self, id);
	if (c == NULL)
		return FALSE;
	c->n_memories = 0;
	c->n_ties = 0;
	c->n_dreads = 0;
	return TRUE;
}
