/* lrg-destructible-terrain.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructibleTerrain. A crater is a pure function of the world
 * position of each height sample, so the samples two neighbouring chunks
 * share on their edge always change alike and no seam opens. The first
 * time a chunk changes its original heights and materials are kept:
 * restore puts them back, and the rollback state is the list of changed
 * chunks with their current data.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-destructible-terrain.h"
#include "lrg-destructible.h"
#include "lrg-destructible-private.h"
#include "lrg-destruction-world.h"
#include "lrg-damage-event.h"
#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-physics-shape.h"
#include "../physics/lrg-physics-layers.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../core/lrg-detmath-private.h"

#define STATE_MAGIC (0x4c524454u)   /* "LRDT" */

/* the original data of a chunk changed since the last restore */
typedef struct
{
	gint     cx;
	gint     cz;
	gfloat  *heights;
	guint   *materials;
	guint8  *variants;
} Original;

struct _LrgDestructibleTerrain
{
	GObject                 parent_instance;

	gchar                  *id;
	LrgTerrain             *terrain;
	LrgDestructionMaterial *material;
	LrgDestructibleState    state;
	LrgDestructionWorld    *world;          /* weak */
	GHashTable             *originals;      /* gint64 key -> Original* */
	GHashTable             *bodies;         /* gint64 key -> body id + 1 */
	guint                   craters;

	gdouble                 crater_scale;
	gdouble                 max_depth;
	gdouble                 rim;
	gdouble                 min_height;
	gint                    scorch_material;
	gboolean                collision;
};

enum
{
	PROP_0,
	PROP_CRATER_SCALE,
	PROP_MAX_DEPTH,
	PROP_RIM,
	PROP_MIN_HEIGHT,
	PROP_SCORCH_MATERIAL,
	PROP_COLLISION,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void lrg_destructible_terrain_destructible_init (LrgDestructibleInterface *iface);
static void lrg_destructible_terrain_sim_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgDestructibleTerrain, lrg_destructible_terrain, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL,
                                                      lrg_destructible_terrain_sim_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_DESTRUCTIBLE,
                                                      lrg_destructible_terrain_destructible_init))

static gint64
chunk_key (gint cx,
           gint cz)
{
	return (gint64) (((guint64) (guint32) cx << 32) | (guint32) cz);
}

static void
original_free (gpointer data)
{
	Original *o = data;

	g_free (o->heights);
	g_free (o->materials);
	g_free (o->variants);
	g_free (o);
}

