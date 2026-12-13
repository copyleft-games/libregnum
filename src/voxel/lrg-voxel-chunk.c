/* lrg-voxel-chunk.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Palette-compressed 32^3 voxel storage. The layout:
 *
 *   palette[]  the distinct ids (an entry whose count fell to 0 is a free
 *              slot until reused or compacted away)
 *   counts[]   how many voxels use each palette entry
 *   words[]    the per-voxel palette indices, `bits` wide, packed
 *              little-end first into 64-bit words; bits is a power of
 *              two so no index straddles two words
 *
 * bits == 0 is the uniform form: palette[0] is the only id and no words
 * are stored. A chunk that becomes uniform through writes drops its
 * words at once, so streaming worlds of air and stone stay tiny.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <string.h>

#include "lrg-voxel-chunk.h"
#include "lrg-voxel-private.h"
#include "../lrg-log.h"

/* palettes longer than this get a hash table from id to entry */
#define LOOKUP_MIN        (24)
/* serialized format */
#define CHUNK_MAGIC       "LVCK"
#define CHUNK_VERSION     (1)
#define CHUNK_FLAG_DENSITY (1u << 0)
#define CHUNK_FLAG_LIGHT   (1u << 1)
/* FNV-1a 64 parameters */
#define FNV_OFFSET        (G_GUINT64_CONSTANT (0xcbf29ce484222325))
#define FNV_PRIME         (G_GUINT64_CONSTANT (0x100000001b3))

struct _LrgVoxelChunk
{
	GObject     parent_instance;

	guint       bits;
	guint16    *palette;
	guint32    *counts;
	guint       palette_len;
	guint       palette_cap;
	guint64    *words;
	GHashTable *lookup;

	guint8     *density;
	guint8     *light;

	guint64     revision;
	guint       non_air;
};

G_DEFINE_FINAL_TYPE (LrgVoxelChunk, lrg_voxel_chunk, G_TYPE_OBJECT)

/* ==========================================================================
 * Index packing
 * ========================================================================== */

/* words_for_bits:
 * The number of 64-bit words that hold 32768 indices of @bits each. */
static guint
words_for_bits (guint bits)
{
	return (LRG_VOXEL_CHUNK_VOLUME / 64) * bits;
}

/* bits_for_count:
 * The narrowest supported index width for a palette of @count entries. */
guint
lrg_voxel_bits_for_count (guint count)
{
	if (count <= 1)
		return 0;
	if (count <= 2)
		return 1;
	if (count <= 4)
		return 2;
	if (count <= 16)
		return 4;
	if (count <= 256)
		return 8;
	return 16;
}

/* read_index:
 * The palette index of dense voxel @i. */
static inline guint
read_index (const LrgVoxelChunk *self,
            guint                i)
{
	guint bitpos;

	if (self->bits == 0)
		return 0;
	bitpos = i * self->bits;
	return (guint) ((self->words[bitpos >> 6] >> (bitpos & 63)) &
	                ((((guint64) 1) << self->bits) - 1));
}

/* write_index:
 * Stores palette index @value for dense voxel @i (bits > 0). */
static inline void
write_index (LrgVoxelChunk *self,
             guint          i,
             guint          value)
{
	guint   bitpos;
	guint64 mask;
	guint64 *word;

	bitpos = i * self->bits;
	mask = ((((guint64) 1) << self->bits) - 1) << (bitpos & 63);
	word = &self->words[bitpos >> 6];
	*word = (*word & ~mask) | ((((guint64) value) << (bitpos & 63)) & mask);
}

/* pack_indices:
 * Packs 32768 dense palette indices into @words (@bits wide, > 0). */
static void
pack_indices (guint64       *words,
              guint          bits,
              const guint16 *indices)
{
	guint per_word;
	guint w;
	guint n_words;

	per_word = 64 / bits;
	n_words = words_for_bits (bits);
	for (w = 0; w < n_words; w++)
	{
		guint64 word = 0;
		guint   k;

		for (k = 0; k < per_word; k++)
			word |= ((guint64) indices[w * per_word + k]) << (k * bits);
		words[w] = word;
	}
}

/* unpack_indices:
 * Inverse of pack_indices(). */
