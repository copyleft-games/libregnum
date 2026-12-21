/* lrg-voxel-fluid.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Volumetric voxel fluids.
 *
 * Every fluid cell holds an amount in millibuckets (1000 fills it) in its
 * block state (see lrg-voxel-fluid-types.c). The simulation is a cellular
 * automaton over the cells that are awake; a step computes every flow
 * from the levels the step started with and applies them together, so
 * the order cells are visited in never biases where fluid goes. Fluid is
 * conserved: it only appears from source cells and leaves by evaporation
 * of thin films and by reactions.
 *
 * One step, per awake cell of a fluid whose interval comes up:
 *
 *   reactions   a cell touching a fluid it reacts with turns into the
 *               reaction's product (lava + water: obsidian) at once
 *   layering    a cell over a lighter fluid swaps places with it, so
 *               denser fluids sink and oil floats on water
 *   falling     fluid fills the cell below up to full (thick fluids pour
 *               part of it); a full cell does not press into a full one
 *   pressure    a surface cell (one resting on a full body of its fluid)
 *               searches the body (breadth first, bounded) for open
 *               cells whose level is lower than its own: the far arm of
 *               a U-bend, a hole dug into a dam's side, an air pocket. It
 *               moves fluid straight there, as hydrostatic pressure
 *               would. The search runs once per body and step and the
 *               bodies are remembered per cell, so a lake's whole
 *               surface shares one search.
 *   spreading   the rest evens out with the four side neighbours: each
 *               takes a viscosity-scaled share of the level difference,
 *               more in the direction the fluid already moves
 *               (momentum); cells under the fluid's min level stop
 *               spreading (a film)
 *   overfull    a cell holding more than full (inflows from several
 *               sides) pushes the excess up, else sideways, else down
 *   evaporation thin resting films lose a little per step
 *
 * A cell that changed wakes itself and its six neighbours for the next
 * step; a cell where nothing moved falls asleep, so fluid at rest (an
 * ocean as the generator wrote it: state 0, full and still) costs
 * nothing. A step's cell budget defers the rest of a large flood to
 * later steps. Unloaded cells are walls: fluid never leaves the world
 * the simulation sees.
 *
 * Positions are packed into 64-bit keys (24 bits X, 16 bits Y, 24 bits
 * Z, two's complement): cells beyond X, Z = +-8388607 or Y = +-32767 are
 * ignored. The sets and maps are small open-addressing tables over those
 * keys, so a step allocates almost nothing.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "lrg-voxel-fluid.h"
#include "lrg-voxel-block-registry.h"
#include "lrg-voxel-chunk.h"
#include "lrg-voxel-private.h"
#include "../lrg-log.h"

#define FULL            ((gint) LRG_VOXEL_FLUID_FULL)
#define MAX_AMOUNT      ((gint) LRG_VOXEL_FLUID_MAX_AMOUNT)
#define EMPTY_KEY       (G_MININT64)
#define BODY_MAX_CELLS  (4096)   /* cells one pressure search visits */
#define BODY_TARGETS    (8)      /* lowest open cells a search keeps */
#define PRESSURE_MIN    (40)     /* mB a level must exceed a target's by */
#define PRESSURE_SHARE  (250)    /* the most a surface cell moves per step */
#define MOVE_MIN        (4)      /* mB of inflow that gives a cell a flow */
#define DEFAULT_MAX     (16384)
#define BODY_STEP_MAX   (32768)  /* cells all pressure searches of a step visit */
#define SCAN_FACTOR     (4)      /* awake cells a step looks at per cell it may run */
/* the largest coordinate a sample takes, per axis (inside the key range) */
#define COORD_LIMIT(a)  (((a) == 1) ? 32000.0 : 8388000.0)

static const gint side_dx[4] = { 1, -1, 0, 0 };
static const gint side_dz[4] = { 0, 0, 1, -1 };
static const LrgVoxelFluidFlow side_flow[4] = {
	LRG_VOXEL_FLUID_FLOW_POS_X, LRG_VOXEL_FLUID_FLOW_NEG_X,
	LRG_VOXEL_FLUID_FLOW_POS_Z, LRG_VOXEL_FLUID_FLOW_NEG_Z
};
static const gint around[6][3] = {
	{ 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }
};

/* ==========================================================================
 * Boxed types
 * ========================================================================== */

G_DEFINE_BOXED_TYPE (LrgVoxelFluidChange, lrg_voxel_fluid_change, lrg_voxel_fluid_change_copy,
                     lrg_voxel_fluid_change_free)
G_DEFINE_BOXED_TYPE (LrgVoxelFluidSample, lrg_voxel_fluid_sample, lrg_voxel_fluid_sample_copy,
                     lrg_voxel_fluid_sample_free)

LrgVoxelFluidChange *
lrg_voxel_fluid_change_copy (const LrgVoxelFluidChange *change)
{
	g_return_val_if_fail (change != NULL, NULL);

	return g_memdup2 (change, sizeof (*change));
}

void
lrg_voxel_fluid_change_free (LrgVoxelFluidChange *change)
{
	g_free (change);
}

LrgVoxelFluidSample *
lrg_voxel_fluid_sample_copy (const LrgVoxelFluidSample *sample)
{
	g_return_val_if_fail (sample != NULL, NULL);

	return g_memdup2 (sample, sizeof (*sample));
}

void
lrg_voxel_fluid_sample_free (LrgVoxelFluidSample *sample)
{
	g_free (sample);
}

/* ==========================================================================
 * Keys and a small open-addressing map over them
 * ========================================================================== */

/* key_in_range:
 * Whether a position fits a key (see the file comment). */
static inline gboolean
key_in_range (gint x,
              gint y,
              gint z)
{
	return x > -8388608 && x <= 8388607 && z > -8388608 && z <= 8388607 &&
	       y >= -32768 && y <= 32767;
}

static inline gint64
pack_key (gint x,
          gint y,
          gint z)
{
	return (gint64) ((((guint64) (guint32) x & 0xffffffu) << 40) |
	                 (((guint64) (guint32) y & 0xffffu) << 24) |
	                 ((guint64) (guint32) z & 0xffffffu));
}

static inline void
unpack_key (gint64  key,
            gint   *x,
            gint   *y,
            gint   *z)
{
	guint64 k = (guint64) key;
	guint32 ux = (guint32) ((k >> 40) & 0xffffffu);
	guint32 uy = (guint32) ((k >> 24) & 0xffffu);
	guint32 uz = (guint32) (k & 0xffffffu);

	/* sign-extend the 24- and 16-bit fields */
	*x = (ux & 0x800000u) ? (gint) (ux | 0xff000000u) : (gint) ux;
	*y = (uy & 0x8000u) ? (gint) (uy | 0xffff0000u) : (gint) uy;
	*z = (uz & 0x800000u) ? (gint) (uz | 0xff000000u) : (gint) uz;
}

static inline guint
hash_key (gint64 key)
{
	guint64 h = (guint64) key * G_GUINT64_CONSTANT (0x9e3779b97f4a7c15);

	return (guint) (h >> 32);
}

/* KeyMap:
 * Keys to small values (an index or a flag); EMPTY_KEY marks a free slot.
 * Never shrinks, only clears, so a busy simulation reuses its memory. */
typedef struct
{
	gint64 *keys;
	gint32 *values;
	guint   mask;   /* capacity - 1 (a power of two) */
	guint   count;
} KeyMap;

