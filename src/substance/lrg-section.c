/* lrg-section.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSection.
 */

#include "config.h"

#include <math.h>

#include "lrg-grain.h"
#include "lrg-make-private.h"
#include "lrg-section.h"

#define PER_LAYER 24u               /* fibres of a layer that is alone */
#define MOST      400u

typedef struct
{
	gdouble  z;                     /* m above the lower face */
	gdouble  high;                  /* its own height */
	gdouble  area;
	gdouble  stiffness;
	gdouble  yield;                 /* Pa; HUGE_VAL: none */
	gdouble  hardens;               /* Pa of stress by strain when it yields */
	gdouble  tears;                 /* Pa at which it breaks when it is brittle, without a flaw */
	gdouble  most;                  /* strain it tears at when it is not */
	gdouble  crushes;               /* Pa it is pressed with at most */
	gdouble  crushed;               /* strain, below 0, where it is dust; -HUGE_VAL: never */
	gdouble  toughness;             /* Pa m1/2 */
	gdouble  flaw;                  /* m */
	gdouble  plastic;               /* strain that has stayed */
	gdouble  worn;                  /* all of the strain that has gone into that */
	guint    layer;
	gboolean torn;                  /* bears no pull */
	gboolean gone;                  /* bears nothing */
} Fibre;

struct _LrgSection
{
	GArray  *fibres;                /* Fibre, from below; bars where they lie */
	gdouble  thickness;
	guint    n_layers;
};

G_DEFINE_BOXED_TYPE (LrgSection, lrg_section, lrg_section_copy, lrg_section_free)

LrgSection *
lrg_section_new (void)
{
	LrgSection *self = g_new0 (LrgSection, 1);

	self->fibres = g_array_new (FALSE, TRUE, sizeof (Fibre));
	return self;
}

LrgSection *
lrg_section_copy (const LrgSection *self)
{
	LrgSection *copy;

	g_return_val_if_fail (self != NULL, NULL);
	copy = g_new (LrgSection, 1);
	*copy = *self;
	copy->fibres = g_array_copy (self->fibres);
	return copy;
}

void
lrg_section_free (LrgSection *self)
{
	if (self == NULL)
		return;
	g_array_unref (self->fibres);
	g_free (self);
}

static void
read_fibre (Fibre          *f,
            const LrgStuff *stuff,
            gdouble         angle)
{
	const gdouble ratio = make_within (lrg_stuff_ask_or (stuff, "grain-ratio", 1.0), 1e-4, 1.0);
	const gdouble s2 = sin (angle) * sin (angle);
	LrgGrain      grain;
	gdouble       breaks;
	gdouble       yields;

	lrg_grain_read (&grain, stuff);
	f->stiffness = lrg_grain_get_stiffness (&grain, angle);
	f->tears = lrg_grain_get_strength (&grain, angle, FALSE, NULL);
	f->crushes = lrg_grain_get_strength (&grain, angle, TRUE, NULL);
	breaks = make_within (lrg_stuff_ask_or (stuff, "strain-at-break", 0.0), 0.0, 20.0);
	yields = lrg_stuff_ask_or (stuff, "yield-strength", NAN);
	f->yield = HUGE_VAL;
	f->most = HUGE_VAL;
	f->crushed = -HUGE_VAL;
	if (breaks >= 0.01)
	{
		yields = make_within (isfinite (yields) ? MIN (yields * f->tears / grain.tension, f->tears) : f->tears, 1.0, 1e13);
		if (breaks > 1.05 * f->tears / f->stiffness)
		{
			f->yield = yields;
			f->hardens = (f->tears - yields) / (breaks - f->tears / f->stiffness);
			/* the slope against all of the strain, made one against its plastic part */
			f->hardens = MAX (f->hardens, 1e-5 * f->stiffness);
			f->most = breaks;
			f->tears = HUGE_VAL;
			f->crushes = HUGE_VAL;
		}
	}
	if (isfinite (f->crushes))
		/* concrete is crushed at 3.5 times the strain at which its strength is
		 * reached (0.0035, Eurocode 2); others are taken alike */
		f->crushed = -3.5 * f->crushes / f->stiffness;
	/* a crack has to cut the fibres, or runs between them */
	f->toughness = make_within (lrg_stuff_ask_or (stuff, "toughness", HUGE_VAL), 1.0, HUGE_VAL) / (ratio * (1.0 - s2) + s2);
	f->flaw = make_within (lrg_stuff_ask_or (stuff, "roughness-depth", 5e-5), 5e-5, 0.01);
}

