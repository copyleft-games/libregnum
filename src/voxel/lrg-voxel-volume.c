/* lrg-voxel-volume.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Dense finite voxel boxes. Cells are stored x fastest, then y, then z.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <string.h>

#include "lrg-voxel-volume.h"
#include "lrg-voxel-source.h"
#include "lrg-voxel-private.h"
#include "../lrg-log.h"

#define VOLUME_MAGIC        "LVVL"
#define VOLUME_VERSION      (1)
#define VOLUME_FLAG_DENSITY (1u << 0)
#define VOLUME_MAX_NAME     (4096)

struct _LrgVoxelVolume
{
	GObject  parent_instance;

	guint    size[3];
	gsize    cells;
	guint16 *ids;
	guint8  *density;
	gchar   *name;
};

static void lrg_voxel_volume_source_init (LrgVoxelSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgVoxelVolume, lrg_voxel_volume, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_VOXEL_SOURCE,
                                                      lrg_voxel_volume_source_init))

/* cell:
 * The dense index of an in-range cell. */
static inline gsize
cell (const LrgVoxelVolume *self,
      guint                 x,
      guint                 y,
      guint                 z)
{
	return (gsize) x + (gsize) self->size[0] * ((gsize) y + (gsize) self->size[1] * (gsize) z);
}

/* size_ok:
 * Whether a volume of this size may be created. */
static gboolean
size_ok (guint sx,
         guint sy,
         guint sz)
{
	if (sx == 0 || sy == 0 || sz == 0)
		return FALSE;
	if (sx > LRG_VOXEL_VOLUME_MAX_EDGE || sy > LRG_VOXEL_VOLUME_MAX_EDGE ||
	    sz > LRG_VOXEL_VOLUME_MAX_EDGE)
		return FALSE;
	return (guint64) sx * sy * sz <= LRG_VOXEL_VOLUME_MAX_CELLS;
}

/* ==========================================================================
 * LrgVoxelSource
 * ========================================================================== */

static guint16
volume_source_get_voxel (LrgVoxelSource *source,
                         gint            x,
                         gint            y,
                         gint            z)
{
	return lrg_voxel_volume_get (LRG_VOXEL_VOLUME (source), x, y, z);
}

static gboolean
volume_source_get_bounds (LrgVoxelSource *source,
                          gint           *out_min,
                          gint           *out_max)
{
	LrgVoxelVolume *self = LRG_VOXEL_VOLUME (source);

	out_min[0] = 0;
	out_min[1] = 0;
	out_min[2] = 0;
	out_max[0] = (gint) self->size[0];
	out_max[1] = (gint) self->size[1];
	out_max[2] = (gint) self->size[2];
	return TRUE;
}

static guint8
volume_source_get_density (LrgVoxelSource *source,
                           gint            x,
                           gint            y,
                           gint            z)
{
	return lrg_voxel_volume_get_density (LRG_VOXEL_VOLUME (source), x, y, z);
}

static void
volume_source_copy_region (LrgVoxelSource *source,
                           gint            x0,
                           gint            y0,
                           gint            z0,
                           guint           size_x,
                           guint           size_y,
                           guint           size_z,
                           guint16        *out_ids)
{
	LrgVoxelVolume *self = LRG_VOXEL_VOLUME (source);
	guint x;
	guint y;
	guint z;
	gsize i;

	i = 0;
	for (z = 0; z < size_z; z++)
		for (y = 0; y < size_y; y++)
			for (x = 0; x < size_x; x++)
				out_ids[i++] = lrg_voxel_volume_get (self, x0 + (gint) x, y0 + (gint) y,
				                                     z0 + (gint) z);
}

