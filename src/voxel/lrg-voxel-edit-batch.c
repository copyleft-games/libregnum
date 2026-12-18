/* lrg-voxel-edit-batch.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ordered, undoable, serializable voxel edits. Operations write an id
 * (which resets the block state, as lrg_voxel_world_set_voxel() does),
 * an id with a block state, a block state alone, or a density; the undo
 * batch puts back ids and states together.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "lrg-voxel-edit-batch.h"
#include "lrg-voxel-private.h"
#include "../lrg-log.h"

#define BATCH_MAGIC    "LVEB"
/* version 2 adds a u16 block state to every operation and the FULL and
 * STATE kinds; batches without them are still written as version 1 */
#define BATCH_VERSION_1 (1)
#define BATCH_VERSION  (2)
#define OP_KIND_ID     (0)
#define OP_KIND_DENSITY (1)
#define OP_KIND_FULL   (2)   /* id and state */
#define OP_KIND_STATE  (3)   /* state only, the id stays */
#define OP_SIZE_V1     (19)
#define OP_SIZE_V2     (21)

typedef struct
{
	gint32  x;
	gint32  y;
	gint32  z;
	guint16 value;   /* id, density or (STATE) the state */
	guint8  kind;
	guint32 match;   /* LRG_VOXEL_EDIT_ANY or the id that must be there */
	guint16 state;   /* FULL: the state written with the id */
} EditOp;

typedef struct
{
	gint32  cx;
	gint32  cy;
	gint32  cz;
	guint64 revision;
} ChunkRevision;

struct _LrgVoxelEditBatch
{
	GObject  parent_instance;

	GArray  *ops;        /* EditOp */
	GArray  *revisions;  /* ChunkRevision, sorted */
};

G_DEFINE_FINAL_TYPE (LrgVoxelEditBatch, lrg_voxel_edit_batch, G_TYPE_OBJECT)

static void
lrg_voxel_edit_batch_finalize (GObject *object)
{
	LrgVoxelEditBatch *self = LRG_VOXEL_EDIT_BATCH (object);

	g_clear_pointer (&self->ops, g_array_unref);
	g_clear_pointer (&self->revisions, g_array_unref);

	G_OBJECT_CLASS (lrg_voxel_edit_batch_parent_class)->finalize (object);
}

static void
lrg_voxel_edit_batch_class_init (LrgVoxelEditBatchClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_voxel_edit_batch_finalize;
}

static void
lrg_voxel_edit_batch_init (LrgVoxelEditBatch *self)
{
	self->ops = g_array_new (FALSE, FALSE, sizeof (EditOp));
	self->revisions = g_array_new (FALSE, FALSE, sizeof (ChunkRevision));
}

/* push:
 * Appends one operation. */
static void
push (LrgVoxelEditBatch *self,
      gint               x,
      gint               y,
      gint               z,
      guint16            value,
      guint8             kind,
      guint32            match)
{
	EditOp op;

	op.x = x;
	op.y = y;
	op.z = z;
	op.value = value;
	op.kind = kind;
	op.match = match;
	op.state = 0;
	g_array_append_val (self->ops, op);
}

/* room_for:
 * Whether @n more operations fit. */
static gboolean
room_for (LrgVoxelEditBatch *self,
          guint64            n)
{
	return (guint64) self->ops->len + n <= LRG_VOXEL_EDIT_BATCH_MAX_OPS;
}

LrgVoxelEditBatch *
lrg_voxel_edit_batch_new (void)
{
	return g_object_new (LRG_TYPE_VOXEL_EDIT_BATCH, NULL);
}

guint
lrg_voxel_edit_batch_get_count (LrgVoxelEditBatch *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_EDIT_BATCH (self), 0);

	return self->ops->len;
}

void
lrg_voxel_edit_batch_clear (LrgVoxelEditBatch *self)
{
	g_return_if_fail (LRG_IS_VOXEL_EDIT_BATCH (self));

	g_array_set_size (self->ops, 0);
	g_array_set_size (self->revisions, 0);
}

