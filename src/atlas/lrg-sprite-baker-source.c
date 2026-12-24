/* lrg-sprite-baker-source.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The models LrgSpriteBaker takes.  Every source is a list of parts (a
 * static mesh, a glTF file, a mesh on a skeleton, voxel flipbook frames, a
 * function) with a matrix each, posed on the CPU into one BakerGeo.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>

#include "lrg-sprite-baker-private.h"
#include "../core/lrg-math3d.h"
#include "../groom/lrg-groom-component-private.h"
#include "../graphics/lrg-uv-unwrap.h"
#include "../scene/lrg-material3d.h"
#include "../scene/lrg-obj-writer.h"
#include "../voxel/lrg-voxel-components.h"
#include "../voxel/lrg-voxel-mesher.h"
#include "../voxel/lrg-voxel-rig.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-skinned-model-component.h"
#include "../graphics/lrg-gpu-thread-private.h"

/* the rate a voxel flipbook is measured in */
#define FLIPBOOK_FPS (10.0)

/* alpha a see-through material needs to be drawn at all */
#define BLEND_CUTOFF (0.1f)

/* the vertex layer of light a mesh gives off */
#define GLOW_LAYER "emission"

/* ==========================================================================
 * Textures
 * ========================================================================== */

#define MAX_LEVELS (15)

struct _BakerTexture
{
	gint    ref_count;
	guint   n_levels;
	gint    width[MAX_LEVELS];
	gint    height[MAX_LEVELS];
	guint8 *rgba[MAX_LEVELS];
	gchar  *path;                 /* canonical, NULL: not from a file */
};

BakerTexture *
_lrg_baker_texture_new (GrlImage *image)
{
	g_autoptr(GrlImage)  copy = NULL;
	BakerTexture        *self;
	const guint8        *pixels;

	/* get_pixels() converts in place: do that to a copy */
	copy = grl_image_copy (image);
	pixels = copy != NULL ? grl_image_get_pixels (copy, NULL) : NULL;
	if (pixels == NULL || grl_image_get_width (copy) <= 0 || grl_image_get_height (copy) <= 0)
		return NULL;

	self = g_new0 (BakerTexture, 1);
	self->ref_count = 1;
	self->width[0] = grl_image_get_width (copy);
	self->height[0] = grl_image_get_height (copy);
	self->rgba[0] = g_memdup2 (pixels, (gsize) self->width[0] * (gsize) self->height[0] * 4);
	self->n_levels = 1;

	/* halves; colours count by their alpha so that holes do not bleed in */
	while (self->n_levels < MAX_LEVELS
	       && (self->width[self->n_levels - 1] > 1 || self->height[self->n_levels - 1] > 1))
	{
		guint         l = self->n_levels;
		const guint8 *from = self->rgba[l - 1];
		gint          fw = self->width[l - 1];
		gint          fh = self->height[l - 1];
		gint          w = MAX (fw / 2, 1);
		gint          h = MAX (fh / 2, 1);
		gint          x;
		gint          y;

		self->width[l] = w;
		self->height[l] = h;
		self->rgba[l] = g_malloc ((gsize) w * (gsize) h * 4);
		for (y = 0; y < h; y++)
		{
			for (x = 0; x < w; x++)
			{
				guint8 *to = self->rgba[l] + ((gsize) y * (gsize) w + (gsize) x) * 4;
				guint   sum[3] = { 0, 0, 0 };
				guint   alpha = 0;
				gint    k;
				gint    c;

				for (k = 0; k < 4; k++)
				{
					gint          sx = MIN (x * 2 + (k & 1), fw - 1);
					gint          sy = MIN (y * 2 + (k >> 1), fh - 1);
					const guint8 *p = from + ((gsize) sy * (gsize) fw + (gsize) sx) * 4;

					for (c = 0; c < 3; c++)
						sum[c] += (guint) p[c] * p[3];
					alpha += p[3];
				}
				for (c = 0; c < 3; c++)
					to[c] = (guint8) (alpha > 0 ? (sum[c] + alpha / 2) / alpha : 0);
				to[3] = (guint8) ((alpha + 2) / 4);
			}
		}
		self->n_levels++;
	}
	return self;
}

BakerTexture *
_lrg_baker_texture_ref (BakerTexture *self)
{
	g_atomic_int_inc (&self->ref_count);
	return self;
}

void
_lrg_baker_texture_unref (BakerTexture *self)
{
	guint l;

	if (!g_atomic_int_dec_and_test (&self->ref_count))
		return;
	for (l = 0; l < self->n_levels; l++)
		g_free (self->rgba[l]);
	g_free (self->path);
	g_free (self);
}

gfloat
_lrg_baker_texture_get_area (const BakerTexture *self)
{
	return (gfloat) self->width[0] * (gfloat) self->height[0];
}

/* a repeating coordinate as a texel index */
static gint
wrap_texel (gfloat t,
            gint   n)
{
	gfloat f = t - floorf (t);

	if (!(f >= 0.0f))
		return 0;
	return MIN ((gint) (f * (gfloat) n), n - 1);
}

void
_lrg_baker_texture_fetch (const BakerTexture *self,
                          gfloat              u,
                          gfloat              v,
                          gfloat              texels,
                          gfloat             *out)
{
	const guint8 *p;
	guint         l = 0;
	gint          c;

	while (texels > 2.0f && l + 1 < self->n_levels)
	{
		texels *= 0.25f;
		l++;
	}
	p = self->rgba[l] + ((gsize) wrap_texel (v, self->height[l]) * (gsize) self->width[l]
	                     + (gsize) wrap_texel (u, self->width[l])) * 4;
	for (c = 0; c < 4; c++)
		out[c] = p[c] / 255.0f;
}

/* ==========================================================================
 * Materials
 * ========================================================================== */

void
_lrg_baker_material_init (BakerMaterial *m)
{
	memset (m, 0, sizeof *m);
	m->color[0] = m->color[1] = m->color[2] = m->color[3] = 1.0f;
	m->uv[0] = 1.0f;
	m->uv[4] = 1.0f;
	m->cutoff = BLEND_CUTOFF;
	m->priority = 1.0f;
}

void
_lrg_baker_material_clear (gpointer data)
{
	BakerMaterial *m = data;

	g_clear_pointer (&m->albedo, _lrg_baker_texture_unref);
	g_clear_pointer (&m->glow, _lrg_baker_texture_unref);
	g_clear_pointer (&m->no_albedo, g_free);
	g_clear_pointer (&m->no_glow, g_free);
}

static BakerTexture *
texture_from_file (const gchar *path)
{
	g_autoptr(GrlImage)  image = NULL;
	BakerTexture        *texture;

	if (path == NULL || !g_file_test (path, G_FILE_TEST_IS_REGULAR))
		return NULL;
	image = grl_image_new_from_file (path);
	texture = image != NULL ? _lrg_baker_texture_new (image) : NULL;
	if (texture != NULL)
		texture->path = g_canonicalize_filename (path, NULL);
	return texture;
}

/* The texture of a material slot: its file, or what the GPU holds.  @problem
 * says why there is none although the material names one. */