static void
lrg_voxel_volume_source_init (LrgVoxelSourceInterface *iface)
{
	iface->get_voxel = volume_source_get_voxel;
	iface->get_bounds = volume_source_get_bounds;
	iface->get_density = volume_source_get_density;
	iface->copy_region = volume_source_copy_region;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_voxel_volume_finalize (GObject *object)
{
	LrgVoxelVolume *self = LRG_VOXEL_VOLUME (object);

	g_free (self->ids);
	g_free (self->density);
	g_free (self->name);

	G_OBJECT_CLASS (lrg_voxel_volume_parent_class)->finalize (object);
}

static void
lrg_voxel_volume_class_init (LrgVoxelVolumeClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = lrg_voxel_volume_finalize;
}

static void
lrg_voxel_volume_init (LrgVoxelVolume *self)
{
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgVoxelVolume *
lrg_voxel_volume_new (guint size_x,
                      guint size_y,
                      guint size_z)
{
	LrgVoxelVolume *self;

	if (!size_ok (size_x, size_y, size_z))
		return NULL;
	self = g_object_new (LRG_TYPE_VOXEL_VOLUME, NULL);
	self->size[0] = size_x;
	self->size[1] = size_y;
	self->size[2] = size_z;
	self->cells = (gsize) size_x * size_y * size_z;
	self->ids = g_new0 (guint16, self->cells);
	return self;
}

LrgVoxelVolume *
lrg_voxel_volume_copy (LrgVoxelVolume *self)
{
	LrgVoxelVolume *copy;

	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (self), NULL);

	copy = lrg_voxel_volume_new (self->size[0], self->size[1], self->size[2]);
	memcpy (copy->ids, self->ids, sizeof (guint16) * self->cells);
	if (self->density != NULL)
		copy->density = g_memdup2 (self->density, self->cells);
	copy->name = g_strdup (self->name);
	return copy;
}

void
lrg_voxel_volume_get_size (LrgVoxelVolume *self,
                           guint          *out_x,
                           guint          *out_y,
                           guint          *out_z)
{
	g_return_if_fail (LRG_IS_VOXEL_VOLUME (self));

	if (out_x != NULL)
		*out_x = self->size[0];
	if (out_y != NULL)
		*out_y = self->size[1];
	if (out_z != NULL)
		*out_z = self->size[2];
}

const gchar *
lrg_voxel_volume_get_name (LrgVoxelVolume *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (self), NULL);

	return self->name;
}

void
lrg_voxel_volume_set_name (LrgVoxelVolume *self,
                           const gchar    *name)
{
	g_return_if_fail (LRG_IS_VOXEL_VOLUME (self));

	g_free (self->name);
	self->name = g_strdup (name);
}

gboolean
lrg_voxel_volume_contains (LrgVoxelVolume *self,
                           gint            x,
                           gint            y,
                           gint            z)
{
	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (self), FALSE);

	return x >= 0 && y >= 0 && z >= 0 &&
	       (guint) x < self->size[0] && (guint) y < self->size[1] && (guint) z < self->size[2];
}

guint16
lrg_voxel_volume_get (LrgVoxelVolume *self,
                      gint            x,
                      gint            y,
                      gint            z)
{
	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (self), LRG_VOXEL_AIR);

	if (!lrg_voxel_volume_contains (self, x, y, z))
		return LRG_VOXEL_AIR;
	return self->ids[cell (self, (guint) x, (guint) y, (guint) z)];
}

guint16
lrg_voxel_volume_set (LrgVoxelVolume *self,
                      gint            x,
                      gint            y,
                      gint            z,
                      guint16         id)
{
	gsize   i;
	guint16 old;

	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (self), LRG_VOXEL_AIR);

	if (!lrg_voxel_volume_contains (self, x, y, z))
		return LRG_VOXEL_AIR;
	i = cell (self, (guint) x, (guint) y, (guint) z);
	old = self->ids[i];
	self->ids[i] = id;
	return old;
}

void
lrg_voxel_volume_fill (LrgVoxelVolume *self,
                       guint16         id)
{
	gsize i;

	g_return_if_fail (LRG_IS_VOXEL_VOLUME (self));

	for (i = 0; i < self->cells; i++)
		self->ids[i] = id;
}

