/* lrg-strike.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One blow between two things.  Both feel the same force.  It rises from nothing, and
 * each way to give (lrg-strike-ways.c, or a game's own) says at which force it begins and
 * what it takes to go on.  At a force F
 *
 *   taken (F) = wound up (F) + sum over the ways of their work (F)
 *
 * which only grows.  So the force the energy suffices for is found by halving; where a
 * way takes no more force, what is left goes into that one, until it can give no more or
 * breaks.  There is no step of time in it, and no order in which the two are asked.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-strike-private.h"
#include "lrg-substance.h"

#define ROOM (293.15)
#define MAX_WAYS (48u)
#define MOST_FORCE (1e15)

#define DEFINE_ENUM(function, name, ...) \
GType \
function (void) \
{ \
	static gsize type = 0; \
\
	if (g_once_init_enter (&type)) \
	{ \
		static const GEnumValue values[] = { __VA_ARGS__, { 0, NULL, NULL } }; \
\
		g_once_init_leave (&type, g_enum_register_static (name, values)); \
	} \
	return (GType) type; \
}

DEFINE_ENUM (lrg_striker_form_get_type, "LrgStrikerForm",
             { LRG_STRIKER_LUMP, "LRG_STRIKER_LUMP", "lump" },
             { LRG_STRIKER_PLATE, "LRG_STRIKER_PLATE", "plate" },
             { LRG_STRIKER_ROD, "LRG_STRIKER_ROD", "rod" })

/* ==========================================================================
 * The two
 * ========================================================================== */

