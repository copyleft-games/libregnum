/* lrg-surface-drops-join.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What LrgSurfaceDrops are joined to.  All that passes between two of them, or
 * between them and an LrgCondition, is taken from the one and booked at the other in
 * the same breath; what the other does not take stays.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-surface-drops-join.h"
#include "lrg-surface-drops-private.h"
#include "lrg-substance-library.h"

#define EVERY    (0.5)       /* s between two talks with the condition: who listens over the net hears each */
#define SHEEN    (0.002)     /* kg/m2, on all of it, and ... */
#define SPOT     (0.02)      /* ... where it is, below which a film stays there: nobody sees beads in that */
#define PATCHES  (48)        /* most in one of them */
#define SLICES   (8)         /* so many advances until every point was compared with what is under it */
#define THIRSTY  (0.005)     /* kg/(m2 s^1/2): of what drinks faster the film on it is the condition's, too */
#define FULL     (0.7)       /* cloth that has more of what it holds wets what it lies on */
#define SQUEEZED (2e-5)      /* m of film that quite full cloth keeps on it; a guess */

/* ==========================================================================
 * A material
 * ========================================================================== */

gboolean
lrg_surface_drops_set_material (LrgSurfaceDrops *self,
                                const gchar     *material,
                                const gchar     *liquid,
                                gdouble          thickness)
{
	LrgSubstanceLibrary    *library = lrg_substance_library_get_default ();
	LrgSubstance           *substance;
	gdouble                 angle;
	gdouble                 water;
	gdouble                 spread;

	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), FALSE);
	g_return_val_if_fail (material != NULL, FALSE);
	substance = lrg_substance_library_get (library, material, NULL);
	if (substance == NULL)
		return FALSE;
	lrg_surface_drops_set_substance (self, lrg_substance_ask, substance, thickness);
	/* what is known of the two together goes before what follows from water */
	angle = lrg_substance_library_get_liquid_angle (library, substance, liquid != NULL ? liquid : "water", lrg_surface_drops_get_liquid (self));
	water = lrg_substance_ask (substance, "water-angle", NAN, 0.0, 0.0);
	spread = lrg_substance_ask (substance, "water-angle-spread", NAN, 0.0, 0.0);
	if (isfinite (angle))
	{
		/* the same roughness and dirt hold every liquid: by the same share */
		const gdouble share = isfinite (spread) && water > 1.0 ? CLAMP (spread / water, 0.0, 1.0) : 0.3;

		lrg_surface_drops_set_angles (self, angle, angle * (1.0 - share));
	}
	return TRUE;
}

/* ==========================================================================
 * A condition
 * ========================================================================== */

typedef struct
{
	gfloat  at[3];
	gdouble radius;
	gdouble area;
	gdouble amount;
	gdouble second;
	gdouble took;
} Patch;

typedef struct
{
	LrgConditionStore   *store;
	guint32              id;
	LrgConditionSurface *surface;
	gint                 water;        /* channels, -1 for none */
	gint                 film;
	gint                 warmth;
	gint                 layer;
	gdouble              least;        /* kg/m2 of it that are told from none */
	gdouble              since;
	gfloat              *known;        /* what the condition has of soaked, by point */
	guint32             *cell;         /* the spot of each point */
	guint               *patch;
	gdouble             *amounts;
	gdouble             *seconds;
	Patch                patches[PATCHES];
} Joint;

static void
joint_free (gpointer data)
{
	Joint *j = data;

	g_object_unref (j->store);
	g_clear_object (&j->surface);
	g_free (j->known);
	g_free (j->cell);
	g_free (j->patch);
	g_free (j->amounts);
	g_free (j->seconds);
	g_free (j);
}

