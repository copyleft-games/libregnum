/* lrg-flame-plume.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Each puff is a slice of the plume.  It is lifted by its heat, draws air in through its side
 * and so gets wider, cooler and slower: Morton, Taylor and Turner 1956 for one that stands,
 * Briggs 1969 for one that the wind bends.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../audio/lrg-audio-dsp-private.h"
#include "../automotive/lrg-smoke-draw-private.h"
#include "lrg-flame-plume-private.h"

#define MOST     600u
#define SOURCES  8u
#define LASTS    70.0f        /* s */
#define REACH    900.0f       /* m that it is seen from */

typedef struct
{
	gfloat at[3];
	gfloat up;                /* m/s */
	gfloat radius;
	gfloat age;
	gfloat length;            /* m/s-free: how long a slice of time it is, s */
	gfloat flux;              /* m4/s3: what lifts it */
	gfloat smoke;             /* kg/s */
	gfloat dark;
	gfloat seed;
	guint  number;          /* of all there were */
	gfloat sway[2];
	gfloat thick;
} Puff;

struct _LrgFlamePlume
{
	LrgComponent parent_instance;

	GArray    *puffs;         /* Puff, the oldest first */
	guint          given;       /* puffs there were */
	guint          every;       /* 1: each is drawn; else one of so many, as much thicker */
	SmokeDraw *draw;
	guint64    rng;
	gfloat     due[SOURCES];
};

G_DEFINE_FINAL_TYPE (LrgFlamePlume, _lrg_flame_plume, LRG_TYPE_COMPONENT)

static gfloat
luck (LrgFlamePlume *self)
{
	return (gfloat) lrg_dsp_rng_unit (&self->rng);
}

void
_lrg_flame_plume_give (LrgFlamePlume   *self,
                       guint            source,
                       const FlameFume *fume,
                       gfloat           dt)
{
	const gfloat shade = 0.3f * fume->color[0] + 0.6f * fume->color[1] + 0.1f * fume->color[2];
	/* a puff a sixth as long as the plume is wide */
	const gfloat every = CLAMP (0.35f * fume->radius / MAX (fume->up, 0.5f), 0.04f, 0.3f);
	Puff         puff;

	source = MIN (source, SOURCES - 1u);
	self->due[source] -= dt;
	if (self->due[source] > 0.0f || !(fume->smoke > 1e-7))
		return;
	self->due[source] = every;
	memset (&puff, 0, sizeof puff);
	memcpy (puff.at, fume->at, sizeof puff.at);
	puff.up = fume->up;
	puff.radius = MAX (fume->radius, 0.05f);
	puff.length = every;
	/* g Q / (pi cp rho T) */
	puff.flux = (gfloat) (9.81 * MAX (fume->watts, 0.0) / (G_PI * 1005.0 * 1.2 * 293.15));
	puff.smoke = (gfloat) fume->smoke;
	/* what is drawn is as light as smoke of tires, 0.86, less 0.95 of @dark; mist is whiter */
	puff.dark = shade < 0.75f ? (1.0f - shade / 0.86f) / 0.95f : -0.5f * (shade - 0.75f) / 0.25f;
	puff.dark = CLAMP (puff.dark, -0.5f, 1.0f);
	/* light goes from drop to drop in such smoke, and all of it comes out again */
	if (fume->pale)
		puff.dark = -MIN (shade / 0.86f, 1.0f);
	puff.seed = 64.0f * luck (self);
	/* what comes out of a wide side does not come out of one point */
	puff.at[0] += 1.1f * puff.radius * (luck (self) - 0.5f);
	puff.at[1] += 0.7f * puff.radius * (luck (self) - 0.5f);
	puff.at[2] += 1.1f * puff.radius * (luck (self) - 0.5f);
	puff.sway[0] = 2.0f * luck (self) - 1.0f;
	puff.sway[1] = 2.0f * luck (self) - 1.0f;
	puff.number = self->given++;
	if (self->puffs->len >= MOST)
		g_array_remove_index (self->puffs, 0);
	g_array_append_val (self->puffs, puff);
}

