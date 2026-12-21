/* lrg-voxel-chunk.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Palette-compressed 32^3 voxel storage. A chunk holds one or two
 * palette-compressed layers of guint16 values: the ids (always) and the
 * per-voxel block state (only while some voxel has a state other than
 * 0). A layer is:
 *
 *   palette[]  the distinct values (an entry whose count fell to 0 is a
 *              free slot until reused or compacted away)
 *   counts[]   how many voxels use each palette entry
 *   words[]    the per-voxel palette indices, `bits` wide, packed
 *              little-end first into 64-bit words; bits is a power of
 *              two so no index straddles two words
 *
 * bits == 0 is the uniform form: palette[0] is the only value and no
 * words are stored. A layer that becomes uniform through writes drops
 * its words at once, so streaming worlds of air and stone stay tiny. The
 * state layer goes further: once every state is 0 again it is freed, so
 * a chunk without state costs one NULL pointer.
 *
 * States are low-cardinality in practice (lit/unlit, four facings, a
 * door's open bit), so the same palette scheme stores a chunk with a few
 * furnaces in 1 or 2 bits per voxel (4-8 KiB) instead of the 64 KiB of
 * a dense guint16 array, and uniform state (a whole chunk of logs on one
 * axis) in a few bytes.
 *
 * Invariant: an air voxel always has state 0. Writing air clears the
 * state; setting a state on air is ignored. "Empty" therefore keeps
 * meaning "nothing to store, draw or save" for the whole module.
 *
 * Waterlogged cells (0.32): a box block (a fence post, a slab) may share
 * its cell with a fluid. The voxel stays the box block, so the fluid's
 * id and state live in a sparse side store: an array of (index, id,
 * state) sorted by index, NULL when empty (most chunks), so a chunk
 * without waterlogged cells costs one pointer and keeps its old bytes
 * and checksum. Changing a voxel's id drops its fluid (the world puts
 * it back when the new block may hold it); air never holds one.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <string.h>

#include "lrg-voxel-chunk.h"
#include "lrg-voxel-private.h"
#include "../lrg-log.h"

/* palettes longer than this get a hash table from value to entry */
#define LOOKUP_MIN        (24)
/* serialized format: version 2 adds the state section; a chunk without
 * state is still written as version 1, byte for byte as before */
#define CHUNK_MAGIC       "LVCK"
#define CHUNK_VERSION_1   (1)
#define CHUNK_VERSION_2   (2)
/* version 3 (0.32) adds the fluid section of waterlogged cells; chunks
 * without one keep writing version 1 or 2 */
#define CHUNK_VERSION     (3)
#define CHUNK_FLAG_DENSITY (1u << 0)
#define CHUNK_FLAG_LIGHT   (1u << 1)
#define CHUNK_FLAG_STATE   (1u << 2)
#define CHUNK_FLAG_FLUID   (1u << 3)
/* bytes of one waterlogged cell in the fluid section: index, id, state */
#define FLUID_RECORD      (6)
/* FNV-1a 64 parameters */
#define FNV_OFFSET        (G_GUINT64_CONSTANT (0xcbf29ce484222325))
#define FNV_PRIME         (G_GUINT64_CONSTANT (0x100000001b3))

/* Layer:
 * One palette-compressed array of 32768 guint16 values. */
typedef struct
{
	guint       bits;
	guint16    *palette;
	guint32    *counts;
	guint       palette_len;
	guint       palette_cap;
	guint64    *words;
	GHashTable *lookup;
} Layer;

/* ChunkFluid:
 * The fluid of one waterlogged cell (0.32). */
typedef struct
{
	guint16 index;    /* lrg_voxel_chunk_index() of the cell */
	guint16 id;       /* the fluid block, never air */
	guint16 state;    /* its amount and flow */
} ChunkFluid;

struct _LrgVoxelChunk
{
	GObject     parent_instance;

