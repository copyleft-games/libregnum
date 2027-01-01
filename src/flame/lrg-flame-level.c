/* lrg-flame-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-flow-component-private.h"
#include "../air/lrg-air-pulse.h"
#include "../air/lrg-air-sound-bus.h"
#include "../air/lrg-air-surface-component.h"
#include "../air/lrg-air-smoke-private.h"
#include "../audio/lrg-audio-dsp-private.h"
#include "../core/lrg-math3d.h"
#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-physics-shape.h"
#include "../substance/lrg-substance-parts.h"
#include "../world3d/components/lrg-light-component.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-flame-component.h"
#include "lrg-flame-embers-private.h"
#include "lrg-flame-level-private.h"
#include "../fight/lrg-trail.h"
#include "lrg-smoke-veil.h"
#include "lrg-flame-plume-private.h"
#include "lrg-flame-private.h"
#include "lrg-flame-sound.h"
#include "lrg-open-air.h"
#include "../explosive/lrg-casing.h"
#include "../explosive/lrg-snuff.h"

#define FLAME_LOG_DOMAIN "Libregnum-Flame"
#define MOST_BOXES   6u
/* m that a charge clears of smoke, by the root of its kilograms.  Set by how it should look, 3.5 m
 * for a hand grenade: its gas alone would push the smoke 1.3 m away.  Nothing published was found. */
#define CLEARS (6.0f)
/* and of the smoke that was there a blast leaves so much; the rest is stirred into so much air that
 * one sees through it.  By its look as well: with all of it a shell would hide the hole. */
#define KEEPS (0.08f)
#define SECOND_BELOW 0.6f        /* of the detail, from which the gas goes on in every second step */
#define PLAIN_BELOW  0.3f        /* and from which their lamps throw no shadows */
#define MOST_BURSTS  4u          /* balls of fire besides them */
#define MOST_CELLS   450000.0    /* of one box, unless somebody asks for finer ones */
#define EMPTY_FOR    6.0         /* s that a box is kept when nothing in it burns any more */
#define SMOKE_FOR    25.0        /* s, the same for smoke without a fire */
#define LOOK_EVERY   6u          /* steps between two looks at what is solid there */
#define PER_GIVER    9u          /* burners that one thing is made of at most */

typedef struct
{
	LrgFlame          *flame;
	LrgFlameKind       kind;
	LrgFlameFuel       fuel;
	gfloat             low[3];
	gfloat             high[3];
	gfloat             cell;
	gfloat             bright;
	gfloat             shine;
	gdouble            watts;        /* that it is made for */
	gdouble            now;          /* that is given in this step */
	gboolean           burning;      /* somebody who gives to it is lit */
	gdouble            smokes;       /* kg/s of gas without a fire */
	gdouble            empty;        /* s that nothing was */
	gfloat             owes;         /* s that its gas has not been moved on by */
	guint              waited;       /* steps that it was left out */
	gfloat             way[3];       /* m in this step */
	guint              n_way;
	gfloat             gust[3];      /* m/s that a blast adds to the wind */
	gfloat             gust_left;    /* s */
	gdouble            bursts;       /* kg/s of gas that a charge gives */
	gfloat             burst_left;   /* s */
	gfloat             age;          /* s, of a burst */
	gfloat             burst_at[3];
	gfloat             burst_wide;
	gboolean           is_burst;
	gfloat             goes[3];      /* m that what burns in it went since the box went after it */
	guint              number;       /* of its plume */
	guint              n_burners;    /* of the step before, and of this one */
	guint              fresh_burners;
	guint              n_solids;
	guint              wait;
	LrgEntity3D       *entity;       /* carries the light */
	LrgLightComponent *light;
	gdouble            lit;          /* W, smoothed */
	gfloat             stays;        /* s that the light has not been moved */
	gfloat             range;        /* m, of a light that keeps it */
	gfloat             middle[3];
	GPtrArray         *keys;         /* what burns in it */
	gfloat             spots[FLAME_BURNERS][3];
	gfloat             loud;
	gfloat             sparks;
	LrgEntity3D       *seen;         /* at 0, for what flies out of it */
	FlameEmbers       *embers;
	gdouble            owed_embers;
	gfloat             embers_owe;   /* s that they have not been moved on by */
	guint64            rng;
	gdouble            next_roar;    /* s of the level */
	guint              roars;
} FlameBox;

struct _FlameLevel
{
	LrgWorld3D    *world;            /* not owned: it owns this */
	GArray        *givers;           /* FlameGiver */
	GHashTable    *places;           /* key -> Place: where each one was in the step before */
	LrgEntity3D   *sky;              /* carries the plume */
	LrgFlamePlume *plume;
	GPtrArray     *boxes;            /* FlameBox */
	LrgGpuCompute *compute;
	FlamePrograms *programs;         /* held, so that they stay when no fire burns */
	gboolean       tried;
	gboolean       offline;
	gfloat         detail;           /* 1: all there is */
	GWeakRef       air;
	guint          air_wait;
	guint          round;
	gdouble        step;             /* s */
	gboolean       hides;            /* the part smoke-hides is on */
};

static void
box_free (gpointer data)
{
	FlameBox *box = data;

	if (box->entity != NULL && lrg_entity3d_get_world (box->entity) != NULL)
		lrg_world3d_remove_entity (lrg_entity3d_get_world (box->entity), box->entity);
	if (box->seen != NULL && lrg_entity3d_get_world (box->seen) != NULL)
		lrg_world3d_remove_entity (lrg_entity3d_get_world (box->seen), box->seen);
	g_clear_pointer (&box->embers, _lrg_flame_embers_free);
	g_clear_object (&box->seen);
	g_clear_object (&box->entity);
	g_clear_object (&box->light);
	g_clear_object (&box->flame);
	g_ptr_array_unref (box->keys);
	g_free (box);
}

static void
level_free (gpointer data)
{
	FlameLevel *self = data;

	/* the level goes, and with it whatever carries lights */
	g_ptr_array_unref (self->boxes);
	g_array_unref (self->givers);
	g_hash_table_unref (self->places);
	g_clear_object (&self->plume);
	g_clear_object (&self->sky);
	g_clear_pointer (&self->programs, _lrg_flame_programs_unref);
	g_clear_object (&self->compute);
	g_weak_ref_clear (&self->air);
	g_free (self);
}

FlameLevel *
_lrg_flame_level_of (LrgWorld3D *world,
                     gboolean    make)
{
	FlameLevel *self = g_object_get_data (G_OBJECT (world), "lrg-flames");

	if (self == NULL && make)
	{
		self = g_new0 (FlameLevel, 1);
		self->detail = 1.0f;
		self->world = world;
		self->round = 1;
		self->givers = g_array_new (FALSE, FALSE, sizeof (FlameGiver));
		self->places = g_hash_table_new_full (NULL, NULL, NULL, g_free);
		self->boxes = g_ptr_array_new_with_free_func (box_free);
		g_weak_ref_init (&self->air, NULL);
		g_object_set_data_full (G_OBJECT (world), "lrg-flames", self, level_free);
	}
	return self;
}

