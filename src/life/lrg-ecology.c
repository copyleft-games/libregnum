/* lrg-ecology.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * All that happens to the counted is reckoned by the day, in whole animals: a third of a
 * death is a death on one day of three, drawn by lot.  The lots are the same on every
 * machine and in every run.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-ecology.h"
#include "lrg-life-private.h"

#define STATE_VERSION  1u
#define MOST_REGIONS   4096u
#define DAY            G_GINT64_CONSTANT (86400000000)
#define SCARCE         0.1       /* share of the most of the grass at which they find half of what they need */
#define HIDES          4.0       /* prey on a square kilometre at which hunters find half of theirs */
#define ENOUGH         0.6       /* so well fed they neither starve nor recover */
#define BREEDS         0.5       /* less, and there are no young */
#define SEASON         60.0      /* days in which the young of a year are born */
#define NEXT_TO        1000.0    /* m between two regions that animals cross */
#define LEAVES         0.02      /* share that leaves in a day for a place where all is better */
#define UNSEEN         150.0     /* m from a player at which something may appear */
#define KEEPS          10.0      /* days that a dead one lies there */
/* all of them guesses that keep a valley alive; see the page */

typedef enum
{
	LOST_AGE,
	LOST_HUNGER,
	LOST_HUNTED,
	N_LOST
} Loss;

static const gchar *const losses[N_LOST] = { "age", "hunger", "hunted" };

typedef struct
{
	guint32  n;                /* all of them */
	GArray  *near;             /* guint32: those that are creatures */
	GArray  *away;             /* guint32: those with a name that are not */
	gdouble  hunger;           /* h of fasting that they are behind */
	gdouble  fed;
	gdouble  lost[N_LOST];     /* today */
	gdouble  about;            /* how many are here and around, today */
	gdouble  crowd;            /* by how many there is room for */
} Pop;

typedef struct
{
	gchar   *name;
	gchar   *food;
	gdouble  at[3];
	gdouble  radius;
	gdouble  most;
	gdouble  grows;
	guint32  place;
	gboolean near;
	GArray  *next;             /* guint32: regions to which animals cross */
	GArray **around;           /* guint32, by species: as far as the land of a herd goes */
	Pop     *pops;             /* by species */
	guint    n_pops;
} Region;

typedef struct
{
	guint32 id;
	gint64  since;
} Dead;

/* To be told at the end of the step. */
typedef struct
{
	guint32      id;           /* 0 for a change of the numbers */
	gboolean     appeared;
	gchar       *region;
	gchar       *species;
	gint         by;
	const gchar *why;
} Tale;

static void
clear_tale (gpointer data)
{
	Tale *tale = data;

	g_free (tale->region);
	g_free (tale->species);
}

static GArray *
new_tales (void)
{
	GArray *tales = g_array_new (FALSE, FALSE, sizeof (Tale));

	g_array_set_clear_func (tales, clear_tale);
	return tales;
}

struct _LrgEcology
{
	GObject    parent_instance;

	LrgLife   *life;
	GPtrArray *regions;
	GArray    *dead;
	GArray    *tales;
	gdouble    near_by;
	gdouble    far_off;
	gdouble    hunted_share;
	guint      most_near;
	gint64     last;           /* the clock when the last day was reckoned */
	guint64    draws;
	gdouble    laid_out;       /* what the neighbours were found for */
};

enum
{
	SIGNAL_APPEARED,
	SIGNAL_VANISHED,
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void lrg_ecology_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgEcology, lrg_ecology, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_ecology_stateful_init))

#define REGION(self, i) ((Region *) g_ptr_array_index ((self)->regions, (i)))
#define ID(list, i)     (g_array_index ((list), guint32, (i)))
#define KIND(self, s)   (&g_array_index ((self)->life->species, Kind, (s)))

/* ==========================================================================
 * Regions
 * ========================================================================== */

static void
clear_pops (Region *r)
{
	guint i;

	for (i = 0; i < r->n_pops; i++)
	{
		g_array_unref (r->pops[i].near);
		g_array_unref (r->pops[i].away);
		g_array_unref (r->around[i]);
	}
	g_clear_pointer (&r->pops, g_free);
	g_clear_pointer (&r->around, g_free);
	g_array_unref (r->next);
	r->n_pops = 0;
}

static void
free_region (gpointer data)
{
	Region *r = data;

	clear_pops (r);
	g_free (r->name);
	g_free (r->food);
	g_free (r);
}

/* One for each species that there is by now. */
static void
grow_pops (Region *r,
           guint   n)
{
	guint i;

	if (r->n_pops >= n)
		return;
	r->pops = g_renew (Pop, r->pops, n);
	r->around = g_renew (GArray *, r->around, n);
	for (i = r->n_pops; i < n; i++)
	{
		memset (&r->pops[i], 0, sizeof r->pops[i]);
		r->pops[i].near = g_array_new (FALSE, FALSE, sizeof (guint32));
		r->pops[i].away = g_array_new (FALSE, FALSE, sizeof (guint32));
		r->pops[i].fed = 1.0;
		r->around[i] = g_array_new (FALSE, FALSE, sizeof (guint32));
	}
	r->n_pops = n;
}

static void
grow_all (LrgEcology *self)
{
	guint i;

	for (i = 0; i < self->regions->len; i++)
		grow_pops (REGION (self, i), self->life->species->len);
}

static gint
find_region (LrgEcology  *self,
             const gchar *name)
{
	guint i;

	for (i = 0; name != NULL && i < self->regions->len; i++)
		if (strcmp (REGION (self, i)->name, name) == 0)
			return (gint) i;
	return -1;
}

static gint
find_species (LrgEcology  *self,
              const gchar *name)
{
	guint i;

	for (i = 0; name != NULL && i < self->life->species->len; i++)
		if (strcmp (lrg_species_get_name (KIND (self, i)->species), name) == 0)
			return (gint) i;
	return -1;
}

/* What is asked for by name, or an error. */
static Pop *
find_pop (LrgEcology   *self,
          const gchar  *region,
          const gchar  *species,
          guint        *out_region,
          guint        *out_species,
          GError      **error)
{
	const gint r = find_region (self, region);
	const gint s = find_species (self, species);

	if (r < 0)
	{
		g_set_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_NAME, "there is no region \"%s\"", region);
		return NULL;
	}
	if (s < 0)
	{
		g_set_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_SPECIES, "there is no species \"%s\"", species);
		return NULL;
	}
	grow_all (self);
	*out_region = (guint) r;
	*out_species = (guint) s;
	return &REGION (self, r)->pops[s];
}

