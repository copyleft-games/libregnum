/* lrg-procedural-texture-bake.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgProceduralTexture onto things: images, material maps, the vertex
 * colours of a mesh, displacement, and the points and normals a ray
 * caster asks for.
 *
 * Rows of pixels and blocks of vertices are spread over threads; each
 * writes only its own part, so the result does not depend on their number.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-parallel-rows-private.h"
#include "lrg-procedural-texture-private.h"
#include "../scene/lrg-mesh-data-private.h"
#include "../scene/lrg-texel-map-private.h"

#define MAX_IMAGE_SIZE (16384u)
#define TILE_MARGIN    (0.25f)
#define VERTEX_BLOCK   (1024u)

/* ==========================================================================
 * Images
 * ========================================================================== */

typedef struct
{
	const LrgPtProgram *program;
	guint               width;
	guint               height;
	guint               samples;
	gfloat              size;
	gboolean            tileable;
	gboolean            glow_as_color;  /* the colour is the emission */
	/* one entry per pixel; the ones nobody asked for are NULL */
	guint8             *color;     /* RGBA */
	guint8             *orm;       /* occlusion, roughness, metallic, 255 */
	guint8             *emission;  /* RGB, 255 */
	gfloat             *heights;
	gfloat             *normals;   /* tangent space, xyz */
} Bake;

static inline guint8
to_byte (gfloat x)
{
	/* NaN, the slope between two huge heights, is 0 */
	return x > 0.0f ? (guint8) (MIN (x, 1.0f) * 255.0f + 0.5f) : 0;
}

static void
sample_plane (const Bake          *bake,
              gfloat               u,
              gfloat               v,
              LrgProceduralSample *out)
{
	LrgProceduralPoint point;

	lrg_procedural_point_init (&point);
	point.position[0] = u * bake->size;
	point.position[1] = -v * bake->size;
	point.normal[1] = 0.0f;
	point.normal[2] = 1.0f;
	point.uv[0] = u;
	point.uv[1] = v;
	point.uv_footprint = 1.0f / (MIN (bake->width, bake->height) * bake->samples);
	point.footprint = point.uv_footprint * bake->size;
	_lrg_pt_program_evaluate (bake->program, &point, out);
}

static void
add_sample (LrgProceduralSample       *sum,
            const LrgProceduralSample *sample,
            gfloat                     weight)
{
	guint c;

	for (c = 0; c < 4; c++)
		sum->color[c] += weight * sample->color[c];
	for (c = 0; c < 3; c++)
	{
		sum->emission[c] += weight * sample->emission[c];
		sum->normal[c] += weight * sample->normal[c];
	}
	sum->roughness += weight * sample->roughness;
	sum->metallic += weight * sample->metallic;
	sum->occlusion += weight * sample->occlusion;
	sum->height += weight * sample->height;
}

/* how much of the pattern itself is seen at a coordinate of a tile; the
 * rest is the piece one tile further on */
static inline gfloat
tile_weight (gfloat t)
{
	if (t >= TILE_MARGIN)
		return 1.0f;
	t = MAX (t, 0.0f) / TILE_MARGIN;
	return t * t * (3.0f - 2.0f * t);
}

static void
bake_row (guint    y,
          gpointer user_data)
{
	Bake *bake = (Bake *) user_data;
	const guint n = bake->samples;
	const gfloat weight = 1.0f / (n * n);
	guint x;
	guint sx;
	guint sy;

	for (x = 0; x < bake->width; x++)
	{
		gsize at = (gsize) y * bake->width + x;
		LrgProceduralSample sum;
		LrgProceduralSample sample;
		gfloat color[4];

		memset (&sum, 0, sizeof (sum));
		for (sy = 0; sy < n; sy++)
			for (sx = 0; sx < n; sx++)
			{
				gfloat u = (x + (sx + 0.5f) / n) / bake->width;
				gfloat v = (y + (sy + 0.5f) / n) / bake->height;
				gfloat wu = bake->tileable ? tile_weight (u) : 1.0f;
				gfloat wv = bake->tileable ? tile_weight (v) : 1.0f;

				sample_plane (bake, u, v, &sample);
				add_sample (&sum, &sample, weight * wu * wv);
				if (wu < 1.0f)
				{
					sample_plane (bake, u + 1.0f, v, &sample);
					add_sample (&sum, &sample, weight * (1.0f - wu) * wv);
				}
				if (wv < 1.0f)
				{
					sample_plane (bake, u, v + 1.0f, &sample);
					add_sample (&sum, &sample, weight * wu * (1.0f - wv));
				}
				if (wu < 1.0f && wv < 1.0f)
				{
					sample_plane (bake, u + 1.0f, v + 1.0f, &sample);
					add_sample (&sum, &sample, weight * (1.0f - wu) * (1.0f - wv));
				}
			}

		if (bake->color != NULL)
		{
			if (bake->glow_as_color)
				memcpy (sum.color, sum.emission, sizeof (sum.emission));
			lrg_mesh_data_color_to_srgb (sum.color, color);
			bake->color[at * 4 + 0] = to_byte (color[0]);
			bake->color[at * 4 + 1] = to_byte (color[1]);
			bake->color[at * 4 + 2] = to_byte (color[2]);
			bake->color[at * 4 + 3] = to_byte (color[3]);
		}
		if (bake->orm != NULL)
		{
			bake->orm[at * 4 + 0] = to_byte (sum.occlusion);
			bake->orm[at * 4 + 1] = to_byte (sum.roughness);
			bake->orm[at * 4 + 2] = to_byte (sum.metallic);
			bake->orm[at * 4 + 3] = 255;
		}
		if (bake->emission != NULL)
		{
			gfloat linear[4];

			memcpy (linear, sum.emission, sizeof (sum.emission));
			linear[3] = 1.0f;
			lrg_mesh_data_color_to_srgb (linear, color);
			bake->emission[at * 4 + 0] = to_byte (color[0]);
			bake->emission[at * 4 + 1] = to_byte (color[1]);
			bake->emission[at * 4 + 2] = to_byte (color[2]);
			bake->emission[at * 4 + 3] = 255;
		}
		if (bake->heights != NULL)
			bake->heights[at] = sum.height;
		if (bake->normals != NULL)
		{
			/* the plane's v runs along -Y */
			bake->normals[at * 3 + 0] = sum.normal[0];
			bake->normals[at * 3 + 1] = -sum.normal[1];
			bake->normals[at * 3 + 2] = sum.normal[2];
		}
	}
}