	Layer       ids;
	Layer      *state;     /* NULL: every voxel has state 0 */
	GArray     *fluid;     /* ChunkFluid sorted by index, or NULL when none */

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
read_index (const Layer *l,
            guint        i)
{
	guint bitpos;

	if (l->bits == 0)
		return 0;
	bitpos = i * l->bits;
	return (guint) ((l->words[bitpos >> 6] >> (bitpos & 63)) &
	                ((((guint64) 1) << l->bits) - 1));
}

/* write_index:
 * Stores palette index @value for dense voxel @i (bits > 0). */
static inline void
write_index (Layer *l,
             guint  i,
             guint  value)
{
	guint    bitpos;
	guint64  mask;
	guint64 *word;

	bitpos = i * l->bits;
	mask = ((((guint64) 1) << l->bits) - 1) << (bitpos & 63);
	word = &l->words[bitpos >> 6];
	*word = (*word & ~mask) | ((((guint64) value) << (bitpos & 63)) & mask);
}

/* layer_read:
 * The value of dense voxel @i. */
static inline guint16
layer_read (const Layer *l,
            guint        i)
{
	return l->palette[read_index (l, i)];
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
 * Layer bookkeeping
 * ========================================================================== */

/* palette_reserve:
 * Makes room for at least @cap entries. */
static void
palette_reserve (Layer *l,
                 guint  cap)
{
	if (cap <= l->palette_cap)
		return;
	cap = MAX (cap, l->palette_cap * 2);
	cap = MAX (cap, 4);
	l->palette = g_renew (guint16, l->palette, cap);
	l->counts = g_renew (guint32, l->counts, cap);
	l->palette_cap = cap;
}

/* lookup_rebuild:
 * (Re)builds the value -> entry hash from the live entries. */
static void
lookup_rebuild (Layer *l)
{
	guint i;

	g_clear_pointer (&l->lookup, g_hash_table_unref);
	if (l->palette_len <= LOOKUP_MIN)
		return;
	l->lookup = g_hash_table_new (g_direct_hash, g_direct_equal);
	for (i = 0; i < l->palette_len; i++)
	{
		if (l->counts[i] > 0)
			g_hash_table_insert (l->lookup,
			                     GUINT_TO_POINTER ((guint) l->palette[i] + 1),
			                     GUINT_TO_POINTER (i + 1));
	}
}

/* palette_find:
 * The live entry holding @value, or -1. */
static gint
palette_find (Layer   *l,
              guint16  value)
{
	guint i;

	if (l->lookup != NULL)
	{
		gpointer v;

		v = g_hash_table_lookup (l->lookup, GUINT_TO_POINTER ((guint) value + 1));
		return (v == NULL) ? -1 : (gint) (GPOINTER_TO_UINT (v) - 1);
	}
	for (i = 0; i < l->palette_len; i++)
	{
		if (l->palette[i] == value && l->counts[i] > 0)
			return (gint) i;
	}
	return -1;
}

/* set_bits:
 * Re-packs the indices at width @new_bits (> 0, >= the current width
 * or a width that still fits every index). */
static void
set_bits (Layer *l,
          guint  new_bits)
{
	guint16 *dense;

	if (new_bits == l->bits)
		return;
	dense = g_new0 (guint16, LRG_VOXEL_CHUNK_VOLUME);
	if (l->bits > 0)
		unpack_indices (l->words, l->bits, dense);
	g_free (l->words);
	l->words = g_new0 (guint64, words_for_bits (new_bits));
	pack_indices (l->words, new_bits, dense);
	l->bits = new_bits;
	g_free (dense);
}

/* palette_alloc:
 * Gives @value an entry (a free slot or a new one), widening the
 * indices when the entry does not fit. The count starts at 0. */
static guint
palette_alloc (Layer   *l,
               guint16  value)
{
	guint i;
	guint slot;

	slot = l->palette_len;
	for (i = 0; i < l->palette_len; i++)
	{
		if (l->counts[i] == 0)
		{
			slot = i;
			break;
		}
	}
	if (slot == l->palette_len)
	{
		palette_reserve (l, l->palette_len + 1);
		l->palette_len++;
	}
	l->palette[slot] = value;
	l->counts[slot] = 0;

	/* widen when the new entry does not fit the index width */
	if (slot + 1 > (1u << l->bits) || l->bits == 0)
		set_bits (l, lrg_voxel_bits_for_count (MAX (slot + 1, 2)));

	if (l->lookup != NULL)
		g_hash_table_insert (l->lookup, GUINT_TO_POINTER ((guint) value + 1),
		                     GUINT_TO_POINTER (slot + 1));
	else if (l->palette_len > LOOKUP_MIN)
		lookup_rebuild (l);
	return slot;
}

/* layer_make_uniform:
 * Switches @l to the uniform form holding @value. */
static void
layer_make_uniform (Layer   *l,
                    guint16  value)
{
	g_clear_pointer (&l->words, g_free);
	g_clear_pointer (&l->lookup, g_hash_table_unref);
	l->bits = 0;
	palette_reserve (l, 1);
	l->palette_len = 1;
	l->palette[0] = value;
	l->counts[0] = LRG_VOXEL_CHUNK_VOLUME;
}

/* layer_is_uniform:
 * Whether every voxel of @l holds the same value (stored as the
 * uniform form), and which. */
static gboolean
layer_is_uniform (const Layer *l,
                  guint16     *out_value)
{
	if (l->bits != 0)
		return FALSE;
	if (out_value != NULL)
		*out_value = l->palette[0];
	return TRUE;
}

/* layer_set:
 * Writes @value at dense voxel @i, keeping counts and the palette in
 * step; collapses to the uniform form when the write made every voxel
 * equal. Returns the value that was there. */
static guint16
layer_set (Layer   *l,
           guint    i,
           guint16  value)
{
	guint   old_entry;
	guint16 old;
	gint    entry;

	old_entry = read_index (l, i);
	old = l->palette[old_entry];
	if (old == value)
		return old;

	/* find or allocate the new value's entry (may widen the indices) */
	entry = palette_find (l, value);
	if (entry < 0)
		entry = (gint) palette_alloc (l, value);

	write_index (l, i, (guint) entry);
	l->counts[old_entry]--;
	if (l->counts[old_entry] == 0 && l->lookup != NULL)
		g_hash_table_remove (l->lookup, GUINT_TO_POINTER ((guint) old + 1));
	l->counts[entry]++;

	/* the last write made every voxel the same: drop the indices */
	if (l->counts[entry] == LRG_VOXEL_CHUNK_VOLUME)
		layer_make_uniform (l, value);
	return old;
}

/* layer_rebuild:
 * Replaces the content of @l with @values, building the smallest
 * palette in first-occurrence order (the uniform form for one value).
 * Returns how many values are not 0. */
static guint
layer_rebuild (Layer         *l,
               const guint16 *values)
{
	g_autofree guint32 *map = NULL;
	g_autofree guint16 *indices = NULL;
	guint16 *palette;
	guint32 *counts;
	guint    len;
	guint    i;
	guint    non_zero;

	/* first-occurrence palette; map[value] = entry + 1 */
	map = g_new0 (guint32, LRG_VOXEL_MAX_ID + 1);
	indices = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	palette = g_new (guint16, 16);
	counts = g_new0 (guint32, 16);
	len = 0;
	non_zero = 0;
	for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
	{
		guint16 v = values[i];

		if (map[v] == 0)
		{
			if ((len & (len - 1)) == 0 && len >= 16)
			{
				palette = g_renew (guint16, palette, len * 2);
				counts = g_renew (guint32, counts, len * 2);
			}
			palette[len] = v;
			counts[len] = 0;
			len++;
			map[v] = len;
		}
		indices[i] = (guint16) (map[v] - 1);
		counts[map[v] - 1]++;
		if (v != 0)
			non_zero++;
	}

	g_free (l->palette);
	g_free (l->counts);
	g_clear_pointer (&l->words, g_free);
	l->palette = palette;
	l->counts = counts;
	l->palette_len = len;
	l->palette_cap = MAX (len, 16);
	if (l->palette_cap > len)
	{
		l->palette = g_renew (guint16, l->palette, l->palette_cap);
		l->counts = g_renew (guint32, l->counts, l->palette_cap);
	}
	l->bits = lrg_voxel_bits_for_count (len);
	if (l->bits > 0)
	{
		l->words = g_new (guint64, words_for_bits (l->bits));
		pack_indices (l->words, l->bits, indices);
	}
	lookup_rebuild (l);
	/* (palette may have moved in the g_renew() above: read it from @l) */
	if (len == 1)
		layer_make_uniform (l, l->palette[0]);
	return non_zero;
}

/* layer_copy_dense:
 * Unpacks every value of @l into @out (32768 entries). */
static void
layer_copy_dense (const Layer *l,
                  guint16     *out)
{
	guint i;

	if (l->bits == 0)
	{
		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
			out[i] = l->palette[0];
		return;
	}
	/* unpack straight into the output, then map entries to values */
	unpack_indices (l->words, l->bits, out);
	for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
		out[i] = l->palette[out[i]];
}

/* layer_clear:
 * Frees what @l owns (not @l itself). */
static void
layer_clear (Layer *l)
{
	g_clear_pointer (&l->palette, g_free);
	g_clear_pointer (&l->counts, g_free);
	g_clear_pointer (&l->words, g_free);
	g_clear_pointer (&l->lookup, g_hash_table_unref);
	l->palette_len = 0;
	l->palette_cap = 0;
	l->bits = 0;
}

/* layer_dup:
 * Deep-copies @src into the empty @dst. */
static void
layer_dup (Layer       *dst,
           const Layer *src)
{
	dst->bits = src->bits;
	dst->palette_len = src->palette_len;
	dst->palette_cap = MAX (src->palette_len, 1);
	dst->palette = g_memdup2 (src->palette, sizeof (guint16) * dst->palette_cap);
	dst->counts = g_memdup2 (src->counts, sizeof (guint32) * dst->palette_cap);
	dst->words = (src->words != NULL)
	             ? g_memdup2 (src->words, sizeof (guint64) * words_for_bits (src->bits))
	             : NULL;
	dst->lookup = NULL;
	lookup_rebuild (dst);
}

/* layer_memory:
 * Bytes @l holds on the heap. */
static gsize
layer_memory (const Layer *l)
{
	gsize size;

	size = l->palette_cap * (sizeof (guint16) + sizeof (guint32));
	if (l->words != NULL)
		size += sizeof (guint64) * words_for_bits (l->bits);
	return size;
}

/* layer_compact:
 * Rebuilds @l from its own content (smallest palette and width). */
static void
layer_compact (Layer *l)
{
	g_autofree guint16 *values = NULL;

	if (l->bits == 0)
		return;
	values = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	layer_copy_dense (l, values);
	layer_rebuild (l, values);
}

/* ==========================================================================
 * The state layer
 * ========================================================================== */

/* drop_state:
 * Frees the state layer (every state reads 0 again). */
static void
drop_state (LrgVoxelChunk *self)
{
	if (self->state == NULL)
		return;
	layer_clear (self->state);
	g_clear_pointer (&self->state, g_free);
}

/* ensure_state:
 * The state layer, created all-zero when missing. */
static Layer *
ensure_state (LrgVoxelChunk *self)
{
	if (self->state == NULL)
	{
		self->state = g_new0 (Layer, 1);
		layer_make_uniform (self->state, 0);
	}
	return self->state;
}

/* settle_state:
 * Frees the state layer once every state is 0: a chunk without state
 * must cost nothing, and has_state() must mean "some voxel has one". */
static void
settle_state (LrgVoxelChunk *self)
{
	guint16 v;

	if (self->state != NULL && layer_is_uniform (self->state, &v) && v == 0)
		drop_state (self);
}

/* replace_states:
 * Installs dense @states (may be %NULL for all zero), forcing state 0 on
 * air voxels (@ids, the chunk's current dense ids, or %NULL to read
 * them). Returns whether the stored states changed. */
static gboolean
replace_states (LrgVoxelChunk *self,
                const guint16 *states,
                const guint16 *ids)
{
	g_autofree guint16 *own_ids = NULL;
	g_autofree guint16 *clean = NULL;
	g_autofree guint16 *before = NULL;
	gboolean            any = FALSE;
	gboolean            changed;
	guint               i;

	if (states != NULL)
	{
		if (ids == NULL)
		{
			own_ids = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
			layer_copy_dense (&self->ids, own_ids);
			ids = own_ids;
		}
		clean = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
		{
			clean[i] = (ids[i] == LRG_VOXEL_AIR) ? 0 : states[i];
			if (clean[i] != 0)
				any = TRUE;
		}
	}

	/* what was there, to tell the caller whether anything moved */
	if (self->state == NULL)
		changed = any;
	else if (!any)
		changed = TRUE;
	else
	{
		before = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
		layer_copy_dense (self->state, before);
		changed = memcmp (before, clean, sizeof (guint16) * LRG_VOXEL_CHUNK_VOLUME) != 0;
	}

	if (!any)
	{
		drop_state (self);
		return changed;
	}
	layer_rebuild (ensure_state (self), clean);
	return changed;
}

/* ==========================================================================
 * Waterlogged cells (0.32)
 * ========================================================================== */

/* fluid_find:
 * The position of cell @index in the sorted side store, or where it
 * would go (*@found says which). */
static guint
fluid_find (LrgVoxelChunk *self,
            guint          index,
            gboolean      *found)
{
	guint lo = 0;
	guint hi = (self->fluid != NULL) ? self->fluid->len : 0;

	*found = FALSE;
	while (lo < hi)
	{
		guint mid = lo + (hi - lo) / 2;
		guint at = g_array_index (self->fluid, ChunkFluid, mid).index;

		if (at == index)
		{
			*found = TRUE;
			return mid;
		}
		if (at < index)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo;
}

/* fluid_remove:
 * Drops the fluid of cell @index, freeing the store when it empties.
 * Returns whether there was one. */
static gboolean
fluid_remove (LrgVoxelChunk *self,
              guint          index)
{
	gboolean found;
	guint    at;

	if (self->fluid == NULL)
		return FALSE;
	at = fluid_find (self, index, &found);
	if (!found)
		return FALSE;
	g_array_remove_index (self->fluid, at);
	if (self->fluid->len == 0)
		g_clear_pointer (&self->fluid, g_array_unref);
	return TRUE;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_voxel_chunk_finalize (GObject *object)
{
	LrgVoxelChunk *self = LRG_VOXEL_CHUNK (object);

	layer_clear (&self->ids);
	drop_state (self);
	g_clear_pointer (&self->fluid, g_array_unref);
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

/* make_uniform:
 * The whole chunk to one id with no state. */
static void
make_uniform (LrgVoxelChunk *self,
              guint16        id)
{
	layer_make_uniform (&self->ids, id);
	drop_state (self);
	g_clear_pointer (&self->fluid, g_array_unref);
	self->non_air = (id == LRG_VOXEL_AIR) ? 0 : LRG_VOXEL_CHUNK_VOLUME;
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
	layer_clear (&copy->ids);
	layer_dup (&copy->ids, &self->ids);
	if (self->state != NULL)
	{
		copy->state = g_new0 (Layer, 1);
		layer_dup (copy->state, self->state);
	}
	if (self->fluid != NULL)
	{
		copy->fluid = g_array_sized_new (FALSE, FALSE, sizeof (ChunkFluid), self->fluid->len);
		g_array_append_vals (copy->fluid, self->fluid->data, self->fluid->len);
	}
	if (self->density != NULL)
		copy->density = g_memdup2 (self->density, LRG_VOXEL_CHUNK_VOLUME);
	if (self->light != NULL)
		copy->light = g_memdup2 (self->light, LRG_VOXEL_CHUNK_VOLUME);
	copy->non_air = self->non_air;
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
	return layer_read (&self->ids, lrg_voxel_chunk_index (x, y, z));
}

guint16
lrg_voxel_chunk_set_full (LrgVoxelChunk *self,
                          guint          x,
                          guint          y,
                          guint          z,
                          guint16        id,
                          guint16        state)
{
	guint   i;
	guint16 old;
	guint16 old_state;

	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), LRG_VOXEL_AIR);

	if (x >= LRG_VOXEL_CHUNK_SIZE || y >= LRG_VOXEL_CHUNK_SIZE || z >= LRG_VOXEL_CHUNK_SIZE)
		return LRG_VOXEL_AIR;

	/* air never carries a state */
	if (id == LRG_VOXEL_AIR)
		state = 0;
	i = lrg_voxel_chunk_index (x, y, z);
	old = layer_read (&self->ids, i);
	old_state = (self->state != NULL) ? layer_read (self->state, i) : 0;
	if (old == id && old_state == state)
		return old;

	/* the id, with the non-air count; another block does not inherit
	 * the old one's fluid (the world decides whether it keeps it) */
	if (old != id)
	{
		layer_set (&self->ids, i, id);
		if (old == LRG_VOXEL_AIR)
			self->non_air++;
		if (id == LRG_VOXEL_AIR)
			self->non_air--;
		fluid_remove (self, i);
	}

	/* the state, freeing the layer when the last state went back to 0 */
	if (old_state != state)
	{
		layer_set (ensure_state (self), i, state);
		settle_state (self);
	}
	self->revision++;
	return old;
}

guint16
lrg_voxel_chunk_set (LrgVoxelChunk *self,
                     guint          x,
                     guint          y,
                     guint          z,
                     guint16        id)
{
	return lrg_voxel_chunk_set_full (self, x, y, z, id, 0);
}

guint16
lrg_voxel_chunk_get_state (LrgVoxelChunk *self,
                           guint          x,
                           guint          y,
                           guint          z)
{
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), 0);

	if (self->state == NULL ||
	    x >= LRG_VOXEL_CHUNK_SIZE || y >= LRG_VOXEL_CHUNK_SIZE || z >= LRG_VOXEL_CHUNK_SIZE)
		return 0;
	return layer_read (self->state, lrg_voxel_chunk_index (x, y, z));
}

guint16
lrg_voxel_chunk_set_state (LrgVoxelChunk *self,
                           guint          x,
                           guint          y,
                           guint          z,
                           guint16        state)
{
	guint16 id;
	guint16 old_state;

	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), 0);

	if (x >= LRG_VOXEL_CHUNK_SIZE || y >= LRG_VOXEL_CHUNK_SIZE || z >= LRG_VOXEL_CHUNK_SIZE)
		return 0;
	id = layer_read (&self->ids, lrg_voxel_chunk_index (x, y, z));
	if (id == LRG_VOXEL_AIR)
		return 0;
	old_state = lrg_voxel_chunk_get_state (self, x, y, z);
	lrg_voxel_chunk_set_full (self, x, y, z, id, state);
	return old_state;
}

