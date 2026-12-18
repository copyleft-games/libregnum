/* lrg-destructible-heightfield.c - Craters in a terrain asset
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The asset's samples sit at local (x * cell, height, z * cell); the
 * transform places them in the world. A crater changes the samples
 * within twice its radius (bowl and rim, the profile of
 * lrg_destructible_terrain_crater_profile()) and, with a scorch
 * material, the cells inside 0.9 radius. Every changed sample and cell
 * remembers its original value once: restore puts them back, and the
 * rollback state is the sparse list of changed samples and cells with
 * their current values, in index order.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-destructible-heightfield.h"
#include "lrg-destructible.h"
#include "lrg-destructible-terrain.h"
#include "lrg-damage-event.h"
#include "../core/lrg-math3d.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"

#define STATE_MAGIC (0x4c524448u)   /* "LRDH" */

struct _LrgDestructibleHeightfield
{
	GObject                 parent_instance;

	gchar                  *id;
	LrgTerrainAsset        *asset;
	LrgDestructionMaterial *material;
	gfloat                  matrix[16];
	gfloat                  inverse[16];
	GHashTable             *heights;     /* sample index -> original height (gfloat in a pointer-sized box) */
	GHashTable             *cells;       /* cell index -> original material + 1 */
	LrgDestructibleState    state;
	guint                   craters;
	gdouble                 crater_scale;
	gdouble                 max_depth;
	gdouble                 rim;
	gint                    scorch_material;
};

enum
{
	PROP_0,
	PROP_CRATER_SCALE,
	PROP_MAX_DEPTH,
	PROP_RIM,
	PROP_SCORCH_MATERIAL,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void lrg_destructible_heightfield_destructible_init (LrgDestructibleInterface *iface);
static void lrg_destructible_heightfield_sim_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgDestructibleHeightfield, lrg_destructible_heightfield, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL,
                                                      lrg_destructible_heightfield_sim_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_DESTRUCTIBLE,
                                                      lrg_destructible_heightfield_destructible_init))

static void
lrg_destructible_heightfield_finalize (GObject *object)
{
	LrgDestructibleHeightfield *self = LRG_DESTRUCTIBLE_HEIGHTFIELD (object);

	g_free (self->id);
	g_clear_object (&self->asset);
	g_clear_object (&self->material);
	g_hash_table_unref (self->heights);
	g_hash_table_unref (self->cells);
	G_OBJECT_CLASS (lrg_destructible_heightfield_parent_class)->finalize (object);
}