static void
map_reset (KeyMap *m,
           guint   capacity)
{
	guint i;

	g_free (m->keys);
	g_free (m->values);
	m->keys = g_new (gint64, capacity);
	m->values = g_new (gint32, capacity);
	for (i = 0; i < capacity; i++)
		m->keys[i] = EMPTY_KEY;
	m->mask = capacity - 1;
	m->count = 0;
}

static void
map_init (KeyMap *m)
{
	memset (m, 0, sizeof (*m));
	map_reset (m, 64);
}

static void
map_free (KeyMap *m)
{
	g_clear_pointer (&m->keys, g_free);
	g_clear_pointer (&m->values, g_free);
	m->count = 0;
}

static void
map_clear (KeyMap *m)
{
	guint i;

	if (m->count == 0)
		return;
	for (i = 0; i <= m->mask; i++)
		m->keys[i] = EMPTY_KEY;
	m->count = 0;
}

static gint32 *
map_find (const KeyMap *m,
          gint64        key)
{
	guint i = hash_key (key) & m->mask;

	while (m->keys[i] != EMPTY_KEY)
	{
		if (m->keys[i] == key)
			return &m->values[i];
		i = (i + 1) & m->mask;
	}
	return NULL;
}

static void map_grow (KeyMap *m);

/* map_insert:
 * The value slot of @key, created with @value when missing; *@created
 * (optional) says which. */
static gint32 *
map_insert (KeyMap   *m,
            gint64    key,
            gint32    value,
            gboolean *created)
{
	guint i;

	if ((m->count + 1) * 2 > m->mask + 1)
		map_grow (m);
	i = hash_key (key) & m->mask;
	while (m->keys[i] != EMPTY_KEY)
	{
		if (m->keys[i] == key)
		{
			if (created != NULL)
				*created = FALSE;
			return &m->values[i];
		}
		i = (i + 1) & m->mask;
	}
	m->keys[i] = key;
	m->values[i] = value;
	m->count++;
	if (created != NULL)
		*created = TRUE;
	return &m->values[i];
}

static void
map_grow (KeyMap *m)
{
	gint64 *old_keys = m->keys;
	gint32 *old_values = m->values;
	guint   old_cap = m->mask + 1;
	guint   i;

	m->keys = NULL;
	m->values = NULL;
	map_reset (m, old_cap * 2);
	for (i = 0; i < old_cap; i++)
		if (old_keys[i] != EMPTY_KEY)
			*map_insert (m, old_keys[i], old_values[i], NULL) = old_values[i];
	g_free (old_keys);
	g_free (old_values);
}

/* map_remove:
 * Deletes @key, shifting later entries of its probe run back (linear
 * probing needs no tombstones that way). */
static gboolean
map_remove (KeyMap *m,
            gint64  key)
{
	guint i = hash_key (key) & m->mask;
	guint j;

	while (m->keys[i] != key)
	{
		if (m->keys[i] == EMPTY_KEY)
			return FALSE;
		i = (i + 1) & m->mask;
	}
	m->keys[i] = EMPTY_KEY;
	m->count--;
	j = i;
	for (;;)
	{
		guint home;

		j = (j + 1) & m->mask;
		if (m->keys[j] == EMPTY_KEY)
			break;
		home = hash_key (m->keys[j]) & m->mask;
		/* move j back to i unless its home lies cyclically in (i, j] */
		if ((i <= j) ? (home <= i || home > j) : (home <= i && home > j))
		{
			m->keys[i] = m->keys[j];
			m->values[i] = m->values[j];
			m->keys[j] = EMPTY_KEY;
			i = j;
		}
	}
	return TRUE;
}

/* ==========================================================================
 * The object
 * ========================================================================== */

/* Reaction:
 * A fluid that solidifies on touching another. */
typedef struct
{
	guint16 fluid;
	guint16 touching;
	guint16 product;
	guint16 thin_product;
} Reaction;

/* Delta:
 * What a step does to one cell: the fluid it holds (or is claimed by),
 * the net change of its amount and the inflow by direction of motion
 * (the flow enum, 0 unused), from which its new flow is taken. */
typedef struct
{
	gint64  key;
	gint    base;      /* the cell's amount of @fluid when the step began */
	gint    delta;
	guint16 fluid;
	guint32 inflow[6];
} Delta;

/* Target:
 * An open cell of a body, lower than the surface that found it. */
typedef struct
{
	gint64            key;
	gint              level;   /* y * FULL + amount */
	gint              taken;   /* mB moved into it this step */
	gint              room;    /* FULL - amount */
	LrgVoxelFluidFlow flow;    /* from the body into it */
} Target;

/* Body:
 * The result of one pressure search. */
typedef struct
{
	Target targets[BODY_TARGETS];
	guint  n_targets;
} Body;

struct _LrgVoxelFluidSim
{
	GObject        parent_instance;

	LrgVoxelWorld *world;
	guint          max_cells;
	guint64        tick;
	KeyMap         awake;      /* the awake set */
	GArray        *queue;      /* gint64: awake keys in the order they woke (may hold stale ones) */
	guint          queue_head; /* the next key to look at */
	KeyMap         chunk_awake;/* chunk key -> awake cells in it */
	guint32       *washable;   /* a bit per block id, or NULL */
	GArray        *reactions;  /* Reaction */

	/* per-step scratch, kept to reuse its memory */
	KeyMap         overlay;    /* key -> index into deltas */
	GArray        *deltas;     /* Delta */
	KeyMap         handled;    /* cells a reaction or a swap took */
	KeyMap         body_of;    /* full cell -> index into bodies */
	GArray        *bodies;     /* Body */
	GArray        *search;     /* gint64 keys, the pressure search */
	gint           search_left;/* cells the step's pressure searches may still visit */

	/* the read cache of a step */
	const LrgVoxelBlockEntry *blocks;
	guint          n_blocks;
	LrgVoxelChunk *cache_chunk;
	gint           cache_c[3];
	gboolean       cache_valid;
};

G_DEFINE_FINAL_TYPE (LrgVoxelFluidSim, lrg_voxel_fluid_sim, G_TYPE_OBJECT)

static void
lrg_voxel_fluid_sim_finalize (GObject *object)
{
	LrgVoxelFluidSim *self = LRG_VOXEL_FLUID_SIM (object);

	g_clear_object (&self->world);
	map_free (&self->awake);
	map_free (&self->overlay);
	map_free (&self->handled);
	map_free (&self->body_of);
	g_clear_pointer (&self->washable, g_free);
	g_clear_pointer (&self->reactions, g_array_unref);
	g_clear_pointer (&self->deltas, g_array_unref);
	g_clear_pointer (&self->bodies, g_array_unref);
	g_clear_pointer (&self->search, g_array_unref);
	g_clear_pointer (&self->queue, g_array_unref);
	map_free (&self->chunk_awake);

	G_OBJECT_CLASS (lrg_voxel_fluid_sim_parent_class)->finalize (object);
}

static void
lrg_voxel_fluid_sim_class_init (LrgVoxelFluidSimClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_voxel_fluid_sim_finalize;
}

