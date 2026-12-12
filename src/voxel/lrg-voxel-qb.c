/* lrg-voxel-qb.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Qubicle Binary codec. Reading happens in two passes: the matrices are
 * decoded into RGBA grids while the colours are counted, then the
 * palette is chosen and the grids become palette-indexed volumes.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <string.h>

#include "lrg-voxel-qb.h"
#include "lrg-voxel-private.h"
#include "../lrg-log.h"

#define QB_CODEFLAG      (2u)
#define QB_NEXTSLICEFLAG (6u)
#define QB_MAX_MATRICES  (4096u)

typedef struct
{
	gchar   *name;
	guint32  size[3];
	gint32   pos[3];
	guint32 *rgba;      /* packed r | g << 8 | b << 16 | a << 24; 0 = empty */
} QbMatrix;

static void
qb_matrix_free (gpointer data)
{
	QbMatrix *m = data;

	g_free (m->name);
	g_free (m->rgba);
	g_free (m);
}

/* to_rgba:
 * A file colour in RGBA or BGRA as packed RGBA; empty voxels give 0. */
static guint32
to_rgba (guint32  c,
         gboolean bgra,
         gboolean mask)
{
	guint32 r = c & 0xff;
	guint32 g = (c >> 8) & 0xff;
	guint32 b = (c >> 16) & 0xff;
	guint32 a = c >> 24;

	if (a == 0)
		return 0;
	if (bgra)
	{
		guint32 t = r;

		r = b;
		b = t;
	}
	/* a visibility mask is not an opacity */
	if (mask)
		a = 255;
	return r | (g << 8) | (b << 16) | (a << 24);
}

static gint
compare_counts (gconstpointer a,
                gconstpointer b,
                gpointer      counts)
{
	guint ca = GPOINTER_TO_UINT (g_hash_table_lookup (counts, GUINT_TO_POINTER (*(const guint32 *) a)));
	guint cb = GPOINTER_TO_UINT (g_hash_table_lookup (counts, GUINT_TO_POINTER (*(const guint32 *) b)));
	guint32 va = *(const guint32 *) a;
	guint32 vb = *(const guint32 *) b;

	/* most used first, ties by colour value so the order is stable */
	if (ca != cb)
		return (ca < cb) ? 1 : -1;
	return (va > vb) - (va < vb);
}