static void
tell (LrgEcology  *self,
      guint        region,
      guint        species,
      gint         by,
      const gchar *why)
{
	Tale tale;

	memset (&tale, 0, sizeof tale);
	tale.region = g_strdup (REGION (self, region)->name);
	tale.species = g_strdup (lrg_species_get_name (KIND (self, species)->species));
	tale.by = by;
	tale.why = why;
	g_array_append_val (self->tales, tale);
}

static void
tell_of (LrgEcology *self,
         guint       id,
         gboolean    appeared)
{
	Tale tale;

	memset (&tale, 0, sizeof tale);
	tale.id = id;
	tale.appeared = appeared;
	g_array_append_val (self->tales, tale);
}

/* ==========================================================================
 * Near and far
 * ========================================================================== */

static gdouble
find_flat (const gdouble *a,
           const gdouble *b)
{
	const gdouble x = a[0] - b[0];
	const gdouble z = a[2] - b[2];

	return sqrt (x * x + z * z);
}

/* How far the nearest player is from there. */
static gdouble
find_eyes (LrgEcology    *self,
           const gdouble *at)
{
	const GArray *eyes = self->life->eyes;
	gdouble       least = G_MAXDOUBLE;
	guint         i;

	for (i = 0; i + 2 < eyes->len; i += 3)
		least = MIN (least, find_flat (&g_array_index (eyes, gdouble, i), at));
	return least;
}

static gdouble
draw (LrgEcology *self,
      guint       region)
{
	return _lrg_life_chance (self->life, region, self->draws++, 11);
}

/* A place in the region where nobody sees it come, if there is one. */
static void
find_corner (LrgEcology *self,
             guint       region,
             gdouble    *out)
{
	const Region *r = REGION (self, region);
	gdouble       most = -1.0;
	guint         i;

	for (i = 0; i < 8 && most < UNSEEN; i++)
	{
		const gdouble around = 2.0 * LRG_DET_PI * draw (self, region);
		const gdouble by = 0.9 * r->radius * sqrt (draw (self, region));
		const gdouble at[3] = { r->at[0] + by * lrg_det_cos (around), r->at[1], r->at[2] + by * lrg_det_sin (around) };
		const gdouble far = find_eyes (self, at);

		if (far > most)
		{
			most = far;
			memcpy (out, at, sizeof at);
		}
	}
}

static guint
count_near (LrgEcology *self)
{
	guint n = 0;
	guint i;
	guint k;

	for (i = 0; i < self->regions->len; i++)
		for (k = 0; k < REGION (self, i)->n_pops; k++)
			n += REGION (self, i)->pops[k].near->len;
	return n;
}

/* One of the counted becomes a creature there: those with a name first. */
/* It is as hungry as the counted ones are. */
static void
starve (LrgEcology *self,
        const Pop  *pop,
        guint32     id)
{
	Creature *c = _lrg_life_find_creature (self->life, id);

	if (c != NULL)
		c->unfed = MAX (c->unfed, pop->hunger);
}

static gboolean
appear (LrgEcology    *self,
        Pop           *pop,
        guint          species,
        const gdouble *at)
{
	guint32 id;

	if (pop->away->len > 0)
	{
		id = ID (pop->away, 0);
		if (!lrg_life_call_back (self->life, id, at))
			return FALSE;
		g_array_remove_index (pop->away, 0);
	}
	else
	{
		id = lrg_life_add (self->life, lrg_species_get_name (KIND (self, species)->species), NULL, at, NULL);
		if (id == 0)
			return FALSE;
	}
	starve (self, pop, id);
	g_array_append_val (pop->near, id);
	tell_of (self, id, TRUE);
	return TRUE;
}

/* All that belong to a region near a player, as many as there may be; herd by herd. */
static void
fill (LrgEcology *self,
      guint       region,
      guint      *room)
{
	Region *r = REGION (self, region);
	guint   s;

	for (s = 0; s < r->n_pops; s++)
	{
		Pop           *pop = &r->pops[s];
		const gdouble *numbers = _lrg_species_get_numbers (KIND (self, s)->species);
		const guint    herd = MAX ((guint) numbers[SPECIES_GROUP], 1);
		gdouble        corner[3] = { 0.0, 0.0, 0.0 };
		guint          k;

		for (k = 0; pop->near->len < pop->n && *room > 0; k++)
		{
			gdouble at[3];
			gdouble around;
			gdouble by;

			if (k % herd == 0)
				find_corner (self, region, corner);
			around = 2.0 * LRG_DET_PI * draw (self, region);
			by = numbers[SPECIES_SPACING] * sqrt ((gdouble) herd) * sqrt (draw (self, region));
			at[0] = corner[0] + by * lrg_det_cos (around);
			at[1] = corner[1];
			at[2] = corner[2] + by * lrg_det_sin (around);
			if (!appear (self, pop, s, at))
				return;
			(*room)--;
		}
	}
}

/* Those near a player that have died or were taken out, and those that are far again. */
static void
follow_near (LrgEcology *self,
             guint       region)
{
	Region       *r = REGION (self, region);
	const gint64  now = lrg_world_clock_get_ticks (lrg_outdoors_get_clock (self->life->outdoors));
	gdouble       least = find_eyes (self, r->at) - r->radius;
	guint         left = 0;
	guint         s;

	for (s = 0; s < r->n_pops; s++)
	{
		Pop  *pop = &r->pops[s];
		guint i;

		for (i = 0; i < pop->near->len;)
		{
			const guint32   id = ID (pop->near, i);
			const Creature *c = _lrg_life_find_creature (self->life, id);

			if (c == NULL && lrg_life_is_away (self->life, id))
			{
				/* the game has sent it off: it is counted, and does not come by itself */
				i++;
				continue;
			}
			if (c == NULL || !c->alive)
			{
				if (c != NULL)
				{
					Dead dead = { 0, 0 };

					dead.id = id;
					dead.since = now;
					g_array_append_val (self->dead, dead);
				}
				g_array_remove_index (pop->near, i);
				pop->n--;
				/* who was taken leaves no body behind */
				if (c == NULL)
					tell_of (self, id, FALSE);
				tell (self, region, s, -1, c != NULL ? "killed" : "taken");
				continue;
			}
			if (least > self->far_off && find_eyes (self, c->at) > self->far_off)
			{
				if (c->name != NULL && lrg_life_send_away (self->life, id))
					g_array_append_val (pop->away, id);
				else
					lrg_life_remove (self->life, id);
				g_array_remove_index (pop->near, i);
				tell_of (self, id, FALSE);
				continue;
			}
			left++;
			i++;
		}
	}
	if (least > self->far_off && left == 0)
		r->near = FALSE;
}