gboolean
lrg_voxel_chunk_has_state (LrgVoxelChunk *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), FALSE);

	return self->state != NULL;
}

void
lrg_voxel_chunk_copy_states (LrgVoxelChunk *self,
                             guint16       *out_states)
{
	g_return_if_fail (LRG_IS_VOXEL_CHUNK (self));
	g_return_if_fail (out_states != NULL);

	if (self->state == NULL)
	{
		memset (out_states, 0, sizeof (guint16) * LRG_VOXEL_CHUNK_VOLUME);
		return;
	}
	layer_copy_dense (self->state, out_states);
}

void
lrg_voxel_chunk_set_states (LrgVoxelChunk *self,
                            const guint16 *states)
{
	g_return_if_fail (LRG_IS_VOXEL_CHUNK (self));

	if (replace_states (self, states, NULL))
		self->revision++;
}

gboolean
lrg_voxel_chunk_get_fluid (LrgVoxelChunk *self,
                           guint          x,
                           guint          y,
                           guint          z,
                           guint16       *out_id,
                           guint16       *out_state)
{
	const ChunkFluid *f;
	gboolean          found;
	guint             at;

	if (out_id != NULL)
		*out_id = LRG_VOXEL_AIR;
	if (out_state != NULL)
		*out_state = 0;
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), FALSE);

	if (self->fluid == NULL ||
	    x >= LRG_VOXEL_CHUNK_SIZE || y >= LRG_VOXEL_CHUNK_SIZE || z >= LRG_VOXEL_CHUNK_SIZE)
		return FALSE;
	at = fluid_find (self, lrg_voxel_chunk_index (x, y, z), &found);
	if (!found)
		return FALSE;
	f = &g_array_index (self->fluid, ChunkFluid, at);
	if (out_id != NULL)
		*out_id = f->id;
	if (out_state != NULL)
		*out_state = f->state;
	return TRUE;
}