LrgVoxelModel *
lrg_voxel_model_new_from_qb (GBytes  *bytes,
                             GError **error)
{
	g_autoptr(LrgVoxelModel) model = NULL;
	g_autoptr(GPtrArray)     mats = NULL;
	g_autoptr(GHashTable)    counts = NULL;
	g_autoptr(GHashTable)    index_of = NULL;
	g_autoptr(GArray)        colours = NULL;
	LrgVoxelPalette *pal;
	LrgVoxelReader   r;
	const guint8    *data;
	gsize            size;
	guint32 version;
	guint32 format;
	guint32 zaxis;
	guint32 compressed;
	guint32 mask;
	guint32 n_mats;
	guint   i;

	g_return_val_if_fail (bytes != NULL, NULL);

	data = g_bytes_get_data (bytes, &size);
	lrg_voxel_reader_init (&r, data, size);
	version = lrg_voxel_get_u32 (&r);
	format = lrg_voxel_get_u32 (&r);
	zaxis = lrg_voxel_get_u32 (&r);
	compressed = lrg_voxel_get_u32 (&r);
	mask = lrg_voxel_get_u32 (&r);
	n_mats = lrg_voxel_get_u32 (&r);
	if (r.failed)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT, ".qb: truncated header");
		return NULL;
	}
	if ((version & 0xffff) != 0x0101 || format > 1 || zaxis > 1 || n_mats > QB_MAX_MATRICES)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT, ".qb: not a Qubicle Binary 1.1 file");
		return NULL;
	}

	/* --- decode every matrix into an RGBA grid, counting colours --- */
	mats = g_ptr_array_new_with_free_func (qb_matrix_free);
	counts = g_hash_table_new (g_direct_hash, g_direct_equal);
	for (i = 0; i < n_mats; i++)
	{
		QbMatrix     *m = g_new0 (QbMatrix, 1);
		guint8        name_len = lrg_voxel_get_u8 (&r);
		const guint8 *name = lrg_voxel_get_bytes (&r, name_len);
		guint64       cells;
		guint         a;

		g_ptr_array_add (mats, m);
		if (name == NULL)
			goto truncated;
		m->name = g_strndup ((const gchar *) name, name_len);
		for (a = 0; a < 3; a++)
			m->size[a] = lrg_voxel_get_u32 (&r);
		for (a = 0; a < 3; a++)
			m->pos[a] = lrg_voxel_get_i32 (&r);
		if (r.failed)
			goto truncated;
		if (m->size[0] == 0 || m->size[1] == 0 || m->size[2] == 0 ||
		    m->size[0] > LRG_VOXEL_VOLUME_MAX_EDGE || m->size[1] > LRG_VOXEL_VOLUME_MAX_EDGE ||
		    m->size[2] > LRG_VOXEL_VOLUME_MAX_EDGE)
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT, ".qb: matrix %u has a bad size", i);
			return NULL;
		}
		cells = (guint64) m->size[0] * m->size[1] * m->size[2];
		if (cells > LRG_VOXEL_VOLUME_MAX_CELLS)
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT, ".qb: matrix %u is too large", i);
			return NULL;
		}
		/* plain data must be present in full before allocating for it */
		if (!compressed && cells * 4 > r.size - r.pos)
			goto truncated;
		m->rgba = g_new0 (guint32, cells);
		if (!compressed)
		{
			guint64 c;

			/* z slowest, then y, then x: the same as libregnum's order */
			for (c = 0; c < cells; c++)
				m->rgba[c] = to_rgba (lrg_voxel_get_u32 (&r), format == 1, mask != 0);
		}
		else
		{
			guint32 z;
			guint64 slice = (guint64) m->size[0] * m->size[1];

			for (z = 0; z < m->size[2] && !r.failed; z++)
			{
				guint64 idx = 0;

				for (;;)
				{
					guint32 d = lrg_voxel_get_u32 (&r);

					if (r.failed)
						break;
					if (d == QB_NEXTSLICEFLAG)
						break;
					if (d == QB_CODEFLAG)
					{
						guint32 count = lrg_voxel_get_u32 (&r);
						guint32 col = to_rgba (lrg_voxel_get_u32 (&r), format == 1, mask != 0);
						guint32 k;

						if (r.failed || (guint64) count > slice - idx)
						{
							g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT,
							             ".qb: matrix %u run overflows its slice", i);
							return NULL;
						}
						for (k = 0; k < count; k++)
							m->rgba[(guint64) z * slice + idx++] = col;
					}
					else
					{
						if (idx >= slice)
						{
							g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT,
							             ".qb: matrix %u slice overflows", i);
							return NULL;
						}
						m->rgba[(guint64) z * slice + idx++] = to_rgba (d, format == 1, mask != 0);
					}
				}
			}
		}
		if (r.failed)
			goto truncated;
		{
			guint64 c;

			for (c = 0; c < cells; c++)
				if (m->rgba[c] != 0)
				{
					gpointer key = GUINT_TO_POINTER (m->rgba[c]);

					g_hash_table_insert (counts, key,
					                     GUINT_TO_POINTER (GPOINTER_TO_UINT (g_hash_table_lookup (counts, key)) + 1));
				}
		}
	}

	/* --- palette: the 255 most used colours, exact --- */
	model = lrg_voxel_model_new ();
	pal = lrg_voxel_model_get_palette (model);
	colours = g_array_new (FALSE, FALSE, sizeof (guint32));
	{
		GHashTableIter it;
		gpointer key;

		g_hash_table_iter_init (&it, counts);
		while (g_hash_table_iter_next (&it, &key, NULL))
		{
			guint32 c = GPOINTER_TO_UINT (key);

			g_array_append_val (colours, c);
		}
	}
	g_array_sort_with_data (colours, compare_counts, counts);
	index_of = g_hash_table_new (g_direct_hash, g_direct_equal);
	for (i = 0; i < colours->len && i < 255; i++)
	{
		guint32 c = g_array_index (colours, guint32, i);

		lrg_voxel_palette_set_color (pal, i + 1, c & 0xff, (c >> 8) & 0xff, (c >> 16) & 0xff, c >> 24);
		lrg_voxel_palette_set_material (pal, i + 1, ((c >> 24) < 255) ? LRG_VOXEL_MATERIAL_GLASS
		                                                              : LRG_VOXEL_MATERIAL_DIFFUSE,
		                                1.0f, 0.0f, 0.0f);
		g_hash_table_insert (index_of, GUINT_TO_POINTER (c), GUINT_TO_POINTER (i + 1));
	}

	/* --- the grids as palette-indexed parts --- */
	for (i = 0; i < mats->len; i++)
	{
		QbMatrix *m = g_ptr_array_index (mats, i);
		g_autoptr(LrgVoxelVolume) v = lrg_voxel_volume_new (m->size[0], m->size[1], m->size[2]);
		guint32 x;
		guint32 y;
		guint32 z;
		gint    oz;

		for (z = 0; z < m->size[2]; z++)
			for (y = 0; y < m->size[1]; y++)
				for (x = 0; x < m->size[0]; x++)
				{
					guint32  c = m->rgba[x + (guint64) m->size[0] * (y + (guint64) m->size[1] * z)];
					guint    id;
					guint32  zz;

					if (c == 0)
						continue;
					id = GPOINTER_TO_UINT (g_hash_table_lookup (index_of, GUINT_TO_POINTER (c)));
					if (id == 0)
						id = lrg_voxel_palette_find_nearest (pal, c & 0xff, (c >> 8) & 0xff, (c >> 16) & 0xff,
						                                     c >> 24);
					/* left-handed files mirror Z */
					zz = (zaxis == 0) ? m->size[2] - 1 - z : z;
					lrg_voxel_volume_set (v, (gint) x, (gint) y, (gint) zz, (guint16) id);
				}
		oz = (zaxis == 0) ? -m->pos[2] - (gint) m->size[2] : m->pos[2];
		if (lrg_voxel_model_add_part (model, (m->name[0] != '\0' && g_utf8_validate (m->name, -1, NULL))
		                                     ? m->name : NULL,
		                              v, m->pos[0], m->pos[1], oz) < 0)
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_UNSUPPORTED, ".qb: too many matrices");
			return NULL;
		}
	}
	return g_steal_pointer (&model);

