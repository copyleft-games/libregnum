/* lrg-soft-heat.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What damping, bending and rubbing take from soft things, as warmth: where it arose, by the
 * heat capacity of what is there, on to its neighbours, and off into the air.
 *
 * Only what a MATERIAL loses counts.  What a step loses by being a step is no property of anything:
 * with it a coarse level would have hotter pillows than a fine one.  The test of the books
 * (tests/test-physics-ledger.c) has that in a row of its own.
 *
 * Off: there is no SoftHeat, and nothing here is called.
 */

#include "config.h"

#include "../core/lrg-detmath-private.h"
#include "../substance/lrg-make-level-private.h"
#include "../substance/lrg-substance-parts.h"
#include "lrg-soft-private.h"

#define AIR_HEAT  (10.0)     /* W/(m2 K) into still air with radiation: as lrg-condition.c has it */
#define ROOM      (293.15)
#define ANSWERS   (1.0)      /* K that the whole of it gets warmer before its material is asked anew: a new answer wakes it */

struct _SoftHeat
{
	guint    n;
	gdouble *holds;          /* J/K */
	gdouble *warm;           /* K above @start */
	gdouble *airs;           /* W/K into the air */
	gdouble *due;            /* J by element and cause, of this frame: only the island of an element writes it */
	guint   *links;          /* two elements each */
	gdouble *conducts;       /* W/K */
	guint    n_links;
	gdouble  share;          /* of what is lost that becomes warmth */
	gdouble  start;          /* K, as it was when it began to be counted */
	gdouble  around;         /* K */
	gdouble  told;           /* K that its material answers for */
	gdouble  sum[SOFT_LOST_KINDS];
	gdouble  handed;         /* J to what it rubbed on */
	gdouble  gone;           /* J into the air */
};

SoftHeat *
_lrg_soft_heat_new (gdouble share,
                    gdouble temperature,
                    gdouble around)
{
	SoftHeat *self = g_new0 (SoftHeat, 1);

	self->share = share;
	self->start = self->told = temperature;
	self->around = around;
	return self;
}

void
_lrg_soft_heat_free (SoftHeat *self)
{
	if (self == NULL)
		return;
	g_free (self->holds);
	g_free (self->warm);
	g_free (self->airs);
	g_free (self->due);
	g_free (self->links);
	g_free (self->conducts);
	g_free (self);
}

guint
_lrg_soft_heat_get_n (const SoftHeat *self)
{
	return self->n;
}

/* takes all four; what it held is there still: by element when they are as many, else evenly */
void
_lrg_soft_heat_lay_out (SoftHeat *self,
                        guint     n,
                        gdouble  *holds,
                        gdouble  *airs,
                        guint    *links,
                        gdouble  *conducts,
                        guint     n_links)
{
	gdouble *warm = g_new0 (gdouble, MAX (n, 1u));
	gdouble  held = 0.0, now = 0.0, all = 0.0;
	guint    i;

	for (i = 0; i < self->n; i++)
		held += self->holds[i] * self->warm[i];
	for (i = 0; i < n; i++)
	{
		holds[i] = MAX (holds[i], 0.0);
		all += holds[i];
		if (n == self->n)
			warm[i] = self->warm[i];
		now += holds[i] * warm[i];
	}
	for (i = 0; i < n && all > 0.0; i++)
		warm[i] += (held - now) / all;
	g_free (self->holds);
	g_free (self->warm);
	g_free (self->airs);
	g_free (self->due);
	g_free (self->links);
	g_free (self->conducts);
	self->n = n;
	self->holds = holds;
	self->airs = airs;
	self->warm = warm;
	self->due = g_new0 (gdouble, MAX (n, 1u) * SOFT_LOST_KINDS);
	self->links = links;
	self->conducts = conducts;
	self->n_links = n_links;
}

/* @joules may be below 0: a filling that turns round between two pushes gives a little back */
void
_lrg_soft_heat_add (SoftHeat *self,
                    guint     element,
                    SoftLost  why,
                    gdouble   joules)
{
	if (element < self->n && isfinite (joules))
		self->due[SOFT_LOST_KINDS * element + why] += self->share * joules;
}

/* What two exchange until both are as warm: the share of it that goes in @dt.  Never past that,
 * however long the step and however little one of them holds. */