static gboolean
bake_begin (Bake                  *bake,
            LrgProceduralTexture  *self,
            guint                  width,
            guint                  height,
            GError               **error)
{
	memset (bake, 0, sizeof (*bake));
	if (width == 0 || height == 0 || width > MAX_IMAGE_SIZE || height > MAX_IMAGE_SIZE)
	{
		g_set_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_LIMIT,
		             "cannot render %u x %u pixels", width, height);
		return FALSE;
	}
	bake->program = _lrg_procedural_texture_get_program (self, error);
	if (bake->program == NULL)
		return FALSE;
	bake->width = width;
	bake->height = height;
	bake->samples = lrg_procedural_texture_get_samples (self);
	bake->size = lrg_procedural_texture_get_plane_size (self);
	bake->tileable = lrg_procedural_texture_get_tileable (self);
	return TRUE;
}

static void
bake_clear (Bake *bake)
{
	g_free (bake->color);
	g_free (bake->orm);
	g_free (bake->emission);
	g_free (bake->heights);
	g_free (bake->normals);
}

static GrlImage *
to_image (const Bake   *bake,
          const guint8 *rgba)
{
	return grl_image_new_from_pixels ((gint) bake->width, (gint) bake->height,
	                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, rgba);
}

/* one channel of an RGBA buffer as grey */
static GrlImage *
to_grey_image (const Bake   *bake,
               const guint8 *rgba,
               guint         channel)
{
	gsize n = (gsize) bake->width * bake->height;
	g_autofree guint8 *grey = g_malloc (n * 4);
	gsize i;

	for (i = 0; i < n; i++)
	{
		memset (grey + i * 4, rgba[i * 4 + channel], 3);
		grey[i * 4 + 3] = 255;
	}
	return to_image (bake, grey);
}

static GrlImage *
to_height_image (const Bake *bake)
{
	gsize n = (gsize) bake->width * bake->height;
	g_autofree guint8 *grey = g_malloc (n * 4);
	gsize i;

	for (i = 0; i < n; i++)
	{
		memset (grey + i * 4, to_byte (bake->heights[i]), 3);
		grey[i * 4 + 3] = 255;
	}
	return to_image (bake, grey);
}

/* the slope of the heights along one axis, in heights per unit of uv */
static gfloat
slope (const Bake *bake,
       guint       x,
       guint       y,
       gboolean    vertical)
{
	guint n = vertical ? bake->height : bake->width;
	guint i = vertical ? y : x;
	guint before = i > 0 ? i - 1 : bake->tileable ? n - 1 : 0;
	guint after = i + 1 < n ? i + 1 : bake->tileable ? 0 : n - 1;
	guint span = bake->tileable ? 2 : after - before;
	gsize w = bake->width;

	if (span == 0)
		return 0.0f;
	if (vertical)
		return (bake->heights[after * w + x] - bake->heights[before * w + x]) * n / span;
	return (bake->heights[y * w + after] - bake->heights[y * w + before]) * n / span;
}

static GrlImage *
to_normal_image (const Bake *bake,
                 gfloat      height_scale)
{
	g_autofree guint8 *rgba = g_malloc ((gsize) bake->width * bake->height * 4);
	guint x;
	guint y;
	guint c;

	for (y = 0; y < bake->height; y++)
		for (x = 0; x < bake->width; x++)
		{
			gsize at = (gsize) y * bake->width + x;
			const gfloat *base = bake->normals + at * 3;
			gfloat z = MAX (base[2], 1e-3f);
			gfloat n[3];
			gfloat len;

			/* slopes add up */
			n[0] = base[0] / z - slope (bake, x, y, FALSE) * height_scale / bake->size;
			n[1] = base[1] / z - slope (bake, x, y, TRUE) * height_scale / bake->size;
			n[2] = 1.0f;
			len = sqrtf (n[0] * n[0] + n[1] * n[1] + 1.0f);
			for (c = 0; c < 3; c++)
				rgba[at * 4 + c] = to_byte (0.5f + 0.5f * n[c] / len);
			rgba[at * 4 + 3] = 255;
		}
	return to_image (bake, rgba);
}

GrlImage *
lrg_procedural_texture_render_image (LrgProceduralTexture  *self,
                                     LrgProceduralChannel   channel,
                                     guint                  width,
                                     guint                  height,
                                     GError               **error)
{
	GrlImage *image = NULL;
	Bake bake;
	gsize n;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!bake_begin (&bake, self, width, height, error))
		return NULL;
	n = (gsize) width * height;
	switch (channel)
	{
	case LRG_PROCEDURAL_CHANNEL_NORMAL:
		bake.heights = g_new (gfloat, n);
		bake.normals = g_new (gfloat, n * 3);
		break;
	case LRG_PROCEDURAL_CHANNEL_HEIGHT:
		bake.heights = g_new (gfloat, n);
		break;
	case LRG_PROCEDURAL_CHANNEL_EMISSION:
		bake.emission = g_malloc (n * 4);
		break;
	case LRG_PROCEDURAL_CHANNEL_OCCLUSION:
	case LRG_PROCEDURAL_CHANNEL_ROUGHNESS:
	case LRG_PROCEDURAL_CHANNEL_METALLIC:
	case LRG_PROCEDURAL_CHANNEL_ORM:
		bake.orm = g_malloc (n * 4);
		break;
	case LRG_PROCEDURAL_CHANNEL_COLOR:
	default:
		bake.color = g_malloc (n * 4);
		break;
	}
	lrg_parallel_rows (height, bake_row, &bake);

	switch (channel)
	{
	case LRG_PROCEDURAL_CHANNEL_NORMAL:
		image = to_normal_image (&bake, lrg_procedural_texture_get_height_scale (self));
		break;
	case LRG_PROCEDURAL_CHANNEL_HEIGHT:
		image = to_height_image (&bake);
		break;
	case LRG_PROCEDURAL_CHANNEL_EMISSION:
		image = to_image (&bake, bake.emission);
		break;
	case LRG_PROCEDURAL_CHANNEL_OCCLUSION:
		image = to_grey_image (&bake, bake.orm, 0);
		break;
	case LRG_PROCEDURAL_CHANNEL_ROUGHNESS:
		image = to_grey_image (&bake, bake.orm, 1);
		break;
	case LRG_PROCEDURAL_CHANNEL_METALLIC:
		image = to_grey_image (&bake, bake.orm, 2);
		break;
	case LRG_PROCEDURAL_CHANNEL_ORM:
		image = to_image (&bake, bake.orm);
		break;
	case LRG_PROCEDURAL_CHANNEL_COLOR:
	default:
		image = to_image (&bake, bake.color);
		break;
	}
	bake_clear (&bake);
	return image;
}