LrgStriker *
lrg_striker_copy (const LrgStriker *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_striker_free (LrgStriker *self)
{
	g_free (self);
}

G_DEFINE_BOXED_TYPE (LrgStriker, lrg_striker, lrg_striker_copy, lrg_striker_free)

static LrgStrikeWay *
way_copy (LrgStrikeWay *self)
{
	return g_memdup2 (self, sizeof *self);
}

static LrgStrikeCase *
case_copy (LrgStrikeCase *self)
{
	return g_memdup2 (self, sizeof *self);
}

G_DEFINE_BOXED_TYPE (LrgStrikeWay, lrg_strike_way, way_copy, g_free)
G_DEFINE_BOXED_TYPE (LrgStrikeCase, lrg_strike_case, case_copy, g_free)

void
lrg_striker_init (LrgStriker          *self,
                  LrgStrikerForm       form,
                  LrgSubstanceAskFunc  ask,
                  gpointer             substance,
                  gdouble              width,
                  gdouble              thickness,
                  gdouble              mass)
{
	g_return_if_fail (self != NULL);
	memset (self, 0, sizeof *self);
	self->form = form;
	self->nose = LRG_LOAD_NOSE_FLAT;
	self->ask = ask;
	self->substance = substance;
	self->temperature = ROOM;
	self->radius = 0.5 * width;
	self->width = width;
	self->height = width;
	self->thickness = thickness;
	self->mass = mass;
	self->free_length = form == LRG_STRIKER_ROD ? thickness : 0.0;
}

void
lrg_striker_set_substance (LrgStriker   *self,
                           LrgSubstance *substance)
{
	g_return_if_fail (self != NULL);
	self->ask = (LrgSubstanceAskFunc) lrg_substance_ask;
	self->substance = substance;
}

/* A copy in which every number is one. */
static void
clean (const LrgStriker *self,
       LrgStriker       *out)
{
	*out = *self;
	out->temperature = self->temperature > 0.0 && self->temperature < 1e6 ? self->temperature : ROOM;
	out->wetness = failure_sane (self->wetness, 0.0, 100.0);
	out->width = failure_sane (self->width, 1e-6, 1e6);
	out->height = failure_sane (self->height, 1e-6, 1e6);
	out->thickness = failure_sane (self->thickness, 1e-6, 1e6);
	out->radius = failure_sane (self->radius, 1e-7, 1e6);
	out->mass = failure_sane (self->mass, 0.0, 1e12);
	out->free_length = failure_sane (self->free_length, 0.0, 1e6);
	out->lean = failure_sane (fabs (self->lean), 0.0, 0.5 * G_PI);
	out->offset = failure_sane (fabs (self->offset), 0.0, 1e6);
	out->bent = failure_sane (fabs (self->bent), 0.0, 0.5 * G_PI);
	out->grip = failure_sane (self->grip, 0.0, 10.0);
	out->loose = failure_sane (self->loose, 0.0, 1e12);
	out->gives = failure_sane (self->gives, 0.0, MOST_FORCE);
	out->gives_rise = failure_sane (self->gives_rise, 0.0, MOST_FORCE);
	out->gives_knee = failure_sane (self->gives_knee, 0.0, 1e6);
	out->gives_rise_after = failure_sane (self->gives_rise_after, 0.0, MOST_FORCE);
	out->gives_room = failure_sane (self->gives_room, 0.0, 1e6);
	out->seat = failure_sane (self->seat, -1.0, MOST_FORCE);
	out->seat_room = failure_sane (self->seat_room, 0.0, 1e6);
}

/* ==========================================================================
 * The ways there are
 * ========================================================================== */

typedef struct
{
	gint            ref_count;
	gchar          *name;
	LrgStrikeFunc   func;
	gpointer        user_data;
	GDestroyNotify  destroy;
} Way;

static GMutex     lock;
static GPtrArray *ways;          /* Way; never changed, only replaced */

static void
way_unref (gpointer data)
{
	Way *way = data;

	if (!g_atomic_int_dec_and_test (&way->ref_count))
		return;
	if (way->destroy != NULL)
		way->destroy (way->user_data);
	g_free (way->name);
	g_free (way);
}

static Way *
way_new (const gchar    *name,
         LrgStrikeFunc   func,
         gpointer        user_data,
         GDestroyNotify  destroy)
{
	Way *way = g_new0 (Way, 1);

	way->ref_count = 1;
	way->name = g_strndup (name, LRG_STRIKE_NAME_SIZE - 1);
	way->func = func;
	way->user_data = user_data;
	way->destroy = destroy;
	return way;
}

/* with the lock held */
static void
ensure_ways (void)
{
	const StrikeBuiltin *it;

	if (ways != NULL)
		return;
	ways = g_ptr_array_new_with_free_func (way_unref);
	for (it = _lrg_strike_get_builtins (); it->name != NULL; it++)
		g_ptr_array_add (ways, way_new (it->name, it->func, NULL, NULL));
}

static GPtrArray *
ref_ways (void)
{
	GPtrArray *list;

	g_mutex_lock (&lock);
	ensure_ways ();
	list = g_ptr_array_ref (ways);
	g_mutex_unlock (&lock);
	return list;
}

/* The list with @name taken out, and @way in its place or at the end. */
static gboolean
replace (const gchar *name,
         Way         *way)
{
	GPtrArray *next = g_ptr_array_new_with_free_func (way_unref);
	GPtrArray *old;
	gboolean   found = FALSE;
	guint      i;

	g_mutex_lock (&lock);
	ensure_ways ();
	for (i = 0; i < ways->len; i++)
	{
		Way *it = g_ptr_array_index (ways, i);

		if (strcmp (it->name, name) != 0)
		{
			g_atomic_int_inc (&it->ref_count);
			g_ptr_array_add (next, it);
			continue;
		}
		found = TRUE;
		if (way != NULL)
			g_ptr_array_add (next, way);
	}
	if (way != NULL && !found)
		g_ptr_array_add (next, way);
	old = ways;
	ways = next;
	g_mutex_unlock (&lock);
	/* whoever is told of it may ask for a list */
	g_ptr_array_unref (old);
	return found;
}

void
lrg_strike_register (const gchar    *name,
                     LrgStrikeFunc   func,
                     gpointer        user_data,
                     GDestroyNotify  destroy)
{
	Way *way;

	g_return_if_fail (name != NULL && *name != '\0' && func != NULL);
	way = way_new (name, func, user_data, destroy);
	(void) replace (way->name, way);
}

gboolean
lrg_strike_unregister (const gchar *name)
{
	g_autofree gchar *known = NULL;

	g_return_val_if_fail (name != NULL, FALSE);
	known = g_strndup (name, LRG_STRIKE_NAME_SIZE - 1);
	return replace (known, NULL);
}

void
lrg_strike_restore (void)
{
	GPtrArray *old;

	g_mutex_lock (&lock);
	old = ways;
	ways = NULL;
	ensure_ways ();
	g_mutex_unlock (&lock);
	if (old != NULL)
		g_ptr_array_unref (old);
}

gchar **
lrg_strike_list (void)
{
	g_autoptr(GPtrArray) list = ref_ways ();
	gchar              **names = g_new0 (gchar *, list->len + 1u);
	guint                i;

	for (i = 0; i < list->len; i++)
		names[i] = g_strdup (((const Way *) g_ptr_array_index (list, i))->name);
	return names;
}

gdouble
lrg_strike_case_ask (const LrgStrikeCase *self,
                     const gchar         *property,
                     gdouble              rate,
                     gdouble              otherwise)
{
	gdouble value = NAN;

	g_return_val_if_fail (self != NULL && self->own != NULL && property != NULL, otherwise);
	if (self->own->ask != NULL)
		value = self->own->ask (self->own->substance, property, self->own->temperature, self->own->wetness, rate);
	return isfinite (value) ? value : otherwise;
}

gdouble
lrg_strike_case_get_pressure (const LrgStrikeCase *self)
{
	g_return_val_if_fail (self != NULL, 0.0);
	/* those that are given to a way are the first part of one of these */
	return ((const StrikeSide *) self)->pressure;
}

/* ==========================================================================
 * How a way gives
 * ========================================================================== */

typedef struct
{
	LrgStrikeWay way;
	gboolean     locked;       /* as far as it goes: it takes no more */
} Given;

static gdouble
force_at (const LrgStrikeWay *way,
          gdouble             x)
{
	const gdouble near = way->knee > 0.0 ? MIN (x, way->knee) : x;

	return way->force + way->rise * near + way->rise_after * (x - near);
}

/* m it has given when the force is @force, and the J that took */
static gdouble
give_at (const LrgStrikeWay *way,
         gdouble             force,
         gdouble            *work)
{
	gdouble x = 0.0;
	gdouble w = 0.0;
	gdouble left = force - way->force;

	*work = 0.0;
	if (!(left > 0.0) || way->event)
		return 0.0;
	if (way->rise > 0.0)
	{
		const gdouble dx = way->knee > 0.0 ? MIN (left / way->rise, way->knee) : left / way->rise;

		x = dx;
		w = dx * (way->force + 0.5 * way->rise * dx);
		left -= way->rise * dx;
	}
	if (way->knee > 0.0 && way->rise_after > 0.0 && x >= way->knee && left > 0.0)
	{
		const gdouble dx = left / way->rise_after;
		const gdouble from = way->force + way->rise * way->knee;

		x += dx;
		w += dx * (from + 0.5 * way->rise_after * dx);
	}
	*work = w;
	return x;
}

/* N past which it takes no more, breaks or stops */
static gdouble
barrier_of (const LrgStrikeWay *way)
{
	gdouble barrier = MOST_FORCE;

	if (way->event)
		return way->ends ? way->force : MOST_FORCE;
	if (way->after > 0.0 || !(way->rise > 0.0))
		return way->force;
	if (way->knee > 0.0 && !(way->rise_after > 0.0))
		barrier = force_at (way, way->knee);
	if (way->most > 0.0)
		barrier = MIN (barrier, MAX (way->most, way->force));
	if (way->travel > 0.0)
		barrier = MIN (barrier, force_at (way, way->travel));
	return barrier;
}

/* What springs: where the two touch, and what bends or is pressed as a whole. */
typedef struct
{
	gdouble stiffness;     /* E / (1 - nu^2) of both */
	gdouble curve;
	gdouble radius;
	gdouble pressure;      /* Pa it is dented with; MOST for what is not */
	gdouble dented;        /* N from which on it is */
	gdouble spring;        /* m/N of the rest */
} Springs;

static gdouble
touching_radius (const Springs *self,
                 gdouble        force)
{
	gdouble a;

	if (!(self->curve > 0.0))
		return self->radius;
	if (force > self->dented)
		a = MAX (sqrt (force / (G_PI * self->pressure)), lrg_det_cbrt (0.75 * self->dented * self->curve / self->stiffness));
	else
		a = lrg_det_cbrt (0.75 * force * self->curve / self->stiffness);
	return MIN (a, self->radius);
}

/* J wound up at @force.  Hertz as long as nothing stays; round a dent 3/10 of
 * F^2 / a E (Johnson, Contact Mechanics, 11.41); flat faces F^2 / 4 a E. */
static gdouble
wound_up (const Springs *self,
          gdouble        force)
{
	const gdouble bends = 0.5 * force * force * self->spring;
	gdouble       touches;

	if (!(force > 0.0))
		return 0.0;
	if (!(self->curve > 0.0))
		touches = force * force / (4.0 * self->radius * self->stiffness);
	else
	{
		const gdouble covers = 4.0 * self->stiffness * self->radius * self->radius * self->radius / (3.0 * self->curve);
		const gdouble first = MIN (force, covers);
		const gdouble a = lrg_det_cbrt (0.75 * first * self->curve / self->stiffness);

		touches = 0.4 * first * a * a / self->curve;
		if (force > covers)
			touches += (force * force - covers * covers) / (4.0 * self->radius * self->stiffness);
		if (force > self->dented)
			touches = MIN (touches, 0.3 * force * force / (touching_radius (self, force) * self->stiffness));
	}
	return touches + bends;
}

/* J that are taken when the force is @force */
static gdouble
taken_at (const GArray  *given,
          const Springs *springs,
          gdouble        force)
{
	gdouble sum = wound_up (springs, force);
	guint   i;

	for (i = 0; i < given->len; i++)
	{
		const Given *it = &g_array_index (given, Given, i);
		gdouble      work = 0.0;

		if (it->locked)
			work = it->way.took;
		else if (it->way.event)
			work = !it->way.ends && force >= it->way.force ? it->way.energy : 0.0;
		else
			(void) give_at (&it->way, force, &work);
		sum += work;
	}
	return sum;
}

/* ==========================================================================
 * The blow
 * ========================================================================== */

struct _LrgStrike
{
	StrikeSide  sides[2];        /* pointers in them hold only while it is made */
	LrgStriker  strikers[2];
	GArray     *ways;            /* LrgStrikeWay */
	gdouble     speed;
	gdouble     mass;            /* the one that counts */
	gdouble     force;
	gdouble     radius;
	gdouble     energy;
	gdouble     motion;
	gdouble     went[2];
	gdouble     pieces;
	gdouble     heat;
	gdouble     after;
	gdouble     time;
	gint        broken;          /* -1: none */
};

LrgStrike *
lrg_strike_copy (const LrgStrike *self)
{
	LrgStrike *copy;

	if (self == NULL)
		return NULL;
	copy = g_memdup2 (self, sizeof *self);
	copy->ways = g_array_copy (self->ways);
	return copy;
}

void
lrg_strike_free (LrgStrike *self)
{
	if (self == NULL)
		return;
	g_array_unref (self->ways);
	g_free (self);
}

G_DEFINE_BOXED_TYPE (LrgStrike, lrg_strike, lrg_strike_copy, lrg_strike_free)

static void
prepare (StrikeSide        *side,
         const LrgStriker  *own,
         const LrgStriker  *other,
         const StrikeRules *rules,
         gdouble            speed,
         GObject           *thing)
{
	memset (side, 0, sizeof *side);
	side->open.own = own;
	side->open.other = other;
	side->open.speed = speed;
	side->open.thing = thing;
	side->rules = rules;
	side->layer.ask = own->ask;
	side->layer.substance = own->substance;
	side->layer.thickness = own->thickness;
	side->layer.temperature = own->temperature;
	side->layer.wetness = own->wetness;
	side->about.layer = &side->layer;
	side->about.width = own->width;
	side->about.height = own->height;
	side->about.held = own->held;
	side->about.backed = own->backed;
	side->about.path = own->thickness;
	lrg_load_init (&side->about.load, LRG_LOAD_BLOW);
	side->about.load.speed = speed;
	side->about.load.mass = other->mass;
	side->about.load.diameter = 2.0 * other->radius;
	_lrg_failure_get_stuff (&side->about, &side->stuff);
}

/* Which of two comes first, by their numbers alone: whoever is asked first, all is added
 * up in the same order. */
static gboolean
comes_first (const StrikeSide *a,
             const StrikeSide *b)
{
	const gdouble mine[] = { a->open.own->mass, a->open.own->width, a->open.own->height, a->open.own->thickness, a->open.own->radius, a->open.own->gives,
		                 a->open.own->free_length, a->open.own->lean, a->open.own->offset, a->open.own->bent, a->open.own->temperature, a->open.own->wetness,
		                 (gdouble) a->open.own->form, (gdouble) a->open.own->nose, a->open.own->backed, a->open.own->held,
		                 a->stuff.density, a->stuff.stiffness, a->stuff.hardness, a->stuff.yield, a->stuff.toughness, a->stuff.compressive, a->stuff.stretch };
	const gdouble its[] = { b->open.own->mass, b->open.own->width, b->open.own->height, b->open.own->thickness, b->open.own->radius, b->open.own->gives,
		                b->open.own->free_length, b->open.own->lean, b->open.own->offset, b->open.own->bent, b->open.own->temperature, b->open.own->wetness,
		                (gdouble) b->open.own->form, (gdouble) b->open.own->nose, b->open.own->backed, b->open.own->held,
		                b->stuff.density, b->stuff.stiffness, b->stuff.hardness, b->stuff.yield, b->stuff.toughness, b->stuff.compressive, b->stuff.stretch };
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (mine); i++)
		if (mine[i] != its[i])
			return mine[i] < its[i];
	return TRUE;
}

