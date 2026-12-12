/* lrg-voxel-lighting.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Flood-fill voxel light in two 4-bit channels per cell (sky << 4 |
 * block), the classic block-game model:
 *
 *   spreading   a cell passes L - 1 - opacity(neighbour) to each
 *               neighbour that has less; sky light at 15 falls straight
 *               down through zero-opacity cells without dimming
 *   darkening   a removal queue zeroes every cell whose light came from
 *               a removed source, and re-queues the brighter cells at
 *               its edge so they spread back in
 *
 * Chunks are lit on load (a column pass for sky light, emitters for
 * block light, then their light and their neighbours' border light
 * spread), voxel edits relight from #LrgVoxelWorld::voxel-changed, and
 * removals finish before additions. A chunk is "lit" when it has a light
 * channel and is not waiting; only lit chunks take part.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>
#include <string.h>

#include "lrg-voxel-lighting.h"
#include "lrg-voxel-private.h"
#include "../graphics/lrg-light-set.h"
#include "../lrg-log.h"

#define CH_SKY   (0)
#define CH_BLOCK (1)

typedef struct
{
	gint   x;
	gint   y;
	gint   z;
	guint8 ch;
	guint8 old;
} Node;

typedef struct
{
	GArray *nodes;
	guint   head;
} Queue;

struct _LrgVoxelLighting
{
	GObject        parent_instance;

	LrgVoxelWorld *world;
	gulong         loaded_id;
	gulong         unloaded_id;
	gulong         changed_id;

	Queue          add;
	Queue          rem;
	GHashTable    *pending;    /* gint64* key set: chunks to light */
	GHashTable    *touched;    /* gint64* key set: chunks whose light changed */
	GHashTable    *emitters;   /* gint64* key -> GArray of guint local indices */
	GArray        *light_ids;  /* point lights added to a light set */
	LrgLightSet   *light_set;  /* weak: the set those ids belong to */

	guint          budget;
	gboolean       open_sky;
	guint64        processed;
	guint          last_update;

	/* per-update copies of the registry's light properties (on the heap:
	 * GType refuses instance structs over 64 KiB) */
	guint8        *opacity;
	guint8        *emission;
	LrgVoxelBlockRegistry *table_registry;
	guint64        table_revision;

	/* one-entry chunk cache for the queues */
	gint64         cache_key;
	LrgVoxelChunk *cache_chunk;
};

G_DEFINE_FINAL_TYPE (LrgVoxelLighting, lrg_voxel_lighting, G_TYPE_OBJECT)

static const gint dirs[6][3] = {
	{ 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }
};

/* ==========================================================================
 * Small helpers
 * ========================================================================== */

static void
queue_push (Queue  *q,
            gint    x,
            gint    y,
            gint    z,
            guint8  ch,
            guint8  old)
{
	Node n;

	n.x = x;
	n.y = y;
	n.z = z;
	n.ch = ch;
	n.old = old;
	g_array_append_val (q->nodes, n);
}

static gboolean
queue_pop (Queue *q,
           Node  *out)
{
	if (q->head >= q->nodes->len)
	{
		g_array_set_size (q->nodes, 0);
		q->head = 0;
		return FALSE;
	}
	*out = g_array_index (q->nodes, Node, q->head);
	q->head++;
	return TRUE;
}

static guint
queue_len (const Queue *q)
{
	return q->nodes->len - q->head;
}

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

static inline guint8
get_ch (guint8 v,
        guint8 ch)
{
	return (ch == CH_SKY) ? (guint8) (v >> 4) : (guint8) (v & 15);
}

static inline guint8
put_ch (guint8 v,
        guint8 ch,
        guint8 level)
{
	return (ch == CH_SKY) ? (guint8) ((v & 0x0f) | (level << 4)) : (guint8) ((v & 0xf0) | level);
}

/* refresh_tables:
 * Copies the registry's opacity and emission when it changed. */
static void
refresh_tables (LrgVoxelLighting *self)
{
	LrgVoxelBlockRegistry    *reg = lrg_voxel_world_get_registry (self->world);
	const LrgVoxelBlockEntry *e;
	guint n;
	guint i;

	if (reg == self->table_registry && lrg_voxel_block_registry_get_revision (reg) == self->table_revision)
		return;
	self->table_registry = reg;
	self->table_revision = lrg_voxel_block_registry_get_revision (reg);
	e = lrg_voxel_block_registry_peek_entries (reg, &n);
	/* unknown ids block light like stone */
	memset (self->opacity, LRG_VOXEL_LIGHT_MAX, LRG_VOXEL_MAX_ID + 1);
	memset (self->emission, 0, LRG_VOXEL_MAX_ID + 1);
	for (i = 0; i < n; i++)
	{
		self->opacity[i] = e[i].opacity;
		self->emission[i] = e[i].emission;
	}
}