/* writes one map and points the material at it */
static gboolean
save_map (LrgMaterial      *material,
          LrgMaterialSlot   slot,
          GrlImage         *image,
          const gchar      *directory,
          const gchar      *base,
          const gchar      *suffix,
          GError          **error)
{
	g_autofree gchar *file = g_strdup_printf ("%s-%s.png", base, suffix);
	g_autofree gchar *path = g_build_filename (directory, file, NULL);

	if (image == NULL || !grl_image_export (image, path))
	{
		g_set_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_IO,
		             "%s cannot be written", path);
		return FALSE;
	}
	lrg_material_set_texture_ref (material, slot, path);
	return TRUE;
}

LrgMaterial *
lrg_procedural_texture_save_material (LrgProceduralTexture  *self,
                                      const gchar           *directory,
                                      guint                  width,
                                      guint                  height,
                                      GError               **error)
{
	g_autoptr(LrgMaterial) material = NULL;
	g_autofree gchar *base = NULL;
	Bake bake;
	const LrgPtInst *output;
	const LrgPtInput *clip;
	gboolean unlit;
	gboolean relief;
	gboolean ok;
	gsize n;
	gsize i;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), NULL);
	g_return_val_if_fail (directory != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_test (directory, G_FILE_TEST_IS_DIR))
	{
		g_set_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_IO,
		             "%s is not a directory", directory);
		return NULL;
	}
	if (!bake_begin (&bake, self, width, height, error))
		return NULL;
	n = (gsize) width * height;
	output = &bake.program->inst[bake.program->n - 1];
	unlit = output->op == LRG_PT_UNLIT_OUTPUT;
	clip = &output->in[unlit ? 2 : LRG_PT_OUT_ALPHA_CLIP];
	relief = !unlit && (bake.program->uses_height || bake.program->uses_normal);
	bake.glow_as_color = unlit;
	bake.color = g_malloc (n * 4);
	if (!unlit)
		bake.orm = g_malloc (n * 4);
	if (!unlit && bake.program->uses_emission)
		bake.emission = g_malloc (n * 4);
	if (relief)
	{
		bake.heights = g_new (gfloat, n);
		bake.normals = g_new (gfloat, n * 3);
	}
	lrg_parallel_rows (height, bake_row, &bake);

	/* the name as a file name */
	base = g_strdup (lrg_procedural_texture_get_name (self));
	for (i = 0; base[i] != '\0'; i++)
		if (!g_ascii_isalnum (base[i]) && base[i] != '-' && base[i] != '_')
			base[i] = '-';

	material = lrg_material_new ();
	lrg_material_set_name (material, lrg_procedural_texture_get_name (self));
	/* the render state of the output node, whose choices are in the order
	 * of the enumerations */
	lrg_material_set_blend_mode (material, (LrgMaterialBlendMode) (gint) output->p[0]);
	lrg_material_set_cull_mode (material, (LrgMaterialCullMode) (gint) output->p[1]);
	if (clip->source == LRG_PT_SRC_CONSTANT && clip->k[0] > 0.0f)
	{
		lrg_material_set_alpha_cutoff (material, MIN (clip->k[0], 1.0f));
		/* the shader cuts whatever the mode; a material only when asked */
		if (output->p[0] == 0.0f)
			lrg_material_set_blend_mode (material, LRG_MATERIAL_BLEND_CUTOUT);
	}
	if (unlit)
		lrg_material_set_shading_model (material, LRG_SHADING_MODEL_UNLIT);
	else
	{
		/* the ORM map scales these */
		lrg_material_set_metallic (material, 1.0f);
		lrg_material_set_roughness (material, 1.0f);
	}
	{
		g_autoptr(GrlImage) color = to_image (&bake, bake.color);
		g_autoptr(GrlImage) orm = unlit ? NULL : to_image (&bake, bake.orm);
		g_autoptr(GrlImage) normal = NULL;
		g_autoptr(GrlImage) emission = NULL;

		ok = save_map (material, LRG_MATERIAL_SLOT_ALBEDO, color, directory, base, "albedo", error) &&
		     (unlit || save_map (material, LRG_MATERIAL_SLOT_ORM, orm, directory, base, "orm", error));
		if (ok && relief)
		{
			normal = to_normal_image (&bake, lrg_procedural_texture_get_height_scale (self));
			ok = save_map (material, LRG_MATERIAL_SLOT_NORMAL, normal, directory, base, "normal", error);
		}
		if (ok && bake.emission != NULL)
		{
			emission = to_image (&bake, bake.emission);
			ok = save_map (material, LRG_MATERIAL_SLOT_EMISSION, emission, directory, base, "emission", error);
			lrg_material_set_emission_color (material, 1.0f, 1.0f, 1.0f);
			lrg_material_set_emission_strength (material, 1.0f);
		}
	}
	bake_clear (&bake);
	return ok ? g_steal_pointer (&material) : NULL;
}

/* ==========================================================================
 * Points
 * ========================================================================== */

