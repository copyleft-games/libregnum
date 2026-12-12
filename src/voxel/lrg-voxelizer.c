/* lrg-voxelizer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Mesh to voxel conversion. Work happens in grid units (mesh / voxel
 * size, relative to the grid origin): the separating-axis test of
 * Akenine-Moller marks the cells each triangle overlaps, colours are
 * averaged per cell, the palette is chosen, a flood from the padded
 * border finds the outside, and a breadth-first pass from the surface
 * colours the inside.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>
#include <string.h>

#include "lrg-voxelizer.h"
#include "lrg-voxel-private.h"
#include "../lrg-log.h"

/* triangles move this far (voxels) against their normal, and boxes
 * shrink by BOX_SHRINK, so faces on cell boundaries fill one side only */
#define NUDGE      (1e-3f)
#define BOX_SHRINK (1e-4f)

typedef struct
{
	gfloat p[3][3];       /* mesh units */
	guint8 c[3][4];       /* vertex colour x base colour */
	gfloat uv[3][2];
	gint   texture;       /* index into textures, or -1 */
} Tri;

typedef struct
{
	guint64 sum[4];
	guint32 n;
} Accum;

struct _LrgVoxelizer
{
	GObject    parent_instance;

	gfloat     voxel_size;
	gboolean   fill;
	guint      max_edge;
	GArray    *tris;       /* Tri */
	GPtrArray *textures;   /* GrlImage */
};

G_DEFINE_FINAL_TYPE (LrgVoxelizer, lrg_voxelizer, G_TYPE_OBJECT)

static void
lrg_voxelizer_finalize (GObject *object)
{
	LrgVoxelizer *self = LRG_VOXELIZER (object);

	g_array_unref (self->tris);
	g_ptr_array_unref (self->textures);

	G_OBJECT_CLASS (lrg_voxelizer_parent_class)->finalize (object);
}

static void
lrg_voxelizer_class_init (LrgVoxelizerClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_voxelizer_finalize;
}

static void
lrg_voxelizer_init (LrgVoxelizer *self)
{
	self->voxel_size = 1.0f / 16.0f;
	self->fill = TRUE;
	self->max_edge = 256;
	self->tris = g_array_new (FALSE, FALSE, sizeof (Tri));
	self->textures = g_ptr_array_new_with_free_func (g_object_unref);
}

LrgVoxelizer *
lrg_voxelizer_new (void)
{
	return g_object_new (LRG_TYPE_VOXELIZER, NULL);
}

void
lrg_voxelizer_set_voxel_size (LrgVoxelizer *self,
                              gfloat        size)
{
	g_return_if_fail (LRG_IS_VOXELIZER (self));
	g_return_if_fail (size > 0.0f && isfinite (size));
	self->voxel_size = size;
}

gfloat
lrg_voxelizer_get_voxel_size (LrgVoxelizer *self)
{
	g_return_val_if_fail (LRG_IS_VOXELIZER (self), 1.0f);
	return self->voxel_size;
}

void
lrg_voxelizer_set_fill_interior (LrgVoxelizer *self,
                                 gboolean      fill)
{
	g_return_if_fail (LRG_IS_VOXELIZER (self));
	self->fill = fill;
}

gboolean
lrg_voxelizer_get_fill_interior (LrgVoxelizer *self)
{
	g_return_val_if_fail (LRG_IS_VOXELIZER (self), FALSE);
	return self->fill;
}

void
lrg_voxelizer_set_max_edge (LrgVoxelizer *self,
                            guint         edge)
{
	g_return_if_fail (LRG_IS_VOXELIZER (self));
	self->max_edge = CLAMP (edge, 1, 1024);
}

guint
lrg_voxelizer_get_triangle_count (LrgVoxelizer *self)
{
	g_return_val_if_fail (LRG_IS_VOXELIZER (self), 0);
	return self->tris->len;
}

void
lrg_voxelizer_clear (LrgVoxelizer *self)
{
	g_return_if_fail (LRG_IS_VOXELIZER (self));
	g_array_set_size (self->tris, 0);
	g_ptr_array_set_size (self->textures, 0);
}

