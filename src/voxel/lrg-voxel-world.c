/* lrg-voxel-world.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The unbounded chunk map. Chunks are keyed by lrg_voxel_chunk_key();
 * three key sets track meshing (dirty), saving (modified) and the
 * chunks reported once at the end of a batch.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "lrg-voxel-world.h"
#include "lrg-voxel-source.h"
#include "lrg-voxel-private.h"
#include "../save/lrg-saveable.h"
#include "../save/lrg-save-context.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../lrg-log.h"

struct _LrgVoxelWorld
{
	GObject                parent_instance;

	GHashTable            *chunks;     /* gint64* key -> LrgVoxelChunk */
	GHashTable            *dirty;      /* gint64* key set */
	GHashTable            *modified;   /* gint64* key set */
	GHashTable            *batch;      /* gint64* key set */
	guint                  batch_depth;

	LrgVoxelBlockRegistry *registry;
	gfloat                 voxel_size;
	guint64                edit_count;

	/* first-edit copies for rollback: key -> chunk, or NULL for "absent" */
	GHashTable            *pristine;
	gchar                 *save_id;
};

enum
{
	PROP_0,
	PROP_REGISTRY,
	PROP_VOXEL_SIZE,
	N_PROPS
};

enum
{
	SIGNAL_CHUNK_CHANGED,
	SIGNAL_CHUNK_LOADED,
	SIGNAL_CHUNK_UNLOADED,
	SIGNAL_VOXEL_CHANGED,
	SIGNAL_VOXEL_STATE_CHANGED,
	SIGNAL_VOXEL_FLUID_CHANGED,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

static void lrg_voxel_world_source_init (LrgVoxelSourceInterface *iface);
static void lrg_voxel_world_saveable_init (LrgSaveableInterface *iface);
static void lrg_voxel_world_sim_stateful_init (LrgSimStatefulInterface *iface);
static gboolean insert_chunk_keep_history (LrgVoxelWorld *self,
                                           gint           cx,
                                           gint           cy,
                                           gint           cz,
                                           LrgVoxelChunk *chunk,
                                           gint64        *key);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgVoxelWorld, lrg_voxel_world, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_VOXEL_SOURCE,
                                                      lrg_voxel_world_source_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE,
                                                      lrg_voxel_world_saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL,
                                                      lrg_voxel_world_sim_stateful_init))

/* ==========================================================================
 * Key sets
 * ========================================================================== */

/* new_key_set:
 * A set of heap-allocated gint64 keys. */
static GHashTable *
new_key_set (void)
{
	return g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
}

/* set_add:
 * Adds @key to a key set. */
static void
set_add (GHashTable *set,
         gint64      key)
{
	gint64 *k;

	if (g_hash_table_contains (set, &key))
		return;
	k = g_new (gint64, 1);
	*k = key;
	g_hash_table_add (set, k);
}

/* compare_keys:
 * Orders packed keys by (z, y, x). */
static gint
compare_keys (gconstpointer a,
              gconstpointer b)
{
	gint ax;
	gint ay;
	gint az;
	gint bx;
	gint by;
	gint bz;

	lrg_voxel_chunk_key_unpack (*(const gint64 *) a, &ax, &ay, &az);
	lrg_voxel_chunk_key_unpack (*(const gint64 *) b, &bx, &by, &bz);
	if (az != bz)
		return (az < bz) ? -1 : 1;
	if (ay != by)
		return (ay < by) ? -1 : 1;
	if (ax != bx)
		return (ax < bx) ? -1 : 1;
	return 0;
}

/* sorted_keys:
 * The keys of @table sorted by (z, y, x). */
static GArray *
sorted_keys (GHashTable *table)
{
	GArray        *keys;
	GHashTableIter iter;
	gpointer       k;

	keys = g_array_sized_new (FALSE, FALSE, sizeof (gint64), g_hash_table_size (table));
	g_hash_table_iter_init (&iter, table);
	while (g_hash_table_iter_next (&iter, &k, NULL))
		g_array_append_val (keys, *(gint64 *) k);
	g_array_sort (keys, compare_keys);
	return keys;
}

/* keys_to_coords:
 * Expands sorted keys to x, y, z triples. */
static GArray *
keys_to_coords (GArray *keys)
{
	GArray *coords;
	guint   i;

	coords = g_array_sized_new (FALSE, FALSE, sizeof (gint), keys->len * 3);
	for (i = 0; i < keys->len; i++)
	{
		gint c[3];

		lrg_voxel_chunk_key_unpack (g_array_index (keys, gint64, i), &c[0], &c[1], &c[2]);
		g_array_append_vals (coords, c, 3);
	}
	return coords;
}

/* ==========================================================================
 * Change notification
 * ========================================================================== */

/* notify_change:
 * Marks a loaded chunk dirty and reports it (now or at batch end). */
static void
notify_change (LrgVoxelWorld *self,
               gint           cx,
               gint           cy,
               gint           cz)
{
	gint64 key;

	key = lrg_voxel_chunk_key (cx, cy, cz);
	if (!g_hash_table_contains (self->chunks, &key))
		return;
	set_add (self->dirty, key);
	if (self->batch_depth > 0)
		set_add (self->batch, key);
	else
		g_signal_emit (self, signals[SIGNAL_CHUNK_CHANGED], 0, cx, cy, cz);
}

/* notify_cell:
 * Reports the chunk holding local cell (@lx, @ly, @lz) and the face
 * neighbours that border it. */
static void
notify_cell (LrgVoxelWorld *self,
             gint           cx,
             gint           cy,
             gint           cz,
             gint           lx,
             gint           ly,
             gint           lz)
{
	notify_change (self, cx, cy, cz);
	if (lx == 0)
		notify_change (self, cx - 1, cy, cz);
	else if (lx == LRG_VOXEL_CHUNK_MASK)
		notify_change (self, cx + 1, cy, cz);
	if (ly == 0)
		notify_change (self, cx, cy - 1, cz);
	else if (ly == LRG_VOXEL_CHUNK_MASK)
		notify_change (self, cx, cy + 1, cz);
	if (lz == 0)
		notify_change (self, cx, cy, cz - 1);
	else if (lz == LRG_VOXEL_CHUNK_MASK)
		notify_change (self, cx, cy, cz + 1);
}

/* ==========================================================================
 * LrgVoxelSource
 * ========================================================================== */

static guint16
world_source_get_voxel (LrgVoxelSource *source,
                        gint            x,
                        gint            y,
                        gint            z)
{
	return lrg_voxel_world_get_voxel (LRG_VOXEL_WORLD (source), x, y, z);
}

static guint8
world_source_get_density (LrgVoxelSource *source,
                          gint            x,
                          gint            y,
                          gint            z)
{
	return lrg_voxel_world_get_density (LRG_VOXEL_WORLD (source), x, y, z);
}

