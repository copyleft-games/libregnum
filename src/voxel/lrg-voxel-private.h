/* lrg-voxel-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Internal helpers shared by the voxel module's sources. Not installed.
 */

#pragma once

#include <string.h>
#include <glib-object.h>
#include "lrg-voxel-types.h"
#include "lrg-voxel-chunk.h"
#include "lrg-voxel-block-registry.h"
#include "../lrg-types.h"

G_BEGIN_DECLS

/* The narrowest chunk index width (0, 1, 2, 4, 8, 16) for @count ids. */
G_GNUC_INTERNAL
guint
lrg_voxel_bits_for_count (guint count);

/* The density channel of @self, allocated from the ids when missing;
 * bumps the revision because the caller is about to write it. */
G_GNUC_INTERNAL
guint8 *
lrg_voxel_chunk_get_density_data (LrgVoxelChunk *self);

/* The density channel or NULL, without allocating. */
G_GNUC_INTERNAL
const guint8 *
lrg_voxel_chunk_peek_density_data (LrgVoxelChunk *self);

/* The waterlogged cells of @self (0.32) as (index, fluid id, fluid
 * state) triples sorted by index, or NULL (and 0) when there are none;
 * valid until the chunk changes. */
G_GNUC_INTERNAL
const guint16 *
lrg_voxel_chunk_peek_fluids (LrgVoxelChunk *self,
                             guint         *out_count);

/* One block's definition, as meshers and lighting read it in bulk. */
typedef struct
{
	gchar              *name;
	guint8              color[4];
	LrgVoxelRenderMode  mode;
	guint16             tiles[6];
	guint8              emission;
	guint8              opacity;
	gboolean            collidable;
	gboolean            smooth;
	gfloat              roughness;
	gfloat              metallic;
	gboolean            facing;        /* 0.20: side tiles turn with the state */
	guint8              facing_shift;  /* where the 2 facing bits sit in the state */
	LrgVoxelShape       shape;         /* 0.23: cube or cross (plants) */
	gboolean            fluid;         /* 0.26: a fluid; the state holds its amount */
	LrgVoxelFluidParams fluid_params;  /* 0.26: valid when fluid */
	guint16             emission_mask;  /* 0.29: state bits emission depends on (0: always) */
	guint16             emission_value; /* 0.29: emits when (state & mask) == value */
	guint8              n_boxes;        /* 0.31: render boxes of a BOXES block */
	guint8              n_collision_boxes; /* 0.31: own collision boxes (0: the render boxes) */
	LrgVoxelBox        *boxes;          /* 0.31: owned, n_boxes, authored facing north */
	LrgVoxelBox        *collision_boxes; /* 0.31: owned, or NULL */
	guint8              fluid_passable;  /* 0.32: 0 automatic, 1 holds fluid, 2 stays dry */
	guint32             connects;        /* 0.35: the networks it joins (pipes, machines), 0: none */
	gboolean            reaches;         /* 0.35: a pipe or cable: drawn with arms to its network */
	gchar              *made_of;         /* 0.36: owned, or NULL: materials, as weight3d has them */
} LrgVoxelBlockEntry;

/* fluid_passable values */
#define LRG_VOXEL_FLUID_PASSABLE_AUTO (0)
#define LRG_VOXEL_FLUID_PASSABLE_ON   (1)
#define LRG_VOXEL_FLUID_PASSABLE_OFF  (2)

/* Whether a cell holding a block of entry @e may also hold fluid (0.32,
 * waterlogging): only box blocks, as set, else unless one of their
 * collision boxes fills the cell (a box filling the cell fills it at
 * every facing too). */
static inline gboolean
lrg_voxel_block_entry_fluid_passable (const LrgVoxelBlockEntry *e)
{
	const LrgVoxelBox *b;
	guint              n;
	guint              i;

	if (e->shape != LRG_VOXEL_SHAPE_BOXES || e->n_boxes == 0 || e->fluid)
		return FALSE;
	if (e->fluid_passable != LRG_VOXEL_FLUID_PASSABLE_AUTO)
		return e->fluid_passable == LRG_VOXEL_FLUID_PASSABLE_ON;
	b = (e->collision_boxes != NULL) ? e->collision_boxes : e->boxes;
	n = (e->collision_boxes != NULL) ? e->n_collision_boxes : e->n_boxes;
	for (i = 0; i < n; i++)
		if (b[i].min[0] <= 0.0f && b[i].min[1] <= 0.0f && b[i].min[2] <= 0.0f &&
		    b[i].max[0] >= 1.0f && b[i].max[1] >= 1.0f && b[i].max[2] >= 1.0f)
			return FALSE;
	return TRUE;
}