void
_lrg_flame_systems_know (void)
{
	lrg_substance_part_register (LRG_FLAME_SYSTEM_FLAMES, "what burns in a fire3d is burning gas that sways, puffs, leans in the wind and smokes; off: small pictures of flames");
	lrg_substance_part_set_cost (LRG_FLAME_SYSTEM_FLAMES, "4 to 40 ms of the graphics card a step for each fire, by its cells");
	lrg_substance_part_register (LRG_EXPLOSIVE_SYSTEM_FRAGMENTS, "the casing of a charge or grenade breaks into pieces that fly and hit as bullets do; off: blast only");
	lrg_substance_part_set_cost (LRG_EXPLOSIVE_SYSTEM_FRAGMENTS, "some 2 ms once, for 260 pieces");
	lrg_substance_part_register (LRG_FIGHT_SYSTEM_TRACKING, "creatures hear each step of a walker3d as loudly as it is, and its prints can be followed; off: steps are silent to them");
	lrg_substance_part_set_cost (LRG_FIGHT_SYSTEM_TRACKING, "some microseconds for each step that somebody takes");
	lrg_substance_part_register (LRG_FLAME_SYSTEM_SMOKE_HIDES, "creatures do not see through smoke, and lrg_smoke_veil_of() knows of all that smokes; off: they see through it");
	lrg_substance_part_set_cost (LRG_FLAME_SYSTEM_SMOKE_HIDES, "2 us for each look through 100 puffs");
	lrg_substance_part_register (LRG_FLAME_SYSTEM_AIR_OUTDOORS, "fires and charges use up the oxygen of the open air, and the wind brings more; off: outside of rooms there is always enough");
	lrg_substance_part_set_cost (LRG_FLAME_SYSTEM_AIR_OUTDOORS, "1 us a step for 64 clouds");
}

gboolean
_lrg_flames_are_on (GObject *thing)
{
	return lrg_substance_part_get_state (thing, LRG_FLAME_SYSTEM_FLAMES) == LRG_SUBSTANCE_SWITCH_ON;
}

void
_lrg_flame_level_give (FlameLevel       *self,
                       const FlameGiver *giver)
{
	if (!(giver->most > 0.0) || !(giver->radius > 0.0f) || !isfinite (giver->at[0] + giver->at[1] + giver->at[2]) || !isfinite (giver->watts))
		return;
	g_array_append_vals (self->givers, giver, 1);
	if (!giver->own)
	{
		FlameGiver *mine = &g_array_index (self->givers, FlameGiver, self->givers->len - 1u);

		lrg_flame_fuel_init (&mine->fuel, giver->kind);
	}
	if (self->hides)
		_lrg_smoke_veil_give (self->world, &g_array_index (self->givers, FlameGiver, self->givers->len - 1u), self->step);
}

/* Things of the same stuff burn in one box, whoever told of it. */
static gboolean
is_same_fuel (const LrgFlameFuel *a,
              const LrgFlameFuel *b)
{
	guint k;

	if (a->heat != b->heat || a->smoke != b->smoke || a->glow != b->glow || a->mist != b->mist)
		return FALSE;
	for (k = 0; k < 3; k++)
		if (a->color[k] != b->color[k] || a->smoke_color[k] != b->smoke_color[k])
			return FALSE;
	return TRUE;
}

/* ==========================================================================
 * Boxes
 * ========================================================================== */

typedef struct
{
	gfloat at[3];
	guint  round;
} Place;

/* m that flames of @watts over a width of @wide are high (Heskestad 1983) */
static gdouble
find_height (gdouble watts,
             gdouble wide)
{
	return MAX (0.235 * pow (MAX (watts, 0.0) * 1e-3, 0.4) - 1.02 * wide, 0.6 * wide);
}

static gboolean
is_within (const FlameBox *box,
           const gfloat   *at,
           gfloat          margin)
{
	guint k;

	for (k = 0; k < 3; k++)
		if (at[k] < box->low[k] + (k == 1 ? -0.5f * margin : margin) || at[k] > box->high[k] - margin)
			return FALSE;
	return TRUE;
}

/* As fine as the level wants its flames */
static void
look (FlameLevel *self,
      LrgFlame   *flame,
      gfloat      bright)
{
	lrg_flame_set_look (flame, bright, 0.7f, (guint) MAX (96.0f * self->detail, 36.0f));
	flame->coarse = self->detail > 0.75f ? 2 : self->detail > 0.5f ? 3 : 4;
}

/* A box for @first and for what burns like it near by and has none yet. */
static FlameBox *
make_box (FlameLevel   *self,
          guint         first,
          const guint8 *taken,
          const gfloat *wind)
{
	const FlameGiver *one = &g_array_index (self->givers, FlameGiver, first);
	const gboolean    smokes = one->own && !(one->fuel.heat > 0.0);
	g_autoptr(GError) error = NULL;
	FlameBox         *box;
	gfloat            low[3], high[3], size[3], corner[3];
	gdouble           watts = 0.0, wide, height, side, cells;
	gfloat            cell = 0.0f, thin = G_MAXFLOAT;
	guint             i, k;
	gboolean          more = TRUE;
	g_autofree guint8 *mine = g_new0 (guint8, self->givers->len);

	memcpy (low, one->at, sizeof low);
	memcpy (high, one->at, sizeof high);
	mine[first] = 1;
	watts = one->most;
	thin = one->radius;
	cell = one->cell;
	/* as long as something is near enough to what is in it */
	while (more)
	{
		more = FALSE;
		for (i = 0; i < self->givers->len; i++)
		{
			const FlameGiver *other = &g_array_index (self->givers, FlameGiver, i);
			const gfloat      reach = 1.0f + 2.0f * other->radius;
			gboolean          near = TRUE;

			if (mine[i] || taken[i] || other->kind != one->kind || !is_same_fuel (&other->fuel, &one->fuel))
				continue;
			for (k = 0; k < 3; k++)
				near = near && other->at[k] > low[k] - reach && other->at[k] < high[k] + reach && MAX (high[k], other->at[k]) - MIN (low[k], other->at[k]) < 8.0f;
			if (!near)
				continue;
			for (k = 0; k < 3; k++)
			{
				low[k] = MIN (low[k], other->at[k]);
				high[k] = MAX (high[k], other->at[k]);
			}
			watts += other->most;
			thin = MIN (thin, other->radius);
			if (other->cell > 0.0f)
				cell = cell > 0.0f ? MIN (cell, other->cell) : other->cell;
			mine[i] = 1;
			more = TRUE;
		}
	}
	for (i = 0; i < self->givers->len; i++)
		if (mine[i])
		{
			const FlameGiver *other = &g_array_index (self->givers, FlameGiver, i);

			for (k = 0; k < 3; k++)
			{
				/* a round one lies on its floor, a log is as thick as it is */
				const gfloat reach = fabsf (other->along[k]) + (k == 1 && fabsf (other->along[0]) + fabsf (other->along[1]) + fabsf (other->along[2]) <= 0.0f ? 0.0f : other->radius);

				low[k] = MIN (low[k], other->at[k] - reach);
				high[k] = MAX (high[k], other->at[k] + reach);
			}
		}
	wide = MAX ((gdouble) MAX (high[0] - low[0], high[2] - low[2]), 0.02);
	height = find_height (watts, wide);
	/* air comes from the sides, and flames lean */
	side = MAX (0.75 * wide, 0.45 * height + 0.10);
	for (k = 0; k < 3; k++)
	{
		size[k] = high[k] - low[k] + (gfloat) (k == 1 ? 2.1 * height + 0.6 * wide : 2.0 * side);
		corner[k] = k == 1 ? low[1] : 0.5f * (low[k] + high[k]) - 0.5f * size[k];
	}
	{
		const gfloat blows = sqrtf (wind[0] * wind[0] + wind[2] * wind[2]);
		/* more room for flames that lean, on all sides: a wind turns */
		const gfloat off = blows > 0.1f ? (gfloat) MIN (0.20 * height * (1.0 + (gdouble) blows), 0.7 * height) : 0.0f;

		for (k = 0; k < 3; k += 2)
		{
			size[k] += 2.0f * off;
			corner[k] -= off;
		}
	}
	if (smokes || one->span[1] > 0.0f)
	{
		/* a cloud is as large as it is told to be, with more of it where the wind goes */
		static const gfloat usual[3] = { 10.0f, 4.0f, 10.0f };

		for (k = 0; k < 3; k++)
		{
			size[k] = MAX (one->span[k] > 0.0f ? one->span[k] : usual[k], 0.5f);
			corner[k] = k == 1 ? low[1] : 0.5f * (low[k] + high[k]) - 0.5f * size[k] + (one->blows ? CLAMP (0.04f * wind[k], -0.25f, 0.25f) : CLAMP (0.35f * wind[k], -0.35f, 0.35f)) * size[k];
		}
		wide = (gdouble) size[0] / 6.0;
		height = (gdouble) size[1];
		thin = 1.0f;
	}
	cells = (gdouble) size[0] * (gdouble) size[1] * (gdouble) size[2];
	if (!(cell > 0.0f))
	{
		/* a tenth of the width, or of the things themselves; never more cells than there may be */
		cell = (gfloat) CLAMP (MIN (wide / 12.0, MAX (height / 40.0, (gdouble) thin / 2.0)), 0.012, 0.6);
		cell = MAX (cell, (gfloat) cbrt (cells / MOST_CELLS));
	}
	/* Coarser for less detail, but what is fewer than five cells across hardly glows: in each
	 * of them is more air than flame. */
	cell = MAX (cell, MIN (cell / self->detail, (gfloat) wide / 5.0f));
	corner[1] -= 1.5f * cell;
	box = g_new0 (FlameBox, 1);
	box->flame = lrg_flame_new (corner, size, cell, self->compute, &error);
	if (box->flame == NULL)
	{
		g_message ("flames: %s", error->message);
		g_free (box);
		return NULL;
	}
	lrg_flame_get_box (box->flame, box->low, box->high, &box->cell);
	/* it was made up to whole blocks: on all sides alike */
	box->kind = one->kind;
	memcpy (box->middle, one->at, sizeof box->middle);
	box->number = self->round % 8u;
	box->watts = watts;
	box->bright = one->bright;
	box->shine = one->shine;
	box->loud = one->loud;
	box->sparks = one->embers;
	box->rng = (guint64) (self->round * 7919u + self->boxes->len + 1u);
	box->keys = g_ptr_array_new ();
	lrg_flame_set_offline (box->flame, self->offline);
	box->fuel = one->fuel;
	lrg_flame_set_fuel (box->flame, &one->fuel);
	look (self, box->flame, one->bright);
	box->flame->shaded = one->blows;
	lrg_flame_set_wind (box->flame, wind);
	g_ptr_array_add (self->boxes, box);
	return box;
}