static gdouble
exchange (gdouble warmer,
          gdouble holds_a,
          gdouble holds_b,
          gdouble conducts,
          gdouble dt)
{
	const gdouble both = holds_a * holds_b / (holds_a + holds_b);

	return both > 0.0 ? warmer * both * -lrg_det_expm1 (-conducts * dt / both) : 0.0;
}

void
_lrg_soft_heat_advance (SoftHeat *self,
                        gdouble   dt)
{
	guint i, k;

	for (i = 0; i < self->n; i++)
	{
		gdouble *due = self->due + SOFT_LOST_KINDS * i, all = 0.0;

		for (k = 0; k < SOFT_LOST_KINDS; k++)
			all += due[k];
		/* nothing gets colder by being pressed: what is given back waits for the next push */
		if (!(all > 0.0) || !(self->holds[i] > 0.0))
			continue;
		self->warm[i] += all / self->holds[i];
		for (k = 0; k < SOFT_LOST_KINDS; k++)
		{
			self->sum[k] += due[k];
			due[k] = 0.0;
		}
	}
	for (i = 0; i < self->n_links; i++)
	{
		const guint   a = self->links[2 * i], b = self->links[2 * i + 1u];
		const gdouble goes = self->warm[a] != self->warm[b] ? exchange (self->warm[a] - self->warm[b], self->holds[a], self->holds[b], self->conducts[i], dt) : 0.0;

		if (goes == 0.0)
			continue;
		self->warm[a] -= goes / self->holds[a];
		self->warm[b] += goes / self->holds[b];
	}
	for (i = 0; i < self->n; i++)
	{
		const gdouble over = self->start + self->warm[i] - self->around;
		gdouble       goes;

		if (over == 0.0 || !(self->holds[i] > 0.0))
			continue;
		goes = over * -lrg_det_expm1 (-self->airs[i] * dt / self->holds[i]);
		self->warm[i] -= goes;
		self->gone += goes * self->holds[i];
	}
}

void
_lrg_soft_heat_hand_over (SoftHeat *self,
                          gdouble   joules)
{
	self->handed += joules;
}

gdouble
_lrg_soft_heat_get_temperature (const SoftHeat *self,
                                guint           element)
{
	return self->start + (element < self->n ? self->warm[element] : 0.0);
}

/* K; @out_warmest: which, G_MAXUINT when there is none */
gdouble
_lrg_soft_heat_get_mean (const SoftHeat *self,
                         guint          *out_warmest)
{
	gdouble all = 0.0, holds = 0.0;
	guint   i, most = G_MAXUINT;

	for (i = 0; i < self->n; i++)
	{
		all += self->holds[i] * self->warm[i];
		holds += self->holds[i];
		if (self->holds[i] > 0.0 && (most == G_MAXUINT || self->warm[i] > self->warm[most]))
			most = i;
	}
	if (out_warmest != NULL)
		*out_warmest = most;
	return self->start + (holds > 0.0 ? all / holds : 0.0);
}

void
_lrg_soft_heat_get_books (const SoftHeat *self,
                          LrgSoftWarmth  *out)
{
	guint i;

	memset (out, 0, sizeof *out);
	out->damped = self->sum[SOFT_LOST_DAMPED];
	out->bent = self->sum[SOFT_LOST_BENT];
	out->rubbed = self->sum[SOFT_LOST_RUBBED];
	out->torn = self->sum[SOFT_LOST_TORN];
	out->handed = self->handed;
	out->gone = self->gone;
	for (i = 0; i < self->n; i++)
		out->held += self->holds[i] * self->warm[i];
}

/* ==== of a soft thing ==== */

static SoftHeat *
heat_of (LrgSoftThing *thing)
{
	return _lrg_soft_thing_look (thing)->heat;
}

/* how fast it takes up warmth at its face, J/(m2 K s^1/2) */
static gdouble
find_effusivity (LrgSoftThing *thing)
{
	const LrgStuff *stuff = _lrg_soft_thing_look (thing)->stuff;

	return sqrt (MAX (lrg_stuff_ask_or (stuff, "conductivity", 0.2) * lrg_stuff_ask_or (stuff, "density", 1000.0) * lrg_stuff_ask_or (stuff, "heat-capacity", 1500.0), 1e-6));
}