gboolean
lrg_voxelizer_add_triangles (LrgVoxelizer   *self,
                             const gfloat   *positions,
                             guint           n_vertices,
                             const guint32  *indices,
                             guint           n_indices,
                             const guint8   *colors,
                             const gfloat   *texcoords,
                             GrlImage       *texture,
                             const guint8   *base_rgba,
                             GError        **error)
{
	static const guint8 white[4] = { 255, 255, 255, 255 };
	guint n;
	guint i;
	gint  tex = -1;
	guint start;

	g_return_val_if_fail (LRG_IS_VOXELIZER (self), FALSE);
	g_return_val_if_fail (positions != NULL || n_vertices == 0, FALSE);

	if (base_rgba == NULL)
		base_rgba = white;
	n = (indices != NULL) ? n_indices : n_vertices;
	if (n % 3 != 0)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
		             "voxelizer: %u indices is not a whole number of triangles", n);
		return FALSE;
	}
	/* validate everything before queuing anything */
	for (i = 0; i < n; i++)
		if (indices != NULL && indices[i] >= n_vertices)
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
			             "voxelizer: index %u names vertex %u of %u", i, indices[i], n_vertices);
			return FALSE;
		}
	for (i = 0; i < n_vertices * 3; i++)
		if (!isfinite (positions[i]))
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
			             "voxelizer: vertex %u is not finite", i / 3);
			return FALSE;
		}

	if (texture != NULL && texcoords != NULL && grl_image_get_width (texture) > 0 &&
	    grl_image_get_height (texture) > 0)
	{
		tex = (gint) self->textures->len;
		g_ptr_array_add (self->textures, g_object_ref (texture));
	}
	start = self->tris->len;
	g_array_set_size (self->tris, start + n / 3);
	for (i = 0; i < n / 3; i++)
	{
		Tri  *t = &g_array_index (self->tris, Tri, start + i);
		guint k;

		for (k = 0; k < 3; k++)
		{
			guint v = (indices != NULL) ? indices[i * 3 + k] : i * 3 + k;
			guint a;

			memcpy (t->p[k], positions + v * 3, sizeof t->p[k]);
			for (a = 0; a < 4; a++)
			{
				guint vc = (colors != NULL) ? colors[v * 4 + a] : 255;

				t->c[k][a] = (guint8) ((vc * base_rgba[a] + 127) / 255);
			}
			if (texcoords != NULL)
			{
				t->uv[k][0] = texcoords[v * 2];
				t->uv[k][1] = texcoords[v * 2 + 1];
			}
			else
				t->uv[k][0] = t->uv[k][1] = 0.0f;
		}
		t->texture = tex;
	}
	return TRUE;
}

gboolean
lrg_voxelizer_add_gltf (LrgVoxelizer     *self,
                        LrgGltfGeometry  *geometry,
                        GError          **error)
{
	g_autoptr(GHashTable) images = NULL;
	guint n;
	guint i;

	g_return_val_if_fail (LRG_IS_VOXELIZER (self), FALSE);
	g_return_val_if_fail (LRG_IS_GLTF_GEOMETRY (geometry), FALSE);

	/* decoded images are shared by every primitive that uses them */
	images = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, g_object_unref);
	n = lrg_gltf_geometry_get_primitive_count (geometry);
	for (i = 0; i < n; i++)
	{
		const gfloat  *pos;
		const guint32 *idx;
		const guint8  *col;
		const gfloat  *uv;
		guint          nv = 0;
		guint          ni = 0;
		gint           mat;
		guint8         base[4] = { 255, 255, 255, 255 };
		GrlImage      *img = NULL;

		pos = lrg_gltf_geometry_get_positions (geometry, i, &nv);
		idx = lrg_gltf_geometry_get_indices (geometry, i, &ni);
		col = lrg_gltf_geometry_get_colors (geometry, i);
		uv = lrg_gltf_geometry_get_texcoords (geometry, i);
		mat = lrg_gltf_geometry_get_primitive_material (geometry, i);
		if (pos == NULL || idx == NULL)
			continue;
		if (mat >= 0)
		{
			gfloat rgba[4];
			gint   image;
			guint  a;

			lrg_gltf_geometry_get_material_color (geometry, (guint) mat, rgba);
			for (a = 0; a < 4; a++)
				base[a] = (guint8) lrintf (CLAMP (rgba[a], 0.0f, 1.0f) * 255.0f);
			image = lrg_gltf_geometry_get_material_image (geometry, (guint) mat);
			if (image >= 0 && uv != NULL)
			{
				img = g_hash_table_lookup (images, GINT_TO_POINTER (image));
				if (img == NULL)
				{
					img = lrg_gltf_geometry_load_image (geometry, (guint) image, error);
					if (img == NULL)
						return FALSE;
					g_hash_table_insert (images, GINT_TO_POINTER (image), img);
				}
			}
		}
		if (!lrg_voxelizer_add_triangles (self, pos, nv, idx, ni, col, uv, img, base, error))
			return FALSE;
	}
	return TRUE;
}