static inline gfloat
dot3 (const gfloat *a,
      const gfloat *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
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

static gboolean
normalize3 (gfloat *v)
{
	gfloat len = sqrtf (dot3 (v, v));

	if (!(len > 1e-20f) || !isfinite (len))
		return FALSE;
	v[0] /= len;
	v[1] /= len;
	v[2] /= len;
	return TRUE;
}

/* Gives a point the value of the mesh's layer @name; those named
 * `curvature` and `random` set the members too.  A name the mesh does not
 * have, or one the point has no room for, changes nothing. */
static void
point_take_layer (LrgProceduralPoint *self,
                  const LrgMeshData  *mesh,
                  const gchar        *name,
                  guint               triangle,
                  gfloat              u,
                  gfloat              v)
{
	gfloat values[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	guint n = 0;

	if (lrg_mesh_data_get_layer (mesh, name, &n, NULL) == NULL || n == 0 || n > 4 ||
	    !lrg_mesh_data_interpolate_layer (mesh, name, triangle, u, v, values))
		return;
	if (n == 1 && g_strcmp0 (name, "curvature") == 0)
		self->curvature = values[0];
	if (n == 1 && g_strcmp0 (name, "random") == 0)
		self->random = values[0];
	if (self->n_layers < LRG_PROCEDURAL_POINT_MAX_LAYERS)
		lrg_procedural_point_set_layer (self, name, values, n);
}

/* All of a point of a mesh but its layers.  The three corners are checked
 * here, the rest of the index buffer is not looked at. */
static gboolean
point_set_surface (LrgProceduralPoint *self,
                   const LrgMeshData  *mesh,
                   guint               triangle,
                   gfloat              u,
                   gfloat              v)
{
	const gfloat *positions;
	const gfloat *uvs;
	const guint32 *indices;
	const gfloat *p[3];
	gfloat e1[3];
	gfloat e2[3];
	guint i;
	guint c;

	if (triangle >= lrg_mesh_data_get_n_triangles (mesh))
		return FALSE;
	positions = lrg_mesh_data_get_positions (mesh, NULL);
	indices = lrg_mesh_data_get_indices (mesh, NULL) + (gsize) triangle * 3;
	for (i = 0; i < 3; i++)
		if (indices[i] >= lrg_mesh_data_get_n_vertices (mesh))
			return FALSE;
	uvs = lrg_mesh_data_get_uvs (mesh, NULL);
	for (i = 0; i < 3; i++)
		p[i] = positions + (gsize) indices[i] * 3;
	for (c = 0; c < 3; c++)
	{
		self->position[c] = (1.0f - u - v) * p[0][c] + u * p[1][c] + v * p[2][c];
		e1[c] = p[1][c] - p[0][c];
		e2[c] = p[2][c] - p[0][c];
	}
	if (!lrg_mesh_data_interpolate (mesh, LRG_MESH_ATTRIBUTE_NORMAL, triangle, u, v, self->normal) ||
	    !normalize3 (self->normal))
	{
		cross3 (e1, e2, self->normal);
		if (!normalize3 (self->normal))
		{
			self->normal[0] = self->normal[2] = 0.0f;
			self->normal[1] = 1.0f;
		}
	}
	if (!lrg_mesh_data_interpolate (mesh, LRG_MESH_ATTRIBUTE_COLOR, triangle, u, v, self->color))
		for (c = 0; c < 4; c++)
			self->color[c] = 1.0f;
	memset (self->uv, 0, sizeof (self->uv));
	memset (self->dpdu, 0, sizeof (self->dpdu));
	memset (self->dpdv, 0, sizeof (self->dpdv));
	if (uvs != NULL)
	{
		const gfloat *a = uvs + (gsize) indices[0] * 2;
		const gfloat *b = uvs + (gsize) indices[1] * 2;
		const gfloat *d = uvs + (gsize) indices[2] * 2;
		gfloat du1 = b[0] - a[0];
		gfloat dv1 = b[1] - a[1];
		gfloat du2 = d[0] - a[0];
		gfloat dv2 = d[1] - a[1];
		gfloat det = du1 * dv2 - du2 * dv1;

		self->uv[0] = a[0] + u * du1 + v * du2;
		self->uv[1] = a[1] + u * dv1 + v * dv2;
		if (fabsf (det) > 1e-20f)
			for (c = 0; c < 3; c++)
			{
				self->dpdu[c] = (e1[c] * dv2 - e2[c] * dv1) / det;
				self->dpdv[c] = (e2[c] * du1 - e1[c] * du2) / det;
			}
	}
	return TRUE;
}

gboolean
lrg_procedural_point_set_from_mesh (LrgProceduralPoint *self,
                                    const LrgMeshData  *mesh,
                                    guint               triangle,
                                    gfloat              u,
                                    gfloat              v)
{
	guint i;

	g_return_val_if_fail (self != NULL && mesh != NULL, FALSE);

	if (!point_set_surface (self, mesh, triangle, u, v))
		return FALSE;
	self->n_layers = 0;
	for (i = 0; i < lrg_mesh_data_get_n_layers (mesh); i++)
		point_take_layer (self, mesh, lrg_mesh_data_get_layer_name (mesh, i), triangle, u, v);
	return TRUE;
}

/* @point moved by @step along the unit tangent @t, the uv following */
static void
step_point (const LrgProceduralPoint *point,
            const gfloat             *t,
            gfloat                    step,
            LrgProceduralPoint       *out)
{
	gfloat a = dot3 (point->dpdu, point->dpdu);
	gfloat b = dot3 (point->dpdu, point->dpdv);
	gfloat c = dot3 (point->dpdv, point->dpdv);
	gfloat det = a * c - b * b;
	guint i;

	*out = *point;
	for (i = 0; i < 3; i++)
		out->position[i] += step * t[i];
	if (det > 1e-12f * a * c && det > 0.0f)
	{
		gfloat tu = dot3 (point->dpdu, t);
		gfloat tv = dot3 (point->dpdv, t);

		out->uv[0] += step * (c * tu - b * tv) / det;
		out->uv[1] += step * (a * tv - b * tu) / det;
	}
}

gboolean
lrg_procedural_texture_evaluate_normal (LrgProceduralTexture      *self,
                                        const LrgProceduralPoint  *point,
                                        gfloat                    *out_normal,
                                        GError                   **error)
{
	const LrgPtProgram *program;
	LrgProceduralSample sample;
	LrgProceduralPoint moved;
	gfloat axis[3] = { 0.0f, 0.0f, 0.0f };
	gfloat t[3];
	gfloat b[3];
	gfloat normal[3];
	gfloat h[3];
	gfloat step;
	gfloat scale;
	guint c;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), FALSE);
	g_return_val_if_fail (point != NULL && out_normal != NULL, FALSE);

	/* @out_normal may be the point's own */
	memcpy (normal, point->normal, sizeof (normal));
	program = _lrg_procedural_texture_get_program (self, error);
	if (program == NULL)
	{
		memcpy (out_normal, normal, sizeof (normal));
		return FALSE;
	}
	if (program->uses_normal)
	{
		_lrg_pt_program_evaluate (program, point, &sample);
		memcpy (normal, sample.normal, sizeof (normal));
	}
	scale = lrg_procedural_texture_get_height_scale (self);
	if (program->uses_height && scale != 0.0f)
	{
		/* two tangents of the surface itself */
		c = fabsf (point->normal[0]) < 0.6f ? 0 : 1;
		axis[c] = 1.0f;
		cross3 (point->normal, axis, t);
		if (normalize3 (t))
		{
			cross3 (point->normal, t, b);
			step = point->footprint > 0.0f ? 0.5f * point->footprint : MAX (1e-4f, 0.05f * fabsf (scale));
			h[0] = _lrg_pt_program_height (program, point);
			step_point (point, t, step, &moved);
			h[1] = _lrg_pt_program_height (program, &moved);
			step_point (point, b, step, &moved);
			h[2] = _lrg_pt_program_height (program, &moved);
			for (c = 0; c < 3; c++)
				normal[c] -= scale / step * ((h[1] - h[0]) * t[c] + (h[2] - h[0]) * b[c]);
			if (!normalize3 (normal))
				memcpy (normal, point->normal, sizeof (normal));
		}
	}
	memcpy (out_normal, normal, sizeof (normal));
	return TRUE;
}