/* The facing (0..3) a voxel of entry @e in @state is drawn with. */
static inline guint
lrg_voxel_block_entry_facing (const LrgVoxelBlockEntry *e,
                              guint16                   state)
{
	return e->facing ? ((guint) state >> e->facing_shift) & 3u : 0;
}

/* Turns @in by @facing (0..3) about the cell's vertical centre axis
 * (clockwise seen from above, as facings turn) into @out; the tile is
 * kept. @in and @out may be the same. */
G_GNUC_INTERNAL
void
lrg_voxel_box_rotate (const LrgVoxelBox *in,
                      guint              facing,
                      LrgVoxelBox       *out);

/* The boxes of entry @e turned by @facing into @out (room for
 * LRG_VOXEL_BOX_MAX): its collision boxes (its own, else the render
 * boxes) when @collision, else its render boxes. Returns the count, 0
 * for an entry that is no box block. */
G_GNUC_INTERNAL
guint
lrg_voxel_block_entry_boxes (const LrgVoxelBlockEntry *e,
                             guint                     facing,
                             gboolean                  collision,
                             LrgVoxelBox              *out);

/* The boxes of the connecting box block @e (0.35) between the neighbours
 * @near (ids, by LrgVoxelFace), into @out (room for LRG_VOXEL_BOX_MAX):
 * its first box, reaching to the cell's face wherever the neighbour
 * shares a network with it. The boxes never overlap. Returns the count. */
G_GNUC_INTERNAL
guint
lrg_voxel_block_entry_connected_boxes (const LrgVoxelBlockEntry *entries,
                                       guint                     n_entries,
                                       const LrgVoxelBlockEntry *e,
                                       const guint16            *near,
                                       LrgVoxelBox              *out);

/* The block light an entry emits in @state: its emission, or 0 when it
 * has a state condition the state does not meet. */
static inline guint
lrg_voxel_block_entry_emission (const LrgVoxelBlockEntry *e,
                                guint16                   state)
{
	if (e->emission_mask != 0 && ((guint) state & e->emission_mask) != e->emission_value)
		return 0;
	return e->emission;
}

/* The registry's dense entry table (ids 0..count-1); valid until the
 * registry changes. */
G_GNUC_INTERNAL
const LrgVoxelBlockEntry *
lrg_voxel_block_registry_peek_entries (LrgVoxelBlockRegistry *self,
                                       guint                 *out_count);

/* Copies the light (0xf0 where nothing is lit) and density (0 where
 * nothing is loaded) of a box of an LrgVoxelWorld, x fastest; either
 * output may be NULL. */
G_GNUC_INTERNAL
void
lrg_voxel_world_copy_channels (struct _LrgVoxelWorld *world,
                               gint                   x0,
                               gint                   y0,
                               gint                   z0,
                               guint                  size_x,
                               guint                  size_y,
                               guint                  size_z,
                               guint8                *light_out,
                               guint8                *density_out);

/* Copies the block states of a box of an LrgVoxelWorld, x fastest (0
 * where nothing is loaded). Returns whether any chunk in the box has a
 * state layer (when not, @out_states is all 0). */
G_GNUC_INTERNAL
gboolean
lrg_voxel_world_copy_states (struct _LrgVoxelWorld *world,
                             gint                   x0,
                             gint                   y0,
                             gint                   z0,
                             guint                  size_x,
                             guint                  size_y,
                             guint                  size_z,
                             guint16               *out_states);

/* The fluid of every cell of a box of an LrgVoxelWorld (0.32), x
 * fastest, in new arrays: fluid blocks (from @ids and @states, the box's
 * ids and states; @states may be NULL) and the fluids of waterlogged box
 * blocks. Returns FALSE, setting both to NULL, when no chunk in the box
 * has a waterlogged cell. */
G_GNUC_INTERNAL
gboolean
lrg_voxel_world_copy_fluids (struct _LrgVoxelWorld *world,
                             gint                   x0,
                             gint                   y0,
                             gint                   z0,
                             guint                  size_x,
                             guint                  size_y,
                             guint                  size_z,
                             const guint16         *ids,
                             const guint16         *states,
                             guint16              **out_ids,
                             guint16              **out_states);

/* How many chunks are marked dirty (without taking them). */
G_GNUC_INTERNAL
guint
lrg_voxel_world_get_dirty_count (struct _LrgVoxelWorld *world);

/* FNV-1a 64 over @len bytes, continuing from @h. */
static inline guint64
lrg_voxel_fnv64 (guint64        h,
                 gconstpointer  data,
                 gsize          len)
{
	const guint8 *p = data;
	gsize i;

	for (i = 0; i < len; i++)
		h = (h ^ (guint64) p[i]) * G_GUINT64_CONSTANT (0x100000001b3);
	return h;
}