static void
lrg_destructible_heightfield_get_property (GObject    *object,
                                           guint       prop_id,
                                           GValue     *value,
                                           GParamSpec *pspec)
{
	LrgDestructibleHeightfield *self = LRG_DESTRUCTIBLE_HEIGHTFIELD (object);

	switch (prop_id)
	{
	case PROP_CRATER_SCALE:
		g_value_set_double (value, self->crater_scale);
		break;
	case PROP_MAX_DEPTH:
		g_value_set_double (value, self->max_depth);
		break;
	case PROP_RIM:
		g_value_set_double (value, self->rim);
		break;
	case PROP_SCORCH_MATERIAL:
		g_value_set_int (value, self->scorch_material);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_destructible_heightfield_set_property (GObject      *object,
                                           guint         prop_id,
                                           const GValue *value,
                                           GParamSpec   *pspec)
{
	LrgDestructibleHeightfield *self = LRG_DESTRUCTIBLE_HEIGHTFIELD (object);

	switch (prop_id)
	{
	case PROP_CRATER_SCALE:
		self->crater_scale = g_value_get_double (value);
		break;
	case PROP_MAX_DEPTH:
		self->max_depth = g_value_get_double (value);
		break;
	case PROP_RIM:
		self->rim = g_value_get_double (value);
		break;
	case PROP_SCORCH_MATERIAL:
		self->scorch_material = g_value_get_int (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_destructible_heightfield_class_init (LrgDestructibleHeightfieldClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	GParamFlags   rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_destructible_heightfield_finalize;
	object_class->get_property = lrg_destructible_heightfield_get_property;
	object_class->set_property = lrg_destructible_heightfield_set_property;

	/**
	 * LrgDestructibleHeightfield:crater-scale:
	 *
	 * An explosion's crater radius is its radius times this (as
	 * #LrgDestructibleTerrain:crater-scale).
	 *
	 * Since: 0.16
	 */
	properties[PROP_CRATER_SCALE] = g_param_spec_double ("crater-scale", NULL, NULL, 0.01, 100.0, 0.6, rw);
	/**
	 * LrgDestructibleHeightfield:max-depth:
	 *
	 * The deepest a crater digs, in metres.
	 *
	 * Since: 0.16
	 */
	properties[PROP_MAX_DEPTH] = g_param_spec_double ("max-depth", NULL, NULL, 0.0, 1.0e4, 3.0, rw);
	/**
	 * LrgDestructibleHeightfield:rim:
	 *
	 * The rim's height as a fraction of the depth.
	 *
	 * Since: 0.16
	 */
	properties[PROP_RIM] = g_param_spec_double ("rim", NULL, NULL, 0.0, 10.0, 0.25, rw);
	/**
	 * LrgDestructibleHeightfield:scorch-material:
	 *
	 * The asset cell material (layer) a crater's floor becomes; -1
	 * leaves the cells alone.
	 *
	 * Since: 0.16
	 */
	properties[PROP_SCORCH_MATERIAL] = g_param_spec_int ("scorch-material", NULL, NULL, -1, G_MAXINT, -1, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_destructible_heightfield_init (LrgDestructibleHeightfield *self)
{
	lrg_math3d_identity (self->matrix);
	lrg_math3d_identity (self->inverse);
	self->heights = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, g_free);
	self->cells = g_hash_table_new (g_direct_hash, g_direct_equal);
	self->state = LRG_DESTRUCTIBLE_STATE_INTACT;
	self->crater_scale = 0.6;
	self->max_depth = 3.0;
	self->rim = 0.25;
	self->scorch_material = -1;
}

LrgDestructibleHeightfield *
lrg_destructible_heightfield_new (const gchar            *id,
                                  LrgTerrainAsset        *asset,
                                  LrgDestructionMaterial *material)
{
	LrgDestructibleHeightfield *self;

	g_return_val_if_fail (id != NULL && *id != '\0', NULL);
	g_return_val_if_fail (LRG_IS_TERRAIN_ASSET (asset), NULL);

	self = g_object_new (LRG_TYPE_DESTRUCTIBLE_HEIGHTFIELD, NULL);
	self->id = g_strdup (id);
	self->asset = g_object_ref (asset);
	self->material = material != NULL ? g_object_ref (material) : lrg_destruction_material_new_preset ("dirt", NULL);
	return self;
}

LrgTerrainAsset *
lrg_destructible_heightfield_get_asset (LrgDestructibleHeightfield *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_HEIGHTFIELD (self), NULL);
	return self->asset;
}

void
lrg_destructible_heightfield_set_transform (LrgDestructibleHeightfield *self,
                                            const gfloat               *matrix)
{
	gfloat inv[16];

	g_return_if_fail (LRG_IS_DESTRUCTIBLE_HEIGHTFIELD (self));
	g_return_if_fail (matrix != NULL);
	if (!lrg_math3d_invert (matrix, inv))
		return;   /* a degenerate matrix (zero scale) keeps the old placement */
	memcpy (self->matrix, matrix, sizeof (self->matrix));
	memcpy (self->inverse, inv, sizeof (self->inverse));
}

/* the vertical world scale (local height to world metres) */
static gdouble
height_scale (LrgDestructibleHeightfield *self)
{
	gdouble s = sqrt ((gdouble) self->matrix[4] * self->matrix[4] + (gdouble) self->matrix[5] * self->matrix[5] +
	                  (gdouble) self->matrix[6] * self->matrix[6]);

	return s > 1e-9 ? s : 1.0;
}

static void
set_state (LrgDestructibleHeightfield *self,
           LrgDestructibleState        state)
{
	LrgDestructibleState old = self->state;

	self->state = state;
	if (old != state)
		lrg_destructible_emit_state_changed (LRG_DESTRUCTIBLE (self), old, state);
}

/* a sample's height, remembering its original first */
static void
put_height (LrgDestructibleHeightfield *self,
            guint                       nx,
            guint                       x,
            guint                       z,
            gfloat                      h)
{
	gpointer key = GUINT_TO_POINTER ((guint) (z * nx + x));

	if (!g_hash_table_contains (self->heights, key))
	{
		gfloat *orig = g_new (gfloat, 1);

		*orig = lrg_terrain_asset_get_height (self->asset, x, z);
		g_hash_table_insert (self->heights, key, orig);
	}
	lrg_terrain_asset_set_height (self->asset, x, z, h);
}

static void
put_cell (LrgDestructibleHeightfield *self,
          guint                       cx,
          guint                       x,
          guint                       z,
          guint                       material)
{
	gpointer key = GUINT_TO_POINTER ((guint) (z * cx + x));

	if (!g_hash_table_contains (self->cells, key))
		g_hash_table_insert (self->cells, key,
		                     GUINT_TO_POINTER (lrg_terrain_asset_get_cell_material (self->asset, x, z) + 1));
	lrg_terrain_asset_set_cell_material (self->asset, x, z, material);
}

guint
lrg_destructible_heightfield_crater (LrgDestructibleHeightfield *self,
                                     gdouble                     x,
                                     gdouble                     z,
                                     gdouble                     radius,
                                     gdouble                     depth)
{
	guint   nx;
	guint   nz;
	guint   cx;
	guint   cz;
	gfloat  cell;
	gdouble hs;
	guint   i;
	guint   j;
	guint   i0 = 0;
	guint   j0 = 0;
	guint   i1;
	guint   j1;
	guint   changed = 0;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_HEIGHTFIELD (self), 0);

	depth = MIN (depth, self->max_depth);
	if (!(radius > 0.0) || !(depth > 0.0) || !isfinite (x) || !isfinite (z) || !isfinite (radius))
		return 0;
	lrg_terrain_asset_get_samples (self->asset, &nx, &nz);
	lrg_terrain_asset_get_cells (self->asset, &cx, &cz);
	cell = lrg_terrain_asset_get_cell_size (self->asset);
	hs = height_scale (self);
	i1 = nx;
	j1 = nz;
	if (nx == 0 || nz == 0 || !(cell > 0.0f))
		return 0;

	/* only the samples under the crater's square (its corners taken
	 * into the asset's frame) */
	{
		gfloat lo[2] = { G_MAXFLOAT, G_MAXFLOAT };
		gfloat hi[2] = { -G_MAXFLOAT, -G_MAXFLOAT };
		guint  c;

		for (c = 0; c < 4; c++)
		{
			gfloat w[3] = { (gfloat) (x + ((c & 1) ? 2.0 : -2.0) * radius), 0.0f,
			                (gfloat) (z + ((c & 2) ? 2.0 : -2.0) * radius) };
			gfloat l[3];

			lrg_math3d_transform_point (self->inverse, w, l);
			lo[0] = MIN (lo[0], l[0]);
			lo[1] = MIN (lo[1], l[2]);
			hi[0] = MAX (hi[0], l[0]);
			hi[1] = MAX (hi[1], l[2]);
		}
		if (hi[0] < 0.0f || hi[1] < 0.0f || lo[0] > (gfloat) (nx - 1) * cell || lo[1] > (gfloat) (nz - 1) * cell)
			return 0;
		i0 = lo[0] > 0.0f ? (guint) floorf (lo[0] / cell) : 0;
		j0 = lo[1] > 0.0f ? (guint) floorf (lo[1] / cell) : 0;
		i1 = MIN ((guint) ceilf (hi[0] / cell) + 1, nx);
		j1 = MIN ((guint) ceilf (hi[1] / cell) + 1, nz);
	}

	/* samples: the profile at each sample's world distance (the world
	 * may scale the asset), converted back to local height */
	for (j = j0; j < j1; j++)
		for (i = i0; i < i1; i++)
		{
			gfloat  lp[3] = { (gfloat) i * cell, 0.0f, (gfloat) j * cell };
			gfloat  wp[3];
			gdouble r;
			gdouble d;
			gfloat  h;
			gfloat  nh;

			lrg_math3d_transform_point (self->matrix, lp, wp);
			r = sqrt ((wp[0] - x) * (wp[0] - x) + (wp[2] - z) * (wp[2] - z));
			if (r >= 2.0 * radius)
				continue;
			d = lrg_destructible_terrain_crater_profile (r, radius, depth, self->rim);
			if (d == 0.0)
				continue;
			h = lrg_terrain_asset_get_height (self->asset, i, j);
			nh = (gfloat) ((gdouble) h + d / hs);
			if (nh == h)
				continue;
			put_height (self, nx, i, j, nh);
			changed++;
		}
	/* the scorched floor */
	if (self->scorch_material >= 0)
		for (j = j0; j < MIN (j1, cz); j++)
			for (i = i0; i < MIN (i1, cx); i++)
			{
				gfloat  lp[3] = { ((gfloat) i + 0.5f) * cell, 0.0f, ((gfloat) j + 0.5f) * cell };
				gfloat  wp[3];
				gdouble r2;

				lrg_math3d_transform_point (self->matrix, lp, wp);
				r2 = (wp[0] - x) * (wp[0] - x) + (wp[2] - z) * (wp[2] - z);
				if (r2 < 0.81 * radius * radius &&
				    lrg_terrain_asset_get_cell_material (self->asset, i, j) != (guint) self->scorch_material)
				{
					put_cell (self, cx, i, j, (guint) self->scorch_material);
					changed++;
				}
			}
	if (changed > 0)
	{
		self->craters++;
		set_state (self, LRG_DESTRUCTIBLE_STATE_DAMAGED);
	}
	return changed;
}

guint
lrg_destructible_heightfield_get_crater_count (LrgDestructibleHeightfield *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_HEIGHTFIELD (self), 0);
	return self->craters;
}

/* ==========================================================================
 * LrgDestructible
 * ========================================================================== */

static const gchar *
hf_get_id (LrgDestructible *d)
{
	return LRG_DESTRUCTIBLE_HEIGHTFIELD (d)->id;
}

static LrgDestructionDimension
hf_get_dimension (LrgDestructible *d)
{
	return LRG_DESTRUCTION_DIMENSION_3D;
}

/* the asset's eight corners (its height range) through the matrix */
static void
hf_get_bounds (LrgDestructible *d,
               gdouble         *min,
               gdouble         *max)
{
	LrgDestructibleHeightfield *self = LRG_DESTRUCTIBLE_HEIGHTFIELD (d);
	const gfloat               *h;
	guint                       n = 0;
	gfloat                      lo = G_MAXFLOAT;
	gfloat                      hi = -G_MAXFLOAT;
	gfloat                      sx;
	gfloat                      sz;
	guint                       k;
	guint                       c;

	h = lrg_terrain_asset_get_heights (self->asset, &n);
	for (k = 0; k < n; k++)
	{
		lo = MIN (lo, h[k]);
		hi = MAX (hi, h[k]);
	}
	if (n == 0)
		lo = hi = 0.0f;
	lrg_terrain_asset_get_size (self->asset, &sx, &sz);
	for (k = 0; k < 3; k++)
	{
		min[k] = G_MAXDOUBLE;
		max[k] = -G_MAXDOUBLE;
	}
	for (c = 0; c < 8; c++)
	{
		gfloat lp[3] = { (c & 1) ? sx : 0.0f, (c & 2) ? hi : lo, (c & 4) ? sz : 0.0f };
		gfloat wp[3];

		lrg_math3d_transform_point (self->matrix, lp, wp);
		for (k = 0; k < 3; k++)
		{
			min[k] = MIN (min[k], wp[k]);
			max[k] = MAX (max[k], wp[k]);
		}
	}
	/* a crater can dig down to max-depth below what is there now */
	min[1] -= self->max_depth;
}

static LrgDestructionMaterial *
hf_get_material (LrgDestructible *d)
{
	return LRG_DESTRUCTIBLE_HEIGHTFIELD (d)->material;
}

static LrgDestructibleState
hf_get_state (LrgDestructible *d)
{
	return LRG_DESTRUCTIBLE_HEIGHTFIELD (d)->state;
}

/* As LrgDestructibleTerrain: radius from the event, depth from the
 * energy that reaches the ground (V = E / toughness, D = 2 V / (pi R²)) */
static gboolean
hf_apply_damage (LrgDestructible       *d,
                 const LrgDamageEvent  *event,
                 LrgDamageResult       *result,
                 GError               **error)
{
	LrgDestructibleHeightfield *self = LRG_DESTRUCTIBLE_HEIGHTFIELD (d);
	gfloat                      wp[3];
	gfloat                      lp[3];
	gfloat                      ground;
	gfloat                      top[3];
	gfloat                      wtop[3];
	gdouble                     p[3];
	gdouble                     effective;
	gdouble                     radius;
	gdouble                     depth;
	gdouble                     volume;

	if (event->kind == LRG_DAMAGE_KIND_SLICE)
		return TRUE;
	wp[0] = (gfloat) event->position[0];
	wp[1] = (gfloat) event->position[1];
	wp[2] = (gfloat) event->position[2];
	lrg_math3d_transform_point (self->inverse, wp, lp);
	if (!lrg_terrain_asset_sample_height (self->asset, lp[0], lp[2], &ground))
		return TRUE;
	top[0] = lp[0];
	top[1] = ground;
	top[2] = lp[2];
	lrg_math3d_transform_point (self->matrix, top, wtop);
	p[0] = event->position[0];
	p[1] = wtop[1];
	p[2] = event->position[2];
	effective = lrg_destruction_material_effective_damage (self->material, event->type,
	                                                       lrg_damage_event_energy_at (event, p));
	if (effective <= 0.0)
		return TRUE;
	radius = MAX (event->radius, 0.25) * self->crater_scale;
	volume = effective / MAX (lrg_destruction_material_get_toughness (self->material), 1.0);
	depth = 2.0 * volume / (G_PI * radius * radius);
	if (lrg_destructible_heightfield_crater (self, p[0], p[2], radius, depth) == 0)
		return TRUE;
	result->hit = TRUE;
	memcpy (result->hit_point, p, sizeof (p));
	result->hit_normal[0] = 0.0;
	result->hit_normal[1] = 1.0;
	result->hit_normal[2] = 0.0;
	result->energy_absorbed += effective;
	result->pieces_damaged++;
	result->volume_removed += G_PI * radius * radius * MIN (depth, self->max_depth) * 0.5;
	return TRUE;
}

/* every changed sample and cell back to its original */
static void
put_back (LrgDestructibleHeightfield *self)
{
	GHashTableIter it;
	gpointer       key;
	gpointer       value;
	guint          nx;
	guint          nz;
	guint          cx;
	guint          cz;

	lrg_terrain_asset_get_samples (self->asset, &nx, &nz);
	lrg_terrain_asset_get_cells (self->asset, &cx, &cz);
	g_hash_table_iter_init (&it, self->heights);
	while (g_hash_table_iter_next (&it, &key, &value))
	{
		guint idx = GPOINTER_TO_UINT (key);

		if (idx < nx * nz)
			lrg_terrain_asset_set_height (self->asset, idx % nx, idx / nx, *(gfloat *) value);
	}
	g_hash_table_iter_init (&it, self->cells);
	while (g_hash_table_iter_next (&it, &key, &value))
	{
		guint idx = GPOINTER_TO_UINT (key);

		if (idx < cx * cz)
			lrg_terrain_asset_set_cell_material (self->asset, idx % cx, idx / cx, GPOINTER_TO_UINT (value) - 1);
	}
	g_hash_table_remove_all (self->heights);
	g_hash_table_remove_all (self->cells);
}

static void
hf_restore (LrgDestructible *d)
{
	LrgDestructibleHeightfield *self = LRG_DESTRUCTIBLE_HEIGHTFIELD (d);

	put_back (self);
	self->craters = 0;
	self->state = LRG_DESTRUCTIBLE_STATE_INTACT;
}

/* how many points a side hf_occupancy() samples */
#define OCCUPANCY_POINTS (4)

/* hf_occupancy:
 * The matter of a heightfield is the ground under the asset's surface,
 * craters included. The asset may be placed by any transform (turned,
 * tilted, scaled), so the box is sampled at a 4 x 4 x 4 grid of points
 * (the middles of its 64 cells): each is taken into the asset's frame
 * and is ground when it lies on the grid, not in a hole, at or below the
 * bilinear height there. The answer moves in steps of 1/64; a probe
 * small against the surface's slope is in effect a point test. One
 * material for the whole field. */
static gdouble
hf_occupancy (LrgDestructible         *d,
              const gdouble           *min,
              const gdouble           *max,
              LrgDestructionMaterial **material)
{
	LrgDestructibleHeightfield *self = LRG_DESTRUCTIBLE_HEIGHTFIELD (d);
	guint                       inside = 0;
	guint                       ix;
	guint                       iy;
	guint                       iz;

	*material = NULL;
	for (iz = 0; iz < OCCUPANCY_POINTS; iz++)
		for (iy = 0; iy < OCCUPANCY_POINTS; iy++)
			for (ix = 0; ix < OCCUPANCY_POINTS; ix++)
			{
				gfloat w[3];
				gfloat l[3];
				gfloat h = 0.0f;

				w[0] = (gfloat) (min[0] + (max[0] - min[0]) * ((gdouble) ix + 0.5) / (gdouble) OCCUPANCY_POINTS);
				w[1] = (gfloat) (min[1] + (max[1] - min[1]) * ((gdouble) iy + 0.5) / (gdouble) OCCUPANCY_POINTS);
				w[2] = (gfloat) (min[2] + (max[2] - min[2]) * ((gdouble) iz + 0.5) / (gdouble) OCCUPANCY_POINTS);
				lrg_math3d_transform_point (self->inverse, w, l);
				if (lrg_terrain_asset_sample_height (self->asset, l[0], l[2], &h) && l[1] <= h)
					inside++;
			}
	if (inside > 0)
		*material = self->material;
	return (gdouble) inside / (gdouble) (OCCUPANCY_POINTS * OCCUPANCY_POINTS * OCCUPANCY_POINTS);
}

static void
lrg_destructible_heightfield_destructible_init (LrgDestructibleInterface *iface)
{
	iface->get_destructible_id = hf_get_id;
	iface->get_dimension = hf_get_dimension;
	iface->get_bounds = hf_get_bounds;
	iface->get_material = hf_get_material;
	iface->get_state = hf_get_state;
	iface->apply_damage = hf_apply_damage;
	iface->restore = hf_restore;
	iface->occupancy = hf_occupancy;
}

/* ==========================================================================
 * LrgSimStateful: the changed samples and cells, in index order
 * ========================================================================== */

static const gchar *
hf_state_id (LrgSimStateful *s)
{
	return LRG_DESTRUCTIBLE_HEIGHTFIELD (s)->id;
}

static gint
uint_compare (gconstpointer a,
              gconstpointer b)
{
	guint x = *(const guint *) a;
	guint y = *(const guint *) b;

	return x < y ? -1 : (x > y ? 1 : 0);
}

static GArray *
sorted_keys (GHashTable *table)
{
	GArray        *keys = g_array_sized_new (FALSE, FALSE, sizeof (guint), g_hash_table_size (table));
	GHashTableIter it;
	gpointer       key;

	g_hash_table_iter_init (&it, table);
	while (g_hash_table_iter_next (&it, &key, NULL))
	{
		guint k = GPOINTER_TO_UINT (key);

		g_array_append_val (keys, k);
	}
	g_array_sort (keys, uint_compare);
	return keys;
}

static void
hf_save_state (LrgSimStateful *s,
               LrgStateBuffer *buf)
{
	LrgDestructibleHeightfield *self = LRG_DESTRUCTIBLE_HEIGHTFIELD (s);
	g_autoptr(GArray)           hk = sorted_keys (self->heights);
	g_autoptr(GArray)           ck = sorted_keys (self->cells);
	guint                       nx;
	guint                       nz;
	guint                       cx;
	guint                       cz;
	guint                       i;

	lrg_terrain_asset_get_samples (self->asset, &nx, &nz);
	lrg_terrain_asset_get_cells (self->asset, &cx, &cz);
	lrg_state_buffer_write_uint32 (buf, STATE_MAGIC);
	lrg_state_buffer_write_uint32 (buf, nx);
	lrg_state_buffer_write_uint32 (buf, nz);
	lrg_state_buffer_write_uint32 (buf, (guint32) self->state);
	lrg_state_buffer_write_uint32 (buf, self->craters);
	lrg_state_buffer_write_uint32 (buf, hk->len);
	for (i = 0; i < hk->len; i++)
	{
		guint idx = g_array_index (hk, guint, i);

		lrg_state_buffer_write_uint32 (buf, idx);
		lrg_state_buffer_write_float (buf, lrg_terrain_asset_get_height (self->asset, idx % nx, idx / nx));
	}
	lrg_state_buffer_write_uint32 (buf, ck->len);
	for (i = 0; i < ck->len; i++)
	{
		guint idx = g_array_index (ck, guint, i);

		lrg_state_buffer_write_uint32 (buf, idx);
		lrg_state_buffer_write_uint32 (buf, lrg_terrain_asset_get_cell_material (self->asset, idx % cx, idx / cx));
	}
}

static gboolean
hf_load_state (LrgSimStateful  *s,
               LrgStateBuffer  *buf,
               GError         **error)
{
	LrgDestructibleHeightfield *self = LRG_DESTRUCTIBLE_HEIGHTFIELD (s);
	g_autoptr(GArray)           hidx = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autoptr(GArray)           hval = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)           cidx = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autoptr(GArray)           cval = g_array_new (FALSE, FALSE, sizeof (guint));
	guint32                     magic;
	guint32                     snx;
	guint32                     snz;
	guint32                     state;
	guint32                     craters;
	guint32                     n;
	guint                       nx;
	guint                       nz;
	guint                       cx;
	guint                       cz;
	guint                       i;

	/* read and check everything before touching the asset */
	lrg_terrain_asset_get_samples (self->asset, &nx, &nz);
	lrg_terrain_asset_get_cells (self->asset, &cx, &cz);
	magic = lrg_state_buffer_read_uint32 (buf);
	snx = lrg_state_buffer_read_uint32 (buf);
	snz = lrg_state_buffer_read_uint32 (buf);
	state = lrg_state_buffer_read_uint32 (buf);
	craters = lrg_state_buffer_read_uint32 (buf);
	n = lrg_state_buffer_read_uint32 (buf);
	if (!lrg_state_buffer_check (buf, NULL) || magic != STATE_MAGIC || snx != nx || snz != nz ||
	    state > LRG_DESTRUCTIBLE_STATE_DESTROYED || n > nx * nz)
		goto corrupt;
	for (i = 0; i < n; i++)
	{
		guint  idx = lrg_state_buffer_read_uint32 (buf);
		gfloat h = lrg_state_buffer_read_float (buf);

		if (!lrg_state_buffer_check (buf, NULL) || idx >= nx * nz || !isfinite (h) ||
		    (i > 0 && idx <= g_array_index (hidx, guint, i - 1)))
			goto corrupt;
		g_array_append_val (hidx, idx);
		g_array_append_val (hval, h);
	}
	n = lrg_state_buffer_read_uint32 (buf);
	if (!lrg_state_buffer_check (buf, NULL) || n > cx * cz)
		goto corrupt;
	for (i = 0; i < n; i++)
	{
		guint idx = lrg_state_buffer_read_uint32 (buf);
		guint m = lrg_state_buffer_read_uint32 (buf);

		if (!lrg_state_buffer_check (buf, NULL) || idx >= cx * cz || m >= G_MAXUINT ||
		    (i > 0 && idx <= g_array_index (cidx, guint, i - 1)))
			goto corrupt;
		g_array_append_val (cidx, idx);
		g_array_append_val (cval, m);
	}

	/* apply: back to the originals, then the loaded values on top
	 * (remembering the originals again) */
	put_back (self);
	for (i = 0; i < hidx->len; i++)
	{
		guint idx = g_array_index (hidx, guint, i);

		put_height (self, nx, idx % nx, idx / nx, g_array_index (hval, gfloat, i));
	}
	for (i = 0; i < cidx->len; i++)
	{
		guint idx = g_array_index (cidx, guint, i);

		put_cell (self, cx, idx % cx, idx / cx, g_array_index (cval, guint, i));
	}
	self->state = (LrgDestructibleState) state;
	self->craters = craters;
	return TRUE;

corrupt:
	g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
	                     "destructible heightfield state: truncated or inconsistent");
	return FALSE;
}

static void
lrg_destructible_heightfield_sim_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = hf_state_id;
	iface->save_state = hf_save_state;
	iface->load_state = hf_load_state;
}