/* ==========================================================================
 * Meshes
 * ========================================================================== */

/* what the vertices at one place have in common */
typedef struct
{
	gfloat normal[3];     /* mean of the triangles by their angles */
	gfloat edge_length;   /* mean length of the edges */
	gfloat curvature;
	guint  n_edges;
} Place;

static guint
position_hash (gconstpointer key)
{
	const gfloat *p = (const gfloat *) key;
	guint32 h = 0;
	guint c;

	for (c = 0; c < 3; c++)
	{
		gfloat x = p[c] + 0.0f;  /* -0 and 0 are the same place */
		guint32 bits;

		memcpy (&bits, &x, sizeof (bits));
		h = (h ^ bits) * 0x01000193u;
		h ^= h >> 15;
	}
	return h;
}

static gboolean
position_equal (gconstpointer a,
                gconstpointer b)
{
	const gfloat *p = (const gfloat *) a;
	const gfloat *q = (const gfloat *) b;

	return p[0] == q[0] && p[1] == q[1] && p[2] == q[2];
}

/* gives every vertex its place; the caller frees both arrays */
static Place *
find_places (const LrgMeshData  *mesh,
             guint32           **out_place_of,
             guint              *out_n_places)
{
	guint n_vertices = lrg_mesh_data_get_n_vertices (mesh);
	guint n_triangles = lrg_mesh_data_get_n_triangles (mesh);
	const gfloat *positions = lrg_mesh_data_get_positions (mesh, NULL);
	const guint32 *indices = lrg_mesh_data_get_indices (mesh, NULL);
	g_autoptr(GHashTable) table = g_hash_table_new (position_hash, position_equal);
	guint32 *place_of = g_new (guint32, n_vertices);
	Place *places;
	guint n_places = 0;
	guint i;
	guint k;
	guint c;

	for (i = 0; i < n_vertices; i++)
	{
		gfloat *key = (gfloat *) (positions + (gsize) i * 3);
		gpointer found = g_hash_table_lookup (table, key);

		if (found == NULL)
		{
			found = GUINT_TO_POINTER (++n_places);
			g_hash_table_insert (table, key, found);
		}
		place_of[i] = GPOINTER_TO_UINT (found) - 1;
	}
	places = g_new0 (Place, MAX (n_places, 1));

	for (i = 0; i < n_triangles; i++)
	{
		const guint32 *t = indices + (gsize) i * 3;
		gfloat e1[3];
		gfloat e2[3];
		gfloat n[3];

		for (c = 0; c < 3; c++)
		{
			e1[c] = positions[(gsize) t[1] * 3 + c] - positions[(gsize) t[0] * 3 + c];
			e2[c] = positions[(gsize) t[2] * 3 + c] - positions[(gsize) t[0] * 3 + c];
		}
		cross3 (e1, e2, n);
		if (!normalize3 (n))
			continue;
		/* by its angle at the corner, so that the way a face is cut into
		 * triangles does not matter */
		for (k = 0; k < 3; k++)
		{
			const gfloat *p = positions + (gsize) t[k] * 3;
			const gfloat *q = positions + (gsize) t[(k + 1) % 3] * 3;
			const gfloat *r = positions + (gsize) t[(k + 2) % 3] * 3;
			gfloat angle;

			for (c = 0; c < 3; c++)
			{
				e1[c] = q[c] - p[c];
				e2[c] = r[c] - p[c];
			}
			if (!normalize3 (e1) || !normalize3 (e2))
				continue;
			angle = acosf (CLAMP (dot3 (e1, e2), -1.0f, 1.0f));
			for (c = 0; c < 3; c++)
				places[place_of[t[k]]].normal[c] += angle * n[c];
		}
	}
	for (i = 0; i < n_places; i++)
		if (!normalize3 (places[i].normal))
			memset (places[i].normal, 0, sizeof (places[i].normal));

	/* along an edge the normal turns by its length times the curvature */
	for (i = 0; i < n_triangles; i++)
		for (k = 0; k < 3; k++)
		{
			guint32 va = indices[(gsize) i * 3 + k];
			guint32 vb = indices[(gsize) i * 3 + (k + 1) % 3];
			Place *a = &places[place_of[va]];
			Place *b = &places[place_of[vb]];
			gfloat d[3];
			gfloat turn[3];
			gfloat len2;
			gfloat curvature;

			for (c = 0; c < 3; c++)
			{
				d[c] = positions[(gsize) vb * 3 + c] - positions[(gsize) va * 3 + c];
				turn[c] = b->normal[c] - a->normal[c];
			}
			len2 = dot3 (d, d);
			if (!(len2 > 0.0f))
				continue;
			curvature = dot3 (turn, d) / len2;
			a->curvature += curvature;
			b->curvature += curvature;
			a->edge_length += sqrtf (len2);
			b->edge_length += sqrtf (len2);
			a->n_edges++;
			b->n_edges++;
		}
	for (i = 0; i < n_places; i++)
		if (places[i].n_edges > 0)
		{
			places[i].curvature /= places[i].n_edges;
			places[i].edge_length /= places[i].n_edges;
		}
	*out_place_of = place_of;
	*out_n_places = n_places;
	return places;
}