/* Creatures that have walked into another region belong there. */
static void
settle (LrgEcology *self)
{
	guint i;
	guint s;
	guint k;
	guint to;

	for (i = 0; i < self->regions->len; i++)
		for (s = 0; REGION (self, i)->near && s < REGION (self, i)->n_pops; s++)
		{
			Region *r = REGION (self, i);
			Pop    *pop = &r->pops[s];

			for (k = 0; k < pop->near->len;)
			{
				const guint32   id = ID (pop->near, k);
				const Creature *c = _lrg_life_find_creature (self->life, id);

				if (c == NULL || !c->alive || find_flat (c->at, r->at) < 1.1 * r->radius)
				{
					k++;
					continue;
				}
				for (to = 0; to < self->regions->len; to++)
					if (to != i && find_flat (c->at, REGION (self, to)->at) < REGION (self, to)->radius)
						break;
				if (to == self->regions->len || REGION (self, to)->pops[s].n >= LRG_ECOLOGY_MOST)
				{
					k++;
					continue;
				}
				g_array_remove_index (pop->near, k);
				pop->n--;
				REGION (self, to)->pops[s].n++;
				g_array_append_val (REGION (self, to)->pops[s].near, id);
				REGION (self, to)->near = TRUE;
				tell (self, i, s, -1, "moved");
				tell (self, to, s, 1, "moved");
			}
		}
}

/* The dead lie there for some days, or until nobody is near. */
static void
clear_dead (LrgEcology *self)
{
	const gint64 now = lrg_world_clock_get_ticks (lrg_outdoors_get_clock (self->life->outdoors));
	guint        i;

	for (i = 0; i < self->dead->len;)
	{
		const Dead      one = g_array_index (self->dead, Dead, i);
		const Creature *c = _lrg_life_find_creature (self->life, one.id);

		if (c != NULL && (gdouble) (now - one.since) < KEEPS * (gdouble) DAY && find_eyes (self, c->at) <= self->far_off)
		{
			i++;
			continue;
		}
		g_array_remove_index (self->dead, i);
		if (c == NULL)
			continue;
		lrg_life_remove (self->life, one.id);
		tell_of (self, one.id, FALSE);
	}
}

/* ==========================================================================
 * A day
 * ========================================================================== */

static gdouble
find_area (const Region *r)
{
	/* km2 */
	return LRG_DET_PI * r->radius * r->radius * 1e-6;
}

static gboolean
eats_kind (LrgEcology *self,
           guint       species,
           guint       kind)
{
	return _lrg_life_get_bond (self->life, species, kind)->eats;
}

/* How much of what it needs it finds of what grows there, and of prey. */
static gdouble
find_grass (LrgEcology *self,
            Region     *r,
            guint       s)
{
	const Place *place = _lrg_life_find_place (self->life, r->place);

	if (place == NULL || !(place->amount > 0.0) || !eats_kind (self, s, place->kind))
		return 0.0;
	return place->amount / (place->amount + SCARCE * r->most);
}

static gdouble
find_prey (LrgEcology *self,
           Region     *r,
           guint       s,
           gdouble    *out_meat)
{
	const gdouble area = find_area (r);
	gdouble       meat = 0.0;
	gdouble       n = 0.0;
	gboolean      hunts = FALSE;
	guint         t;

	for (t = 0; t < r->n_pops; t++)
		if (t != s && eats_kind (self, s, KIND (self, t)->kind))
		{
			hunts = TRUE;
			n += r->pops[t].n;
			meat += r->pops[t].n * LIFE_EDIBLE * _lrg_species_get_numbers (KIND (self, t)->species)[SPECIES_MASS];
		}
	*out_meat = meat;
	if (!hunts)
		return 0.0;
	n /= area;
	return 1.0 - self->hunted_share + self->hunted_share * n * n / (n * n + HIDES * HIDES);
}

static gdouble
find_fed (LrgEcology *self,
          Region     *r,
          guint       s)
{
	const gchar *const *food = lrg_species_get_food (KIND (self, s)->species);
	gdouble             meat;

	/* one of which nobody has said what it eats looks after itself */
	if (food == NULL || food[0] == NULL)
		return 1.0;
	return MAX (find_grass (self, r, s), find_prey (self, r, s, &meat));
}

static void
list_within (LrgEcology *self,
             guint       region,
             gdouble     reach,
             GArray     *out)
{
	const Region *r = REGION (self, region);
	guint         k;

	g_array_set_size (out, 0);
	for (k = 0; k < self->regions->len; k++)
		if (find_flat (r->at, REGION (self, k)->at) - r->radius - REGION (self, k)->radius <= reach)
			g_array_append_val (out, k);
}

/* Who is whose neighbour, when anything has changed. */
static void
lay_out (LrgEcology *self)
{
	gdouble now = self->regions->len;
	guint   i;
	guint   s;

	for (s = 0; s < self->life->species->len; s++)
	{
		const gdouble *numbers = _lrg_species_get_numbers (KIND (self, s)->species);

		now = 1.618 * now + numbers[SPECIES_GROUP] + 31.0 * numbers[SPECIES_ROOM];
	}
	if (now == self->laid_out)
		return;
	self->laid_out = now;
	for (i = 0; i < self->regions->len; i++)
	{
		list_within (self, i, NEXT_TO, REGION (self, i)->next);
		/* around is as far as the land of one herd goes: that of a pack is large */
		for (s = 0; s < REGION (self, i)->n_pops; s++)
		{
			const gdouble *numbers = _lrg_species_get_numbers (KIND (self, s)->species);

			list_within (self, i, NEXT_TO + 1000.0 * sqrt (numbers[SPECIES_GROUP] * numbers[SPECIES_ROOM] / LRG_DET_PI), REGION (self, i)->around[s]);
		}
	}
}

/* How many of a species there are around a region, and what share that is of those there is
 * room for. */
