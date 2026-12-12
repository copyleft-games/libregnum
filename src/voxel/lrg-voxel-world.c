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
#include <string.h>

#include "lrg-voxel-world.h"
#include "lrg-voxel-source.h"
#include "lrg-voxel-private.h"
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
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

static void lrg_voxel_world_source_init (LrgVoxelSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgVoxelWorld, lrg_voxel_world, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_VOXEL_SOURCE,
                                                      lrg_voxel_world_source_init))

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
}

static void
lrg_voxel_world_init (LrgVoxelWorld *self)
{
	self->chunks = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, g_object_unref);
	self->dirty = new_key_set ();
	self->modified = new_key_set ();
	self->batch = new_key_set ();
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
lrg_voxel_world_set_voxel (LrgVoxelWorld *self,
                           gint           x,
                           gint           y,
                           gint           z,
                           guint16        id)
{
	LrgVoxelChunk *chunk;
	guint16 old;
	gint c[3];
	gint l[3];

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (self), LRG_VOXEL_AIR);

	chunk = chunk_at (self, x, y, z, c, l);
	if (chunk == NULL)
	{
		if (id == LRG_VOXEL_AIR || !lrg_voxel_chunk_coord_is_valid (c[0], c[1], c[2]))
			return LRG_VOXEL_AIR;
		chunk = lrg_voxel_world_ensure_chunk (self, c[0], c[1], c[2]);
	}
	old = lrg_voxel_chunk_set (chunk, (guint) l[0], (guint) l[1], (guint) l[2], id);
	if (old == id)
		return old;

	self->edit_count++;
	set_add (self->modified, lrg_voxel_chunk_key (c[0], c[1], c[2]));
	if (g_signal_has_handler_pending (self, signals[SIGNAL_VOXEL_CHANGED], 0, TRUE))
		g_signal_emit (self, signals[SIGNAL_VOXEL_CHANGED], 0, x, y, z, (guint) old, (guint) id);
	notify_cell (self, c[0], c[1], c[2], l[0], l[1], l[2]);
	return old;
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
	}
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