static void
unpack_indices (const guint64 *words,
                guint          bits,
                guint16       *indices)
{
	guint   per_word;
	guint   w;
	guint   n_words;
	guint64 mask;

	per_word = 64 / bits;
	n_words = words_for_bits (bits);
	mask = (((guint64) 1) << bits) - 1;
	for (w = 0; w < n_words; w++)
	{
		guint64 word = words[w];
		guint   k;

		for (k = 0; k < per_word; k++)
		{
			indices[w * per_word + k] = (guint16) (word & mask);
			word = (bits == 64) ? 0 : (word >> bits);
		}
	}
}

/* ==========================================================================
 * Palette bookkeeping
 * ========================================================================== */

/* palette_reserve:
 * Makes room for at least @cap entries. */
static void
palette_reserve (LrgVoxelChunk *self,
                 guint          cap)
{
	if (cap <= self->palette_cap)
		return;
	cap = MAX (cap, self->palette_cap * 2);
	cap = MAX (cap, 4);
	self->palette = g_renew (guint16, self->palette, cap);
	self->counts = g_renew (guint32, self->counts, cap);
	self->palette_cap = cap;
}

/* lookup_rebuild:
 * (Re)builds the id -> entry hash from the live entries. */
static void
lookup_rebuild (LrgVoxelChunk *self)
{
	guint i;

	g_clear_pointer (&self->lookup, g_hash_table_unref);
	if (self->palette_len <= LOOKUP_MIN)
		return;
	self->lookup = g_hash_table_new (g_direct_hash, g_direct_equal);
	for (i = 0; i < self->palette_len; i++)
	{
		if (self->counts[i] > 0)
			g_hash_table_insert (self->lookup,
			                     GUINT_TO_POINTER ((guint) self->palette[i] + 1),
			                     GUINT_TO_POINTER (i + 1));
	}
}

/* palette_find:
 * The live entry holding @id, or -1. */
static gint
palette_find (LrgVoxelChunk *self,
              guint16        id)
{
	guint i;

	if (self->lookup != NULL)
	{
		gpointer v;

		v = g_hash_table_lookup (self->lookup, GUINT_TO_POINTER ((guint) id + 1));
		return (v == NULL) ? -1 : (gint) (GPOINTER_TO_UINT (v) - 1);
	}
	for (i = 0; i < self->palette_len; i++)
	{
		if (self->palette[i] == id && self->counts[i] > 0)
			return (gint) i;
	}
	return -1;
}

/* set_bits:
 * Re-packs the indices at width @new_bits (> 0, >= the current width
 * or a width that still fits every index). */
static void
set_bits (LrgVoxelChunk *self,
          guint          new_bits)
{
	guint16 *dense;

	if (new_bits == self->bits)
		return;
	dense = g_new0 (guint16, LRG_VOXEL_CHUNK_VOLUME);
	if (self->bits > 0)
		unpack_indices (self->words, self->bits, dense);
	g_free (self->words);
	self->words = g_new0 (guint64, words_for_bits (new_bits));
	pack_indices (self->words, new_bits, dense);
	self->bits = new_bits;
	g_free (dense);
}

/* palette_alloc:
 * Gives @id an entry (a free slot or a new one), widening the indices
 * when the entry does not fit. The count starts at 0. */
static guint
palette_alloc (LrgVoxelChunk *self,
               guint16        id)
{
	guint i;
	guint slot;

	slot = self->palette_len;
	for (i = 0; i < self->palette_len; i++)
	{
		if (self->counts[i] == 0)
		{
			slot = i;
			break;
		}
	}
	if (slot == self->palette_len)
	{
		palette_reserve (self, self->palette_len + 1);
		self->palette_len++;
	}
	self->palette[slot] = id;
	self->counts[slot] = 0;

	/* widen when the new entry does not fit the index width */
	if (slot + 1 > (1u << self->bits) || self->bits == 0)
		set_bits (self, lrg_voxel_bits_for_count (MAX (slot + 1, 2)));

	if (self->lookup != NULL)
		g_hash_table_insert (self->lookup, GUINT_TO_POINTER ((guint) id + 1),
		                     GUINT_TO_POINTER (slot + 1));
	else if (self->palette_len > LOOKUP_MIN)
		lookup_rebuild (self);
	return slot;
}