/* What the points have, in few patches: cubes as small as keep the number down. */
static guint
gather (Joint               *j,
        const SurfacePoints *p)
{
	gfloat lo[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
	gfloat hi[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	gfloat size;
	guint  i;
	guint  k;

	for (i = 0; i < p->n; i++)
		for (k = 0; k < 3 && j->amounts[i] + j->seconds[i] > 0.0; k++)
		{
			lo[k] = MIN (lo[k], p->rest[i * 3 + k]);
			hi[k] = MAX (hi[k], p->rest[i * 3 + k]);
		}
	if (lo[0] > hi[0])
		return 0;
	size = MAX (MAX (hi[0] - lo[0], hi[1] - lo[1]), MAX (hi[2] - lo[2], 0.01f)) * 1.001f / 12.0f;
	for (;; size *= 1.3f)
	{
		gint  keys[PATCHES];
		guint n = 0;

		memset (j->patches, 0, sizeof j->patches);
		for (i = 0; i < p->n; i++)
		{
			const gdouble w = j->amounts[i] + j->seconds[i];
			const gfloat *r = &p->rest[i * 3];
			gint          key;
			Patch        *t;

			if (!(w > 0.0))
				continue;
			key = (gint) ((r[0] - lo[0]) / size) + 1024 * ((gint) ((r[1] - lo[1]) / size) + 1024 * (gint) ((r[2] - lo[2]) / size));
			for (k = 0; k < n && keys[k] != key; k++)
				;
			if (k == PATCHES)
				break;
			if (k == n)
				keys[n++] = key;
			j->patch[i] = k;
			t = &j->patches[k];
			t->amount += j->amounts[i];
			t->second += j->seconds[i];
			t->area += p->area[i];
			/* the mean of where it is, by how much */
			for (k = 0; k < 3; k++)
				t->at[k] += (gfloat) (w / (t->amount + t->second)) * (r[k] - t->at[k]);
		}
		if (i < p->n)
			continue;
		for (k = 0; k < n; k++)
			j->patches[k].radius = MAX (sqrt (j->patches[k].area / G_PI), 0.002);
		return n;
	}
}

/* How much of something the condition has at a point, kg/m2. */
static gdouble
there (const Joint        *j,
       const LrgCondition *c,
       gint                channel,
       guint               point)
{
	return j->cell != NULL ? lrg_condition_get_at (c, (guint) channel, j->cell[point]) : lrg_condition_get (c, (guint) channel);
}

/* Puts so many kg there; the share that found room. */
static gdouble
give (Joint       *j,
      gint         channel,
      const Patch *t,
      gdouble      amount)
{
	const gdouble found = lrg_condition_store_happen (j->store, j->id, (guint) channel, t->at, t->radius, amount);

	return CLAMP (found / amount, 0.0, 1.0);
}

/* The water that lies on the thing comes here, all of it that can be found. */
static gdouble
take_film (LrgSurfaceDrops *self,
           Joint           *j)
{
	const LrgCondition *c = lrg_condition_store_look (j->store, j->id);
	SurfacePoints       p;
	gdouble             all;
	gdouble             seen = 0.0;
	gdouble             got = 0.0;
	guint               n;
	guint               i;

	if (c == NULL || j->film < 0)
		return 0.0;
	_lrg_surface_drops_get_points (self, &p);
	/* cotton and wool: what lies on them goes in, and is not seen as beads */
	if (p.uptake >= THIRSTY && j->film != j->water)
		return 0.0;
	all = lrg_condition_get (c, (guint) j->film) * lrg_condition_get_area (c);
	if (!(all > 1e-9))
		return 0.0;
	for (i = 0; i < p.n; i++)
	{
		j->amounts[i] = MAX (there (j, c, j->film, i) - (j->film == j->water ? p.capacity : 0.0), 0.0) * p.area[i];
		j->seconds[i] = 0.0;
		seen += j->amounts[i];
	}
	/* where there is one channel for both, what is more than it holds lies on it */
	if (j->film == j->water)
		all = seen;
	if (!(seen > 1e-9))
		return 0.0;
	for (i = 0; i < p.n; i++)
		j->amounts[i] *= all / seen;
	n = gather (j, &p);
	for (i = 0; i < n; i++)
	{
		guint round;

		for (round = 0; round < 4 && j->patches[i].amount - j->patches[i].took > 1e-10; round++)
		{
			const gdouble off = -lrg_condition_store_happen (j->store, j->id, (guint) j->film, j->patches[i].at, j->patches[i].radius,
			                                                 j->patches[i].took - j->patches[i].amount);

			if (!(off > 1e-12))
				break;
			j->patches[i].took += off;
		}
	}
	for (i = 0; i < p.n; i++)
	{
		const Patch  *t = &j->patches[j->patch[i]];
		const gdouble m = j->amounts[i] > 0.0 ? j->amounts[i] * t->took / t->amount : 0.0;

		if (m <= 0.0)
			continue;
		_lrg_surface_drops_wet_point (self, i, m / p.density, 0.0);
		got += m / p.density;
	}
	_lrg_surface_drops_book (self, got, 0.0, 0.0, 0.0, 0.0);
	return got;
}

/* What was drunk since the last time goes over, and how wet it is comes back. */
static void
give_water (LrgSurfaceDrops *self,
            Joint           *j)
{
	const LrgCondition *c;
	SurfacePoints       p;
	gdouble             refused = 0.0;
	gdouble             dry = 0.0;
	gboolean            enough;
	guint               n;
	guint               i;

	_lrg_surface_drops_get_points (self, &p);
	/* a layer thinner than its precision is none there: it waits here until
	 * there is more */
	for (i = 0; i < p.n && j->layer >= 0; i++)
		dry += p.crust[i];
	c = lrg_condition_store_look (j->store, j->id);
	if (c == NULL)
		return;
	enough = j->layer >= 0 && dry > j->least * lrg_condition_get_area (c);
	for (i = 0; i < p.n; i++)
	{
		j->amounts[i] = j->water >= 0 ? MAX ((gdouble) p.soaked[i] - j->known[i], 0.0) * p.area[i] : 0.0;
		j->seconds[i] = enough ? p.crust[i] : 0.0;
	}
	n = gather (j, &p);
	for (i = 0; i < n; i++)
	{
		Patch        *t = &j->patches[i];
		/* its dry matter is the layer's, the rest is water */
		const gdouble wet = t->amount * (1.0 - p.solids / p.density);

		if (wet > 0.0)
			t->took = give (j, j->water, t, wet);
		if (t->second > 0.0)
			lrg_condition_store_add_layer (j->store, j->id, (guint) j->layer, t->at, t->radius, t->second, wet > 0.0 ? 1.0 : 0.0);
	}
	c = lrg_condition_store_look (j->store, j->id);
	if (c == NULL)
		return;
	{
		/* a condition for which soaking is off takes nothing: then it is kept here */
		gdouble asked = 0.0;
		gdouble took = 0.0;

		for (i = 0; i < n; i++)
		{
			asked += j->patches[i].amount;
			took += j->patches[i].amount * j->patches[i].took;
		}
		if (asked > 0.0 && took <= 0.0)
			return;
	}
	for (i = 0; i < p.n; i++)
	{
		const Patch *t = &j->patches[j->patch[i]];

		if (j->amounts[i] > 0.0 && t->took < 1.0)
		{
			/* no room for it there: back into the film */
			const gdouble back = j->amounts[i] * (1.0 - t->took);

			p.soaked[i] -= (gfloat) (back / p.area[i]);
			_lrg_surface_drops_wet_point (self, i, back / p.density, 0.0);
			refused += back / p.density;
		}
		if (j->seconds[i] > 0.0)
		{
			_lrg_surface_drops_book (self, 0.0, 0.0, 0.0, 0.0, p.crust[i]);
			p.crust[i] = 0.0;
		}
	}
	_lrg_surface_drops_book (self, 0.0, -refused, 0.0, 0.0, 0.0);
	if (j->water < 0)
		return;
	if (j->surface == NULL || lrg_condition_get_detail (c) >= MIN (lrg_condition_surface_get_n_cells (j->surface), 64u))
		for (i = 0; i < p.n; i++)
			p.soaked[i] = (gfloat) MIN (there (j, c, j->water, i), p.capacity > 0.0 ? p.capacity : G_MAXDOUBLE);
	else
	{
		/* it is kept in few spots only: where is known better here, how much
		 * there */
		gdouble sum = 0.0;
		gdouble area = 0.0;
		gdouble by;

		for (i = 0; i < p.n; i++)
		{
			sum += (gdouble) p.soaked[i] * p.area[i];
			area += p.area[i];
		}
		by = sum > 0.0 ? CLAMP (lrg_condition_get (c, (guint) j->water) * area / sum, 0.0, 1.0) : 0.0;
		for (i = 0; i < p.n; i++)
			p.soaked[i] *= (gfloat) by;
	}
	memcpy (j->known, p.soaked, sizeof (gfloat) * p.n);
}

/* The film here goes over, as much of it as finds room. */
static gdouble
give_film (LrgSurfaceDrops *self,
           Joint           *j)
{
	SurfacePoints p;
	gdouble       went = 0.0;
	gdouble       dirt = 0.0;
	guint         n;
	guint         i;

	_lrg_surface_drops_get_points (self, &p);
	for (i = 0; i < p.n; i++)
	{
		j->amounts[i] = p.film[i] * p.density;
		j->seconds[i] = j->layer >= 0 ? p.stain[i] + p.film[i] * p.solids : 0.0;
	}
	n = gather (j, &p);
	for (i = 0; i < n; i++)
	{
		Patch        *t = &j->patches[i];
		const gdouble wet = t->amount * (1.0 - p.solids / p.density);

		t->took = wet > 0.0 ? give (j, j->film, t, wet) : 0.0;
		if (t->second * t->took > 0.0)
			lrg_condition_store_add_layer (j->store, j->id, (guint) j->layer, t->at, t->radius, t->second * t->took, 1.0);
	}
	for (i = 0; i < p.n; i++)
	{
		const gdouble share = j->amounts[i] > 0.0 ? j->patches[j->patch[i]].took : 0.0;

		if (share <= 0.0)
			continue;
		went += share * p.film[i];
		p.film[i] -= share * p.film[i];
		if (j->layer >= 0)
		{
			dirt += share * p.stain[i];
			p.stain[i] -= share * p.stain[i];
		}
	}
	_lrg_surface_drops_book (self, 0.0, 0.0, went, 0.0, dirt);
	return went;
}

static void
follow_condition (LrgSurfaceDrops *self,
                  gdouble          dt,
                  gpointer         data)
{
	Joint              *j = data;
	const LrgCondition *c;
	SurfacePoints       p;
	gdouble             mean;
	gboolean            ours;

	j->since += dt;
	_lrg_surface_drops_get_points (self, &p);
	ours = p.uptake < THIRSTY || j->film < 0 || j->film == j->water;
	if (j->since >= EVERY)
	{
		j->since = 0.0;
		give_water (self, j);
		if (!ours)
			(void) give_film (self, j);
	}
	/* at once, in the same moment of the store: a moment later much of it would have
	 * run off there */
	if (!ours || j->film < 0 || (c = lrg_condition_store_look (j->store, j->id)) == NULL)
		return;
	mean = lrg_condition_get (c, (guint) j->film);
	if (mean > SHEEN || mean > SPOT * lrg_condition_get_cover (c, (guint) j->film))
		(void) take_film (self, j);
}

void
lrg_surface_drops_set_condition (LrgSurfaceDrops     *self,
                                 LrgConditionStore   *store,
                                 guint32              id,
                                 LrgConditionSurface *surface,
                                 const gchar         *layer)
{
	const LrgCondition *c;
	LrgConditionKinds  *kinds;
	SurfacePoints       p;
	Joint              *j;
	guint               i;

	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	g_return_if_fail (store == NULL || LRG_IS_CONDITION_STORE (store));
	g_return_if_fail (surface == NULL || LRG_IS_CONDITION_SURFACE (surface));
	_lrg_surface_drops_set_follow (self, follow_condition, NULL, NULL);
	if (store == NULL)
		return;
	_lrg_surface_drops_get_points (self, &p);
	kinds = lrg_condition_store_get_kinds (store);
	j = g_new0 (Joint, 1);
	j->store = g_object_ref (store);
	j->id = id;
	g_set_object (&j->surface, surface);
	j->water = lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_WATER);
	/* water that lies on a thing has a channel of its own, where there is one */
	j->film = lrg_condition_kinds_find_channel (kinds, "film");
	if (j->film < 0)
		j->film = j->water;
	j->warmth = lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_TEMPERATURE);
	j->layer = lrg_condition_kinds_find_layer (kinds, layer != NULL ? layer : "mud");
	if (j->layer >= 0)
		j->least = lrg_condition_kinds_get_layer (kinds, (guint) j->layer)->precision;
	j->known = g_new0 (gfloat, p.n);
	j->patch = g_new0 (guint, p.n);
	j->amounts = g_new0 (gdouble, p.n);
	j->seconds = g_new0 (gdouble, p.n);
	if (surface != NULL)
	{
		j->cell = g_new (guint32, p.n);
		for (i = 0; i < p.n; i++)
			j->cell[i] = lrg_condition_surface_find_cell (surface, &p.rest[i * 3]);
	}
	/* it is as wet as its condition says from the start */
	c = lrg_condition_store_look (store, id);
	for (i = 0; i < p.n && c != NULL && j->water >= 0; i++)
		p.soaked[i] = j->known[i] = (gfloat) MIN (there (j, c, j->water, i), p.capacity > 0.0 ? p.capacity : G_MAXDOUBLE);
	_lrg_surface_drops_set_follow (self, follow_condition, j, joint_free);
}