/* lit_chunk:
 * The chunk holding a world cell when it is lit; the local index too. */
static LrgVoxelChunk *
lit_chunk (LrgVoxelLighting *self,
           gint              x,
           gint              y,
           gint              z,
           guint            *out_index)
{
	gint   c[3];
	gint   l[3];
	gint64 key;

	lrg_voxel_world_to_chunk (x, y, z, &c[0], &c[1], &c[2], &l[0], &l[1], &l[2]);
	key = lrg_voxel_chunk_key (c[0], c[1], c[2]);
	if (key != self->cache_key || self->cache_chunk == NULL)
	{
		LrgVoxelChunk *chunk = lrg_voxel_world_get_chunk (self->world, c[0], c[1], c[2]);

		if (chunk == NULL || !lrg_voxel_chunk_has_light (chunk) || g_hash_table_contains (self->pending, &key))
			return NULL;
		self->cache_key = key;
		self->cache_chunk = chunk;
	}
	*out_index = lrg_voxel_chunk_index ((guint) l[0], (guint) l[1], (guint) l[2]);
	return self->cache_chunk;
}

static void
forget_cache (LrgVoxelLighting *self)
{
	self->cache_chunk = NULL;
	self->cache_key = 0;
}

/* touch:
 * Remembers that a chunk's light changed. */
static void
touch (LrgVoxelLighting *self,
       gint              x,
       gint              y,
       gint              z)
{
	gint c[3];

	lrg_voxel_world_to_chunk (x, y, z, &c[0], &c[1], &c[2], NULL, NULL, NULL);
	set_add (self->touched, lrg_voxel_chunk_key (c[0], c[1], c[2]));
}

/* ==========================================================================
 * Queues
 * ========================================================================== */

/* run_removal:
 * One removal node: darken neighbours whose light came from here, and
 * re-queue brighter neighbours to spread back. */
static void
run_removal (LrgVoxelLighting *self,
             const Node       *n)
{
	guint d;

	for (d = 0; d < 6; d++)
	{
		gint           x = n->x + dirs[d][0];
		gint           y = n->y + dirs[d][1];
		gint           z = n->z + dirs[d][2];
		guint          idx;
		LrgVoxelChunk *chunk = lit_chunk (self, x, y, z, &idx);
		guint8        *light;
		guint8         nv;
		gboolean       straight;

		if (chunk == NULL)
			continue;
		light = lrg_voxel_chunk_get_light_data (chunk);
		nv = get_ch (light[idx], n->ch);
		if (nv == 0)
			continue;
		straight = (n->ch == CH_SKY && d == 3 && n->old == LRG_VOXEL_LIGHT_MAX && nv == LRG_VOXEL_LIGHT_MAX);
		if (nv < n->old || straight)
		{
			guint16 id = lrg_voxel_chunk_get (chunk, idx & 31, (idx >> 5) & 31, idx >> 10);

			light[idx] = put_ch (light[idx], n->ch, 0);
			touch (self, x, y, z);
			queue_push (&self->rem, x, y, z, n->ch, nv);
			/* an emitter keeps its own light: spread it again */
			if (n->ch == CH_BLOCK && self->emission[id] > 0)
			{
				light[idx] = put_ch (light[idx], CH_BLOCK, self->emission[id]);
				queue_push (&self->add, x, y, z, CH_BLOCK, 0);
			}
		}
		else
			queue_push (&self->add, x, y, z, n->ch, 0);
	}
}

/* run_addition:
 * One addition node: spread this cell's light to dimmer neighbours. */
static void
run_addition (LrgVoxelLighting *self,
              const Node       *n)
{
	guint          idx;
	LrgVoxelChunk *chunk = lit_chunk (self, n->x, n->y, n->z, &idx);
	guint8         level;
	guint          d;

	if (chunk == NULL)
		return;
	level = get_ch (lrg_voxel_chunk_get_light_data (chunk)[idx], n->ch);
	if (level <= 1)
		return;
	for (d = 0; d < 6; d++)
	{
		gint           x = n->x + dirs[d][0];
		gint           y = n->y + dirs[d][1];
		gint           z = n->z + dirs[d][2];
		guint          nidx;
		LrgVoxelChunk *nchunk = lit_chunk (self, x, y, z, &nidx);
		guint8        *light;
		guint16        id;
		guint          op;
		gint           want;

		if (nchunk == NULL)
			continue;
		id = lrg_voxel_chunk_get (nchunk, nidx & 31, (nidx >> 5) & 31, nidx >> 10);
		op = self->opacity[id];
		if (op >= LRG_VOXEL_LIGHT_MAX)
			continue;
		if (n->ch == CH_SKY && d == 3 && level == LRG_VOXEL_LIGHT_MAX && op == 0)
			want = LRG_VOXEL_LIGHT_MAX;
		else
			want = (gint) level - 1 - (gint) op;
		light = lrg_voxel_chunk_get_light_data (nchunk);
		if (want > (gint) get_ch (light[nidx], n->ch))
		{
			light[nidx] = put_ch (light[nidx], n->ch, (guint8) want);
			touch (self, x, y, z);
			queue_push (&self->add, x, y, z, n->ch, 0);
		}
		/* the cache may have moved to the neighbour's chunk */
		chunk = lit_chunk (self, n->x, n->y, n->z, &idx);
		if (chunk == NULL)
			return;
	}
}