static BakerTexture *
texture_from_material (LrgMaterial      *material,
                       LrgMaterialSlot   slot,
                       gchar           **problem)
{
	const gchar  *ref = lrg_material_get_texture_ref (material, slot);
	BakerTexture *texture = NULL;

	if (ref != NULL && *ref != '\0')
	{
		g_autofree gchar *path = lrg_material_resolve_reference (material, ref);

		texture = texture_from_file (path);
	}
	if (texture == NULL && IsWindowReady ())
	{
		GrlTexture *gpu = lrg_material_get_texture (material, slot);
		Texture2D  *handle = gpu != NULL ? (Texture2D *) grl_texture_get_handle (gpu) : NULL;

		if (handle != NULL && handle->id > 0)
		{
			Image image = LoadImageFromTexture (*handle);

			if (image.data != NULL)
			{
				g_autoptr(GrlImage) copy = NULL;

				ImageFormat (&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
				copy = grl_image_new_from_pixels (image.width, image.height,
				                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, image.data);
				texture = copy != NULL ? _lrg_baker_texture_new (copy) : NULL;
				UnloadImage (image);
			}
		}
	}
	g_clear_pointer (problem, g_free);
	if (texture == NULL && ref != NULL && *ref != '\0')
		*problem = g_strdup_printf ("The texture '%s' cannot be read", ref);
	return texture;
}

void
_lrg_baker_material_set_from_material (BakerMaterial *m,
                                       LrgMaterial   *material)
{
	gfloat color[4];
	gfloat strength;
	gint   c;

	lrg_material_get_base_color (material, color);
	lrg_mesh_data_color_from_srgb (color, m->color);
	lrg_material_get_emission_color (material, color);
	color[3] = 1.0f;
	strength = lrg_material_get_emission_strength (material);
	for (c = 0; c < 3; c++)
		m->emission[c] = _lrg_baker_decode (color[c]) * strength;
	switch (lrg_material_get_blend_mode (material))
	{
	case LRG_MATERIAL_BLEND_OPAQUE:
		m->cutoff = 0.0f;
		break;
	case LRG_MATERIAL_BLEND_CUTOUT:
		m->cutoff = lrg_material_get_alpha_cutoff (material);
		break;
	default:
		m->cutoff = BLEND_CUTOFF;
		break;
	}
	m->unlit = lrg_material_get_shading_model (material) == LRG_SHADING_MODEL_UNLIT;
	g_clear_pointer (&m->albedo, _lrg_baker_texture_unref);
	g_clear_pointer (&m->glow, _lrg_baker_texture_unref);
	m->albedo = texture_from_material (material, LRG_MATERIAL_SLOT_ALBEDO, &m->no_albedo);
	m->glow = texture_from_material (material, LRG_MATERIAL_SLOT_EMISSION, &m->no_glow);
	/* without the texture that says where, nothing glows */
	if (m->no_glow != NULL)
		memset (m->emission, 0, sizeof m->emission);
	m->uv[0] = m->uv[4] = 1.0f;
	m->uv[1] = m->uv[2] = m->uv[3] = m->uv[5] = 0.0f;
}

/* a component's material object: LrgMaterial or LrgMaterial3D */
static void
material_set_from_object (BakerMaterial *m,
                          GObject       *object)
{
	if (LRG_IS_MATERIAL (object))
		_lrg_baker_material_set_from_material (m, LRG_MATERIAL (object));
	else if (LRG_IS_MATERIAL3D (object))
	{
		g_autoptr(LrgMaterial) material = lrg_material3d_to_material (LRG_MATERIAL3D (object));

		_lrg_baker_material_set_from_material (m, material);
	}
}

/* ==========================================================================
 * Geometry
 * ========================================================================== */

BakerGeo *
_lrg_baker_geo_new (void)
{
	BakerGeo *geo = g_new0 (BakerGeo, 1);

	geo->pos = g_array_new (FALSE, FALSE, sizeof (gfloat));
	geo->nrm = g_array_new (FALSE, FALSE, sizeof (gfloat));
	geo->uv = g_array_new (FALSE, FALSE, sizeof (gfloat));
	geo->col = g_array_new (FALSE, FALSE, sizeof (gfloat));
	geo->glow = g_array_new (FALSE, FALSE, sizeof (gfloat));
	geo->idx = g_array_new (FALSE, FALSE, sizeof (guint32));
	geo->mat = g_array_new (FALSE, FALSE, sizeof (guint32));
	geo->obj = g_array_new (FALSE, FALSE, sizeof (guint32));
	return geo;
}

void
_lrg_baker_geo_clear (BakerGeo *geo)
{
	g_array_set_size (geo->pos, 0);
	g_array_set_size (geo->nrm, 0);
	g_array_set_size (geo->uv, 0);
	g_array_set_size (geo->col, 0);
	g_array_set_size (geo->glow, 0);
	g_array_set_size (geo->idx, 0);
	g_array_set_size (geo->mat, 0);
	g_array_set_size (geo->obj, 0);
	geo->remade = FALSE;
}

void
_lrg_baker_geo_free (BakerGeo *geo)
{
	g_array_unref (geo->pos);
	g_array_unref (geo->nrm);
	g_array_unref (geo->uv);
	g_array_unref (geo->col);
	g_array_unref (geo->glow);
	g_array_unref (geo->idx);
	g_array_unref (geo->mat);
	g_array_unref (geo->obj);
	g_free (geo);
}

/* appends @n zero elements and returns the first */
static gpointer
grow (GArray *array,
      guint   n)
{
	guint  old = array->len;
	guint  size = g_array_get_element_size (array);
	gchar *data;

	g_array_set_size (array, old + n);
	data = array->data + (gsize) old * size;
	if (n > 0)
		memset (data, 0, (gsize) n * size);
	return data;
}

/* The matrix of normals (the cofactors), 9 floats by column. */
static void
normal_matrix (const gfloat *m,
               gfloat       *out)
{
	out[0] = m[5] * m[10] - m[6] * m[9];
	out[1] = m[6] * m[8] - m[4] * m[10];
	out[2] = m[4] * m[9] - m[5] * m[8];
	out[3] = m[9] * m[2] - m[10] * m[1];
	out[4] = m[10] * m[0] - m[8] * m[2];
	out[5] = m[8] * m[1] - m[9] * m[0];
	out[6] = m[1] * m[6] - m[2] * m[5];
	out[7] = m[2] * m[4] - m[0] * m[6];
	out[8] = m[0] * m[5] - m[1] * m[4];
}

static void
transform_vertices (const gfloat *matrix,
                    gfloat       *pos,
                    gfloat       *nrm,
                    guint         n)
{
	gfloat nm[9];
	guint  i;

	if (matrix == NULL)
		return;
	normal_matrix (matrix, nm);
	for (i = 0; i < n; i++)
	{
		gfloat p[3];
		gfloat q[3];
		gint   c;

		memcpy (p, pos + (gsize) i * 3, sizeof p);
		memcpy (q, nrm + (gsize) i * 3, sizeof q);
		for (c = 0; c < 3; c++)
		{
			pos[(gsize) i * 3 + (gsize) c] = matrix[c] * p[0] + matrix[4 + c] * p[1] + matrix[8 + c] * p[2]
			                                 + matrix[12 + c];
			nrm[(gsize) i * 3 + (gsize) c] = nm[c] * q[0] + nm[3 + c] * q[1] + nm[6 + c] * q[2];
		}
	}
}

/* ==========================================================================
 * Parts
 * ========================================================================== */

typedef enum
{
	PART_MESH,       /* mesh */
	PART_SKELETON,   /* mesh, skeleton */
	PART_GLTF,       /* gltf */
	PART_FLIPBOOK,   /* frames */
	PART_FUNC        /* func */
} PartKind;

typedef struct
{
	PartKind                kind;
	gboolean                placed;       /* matrix is not the identity */
	gfloat                  matrix[16];
	guint                   first_material;
	guint                   n_materials;
	gboolean                still;        /* a glTF that ignores clips */

	LrgMeshData            *mesh;
	LrgSkeleton            *skeleton;
	LrgGltfGeometry        *gltf;
	GPtrArray              *frames;       /* LrgMeshData */

	LrgSpriteBakerPoseFunc  func;
	gpointer                user_data;
	GDestroyNotify          destroy;
} Part;

struct _BakerSource
{
	GPtrArray *parts;       /* Part */
	GArray    *materials;   /* BakerMaterial */
};

static void
part_free (gpointer data)
{
	Part *part = data;

	g_clear_pointer (&part->mesh, lrg_mesh_data_free);
	g_clear_object (&part->skeleton);
	g_clear_object (&part->gltf);
	g_clear_pointer (&part->frames, g_ptr_array_unref);
	if (part->destroy != NULL)
		part->destroy (part->user_data);
	g_free (part);
}

static BakerSource *
source_new (void)
{
	BakerSource *self = g_new0 (BakerSource, 1);

	self->parts = g_ptr_array_new_with_free_func (part_free);
	self->materials = g_array_new (FALSE, TRUE, sizeof (BakerMaterial));
	g_array_set_clear_func (self->materials, _lrg_baker_material_clear);
	return self;
}

void
_lrg_baker_source_free (BakerSource *self)
{
	g_ptr_array_unref (self->parts);
	g_array_unref (self->materials);
	g_free (self);
}

GArray *
_lrg_baker_source_get_materials (BakerSource *self)
{
	return self->materials;
}

gboolean
_lrg_baker_material_uses_file (LrgMaterial *material,
                               const gchar *path)
{
	static const LrgMaterialSlot slots[] = { LRG_MATERIAL_SLOT_ALBEDO, LRG_MATERIAL_SLOT_EMISSION };
	guint                        i;

	for (i = 0; i < G_N_ELEMENTS (slots); i++)
	{
		const gchar      *ref = lrg_material_get_texture_ref (material, slots[i]);
		g_autofree gchar *file = ref != NULL && *ref != '\0' ? lrg_material_resolve_reference (material, ref) : NULL;
		g_autofree gchar *full = file != NULL ? g_canonicalize_filename (file, NULL) : NULL;

		if (g_strcmp0 (full, path) == 0)
			return TRUE;
	}
	return FALSE;
}

gboolean
_lrg_baker_source_uses_file (BakerSource *self,
                             const gchar *path)
{
	g_autoptr(GMappedFile) file = NULL;
	guint                  i;
	guint                  k;

	for (i = 0; i < self->materials->len; i++)
	{
		const BakerMaterial *m = &g_array_index (self->materials, BakerMaterial, i);

		if ((m->albedo != NULL && g_strcmp0 (m->albedo->path, path) == 0)
		    || (m->glow != NULL && g_strcmp0 (m->glow->path, path) == 0))
			return TRUE;
	}

	/* A glTF does not tell where its images lie, but has their bytes; those
	 * of normal maps count too, although a bake does not read them. */
	for (i = 0; i < self->parts->len; i++)
	{
		const Part *part = g_ptr_array_index (self->parts, i);

		for (k = 0; part->gltf != NULL && k < lrg_gltf_geometry_get_image_count (part->gltf); k++)
		{
			g_autoptr(GBytes) bytes = lrg_gltf_geometry_get_image_data (part->gltf, k, NULL, NULL);

			if (file == NULL)
				file = g_mapped_file_new (path, FALSE, NULL);
			if (file == NULL)
				return FALSE;
			if (bytes != NULL && g_bytes_get_size (bytes) == g_mapped_file_get_length (file)
			    && g_bytes_get_size (bytes) > 0
			    && memcmp (g_bytes_get_data (bytes, NULL), g_mapped_file_get_contents (file),
			               g_bytes_get_size (bytes)) == 0)
				return TRUE;
		}
	}
	return FALSE;
}

/* a new part owning @n_materials plain materials */
static Part *
source_add (BakerSource  *self,
            PartKind      kind,
            guint         n_materials,
            const gfloat *matrix)
{
	Part *part = g_new0 (Part, 1);
	guint i;

	part->kind = kind;
	part->first_material = self->materials->len;
	part->n_materials = MAX (n_materials, 1);
	if (matrix != NULL)
	{
		part->placed = TRUE;
		memcpy (part->matrix, matrix, sizeof part->matrix);
	}
	for (i = 0; i < part->n_materials; i++)
	{
		BakerMaterial m;

		_lrg_baker_material_init (&m);
		g_array_append_val (self->materials, m);
	}
	g_ptr_array_add (self->parts, part);
	return part;
}

static BakerMaterial *
part_material (BakerSource *self,
               const Part  *part,
               guint        slot)
{
	return &g_array_index (self->materials, BakerMaterial,
	                       part->first_material + MIN (slot, part->n_materials - 1));
}

/* a copy that has normals unless it wants flat faces */
static LrgMeshData *
copy_mesh (const LrgMeshData *mesh)
{
	LrgMeshData *copy = lrg_mesh_data_copy (mesh);

	if (!lrg_mesh_data_has_attribute (copy, LRG_MESH_ATTRIBUTE_NORMAL) && lrg_mesh_data_get_smooth (copy))
		lrg_mesh_data_compute_normals (copy, 180.0f);
	return copy;
}

/* --- glTF ------------------------------------------------------------------ */

static BakerTexture *
gltf_texture (LrgGltfGeometry  *gltf,
              gint              image,
              GHashTable       *cache,
              gchar           **problem)
{
	BakerTexture *texture;

	if (image < 0)
		return NULL;
	texture = g_hash_table_lookup (cache, GINT_TO_POINTER (image));
	if (texture == NULL)
	{
		g_autoptr(GError)   error = NULL;
		g_autoptr(GrlImage) pixels = lrg_gltf_geometry_load_image (gltf, (guint) image, &error);

		texture = pixels != NULL ? _lrg_baker_texture_new (pixels) : NULL;
		if (texture == NULL)
		{
			*problem = g_strdup_printf ("A texture cannot be read: %s",
			                            error != NULL ? error->message : "it has no pixels");
			return NULL;
		}
		g_hash_table_insert (cache, GINT_TO_POINTER (image), texture);
	}
	return _lrg_baker_texture_ref (texture);
}

static Part *
add_gltf (BakerSource     *self,
          LrgGltfGeometry *gltf,
          const gfloat    *matrix)
{
	g_autoptr(GHashTable)  cache = NULL;
	guint                  n = lrg_gltf_geometry_get_material_count (gltf);
	Part                  *part;
	guint                  i;

	/* one more for primitives that name no material */
	part = source_add (self, PART_GLTF, n + 1, matrix);
	part->gltf = g_object_ref (gltf);
	part_material (self, part, n)->cutoff = 0.0f;
	cache = g_hash_table_new_full (NULL, NULL, NULL, (GDestroyNotify) _lrg_baker_texture_unref);
	for (i = 0; i < n; i++)
	{
		BakerMaterial *m = part_material (self, part, i);
		gfloat         cutoff = 0.5f;

		lrg_gltf_geometry_get_material_color (gltf, i, m->color);
		lrg_gltf_geometry_get_material_uv_transform (gltf, i, m->uv);
		switch (lrg_gltf_geometry_get_material_alpha_mode (gltf, i, &cutoff))
		{
		case LRG_GLTF_ALPHA_MODE_MASK:
			m->cutoff = cutoff;
			break;
		case LRG_GLTF_ALPHA_MODE_BLEND:
			m->cutoff = BLEND_CUTOFF;
			break;
		default:
			m->cutoff = 0.0f;
			break;
		}
		m->albedo = gltf_texture (gltf, lrg_gltf_geometry_get_material_image (gltf, i), cache, &m->no_albedo);
		m->glow = gltf_texture (gltf, lrg_gltf_geometry_get_material_emissive_image (gltf, i, m->emission), cache,
		                        &m->no_glow);
		/* without the texture that says where, nothing glows */
		if (m->no_glow != NULL)
			memset (m->emission, 0, sizeof m->emission);
	}
	return part;
}

BakerSource *
_lrg_baker_source_new_gltf (LrgGltfGeometry *geometry)
{
	BakerSource *self = source_new ();

	add_gltf (self, geometry, NULL);
	return self;
}

/* --- meshes ---------------------------------------------------------------- */

static Part *
add_mesh (BakerSource       *self,
          const LrgMeshData *mesh,
          LrgSkeleton       *skeleton,
          const gfloat      *matrix)
{
	Part *part;

	part = source_add (self, skeleton != NULL ? PART_SKELETON : PART_MESH,
	                   lrg_mesh_data_get_n_material_slots (mesh), matrix);
	part->mesh = copy_mesh (mesh);
	if (skeleton != NULL)
	{
		part->skeleton = lrg_skeleton_copy (skeleton);
		if (lrg_skeleton_get_bone_count (part->skeleton) > 0
		    && lrg_skeleton_get_inverse_bind_matrix (part->skeleton, 0) == NULL)
			lrg_skeleton_compute_inverse_bind_matrices (part->skeleton);
	}
	return part;
}

BakerSource *
_lrg_baker_source_new_mesh (const LrgMeshData *mesh,
                            LrgSkeleton       *skeleton)
{
	BakerSource *self = source_new ();

	add_mesh (self, mesh, skeleton, NULL);
	return self;
}

/* the materials of a raylib model */
static void
materials_from_model (BakerSource *self,
                      const Part  *part,
                      GrlModel    *model)
{
	const Model *handle = (const Model *) grl_model_get_handle (model);
	gint         i;

	for (i = 0; handle != NULL && handle->materials != NULL && i < handle->materialCount
	     && (guint) i < part->n_materials; i++)
	{
		const MaterialMap *map = handle->materials[i].maps != NULL
		                         ? &handle->materials[i].maps[MATERIAL_MAP_ALBEDO] : NULL;
		BakerMaterial     *m = part_material (self, part, (guint) i);

		if (map == NULL)
			continue;
		m->color[0] = _lrg_baker_decode (map->color.r / 255.0f);
		m->color[1] = _lrg_baker_decode (map->color.g / 255.0f);
		m->color[2] = _lrg_baker_decode (map->color.b / 255.0f);
		m->color[3] = map->color.a / 255.0f;
		if (IsWindowReady () && map->texture.id > 0 && map->texture.width > 1)
		{
			Image image = LoadImageFromTexture (map->texture);

			if (image.data != NULL)
			{
				g_autoptr(GrlImage) copy = NULL;

				ImageFormat (&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
				copy = grl_image_new_from_pixels (image.width, image.height,
				                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, image.data);
				m->albedo = copy != NULL ? _lrg_baker_texture_new (copy) : NULL;
				UnloadImage (image);
			}
		}
	}
}

BakerSource *
_lrg_baker_source_new_model (GrlModel  *model,
                             GError   **error)
{
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new_from_model (model, error);
	BakerSource           *self;

	if (mesh == NULL)
		return NULL;
	self = source_new ();
	materials_from_model (self, add_mesh (self, mesh, NULL, NULL), model);
	return self;
}

/* --- voxels ---------------------------------------------------------------- */

/* appends one voxel part's faces (@in: in voxels, from the volume's corner)
 * to @out, three vertices per triangle */
static void
append_voxels (LrgMeshData      *out,
               LrgVoxelMeshData *in,
               LrgVoxelModel    *model,
               guint             part,
               guint             frame,
               gint              bone)
{
	LrgVoxelVolume  *volume = lrg_voxel_model_get_part_volume (model, part, frame);
	LrgVoxelPalette *palette = lrg_voxel_model_get_palette (model);
	const guint16   *ids = lrg_voxel_volume_get_data (volume, NULL);
	const gfloat    *pos = lrg_voxel_mesh_data_get_positions (in, NULL);
	const gfloat    *nrm = lrg_voxel_mesh_data_get_normals (in, NULL);
	const guint32   *idx;
	const guint8    *layer;
	gsize            layer_len = 0;
	gfloat           size = lrg_voxel_model_get_voxel_size (model);
	gint             offset[3];
	guint            dim[3];
	guint            n_indices = 0;
	guint            t;

	idx = lrg_voxel_mesh_data_get_indices (in, &n_indices);
	lrg_voxel_volume_get_size (volume, &dim[0], &dim[1], &dim[2]);
	lrg_voxel_model_get_part_offset (model, part, offset);
	layer = lrg_voxel_model_get_part_bone_layer (model, part, &layer_len);
	if (layer_len != (gsize) dim[0] * dim[1] * dim[2])
		layer = NULL;

	for (t = 0; t + 2 < n_indices; t += 3)
	{
		LrgVoxelMaterialKind kind;
		const gfloat        *n = nrm + (gsize) idx[t] * 3;
		guint8               rgba[4];
		gfloat               color[4];
		gfloat               glow[3];
		gfloat               emission = 0.0f;
		gsize                cell;
		gint                 at[3];
		guint16              joints[4] = { 0, 0, 0, 0 };
		static const gfloat  weights[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
		guint                first = 0;
		guint                k;
		gint                 c;

		/* the voxel behind the middle of the face */
		for (c = 0; c < 3; c++)
		{
			gfloat middle = (pos[(gsize) idx[t] * 3 + (gsize) c] + pos[(gsize) idx[t + 1] * 3 + (gsize) c]
			                 + pos[(gsize) idx[t + 2] * 3 + (gsize) c]) / 3.0f;

			at[c] = CLAMP ((gint) floorf (middle - n[c] * 0.5f), 0, (gint) dim[c] - 1);
		}
		cell = (gsize) at[0] + (gsize) dim[0] * ((gsize) at[1] + (gsize) dim[1] * (gsize) at[2]);
		if (ids[cell] == 0)
			continue;
		lrg_voxel_palette_get_color (palette, ids[cell], rgba);
		lrg_voxel_palette_get_material (palette, ids[cell], &kind, NULL, NULL, &emission);
		for (c = 0; c < 3; c++)
		{
			color[c] = _lrg_baker_decode (rgba[c] / 255.0f);
			glow[c] = kind == LRG_VOXEL_MATERIAL_EMIT ? color[c] * emission : 0.0f;
		}
		color[3] = rgba[3] / 255.0f;
		if (bone >= 0)
			joints[0] = (guint16) (layer != NULL && layer[cell] != LRG_VOXEL_MODEL_NO_BONE ? layer[cell] : bone);

		for (k = 0; k < 3; k++)
		{
			const gfloat *p = pos + (gsize) idx[t + k] * 3;
			guint         v = lrg_mesh_data_add_vertex (out, (p[0] + (gfloat) offset[0]) * size,
			                                            (p[1] + (gfloat) offset[1]) * size,
			                                            (p[2] + (gfloat) offset[2]) * size);

			if (k == 0)
				first = v;
			lrg_mesh_data_set_vertex (out, LRG_MESH_ATTRIBUTE_NORMAL, v, n);
			lrg_mesh_data_set_vertex (out, LRG_MESH_ATTRIBUTE_COLOR, v, color);
			memcpy (lrg_mesh_data_edit_layer (out, GLOW_LAYER) + (gsize) v * 3, glow, sizeof glow);
			if (bone >= 0)
				lrg_mesh_data_set_vertex_skin (out, v, joints, weights);
		}
		lrg_mesh_data_add_triangle (out, first, first + 1, first + 2);
	}
}

/* one flipbook frame as a mesh, a submesh per part */
static LrgMeshData *
voxel_mesh (LrgVoxelModel *model,
            guint          frame,
            LrgVoxelRig   *rig)
{
	g_autoptr(LrgVoxelMesher) mesher = lrg_voxel_mesher_new (lrg_voxel_model_get_registry (model));
	LrgMeshData              *out = lrg_mesh_data_new ();
	guint                     n = lrg_voxel_model_get_part_count (model);
	guint                     p;

	lrg_mesh_data_add_layer (out, GLOW_LAYER, 3, 0.0f);
	lrg_voxel_mesher_set_ambient_occlusion (mesher, FALSE);
	for (p = 0; p < n; p++)
	{
		g_autoptr(LrgVoxelMeshData) opaque = lrg_voxel_mesh_data_new ();
		g_autoptr(LrgVoxelMeshData) clear = lrg_voxel_mesh_data_new ();
		gint                        bone = rig != NULL ? MAX (lrg_voxel_rig_get_part_bone (rig, p), 0) : -1;

		/* a face of several bones must not be merged */
		lrg_voxel_mesher_set_greedy (mesher, rig == NULL
		                             || lrg_voxel_model_get_part_bone_layer (model, p, NULL) == NULL);
		if (!lrg_voxel_mesher_mesh_volume (mesher, lrg_voxel_model_get_part_volume (model, p, frame), opaque, clear))
			continue;
		lrg_mesh_data_begin_submesh (out, lrg_voxel_model_get_part_name (model, p), 0);
		append_voxels (out, opaque, model, p, frame, bone);
		append_voxels (out, clear, model, p, frame, bone);
	}
	return out;
}

static Part *
add_voxel (BakerSource   *self,
           LrgVoxelModel *model,
           LrgSkeleton   *skeleton,
           const gfloat  *matrix)
{
	Part *part;
	guint i;

	if (skeleton != NULL)
	{
		g_autoptr(LrgVoxelRig) rig = lrg_voxel_rig_new (model, skeleton);
		g_autoptr(LrgMeshData) mesh = NULL;

		lrg_voxel_rig_bind (rig);
		mesh = voxel_mesh (model, 0, rig);
		return add_mesh (self, mesh, skeleton, matrix);
	}
	part = source_add (self, PART_FLIPBOOK, 1, matrix);
	part->frames = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_mesh_data_free);
	for (i = 0; i < MAX (lrg_voxel_model_get_frame_count (model), 1); i++)
		g_ptr_array_add (part->frames, voxel_mesh (model, i, NULL));
	return part;
}

BakerSource *
_lrg_baker_source_new_voxel (LrgVoxelModel *model,
                             LrgSkeleton   *skeleton)
{
	BakerSource *self = source_new ();

	add_voxel (self, model, skeleton, NULL);
	return self;
}

/* --- functions ------------------------------------------------------------- */

BakerSource *
_lrg_baker_source_new_func (LrgSpriteBakerPoseFunc func,
                            gpointer               user_data,
                            GDestroyNotify         destroy)
{
	BakerSource *self = source_new ();
	Part        *part = source_add (self, PART_FUNC, 1, NULL);

	part->func = func;
	part->user_data = user_data;
	part->destroy = destroy;
	return self;
}

/* --- entities -------------------------------------------------------------- */

/* the built-in primitive a mesh renderer shows */
static LrgMeshData *
primitive_mesh (LrgMeshRendererComponent *mr)
{
	LrgPrimitiveType     prim = lrg_mesh_renderer_component_get_primitive (mr);
	g_autoptr(LrgUvMesh) mesh = NULL;
	gfloat               size[3] = { 1.0f, 1.0f, 1.0f };
	gfloat               radius = 0.5f;
	gfloat               height = 1.0f;
	gfloat               major = 0.375f;
	gfloat               minor = 0.125f;
	gfloat               params[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

	lrg_mesh_renderer_component_get_size (mr, size);
	g_object_get (mr, "radius", &radius, "height", &height, "major-radius", &major,
	              "minor-radius", &minor, NULL);
	switch (prim)
	{
	case LRG_PRIMITIVE_CUBE:
		memcpy (params, size, sizeof size);
		break;
	case LRG_PRIMITIVE_CYLINDER:
	case LRG_PRIMITIVE_CONE:
		params[0] = radius;
		params[1] = height;
		break;
	case LRG_PRIMITIVE_TORUS:
		params[0] = major;
		params[1] = minor;
		break;
	case LRG_PRIMITIVE_PLANE:
		params[0] = size[0];
		params[1] = size[2];
		break;
	case LRG_PRIMITIVE_RECTANGLE_2D:
		params[0] = size[0];
		params[1] = size[1];
		break;
	default:
		params[0] = radius;
		break;
	}
	mesh = lrg_uv_mesh_new_primitive (prim, params);
	return mesh != NULL ? lrg_mesh_data_new_from_uv_mesh (mesh) : NULL;
}

/* the looks a mesh renderer gives its part's slots */
static void
materials_from_renderer (BakerSource              *self,
                         const Part               *part,
                         LrgMeshRendererComponent *mr,
                         gboolean                  own_materials)
{
	GObject *material = own_materials ? lrg_mesh_renderer_component_get_material (mr)
	                                  : lrg_mesh_renderer_component_get_effective_material (mr);
	guint    i;

	for (i = 0; i < part->n_materials; i++)
	{
		LrgMaterial *slot = lrg_mesh_renderer_component_get_slot_material (mr, i);

		if (slot != NULL)
			_lrg_baker_material_set_from_material (part_material (self, part, i), slot);
		else if (material != NULL)
			material_set_from_object (part_material (self, part, i), material);
	}
}

static gboolean
add_mesh_renderer (BakerSource              *self,
                   LrgMeshRendererComponent *mr,
                   const gfloat             *matrix)
{
	const LrgMeshData *mesh = lrg_mesh_renderer_component_get_mesh_data (mr);
	const gchar       *asset = lrg_mesh_renderer_component_get_mesh_asset (mr);
	GrlModel          *model;
	Part              *part;

	if (mesh != NULL)
	{
		materials_from_renderer (self, add_mesh (self, mesh, NULL, matrix), mr, FALSE);
		return TRUE;
	}
	if (asset != NULL && g_file_test (asset, G_FILE_TEST_IS_REGULAR))
	{
		g_autoptr(LrgGltfGeometry) gltf = lrg_gltf_geometry_new_from_file (asset, NULL);

		if (gltf != NULL)
		{
			part = add_gltf (self, gltf, matrix);
			part->still = TRUE;
			materials_from_renderer (self, part, mr, TRUE);
			return TRUE;
		}
	}
	if (asset != NULL && g_str_has_suffix (asset, ".obj") && g_file_test (asset, G_FILE_TEST_IS_REGULAR))
	{
		g_autoptr(LrgMeshData) copy = lrg_mesh_data_new_from_obj (asset, NULL);

		if (copy != NULL)
		{
			materials_from_renderer (self, add_mesh (self, copy, NULL, matrix), mr, FALSE);
			return TRUE;
		}
	}
	model = lrg_mesh_renderer_component_get_model (mr);
	if (model != NULL)
	{
		g_autoptr(LrgMeshData) copy = lrg_mesh_data_new_from_model (model, NULL);

		if (copy == NULL)
			return FALSE;
		part = add_mesh (self, copy, NULL, matrix);
		materials_from_model (self, part, model);
		materials_from_renderer (self, part, mr, TRUE);
		return TRUE;
	}
	if (asset == NULL || *asset == '\0')
	{
		g_autoptr(LrgMeshData) primitive = primitive_mesh (mr);

		if (primitive == NULL)
			return FALSE;
		materials_from_renderer (self, add_mesh (self, primitive, NULL, matrix), mr, FALSE);
		return TRUE;
	}
	return FALSE;
}

static gboolean
add_skinned_model (BakerSource              *self,
                   LrgSkinnedModelComponent *component,
                   const gfloat             *matrix)
{
	const gchar                *path = lrg_skinned_model_component_get_model_path (component);
	g_autoptr(LrgGltfGeometry)  gltf = NULL;
	LrgMaterial                *material;
	Part                       *part;
	guint                       i;

	if (path == NULL || !g_file_test (path, G_FILE_TEST_IS_REGULAR))
		return FALSE;
	gltf = lrg_gltf_geometry_new_from_file (path, NULL);
	if (gltf == NULL)
		return FALSE;
	part = add_gltf (self, gltf, matrix);
	material = lrg_skinned_model_component_get_material (component);
	for (i = 0; material != NULL && i < part->n_materials; i++)
		_lrg_baker_material_set_from_material (part_material (self, part, i), material);
	return TRUE;
}

/* A coat as the wind bends it now, every strand: a sprite pixel is far
 * larger, and the samples of a pixel average them. */
static gboolean
add_groom (BakerSource       *self,
           LrgGroomComponent *groom,
           const gfloat      *matrix)
{
	LrgGroomCoat *coat = lrg_groom_component_get_coat (groom);
	gboolean      added = FALSE;
	guint         i;

	for (i = 0; coat != NULL && i < lrg_groom_coat_get_n_layers (coat); i++)
	{
		g_autoptr(LrgMaterial) material = NULL;
		g_autoptr(LrgMeshData) mesh = _lrg_groom_component_build_layer (groom, i, LRG_GROOM_DETAIL_FULL, &material);
		Part                  *part;

		if (mesh == NULL || lrg_mesh_data_get_n_triangles (mesh) == 0)
			continue;
		part = add_mesh (self, mesh, NULL, matrix);
		if (material != NULL)
			_lrg_baker_material_set_from_material (part_material (self, part, 0), material);
		added = TRUE;
	}
	return added;
}

typedef struct
{
	BakerSource *source;
	gfloat       to_root[16];
	guint        n;
} Collect;

static void
collect_entity (LrgEntity3D *entity,
                Collect     *collect)
{
	g_autoptr(GPtrArray) components = NULL;
	gfloat               matrix[16];
	guint                i;

	if (!lrg_entity3d_get_active (entity) || !lrg_entity3d_get_visible (entity))
		return;
	lrg_entity3d_get_world_matrix (entity, matrix);
	lrg_math3d_multiply (collect->to_root, matrix, matrix);
	components = lrg_entity3d_get_components (entity);
	for (i = 0; components != NULL && i < components->len; i++)
	{
		LrgComponent *component = g_ptr_array_index (components, i);
		gboolean      added = FALSE;

		if (!lrg_component_get_enabled (component))
			continue;
		if (LRG_IS_MESH_RENDERER_COMPONENT (component))
			added = add_mesh_renderer (collect->source, LRG_MESH_RENDERER_COMPONENT (component), matrix);
		else if (LRG_IS_SKINNED_MODEL_COMPONENT (component))
			added = add_skinned_model (collect->source, LRG_SKINNED_MODEL_COMPONENT (component), matrix);
		else if (LRG_IS_VOXEL_MODEL_COMPONENT (component))
		{
			LrgVoxelModel *model = lrg_voxel_model_component_get_model (LRG_VOXEL_MODEL_COMPONENT (component));
			LrgVoxelRig   *rig = lrg_voxel_model_component_get_rig (LRG_VOXEL_MODEL_COMPONENT (component));

			if (model != NULL)
			{
				add_voxel (collect->source, model, rig != NULL ? lrg_voxel_rig_get_skeleton (rig) : NULL,
				           matrix);
				added = TRUE;
			}
		}
		else if (LRG_IS_GROOM_COMPONENT (component))
			added = add_groom (collect->source, LRG_GROOM_COMPONENT (component), matrix);
		if (added)
			collect->n++;
	}
	for (i = 0; i < lrg_entity3d_get_n_children (entity); i++)
		collect_entity (lrg_entity3d_get_child (entity, i), collect);
}

BakerSource *
_lrg_baker_source_new_entity (LrgEntity3D *entity,
                              guint       *n_parts)
{
	Collect collect;
	gfloat  world[16];

	collect.source = source_new ();
	collect.n = 0;
	lrg_entity3d_get_world_matrix (entity, world);
	if (!lrg_math3d_invert (world, collect.to_root))
		lrg_math3d_identity (collect.to_root);
	collect_entity (entity, &collect);
	*n_parts = collect.n;
	return collect.source;
}

/* ==========================================================================
 * Clips
 * ========================================================================== */

/* the clip's index in a glTF file, -1 */
static gint
gltf_clip (LrgGltfGeometry *gltf,
           const gchar     *name)
{
	guint i;

	for (i = 0; name != NULL && i < lrg_gltf_geometry_get_animation_count (gltf); i++)
	{
		const gchar *other = lrg_gltf_geometry_get_animation_name (gltf, i);

		if (g_strcmp0 (other, name) == 0)
			return (gint) i;
		if (other == NULL)
		{
			g_autofree gchar *made_up = g_strdup_printf ("clip_%u", i);

			if (strcmp (made_up, name) == 0)
				return (gint) i;
		}
	}
	return -1;
}

gchar **
_lrg_baker_source_list_clips (BakerSource *self)
{
	GPtrArray *names = g_ptr_array_new ();
	guint      p;
	guint      i;

	for (p = 0; p < self->parts->len; p++)
	{
		const Part *part = g_ptr_array_index (self->parts, p);

		if (part->kind == PART_FLIPBOOK && part->frames->len > 1
		    && !g_ptr_array_find_with_equal_func (names, "frames", g_str_equal, NULL))
			g_ptr_array_add (names, g_strdup ("frames"));
		if (part->kind != PART_GLTF || part->still)
			continue;
		for (i = 0; i < lrg_gltf_geometry_get_animation_count (part->gltf); i++)
		{
			const gchar *name = lrg_gltf_geometry_get_animation_name (part->gltf, i);
			gchar       *copy = name != NULL ? g_strdup (name) : g_strdup_printf ("clip_%u", i);

			if (g_ptr_array_find_with_equal_func (names, copy, g_str_equal, NULL))
				g_free (copy);
			else
				g_ptr_array_add (names, copy);
		}
	}
	g_ptr_array_add (names, NULL);
	return (gchar **) g_ptr_array_free (names, FALSE);
}

gboolean
_lrg_baker_source_has_skeleton (BakerSource *self)
{
	guint p;

	for (p = 0; p < self->parts->len; p++)
		if (((const Part *) g_ptr_array_index (self->parts, p))->kind == PART_SKELETON)
			return TRUE;
	return FALSE;
}

gboolean
_lrg_baker_source_has_func (BakerSource *self)
{
	return self->parts->len > 0 && ((const Part *) g_ptr_array_index (self->parts, 0))->kind == PART_FUNC;
}

gdouble
_lrg_baker_source_get_duration (BakerSource *self,
                                const gchar *clip)
{
	gdouble longest = -1.0;
	guint   p;

	for (p = 0; p < self->parts->len; p++)
	{
		const Part *part = g_ptr_array_index (self->parts, p);

		if (part->kind == PART_FLIPBOOK && g_strcmp0 (clip, "frames") == 0)
			longest = MAX (longest, part->frames->len / FLIPBOOK_FPS);
		else if (part->kind == PART_GLTF && !part->still)
		{
			gint i = gltf_clip (part->gltf, clip);

			if (i >= 0)
				longest = MAX (longest, lrg_gltf_geometry_get_animation_duration (part->gltf, (guint) i));
		}
	}
	return longest;
}

/* ==========================================================================
 * Posing
 * ========================================================================== */

/* appends a mesh; @skin has a matrix per joint, or is NULL */
static void
geo_append_mesh (BakerGeo          *geo,
                 const LrgMeshData *mesh,
                 const Part        *part,
                 const gfloat      *skin,
                 guint              n_bones,
                 guint32           *object)
{
	guint          n = lrg_mesh_data_get_n_vertices (mesh);
	guint          n_triangles = lrg_mesh_data_get_n_triangles (mesh);
	guint32        base = geo->pos->len / 3;
	const gfloat  *values;
	const guint32 *indices = lrg_mesh_data_get_indices (mesh, NULL);
	gfloat        *pos;
	gfloat        *nrm;
	gfloat        *uv;
	gfloat        *col;
	gfloat        *glow;
	guint32       *idx;
	guint32       *mat;
	guint32       *obj;
	guint          n_components = 0;
	guint          i;
	guint          s;

	if (n == 0 || n_triangles == 0)
		return;
	pos = grow (geo->pos, n * 3);
	nrm = grow (geo->nrm, n * 3);
	uv = grow (geo->uv, n * 2);
	col = grow (geo->col, n * 4);
	glow = grow (geo->glow, n * 3);
	idx = grow (geo->idx, n_triangles * 3);
	mat = grow (geo->mat, n_triangles);
	obj = grow (geo->obj, n_triangles);

	memcpy (pos, lrg_mesh_data_get_positions (mesh, NULL), (gsize) n * 3 * sizeof (gfloat));
	values = lrg_mesh_data_get_normals (mesh, NULL);
	if (values != NULL)
		memcpy (nrm, values, (gsize) n * 3 * sizeof (gfloat));
	values = lrg_mesh_data_get_uvs (mesh, NULL);
	if (values != NULL)
		memcpy (uv, values, (gsize) n * 2 * sizeof (gfloat));
	values = lrg_mesh_data_get_colors (mesh, NULL);
	if (values != NULL)
		memcpy (col, values, (gsize) n * 4 * sizeof (gfloat));
	else
		for (i = 0; i < n * 4; i++)
			col[i] = 1.0f;
	values = lrg_mesh_data_get_layer (mesh, GLOW_LAYER, &n_components, NULL);
	if (values != NULL && n_components == 3)
		memcpy (glow, values, (gsize) n * 3 * sizeof (gfloat));

	if (skin != NULL)
	{
		const guint16 *joints = lrg_mesh_data_get_joints (mesh, NULL);
		const gfloat  *weights = lrg_mesh_data_get_weights (mesh, NULL);

		for (i = 0; joints != NULL && weights != NULL && i < n; i++)
		{
			gfloat m[16];
			gfloat total = 0.0f;
			gint   k;
			gint   e;

			memset (m, 0, sizeof m);
			for (k = 0; k < 4; k++)
			{
				gfloat w = weights[(gsize) i * 4 + (gsize) k];
				guint  j = joints[(gsize) i * 4 + (gsize) k];

				if (!(w > 0.0f) || j >= n_bones)
					continue;
				total += w;
				for (e = 0; e < 16; e++)
					m[e] += w * skin[(gsize) j * 16 + (gsize) e];
			}
			if (total <= 0.0f)
				continue;
			for (e = 0; e < 16; e++)
				m[e] /= total;
			transform_vertices (m, pos + (gsize) i * 3, nrm + (gsize) i * 3, 1);
		}
	}
	transform_vertices (part->placed ? part->matrix : NULL, pos, nrm, n);

	for (i = 0; i < n_triangles * 3; i++)
		idx[i] = MIN (indices[i], n - 1) + base;
	for (i = 0; i < n_triangles; i++)
	{
		mat[i] = part->first_material;
		obj[i] = *object;
	}
	for (s = 0; s < lrg_mesh_data_get_n_submeshes (mesh); s++)
	{
		guint slot = 0;
		gsize first = 0;
		gsize count = 0;
		gsize t;

		if (!lrg_mesh_data_get_submesh (mesh, s, NULL, &slot, &first, &count))
			continue;
		/* a function's slots are not known before it is called */
		if (part->kind != PART_FUNC)
			slot = MIN (slot, part->n_materials - 1);
		for (t = first / 3; t < (first + count) / 3 && t < n_triangles; t++)
		{
			mat[t] = part->first_material + slot;
			obj[t] = *object + s;
		}
	}
	*object += MAX (lrg_mesh_data_get_n_submeshes (mesh), 1);
}

static void
geo_append_gltf (BakerGeo          *geo,
                 const Part        *part,
                 const BakerMoment *moment,
                 guint32           *object)
{
	LrgGltfGeometry *gltf = part->gltf;
	gint             clip = part->still ? -1 : gltf_clip (gltf, moment->name);
	guint            p;

	lrg_gltf_geometry_pose (gltf, clip, clip >= 0 ? moment->time : 0.0, FALSE);
	for (p = 0; p < lrg_gltf_geometry_get_primitive_count (gltf); p++)
	{
		guint          n = 0;
		guint          n_indices = 0;
		guint32        base = geo->pos->len / 3;
		gint           material = lrg_gltf_geometry_get_primitive_material (gltf, p);
		const gfloat  *uvs = lrg_gltf_geometry_get_texcoords (gltf, p);
		const guint8  *colors = lrg_gltf_geometry_get_colors (gltf, p);
		const guint32 *indices = lrg_gltf_geometry_get_indices (gltf, p, &n_indices);
		gfloat        *pos;
		gfloat        *nrm;
		gfloat        *uv;
		gfloat        *col;
		guint32       *idx;
		guint32       *mat;
		guint32       *obj;
		guint          i;

		lrg_gltf_geometry_get_positions (gltf, p, &n);
		if (n == 0 || n_indices < 3)
			continue;
		pos = grow (geo->pos, n * 3);
		nrm = grow (geo->nrm, n * 3);
		uv = grow (geo->uv, n * 2);
		col = grow (geo->col, n * 4);
		grow (geo->glow, n * 3);
		idx = grow (geo->idx, n_indices);
		mat = grow (geo->mat, n_indices / 3);
		obj = grow (geo->obj, n_indices / 3);
		lrg_gltf_geometry_get_posed (gltf, p, pos, nrm);
		if (uvs != NULL)
			memcpy (uv, uvs, (gsize) n * 2 * sizeof (gfloat));
		for (i = 0; i < n * 4; i++)
			col[i] = colors != NULL ? colors[i] / 255.0f : 1.0f;
		transform_vertices (part->placed ? part->matrix : NULL, pos, nrm, n);
		for (i = 0; i < n_indices; i++)
			idx[i] = MIN (indices[i], n - 1) + base;
		for (i = 0; i < n_indices / 3; i++)
		{
			mat[i] = part->first_material + (material >= 0 ? MIN ((guint) material, part->n_materials - 1)
			                                               : part->n_materials - 1);
			obj[i] = *object;
		}
		(*object)++;
	}
}

static void
geo_append_skeleton (BakerGeo          *geo,
                     const Part        *part,
                     const BakerMoment *moment,
                     guint32           *object)
{
	LrgSkeleton       *skeleton = part->skeleton;
	guint              n = lrg_skeleton_get_bone_count (skeleton);
	g_autofree gfloat *skin = g_new0 (gfloat, (gsize) MAX (n, 1) * 16);
	guint              i;

	lrg_skeleton_reset_to_bind (skeleton);
	for (i = 0; moment->clip != NULL && i < lrg_animation_clip_get_track_count (moment->clip); i++)
	{
		LrgBone     *bone = lrg_skeleton_get_bone_by_name (skeleton,
		                                                   lrg_animation_clip_get_track_bone_name (moment->clip, i));
		LrgBonePose  pose;

		if (bone == NULL)
			continue;
		lrg_animation_clip_sample_track (moment->clip, i, (gfloat) moment->time, &pose);
		lrg_skeleton_set_pose (skeleton, lrg_bone_get_index (bone), &pose);
	}
	lrg_skeleton_calculate_world_poses (skeleton);
	for (i = 0; i < n; i++)
	{
		LrgBone      *bone = lrg_skeleton_get_bone (skeleton, (gint) i);
		const gfloat *inverse = lrg_skeleton_get_inverse_bind_matrix (skeleton, (gint) i);
		gfloat        world[16];

		if (bone == NULL || inverse == NULL)
		{
			lrg_math3d_identity (skin + (gsize) i * 16);
			continue;
		}
		lrg_bone_pose_to_matrix (lrg_bone_get_world_pose (bone), world);
		lrg_math3d_multiply (world, inverse, skin + (gsize) i * 16);
	}
	geo_append_mesh (geo, part->mesh, part, skin, n, object);
}

void
_lrg_baker_source_pose (BakerSource       *self,
                        const BakerMoment *moment,
                        BakerGeo          *out)
{
	guint32 object = 0;
	guint   p;

	_lrg_baker_geo_clear (out);
	for (p = 0; p < self->parts->len; p++)
	{
		const Part *part = g_ptr_array_index (self->parts, p);

		switch (part->kind)
		{
		case PART_MESH:
			geo_append_mesh (out, part->mesh, part, NULL, 0, &object);
			break;
		case PART_SKELETON:
			geo_append_skeleton (out, part, moment, &object);
			break;
		case PART_GLTF:
			geo_append_gltf (out, part, moment, &object);
			break;
		case PART_FLIPBOOK:
		{
			guint frame = 0;

			if (part->frames->len > 1)
				out->remade = TRUE;
			if (part->frames->len > 0 && g_strcmp0 (moment->name, "frames") == 0)
				frame = MIN ((guint) MAX (floor (moment->time * FLIPBOOK_FPS + 1e-4), 0.0), part->frames->len - 1);
			if (frame < part->frames->len)
				geo_append_mesh (out, g_ptr_array_index (part->frames, frame), part, NULL, 0, &object);
			break;
		}
		case PART_FUNC:
		{
			LrgMeshData *mesh = part->func (moment->name != NULL ? moment->name : "pose", moment->time,
			                                part->user_data);

			if (mesh != NULL)
			{
				geo_append_mesh (out, mesh, part, NULL, 0, &object);
				lrg_mesh_data_free (mesh);
			}
			break;
		}
		default:
			break;
		}
	}
}