gdouble
lrg_surface_drops_rest_in_condition (LrgSurfaceDrops *self)
{
	Joint *j;

	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), 0.0);
	j = _lrg_surface_drops_get_follow (self, follow_condition);
	if (j == NULL || j->film < 0)
		return 0.0;
	give_water (self, j);
	_lrg_surface_drops_flatten (self, NULL);
	return give_film (self, j);
}

gdouble
lrg_surface_drops_wake_from_condition (LrgSurfaceDrops *self)
{
	Joint *j;

	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), 0.0);
	j = _lrg_surface_drops_get_follow (self, follow_condition);
	if (j == NULL)
		return 0.0;
	give_water (self, j);
	return take_film (self, j);
}

gdouble
_lrg_surface_drops_get_mass (LrgSurfaceDrops *self)
{
	const Joint          *j = _lrg_surface_drops_get_follow (self, follow_condition);
	LrgSurfaceDropsTotals t;
	SurfacePoints         p;
	gdouble               in = 0.0;
	guint                 i;

	lrg_surface_drops_get_totals (self, &t);
	_lrg_surface_drops_get_points (self, &p);
	/* in the material: what the condition has not been told of yet */
	for (i = 0; i < p.n && t.drunk > 0.0; i++)
		in += MAX (p.soaked[i] - (j != NULL ? j->known[i] : 0.0f), 0.0f) * p.area[i];
	return (t.drops + t.film) * p.density + t.stain + t.crust + in * (1.0 - p.solids / p.density);
}