/* ==========================================================================
 * Lighting a chunk
 * ========================================================================== */

/* push_border:
 * Queues the lit cells on one face of a chunk (both channels). */
static void
push_border (LrgVoxelLighting *self,
             LrgVoxelChunk    *chunk,
             gint              cx,
             gint              cy,
             gint              cz,
             guint             face)
{
	guint8 *light = lrg_voxel_chunk_get_light_data (chunk);
	gint    axis = (gint) face / 2;
	gint    at = (face % 2 == 0) ? LRG_VOXEL_CHUNK_MASK : 0;
	gint    a;
	gint    b;

	for (b = 0; b < LRG_VOXEL_CHUNK_SIZE; b++)
		for (a = 0; a < LRG_VOXEL_CHUNK_SIZE; a++)
		{
			gint  l[3];
			guint idx;

			l[axis] = at;
			l[(axis + 1) % 3] = a;
			l[(axis + 2) % 3] = b;
			idx = lrg_voxel_chunk_index ((guint) l[0], (guint) l[1], (guint) l[2]);
			if (light[idx] >> 4)
				queue_push (&self->add, cx * 32 + l[0], cy * 32 + l[1], cz * 32 + l[2], CH_SKY, 0);
			if (light[idx] & 15)
				queue_push (&self->add, cx * 32 + l[0], cy * 32 + l[1], cz * 32 + l[2], CH_BLOCK, 0);
		}
}

/* light_chunk:
 * Initial light of a chunk that just became part of the lit world. */