gboolean
lrg_procedural_texture_compute_curvature (LrgMeshData *mesh,
                                          const gchar *layer)
{
	g_autofree guint32 *place_of = NULL;
	g_autofree Place *places = NULL;
	g_autofree gfloat *values = NULL;
	guint n_places;
	guint n;
	guint i;

	g_return_val_if_fail (mesh != NULL, FALSE);

	if (lrg_mesh_data_get_n_triangles (mesh) == 0 || !_lrg_mesh_data_check_indices (mesh, G_STRFUNC, NULL))
		return FALSE;
	places = find_places (mesh, &place_of, &n_places);
	n = lrg_mesh_data_get_n_vertices (mesh);
	values = g_new (gfloat, n);
	for (i = 0; i < n; i++)
		values[i] = places[place_of[i]].curvature;
	return lrg_mesh_data_set_layer (mesh, layer != NULL ? layer : "curvature", 1, values, n);
}

typedef struct
{
	const LrgPtProgram *program;
	guint               n_vertices;
	const gfloat       *positions;
	const gfloat       *normals;
	const gfloat       *uvs;
	const gfloat       *colors;
	const gfloat       *curvature;
	const gfloat       *random;
	gfloat              instance;
	const Place        *places;
	const guint32      *place_of;
	const gfloat       *uv_edge;
	guint               n_layers;
	const gchar        *layer_name[LRG_PROCEDURAL_POINT_MAX_LAYERS];
	const gfloat       *layer[LRG_PROCEDURAL_POINT_MAX_LAYERS];
	guint               layer_width[LRG_PROCEDURAL_POINT_MAX_LAYERS];
	/* results */
	gfloat             *out_color;
	gfloat             *out_surface;  /* roughness, metallic, occlusion, height */
	gfloat             *out_height;
} MeshJob;

static void
mesh_block (guint    block,
            gpointer user_data)
{
	MeshJob *job = (MeshJob *) user_data;
	guint first = block * VERTEX_BLOCK;
	guint last = MIN (first + VERTEX_BLOCK, job->n_vertices);
	guint i;
	guint k;

	for (i = first; i < last; i++)
	{
		const Place *place = &job->places[job->place_of[i]];
		LrgProceduralPoint point;
		LrgProceduralSample sample;

		lrg_procedural_point_init (&point);
		memcpy (point.position, job->positions + (gsize) i * 3, sizeof (point.position));
		memcpy (point.normal, job->normals != NULL ? job->normals + (gsize) i * 3 : place->normal,
		        sizeof (point.normal));
		if (job->uvs != NULL)
			memcpy (point.uv, job->uvs + (gsize) i * 2, sizeof (point.uv));
		if (job->colors != NULL)
			memcpy (point.color, job->colors + (gsize) i * 4, sizeof (point.color));
		point.curvature = job->curvature != NULL ? job->curvature[i] : place->curvature;
		point.random = job->random != NULL ? job->random[i] : job->instance;
		point.footprint = place->edge_length;
		point.uv_footprint = job->uv_edge[i];
		for (k = 0; k < job->n_layers; k++)
			lrg_procedural_point_set_layer (&point, job->layer_name[k],
			                                job->layer[k] + (gsize) i * job->layer_width[k],
			                                job->layer_width[k]);
		if (job->out_height != NULL)
		{
			job->out_height[i] = _lrg_pt_program_height (job->program, &point);
			continue;
		}
		_lrg_pt_program_evaluate (job->program, &point, &sample);
		memcpy (job->out_color + (gsize) i * 4, sample.color, sizeof (sample.color));
		/* a glowing texture paints its own light */
		if (job->program->inst[job->program->n - 1].op == LRG_PT_UNLIT_OUTPUT)
			memcpy (job->out_color + (gsize) i * 4, sample.emission, sizeof (sample.emission));
		if (job->out_surface != NULL)
		{
			job->out_surface[(gsize) i * 4 + 0] = sample.roughness;
			job->out_surface[(gsize) i * 4 + 1] = sample.metallic;
			job->out_surface[(gsize) i * 4 + 2] = sample.occlusion;
			job->out_surface[(gsize) i * 4 + 3] = sample.height;
		}
	}
}

/* mean length of the edges at each vertex in uv */
static gfloat *
uv_edge_lengths (const LrgMeshData *mesh)
{
	guint n = lrg_mesh_data_get_n_vertices (mesh);
	const gfloat *uvs = lrg_mesh_data_get_uvs (mesh, NULL);
	const guint32 *indices = lrg_mesh_data_get_indices (mesh, NULL);
	g_autofree guint *count = NULL;
	gfloat *length = g_new0 (gfloat, MAX (n, 1));
	gsize n_corners = (gsize) lrg_mesh_data_get_n_triangles (mesh) * 3;
	gsize i;

	if (uvs == NULL)
		return length;
	count = g_new0 (guint, MAX (n, 1));
	for (i = 0; i < n_corners; i++)
	{
		guint32 a = indices[i];
		guint32 b = indices[i % 3 == 2 ? i - 2 : i + 1];
		gfloat d = hypotf (uvs[(gsize) b * 2] - uvs[(gsize) a * 2], uvs[(gsize) b * 2 + 1] - uvs[(gsize) a * 2 + 1]);

		length[a] += d;
		length[b] += d;
		count[a]++;
		count[b]++;
	}
	for (i = 0; i < n; i++)
		if (count[i] > 0)
			length[i] /= count[i];
	return length;
}