static void
count_around (LrgEcology *self)
{
	guint i;
	guint k;
	guint s;

	for (i = 0; i < self->regions->len; i++)
	{
		Region *r = REGION (self, i);

		for (s = 0; s < r->n_pops; s++)
		{
			gdouble area = 0.0;
			gdouble n = 0.0;

			for (k = 0; k < r->around[s]->len; k++)
			{
				const Region *other = REGION (self, ID (r->around[s], k));

				area += find_area (other);
				n += other->pops[s].n;
			}
			r->pops[s].about = n;
			r->pops[s].crowd = n * _lrg_species_get_numbers (KIND (self, s)->species)[SPECIES_ROOM] / area;
		}
	}
}

/* So many whole ones that it is @x on the average of many days. */
static guint
find_whole (LrgEcology *self,
            guint       region,
            gdouble     x)
{
	const gdouble whole = floor (MIN (x, LRG_ECOLOGY_MOST));

	return (guint) whole + (x > whole && draw (self, region) < x - whole ? 1 : 0);
}

static void
eat (LrgEcology *self,
     Region     *r)
{
	guint s;
	guint t;

	for (s = 0; s < r->n_pops; s++)
	{
		Pop           *pop = &r->pops[s];
		const gdouble *numbers = _lrg_species_get_numbers (KIND (self, s)->species);
		const gdouble  needs = pop->n * numbers[SPECIES_RATION];
		gdouble        grass;
		gdouble        prey;
		gdouble        meat;

		pop->fed = find_fed (self, r, s);
		if (pop->n == 0)
			continue;
		grass = find_grass (self, r, s);
		prey = find_prey (self, r, s, &meat);
		if (grass >= prey)
		{
			Place *place = _lrg_life_find_place (self->life, r->place);

			if (place != NULL && grass > 0.0)
				place->amount = MAX (place->amount - grass * needs, 0.0);
		}
		else if (meat > 0.0)
		{
			const gdouble takes = needs * (prey - (1.0 - self->hunted_share));

			for (t = 0; t < r->n_pops; t++)
				if (t != s && eats_kind (self, s, KIND (self, t)->kind))
					r->pops[t].lost[LOST_HUNTED] += takes / meat * r->pops[t].n;
		}
	}
}

/* One less.  Those without a name go first, one with a name last. */
static void
lose (LrgEcology *self,
      guint       region,
      guint       s,
      Loss        why)
{
	Pop  *pop = &REGION (self, region)->pops[s];
	guint i;

	if (pop->near->len + pop->away->len < pop->n)
	{
		pop->n--;
		tell (self, region, s, -1, losses[why]);
		return;
	}
	/* it dies where it is, and follow_near() counts it; one that lies there already, or that
	 * the game has sent off, is not the one */
	for (i = 0; i < pop->near->len; i++)
	{
		Creature *c = _lrg_life_find_creature (self->life, ID (pop->near, i));

		if (c == NULL || !c->alive)
			continue;
		_lrg_life_lose_health (self->life, c, 2.0, lrg_life_find_kind (self->life, losses[why]), 0, NULL);
		return;
	}
	if (pop->away->len == 0)
		return;
	lrg_life_remove (self->life, ID (pop->away, 0));
	g_array_remove_index (pop->away, 0);
	pop->n--;
	tell (self, region, s, -1, losses[why]);
}

/* What those near have gone without on the average, in hours. */
static gdouble
find_hunger (LrgEcology *self,
             const Pop  *pop,
             gdouble     most)
{
	gdouble sum = 0.0;
	guint   n = 0;
	guint   i;

	for (i = 0; i < pop->near->len; i++)
	{
		const Creature *c = _lrg_life_find_creature (self->life, ID (pop->near, i));

		if (c == NULL || !c->alive)
			continue;
		sum += MIN (c->unfed, most);
		n++;
	}
	return n > 0 ? sum / n : pop->hunger;
}

static void
live (LrgEcology *self,
      guint       region,
      guint       s,
      gdouble     year_share,
      gdouble     days_in_year)
{
	Region        *r = REGION (self, region);
	Pop           *pop = &r->pops[s];
	const gdouble *numbers = _lrg_species_get_numbers (KIND (self, s)->species);
	gdouble        off = fabs (year_share - numbers[SPECIES_BIRTH]);
	gdouble        born = 0.0;
	guint          i;

	if (pop->n == 0)
	{
		pop->hunger = 0.0;
		return;
	}
	pop->lost[LOST_AGE] += pop->n / (numbers[SPECIES_LIVES] * days_in_year);
	/* creatures are hungry themselves, and the others of their herd as they are */
	if (r->near)
		pop->hunger = find_hunger (self, pop, numbers[SPECIES_STARVES]);
	else
	{
		const gdouble starves = numbers[SPECIES_STARVES];

		if (pop->fed < ENOUGH)
			pop->hunger = MIN (pop->hunger + 24.0 * (1.0 - pop->fed / ENOUGH), starves);
		else
			pop->hunger = MAX (pop->hunger - 96.0 * (pop->fed - ENOUGH) / (1.0 - ENOUGH), 0.0);
		/* the weak go first, and the last when that is over that one can do without */
		if (pop->hunger >= starves)
			pop->lost[LOST_HUNGER] += pop->n;
		else if (pop->hunger > 0.5 * starves)
			pop->lost[LOST_HUNGER] += pop->n * 24.0 / (0.5 * starves) * 2.0 * (pop->hunger / starves - 0.5);
	}
	/* two at least, enough to eat, and the season */
	off = MIN (off, 1.0 - off) * days_in_year;
	if (pop->about >= 2.0 && pop->fed > BREEDS && off < 0.5 * SEASON)
		born = pop->n * 0.5 * MAX (1.0 - numbers[SPECIES_ADULT] / numbers[SPECIES_LIVES], 0.0) * numbers[SPECIES_YOUNG] * (pop->fed - BREEDS) / (1.0 - BREEDS) *
		             MAX (1.0 - pop->crowd, 0.0) / SEASON;
	for (i = find_whole (self, region, born); i > 0 && pop->n < LRG_ECOLOGY_MOST; i--)
	{
		const Creature *mother = pop->near->len > 0 ? _lrg_life_find_creature (self->life, ID (pop->near, self->draws % pop->near->len)) : NULL;

		pop->n++;
		tell (self, region, s, 1, "born");
		if (mother != NULL && mother->alive && count_near (self) < self->most_near)
		{
			/* those with a name that are away are not its young */
			const gdouble at[3] = { mother->at[0] + 0.5, mother->at[1], mother->at[2] + 0.5 };
			const guint32 id = lrg_life_add (self->life, lrg_species_get_name (KIND (self, s)->species), NULL, at, NULL);

			if (id != 0)
			{
				g_array_append_val (pop->near, id);
				tell_of (self, id, TRUE);
			}
		}
	}
	for (i = 0; i < N_LOST; i++)
	{
		guint k;

		for (k = find_whole (self, region, pop->lost[i]); k > 0 && pop->n > 0; k--)
			lose (self, region, s, (Loss) i);
		pop->lost[i] = 0.0;
	}
}