static void
world_source_copy_region (LrgVoxelSource *source,
                          gint            x0,
                          gint            y0,
                          gint            z0,
                          guint           size_x,
                          guint           size_y,
                          guint           size_z,
                          guint16        *out_ids)
{
	LrgVoxelWorld      *self = LRG_VOXEL_WORLD (source);
	g_autofree guint16 *ids = NULL;
	gint cx0;
	gint cy0;
	gint cz0;
	gint cx1;
	gint cy1;
	gint cz1;
	gint cx;
	gint cy;
	gint cz;

	if (size_x == 0 || size_y == 0 || size_z == 0)
		return;
	memset (out_ids, 0, sizeof (guint16) * size_x * size_y * size_z);
	ids = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);

	/* walk the chunks the box overlaps and copy each overlap */
	lrg_voxel_world_to_chunk (x0, y0, z0, &cx0, &cy0, &cz0, NULL, NULL, NULL);
	lrg_voxel_world_to_chunk (x0 + (gint) size_x - 1, y0 + (gint) size_y - 1,
	                          z0 + (gint) size_z - 1, &cx1, &cy1, &cz1, NULL, NULL, NULL);
	for (cz = cz0; cz <= cz1; cz++)
		for (cy = cy0; cy <= cy1; cy++)
			for (cx = cx0; cx <= cx1; cx++)
			{
				LrgVoxelChunk *chunk = lrg_voxel_world_get_chunk (self, cx, cy, cz);
				gint bx = cx * LRG_VOXEL_CHUNK_SIZE;
				gint by = cy * LRG_VOXEL_CHUNK_SIZE;
				gint bz = cz * LRG_VOXEL_CHUNK_SIZE;
				gint lo[3];
				gint hi[3];
				gint x;
				gint y;
				gint z;

				if (chunk == NULL || lrg_voxel_chunk_is_empty (chunk))
					continue;
				lrg_voxel_chunk_copy_ids (chunk, ids);
				lo[0] = MAX (x0, bx);
				lo[1] = MAX (y0, by);
				lo[2] = MAX (z0, bz);
				hi[0] = MIN (x0 + (gint) size_x, bx + LRG_VOXEL_CHUNK_SIZE);
				hi[1] = MIN (y0 + (gint) size_y, by + LRG_VOXEL_CHUNK_SIZE);
				hi[2] = MIN (z0 + (gint) size_z, bz + LRG_VOXEL_CHUNK_SIZE);
				for (z = lo[2]; z < hi[2]; z++)
					for (y = lo[1]; y < hi[1]; y++)
						for (x = lo[0]; x < hi[0]; x++)
							out_ids[(gsize) (x - x0) +
							        (gsize) size_x * ((gsize) (y - y0) + (gsize) size_y * (gsize) (z - z0))] =
								ids[lrg_voxel_chunk_index ((guint) (x - bx), (guint) (y - by),
								                           (guint) (z - bz))];
			}
}

static void
lrg_voxel_world_source_init (LrgVoxelSourceInterface *iface)
{
	iface->get_voxel = world_source_get_voxel;
	iface->get_density = world_source_get_density;
	iface->copy_region = world_source_copy_region;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_voxel_world_get_property (GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
	LrgVoxelWorld *self = LRG_VOXEL_WORLD (object);

	switch (prop_id)
	{
	case PROP_REGISTRY:
		g_value_set_object (value, self->registry);
		break;
	case PROP_VOXEL_SIZE:
		g_value_set_float (value, self->voxel_size);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_voxel_world_set_property (GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
	LrgVoxelWorld *self = LRG_VOXEL_WORLD (object);

	switch (prop_id)
	{
	case PROP_REGISTRY:
		lrg_voxel_world_set_registry (self, g_value_get_object (value));
		break;
	case PROP_VOXEL_SIZE:
		lrg_voxel_world_set_voxel_size (self, g_value_get_float (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_voxel_world_dispose (GObject *object)
{
	LrgVoxelWorld *self = LRG_VOXEL_WORLD (object);

	g_clear_object (&self->registry);
	if (self->chunks != NULL)
		g_hash_table_remove_all (self->chunks);
	if (self->pristine != NULL)
		g_hash_table_remove_all (self->pristine);

	G_OBJECT_CLASS (lrg_voxel_world_parent_class)->dispose (object);
}

static void
lrg_voxel_world_finalize (GObject *object)
{
	LrgVoxelWorld *self = LRG_VOXEL_WORLD (object);

	g_clear_pointer (&self->chunks, g_hash_table_unref);
	g_clear_pointer (&self->dirty, g_hash_table_unref);
	g_clear_pointer (&self->modified, g_hash_table_unref);
	g_clear_pointer (&self->batch, g_hash_table_unref);
	g_clear_pointer (&self->pristine, g_hash_table_unref);
	g_free (self->save_id);

	G_OBJECT_CLASS (lrg_voxel_world_parent_class)->finalize (object);
}

static void
lrg_voxel_world_class_init (LrgVoxelWorldClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = lrg_voxel_world_get_property;
	object_class->set_property = lrg_voxel_world_set_property;
	object_class->dispose = lrg_voxel_world_dispose;
	object_class->finalize = lrg_voxel_world_finalize;

	/**
	 * LrgVoxelWorld:registry:
	 *
	 * The block registry that gives the world's ids meaning.
	 *
	 * Since: 0.15
	 */
	properties[PROP_REGISTRY] =
		g_param_spec_object ("registry", "Registry", "The block registry",
		                     LRG_TYPE_VOXEL_BLOCK_REGISTRY,
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgVoxelWorld:voxel-size:
	 *
	 * Edge length of one voxel in world units.
	 *
	 * Since: 0.15
	 */
	properties[PROP_VOXEL_SIZE] =
		g_param_spec_float ("voxel-size", "Voxel size", "Edge length of one voxel",
		                    1e-4f, 1e4f, 1.0f,
		                    G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgVoxelWorld::chunk-changed:
	 * @self: the world
	 * @cx: chunk X
	 * @cy: chunk Y
	 * @cz: chunk Z
	 *
	 * A loaded chunk's mesh may have changed: its content, or the content
	 * of a neighbour cell on its border.
	 *
	 * Since: 0.15
	 */
	signals[SIGNAL_CHUNK_CHANGED] =
		g_signal_new ("chunk-changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 3, G_TYPE_INT, G_TYPE_INT, G_TYPE_INT);

	/**
	 * LrgVoxelWorld::chunk-loaded:
	 * @self: the world
	 * @cx: chunk X
	 * @cy: chunk Y
	 * @cz: chunk Z
	 *
	 * A chunk was inserted.
	 *
	 * Since: 0.15
	 */
	signals[SIGNAL_CHUNK_LOADED] =
		g_signal_new ("chunk-loaded", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 3, G_TYPE_INT, G_TYPE_INT, G_TYPE_INT);

	/**
	 * LrgVoxelWorld::chunk-unloaded:
	 * @self: the world
	 * @cx: chunk X
	 * @cy: chunk Y
	 * @cz: chunk Z
	 *
	 * A chunk was removed.
	 *
	 * Since: 0.15
	 */
	signals[SIGNAL_CHUNK_UNLOADED] =
		g_signal_new ("chunk-unloaded", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 3, G_TYPE_INT, G_TYPE_INT, G_TYPE_INT);

	/**
	 * LrgVoxelWorld::voxel-changed:
	 * @self: the world
	 * @x: voxel X
	 * @y: voxel Y
	 * @z: voxel Z
	 * @old_id: the id that was there
	 * @new_id: the id now there
	 *
	 * One voxel's id changed through lrg_voxel_world_set_voxel() (and so
	 * through edit batches). Emitted immediately, also inside batches, and
	 * only when a handler is connected, so it costs nothing otherwise.
	 * Inserted chunks do not emit it. #LrgVoxelLighting relights from it.
	 *
	 * Since: 0.15
	 */
	signals[SIGNAL_VOXEL_CHANGED] =
		g_signal_new ("voxel-changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 5, G_TYPE_INT, G_TYPE_INT, G_TYPE_INT,
		              G_TYPE_UINT, G_TYPE_UINT);

	/**
	 * LrgVoxelWorld::voxel-state-changed:
	 * @self: the world
	 * @x: voxel X
	 * @y: voxel Y
	 * @z: voxel Z
	 * @old_state: the block state that was there
	 * @new_state: the block state now there
	 *
	 * One voxel's block state changed, through
	 * lrg_voxel_world_set_state(), lrg_voxel_world_set_voxel_full(), or
	 * lrg_voxel_world_set_voxel() resetting a state to 0 (and so through
	 * edit batches). Emitted immediately, also inside batches, and only
	 * when a handler is connected. When the id changed too,
	 * #LrgVoxelWorld::voxel-changed fires first.
	 *
	 * Since: 0.19
	 */
	signals[SIGNAL_VOXEL_STATE_CHANGED] =
		g_signal_new ("voxel-state-changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 5, G_TYPE_INT, G_TYPE_INT, G_TYPE_INT,
		              G_TYPE_UINT, G_TYPE_UINT);

	/**
	 * LrgVoxelWorld::voxel-fluid-changed:
	 * @self: the world
	 * @x: voxel X
	 * @y: voxel Y
	 * @z: voxel Z
	 * @old_fluid: the fluid the cell's box block shared it with, or 0
	 * @new_fluid: the fluid now, or 0
	 *
	 * The fluid of a waterlogged cell (a box block sharing its cell with
	 * a fluid) changed its id through lrg_voxel_world_set_fluid(): it
	 * arrived, left or turned into another fluid. Amount changes do not
	 * fire it, nor do fluid blocks (#LrgVoxelWorld::voxel-changed reports
	 * those), nor lrg_voxel_world_set_voxel_full() waterlogging a box
	 * block it places (voxel-changed reports the block, and the fluid is
	 * in the cell by then). Emitted immediately and only when a handler
	 * is connected. #LrgVoxelLighting relights from it.
	 *
	 * Since: 0.32
	 */
	signals[SIGNAL_VOXEL_FLUID_CHANGED] =
		g_signal_new ("voxel-fluid-changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 5, G_TYPE_INT, G_TYPE_INT, G_TYPE_INT,
		              G_TYPE_UINT, G_TYPE_UINT);
}

/* clear_pristine_value:
 * Pristine values are chunks or NULL ("the chunk did not exist"). */
static void
clear_pristine_value (gpointer data)
{
	if (data != NULL)
		g_object_unref (data);
}

/* remember_pristine:
 * Before the first edit of an unmodified chunk, keeps a copy of it (or
 * NULL when it does not exist yet) so rollback can restore it. */
static void
remember_pristine (LrgVoxelWorld *self,
                   gint64         key,
                   LrgVoxelChunk *chunk)
{
	gint64 *k;

	if (g_hash_table_contains (self->modified, &key) || g_hash_table_contains (self->pristine, &key))
		return;
	k = g_new (gint64, 1);
	*k = key;
	g_hash_table_insert (self->pristine, k, (chunk != NULL) ? lrg_voxel_chunk_copy (chunk) : NULL);
}

static void
lrg_voxel_world_init (LrgVoxelWorld *self)
{
	self->chunks = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, g_object_unref);
	self->dirty = new_key_set ();
	self->modified = new_key_set ();
	self->batch = new_key_set ();
	self->pristine = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, clear_pristine_value);
	self->registry = lrg_voxel_block_registry_new ();
	self->voxel_size = 1.0f;
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgVoxelWorld *
lrg_voxel_world_new (void)
{
	return g_object_new (LRG_TYPE_VOXEL_WORLD, NULL);
}

LrgVoxelBlockRegistry *
lrg_voxel_world_get_registry (LrgVoxelWorld *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), NULL);

	return self->registry;
}

void
lrg_voxel_world_set_registry (LrgVoxelWorld         *self,
                              LrgVoxelBlockRegistry *registry)
{
	g_return_if_fail (LRG_IS_VOXEL_WORLD (self));
	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (registry));

	if (g_set_object (&self->registry, registry))
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_REGISTRY]);
}

gfloat
lrg_voxel_world_get_voxel_size (LrgVoxelWorld *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), 1.0f);

	return self->voxel_size;
}

void
lrg_voxel_world_set_voxel_size (LrgVoxelWorld *self,
                                gfloat         size)
{
	g_return_if_fail (LRG_IS_VOXEL_WORLD (self));
	g_return_if_fail (isfinite (size) && size > 0.0f);

	if (self->voxel_size == size)
		return;
	self->voxel_size = size;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_VOXEL_SIZE]);
}