static LrgDynamicsWorld *
dynamics_of (LrgDestructibleTerrain *self)
{
	return self->world != NULL ? lrg_destruction_world_get_dynamics (self->world) : NULL;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void remove_bodies (LrgDestructibleTerrain *self);

static void
lrg_destructible_terrain_dispose (GObject *object)
{
	LrgDestructibleTerrain *self = LRG_DESTRUCTIBLE_TERRAIN (object);

	remove_bodies (self);
	G_OBJECT_CLASS (lrg_destructible_terrain_parent_class)->dispose (object);
}

static void
lrg_destructible_terrain_finalize (GObject *object)
{
	LrgDestructibleTerrain *self = LRG_DESTRUCTIBLE_TERRAIN (object);

	g_clear_pointer (&self->originals, g_hash_table_unref);
	g_clear_pointer (&self->bodies, g_hash_table_unref);
	g_clear_object (&self->terrain);
	g_clear_object (&self->material);
	g_free (self->id);
	G_OBJECT_CLASS (lrg_destructible_terrain_parent_class)->finalize (object);
}

static void
lrg_destructible_terrain_get_property (GObject    *object,
                                       guint       prop_id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	LrgDestructibleTerrain *self = LRG_DESTRUCTIBLE_TERRAIN (object);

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
	case PROP_MIN_HEIGHT:
		g_value_set_double (value, self->min_height);
		break;
	case PROP_SCORCH_MATERIAL:
		g_value_set_int (value, self->scorch_material);
		break;
	case PROP_COLLISION:
		g_value_set_boolean (value, self->collision);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_destructible_terrain_set_property (GObject      *object,
                                       guint         prop_id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	LrgDestructibleTerrain *self = LRG_DESTRUCTIBLE_TERRAIN (object);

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
	case PROP_MIN_HEIGHT:
		self->min_height = g_value_get_double (value);
		break;
	case PROP_SCORCH_MATERIAL:
		self->scorch_material = g_value_get_int (value);
		break;
	case PROP_COLLISION:
		self->collision = g_value_get_boolean (value);
		if (!self->collision)
			remove_bodies (self);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_destructible_terrain_class_init (LrgDestructibleTerrainClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	GParamFlags   rw = G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_destructible_terrain_dispose;
	object_class->finalize = lrg_destructible_terrain_finalize;
	object_class->get_property = lrg_destructible_terrain_get_property;
	object_class->set_property = lrg_destructible_terrain_set_property;

	/**
	 * LrgDestructibleTerrain:crater-scale:
	 *
	 * Crater radius as a multiple of the event's radius.
	 *
	 * Since: 0.16
	 */
	properties[PROP_CRATER_SCALE] = g_param_spec_double ("crater-scale", NULL, NULL, 0.01, 100.0, 0.6, rw);
	/**
	 * LrgDestructibleTerrain:max-depth:
	 *
	 * The deepest a single crater digs, in metres.
	 *
	 * Since: 0.16
	 */
	properties[PROP_MAX_DEPTH] = g_param_spec_double ("max-depth", NULL, NULL, 0.0, 1.0e4, 3.0, rw);
	/**
	 * LrgDestructibleTerrain:rim:
	 *
	 * Rim height as a fraction of the crater depth.
	 *
	 * Since: 0.16
	 */
	properties[PROP_RIM] = g_param_spec_double ("rim", NULL, NULL, 0.0, 10.0, 0.25, rw);
	/**
	 * LrgDestructibleTerrain:min-height:
	 *
	 * Bedrock: no crater digs below this height.
	 *
	 * Since: 0.16
	 */
	properties[PROP_MIN_HEIGHT] = g_param_spec_double ("min-height", NULL, NULL, -G_MAXDOUBLE, G_MAXDOUBLE, -1.0e6,
	                                                   rw);
	/**
	 * LrgDestructibleTerrain:scorch-material:
	 *
	 * The terrain material id given to the cells inside a crater (-1:
	 * keep the material).
	 *
	 * Since: 0.16
	 */
	properties[PROP_SCORCH_MATERIAL] = g_param_spec_int ("scorch-material", NULL, NULL, -1, G_MAXINT, -1, rw);
	/**
	 * LrgDestructibleTerrain:collision:
	 *
	 * Keeps one static heightfield body per loaded chunk in the
	 * destruction world's dynamics world.
	 *
	 * Since: 0.16
	 */
	properties[PROP_COLLISION] = g_param_spec_boolean ("collision", NULL, NULL, TRUE, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_destructible_terrain_init (LrgDestructibleTerrain *self)
{
	self->originals = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, original_free);
	self->bodies = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	self->state = LRG_DESTRUCTIBLE_STATE_INTACT;
	self->crater_scale = 0.6;
	self->max_depth = 3.0;
	self->rim = 0.25;
	self->min_height = -1.0e6;
	self->scorch_material = -1;
	self->collision = TRUE;
}

LrgDestructibleTerrain *
lrg_destructible_terrain_new (const gchar            *id,
                              LrgTerrain             *terrain,
                              LrgDestructionMaterial *material)
{
	LrgDestructibleTerrain *self;

	g_return_val_if_fail (id != NULL && *id != '\0', NULL);
	g_return_val_if_fail (LRG_IS_TERRAIN (terrain), NULL);
	g_return_val_if_fail (material == NULL || LRG_IS_DESTRUCTION_MATERIAL (material), NULL);

	self = g_object_new (LRG_TYPE_DESTRUCTIBLE_TERRAIN, NULL);
	self->id = g_strdup (id);
	self->terrain = g_object_ref (terrain);
	self->material = material != NULL ? g_object_ref (material) : lrg_destruction_material_new_preset ("dirt", NULL);
	return self;
}

LrgTerrain *
lrg_destructible_terrain_get_terrain (LrgDestructibleTerrain *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN (self), NULL);
	return self->terrain;
}

/* ==========================================================================
 * Heightfield bodies
 * ========================================================================== */

static void
remove_bodies (LrgDestructibleTerrain *self)
{
	LrgDynamicsWorld *dyn = dynamics_of (self);
	GHashTableIter    it;
	gpointer          value;

	if (self->bodies == NULL)
		return;
	g_hash_table_iter_init (&it, self->bodies);
	while (g_hash_table_iter_next (&it, NULL, &value))
	{
		guint body = GPOINTER_TO_UINT (value) - 1;

		if (dyn != NULL)
		{
			lrg_destruction_world_unbind_body (self->world, body);
			lrg_dynamics_world_remove_body (dyn, body, NULL);
		}
	}
	g_hash_table_remove_all (self->bodies);
}

/* chunk_shape:
 * The chunk's heights as a heightfield. */
static LrgPhysicsShape *
chunk_shape (LrgDestructibleTerrain *self,
             gint                    cx,
             gint                    cz)
{
	guint         n;
	guint         res = lrg_terrain_get_resolution (self->terrain);
	gfloat        cell = lrg_terrain_get_chunk_size (self->terrain) / (gfloat) res;
	const gfloat *h = lrg_terrain_get_chunk_heights (self->terrain, cx, cz, &n);

	if (h == NULL)
		return NULL;
	return lrg_physics_shape_new_heightfield (h, n, res + 1, res + 1, cell, 1.0f, cell, NULL);
}

/* update_body:
 * Adds the chunk's body, or gives it the current heights. */
static void
update_body (LrgDestructibleTerrain *self,
             gint                    cx,
             gint                    cz)
{
	LrgDynamicsWorld          *dyn = dynamics_of (self);
	g_autoptr(LrgPhysicsShape) shape = NULL;
	gint64                     key = chunk_key (cx, cz);
	gpointer                   value;
	guint                      body;

	if (dyn == NULL || !self->collision || (shape = chunk_shape (self, cx, cz)) == NULL)
		return;
	value = g_hash_table_lookup (self->bodies, &key);
	if (value != NULL)
	{
		lrg_dynamics_world_set_shape (dyn, GPOINTER_TO_UINT (value) - 1, shape, NULL);
		return;
	}
	{
		gfloat  size = lrg_terrain_get_chunk_size (self->terrain);
		gfloat  pos[3] = { cx * size, 0.0f, cz * size };
		gint64 *k = g_new (gint64, 1);

		if (!lrg_dynamics_world_add_body (dyn, shape, LRG_DYNAMICS_BODY_STATIC, 0.0f, pos, NULL, &body, NULL))
		{
			g_free (k);
			return;
		}
		*k = key;
		g_hash_table_insert (self->bodies, k, GUINT_TO_POINTER (body + 1));
		lrg_destruction_world_bind_body (self->world, body, LRG_DESTRUCTIBLE (self));
	}
}

void
lrg_destructible_terrain_sync_bodies (LrgDestructibleTerrain *self)
{
	g_autofree gint  *coords = NULL;
	g_autoptr(GArray) stale = g_array_new (FALSE, FALSE, sizeof (gint64));
	GHashTableIter    it;
	gpointer          key;
	guint             n = 0;
	guint             i;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN (self));

	if (dynamics_of (self) == NULL || !self->collision)
		return;
	/* chunks the terrain dropped lose their bodies */
	g_hash_table_iter_init (&it, self->bodies);
	while (g_hash_table_iter_next (&it, &key, NULL))
	{
		gint64 k = *(gint64 *) key;

		if (!lrg_terrain_has_chunk (self->terrain, (gint) (k >> 32), (gint) (guint32) k))
			g_array_append_val (stale, k);
	}
	for (i = 0; i < stale->len; i++)
	{
		gint64 k = g_array_index (stale, gint64, i);
		guint  body = GPOINTER_TO_UINT (g_hash_table_lookup (self->bodies, &k)) - 1;

		lrg_destruction_world_unbind_body (self->world, body);
		lrg_dynamics_world_remove_body (dynamics_of (self), body, NULL);
		g_hash_table_remove (self->bodies, &k);
	}
	/* new chunks get theirs */
	coords = lrg_terrain_get_chunk_coords (self->terrain, &n);
	for (i = 0; i < n; i++)
	{
		gint64 k = chunk_key (coords[2 * i], coords[2 * i + 1]);

		if (!g_hash_table_contains (self->bodies, &k))
			update_body (self, coords[2 * i], coords[2 * i + 1]);
	}
}

gboolean
lrg_destructible_terrain_get_chunk_body (LrgDestructibleTerrain *self,
                                         gint                    cx,
                                         gint                    cz,
                                         guint                  *body)
{
	gint64   key = chunk_key (cx, cz);
	gpointer value;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN (self), FALSE);
	value = g_hash_table_lookup (self->bodies, &key);
	if (value == NULL)
		return FALSE;
	if (body != NULL)
		*body = GPOINTER_TO_UINT (value) - 1;
	return TRUE;
}

/* ==========================================================================
 * Craters
 * ========================================================================== */

gdouble
lrg_destructible_terrain_crater_profile (gdouble r,
                                         gdouble radius,
                                         gdouble depth,
                                         gdouble rim)
{
	gdouble q;
	gdouble change = 0.0;
	gdouble w;

	if (!(radius > 0.0) || !(depth > 0.0) || !(r >= 0.0) || r > 2.0 * radius)
		return 0.0;
	q = r / radius;
	if (q < 1.0)
		change -= depth * (1.0 - q * q);
	w = (r - radius) / (0.35 * radius);
	change += rim * depth * lrg_det_exp (-w * w);
	return change;
}

/* remember_original:
 * Keeps a chunk's data the first time it changes. */
static void
remember_original (LrgDestructibleTerrain *self,
                   gint                    cx,
                   gint                    cz)
{
	gint64    key = chunk_key (cx, cz);
	Original *o;
	guint     nh;
	guint     nc;
	gint64   *k;
	const gfloat *h;

	if (g_hash_table_contains (self->originals, &key))
		return;
	h = lrg_terrain_get_chunk_heights (self->terrain, cx, cz, &nh);
	if (h == NULL)
		return;
	o = g_new0 (Original, 1);
	o->cx = cx;
	o->cz = cz;
	o->heights = g_memdup2 (h, sizeof (gfloat) * nh);
	{
		/* the count comes from the call: read it before using it */
		const guint  *mats = lrg_terrain_get_chunk_materials (self->terrain, cx, cz, &nc);
		const guint8 *vars = lrg_terrain_get_chunk_variants (self->terrain, cx, cz, NULL);

		o->materials = g_memdup2 (mats, sizeof (guint) * nc);
		o->variants = g_memdup2 (vars, nc);
	}
	k = g_new (gint64, 1);
	*k = key;
	g_hash_table_insert (self->originals, k, o);
}

guint
lrg_destructible_terrain_crater (LrgDestructibleTerrain *self,
                                 gdouble                 x,
                                 gdouble                 z,
                                 gdouble                 radius,
                                 gdouble                 depth)
{
	gfloat size;
	guint  res;
	gdouble cell;
	gint   cx0;
	gint   cz0;
	gint   cx1;
	gint   cz1;
	gint   cx;
	gint   cz;
	guint  changed = 0;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN (self), 0);

	depth = MIN (depth, self->max_depth);
	if (!(radius > 0.0) || !(depth > 0.0) || !isfinite (x) || !isfinite (z))
		return 0;
	size = lrg_terrain_get_chunk_size (self->terrain);
	res = lrg_terrain_get_resolution (self->terrain);
	cell = (gdouble) size / (gdouble) res;
	lrg_terrain_world_to_chunk (self->terrain, x - 2.0 * radius, z - 2.0 * radius, &cx0, &cz0);
	lrg_terrain_world_to_chunk (self->terrain, x + 2.0 * radius, z + 2.0 * radius, &cx1, &cz1);

	for (cz = cz0; cz <= cz1; cz++)
		for (cx = cx0; cx <= cx1; cx++)
		{
			guint              nh;
			guint              nc;
			const gfloat      *h = lrg_terrain_get_chunk_heights (self->terrain, cx, cz, &nh);
			g_autofree gfloat *heights = NULL;
			g_autofree guint  *materials = NULL;
			g_autofree guint8 *variants = NULL;
			gboolean           any = FALSE;
			guint              i;
			guint              j;

			if (h == NULL)
				continue;
			heights = g_memdup2 (h, sizeof (gfloat) * nh);
			{
				const guint  *mats = lrg_terrain_get_chunk_materials (self->terrain, cx, cz, &nc);
				const guint8 *vars = lrg_terrain_get_chunk_variants (self->terrain, cx, cz, NULL);

				materials = g_memdup2 (mats, sizeof (guint) * nc);
				variants = g_memdup2 (vars, nc);
			}
			for (j = 0; j <= res; j++)
				for (i = 0; i <= res; i++)
				{
					gdouble wx = cx * (gdouble) size + i * cell;
					gdouble wz = cz * (gdouble) size + j * cell;
					gdouble r = sqrt ((wx - x) * (wx - x) + (wz - z) * (wz - z));
					gdouble d = lrg_destructible_terrain_crater_profile (r, radius, depth, self->rim);
					gfloat  nv;

					if (d == 0.0)
						continue;
					nv = (gfloat) MAX ((gdouble) heights[j * (res + 1) + i] + d, self->min_height);
					if (nv != heights[j * (res + 1) + i])
					{
						heights[j * (res + 1) + i] = nv;
						any = TRUE;
					}
				}
			if (self->scorch_material >= 0)
				for (j = 0; j < res; j++)
					for (i = 0; i < res; i++)
					{
						gdouble wx = cx * (gdouble) size + (i + 0.5) * cell;
						gdouble wz = cz * (gdouble) size + (j + 0.5) * cell;

						if ((wx - x) * (wx - x) + (wz - z) * (wz - z) < 0.81 * radius * radius &&
						    materials[j * res + i] != (guint) self->scorch_material)
						{
							materials[j * res + i] = (guint) self->scorch_material;
							any = TRUE;
						}
					}
			if (!any)
				continue;
			remember_original (self, cx, cz);
			lrg_terrain_set_chunk (self->terrain, cx, cz, heights, nh, materials, variants, NULL);
			update_body (self, cx, cz);
			changed++;
		}
	if (changed > 0)
	{
		LrgDestructibleState old = self->state;

		self->craters++;
		self->state = LRG_DESTRUCTIBLE_STATE_DAMAGED;
		if (old != self->state)
			lrg_destructible_emit_state_changed (LRG_DESTRUCTIBLE (self), old, self->state);
	}
	return changed;
}