/* m, how round it is; 0: flat */
static gdouble
curve_of (const LrgStriker  *own,
          const StrikeRules *rules)
{
	switch (own->nose)
	{
	case LRG_LOAD_NOSE_ROUND:
		return own->radius;
	case LRG_LOAD_NOSE_POINTED:
		return rules->k[STRIKE_K_CORNER] * MIN (own->width, own->height);
	default:
		return 0.0;
	}
}

/* m of the largest face it can touch with */
static gdouble
reach_of (const LrgStriker *own)
{
	const gdouble half = 0.5 * MIN (own->width, own->height);

	/* the head of a nail is wider than its shank */
	return own->nose == LRG_LOAD_NOSE_FLAT ? own->radius : MIN (half, own->radius > 0.0 && own->nose == LRG_LOAD_NOSE_ROUND ? own->radius : half);
}

static void
ask_ways (StrikeSide *side,
          guint       index,
          GPtrArray  *list,
          GArray     *given)
{
	guint i;

	for (i = 0; i < list->len && given->len < MAX_WAYS; i++)
	{
		const Way *it = g_ptr_array_index (list, i);
		Given      one;

		memset (&one, 0, sizeof one);
		if (!it->func (&side->open, &one.way, it->user_data))
			continue;
		g_strlcpy (one.way.name, it->name, sizeof one.way.name);
		one.way.side = index;
		/* what makes no sense does no harm */
		one.way.force = failure_sane (one.way.force, 0.0, MOST_FORCE);
		one.way.rise = failure_sane (one.way.rise, 0.0, MOST_FORCE);
		one.way.knee = failure_sane (one.way.knee, 0.0, 1e6);
		one.way.rise_after = failure_sane (one.way.rise_after, 0.0, MOST_FORCE);
		one.way.most = failure_sane (one.way.most, 0.0, MOST_FORCE);
		one.way.travel = failure_sane (one.way.travel, 0.0, 1e6);
		one.way.energy = failure_sane (one.way.energy, 0.0, 1e30);
		one.way.after = failure_sane (one.way.after, 0.0, one.way.force);
		one.way.happened = FALSE;
		one.way.gone = one.way.took = 0.0;
		g_array_append_val (given, one);
	}
}