static LrgSoftThing *
thing_of (const SoftSide *side,
          guint          *out_element)
{
	switch (side->kind)
	{
	case SOFT_SIDE_CELL:
		*out_element = side->on.cell.cell;
		return LRG_SOFT_THING (side->on.cell.body);
	case SOFT_SIDE_STRAND:
		/* the last node has no piece after it */
		*out_element = side->on.strand.node + 1u < side->on.strand.strand->first + side->on.strand.strand->n ? side->on.strand.node : side->on.strand.node - 1u;
		return LRG_SOFT_THING (side->on.strand.rods);
	case SOFT_SIDE_BODY:
	case SOFT_SIDE_GRAIN:
	case SOFT_SIDE_NONE:
	default:
		return NULL;
	}
}

/* What a touch lost in a substep, @rubbed by friction and @torn by giving way.  Two that rub share it by
 * how fast each takes up warmth; what is hard, cloth or rope is taken to do that as fast as the
 * soft thing does, for the solver does not know what it is made of. */
void
_lrg_soft_heat_rub (const SoftTouch *touch,
                    gdouble          rubbed,
                    gdouble          torn)
{
	const SoftSide *sides[2] = { &touch->a, &touch->b };
	LrgSoftThing   *things[2];
	guint           at[2] = { 0, 0 }, i, soft = 2;
	gdouble         takes[2], share;

	for (i = 0; i < 2; i++)
		things[i] = thing_of (sides[i], &at[i]);
	if ((things[0] == NULL || heat_of (things[0]) == NULL) && (things[1] == NULL || heat_of (things[1]) == NULL))
		return;
	takes[0] = things[0] != NULL ? find_effusivity (things[0]) : find_effusivity (things[1]);
	takes[1] = things[1] != NULL ? find_effusivity (things[1]) : takes[0];
	share = takes[0] / (takes[0] + takes[1]);
	for (i = 0; i < 2; i++)
	{
		const gdouble mine = rubbed * (i == 0 ? share : 1.0 - share);

		if (things[i] == NULL)
			continue;
		if (heat_of (things[i]) != NULL)
		{
			_lrg_soft_heat_add (heat_of (things[i]), at[i], SOFT_LOST_RUBBED, mine);
			if (sides[i]->kind == SOFT_SIDE_CELL)
				soft = i;
			/* the other one has no books of its own */
			if (things[1u - i] == NULL || heat_of (things[1u - i]) == NULL)
				_lrg_soft_heat_add (heat_of (things[i]), at[i], SOFT_LOST_HANDED, rubbed - mine);
		}
	}
	if (torn > 0.0 && soft < 2)
		_lrg_soft_heat_add (heat_of (things[soft]), at[soft], SOFT_LOST_TORN, torn);
}