gdouble
lrg_surface_drops_get_condition_temperature (LrgSurfaceDrops *self)
{
	const LrgCondition *c;
	Joint              *j;

	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), NAN);
	j = _lrg_surface_drops_get_follow (self, follow_condition);
	c = j != NULL && j->warmth >= 0 ? lrg_condition_store_look (j->store, j->id) : NULL;
	return c != NULL ? lrg_condition_get (c, (guint) j->warmth) : NAN;
}

/* ==========================================================================
 * What is under it
 * ========================================================================== */

typedef struct
{
	LrgSurfaceDrops *under;
	gdouble          gap;
	guint            slice;
	gdouble          since[SLICES];
	gint32          *match;        /* the point under each, or -1 */
	guint8          *covered;      /* of the points under it */
	GHashTable      *places;       /* cube -> first point in it + 1 */
	gint32          *next;
	gfloat           size;
	guint32          pose;
} Layer;

static void
layer_free (gpointer data)
{
	Layer *l = data;

	_lrg_surface_drops_press (l->under, NULL);
	g_object_unref (l->under);
	g_hash_table_unref (l->places);
	g_free (l->match);
	g_free (l->covered);
	g_free (l->next);
	g_free (l);
}

static gint64
cube_of (const Layer  *l,
         const gfloat *p,
         gint          x,
         gint          y,
         gint          z)
{
	return ((gint64) floorf (p[0] / l->size) + x + 1000000) + ((gint64) floorf (p[1] / l->size) + y + 1000000) * G_GINT64_CONSTANT (2097152) +
	       ((gint64) floorf (p[2] / l->size) + z + 1000000) * G_GINT64_CONSTANT (4398046511104);
}