gboolean
lrg_voxel_edit_batch_set (LrgVoxelEditBatch *self,
                          gint               x,
                          gint               y,
                          gint               z,
                          guint16            id)
{
	g_return_val_if_fail (LRG_IS_VOXEL_EDIT_BATCH (self), FALSE);

	if (!room_for (self, 1))
		return FALSE;
	push (self, x, y, z, id, OP_KIND_ID, LRG_VOXEL_EDIT_ANY);
	return TRUE;
}

gboolean
lrg_voxel_edit_batch_set_full (LrgVoxelEditBatch *self,
                               gint               x,
                               gint               y,
                               gint               z,
                               guint16            id,
                               guint16            state)
{
	g_return_val_if_fail (LRG_IS_VOXEL_EDIT_BATCH (self), FALSE);

	if (!room_for (self, 1))
		return FALSE;
	push (self, x, y, z, id, OP_KIND_FULL, LRG_VOXEL_EDIT_ANY);
	g_array_index (self->ops, EditOp, self->ops->len - 1).state =
		(id == LRG_VOXEL_AIR) ? 0 : state;
	return TRUE;
}

gboolean
lrg_voxel_edit_batch_set_state (LrgVoxelEditBatch *self,
                                gint               x,
                                gint               y,
                                gint               z,
                                guint16            state)
{
	g_return_val_if_fail (LRG_IS_VOXEL_EDIT_BATCH (self), FALSE);

	if (!room_for (self, 1))
		return FALSE;
	push (self, x, y, z, state, OP_KIND_STATE, LRG_VOXEL_EDIT_ANY);
	return TRUE;
}

gboolean
lrg_voxel_edit_batch_set_density (LrgVoxelEditBatch *self,
                                  gint               x,
                                  gint               y,
                                  gint               z,
                                  guint8             density)
{
	g_return_val_if_fail (LRG_IS_VOXEL_EDIT_BATCH (self), FALSE);

	if (!room_for (self, 1))
		return FALSE;
	push (self, x, y, z, density, OP_KIND_DENSITY, LRG_VOXEL_EDIT_ANY);
	return TRUE;
}

/* add_box:
 * Box writes with an optional match. */
static gboolean
add_box (LrgVoxelEditBatch *self,
         gint               x0,
         gint               y0,
         gint               z0,
         gint               x1,
         gint               y1,
         gint               z1,
         guint16            id,
         guint32            match)
{
	gint64 lo[3];
	gint64 hi[3];
	gint64 x;
	gint64 y;
	gint64 z;

	lo[0] = MIN (x0, x1); hi[0] = MAX (x0, x1);
	lo[1] = MIN (y0, y1); hi[1] = MAX (y0, y1);
	lo[2] = MIN (z0, z1); hi[2] = MAX (z0, z1);
	if (!room_for (self, (guint64) (hi[0] - lo[0] + 1) * (guint64) (hi[1] - lo[1] + 1) *
	                     (guint64) (hi[2] - lo[2] + 1)))
		return FALSE;
	for (z = lo[2]; z <= hi[2]; z++)
		for (y = lo[1]; y <= hi[1]; y++)
			for (x = lo[0]; x <= hi[0]; x++)
				push (self, (gint) x, (gint) y, (gint) z, id, OP_KIND_ID, match);
	return TRUE;
}

gboolean
lrg_voxel_edit_batch_fill_box (LrgVoxelEditBatch *self,
                               gint               x0,
                               gint               y0,
                               gint               z0,
                               gint               x1,
                               gint               y1,
                               gint               z1,
                               guint16            id)
{
	g_return_val_if_fail (LRG_IS_VOXEL_EDIT_BATCH (self), FALSE);

	return add_box (self, x0, y0, z0, x1, y1, z1, id, LRG_VOXEL_EDIT_ANY);
}