void
lrg_section_add_layer (LrgSection     *self,
                       const LrgStuff *stuff,
                       gdouble         thickness,
                       gdouble         width,
                       gdouble         angle)
{
	const guint n = self != NULL && self->n_layers >= 6u ? 6u : self != NULL && self->n_layers > 0 ? 12u : PER_LAYER;
	Fibre       f = { 0 };
	guint       i;

	g_return_if_fail (self != NULL && stuff != NULL);
	if (!(thickness > 0.0) || !(width > 0.0) || !isfinite (thickness) || !isfinite (width) || self->fibres->len + n > MOST)
		return;
	read_fibre (&f, stuff, isfinite (angle) ? angle : 0.0);
	f.high = thickness / n;
	f.area = f.high * width;
	f.layer = self->n_layers++;
	for (i = 0; i < n; i++)
	{
		f.z = self->thickness + (i + 0.5) * f.high;
		g_array_append_val (self->fibres, f);
	}
	self->thickness += thickness;
}

void
lrg_section_add_bars (LrgSection     *self,
                      const LrgStuff *stuff,
                      gdouble         height,
                      gdouble         area)
{
	Fibre f = { 0 };

	g_return_if_fail (self != NULL && stuff != NULL);
	if (!(area > 0.0) || !isfinite (area) || !isfinite (height) || self->fibres->len >= MOST)
		return;
	read_fibre (&f, stuff, 0.0);
	f.z = height;
	f.area = area;
	f.layer = self->n_layers++;
	g_array_append_val (self->fibres, f);
}

gdouble
lrg_section_get_thickness (const LrgSection *self)
{
	g_return_val_if_fail (self != NULL, 0.0);
	return self->thickness;
}

static gdouble
stress_of (const Fibre *f,
           gdouble      strain)
{
	gdouble stress;

	if (f->gone)
		return 0.0;
	stress = f->stiffness * (strain - f->plastic);
	if (stress > 0.0 && f->torn)
		return 0.0;
	if (isfinite (f->yield))
	{
		const gdouble now = f->yield + f->hardens * f->worn;
		const gdouble over = fabs (stress) - now;

		if (over > 0.0)
			stress = copysign (now + over * f->hardens / (f->stiffness + f->hardens), stress);
	}
	return MAX (stress, -f->crushes);
}

/* The strain of the lower face at which the pull is @pull. */
static gdouble
find_strain (const LrgSection *self,
             gdouble           curvature,
             gdouble           pull,
             gdouble          *out_moment)
{
	const Fibre *f = (const Fibre *) (gpointer) self->fibres->data;
	gdouble      bend = fabs (curvature) * self->thickness;
	gdouble      low;
	gdouble      high;
	gdouble      middle = 0.0;
	gdouble      moment = 0.0;
	gdouble      soft = 0.0;
	guint        i;
	guint        k;

	for (i = 0; i < self->fibres->len; i++)
	{
		soft += f[i].stiffness * f[i].area;
		bend = MAX (bend, fabs (f[i].plastic) + fabs (curvature) * self->thickness);
	}
	bend += 1e-9 + 100.0 * fabs (pull) / MAX (soft, 1e-9);
	low = -bend;
	high = bend;
	for (k = 0; k < 60; k++)
	{
		gdouble sum = -pull;

		middle = 0.5 * (low + high);
		for (i = 0; i < self->fibres->len; i++)
			sum += stress_of (&f[i], middle - curvature * f[i].z) * f[i].area;
		if (sum > 0.0)
			high = middle;
		else
			low = middle;
		if (high - low < 1e-13 + 1e-12 * bend)
			break;
	}
	for (i = 0; i < self->fibres->len; i++)
		moment -= stress_of (&f[i], middle - curvature * f[i].z) * f[i].area * (f[i].z - 0.5 * self->thickness);
	if (out_moment != NULL)
		*out_moment = moment;
	return middle;
}

/* How deep the crack is that ends at a fibre, along its own layer. */
static gdouble
crack_at (const LrgSection *self,
          guint             at)
{
	const Fibre *f = (const Fibre *) (gpointer) self->fibres->data;
	gdouble      deepest = 0.0;
	gint         way;

	for (way = -1; way <= 1; way += 2)
	{
		gdouble deep = 0.0;
		gint    i;

		for (i = (gint) at + way; i >= 0 && i < (gint) self->fibres->len; i += way)
		{
			if (f[i].high <= 0.0)
				continue;       /* a bar beside it */
			if (f[i].layer != f[at].layer || !f[i].torn)
				break;
			deep += f[i].high;
		}
		deepest = MAX (deepest, deep);
	}
	return deepest;
}

/* Bends it to @curvature: with @pull along it when @given is NULL, else strained so
 * that its lower face is at *@given.  Says the moment and the pull that takes. */