static void
sort_places (Layer               *l,
             const SurfacePoints *u)
{
	guint i;

	if (l->pose == u->pose && g_hash_table_size (l->places) > 0)
		return;
	l->pose = u->pose;
	g_hash_table_remove_all (l->places);
	for (i = 0; i < u->n; i++)
	{
		gint64   key = cube_of (l, _lrg_surface_drops_get_place (l->under, i), 0, 0, 0);
		gpointer first = g_hash_table_lookup (l->places, &key);

		l->next[i] = GPOINTER_TO_INT (first) - 1;
		if (first == NULL)
			g_hash_table_insert (l->places, g_memdup2 (&key, sizeof key), GINT_TO_POINTER ((gint) i + 1));
		else
			g_hash_table_replace (l->places, g_memdup2 (&key, sizeof key), GINT_TO_POINTER ((gint) i + 1));
	}
}

/* The nearest point under one, when the two surfaces are as near there as the gap:
 * how far aside it is does not count, the points are not that dense. */
static gint32
find_under (Layer        *l,
            const gfloat *p)
{
	gfloat best = l->size * l->size;
	gint32 found = -1;
	gint   x;
	gint   y;
	gint   z;

	for (z = -1; z <= 1; z++)
		for (y = -1; y <= 1; y++)
			for (x = -1; x <= 1; x++)
			{
				const gint64 key = cube_of (l, p, x, y, z);
				gint32       i;

				for (i = GPOINTER_TO_INT (g_hash_table_lookup (l->places, &key)) - 1; i >= 0; i = l->next[i])
				{
					const gfloat *q = _lrg_surface_drops_get_place (l->under, (guint) i);
					const gfloat  d[3] = { p[0] - q[0], p[1] - q[1], p[2] - q[2] };
					const gfloat  d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];

					if (d2 < best)
					{
						best = d2;
						found = i;
					}
				}
			}
	if (found >= 0)
	{
		const gfloat *q = _lrg_surface_drops_get_place (l->under, (guint) found);
		const gfloat *n = _lrg_surface_drops_get_normal (l->under, (guint) found);

		if (fabs ((p[0] - q[0]) * n[0] + (p[1] - q[1]) * n[1] + (p[2] - q[2]) * n[2]) > l->gap)
			return -1;
	}
	return found;
}