/* The ball of fire of a charge has a box of its own. */
static void
add_ball (FlameLevel   *self,
          const gfloat *at,
          gdouble       tnt)
{
	const gfloat      ball = (gfloat) (1.75 * cbrt (tnt));
	const gfloat      size[3] = { 5.6f * ball, 6.4f * ball, 5.6f * ball };
	const gfloat      cell = CLAMP (ball / 10.0f, 0.02f, 0.8f);
	const gfloat      corner[3] = { at[0] - 2.8f * ball, at[1] - MAX (0.25f * ball, 1.6f * cell), at[2] - 2.8f * ball };
	g_autoptr(GError) error = NULL;
	FlameBox         *box;
	guint             i, n = 0;

	for (i = 0; i < self->boxes->len; i++)
		n += ((FlameBox *) g_ptr_array_index (self->boxes, i))->is_burst ? 1u : 0u;
	if (n >= MOST_BURSTS)
		return;
	box = g_new0 (FlameBox, 1);
	box->flame = lrg_flame_new (corner, size, cell, self->compute, &error);
	if (box->flame == NULL)
	{
		g_message ("flames: %s", error->message);
		g_free (box);
		return;
	}
	lrg_flame_get_box (box->flame, box->low, box->high, &box->cell);
	/* carbon and carbon monoxide that burn with the air: TNT has too little oxygen for them, and
	 * its smoke is black (10 MJ/kg: Cooper 1996); how much it glows is a guess */
	box->kind = LRG_FLAME_KIND_OIL;
	lrg_flame_fuel_init (&box->fuel, box->kind);
	box->fuel.heat = 1.0e7;
	box->fuel.smoke = 0.10;
	box->fuel.glow = 1.0;
	box->fuel.smoke_color[0] = box->fuel.smoke_color[1] = box->fuel.smoke_color[2] = 0.13f;
	box->is_burst = TRUE;
	box->bright = 1.0f;
	box->shine = 0.12f;       /* its walls are thick: most of its light stays within (a guess) */
	box->rng = (guint64) (self->round * 7919u + self->boxes->len + 1u);
	box->keys = g_ptr_array_new ();
	box->number = self->round % 8u;
	box->burst_left = 0.07f;
	/* a third of it: the rest burns while the wave still runs through it (a guess, after the 0.45 s
	 * that the ball of 1 kg is seen) */
	box->bursts = 0.33 * tnt / (gdouble) box->burst_left;
	box->watts = 1.0e7 * box->bursts;
	memcpy (box->burst_at, at, sizeof box->burst_at);
	memcpy (box->middle, at, sizeof box->middle);
	box->burst_wide = 0.55f * ball;
	lrg_flame_set_offline (box->flame, self->offline);
	lrg_flame_set_fuel (box->flame, &box->fuel);
	lrg_flame_set_look (box->flame, 1.0f, 0.7f, 96);
	box->flame->shaded = TRUE;
	/* what its products are hot with at once: half of the 4.6 MJ/kg goes into the wave (a guess) */
	lrg_flame_push (box->flame, at, 0.6f * ball, 60.0f, 2.3e6 * tnt);
	g_ptr_array_add (self->boxes, box);
}

void
_lrg_flame_level_burst (FlameLevel   *self,
                        const gfloat *at,
                        gdouble       tnt,
                        gdouble       shows)
{
	const gfloat ball = (gfloat) cbrt (tnt);
	guint        b, k;

	if (!(tnt > 0.0) || !_lrg_flame_level_works (self))
		return;
	for (b = 0; b < self->boxes->len; b++)
	{
		FlameBox    *box = g_ptr_array_index (self->boxes, b);
		LrgSnuffFire fire;
		LrgSnuffing  what;
		gfloat       way[3], far = 0.0f, goes;

		for (k = 0; k < 3; k++)
		{
			way[k] = 0.5f * (box->low[k] + box->high[k]) - at[k];
			far += way[k] * way[k];
		}
		far = sqrtf (far);
		lrg_snuff_fire_init (&fire, box->watts, 0.0);
		(void) lrg_snuff_blast (&fire, tnt, (gdouble) far, LRG_BLAST_BURST_GROUND, &what);
		goes = (gfloat) what.way;
		if (at[0] > box->low[0] - ball && at[0] < box->high[0] + ball && at[1] > box->low[1] - ball && at[1] < box->high[1] && at[2] > box->low[2] - ball && at[2] < box->high[2] + ball)
		{
			/* within it hot gas swells and pushes all to its sides */
			lrg_flame_push (box->flame, at, 1.05f * ball, 60.0f, 2.3e6 * tnt * MIN (shows, 1.0));
		}
		/* smoke without a fire is thrown aside, from boxes beside it as well */
		if (!(box->fuel.heat > 0.0))
		{
			const gfloat hole = CLEARS * ball;
			gfloat       off = 0.0f;

			for (k = 0; k < 3; k++)
			{
				const gfloat beside = MAX (MAX (box->low[k] - at[k], at[k] - box->high[k]), 0.0f);

				off += beside * beside;
			}
			if (off < hole * hole)
				lrg_flame_clear (box->flame, at, hole, 0.035f * hole, KEEPS);
			continue;
		}
		/* less than a tenth of a metre is not seen; the gas goes that far, but slower than it did:
		 * the front is over before a step is */
		if (goes < 0.1f || far < 0.05f)
			continue;
		box->gust_left = CLAMP (goes / 45.0f, 0.05f, 0.4f);
		for (k = 0; k < 3; k++)
			box->gust[k] = MIN (goes / box->gust_left, 50.0f) * way[k] / far;
	}
	if (shows > 0.1)
		add_ball (self, at, tnt * MIN (shows, 1.0));
}