/* chunk_at:
 * The chunk holding world cell (@x, @y, @z) and the local coordinate. */
static LrgVoxelChunk *
chunk_at (LrgVoxelWorld *self,
          gint           x,
          gint           y,
          gint           z,
          gint          *c,
          gint          *l)
{
	gint64 key;

	lrg_voxel_world_to_chunk (x, y, z, &c[0], &c[1], &c[2], &l[0], &l[1], &l[2]);
	key = lrg_voxel_chunk_key (c[0], c[1], c[2]);
	return g_hash_table_lookup (self->chunks, &key);
}

guint16
lrg_voxel_world_get_voxel (LrgVoxelWorld *self,
                           gint           x,
                           gint           y,
                           gint           z)
{
	LrgVoxelChunk *chunk;
	gint c[3];
	gint l[3];

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), LRG_VOXEL_AIR);

	chunk = chunk_at (self, x, y, z, c, l);
	if (chunk == NULL)
		return LRG_VOXEL_AIR;
	return lrg_voxel_chunk_get (chunk, (guint) l[0], (guint) l[1], (guint) l[2]);
}

guint16
lrg_voxel_world_set_voxel_full (LrgVoxelWorld *self,
                                gint           x,
                                gint           y,
                                gint           z,
                                guint16        id,
                                guint16        state)
{
	LrgVoxelChunk *chunk;
	guint16 cur;
	guint16 cur_state;
	guint16 keep_fluid = LRG_VOXEL_AIR;
	guint16 keep_state = 0;
	gint c[3];
	gint l[3];

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), LRG_VOXEL_AIR);

	/* air never carries a state (the chunk enforces it too) */
	if (id == LRG_VOXEL_AIR)
		state = 0;
	chunk = chunk_at (self, x, y, z, c, l);

	/*
	 * Waterlogging (0.32). The fluid a cell holds survives a new block
	 * that may hold it: a fluid-passable box block placed into a fluid
	 * block, or over another waterlogged box block. Breaking a
	 * waterlogged block (air over it) leaves its fluid as a fluid block.
	 * The chunk drops a cell's fluid whenever its id changes, so it is
	 * put back below.
	 */
	if (chunk != NULL && self->registry != NULL)
	{
		guint16 side;
		guint16 side_state;

		cur = lrg_voxel_chunk_get (chunk, (guint) l[0], (guint) l[1], (guint) l[2]);
		if (cur != id)
		{
			gboolean holds = lrg_voxel_chunk_get_fluid (chunk, (guint) l[0], (guint) l[1], (guint) l[2],
			                                            &side, &side_state);

			if (holds && id == LRG_VOXEL_AIR)
			{
				id = side;
				state = side_state;
			}
			else if (lrg_voxel_block_registry_is_fluid_passable (self->registry, id))
			{
				if (holds)
				{
					keep_fluid = side;
					keep_state = side_state;
				}
				else if (lrg_voxel_block_registry_is_fluid (self->registry, cur))
				{
					keep_fluid = cur;
					keep_state = lrg_voxel_chunk_get_state (chunk, (guint) l[0], (guint) l[1], (guint) l[2]);
				}
			}
		}
	}
	if (chunk == NULL)
	{
		if (id == LRG_VOXEL_AIR || !lrg_voxel_chunk_coord_is_valid (c[0], c[1], c[2]))
			return LRG_VOXEL_AIR;
		/* after creating it: creating a chunk drops older history */
		chunk = lrg_voxel_world_ensure_chunk (self, c[0], c[1], c[2]);
		remember_pristine (self, lrg_voxel_chunk_key (c[0], c[1], c[2]), NULL);
		cur = LRG_VOXEL_AIR;
		cur_state = 0;
	}
	else
	{
		cur = lrg_voxel_chunk_get (chunk, (guint) l[0], (guint) l[1], (guint) l[2]);
		cur_state = lrg_voxel_chunk_get_state (chunk, (guint) l[0], (guint) l[1], (guint) l[2]);
		if (cur == id && cur_state == state)
			return cur;
		remember_pristine (self, lrg_voxel_chunk_key (c[0], c[1], c[2]), chunk);
	}
	lrg_voxel_chunk_set_full (chunk, (guint) l[0], (guint) l[1], (guint) l[2], id, state);
	if (keep_fluid != LRG_VOXEL_AIR)
		lrg_voxel_chunk_set_fluid (chunk, (guint) l[0], (guint) l[1], (guint) l[2], keep_fluid, keep_state);

	self->edit_count++;
	set_add (self->modified, lrg_voxel_chunk_key (c[0], c[1], c[2]));
	if (cur != id && g_signal_has_handler_pending (self, signals[SIGNAL_VOXEL_CHANGED], 0, TRUE))
		g_signal_emit (self, signals[SIGNAL_VOXEL_CHANGED], 0, x, y, z, (guint) cur, (guint) id);
	if (cur_state != state &&
	    g_signal_has_handler_pending (self, signals[SIGNAL_VOXEL_STATE_CHANGED], 0, TRUE))
		g_signal_emit (self, signals[SIGNAL_VOXEL_STATE_CHANGED], 0, x, y, z,
		               (guint) cur_state, (guint) state);

	/* an id change reaches the neighbours' meshes (culling, AO); a state
	 * only changes how this voxel is drawn, except a fluid's (0.26): its
	 * level shapes the surface corners its neighbours share, so a level
	 * change at a chunk's edge re-meshes the chunk next to it too */
	if (cur != id || keep_fluid != LRG_VOXEL_AIR ||
	    (self->registry != NULL && lrg_voxel_block_registry_is_fluid (self->registry, id)))
		notify_cell (self, c[0], c[1], c[2], l[0], l[1], l[2]);
	else
		notify_change (self, c[0], c[1], c[2]);
	return cur;
}