static void
light_chunk (LrgVoxelLighting *self,
             gint              cx,
             gint              cy,
             gint              cz)
{
	LrgVoxelChunk      *chunk = lrg_voxel_world_get_chunk (self->world, cx, cy, cz);
	LrgVoxelChunk      *above;
	LrgVoxelChunk      *below;
	g_autofree guint16 *ids = NULL;
	guint8 incoming[LRG_VOXEL_CHUNK_SIZE * LRG_VOXEL_CHUNK_SIZE];
	guint8   *light;
	GArray   *emit;
	gint64    key = lrg_voxel_chunk_key (cx, cy, cz);
	gboolean  all_open = TRUE;
	guint16   uniform;
	guint     x;
	guint     y;
	guint     z;
	guint     f;

	g_hash_table_remove (self->pending, &key);
	forget_cache (self);
	if (chunk == NULL)
		return;

	/* the sky light falling in from above */
	above = lrg_voxel_world_get_chunk (self->world, cx, cy + 1, cz);
	if (above != NULL && lrg_voxel_chunk_has_light (above))
	{
		const guint8 *al = lrg_voxel_chunk_get_light_data (above);

		for (z = 0; z < 32; z++)
			for (x = 0; x < 32; x++)
			{
				incoming[x + 32 * z] = (guint8) (al[lrg_voxel_chunk_index (x, 0, z)] >> 4);
				if (incoming[x + 32 * z] != LRG_VOXEL_LIGHT_MAX)
					all_open = FALSE;
			}
	}
	else
	{
		memset (incoming, self->open_sky ? LRG_VOXEL_LIGHT_MAX : 0, sizeof (incoming));
		all_open = self->open_sky;
	}

	light = lrg_voxel_chunk_get_light_data (chunk);
	emit = g_array_new (FALSE, FALSE, sizeof (guint));

	/* fast paths: one id throughout */
	if (lrg_voxel_chunk_is_uniform (chunk, &uniform) && self->emission[uniform] == 0 &&
	    (self->opacity[uniform] >= LRG_VOXEL_LIGHT_MAX || (self->opacity[uniform] == 0 && all_open)))
		memset (light, (self->opacity[uniform] == 0) ? 0xf0 : 0x00, LRG_VOXEL_CHUNK_VOLUME);
	else
	{
		ids = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
		lrg_voxel_chunk_copy_ids (chunk, ids);
		memset (light, 0, LRG_VOXEL_CHUNK_VOLUME);

		/* columns: full sky light down to the first cell that dims it */
		for (z = 0; z < 32; z++)
			for (x = 0; x < 32; x++)
			{
				gboolean open = (incoming[x + 32 * z] == LRG_VOXEL_LIGHT_MAX);

				for (y = 32; y > 0 && open; y--)
				{
					guint idx = lrg_voxel_chunk_index (x, y - 1, z);

					if (self->opacity[ids[idx]] != 0)
						break;
					light[idx] = 0xf0;
				}
			}

		/* emitters, and sky cells next to darker open cells, start spreading */
		for (z = 0; z < 32; z++)
			for (y = 0; y < 32; y++)
				for (x = 0; x < 32; x++)
				{
					guint idx = lrg_voxel_chunk_index (x, y, z);
					guint e = self->emission[ids[idx]];

					if (e > 0)
					{
						light[idx] = put_ch (light[idx], CH_BLOCK, (guint8) e);
						g_array_append_val (emit, idx);
						queue_push (&self->add, cx * 32 + (gint) x, cy * 32 + (gint) y, cz * 32 + (gint) z,
						            CH_BLOCK, 0);
					}
					if ((light[idx] >> 4) == LRG_VOXEL_LIGHT_MAX)
					{
						guint d;

						for (d = 0; d < 6; d++)
						{
							gint nx = (gint) x + dirs[d][0];
							gint ny = (gint) y + dirs[d][1];
							gint nz = (gint) z + dirs[d][2];
							guint nidx;

							if (nx < 0 || ny < 0 || nz < 0 || nx > 31 || ny > 31 || nz > 31)
								continue;
							nidx = lrg_voxel_chunk_index ((guint) nx, (guint) ny, (guint) nz);
							if (self->opacity[ids[nidx]] < LRG_VOXEL_LIGHT_MAX && (light[nidx] >> 4) < 14)
							{
								queue_push (&self->add, cx * 32 + (gint) x, cy * 32 + (gint) y,
								            cz * 32 + (gint) z, CH_SKY, 0);
								break;
							}
						}
					}
				}
	}
	if (emit->len > 0)
	{
		gint64 *k = g_new (gint64, 1);

		*k = key;
		g_hash_table_replace (self->emitters, k, emit);
	}
	else
	{
		g_hash_table_remove (self->emitters, &key);
		g_array_unref (emit);
	}

	/*
	 * Light crosses to the lit neighbours both ways: our border spreads
	 * out, theirs spreads in. A neighbour lit later does the same, so
	 * faces towards unlit neighbours need nothing now.
	 */
	for (f = 0; f < 6; f++)
	{
		gint nc[3] = { cx + dirs[f][0], cy + dirs[f][1], cz + dirs[f][2] };
		LrgVoxelChunk *n = lrg_voxel_world_get_chunk (self->world, nc[0], nc[1], nc[2]);
		gint64 nkey = lrg_voxel_chunk_key (nc[0], nc[1], nc[2]);

		if (n == NULL || !lrg_voxel_chunk_has_light (n) || g_hash_table_contains (self->pending, &nkey))
			continue;
		push_border (self, chunk, cx, cy, cz, f);
		push_border (self, n, nc[0], nc[1], nc[2], f ^ 1);
	}

	/*
	 * The chunk below assumed open sky where this chunk now blocks it:
	 * darken those columns from their top cell down.
	 */
	below = lrg_voxel_world_get_chunk (self->world, cx, cy - 1, cz);
	if (below != NULL && lrg_voxel_chunk_has_light (below))
	{
		guint8 *bl = lrg_voxel_chunk_get_light_data (below);

		for (z = 0; z < 32; z++)
			for (x = 0; x < 32; x++)
			{
				guint top = lrg_voxel_chunk_index (x, 31, z);

				if ((light[lrg_voxel_chunk_index (x, 0, z)] >> 4) < LRG_VOXEL_LIGHT_MAX &&
				    (bl[top] >> 4) == LRG_VOXEL_LIGHT_MAX)
				{
					bl[top] = put_ch (bl[top], CH_SKY, 0);
					queue_push (&self->rem, cx * 32 + (gint) x, cy * 32 - 1, cz * 32 + (gint) z, CH_SKY,
					            LRG_VOXEL_LIGHT_MAX);
					touch (self, cx * 32 + (gint) x, cy * 32 - 1, cz * 32 + (gint) z);
				}
			}
	}
	set_add (self->touched, key);
}

/* ==========================================================================
 * Signals
 * ========================================================================== */

static void
on_loaded (LrgVoxelWorld *world,
           gint           cx,
           gint           cy,
           gint           cz,
           gpointer       user_data)
{
	LrgVoxelLighting *self = user_data;
	LrgVoxelChunk    *chunk = lrg_voxel_world_get_chunk (world, cx, cy, cz);
	gint64            key = lrg_voxel_chunk_key (cx, cy, cz);

	/* whatever light it carries is not this world's: light it afresh */
	if (chunk != NULL)
		lrg_voxel_chunk_drop_light (chunk);
	g_hash_table_remove (self->emitters, &key);
	set_add (self->pending, key);
	forget_cache (self);
}