static void
run_mesh_job (MeshJob           *job,
              const LrgMeshData *mesh,
              gfloat             random)
{
	const GPtrArray *names = job->program->layers;
	guint n;
	guint i;

	job->n_vertices = lrg_mesh_data_get_n_vertices (mesh);
	job->positions = lrg_mesh_data_get_positions (mesh, NULL);
	job->normals = lrg_mesh_data_get_normals (mesh, NULL);
	job->uvs = lrg_mesh_data_get_uvs (mesh, NULL);
	job->colors = lrg_mesh_data_get_colors (mesh, NULL);
	job->instance = random;
	job->curvature = lrg_mesh_data_get_layer (mesh, "curvature", &n, NULL);
	if (n != 1)
		job->curvature = NULL;
	job->random = lrg_mesh_data_get_layer (mesh, "random", &n, NULL);
	if (n != 1)
		job->random = NULL;
	for (i = 0; i < names->len; i++)
	{
		const gchar *name = g_ptr_array_index (names, i);
		const gfloat *values = lrg_mesh_data_get_layer (mesh, name, &n, NULL);

		if (values == NULL || n == 0 || n > 4)
			continue;
		job->layer_name[job->n_layers] = name;
		job->layer[job->n_layers] = values;
		job->layer_width[job->n_layers++] = n;
	}
	lrg_parallel_rows ((job->n_vertices + VERTEX_BLOCK - 1) / VERTEX_BLOCK, mesh_block, job);
}

gboolean
lrg_procedural_texture_apply_to_mesh (LrgProceduralTexture  *self,
                                      LrgMeshData           *mesh,
                                      gfloat                 random,
                                      gboolean               surface_layers,
                                      GError               **error)
{
	static const gchar *const names[4] = { "roughness", "metallic", "occlusion", "height" };
	g_autofree guint32 *place_of = NULL;
	g_autofree Place *places = NULL;
	g_autofree gfloat *uv_edge = NULL;
	g_autofree gfloat *colors = NULL;
	g_autofree gfloat *surface = NULL;
	g_autofree gfloat *values = NULL;
	MeshJob job;
	guint n_places;
	gsize n;
	gsize i;
	guint c;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), FALSE);
	g_return_val_if_fail (mesh != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	memset (&job, 0, sizeof (job));
	job.program = _lrg_procedural_texture_get_program (self, error);
	if (job.program == NULL)
		return FALSE;
	n = lrg_mesh_data_get_n_vertices (mesh);
	if (n == 0)
		return TRUE;
	if (!_lrg_mesh_data_check_indices (mesh, NULL, error))
		return FALSE;
	places = find_places (mesh, &place_of, &n_places);
	uv_edge = uv_edge_lengths (mesh);
	colors = g_new (gfloat, n * 4);
	if (surface_layers)
		surface = g_new (gfloat, n * 4);
	job.places = places;
	job.place_of = place_of;
	job.uv_edge = uv_edge;
	job.out_color = colors;
	job.out_surface = surface;
	run_mesh_job (&job, mesh, random);

	lrg_mesh_data_set_colors (mesh, colors, n * 4);
	if (surface_layers)
	{
		values = g_new (gfloat, n);
		for (c = 0; c < 4; c++)
		{
			for (i = 0; i < n; i++)
				values[i] = surface[i * 4 + c];
			lrg_mesh_data_set_layer (mesh, names[c], 1, values, n);
		}
	}
	return TRUE;
}

gboolean
lrg_procedural_texture_displace_mesh (LrgProceduralTexture  *self,
                                      LrgMeshData           *mesh,
                                      gfloat                 random,
                                      gfloat                 midlevel,
                                      GError               **error)
{
	g_autofree guint32 *place_of = NULL;
	g_autofree Place *places = NULL;
	g_autofree gfloat *uv_edge = NULL;
	g_autofree gfloat *heights = NULL;
	g_autofree gfloat *sums = NULL;
	g_autofree guint *counts = NULL;
	gfloat *positions;
	MeshJob job;
	gfloat scale;
	guint n_places;
	guint n;
	guint i;
	guint c;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), FALSE);
	g_return_val_if_fail (mesh != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	memset (&job, 0, sizeof (job));
	job.program = _lrg_procedural_texture_get_program (self, error);
	if (job.program == NULL)
		return FALSE;
	n = lrg_mesh_data_get_n_vertices (mesh);
	if (n == 0)
		return TRUE;
	if (!_lrg_mesh_data_check_indices (mesh, NULL, error))
		return FALSE;
	places = find_places (mesh, &place_of, &n_places);
	uv_edge = uv_edge_lengths (mesh);
	heights = g_new (gfloat, n);
	job.places = places;
	job.place_of = place_of;
	job.uv_edge = uv_edge;
	job.out_height = heights;
	run_mesh_job (&job, mesh, random);

	sums = g_new0 (gfloat, n_places);
	counts = g_new0 (guint, n_places);
	for (i = 0; i < n; i++)
	{
		sums[place_of[i]] += heights[i];
		counts[place_of[i]]++;
	}
	scale = lrg_procedural_texture_get_height_scale (self);
	positions = lrg_mesh_data_edit_positions (mesh);
	for (i = 0; i < n; i++)
	{
		guint32 place = place_of[i];
		gfloat move = scale * (sums[place] / counts[place] - midlevel);

		for (c = 0; c < 3; c++)
			positions[(gsize) i * 3 + c] += move * places[place].normal[c];
	}
	return TRUE;
}

/* ==========================================================================
 * Images for the uvs of a mesh
 * ========================================================================== */

typedef struct
{
	LrgProceduralTexture *texture;
	const LrgPtProgram   *program;
	const LrgMeshData    *mesh;
	const LrgTexelMap    *map;
	LrgProceduralChannel  channel;
	guint8               *rgba;
} AtlasJob;