static void
lrg_voxel_fluid_sim_init (LrgVoxelFluidSim *self)
{
	self->max_cells = DEFAULT_MAX;
	map_init (&self->awake);
	map_init (&self->overlay);
	map_init (&self->handled);
	map_init (&self->body_of);
	self->reactions = g_array_new (FALSE, FALSE, sizeof (Reaction));
	self->deltas = g_array_new (FALSE, FALSE, sizeof (Delta));
	self->bodies = g_array_new (FALSE, FALSE, sizeof (Body));
	self->search = g_array_new (FALSE, FALSE, sizeof (gint64));
	self->queue = g_array_new (FALSE, FALSE, sizeof (gint64));
	map_init (&self->chunk_awake);
}

LrgVoxelFluidSim *
lrg_voxel_fluid_sim_new (LrgVoxelWorld *world)
{
	LrgVoxelFluidSim *self;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), NULL);

	self = g_object_new (LRG_TYPE_VOXEL_FLUID_SIM, NULL);
	self->world = g_object_ref (world);
	return self;
}

LrgVoxelWorld *
lrg_voxel_fluid_sim_get_world (LrgVoxelFluidSim *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_SIM (self), NULL);

	return self->world;
}

void
lrg_voxel_fluid_sim_set_max_cells (LrgVoxelFluidSim *self,
                                   guint             max_cells)
{
	g_return_if_fail (LRG_IS_VOXEL_FLUID_SIM (self));

	self->max_cells = MAX (max_cells, 1u);
}

guint
lrg_voxel_fluid_sim_get_max_cells (LrgVoxelFluidSim *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_SIM (self), 0);

	return self->max_cells;
}

void
lrg_voxel_fluid_sim_set_washable (LrgVoxelFluidSim *self,
                                  guint16           id,
                                  gboolean          washable)
{
	g_return_if_fail (LRG_IS_VOXEL_FLUID_SIM (self));

	if (id == LRG_VOXEL_AIR)
		return;
	if (self->washable == NULL)
	{
		if (!washable)
			return;
		self->washable = g_new0 (guint32, 65536 / 32);
	}
	if (washable)
		self->washable[id >> 5] |= 1u << (id & 31);
	else
		self->washable[id >> 5] &= ~(1u << (id & 31));
}

gboolean
lrg_voxel_fluid_sim_is_washable (LrgVoxelFluidSim *self,
                                 guint16           id)
{
	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_SIM (self), FALSE);

	return self->washable != NULL && (self->washable[id >> 5] & (1u << (id & 31))) != 0;
}

void
lrg_voxel_fluid_sim_add_reaction (LrgVoxelFluidSim *self,
                                  guint16           fluid,
                                  guint16           touching,
                                  guint16           product,
                                  guint16           thin_product)
{
	Reaction r;
	guint    i;

	g_return_if_fail (LRG_IS_VOXEL_FLUID_SIM (self));
	g_return_if_fail (fluid != LRG_VOXEL_AIR && touching != LRG_VOXEL_AIR && fluid != touching);

	for (i = 0; i < self->reactions->len; i++)
	{
		Reaction *e = &g_array_index (self->reactions, Reaction, i);

		if (e->fluid == fluid && e->touching == touching)
		{
			e->product = product;
			e->thin_product = thin_product;
			return;
		}
	}
	r.fluid = fluid;
	r.touching = touching;
	r.product = product;
	r.thin_product = thin_product;
	g_array_append_val (self->reactions, r);
}

/* floor_div:
 * Floor division by the chunk size, for negative coordinates too. */
static inline gint
floor_div (gint v)
{
	return (v >= 0) ? v / LRG_VOXEL_CHUNK_SIZE : -((-v + LRG_VOXEL_CHUNK_SIZE - 1) / LRG_VOXEL_CHUNK_SIZE);
}

/* chunk_key_of:
 * The key of the chunk holding a cell's key. */
static inline gint64
chunk_key_of (gint64 key)
{
	gint x;
	gint y;
	gint z;

	unpack_key (key, &x, &y, &z);
	return pack_key (floor_div (x), floor_div (y), floor_div (z));
}

/* awake_add:
 * Wakes a key: into the set, at the back of the queue, counted in its
 * chunk. Waking an awake cell changes nothing (it keeps its place). */
static void
awake_add (LrgVoxelFluidSim *self,
           gint64            key)
{
	gboolean created = FALSE;

	map_insert (&self->awake, key, 0, &created);
	if (!created)
		return;
	g_array_append_val (self->queue, key);
	(*map_insert (&self->chunk_awake, chunk_key_of (key), 0, NULL))++;
}

/* awake_remove:
 * Puts a key to sleep; its queue entry goes stale and is skipped. */
static gboolean
awake_remove (LrgVoxelFluidSim *self,
              gint64            key)
{
	gint64  ck;
	gint32 *n;

	if (!map_remove (&self->awake, key))
		return FALSE;
	ck = chunk_key_of (key);
	n = map_find (&self->chunk_awake, ck);
	if (n != NULL && --(*n) <= 0)
		map_remove (&self->chunk_awake, ck);
	return TRUE;
}

/* queue_compact:
 * Drops the queue entries already looked at, once they are the bulk of
 * it; rebuilds it from the set when stale entries pile up (chunks taken
 * away). */
static void
queue_compact (LrgVoxelFluidSim *self)
{
	if (self->queue_head > 1024 && self->queue_head * 2 > self->queue->len)
	{
		g_array_remove_range (self->queue, 0, self->queue_head);
		self->queue_head = 0;
	}
	if (self->queue->len - self->queue_head > 2 * self->awake.count + 4096)
	{
		guint i;

		g_array_set_size (self->queue, 0);
		self->queue_head = 0;
		for (i = 0; i <= self->awake.mask; i++)
			if (self->awake.keys[i] != EMPTY_KEY)
				g_array_append_val (self->queue, self->awake.keys[i]);
	}
}

/* wake_one:
 * Adds one cell to the awake set. */
static inline void
wake_one (LrgVoxelFluidSim *self,
          gint              x,
          gint              y,
          gint              z)
{
	if (key_in_range (x, y, z))
		awake_add (self, pack_key (x, y, z));
}

static void
wake_around (LrgVoxelFluidSim *self,
             gint              x,
             gint              y,
             gint              z)
{
	guint i;

	wake_one (self, x, y, z);
	for (i = 0; i < 6; i++)
		wake_one (self, x + around[i][0], y + around[i][1], z + around[i][2]);
}

void
lrg_voxel_fluid_sim_wake (LrgVoxelFluidSim *self,
                          gint              x,
                          gint              y,
                          gint              z)
{
	g_return_if_fail (LRG_IS_VOXEL_FLUID_SIM (self));

	wake_around (self, x, y, z);
}

void
lrg_voxel_fluid_sim_wake_cell (LrgVoxelFluidSim *self,
                               gint              x,
                               gint              y,
                               gint              z)
{
	g_return_if_fail (LRG_IS_VOXEL_FLUID_SIM (self));

	wake_one (self, x, y, z);
}

gboolean
lrg_voxel_fluid_sim_is_awake (LrgVoxelFluidSim *self,
                              gint              x,
                              gint              y,
                              gint              z)
{
	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_SIM (self), FALSE);

	return key_in_range (x, y, z) && map_find (&self->awake, pack_key (x, y, z)) != NULL;
}

guint
lrg_voxel_fluid_sim_get_awake_count (LrgVoxelFluidSim *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_SIM (self), 0);

	return self->awake.count;
}