/* ==========================================================================
 * Geometry
 * ========================================================================== */

static inline void
sub3 (const gfloat *a,
      const gfloat *b,
      gfloat       *out)
{
	out[0] = a[0] - b[0];
	out[1] = a[1] - b[1];
	out[2] = a[2] - b[2];
}

static inline void
cross3 (const gfloat *a,
        const gfloat *b,
        gfloat       *out)
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

static inline gfloat
dot3 (const gfloat *a,
      const gfloat *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* axis_separates:
 * Whether @axis separates the triangle (relative to the box centre)
 * from a box of half size @h. */
static gboolean
axis_separates (const gfloat *axis,
                const gfloat  v[3][3],
                gfloat        h)
{
	gfloat p0 = dot3 (axis, v[0]);
	gfloat p1 = dot3 (axis, v[1]);
	gfloat p2 = dot3 (axis, v[2]);
	gfloat mn = MIN (p0, MIN (p1, p2));
	gfloat mx = MAX (p0, MAX (p1, p2));
	gfloat r = h * (fabsf (axis[0]) + fabsf (axis[1]) + fabsf (axis[2]));

	return mn > r || mx < -r;
}

/* tri_box:
 * Akenine-Moller triangle/box overlap: 3 box axes, the triangle normal
 * and the 9 edge cross products. */
static gboolean
tri_box (const gfloat *centre,
         gfloat        h,
         const gfloat  tri[3][3])
{
	gfloat v[3][3];
	gfloat e[3][3];
	gfloat n[3];
	guint  i;
	guint  j;

	for (i = 0; i < 3; i++)
		sub3 (tri[i], centre, v[i]);
	sub3 (v[1], v[0], e[0]);
	sub3 (v[2], v[1], e[1]);
	sub3 (v[0], v[2], e[2]);

	/* the box's own axes */
	for (i = 0; i < 3; i++)
	{
		gfloat mn = MIN (v[0][i], MIN (v[1][i], v[2][i]));
		gfloat mx = MAX (v[0][i], MAX (v[1][i], v[2][i]));

		if (mn > h || mx < -h)
			return FALSE;
	}
	/* the triangle's plane */
	cross3 (e[0], e[1], n);
	if (fabsf (dot3 (n, v[0])) > h * (fabsf (n[0]) + fabsf (n[1]) + fabsf (n[2])))
		return FALSE;
	/* edge x box axis */
	for (i = 0; i < 3; i++)
		for (j = 0; j < 3; j++)
		{
			gfloat unit[3] = { 0.0f, 0.0f, 0.0f };
			gfloat axis[3];

			unit[j] = 1.0f;
			cross3 (unit, e[i], axis);
			if (axis_separates (axis, (const gfloat (*)[3]) v, h))
				return FALSE;
		}
	return TRUE;
}

/* closest_bary:
 * Barycentric weights of the point of triangle @t closest to @p
 * (Ericson, Real-Time Collision Detection 5.1.5). */
static void
closest_bary (const gfloat  t[3][3],
              const gfloat *p,
              gfloat       *w)
{
	gfloat ab[3];
	gfloat ac[3];
	gfloat ap[3];
	gfloat bp[3];
	gfloat cp[3];
	gfloat d1;
	gfloat d2;
	gfloat d3;
	gfloat d4;
	gfloat d5;
	gfloat d6;
	gfloat va;
	gfloat vb;
	gfloat vc;
	gfloat denom;
	gfloat v;
	gfloat u;

	sub3 (t[1], t[0], ab);
	sub3 (t[2], t[0], ac);
	sub3 (p, t[0], ap);
	d1 = dot3 (ab, ap);
	d2 = dot3 (ac, ap);
	if (d1 <= 0.0f && d2 <= 0.0f)
		goto vertex_a;
	sub3 (p, t[1], bp);
	d3 = dot3 (ab, bp);
	d4 = dot3 (ac, bp);
	if (d3 >= 0.0f && d4 <= d3)
	{
		w[0] = 0.0f; w[1] = 1.0f; w[2] = 0.0f;
		return;
	}
	vc = d1 * d4 - d3 * d2;
	if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
	{
		v = d1 / (d1 - d3);
		w[0] = 1.0f - v; w[1] = v; w[2] = 0.0f;
		return;
	}
	sub3 (p, t[2], cp);
	d5 = dot3 (ab, cp);
	d6 = dot3 (ac, cp);
	if (d6 >= 0.0f && d5 <= d6)
	{
		w[0] = 0.0f; w[1] = 0.0f; w[2] = 1.0f;
		return;
	}
	vb = d5 * d2 - d1 * d6;
	if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
	{
		v = d2 / (d2 - d6);
		w[0] = 1.0f - v; w[1] = 0.0f; w[2] = v;
		return;
	}
	va = d3 * d6 - d5 * d4;
	if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
	{
		u = (d4 - d3) / ((d4 - d3) + (d5 - d6));
		w[0] = 0.0f; w[1] = 1.0f - u; w[2] = u;
		return;
	}
	denom = va + vb + vc;
	if (fabsf (denom) < 1e-20f)
		goto vertex_a;
	v = vb / denom;
	u = vc / denom;
	w[0] = 1.0f - v - u; w[1] = v; w[2] = u;
	return;

vertex_a:
	w[0] = 1.0f; w[1] = 0.0f; w[2] = 0.0f;
}

typedef struct
{
	const guint8 *pixels;
	gint          w;
	gint          h;
} TexView;

/* sample:
 * Colour of triangle @t at barycentric @w. */
static void
sample (const Tri     *t,
        const gfloat  *w,
        const TexView *tex,
        gfloat        *out)
{
	guint a;

	for (a = 0; a < 4; a++)
		out[a] = w[0] * t->c[0][a] + w[1] * t->c[1][a] + w[2] * t->c[2][a];
	if (t->texture >= 0 && tex[t->texture].pixels != NULL)
	{
		const TexView *tv = &tex[t->texture];
		gfloat u = w[0] * t->uv[0][0] + w[1] * t->uv[1][0] + w[2] * t->uv[2][0];
		gfloat v = w[0] * t->uv[0][1] + w[1] * t->uv[1][1] + w[2] * t->uv[2][1];
		gint   px;
		gint   py;
		const guint8 *texel;

		/* repeat wrap, nearest texel; v = 0 is the top row (glTF) */
		u -= floorf (u);
		v -= floorf (v);
		px = CLAMP ((gint) (u * (gfloat) tv->w), 0, tv->w - 1);
		py = CLAMP ((gint) (v * (gfloat) tv->h), 0, tv->h - 1);
		texel = tv->pixels + ((gsize) py * (gsize) tv->w + (gsize) px) * 4;
		for (a = 0; a < 4; a++)
			out[a] = out[a] * (gfloat) texel[a] / 255.0f;
	}
}

/* ==========================================================================
 * Voxelize
 * ========================================================================== */

static gint
compare_u32_desc_count (gconstpointer a,
                        gconstpointer b,
                        gpointer      counts)
{
	guint32 va = *(const guint32 *) a;
	guint32 vb = *(const guint32 *) b;
	guint   ca = GPOINTER_TO_UINT (g_hash_table_lookup (counts, GUINT_TO_POINTER (va)));
	guint   cb = GPOINTER_TO_UINT (g_hash_table_lookup (counts, GUINT_TO_POINTER (vb)));

	if (ca != cb)
		return (ca < cb) ? 1 : -1;
	return (va > vb) - (va < vb);
}

static gint
compare_u32 (gconstpointer a,
             gconstpointer b)
{
	guint32 va = *(const guint32 *) a;
	guint32 vb = *(const guint32 *) b;

	return (va > vb) - (va < vb);
}

/* choose_palette:
 * Fills @pal from the surface colours and returns a colour -> index map. */
static GHashTable *
choose_palette (GArray          *colours,   /* packed RGBA per surface cell */
                LrgVoxelPalette *pal)
{
	g_autoptr(GHashTable) counts = g_hash_table_new (g_direct_hash, g_direct_equal);
	g_autoptr(GArray)     unique = g_array_new (FALSE, FALSE, sizeof (guint32));
	GHashTable *index_of = g_hash_table_new (g_direct_hash, g_direct_equal);
	guint i;

	for (i = 0; i < colours->len; i++)
	{
		guint32  c = g_array_index (colours, guint32, i);
		gpointer k = GUINT_TO_POINTER (c);
		guint    n = GPOINTER_TO_UINT (g_hash_table_lookup (counts, k));

		if (n == 0)
			g_array_append_val (unique, c);
		g_hash_table_insert (counts, k, GUINT_TO_POINTER (n + 1));
	}

	if (unique->len <= 255)
	{
		/* exact: entries in colour order so the result is stable */
		g_array_sort (unique, compare_u32);
		for (i = 0; i < unique->len; i++)
		{
			guint32 c = g_array_index (unique, guint32, i);

			lrg_voxel_palette_set_color (pal, i + 1, c & 0xff, (c >> 8) & 0xff, (c >> 16) & 0xff, c >> 24);
			lrg_voxel_palette_set_material (pal, i + 1, ((c >> 24) < 255) ? LRG_VOXEL_MATERIAL_GLASS
			                                                              : LRG_VOXEL_MATERIAL_DIFFUSE,
			                                1.0f, 0.0f, 0.0f);
			g_hash_table_insert (index_of, GUINT_TO_POINTER (c), GUINT_TO_POINTER (i + 1));
		}
		return index_of;
	}
	else
	{
		/* buckets of 5 bits per channel; the most used 255 become entries */
		g_autoptr(GHashTable) bcount = g_hash_table_new (g_direct_hash, g_direct_equal);
		g_autoptr(GHashTable) bsum = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, g_free);
		g_autoptr(GArray)     buckets = g_array_new (FALSE, FALSE, sizeof (guint32));
		guint used;

		for (i = 0; i < unique->len; i++)
		{
			guint32  c = g_array_index (unique, guint32, i);
			guint    n = GPOINTER_TO_UINT (g_hash_table_lookup (counts, GUINT_TO_POINTER (c)));
			guint32  b = ((c & 0xff) >> 3) | (((c >> 8) & 0xff) >> 3) << 5 | (((c >> 16) & 0xff) >> 3) << 10 |
			             ((c >> 24) >> 3) << 15;
			gpointer bk = GUINT_TO_POINTER (b + 1);
			guint64 *s = g_hash_table_lookup (bsum, bk);

			if (s == NULL)
			{
				s = g_new0 (guint64, 4);
				g_hash_table_insert (bsum, bk, s);
				g_array_append_val (buckets, b);
			}
			s[0] += (guint64) (c & 0xff) * n;
			s[1] += (guint64) ((c >> 8) & 0xff) * n;
			s[2] += (guint64) ((c >> 16) & 0xff) * n;
			s[3] += (guint64) (c >> 24) * n;
			g_hash_table_insert (bcount, bk,
			                     GUINT_TO_POINTER (GPOINTER_TO_UINT (g_hash_table_lookup (bcount, bk)) + n));
		}
		/* sort bucket keys (stored +1 so 0 is never a key) by use */
		for (i = 0; i < buckets->len; i++)
			g_array_index (buckets, guint32, i) += 1;
		g_array_sort_with_data (buckets, compare_u32_desc_count, bcount);
		used = MIN (buckets->len, 255u);
		for (i = 0; i < used; i++)
		{
			gpointer bk = GUINT_TO_POINTER (g_array_index (buckets, guint32, i));
			guint64 *s = g_hash_table_lookup (bsum, bk);
			guint    n = GPOINTER_TO_UINT (g_hash_table_lookup (bcount, bk));
			guint8   a = (guint8) (s[3] / n);

			lrg_voxel_palette_set_color (pal, i + 1, (guint8) (s[0] / n), (guint8) (s[1] / n), (guint8) (s[2] / n),
			                             a);
			lrg_voxel_palette_set_material (pal, i + 1, (a < 255) ? LRG_VOXEL_MATERIAL_GLASS
			                                                     : LRG_VOXEL_MATERIAL_DIFFUSE,
			                                1.0f, 0.0f, 0.0f);
		}
		for (i = 0; i < unique->len; i++)
		{
			guint32 c = g_array_index (unique, guint32, i);
			guint8  id = lrg_voxel_palette_find_nearest (pal, c & 0xff, (c >> 8) & 0xff, (c >> 16) & 0xff, c >> 24);

			/* entries past the used ones are the default palette: only
			 * the chosen ones may be picked */
			if (id == 0 || id > used)
			{
				guint best = 1;
				guint best_d = G_MAXUINT;
				guint e;

				for (e = 1; e <= used; e++)
				{
					guint8 rgba[4];
					gint   dr;
					gint   dg;
					gint   db;
					gint   da;
					guint  d;

					lrg_voxel_palette_get_color (pal, e, rgba);
					dr = (gint) rgba[0] - (gint) (c & 0xff);
					dg = (gint) rgba[1] - (gint) ((c >> 8) & 0xff);
					db = (gint) rgba[2] - (gint) ((c >> 16) & 0xff);
					da = (gint) rgba[3] - (gint) (c >> 24);
					d = (guint) (dr * dr + dg * dg + db * db + da * da);
					if (d < best_d)
					{
						best_d = d;
						best = e;
					}
				}
				id = (guint8) best;
			}
			g_hash_table_insert (index_of, GUINT_TO_POINTER (c), GUINT_TO_POINTER (id));
		}
		return index_of;
	}
}