guint
lrg_destructible_terrain_get_crater_count (LrgDestructibleTerrain *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TERRAIN (self), 0);
	return self->craters;
}

/* ==========================================================================
 * LrgDestructible
 * ========================================================================== */

static const gchar *
terrain_get_id (LrgDestructible *d)
{
	return LRG_DESTRUCTIBLE_TERRAIN (d)->id;
}

static LrgDestructionDimension
terrain_get_dimension (LrgDestructible *d)
{
	return LRG_DESTRUCTION_DIMENSION_3D;
}

static void
terrain_get_bounds (LrgDestructible *d,
                    gdouble         *min,
                    gdouble         *max)
{
	LrgDestructibleTerrain *self = LRG_DESTRUCTIBLE_TERRAIN (d);
	g_autofree gint        *coords = NULL;
	guint                   n = 0;
	guint                   i;
	gfloat                  size = lrg_terrain_get_chunk_size (self->terrain);

	coords = lrg_terrain_get_chunk_coords (self->terrain, &n);
	min[0] = min[1] = min[2] = 0.0;
	max[0] = max[1] = max[2] = 0.0;
	for (i = 0; i < n; i++)
	{
		guint         nh;
		const gfloat *h = lrg_terrain_get_chunk_heights (self->terrain, coords[2 * i], coords[2 * i + 1], &nh);
		gdouble       lo = G_MAXDOUBLE;
		gdouble       hi = -G_MAXDOUBLE;
		guint         k;

		for (k = 0; k < nh; k++)
		{
			lo = MIN (lo, h[k]);
			hi = MAX (hi, h[k]);
		}
		if (i == 0)
		{
			min[0] = coords[0] * (gdouble) size;
			min[2] = coords[1] * (gdouble) size;
			max[0] = min[0] + size;
			max[2] = min[2] + size;
			min[1] = lo;
			max[1] = hi;
			continue;
		}
		min[0] = MIN (min[0], coords[2 * i] * (gdouble) size);
		min[2] = MIN (min[2], coords[2 * i + 1] * (gdouble) size);
		max[0] = MAX (max[0], (coords[2 * i] + 1) * (gdouble) size);
		max[2] = MAX (max[2], (coords[2 * i + 1] + 1) * (gdouble) size);
		min[1] = MIN (min[1], lo);
		max[1] = MAX (max[1], hi);
	}
	/* a crater can dig down to max-depth below what is there now */
	min[1] -= self->max_depth;
}