gboolean
lrg_voxel_edit_batch_replace_box (LrgVoxelEditBatch *self,
                                  gint               x0,
                                  gint               y0,
                                  gint               z0,
                                  gint               x1,
                                  gint               y1,
                                  gint               z1,
                                  guint16            from_id,
                                  guint16            to_id)
{
	g_return_val_if_fail (LRG_IS_VOXEL_EDIT_BATCH (self), FALSE);

	return add_box (self, x0, y0, z0, x1, y1, z1, to_id, from_id);
}

gboolean
lrg_voxel_edit_batch_fill_sphere (LrgVoxelEditBatch *self,
                                  gdouble            cx,
                                  gdouble            cy,
                                  gdouble            cz,
                                  gdouble            radius,
                                  guint16            id)
{
	gint    lo[3];
	gint    hi[3];
	gint    x;
	gint    y;
	gint    z;
	gdouble r2;
	guint64 n;

	g_return_val_if_fail (LRG_IS_VOXEL_EDIT_BATCH (self), FALSE);

	if (!isfinite (cx) || !isfinite (cy) || !isfinite (cz) || !isfinite (radius) ||
	    radius < 0.0 || radius > 4096.0)
		return FALSE;
	lo[0] = (gint) floor (cx - radius); hi[0] = (gint) ceil (cx + radius);
	lo[1] = (gint) floor (cy - radius); hi[1] = (gint) ceil (cy + radius);
	lo[2] = (gint) floor (cz - radius); hi[2] = (gint) ceil (cz + radius);
	r2 = radius * radius;

	/*
	 * An overflowing sphere must add nothing. Every cell inside the ball
	 * of radius r - sqrt(3)/2 is written, so when that ball alone is too
	 * big the answer is known without counting; when the bounding box
	 * fits, no count is needed either.
	 */
	{
		gdouble inner = MAX (radius - 0.8660254037844386, 0.0);
		guint64 box = (guint64) (hi[0] - lo[0] + 1) * (guint64) (hi[1] - lo[1] + 1) *
		              (guint64) (hi[2] - lo[2] + 1);

		if (!room_for (self, (guint64) (4.0 / 3.0 * G_PI * inner * inner * inner)))
			return FALSE;
		n = room_for (self, box) ? 0 : G_MAXUINT64;
	}
	if (n == 0)
		goto write;
	n = 0;
	for (z = lo[2]; z <= hi[2]; z++)
		for (y = lo[1]; y <= hi[1]; y++)
			for (x = lo[0]; x <= hi[0]; x++)
			{
				gdouble dx = (x + 0.5) - cx;
				gdouble dy = (y + 0.5) - cy;
				gdouble dz = (z + 0.5) - cz;

				if (dx * dx + dy * dy + dz * dz <= r2)
					n++;
			}
	if (!room_for (self, n))
		return FALSE;
write:
	for (z = lo[2]; z <= hi[2]; z++)
		for (y = lo[1]; y <= hi[1]; y++)
			for (x = lo[0]; x <= hi[0]; x++)
			{
				gdouble dx = (x + 0.5) - cx;
				gdouble dy = (y + 0.5) - cy;
				gdouble dz = (z + 0.5) - cz;

				if (dx * dx + dy * dy + dz * dz <= r2)
					push (self, x, y, z, id, OP_KIND_ID, LRG_VOXEL_EDIT_ANY);
			}
	return TRUE;
}