/* cubes: what each weighs by its corners, how much skin it has, and those beside it */
static void
lay_out_body (LrgSoftBody *body,
              SoftHeat    *heat)
{
	const LrgStuff     *stuff = _lrg_soft_thing_look (LRG_SOFT_THING (body))->stuff;
	const guint         n = body->n_cells;
	gdouble            *holds = g_new0 (gdouble, MAX (n, 1u)), *airs = g_new0 (gdouble, MAX (n, 1u));
	g_autofree guint   *shared = g_new0 (guint, body->n);
	GArray             *links = g_array_new (FALSE, FALSE, 2 * sizeof (guint)), *conducts = g_array_new (FALSE, FALSE, sizeof (gdouble));
	g_autoptr(GHashTable) faces = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	gdouble             capacity = lrg_stuff_ask_or (stuff, "heat-capacity", 1500.0), leads = lrg_stuff_ask_or (stuff, "conductivity", 0.2);
	guint               c, k, i;

	/* what is in a cover: a mean by weight, for each cube the same */
	if (body->stuffed != NULL && body->stuffed->fillings->len > 0)
	{
		gdouble mass = 0.0, warm = 0.0, room = 0.0, through = 0.0;

		for (i = 0; i < body->stuffed->fillings->len; i++)
		{
			LrgSoftFilling *filling = g_ptr_array_index (body->stuffed->fillings, i);
			const LrgStuff *its = lrg_soft_filling_get_stuff (filling);
			const gdouble   m = lrg_soft_filling_get_mass (filling), high = g_array_index (body->stuffed->heights, gdouble, i);

			mass += m;
			warm += m * lrg_stuff_ask_or (its, "heat-capacity", capacity);
			room += high;
			/* the air between springs leads no better than wadding */
			through += high * (lrg_soft_filling_get_kind (filling) == LRG_SOFT_FILLING_SPRINGS ? 0.1 : lrg_stuff_ask_or (its, "conductivity", 0.04));
		}
		if (mass > 0.0)
			capacity = warm / mass;
		if (room > 0.0)
			leads = through / room;
	}
	for (c = 0; c < n; c++)
		for (k = 0; k < 8; k++)
			shared[body->cells[8 * c + k]]++;
	for (c = 0; c < n; c++)
	{
		static const guint8 sides[6][4] = { { 0, 2, 4, 6 }, { 1, 3, 5, 7 }, { 0, 1, 4, 5 }, { 2, 3, 6, 7 }, { 0, 1, 2, 3 }, { 4, 5, 6, 7 } };
		guint               f;

		for (k = 0; k < 8; k++)
			holds[c] += capacity * body->mass[body->cells[8 * c + k]] / shared[body->cells[8 * c + k]];
		/* two that have a face in common have the lowest and the highest corner of it */
		for (f = 0; f < 6; f++)
		{
			gint64   name = ((gint64) body->cells[8 * c + sides[f][0]] << 32) | body->cells[8 * c + sides[f][3]];
			gpointer other;

			if (g_hash_table_lookup_extended (faces, &name, NULL, &other))
			{
				const guint   pair[2] = { GPOINTER_TO_UINT (other), c };
				const gdouble goes = leads * body->size;

				g_array_append_val (links, pair);
				g_array_append_val (conducts, goes);
			}
			else
				g_hash_table_insert (faces, g_memdup2 (&name, sizeof name), GUINT_TO_POINTER (c));
		}
	}
	for (i = 0; i < body->n_triangles; i++)
	{
		const guint *t = body->triangles + 3 * i;
		gdouble      p[3][3] = { { 0.0 } }, u[3], w[3], area[3];
		guint        j;

		for (j = 0; j < 3; j++)
			for (c = 0; c < 8; c++)
				for (k = 0; k < 3; k++)
					p[j][k] += body->shares[8 * t[j] + c] * body->rest[3 * body->cells[8 * body->in_cell[t[j]] + c] + k];
		for (k = 0; k < 3; k++)
		{
			u[k] = p[1][k] - p[0][k];
			w[k] = p[2][k] - p[0][k];
		}
		soft_cross (u, w, area);
		for (j = 0; j < 3; j++)
			airs[body->in_cell[t[j]]] += AIR_HEAT * soft_length (area) / 6.0;
	}
	i = conducts->len;
	_lrg_soft_heat_lay_out (heat, n, holds, airs, (guint *) (gpointer) g_array_free (links, FALSE), (gdouble *) (gpointer) g_array_free (conducts, FALSE), i);
}

/* pieces: the one after a node has its number */
static void
lay_out_rods (LrgSoftRods *rods,
              SoftHeat    *heat)
{
	const LrgStuff *stuff = _lrg_soft_thing_look (LRG_SOFT_THING (rods))->stuff;
	const gdouble   capacity = lrg_stuff_ask_or (stuff, "heat-capacity", 1500.0), leads = lrg_stuff_ask_or (stuff, "conductivity", 0.2);
	gdouble        *holds = g_new0 (gdouble, MAX (rods->n, 1u)), *airs = g_new0 (gdouble, MAX (rods->n, 1u)), *conducts = g_new0 (gdouble, MAX (rods->n, 1u));
	guint          *links = g_new0 (guint, 2 * MAX (rods->n, 1u)), n_links = 0, s, i;

	for (s = 0; s < rods->strands->len; s++)
	{
		const SoftStrand *strand = &g_array_index (rods->strands, SoftStrand, s);
		gdouble           all = 0.0, mass = 0.0;

		for (i = strand->first; i < strand->first + strand->n; i++)
		{
			mass += rods->mass[i];
			if (i + 1u < strand->first + strand->n)
				all += rods->length[i] * lrg_det_square (rods->radius[i] + rods->radius[i + 1u]);
		}
		for (i = strand->first; i + 1u < strand->first + strand->n; i++)
		{
			const gdouble r = 0.5 * (rods->radius[i] + rods->radius[i + 1u]), l = rods->length[i];

			holds[i] = capacity * mass * l * 4.0 * r * r / all;
			/* round, or a flat band */
			airs[i] = AIR_HEAT * 2.0 * G_PI * r * sqrt (0.5 * (1.0 + strand->flat * strand->flat)) * l;
			if (i + 2u < strand->first + strand->n)
			{
				links[2 * n_links] = i;
				links[2 * n_links + 1u] = i + 1u;
				conducts[n_links++] = leads * G_PI * r * r * strand->flat / (0.5 * (l + rods->length[i + 1u]));
			}
		}
	}
	_lrg_soft_heat_lay_out (heat, rods->n, holds, airs, links, conducts, n_links);
}