/* Finds what gives, and how far.  Fills in the force, what broke, and what is left of
 * the energy that nothing took and nothing wound up. */
static gdouble
run (LrgStrike     *self,
     GArray        *given,
     const Springs *springs,
     gdouble        energy)
{
	gdouble peak = 0.0;
	gdouble holds = 0.0;         /* N at the end */
	guint   round;
	guint   i;

	self->broken = -1;
	for (round = 0; round <= given->len; round++)
	{
		gdouble barrier = MOST_FORCE;
		gdouble taken;
		gdouble rest;
		guint   first = G_MAXUINT;
		guint   alike = 0;

		for (i = 0; i < given->len; i++)
		{
			const Given  *it = &g_array_index (given, Given, i);
			const gdouble own = it->locked ? MOST_FORCE : barrier_of (&it->way);

			if (own < barrier)
			{
				barrier = own;
				first = i;
			}
		}
		taken = taken_at (given, springs, barrier);
		if (taken >= energy || first == G_MAXUINT)
		{
			gdouble low = 0.0;
			gdouble high = barrier;

			for (i = 0; i < 80; i++)
			{
				const gdouble middle = 0.5 * (low + high);

				if (taken_at (given, springs, middle) > energy)
					high = middle;
				else
					low = middle;
			}
			holds = low;
			peak = MAX (peak, holds);
			break;
		}
		rest = energy - taken;
		peak = MAX (peak, barrier);
		holds = barrier;
		{
			Given        *it = &g_array_index (given, Given, first);
			LrgStrikeWay *way = &it->way;
			gdouble       work;
			gdouble       gone = give_at (way, barrier, &work);
			gdouble       bears = barrier;
			gdouble       room = way->travel > 0.0 ? MAX (way->travel - gone, 0.0) : G_MAXDOUBLE;

			if (way->event)
			{
				/* it breaks: if there is enough for that */
				way->happened = TRUE;
				way->took = MIN (way->energy, rest);
				it->locked = TRUE;
				if (rest >= way->energy)
				{
					self->broken = (gint) way->side;
					break;
				}
				/* it is nearly in two, and that was all there was */
				way->ends = FALSE;
				break;
			}
			if (way->after > 0.0)
			{
				bears = way->after;
				rest = MAX (energy - (taken - wound_up (springs, barrier)) - wound_up (springs, bears), 0.0);
				holds = bears;
			}
			/* others that give at the same force share it: two bricks */
			for (i = 0; i < given->len; i++)
			{
				const Given *too = &g_array_index (given, Given, i);

				if (i != first && !too->locked && !too->way.event && !(too->way.after > 0.0) && !(way->after > 0.0) && !(too->way.travel > 0.0) && !(way->travel > 0.0)
				    && barrier_of (&too->way) <= barrier * (1.0 + 1e-12))
					alike++;
			}
			way->happened = TRUE;
			if (rest <= bears * room || !(bears > 0.0))
			{
				const gdouble part = rest / (alike + 1.0);

				for (i = 0; i < given->len; i++)
				{
					Given   *too = &g_array_index (given, Given, i);
					gdouble  own;

					if (i != first && (alike == 0 || too->locked || too->way.event || too->way.after > 0.0 || too->way.travel > 0.0 || barrier_of (&too->way) > barrier * (1.0 + 1e-12)))
						continue;
					too->way.gone = give_at (&too->way, barrier, &own) + (bears > 0.0 ? part / bears : 0.0);
					too->way.took = own + part;
					too->way.happened = TRUE;
					too->locked = TRUE;
				}
				break;
			}
			way->gone = gone + room;
			way->took = work + bears * room;
			it->locked = TRUE;
			if (way->ends)
			{
				self->broken = (gint) way->side;
				break;
			}
		}
	}
	/* those that gave a little on the way there; an end of them moves no further back */
	for (i = 0; i < given->len; i++)
	{
		Given  *it = &g_array_index (given, Given, i);
		gdouble work;

		if (it->locked)
			continue;
		if (it->way.event)
		{
			it->way.happened = !it->way.ends && peak >= it->way.force && peak > 0.0;
			it->way.took = it->way.happened ? it->way.energy : 0.0;
			continue;
		}
		it->way.gone = give_at (&it->way, MIN (peak, barrier_of (&it->way)), &work);
		it->way.took = work;
		it->way.happened = it->way.gone > 0.0;
	}
	self->force = peak;
	return holds;
}