guint16
lrg_voxel_world_set_voxel (LrgVoxelWorld *self,
                           gint           x,
                           gint           y,
                           gint           z,
                           guint16        id)
{
	return lrg_voxel_world_set_voxel_full (self, x, y, z, id, 0);
}

guint16
lrg_voxel_world_get_state (LrgVoxelWorld *self,
                           gint           x,
                           gint           y,
                           gint           z)
{
	LrgVoxelChunk *chunk;
	gint c[3];
	gint l[3];

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), 0);

	chunk = chunk_at (self, x, y, z, c, l);
	if (chunk == NULL)
		return 0;
	return lrg_voxel_chunk_get_state (chunk, (guint) l[0], (guint) l[1], (guint) l[2]);
}

guint16
lrg_voxel_world_set_state (LrgVoxelWorld *self,
                           gint           x,
                           gint           y,
                           gint           z,
                           guint16        state)
{
	LrgVoxelChunk *chunk;
	guint16 id;
	guint16 old;
	gint c[3];
	gint l[3];

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), 0);

	chunk = chunk_at (self, x, y, z, c, l);
	if (chunk == NULL)
		return 0;
	id = lrg_voxel_chunk_get (chunk, (guint) l[0], (guint) l[1], (guint) l[2]);
	if (id == LRG_VOXEL_AIR)
		return 0;
	old = lrg_voxel_chunk_get_state (chunk, (guint) l[0], (guint) l[1], (guint) l[2]);
	lrg_voxel_world_set_voxel_full (self, x, y, z, id, state);
	return old;
}

gboolean
lrg_voxel_world_get_fluid (LrgVoxelWorld *self,
                           gint           x,
                           gint           y,
                           gint           z,
                           guint16       *out_id,
                           guint16       *out_state)
{
	LrgVoxelChunk *chunk;
	guint16 id;
	gint c[3];
	gint l[3];

	if (out_id != NULL)
		*out_id = LRG_VOXEL_AIR;
	if (out_state != NULL)
		*out_state = 0;
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), FALSE);

	chunk = chunk_at (self, x, y, z, c, l);
	if (chunk == NULL)
		return FALSE;
	id = lrg_voxel_chunk_get (chunk, (guint) l[0], (guint) l[1], (guint) l[2]);
	if (id == LRG_VOXEL_AIR)
		return FALSE;
	/* a fluid block is its own fluid */
	if (self->registry != NULL && lrg_voxel_block_registry_is_fluid (self->registry, id))
	{
		if (out_id != NULL)
			*out_id = id;
		if (out_state != NULL)
			*out_state = lrg_voxel_chunk_get_state (chunk, (guint) l[0], (guint) l[1], (guint) l[2]);
		return TRUE;
	}
	/* else a waterlogged cell keeps it beside its block */
	return lrg_voxel_chunk_get_fluid (chunk, (guint) l[0], (guint) l[1], (guint) l[2], out_id, out_state);
}

gboolean
lrg_voxel_world_set_fluid (LrgVoxelWorld *self,
                           gint           x,
                           gint           y,
                           gint           z,
                           guint16        fluid,
                           guint16        state)
{
	LrgVoxelChunk *chunk;
	guint16 cur;
	guint16 old_fluid;
	guint16 old_state;
	gint c[3];
	gint l[3];

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), FALSE);

	if (fluid == LRG_VOXEL_AIR)
		state = 0;
	else if (self->registry == NULL || !lrg_voxel_block_registry_is_fluid (self->registry, fluid))
		return FALSE;
	chunk = chunk_at (self, x, y, z, c, l);
	cur = (chunk != NULL) ? lrg_voxel_chunk_get (chunk, (guint) l[0], (guint) l[1], (guint) l[2])
	                      : LRG_VOXEL_AIR;

	/* an open cell: the fluid is the voxel */
	if (cur == LRG_VOXEL_AIR || lrg_voxel_block_registry_is_fluid (self->registry, cur))
	{
		if (chunk == NULL && fluid != LRG_VOXEL_AIR && !lrg_voxel_chunk_coord_is_valid (c[0], c[1], c[2]))
			return FALSE;
		lrg_voxel_world_set_voxel_full (self, x, y, z, fluid, state);
		return TRUE;
	}
	if (!lrg_voxel_block_registry_is_fluid_passable (self->registry, cur))
		return FALSE;

	/* a box block's cell: the side store */
	lrg_voxel_chunk_get_fluid (chunk, (guint) l[0], (guint) l[1], (guint) l[2], &old_fluid, &old_state);
	if (old_fluid == fluid && old_state == state)
		return TRUE;
	remember_pristine (self, lrg_voxel_chunk_key (c[0], c[1], c[2]), chunk);
	lrg_voxel_chunk_set_fluid (chunk, (guint) l[0], (guint) l[1], (guint) l[2], fluid, state);
	self->edit_count++;
	set_add (self->modified, lrg_voxel_chunk_key (c[0], c[1], c[2]));
	if (old_fluid != fluid && g_signal_has_handler_pending (self, signals[SIGNAL_VOXEL_FLUID_CHANGED], 0, TRUE))
		g_signal_emit (self, signals[SIGNAL_VOXEL_FLUID_CHANGED], 0, x, y, z, (guint) old_fluid, (guint) fluid);
	/* the surface's corners are shared with the neighbours */
	notify_cell (self, c[0], c[1], c[2], l[0], l[1], l[2]);
	return TRUE;
}

/* lrg_voxel_world_copy_fluids:
 * Internal (0.32): the fluid of every cell of a box, x fastest, in new
 * arrays: the fluid block ids and states where the voxel is a fluid
 * (taken from @ids, the box's ids, and @states, its states, or 0
 * without), and the waterlogged fluids of box blocks. Returns FALSE and
 * NULLs when no chunk in the box has a waterlogged cell: the caller
 * then reads fluid from the ids and states as before. */