/* A film goes over from one to the other, with its part of the dirt. */
static void
pour (LrgSurfaceDrops *from,
      SurfacePoints   *f,
      guint            i,
      LrgSurfaceDrops *to,
      guint            k,
      gdouble          volume)
{
	const gdouble dirt = f->stain[i] * MIN (volume / f->film[i], 1.0);

	f->film[i] -= volume;
	f->stain[i] -= dirt;
	_lrg_surface_drops_book (from, 0.0, 0.0, volume, 0.0, dirt);
	_lrg_surface_drops_book (to, volume, 0.0, 0.0, dirt, 0.0);
	_lrg_surface_drops_wet_point (to, k, volume, dirt);
}

static void
cover (Layer *l,
       guint  n,
       guint  n_under)
{
	guint i;

	memset (l->covered, 0, n_under);
	for (i = 0; i < n; i++)
		if (l->match[i] >= 0)
			l->covered[l->match[i]] = 1;
	_lrg_surface_drops_press (l->under, l->covered);
}

static void
follow_under (LrgSurfaceDrops *self,
              gdouble          dt,
              gpointer         data)
{
	Layer        *l = data;
	SurfacePoints c;
	SurfacePoints u;
	gdouble       h;
	guint         i;

	for (i = 0; i < SLICES; i++)
		l->since[i] += dt;
	l->slice = (l->slice + 1) % SLICES;
	h = l->since[l->slice];
	l->since[l->slice] = 0.0;
	_lrg_surface_drops_get_points (self, &c);
	_lrg_surface_drops_get_points (l->under, &u);
	if (l->slice == 0)
	{
		sort_places (l, &u);
		cover (l, c.n, u.n);
	}
	_lrg_surface_drops_flatten (l->under, l->covered);
	for (i = l->slice; i < c.n; i += SLICES)
	{
		const gint32  k = l->match[i] = find_under (l, _lrg_surface_drops_get_place (self, i));
		const gdouble area = c.area[i];
		gdouble       full;

		if (k < 0)
			continue;
		full = c.capacity > 0.0 ? c.soaked[i] / c.capacity : 1.0;
		if (c.uptake > 0.0 && full < 1.0 && u.film[k] > 0.0)
		{
			/* it drinks, as from what lies on its other side */
			const gdouble had = c.soaked[i];
			const gdouble want = MIN (sqrt (had * had + c.uptake * c.uptake * h), c.capacity) - had;
			const gdouble take = MIN (want * area / c.density, u.film[k]);
			const gdouble dirt = u.stain[k] * take / u.film[k];

			u.film[k] -= take;
			u.stain[k] -= dirt;
			c.soaked[i] += (gfloat) (take * c.density / area);
			_lrg_surface_drops_book (l->under, 0.0, 0.0, take, 0.0, dirt);
			_lrg_surface_drops_book (self, take, take, 0.0, dirt, 0.0);
			_lrg_surface_drops_leave (self, i, dirt, take);
		}
		if (full > FULL && c.uptake > 0.0)
		{
			const gdouble want = SQUEEZED * (full - FULL) / (1.0 - FULL) - u.film[k] / u.area[k];
			const gdouble give = MIN (want * area * (1.0 - exp (-h / 2.0)), (c.soaked[i] - FULL * c.capacity) * area / c.density);

			if (give > 0.0)
			{
				c.soaked[i] -= (gfloat) (give * c.density / area);
				_lrg_surface_drops_book (self, 0.0, -give, give, 0.0, 0.0);
				_lrg_surface_drops_book (l->under, give, 0.0, 0.0, 0.0, 0.0);
				_lrg_surface_drops_wet_point (l->under, (guint) k, give, 0.0);
			}
		}
		{
			const gdouble d = c.film[i] / area - u.film[k] / u.area[k];
			const gdouble v = 0.5 * fabs (d) * MIN (area, u.area[k]) * (1.0 - exp (-h / 0.2));

			if (d > 1e-7)
				pour (self, &c, i, l->under, (guint) k, MIN (v, c.film[i]));
			else if (d < -1e-7 && full > 0.99)
				pour (l->under, &u, (guint) k, self, i, MIN (v, u.film[k]));
		}
	}
}