gboolean
lrg_voxel_edit_batch_line (LrgVoxelEditBatch *self,
                           gint               x0,
                           gint               y0,
                           gint               z0,
                           gint               x1,
                           gint               y1,
                           gint               z1,
                           guint16            id)
{
	gint64 d[3];
	gint64 s[3];
	gint64 p[3];
	gint64 n;
	gint   major;
	gint64 err1;
	gint64 err2;
	gint   a;
	gint   b;
	gint   c;
	gint64 i;

	g_return_val_if_fail (LRG_IS_VOXEL_EDIT_BATCH (self), FALSE);

	d[0] = llabs ((gint64) x1 - x0);
	d[1] = llabs ((gint64) y1 - y0);
	d[2] = llabs ((gint64) z1 - z0);
	s[0] = (x1 >= x0) ? 1 : -1;
	s[1] = (y1 >= y0) ? 1 : -1;
	s[2] = (z1 >= z0) ? 1 : -1;
	p[0] = x0;
	p[1] = y0;
	p[2] = z0;

	/* the axis with the longest run drives the line */
	major = 0;
	if (d[1] > d[major])
		major = 1;
	if (d[2] > d[major])
		major = 2;
	n = d[major];
	if (!room_for (self, (guint64) n + 1))
		return FALSE;
	a = major;
	b = (major + 1) % 3;
	c = (major + 2) % 3;
	err1 = 2 * d[b] - d[a];
	err2 = 2 * d[c] - d[a];
	for (i = 0; i <= n; i++)
	{
		push (self, (gint) p[0], (gint) p[1], (gint) p[2], id, OP_KIND_ID, LRG_VOXEL_EDIT_ANY);
		if (i == n)
			break;
		if (err1 > 0)
		{
			p[b] += s[b];
			err1 -= 2 * d[a];
		}
		if (err2 > 0)
		{
			p[c] += s[c];
			err2 -= 2 * d[a];
		}
		err1 += 2 * d[b];
		err2 += 2 * d[c];
		p[a] += s[a];
	}
	return TRUE;
}

/* record_cell_undo:
 * Appends the operation that puts back id @old_id with @old_state: a
 * plain id write when the state was 0 (so undo batches of stateless
 * worlds stay version 1), else an id-and-state write. */
static void
record_cell_undo (GArray  *recorded,
                  gint32   x,
                  gint32   y,
                  gint32   z,
                  guint16  old_id,
                  guint16  old_state)
{
	EditOp u;

	u.x = x;
	u.y = y;
	u.z = z;
	u.value = old_id;
	u.kind = (old_state != 0) ? OP_KIND_FULL : OP_KIND_ID;
	u.match = LRG_VOXEL_EDIT_ANY;
	u.state = old_state;
	g_array_append_val (recorded, u);
}