GArray *
lrg_voxel_fluid_sim_take_chunk (LrgVoxelFluidSim *self,
                                gint              cx,
                                gint              cy,
                                gint              cz,
                                gboolean          remove)
{
	g_autoptr(GArray) keys = NULL;
	GArray           *out;
	guint             i;

	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_SIM (self), NULL);

	out = g_array_new (FALSE, FALSE, sizeof (gint));
	/* most chunks have nothing awake: answered without a scan */
	if (!key_in_range (cx, cy, cz) || map_find (&self->chunk_awake, pack_key (cx, cy, cz)) == NULL)
		return out;
	keys = g_array_new (FALSE, FALSE, sizeof (gint64));
	for (i = 0; i <= self->awake.mask; i++)
	{
		gint64 k = self->awake.keys[i];
		gint   x;
		gint   y;
		gint   z;

		if (k == EMPTY_KEY)
			continue;
		unpack_key (k, &x, &y, &z);
		if (floor_div (x) != cx || floor_div (y) != cy || floor_div (z) != cz)
			continue;
		g_array_append_val (out, x);
		g_array_append_val (out, y);
		g_array_append_val (out, z);
		g_array_append_val (keys, k);
	}
	if (remove)
	{
		for (i = 0; i < keys->len; i++)
			awake_remove (self, g_array_index (keys, gint64, i));
		queue_compact (self);
	}
	return out;
}

GArray *
lrg_voxel_fluid_sim_get_awake_chunks (LrgVoxelFluidSim *self)
{
	GArray *out;
	guint   i;

	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_SIM (self), NULL);

	out = g_array_new (FALSE, FALSE, sizeof (gint));
	for (i = 0; i <= self->chunk_awake.mask; i++)
	{
		gint c[3];

		if (self->chunk_awake.keys[i] == EMPTY_KEY)
			continue;
		unpack_key (self->chunk_awake.keys[i], &c[0], &c[1], &c[2]);
		g_array_append_vals (out, c, 3);
	}
	return out;
}

void
lrg_voxel_fluid_sim_clear (LrgVoxelFluidSim *self)
{
	g_return_if_fail (LRG_IS_VOXEL_FLUID_SIM (self));

	map_clear (&self->awake);
	map_clear (&self->chunk_awake);
	g_array_set_size (self->queue, 0);
	self->queue_head = 0;
}

guint64
lrg_voxel_fluid_sim_get_tick (LrgVoxelFluidSim *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_SIM (self), 0);

	return self->tick;
}

/* ==========================================================================
 * Reading cells
 * ========================================================================== */

/* Cell:
 * One cell as a step sees it. */
typedef enum
{
	CELL_WALL,      /* solid, unloaded or out of range */
	CELL_OPEN,      /* air, a washable block or a dry box cell: fluid may enter */
	CELL_FLUID      /* a fluid */
} CellKind;

/* A box cell (0.32) is a cell whose voxel is a fluid-passable box block:
 * @block is that block and @id / @state describe the fluid it holds
 * beside it (AIR and 0 when dry), so the step treats it as an open or a
 * fluid cell and only writes it differently. */
typedef struct
{
	CellKind                   kind;
	guint16                    id;
	guint16                    state;
	guint16                    block;   /* the box block of a box cell, else AIR */
	gint                       amount;  /* 0 when open */
	const LrgVoxelFluidParams *params;  /* when fluid */
} Cell;

/* peek:
 * Reads one cell of the world through a one-chunk cache. */
static void
peek (LrgVoxelFluidSim *self,
      gint              x,
      gint              y,
      gint              z,
      Cell             *out)
{
	gint c[3];
	guint lx;
	guint ly;
	guint lz;

	memset (out, 0, sizeof (*out));
	out->kind = CELL_WALL;
	if (!key_in_range (x, y, z))
		return;
	c[0] = floor_div (x);
	c[1] = floor_div (y);
	c[2] = floor_div (z);
	if (!self->cache_valid || c[0] != self->cache_c[0] || c[1] != self->cache_c[1] || c[2] != self->cache_c[2])
	{
		self->cache_chunk = lrg_voxel_world_get_chunk (self->world, c[0], c[1], c[2]);
		memcpy (self->cache_c, c, sizeof (c));
		self->cache_valid = TRUE;
	}
	if (self->cache_chunk == NULL)
		return;
	lx = (guint) (x - c[0] * LRG_VOXEL_CHUNK_SIZE);
	ly = (guint) (y - c[1] * LRG_VOXEL_CHUNK_SIZE);
	lz = (guint) (z - c[2] * LRG_VOXEL_CHUNK_SIZE);
	out->id = lrg_voxel_chunk_get (self->cache_chunk, lx, ly, lz);
	if (out->id == LRG_VOXEL_AIR)
	{
		out->kind = CELL_OPEN;
		return;
	}
	if (out->id < self->n_blocks && self->blocks[out->id].fluid)
	{
		out->kind = CELL_FLUID;
		out->state = lrg_voxel_chunk_get_state (self->cache_chunk, lx, ly, lz);
		out->amount = (gint) lrg_voxel_fluid_state_get_amount (out->state);
		out->params = &self->blocks[out->id].fluid_params;
		return;
	}
	/* 0.32: a box block that lets fluid share its cell */
	if (out->id < self->n_blocks && lrg_voxel_block_entry_fluid_passable (&self->blocks[out->id]))
	{
		guint16 fluid;
		guint16 state;

		out->block = out->id;
		out->id = LRG_VOXEL_AIR;
		out->kind = CELL_OPEN;
		if (lrg_voxel_chunk_get_fluid (self->cache_chunk, lx, ly, lz, &fluid, &state) &&
		    fluid < self->n_blocks && self->blocks[fluid].fluid)
		{
			out->kind = CELL_FLUID;
			out->id = fluid;
			out->state = state;
			out->amount = (gint) lrg_voxel_fluid_state_get_amount (state);
			out->params = &self->blocks[fluid].fluid_params;
		}
		return;
	}
	if (self->washable != NULL && (self->washable[out->id >> 5] & (1u << (out->id & 31))) != 0)
	{
		out->kind = CELL_OPEN;
		out->state = lrg_voxel_chunk_get_state (self->cache_chunk, lx, ly, lz);
	}
}

/* ==========================================================================
 * The step
 * ========================================================================== */

static gint
compare_keys (gconstpointer a,
              gconstpointer b)
{
	gint64 ka = *(const gint64 *) a;
	gint64 kb = *(const gint64 *) b;

	return (ka < kb) ? -1 : (ka > kb);
}

/* delta_for:
 * The Delta of a cell, created on first use. */
static Delta *
delta_for (LrgVoxelFluidSim *self,
           gint64            key,
           guint16           fluid,
           gint              base)
{
	gboolean created = FALSE;
	gint32  *slot = map_insert (&self->overlay, key, (gint32) self->deltas->len, &created);

	if (created)
	{
		Delta d;

		memset (&d, 0, sizeof (d));
		d.key = key;
		d.fluid = fluid;
		d.base = base;
		g_array_append_val (self->deltas, d);
	}
	return &g_array_index (self->deltas, Delta, *slot);
}

/* may_receive:
 * Whether fluid @fluid may move into cell @n this step: an open cell no
 * other fluid has claimed this step, or the same fluid. */
static gboolean
may_receive (LrgVoxelFluidSim *self,
             const Cell       *n,
             gint64            key,
             guint16           fluid)
{
	gint32 *slot;

	if (n->kind == CELL_FLUID)
		return n->id == fluid;
	if (n->kind != CELL_OPEN)
		return FALSE;
	slot = map_find (&self->overlay, key);
	if (slot == NULL)
		return TRUE;
	return g_array_index (self->deltas, Delta, *slot).fluid == fluid;
}