void
lrg_surface_drops_set_under (LrgSurfaceDrops *self,
                             LrgSurfaceDrops *under,
                             gdouble          gap)
{
	SurfacePoints c;
	SurfacePoints u;
	LrgSurfaceDrops *below;
	Layer        *l;
	guint         i;

	g_return_if_fail (LRG_IS_SURFACE_DROPS (self));
	g_return_if_fail (under == NULL || LRG_IS_SURFACE_DROPS (under));
	/* each holds the one under it: in a ring none would ever go */
	for (below = under; below != NULL; below = l != NULL ? l->under : NULL)
	{
		g_return_if_fail (below != self);
		l = _lrg_surface_drops_get_follow (below, follow_under);
	}
	_lrg_surface_drops_set_follow (self, follow_under, NULL, NULL);
	if (under == NULL)
		return;
	_lrg_surface_drops_get_points (self, &c);
	_lrg_surface_drops_get_points (under, &u);
	l = g_new0 (Layer, 1);
	l->under = g_object_ref (under);
	l->gap = isfinite (gap) ? CLAMP (gap, 1e-5, 1.0) : 0.002;
	for (i = 0; i < u.n; i++)
		l->size = MAX (l->size, u.area[i]);
	l->size = MAX (1.5f * sqrtf (l->size), 1.5f * (gfloat) l->gap);
	l->match = g_new (gint32, c.n);
	memset (l->match, 0xff, sizeof (gint32) * c.n);
	l->covered = g_new0 (guint8, u.n);
	l->next = g_new (gint32, u.n);
	l->places = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	sort_places (l, &u);
	for (i = 0; i < c.n; i++)
		l->match[i] = find_under (l, _lrg_surface_drops_get_place (self, i));
	cover (l, c.n, u.n);
	_lrg_surface_drops_set_follow (self, follow_under, l, layer_free);
}

gdouble
lrg_surface_drops_get_touching (LrgSurfaceDrops *self)
{
	SurfacePoints c;
	Layer        *l;
	gdouble       sum = 0.0;
	gdouble       all = 0.0;
	guint         i;

	g_return_val_if_fail (LRG_IS_SURFACE_DROPS (self), 0.0);
	l = _lrg_surface_drops_get_follow (self, follow_under);
	if (l == NULL)
		return 0.0;
	_lrg_surface_drops_get_points (self, &c);
	for (i = 0; i < c.n; i++)
	{
		all += c.area[i];
		sum += l->match[i] >= 0 ? c.area[i] : 0.0;
	}
	return sum / all;
}