void
_lrg_flame_level_thread (FlameLevel   *self,
                         const gfloat *from,
                         const gfloat *to,
                         gfloat        radius)
{
	guint b;

	for (b = 0; b < self->boxes->len; b++)
		lrg_flame_wake (((FlameBox *) g_ptr_array_index (self->boxes, b))->flame, from, to, radius);
}

/* The burners that @giver is made of. */
static void
give_to (FlameBox         *box,
         const FlameGiver *giver,
         const LrgFlameFuel *fuel)
{
	static const gfloat ring[PER_GIVER][2] = {
		{ 0.0f, 0.0f }, { 0.66f, 0.0f }, { -0.66f, 0.0f }, { 0.0f, 0.66f }, { 0.0f, -0.66f }, { 0.47f, 0.47f }, { -0.47f, 0.47f }, { 0.47f, -0.47f }, { -0.47f, -0.47f }
	};
	const gfloat length = sqrtf (giver->along[0] * giver->along[0] + giver->along[1] * giver->along[1] + giver->along[2] * giver->along[2]);
	const gboolean line = length > 0.7f * giver->radius;
	/* what is no wider than some cells is one burner */
	const guint  n = line ? CLAMP ((guint) (length / MAX (giver->radius, 0.7f * box->cell)) + 1u, 2u, PER_GIVER) : giver->radius < 2.0f * box->cell ? 1u : PER_GIVER;
	guint        i, k;

	for (i = 0; i < n && box->fresh_burners < FLAME_BURNERS - 4u; i++)
	{
		const gfloat by = line ? 2.0f * ((gfloat) i + 0.5f) / (gfloat) n - 1.0f : 0.0f;
		gfloat       at[3];

		for (k = 0; k < 3; k++)
			at[k] = giver->at[k] + (line ? by * giver->along[k] : 0.0f);
		if (!line && n > 1u)
		{
			at[0] += ring[i][0] * giver->radius;
			at[2] += ring[i][1] * giver->radius;
		}
		/* on the floor of its box, not in it */
		at[1] = MAX (at[1], box->low[1] + 1.6f * box->cell);
		memcpy (box->spots[box->fresh_burners], at, sizeof at);
		(void) lrg_flame_set_burner (box->flame, box->fresh_burners++, at, line ? giver->radius + 0.8f * box->cell : n == 1u ? giver->radius : 0.42f * giver->radius, giver->blows ? giver->velocity : NULL, (fuel->heat > 0.0 ? giver->watts / fuel->heat : giver->rate) / n);
	}
	g_ptr_array_add (box->keys, (gpointer) giver->key);
	box->now += giver->watts;
	box->burning = box->burning || !giver->unlit;
	box->smokes += giver->rate;
}

/* How far @giver went since the step before: its box goes after it. */
static void
note_way (FlameLevel       *self,
          FlameBox         *box,
          const FlameGiver *giver)
{
	Place *was = g_hash_table_lookup (self->places, giver->key);
	guint  k;

	if (was == NULL)
	{
		was = g_new0 (Place, 1);
		g_hash_table_insert (self->places, (gpointer) giver->key, was);
	}
	else if (was->round + 1u == self->round)
	{
		gfloat way[3], far = 0.0f;

		for (k = 0; k < 3; k++)
		{
			way[k] = giver->at[k] - was->at[k];
			far += way[k] * way[k];
		}
		for (k = 0; k < 3; k++)
		{
			/* more than a metre a step is not a way; and the box goes only as far as all of them do */
			if (far >= 1.0f || (box->n_way > 0 && way[k] * box->way[k] <= 0.0f))
				box->way[k] = 0.0f;
			else if (box->n_way == 0 || fabsf (way[k]) < fabsf (box->way[k]))
				box->way[k] = way[k];
		}
		box->n_way++;
	}
	memcpy (was->at, giver->at, sizeof was->at);
	was->round = self->round;
}

/* TRUE when all that burns in @box goes along: then it does too, by whole cells. */
static void
go_after (FlameBox *box)
{
	gint     cells[3];
	guint    k;
	gboolean any = FALSE;

	box->n_way = 0;
	for (k = 0; k < 3; k++)
	{
		box->goes[k] += box->way[k];
		box->way[k] = 0.0f;
		cells[k] = (gint) truncf (box->goes[k] / box->cell);
		/* two at a time: each move costs a little */
		if (ABS (cells[k]) < 2)
			cells[k] = 0;
		any = any || cells[k] != 0;
		box->goes[k] -= (gfloat) cells[k] * box->cell;
	}
	if (!any)
		return;
	lrg_flame_move (box->flame, cells);
	lrg_flame_get_box (box->flame, box->low, box->high, NULL);
	box->wait = 0;
}

/* ---- what is solid ---- */

static void
add_shape (FlameBox        *box,
           LrgPhysicsShape *shape,
           const gfloat    *matrix)
{
	static const gfloat plain[3] = { 1.0f, 1.0f, 1.0f };
	gfloat              half[3], low[3], high[3], moved[16];
	guint               round = 0, i, k;

	switch (lrg_physics_shape_get_kind (shape))
	{
	case LRG_PHYSICS_SHAPE_KIND_SPHERE:
		half[0] = half[1] = half[2] = lrg_physics_shape_get_radius (shape);
		round = 2;
		break;
	case LRG_PHYSICS_SHAPE_KIND_CAPSULE:
	case LRG_PHYSICS_SHAPE_KIND_CYLINDER:
		half[0] = half[2] = lrg_physics_shape_get_radius (shape);
		half[1] = lrg_physics_shape_get_half_height (shape) + (lrg_physics_shape_get_kind (shape) == LRG_PHYSICS_SHAPE_KIND_CAPSULE ? half[0] : 0.0f);
		round = 1;
		break;
	case LRG_PHYSICS_SHAPE_KIND_BOX:
		lrg_physics_shape_get_half_extents (shape, half);
		break;
	case LRG_PHYSICS_SHAPE_KIND_CONVEX_HULL:
		/* the box round it */
		lrg_physics_shape_get_local_bounds (shape, low, high);
		memcpy (moved, matrix, sizeof moved);
		for (k = 0; k < 3; k++)
		{
			half[k] = 0.5f * (high[k] - low[k]);
			moved[12 + k] = matrix[12 + k];
			for (i = 0; i < 3; i++)
				moved[12 + k] += matrix[4 * i + k] * 0.5f * (low[i] + high[i]);
		}
		matrix = moved;
		break;
	case LRG_PHYSICS_SHAPE_KIND_COMPOUND:
		for (i = 0; i < lrg_physics_shape_get_child_count (shape); i++)
		{
			gfloat           at[3], turn[4], own[16], all[16];
			LrgPhysicsShape *child = lrg_physics_shape_get_child (shape, i, at, turn);

			if (child == NULL)
				continue;
			lrg_math3d_compose_quat (at, turn, plain, own);
			lrg_math3d_multiply (matrix, own, all);
			add_shape (box, child, all);
		}
		return;
	case LRG_PHYSICS_SHAPE_KIND_TRIANGLE_MESH:
	case LRG_PHYSICS_SHAPE_KIND_HEIGHTFIELD:
	case LRG_PHYSICS_SHAPE_KIND_PLANE:
	default:
		return;
	}
	/* a pane is thinner than a cell, and still nothing goes through it */
	for (k = 0; k < 3; k++)
		half[k] = MAX (half[k], 0.51f * box->cell);
	if (lrg_flame_set_solid (box->flame, box->n_solids, matrix, half, round))
		box->n_solids++;
}

