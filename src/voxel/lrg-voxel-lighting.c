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
 *
 * Threaded mode (0.22, lrg_voxel_lighting_set_threaded()): the same
 * algorithm runs on a thread of its own, on a mirror world it owns. The
 * world's thread forwards chunk loads (copies without light), unloads and
 * voxel edits as commands; the light thread applies them, lights until it
 * settles and hands back each relit chunk's light array and emitter list,
 * which update() copies into the world's chunks (marking them dirty for
 * meshing). A chunk replaced since a result was made (its insert serial
 * differs) drops that result. The world's thread then spends a memcpy per
 * relit chunk instead of the flood fill itself.
 *
 * State-dependent emission (0.29): a block with an emission condition
 * (lrg_voxel_block_registry_set_emission_state()) emits only while its
 * voxel's state meets it, so every place that reads the emission table
 * asks emission_in() / emission_for() with the voxel's state, and
 * #LrgVoxelWorld::voxel-state-changed relights a voxel whose emission
 * turned on or off. The chunk emitter lists hold the voxels emitting
 * now, which is how a state change tells whether anything changed. The
 * light thread's mirror gets states with every edit (CMD_SET carries the
 * state, CMD_STATE a state change), and relights there the same way.
 * The state handler is connected only while the registry has a
 * conditional emitter (refresh_tables()), so without one a state change
 * costs lighting nothing at all; every voxel edit refreshes the tables
 * first, so a lamp placed after its block was registered is followed.
 *
 * Waterlogged cells (0.32): a box block sharing its cell with a fluid
 * dims and lights its cell as that fluid does (the larger opacity and
 * emission of the two): water around a fence post dims the light under
 * it, lava in a grate glows. cell_opacity() and cell_emission() read
 * the chunk's side store, and #LrgVoxelWorld::voxel-fluid-changed
 * relights a cell whose fluid came or went (CMD_FLUID on the light
 * thread's mirror).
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

/* threaded mode: what the world's thread asks of the light thread */
typedef enum
{
	CMD_INSERT,     /* chunk (a copy without light), serial */
	CMD_REMOVE,
	CMD_SET,        /* p, id, state */
	CMD_STATE,      /* p, state (0.29: only for conditionally emitting blocks) */
	CMD_FLUID,      /* p, id, state (0.32: a waterlogged cell's fluid) */
	CMD_REGISTRY,   /* registry (a copy) */
	CMD_RELIGHT,
	CMD_OPEN_SKY,   /* flag */
	CMD_QUIT
} CmdKind;

typedef struct
{
	CmdKind                kind;
	gint                   c[3];
	gint                   p[3];
	guint16                id;
	guint16                state;
	guint                  serial;
	gboolean               flag;
	LrgVoxelChunk         *chunk;
	LrgVoxelBlockRegistry *registry;
} Cmd;

/* what the light thread hands back for one relit chunk */
typedef struct
{
	gint64  key;
	gint    c[3];
	guint   serial;   /* the insert serial of the mirror chunk it came from */
	guint8 *light;    /* LRG_VOXEL_CHUNK_VOLUME bytes */
	GArray *emitters; /* (nullable) local indices of emitting voxels */
} LightResult;

typedef struct
{
	GThread          *thread;
	GAsyncQueue      *cmds;       /* Cmd* */
	GAsyncQueue      *results;    /* LightResult* */
	gint              inflight;   /* atomic: commands not yet settled and published */
	gint              queued;     /* atomic: the inner queues' length, for stats */
	LrgVoxelWorld    *mirror;     /* light thread only */
	LrgVoxelLighting *inner;      /* light thread only */
	GHashTable       *serials;    /* light thread only: gint64* key -> GUINT serial */
} Worker;

struct _LrgVoxelLighting
{
	GObject        parent_instance;

	LrgVoxelWorld *world;
	gulong         loaded_id;
	gulong         unloaded_id;
	gulong         changed_id;
	gulong         state_changed_id;
	gulong         fluid_changed_id;  /* 0.32 */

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
	guint16       *emission_mask;   /* 0.29: per id below table_count; 0 = unconditional */
	guint16       *emission_value;
	guint          table_count;
	gboolean       any_conditional; /* some emitting id has an emission condition */
	gboolean       any_fluid_emits; /* 0.32: some fluid emits (a waterlogged cell may glow) */
	LrgVoxelBlockRegistry *table_registry;
	guint64        table_revision;

	/* one-entry chunk cache for the queues */
	gint64         cache_key;
	LrgVoxelChunk *cache_chunk;

	/* threaded mode (0.22) */
	Worker        *worker;        /* NULL: light on the world's thread */
	GHashTable    *serials;       /* gint64* key -> GUINT insert serial (world's thread) */
	guint          next_serial;
	guint64        sent_registry_revision;
	LrgVoxelBlockRegistry *sent_registry;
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

static void on_state_changed (LrgVoxelWorld *world,
                              gint           x,
                              gint           y,
                              gint           z,
                              guint          old_state,
                              guint          new_state,
                              gpointer       user_data);

/* refresh_tables:
 * Copies the registry's opacity and emission when it changed. The
 * world's voxel-state-changed handler is connected only while some block
 * emits conditionally: the world emits that signal only when a handler
 * is connected, so state changes (fluid levels, facings) stay free for
 * every other registry. */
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
	self->emission_mask = g_renew (guint16, self->emission_mask, MAX (n, 1u));
	self->emission_value = g_renew (guint16, self->emission_value, MAX (n, 1u));
	self->table_count = n;
	self->any_conditional = FALSE;
	self->any_fluid_emits = FALSE;
	for (i = 0; i < n; i++)
	{
		/* 0.31: a box block fills only part of its cell, so it never
		 * blocks light: a full opacity (the opaque mode's default) counts
		 * as 0, like air; a lower one set on purpose (a tinted shade) is
		 * kept */
		self->opacity[i] = (e[i].shape == LRG_VOXEL_SHAPE_BOXES && e[i].opacity >= LRG_VOXEL_LIGHT_MAX)
		                   ? 0 : e[i].opacity;
		self->emission[i] = e[i].emission;
		self->emission_mask[i] = e[i].emission_mask;
		self->emission_value[i] = e[i].emission_value;
		if (e[i].emission_mask != 0 && e[i].emission > 0)
			self->any_conditional = TRUE;
		if (e[i].fluid && e[i].emission > 0)
			self->any_fluid_emits = TRUE;
	}
	if (self->any_conditional && self->state_changed_id == 0)
		self->state_changed_id = g_signal_connect (self->world, "voxel-state-changed",
		                                           G_CALLBACK (on_state_changed), self);
	else if (!self->any_conditional && self->state_changed_id != 0)
		g_clear_signal_handler (&self->state_changed_id, self->world);
}

/* conditional:
 * Whether what @id emits depends on its voxel's state (0.29). */
static inline gboolean
conditional (LrgVoxelLighting *self,
             guint16           id)
{
	return self->any_conditional && id < self->table_count && self->emission_mask[id] != 0 &&
	       self->emission[id] > 0;
}

/* emission_for:
 * The block light a voxel of @id in @state emits. */
static inline guint8
emission_for (LrgVoxelLighting *self,
              guint16           id,
              guint16           state)
{
	if (!conditional (self, id))
		return self->emission[id];
	return (((guint) state & self->emission_mask[id]) == self->emission_value[id]) ? self->emission[id] : 0;
}

/* emission_in:
 * The block light the voxel at local index @idx of @chunk (holding @id)
 * emits; reads the state only for conditional blocks. */
static inline guint8
emission_in (LrgVoxelLighting *self,
             LrgVoxelChunk    *chunk,
             guint             idx,
             guint16           id)
{
	if (!conditional (self, id))
		return self->emission[id];
	return emission_for (self, id, lrg_voxel_chunk_get_state (chunk, idx & 31, (idx >> 5) & 31, idx >> 10));
}

/* cell_fluid:
 * The fluid a waterlogged cell (local index @idx of @chunk) holds beside
 * its block, or AIR (0.32). */
static inline guint16
cell_fluid (LrgVoxelChunk *chunk,
            guint          idx,
            guint16       *out_state)
{
	guint16 fluid = LRG_VOXEL_AIR;

	*out_state = 0;
	if (lrg_voxel_chunk_get_fluid_count (chunk) > 0)
		lrg_voxel_chunk_get_fluid (chunk, idx & 31, (idx >> 5) & 31, idx >> 10, &fluid, out_state);
	return fluid;
}

/* cell_opacity:
 * The light opacity of the cell holding @id: its block's, or (0.32) the
 * larger of it and its waterlogged fluid's. */
static inline guint
cell_opacity (LrgVoxelLighting *self,
              LrgVoxelChunk    *chunk,
              guint             idx,
              guint16           id)
{
	guint   op = self->opacity[id];
	guint16 state;
	guint16 fluid;

	if (op >= LRG_VOXEL_LIGHT_MAX)
		return op;
	fluid = cell_fluid (chunk, idx, &state);
	return (fluid != LRG_VOXEL_AIR) ? MAX (op, (guint) self->opacity[fluid]) : op;
}

/* cell_emission:
 * What the cell holding @id emits: its block, or (0.32) the brighter of
 * it and its waterlogged fluid. */
static inline guint8
cell_emission (LrgVoxelLighting *self,
               LrgVoxelChunk    *chunk,
               guint             idx,
               guint16           id)
{
	guint8  em = emission_in (self, chunk, idx, id);
	guint16 state;
	guint16 fluid;

	if (!self->any_fluid_emits)
		return em;
	fluid = cell_fluid (chunk, idx, &state);
	return (fluid != LRG_VOXEL_AIR) ? MAX (em, emission_for (self, fluid, state)) : em;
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
			guint8  em = (n->ch == CH_BLOCK) ? cell_emission (self, chunk, idx, id) : 0;

			light[idx] = put_ch (light[idx], n->ch, 0);
			touch (self, x, y, z);
			queue_push (&self->rem, x, y, z, n->ch, nv);
			/* an emitter keeps its own light: spread it again */
			if (em > 0)
			{
				light[idx] = put_ch (light[idx], CH_BLOCK, em);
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
		op = cell_opacity (self, nchunk, nidx, id);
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
	g_autofree guint16 *states = NULL;
	g_autofree guint8  *op = NULL;
	g_autofree guint8  *em = NULL;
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

	/* fast paths: one id throughout (an id that may emit, conditionally
	 * or not, takes the full path, which reads the states) */
	if (lrg_voxel_chunk_is_uniform (chunk, &uniform) && self->emission[uniform] == 0 &&
	    lrg_voxel_chunk_get_fluid_count (chunk) == 0 &&
	    (self->opacity[uniform] >= LRG_VOXEL_LIGHT_MAX || (self->opacity[uniform] == 0 && all_open)))
		memset (light, (self->opacity[uniform] == 0) ? 0xf0 : 0x00, LRG_VOXEL_CHUNK_VOLUME);
	else
	{
		ids = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
		lrg_voxel_chunk_copy_ids (chunk, ids);
		/* states only when some block's emission depends on them */
		if (self->any_conditional && lrg_voxel_chunk_has_state (chunk))
		{
			states = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
			lrg_voxel_chunk_copy_states (chunk, states);
		}
		memset (light, 0, LRG_VOXEL_CHUNK_VOLUME);

		/* per-cell opacity and emission: the ids', and (0.32) where a box
		 * block is waterlogged its fluid's when larger */
		op = g_new (guint8, LRG_VOXEL_CHUNK_VOLUME);
		em = g_new (guint8, LRG_VOXEL_CHUNK_VOLUME);
		{
			const guint16 *fl;
			guint          n_fl;
			guint          i;

			for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
			{
				op[i] = self->opacity[ids[i]];
				em[i] = emission_for (self, ids[i], (states != NULL) ? states[i] : 0);
			}
			fl = lrg_voxel_chunk_peek_fluids (chunk, &n_fl);
			for (i = 0; i < n_fl; i++)
			{
				guint   idx = fl[i * 3];
				guint16 fid = fl[i * 3 + 1];

				op[idx] = MAX (op[idx], self->opacity[fid]);
				em[idx] = MAX (em[idx], emission_for (self, fid, fl[i * 3 + 2]));
			}
		}

		/* columns: full sky light down to the first cell that dims it */
		for (z = 0; z < 32; z++)
			for (x = 0; x < 32; x++)
			{
				gboolean open = (incoming[x + 32 * z] == LRG_VOXEL_LIGHT_MAX);

				for (y = 32; y > 0 && open; y--)
				{
					guint idx = lrg_voxel_chunk_index (x, y - 1, z);

					if (op[idx] != 0)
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
					guint e = em[idx];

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
							if (op[nidx] < LRG_VOXEL_LIGHT_MAX && (light[nidx] >> 4) < 14)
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

/* ==========================================================================
 * Threaded mode (0.22)
 * ========================================================================== */

static void
cmd_free (Cmd *cmd)
{
	g_clear_object (&cmd->chunk);
	g_clear_object (&cmd->registry);
	g_free (cmd);
}

static void
result_free (LightResult *r)
{
	g_free (r->light);
	g_clear_pointer (&r->emitters, g_array_unref);
	g_free (r);
}

/* send:
 * Hands a command to the light thread (world's thread). */
static void
send (LrgVoxelLighting *self,
      Cmd              *cmd)
{
	g_atomic_int_inc (&self->worker->inflight);
	g_async_queue_push (self->worker->cmds, cmd);
}

/* send_registry:
 * A copy of the world's registry when it changed since the last one sent:
 * opacity and emission come from it. */
static void
send_registry (LrgVoxelLighting *self)
{
	LrgVoxelBlockRegistry *reg = lrg_voxel_world_get_registry (self->world);
	Cmd *cmd;

	if (reg == self->sent_registry && lrg_voxel_block_registry_get_revision (reg) == self->sent_registry_revision)
		return;
	self->sent_registry = reg;
	self->sent_registry_revision = lrg_voxel_block_registry_get_revision (reg);
	cmd = g_new0 (Cmd, 1);
	cmd->kind = CMD_REGISTRY;
	cmd->registry = lrg_voxel_block_registry_copy (reg);
	send (self, cmd);
}

/* send_insert:
 * A chunk the light thread must (re)light: a copy without light, under a
 * new serial so results for its older versions are dropped. */
static void
send_insert (LrgVoxelLighting *self,
             gint              cx,
             gint              cy,
             gint              cz,
             LrgVoxelChunk    *chunk)
{
	Cmd    *cmd = g_new0 (Cmd, 1);
	gint64 *k = g_new (gint64, 1);

	send_registry (self);
	cmd->kind = CMD_INSERT;
	cmd->c[0] = cx;
	cmd->c[1] = cy;
	cmd->c[2] = cz;
	cmd->chunk = lrg_voxel_chunk_copy (chunk);
	lrg_voxel_chunk_drop_light (cmd->chunk);
	if (++self->next_serial == 0)
		self->next_serial = 1;
	cmd->serial = self->next_serial;
	*k = lrg_voxel_chunk_key (cx, cy, cz);
	g_hash_table_replace (self->serials, k, GUINT_TO_POINTER (cmd->serial));
	send (self, cmd);
}

/* worker_apply:
 * The light thread applies one command to its mirror world; the inner
 * lighting follows through the mirror's signals. */
static void
worker_apply (Worker *w,
              Cmd    *cmd)
{
	gint64 key = lrg_voxel_chunk_key (cmd->c[0], cmd->c[1], cmd->c[2]);

	switch (cmd->kind)
	{
	case CMD_INSERT:
		{
			gint64 *k = g_new (gint64, 1);

			*k = key;
			lrg_voxel_world_insert_chunk (w->mirror, cmd->c[0], cmd->c[1], cmd->c[2], cmd->chunk);
			g_hash_table_replace (w->serials, k, GUINT_TO_POINTER (cmd->serial));
			break;
		}
	case CMD_REMOVE:
		lrg_voxel_world_remove_chunk (w->mirror, cmd->c[0], cmd->c[1], cmd->c[2]);
		g_hash_table_remove (w->serials, &key);
		break;
	case CMD_SET:
		/* only into a chunk the mirror holds (an edit can race its load) */
		{
			gint c[3];

			lrg_voxel_world_to_chunk (cmd->p[0], cmd->p[1], cmd->p[2], &c[0], &c[1], &c[2], NULL, NULL, NULL);
			if (lrg_voxel_world_has_chunk (w->mirror, c[0], c[1], c[2]))
				lrg_voxel_world_set_voxel_full (w->mirror, cmd->p[0], cmd->p[1], cmd->p[2], cmd->id,
				                                cmd->state);
			break;
		}
	case CMD_STATE:
		/* the inner lighting relights from the mirror's state signal */
		{
			gint c[3];

			lrg_voxel_world_to_chunk (cmd->p[0], cmd->p[1], cmd->p[2], &c[0], &c[1], &c[2], NULL, NULL, NULL);
			refresh_tables (w->inner);
			if (lrg_voxel_world_has_chunk (w->mirror, c[0], c[1], c[2]))
				lrg_voxel_world_set_state (w->mirror, cmd->p[0], cmd->p[1], cmd->p[2], cmd->state);
			break;
		}
	case CMD_FLUID:
		/* 0.32: the inner lighting relights from the mirror's fluid signal */
		{
			gint c[3];

			lrg_voxel_world_to_chunk (cmd->p[0], cmd->p[1], cmd->p[2], &c[0], &c[1], &c[2], NULL, NULL, NULL);
			if (lrg_voxel_world_has_chunk (w->mirror, c[0], c[1], c[2]))
				lrg_voxel_world_set_fluid (w->mirror, cmd->p[0], cmd->p[1], cmd->p[2], cmd->id, cmd->state);
			break;
		}
	case CMD_REGISTRY:
		lrg_voxel_world_set_registry (w->mirror, cmd->registry);
		break;
	case CMD_RELIGHT:
		lrg_voxel_lighting_relight_all (w->inner);
		break;
	case CMD_OPEN_SKY:
		lrg_voxel_lighting_set_open_sky (w->inner, cmd->flag);
		break;
	case CMD_QUIT:
	default:
		break;
	}
}

/* worker_publish:
 * Once the inner lighting has settled, every mirror chunk it marked
 * (relit chunks and their neighbours) goes back with its light and its
 * emitters. Chunks still without light are skipped: they come back once
 * lit. */
static void
worker_publish (Worker *w)
{
	g_autoptr(GArray) dirty = lrg_voxel_world_take_dirty_chunks (w->mirror);
	guint i;

	for (i = 0; i + 2 < dirty->len; i += 3)
	{
		LightResult   *r;
		LrgVoxelChunk *chunk;
		GArray        *emit;
		gint           c[3];

		c[0] = g_array_index (dirty, gint, i);
		c[1] = g_array_index (dirty, gint, i + 1);
		c[2] = g_array_index (dirty, gint, i + 2);
		chunk = lrg_voxel_world_get_chunk (w->mirror, c[0], c[1], c[2]);
		if (chunk == NULL || !lrg_voxel_chunk_has_light (chunk))
			continue;
		r = g_new0 (LightResult, 1);
		r->key = lrg_voxel_chunk_key (c[0], c[1], c[2]);
		memcpy (r->c, c, sizeof (c));
		r->serial = GPOINTER_TO_UINT (g_hash_table_lookup (w->serials, &r->key));
		r->light = g_memdup2 (lrg_voxel_chunk_get_light_data (chunk), LRG_VOXEL_CHUNK_VOLUME);
		emit = g_hash_table_lookup (w->inner->emitters, &r->key);
		if (emit != NULL && emit->len > 0)
		{
			r->emitters = g_array_sized_new (FALSE, FALSE, sizeof (guint), emit->len);
			g_array_append_vals (r->emitters, emit->data, emit->len);
		}
		g_async_queue_push (w->results, r);
	}
}

/* worker_main:
 * The light thread: waits for commands while idle, applies every command
 * that is there, lights in slices (checking for new commands between
 * them) and publishes whenever the inner lighting settles. */
static gpointer
worker_main (gpointer data)
{
	Worker  *w = data;
	gboolean quit = FALSE;
	gint     applied = 0;

	while (!quit)
	{
		Cmd *cmd;

		/* idle: block for the next command; busy: just look */
		cmd = (lrg_voxel_lighting_is_idle (w->inner) && applied == 0)
		      ? g_async_queue_pop (w->cmds) : g_async_queue_try_pop (w->cmds);
		while (cmd != NULL)
		{
			if (cmd->kind == CMD_QUIT)
				quit = TRUE;
			else
				worker_apply (w, cmd);
			cmd_free (cmd);
			applied++;
			cmd = quit ? NULL : g_async_queue_try_pop (w->cmds);
		}
		if (quit)
			break;
		lrg_voxel_lighting_update (w->inner);
		g_atomic_int_set (&w->queued, (gint) (queue_len (&w->inner->add) + queue_len (&w->inner->rem)));
		if (lrg_voxel_lighting_is_idle (w->inner))
		{
			/* settled: one more update marks what changed dirty, then publish */
			lrg_voxel_lighting_update (w->inner);
			worker_publish (w);
			g_atomic_int_add (&w->inflight, -applied);
			applied = 0;
		}
	}
	return NULL;
}

/* worker_stop:
 * Ends the light thread and frees what it held (world's thread). */
static void
worker_stop (LrgVoxelLighting *self)
{
	Worker      *w = self->worker;
	LightResult *r;
	Cmd         *cmd;

	if (w == NULL)
		return;
	cmd = g_new0 (Cmd, 1);
	cmd->kind = CMD_QUIT;
	g_async_queue_push (w->cmds, cmd);
	g_thread_join (w->thread);
	while ((cmd = g_async_queue_try_pop (w->cmds)) != NULL)
		cmd_free (cmd);
	while ((r = g_async_queue_try_pop (w->results)) != NULL)
		result_free (r);
	g_async_queue_unref (w->cmds);
	g_async_queue_unref (w->results);
	g_clear_object (&w->inner);
	g_clear_object (&w->mirror);
	g_hash_table_unref (w->serials);
	g_free (w);
	self->worker = NULL;
	g_hash_table_remove_all (self->serials);
}

/* apply_results:
 * Copies the light the thread sent into the world's chunks (dropping
 * results for chunks replaced or unloaded since) and marks them for
 * meshing. Returns how many it applied. */
static guint
apply_results (LrgVoxelLighting *self)
{
	LightResult *r;
	guint        applied = 0;

	lrg_voxel_world_begin_batch (self->world);
	while ((r = g_async_queue_try_pop (self->worker->results)) != NULL)
	{
		LrgVoxelChunk *chunk = lrg_voxel_world_get_chunk (self->world, r->c[0], r->c[1], r->c[2]);

		if (chunk != NULL && GPOINTER_TO_UINT (g_hash_table_lookup (self->serials, &r->key)) == r->serial)
		{
			memcpy (lrg_voxel_chunk_get_light_data (chunk), r->light, LRG_VOXEL_CHUNK_VOLUME);
			if (r->emitters != NULL)
			{
				gint64 *k = g_new (gint64, 1);

				*k = r->key;
				g_hash_table_replace (self->emitters, k, g_steal_pointer (&r->emitters));
			}
			else
				g_hash_table_remove (self->emitters, &r->key);
			lrg_voxel_world_mark_dirty (self->world, r->c[0], r->c[1], r->c[2]);
			applied++;
		}
		result_free (r);
	}
	lrg_voxel_world_end_batch (self->world);
	forget_cache (self);
	return applied;
}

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
	if (self->worker != NULL)
	{
		if (chunk != NULL)
			send_insert (self, cx, cy, cz, chunk);
		g_hash_table_remove (self->emitters, &key);
		return;
	}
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

	if (self->worker != NULL)
	{
		Cmd *cmd = g_new0 (Cmd, 1);

		cmd->kind = CMD_REMOVE;
		cmd->c[0] = cx;
		cmd->c[1] = cy;
		cmd->c[2] = cz;
		send (self, cmd);
		g_hash_table_remove (self->serials, &key);
	}
	g_hash_table_remove (self->pending, &key);
	g_hash_table_remove (self->touched, &key);
	g_hash_table_remove (self->emitters, &key);
	forget_cache (self);
}

/* emitter_list_set:
 * Puts the voxel at local index @idx of the chunk holding (x, y, z) in
 * its chunk's emitter list or takes it out. Returns whether that
 * changed anything (the list holds the voxels emitting now). */
static gboolean
emitter_list_set (LrgVoxelLighting *self,
                  gint              x,
                  gint              y,
                  gint              z,
                  guint             idx,
                  gboolean          on)
{
	gint64  key;
	GArray *list;
	gint    c[3];
	guint   i;

	lrg_voxel_world_to_chunk (x, y, z, &c[0], &c[1], &c[2], NULL, NULL, NULL);
	key = lrg_voxel_chunk_key (c[0], c[1], c[2]);
	list = g_hash_table_lookup (self->emitters, &key);
	if (list != NULL)
		for (i = 0; i < list->len; i++)
			if (g_array_index (list, guint, i) == idx)
			{
				if (on)
					return FALSE;
				g_array_remove_index (list, i);
				return TRUE;
			}
	if (!on)
		return FALSE;
	if (list == NULL)
	{
		gint64 *k = g_new (gint64, 1);

		*k = key;
		list = g_array_new (FALSE, FALSE, sizeof (guint));
		g_hash_table_insert (self->emitters, k, list);
	}
	g_array_append_val (list, idx);
	return TRUE;
}

/* relight_cell:
 * Relights one voxel that now holds @id and emits @emit (world's thread
 * when not threaded): darkens it, puts its own glow back and lets its
 * neighbours spread in again. */
static void
relight_cell (LrgVoxelLighting *self,
              gint              x,
              gint              y,
              gint              z,
              guint16           id,
              guint8            emit)
{
	LrgVoxelChunk *chunk;
	guint8        *light;
	guint          idx;
	guint          op;
	guint8         sky;
	guint8         blk;
	guint          d;
	gint           c[3];

	chunk = lit_chunk (self, x, y, z, &idx);
	if (chunk == NULL)
		return;
	op = cell_opacity (self, chunk, idx, id);
	light = lrg_voxel_chunk_get_light_data (chunk);
	sky = light[idx] >> 4;
	blk = light[idx] & 15;

	/* darken the cell, relight it from its neighbours and its own glow */
	light[idx] = 0;
	if (sky > 0)
		queue_push (&self->rem, x, y, z, CH_SKY, sky);
	if (blk > 0)
		queue_push (&self->rem, x, y, z, CH_BLOCK, blk);
	if (emit > 0)
	{
		light[idx] = put_ch (light[idx], CH_BLOCK, emit);
		queue_push (&self->add, x, y, z, CH_BLOCK, 0);
	}
	/* open sky over an unloaded chunk above shines straight in */
	if ((y & LRG_VOXEL_CHUNK_MASK) == LRG_VOXEL_CHUNK_MASK && self->open_sky && op == 0)
	{
		lrg_voxel_world_to_chunk (x, y, z, &c[0], &c[1], &c[2], NULL, NULL, NULL);
		if (lrg_voxel_world_get_chunk (self->world, c[0], c[1] + 1, c[2]) == NULL)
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
	guint             idx;
	guint8            emit;

	/* first in both modes: a registry that gained a conditional emitter
	 * connects voxel-state-changed before this voxel's state can change */
	refresh_tables (self);
	if (self->worker != NULL)
	{
		Cmd *cmd = g_new0 (Cmd, 1);

		/* with the state the voxel has now (set_voxel_full() writes both
		 * before this signal): the mirror must hold it for conditional
		 * emission */
		cmd->kind = CMD_SET;
		cmd->p[0] = x;
		cmd->p[1] = y;
		cmd->p[2] = z;
		cmd->id = (guint16) new_id;
		cmd->state = lrg_voxel_world_get_state (world, x, y, z);
		send (self, cmd);
		return;
	}
	chunk = lit_chunk (self, x, y, z, &idx);
	if (chunk == NULL)
		return;
	emit = cell_emission (self, chunk, idx, (guint16) new_id);
	relight_cell (self, x, y, z, (guint16) new_id, emit);

	/* the chunk's emitter list (a glowing fluid may have been waterlogged
	 * in the old block's cell, or be in the new one's) */
	if (self->emission[old_id] > 0 || self->emission[new_id] > 0 || emit > 0 || self->any_fluid_emits)
		emitter_list_set (self, x, y, z, idx, emit > 0);
}

/* on_fluid_changed:
 * The fluid of a waterlogged cell came, went or changed (0.32): the
 * cell's opacity and emission follow its fluid, so it relights like a
 * changed voxel. */
static void
on_fluid_changed (LrgVoxelWorld *world,
                  gint           x,
                  gint           y,
                  gint           z,
                  guint          old_fluid,
                  guint          new_fluid,
                  gpointer       user_data)
{
	LrgVoxelLighting *self = user_data;
	LrgVoxelChunk    *chunk;
	guint16           id;
	guint16           state;
	guint             idx;
	guint8            emit;

	refresh_tables (self);
	if (self->worker != NULL)
	{
		Cmd *cmd = g_new0 (Cmd, 1);

		lrg_voxel_world_get_fluid (world, x, y, z, NULL, &state);
		cmd->kind = CMD_FLUID;
		cmd->p[0] = x;
		cmd->p[1] = y;
		cmd->p[2] = z;
		cmd->id = (guint16) new_fluid;
		cmd->state = state;
		send (self, cmd);
		return;
	}
	chunk = lit_chunk (self, x, y, z, &idx);
	if (chunk == NULL)
		return;
	id = lrg_voxel_chunk_get (chunk, idx & 31, (idx >> 5) & 31, idx >> 10);
	emit = cell_emission (self, chunk, idx, id);
	relight_cell (self, x, y, z, id, emit);
	if (self->emission[old_fluid] > 0 || self->emission[new_fluid] > 0 || emit > 0)
		emitter_list_set (self, x, y, z, idx, emit > 0);
}

/* on_state_changed:
 * A voxel's state changed (0.29). Only a block whose emission depends on
 * its state relights, and only when its emission turned on or off; any
 * other state change returns after a revision compare and a flag. */
static void
on_state_changed (LrgVoxelWorld *world,
                  gint           x,
                  gint           y,
                  gint           z,
                  guint          old_state,
                  guint          new_state,
                  gpointer       user_data)
{
	LrgVoxelLighting *self = user_data;
	LrgVoxelChunk    *chunk;
	guint16           id;
	guint             idx;
	guint8            emit;

	refresh_tables (self);
	if (!self->any_conditional)
		return;
	id = lrg_voxel_world_get_voxel (world, x, y, z);
	if (!conditional (self, id))
		return;
	if (self->worker != NULL)
	{
		Cmd *cmd = g_new0 (Cmd, 1);

		cmd->kind = CMD_STATE;
		cmd->p[0] = x;
		cmd->p[1] = y;
		cmd->p[2] = z;
		cmd->state = (guint16) new_state;
		send (self, cmd);
		return;
	}
	chunk = lit_chunk (self, x, y, z, &idx);
	if (chunk == NULL)
		return;
	/* set_voxel_full() changing id and state relit in voxel-changed
	 * already: the emitter list then agrees and nothing is done twice */
	emit = emission_for (self, id, (guint16) new_state);
	if (!emitter_list_set (self, x, y, z, idx, emit > 0))
		return;
	relight_cell (self, x, y, z, id, emit);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_voxel_lighting_dispose (GObject *object)
{
	LrgVoxelLighting *self = LRG_VOXEL_LIGHTING (object);

	worker_stop (self);
	if (self->world != NULL)
	{
		g_clear_signal_handler (&self->loaded_id, self->world);
		g_clear_signal_handler (&self->unloaded_id, self->world);
		g_clear_signal_handler (&self->changed_id, self->world);
		g_clear_signal_handler (&self->state_changed_id, self->world);
		g_clear_signal_handler (&self->fluid_changed_id, self->world);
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
	g_hash_table_unref (self->serials);
	g_array_unref (self->light_ids);
	g_free (self->opacity);
	g_free (self->emission);
	g_free (self->emission_mask);
	g_free (self->emission_value);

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
	self->serials = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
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
	self->fluid_changed_id = g_signal_connect (world, "voxel-fluid-changed", G_CALLBACK (on_fluid_changed), self);
	/* connects voxel-state-changed when the registry needs it */
	refresh_tables (self);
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
	if (self->worker != NULL)
	{
		Cmd *cmd = g_new0 (Cmd, 1);

		cmd->kind = CMD_OPEN_SKY;
		cmd->flag = self->open_sky;
		send (self, cmd);
	}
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

	if (self->worker != NULL)
	{
		send_registry (self);
		refresh_tables (self);
		done = apply_results (self);
		self->last_update = done;
		return done;
	}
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

	if (self->worker != NULL)
		return g_atomic_int_get (&self->worker->inflight) == 0 && g_async_queue_length (self->worker->results) <= 0;
	return g_hash_table_size (self->pending) == 0 && queue_len (&self->add) == 0 && queue_len (&self->rem) == 0;
}

void
lrg_voxel_lighting_light_all (LrgVoxelLighting *self)
{
	g_return_if_fail (LRG_IS_VOXEL_LIGHTING (self));

	if (self->worker != NULL)
	{
		/* wait for the light thread, applying what it sends */
		do
		{
			lrg_voxel_lighting_update (self);
			if (!lrg_voxel_lighting_is_idle (self))
				g_usleep (500);
		}
		while (!lrg_voxel_lighting_is_idle (self));
		lrg_voxel_lighting_update (self);
		return;
	}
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

	if (self->worker != NULL)
	{
		Cmd *cmd = g_new0 (Cmd, 1);

		cmd->kind = CMD_RELIGHT;
		send (self, cmd);
		return;
	}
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
			e.level = emission_in (self, chunk, idx, e.id);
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
	if (self->worker != NULL)
	{
		out_stats->pending_chunks = (guint) MAX (g_atomic_int_get (&self->worker->inflight), 0);
		out_stats->queued = (guint) MAX (g_atomic_int_get (&self->worker->queued), 0);
	}
	out_stats->processed = self->processed;
	out_stats->last_update = self->last_update;
	g_hash_table_iter_init (&iter, self->emitters);
	while (g_hash_table_iter_next (&iter, NULL, &v))
		out_stats->emitters += ((GArray *) v)->len;
}

void
lrg_voxel_lighting_set_threaded (LrgVoxelLighting *self,
                                 gboolean          threaded)
{
	g_autoptr(GArray) coords = NULL;
	Worker *w;
	guint   i;

	g_return_if_fail (LRG_IS_VOXEL_LIGHTING (self));

	threaded = threaded ? TRUE : FALSE;
	if (threaded == (self->worker != NULL))
		return;
	if (!threaded)
	{
		/* back on this thread: what the world holds is lit afresh here */
		worker_stop (self);
		lrg_voxel_lighting_relight_all (self);
		return;
	}

	/* the inner lighting lights everything it gets at once: the thread
	 * slices nothing, it checks for commands between updates */
	w = g_new0 (Worker, 1);
	w->cmds = g_async_queue_new ();
	w->results = g_async_queue_new ();
	w->serials = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	w->mirror = lrg_voxel_world_new ();
	w->inner = lrg_voxel_lighting_new (w->mirror);
	lrg_voxel_lighting_set_budget (w->inner, 1u << 18);
	lrg_voxel_lighting_set_open_sky (w->inner, self->open_sky);
	self->worker = w;
	self->sent_registry = NULL;
	send_registry (self);

	/* what is already here: drop this thread's queues, send every chunk */
	g_array_set_size (self->add.nodes, 0);
	self->add.head = 0;
	g_array_set_size (self->rem.nodes, 0);
	self->rem.head = 0;
	g_hash_table_remove_all (self->pending);
	g_hash_table_remove_all (self->touched);
	coords = lrg_voxel_world_get_chunk_coords (self->world);
	for (i = 0; i + 2 < coords->len; i += 3)
	{
		gint cx = g_array_index (coords, gint, i);
		gint cy = g_array_index (coords, gint, i + 1);
		gint cz = g_array_index (coords, gint, i + 2);

		send_insert (self, cx, cy, cz, lrg_voxel_world_get_chunk (self->world, cx, cy, cz));
	}
	w->thread = g_thread_new ("lrg-voxel-light", worker_main, w);
}

gboolean
lrg_voxel_lighting_get_threaded (LrgVoxelLighting *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_LIGHTING (self), FALSE);

	return self->worker != NULL;
}