static void
on_unloaded (LrgVoxelWorld *world,
             gint           cx,
             gint           cy,
             gint           cz,
             gpointer       user_data)
{
	LrgVoxelLighting *self = user_data;
	gint64            key = lrg_voxel_chunk_key (cx, cy, cz);

	g_hash_table_remove (self->pending, &key);
	g_hash_table_remove (self->touched, &key);
	g_hash_table_remove (self->emitters, &key);
	forget_cache (self);
}

static void
on_voxel_changed (LrgVoxelWorld *world,
                  gint           x,
                  gint           y,
                  gint           z,
                  guint          old_id,
                  guint          new_id,
                  gpointer       user_data)
{
	LrgVoxelLighting *self = user_data;
	LrgVoxelChunk    *chunk;
	guint8           *light;
	guint             idx;
	guint8            sky;
	guint8            blk;
	guint             d;
	gint              c[3];

	refresh_tables (self);
	chunk = lit_chunk (self, x, y, z, &idx);
	if (chunk == NULL)
		return;
	light = lrg_voxel_chunk_get_light_data (chunk);
	sky = light[idx] >> 4;
	blk = light[idx] & 15;

	/* darken the cell, relight it from its neighbours and its own glow */
	light[idx] = 0;
	if (sky > 0)
		queue_push (&self->rem, x, y, z, CH_SKY, sky);
	if (blk > 0)
		queue_push (&self->rem, x, y, z, CH_BLOCK, blk);
	if (self->emission[new_id] > 0)
	{
		light[idx] = put_ch (light[idx], CH_BLOCK, self->emission[new_id]);
		queue_push (&self->add, x, y, z, CH_BLOCK, 0);
	}
	/* open sky over an unloaded chunk above shines straight in */
	if ((y & LRG_VOXEL_CHUNK_MASK) == LRG_VOXEL_CHUNK_MASK && self->open_sky && self->opacity[new_id] == 0)
	{
		lrg_voxel_world_to_chunk (x, y, z, &c[0], &c[1], &c[2], NULL, NULL, NULL);
		if (lrg_voxel_world_get_chunk (world, c[0], c[1] + 1, c[2]) == NULL)
		{
			chunk = lit_chunk (self, x, y, z, &idx);
			light = lrg_voxel_chunk_get_light_data (chunk);
			light[idx] = put_ch (light[idx], CH_SKY, LRG_VOXEL_LIGHT_MAX);
			queue_push (&self->add, x, y, z, CH_SKY, 0);
		}
	}
	for (d = 0; d < 6; d++)
	{
		queue_push (&self->add, x + dirs[d][0], y + dirs[d][1], z + dirs[d][2], CH_SKY, 0);
		queue_push (&self->add, x + dirs[d][0], y + dirs[d][1], z + dirs[d][2], CH_BLOCK, 0);
	}
	touch (self, x, y, z);

	/* the chunk's emitter list */
	if (self->emission[old_id] > 0 || self->emission[new_id] > 0)
	{
		gint64  key;
		GArray *list;
		guint   i;

		lrg_voxel_world_to_chunk (x, y, z, &c[0], &c[1], &c[2], NULL, NULL, NULL);
		key = lrg_voxel_chunk_key (c[0], c[1], c[2]);
		list = g_hash_table_lookup (self->emitters, &key);
		if (list != NULL)
			for (i = 0; i < list->len; i++)
				if (g_array_index (list, guint, i) == idx)
				{
					g_array_remove_index (list, i);
					break;
				}
		if (self->emission[new_id] > 0)
		{
			if (list == NULL)
			{
				gint64 *k = g_new (gint64, 1);

				*k = key;
				list = g_array_new (FALSE, FALSE, sizeof (guint));
				g_hash_table_insert (self->emitters, k, list);
			}
			g_array_append_val (list, idx);
		}
	}
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_voxel_lighting_dispose (GObject *object)
{
	LrgVoxelLighting *self = LRG_VOXEL_LIGHTING (object);

	if (self->world != NULL)
	{
		g_clear_signal_handler (&self->loaded_id, self->world);
		g_clear_signal_handler (&self->unloaded_id, self->world);
		g_clear_signal_handler (&self->changed_id, self->world);
	}
	g_clear_object (&self->world);
	if (self->light_set != NULL)
		g_object_remove_weak_pointer (G_OBJECT (self->light_set), (gpointer *) &self->light_set);
	self->light_set = NULL;

	G_OBJECT_CLASS (lrg_voxel_lighting_parent_class)->dispose (object);
}

static void
lrg_voxel_lighting_finalize (GObject *object)
{
	LrgVoxelLighting *self = LRG_VOXEL_LIGHTING (object);

	g_array_unref (self->add.nodes);
	g_array_unref (self->rem.nodes);
	g_hash_table_unref (self->pending);
	g_hash_table_unref (self->touched);
	g_hash_table_unref (self->emitters);
	g_array_unref (self->light_ids);
	g_free (self->opacity);
	g_free (self->emission);

	G_OBJECT_CLASS (lrg_voxel_lighting_parent_class)->finalize (object);
}

static void
lrg_voxel_lighting_class_init (LrgVoxelLightingClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = lrg_voxel_lighting_dispose;
	object_class->finalize = lrg_voxel_lighting_finalize;
}

static void
lrg_voxel_lighting_init (LrgVoxelLighting *self)
{
	self->add.nodes = g_array_new (FALSE, FALSE, sizeof (Node));
	self->rem.nodes = g_array_new (FALSE, FALSE, sizeof (Node));
	self->pending = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	self->touched = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	self->emitters = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, (GDestroyNotify) g_array_unref);
	self->light_ids = g_array_new (FALSE, FALSE, sizeof (guint));
	self->opacity = g_new (guint8, LRG_VOXEL_MAX_ID + 1);
	self->emission = g_new0 (guint8, LRG_VOXEL_MAX_ID + 1);
	memset (self->opacity, LRG_VOXEL_LIGHT_MAX, LRG_VOXEL_MAX_ID + 1);
	self->budget = 1u << 20;
	self->open_sky = TRUE;
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgVoxelLighting *
lrg_voxel_lighting_new (LrgVoxelWorld *world)
{
	LrgVoxelLighting *self;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), NULL);

	self = g_object_new (LRG_TYPE_VOXEL_LIGHTING, NULL);
	self->world = g_object_ref (world);
	self->loaded_id = g_signal_connect (world, "chunk-loaded", G_CALLBACK (on_loaded), self);
	self->unloaded_id = g_signal_connect (world, "chunk-unloaded", G_CALLBACK (on_unloaded), self);
	self->changed_id = g_signal_connect (world, "voxel-changed", G_CALLBACK (on_voxel_changed), self);
	lrg_voxel_lighting_relight_all (self);
	return self;
}