/* the normal with the height in it, seen from the mesh's own */
static void
atlas_normal (const AtlasJob           *job,
              const LrgProceduralPoint *point,
              gfloat                   *out)
{
	const gfloat *n = point->normal;
	gfloat bent[3];
	gfloat t[3];
	gfloat b[3];
	gfloat along;
	guint c;

	out[0] = out[1] = 0.0f;
	out[2] = 1.0f;
	lrg_procedural_texture_evaluate_normal (job->texture, point, bent, NULL);
	along = dot3 (point->dpdu, n);
	for (c = 0; c < 3; c++)
		t[c] = point->dpdu[c] - along * n[c];
	if (!normalize3 (t))
		return;
	/* v runs to the side @dpdv is on, also on mirrored charts */
	cross3 (n, t, b);
	if (dot3 (b, point->dpdv) < 0.0f)
		for (c = 0; c < 3; c++)
			b[c] = -b[c];
	out[0] = dot3 (bent, t);
	out[1] = dot3 (bent, b);
	out[2] = MAX (dot3 (bent, n), 0.0f);
}

static void
atlas_range (gsize    first,
             gsize    last,
             gpointer user_data)
{
	const AtlasJob *job = (const AtlasJob *) user_data;
	gsize i;

	for (i = first; i < last; i++)
	{
		const LrgTexelSample *at = &job->map->samples[i];
		guint8 *px = job->rgba + (gsize) at->texel * 4;
		LrgProceduralPoint point;
		LrgProceduralSample s;
		gfloat value[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		const GPtrArray *names = job->program->layers;
		guint c;

		lrg_procedural_point_init (&point);
		point_set_surface (&point, job->mesh, at->triangle, at->u, at->v);
		/* the layers the texture reads first: a mesh may carry more than a
		 * point has room for */
		for (c = 0; c < names->len; c++)
			point_take_layer (&point, job->mesh, (const gchar *) g_ptr_array_index (names, c), at->triangle,
			                  at->u, at->v);
		point_take_layer (&point, job->mesh, "curvature", at->triangle, at->u, at->v);
		point_take_layer (&point, job->mesh, "random", at->triangle, at->u, at->v);
		point.uv_footprint = 1.0f / MIN (job->map->width, job->map->height);
		point.footprint = MAX (sqrtf (dot3 (point.dpdu, point.dpdu)) / job->map->width,
		                       sqrtf (dot3 (point.dpdv, point.dpdv)) / job->map->height);
		if (job->channel == LRG_PROCEDURAL_CHANNEL_NORMAL)
		{
			atlas_normal (job, &point, value);
			for (c = 0; c < 3; c++)
				value[c] = 0.5f + 0.5f * value[c];
		}
		else
		{
			_lrg_pt_program_evaluate (job->program, &point, &s);
			switch (job->channel)
			{
			case LRG_PROCEDURAL_CHANNEL_ROUGHNESS:
				value[0] = value[1] = value[2] = s.roughness;
				break;
			case LRG_PROCEDURAL_CHANNEL_METALLIC:
				value[0] = value[1] = value[2] = s.metallic;
				break;
			case LRG_PROCEDURAL_CHANNEL_OCCLUSION:
				value[0] = value[1] = value[2] = s.occlusion;
				break;
			case LRG_PROCEDURAL_CHANNEL_HEIGHT:
				value[0] = value[1] = value[2] = s.height;
				break;
			case LRG_PROCEDURAL_CHANNEL_ORM:
				value[0] = s.occlusion;
				value[1] = s.roughness;
				value[2] = s.metallic;
				break;
			case LRG_PROCEDURAL_CHANNEL_EMISSION:
				memcpy (value, s.emission, sizeof (s.emission));
				lrg_mesh_data_color_to_srgb (value, value);
				break;
			case LRG_PROCEDURAL_CHANNEL_NORMAL:
			case LRG_PROCEDURAL_CHANNEL_COLOR:
			default:
				lrg_mesh_data_color_to_srgb (s.color, value);
				break;
			}
		}
		for (c = 0; c < 4; c++)
			px[c] = to_byte (value[c]);
	}
}

GrlImage *
lrg_procedural_texture_render_mesh_image (LrgProceduralTexture  *self,
                                          const LrgMeshData     *mesh,
                                          LrgProceduralChannel   channel,
                                          guint                  width,
                                          guint                  height,
                                          guint                  padding,
                                          GError               **error)
{
	g_autoptr(LrgMeshData) curved = NULL;
	g_autofree guint8 *rgba = NULL;
	g_autofree guint8 *covered = NULL;
	g_autofree LrgTexelCopy *copies = NULL;
	LrgTexelMap *map;
	AtlasJob job;
	gsize n_copies = 0;
	gsize i;

	g_return_val_if_fail (LRG_IS_PROCEDURAL_TEXTURE (self), NULL);
	g_return_val_if_fail (mesh != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (width == 0 || height == 0 || width > MAX_IMAGE_SIZE || height > MAX_IMAGE_SIZE)
	{
		g_set_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_LIMIT,
		             "cannot render %u x %u pixels", width, height);
		return NULL;
	}
	job.program = _lrg_procedural_texture_get_program (self, error);
	if (job.program == NULL)
		return NULL;
	if (!_lrg_mesh_data_check_indices (mesh, NULL, error))
		return NULL;
	map = _lrg_texel_map_new (mesh, LRG_MESH_ATTRIBUTE_UV, width, height, FALSE, TRUE, error);
	if (map == NULL)
		return NULL;
	if (job.program->uses_curvature && lrg_mesh_data_get_layer (mesh, "curvature", NULL, NULL) == NULL)
	{
		curved = lrg_mesh_data_copy (mesh);
		lrg_procedural_texture_compute_curvature (curved, NULL);
		mesh = curved;
	}
	rgba = g_malloc0 ((gsize) width * height * 4);
	covered = g_malloc0 ((gsize) width * height);
	job.texture = self;
	job.mesh = mesh;
	job.map = map;
	job.channel = channel;
	job.rgba = rgba;
	_lrg_parallel_for (map->n_samples, 1024, 0, atlas_range, &job);
	for (i = 0; i < map->n_samples; i++)
		covered[map->samples[i].texel] = 1;
	copies = _lrg_texel_gutter (covered, width, height, padding, &n_copies);
	for (i = 0; i < n_copies; i++)
		memcpy (rgba + (gsize) copies[i].texel * 4, rgba + (gsize) copies[i].source * 4, 4);
	_lrg_texel_map_free (map);
	return grl_image_new_from_pixels ((gint) width, (gint) height, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, rgba);
}