gboolean
lrg_voxel_world_copy_fluids (LrgVoxelWorld *self,
                             gint           x0,
                             gint           y0,
                             gint           z0,
                             guint          size_x,
                             guint          size_y,
                             guint          size_z,
                             const guint16 *ids,
                             const guint16 *states,
                             guint16      **out_ids_ptr,
                             guint16      **out_states_ptr)
{
	guint16 *out_ids;
	guint16 *out_states;
	gboolean any = FALSE;
	gsize    n = (gsize) size_x * size_y * size_z;
	gint cx0;
	gint cy0;
	gint cz0;
	gint cx1;
	gint cy1;
	gint cz1;
	gint cx;
	gint cy;
	gint cz;
	gsize i;

	*out_ids_ptr = NULL;
	*out_states_ptr = NULL;
	if (n == 0)
		return FALSE;
	lrg_voxel_world_to_chunk (x0, y0, z0, &cx0, &cy0, &cz0, NULL, NULL, NULL);
	lrg_voxel_world_to_chunk (x0 + (gint) size_x - 1, y0 + (gint) size_y - 1,
	                          z0 + (gint) size_z - 1, &cx1, &cy1, &cz1, NULL, NULL, NULL);
	for (cz = cz0; cz <= cz1 && !any; cz++)
		for (cy = cy0; cy <= cy1 && !any; cy++)
			for (cx = cx0; cx <= cx1 && !any; cx++)
			{
				LrgVoxelChunk *chunk = lrg_voxel_world_get_chunk (self, cx, cy, cz);

				any = chunk != NULL && lrg_voxel_chunk_get_fluid_count (chunk) > 0;
			}
	if (!any)
		return FALSE;
	out_ids = *out_ids_ptr = g_new (guint16, n);
	out_states = *out_states_ptr = g_new (guint16, n);

	/* the fluid blocks first */
	for (i = 0; i < n; i++)
	{
		gboolean is_fluid = ids[i] != LRG_VOXEL_AIR && self->registry != NULL &&
		                    lrg_voxel_block_registry_is_fluid (self->registry, ids[i]);

		out_ids[i] = is_fluid ? ids[i] : LRG_VOXEL_AIR;
		out_states[i] = (is_fluid && states != NULL) ? states[i] : 0;
	}
	/* then the waterlogged cells inside the box */
	for (cz = cz0; cz <= cz1; cz++)
		for (cy = cy0; cy <= cy1; cy++)
			for (cx = cx0; cx <= cx1; cx++)
			{
				LrgVoxelChunk *chunk = lrg_voxel_world_get_chunk (self, cx, cy, cz);
				const guint16 *f;
				guint          count;
				guint          k;

				if (chunk == NULL)
					continue;
				f = lrg_voxel_chunk_peek_fluids (chunk, &count);
				for (k = 0; k < count; k++)
				{
					guint idx = f[k * 3];
					gint  x = cx * LRG_VOXEL_CHUNK_SIZE + (gint) (idx & LRG_VOXEL_CHUNK_MASK);
					gint  y = cy * LRG_VOXEL_CHUNK_SIZE + (gint) ((idx >> 5) & LRG_VOXEL_CHUNK_MASK);
					gint  z = cz * LRG_VOXEL_CHUNK_SIZE + (gint) (idx >> 10);
					gsize o;

					if (x < x0 || y < y0 || z < z0 || x >= x0 + (gint) size_x ||
					    y >= y0 + (gint) size_y || z >= z0 + (gint) size_z)
						continue;
					o = (gsize) (x - x0) + (gsize) size_x * ((gsize) (y - y0) + (gsize) size_y * (gsize) (z - z0));
					out_ids[o] = f[k * 3 + 1];
					out_states[o] = f[k * 3 + 2];
				}
			}
	return TRUE;
}

gboolean
lrg_voxel_world_copy_states (LrgVoxelWorld *self,
                             gint           x0,
                             gint           y0,
                             gint           z0,
                             guint          size_x,
                             guint          size_y,
                             guint          size_z,
                             guint16       *out_states)
{
	g_autofree guint16 *states = NULL;
	gboolean any = FALSE;
	gint cx0;
	gint cy0;
	gint cz0;
	gint cx1;
	gint cy1;
	gint cz1;
	gint cx;
	gint cy;
	gint cz;

	if (size_x == 0 || size_y == 0 || size_z == 0)
		return FALSE;
	memset (out_states, 0, sizeof (guint16) * size_x * size_y * size_z);

	/* only chunks with a state layer have anything to copy */
	lrg_voxel_world_to_chunk (x0, y0, z0, &cx0, &cy0, &cz0, NULL, NULL, NULL);
	lrg_voxel_world_to_chunk (x0 + (gint) size_x - 1, y0 + (gint) size_y - 1,
	                          z0 + (gint) size_z - 1, &cx1, &cy1, &cz1, NULL, NULL, NULL);
	for (cz = cz0; cz <= cz1; cz++)
		for (cy = cy0; cy <= cy1; cy++)
			for (cx = cx0; cx <= cx1; cx++)
			{
				LrgVoxelChunk *chunk = lrg_voxel_world_get_chunk (self, cx, cy, cz);
				gint bx = cx * LRG_VOXEL_CHUNK_SIZE;
				gint by = cy * LRG_VOXEL_CHUNK_SIZE;
				gint bz = cz * LRG_VOXEL_CHUNK_SIZE;
				gint lo[3];
				gint hi[3];
				gint x;
				gint y;
				gint z;

				if (chunk == NULL || !lrg_voxel_chunk_has_state (chunk))
					continue;
				if (states == NULL)
					states = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
				lrg_voxel_chunk_copy_states (chunk, states);
				any = TRUE;
				lo[0] = MAX (x0, bx);
				lo[1] = MAX (y0, by);
				lo[2] = MAX (z0, bz);
				hi[0] = MIN (x0 + (gint) size_x, bx + LRG_VOXEL_CHUNK_SIZE);
				hi[1] = MIN (y0 + (gint) size_y, by + LRG_VOXEL_CHUNK_SIZE);
				hi[2] = MIN (z0 + (gint) size_z, bz + LRG_VOXEL_CHUNK_SIZE);
				for (z = lo[2]; z < hi[2]; z++)
					for (y = lo[1]; y < hi[1]; y++)
						for (x = lo[0]; x < hi[0]; x++)
							out_states[(gsize) (x - x0) +
							           (gsize) size_x * ((gsize) (y - y0) + (gsize) size_y * (gsize) (z - z0))] =
								states[lrg_voxel_chunk_index ((guint) (x - bx), (guint) (y - by),
								                              (guint) (z - bz))];
			}
	return any;
}

guint8
lrg_voxel_world_get_density (LrgVoxelWorld *self,
                             gint           x,
                             gint           y,
                             gint           z)
{
	LrgVoxelChunk *chunk;
	gint c[3];
	gint l[3];

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), 0);

	chunk = chunk_at (self, x, y, z, c, l);
	if (chunk == NULL)
		return 0;
	return lrg_voxel_chunk_get_density (chunk, (guint) l[0], (guint) l[1], (guint) l[2]);
}

void
lrg_voxel_world_set_density (LrgVoxelWorld *self,
                             gint           x,
                             gint           y,
                             gint           z,
                             guint8         density)
{
	LrgVoxelChunk *chunk;
	guint64 before;
	gint c[3];
	gint l[3];

	g_return_if_fail (LRG_IS_VOXEL_WORLD (self));

	chunk = chunk_at (self, x, y, z, c, l);
	if (chunk == NULL)
	{
		if (density == 0 || !lrg_voxel_chunk_coord_is_valid (c[0], c[1], c[2]))
			return;
		chunk = lrg_voxel_world_ensure_chunk (self, c[0], c[1], c[2]);
		remember_pristine (self, lrg_voxel_chunk_key (c[0], c[1], c[2]), NULL);
	}
	else if (lrg_voxel_chunk_get_density (chunk, (guint) l[0], (guint) l[1], (guint) l[2]) != density)
		remember_pristine (self, lrg_voxel_chunk_key (c[0], c[1], c[2]), chunk);
	before = lrg_voxel_chunk_get_revision (chunk);
	lrg_voxel_chunk_set_density (chunk, (guint) l[0], (guint) l[1], (guint) l[2], density);
	if (lrg_voxel_chunk_get_revision (chunk) == before)
		return;

	self->edit_count++;
	set_add (self->modified, lrg_voxel_chunk_key (c[0], c[1], c[2]));
	notify_cell (self, c[0], c[1], c[2], l[0], l[1], l[2]);
}

guint8
lrg_voxel_world_get_light (LrgVoxelWorld *self,
                           gint           x,
                           gint           y,
                           gint           z)
{
	LrgVoxelChunk *chunk;
	gint c[3];
	gint l[3];

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), 0xf0);

	chunk = chunk_at (self, x, y, z, c, l);
	if (chunk == NULL || !lrg_voxel_chunk_has_light (chunk))
		return 0xf0;
	return lrg_voxel_chunk_get_light (chunk, (guint) l[0], (guint) l[1], (guint) l[2]);
}