LrgVoxelWorld *
lrg_voxel_lighting_get_world (LrgVoxelLighting *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_LIGHTING (self), NULL);

	return self->world;
}

void
lrg_voxel_lighting_set_budget (LrgVoxelLighting *self,
                               guint             updates)
{
	g_return_if_fail (LRG_IS_VOXEL_LIGHTING (self));

	self->budget = MAX (updates, 1024u);
}

guint
lrg_voxel_lighting_get_budget (LrgVoxelLighting *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_LIGHTING (self), 0);

	return self->budget;
}

void
lrg_voxel_lighting_set_open_sky (LrgVoxelLighting *self,
                                 gboolean          open)
{
	g_return_if_fail (LRG_IS_VOXEL_LIGHTING (self));

	self->open_sky = open ? TRUE : FALSE;
}

gboolean
lrg_voxel_lighting_get_open_sky (LrgVoxelLighting *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_LIGHTING (self), FALSE);

	return self->open_sky;
}

typedef struct
{
	gint c[3];
} Coord;

/* compare_top_down:
 * Higher rows first, then by coordinate. */
static gint
compare_top_down (gconstpointer a,
                  gconstpointer b)
{
	const Coord *ca = a;
	const Coord *cb = b;

	if (ca->c[1] != cb->c[1])
		return (ca->c[1] > cb->c[1]) ? -1 : 1;
	if (ca->c[2] != cb->c[2])
		return (ca->c[2] < cb->c[2]) ? -1 : 1;
	if (ca->c[0] != cb->c[0])
		return (ca->c[0] < cb->c[0]) ? -1 : 1;
	return 0;
}

guint
lrg_voxel_lighting_update (LrgVoxelLighting *self)
{
	guint done = 0;
	Node  n;

	g_return_val_if_fail (LRG_IS_VOXEL_LIGHTING (self), 0);

	refresh_tables (self);

	/* light waiting chunks, top rows first, while the budget lasts */
	if (g_hash_table_size (self->pending) > 0)
	{
		g_autoptr(GArray) order = g_array_new (FALSE, FALSE, sizeof (Coord));
		GHashTableIter iter;
		gpointer       k;
		guint          i;

		g_hash_table_iter_init (&iter, self->pending);
		while (g_hash_table_iter_next (&iter, &k, NULL))
		{
			Coord c;

			lrg_voxel_chunk_key_unpack (*(gint64 *) k, &c.c[0], &c.c[1], &c.c[2]);
			g_array_append_val (order, c);
		}
		g_array_sort (order, compare_top_down);
		for (i = 0; i < order->len && done < self->budget; i++)
		{
			const Coord *c = &g_array_index (order, Coord, i);

			light_chunk (self, c->c[0], c->c[1], c->c[2]);
			done += 4096;
		}
	}

	/* darkening first, then spreading */
	while (done < self->budget && queue_pop (&self->rem, &n))
	{
		run_removal (self, &n);
		done++;
	}
	while (done < self->budget && queue_len (&self->rem) == 0 && queue_pop (&self->add, &n))
	{
		run_addition (self, &n);
		done++;
	}

	/* settled: every chunk that changed (and its neighbours) re-meshes */
	if (lrg_voxel_lighting_is_idle (self) && g_hash_table_size (self->touched) > 0)
	{
		g_autoptr(GHashTable) marks = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
		GHashTableIter iter;
		gpointer       k;

		g_hash_table_iter_init (&iter, self->touched);
		while (g_hash_table_iter_next (&iter, &k, NULL))
		{
			gint c[3];
			guint d;

			lrg_voxel_chunk_key_unpack (*(gint64 *) k, &c[0], &c[1], &c[2]);
			set_add (marks, *(gint64 *) k);
			for (d = 0; d < 6; d++)
				set_add (marks, lrg_voxel_chunk_key (c[0] + dirs[d][0], c[1] + dirs[d][1], c[2] + dirs[d][2]));
		}
		g_hash_table_remove_all (self->touched);
		lrg_voxel_world_begin_batch (self->world);
		g_hash_table_iter_init (&iter, marks);
		while (g_hash_table_iter_next (&iter, &k, NULL))
		{
			gint c[3];

			lrg_voxel_chunk_key_unpack (*(gint64 *) k, &c[0], &c[1], &c[2]);
			lrg_voxel_world_mark_dirty (self->world, c[0], c[1], c[2]);
		}
		lrg_voxel_world_end_batch (self->world);
	}
	self->processed += done;
	self->last_update = done;
	return done;
}