void
lrg_voxel_volume_fill_box (LrgVoxelVolume *self,
                           gint            x0,
                           gint            y0,
                           gint            z0,
                           gint            x1,
                           gint            y1,
                           gint            z1,
                           guint16         id)
{
	gint lo[3];
	gint hi[3];
	gint a;
	gint x;
	gint y;
	gint z;

	g_return_if_fail (LRG_IS_VOXEL_VOLUME (self));

	/* order the corners and clip to the volume */
	lo[0] = MIN (x0, x1); hi[0] = MAX (x0, x1);
	lo[1] = MIN (y0, y1); hi[1] = MAX (y0, y1);
	lo[2] = MIN (z0, z1); hi[2] = MAX (z0, z1);
	for (a = 0; a < 3; a++)
	{
		lo[a] = MAX (lo[a], 0);
		hi[a] = MIN (hi[a], (gint) self->size[a] - 1);
		if (lo[a] > hi[a])
			return;
	}
	for (z = lo[2]; z <= hi[2]; z++)
		for (y = lo[1]; y <= hi[1]; y++)
			for (x = lo[0]; x <= hi[0]; x++)
				self->ids[cell (self, (guint) x, (guint) y, (guint) z)] = id;
}

guint16 *
lrg_voxel_volume_get_data (LrgVoxelVolume *self,
                           gsize          *out_len)
{
	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (self), NULL);

	if (out_len != NULL)
		*out_len = self->cells;
	return self->ids;
}

gsize
lrg_voxel_volume_count_non_air (LrgVoxelVolume *self)
{
	gsize i;
	gsize n;

	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (self), 0);

	n = 0;
	for (i = 0; i < self->cells; i++)
	{
		if (self->ids[i] != LRG_VOXEL_AIR)
			n++;
	}
	return n;
}

gboolean
lrg_voxel_volume_get_content_bounds (LrgVoxelVolume *self,
                                     gint           *out_min,
                                     gint           *out_max)
{
	guint x;
	guint y;
	guint z;
	gint  lo[3];
	gint  hi[3];
	gboolean any;

	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (self), FALSE);
	g_return_val_if_fail (out_min != NULL && out_max != NULL, FALSE);

	any = FALSE;
	lo[0] = lo[1] = lo[2] = G_MAXINT;
	hi[0] = hi[1] = hi[2] = G_MININT;
	for (z = 0; z < self->size[2]; z++)
		for (y = 0; y < self->size[1]; y++)
			for (x = 0; x < self->size[0]; x++)
			{
				if (self->ids[cell (self, x, y, z)] == LRG_VOXEL_AIR)
					continue;
				any = TRUE;
				lo[0] = MIN (lo[0], (gint) x); hi[0] = MAX (hi[0], (gint) x);
				lo[1] = MIN (lo[1], (gint) y); hi[1] = MAX (hi[1], (gint) y);
				lo[2] = MIN (lo[2], (gint) z); hi[2] = MAX (hi[2], (gint) z);
			}
	if (!any)
		return FALSE;
	out_min[0] = lo[0]; out_min[1] = lo[1]; out_min[2] = lo[2];
	out_max[0] = hi[0] + 1; out_max[1] = hi[1] + 1; out_max[2] = hi[2] + 1;
	return TRUE;
}