LrgVoxelChunk *
lrg_voxel_world_get_chunk (LrgVoxelWorld *self,
                           gint           cx,
                           gint           cy,
                           gint           cz)
{
	gint64 key;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), NULL);

	key = lrg_voxel_chunk_key (cx, cy, cz);
	return g_hash_table_lookup (self->chunks, &key);
}

gboolean
lrg_voxel_world_has_chunk (LrgVoxelWorld *self,
                           gint           cx,
                           gint           cy,
                           gint           cz)
{
	return lrg_voxel_world_get_chunk (self, cx, cy, cz) != NULL;
}

LrgVoxelChunk *
lrg_voxel_world_ensure_chunk (LrgVoxelWorld *self,
                              gint           cx,
                              gint           cy,
                              gint           cz)
{
	g_autoptr(LrgVoxelChunk) chunk = NULL;
	LrgVoxelChunk *existing;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), NULL);

	if (!lrg_voxel_chunk_coord_is_valid (cx, cy, cz))
		return NULL;
	existing = lrg_voxel_world_get_chunk (self, cx, cy, cz);
	if (existing != NULL)
		return existing;
	chunk = lrg_voxel_chunk_new ();
	lrg_voxel_world_insert_chunk (self, cx, cy, cz, chunk);
	return lrg_voxel_world_get_chunk (self, cx, cy, cz);
}

gboolean
lrg_voxel_world_insert_chunk (LrgVoxelWorld *self,
                              gint           cx,
                              gint           cy,
                              gint           cz,
                              LrgVoxelChunk *chunk)
{
	gint64 *key;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), FALSE);
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (chunk), FALSE);

	if (!lrg_voxel_chunk_coord_is_valid (cx, cy, cz))
		return FALSE;
	key = g_new (gint64, 1);
	*key = lrg_voxel_chunk_key (cx, cy, cz);
	/* new content from outside: no older version to roll back to */
	g_hash_table_remove (self->pristine, key);
	return insert_chunk_keep_history (self, cx, cy, cz, chunk, key);
}

/* insert_chunk_keep_history:
 * insert_chunk() without dropping the rollback copy; takes @key. */
static gboolean
insert_chunk_keep_history (LrgVoxelWorld *self,
                           gint           cx,
                           gint           cy,
                           gint           cz,
                           LrgVoxelChunk *chunk,
                           gint64        *key)
{
	g_hash_table_remove (self->modified, key);
	g_hash_table_replace (self->chunks, key, g_object_ref (chunk));

	g_signal_emit (self, signals[SIGNAL_CHUNK_LOADED], 0, cx, cy, cz);
	/* the new chunk and every neighbour whose border faces it */
	lrg_voxel_world_begin_batch (self);
	notify_change (self, cx, cy, cz);
	notify_change (self, cx - 1, cy, cz);
	notify_change (self, cx + 1, cy, cz);
	notify_change (self, cx, cy - 1, cz);
	notify_change (self, cx, cy + 1, cz);
	notify_change (self, cx, cy, cz - 1);
	notify_change (self, cx, cy, cz + 1);
	lrg_voxel_world_end_batch (self);
	return TRUE;
}

gboolean
lrg_voxel_world_remove_chunk (LrgVoxelWorld *self,
                              gint           cx,
                              gint           cy,
                              gint           cz)
{
	gint64 key;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), FALSE);

	key = lrg_voxel_chunk_key (cx, cy, cz);
	if (!g_hash_table_remove (self->chunks, &key))
		return FALSE;
	g_hash_table_remove (self->dirty, &key);
	g_hash_table_remove (self->modified, &key);
	g_hash_table_remove (self->batch, &key);
	g_hash_table_remove (self->pristine, &key);
	g_signal_emit (self, signals[SIGNAL_CHUNK_UNLOADED], 0, cx, cy, cz);
	return TRUE;
}

void
lrg_voxel_world_clear (LrgVoxelWorld *self)
{
	g_autoptr(GArray) keys = NULL;
	guint i;

	g_return_if_fail (LRG_IS_VOXEL_WORLD (self));

	keys = sorted_keys (self->chunks);
	for (i = 0; i < keys->len; i++)
	{
		gint c[3];

		lrg_voxel_chunk_key_unpack (g_array_index (keys, gint64, i), &c[0], &c[1], &c[2]);
		lrg_voxel_world_remove_chunk (self, c[0], c[1], c[2]);
	}
}

guint
lrg_voxel_world_get_chunk_count (LrgVoxelWorld *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), 0);

	return g_hash_table_size (self->chunks);
}

GArray *
lrg_voxel_world_get_chunk_coords (LrgVoxelWorld *self)
{
	g_autoptr(GArray) keys = NULL;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), NULL);

	keys = sorted_keys (self->chunks);
	return keys_to_coords (keys);
}

void
lrg_voxel_world_mark_dirty (LrgVoxelWorld *self,
                            gint           cx,
                            gint           cy,
                            gint           cz)
{
	g_return_if_fail (LRG_IS_VOXEL_WORLD (self));

	notify_change (self, cx, cy, cz);
}

gboolean
lrg_voxel_world_is_chunk_dirty (LrgVoxelWorld *self,
                                gint           cx,
                                gint           cy,
                                gint           cz)
{
	gint64 key;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), FALSE);

	key = lrg_voxel_chunk_key (cx, cy, cz);
	return g_hash_table_contains (self->dirty, &key);
}

GArray *
lrg_voxel_world_take_dirty_chunks (LrgVoxelWorld *self)
{
	g_autoptr(GArray) keys = NULL;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), NULL);

	keys = sorted_keys (self->dirty);
	g_hash_table_remove_all (self->dirty);
	return keys_to_coords (keys);
}

gboolean
lrg_voxel_world_is_chunk_modified (LrgVoxelWorld *self,
                                   gint           cx,
                                   gint           cy,
                                   gint           cz)
{
	gint64 key;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), FALSE);

	key = lrg_voxel_chunk_key (cx, cy, cz);
	return g_hash_table_contains (self->modified, &key);
}

void
lrg_voxel_world_set_chunk_modified (LrgVoxelWorld *self,
                                    gint           cx,
                                    gint           cy,
                                    gint           cz,
                                    gboolean       modified)
{
	gint64 key;

	g_return_if_fail (LRG_IS_VOXEL_WORLD (self));

	key = lrg_voxel_chunk_key (cx, cy, cz);
	if (!modified)
		g_hash_table_remove (self->modified, &key);
	else if (g_hash_table_contains (self->chunks, &key))
		set_add (self->modified, key);
}

GArray *
lrg_voxel_world_get_modified_chunks (LrgVoxelWorld *self)
{
	g_autoptr(GArray) keys = NULL;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), NULL);

	keys = sorted_keys (self->modified);
	return keys_to_coords (keys);
}

void
lrg_voxel_world_begin_batch (LrgVoxelWorld *self)
{
	g_return_if_fail (LRG_IS_VOXEL_WORLD (self));

	self->batch_depth++;
}

void
lrg_voxel_world_end_batch (LrgVoxelWorld *self)
{
	g_autoptr(GArray) keys = NULL;
	guint i;

	g_return_if_fail (LRG_IS_VOXEL_WORLD (self));
	g_return_if_fail (self->batch_depth > 0);

	self->batch_depth--;
	if (self->batch_depth > 0)
		return;
	keys = sorted_keys (self->batch);
	g_hash_table_remove_all (self->batch);
	for (i = 0; i < keys->len; i++)
	{
		gint64 key = g_array_index (keys, gint64, i);
		gint   c[3];

		/* a chunk removed inside the batch is not reported */
		if (!g_hash_table_contains (self->chunks, &key))
			continue;
		lrg_voxel_chunk_key_unpack (key, &c[0], &c[1], &c[2]);
		g_signal_emit (self, signals[SIGNAL_CHUNK_CHANGED], 0, c[0], c[1], c[2]);
	}
}