void
_lrg_flame_plume_step (LrgFlamePlume *self,
                       const gfloat  *wind,
                       gfloat         dt)
{
	guint i;

	for (i = self->puffs->len; i-- > 0u;)
	{
		Puff        *puff = &g_array_index (self->puffs, Puff, i);
		const gfloat blows = hypotf (wind[0], wind[2]);
		const gfloat speed = MAX (hypotf (puff->up, blows), 0.15f);
		/* one that stands draws in 0.12 of its speed, one that lies in the wind 0.6 */
		const gfloat takes = 0.12f + 0.48f * blows / (blows + puff->up + 0.1f);
		const gfloat grows = takes * MAX (puff->up, 0.0f) + 0.05f * blows + 0.05f;
		const gfloat square = puff->radius * puff->radius;
		const gfloat lifts = puff->flux / (square * speed);
		/* what comes in has to be lifted too */
		const gfloat drags = 2.0f * grows / puff->radius;

		puff->up = (puff->up + lifts * dt) / (1.0f + drags * dt);
		puff->radius += grows * dt;
		puff->at[0] += (wind[0] + 0.22f * speed * puff->sway[0] * sinf (0.9f * puff->age + 6.0f * puff->sway[1])) * dt;
		puff->at[1] += (puff->up + wind[1]) * dt;
		puff->at[2] += (wind[2] + 0.22f * speed * puff->sway[1] * cosf (0.7f * puff->age + 6.0f * puff->sway[0])) * dt;
		puff->age += dt;
		/* the light that a line through the plume loses, by the smoke on it; 1 kg takes 8700 m2 when it is
		 * soot (Mulholland 2000).  Puffs behind each other share it. */
		puff->thick = 8700.0f * puff->smoke * puff->length / (4.0f * square);
		if (puff->age > LASTS || puff->thick < 0.004f)
			g_array_remove_index (self->puffs, i);
	}
}

void
_lrg_flame_plume_set_every (LrgFlamePlume *self,
                            guint          every)
{
	self->every = MAX (every, 1u);
	_lrg_smoke_draw_set_soft (self->draw, every <= 2u);
}

guint
_lrg_flame_plume_get_count (LrgFlamePlume *self)
{
	return self->puffs->len;
}

gboolean
_lrg_flame_plume_get_puff (LrgFlamePlume *self,
                           guint          back,
                           gfloat        *out_at,
                           gfloat        *out_radius)
{
	const Puff *puff;

	if (back >= self->puffs->len)
		return FALSE;
	puff = &g_array_index (self->puffs, Puff, self->puffs->len - 1u - back);
	memcpy (out_at, puff->at, sizeof puff->at);
	*out_radius = puff->radius;
	return TRUE;
}

static void
collect_render (LrgComponent  *component,
                LrgRenderList *list)
{
	LrgFlamePlume *self = LRG_FLAME_PLUME (component);
	guint          i;

	if (self->puffs->len == 0)
		return;
	_lrg_smoke_draw_begin (self->draw);
	for (i = 0; i < self->puffs->len; i++)
	{
		const Puff  *one = &g_array_index (self->puffs, Puff, i);
		const gfloat in = CLAMP (one->age / 0.15f, 0.0f, 1.0f), out = CLAMP ((LASTS - one->age) / 15.0f, 0.0f, 1.0f);
		SmokePuff    puff;

		if (one->number % self->every != 0)
			continue;
		memset (&puff, 0, sizeof puff);
		memcpy (puff.place, one->at, sizeof puff.place);
		puff.radius = 1.25f * one->radius;
		/* a puff is thinner beside its middle than there: together as much as the plume has */
		puff.thick = MIN (1.7f * one->thick * (gfloat) self->every, one->dark < 0.2f ? 1.3f : 1.7f) * in * out;
		puff.dark = one->dark;
		puff.seed = one->seed + 0.12f * one->age;
		_lrg_smoke_draw_add (self->draw, &puff);
	}
	_lrg_smoke_draw_collect (self->draw, component, list, REACH);
}

static void
finalize (GObject *object)
{
	LrgFlamePlume *self = LRG_FLAME_PLUME (object);

	g_array_unref (self->puffs);
	g_clear_pointer (&self->draw, _lrg_smoke_draw_free);
	G_OBJECT_CLASS (_lrg_flame_plume_parent_class)->finalize (object);
}

static void
_lrg_flame_plume_class_init (LrgFlamePlumeClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = finalize;
	LRG_COMPONENT_CLASS (klass)->collect_render = collect_render;
}

static void
_lrg_flame_plume_init (LrgFlamePlume *self)
{
	self->puffs = g_array_new (FALSE, FALSE, sizeof (Puff));
	self->every = 1;
	self->draw = _lrg_smoke_draw_new ();
	_lrg_smoke_draw_set_lamps (self->draw, 0.12f);
	_lrg_smoke_draw_set_as_surfaces (self->draw);
	self->rng = 0x706c756d65ull;
}

LrgFlamePlume *
_lrg_flame_plume_new (void)
{
	return g_object_new (FLAME_TYPE_PLUME, NULL);
}