/* make_uniform:
 * Switches to the uniform form holding @id. */
static void
make_uniform (LrgVoxelChunk *self,
              guint16        id)
{
	g_clear_pointer (&self->words, g_free);
	g_clear_pointer (&self->lookup, g_hash_table_unref);
	self->bits = 0;
	palette_reserve (self, 1);
	self->palette_len = 1;
	self->palette[0] = id;
	self->counts[0] = LRG_VOXEL_CHUNK_VOLUME;
	self->non_air = (id == LRG_VOXEL_AIR) ? 0 : LRG_VOXEL_CHUNK_VOLUME;
}

/* rebuild_from_dense:
 * Replaces the content with @ids, building the smallest palette in
 * first-occurrence order. */
static void
rebuild_from_dense (LrgVoxelChunk *self,
                    const guint16 *ids)
{
	g_autofree guint32 *map = NULL;
	g_autofree guint16 *indices = NULL;
	guint16 *palette;
	guint32 *counts;
	guint    len;
	guint    i;
	guint    non_air;

	/* first-occurrence palette; map[id] = entry + 1 */
	map = g_new0 (guint32, LRG_VOXEL_MAX_ID + 1);
	indices = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	palette = g_new (guint16, 16);
	counts = g_new0 (guint32, 16);
	len = 0;
	non_air = 0;
	for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
	{
		guint16 id = ids[i];

		if (map[id] == 0)
		{
			if ((len & (len - 1)) == 0 && len >= 16)
			{
				palette = g_renew (guint16, palette, len * 2);
				counts = g_renew (guint32, counts, len * 2);
			}
			palette[len] = id;
			counts[len] = 0;
			len++;
			map[id] = len;
		}
		indices[i] = (guint16) (map[id] - 1);
		counts[map[id] - 1]++;
		if (id != LRG_VOXEL_AIR)
			non_air++;
	}

	g_free (self->palette);
	g_free (self->counts);
	g_clear_pointer (&self->words, g_free);
	self->palette = palette;
	self->counts = counts;
	self->palette_len = len;
	self->palette_cap = MAX (len, 16);
	if (self->palette_cap > len)
	{
		self->palette = g_renew (guint16, self->palette, self->palette_cap);
		self->counts = g_renew (guint32, self->counts, self->palette_cap);
	}
	self->bits = lrg_voxel_bits_for_count (len);
	if (self->bits > 0)
	{
		self->words = g_new (guint64, words_for_bits (self->bits));
		pack_indices (self->words, self->bits, indices);
	}
	self->non_air = non_air;
	lookup_rebuild (self);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_voxel_chunk_finalize (GObject *object)
{
	LrgVoxelChunk *self = LRG_VOXEL_CHUNK (object);

	g_free (self->palette);
	g_free (self->counts);
	g_free (self->words);
	g_clear_pointer (&self->lookup, g_hash_table_unref);
	g_free (self->density);
	g_free (self->light);

	G_OBJECT_CLASS (lrg_voxel_chunk_parent_class)->finalize (object);
}

static void
lrg_voxel_chunk_class_init (LrgVoxelChunkClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = lrg_voxel_chunk_finalize;
}

static void
lrg_voxel_chunk_init (LrgVoxelChunk *self)
{
	make_uniform (self, LRG_VOXEL_AIR);
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

guint
lrg_voxel_chunk_index (guint x,
                       guint y,
                       guint z)
{
	return x + LRG_VOXEL_CHUNK_SIZE * (y + LRG_VOXEL_CHUNK_SIZE * z);
}

LrgVoxelChunk *
lrg_voxel_chunk_new (void)
{
	return g_object_new (LRG_TYPE_VOXEL_CHUNK, NULL);
}

LrgVoxelChunk *
lrg_voxel_chunk_new_uniform (guint16 id)
{
	LrgVoxelChunk *self;

	self = lrg_voxel_chunk_new ();
	make_uniform (self, id);
	return self;
}

LrgVoxelChunk *
lrg_voxel_chunk_copy (LrgVoxelChunk *self)
{
	LrgVoxelChunk *copy;

	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), NULL);

	copy = lrg_voxel_chunk_new ();
	g_free (copy->palette);
	g_free (copy->counts);
	copy->bits = self->bits;
	copy->palette_len = self->palette_len;
	copy->palette_cap = MAX (self->palette_len, 1);
	copy->palette = g_memdup2 (self->palette, sizeof (guint16) * copy->palette_cap);
	copy->counts = g_memdup2 (self->counts, sizeof (guint32) * copy->palette_cap);
	if (self->words != NULL)
		copy->words = g_memdup2 (self->words, sizeof (guint64) * words_for_bits (self->bits));
	if (self->density != NULL)
		copy->density = g_memdup2 (self->density, LRG_VOXEL_CHUNK_VOLUME);
	if (self->light != NULL)
		copy->light = g_memdup2 (self->light, LRG_VOXEL_CHUNK_VOLUME);
	copy->non_air = self->non_air;
	lookup_rebuild (copy);
	return copy;
}