/* once a frame, also of what sleeps */
void
_lrg_soft_thing_warm (LrgSoftThing *thing,
                      gdouble       dt)
{
	SoftThing *it = _lrg_soft_thing_look (thing);
	SoftHeat  *heat = it->heat;
	guint      n, i;
	gdouble    mean;

	n = LRG_IS_SOFT_BODY (thing) ? LRG_SOFT_BODY (thing)->n_cells : LRG_SOFT_RODS (thing)->n;
	if (n != heat->n || it->heat_layout != (LRG_IS_SOFT_RODS (thing) ? LRG_SOFT_RODS (thing)->layout : 0u))
	{
		if (LRG_IS_SOFT_BODY (thing))
			lay_out_body (LRG_SOFT_BODY (thing), heat);
		else
			lay_out_rods (LRG_SOFT_RODS (thing), heat);
		it->heat_layout = LRG_IS_SOFT_RODS (thing) ? LRG_SOFT_RODS (thing)->layout : 0u;
	}
	/* what went to others is no warmth of its own */
	for (i = 0; i < heat->n; i++)
	{
		heat->handed += heat->due[SOFT_LOST_KINDS * i + SOFT_LOST_HANDED];
		heat->due[SOFT_LOST_KINDS * i + SOFT_LOST_HANDED] = 0.0;
	}
	_lrg_soft_heat_advance (heat, dt);
	mean = _lrg_soft_heat_get_mean (heat, NULL);
	if (fabs (mean - heat->told) > ANSWERS)
	{
		gdouble wetness = NAN;

		heat->told = mean;
		lrg_stuff_get_state (it->stuff, NULL, &wetness, NULL);
		lrg_soft_thing_set_state (thing, mean, wetness);
	}
}

/* ==== of a rope or a cloth ==== */

void
_lrg_soft_lump_clear (SoftLump *self)
{
	g_clear_pointer (&self->heat, _lrg_soft_heat_free);
	self->seen = 0.0;
	self->asked = 0;
}

void
_lrg_soft_lump_follow (SoftLump *self,
                       GObject  *thing,
                       gdouble   holds,
                       gdouble   skin,
                       gdouble   rubbed,
                       gdouble   dt)
{
	const guint now = lrg_substance_parts_get_generation () + 1u;

	if (self->asked != now)
	{
		const gdouble share = _lrg_make_ask_losses (thing);

		self->asked = now;
		if (share <= 0.0)
			g_clear_pointer (&self->heat, _lrg_soft_heat_free);
		else if (self->heat != NULL)
			self->heat->share = share;
		else
		{
			gdouble *own = g_new (gdouble, 1), *airs = g_new (gdouble, 1);

			*own = holds;
			*airs = AIR_HEAT * skin;
			self->heat = _lrg_soft_heat_new (share, ROOM, ROOM);
			_lrg_soft_heat_lay_out (self->heat, 1, own, airs, NULL, NULL, 0);
			self->seen = rubbed;
		}
	}
	if (self->heat == NULL)
		return;
	_lrg_soft_heat_add (self->heat, 0, SOFT_LOST_RUBBED, 0.5 * MAX (rubbed - self->seen, 0.0));
	_lrg_soft_heat_hand_over (self->heat, 0.5 * MAX (rubbed - self->seen, 0.0));
	self->seen = rubbed;
	_lrg_soft_heat_advance (self->heat, dt);
}