#define LRG_VOXEL_FNV64_OFFSET (G_GUINT64_CONSTANT (0xcbf29ce484222325))

/* Little-endian byte-buffer writers and a bounds-checked reader used by
 * every binary format of the module. */
static inline void
lrg_voxel_put_u8 (GByteArray *out,
                  guint8      v)
{
	g_byte_array_append (out, &v, 1);
}

static inline void
lrg_voxel_put_u16 (GByteArray *out,
                   guint16     v)
{
	guint8 b[2];

	b[0] = (guint8) (v & 0xff);
	b[1] = (guint8) (v >> 8);
	g_byte_array_append (out, b, 2);
}

static inline void
lrg_voxel_put_u32 (GByteArray *out,
                   guint32     v)
{
	guint8 b[4];

	b[0] = (guint8) (v & 0xff);
	b[1] = (guint8) ((v >> 8) & 0xff);
	b[2] = (guint8) ((v >> 16) & 0xff);
	b[3] = (guint8) (v >> 24);
	g_byte_array_append (out, b, 4);
}

static inline void
lrg_voxel_put_i32 (GByteArray *out,
                   gint32      v)
{
	lrg_voxel_put_u32 (out, (guint32) v);
}

static inline void
lrg_voxel_put_u64 (GByteArray *out,
                   guint64     v)
{
	lrg_voxel_put_u32 (out, (guint32) (v & G_GUINT64_CONSTANT (0xffffffff)));
	lrg_voxel_put_u32 (out, (guint32) (v >> 32));
}

static inline void
lrg_voxel_put_f32 (GByteArray *out,
                   gfloat      v)
{
	guint32 u;

	memcpy (&u, &v, 4);
	lrg_voxel_put_u32 (out, u);
}

typedef struct
{
	const guint8 *data;
	gsize         size;
	gsize         pos;
	gboolean      failed;
} LrgVoxelReader;

static inline void
lrg_voxel_reader_init (LrgVoxelReader *r,
                       gconstpointer   data,
                       gsize           size)
{
	r->data = data;
	r->size = size;
	r->pos = 0;
	r->failed = FALSE;
}

static inline gboolean
lrg_voxel_reader_need (LrgVoxelReader *r,
                       gsize           n)
{
	if (r->failed || r->size - r->pos < n)
	{
		r->failed = TRUE;
		return FALSE;
	}
	return TRUE;
}

static inline guint8
lrg_voxel_get_u8 (LrgVoxelReader *r)
{
	if (!lrg_voxel_reader_need (r, 1))
		return 0;
	return r->data[r->pos++];
}

static inline guint16
lrg_voxel_get_u16 (LrgVoxelReader *r)
{
	guint16 v;

	if (!lrg_voxel_reader_need (r, 2))
		return 0;
	v = (guint16) (r->data[r->pos] | (r->data[r->pos + 1] << 8));
	r->pos += 2;
	return v;
}

static inline guint32
lrg_voxel_get_u32 (LrgVoxelReader *r)
{
	guint32 v;

	if (!lrg_voxel_reader_need (r, 4))
		return 0;
	v = ((guint32) r->data[r->pos]) |
	    (((guint32) r->data[r->pos + 1]) << 8) |
	    (((guint32) r->data[r->pos + 2]) << 16) |
	    (((guint32) r->data[r->pos + 3]) << 24);
	r->pos += 4;
	return v;
}

static inline gint32
lrg_voxel_get_i32 (LrgVoxelReader *r)
{
	return (gint32) lrg_voxel_get_u32 (r);
}

static inline guint64
lrg_voxel_get_u64 (LrgVoxelReader *r)
{
	guint64 lo;
	guint64 hi;

	lo = lrg_voxel_get_u32 (r);
	hi = lrg_voxel_get_u32 (r);
	return lo | (hi << 32);
}

static inline gfloat
lrg_voxel_get_f32 (LrgVoxelReader *r)
{
	guint32 u;
	gfloat  f;

	u = lrg_voxel_get_u32 (r);
	memcpy (&f, &u, 4);
	return f;
}

static inline const guint8 *
lrg_voxel_get_bytes (LrgVoxelReader *r,
                     gsize           n)
{
	const guint8 *p;

	if (!lrg_voxel_reader_need (r, n))
		return NULL;
	p = r->data + r->pos;
	r->pos += n;
	return p;
}

/* The mesh of a rigged LrgVoxelModelComponent, or NULL. */
G_GNUC_INTERNAL
LrgSkinnedMesh *
_lrg_voxel_model_component_get_skinned (LrgVoxelModelComponent *self);

G_END_DECLS