static void
settle (LrgSection    *self,
        gdouble        curvature,
        gdouble        pull,
        const gdouble *given,
        gdouble       *out_moment,
        gdouble       *out_pull)
{
	gdouble moment = 0.0;
	gdouble strain = 0.0;
	Fibre  *f = (Fibre *) (gpointer) self->fibres->data;
	guint   round;
	guint   i;

	for (round = 0; round < 2u * MOST; round++)
	{
		gdouble worst = 1.0;
		guint   which = G_MAXUINT;

		strain = given != NULL ? *given : find_strain (self, curvature, pull, &moment);
		/* the one that is worst off goes first, then all is worked out again */
		for (i = 0; i < self->fibres->len; i++)
		{
			const gdouble e = strain - curvature * f[i].z;
			const gdouble stress = stress_of (&f[i], e);
			gdouble       load;

			if (f[i].gone)
				continue;
			if (stress > 0.0)
			{
				const gdouble flaw = MAX (f[i].flaw, crack_at (self, i));
				/* a crack begins at the edge of it, not in its middle */
				const gdouble edge = stress + 0.5 * fabs (curvature) * f[i].high * (isfinite (f[i].yield) ? 0.0 : f[i].stiffness);

				load = MAX (edge / f[i].tears, edge * 1.12 * sqrt (G_PI * flaw) / f[i].toughness);
				load = MAX (load, (e - f[i].plastic + f[i].worn) / f[i].most);
			}
			else
				load = e < 0.0 ? e / f[i].crushed : 0.0;
			if (load > worst)
			{
				worst = load;
				which = i;
			}
		}
		if (which == G_MAXUINT)
			break;
		if (strain - curvature * f[which].z < 0.0 && stress_of (&f[which], strain - curvature * f[which].z) <= 0.0)
			f[which].gone = TRUE;
		f[which].torn = TRUE;
	}
	if (out_pull != NULL)
	{
		*out_pull = 0.0;
		for (i = 0; i < self->fibres->len; i++)
			*out_pull += stress_of (&f[i], strain - curvature * f[i].z) * f[i].area;
	}
	for (i = 0; i < self->fibres->len; i++)
	{
		const gdouble e = strain - curvature * f[i].z;
		gdouble       stays;

		if (f[i].gone || (f[i].torn && e > f[i].plastic))
			continue;
		stays = e - stress_of (&f[i], e) / f[i].stiffness;
		f[i].worn += fabs (stays - f[i].plastic);
		f[i].plastic = stays;
	}
	if (out_moment != NULL)
		*out_moment = moment;
}

gdouble
lrg_section_bend (LrgSection *self,
                  gdouble     curvature,
                  gdouble     pull,
                  gdouble    *out_broken)
{
	gdouble before;
	gdouble moment = 0.0;

	if (out_broken != NULL)
		*out_broken = 0.0;
	g_return_val_if_fail (self != NULL, 0.0);
	if (self->fibres->len == 0 || !isfinite (curvature) || !isfinite (pull))
		return 0.0;
	curvature = CLAMP (curvature, -1e7, 1e7);
	before = lrg_section_get_broken (self);
	settle (self, curvature, pull, NULL, &moment, NULL);
	if (out_broken != NULL)
		*out_broken = MAX (lrg_section_get_broken (self) - before, 0.0);
	return moment;
}

gdouble
lrg_section_stretch (LrgSection *self,
                     gdouble     strain,
                     gdouble    *out_broken)
{
	gdouble before;
	gdouble pull = 0.0;

	if (out_broken != NULL)
		*out_broken = 0.0;
	g_return_val_if_fail (self != NULL, 0.0);
	if (self->fibres->len == 0 || !isfinite (strain))
		return 0.0;
	strain = CLAMP (strain, -100.0, 100.0);
	before = lrg_section_get_broken (self);
	settle (self, 0.0, 0.0, &strain, NULL, &pull);
	if (out_broken != NULL)
		*out_broken = MAX (lrg_section_get_broken (self) - before, 0.0);
	return pull;
}