LrgVoxelEditBatch *
lrg_voxel_edit_batch_apply (LrgVoxelEditBatch *self,
                            LrgVoxelWorld     *world)
{
	LrgVoxelEditBatch *undo;
	GArray            *recorded;
	guint              i;

	g_return_val_if_fail (LRG_IS_VOXEL_EDIT_BATCH (self), NULL);
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), NULL);

	undo = lrg_voxel_edit_batch_new ();
	recorded = g_array_new (FALSE, FALSE, sizeof (EditOp));

	lrg_voxel_world_begin_batch (world);
	for (i = 0; i < self->ops->len; i++)
	{
		const EditOp *op = &g_array_index (self->ops, EditOp, i);

		if (op->kind == OP_KIND_ID || op->kind == OP_KIND_FULL)
		{
			guint16 old = lrg_voxel_world_get_voxel (world, op->x, op->y, op->z);
			guint16 old_state = lrg_voxel_world_get_state (world, op->x, op->y, op->z);
			guint16 state = (op->kind == OP_KIND_FULL && op->value != LRG_VOXEL_AIR) ? op->state : 0;

			if (op->match != LRG_VOXEL_EDIT_ANY && old != (guint16) op->match)
				continue;
			if (old == op->value && old_state == state)
				continue;
			lrg_voxel_world_set_voxel_full (world, op->x, op->y, op->z, op->value, state);
			/* a write into an unloadable coordinate changes nothing */
			if (lrg_voxel_world_get_voxel (world, op->x, op->y, op->z) == old &&
			    lrg_voxel_world_get_state (world, op->x, op->y, op->z) == old_state)
				continue;
			record_cell_undo (recorded, op->x, op->y, op->z, old, old_state);
		}
		else if (op->kind == OP_KIND_STATE)
		{
			guint16 id = lrg_voxel_world_get_voxel (world, op->x, op->y, op->z);
			guint16 old_state = lrg_voxel_world_get_state (world, op->x, op->y, op->z);

			/* air has no state; nothing to change */
			if (id == LRG_VOXEL_AIR || old_state == op->value)
				continue;
			lrg_voxel_world_set_state (world, op->x, op->y, op->z, op->value);
			{
				EditOp u = { op->x, op->y, op->z, old_state, OP_KIND_STATE, LRG_VOXEL_EDIT_ANY, 0 };

				g_array_append_val (recorded, u);
			}
		}
		else
		{
			guint8 old = lrg_voxel_world_get_density (world, op->x, op->y, op->z);

			if (old == (guint8) op->value)
				continue;
			lrg_voxel_world_set_density (world, op->x, op->y, op->z, (guint8) op->value);
			if (lrg_voxel_world_get_density (world, op->x, op->y, op->z) == old)
				continue;
			{
				EditOp u = { op->x, op->y, op->z, old, OP_KIND_DENSITY, LRG_VOXEL_EDIT_ANY, 0 };

				g_array_append_val (recorded, u);
			}
		}
	}
	lrg_voxel_world_end_batch (world);

	/* undo restores in reverse order, so repeated cells end at their
	 * original value */
	for (i = recorded->len; i > 0; i--)
		g_array_append_val (undo->ops, g_array_index (recorded, EditOp, i - 1));
	g_array_unref (recorded);
	return undo;
}

/* compare_revisions:
 * Orders recorded revisions by chunk. */
static gint
compare_revisions (gconstpointer a,
                   gconstpointer b)
{
	const ChunkRevision *ra = a;
	const ChunkRevision *rb = b;

	if (ra->cz != rb->cz)
		return (ra->cz < rb->cz) ? -1 : 1;
	if (ra->cy != rb->cy)
		return (ra->cy < rb->cy) ? -1 : 1;
	if (ra->cx != rb->cx)
		return (ra->cx < rb->cx) ? -1 : 1;
	return 0;
}

void
lrg_voxel_edit_batch_record_revisions (LrgVoxelEditBatch *self,
                                       LrgVoxelWorld     *world)
{
	g_autoptr(GHashTable) seen = NULL;
	guint i;

	g_return_if_fail (LRG_IS_VOXEL_EDIT_BATCH (self));
	g_return_if_fail (LRG_IS_VOXEL_WORLD (world));

	g_array_set_size (self->revisions, 0);
	seen = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	for (i = 0; i < self->ops->len; i++)
	{
		const EditOp  *op = &g_array_index (self->ops, EditOp, i);
		LrgVoxelChunk *chunk;
		ChunkRevision  r;
		gint           c[3];
		gint64        *key;

		lrg_voxel_world_to_chunk (op->x, op->y, op->z, &c[0], &c[1], &c[2], NULL, NULL, NULL);
		key = g_new (gint64, 1);
		*key = lrg_voxel_chunk_key (c[0], c[1], c[2]);
		if (g_hash_table_contains (seen, key))
		{
			g_free (key);
			continue;
		}
		g_hash_table_add (seen, key);
		chunk = lrg_voxel_world_get_chunk (world, c[0], c[1], c[2]);
		r.cx = c[0];
		r.cy = c[1];
		r.cz = c[2];
		r.revision = (chunk != NULL) ? lrg_voxel_chunk_get_revision (chunk) : 0;
		g_array_append_val (self->revisions, r);
	}
	g_array_sort (self->revisions, compare_revisions);
}