/* Some go where it is better, or where there are others of their kind. */
static void
move_on (LrgEcology *self,
         guint       region,
         guint       s)
{
	Region *r = REGION (self, region);
	Pop    *pop = &r->pops[s];
	Pop    *to;
	gdouble room = _lrg_species_get_numbers (KIND (self, s)->species)[SPECIES_ROOM];
	gdouble most = 0.0;
	guint   best = 0;
	guint   n;
	guint   i;

	if (r->near || pop->n == 0)
		return;
	for (i = 0; i < r->next->len; i++)
	{
		Region *other = REGION (self, ID (r->next, i));
		gdouble better;

		if (other == r)
			continue;
		better = find_fed (self, other, s) - pop->fed +
		         0.5 * CLAMP (room * (pop->n / find_area (r) - (other->pops[s].n + 1.0) / find_area (other)), -1.0, 1.0);
		/* one that has nobody all around goes and looks for others, here and there */
		if (pop->about < 2.0 && other->pops[s].fed > 0.0)
			better = 1.0 + draw (self, region);
		if (better > most)
		{
			most = better;
			best = ID (r->next, i);
		}
	}
	if (!(most > 0.05))
		return;
	to = &REGION (self, best)->pops[s];
	/* one that the game has sent off from here stays one of here */
	n = MIN (MIN (find_whole (self, region, LEAVES * most * pop->n), pop->n - MIN (pop->near->len, pop->n)), LRG_ECOLOGY_MOST - to->n);
	if (n == 0)
		return;
	/* nobody founds a herd alone */
	if (to->n == 0 && n == 1 && pop->n >= 4 + pop->near->len)
		n = 2;
	to->hunger = (to->hunger * to->n + pop->hunger * n) / (to->n + n);
	for (i = 0; i < n; i++)
	{
		/* here none is near, so one that is not nameless is away */
		if (pop->away->len + pop->near->len >= pop->n)
		{
			g_array_append_val (to->away, ID (pop->away, 0));
			g_array_remove_index (pop->away, 0);
		}
		pop->n--;
		to->n++;
	}
	tell (self, region, s, -(gint) n, "moved");
	tell (self, best, s, (gint) n, "moved");
}

static void
pass_day (LrgEcology *self,
          gdouble     year_share,
          gdouble     days_in_year)
{
	guint i;
	guint s;

	settle (self);
	lay_out (self);
	count_around (self);
	for (i = 0; i < self->regions->len; i++)
	{
		Region *r = REGION (self, i);
		Place  *place = _lrg_life_find_place (self->life, r->place);

		if (place != NULL)
			place->amount = MIN (place->amount + r->grows, r->most);
		if (r->near)
			for (s = 0; s < r->n_pops; s++)
				r->pops[s].fed = find_fed (self, r, s);
		else
			eat (self, r);
		for (s = 0; s < r->n_pops; s++)
			live (self, i, s, year_share, days_in_year);
	}
	for (i = 0; i < self->regions->len; i++)
		for (s = 0; s < REGION (self, i)->n_pops; s++)
			move_on (self, i, s);
}

static void
tell_all (LrgEcology *self)
{
	g_autoptr(GArray) tales = g_steal_pointer (&self->tales);
	guint             i;

	self->tales = new_tales ();
	for (i = 0; i < tales->len; i++)
	{
		const Tale *tale = &g_array_index (tales, Tale, i);

		if (tale->id != 0)
			g_signal_emit (self, signals[tale->appeared ? SIGNAL_APPEARED : SIGNAL_VANISHED], 0, tale->id);
		else
			g_signal_emit (self, signals[SIGNAL_CHANGED], 0, tale->region, tale->species, tale->by, tale->why);
	}
}

static gboolean
has_near (const Region *r)
{
	guint s;

	for (s = 0; s < r->n_pops; s++)
		if (r->pops[s].near->len > 0)
			return TRUE;
	return FALSE;
}

void
lrg_ecology_step (LrgEcology *self)
{
	LrgWorldClock *clock;
	gint64         now;
	guint          room;
	guint          i;

	g_return_if_fail (LRG_IS_ECOLOGY (self));

	clock = lrg_outdoors_get_clock (self->life->outdoors);
	now = lrg_world_clock_get_ticks (clock);
	g_object_ref (self);
	grow_all (self);
	/* a clock that was put back starts anew */
	if (now < self->last)
		self->last = now;
	while (now - self->last >= DAY)
	{
		gdouble share;
		guint   days;

		self->last += DAY;
		share = _lrg_world_clock_find_year_share (clock, self->last, &days);
		pass_day (self, share, days);
	}
	for (i = 0; i < self->regions->len; i++)
	{
		Region *r = REGION (self, i);

		/* one that the game sent off and called back is followed even so */
		if (r->near || has_near (r))
			follow_near (self, i);
		if (!r->near && find_eyes (self, r->at) - r->radius < self->near_by)
			r->near = TRUE;
	}
	room = count_near (self);
	room = room < self->most_near ? self->most_near - room : 0;
	for (i = 0; i < self->regions->len && room > 0; i++)
		if (REGION (self, i)->near && find_eyes (self, REGION (self, i)->at) - REGION (self, i)->radius <= self->far_off)
			fill (self, i, &room);
	clear_dead (self);
	tell_all (self);
	g_object_unref (self);
}

/* ==========================================================================
 * Setting up and asking
 * ========================================================================== */