/* move:
 * Books up to @amount of @fluid moving from @from (holding @from_base at
 * the start of the step) to @to (holding @to_base) in direction @flow
 * (NONE for upwards moves and pressure jumps), never more than @to can
 * still hold (LRG_VOXEL_FLUID_MAX_AMOUNT, inflows booked so far counted):
 * fluid is never destroyed by clamping. Returns what was booked. */
static gint
move (LrgVoxelFluidSim  *self,
      gint64             from,
      gint               from_base,
      gint64             to,
      gint               to_base,
      guint16            fluid,
      gint               amount,
      LrgVoxelFluidFlow  flow)
{
	Delta *d;
	gint   room;

	if (amount <= 0)
		return 0;
	d = delta_for (self, to, fluid, to_base);
	room = MAX_AMOUNT - (d->base + d->delta);
	amount = MIN (amount, room);
	if (amount <= 0)
		return 0;
	d->delta += amount;
	d->inflow[flow] += (guint32) amount;
	/* last: creating the source's Delta may move the array */
	delta_for (self, from, fluid, from_base)->delta -= amount;
	return amount;
}

/* react:
 * Phase 1: solidifies @c at (x, y, z) when it touches a fluid it reacts
 * with. Returns whether it did. */
static gboolean
react (LrgVoxelFluidSim *self,
       gint              x,
       gint              y,
       gint              z,
       const Cell       *c,
       GArray           *changes,
       guint            *n_changes)
{
	guint i;
	guint r;

	/* a waterlogged cell does not solidify: its product would replace
	 * the block (the fluid touching it may, in its own cell) */
	if (self->reactions->len == 0 || c->block != LRG_VOXEL_AIR)
		return FALSE;
	for (i = 0; i < 6; i++)
	{
		Cell n;

		peek (self, x + around[i][0], y + around[i][1], z + around[i][2], &n);
		if (n.kind != CELL_FLUID || n.id == c->id)
			continue;
		for (r = 0; r < self->reactions->len; r++)
		{
			const Reaction *re = &g_array_index (self->reactions, Reaction, r);
			guint16 product;

			if (re->fluid != c->id || re->touching != n.id)
				continue;
			product = (c->amount * 2 >= FULL) ? re->product : re->thin_product;
			lrg_voxel_world_set_voxel_full (self->world, x, y, z, product, 0);
			if (changes != NULL)
			{
				LrgVoxelFluidChange ch = { x, y, z, c->id, c->state, product, 0, LRG_VOXEL_AIR };

				g_array_append_val (changes, ch);
			}
			(*n_changes)++;
			self->cache_valid = FALSE;
			wake_around (self, x, y, z);
			return TRUE;
		}
	}
	return FALSE;
}

/* layer:
 * Phase 2: swaps @c with a lighter fluid below it. Returns whether it
 * did; both cells are then handled for this step. */
static gboolean
layer (LrgVoxelFluidSim *self,
       gint              x,
       gint              y,
       gint              z,
       const Cell       *c,
       GArray           *changes,
       guint            *n_changes)
{
	Cell    b;
	gint64  below;
	guint16 upper_state;
	guint16 lower_state;

	peek (self, x, y - 1, z, &b);
	if (b.kind != CELL_FLUID || b.id == c->id || b.params->density >= c->params->density)
		return FALSE;
	/* fluids swap whole cells: never with a box block in either */
	if (c->block != LRG_VOXEL_AIR || b.block != LRG_VOXEL_AIR)
		return FALSE;
	below = pack_key (x, y - 1, z);
	if (map_find (&self->handled, below) != NULL)
		return FALSE;
	/* the heavy cell sinks (falling), the light one rises (still) */
	lower_state = lrg_voxel_fluid_state_new ((guint) c->amount, LRG_VOXEL_FLUID_FLOW_DOWN,
	                                         lrg_voxel_fluid_state_is_source (c->state));
	upper_state = lrg_voxel_fluid_state_new ((guint) b.amount, LRG_VOXEL_FLUID_FLOW_NONE,
	                                         lrg_voxel_fluid_state_is_source (b.state));
	lrg_voxel_world_set_voxel_full (self->world, x, y - 1, z, c->id, lower_state);
	lrg_voxel_world_set_voxel_full (self->world, x, y, z, b.id, upper_state);
	if (changes != NULL)
	{
		LrgVoxelFluidChange lo = { x, y - 1, z, b.id, b.state, c->id, lower_state, LRG_VOXEL_AIR };
		LrgVoxelFluidChange up = { x, y, z, c->id, c->state, b.id, upper_state, LRG_VOXEL_AIR };

		g_array_append_val (changes, lo);
		g_array_append_val (changes, up);
	}
	*n_changes += 2;
	self->cache_valid = FALSE;
	map_insert (&self->handled, below, 0, NULL);
	wake_around (self, x, y, z);
	wake_around (self, x, y - 1, z);
	return TRUE;
}

/* consider_target:
 * Keeps @t among a body's lowest open cells. */
static void
consider_target (Body         *body,
                 const Target *t)
{
	guint i;
	guint worst = 0;

	for (i = 0; i < body->n_targets; i++)
		if (body->targets[i].key == t->key)
			return;
	if (body->n_targets < BODY_TARGETS)
	{
		body->targets[body->n_targets++] = *t;
		return;
	}
	for (i = 1; i < body->n_targets; i++)
		if (body->targets[i].level > body->targets[worst].level)
			worst = i;
	if (t->level < body->targets[worst].level)
		body->targets[worst] = *t;
}

static gint
compare_targets (gconstpointer a,
                 gconstpointer b)
{
	const Target *ta = a;
	const Target *tb = b;

	if (ta->level != tb->level)
		return (ta->level < tb->level) ? -1 : 1;
	return (ta->key < tb->key) ? -1 : (ta->key > tb->key);
}

/* body_at:
 * The pressure search of the full body cell @start (of @fluid): its
 * lowest open cells. One search per body and step; every full cell it
 * visits remembers the body. Returns an index into self->bodies. */