guint16
lrg_voxel_chunk_get (LrgVoxelChunk *self,
                     guint          x,
                     guint          y,
                     guint          z)
{
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), LRG_VOXEL_AIR);

	if (x >= LRG_VOXEL_CHUNK_SIZE || y >= LRG_VOXEL_CHUNK_SIZE || z >= LRG_VOXEL_CHUNK_SIZE)
		return LRG_VOXEL_AIR;
	return self->palette[read_index (self, lrg_voxel_chunk_index (x, y, z))];
}

guint16
lrg_voxel_chunk_set (LrgVoxelChunk *self,
                     guint          x,
                     guint          y,
                     guint          z,
                     guint16        id)
{
	guint   i;
	guint   old_entry;
	guint16 old;
	gint    entry;

	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), LRG_VOXEL_AIR);

	if (x >= LRG_VOXEL_CHUNK_SIZE || y >= LRG_VOXEL_CHUNK_SIZE || z >= LRG_VOXEL_CHUNK_SIZE)
		return LRG_VOXEL_AIR;

	i = lrg_voxel_chunk_index (x, y, z);
	old_entry = read_index (self, i);
	old = self->palette[old_entry];
	if (old == id)
		return old;

	/* find or allocate the new id's entry (may widen the indices) */
	entry = palette_find (self, id);
	if (entry < 0)
		entry = (gint) palette_alloc (self, id);

	write_index (self, i, (guint) entry);
	self->counts[old_entry]--;
	if (self->counts[old_entry] == 0 && self->lookup != NULL)
		g_hash_table_remove (self->lookup, GUINT_TO_POINTER ((guint) old + 1));
	self->counts[entry]++;
	if (old == LRG_VOXEL_AIR)
		self->non_air++;
	if (id == LRG_VOXEL_AIR)
		self->non_air--;
	self->revision++;

	/* the last write made every voxel the same: drop the indices */
	if (self->counts[entry] == LRG_VOXEL_CHUNK_VOLUME)
		make_uniform (self, id);
	return old;
}

void
lrg_voxel_chunk_fill (LrgVoxelChunk *self,
                      guint16        id)
{
	g_return_if_fail (LRG_IS_VOXEL_CHUNK (self));

	make_uniform (self, id);
	self->revision++;
}

void
lrg_voxel_chunk_copy_ids (LrgVoxelChunk *self,
                          guint16       *out_ids)
{
	g_autofree guint16 *indices = NULL;
	guint i;

	g_return_if_fail (LRG_IS_VOXEL_CHUNK (self));
	g_return_if_fail (out_ids != NULL);

	if (self->bits == 0)
	{
		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
			out_ids[i] = self->palette[0];
		return;
	}
	/* unpack straight into the output, then map entries to ids */
	unpack_indices (self->words, self->bits, out_ids);
	for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
		out_ids[i] = self->palette[out_ids[i]];
}

void
lrg_voxel_chunk_set_ids (LrgVoxelChunk *self,
                         const guint16 *ids)
{
	g_return_if_fail (LRG_IS_VOXEL_CHUNK (self));
	g_return_if_fail (ids != NULL);

	rebuild_from_dense (self, ids);
	if (self->palette_len == 1)
		make_uniform (self, self->palette[0]);
	self->revision++;
}