void
lrg_ecology_region_init (LrgEcologyRegion *self,
                         const gchar      *name,
                         const gdouble    *position,
                         gdouble           radius)
{
	gdouble area;

	g_return_if_fail (self != NULL && position != NULL);

	memset (self, 0, sizeof *self);
	area = LRG_DET_PI * radius * radius * 1e-6;
	self->name = name;
	memcpy (self->position, position, sizeof self->position);
	self->radius = radius;
	self->food = "grass";
	self->amount = 30000.0 * area;
	self->most = self->amount;
	self->grows = 700.0 * area;
}

gboolean
lrg_ecology_add_region (LrgEcology              *self,
                        const LrgEcologyRegion  *region,
                        GError                 **error)
{
	LrgLifePlace place;
	Region      *r;
	guint        id;

	g_return_val_if_fail (LRG_IS_ECOLOGY (self), FALSE);
	g_return_val_if_fail (region != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (region->name == NULL || *region->name == '\0' || find_region (self, region->name) >= 0)
	{
		g_set_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_NAME, "\"%s\" is taken, or no name", region->name != NULL ? region->name : "");
		return FALSE;
	}
	if (region->food == NULL || *region->food == '\0' || !(region->radius > 0.0 && region->radius <= 1e6) || !(region->most > 0.0 && region->most <= 1e14) ||
	    !(region->amount >= 0.0 && region->amount <= region->most) || !(region->grows >= 0.0 && region->grows <= 1e14))
	{
		g_set_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_VALUE, "region \"%s\": a number that cannot be", region->name);
		return FALSE;
	}
	if (self->regions->len >= MOST_REGIONS)
	{
		g_set_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_FULL, "there are %u regions already", self->regions->len);
		return FALSE;
	}
	lrg_life_place_init (&place, region->food, region->position);
	place.radius = region->radius;
	place.amount = region->amount;
	place.most = region->most;
	id = lrg_life_add_place (self->life, &place, error);
	if (id == 0)
		return FALSE;
	r = g_new0 (Region, 1);
	r->next = g_array_new (FALSE, FALSE, sizeof (guint32));
	r->name = g_strdup (region->name);
	r->food = g_strdup (region->food);
	memcpy (r->at, region->position, sizeof r->at);
	r->radius = region->radius;
	r->most = region->most;
	r->grows = region->grows;
	r->place = id;
	g_ptr_array_add (self->regions, r);
	grow_all (self);
	return TRUE;
}

gboolean
lrg_ecology_remove_region (LrgEcology  *self,
                           const gchar *name)
{
	Region *r;
	gint    i;
	guint   s;
	guint   k;

	g_return_val_if_fail (LRG_IS_ECOLOGY (self), FALSE);

	i = find_region (self, name);
	if (i < 0)
		return FALSE;
	r = REGION (self, i);
	for (s = 0; s < r->n_pops; s++)
	{
		for (k = 0; k < r->pops[s].near->len; k++)
			if (lrg_life_remove (self->life, ID (r->pops[s].near, k)))
				tell_of (self, ID (r->pops[s].near, k), FALSE);
		for (k = 0; k < r->pops[s].away->len; k++)
			(void) lrg_life_remove (self->life, ID (r->pops[s].away, k));
	}
	(void) lrg_life_remove_place (self->life, r->place);
	g_ptr_array_remove_index (self->regions, (guint) i);
	self->laid_out = 0.0;
	return TRUE;
}

guint
lrg_ecology_get_n_regions (LrgEcology *self)
{
	g_return_val_if_fail (LRG_IS_ECOLOGY (self), 0);

	return self->regions->len;
}