LrgVoxelVolume *
lrg_voxel_volume_crop (LrgVoxelVolume *self,
                       gint            x0,
                       gint            y0,
                       gint            z0,
                       guint           size_x,
                       guint           size_y,
                       guint           size_z)
{
	LrgVoxelVolume *out;
	guint x;
	guint y;
	guint z;

	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (self), NULL);

	out = lrg_voxel_volume_new (size_x, size_y, size_z);
	if (out == NULL)
		return NULL;
	out->name = g_strdup (self->name);
	for (z = 0; z < size_z; z++)
		for (y = 0; y < size_y; y++)
			for (x = 0; x < size_x; x++)
			{
				gint sx = x0 + (gint) x;
				gint sy = y0 + (gint) y;
				gint sz = z0 + (gint) z;

				out->ids[cell (out, x, y, z)] = lrg_voxel_volume_get (self, sx, sy, sz);
				if (self->density != NULL)
				{
					if (out->density == NULL)
						out->density = g_new0 (guint8, out->cells);
					out->density[cell (out, x, y, z)] =
						lrg_voxel_volume_get_density (self, sx, sy, sz);
				}
			}
	return out;
}

LrgVoxelVolume *
lrg_voxel_volume_trim (LrgVoxelVolume *self,
                       gint           *out_offset)
{
	gint lo[3];
	gint hi[3];

	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (self), NULL);

	if (!lrg_voxel_volume_get_content_bounds (self, lo, hi))
		return NULL;
	if (out_offset != NULL)
	{
		out_offset[0] = lo[0];
		out_offset[1] = lo[1];
		out_offset[2] = lo[2];
	}
	return lrg_voxel_volume_crop (self, lo[0], lo[1], lo[2],
	                              (guint) (hi[0] - lo[0]), (guint) (hi[1] - lo[1]),
	                              (guint) (hi[2] - lo[2]));
}

/* rotate_once:
 * One +90 degree right-handed turn about @axis. */
static LrgVoxelVolume *
rotate_once (LrgVoxelVolume *self,
             guint           axis)
{
	LrgVoxelVolume *out;
	guint ns[3];
	guint x;
	guint y;
	guint z;

	/* the two axes in the rotation plane swap sizes */
	ns[0] = self->size[0];
	ns[1] = self->size[1];
	ns[2] = self->size[2];
	if (axis == 0)
	{
		ns[1] = self->size[2];
		ns[2] = self->size[1];
	}
	else if (axis == 1)
	{
		ns[0] = self->size[2];
		ns[2] = self->size[0];
	}
	else
	{
		ns[0] = self->size[1];
		ns[1] = self->size[0];
	}

	out = lrg_voxel_volume_new (ns[0], ns[1], ns[2]);
	out->name = g_strdup (self->name);
	if (self->density != NULL)
		out->density = g_new0 (guint8, out->cells);
	for (z = 0; z < self->size[2]; z++)
		for (y = 0; y < self->size[1]; y++)
			for (x = 0; x < self->size[0]; x++)
			{
				guint nx = x;
				guint ny = y;
				guint nz = z;
				gsize src;
				gsize dst;

				/*
				 * Rx(+90): (y, z) -> (-z, y)
				 * Ry(+90): (z, x) -> (-x, z), so (x, z) -> (z, -x)
				 * Rz(+90): (x, y) -> (-y, x)
				 * shifted back into [0, size).
				 */
				if (axis == 0)
				{
					ny = self->size[2] - 1 - z;
					nz = y;
				}
				else if (axis == 1)
				{
					nx = z;
					nz = self->size[0] - 1 - x;
				}
				else
				{
					nx = self->size[1] - 1 - y;
					ny = x;
				}
				src = cell (self, x, y, z);
				dst = cell (out, nx, ny, nz);
				out->ids[dst] = self->ids[src];
				if (self->density != NULL)
					out->density[dst] = self->density[src];
			}
	return out;
}

LrgVoxelVolume *
lrg_voxel_volume_rotate (LrgVoxelVolume *self,
                         guint           axis,
                         gint            quarter_turns)
{
	LrgVoxelVolume *cur;
	gint turns;
	gint i;

	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (self), NULL);

	if (axis > 2)
		return NULL;
	turns = ((quarter_turns % 4) + 4) % 4;
	cur = lrg_voxel_volume_copy (self);
	for (i = 0; i < turns; i++)
	{
		LrgVoxelVolume *next = rotate_once (cur, axis);

		g_object_unref (cur);
		cur = next;
	}
	return cur;
}