guint64
lrg_voxel_world_get_edit_count (LrgVoxelWorld *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), 0);

	return self->edit_count;
}

guint64
lrg_voxel_world_checksum (LrgVoxelWorld *self)
{
	g_autoptr(GArray) keys = NULL;
	guint64 h;
	guint   i;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), 0);

	keys = sorted_keys (self->chunks);
	h = LRG_VOXEL_FNV64_OFFSET;
	for (i = 0; i < keys->len; i++)
	{
		gint64         key = g_array_index (keys, gint64, i);
		LrgVoxelChunk *chunk = g_hash_table_lookup (self->chunks, &key);
		guint64        ch;
		guint8         b[16];
		guint          k;

		if (lrg_voxel_chunk_is_empty (chunk) && !lrg_voxel_chunk_has_density (chunk))
			continue;
		ch = lrg_voxel_chunk_checksum (chunk);
		for (k = 0; k < 8; k++)
		{
			b[k] = (guint8) ((((guint64) key) >> (k * 8)) & 0xff);
			b[8 + k] = (guint8) ((ch >> (k * 8)) & 0xff);
		}
		h = lrg_voxel_fnv64 (h, b, sizeof (b));
	}
	return h;
}

void
lrg_voxel_world_world_to_voxel (LrgVoxelWorld *self,
                                gdouble        wx,
                                gdouble        wy,
                                gdouble        wz,
                                gint          *out_x,
                                gint          *out_y,
                                gint          *out_z)
{
	gdouble s;

	g_return_if_fail (LRG_IS_VOXEL_WORLD (self));

	s = (gdouble) self->voxel_size;
	if (out_x != NULL)
		*out_x = (gint) floor (wx / s);
	if (out_y != NULL)
		*out_y = (gint) floor (wy / s);
	if (out_z != NULL)
		*out_z = (gint) floor (wz / s);
}

void
lrg_voxel_world_copy_channels (LrgVoxelWorld *self,
                               gint           x0,
                               gint           y0,
                               gint           z0,
                               guint          size_x,
                               guint          size_y,
                               guint          size_z,
                               guint8        *light_out,
                               guint8        *density_out)
{
	gsize n;
	gint  cx0;
	gint  cy0;
	gint  cz0;
	gint  cx1;
	gint  cy1;
	gint  cz1;
	gint  cx;
	gint  cy;
	gint  cz;

	n = (gsize) size_x * size_y * size_z;
	if (n == 0)
		return;
	if (light_out != NULL)
		memset (light_out, 0xf0, n);
	if (density_out != NULL)
		memset (density_out, 0, n);

	/* walk the chunks the box overlaps, reading each chunk's channels */
	lrg_voxel_world_to_chunk (x0, y0, z0, &cx0, &cy0, &cz0, NULL, NULL, NULL);
	lrg_voxel_world_to_chunk (x0 + (gint) size_x - 1, y0 + (gint) size_y - 1,
	                          z0 + (gint) size_z - 1, &cx1, &cy1, &cz1, NULL, NULL, NULL);
	for (cz = cz0; cz <= cz1; cz++)
		for (cy = cy0; cy <= cy1; cy++)
			for (cx = cx0; cx <= cx1; cx++)
			{
				LrgVoxelChunk *chunk = lrg_voxel_world_get_chunk (self, cx, cy, cz);
				gboolean has_light;
				gint bx = cx * LRG_VOXEL_CHUNK_SIZE;
				gint by = cy * LRG_VOXEL_CHUNK_SIZE;
				gint bz = cz * LRG_VOXEL_CHUNK_SIZE;
				gint lo[3];
				gint hi[3];
				gint x;
				gint y;
				gint z;

				if (chunk == NULL)
					continue;
				has_light = lrg_voxel_chunk_has_light (chunk);
				if (!has_light && (density_out == NULL || lrg_voxel_chunk_is_empty (chunk)))
					continue;
				lo[0] = MAX (x0, bx);
				lo[1] = MAX (y0, by);
				lo[2] = MAX (z0, bz);
				hi[0] = MIN (x0 + (gint) size_x, bx + LRG_VOXEL_CHUNK_SIZE);
				hi[1] = MIN (y0 + (gint) size_y, by + LRG_VOXEL_CHUNK_SIZE);
				hi[2] = MIN (z0 + (gint) size_z, bz + LRG_VOXEL_CHUNK_SIZE);
				for (z = lo[2]; z < hi[2]; z++)
					for (y = lo[1]; y < hi[1]; y++)
						for (x = lo[0]; x < hi[0]; x++)
						{
							gsize i = (gsize) (x - x0) + (gsize) size_x *
							          ((gsize) (y - y0) + (gsize) size_y * (gsize) (z - z0));
							guint lx = (guint) (x - bx);
							guint ly = (guint) (y - by);
							guint lz = (guint) (z - bz);

							if (light_out != NULL && has_light)
								light_out[i] = lrg_voxel_chunk_get_light (chunk, lx, ly, lz);
							if (density_out != NULL)
								density_out[i] = lrg_voxel_chunk_get_density (chunk, lx, ly, lz);
						}
			}
}

guint
lrg_voxel_world_get_dirty_count (LrgVoxelWorld *self)
{
	return g_hash_table_size (self->dirty);
}

/* ==========================================================================
 * History, saving and simulation state
 * ========================================================================== */

void
lrg_voxel_world_set_save_id (LrgVoxelWorld *self,
                             const gchar   *save_id)
{
	g_return_if_fail (LRG_IS_VOXEL_WORLD (self));
	g_free (self->save_id);
	self->save_id = g_strdup (save_id);
}

const gchar *
lrg_voxel_world_get_save_id (LrgVoxelWorld *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), NULL);
	return (self->save_id != NULL) ? self->save_id : "voxel-world";
}

guint
lrg_voxel_world_get_history_count (LrgVoxelWorld *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), 0);
	return g_hash_table_size (self->pristine);
}

void
lrg_voxel_world_forget_history (LrgVoxelWorld *self)
{
	g_return_if_fail (LRG_IS_VOXEL_WORLD (self));
	g_hash_table_remove_all (self->pristine);
}

/* --- LrgSimStateful: the modified chunks, sorted --- */

static const gchar *
world_get_state_id (LrgSimStateful *stateful)
{
	return lrg_voxel_world_get_save_id (LRG_VOXEL_WORLD (stateful));
}

static void
world_save_state (LrgSimStateful *stateful,
                  LrgStateBuffer *buffer)
{
	LrgVoxelWorld    *self = LRG_VOXEL_WORLD (stateful);
	g_autoptr(GArray) keys = sorted_keys (self->modified);
	guint i;

	lrg_state_buffer_write_uint64 (buffer, self->edit_count);
	lrg_state_buffer_write_uint32 (buffer, keys->len);
	for (i = 0; i < keys->len; i++)
	{
		gint64            key = g_array_index (keys, gint64, i);
		LrgVoxelChunk    *chunk = g_hash_table_lookup (self->chunks, &key);
		g_autoptr(GBytes) bytes = NULL;
		gint              c[3];
		gsize             n;
		gconstpointer     d;

		lrg_voxel_chunk_key_unpack (key, &c[0], &c[1], &c[2]);
		lrg_state_buffer_write_int32 (buffer, c[0]);
		lrg_state_buffer_write_int32 (buffer, c[1]);
		lrg_state_buffer_write_int32 (buffer, c[2]);
		/* ids and density only: light is derived */
		bytes = lrg_voxel_chunk_to_bytes (chunk, FALSE);
		d = g_bytes_get_data (bytes, &n);
		lrg_state_buffer_write_data (buffer, d, n);
	}
}

/* restore_or_drop:
 * Puts a chunk back to its pre-edit copy (or removes it when it did not
 * exist), clearing its modified mark. */