static LrgDestructionMaterial *
terrain_get_material (LrgDestructible *d)
{
	return LRG_DESTRUCTIBLE_TERRAIN (d)->material;
}

static LrgDestructibleState
terrain_get_state (LrgDestructible *d)
{
	return LRG_DESTRUCTIBLE_TERRAIN (d)->state;
}

/* The crater of an event: radius from the event, depth from the energy
 * that reaches the ground (the bowl's volume holds what the energy can
 * break of the ground material: V = E / toughness, D = 2 V / (pi R²)). */
static gboolean
terrain_apply_damage (LrgDestructible       *d,
                      const LrgDamageEvent  *event,
                      LrgDamageResult       *result,
                      GError               **error)
{
	LrgDestructibleTerrain *self = LRG_DESTRUCTIBLE_TERRAIN (d);
	gfloat                  ground;
	gdouble                 p[3];
	gdouble                 energy;
	gdouble                 effective;
	gdouble                 radius;
	gdouble                 depth;
	gdouble                 volume;

	if (event->kind == LRG_DAMAGE_KIND_SLICE)
		return TRUE;
	if (!lrg_terrain_height_at (self->terrain, event->position[0], event->position[2], &ground))
		return TRUE;
	p[0] = event->position[0];
	p[1] = ground;
	p[2] = event->position[2];
	energy = lrg_damage_event_energy_at (event, p);
	effective = lrg_destruction_material_effective_damage (self->material, event->type, energy);
	if (effective <= 0.0)
		return TRUE;
	radius = MAX (event->radius, 0.25) * self->crater_scale;
	/* a hit from far above the ground digs less: the energy fell off */
	volume = effective / MAX (lrg_destruction_material_get_toughness (self->material), 1.0);
	depth = 2.0 * volume / (G_PI * radius * radius);
	if (lrg_destructible_terrain_crater (self, p[0], p[2], radius, depth) == 0)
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

static void
terrain_step (LrgDestructible *d,
              gdouble          dt)
{
	LrgDestructibleTerrain *self = LRG_DESTRUCTIBLE_TERRAIN (d);

	if (g_hash_table_size (self->bodies) != lrg_terrain_get_chunk_count (self->terrain))
		lrg_destructible_terrain_sync_bodies (self);
}

static void
terrain_restore (LrgDestructible *d)
{
	LrgDestructibleTerrain *self = LRG_DESTRUCTIBLE_TERRAIN (d);
	GHashTableIter          it;
	gpointer                value;
	g_autoptr(GPtrArray)    list = g_ptr_array_new ();
	guint                   i;

	g_hash_table_iter_init (&it, self->originals);
	while (g_hash_table_iter_next (&it, NULL, &value))
		g_ptr_array_add (list, value);
	for (i = 0; i < list->len; i++)
	{
		Original *o = g_ptr_array_index (list, i);
		guint     res = lrg_terrain_get_resolution (self->terrain);

		if (!lrg_terrain_has_chunk (self->terrain, o->cx, o->cz))
			continue;
		lrg_terrain_set_chunk (self->terrain, o->cx, o->cz, o->heights, (res + 1) * (res + 1), o->materials,
		                       o->variants, NULL);
		update_body (self, o->cx, o->cz);
	}
	g_hash_table_remove_all (self->originals);
	self->craters = 0;
	self->state = LRG_DESTRUCTIBLE_STATE_INTACT;
}

static void
terrain_attach (LrgDestructible     *d,
                LrgDestructionWorld *world)
{
	LrgDestructibleTerrain *self = LRG_DESTRUCTIBLE_TERRAIN (d);

	self->world = world;
	lrg_destructible_terrain_sync_bodies (self);
}

static void
terrain_detach (LrgDestructible     *d,
                LrgDestructionWorld *world)
{
	LrgDestructibleTerrain *self = LRG_DESTRUCTIBLE_TERRAIN (d);

	remove_bodies (self);
	self->world = NULL;
}

/* how many columns a side terrain_occupancy() samples */
#define OCCUPANCY_COLUMNS (4)

/* terrain_occupancy:
 * The matter of a terrain is the ground: everything under the height
 * surface of a loaded chunk, craters included (they lower the surface).
 * The box is cut into 4 x 4 columns; each column is filled from its
 * bottom up to the bilinear height at its middle, so along Y the answer
 * is exact and across X and Z it is the 16-point mean. Columns over no
 * loaded chunk are air. One material for the whole terrain (the cells'
 * draw materials are looks, not substances). */
static gdouble
terrain_occupancy (LrgDestructible         *d,
                   const gdouble           *min,
                   const gdouble           *max,
                   LrgDestructionMaterial **material)
{
	LrgDestructibleTerrain *self = LRG_DESTRUCTIBLE_TERRAIN (d);
	gdouble                 height = max[1] - min[1];
	gdouble                 filled = 0.0;
	guint                   ix;
	guint                   iz;

	*material = NULL;
	if (!(height > 0.0))
		return 0.0;
	for (iz = 0; iz < OCCUPANCY_COLUMNS; iz++)
		for (ix = 0; ix < OCCUPANCY_COLUMNS; ix++)
		{
			gdouble x = min[0] + (max[0] - min[0]) * ((gdouble) ix + 0.5) / (gdouble) OCCUPANCY_COLUMNS;
			gdouble z = min[2] + (max[2] - min[2]) * ((gdouble) iz + 0.5) / (gdouble) OCCUPANCY_COLUMNS;
			gfloat  h = 0.0f;

			if (!lrg_terrain_height_at (self->terrain, x, z, &h))
				continue;
			filled += CLAMP (((gdouble) h - min[1]) / height, 0.0, 1.0);
		}
	if (filled > 0.0)
		*material = self->material;
	return filled / (gdouble) (OCCUPANCY_COLUMNS * OCCUPANCY_COLUMNS);
}

static void
lrg_destructible_terrain_destructible_init (LrgDestructibleInterface *iface)
{
	iface->get_destructible_id = terrain_get_id;
	iface->get_dimension = terrain_get_dimension;
	iface->get_bounds = terrain_get_bounds;
	iface->get_material = terrain_get_material;
	iface->get_state = terrain_get_state;
	iface->apply_damage = terrain_apply_damage;
	iface->step = terrain_step;
	iface->restore = terrain_restore;
	iface->attach = terrain_attach;
	iface->detach = terrain_detach;
	iface->occupancy = terrain_occupancy;
}

/* ==========================================================================
 * LrgSimStateful: the changed chunks' current data, in key order
 * ========================================================================== */

static const gchar *
terrain_state_id (LrgSimStateful *s)
{
	return LRG_DESTRUCTIBLE_TERRAIN (s)->id;
}

static gint
original_compare (gconstpointer a,
                  gconstpointer b)
{
	const Original *x = *(const Original * const *) a;
	const Original *y = *(const Original * const *) b;

	if (x->cz != y->cz)
		return x->cz < y->cz ? -1 : 1;
	return x->cx < y->cx ? -1 : (x->cx > y->cx ? 1 : 0);
}

static void
terrain_save_state (LrgSimStateful *s,
                    LrgStateBuffer *buf)
{
	LrgDestructibleTerrain *self = LRG_DESTRUCTIBLE_TERRAIN (s);
	g_autoptr(GPtrArray)    list = g_ptr_array_new ();
	GHashTableIter          it;
	gpointer                value;
	guint                   res = lrg_terrain_get_resolution (self->terrain);
	guint                   i;
	guint                   k;

	g_hash_table_iter_init (&it, self->originals);
	while (g_hash_table_iter_next (&it, NULL, &value))
		g_ptr_array_add (list, value);
	g_ptr_array_sort (list, original_compare);

	lrg_state_buffer_write_uint32 (buf, STATE_MAGIC);
	lrg_state_buffer_write_uint32 (buf, res);
	lrg_state_buffer_write_uint32 (buf, (guint32) self->state);
	lrg_state_buffer_write_uint32 (buf, self->craters);
	lrg_state_buffer_write_uint32 (buf, list->len);
	for (i = 0; i < list->len; i++)
	{
		const Original *o = g_ptr_array_index (list, i);
		const gfloat   *h = lrg_terrain_get_chunk_heights (self->terrain, o->cx, o->cz, NULL);
		const guint    *m = lrg_terrain_get_chunk_materials (self->terrain, o->cx, o->cz, NULL);

		lrg_state_buffer_write_int32 (buf, o->cx);
		lrg_state_buffer_write_int32 (buf, o->cz);
		for (k = 0; k < (res + 1) * (res + 1); k++)
			lrg_state_buffer_write_float (buf, h != NULL ? h[k] : o->heights[k]);
		for (k = 0; k < res * res; k++)
			lrg_state_buffer_write_uint32 (buf, m != NULL ? m[k] : o->materials[k]);
	}
}

static gboolean
terrain_load_state (LrgSimStateful  *s,
                    LrgStateBuffer  *buf,
                    GError         **error)
{
	LrgDestructibleTerrain *self = LRG_DESTRUCTIBLE_TERRAIN (s);
	guint                   res = lrg_terrain_get_resolution (self->terrain);
	guint                   nh = (res + 1) * (res + 1);
	guint                   nc = res * res;
	guint32                 magic;
	guint32                 r;
	guint32                 state;
	guint32                 craters;
	guint32                 n;
	g_autofree gint        *cc = NULL;
	g_autofree gfloat      *hh = NULL;
	g_autofree guint       *mm = NULL;
	guint                   i;
	guint                   k;

	magic = lrg_state_buffer_read_uint32 (buf);
	r = lrg_state_buffer_read_uint32 (buf);
	state = lrg_state_buffer_read_uint32 (buf);
	craters = lrg_state_buffer_read_uint32 (buf);
	n = lrg_state_buffer_read_uint32 (buf);
	if (!lrg_state_buffer_check (buf, NULL) || magic != STATE_MAGIC || r != res ||
	    state > LRG_DESTRUCTIBLE_STATE_DESTROYED || n > lrg_state_buffer_get_remaining (buf) / (4u * (nh + nc) + 8u))
		goto corrupt;
	cc = g_new (gint, 2 * (gsize) MAX (n, 1u));
	hh = g_new (gfloat, (gsize) nh * MAX (n, 1u));
	mm = g_new (guint, (gsize) nc * MAX (n, 1u));
	for (i = 0; i < n; i++)
	{
		cc[2 * i] = lrg_state_buffer_read_int32 (buf);
		cc[2 * i + 1] = lrg_state_buffer_read_int32 (buf);
		for (k = 0; k < nh; k++)
			hh[(gsize) i * nh + k] = lrg_state_buffer_read_float (buf);
		for (k = 0; k < nc; k++)
			mm[(gsize) i * nc + k] = lrg_state_buffer_read_uint32 (buf);
	}
	if (!lrg_state_buffer_check (buf, NULL))
		goto corrupt;
	for (i = 0; i < n; i++)
	{
		if (!lrg_terrain_has_chunk (self->terrain, cc[2 * i], cc[2 * i + 1]))
			goto corrupt;
		for (k = 0; k < nh; k++)
			if (!isfinite (hh[(gsize) i * nh + k]))
				goto corrupt;
	}

	/* back to the originals, then the saved chunks */
	terrain_restore (LRG_DESTRUCTIBLE (self));
	for (i = 0; i < n; i++)
	{
		const guint8 *variants;

		remember_original (self, cc[2 * i], cc[2 * i + 1]);
		variants = lrg_terrain_get_chunk_variants (self->terrain, cc[2 * i], cc[2 * i + 1], NULL);
		{
			g_autofree guint8 *v = g_memdup2 (variants, nc);

			lrg_terrain_set_chunk (self->terrain, cc[2 * i], cc[2 * i + 1], hh + (gsize) i * nh, nh,
			                       mm + (gsize) i * nc, v, NULL);
		}
		update_body (self, cc[2 * i], cc[2 * i + 1]);
	}
	self->state = (LrgDestructibleState) state;
	self->craters = craters;
	return TRUE;

corrupt:
	g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
	                     "Destructible terrain state is invalid or truncated");
	return FALSE;
}

static void
lrg_destructible_terrain_sim_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = terrain_state_id;
	iface->save_state = terrain_save_state;
	iface->load_state = terrain_load_state;
}