void
lrg_voxel_volume_mirror (LrgVoxelVolume *self,
                         guint           axis)
{
	guint x;
	guint y;
	guint z;

	g_return_if_fail (LRG_IS_VOXEL_VOLUME (self));
	g_return_if_fail (axis <= 2);

	for (z = 0; z < self->size[2]; z++)
		for (y = 0; y < self->size[1]; y++)
			for (x = 0; x < self->size[0]; x++)
			{
				guint mx = x;
				guint my = y;
				guint mz = z;
				gsize a;
				gsize b;

				/* visit each pair once: only the lower half swaps */
				if (axis == 0)
				{
					if (x >= self->size[0] / 2)
						continue;
					mx = self->size[0] - 1 - x;
				}
				else if (axis == 1)
				{
					if (y >= self->size[1] / 2)
						continue;
					my = self->size[1] - 1 - y;
				}
				else
				{
					if (z >= self->size[2] / 2)
						continue;
					mz = self->size[2] - 1 - z;
				}
				a = cell (self, x, y, z);
				b = cell (self, mx, my, mz);
				{
					guint16 t = self->ids[a];

					self->ids[a] = self->ids[b];
					self->ids[b] = t;
				}
				if (self->density != NULL)
				{
					guint8 t = self->density[a];

					self->density[a] = self->density[b];
					self->density[b] = t;
				}
			}
}

void
lrg_voxel_volume_paste (LrgVoxelVolume *self,
                        LrgVoxelVolume *src,
                        gint            dx,
                        gint            dy,
                        gint            dz,
                        gboolean        skip_air)
{
	guint x;
	guint y;
	guint z;

	g_return_if_fail (LRG_IS_VOXEL_VOLUME (self));
	g_return_if_fail (LRG_IS_VOXEL_VOLUME (src));

	for (z = 0; z < src->size[2]; z++)
		for (y = 0; y < src->size[1]; y++)
			for (x = 0; x < src->size[0]; x++)
			{
				guint16 id = src->ids[cell (src, x, y, z)];

				if (skip_air && id == LRG_VOXEL_AIR)
					continue;
				lrg_voxel_volume_set (self, dx + (gint) x, dy + (gint) y, dz + (gint) z, id);
			}
}

gboolean
lrg_voxel_volume_has_density (LrgVoxelVolume *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (self), FALSE);

	return self->density != NULL;
}

guint8
lrg_voxel_volume_get_density (LrgVoxelVolume *self,
                              gint            x,
                              gint            y,
                              gint            z)
{
	gsize i;

	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (self), 0);

	if (!lrg_voxel_volume_contains (self, x, y, z))
		return 0;
	i = cell (self, (guint) x, (guint) y, (guint) z);
	if (self->density != NULL)
		return self->density[i];
	return (self->ids[i] != LRG_VOXEL_AIR) ? 255 : 0;
}

void
lrg_voxel_volume_set_density (LrgVoxelVolume *self,
                              gint            x,
                              gint            y,
                              gint            z,
                              guint8          density)
{
	g_return_if_fail (LRG_IS_VOXEL_VOLUME (self));

	if (!lrg_voxel_volume_contains (self, x, y, z))
		return;
	if (self->density == NULL)
	{
		gsize i;

		self->density = g_new (guint8, self->cells);
		for (i = 0; i < self->cells; i++)
			self->density[i] = (self->ids[i] != LRG_VOXEL_AIR) ? 255 : 0;
	}
	self->density[cell (self, (guint) x, (guint) y, (guint) z)] = density;
}