static void
restore_or_drop (LrgVoxelWorld *self,
                 gint64         key)
{
	LrgVoxelChunk *orig;
	gint c[3];

	lrg_voxel_chunk_key_unpack (key, &c[0], &c[1], &c[2]);
	orig = g_hash_table_lookup (self->pristine, &key);
	if (orig == NULL)
	{
		lrg_voxel_world_remove_chunk (self, c[0], c[1], c[2]);
		return;
	}
	{
		g_autoptr(LrgVoxelChunk) copy = lrg_voxel_chunk_copy (orig);
		gint64 *k = g_new (gint64, 1);

		*k = key;
		insert_chunk_keep_history (self, c[0], c[1], c[2], copy, k);
	}
}

static gboolean
world_load_state (LrgSimStateful  *stateful,
                  LrgStateBuffer  *buffer,
                  GError         **error)
{
	LrgVoxelWorld        *self = LRG_VOXEL_WORLD (stateful);
	g_autoptr(GPtrArray)  chunks = g_ptr_array_new_with_free_func (g_object_unref);
	g_autoptr(GArray)     keys = g_array_new (FALSE, FALSE, sizeof (gint64));
	g_autoptr(GHashTable) wanted = g_hash_table_new (g_int64_hash, g_int64_equal);
	g_autoptr(GArray)     current = NULL;
	guint64 edits;
	guint32 n;
	guint   i;

	/* --- read and validate everything before touching the world --- */
	edits = lrg_state_buffer_read_uint64 (buffer);
	n = lrg_state_buffer_read_uint32 (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	for (i = 0; i < n; i++)
	{
		gint32            c[3];
		g_autoptr(GBytes) bytes = NULL;
		LrgVoxelChunk    *chunk;
		gint64            key;

		c[0] = lrg_state_buffer_read_int32 (buffer);
		c[1] = lrg_state_buffer_read_int32 (buffer);
		c[2] = lrg_state_buffer_read_int32 (buffer);
		bytes = lrg_state_buffer_read_data (buffer);
		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
		if (bytes == NULL || !lrg_voxel_chunk_coord_is_valid (c[0], c[1], c[2]))
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT, "voxel world state: bad chunk %u", i);
			return FALSE;
		}
		chunk = lrg_voxel_chunk_new_from_bytes (bytes, error);
		if (chunk == NULL)
			return FALSE;
		g_ptr_array_add (chunks, chunk);
		key = lrg_voxel_chunk_key (c[0], c[1], c[2]);
		g_array_append_val (keys, key);
	}

	/* --- chunks edited since the snapshot go back to their originals --- */
	for (i = 0; i < keys->len; i++)
		g_hash_table_add (wanted, &g_array_index (keys, gint64, i));
	current = sorted_keys (self->modified);
	lrg_voxel_world_begin_batch (self);
	for (i = 0; i < current->len; i++)
	{
		gint64 key = g_array_index (current, gint64, i);

		if (!g_hash_table_contains (wanted, &key) && g_hash_table_contains (self->pristine, &key))
			restore_or_drop (self, key);
	}

	/* --- the snapshot's chunks, skipping those already identical --- */
	for (i = 0; i < keys->len; i++)
	{
		gint64         key = g_array_index (keys, gint64, i);
		LrgVoxelChunk *want = g_ptr_array_index (chunks, i);
		LrgVoxelChunk *have = g_hash_table_lookup (self->chunks, &key);
		gint           c[3];

		lrg_voxel_chunk_key_unpack (key, &c[0], &c[1], &c[2]);
		if (have == NULL || !lrg_voxel_chunk_equal (have, want))
		{
			gint64 *k = g_new (gint64, 1);

			*k = key;
			/* the first time a chunk is replaced, keep what it was */
			if (have != NULL && !g_hash_table_contains (self->modified, &key))
				remember_pristine (self, key, have);
			else if (have == NULL)
				remember_pristine (self, key, NULL);
			insert_chunk_keep_history (self, c[0], c[1], c[2], want, k);
		}
		set_add (self->modified, key);
	}
	lrg_voxel_world_end_batch (self);
	self->edit_count = edits;
	return TRUE;
}

static void
lrg_voxel_world_sim_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = world_get_state_id;
	iface->save_state = world_save_state;
	iface->load_state = world_load_state;
}

/* --- LrgSaveable: modified chunks as base64 strings --- */

static const gchar *
world_get_save_id (LrgSaveable *saveable)
{
	return lrg_voxel_world_get_save_id (LRG_VOXEL_WORLD (saveable));
}

static gboolean
world_save (LrgSaveable     *saveable,
            LrgSaveContext  *context,
            GError         **error)
{
	LrgVoxelWorld    *self = LRG_VOXEL_WORLD (saveable);
	g_autoptr(GArray) keys = sorted_keys (self->modified);
	guint i;

	lrg_save_context_write_uint (context, "voxel-format", 1);
	lrg_save_context_write_uint (context, "chunk-count", keys->len);
	for (i = 0; i < keys->len; i++)
	{
		gint64            key = g_array_index (keys, gint64, i);
		LrgVoxelChunk    *chunk = g_hash_table_lookup (self->chunks, &key);
		g_autoptr(GBytes) bytes = lrg_voxel_chunk_to_bytes (chunk, FALSE);
		g_autofree gchar *b64 = NULL;
		g_autofree gchar *name = g_strdup_printf ("chunk-%u", i);
		g_autofree gchar *value = NULL;
		gsize             n;
		gconstpointer     d = g_bytes_get_data (bytes, &n);
		gint              c[3];

		lrg_voxel_chunk_key_unpack (key, &c[0], &c[1], &c[2]);
		b64 = g_base64_encode (d, n);
		value = g_strdup_printf ("%d %d %d %s", c[0], c[1], c[2], b64);
		lrg_save_context_write_string (context, name, value);
	}
	return TRUE;
}

static gboolean
world_load (LrgSaveable     *saveable,
            LrgSaveContext  *context,
            GError         **error)
{
	LrgVoxelWorld        *self = LRG_VOXEL_WORLD (saveable);
	g_autoptr(GPtrArray)  chunks = g_ptr_array_new_with_free_func (g_object_unref);
	g_autoptr(GArray)     coords = g_array_new (FALSE, FALSE, sizeof (gint));
	guint64 n;
	guint   i;

	if (lrg_save_context_read_uint (context, "voxel-format", 0) != 1)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_VERSION, "voxel world save: unknown format");
		return FALSE;
	}
	n = lrg_save_context_read_uint (context, "chunk-count", 0);
	if (n > 1u << 24)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT, "voxel world save: bad chunk count");
		return FALSE;
	}
	/* decode everything first: a bad save changes nothing */
	for (i = 0; i < n; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("chunk-%u", i);
		const gchar      *value = lrg_save_context_read_string (context, name, NULL);
		g_autofree guchar *raw = NULL;
		g_autoptr(GBytes) bytes = NULL;
		gsize             len = 0;
		gint              c[3];
		gchar             b64[2];
		gint              used = 0;
		LrgVoxelChunk    *chunk;

		if (value == NULL || sscanf (value, "%d %d %d %1s%n", &c[0], &c[1], &c[2], b64, &used) != 4 ||
		    !lrg_voxel_chunk_coord_is_valid (c[0], c[1], c[2]))
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT, "voxel world save: bad %s", name);
			return FALSE;
		}
		raw = g_base64_decode (value + used - 1, &len);
		bytes = g_bytes_new (raw, len);
		chunk = lrg_voxel_chunk_new_from_bytes (bytes, error);
		if (chunk == NULL)
			return FALSE;
		g_ptr_array_add (chunks, chunk);
		g_array_append_vals (coords, c, 3);
	}
	lrg_voxel_world_begin_batch (self);
	for (i = 0; i < chunks->len; i++)
	{
		gint *c = &g_array_index (coords, gint, i * 3);

		lrg_voxel_world_insert_chunk (self, c[0], c[1], c[2], g_ptr_array_index (chunks, i));
		lrg_voxel_world_set_chunk_modified (self, c[0], c[1], c[2], TRUE);
	}
	lrg_voxel_world_end_batch (self);
	return TRUE;
}

static void
lrg_voxel_world_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = world_get_save_id;
	iface->save = world_save;
	iface->load = world_load;
}

