/* lrg-air-share.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One LrgAirGrid for everything in a level that asks for one.  The level keeps
 * a list of them; there is more than one only when somebody wants other cells
 * or a place outside the box of the first.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-grid-private.h"
#include "lrg-air-share-private.h"

struct _AirShare
{
	guint       users;
	LrgWorld3D *world;           /* weak */
	LrgAirGrid *grid;
	gfloat      min[3];
	gfloat      max[3];
	gfloat      cell;
	gdouble     seen;            /* the moment it last looked at the level */
	gdouble     last;            /* ms that took */
	GHashTable *pools;           /* owner -> GHashTable: AirPool -> shape */
	guint       liquid;          /* the number of the material */
	gboolean    dry;             /* pools are no floors to it */
};

typedef struct
{
	GPtrArray *shares;           /* AirShare */
	gboolean   has_box;
	gfloat     min[3];
	gfloat     size[3];
	gfloat     cell;
	gdouble    cost;             /* ms */
	gboolean   told;             /* that its cells are larger than asked for */
	gboolean   live;             /* no step waits for the grid */
	gboolean   bonded;           /* LrgBond knows of liquid what the air has to know */
	gboolean   offline;          /* each step waits for all there is to wait for */
} Level;

/* The first grid of a small level is there with the first step; what takes
 * longer comes later, and until then there are no walls. */
#define FIRST_WAIT 250u

static void
level_free (gpointer data)
{
	Level *level = data;
	guint  i;

	/* those that are still used go on without the level */
	for (i = 0; i < level->shares->len; i++)
		((AirShare *) g_ptr_array_index (level->shares, i))->world = NULL;
	g_ptr_array_unref (level->shares);
	g_free (level);
}

static Level *
level_of (LrgWorld3D *world,
          gboolean    make)
{
	Level *level = g_object_get_data (G_OBJECT (world), "lrg-air-shares");

	if (level == NULL && make)
	{
		level = g_new0 (Level, 1);
		level->shares = g_ptr_array_new ();
		g_object_set_data_full (G_OBJECT (world), "lrg-air-shares", level, level_free);
	}
	return level;
}

/* Rooms are found by a flood of all cells of twice the size, 36 bytes each
 * while it goes on: that is 600 MB and some 3 s for so many. */
#define MOST_FLOODED (16777216.0)

gfloat
_lrg_air_share_fit_cell (const gfloat *size,
                         gfloat        cell)
{
	gdouble fit = cell;

	while (ceil (size[0] / (2.0 * fit)) * ceil (size[1] / (2.0 * fit)) * ceil (size[2] / (2.0 * fit)) > MOST_FLOODED)
		fit *= 1.25;
	return (gfloat) fit;
}

void
_lrg_air_share_tame_place (const gfloat *min,
                           gfloat       *out)
{
	guint k;

	for (k = 0; k < 3; k++)
		out[k] = isfinite (min[k]) ? CLAMP (min[k], -1e6f, 1e6f) : 0.0f;
}

void
_lrg_air_share_set_box (LrgWorld3D   *world,
                        const gfloat *min,
                        const gfloat *size,
                        gfloat        cell)
{
	Level *level = level_of (world, TRUE);

	level->has_box = min != NULL;
	if (min == NULL)
		return;
	_lrg_air_share_tame_place (min, level->min);
	memcpy (level->size, size, sizeof level->size);
	level->cell = cell;
}

void
_lrg_air_share_set_live (LrgWorld3D *world,
                         gboolean    live)
{
	level_of (world, TRUE)->live = live;
}

void
_lrg_air_share_set_bonded (LrgWorld3D *world,
                           gboolean    bonded)
{
	level_of (world, TRUE)->bonded = bonded;
}

gboolean
_lrg_air_share_is_stale (AirShare *self)
{
	const Level *level = self->world != NULL ? level_of (self->world, FALSE) : NULL;

	return level != NULL && level->bonded != self->dry;
}