static void
look_at_solids (FlameLevel *self,
                FlameBox   *box)
{
	LrgDynamicsWorld   *physics = lrg_world3d_get_physics (self->world);
	g_autoptr(GArray)   ids = NULL;
	const guint         before = box->n_solids;
	guint               i;

	if (physics == NULL)
		return;
	ids = lrg_dynamics_world_overlap_aabb (physics, box->low, box->high, G_MAXUINT32);
	box->n_solids = 0;
	for (i = 0; i < ids->len; i++)
	{
		const guint      id = g_array_index (ids, guint, i);
		LrgPhysicsShape *shape = lrg_dynamics_world_get_shape (physics, id);
		gfloat           matrix[16], low[3], high[3];

		if (shape == NULL || !lrg_dynamics_world_get_transform (physics, id, matrix, NULL))
			continue;
		/* what is smaller than a cell is in nobody's way */
		lrg_physics_shape_get_local_bounds (shape, low, high);
		if (lrg_physics_shape_get_kind (shape) != LRG_PHYSICS_SHAPE_KIND_COMPOUND && MAX (MAX (high[0] - low[0], high[1] - low[1]), high[2] - low[2]) < 1.5f * box->cell)
			continue;
		add_shape (box, shape, matrix);
	}
	for (i = box->n_solids; i < before; i++)
		(void) lrg_flame_set_solid (box->flame, i, NULL, NULL, 0);
}

/* ---- light and smoke ---- */

/* W whose light comes from @box.  Fires that burn beside each other have one lamp, that of the
 * brightest: there are only so many lamps that throw shadows, and the others would shine
 * through walls. */
static gdouble
gather_light (FlameLevel *self,
              FlameBox   *box)
{
	gdouble sum = box->lit;
	guint   b, k;

	for (b = 0; b < self->boxes->len; b++)
	{
		const FlameBox *other = g_ptr_array_index (self->boxes, b);
		gfloat          apart = 0.0f;

		if (other == box || !(other->shine > 0.0f))
			continue;
		for (k = 0; k < 3; k++)
			apart += (other->middle[k] - box->middle[k]) * (other->middle[k] - box->middle[k]);
		if (apart > 25.0f)
			continue;
		if (other->lit > box->lit)
			return 0.0;
		sum += other->lit;
	}
	return sum;
}

static void
shine (FlameLevel *self,
       FlameBox   *box,
       gfloat      dt)
{
	LrgFlameState state;
	guint         k;
	gdouble       kilowatts;
	gfloat        at[3];

	lrg_flame_get_state (box->flame, &state);
	/* eyes and lamps are a little slower than flames */
	box->lit += (state.watts - box->lit) * (1.0 - exp (-(gdouble) dt / 0.035));
	for (k = 0; k < 3; k++)
		if (state.middle[1] > 0.0 || state.watts > 0.0)
			box->middle[k] += ((gfloat) state.middle[k] - box->middle[k]) * (gfloat) (1.0 - exp (-(gdouble) dt / 0.05));
	if (!(box->shine > 0.0f))
		return;
	if (box->entity == NULL)
	{
		g_autoptr(LrgAirSurfaceComponent) surface = lrg_air_surface_component_new (NULL);

		box->entity = lrg_entity3d_new_with_name ("FlameLight");
		lrg_air_surface_component_set_solid (surface, FALSE);
		lrg_entity3d_add_component (box->entity, LRG_COMPONENT (surface));
		box->light = lrg_light_component_new_with_kind (LRG_LIGHT3D_POINT);
		lrg_light_component_set_color (box->light, 1.0f, 0.50f, 0.17f);
		lrg_light_component_set_cast_shadows (box->light, self->detail > PLAIN_BELOW);
		lrg_entity3d_add_component (box->entity, LRG_COMPONENT (box->light));
		lrg_world3d_add_entity (self->world, box->entity);
		for (k = 0; k < 3; k++)
			box->middle[k] = (gfloat) state.middle[k];
	}
	memcpy (at, box->middle, sizeof at);
	if (!(state.watts > 0.0))
		at[1] = box->low[1] + 0.3f;
	/* A lamp that stays where it is keeps its shadows, and to draw them is most of what a lamp
	 * costs: where flames may be coarse it goes on ten times a second. */
	box->stays += dt;
	if (self->detail > SECOND_BELOW || box->stays > 0.1f)
	{
		lrg_entity3d_set_position (box->entity, at);
		box->stays = 0.0f;
	}
	kilowatts = 1e-3 * gather_light (self, box);
	lrg_entity3d_set_active (box->entity, kilowatts > 0.0);
	/* a lamp of the engine does not get weaker by the square of the way: a house that burns lights all
	 * that is near it as much as anything can */
	lrg_light_component_set_intensity (box->light, box->shine * MIN (_lrg_flame_get_lamp (1e3 * kilowatts), 14.0f));
	{
		gfloat range = (gfloat) CLAMP (4.0 + 2.2 * pow (MAX (kilowatts, 0.0), 0.42), 4.0, 120.0);

		/* The same for how far it reaches, as long as it throws shadows: as far as it did, until
		 * that is a sixth off.  A little too far as often as too near, or the level would be
		 * brighter for who plays with less detail. */
		if (self->detail <= SECOND_BELOW && self->detail > PLAIN_BELOW)
		{
			if (fabsf (range - box->range) > 0.16f * range)
				box->range = range;
			range = box->range;
		}
		lrg_light_component_set_range (box->light, range);
	}
}

/* Embers that a fire throws up all the time. */
static gdouble
embers_of (LrgFlameKind kind)
{
	/* for each second and kW: guesses by the look of such fires */
	return kind == LRG_FLAME_KIND_WOOD ? 0.30 : kind == LRG_FLAME_KIND_DAMP_WOOD ? 0.12 : kind == LRG_FLAME_KIND_PLASTIC || kind == LRG_FLAME_KIND_RUBBER ? 0.01 : 0.0;
}

static void
say (FlameLevel *self,
     const gfloat *at,
     gfloat *samples,
     guint   n,
     gfloat  loud,
     gdouble time)
{
	g_autoptr(LrgAirPulse) pulse = NULL;
	guint                  i;

	for (i = 0; i < n; i++)
		samples[i] *= loud;
	pulse = lrg_air_pulse_new (LRG_AIR_PULSE_OTHER, samples, n, at, time);
	lrg_air_sound_bus_emit (lrg_air_sound_bus_get (self->world), pulse);
}