static guint
body_at (LrgVoxelFluidSim *self,
         gint64            start,
         guint16           fluid)
{
	gint32 *known = map_find (&self->body_of, start);
	guint   index;
	Body    body;
	guint   head = 0;

	if (known != NULL)
		return (guint) *known;
	memset (&body, 0, sizeof (body));
	index = self->bodies->len;
	g_array_set_size (self->search, 0);
	g_array_append_val (self->search, start);
	map_insert (&self->body_of, start, (gint32) index, NULL);
	/* bounded per search and per step: a step's searches never cost more
	 * than BODY_STEP_MAX cells, whatever the bodies */
	while (head < self->search->len && head < BODY_MAX_CELLS && self->search_left > 0)
	{
		gint64 k = g_array_index (self->search, gint64, head++);
		gint   x;
		gint   y;
		gint   z;
		guint  i;

		self->search_left--;
		unpack_key (k, &x, &y, &z);
		for (i = 0; i < 6; i++)
		{
			gint   nx = x + around[i][0];
			gint   ny = y + around[i][1];
			gint   nz = z + around[i][2];
			gint64 nk;
			Cell   n;

			if (!key_in_range (nx, ny, nz))
				continue;
			nk = pack_key (nx, ny, nz);
			peek (self, nx, ny, nz, &n);
			if (n.kind == CELL_FLUID && n.id == fluid && n.amount >= FULL)
			{
				/* more of the body */
				if (map_find (&self->body_of, nk) == NULL)
				{
					map_insert (&self->body_of, nk, (gint32) index, NULL);
					g_array_append_val (self->search, nk);
				}
			}
			else if (n.kind == CELL_OPEN || (n.kind == CELL_FLUID && n.id == fluid))
			{
				/* an open or partial cell around the body: beside it, under
				 * it, or a surface on it (the far arm of a U-bend; the
				 * searching cell itself is skipped by its caller) */
				Target t;

				t.key = nk;
				t.level = ny * FULL + n.amount;
				t.taken = 0;
				t.room = FULL - n.amount;
				t.flow = (i == 0) ? LRG_VOXEL_FLUID_FLOW_POS_X :
				         (i == 1) ? LRG_VOXEL_FLUID_FLOW_NEG_X :
				         (i == 4) ? LRG_VOXEL_FLUID_FLOW_POS_Z :
				         (i == 5) ? LRG_VOXEL_FLUID_FLOW_NEG_Z : LRG_VOXEL_FLUID_FLOW_DOWN;
				if (t.room > 0)
					consider_target (&body, &t);
			}
		}
	}
	qsort (body.targets, body.n_targets, sizeof (Target), compare_targets);
	g_array_append_val (self->bodies, body);
	return index;
}

/* flow_cell:
 * Phase 3: books the flows out of the awake fluid cell @c at (x, y, z),
 * from the levels the step began with. */
static void
flow_cell (LrgVoxelFluidSim *self,
           gint              x,
           gint              y,
           gint              z,
           const Cell       *c)
{
	const LrgVoxelFluidParams *p = c->params;
	gint64            key = pack_key (x, y, z);
	gint              remaining = c->amount;
	gboolean          fell = FALSE;
	Cell              below;
	Cell              above;
	gint64            below_key;
	gint64            above_key;
	LrgVoxelFluidFlow moving = lrg_voxel_fluid_state_get_flow (c->state);

	peek (self, x, y - 1, z, &below);
	peek (self, x, y + 1, z, &above);
	below_key = pack_key (x, y - 1, z);
	above_key = pack_key (x, y + 1, z);

	/* 1. fall: fill the cell below up to full */
	if (may_receive (self, &below, below_key, c->id) && below.amount < FULL)
	{
		gint want = MIN (remaining, FULL - below.amount);

		/* thick fluids pour only part of themselves per step */
		if (p->viscosity < 0.25)
			want = (gint) floor ((gdouble) want * p->viscosity * 4.0);
		if (want < 1 && remaining > 0)
			want = MIN (remaining, 1);
		remaining -= move (self, key, c->amount, below_key, below.amount, c->id, want, LRG_VOXEL_FLUID_FLOW_DOWN);
		fell = TRUE;
	}

	/* 2. pressure: a surface cell on a full body moves to the body's
	 * lower open cells */
	if (remaining > 0 && !(above.kind == CELL_FLUID && above.id == c->id) &&
	    below.kind == CELL_FLUID && below.id == c->id && below.amount >= FULL)
	{
		guint index = body_at (self, below_key, c->id);   /* may grow the array: index first */
		Body *body = &g_array_index (self->bodies, Body, index);
		gint  level = y * FULL + remaining;
		guint i;
		guint used = 0;

		for (i = 0; i < body->n_targets && used < 2 && remaining > 0; i++)
		{
			Target *t = &body->targets[i];
			gint    give;

			if (t->key == key || level - t->level < PRESSURE_MIN)
				continue;
			give = MIN (remaining, (level - t->level) / 2);
			give = MIN (give, PRESSURE_SHARE);
			give = MIN (give, t->room - t->taken);
			give = (gint) floor ((gdouble) give * p->viscosity);
			if (give < 1)
				continue;
			{
				Cell tc;
				gint tx;
				gint ty;
				gint tz;

				unpack_key (t->key, &tx, &ty, &tz);
				peek (self, tx, ty, tz, &tc);
				if (!may_receive (self, &tc, t->key, c->id))
					continue;
				give = move (self, key, c->amount, t->key, tc.amount, c->id, give, t->flow);
			}
			t->taken += give;
			remaining -= give;
			level -= give;
			used++;
		}
	}

	/* 3. spread to the sides, by viscosity and momentum */
	if (remaining > 0 && remaining >= (gint) p->min_level)
	{
		gint    want[4] = { 0, 0, 0, 0 };
		gint    nbase[4] = { 0, 0, 0, 0 };
		gint64  nkey[4];
		gint    total = 0;
		guint   start = (guint) (self->tick & 3);
		guint   j;

		for (j = 0; j < 4; j++)
		{
			guint i = (start + j) & 3;
			Cell  n;
			gint  diff;
			gdouble share;

			nkey[i] = pack_key (x + side_dx[i], y, z + side_dz[i]);
			peek (self, x + side_dx[i], y, z + side_dz[i], &n);
			if (!may_receive (self, &n, nkey[i], c->id))
				continue;
			nbase[i] = n.amount;
			diff = remaining - n.amount;
			if (diff <= 0)
				continue;
			share = (gdouble) diff * p->viscosity / 5.0;
			if (moving == side_flow[i])
				share += (gdouble) diff * p->momentum / 5.0;
			/* never past level: the two would cross over */
			share = MIN (share, (gdouble) diff / 2.0);
			want[i] = (gint) floor (share);
			total += want[i];
		}
		if (total > remaining)
			for (j = 0; j < 4; j++)
				want[j] = (gint) ((gint64) want[j] * remaining / total);
		for (j = 0; j < 4; j++)
		{
			guint i = (start + j) & 3;

			if (want[i] >= 1)
				remaining -= move (self, key, c->amount, nkey[i], nbase[i], c->id, want[i], side_flow[i]);
		}
	}

	/* 4. overfull: the excess goes up, else to the sides, else down */
	if (remaining > FULL)
	{
		gint excess = remaining - FULL;

		if (may_receive (self, &above, above_key, c->id) && above.amount <= FULL)
			remaining -= move (self, key, c->amount, above_key, above.amount, c->id, excess,
			                   LRG_VOXEL_FLUID_FLOW_NONE);
		else
		{
			gint64 targets[5];
			gint   bases[5];
			guint  n_targets = 0;
			guint  i;

			for (i = 0; i < 4; i++)
			{
				Cell   n;
				gint64 nk = pack_key (x + side_dx[i], y, z + side_dz[i]);

				peek (self, x + side_dx[i], y, z + side_dz[i], &n);
				if (may_receive (self, &n, nk, c->id) && n.amount < remaining - 1)
				{
					bases[n_targets] = n.amount;
					targets[n_targets++] = nk;
				}
			}
			if (n_targets == 0 && may_receive (self, &below, below_key, c->id) && below.amount < remaining - 1)
			{
				bases[n_targets] = below.amount;
				targets[n_targets++] = below_key;
			}
			for (i = 0; i < n_targets; i++)
			{
				gint share = excess / (gint) (n_targets - i);

				share = move (self, key, c->amount, targets[i], bases[i], c->id, share, LRG_VOXEL_FLUID_FLOW_NONE);
				excess -= share;
				remaining -= share;
			}
		}
	}

	/* 5. a thin film resting on something dries up */
	if (!fell && p->evaporation > 0 && remaining > 0 && c->amount < (gint) p->min_level &&
	    !(above.kind == CELL_FLUID && above.id == c->id) &&
	    !lrg_voxel_fluid_state_is_source (c->state))
	{
		gint lost = MIN (remaining, (gint) p->evaporation);

		delta_for (self, key, c->id, c->amount)->delta -= lost;
	}
}