guint64
lrg_voxel_volume_checksum (LrgVoxelVolume *self)
{
	guint64 h;
	gsize   i;
	guint   a;

	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (self), 0);

	h = LRG_VOXEL_FNV64_OFFSET;
	for (a = 0; a < 3; a++)
	{
		guint8 b[4];

		b[0] = (guint8) (self->size[a] & 0xff);
		b[1] = (guint8) ((self->size[a] >> 8) & 0xff);
		b[2] = (guint8) ((self->size[a] >> 16) & 0xff);
		b[3] = (guint8) (self->size[a] >> 24);
		h = lrg_voxel_fnv64 (h, b, 4);
	}
	for (i = 0; i < self->cells; i++)
	{
		guint8 b[2];

		b[0] = (guint8) (self->ids[i] & 0xff);
		b[1] = (guint8) (self->ids[i] >> 8);
		h = lrg_voxel_fnv64 (h, b, 2);
	}
	if (self->density != NULL)
		h = lrg_voxel_fnv64 (h, self->density, self->cells);
	return h;
}

gboolean
lrg_voxel_volume_equal (LrgVoxelVolume *a,
                        LrgVoxelVolume *b)
{
	gsize i;

	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (a), FALSE);
	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (b), FALSE);

	if (a->size[0] != b->size[0] || a->size[1] != b->size[1] || a->size[2] != b->size[2])
		return FALSE;
	if (memcmp (a->ids, b->ids, sizeof (guint16) * a->cells) != 0)
		return FALSE;
	if (a->density == NULL && b->density == NULL)
		return TRUE;
	for (i = 0; i < a->cells; i++)
	{
		guint8 da = (a->density != NULL) ? a->density[i] : ((a->ids[i] != LRG_VOXEL_AIR) ? 255 : 0);
		guint8 db = (b->density != NULL) ? b->density[i] : ((b->ids[i] != LRG_VOXEL_AIR) ? 255 : 0);

		if (da != db)
			return FALSE;
	}
	return TRUE;
}

GBytes *
lrg_voxel_volume_to_bytes (LrgVoxelVolume *self)
{
	GByteArray *out;
	gsize       name_len;
	gsize       i;
	guint32     n_runs;
	guint       runs_at;

	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (self), NULL);

	out = g_byte_array_new ();
	g_byte_array_append (out, (const guint8 *) VOLUME_MAGIC, 4);
	lrg_voxel_put_u8 (out, VOLUME_VERSION);
	lrg_voxel_put_u8 (out, (self->density != NULL) ? VOLUME_FLAG_DENSITY : 0);
	lrg_voxel_put_u16 (out, 0);
	lrg_voxel_put_u32 (out, self->size[0]);
	lrg_voxel_put_u32 (out, self->size[1]);
	lrg_voxel_put_u32 (out, self->size[2]);
	name_len = (self->name != NULL) ? strlen (self->name) : 0;
	name_len = MIN (name_len, VOLUME_MAX_NAME);
	lrg_voxel_put_u32 (out, (guint32) name_len);
	if (name_len > 0)
		g_byte_array_append (out, (const guint8 *) self->name, (guint) name_len);

	/* runs of equal ids; the count is patched in afterwards */
	runs_at = out->len;
	lrg_voxel_put_u32 (out, 0);
	n_runs = 0;
	i = 0;
	while (i < self->cells)
	{
		guint16 id = self->ids[i];
		gsize   j = i + 1;

		while (j < self->cells && self->ids[j] == id && j - i < G_MAXUINT32)
			j++;
		lrg_voxel_put_u16 (out, id);
		lrg_voxel_put_u32 (out, (guint32) (j - i));
		n_runs++;
		i = j;
	}
	out->data[runs_at] = (guint8) (n_runs & 0xff);
	out->data[runs_at + 1] = (guint8) ((n_runs >> 8) & 0xff);
	out->data[runs_at + 2] = (guint8) ((n_runs >> 16) & 0xff);
	out->data[runs_at + 3] = (guint8) (n_runs >> 24);

	if (self->density != NULL)
		g_byte_array_append (out, self->density, (guint) self->cells);
	return g_byte_array_free_to_bytes (out);
}