/* What flies out of it, and what is heard. */
static void
crackle (FlameLevel   *self,
         FlameBox     *box,
         const gfloat *wind,
         gfloat        dt)
{
	const gdouble now = lrg_world3d_get_fixed_time (self->world);
	const gdouble kilowatts = 1e-3 * box->now;
	gdouble       cracks;

	if (box->seen == NULL && box->sparks > 0.0f && embers_of (box->kind) > 0.0)
	{
		box->seen = lrg_entity3d_new_with_name ("FlameEmbers");
		box->embers = _lrg_flame_embers_new (box->seen);
		lrg_world3d_add_entity (self->world, box->seen);
	}
	cracks = box->n_burners > 0 ? lrg_flame_sound_get_cracks (box->kind, box->now) * (gdouble) dt : 0.0;
	box->owed_embers += kilowatts * embers_of (box->kind) * (gdouble) (box->sparks * dt);
	/* some burst, and throw a handful at once */
	for (; cracks > 0.0; cracks -= 1.0)
		if (lrg_dsp_rng_unit (&box->rng) < cracks)
		{
			const gdouble strength = pow (lrg_dsp_rng_unit (&box->rng), 3.0);
			const gfloat *at = box->spots[(guint) (lrg_dsp_rng_unit (&box->rng) * 0.999 * box->n_burners)];

			if (box->loud > 0.0f)
			{
				guint             n;
				g_autofree gfloat *samples = lrg_flame_sound_make_crack (strength, lrg_dsp_rng_next (&box->rng), &n);

				say (self, at, samples, n, box->loud, now + (gdouble) dt * lrg_dsp_rng_unit (&box->rng));
			}
			if (box->embers != NULL && strength > 0.25)
				_lrg_flame_embers_throw (box->embers, at, (gfloat) MAX (kilowatts, 1.0), box->low[1] + 1.5f * box->cell, (guint) (14.0 * strength * (gdouble) box->sparks));
		}
	if (box->embers != NULL)
	{
		for (; box->owed_embers >= 1.0 && box->n_burners > 0; box->owed_embers -= 1.0)
			_lrg_flame_embers_throw (box->embers, box->spots[(guint) (lrg_dsp_rng_unit (&box->rng) * 0.999 * box->n_burners)], (gfloat) MAX (kilowatts, 1.0),
			                         box->low[1] + 1.5f * box->cell, 1u);
		/* with the gas: each step is three new meshes for the card.  The streaks are as long as
		 * the time that they were on the way. */
		box->embers_owe += dt;
		if (!(box->owes > 0.0f))
		{
			_lrg_flame_embers_step (box->embers, wind, box->middle, box->embers_owe);
			box->embers_owe = 0.0f;
		}
	}
	/* a piece every quarter of a second, each in and out softly */
	if (box->loud > 0.0f && box->now > 0.0)
	{
		if (box->next_roar < now - 0.5)
			box->next_roar = now;
		while (box->next_roar < now + (gdouble) dt)
		{
			guint              n;
			g_autofree gfloat *samples = lrg_flame_sound_make_roar (!box->burning ? 0.04 * box->now : box->lit > 0.0 ? box->lit : box->now, box->burning ? (gdouble) (box->high[0] - box->low[0]) * 0.4 : 0.25, box->rng + box->roars++, &n);

			say (self, box->middle, samples, n, box->loud, box->next_roar);
			box->next_roar += 0.25;
		}
	}
}

/* Under the open sky it goes on as a plume. */
static void
fume (FlameLevel          *self,
      FlameBox            *box,
      const LrgFlameState *state,
      LrgAirFlow          *flow,
      const gfloat        *wind,
      gfloat               dt)
{
	FlameFume    out;
	LrgAirSample air;
	const gfloat blows = hypotf (wind[0], wind[2]);
	gfloat       goes;
	guint        k;

	memcpy (out.at, box->middle, sizeof out.at);
	if (flow != NULL && _lrg_air_flow_sample_coarse (flow, out.at, &air) && !air.outside)
		return;
	/* as fast as such a plume is where it leaves (McCaffrey 1979) */
	out.up = (gfloat) (1.1 * pow (MAX (MAX (box->now, state->out_watts) * 1e-3, 0.0), 1.0 / 3.0) * pow (MAX ((gdouble) (box->high[1] - box->low[1]), 0.2), -1.0 / 3.0));
	/* where it does leave, and a little within, so that there is no gap */
	for (k = 0; k < 3; k++)
	{
		if (state->smoke > 1e-7)
			out.at[k] = (gfloat) state->out_middle[k];
		out.at[k] += 0.14f * ((k == 1 ? box->low[1] : 0.5f * (box->low[k] + box->high[k])) - out.at[k]);
	}
	goes = MAX (out.at[1] - box->low[1], 0.0f) / MAX (out.up, 0.3f);
	out.radius = 0.09f * (out.at[1] - box->low[1]) + 0.05f * blows * goes + 0.15f * (gfloat) sqrt (MAX (box->now, 0.0) / 1e6) + 0.05f;
	if (box->is_burst)
		out.radius = MAX (out.radius, 1.5f * box->burst_wide);
	/* the plume counts all as soot */
	out.smoke = state->smoke * (box->fuel.heat > 0.0 ? 1.0 : 0.4);
	out.watts = box->is_burst ? state->out_watts : MIN (state->out_watts, 0.7 * box->now);
	memcpy (out.color, box->fuel.smoke_color, sizeof out.color);
	out.pale = !(box->fuel.heat > 0.0);
	if (self->plume == NULL)
	{
		self->plume = _lrg_flame_plume_new ();
		self->sky = lrg_entity3d_new_with_name ("FlamePlume");
		lrg_entity3d_add_component (self->sky, LRG_COMPONENT (self->plume));
		lrg_world3d_add_entity (self->world, self->sky);
	}
	_lrg_flame_plume_set_every (self->plume, self->detail > SECOND_BELOW ? 1u : self->detail > PLAIN_BELOW ? 2u : 4u);
	_lrg_flame_plume_give (self->plume, box->number, &out, dt);
}

static void
smoke_out (FlameLevel   *self,
           FlameBox     *box,
           LrgAirFlow   *flow,
           const gfloat *wind,
           gfloat        dt)
{
	LrgAirFlowComponent *air = _lrg_air_flow_component_seek (&self->air, &self->air_wait, self->world);
	LrgAirSmoke         *smoke = air != NULL ? lrg_air_flow_component_get_smoke (air) : NULL;
	LrgFlameState        state;
	gfloat               at[3], up[3] = { 0.0f, 0.0f, 0.0f };
	gfloat               wide;

	lrg_flame_get_state (box->flame, &state);
	/* only what is seen goes on into the smoke of the level.  Its rooms have the heat and the soot
	 * already, from who burns there: they must be the same where nothing is drawn. */
	if (!(state.smoke > 0.0 || state.out_watts > 0.0))
		return;
	if (smoke != NULL)
	{
		gfloat   low[3], high[3];
		gboolean in = TRUE;
		guint    k;

		lrg_air_smoke_get_box (smoke, low, high, NULL);
		for (k = 0; k < 3; k++)
			in = in && box->middle[k] > low[k] && box->middle[k] < high[k];
		if (!in)
			smoke = NULL;
	}
	if (smoke == NULL)
	{
		fume (self, box, &state, flow, wind, dt);
		return;
	}
	at[0] = box->middle[0];
	/* below a ceiling it goes out through the sides, and stays below it */
	at[1] = MIN (box->low[1] + (gfloat) state.out_height, box->high[1] - 0.05f * (box->high[1] - box->low[1]));
	at[2] = box->middle[2];
	/* what goes out at the side is a thin layer: a wide puff would reach through the ceiling */
	wide = 0.25f + (gfloat) state.out_top * (0.22f * (box->high[0] - box->low[0]) - 0.25f);
	/* as fast as such a plume is where it leaves (McCaffrey 1979) */
	up[1] = (gfloat) (state.out_top * 1.1 * pow (MAX (box->now * 1e-3, 0.0), 1.0 / 3.0) * pow (MAX ((gdouble) (box->high[1] - box->low[1]), 0.2), -1.0 / 3.0));
	_lrg_air_smoke_show (smoke, at, MAX (wide, 0.15f), up, (gfloat) state.smoke * dt, (gfloat) MIN (state.out_watts, 0.7 * box->now) * dt, box->fuel.smoke_color);
}