LrgStrike *
lrg_strike_new (const LrgStriker *first,
                const LrgStriker *second,
                gdouble           speed,
                GObject          *thing)
{
	LrgStrike           *self;
	g_autoptr(GPtrArray) list = NULL;
	g_autoptr(GArray)    given = NULL;
	StrikeRules          rules;
	Springs              springs;
	gdouble              curves[2];
	gdouble              own_stiffness[2];
	gdouble              energy;
	gdouble              start;
	gdouble              holds;
	gdouble              size;
	gdouble              wound;
	gdouble              springs_back;
	gdouble              spent = 0.0;
	gdouble              first_share;
	gdouble              peak = 0.0;
	LrgStrikeWay         before[MAX_WAYS];
	gdouble              moved = 0.0;
	gboolean             turned;
	guint                order[2] = { 0, 1 };
	guint                i;

	g_return_val_if_fail (first != NULL && second != NULL, NULL);
	g_return_val_if_fail (thing == NULL || G_IS_OBJECT (thing), NULL);
	self = g_new0 (LrgStrike, 1);
	memset (before, 0, sizeof before);
	self->ways = g_array_new (FALSE, TRUE, sizeof (LrgStrikeWay));
	self->broken = -1;
	_lrg_strike_read_rules (thing, &rules);
	speed = failure_sane (speed, 0.0, 1e6);
	clean (first, &self->strikers[0]);
	clean (second, &self->strikers[1]);
	prepare (&self->sides[0], &self->strikers[0], &self->strikers[1], &rules, speed, thing);
	prepare (&self->sides[1], &self->strikers[1], &self->strikers[0], &rules, speed, thing);
	turned = !comes_first (&self->sides[0], &self->sides[1]);
	if (turned)
	{
		order[0] = 1;
		order[1] = 0;
	}

	/* the mass that counts: 1 / (1 / m + 1 / M) */
	{
		const gdouble m = self->strikers[order[0]].mass;
		const gdouble n = self->strikers[order[1]].mass;

		self->mass = m > 0.0 && n > 0.0 ? m * n / (m + n) : m + n;
	}
	self->speed = speed;
	start = 0.5 * self->mass * speed * speed * rules.factor;
	self->energy = start;
	energy = start;
	/* What is loose is set going at once, and the blow goes on with both: what that costs
	 * is a clang (as Hiley's rule for piles has it). */
	for (i = 0; i < 2; i++)
	{
		const LrgStriker *own = &self->strikers[order[i]];
		const gdouble     comes = self->strikers[order[1u - i]].mass;
		gdouble           loose = own->loose;

		/* the middle of a plate, a quarter of it, has to come along: as breaking has it */
		if (own->form == LRG_STRIKER_PLATE && !own->backed)
			loose = MAX (loose, 0.25 * self->sides[order[i]].stuff.density * own->width * own->height * own->thickness);

		if (loose > 0.0 && comes > 0.0)
			energy *= comes / (comes + loose);
	}
	first_share = start - energy;
	self->motion = 0.0;

	/* how they touch */
	memset (&springs, 0, sizeof springs);
	for (i = 0; i < 2; i++)
	{
		curves[i] = curve_of (&self->strikers[order[i]], &rules);
		own_stiffness[i] = _lrg_firmness_get_compliance (&self->sides[order[i]].stuff);
	}
	springs.curve = curves[0] > 0.0 && curves[1] > 0.0 ? curves[0] * curves[1] / (curves[0] + curves[1]) : MAX (curves[0], curves[1]);
	springs.radius = MIN (reach_of (&self->strikers[order[0]]), reach_of (&self->strikers[order[1]]));
	springs.stiffness = 1.0 / (own_stiffness[0] + own_stiffness[1]);
	/* How large a dent will be says how hard the two are there: a^4 = 4 R E / (pi H) */
	size = springs.radius;
	if (springs.curve > 0.0 && energy > 0.0)
	{
		const gdouble hard = MIN (MAX (self->sides[0].stuff.hardness, self->sides[0].stuff.yield), MAX (self->sides[1].stuff.hardness, self->sides[1].stuff.yield));

		size = MIN (sqrt (sqrt (4.0 * springs.curve * energy / (G_PI * hard))), springs.radius);
	}
	for (i = 0; i < 2; i++)
	{
		StrikeSide       *side = &self->sides[order[i]];
		const LrgStriker *own = side->open.own;
		const gdouble     rate = MIN (rules.k[STRIKE_K_HASTE] * speed / MAX (size, 1e-6), rules.k[STRIKE_K_HASTE_MOST]);
		const gdouble     wide = own->form == LRG_STRIKER_ROD ? 2.0 * own->radius : MIN (own->width, own->height);

		side->pressure = _lrg_firmness_get_pressure (&side->about, &side->stuff, wide, size, rules.k[STRIKE_K_NARROW], rate);
		side->compliance = own_stiffness[0] + own_stiffness[1];
		side->open.radius = springs.radius;
		side->open.curve = springs.curve;
		side->open.energy = energy;
	}
	self->sides[0].met = self->sides[1].pressure;
	self->sides[1].met = self->sides[0].pressure;
	springs.pressure = MIN (self->sides[0].pressure, self->sides[1].pressure);
	springs.spring = _lrg_strike_get_spring (&self->sides[order[0]]) + _lrg_strike_get_spring (&self->sides[order[1]]);

	list = ref_ways ();
	given = g_array_new (FALSE, TRUE, sizeof (Given));
	ask_ways (&self->sides[order[0]], order[0], list, given);
	ask_ways (&self->sides[order[1]], order[1], list, given);
	springs.dented = MOST_FORCE;
	for (i = 0; i < given->len; i++)
	{
		const LrgStrikeWay *way = &g_array_index (given, Given, i).way;

		if (springs.curve > 0.0 && !way->event && way->rise > 0.0 && way->most > 0.0 && (strcmp (way->name, "dent") == 0 || strcmp (way->name, "crumble") == 0))
			springs.dented = MIN (springs.dented, way->force);
	}

	/* A heavy plate is hit before it bends: that costs what the two do to each other where
	 * they touch, as if it were free.  Of a nail it is next to nothing; and what bends or
	 * breaks at less than that does so before all of it moves. */
	self->heat = first_share;
	if (first_share > 0.02 * start)
	{
		g_autoptr(GArray) near = g_array_new (FALSE, TRUE, sizeof (Given));
		Springs           hard = springs;
		gdouble           took[2] = { 0.0, 0.0 };
		gdouble           bends = MOST_FORCE;
		gboolean          stiff;
		guint             k = 0;

		hard.spring = 0.0;
		for (i = 0; i < given->len; i++)
			if (!g_array_index (given, Given, i).way.whole)
				g_array_append_val (near, g_array_index (given, Given, i));
			else
				bends = MIN (bends, barrier_of (&g_array_index (given, Given, i).way));
		(void) run (self, near, &hard, first_share);
		stiff = self->force <= bends;
		if (!stiff)
		{
			self->force = 0.0;
			self->broken = -1;
		}
		for (i = 0; stiff && i < given->len; i++)
		{
			const LrgStrikeWay *way = &g_array_index (given, Given, i).way;

			if (way->whole)
				continue;
			before[i] = g_array_index (near, Given, k++).way;
			took[before[i].side] += before[i].took;
		}
		self->went[0] = took[0];
		self->went[1] = took[1];
		self->heat = MAX (first_share - took[order[0]] - took[order[1]], 0.0);
		peak = self->force;
	}
	holds = 0.0;
	if (self->broken >= 0)
	{
		/* it was in pieces before the plate knew of it: the rest goes on */
		for (i = 0; i < given->len; i++)
			g_array_index (given, Given, i).way.took = 0.0;
	}
	else if (energy > 0.0)
	{
		gdouble all = 0.0;

		holds = run (self, given, &springs, energy);
		self->force = MAX (self->force, peak);
		for (i = 0; i < given->len; i++)
		{
			const LrgStrikeWay *way = &g_array_index (given, Given, i).way;

			self->went[way->side] += way->took;
			all += way->took;
		}
		spent = all;
	}
	for (i = 0; i < given->len; i++)
	{
		LrgStrikeWay *way = &g_array_index (given, Given, i).way;

		if (before[i].happened)
		{
			/* what gets wider as it gets deeper goes by its energy, not by its depth */
			way->gone = way->rise > 0.0 ? sqrt (way->gone * way->gone + before[i].gone * before[i].gone) : way->gone + before[i].gone;
			way->took += before[i].took;
			way->ends = self->broken >= 0 ? before[i].ends && self->broken == (gint) way->side : way->ends;
			way->happened = TRUE;
		}
		moved += way->gone;
	}
	wound = MIN (wound_up (&springs, self->broken >= 0 ? self->force : holds), MAX (energy - spent, 0.0));
	self->radius = touching_radius (&springs, self->force);
	{
		/* what is wound up comes back but for what rubs in the material: half a swing */
		gdouble loss = 0.0;
		gdouble all = 0.0;

		for (i = 0; i < 2; i++)
		{
			const StrikeSide *side = &self->sides[order[i]];
			const gdouble     share = own_stiffness[i] * wound_up (&springs, holds) / MAX (own_stiffness[0] + own_stiffness[1], 1e-300);

			loss += share * failure_sane (lrg_strike_case_ask (&side->open, "damping", 0.0, 0.01), 0.0, 3.0);
			all += share;
		}
		springs_back = lrg_det_exp (-G_PI * (all > 0.0 ? loss / all : 0.0));
	}
	if (self->broken >= 0)
	{
		/* the one is in pieces, and the other goes on with what nobody took */
		self->motion = MAX (energy - spent - wound, 0.0);
		self->pieces = rules.k[STRIKE_K_FLING] * wound;
		self->heat += wound - self->pieces;
		self->after = start > 0.0 ? speed * sqrt (self->motion / start) : 0.0;
	}
	else
	{
		self->motion = wound * springs_back;
		self->heat += MAX (energy - spent - self->motion, 0.0);
		self->after = start > 0.0 ? -speed * sqrt (self->motion / start) : 0.0;
	}
	/* it slows down evenly over the way both gave */
	self->time = speed > 0.0 ? 2.0 * (moved + (self->force > 0.0 ? 2.0 * wound / self->force : 0.0)) / speed : 0.0;
	for (i = 0; i < given->len; i++)
		g_array_append_val (self->ways, g_array_index (given, Given, i).way);
	/* what they point at is not theirs to keep */
	for (i = 0; i < 2; i++)
	{
		self->sides[i].rules = NULL;
		self->sides[i].open.thing = NULL;
		self->sides[i].open.own = self->sides[i].open.other = NULL;
		self->sides[i].about.layer = NULL;
	}
	return self;
}