gboolean
lrg_voxel_lighting_is_idle (LrgVoxelLighting *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_LIGHTING (self), TRUE);

	return g_hash_table_size (self->pending) == 0 && queue_len (&self->add) == 0 && queue_len (&self->rem) == 0;
}

void
lrg_voxel_lighting_light_all (LrgVoxelLighting *self)
{
	g_return_if_fail (LRG_IS_VOXEL_LIGHTING (self));

	do
		lrg_voxel_lighting_update (self);
	while (!lrg_voxel_lighting_is_idle (self) || g_hash_table_size (self->touched) > 0);
}

void
lrg_voxel_lighting_relight_all (LrgVoxelLighting *self)
{
	g_autoptr(GArray) coords = NULL;
	guint i;

	g_return_if_fail (LRG_IS_VOXEL_LIGHTING (self));

	coords = lrg_voxel_world_get_chunk_coords (self->world);
	g_array_set_size (self->add.nodes, 0);
	self->add.head = 0;
	g_array_set_size (self->rem.nodes, 0);
	self->rem.head = 0;
	g_hash_table_remove_all (self->emitters);
	for (i = 0; i + 2 < coords->len; i += 3)
	{
		gint           cx = g_array_index (coords, gint, i);
		gint           cy = g_array_index (coords, gint, i + 1);
		gint           cz = g_array_index (coords, gint, i + 2);
		LrgVoxelChunk *chunk = lrg_voxel_world_get_chunk (self->world, cx, cy, cz);

		lrg_voxel_chunk_drop_light (chunk);
		set_add (self->pending, lrg_voxel_chunk_key (cx, cy, cz));
	}
	forget_cache (self);
}

static gint
compare_emitter (gconstpointer a,
                 gconstpointer b)
{
	const LrgVoxelEmitter *ea = a;
	const LrgVoxelEmitter *eb = b;

	if (ea->distance != eb->distance)
		return (ea->distance < eb->distance) ? -1 : 1;
	if (ea->z != eb->z)
		return (ea->z < eb->z) ? -1 : 1;
	if (ea->y != eb->y)
		return (ea->y < eb->y) ? -1 : 1;
	return (ea->x < eb->x) ? -1 : (ea->x > eb->x) ? 1 : 0;
}

GArray *
lrg_voxel_lighting_get_emitters (LrgVoxelLighting *self,
                                 gdouble           x,
                                 gdouble           y,
                                 gdouble           z,
                                 gdouble           radius,
                                 guint             max)
{
	GArray        *out;
	GHashTableIter iter;
	gpointer       k;
	gpointer       v;
	gdouble        s;

	g_return_val_if_fail (LRG_IS_VOXEL_LIGHTING (self), NULL);

	refresh_tables (self);
	out = g_array_new (FALSE, FALSE, sizeof (LrgVoxelEmitter));
	s = (gdouble) lrg_voxel_world_get_voxel_size (self->world);
	g_hash_table_iter_init (&iter, self->emitters);
	while (g_hash_table_iter_next (&iter, &k, &v))
	{
		GArray        *list = v;
		LrgVoxelChunk *chunk;
		gint           c[3];
		guint          i;

		lrg_voxel_chunk_key_unpack (*(gint64 *) k, &c[0], &c[1], &c[2]);
		chunk = lrg_voxel_world_get_chunk (self->world, c[0], c[1], c[2]);
		if (chunk == NULL)
			continue;
		for (i = 0; i < list->len; i++)
		{
			guint           idx = g_array_index (list, guint, i);
			LrgVoxelEmitter e;
			gdouble         dx;
			gdouble         dy;
			gdouble         dz;

			e.x = c[0] * 32 + (gint) (idx & 31);
			e.y = c[1] * 32 + (gint) ((idx >> 5) & 31);
			e.z = c[2] * 32 + (gint) (idx >> 10);
			e.id = lrg_voxel_chunk_get (chunk, idx & 31, (idx >> 5) & 31, idx >> 10);
			e.level = self->emission[e.id];
			if (e.level == 0)
				continue;
			dx = (e.x + 0.5) * s - x;
			dy = (e.y + 0.5) * s - y;
			dz = (e.z + 0.5) * s - z;
			e.distance = (gfloat) sqrt (dx * dx + dy * dy + dz * dz);
			if (e.distance <= radius)
				g_array_append_val (out, e);
		}
	}
	g_array_sort (out, compare_emitter);
	if (out->len > max)
		g_array_set_size (out, max);
	return out;
}