/* ==========================================================================
 * A step
 * ========================================================================== */

gboolean
_lrg_flame_level_works (FlameLevel *self)
{
	if (!self->tried)
	{
		g_autoptr(GError) error = NULL;

		self->tried = TRUE;
		self->compute = lrg_gpu_compute_new (&error);
		if (self->compute == NULL)
			g_log (FLAME_LOG_DOMAIN, G_LOG_LEVEL_DEBUG, "no flames of burning gas here: %s", error->message);
	}
	return self->compute != NULL;
}

gboolean
_lrg_flame_level_prewarm (FlameLevel *self)
{
	if (self->programs == NULL && _lrg_flame_level_works (self))
		self->programs = _lrg_flame_programs_ref (self->compute, NULL);
	return TRUE;
}

static const LrgAirRoom *
room_of (LrgAirSnapshot *snapshot,
         guint           id)
{
	guint i;

	for (i = 0; i < lrg_air_snapshot_get_n_rooms (snapshot); i++)
	{
		const LrgAirRoom *room = lrg_air_snapshot_get_room (snapshot, i);

		if (room != NULL && room->id == id)
			return room;
	}
	return NULL;
}

/* A room that burns with too little air sends its gas out of the window, and there it burns: what
 * goes through each opening to the outside in this step, with what is in it. */
static void
give_openings (FlameLevel *self,
               LrgAirFlow *flow)
{
	LrgAirLayers             *layers = lrg_air_flow_get_layers (flow);
	g_autoptr(LrgAirSnapshot) snapshot = NULL;
	guint                     i, k;

	if (layers == NULL)
		return;
	snapshot = lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (flow));
	for (i = 0; snapshot != NULL && i < lrg_air_snapshot_get_n_openings (snapshot); i++)
	{
		const LrgAirOpening *opening = lrg_air_snapshot_get_opening (snapshot, i);
		const LrgAirRoom    *a = opening != NULL ? room_of (snapshot, opening->room_a) : NULL;
		const LrgAirRoom    *b = opening != NULL ? room_of (snapshot, opening->room_b) : NULL;
		const gboolean       from_a = b != NULL && b->outside;
		gdouble              ab = 0.0, ba = 0.0, out, watts;
		LrgAirSample         air;
		FlameGiver           giver;
		gfloat               wide;

		if (a == NULL || b == NULL || a->outside == b->outside || !lrg_air_layers_get_flow (layers, i, &ab, &ba, NULL))
			continue;
		out = from_a ? ab : ba;
		if (!(out > 0.0) || !lrg_air_layers_get_at (layers, from_a ? a->id : b->id, (gdouble) opening->max[1] - 0.1, &air) || !(air.density > 0.0f) || air.temperature < 550.0f)
			continue;
		/* J/kg: NIST Chemistry WebBook */
		watts = out * (10.1e6 * (gdouble) air.content[LRG_AIR_CARBON_MONOXIDE] + 50.0e6 * (gdouble) air.content[LRG_AIR_METHANE]) / (gdouble) air.density;
		if (watts < 2e4)
			continue;
		memset (&giver, 0, sizeof giver);
		giver.key = GUINT_TO_POINTER (i + 1u);
		giver.kind = LRG_FLAME_KIND_PLASTIC;
		giver.own = TRUE;
		lrg_flame_fuel_init (&giver.fuel, LRG_FLAME_KIND_PLASTIC);
		wide = fabsf (opening->normal[0]) > 0.5f ? opening->max[2] - opening->min[2] : opening->max[0] - opening->min[0];
		for (k = 0; k < 3; k++)
			giver.at[k] = opening->center[k] + (from_a ? 0.35f : -0.35f) * opening->normal[k];
		giver.at[1] = opening->max[1] - 0.15f * (opening->max[1] - opening->min[1]);
		/* along the opening, in its upper half */
		giver.along[fabsf (opening->normal[0]) > 0.5f ? 2 : 0] = 0.4f * wide;
		giver.radius = CLAMP (0.22f * (opening->max[1] - opening->min[1]), 0.05f, 0.6f);
		giver.watts = MIN (watts, 2e7);
		giver.most = MAX (giver.watts, 1e6 * (gdouble) opening->area);
		giver.bright = giver.shine = giver.loud = 1.0f;
		g_array_append_val (self->givers, giver);
	}
}

static guint
n_fires (FlameLevel *self)
{
	guint i, n = 0;

	for (i = 0; i < self->boxes->len; i++)
		n += ((FlameBox *) g_ptr_array_index (self->boxes, i))->is_burst ? 0u : 1u;
	return n;
}