const LrgStriker *
_lrg_strike_peek_striker (const LrgStrike *self,
                          guint            side)
{
	return &self->strikers[side];
}

gdouble
_lrg_strike_get_mass (const LrgStrike *self)
{
	return self->mass;
}

void
_lrg_strike_fill_load (const LrgStrike *self,
                       guint            side,
                       LrgLoad         *load)
{
	const LrgStriker *other = &self->strikers[1u - side];

	lrg_load_init (load, LRG_LOAD_BLOW);
	load->nose = other->nose;
	load->mass = self->mass;
	/* the speed that has the energy it was worked out with */
	load->speed = self->mass > 0.0 ? sqrt (2.0 * self->energy / self->mass) : 0.0;
	load->diameter = CLAMP (2.0 * other->radius, 1e-4, 100.0);
	load->length = other->thickness;
	load->strength = self->sides[1u - side].pressure < 1e14 ? self->sides[1u - side].pressure : 0.0;
}

/* The same blow goes on: @next is what came of what @self had left.  Takes @next. */
void
_lrg_strike_go_on (LrgStrike *self,
                   LrgStrike *next)
{
	guint i;
	guint k;

	self->motion = next->motion;
	self->after = next->after;
	self->pieces += next->pieces;
	self->heat += next->heat;
	self->time += next->time;
	self->broken = next->broken;
	if (next->force >= self->force)
	{
		self->force = next->force;
		self->radius = next->radius;
	}
	for (i = 0; i < 2; i++)
		self->went[i] += next->went[i];
	for (i = 0; i < next->ways->len; i++)
	{
		const LrgStrikeWay *way = &g_array_index (next->ways, LrgStrikeWay, i);
		LrgStrikeWay       *same = NULL;

		for (k = 0; k < self->ways->len && same == NULL; k++)
			if (g_array_index (self->ways, LrgStrikeWay, k).side == way->side && strcmp (g_array_index (self->ways, LrgStrikeWay, k).name, way->name) == 0)
				same = &g_array_index (self->ways, LrgStrikeWay, k);
		if (same == NULL)
		{
			g_array_append_val (self->ways, *way);
			continue;
		}
		same->happened |= way->happened;
		same->gone += way->gone;
		same->took += way->took;
		same->ends = way->ends;
	}
	lrg_strike_free (next);
}