void
lrg_voxel_chunk_set_fluid (LrgVoxelChunk *self,
                           guint          x,
                           guint          y,
                           guint          z,
                           guint16        id,
                           guint16        state)
{
	ChunkFluid f;
	gboolean   found;
	guint      index;
	guint      at;

	g_return_if_fail (LRG_IS_VOXEL_CHUNK (self));

	if (x >= LRG_VOXEL_CHUNK_SIZE || y >= LRG_VOXEL_CHUNK_SIZE || z >= LRG_VOXEL_CHUNK_SIZE)
		return;
	index = lrg_voxel_chunk_index (x, y, z);
	if (id == LRG_VOXEL_AIR)
	{
		if (fluid_remove (self, index))
			self->revision++;
		return;
	}
	/* an air cell holds fluid as a fluid block, never here */
	if (layer_read (&self->ids, index) == LRG_VOXEL_AIR)
		return;
	f.index = (guint16) index;
	f.id = id;
	f.state = state;
	if (self->fluid == NULL)
		self->fluid = g_array_new (FALSE, FALSE, sizeof (ChunkFluid));
	at = fluid_find (self, index, &found);
	if (found)
	{
		ChunkFluid *cur = &g_array_index (self->fluid, ChunkFluid, at);

		if (cur->id == id && cur->state == state)
			return;
		*cur = f;
	}
	else
		g_array_insert_val (self->fluid, at, f);
	self->revision++;
}