truncated:
	g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT, ".qb: truncated matrix data");
	return NULL;
}

/* flush_run:
 * Writes a pending run of one colour, as a run code when it saves bytes. */
static void
flush_run (GByteArray *out,
           guint32     colour,
           guint32     count)
{
	guint32 k;

	if (count == 0)
		return;
	/* the flag values themselves can never be written as plain data */
	if (count > 3 || colour == QB_CODEFLAG || colour == QB_NEXTSLICEFLAG)
	{
		lrg_voxel_put_u32 (out, QB_CODEFLAG);
		lrg_voxel_put_u32 (out, count);
		lrg_voxel_put_u32 (out, colour);
		return;
	}
	for (k = 0; k < count; k++)
		lrg_voxel_put_u32 (out, colour);
}

GBytes *
lrg_voxel_model_to_qb (LrgVoxelModel  *self,
                       GError        **error)
{
	g_autoptr(GByteArray) out = NULL;
	LrgVoxelPalette *pal;
	guint n;
	guint p;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), NULL);

	n = lrg_voxel_model_get_part_count (self);
	pal = lrg_voxel_model_get_palette (self);
	out = g_byte_array_new ();
	lrg_voxel_put_u32 (out, 0x00000101u);
	lrg_voxel_put_u32 (out, 0);   /* RGBA */
	lrg_voxel_put_u32 (out, 1);   /* right-handed */
	lrg_voxel_put_u32 (out, 1);   /* compressed */
	lrg_voxel_put_u32 (out, 0);   /* alpha is alpha */
	lrg_voxel_put_u32 (out, n);
	for (p = 0; p < n; p++)
	{
		LrgVoxelVolume *v = lrg_voxel_model_get_part_volume (self, p, 0);
		const gchar    *name = lrg_voxel_model_get_part_name (self, p);
		const guint16  *ids = lrg_voxel_volume_get_data (v, NULL);
		gint            off[3];
		guint           sx;
		guint           sy;
		guint           sz;
		guint           z;

		if (strlen (name) > 255)
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_UNSUPPORTED,
			             ".qb: part name '%s' is longer than 255 bytes", name);
			return NULL;
		}
		lrg_voxel_volume_get_size (v, &sx, &sy, &sz);
		lrg_voxel_model_get_part_offset (self, p, off);
		lrg_voxel_put_u8 (out, (guint8) strlen (name));
		g_byte_array_append (out, (const guint8 *) name, (guint) strlen (name));
		lrg_voxel_put_u32 (out, sx);
		lrg_voxel_put_u32 (out, sy);
		lrg_voxel_put_u32 (out, sz);
		lrg_voxel_put_i32 (out, off[0]);
		lrg_voxel_put_i32 (out, off[1]);
		lrg_voxel_put_i32 (out, off[2]);
		/* each Z slice: runs of one colour, then the next-slice flag */
		for (z = 0; z < sz; z++)
		{
			guint32 run_colour = 0;
			guint32 run = 0;
			guint   c;

			for (c = 0; c < sx * sy; c++)
			{
				guint16 id = ids[(gsize) c + (gsize) sx * sy * z];
				guint32 colour = 0;

				if (id != 0)
				{
					guint8 rgba[4];

					lrg_voxel_palette_get_color (pal, MIN (id, 255u), rgba);
					colour = (guint32) rgba[0] | ((guint32) rgba[1] << 8) | ((guint32) rgba[2] << 16) |
					         ((guint32) MAX (rgba[3], 1) << 24);
				}
				if (run > 0 && colour != run_colour)
				{
					flush_run (out, run_colour, run);
					run = 0;
				}
				run_colour = colour;
				run++;
			}
			flush_run (out, run_colour, run);
			lrg_voxel_put_u32 (out, QB_NEXTSLICEFLAG);
		}
	}
	return g_byte_array_free_to_bytes (g_steal_pointer (&out));
}