static AirShare *
join (LrgWorld3D   *world,
      const gfloat *min,
      const gfloat *size,
      gfloat        cell,
      gboolean      finer,
      gboolean      dry)
{
	Level    *level = level_of (world, TRUE);
	gboolean  outside = FALSE;
	AirShare *self;
	gfloat    place[3];
	gfloat    fit;
	guint     i;
	guint     k;

	_lrg_air_share_tame_place (min, place);
	min = place;
	/* a charge far from the box of the level needs a place of its own */
	for (k = 0; k < 3 && level->has_box && finer; k++)
		outside |= min[k] + 0.5f * size[k] < level->min[k] || min[k] + 0.5f * size[k] > level->min[k] + level->size[k];
	if (level->has_box && !outside)
	{
		min = level->min;
		size = level->size;
		cell = level->cell;
	}
	fit = _lrg_air_share_fit_cell (size, cell);
	if (fit > cell && !level->told)
	{
		level->told = TRUE;
		g_message ("The air of %g x %g x %g m is kept in cells of %g m instead of %g: a smaller box can have finer ones",
		           (gdouble) size[0], (gdouble) size[1], (gdouble) size[2], (gdouble) fit, (gdouble) cell);
	}
	cell = fit;
	for (i = 0; i < level->shares->len; i++)
	{
		self = g_ptr_array_index (level->shares, i);
		if (self->dry != dry || self->cell > 1.001f * cell || (!finer && self->cell < 0.999f * cell))
			continue;
		for (k = 0; k < 3; k++)
			if (min[k] < self->min[k] - 0.5f * cell || min[k] + size[k] > self->max[k] + 0.5f * cell)
				break;
		if (k == 3)
		{
			self->users++;
			return self;
		}
	}
	self = g_new0 (AirShare, 1);
	self->users = 1;
	self->world = world;
	self->cell = cell;
	self->dry = dry;
	for (k = 0; k < 3; k++)
	{
		self->min[k] = min[k];
		self->max[k] = min[k] + size[k];
	}
	self->grid = lrg_air_grid_new (min, size, cell);
	lrg_air_grid_set_skip_movers (self->grid, TRUE);
	self->seen = -1.0;
	self->pools = g_hash_table_new_full (NULL, NULL, NULL, (GDestroyNotify) g_hash_table_unref);
	g_ptr_array_add (level->shares, self);
	return self;
}

AirShare *
_lrg_air_share_join (LrgWorld3D   *world,
                     const gfloat *min,
                     const gfloat *size,
                     gfloat        cell,
                     gboolean      finer)
{
	return join (world, min, size, cell, finer, FALSE);
}

AirShare *
_lrg_air_share_join_gas (LrgWorld3D   *world,
                         const gfloat *min,
                         const gfloat *size,
                         gfloat        cell)
{
	return join (world, min, size, cell, FALSE, level_of (world, TRUE)->bonded);
}

void
_lrg_air_share_leave (AirShare *self)
{
	if (--self->users > 0)
		return;
	if (self->world != NULL)
		g_ptr_array_remove (level_of (self->world, TRUE)->shares, self);
	g_hash_table_unref (self->pools);
	g_object_unref (self->grid);
	g_free (self);
}

LrgAirGrid *
_lrg_air_share_get_grid (AirShare *self)
{
	return self->grid;
}

void
_lrg_air_share_sync (AirShare *self,
                     gboolean  now)
{
	gboolean first = self->seen < 0.0;
	gdouble  time;
	gint64   start;

	self->last = 0.0;
	if (self->world == NULL)
		return;
	time = lrg_world3d_get_fixed_time (self->world);
	if (!now && time == self->seen)
		return;
	self->seen = time;
	start = g_get_monotonic_time ();
	(void) lrg_air_grid_sync_world (self->grid, self->world);
	/* nor does a charge that goes off wait for the first look at a town */
	if (level_of (self->world, TRUE)->live && (!now || (!first && !_lrg_air_share_is_ready (self))))
	{
		if (first)
			(void) lrg_air_grid_update_in_background (self->grid, FIRST_WAIT);
		else
			(void) _lrg_air_grid_update_live (self->grid);
	}
	else
		/* rooms that a wall parts are found one call later */
		while (lrg_air_grid_update (self->grid) && first)
			;
	self->last = (gdouble) (g_get_monotonic_time () - start) * 1e-3;
	if (!first)
		level_of (self->world, TRUE)->cost += self->last;
}

void
_lrg_air_share_set_offline (LrgWorld3D *world,
                            gboolean    offline)
{
	level_of (world, TRUE)->offline = offline;
}