gdouble
lrg_section_get_curvature (const LrgSection *self,
                           gdouble           moment,
                           gboolean         *out_holds)
{
	gdouble  step;
	gdouble  low;
	gdouble  high;
	gdouble  now;
	gdouble  stiff;
	gboolean holds = TRUE;
	guint    i;

	if (out_holds != NULL)
		*out_holds = FALSE;
	g_return_val_if_fail (self != NULL, 0.0);
	stiff = lrg_section_get_stiffness (self);
	if (stiff <= 0.0 || !isfinite (moment))
		return 0.0;
	/* what plastic strain has made of it is the largest that may be needed */
	step = 0.0;
	for (i = 0; i < self->fibres->len; i++)
		step = MAX (step, fabs (g_array_index (self->fibres, Fibre, i).plastic));
	step = 2.0 * step / MAX (self->thickness, 1e-9) + 4.0 * fabs (moment) / stiff + 1e-9;
	low = -step;
	high = step;
	for (i = 0; i < 24; i++)
	{
		find_strain (self, high, 0.0, &now);
		if (now >= moment)
			break;
		high += step;
		step *= 2.0;
	}
	holds = i < 24;
	step = high;
	for (i = 0; i < 24; i++)
	{
		find_strain (self, low, 0.0, &now);
		if (now <= moment)
			break;
		low -= step;
		step *= 2.0;
	}
	holds = holds && i < 24;
	for (i = 0; i < 50; i++)
	{
		const gdouble middle = 0.5 * (low + high);

		find_strain (self, middle, 0.0, &now);
		if (now > moment)
			high = middle;
		else
			low = middle;
	}
	if (out_holds != NULL)
	{
		/* it may tear on the way there */
		g_autoptr(LrgSection) tried = lrg_section_copy (self);

		now = lrg_section_bend (tried, 0.5 * (low + high), 0.0, NULL);
		*out_holds = holds && fabs (now - moment) <= 0.02 * fabs (moment) + 1e-9;
	}
	return 0.5 * (low + high);
}

gdouble
lrg_section_get_stiffness (const LrgSection *self)
{
	gdouble sum = 0.0;
	gdouble first = 0.0;
	gdouble second = 0.0;
	guint   i;

	g_return_val_if_fail (self != NULL, 0.0);
	for (i = 0; i < self->fibres->len; i++)
	{
		const Fibre  *f = &g_array_index (self->fibres, Fibre, i);
		const gdouble k = f->gone || f->torn ? 0.0 : f->stiffness * f->area;

		sum += k;
		first += k * f->z;
		second += k * (f->z * f->z + f->high * f->high / 12.0);
	}
	return sum > 0.0 ? second - first * first / sum : 0.0;
}

gdouble
lrg_section_get_strength (const LrgSection *self,
                          gdouble          *out_first)
{
	g_autoptr(LrgSection) tried = NULL;
	gdouble               most = 0.0;
	gdouble               first;
	gdouble               middle = 0.0;
	gdouble               sum = 0.0;
	gdouble               stiff;
	gdouble               bend = HUGE_VAL;
	guint                 i;

	if (out_first != NULL)
		*out_first = 0.0;
	g_return_val_if_fail (self != NULL, 0.0);
	stiff = lrg_section_get_stiffness (self);
	if (stiff <= 0.0)
		return 0.0;
	tried = lrg_section_copy (self);
	/* While all is elastic strain goes in a straight line through the middle of
	 * its stiffness: where that line first meets what a layer bears. */
	for (i = 0; i < self->fibres->len; i++)
	{
		const Fibre  *f = &g_array_index (self->fibres, Fibre, i);
		const gdouble k = f->gone || f->torn ? 0.0 : f->stiffness * f->area;

		middle += k * f->z;
		sum += k;
	}
	middle /= sum;
	for (i = 0; i < self->fibres->len; i++)
	{
		const Fibre  *f = &g_array_index (self->fibres, Fibre, i);
		const gdouble out = fabs (f->z - middle) + 0.5 * f->high;
		const gdouble pulls = MIN (MIN (f->yield, f->tears), f->toughness / (1.12 * sqrt (G_PI * MAX (f->flaw, crack_at (self, i)))));

		if (!f->gone && !f->torn)
			bend = MIN (bend, (f->z < middle ? pulls : MIN (f->yield, f->crushes)) / (f->stiffness * out));
	}
	first = bend * stiff;
	bend *= 0.98;
	for (i = 0; i < 400 && isfinite (bend); i++)
	{
		const gdouble moment = lrg_section_bend (tried, bend, 0.0, NULL);

		most = MAX (most, moment);
		/* what is cracked may bear more again when its bars are strained */
		if (moment < 1e-3 * most)
			break;
		bend *= 1.02;
	}
	if (out_first != NULL)
		*out_first = MIN (first, most);
	return most;
}

gdouble
lrg_section_get_broken (const LrgSection *self)
{
	gdouble all = 0.0;
	gdouble gone = 0.0;
	guint   i;

	g_return_val_if_fail (self != NULL, 0.0);
	for (i = 0; i < self->fibres->len; i++)
	{
		const Fibre *f = &g_array_index (self->fibres, Fibre, i);

		all += f->area;
		if (f->torn || f->gone)
			gone += f->area;
	}
	return all > 0.0 ? gone / all : 0.0;
}
