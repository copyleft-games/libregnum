/* test-mesh-shapes.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Shapes and pictures for the tests of the mesh tools (glTF writer,
 * painter, baker, automatic rig): a sphere with uvs, bodies made of
 * rounded cones meshed from their distance field, and a small ray caster
 * that writes a PNG so that a person can look at a result.
 *
 * Pictures are written only when LRG_TEST_MESH_TOOLS_DIR names a
 * directory.
 */

#pragma once

#include <glib.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

/* A rounded cone from a to b. */
typedef struct
{
	gfloat a[3];
	gfloat b[3];
	gfloat ra;
	gfloat rb;
} ShapeCone;

static inline void
shape_normalize (gfloat *v)
{
	gfloat length = sqrtf (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);

	if (length > 0.0f)
	{
		v[0] /= length;
		v[1] /= length;
		v[2] /= length;
	}
}

/* A sphere of (rings + 1) x (segments + 1) vertices with uvs and exact
 * normals, facing outward. */
static inline LrgMeshData *
shape_sphere (guint  rings,
              guint  segments,
              gfloat radius)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        r;
	guint        s;

	for (r = 0; r <= rings; r++)
		for (s = 0; s <= segments; s++)
		{
			gdouble theta = G_PI * r / rings;
			gdouble phi = 2.0 * G_PI * (s % segments) / segments;
			gfloat  n[3];
			gfloat  uv[2];
			guint   v;

			n[0] = r == rings ? 0.0f : (gfloat) (sin (theta) * sin (phi));
			n[1] = (gfloat) cos (theta);
			n[2] = r == rings ? 0.0f : (gfloat) (sin (theta) * cos (phi));
			uv[0] = (gfloat) s / segments;
			uv[1] = (gfloat) r / rings;
			v = lrg_mesh_data_add_vertex (mesh, n[0] * radius, n[1] * radius, n[2] * radius);
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_NORMAL, v, n);
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV, v, uv);
		}
	for (r = 0; r < rings; r++)
		for (s = 0; s < segments; s++)
		{
			guint a = r * (segments + 1) + s;
			guint b = a + segments + 1;

			if (r + 1 < rings)
				lrg_mesh_data_add_triangle (mesh, a, b, b + 1);
			if (r > 0)
				lrg_mesh_data_add_triangle (mesh, a, b + 1, a + 1);
		}
	return mesh;
}

/* The smooth union of @cones. */
static inline gfloat
shape_distance (const ShapeCone *cones,
                guint            n_cones,
                const gfloat    *p,
                gfloat           blend)
{
	gfloat best = 1e9f;
	guint  i;

	for (i = 0; i < n_cones; i++)
	{
		const ShapeCone *c = &cones[i];
		gfloat           d[3];
		gfloat           t = 0.0f;
		gfloat           square = 0.0f;
		gfloat           q = 0.0f;
		gfloat           value;
		gfloat           h;
		guint            k;

		for (k = 0; k < 3; k++)
		{
			d[k] = c->b[k] - c->a[k];
			square += d[k] * d[k];
			t += d[k] * (p[k] - c->a[k]);
		}
		t = square > 0.0f ? CLAMP (t / square, 0.0f, 1.0f) : 0.0f;
		for (k = 0; k < 3; k++)
		{
			gfloat e = p[k] - c->a[k] - d[k] * t;

			q += e * e;
		}
		value = sqrtf (q) - (c->ra + (c->rb - c->ra) * t);
		h = MAX (blend - fabsf (best - value), 0.0f) / blend;
		best = MIN (best, value) - h * h * blend * 0.25f;
	}
	return best;
}

static inline guint
shape_edge (LrgMeshData  *mesh,
            GHashTable   *edges,
            guint         a,
            guint         b,
            const gfloat *pa,
            const gfloat *pb,
            gfloat        va,
            gfloat        vb)
{
	gint64   key = ((gint64) MIN (a, b) << 32) | MAX (a, b);
	gpointer known = g_hash_table_lookup (edges, &key);
	gfloat   t = va / (va - vb);
	guint    v;

	if (known != NULL)
		return GPOINTER_TO_UINT (known) - 1;
	t = CLAMP (t, 0.02f, 0.98f);
	v = lrg_mesh_data_add_vertex (mesh, pa[0] + (pb[0] - pa[0]) * t, pa[1] + (pb[1] - pa[1]) * t,
	                              pa[2] + (pb[2] - pa[2]) * t);
	g_hash_table_insert (edges, g_memdup2 (&key, sizeof key), GUINT_TO_POINTER (v + 1));
	return v;
}