gboolean
lrg_ecology_read_region (LrgEcology       *self,
                         guint             index,
                         LrgEcologyRegion *out)
{
	const Region *r;
	const Place  *place;

	g_return_val_if_fail (LRG_IS_ECOLOGY (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	if (index >= self->regions->len)
		return FALSE;
	r = REGION (self, index);
	place = _lrg_life_find_place (self->life, r->place);
	memset (out, 0, sizeof *out);
	out->name = r->name;
	out->food = r->food;
	memcpy (out->position, r->at, sizeof out->position);
	out->radius = r->radius;
	out->amount = place != NULL ? place->amount : 0.0;
	out->most = r->most;
	out->grows = r->grows;
	return TRUE;
}

gboolean
lrg_ecology_is_near (LrgEcology  *self,
                     const gchar *region)
{
	gint i;

	g_return_val_if_fail (LRG_IS_ECOLOGY (self), FALSE);

	i = find_region (self, region);
	return i >= 0 && REGION (self, i)->near;
}

gboolean
lrg_ecology_set_animals (LrgEcology   *self,
                         const gchar  *region,
                         const gchar  *species,
                         guint         n,
                         GError      **error)
{
	Pop  *pop;
	guint r;
	guint s;
	guint i;
	guint named;

	g_return_val_if_fail (LRG_IS_ECOLOGY (self), FALSE);
	g_return_val_if_fail (region != NULL && species != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	pop = find_pop (self, region, species, &r, &s, error);
	if (pop == NULL)
		return FALSE;
	named = pop->away->len;
	for (i = 0; i < pop->near->len; i++)
	{
		const Creature *c = _lrg_life_find_creature (self->life, ID (pop->near, i));

		if (c == NULL || c->name != NULL)
			named++;
	}
	if (n > LRG_ECOLOGY_MOST || n < named)
	{
		g_set_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_VALUE, "%u %s in \"%s\": not from %u to %d", n, species, region, named, LRG_ECOLOGY_MOST);
		return FALSE;
	}
	/* the counted go first, then creatures, the last that came first */
	for (i = pop->near->len; i > 0 && pop->near->len + pop->away->len > n; i--)
	{
		const guint32   id = ID (pop->near, i - 1);
		const Creature *c = _lrg_life_find_creature (self->life, id);

		if (c == NULL || c->name != NULL)
			continue;
		lrg_life_remove (self->life, id);
		g_array_remove_index (pop->near, i - 1);
		tell_of (self, id, FALSE);
	}
	pop->n = n;
	return TRUE;
}

guint
lrg_ecology_count (LrgEcology  *self,
                   const gchar *region,
                   const gchar *species)
{
	guint n = 0;
	guint i;
	guint s;

	g_return_val_if_fail (LRG_IS_ECOLOGY (self), 0);

	for (i = 0; i < self->regions->len; i++)
		for (s = 0; s < REGION (self, i)->n_pops; s++)
			if ((region == NULL || strcmp (region, REGION (self, i)->name) == 0) && (species == NULL || strcmp (species, lrg_species_get_name (KIND (self, s)->species)) == 0))
				n += REGION (self, i)->pops[s].n;
	return n;
}

gdouble
lrg_ecology_get_fed (LrgEcology  *self,
                     const gchar *region,
                     const gchar *species)
{
	const Pop *pop;
	guint      r;
	guint      s;

	g_return_val_if_fail (LRG_IS_ECOLOGY (self), 0.0);
	g_return_val_if_fail (region != NULL && species != NULL, 0.0);

	pop = find_pop (self, region, species, &r, &s, NULL);
	return pop != NULL ? pop->fed : 0.0;
}

guint
lrg_ecology_name_animal (LrgEcology   *self,
                         const gchar  *region,
                         const gchar  *species,
                         const gchar  *name,
                         GError      **error)
{
	Pop    *pop;
	guint   r;
	guint   s;
	guint32 id;

	g_return_val_if_fail (LRG_IS_ECOLOGY (self), 0);
	g_return_val_if_fail (region != NULL && species != NULL && name != NULL, 0);
	g_return_val_if_fail (error == NULL || *error == NULL, 0);

	pop = find_pop (self, region, species, &r, &s, error);
	if (pop == NULL)
		return 0;
	if (pop->n >= LRG_ECOLOGY_MOST)
	{
		g_set_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_FULL, "there are %u %s in \"%s\" already", pop->n, species, region);
		return 0;
	}
	id = lrg_life_add (self->life, species, name, REGION (self, r)->at, error);
	if (id == 0)
		return 0;
	if (!lrg_life_send_away (self->life, id))
	{
		lrg_life_remove (self->life, id);
		g_set_error_literal (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_FULL, "too many are away");
		return 0;
	}
	g_array_append_val (pop->away, id);
	pop->n++;
	return id;
}

const gchar *
lrg_ecology_find_region_of (LrgEcology *self,
                            guint       id)
{
	guint i;
	guint s;
	guint k;

	g_return_val_if_fail (LRG_IS_ECOLOGY (self), NULL);

	for (i = 0; i < self->regions->len; i++)
		for (s = 0; s < REGION (self, i)->n_pops; s++)
		{
			const Pop *pop = &REGION (self, i)->pops[s];

			for (k = 0; k < pop->near->len; k++)
				if (ID (pop->near, k) == id)
					return REGION (self, i)->name;
			for (k = 0; k < pop->away->len; k++)
				if (ID (pop->away, k) == id)
					return REGION (self, i)->name;
		}
	return NULL;
}

void
lrg_ecology_set_reach (LrgEcology *self,
                       gdouble     near_by,
                       gdouble     far_off)
{
	g_return_if_fail (LRG_IS_ECOLOGY (self));
	g_return_if_fail (near_by >= 0.0 && far_off > near_by && far_off <= 1e6);

	self->near_by = near_by;
	self->far_off = far_off;
}

void
lrg_ecology_set_most_near (LrgEcology *self,
                           guint       n)
{
	g_return_if_fail (LRG_IS_ECOLOGY (self));
	g_return_if_fail (n <= LRG_LIFE_MOST);

	self->most_near = n;
}

void
lrg_ecology_set_hunted_share (LrgEcology *self,
                              gdouble     share)
{
	g_return_if_fail (LRG_IS_ECOLOGY (self));
	g_return_if_fail (share >= 0.0 && share <= 1.0);

	self->hunted_share = share;
}

LrgLife *
lrg_ecology_get_life (LrgEcology *self)
{
	g_return_val_if_fail (LRG_IS_ECOLOGY (self), NULL);

	return self->life;
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

static const gchar *
lrg_ecology_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "ecology";
}

/* All the numbers of a population, in one order for both ways. */
static guint
list_numbers (Pop      *pop,
              gdouble **out)
{
	out[0] = &pop->hunger;
	out[1] = &pop->fed;
	return 2;
}

static void
write_ids (LrgStateBuffer *buffer,
           const GArray   *ids)
{
	guint i;

	lrg_state_buffer_write_uint32 (buffer, ids->len);
	for (i = 0; i < ids->len; i++)
		lrg_state_buffer_write_uint32 (buffer, ID (ids, i));
}

static gboolean
read_ids (LrgStateBuffer *buffer,
          GArray         *ids)
{
	const guint32 n = lrg_state_buffer_read_uint32 (buffer);
	guint         i;

	if (n > G_MAXUINT16 || (gsize) n * 4 > lrg_state_buffer_get_remaining (buffer))
		return FALSE;
	for (i = 0; i < n; i++)
	{
		const guint32 id = lrg_state_buffer_read_uint32 (buffer);

		if (id == 0)
			return FALSE;
		g_array_append_val (ids, id);
	}
	return TRUE;
}

static void
lrg_ecology_save_state (LrgSimStateful *stateful,
                        LrgStateBuffer *buffer)
{
	LrgEcology *self = LRG_ECOLOGY (stateful);
	guint       i;
	guint       s;
	guint       k;

	grow_all (self);
	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint64 (buffer, (guint64) self->last);
	lrg_state_buffer_write_uint64 (buffer, self->draws);
	lrg_state_buffer_write_uint32 (buffer, self->life->species->len);
	lrg_state_buffer_write_uint32 (buffer, self->regions->len);
	for (i = 0; i < self->regions->len; i++)
	{
		Region *r = REGION (self, i);

		lrg_state_buffer_write_string (buffer, r->name);
		lrg_state_buffer_write_uint32 (buffer, r->place);
		lrg_state_buffer_write_uint8 (buffer, r->near ? 1 : 0);
		for (s = 0; s < r->n_pops; s++)
		{
			gdouble    *numbers[16];
			const guint n = list_numbers (&r->pops[s], numbers);

			lrg_state_buffer_write_uint32 (buffer, r->pops[s].n);
			for (k = 0; k < n; k++)
				lrg_state_buffer_write_double (buffer, *numbers[k]);
			write_ids (buffer, r->pops[s].near);
			write_ids (buffer, r->pops[s].away);
		}
	}
	lrg_state_buffer_write_uint32 (buffer, self->dead->len);
	for (i = 0; i < self->dead->len; i++)
	{
		lrg_state_buffer_write_uint32 (buffer, g_array_index (self->dead, Dead, i).id);
		lrg_state_buffer_write_uint64 (buffer, (guint64) g_array_index (self->dead, Dead, i).since);
	}
}

static gboolean
lrg_ecology_load_state (LrgSimStateful  *stateful,
                        LrgStateBuffer  *buffer,
                        GError         **error)
{
	LrgEcology          *self = LRG_ECOLOGY (stateful);
	g_autoptr(GPtrArray) regions = g_ptr_array_new_with_free_func (free_region);
	g_autoptr(GArray)    dead = g_array_new (FALSE, FALSE, sizeof (Dead));
	gboolean             sane = lrg_state_buffer_read_uint32 (buffer) == STATE_VERSION;
	const gint64         last = (gint64) lrg_state_buffer_read_uint64 (buffer);
	const guint64        draws = lrg_state_buffer_read_uint64 (buffer);
	guint32              n;
	guint                i;
	guint                s;
	guint                k;

	sane = lrg_state_buffer_read_uint32 (buffer) == self->life->species->len && sane;
	sane = lrg_state_buffer_read_uint32 (buffer) == self->regions->len && sane;
	for (i = 0; i < self->regions->len && sane; i++)
	{
		const Region     *is = REGION (self, i);
		Region           *r = g_new0 (Region, 1);
		g_autofree gchar *name = lrg_state_buffer_read_string (buffer);
		guint8            near;

		/* what it is like is of the level; how it is now is of the state */
		r->next = g_array_new (FALSE, FALSE, sizeof (guint32));
		r->name = g_strdup (is->name);
		r->food = g_strdup (is->food);
		memcpy (r->at, is->at, sizeof r->at);
		r->radius = is->radius;
		r->most = is->most;
		r->grows = is->grows;
		g_ptr_array_add (regions, r);
		grow_pops (r, self->life->species->len);
		r->place = lrg_state_buffer_read_uint32 (buffer);
		near = lrg_state_buffer_read_uint8 (buffer);
		r->near = near == 1;
		sane = g_strcmp0 (name, r->name) == 0 && near <= 1;
		for (s = 0; s < r->n_pops && sane; s++)
		{
			Pop        *pop = &r->pops[s];
			gdouble    *numbers[16];
			const guint n_numbers = list_numbers (pop, numbers);

			pop->n = lrg_state_buffer_read_uint32 (buffer);
			for (k = 0; k < n_numbers; k++)
			{
				*numbers[k] = lrg_state_buffer_read_double (buffer);
				sane = sane && *numbers[k] >= 0.0 && *numbers[k] <= 1e9;
			}
			sane = sane && pop->fed <= 1.0 && pop->n <= LRG_ECOLOGY_MOST && read_ids (buffer, pop->near) && read_ids (buffer, pop->away) && pop->near->len + pop->away->len <= pop->n;
		}
	}
	n = sane ? lrg_state_buffer_read_uint32 (buffer) : 0;
	sane = sane && (gsize) n * 12 <= lrg_state_buffer_get_remaining (buffer);
	for (i = 0; i < n && sane; i++)
	{
		Dead one = { 0, 0 };

		one.id = lrg_state_buffer_read_uint32 (buffer);
		one.since = (gint64) lrg_state_buffer_read_uint64 (buffer);
		sane = one.id != 0 && one.since >= 0;
		g_array_append_val (dead, one);
	}
	if (!sane || last < 0 || !lrg_state_buffer_check (buffer, NULL))
	{
		g_set_error_literal (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE, "this is no state of an ecology with these regions and species");
		return FALSE;
	}
	g_ptr_array_unref (self->regions);
	self->regions = g_steal_pointer (&regions);
	g_array_unref (self->dead);
	self->dead = g_steal_pointer (&dead);
	g_array_set_size (self->tales, 0);
	self->last = last;
	self->draws = draws;
	self->laid_out = 0.0;
	return TRUE;
}

static void
lrg_ecology_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_ecology_get_state_id;
	iface->save_state = lrg_ecology_save_state;
	iface->load_state = lrg_ecology_load_state;
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_ecology_finalize (GObject *object)
{
	LrgEcology *self = LRG_ECOLOGY (object);

	g_ptr_array_unref (self->regions);
	g_array_unref (self->dead);
	g_array_unref (self->tales);
	g_clear_object (&self->life);

	G_OBJECT_CLASS (lrg_ecology_parent_class)->finalize (object);
}

static void
lrg_ecology_class_init (LrgEcologyClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_ecology_finalize;

	/**
	 * LrgEcology::appeared:
	 * @self: an #LrgEcology
	 * @id: a creature of the life
	 *
	 * One of the counted is a creature now: the moment to give it a body.
	 *
	 * Since: 0.43
	 */
	signals[SIGNAL_APPEARED] = g_signal_new ("appeared", LRG_TYPE_ECOLOGY, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);
	/**
	 * LrgEcology::vanished:
	 * @self: an #LrgEcology
	 * @id: what the creature was
	 *
	 * It is only counted now, or it has lain dead for long enough.  The life has no such
	 * creature any more, unless it has a name and is away.
	 *
	 * Since: 0.43
	 */
	signals[SIGNAL_VANISHED] = g_signal_new ("vanished", LRG_TYPE_ECOLOGY, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);
	/**
	 * LrgEcology::changed:
	 * @self: an #LrgEcology
	 * @region: which region
	 * @species: which species
	 * @by: how many more, below 0 for fewer
	 * @why: "born", "age", "hunger", "hunted", "moved", "killed" for a creature that has
	 *   died, "taken" for one that the game has removed
	 *
	 * Since: 0.43
	 */
	signals[SIGNAL_CHANGED] = g_signal_new ("changed", LRG_TYPE_ECOLOGY, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 4, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT, G_TYPE_STRING);
}

static void
lrg_ecology_init (LrgEcology *self)
{
	self->regions = g_ptr_array_new_with_free_func (free_region);
	self->dead = g_array_new (FALSE, FALSE, sizeof (Dead));
	self->tales = new_tales ();
	self->near_by = 600.0;
	self->far_off = 800.0;
	self->hunted_share = 0.5;
	self->most_near = 200;
}

LrgEcology *
lrg_ecology_new (LrgLife *life)
{
	LrgEcology *self;

	g_return_val_if_fail (LRG_IS_LIFE (life), NULL);

	self = g_object_new (LRG_TYPE_ECOLOGY, NULL);
	self->life = g_object_ref (life);
	self->last = lrg_world_clock_get_ticks (lrg_outdoors_get_clock (life->outdoors));
	return self;
}