void
lrg_voxel_chunk_compact (LrgVoxelChunk *self)
{
	g_autofree guint16 *ids = NULL;

	g_return_if_fail (LRG_IS_VOXEL_CHUNK (self));

	if (self->bits == 0)
		return;
	ids = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	lrg_voxel_chunk_copy_ids (self, ids);
	rebuild_from_dense (self, ids);
	if (self->palette_len == 1)
		make_uniform (self, self->palette[0]);
}

gboolean
lrg_voxel_chunk_is_uniform (LrgVoxelChunk *self,
                            guint16       *out_id)
{
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), FALSE);

	if (self->bits != 0)
		return FALSE;
	if (out_id != NULL)
		*out_id = self->palette[0];
	return TRUE;
}

gboolean
lrg_voxel_chunk_is_empty (LrgVoxelChunk *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), TRUE);

	return self->non_air == 0;
}

guint
lrg_voxel_chunk_count_non_air (LrgVoxelChunk *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), 0);

	return self->non_air;
}

guint
lrg_voxel_chunk_count_id (LrgVoxelChunk *self,
                          guint16        id)
{
	gint entry;

	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), 0);

	entry = palette_find (self, id);
	return (entry < 0) ? 0 : self->counts[entry];
}

guint
lrg_voxel_chunk_get_bits_per_voxel (LrgVoxelChunk *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), 0);

	return self->bits;
}

guint
lrg_voxel_chunk_get_palette_size (LrgVoxelChunk *self)
{
	guint i;
	guint n;

	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), 0);

	n = 0;
	for (i = 0; i < self->palette_len; i++)
	{
		if (self->counts[i] > 0)
			n++;
	}
	return n;
}

gsize
lrg_voxel_chunk_get_memory_size (LrgVoxelChunk *self)
{
	gsize size;

	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), 0);

	size = sizeof (LrgVoxelChunk);
	size += self->palette_cap * (sizeof (guint16) + sizeof (guint32));
	if (self->words != NULL)
		size += sizeof (guint64) * words_for_bits (self->bits);
	if (self->density != NULL)
		size += LRG_VOXEL_CHUNK_VOLUME;
	if (self->light != NULL)
		size += LRG_VOXEL_CHUNK_VOLUME;
	return size;
}

guint64
lrg_voxel_chunk_get_revision (LrgVoxelChunk *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), 0);

	return self->revision;
}

/* ==========================================================================
 * Density and light
 * ========================================================================== */

gboolean
lrg_voxel_chunk_has_density (LrgVoxelChunk *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), FALSE);

	return self->density != NULL;
}

guint8
lrg_voxel_chunk_get_density (LrgVoxelChunk *self,
                             guint          x,
                             guint          y,
                             guint          z)
{
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), 0);

	if (x >= LRG_VOXEL_CHUNK_SIZE || y >= LRG_VOXEL_CHUNK_SIZE || z >= LRG_VOXEL_CHUNK_SIZE)
		return 0;
	if (self->density != NULL)
		return self->density[lrg_voxel_chunk_index (x, y, z)];
	return (lrg_voxel_chunk_get (self, x, y, z) != LRG_VOXEL_AIR) ? 255 : 0;
}

/* ensure_density:
 * Allocates the density channel, initialised from the ids. */
static void
ensure_density (LrgVoxelChunk *self)
{
	g_autofree guint16 *ids = NULL;
	guint i;

	if (self->density != NULL)
		return;
	ids = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	lrg_voxel_chunk_copy_ids (self, ids);
	self->density = g_new (guint8, LRG_VOXEL_CHUNK_VOLUME);
	for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
		self->density[i] = (ids[i] != LRG_VOXEL_AIR) ? 255 : 0;
}

void
lrg_voxel_chunk_set_density (LrgVoxelChunk *self,
                             guint          x,
                             guint          y,
                             guint          z,
                             guint8         density)
{
	guint i;

	g_return_if_fail (LRG_IS_VOXEL_CHUNK (self));

	if (x >= LRG_VOXEL_CHUNK_SIZE || y >= LRG_VOXEL_CHUNK_SIZE || z >= LRG_VOXEL_CHUNK_SIZE)
		return;
	ensure_density (self);
	i = lrg_voxel_chunk_index (x, y, z);
	if (self->density[i] == density)
		return;
	self->density[i] = density;
	self->revision++;
}