LrgVoxelVolume *
lrg_voxel_volume_new_from_bytes_partial (const guint8  *data,
                                         gsize          size,
                                         gsize         *out_used,
                                         GError       **error)
{
	g_autoptr(LrgVoxelVolume) self = NULL;
	LrgVoxelReader r;
	const guint8  *magic;
	guint8         version;
	guint8         flags;
	guint32        sx;
	guint32        sy;
	guint32        sz;
	guint32        name_len;
	guint32        n_runs;
	guint32        k;
	gsize          filled;

	g_return_val_if_fail (data != NULL || size == 0, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	lrg_voxel_reader_init (&r, data, size);
	magic = lrg_voxel_get_bytes (&r, 4);
	if (magic == NULL || memcmp (magic, VOLUME_MAGIC, 4) != 0)
	{
		g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT,
		                     "Voxel volume data is corrupt: bad magic");
		return NULL;
	}
	version = lrg_voxel_get_u8 (&r);
	flags = lrg_voxel_get_u8 (&r);
	(void) lrg_voxel_get_u16 (&r);
	if (!r.failed && version != VOLUME_VERSION)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_VERSION,
		             "Unsupported voxel volume version %u", (guint) version);
		return NULL;
	}
	sx = lrg_voxel_get_u32 (&r);
	sy = lrg_voxel_get_u32 (&r);
	sz = lrg_voxel_get_u32 (&r);
	name_len = lrg_voxel_get_u32 (&r);
	if (r.failed || (flags & ~VOLUME_FLAG_DENSITY) != 0 || !size_ok (sx, sy, sz) ||
	    name_len > VOLUME_MAX_NAME)
	{
		g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT,
		                     "Voxel volume data is corrupt: bad header");
		return NULL;
	}
	self = lrg_voxel_volume_new (sx, sy, sz);
	if (name_len > 0)
	{
		const guint8 *name = lrg_voxel_get_bytes (&r, name_len);

		if (name == NULL || !g_utf8_validate ((const gchar *) name, name_len, NULL))
		{
			g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT,
			                     "Voxel volume data is corrupt: bad name");
			return NULL;
		}
		self->name = g_strndup ((const gchar *) name, name_len);
	}

	/* runs must cover the cells exactly */
	n_runs = lrg_voxel_get_u32 (&r);
	filled = 0;
	for (k = 0; k < n_runs && !r.failed; k++)
	{
		guint16 id = lrg_voxel_get_u16 (&r);
		guint32 len = lrg_voxel_get_u32 (&r);
		gsize   j;

		if (r.failed || len == 0 || len > self->cells - filled)
		{
			r.failed = TRUE;
			break;
		}
		for (j = 0; j < len; j++)
			self->ids[filled + j] = id;
		filled += len;
	}
	if (r.failed || filled != self->cells)
	{
		g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT,
		                     "Voxel volume data is corrupt: runs do not cover the volume");
		return NULL;
	}
	if (flags & VOLUME_FLAG_DENSITY)
	{
		const guint8 *dens = lrg_voxel_get_bytes (&r, self->cells);

		if (dens == NULL)
		{
			g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT,
			                     "Voxel volume data is corrupt: truncated density");
			return NULL;
		}
		self->density = g_memdup2 (dens, self->cells);
	}
	if (out_used != NULL)
		*out_used = r.pos;
	return g_steal_pointer (&self);
}

LrgVoxelVolume *
lrg_voxel_volume_new_from_bytes (GBytes  *bytes,
                                 GError **error)
{
	const guint8 *data;
	gsize         size;
	gsize         used;
	LrgVoxelVolume *self;

	g_return_val_if_fail (bytes != NULL, NULL);

	data = g_bytes_get_data (bytes, &size);
	self = lrg_voxel_volume_new_from_bytes_partial (data, size, &used, error);
	if (self != NULL && used != size)
	{
		g_object_unref (self);
		g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT,
		                     "Voxel volume data is corrupt: trailing bytes");
		return NULL;
	}
	return self;
}