guint
lrg_voxel_chunk_get_fluid_count (LrgVoxelChunk *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), 0);

	return (self->fluid != NULL) ? self->fluid->len : 0;
}

/* lrg_voxel_chunk_peek_fluids:
 * Internal: the waterlogged cells as (index, id, state) triples sorted
 * by index, or NULL when there are none; valid until the chunk changes. */
const guint16 *
lrg_voxel_chunk_peek_fluids (LrgVoxelChunk *self,
                             guint         *out_count)
{
	*out_count = (self->fluid != NULL) ? self->fluid->len : 0;
	return (self->fluid != NULL) ? (const guint16 *) (gconstpointer) self->fluid->data : NULL;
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
	g_return_if_fail (LRG_IS_VOXEL_CHUNK (self));
	g_return_if_fail (out_ids != NULL);

	layer_copy_dense (&self->ids, out_ids);
}

void
lrg_voxel_chunk_set_ids (LrgVoxelChunk *self,
                         const guint16 *ids)
{
	g_return_if_fail (LRG_IS_VOXEL_CHUNK (self));
	g_return_if_fail (ids != NULL);

	/* new content: the old states and fluids described other blocks */
	drop_state (self);
	g_clear_pointer (&self->fluid, g_array_unref);
	self->non_air = layer_rebuild (&self->ids, ids);
	self->revision++;
}

gboolean
lrg_voxel_chunk_remap_ids (LrgVoxelChunk *self,
                           const guint16 *map,
                           guint          n_map)
{
	g_autofree guint16 *ids = NULL;
	gboolean            changed = FALSE;
	gboolean            to_air = FALSE;
	guint               i;

	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), FALSE);
	g_return_val_if_fail (map != NULL || n_map == 0, FALSE);

	/* a uniform chunk remaps its one palette entry */
	ids = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	layer_copy_dense (&self->ids, ids);
	for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
	{
		guint16 to;

		if (ids[i] >= n_map)
			continue;
		to = map[ids[i]];
		if (to == ids[i])
			continue;
		if (to == LRG_VOXEL_AIR)
			to_air = TRUE;
		ids[i] = to;
		changed = TRUE;
	}
	/* a waterlogged fluid may be renumbered while every voxel keeps its id */
	for (i = 0; !changed && self->fluid != NULL && i < self->fluid->len; i++)
	{
		guint16 fid = g_array_index (self->fluid, ChunkFluid, i).id;

		if (fid < n_map && map[fid] != fid)
			changed = TRUE;
	}
	if (!changed)
		return FALSE;

	/* the fluids of waterlogged cells are block ids too: renumber them,
	 * and drop those whose voxel or fluid became air */
	if (self->fluid != NULL)
	{
		guint j = 0;

		for (i = 0; i < self->fluid->len; i++)
		{
			ChunkFluid f = g_array_index (self->fluid, ChunkFluid, i);

			if (f.id < n_map)
				f.id = map[f.id];
			if (f.id == LRG_VOXEL_AIR || ids[f.index] == LRG_VOXEL_AIR)
				continue;
			g_array_index (self->fluid, ChunkFluid, j++) = f;
		}
		g_array_set_size (self->fluid, j);
		if (j == 0)
			g_clear_pointer (&self->fluid, g_array_unref);
	}

	/* the states stay with their voxels: the block is the same, only
	 * its number moved. Voxels that became air lose theirs. */
	if (self->state != NULL && to_air)
	{
		g_autofree guint16 *states = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);

		layer_copy_dense (self->state, states);
		self->non_air = layer_rebuild (&self->ids, ids);
		replace_states (self, states, ids);
	}
	else
		self->non_air = layer_rebuild (&self->ids, ids);
	self->revision++;
	return TRUE;
}