/* ==========================================================================
 * What came of it
 * ========================================================================== */

gdouble
lrg_strike_get_force (const LrgStrike *self)
{
	g_return_val_if_fail (self != NULL, 0.0);
	return self->force;
}

gdouble
lrg_strike_get_energy (const LrgStrike *self,
                       gdouble         *out_motion,
                       gdouble         *out_first,
                       gdouble         *out_second,
                       gdouble         *out_pieces,
                       gdouble         *out_heat)
{
	g_return_val_if_fail (self != NULL, 0.0);
	if (out_motion != NULL)
		*out_motion = self->motion;
	if (out_first != NULL)
		*out_first = self->went[0];
	if (out_second != NULL)
		*out_second = self->went[1];
	if (out_pieces != NULL)
		*out_pieces = self->pieces;
	if (out_heat != NULL)
		*out_heat = self->heat;
	return self->energy;
}

gdouble
lrg_strike_get_speed_after (const LrgStrike *self)
{
	g_return_val_if_fail (self != NULL, 0.0);
	return self->after;
}

gdouble
lrg_strike_get_time (const LrgStrike *self)
{
	g_return_val_if_fail (self != NULL, 0.0);
	return self->time;
}

gdouble
lrg_strike_get_radius (const LrgStrike *self)
{
	g_return_val_if_fail (self != NULL, 0.0);
	return self->radius;
}

gboolean
lrg_strike_is_broken (const LrgStrike *self,
                      guint            side)
{
	g_return_val_if_fail (self != NULL && side < 2u, FALSE);
	return self->broken == (gint) side;
}

guint
lrg_strike_get_n_ways (const LrgStrike *self)
{
	g_return_val_if_fail (self != NULL, 0);
	return self->ways->len;
}

const LrgStrikeWay *
lrg_strike_get_way (const LrgStrike *self,
                    guint            index)
{
	g_return_val_if_fail (self != NULL, NULL);
	return index < self->ways->len ? &g_array_index (self->ways, LrgStrikeWay, index) : NULL;
}

const LrgStrikeWay *
lrg_strike_find_way (const LrgStrike *self,
                     guint            side,
                     const gchar     *name)
{
	const LrgStrikeWay *best = NULL;
	guint               i;

	g_return_val_if_fail (self != NULL && side < 2u, NULL);
	for (i = 0; i < self->ways->len; i++)
	{
		const LrgStrikeWay *way = &g_array_index (self->ways, LrgStrikeWay, i);

		if (way->side != side || !way->happened || (name != NULL && strcmp (way->name, name) != 0))
			continue;
		if (best == NULL || (way->ends && self->broken == (gint) side && !best->ends) || (way->took > best->took && !(best->ends && !way->ends)))
			best = way;
	}
	return best;
}