gdouble
_lrg_soft_lump_get_temperature (const SoftLump *self)
{
	return self->heat != NULL ? _lrg_soft_heat_get_temperature (self->heat, 0) : ROOM;
}

/* ==== asking ==== */

G_DEFINE_BOXED_TYPE (LrgSoftWarmth, lrg_soft_warmth, lrg_soft_warmth_copy, lrg_soft_warmth_free)

LrgSoftWarmth *
lrg_soft_warmth_copy (const LrgSoftWarmth *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_soft_warmth_free (LrgSoftWarmth *self)
{
	g_free (self);
}

void
lrg_soft_thing_set_warms (LrgSoftThing *self,
                          gdouble       share)
{
	SoftThing *it;
	gdouble    temperature = NAN;

	g_return_if_fail (LRG_IS_SOFT_THING (self));
	it = _lrg_soft_thing_look (self);
	share = isfinite (share) ? CLAMP (share, 0.0, 1.0) : 0.0;
	if (share <= 0.0)
	{
		g_clear_pointer (&it->heat, _lrg_soft_heat_free);
		return;
	}
	if (it->heat != NULL)
	{
		it->heat->share = share;
		return;
	}
	lrg_stuff_get_state (it->stuff, &temperature, NULL, NULL);
	temperature = isfinite (temperature) ? temperature : ROOM;
	it->heat = _lrg_soft_heat_new (share, temperature, ROOM);
	_lrg_soft_thing_warm (self, 0.0);
}

gdouble
lrg_soft_thing_get_warms (LrgSoftThing *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_THING (self), 0.0);
	return heat_of (self) != NULL ? heat_of (self)->share : 0.0;
}

void
lrg_soft_thing_set_surroundings (LrgSoftThing *self,
                                 gdouble       temperature)
{
	g_return_if_fail (LRG_IS_SOFT_THING (self));
	if (heat_of (self) != NULL && isfinite (temperature))
		heat_of (self)->around = MAX (temperature, 0.0);
}

gdouble
lrg_soft_thing_get_temperature (LrgSoftThing *self,
                                gfloat       *out_warmest,
                                gfloat       *out_place)
{
	SoftThing *it;
	guint      most;
	gdouble    mean = NAN;
	gfloat     warmest;
	guint      k, c;

	g_return_val_if_fail (LRG_IS_SOFT_THING (self), ROOM);
	it = _lrg_soft_thing_look (self);
	if (out_place != NULL)
		out_place[0] = out_place[1] = out_place[2] = 0.0f;
	if (it->heat == NULL)
	{
		lrg_stuff_get_state (it->stuff, &mean, NULL, NULL);
		mean = isfinite (mean) ? mean : ROOM;
		if (out_warmest != NULL)
			*out_warmest = (gfloat) mean;
		return mean;
	}
	mean = _lrg_soft_heat_get_mean (it->heat, &most);
	warmest = (gfloat) (most != G_MAXUINT ? _lrg_soft_heat_get_temperature (it->heat, most) : mean);
	if (out_warmest != NULL)
		*out_warmest = warmest;
	for (k = 0; k < 3 && out_place != NULL && most != G_MAXUINT; k++)
	{
		if (LRG_IS_SOFT_BODY (self))
			for (c = 0; c < 8; c++)
				out_place[k] += (gfloat) (0.125 * LRG_SOFT_BODY (self)->x[3 * LRG_SOFT_BODY (self)->cells[8 * most + c] + k]);
		else
			out_place[k] = (gfloat) (0.5 * (LRG_SOFT_RODS (self)->x[3 * most + k] + LRG_SOFT_RODS (self)->x[3 * most + 3u + k]));
	}
	return mean;
}

void
lrg_soft_thing_get_warmth (LrgSoftThing  *self,
                           LrgSoftWarmth *out)
{
	g_return_if_fail (LRG_IS_SOFT_THING (self) && out != NULL);
	memset (out, 0, sizeof *out);
	if (heat_of (self) != NULL)
		_lrg_soft_heat_get_books (heat_of (self), out);
}