/* new_flow:
 * The direction most of a cell's inflow moved in, or NONE. */
static LrgVoxelFluidFlow
new_flow (const Delta *d)
{
	guint   best = LRG_VOXEL_FLUID_FLOW_NONE;
	guint32 most = MOVE_MIN - 1;
	guint   f;

	for (f = LRG_VOXEL_FLUID_FLOW_POS_X; f <= LRG_VOXEL_FLUID_FLOW_DOWN; f++)
		if (d->inflow[f] > most)
		{
			most = d->inflow[f];
			best = f;
		}
	return (LrgVoxelFluidFlow) best;
}

guint
lrg_voxel_fluid_sim_step (LrgVoxelFluidSim *self,
                          GArray           *changes)
{
	g_autoptr(GArray) selected = NULL;
	g_autoptr(GArray) deferred = NULL;
	LrgVoxelBlockRegistry *registry;
	guint n_changes = 0;
	guint scan;
	guint i;

	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_SIM (self), 0);
	g_return_val_if_fail (changes == NULL ||
	                      g_array_get_element_size (changes) == sizeof (LrgVoxelFluidChange), 0);

	self->tick++;
	registry = lrg_voxel_world_get_registry (self->world);
	if (self->awake.count == 0 || registry == NULL)
		return 0;
	self->blocks = lrg_voxel_block_registry_peek_entries (registry, &self->n_blocks);
	self->cache_valid = FALSE;

	/*
	 * The awake cells in the order they woke (a queue, so every cell gets
	 * its turn however large the flood): look at most max_cells x
	 * SCAN_FACTOR of them and run at most max_cells. A cell whose fluid's
	 * interval has not come up goes to the back again; one that is no
	 * fluid any more sleeps. What this step wakes joins the back.
	 */
	selected = g_array_new (FALSE, FALSE, sizeof (gint64));
	deferred = g_array_new (FALSE, FALSE, sizeof (gint64));
	scan = MAX (self->max_cells * SCAN_FACTOR, 1024u);
	while (self->queue_head < self->queue->len && scan > 0 && selected->len < self->max_cells)
	{
		gint64 k = g_array_index (self->queue, gint64, self->queue_head++);
		gint   x;
		gint   y;
		gint   z;
		Cell   c;

		scan--;
		if (!awake_remove (self, k))
			continue;          /* stale: put to sleep since it was queued */
		unpack_key (k, &x, &y, &z);
		peek (self, x, y, z, &c);
		if (c.kind != CELL_FLUID)
			continue;          /* nothing to move: sleeps */
		if ((self->tick % c.params->interval) != 0)
			g_array_append_val (deferred, k);
		else
			g_array_append_val (selected, k);
	}
	for (i = 0; i < deferred->len; i++)
		awake_add (self, g_array_index (deferred, gint64, i));
	queue_compact (self);
	/* within the step, position order: the result never depends on wake order */
	g_array_sort (selected, compare_keys);
	if (selected->len == 0)
		return 0;

	map_clear (&self->overlay);
	map_clear (&self->handled);
	map_clear (&self->body_of);
	g_array_set_size (self->deltas, 0);
	g_array_set_size (self->bodies, 0);
	self->search_left = BODY_STEP_MAX;

	lrg_voxel_world_begin_batch (self->world);

	/* phases 1 and 2: reactions and layering write at once */
	for (i = 0; i < selected->len; i++)
	{
		gint64 k = g_array_index (selected, gint64, i);
		gint   x;
		gint   y;
		gint   z;
		Cell   c;

		if (map_find (&self->handled, k) != NULL)
			continue;
		unpack_key (k, &x, &y, &z);
		peek (self, x, y, z, &c);
		if (c.kind != CELL_FLUID)
			continue;
		if (react (self, x, y, z, &c, changes, &n_changes) ||
		    layer (self, x, y, z, &c, changes, &n_changes))
			map_insert (&self->handled, k, 0, NULL);
	}

	/* phase 3: book every flow from the levels as they stand now */
	for (i = 0; i < selected->len; i++)
	{
		gint64 k = g_array_index (selected, gint64, i);
		gint   x;
		gint   y;
		gint   z;
		Cell   c;

		if (map_find (&self->handled, k) != NULL)
			continue;
		unpack_key (k, &x, &y, &z);
		peek (self, x, y, z, &c);
		if (c.kind == CELL_FLUID)
			flow_cell (self, x, y, z, &c);
	}

	/* phase 4: apply them together; sources refill */
	for (i = 0; i < self->deltas->len; i++)
	{
		const Delta      *d = &g_array_index (self->deltas, Delta, i);
		LrgVoxelFluidFlow flow = new_flow (d);
		gint              x;
		gint              y;
		gint              z;
		Cell              c;
		gint              amount;
		gboolean          source = FALSE;
		guint16           new_id;
		guint16           new_state;

		unpack_key (d->key, &x, &y, &z);
		peek (self, x, y, z, &c);
		if (c.kind == CELL_FLUID && c.id == d->fluid)
		{
			amount = c.amount + d->delta;
			source = lrg_voxel_fluid_state_is_source (c.state);
		}
		else if (c.kind == CELL_OPEN && d->delta > 0)
			amount = d->delta;
		else
			continue;      /* a reaction or swap took it after booking */
		if (source && amount < FULL)
			amount = FULL;
		if (amount > MAX_AMOUNT)
		{
			g_debug ("fluid cell %d,%d,%d overflows (%d mB); clamped", x, y, z, amount);
			amount = MAX_AMOUNT;
		}
		if (amount <= 0)
		{
			new_id = LRG_VOXEL_AIR;
			new_state = 0;
		}
		else
		{
			new_id = d->fluid;
			new_state = lrg_voxel_fluid_state_new ((guint) amount, flow, source);
		}
		if (new_id == c.id && new_state == c.state)
			continue;
		/* a box cell keeps its block: only its fluid changes */
		if (c.block != LRG_VOXEL_AIR)
			lrg_voxel_world_set_fluid (self->world, x, y, z, new_id, new_state);
		else
			lrg_voxel_world_set_voxel_full (self->world, x, y, z, new_id, new_state);
		self->cache_valid = FALSE;
		if (changes != NULL)
		{
			LrgVoxelFluidChange ch = { x, y, z, c.id, c.state, new_id, new_state, c.block };

			g_array_append_val (changes, ch);
		}
		n_changes++;
		wake_around (self, x, y, z);
	}

	lrg_voxel_world_end_batch (self->world);
	self->blocks = NULL;
	return n_changes;
}

guint64
lrg_voxel_fluid_sim_count_fluid (LrgVoxelFluidSim *self,
                                 guint16           fluid,
                                 const gint       *min,
                                 const gint       *max)
{
	LrgVoxelBlockRegistry *registry;
	guint64 total = 0;
	gint    x;
	gint    y;
	gint    z;

	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_SIM (self), 0);
	g_return_val_if_fail (min != NULL && max != NULL, 0);

	registry = lrg_voxel_world_get_registry (self->world);
	if (registry == NULL || !lrg_voxel_block_registry_is_fluid (registry, fluid))
		return 0;
	for (z = min[2]; z <= max[2]; z++)
		for (y = min[1]; y <= max[1]; y++)
			for (x = min[0]; x <= max[0]; x++)
			{
				guint16 id;
				guint16 state;

				/* fluid blocks and waterlogged cells alike */
				if (lrg_voxel_world_get_fluid (self->world, x, y, z, &id, &state) && id == fluid)
					total += lrg_voxel_fluid_state_get_amount (state);
			}
	return total;
}