LrgVoxelEditBatch *
lrg_voxel_edit_batch_apply_checked (LrgVoxelEditBatch  *self,
                                    LrgVoxelWorld      *world,
                                    GError            **error)
{
	guint i;

	g_return_val_if_fail (LRG_IS_VOXEL_EDIT_BATCH (self), NULL);
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	for (i = 0; i < self->revisions->len; i++)
	{
		const ChunkRevision *r = &g_array_index (self->revisions, ChunkRevision, i);
		LrgVoxelChunk *chunk = lrg_voxel_world_get_chunk (world, r->cx, r->cy, r->cz);
		guint64        now = (chunk != NULL) ? lrg_voxel_chunk_get_revision (chunk) : 0;

		if (now != r->revision)
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_STALE,
			             "Chunk (%d, %d, %d) is at revision %" G_GUINT64_FORMAT
			             ", the edit was made against %" G_GUINT64_FORMAT,
			             r->cx, r->cy, r->cz, now, r->revision);
			return NULL;
		}
	}
	return lrg_voxel_edit_batch_apply (self, world);
}

gboolean
lrg_voxel_edit_batch_get_bounds (LrgVoxelEditBatch *self,
                                 gint              *out_min,
                                 gint              *out_max)
{
	guint i;

	g_return_val_if_fail (LRG_IS_VOXEL_EDIT_BATCH (self), FALSE);
	g_return_val_if_fail (out_min != NULL && out_max != NULL, FALSE);

	if (self->ops->len == 0)
		return FALSE;
	out_min[0] = out_min[1] = out_min[2] = G_MAXINT;
	out_max[0] = out_max[1] = out_max[2] = G_MININT;
	for (i = 0; i < self->ops->len; i++)
	{
		const EditOp *op = &g_array_index (self->ops, EditOp, i);

		out_min[0] = MIN (out_min[0], op->x); out_max[0] = MAX (out_max[0], op->x);
		out_min[1] = MIN (out_min[1], op->y); out_max[1] = MAX (out_max[1], op->y);
		out_min[2] = MIN (out_min[2], op->z); out_max[2] = MAX (out_max[2], op->z);
	}
	return TRUE;
}

GBytes *
lrg_voxel_edit_batch_to_bytes (LrgVoxelEditBatch *self)
{
	GByteArray *out;
	guint32     version;
	guint       i;

	g_return_val_if_fail (LRG_IS_VOXEL_EDIT_BATCH (self), NULL);

	/* the oldest version that holds every operation */
	version = BATCH_VERSION_1;
	for (i = 0; i < self->ops->len; i++)
	{
		guint8 kind = g_array_index (self->ops, EditOp, i).kind;

		if (kind == OP_KIND_FULL || kind == OP_KIND_STATE)
		{
			version = BATCH_VERSION;
			break;
		}
	}

	out = g_byte_array_new ();
	g_byte_array_append (out, (const guint8 *) BATCH_MAGIC, 4);
	lrg_voxel_put_u32 (out, version);
	lrg_voxel_put_u32 (out, self->ops->len);
	lrg_voxel_put_u32 (out, self->revisions->len);
	for (i = 0; i < self->ops->len; i++)
	{
		const EditOp *op = &g_array_index (self->ops, EditOp, i);

		lrg_voxel_put_i32 (out, op->x);
		lrg_voxel_put_i32 (out, op->y);
		lrg_voxel_put_i32 (out, op->z);
		lrg_voxel_put_u16 (out, op->value);
		lrg_voxel_put_u8 (out, op->kind);
		lrg_voxel_put_u32 (out, op->match);
		if (version >= BATCH_VERSION)
			lrg_voxel_put_u16 (out, op->state);
	}
	for (i = 0; i < self->revisions->len; i++)
	{
		const ChunkRevision *r = &g_array_index (self->revisions, ChunkRevision, i);

		lrg_voxel_put_i32 (out, r->cx);
		lrg_voxel_put_i32 (out, r->cy);
		lrg_voxel_put_i32 (out, r->cz);
		lrg_voxel_put_u64 (out, r->revision);
	}
	return g_byte_array_free_to_bytes (out);
}