/* The surface of the cones as a closed mesh (marching tetrahedra). */
static inline LrgMeshData *
shape_body (const ShapeCone *cones,
            guint            n_cones,
            gfloat           cell,
            gfloat           blend)
{
	static const guint     tets[6][4] = {
		{ 0, 1, 3, 7 }, { 0, 3, 2, 7 }, { 0, 2, 6, 7 }, { 0, 6, 4, 7 }, { 0, 4, 5, 7 }, { 0, 5, 1, 7 }
	};
	LrgMeshData           *mesh = lrg_mesh_data_new ();
	g_autoptr(GHashTable)  edges = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	g_autofree gfloat     *values = NULL;
	gfloat                 lo[3] = { 1e9f, 1e9f, 1e9f };
	gfloat                 hi[3] = { -1e9f, -1e9f, -1e9f };
	guint                  n[3];
	guint                  i;
	guint                  k;
	guint                  x;
	guint                  y;
	guint                  z;

	for (i = 0; i < n_cones; i++)
		for (k = 0; k < 3; k++)
		{
			gfloat r = MAX (cones[i].ra, cones[i].rb) + blend + 2.0f * cell;

			lo[k] = MIN (lo[k], MIN (cones[i].a[k], cones[i].b[k]) - r);
			hi[k] = MAX (hi[k], MAX (cones[i].a[k], cones[i].b[k]) + r);
		}
	for (k = 0; k < 3; k++)
		n[k] = (guint) ceilf ((hi[k] - lo[k]) / cell) + 1;
	values = g_new (gfloat, (gsize) n[0] * n[1] * n[2]);
#define SHAPE_AT(X, Y, Z) (((Z) * n[1] + (Y)) * n[0] + (X))
	for (z = 0; z < n[2]; z++)
		for (y = 0; y < n[1]; y++)
			for (x = 0; x < n[0]; x++)
			{
				gfloat p[3];

				p[0] = lo[0] + x * cell;
				p[1] = lo[1] + y * cell;
				p[2] = lo[2] + z * cell;
				values[SHAPE_AT (x, y, z)] = shape_distance (cones, n_cones, p, blend);
			}
	for (z = 0; z + 1 < n[2]; z++)
		for (y = 0; y + 1 < n[1]; y++)
			for (x = 0; x + 1 < n[0]; x++)
				for (i = 0; i < 6; i++)
				{
					guint  id[4];
					gfloat p[4][3];
					gfloat v[4];
					guint  in[4];
					guint  out[4];
					guint  n_in = 0;
					guint  n_out = 0;

					for (k = 0; k < 4; k++)
					{
						guint c = tets[i][k];
						guint cx = x + (c & 1);
						guint cy = y + ((c >> 1) & 1);
						guint cz = z + (c >> 2);

						id[k] = SHAPE_AT (cx, cy, cz);
						p[k][0] = lo[0] + cx * cell;
						p[k][1] = lo[1] + cy * cell;
						p[k][2] = lo[2] + cz * cell;
						v[k] = values[id[k]];
						if (v[k] < 0.0f)
							in[n_in++] = k;
						else
							out[n_out++] = k;
					}
#define SHAPE_EDGE(A, B) shape_edge (mesh, edges, id[A], id[B], p[A], p[B], v[A], v[B])
					if (n_in == 1)
						lrg_mesh_data_add_triangle (mesh, SHAPE_EDGE (in[0], out[0]),
						                            SHAPE_EDGE (in[0], out[1]),
						                            SHAPE_EDGE (in[0], out[2]));
					else if (n_in == 3)
						lrg_mesh_data_add_triangle (mesh, SHAPE_EDGE (in[0], out[0]),
						                            SHAPE_EDGE (in[1], out[0]),
						                            SHAPE_EDGE (in[2], out[0]));
					else if (n_in == 2)
						lrg_mesh_data_add_quad (mesh, SHAPE_EDGE (in[0], out[0]),
						                        SHAPE_EDGE (in[0], out[1]),
						                        SHAPE_EDGE (in[1], out[1]),
						                        SHAPE_EDGE (in[1], out[0]));
#undef SHAPE_EDGE
				}
#undef SHAPE_AT
	lrg_mesh_data_orient_outward (mesh);

	/* exact normals: those of the many slivers would show as dents */
	{
		const gfloat *positions = lrg_mesh_data_get_positions (mesh, NULL);
		gfloat       *normals = lrg_mesh_data_edit_normals (mesh);

		for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
		{
			for (k = 0; k < 3; k++)
			{
				gfloat a[3];
				gfloat b[3];

				memcpy (a, positions + i * 3, sizeof a);
				memcpy (b, positions + i * 3, sizeof b);
				a[k] -= 0.2f * cell;
				b[k] += 0.2f * cell;
				normals[i * 3 + k] = shape_distance (cones, n_cones, b, blend) -
				                     shape_distance (cones, n_cones, a, blend);
			}
			shape_normalize (normals + i * 3);
		}
	}
	return mesh;
}