gboolean
_lrg_air_share_is_offline (LrgWorld3D *world)
{
	const Level *level = level_of (world, FALSE);

	return level != NULL && level->offline;
}

gboolean
_lrg_air_share_is_live (LrgWorld3D *world)
{
	const Level *level = level_of (world, FALSE);

	return level != NULL && level->live;
}

gboolean
_lrg_air_share_is_ready (AirShare *self)
{
	g_autoptr(LrgAirSnapshot) snap = lrg_air_grid_ref_snapshot (self->grid);

	return lrg_air_snapshot_get_serial (snap) > 0;
}

gdouble
_lrg_air_share_get_last (AirShare *self)
{
	return self->last;
}

gdouble
_lrg_air_share_take_cost (LrgWorld3D *world)
{
	Level  *level = level_of (world, FALSE);
	gdouble cost = level != NULL ? level->cost : 0.0;

	if (level != NULL)
		level->cost = 0.0;
	return cost;
}

/* ==========================================================================
 * Liquid as a floor
 * ========================================================================== */

static guint
pool_hash (gconstpointer key)
{
	const AirPool *p = key;
	guint          h = 5381;
	guint          k;

	for (k = 0; k < 3; k++)
	{
		h = h * 33u + (guint) (gint) floorf (p->min[k] * 256.0f + 0.5f);
		h = h * 33u + (guint) (gint) floorf (p->max[k] * 256.0f + 0.5f);
	}
	return h;
}

static gboolean
pool_equal (gconstpointer a,
            gconstpointer b)
{
	return memcmp (a, b, sizeof (AirPool)) == 0;
}

static guint
add_pool (AirShare      *self,
          const AirPool *pool)
{
	gfloat half[3];
	gfloat matrix[16];
	guint  k;

	if (self->liquid == 0)
	{
		g_autoptr(LrgAirMaterial) water = lrg_air_material_new_preset ("water");

		self->liquid = lrg_air_grid_add_material (self->grid, water);
	}
	memset (matrix, 0, sizeof matrix);
	matrix[0] = matrix[5] = matrix[10] = matrix[15] = 1.0f;
	for (k = 0; k < 3; k++)
	{
		half[k] = 0.5f * (pool->max[k] - pool->min[k]);
		matrix[12u + k] = 0.5f * (pool->max[k] + pool->min[k]);
	}
	return lrg_air_grid_add_box (self->grid, half, matrix, self->liquid);
}

guint
_lrg_air_share_set_pools (LrgWorld3D    *world,
                          LrgAirGrid    *but,
                          gconstpointer  owner,
                          const AirPool *pools,
                          guint          n)
{
	Level *level = level_of (world, FALSE);
	guint  changed = 0;
	guint  s;
	guint  i;

	for (s = 0; level != NULL && s < level->shares->len; s++)
	{
		AirShare              *self = g_ptr_array_index (level->shares, s);
		GHashTable            *old = g_hash_table_lookup (self->pools, owner);
		g_autoptr(GHashTable)  now = NULL;
		GHashTableIter         iter;
		gpointer               key;
		gpointer               value;

		if (self->grid == but || self->dry || (old == NULL && n == 0))
			continue;
		now = g_hash_table_new_full (pool_hash, pool_equal, g_free, NULL);
		for (i = 0; i < n; i++)
		{
			gpointer shape = old != NULL ? g_hash_table_lookup (old, &pools[i]) : NULL;

			if (g_hash_table_contains (now, &pools[i]))
				continue;
			if (shape == NULL)
			{
				shape = GUINT_TO_POINTER (add_pool (self, &pools[i]));
				changed++;
			}
			g_hash_table_insert (now, g_memdup2 (&pools[i], sizeof (AirPool)), shape);
		}
		if (old != NULL)
		{
			g_hash_table_iter_init (&iter, old);
			while (g_hash_table_iter_next (&iter, &key, &value))
				if (!g_hash_table_contains (now, key))
				{
					lrg_air_grid_remove_shape (self->grid, GPOINTER_TO_UINT (value));
					changed++;
				}
		}
		if (n > 0)
			g_hash_table_replace (self->pools, (gpointer) owner, g_steal_pointer (&now));
		else
			g_hash_table_remove (self->pools, owner);
	}
	return changed;
}