void
lrg_voxel_chunk_compact (LrgVoxelChunk *self)
{
	g_return_if_fail (LRG_IS_VOXEL_CHUNK (self));

	layer_compact (&self->ids);
	if (self->state != NULL)
	{
		layer_compact (self->state);
		settle_state (self);
	}
}

gboolean
lrg_voxel_chunk_is_uniform (LrgVoxelChunk *self,
                            guint16       *out_id)
{
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), FALSE);

	return layer_is_uniform (&self->ids, out_id);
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

	entry = palette_find (&self->ids, id);
	return (entry < 0) ? 0 : self->ids.counts[entry];
}

guint
lrg_voxel_chunk_get_bits_per_voxel (LrgVoxelChunk *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), 0);

	return self->ids.bits;
}

guint
lrg_voxel_chunk_get_palette_size (LrgVoxelChunk *self)
{
	guint i;
	guint n;

	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), 0);

	n = 0;
	for (i = 0; i < self->ids.palette_len; i++)
	{
		if (self->ids.counts[i] > 0)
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
	size += layer_memory (&self->ids);
	if (self->state != NULL)
		size += sizeof (Layer) + layer_memory (self->state);
	if (self->fluid != NULL)
		size += sizeof (GArray) + self->fluid->len * sizeof (ChunkFluid);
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
	/* states only when there are any, so a chunk without state hashes
	 * exactly as it did before states existed (golden files hold) */
	if (self->state != NULL)
	{
		layer_copy_dense (self->state, ids);
		h = (h ^ 0x53u) * FNV_PRIME;
		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
		{
			h = (h ^ (guint64) (ids[i] & 0xff)) * FNV_PRIME;
			h = (h ^ (guint64) (ids[i] >> 8)) * FNV_PRIME;
		}
	}
	/* 0.32: waterlogged fluids only when there are any, likewise */
	if (self->fluid != NULL)
	{
		h = (h ^ 0x46u) * FNV_PRIME;
		for (i = 0; i < self->fluid->len; i++)
		{
			const ChunkFluid *f = &g_array_index (self->fluid, ChunkFluid, i);
			guint16 v[3];
			guint   k;

			v[0] = f->index;
			v[1] = f->id;
			v[2] = f->state;
			for (k = 0; k < 3; k++)
			{
				h = (h ^ (guint64) (v[k] & 0xff)) * FNV_PRIME;
				h = (h ^ (guint64) (v[k] >> 8)) * FNV_PRIME;
			}
		}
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
	if (a->non_air != b->non_air || (a->state == NULL) != (b->state == NULL))
		return FALSE;
	if ((a->fluid == NULL) != (b->fluid == NULL) ||
	    (a->fluid != NULL && (a->fluid->len != b->fluid->len ||
	                          memcmp (a->fluid->data, b->fluid->data,
	                                  sizeof (ChunkFluid) * a->fluid->len) != 0)))
		return FALSE;
	ia = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	ib = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	lrg_voxel_chunk_copy_ids (a, ia);
	lrg_voxel_chunk_copy_ids (b, ib);
	if (memcmp (ia, ib, sizeof (guint16) * LRG_VOXEL_CHUNK_VOLUME) != 0)
		return FALSE;
	if (a->state != NULL)
	{
		layer_copy_dense (a->state, ia);
		layer_copy_dense (b->state, ib);
		if (memcmp (ia, ib, sizeof (guint16) * LRG_VOXEL_CHUNK_VOLUME) != 0)
			return FALSE;
	}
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

/* put_section:
 * Appends dense @values as a palette section: u32 count, count u16
 * values in first-occurrence order, u8 width + 3 zero bytes, then the
 * packed indices as little-endian 64-bit words (none for width 0). The
 * id section and the state section share this layout. */
static void
put_section (GByteArray    *out,
             const guint16 *values)
{
	g_autofree guint32 *map = NULL;
	g_autofree guint16 *indices = NULL;
	g_autofree guint16 *palette = NULL;
	guint32 count_le;
	guint   len;
	guint   bits;
	guint   i;
	guint8  bits_field[4];

	/* compact first-occurrence palette, independent of the live layout */
	map = g_new0 (guint32, LRG_VOXEL_MAX_ID + 1);
	indices = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	palette = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	len = 0;
	for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
	{
		if (map[values[i]] == 0)
		{
			palette[len] = values[i];
			len++;
			map[values[i]] = len;
		}
		indices[i] = (guint16) (map[values[i]] - 1);
	}
	bits = lrg_voxel_bits_for_count (len);

	count_le = GUINT32_TO_LE (len);
	g_byte_array_append (out, (const guint8 *) &count_le, 4);
	for (i = 0; i < len; i++)
	{
		guint16 v = GUINT16_TO_LE (palette[i]);

		g_byte_array_append (out, (const guint8 *) &v, 2);
	}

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
}

GBytes *
lrg_voxel_chunk_to_bytes (LrgVoxelChunk *self,
                          gboolean       include_light)
{
	g_autofree guint16 *values = NULL;
	GByteArray *out;
	guint8      header[8];

	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (self), NULL);

	values = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	out = g_byte_array_new ();

	/* header: magic, version, flags, reserved. Version 1 when there is
	 * no state, so stateless chunks keep their exact old bytes (and old
	 * readers keep reading them) */
	memcpy (header, CHUNK_MAGIC, 4);
	header[4] = (self->fluid != NULL) ? CHUNK_VERSION :
	            (self->state != NULL) ? CHUNK_VERSION_2 : CHUNK_VERSION_1;
	header[5] = (guint8) (((self->density != NULL) ? CHUNK_FLAG_DENSITY : 0) |
	                      ((include_light && self->light != NULL) ? CHUNK_FLAG_LIGHT : 0) |
	                      ((self->state != NULL) ? CHUNK_FLAG_STATE : 0) |
	                      ((self->fluid != NULL) ? CHUNK_FLAG_FLUID : 0));
	header[6] = 0;
	header[7] = 0;
	g_byte_array_append (out, header, sizeof (header));

	/* ids */
	lrg_voxel_chunk_copy_ids (self, values);
	put_section (out, values);

	/* channels */
	if (self->density != NULL)
		g_byte_array_append (out, self->density, LRG_VOXEL_CHUNK_VOLUME);
	if (include_light && self->light != NULL)
		g_byte_array_append (out, self->light, LRG_VOXEL_CHUNK_VOLUME);

	/* states last, so a version 2 chunk is a version 1 chunk plus a tail */
	if (self->state != NULL)
	{
		layer_copy_dense (self->state, values);
		put_section (out, values);
	}

	/* 0.32: waterlogged cells after them, likewise: u32 count, then per
	 * cell u16 index, u16 fluid id, u16 fluid state, by index */
	if (self->fluid != NULL)
	{
		guint32 n_le = GUINT32_TO_LE (self->fluid->len);
		guint   i;

		g_byte_array_append (out, (const guint8 *) &n_le, 4);
		for (i = 0; i < self->fluid->len; i++)
		{
			const ChunkFluid *f = &g_array_index (self->fluid, ChunkFluid, i);
			guint16 v[3];

			v[0] = GUINT16_TO_LE (f->index);
			v[1] = GUINT16_TO_LE (f->id);
			v[2] = GUINT16_TO_LE (f->state);
			g_byte_array_append (out, (const guint8 *) v, sizeof (v));
		}
	}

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

/* get_section:
 * Reads a section put_section() wrote, from *@pos of @data, into dense
 * @out. With @must_end the section must end exactly at @size; without,
 * @tail more bytes must follow it. Returns %NULL on success, else what
 * is wrong. */
static const gchar *
get_section (const guint8 *data,
             gsize         size,
             gsize        *pos,
             gsize         tail,
             guint16      *out)
{
	g_autofree guint16 *palette = NULL;
	g_autofree guint8  *seen = NULL;
	guint32 count;
	guint   bits;
	gsize   need;
	guint   i;

	/* palette */
	if (size - *pos < 4)
		return "truncated palette count";
	memcpy (&count, data + *pos, 4);
	count = GUINT32_FROM_LE (count);
	*pos += 4;
	if (count == 0 || count > LRG_VOXEL_CHUNK_VOLUME)
		return "palette size out of range";
	if (size - *pos < (gsize) count * 2)
		return "truncated palette";
	palette = g_new (guint16, count);
	seen = g_new0 (guint8, LRG_VOXEL_MAX_ID + 1);
	for (i = 0; i < count; i++)
	{
		guint16 v;

		memcpy (&v, data + *pos + (gsize) i * 2, 2);
		palette[i] = GUINT16_FROM_LE (v);
		if (seen[palette[i]])
			return "duplicate palette id";
		seen[palette[i]] = 1;
	}
	*pos += (gsize) count * 2;

	/* index width */
	if (size - *pos < 4)
		return "truncated index width";
	bits = data[*pos];
	if (data[*pos + 1] != 0 || data[*pos + 2] != 0 || data[*pos + 3] != 0)
		return "bad index width padding";
	*pos += 4;
	if (bits != lrg_voxel_bits_for_count (count))
		return "index width does not match the palette";

	/* exact length: the words, then whatever the caller says follows */
	need = (gsize) words_for_bits (bits) * 8;
	if (size - *pos != need + tail)
		return "length does not match the header";

	/* indices to dense values */
	if (bits == 0)
	{
		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
			out[i] = palette[0];
	}
	else
	{
		g_autofree guint64 *words = g_new (guint64, words_for_bits (bits));
		g_autofree guint16 *indices = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);

		for (i = 0; i < words_for_bits (bits); i++)
		{
			guint64 v;

			memcpy (&v, data + *pos + (gsize) i * 8, 8);
			words[i] = GUINT64_FROM_LE (v);
		}
		unpack_indices (words, bits, indices);
		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
		{
			if (indices[i] >= count)
				return "index outside the palette";
			out[i] = palette[indices[i]];
		}
	}
	*pos += need;
	return NULL;
}

/* state_section_size:
 * The exact size of the state section that starts at @pos, read from
 * its own header, or 0 when the header is truncated or out of range. */
static gsize
state_section_size (const guint8 *data,
                    gsize         size,
                    gsize         pos)
{
	guint32 count;

	if (size - pos < 4)
		return 0;
	memcpy (&count, data + pos, 4);
	count = GUINT32_FROM_LE (count);
	if (count == 0 || count > LRG_VOXEL_CHUNK_VOLUME)
		return 0;
	return 4 + (gsize) count * 2 + 4 + (gsize) words_for_bits (lrg_voxel_bits_for_count (count)) * 8;
}

LrgVoxelChunk *
lrg_voxel_chunk_new_from_bytes (GBytes  *bytes,
                                GError **error)
{
	g_autoptr(LrgVoxelChunk) self = NULL;
	g_autofree guint16 *ids = NULL;
	g_autofree guint16 *states = NULL;
	const guint8 *data;
	const gchar  *what;
	gsize         size;
	gsize         pos;
	gsize         channels;
	gsize         state_size;
	gsize         fluid_size;
	guint32       n_fluid = 0;
	guint8        version;
	guint8        flags;
	guint8        known;
	guint         i;

	g_return_val_if_fail (bytes != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	data = g_bytes_get_data (bytes, &size);

	/* header */
	if (size < 8 || memcmp (data, CHUNK_MAGIC, 4) != 0)
		return corrupt (error, "bad magic");
	version = data[4];
	if (version < CHUNK_VERSION_1 || version > CHUNK_VERSION)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_VERSION,
		             "Unsupported voxel chunk version %u (expected %u to %u)",
		             (guint) version, (guint) CHUNK_VERSION_1, (guint) CHUNK_VERSION);
		return NULL;
	}
	flags = data[5];
	known = CHUNK_FLAG_DENSITY | CHUNK_FLAG_LIGHT;
	if (version >= CHUNK_VERSION_2)
		known |= CHUNK_FLAG_STATE;
	if (version >= CHUNK_VERSION)
		known |= CHUNK_FLAG_FLUID;
	if ((flags & ~known) != 0 || data[6] != 0 || data[7] != 0)
		return corrupt (error, "unknown flags");
	pos = 8;

	/* how many bytes follow the id section: the fixed-size channels,
	 * then the state section. Both sections give their own size in
	 * their header (count, hence width, hence words), so the state
	 * section is found by skipping the id section and the channels */
	channels = 0;
	if (flags & CHUNK_FLAG_DENSITY)
		channels += LRG_VOXEL_CHUNK_VOLUME;
	if (flags & CHUNK_FLAG_LIGHT)
		channels += LRG_VOXEL_CHUNK_VOLUME;
	state_size = 0;
	fluid_size = 0;
	if (flags & (CHUNK_FLAG_STATE | CHUNK_FLAG_FLUID))
	{
		gsize ids_size = state_section_size (data, size, pos);
		gsize state_pos = pos + ids_size + channels;

		if (ids_size == 0 || state_pos < pos || state_pos > size)
			return corrupt (error, "truncated state section");
		if (flags & CHUNK_FLAG_STATE)
		{
			state_size = state_section_size (data, size, state_pos);
			if (state_size == 0)
				return corrupt (error, "truncated state section");
		}
		/* 0.32: the fluid section ends the chunk; its count sizes it */
		if (flags & CHUNK_FLAG_FLUID)
		{
			gsize fluid_pos = state_pos + state_size;

			if (fluid_pos < state_pos || fluid_pos > size || size - fluid_pos < 4)
				return corrupt (error, "truncated fluid section");
			memcpy (&n_fluid, data + fluid_pos, 4);
			n_fluid = GUINT32_FROM_LE (n_fluid);
			if (n_fluid == 0 || n_fluid > LRG_VOXEL_CHUNK_VOLUME)
				return corrupt (error, "fluid count out of range");
			fluid_size = 4 + (gsize) n_fluid * FLUID_RECORD;
		}
	}

	/* ids */
	ids = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	what = get_section (data, size, &pos, channels + state_size + fluid_size, ids);
	if (what != NULL)
		return corrupt (error, what);

	self = lrg_voxel_chunk_new ();
	self->non_air = layer_rebuild (&self->ids, ids);

	if (flags & CHUNK_FLAG_DENSITY)
	{
		self->density = g_memdup2 (data + pos, LRG_VOXEL_CHUNK_VOLUME);
		pos += LRG_VOXEL_CHUNK_VOLUME;
	}
	if (flags & CHUNK_FLAG_LIGHT)
	{
		self->light = g_memdup2 (data + pos, LRG_VOXEL_CHUNK_VOLUME);
		pos += LRG_VOXEL_CHUNK_VOLUME;
	}

	/* states: never on air (the writer cannot produce that) */
	if (flags & CHUNK_FLAG_STATE)
	{
		states = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
		what = get_section (data, size, &pos, fluid_size, states);
		if (what != NULL)
			return corrupt (error, what);
		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
		{
			if (ids[i] == LRG_VOXEL_AIR && states[i] != 0)
				return corrupt (error, "state on an air voxel");
		}
		replace_states (self, states, ids);
	}

	/* waterlogged cells: by index, each once, never on air, never air */
	if (flags & CHUNK_FLAG_FLUID)
	{
		guint32 k;

		pos += 4;
		self->fluid = g_array_sized_new (FALSE, FALSE, sizeof (ChunkFluid), n_fluid);
		for (k = 0; k < n_fluid; k++)
		{
			ChunkFluid f;
			guint16    v[3];

			memcpy (v, data + pos, sizeof (v));
			pos += FLUID_RECORD;
			f.index = GUINT16_FROM_LE (v[0]);
			f.id = GUINT16_FROM_LE (v[1]);
			f.state = GUINT16_FROM_LE (v[2]);
			if (f.index >= LRG_VOXEL_CHUNK_VOLUME)
				return corrupt (error, "fluid cell out of range");
			if (k > 0 && f.index <= g_array_index (self->fluid, ChunkFluid, k - 1).index)
				return corrupt (error, "fluid cells out of order");
			if (f.id == LRG_VOXEL_AIR || ids[f.index] == LRG_VOXEL_AIR)
				return corrupt (error, "fluid on an air voxel");
			g_array_append_val (self->fluid, f);
		}
	}

	self->revision = 0;
	return g_steal_pointer (&self);
}