void
_lrg_flame_level_step (FlameLevel *self,
                       gfloat      dt)
{
	LrgAirFlowComponent *air;
	LrgAirFlow          *flow;
	g_autofree guint8   *taken = NULL;
	guint                i, b;

	if (!_lrg_flame_level_works (self))
	{
		g_array_set_size (self->givers, 0);
		return;
	}
	air = _lrg_air_flow_component_seek (&self->air, &self->air_wait, self->world);
	flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	if (flow != NULL && _lrg_flames_are_on (G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (air)))))
		give_openings (self, flow);
	taken = g_new0 (guint8, self->givers->len + 1u);
	for (b = 0; b < self->boxes->len; b++)
	{
		FlameBox *box = g_ptr_array_index (self->boxes, b);

		box->fresh_burners = 0;
		box->now = 0.0;
		box->smokes = 0.0;
		box->burning = FALSE;
		g_ptr_array_set_size (box->keys, 0);
	}
	for (b = 0; b < self->boxes->len; b++)
	{
		FlameBox *box = g_ptr_array_index (self->boxes, b);

		if (!(box->burst_left > 0.0f))
			continue;
		(void) lrg_flame_set_burner (box->flame, box->fresh_burners++, box->burst_at, box->burst_wide, NULL, box->bursts);
		box->now = box->bursts * box->fuel.heat;
		box->burst_left -= dt;
	}
	for (i = 0; i < self->givers->len; i++)
	{
		const FlameGiver *giver = &g_array_index (self->givers, FlameGiver, i);
		FlameBox         *in = NULL;

		for (b = 0; b < self->boxes->len && in == NULL; b++)
		{
			FlameBox *box = g_ptr_array_index (self->boxes, b);

			if (!box->is_burst && box->kind == giver->kind && is_same_fuel (&box->fuel, &giver->fuel) && box->now + giver->watts <= 2.5 * box->watts && is_within (box, giver->at, 2.0f * box->cell + 0.5f * giver->radius))
				in = box;
		}
		if (in == NULL && (giver->watts > 0.0 || giver->rate > 0.0) && n_fires (self) < MOST_BOXES)
		{
			gfloat wind[3] = { 0.0f, 0.0f, 0.0f };
			gfloat above[3] = { giver->at[0], giver->at[1] + 2.0f, giver->at[2] };

			if (flow != NULL)
				lrg_air_flow_get_velocity (above, wind, flow);
			in = make_box (self, i, taken, wind);
		}
		if (in == NULL)
			continue;
		taken[i] = 1;
		note_way (self, in, giver);
		if (giver->watts > 0.0 || giver->rate > 0.0)
			give_to (in, giver, &giver->fuel);
	}
	g_array_set_size (self->givers, 0);
	for (b = self->boxes->len; b > 0; b--)
	{
		FlameBox *box = g_ptr_array_index (self->boxes, b - 1u);
		gfloat    wind[3];

		for (i = box->fresh_burners; i < box->n_burners; i++)
			(void) lrg_flame_set_burner (box->flame, i, box->low, 0.0f, NULL, 0.0);
		box->n_burners = box->fresh_burners;
		box->empty = box->now > 0.0 || box->smokes > 0.0 ? 0.0 : box->empty + (gdouble) dt;
		/* a cloud stays for a while when its tin is empty */
		if (box->empty > (box->fuel.heat > 0.0 ? EMPTY_FOR : SMOKE_FOR))
		{
			g_ptr_array_remove_index (self->boxes, b - 1u);
			continue;
		}
		wind[0] = wind[1] = wind[2] = 0.0f;
		go_after (box);
		if (box->wait == 0)
			look_at_solids (self, box);
		box->wait = (box->wait + 1u) % LOOK_EVERY;
		if (flow != NULL)
		{
			gfloat at[3] = { 0.5f * (box->low[0] + box->high[0]), box->low[1] + 2.0f, 0.5f * (box->low[2] + box->high[2]) };

			lrg_air_flow_get_velocity (at, wind, flow);
			wind[1] = 0.0f;
		}
		if (flow != NULL || box->gust_left > -1.0f)
		{
			gfloat all[3];

			for (i = 0; i < 3; i++)
				all[i] = wind[i] + (box->gust_left > 0.0f ? box->gust[i] : 0.0f);
			lrg_flame_set_wind (box->flame, all);
			box->gust_left = MAX (box->gust_left - dt, -2.0f);
		}
		if (box->now > 0.0)
			lrg_flame_set_lit (box->flame, box->burning || box->is_burst);
		if (box->is_burst)
		{
			/* What a charge leaves starts at 3000 K and more, but a cell holds 2100 at the most.
			 * So a young ball is drawn as much brighter as eyes would see it, which is white; it
			 * is as cool as its cells after a tenth of a second (a guess). */
			box->age += dt;
			look (self, box->flame, 1.0f + 14.0f * expf (-box->age / 0.035f));
		}
		/* coarse gas goes on in every second step or, where it goes less than a cell in that
		 * time, in every third, by all of them */
		box->owes += dt;
		if (box->waited >= (self->detail > SECOND_BELOW ? 0u : self->detail > PLAIN_BELOW ? 1u : 2u) || box->owes > 0.06f)
		{
			lrg_flame_step (box->flame, box->owes);
			box->owes = 0.0f;
			box->waited = 0;
		}
		else
			box->waited++;
		/* what is finer than the cells does not wait */
		box->flame->ahead = box->owes;
		shine (self, box, dt);
		crackle (self, box, wind, dt);
		smoke_out (self, box, flow, wind, dt);
	}
	if (self->plume != NULL)
	{
		gfloat wind[3] = { 0.0f, 0.0f, 0.0f }, at[3];
		gfloat wide;

		if (_lrg_flame_plume_get_puff (self->plume, 0, at, &wide) && flow != NULL)
			lrg_air_flow_get_velocity (at, wind, flow);
		_lrg_flame_plume_step (self->plume, wind, dt);
	}
}

void
_lrg_flame_level_turn (FlameLevel *self,
                       guint      *round,
                       gfloat      dt)
{
	if (*round == self->round)
	{
		self->round++;
		self->step = (gdouble) dt;
		self->hides = lrg_substance_part_get_state (G_OBJECT (self->world), LRG_FLAME_SYSTEM_SMOKE_HIDES) == LRG_SUBSTANCE_SWITCH_ON;
		_lrg_flame_level_step (self, dt);
	}
	*round = self->round;
}

/* ==========================================================================
 * Asking and drawing
 * ========================================================================== */

gboolean
_lrg_flame_level_has (FlameLevel   *self,
                      const gfloat *point)
{
	guint b;

	for (b = 0; b < self->boxes->len; b++)
		if (is_within (g_ptr_array_index (self->boxes, b), point, 0.0f))
			return TRUE;
	return FALSE;
}

gboolean
_lrg_flame_level_is_seen (FlameLevel *self)
{
	return self->boxes->len > 0;
}

void
_lrg_flame_level_list (FlameLevel *self,
                       GPtrArray  *out)
{
	guint i;

	for (i = 0; i < self->boxes->len; i++)
		g_ptr_array_add (out, ((FlameBox *) g_ptr_array_index (self->boxes, i))->flame);
}

guint
_lrg_flame_level_get_n_boxes (FlameLevel *self)
{
	return self->boxes->len;
}

LrgFlame *
_lrg_flame_level_get_box (FlameLevel *self,
                          guint       index)
{
	return index < self->boxes->len ? ((FlameBox *) g_ptr_array_index (self->boxes, index))->flame : NULL;
}

LrgFlame *
_lrg_flame_level_find (FlameLevel    *self,
                       gconstpointer  key)
{
	guint b;

	for (b = 0; b < self->boxes->len; b++)
	{
		FlameBox *box = g_ptr_array_index (self->boxes, b);

		if (g_ptr_array_find (box->keys, key, NULL))
			return box->flame;
	}
	return NULL;
}

gfloat
_lrg_flame_level_get_detail (FlameLevel *self)
{
	return self->detail;
}

void
_lrg_flame_level_set_detail (FlameLevel *self,
                             gfloat      detail)
{
	detail = CLAMP (detail, 0.25f, 1.0f);
	if (detail == self->detail)
		return;
	self->detail = detail;
	/* the cells are others: what burns makes a new one in the next step */
	g_ptr_array_set_size (self->boxes, 0);
}

void
_lrg_flame_level_set_offline (FlameLevel *self,
                              gboolean    offline)
{
	guint b;

	self->offline = offline;
	for (b = 0; b < self->boxes->len; b++)
		lrg_flame_set_offline (((FlameBox *) g_ptr_array_index (self->boxes, b))->flame, offline);
}

static gfloat
far_from (const FlameBox *box,
          const gfloat   *eye)
{
	gfloat sum = 0.0f;
	guint  k;

	for (k = 0; k < 3; k++)
		sum += (0.5f * (box->low[k] + box->high[k]) - eye[k]) * (0.5f * (box->low[k] + box->high[k]) - eye[k]);
	return sum;
}

gboolean
_lrg_flame_level_render (FlameLevel    *self,
                         guint          depth_texture,
                         gint           width,
                         gint           height,
                         const gfloat  *eye,
                         const gfloat  *view,
                         const gfloat  *projection,
                         LrgLightSet   *lights,
                         const gfloat  *ambient,
                         GError       **error)
{
	gboolean done[MOST_BOXES + MOST_BURSTS] = { FALSE };
	guint    i, b;

	for (i = 0; i < MIN (self->boxes->len, G_N_ELEMENTS (done)); i++)
	{
		gfloat farthest = -1.0f;
		guint  which = 0;

		for (b = 0; b < MIN (self->boxes->len, G_N_ELEMENTS (done)); b++)
			if (!done[b] && far_from (g_ptr_array_index (self->boxes, b), eye) > farthest)
			{
				farthest = far_from (g_ptr_array_index (self->boxes, b), eye);
				which = b;
			}
		done[which] = TRUE;
		if (!lrg_flame_render (((FlameBox *) g_ptr_array_index (self->boxes, which))->flame, depth_texture, width, height, view, projection, lights, ambient, error))
			return FALSE;
	}
	return TRUE;
}