void
lrg_voxel_chunk_drop_density (LrgVoxelChunk *self)
{
	g_return_if_fail (LRG_IS_VOXEL_CHUNK (self));

	if (self->density == NULL)
		return;
	g_clear_pointer (&self->density, g_free);
	self->revision++;
}

/* lrg_voxel_chunk_get_density_data:
 * Internal: the density channel (allocated on demand) for bulk writers. */
guint8 *
lrg_voxel_chunk_get_density_data (LrgVoxelChunk *self)
{
	ensure_density (self);
	self->revision++;
	return self->density;
}

/* lrg_voxel_chunk_peek_density_data:
 * Internal: the density channel or NULL, without allocating. */
const guint8 *
lrg_voxel_chunk_peek_density_data (LrgVoxelChunk *self)
{
	return self->density;
}

gboolean
lrg_voxel_chunk_has_light (LrgVoxelChunk *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), FALSE);

	return self->light != NULL;
}

guint8
lrg_voxel_chunk_get_light (LrgVoxelChunk *self,
                           guint          x,
                           guint          y,
                           guint          z)
{
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), 0);

	if (self->light == NULL ||
	    x >= LRG_VOXEL_CHUNK_SIZE || y >= LRG_VOXEL_CHUNK_SIZE || z >= LRG_VOXEL_CHUNK_SIZE)
		return 0;
	return self->light[lrg_voxel_chunk_index (x, y, z)];
}

void
lrg_voxel_chunk_set_light (LrgVoxelChunk *self,
                           guint          x,
                           guint          y,
                           guint          z,
                           guint8         light)
{
	g_return_if_fail (LRG_IS_VOXEL_CHUNK (self));

	if (x >= LRG_VOXEL_CHUNK_SIZE || y >= LRG_VOXEL_CHUNK_SIZE || z >= LRG_VOXEL_CHUNK_SIZE)
		return;
	if (self->light == NULL)
		self->light = g_new0 (guint8, LRG_VOXEL_CHUNK_VOLUME);
	self->light[lrg_voxel_chunk_index (x, y, z)] = light;
}

guint8 *
lrg_voxel_chunk_get_light_data (LrgVoxelChunk *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), NULL);

	if (self->light == NULL)
		self->light = g_new0 (guint8, LRG_VOXEL_CHUNK_VOLUME);
	return self->light;
}

void
lrg_voxel_chunk_drop_light (LrgVoxelChunk *self)
{
	g_return_if_fail (LRG_IS_VOXEL_CHUNK (self));

	g_clear_pointer (&self->light, g_free);
}

/* ==========================================================================
 * Hashing and comparison
 * ========================================================================== */

guint64
lrg_voxel_chunk_checksum (LrgVoxelChunk *self)
{
	g_autofree guint16 *ids = NULL;
	guint64 h;
	guint   i;

	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), 0);

	ids = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	lrg_voxel_chunk_copy_ids (self, ids);

	/* ids as little-endian byte pairs, so the hash is platform neutral */
	h = FNV_OFFSET;
	for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
	{
		h = (h ^ (guint64) (ids[i] & 0xff)) * FNV_PRIME;
		h = (h ^ (guint64) (ids[i] >> 8)) * FNV_PRIME;
	}
	if (self->density != NULL)
	{
		h = (h ^ 0x44u) * FNV_PRIME;
		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
			h = (h ^ (guint64) self->density[i]) * FNV_PRIME;
	}
	return h;
}