guint
lrg_voxel_lighting_sync_light_set (LrgVoxelLighting *self,
                                   LrgLightSet      *lights,
                                   gdouble           x,
                                   gdouble           y,
                                   gdouble           z,
                                   guint             max,
                                   gfloat            intensity)
{
	g_autoptr(GArray) near = NULL;
	gdouble s;
	guint   i;

	g_return_val_if_fail (LRG_IS_VOXEL_LIGHTING (self), 0);
	g_return_val_if_fail (LRG_IS_LIGHT_SET (lights), 0);

	/* drop the lights this call added last time */
	if (self->light_set == lights)
		for (i = 0; i < self->light_ids->len; i++)
			lrg_light_set_remove_point_light (lights, g_array_index (self->light_ids, guint, i));
	g_array_set_size (self->light_ids, 0);
	if (self->light_set != lights)
	{
		if (self->light_set != NULL)
			g_object_remove_weak_pointer (G_OBJECT (self->light_set), (gpointer *) &self->light_set);
		self->light_set = lights;
		g_object_add_weak_pointer (G_OBJECT (lights), (gpointer *) &self->light_set);
	}
	if (max == 0)
		return 0;

	s = (gdouble) lrg_voxel_world_get_voxel_size (self->world);
	near = lrg_voxel_lighting_get_emitters (self, x, y, z, G_MAXDOUBLE, max);
	for (i = 0; i < near->len; i++)
	{
		const LrgVoxelEmitter *e = &g_array_index (near, LrgVoxelEmitter, i);
		g_autoptr(GrlColor)    color = NULL;
		guint8                 rgba[4];
		guint                  id;

		lrg_voxel_block_registry_get_color (lrg_voxel_world_get_registry (self->world), e->id, rgba);
		color = grl_color_new (rgba[0], rgba[1], rgba[2], 255);
		id = lrg_light_set_add_point_light (lights, (e->x + 0.5) * s, (e->y + 0.5) * s, (e->z + 0.5) * s, color,
		                                    (gfloat) ((e->level + 1) * s));
		lrg_light_set_set_point_light_intensity (lights, id, intensity);
		g_array_append_val (self->light_ids, id);
	}
	return self->light_ids->len;
}

void
lrg_voxel_lighting_get_stats (LrgVoxelLighting      *self,
                              LrgVoxelLightingStats *out_stats)
{
	g_autoptr(GArray) coords = NULL;
	GHashTableIter iter;
	gpointer       v;
	guint          i;

	g_return_if_fail (LRG_IS_VOXEL_LIGHTING (self));
	g_return_if_fail (out_stats != NULL);

	memset (out_stats, 0, sizeof (*out_stats));
	coords = lrg_voxel_world_get_chunk_coords (self->world);
	for (i = 0; i + 2 < coords->len; i += 3)
	{
		LrgVoxelChunk *chunk = lrg_voxel_world_get_chunk (self->world, g_array_index (coords, gint, i),
		                                                  g_array_index (coords, gint, i + 1),
		                                                  g_array_index (coords, gint, i + 2));
		gint64 key = lrg_voxel_chunk_key (g_array_index (coords, gint, i), g_array_index (coords, gint, i + 1),
		                                  g_array_index (coords, gint, i + 2));

		if (lrg_voxel_chunk_has_light (chunk) && !g_hash_table_contains (self->pending, &key))
			out_stats->lit_chunks++;
	}
	out_stats->pending_chunks = g_hash_table_size (self->pending);
	out_stats->queued = queue_len (&self->add) + queue_len (&self->rem);
	out_stats->processed = self->processed;
	out_stats->last_update = self->last_update;
	g_hash_table_iter_init (&iter, self->emitters);
	while (g_hash_table_iter_next (&iter, NULL, &v))
		out_stats->emitters += ((GArray *) v)->len;
}