/* ==========================================================================
 * Sampling
 * ========================================================================== */

/* surface_of:
 * The fluid in cell (x, y, z) and the height its surface stands at in
 * the cell (0..1): full under more of the same fluid, else its amount.
 * Unlike the mesher, a falling cell counts by its amount: a drip is not
 * a column of water to drown in. */
static gboolean
surface_of (LrgVoxelWorld              *world,
            LrgVoxelBlockRegistry      *registry,
            gint                        x,
            gint                        y,
            gint                        z,
            guint16                    *out_id,
            gdouble                    *out_level,
            LrgVoxelFluidFlow          *out_flow,
            const LrgVoxelFluidParams **out_params)
{
	guint16 id;
	guint16 above;
	guint16 state;
	const LrgVoxelFluidParams *p;

	/* fluid blocks and (0.32) the fluid of waterlogged cells */
	if (!lrg_voxel_world_get_fluid (world, x, y, z, &id, &state))
		return FALSE;
	p = lrg_voxel_block_registry_get_fluid (registry, id);
	if (p == NULL)
		return FALSE;
	lrg_voxel_world_get_fluid (world, x, y + 1, z, &above, NULL);
	*out_id = id;
	*out_params = p;
	*out_flow = lrg_voxel_fluid_state_get_flow (state);
	*out_level = (above == id) ? 1.0 : MIN ((gdouble) lrg_voxel_fluid_state_get_amount (state) / FULL, 1.0);
	return TRUE;
}

gboolean
lrg_voxel_fluid_sample_box (LrgVoxelWorld       *world,
                            const gdouble       *min,
                            const gdouble       *max,
                            LrgVoxelFluidSample *out)
{
	LrgVoxelBlockRegistry *registry;
	gint    lo[3];
	gint    hi[3];
	gdouble box;
	gdouble best_volume = 0.0;
	guint16 by_id[8];
	gdouble by_volume[8];
	guint   n_ids = 0;
	gint    x;
	gint    y;
	gint    z;
	guint   a;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), FALSE);
	g_return_val_if_fail (min != NULL && max != NULL && out != NULL, FALSE);

	memset (out, 0, sizeof (*out));
	registry = lrg_voxel_world_get_registry (world);
	if (registry == NULL)
		return FALSE;
	for (a = 0; a < 3; a++)
	{
		/* finite and within the cells a key holds, so the casts below are
		 * defined (a teleport to 1e300 must not hang a client here) */
		if (!isfinite (min[a]) || !isfinite (max[a]) || max[a] <= min[a] ||
		    fabs (min[a]) > COORD_LIMIT (a) || fabs (max[a]) > COORD_LIMIT (a))
			return FALSE;
		lo[a] = (gint) floor (min[a]);
		hi[a] = (gint) ceil (max[a]) - 1;
		/* a body, not a region: at most 64 cells across */
		if (hi[a] - lo[a] > 63)
			hi[a] = lo[a] + 63;
	}
	box = (max[0] - min[0]) * (max[1] - min[1]) * (max[2] - min[2]);
	out->surface = -G_MAXDOUBLE;

	for (z = lo[2]; z <= hi[2]; z++)
		for (y = lo[1]; y <= hi[1]; y++)
			for (x = lo[0]; x <= hi[0]; x++)
			{
				const LrgVoxelFluidParams *p;
				LrgVoxelFluidFlow flow;
				guint16 id;
				gdouble level;
				gdouble ox;
				gdouble oy;
				gdouble oz;
				gdouble v;
				guint   k;

				if (!surface_of (world, registry, x, y, z, &id, &level, &flow, &p))
					continue;
				ox = MIN (max[0], x + 1.0) - MAX (min[0], (gdouble) x);
				oy = MIN (max[1], y + level) - MAX (min[1], (gdouble) y);
				oz = MIN (max[2], z + 1.0) - MAX (min[2], (gdouble) z);
				if (ox <= 0.0 || oy <= 0.0 || oz <= 0.0)
					continue;
				v = ox * oy * oz;
				out->volume += v;
				out->density += p->density * v;
				out->viscosity += p->viscosity * v;
				switch (flow)
				{
				case LRG_VOXEL_FLUID_FLOW_POS_X: out->flow[0] += p->current * v; break;
				case LRG_VOXEL_FLUID_FLOW_NEG_X: out->flow[0] -= p->current * v; break;
				case LRG_VOXEL_FLUID_FLOW_POS_Z: out->flow[2] += p->current * v; break;
				case LRG_VOXEL_FLUID_FLOW_NEG_Z: out->flow[2] -= p->current * v; break;
				case LRG_VOXEL_FLUID_FLOW_DOWN:  out->flow[1] -= 2.0 * p->current * v; break;
				case LRG_VOXEL_FLUID_FLOW_NONE:
				default:
					break;
				}
				out->surface = MAX (out->surface, y + level);
				/* which fluid fills most of the box */
				for (k = 0; k < n_ids && by_id[k] != id; k++)
					;
				if (k == n_ids && n_ids < G_N_ELEMENTS (by_id))
				{
					by_id[n_ids] = id;
					by_volume[n_ids++] = 0.0;
				}
				if (k < n_ids)
				{
					by_volume[k] += v;
					if (by_volume[k] > best_volume)
					{
						best_volume = by_volume[k];
						out->fluid = id;
					}
				}
			}
	if (out->volume <= 0.0)
	{
		memset (out, 0, sizeof (*out));
		return FALSE;
	}
	out->fraction = CLAMP (out->volume / box, 0.0, 1.0);
	out->density /= out->volume;
	out->viscosity /= out->volume;
	for (a = 0; a < 3; a++)
		out->flow[a] /= out->volume;
	return TRUE;
}

guint16
lrg_voxel_fluid_at_point (LrgVoxelWorld *world,
                          gdouble        x,
                          gdouble        y,
                          gdouble        z,
                          gdouble       *out_surface)
{
	LrgVoxelBlockRegistry     *registry;
	const LrgVoxelFluidParams *p;
	LrgVoxelFluidFlow          flow;
	guint16                    id;
	gdouble                    level;
	gint                       cx;
	gint                       cy;
	gint                       cz;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), LRG_VOXEL_AIR);

	if (out_surface != NULL)
		*out_surface = 0.0;
	registry = lrg_voxel_world_get_registry (world);
	if (registry == NULL || !isfinite (x) || !isfinite (y) || !isfinite (z) ||
	    fabs (x) > COORD_LIMIT (0) || fabs (y) > COORD_LIMIT (1) || fabs (z) > COORD_LIMIT (2))
		return LRG_VOXEL_AIR;
	cx = (gint) floor (x);
	cy = (gint) floor (y);
	cz = (gint) floor (z);
	if (!surface_of (world, registry, cx, cy, cz, &id, &level, &flow, &p))
		return LRG_VOXEL_AIR;
	if (out_surface != NULL)
		*out_surface = cy + level;
	return (y < cy + level) ? id : LRG_VOXEL_AIR;
}