gboolean
lrg_voxel_chunk_equal (LrgVoxelChunk *a,
                       LrgVoxelChunk *b)
{
	g_autofree guint16 *ia = NULL;
	g_autofree guint16 *ib = NULL;
	guint x;
	guint y;
	guint z;

	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (a), FALSE);
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (b), FALSE);

	if (a == b)
		return TRUE;
	if (a->non_air != b->non_air)
		return FALSE;
	ia = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	ib = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	lrg_voxel_chunk_copy_ids (a, ia);
	lrg_voxel_chunk_copy_ids (b, ib);
	if (memcmp (ia, ib, sizeof (guint16) * LRG_VOXEL_CHUNK_VOLUME) != 0)
		return FALSE;
	if (a->density == NULL && b->density == NULL)
		return TRUE;
	for (z = 0; z < LRG_VOXEL_CHUNK_SIZE; z++)
		for (y = 0; y < LRG_VOXEL_CHUNK_SIZE; y++)
			for (x = 0; x < LRG_VOXEL_CHUNK_SIZE; x++)
				if (lrg_voxel_chunk_get_density (a, x, y, z) !=
				    lrg_voxel_chunk_get_density (b, x, y, z))
					return FALSE;
	return TRUE;
}

/* ==========================================================================
 * Serialization
 * ========================================================================== */

GBytes *
lrg_voxel_chunk_to_bytes (LrgVoxelChunk *self,
                          gboolean       include_light)
{
	g_autofree guint16 *ids = NULL;
	g_autofree guint32 *map = NULL;
	g_autofree guint16 *indices = NULL;
	g_autofree guint16 *palette = NULL;
	GByteArray *out;
	guint8      header[8];
	guint32     count_le;
	guint       len;
	guint       bits;
	guint       i;
	guint8      bits_field[4];

	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), NULL);

	/* compact first-occurrence palette, independent of the live layout */
	ids = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	lrg_voxel_chunk_copy_ids (self, ids);
	map = g_new0 (guint32, LRG_VOXEL_MAX_ID + 1);
	indices = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	palette = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	len = 0;
	for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
	{
		if (map[ids[i]] == 0)
		{
			palette[len] = ids[i];
			len++;
			map[ids[i]] = len;
		}
		indices[i] = (guint16) (map[ids[i]] - 1);
	}
	bits = lrg_voxel_bits_for_count (len);

	out = g_byte_array_new ();

	/* header: magic, version, flags, reserved */
	memcpy (header, CHUNK_MAGIC, 4);
	header[4] = CHUNK_VERSION;
	header[5] = (guint8) (((self->density != NULL) ? CHUNK_FLAG_DENSITY : 0) |
	                      ((include_light && self->light != NULL) ? CHUNK_FLAG_LIGHT : 0));
	header[6] = 0;
	header[7] = 0;
	g_byte_array_append (out, header, sizeof (header));

	/* palette */
	count_le = GUINT32_TO_LE (len);
	g_byte_array_append (out, (const guint8 *) &count_le, 4);
	for (i = 0; i < len; i++)
	{
		guint16 v = GUINT16_TO_LE (palette[i]);

		g_byte_array_append (out, (const guint8 *) &v, 2);
	}

	/* index width and packed indices */
	bits_field[0] = (guint8) bits;
	bits_field[1] = 0;
	bits_field[2] = 0;
	bits_field[3] = 0;
	g_byte_array_append (out, bits_field, 4);
	if (bits > 0)
	{
		g_autofree guint64 *words = g_new0 (guint64, words_for_bits (bits));

		pack_indices (words, bits, indices);
		for (i = 0; i < words_for_bits (bits); i++)
		{
			guint64 v = GUINT64_TO_LE (words[i]);

			g_byte_array_append (out, (const guint8 *) &v, 8);
		}
	}

	/* channels */
	if (self->density != NULL)
		g_byte_array_append (out, self->density, LRG_VOXEL_CHUNK_VOLUME);
	if (include_light && self->light != NULL)
		g_byte_array_append (out, self->light, LRG_VOXEL_CHUNK_VOLUME);

	return g_byte_array_free_to_bytes (out);
}

/* corrupt:
 * Sets an LRG_VOXEL_ERROR_CORRUPT error and returns NULL. */
static gpointer
corrupt (GError      **error,
         const gchar  *what)
{
	g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT,
	             "Voxel chunk data is corrupt: %s", what);
	return NULL;
}