LrgVoxelEditBatch *
lrg_voxel_edit_batch_new_from_bytes (GBytes  *bytes,
                                     GError **error)
{
	g_autoptr(LrgVoxelEditBatch) self = NULL;
	LrgVoxelReader r;
	const guint8  *magic;
	gconstpointer  data;
	gsize          size;
	guint32        version;
	guint32        n_ops;
	guint32        n_revs;
	gsize          op_size;
	guint32        i;

	g_return_val_if_fail (bytes != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	data = g_bytes_get_data (bytes, &size);
	lrg_voxel_reader_init (&r, data, size);
	magic = lrg_voxel_get_bytes (&r, 4);
	version = lrg_voxel_get_u32 (&r);
	n_ops = lrg_voxel_get_u32 (&r);
	n_revs = lrg_voxel_get_u32 (&r);
	if (r.failed || memcmp (magic, BATCH_MAGIC, 4) != 0)
	{
		g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT,
		                     "Voxel edit batch is corrupt: bad header");
		return NULL;
	}
	if (version != BATCH_VERSION_1 && version != BATCH_VERSION)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_VERSION,
		             "Unsupported voxel edit batch version %u", version);
		return NULL;
	}
	/* exact length: 19 (version 1) or 21 bytes per op, 20 per revision */
	op_size = (version == BATCH_VERSION_1) ? OP_SIZE_V1 : OP_SIZE_V2;
	if (n_ops > LRG_VOXEL_EDIT_BATCH_MAX_OPS ||
	    size - r.pos != (gsize) n_ops * op_size + (gsize) n_revs * 20)
	{
		g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT,
		                     "Voxel edit batch is corrupt: length does not match the counts");
		return NULL;
	}
	self = lrg_voxel_edit_batch_new ();
	for (i = 0; i < n_ops; i++)
	{
		EditOp op;

		op.x = lrg_voxel_get_i32 (&r);
		op.y = lrg_voxel_get_i32 (&r);
		op.z = lrg_voxel_get_i32 (&r);
		op.value = lrg_voxel_get_u16 (&r);
		op.kind = lrg_voxel_get_u8 (&r);
		op.match = lrg_voxel_get_u32 (&r);
		op.state = (version == BATCH_VERSION_1) ? 0 : lrg_voxel_get_u16 (&r);
		/* version 1 knows ids and densities; only FULL carries a state
		 * (none on air), STATE and DENSITY match anything */
		if (op.kind > ((version == BATCH_VERSION_1) ? OP_KIND_DENSITY : OP_KIND_STATE) ||
		    (op.kind == OP_KIND_DENSITY && (op.value > 255 || op.match != LRG_VOXEL_EDIT_ANY)) ||
		    (op.kind == OP_KIND_STATE && op.match != LRG_VOXEL_EDIT_ANY) ||
		    (op.kind != OP_KIND_FULL && op.state != 0) ||
		    (op.kind == OP_KIND_FULL && op.value == LRG_VOXEL_AIR && op.state != 0) ||
		    (op.match != LRG_VOXEL_EDIT_ANY && op.match > LRG_VOXEL_MAX_ID))
		{
			g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT,
			                     "Voxel edit batch is corrupt: bad operation");
			return NULL;
		}
		g_array_append_val (self->ops, op);
	}
	for (i = 0; i < n_revs; i++)
	{
		ChunkRevision rv;

		rv.cx = lrg_voxel_get_i32 (&r);
		rv.cy = lrg_voxel_get_i32 (&r);
		rv.cz = lrg_voxel_get_i32 (&r);
		rv.revision = lrg_voxel_get_u64 (&r);
		g_array_append_val (self->revisions, rv);
	}
	return g_steal_pointer (&self);
}