LrgVoxelModel *
lrg_voxelizer_voxelize (LrgVoxelizer  *self,
                        GError       **error)
{
	g_autoptr(LrgVoxelModel)  model = NULL;
	g_autoptr(LrgVoxelVolume) vol = NULL;
	g_autoptr(GHashTable)     acc = NULL;
	g_autoptr(GHashTable)     index_of = NULL;
	g_autoptr(GArray)         cells = NULL;
	g_autoptr(GArray)         colours = NULL;
	g_autoptr(GArray)         queue = NULL;
	g_autofree TexView       *tex = NULL;
	g_autofree guint8        *flags = NULL;
	guint16 *ids;
	gfloat   inv;
	gfloat   mn[3];
	gfloat   mx[3];
	gint     origin[3];
	gint     dims[3];
	gint     pd[3];
	guint    i;
	guint    a;
	gsize    head;

	g_return_val_if_fail (LRG_IS_VOXELIZER (self), NULL);

	if (self->tris->len == 0)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT, "voxelizer: no triangles");
		return NULL;
	}

	/* --- grid: bounds of every vertex in voxel units, one cell of margin
	 * for the nudge --- */
	inv = 1.0f / self->voxel_size;
	for (i = 0; i < self->tris->len; i++)
	{
		Tri  *t = &g_array_index (self->tris, Tri, i);
		guint k;

		for (k = 0; k < 3; k++)
			for (a = 0; a < 3; a++)
			{
				gfloat v = t->p[k][a] * inv;

				if ((i == 0 && k == 0) || v < mn[a])
					mn[a] = v;
				if ((i == 0 && k == 0) || v > mx[a])
					mx[a] = v;
			}
	}
	for (a = 0; a < 3; a++)
	{
		origin[a] = (gint) floorf (mn[a] - 0.01f);
		dims[a] = (gint) ceilf (mx[a] + 0.01f) - origin[a];
		if (dims[a] < 1 || (guint) dims[a] > self->max_edge)
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
			             "voxelizer: the meshes span %d voxels on an axis (the maximum is %u)", dims[a],
			             self->max_edge);
			return NULL;
		}
		pd[a] = dims[a] + 2;
	}

	/* --- textures as raw RGBA8 --- */
	tex = g_new0 (TexView, MAX (self->textures->len, 1));
	for (i = 0; i < self->textures->len; i++)
	{
		GrlImage *img = g_ptr_array_index (self->textures, i);

		tex[i].pixels = grl_image_get_pixels (img, NULL);
		tex[i].w = grl_image_get_width (img);
		tex[i].h = grl_image_get_height (img);
	}

	/* --- surface: every cell a triangle overlaps, with its colour --- */
	acc = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, g_free);
	for (i = 0; i < self->tris->len; i++)
	{
		Tri   *t = &g_array_index (self->tris, Tri, i);
		gfloat g[3][3];
		gfloat e0[3];
		gfloat e1[3];
		gfloat n[3];
		gfloat len;
		gint   lo[3];
		gint   hi[3];
		gint   x;
		gint   y;
		gint   z;
		guint  k;

		for (k = 0; k < 3; k++)
			for (a = 0; a < 3; a++)
				g[k][a] = t->p[k][a] * inv - (gfloat) origin[a];
		sub3 (g[1], g[0], e0);
		sub3 (g[2], g[0], e1);
		cross3 (e0, e1, n);
		len = sqrtf (dot3 (n, n));
		if (len < 1e-12f)
			continue;
		/* nudge against the normal: boundary faces land inside */
		for (k = 0; k < 3; k++)
			for (a = 0; a < 3; a++)
				g[k][a] -= n[a] / len * NUDGE;
		for (a = 0; a < 3; a++)
		{
			gfloat l = MIN (g[0][a], MIN (g[1][a], g[2][a]));
			gfloat h = MAX (g[0][a], MAX (g[1][a], g[2][a]));

			lo[a] = CLAMP ((gint) floorf (l), 0, dims[a] - 1);
			hi[a] = CLAMP ((gint) floorf (h), 0, dims[a] - 1);
		}
		for (z = lo[2]; z <= hi[2]; z++)
			for (y = lo[1]; y <= hi[1]; y++)
				for (x = lo[0]; x <= hi[0]; x++)
				{
					gfloat c[3];
					gfloat w[3];
					gfloat col[4];
					guint  idx;
					Accum *ac;

					c[0] = (gfloat) x + 0.5f;
					c[1] = (gfloat) y + 0.5f;
					c[2] = (gfloat) z + 0.5f;
					if (!tri_box (c, 0.5f - BOX_SHRINK, (const gfloat (*)[3]) g))
						continue;
					closest_bary ((const gfloat (*)[3]) g, c, w);
					sample (t, w, tex, col);
					if (col[3] < 0.5f)
						continue;
					idx = (guint) x + (guint) dims[0] * ((guint) y + (guint) dims[1] * (guint) z);
					ac = g_hash_table_lookup (acc, GUINT_TO_POINTER (idx + 1));
					if (ac == NULL)
					{
						ac = g_new0 (Accum, 1);
						g_hash_table_insert (acc, GUINT_TO_POINTER (idx + 1), ac);
					}
					for (a = 0; a < 4; a++)
						ac->sum[a] += (guint64) lrintf (CLAMP (col[a], 0.0f, 255.0f));
					ac->n++;
				}
	}

	/* --- average colours, cells in index order (stable) --- */
	cells = g_array_new (FALSE, FALSE, sizeof (guint32));
	{
		GHashTableIter it;
		gpointer key;

		g_hash_table_iter_init (&it, acc);
		while (g_hash_table_iter_next (&it, &key, NULL))
		{
			guint32 idx = GPOINTER_TO_UINT (key) - 1;

			g_array_append_val (cells, idx);
		}
	}
	g_array_sort (cells, compare_u32);
	colours = g_array_sized_new (FALSE, FALSE, sizeof (guint32), cells->len);
	for (i = 0; i < cells->len; i++)
	{
		Accum  *ac = g_hash_table_lookup (acc, GUINT_TO_POINTER (g_array_index (cells, guint32, i) + 1));
		guint32 c = 0;

		for (a = 0; a < 4; a++)
			c |= (guint32) ((ac->sum[a] + ac->n / 2) / ac->n) << (8 * a);
		g_array_append_val (colours, c);
	}

	model = lrg_voxel_model_new ();
	lrg_voxel_model_set_voxel_size (model, self->voxel_size);
	index_of = choose_palette (colours, lrg_voxel_model_get_palette (model));

	vol = lrg_voxel_volume_new ((guint) dims[0], (guint) dims[1], (guint) dims[2]);
	if (vol == NULL)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT, "voxelizer: grid too large");
		return NULL;
	}
	ids = lrg_voxel_volume_get_data (vol, NULL);
	for (i = 0; i < cells->len; i++)
		ids[g_array_index (cells, guint32, i)] =
			(guint16) GPOINTER_TO_UINT (g_hash_table_lookup (index_of,
			                                                 GUINT_TO_POINTER (g_array_index (colours, guint32, i))));

	/* --- interior: flood the outside from the padded border, then grow
	 * surface colours into what the flood did not reach --- */
	if (self->fill && cells->len > 0)
	{
		gsize pcells = (gsize) pd[0] * pd[1] * pd[2];
		gint  dx[6] = { 1, -1, 0, 0, 0, 0 };
		gint  dy[6] = { 0, 0, 1, -1, 0, 0 };
		gint  dz[6] = { 0, 0, 0, 0, 1, -1 };

		/* flags: 1 surface, 2 outside, 0 not reached */
		flags = g_malloc0 (pcells);
		for (i = 0; i < cells->len; i++)
		{
			guint32 c = g_array_index (cells, guint32, i);
			gint    x = (gint) (c % (guint) dims[0]);
			gint    y = (gint) ((c / (guint) dims[0]) % (guint) dims[1]);
			gint    z = (gint) (c / ((guint) dims[0] * (guint) dims[1]));

			flags[(gsize) (x + 1) + (gsize) pd[0] * ((gsize) (y + 1) + (gsize) pd[1] * (gsize) (z + 1))] = 1;
		}
		queue = g_array_new (FALSE, FALSE, sizeof (guint32));
		{
			guint32 start = 0;

			flags[0] = 2;
			g_array_append_val (queue, start);
		}
		for (head = 0; head < queue->len; head++)
		{
			guint32 c = g_array_index (queue, guint32, head);
			gint    x = (gint) (c % (guint) pd[0]);
			gint    y = (gint) ((c / (guint) pd[0]) % (guint) pd[1]);
			gint    z = (gint) (c / ((guint) pd[0] * (guint) pd[1]));
			guint   d;

			for (d = 0; d < 6; d++)
			{
				gint    nx = x + dx[d];
				gint    ny = y + dy[d];
				gint    nz = z + dz[d];
				guint32 nc;

				if (nx < 0 || ny < 0 || nz < 0 || nx >= pd[0] || ny >= pd[1] || nz >= pd[2])
					continue;
				nc = (guint32) nx + (guint32) pd[0] * ((guint32) ny + (guint32) pd[1] * (guint32) nz);
				if (flags[nc] != 0)
					continue;
				flags[nc] = 2;
				g_array_append_val (queue, nc);
			}
		}
		/* breadth first from the surface, in cell order, through unreached cells */
		g_array_set_size (queue, 0);
		for (i = 0; i < cells->len; i++)
			g_array_append_val (queue, g_array_index (cells, guint32, i));
		for (head = 0; head < queue->len; head++)
		{
			guint32 c = g_array_index (queue, guint32, head);
			gint    x = (gint) (c % (guint) dims[0]);
			gint    y = (gint) ((c / (guint) dims[0]) % (guint) dims[1]);
			gint    z = (gint) (c / ((guint) dims[0] * (guint) dims[1]));
			guint   d;

			for (d = 0; d < 6; d++)
			{
				gint    nx = x + dx[d];
				gint    ny = y + dy[d];
				gint    nz = z + dz[d];
				guint32 nc;
				gsize   pc;

				if (nx < 0 || ny < 0 || nz < 0 || nx >= dims[0] || ny >= dims[1] || nz >= dims[2])
					continue;
				pc = (gsize) (nx + 1) + (gsize) pd[0] * ((gsize) (ny + 1) + (gsize) pd[1] * (gsize) (nz + 1));
				if (flags[pc] != 0)
					continue;
				nc = (guint32) nx + (guint32) dims[0] * ((guint32) ny + (guint32) dims[1] * (guint32) nz);
				flags[pc] = 1;
				ids[nc] = ids[c];
				g_array_append_val (queue, nc);
			}
		}
	}

	/* drop the margin cells the grid kept for the nudge */
	{
		LrgVoxelVolume *trimmed;
		gint            shift[3];

		trimmed = lrg_voxel_volume_trim (vol, shift);
		if (trimmed != NULL)
		{
			g_object_unref (vol);
			vol = trimmed;
			for (a = 0; a < 3; a++)
				origin[a] += shift[a];
		}
	}
	if (lrg_voxel_model_add_part (model, "voxelized", vol, origin[0], origin[1], origin[2]) < 0)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_FAILED, "voxelizer: could not add the part");
		return NULL;
	}
	return g_steal_pointer (&model);
}