LrgVoxelChunk *
lrg_voxel_chunk_new_from_bytes (GBytes  *bytes,
                                GError **error)
{
	g_autoptr(LrgVoxelChunk) self = NULL;
	g_autofree guint16 *palette = NULL;
	g_autofree guint16 *indices = NULL;
	g_autofree guint16 *ids = NULL;
	const guint8 *data;
	gsize         size;
	gsize         pos;
	guint8        flags;
	guint32       count;
	guint         bits;
	gsize         need;
	guint         i;

	g_return_val_if_fail (bytes != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	data = g_bytes_get_data (bytes, &size);

	/* header */
	if (size < 8 || memcmp (data, CHUNK_MAGIC, 4) != 0)
		return corrupt (error, "bad magic");
	if (data[4] != CHUNK_VERSION)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_VERSION,
		             "Unsupported voxel chunk version %u (expected %u)",
		             (guint) data[4], (guint) CHUNK_VERSION);
		return NULL;
	}
	flags = data[5];
	if ((flags & ~(CHUNK_FLAG_DENSITY | CHUNK_FLAG_LIGHT)) != 0 || data[6] != 0 || data[7] != 0)
		return corrupt (error, "unknown flags");
	pos = 8;

	/* palette */
	if (size - pos < 4)
		return corrupt (error, "truncated palette count");
	memcpy (&count, data + pos, 4);
	count = GUINT32_FROM_LE (count);
	pos += 4;
	if (count == 0 || count > LRG_VOXEL_CHUNK_VOLUME)
		return corrupt (error, "palette size out of range");
	if (size - pos < (gsize) count * 2)
		return corrupt (error, "truncated palette");
	palette = g_new (guint16, count);
	{
		g_autofree guint8 *seen = g_new0 (guint8, LRG_VOXEL_MAX_ID + 1);

		for (i = 0; i < count; i++)
		{
			guint16 v;

			memcpy (&v, data + pos + (gsize) i * 2, 2);
			palette[i] = GUINT16_FROM_LE (v);
			if (seen[palette[i]])
				return corrupt (error, "duplicate palette id");
			seen[palette[i]] = 1;
		}
	}
	pos += (gsize) count * 2;

	/* index width */
	if (size - pos < 4)
		return corrupt (error, "truncated index width");
	bits = data[pos];
	if (data[pos + 1] != 0 || data[pos + 2] != 0 || data[pos + 3] != 0)
		return corrupt (error, "bad index width padding");
	pos += 4;
	if (bits != lrg_voxel_bits_for_count (count))
		return corrupt (error, "index width does not match the palette");

	/* exact length */
	need = (gsize) words_for_bits (bits) * 8;
	if (flags & CHUNK_FLAG_DENSITY)
		need += LRG_VOXEL_CHUNK_VOLUME;
	if (flags & CHUNK_FLAG_LIGHT)
		need += LRG_VOXEL_CHUNK_VOLUME;
	if (size - pos != need)
		return corrupt (error, "length does not match the header");

	/* indices to dense ids */
	ids = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	if (bits == 0)
	{
		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
			ids[i] = palette[0];
	}
	else
	{
		g_autofree guint64 *words = g_new (guint64, words_for_bits (bits));

		for (i = 0; i < words_for_bits (bits); i++)
		{
			guint64 v;

			memcpy (&v, data + pos + (gsize) i * 8, 8);
			words[i] = GUINT64_FROM_LE (v);
		}
		pos += (gsize) words_for_bits (bits) * 8;
		indices = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
		unpack_indices (words, bits, indices);
		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
		{
			if (indices[i] >= count)
				return corrupt (error, "index outside the palette");
			ids[i] = palette[indices[i]];
		}
	}

	self = lrg_voxel_chunk_new ();
	rebuild_from_dense (self, ids);
	if (self->palette_len == 1)
		make_uniform (self, self->palette[0]);

	if (flags & CHUNK_FLAG_DENSITY)
	{
		self->density = g_memdup2 (data + pos, LRG_VOXEL_CHUNK_VOLUME);
		pos += LRG_VOXEL_CHUNK_VOLUME;
	}
	if (flags & CHUNK_FLAG_LIGHT)
		self->light = g_memdup2 (data + pos, LRG_VOXEL_CHUNK_VOLUME);

	self->revision = 0;
	return g_steal_pointer (&self);
}