/* ==========================================================================
 * Pictures
 * ========================================================================== */

/*
 * shape_picture:
 * Looks at the mesh from @from, straight, with a light over the left
 * shoulder.  Shows @texture, or the vertex colours, or grey.  @normal_map
 * bends the normals.  @lines are pairs of points drawn on top.
 */
static inline void
shape_picture (const LrgMeshData *mesh,
               const gfloat      *from,
               GrlImage          *texture,
               GrlImage          *normal_map,
               const gfloat      *lines,
               guint              n_lines,
               const gchar       *name)
{
	const gchar              *directory = g_getenv ("LRG_TEST_MESH_TOOLS_DIR");
	g_autofree gchar         *path = NULL;
	g_autoptr(LrgMeshSurface) surface = NULL;
	g_autoptr(GrlImage)       image = NULL;
	guint8                   *pixels;
	const gint                size = 512;
	gfloat                    lo[3];
	gfloat                    hi[3];
	gfloat                    middle[3];
	gfloat                    back[3];
	gfloat                    right[3];
	gfloat                    up[3];
	gfloat                    light[3];
	gfloat                    extent;
	GrlColor                  background = { 40, 44, 52, 255 };
	gint                      x;
	gint                      y;
	guint                     i;

	if (directory == NULL)
		return;
	surface = lrg_mesh_surface_new (mesh, NULL, NULL);
	g_assert_nonnull (surface);
	lrg_mesh_data_get_bounds (mesh, lo, hi);
	extent = 0.0f;
	for (i = 0; i < 3; i++)
	{
		middle[i] = 0.5f * (lo[i] + hi[i]);
		extent = MAX (extent, hi[i] - lo[i]);
		back[i] = from[i];
	}
	extent *= 0.62f;
	shape_normalize (back);
	right[0] = back[2];
	right[1] = 0.0f;
	right[2] = -back[0];
	if (fabsf (right[0]) + fabsf (right[2]) < 1e-3f)
		right[0] = 1.0f;
	shape_normalize (right);
	up[0] = back[1] * right[2] - back[2] * right[1];
	up[1] = back[2] * right[0] - back[0] * right[2];
	up[2] = back[0] * right[1] - back[1] * right[0];
	for (i = 0; i < 3; i++)
		light[i] = back[i] - 0.6f * right[i] + 0.8f * up[i];
	shape_normalize (light);

	image = grl_image_new_color (size, size, &background);
	pixels = grl_image_get_pixels (image, NULL);
	for (y = 0; y < size; y++)
		for (x = 0; x < size; x++)
		{
			gfloat       s = ((x + 0.5f) / size * 2.0f - 1.0f) * extent;
			gfloat       t = (1.0f - (y + 0.5f) / size * 2.0f) * extent;
			gfloat       origin[3];
			gfloat       direction[3];
			gfloat       color[4] = { 0.75f, 0.75f, 0.75f, 1.0f };
			gfloat       uv[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			gfloat       shade;
			LrgMeshPoint hit;

			for (i = 0; i < 3; i++)
			{
				origin[i] = middle[i] + right[i] * s + up[i] * t + back[i] * extent * 4.0f;
				direction[i] = -back[i];
			}
			if (!lrg_mesh_surface_ray_cast (surface, origin, direction, G_MAXFLOAT, &hit))
				continue;
			lrg_mesh_data_interpolate (mesh, LRG_MESH_ATTRIBUTE_UV, hit.triangle, hit.u, hit.v, uv);
			uv[0] -= floorf (uv[0]);
			uv[1] -= floorf (uv[1]);
			if (texture != NULL)
			{
				g_autoptr(GrlColor) c = grl_image_get_pixel (texture,
					MIN ((gint) (uv[0] * grl_image_get_width (texture)), grl_image_get_width (texture) - 1),
					MIN ((gint) (uv[1] * grl_image_get_height (texture)), grl_image_get_height (texture) - 1));
				gfloat a = c->a / 255.0f;

				color[0] = c->r / 255.0f * a + 0.75f * (1.0f - a);
				color[1] = c->g / 255.0f * a + 0.75f * (1.0f - a);
				color[2] = c->b / 255.0f * a + 0.75f * (1.0f - a);
			}
			else if (lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_COLOR))
			{
				lrg_mesh_data_interpolate (mesh, LRG_MESH_ATTRIBUTE_COLOR, hit.triangle, hit.u, hit.v, color);
				lrg_mesh_data_color_to_srgb (color, color);
			}
			if (normal_map != NULL)
			{
				g_autoptr(GrlColor) c = grl_image_get_pixel (normal_map,
					MIN ((gint) (uv[0] * grl_image_get_width (normal_map)), grl_image_get_width (normal_map) - 1),
					MIN ((gint) (uv[1] * grl_image_get_height (normal_map)), grl_image_get_height (normal_map) - 1));
				gfloat tangent[4];
				gfloat b[3];
				gfloat m[3];
				gfloat bent[3];

				lrg_mesh_data_interpolate (mesh, LRG_MESH_ATTRIBUTE_TANGENT, hit.triangle, hit.u, hit.v,
				                           tangent);
				b[0] = (hit.normal[1] * tangent[2] - hit.normal[2] * tangent[1]) * tangent[3];
				b[1] = (hit.normal[2] * tangent[0] - hit.normal[0] * tangent[2]) * tangent[3];
				b[2] = (hit.normal[0] * tangent[1] - hit.normal[1] * tangent[0]) * tangent[3];
				m[0] = c->r / 127.5f - 1.0f;
				m[1] = c->g / 127.5f - 1.0f;
				m[2] = c->b / 127.5f - 1.0f;
				for (i = 0; i < 3; i++)
					bent[i] = tangent[i] * m[0] + b[i] * m[1] + hit.normal[i] * m[2];
				shape_normalize (bent);
				memcpy (hit.normal, bent, sizeof bent);
			}
			shade = hit.normal[0] * light[0] + hit.normal[1] * light[1] + hit.normal[2] * light[2];
			shade = 0.25f + 0.75f * MAX (shade, 0.0f);
			if (hit.backface)
			{
				/* a hole or a turned triangle must be seen */
				color[0] = 1.0f;
				color[1] = color[2] = 0.0f;
			}
			for (i = 0; i < 3; i++)
				pixels[(y * size + x) * 4 + i] = (guint8) (CLAMP (color[i] * shade, 0.0f, 1.0f) * 255.0f);
		}
	for (i = 0; i < n_lines; i++)
	{
		GrlVector2 end[2];
		GrlColor   bone = { 255, 210, 60, 255 };
		GrlColor   joint = { 230, 60, 60, 255 };
		guint      k;

		for (k = 0; k < 2; k++)
		{
			const gfloat *p = lines + (i * 2 + k) * 3;
			gfloat        s = 0.0f;
			gfloat        t = 0.0f;
			guint         c;

			for (c = 0; c < 3; c++)
			{
				s += (p[c] - middle[c]) * right[c];
				t += (p[c] - middle[c]) * up[c];
			}
			end[k].x = (s / extent * 0.5f + 0.5f) * size;
			end[k].y = (0.5f - t / extent * 0.5f) * size;
		}
		grl_image_draw_line_ex (image, &end[0], &end[1], 2, &bone);
		grl_image_draw_circle (image, (gint) end[0].x, (gint) end[0].y, 3, &joint);
	}
	path = g_strdup_printf ("%s/%s.png", directory, name);
	g_assert_true (grl_image_export (image, path));
}

/* Writes a texture as it is. */
static inline void
shape_save_image (GrlImage    *image,
                  const gchar *name)
{
	const gchar      *directory = g_getenv ("LRG_TEST_MESH_TOOLS_DIR");
	g_autofree gchar *path = NULL;

	if (directory == NULL)
		return;
	path = g_strdup_printf ("%s/%s.png", directory, name);
	g_assert_true (grl_image_export (image, path));
}