gboolean
lrg_strike_fill_mark (const LrgStrike *self,
                      guint            side,
                      LrgFailureMark  *mark)
{
	const StrikeSide   *own;
	const LrgStriker   *shape;
	const LrgStriker   *other;
	const LrgStrikeWay *way;
	StrikeRules         rules;
	StrikeSide          again;
	guint               i;
	gdouble             half;
	gdouble             all;
	gboolean            broken;

	g_return_val_if_fail (self != NULL && side < 2u && mark != NULL, FALSE);
	memset (mark, 0, sizeof *mark);
	own = &self->sides[side];
	shape = &self->strikers[side];
	other = &self->strikers[1u - side];
	half = 0.5 * MIN (shape->width, shape->height);
	all = own->stuff.density * shape->width * shape->height * shape->thickness;
	broken = self->broken == (gint) side;
	/* the sums of the two are kept without their pointers */
	again = *own;
	again.about.layer = &again.layer;
	again.about.settings = NULL;
	_lrg_strike_read_rules (NULL, &rules);
	again.rules = &rules;
	again.open.own = shape;
	again.open.other = other;

	mark->mass_out = self->mass;
	mark->speed_out = fabs (self->after);
	mark->turn = self->after < 0.0 ? G_PI : 0.0;
	mark->diameter_out = 2.0 * other->radius;
	mark->length_out = other->thickness;
	mark->energy_in = self->energy;
	mark->energy_out = self->motion;
	mark->energy_layer = self->went[side];
	mark->energy_pieces = broken ? self->pieces : 0.0;
	mark->energy_projectile = MAX (mark->energy_in - mark->energy_out - mark->energy_layer - mark->energy_pieces, 0.0);
	mark->push = self->mass * (self->speed - self->after);
	mark->cost = G_MAXDOUBLE;

	way = lrg_strike_find_way (self, side, NULL);
	if (way == NULL)
		return FALSE;
	g_strlcpy (mark->name, way->name, sizeof mark->name);
	/* cracked through and through, and it still hangs together */
	mark->way = way->way == LRG_FAILURE_WAY_SHATTER && !broken ? LRG_FAILURE_WAY_CRACK : way->way;
	for (i = 0; i < self->ways->len; i++)
	{
		const LrgStrikeWay *it = &g_array_index (self->ways, LrgStrikeWay, i);

		if (it->side != side || !it->happened)
			continue;
		if (strcmp (it->name, "bend") == 0)
		{
			mark->dent_depth = MAX (mark->dent_depth, it->gone);
			mark->dent_radius = MIN (4.0 * self->radius + 3.0 * shape->thickness, half);
		}
		else if (it->way == LRG_FAILURE_WAY_DENT && it->gone > mark->depth)
		{
			mark->depth = MIN (it->gone, 0.95 * shape->thickness);
			mark->dent_depth = MAX (mark->dent_depth, mark->depth);
			mark->dent_radius = MAX (mark->dent_radius, MIN (self->radius, half));
		}
		else if (it->way == LRG_FAILURE_WAY_CRATER)
		{
			mark->crater_depth = MIN (it->gone, 0.95 * shape->thickness);
			mark->crater_radius = MIN (self->radius, half);
			mark->front_mass = MIN (own->stuff.density * it->took / MAX (MIN (own->pressure, own->met), 1.0), 0.5 * all);
			mark->piece_size = 0.5 * MIN (mark->crater_radius, MAX (mark->crater_depth, 1e-4));
		}
		else if (it->way == LRG_FAILURE_WAY_CRACK)
		{
			mark->cracks = MAX (mark->cracks, _lrg_failure_count_cracks (&again.about, &own->stuff, shape->thickness, self->speed));
			mark->crack_length = shape->form == LRG_STRIKER_PLATE && !shape->backed ? 2.0 * half : MIN (MAX (_lrg_strike_get_crack (&again, self->force), 2.0 * self->radius), 2.0 * half);
		}
	}
	if (broken)
	{
		mark->through = TRUE;
		if (own->stuff.stretch >= 0.01 && own->stuff.grain < 3.0)
		{
			mark->way = LRG_FAILURE_WAY_TEAR;
			mark->radius = mark->open_radius = mark->exit_radius = MIN (self->radius, half);
			mark->petals = 4;
		}
		else if (own->stuff.grain >= 3.0)
		{
			mark->way = LRG_FAILURE_WAY_SPLINTER;
			mark->cracks = 1;
			mark->radius = mark->open_radius = mark->exit_radius = MIN (self->radius, half);
			mark->split_width = MIN (2.0 * self->radius, 2.0 * half);
			mark->split_length = MIN (sqrt (own->stuff.grain) * mark->split_width, MAX (shape->width, shape->height));
			mark->back_mass = MIN (0.3 * own->stuff.density * shape->thickness * mark->split_width * mark->split_length, all);
			mark->scab_depth = 0.5 * shape->thickness;
			mark->scab_radius = 0.5 * mark->split_width;
			mark->piece_size = 0.2 * mark->split_width;
		}
		else
		{
			mark->way = LRG_FAILURE_WAY_SHATTER;
			mark->cracks = MAX (_lrg_failure_count_cracks (&again.about, &own->stuff, shape->thickness, self->speed), 3u);
			mark->crack_length = 2.0 * half;
			mark->radius = mark->open_radius = mark->exit_radius = half;
			mark->fragment_size = own->stuff.locked > 4e7 ? _lrg_failure_settings_k (NULL, FAILURE_K_CRUMB_SIZE) * 1e16 / (own->stuff.locked * own->stuff.locked) * MAX (shape->thickness / 0.006, 0.5)
			                                              : 2.0 * half * G_PI / mark->cracks;
			mark->front_mass = 0.0;
			mark->back_mass = all;
			mark->piece_size = 0.5 * mark->fragment_size;
		}
		mark->back_speed = mark->back_mass > 0.0 ? sqrt (2.0 * mark->energy_pieces / mark->back_mass) : 0.0;
	}
	/* what is less than a hair's breadth nobody sees */
	return broken || mark->dent_depth > 1e-6 || mark->crater_depth > 1e-6 || mark->cracks > 0 || mark->way == LRG_FAILURE_WAY_BUCKLE;
}
