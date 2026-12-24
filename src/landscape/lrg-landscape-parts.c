/* lrg-landscape-parts.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the files a landscape names are made into: pictures of the grounds,
 * and rocks and walls in the form of trees.
 */

#include "config.h"

#include <raylib.h>

#include "lrg-landscape-private.h"
#include "../core/lrg-asset-cache-private.h"
#include "../graphics/lrg-material.h"
#include "../graphics/lrg-mesh-simplify.h"
#include "../modelling/lrg-mesh-recipe.h"
#include "../modelling/lrg-mesh-recipe-private.h"

/* goes up when the same mesh makes another plant than before */
#define PLANT_VERSION (2)

#define PICTURE_SIZE (1024)

/* of the triangles of one plant */
#define MOST_CORNERS (65535)

/* ==========================================================================
 * Pictures
 * ========================================================================== */

/* One map of a baked texture, PICTURE_SIZE squared RGBA; NULL without one. */
static guint8 *
load_map (LrgMaterial     *material,
          LrgMaterialSlot  slot,
          const gchar     *folder)
{
	const gchar      *name = lrg_material_get_texture_ref (material, slot);
	g_autofree gchar *path = name != NULL ? g_canonicalize_filename (name, folder) : NULL;
	guint8           *pixels = NULL;
	Image             image;

	if (path == NULL || !g_file_test (path, G_FILE_TEST_IS_REGULAR))
		return NULL;
	image = LoadImage (path);
	if (image.data == NULL)
		return NULL;
	ImageFormat (&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
	if (image.width != PICTURE_SIZE || image.height != PICTURE_SIZE)
		ImageResize (&image, PICTURE_SIZE, PICTURE_SIZE);
	pixels = (guint8 *) g_memdup2 (image.data, (gsize) PICTURE_SIZE * PICTURE_SIZE * 4);
	UnloadImage (image);
	return pixels;
}

/* The maps of a procedural texture as two pictures: colour and height, then
 * normal x and y, roughness and occlusion. */
static gboolean
load_pictures (const gchar  *path,
               guint8       *color,
               guint8       *detail,
               GError      **error)
{
	g_autofree gchar        *made = _lrg_bake_texture_material (path, error);
	g_autoptr(LrgMaterial)   material = made != NULL ? lrg_material_new_from_file (made, NULL, error) : NULL;
	g_autofree gchar        *folder = made != NULL ? g_path_get_dirname (made) : NULL;
	g_autofree guint8       *albedo = NULL;
	g_autofree guint8       *normal = NULL;
	g_autofree guint8       *orm = NULL;
	const gsize              n = (gsize) PICTURE_SIZE * PICTURE_SIZE;
	gsize                    i;

	if (material == NULL)
		return FALSE;
	albedo = load_map (material, LRG_MATERIAL_SLOT_ALBEDO, folder);
	normal = load_map (material, LRG_MATERIAL_SLOT_NORMAL, folder);
	orm = load_map (material, LRG_MATERIAL_SLOT_ORM, folder);
	for (i = 0; i < n; i++)
	{
		guint8       *c = color + i * 4;
		guint8       *d = detail + i * 4;

		if (albedo != NULL)
			memcpy (c, albedo + i * 4, 3);
		/* what lies lower is mostly darker */
		c[3] = (guint8) (((guint) c[0] + 2u * c[1] + c[2]) / 4u);
		if (normal != NULL)
		{
			d[0] = normal[i * 4];
			d[1] = normal[i * 4 + 1];
		}
		if (orm != NULL)
		{
			d[2] = orm[i * 4 + 1];
			d[3] = orm[i * 4];
		}
	}
	return TRUE;
}

static void
fill (guint8       *pixels,
      const guint8 *value)
{
	const gsize n = (gsize) PICTURE_SIZE * PICTURE_SIZE;
	gsize       i;

	for (i = 0; i < n; i++)
		memcpy (pixels + i * 4, value, 4);
}

static gchar *
resolve (LrgLandscape *self,
         const gchar  *name)
{
	return self->directory != NULL && !g_path_is_absolute (name) ? g_build_filename (self->directory, name, NULL)
	                                                             : g_strdup (name);
}

LandGrounds *
_lrg_landscape_load_grounds (LrgLandscape *self)
{
	/* what a ground without a texture is */
	static const guint8 plain[LAND_N_GROUNDS][4] = {
		{ 92, 104, 48, 128 }, { 150, 136, 84, 128 }, { 92, 74, 54, 128 }, { 140, 132, 118, 128 }, { 120, 116, 108, 128 },
		{ 84, 84, 84, 128 }
	};
	static const guint8 flat[4] = { 128, 128, 230, 255 };
	const gsize         bytes = (gsize) PICTURE_SIZE * PICTURE_SIZE * 4;
	LandGrounds        *grounds = g_new0 (LandGrounds, 1);
	guint               i;

	grounds->size = PICTURE_SIZE;
	grounds->color = (guint8 *) g_malloc (bytes * LAND_N_GROUNDS);
	grounds->detail = (guint8 *) g_malloc (bytes * LAND_N_GROUNDS);
	for (i = 0; i < LAND_N_GROUNDS; i++)
	{
		fill (grounds->color + i * bytes, plain[i]);
		fill (grounds->detail + i * bytes, flat);
		grounds->scale[i] = 3.0f;
	}
	for (i = 0; i < g_list_model_get_n_items (G_LIST_MODEL (self->grounds)); i++)
	{
		g_autoptr(LrgLandscapeGround) ground = (LrgLandscapeGround *) g_list_model_get_item (G_LIST_MODEL (self->grounds), i);
		g_autofree gchar             *path = ground->texture != NULL ? resolve (self, ground->texture) : NULL;
		g_autoptr(GError)             error = NULL;
		const guint                   k = (guint) CLAMP (ground->kind, 0, LAND_N_GROUNDS - 1);

		grounds->scale[k] = ground->size;
		if (path != NULL && !load_pictures (path, grounds->color + k * bytes, grounds->detail + k * bytes, &error))
			g_warning ("landscape: ground texture '%s': %s", ground->texture, error != NULL ? error->message : "not read");
	}
	return grounds;
}

void
_lrg_land_grounds_free (LandGrounds *grounds)
{
	if (grounds == NULL)
		return;
	g_free (grounds->color);
	g_free (grounds->detail);
	g_free (grounds);
}

/* ==========================================================================
 * Rocks and walls
 * ========================================================================== */

/* @mesh with a @share of its triangles, seen from further away. */
static LrgMeshData *
fewer (const LrgMeshData *mesh,
       gfloat             share,
       gfloat             error)
{
	g_autoptr(LrgMeshSimplify) simplifier = lrg_mesh_simplify_new ();
	LrgMeshData               *copy = lrg_mesh_data_copy (mesh);
	g_autofree guint32        *indices = NULL;
	gsize                      n_indices = 0, n = 0;
	const guint32             *from = lrg_mesh_data_get_indices (mesh, &n_indices);

	lrg_mesh_simplify_set_target_ratio (simplifier, share);
	lrg_mesh_simplify_set_target_error (simplifier, error);
	if (n_indices > 0 && lrg_mesh_simplify_indices (simplifier, from, n_indices, lrg_mesh_data_get_positions (mesh, NULL),
	                                                (gsize) lrg_mesh_data_get_n_vertices (mesh) * 3, 3, &indices, &n, NULL) &&
	    n > 0 && lrg_mesh_data_set_indices (copy, indices, n))
		lrg_mesh_data_remove_unused_vertices (copy);
	return copy;
}

/* A copy in the form of a tree without leaves: every triangle with corners of
 * its own, whose texture coordinates are its place on the side of the box it
 * faces. */
static LrgMeshData *
as_plant (const LrgMeshData *mesh,
          gfloat             size)
{
	LrgMeshData        *out = lrg_mesh_data_new ();
	gsize               n = 0;
	const guint32      *index = lrg_mesh_data_get_indices (mesh, &n);
	const gfloat       *p = lrg_mesh_data_get_positions (mesh, NULL);
	const gfloat       *normals = lrg_mesh_data_get_normals (mesh, NULL);
	const gfloat       *uvs = lrg_mesh_data_get_uvs (mesh, NULL);
	const gfloat       *colors = lrg_mesh_data_get_colors (mesh, NULL);
	g_autofree gfloat  *position = NULL, *normal = NULL, *uv = NULL, *uv2 = NULL, *color = NULL;
	g_autofree guint32 *indices = NULL;
	gsize               t, k, c;

	/* the graphics card counts them in 16 bits; the caller sees to it that
	 * this cuts nothing off */
	n = MIN (n / 3 * 3, MOST_CORNERS);
	position = g_new (gfloat, MAX (n, 1) * 3);
	normal = g_new (gfloat, MAX (n, 1) * 3);
	uv = g_new (gfloat, MAX (n, 1) * 2);
	uv2 = g_new0 (gfloat, MAX (n, 1) * 2);
	color = g_new (gfloat, MAX (n, 1) * 4);
	indices = g_new (guint32, MAX (n, 1));
	for (t = 0; t < n; t += 3)
	{
		const GroomV3 a = gv_load (p + (gsize) index[t] * 3), b = gv_load (p + (gsize) index[t + 1] * 3),
		              d = gv_load (p + (gsize) index[t + 2] * 3);
		const GroomV3 face = gv_unit_or (gv_cross (gv_sub (b, a), gv_sub (d, a)), gv (0.0f, 1.0f, 0.0f));
		const GroomV3 way = gv (fabsf (face.x), fabsf (face.y), fabsf (face.z));

		for (k = t; k < t + 3; k++)
		{
			const gsize   v = index[k];
			const GroomV3 at = gv_load (p + v * 3);

			gv_store (position + k * 3, at);
			gv_store (normal + k * 3, normals != NULL ? gv_load (normals + v * 3) : face);
			if (uvs != NULL)
				memcpy (uv + k * 2, uvs + v * 2, 2 * sizeof (gfloat));
			else
			{
				uv[k * 2] = (way.x > way.y && way.x > way.z ? at.z : at.x) / size;
				uv[k * 2 + 1] = (way.y > way.x && way.y > way.z ? at.z : -at.y) / size;
			}
			for (c = 0; c < 4; c++)
				color[k * 4 + c] = colors != NULL ? colors[v * 4 + c] : 1.0f;
			indices[k] = (guint32) k;
		}
	}
	(void) lrg_mesh_data_set_positions (out, position, n * 3);
	(void) lrg_mesh_data_set_normals (out, normal, n * 3);
	(void) lrg_mesh_data_set_uvs (out, uv, n * 2);
	(void) lrg_mesh_data_set_uv2 (out, uv2, n * 2);
	(void) lrg_mesh_data_set_colors (out, color, n * 4);
	lrg_mesh_data_begin_submesh (out, "bark", 0);
	lrg_mesh_data_add_indices (out, indices, n);
	lrg_mesh_data_begin_submesh (out, "leaves", 1);
	return out;
}

/* What a plant of these files is known by in the asset cache; NULL when one of
 * them cannot be read. */
static LrgAssetKey *
plant_key (const gchar *mesh,
           const gchar *material,
           gfloat       size)
{
	g_autoptr(LrgAssetKey) key = lrg_asset_key_new ("plant", PLANT_VERSION);

	if (!lrg_asset_key_add_file (key, mesh) || (material != NULL && !lrg_asset_key_add_file (key, material)))
		return NULL;
	lrg_asset_key_add_number (key, _lrg_mesh_recipe_get_version ());
	lrg_asset_key_add_number (key, lrg_mesh_recipe_get_quality ());
	lrg_asset_key_add_number (key, size);
	return (LrgAssetKey *) g_steal_pointer (&key);
}

TreeModel *
_lrg_tree_model_from_mesh (const gchar  *mesh,
                           const gchar  *material,
                           gfloat        size,
                           GError      **error)
{
	static const guint8     white[4] = { 255, 255, 255, 255 }, flat[4] = { 128, 128, 230, 255 };
	static const gfloat     shares[LRG_TREE_N_DETAILS] = { 1.0f, 0.22f, 0.05f };
	LrgAssetCache          *cache = lrg_asset_cache_get_default ();
	g_autoptr(LrgAssetKey)  key = plant_key (mesh, material, size);
	g_autoptr(LrgAssetKey)  still = NULL;
	g_autofree gchar       *name = NULL;
	g_autoptr(GBytes)       bytes = NULL;
	g_autoptr(GBytes)       made = NULL;
	g_autoptr(LrgMeshData)  whole = NULL;
	TreeModel              *model = g_new0 (TreeModel, 1);
	guint                   d;

	model->ref_count = 1;
	model->n_variants = 1;
	model->size = PICTURE_SIZE;
	model->keep[0] = model->keep[1] = model->keep[2] = 1.0f;
	model->larger[0] = model->larger[1] = model->larger[2] = 1.0f;
	model->name = key != NULL ? lrg_asset_key_to_string (key)
	                          : g_strdup_printf ("%s\n%s\n%g", mesh, material != NULL ? material : "", (gdouble) size);
	if (key != NULL)
		bytes = lrg_asset_cache_load (cache, key);
	if (bytes != NULL && _lrg_tree_model_from_bytes (model, bytes))
		return model;
	g_clear_pointer (&model->color, g_free);
	g_clear_pointer (&model->normal, g_free);
	whole = lrg_mesh_recipe_load_mesh (mesh, error);
	if (whole == NULL)
	{
		_lrg_tree_model_unref (model);
		return NULL;
	}
	if (lrg_mesh_data_get_n_triangles (whole) > MOST_CORNERS / 3)
	{
		LrgMeshData *smaller = fewer (whole, 0.98f * (gfloat) (MOST_CORNERS / 3) / (gfloat) lrg_mesh_data_get_n_triangles (whole),
		                              1.0f);

		lrg_mesh_data_free (whole);
		whole = smaller;
		if (lrg_mesh_data_get_n_triangles (whole) > MOST_CORNERS / 3)
			g_warning ("landscape: '%s' has more than %d triangles; not all are drawn", mesh, MOST_CORNERS / 3);
	}
	for (d = 0; d < LRG_TREE_N_DETAILS; d++)
	{
		g_autoptr(LrgMeshData) part = d > 0 ? fewer (whole, shares[d], 0.08f) : NULL;

		g_clear_pointer (&model->mesh[0][d], lrg_mesh_data_free);
		model->mesh[0][d] = as_plant (d > 0 ? part : whole, size);
	}
	model->color = (guint8 *) g_malloc ((gsize) PICTURE_SIZE * PICTURE_SIZE * 4);
	model->normal = (guint8 *) g_malloc ((gsize) PICTURE_SIZE * PICTURE_SIZE * 4);
	fill (model->color, white);
	fill (model->normal, flat);
	if (material != NULL && !load_pictures (material, model->color, model->normal, error))
	{
		_lrg_tree_model_unref (model);
		return NULL;
	}
	/* nothing is cut out of it */
	for (d = 0; d < PICTURE_SIZE * PICTURE_SIZE; d++)
		model->color[d * 4 + 3] = 255;
	/* a file that was written to in the meantime may be in it */
	still = key != NULL ? plant_key (mesh, material, size) : NULL;
	name = still != NULL ? lrg_asset_key_to_string (still) : NULL;
	if (g_strcmp0 (name, model->name) == 0)
	{
		made = _lrg_tree_model_to_bytes (model);
		(void) lrg_asset_cache_store (cache, key, made);
	}
	return model;
}

/* ==========================================================================
 * By number
 * ========================================================================== */

TreeModel *
_lrg_landscape_load_plant (LrgLandscape  *self,
                           guint          index,
                           GError       **error)
{
	g_autoptr(LrgLandscapePlant) plant = (LrgLandscapePlant *) g_list_model_get_item (G_LIST_MODEL (self->plants), index);
	g_autofree gchar            *path = NULL;
	g_autofree gchar            *material = NULL;

	if (plant == NULL)
		return NULL;
	if (plant->tree != NULL)
	{
		path = resolve (self, plant->tree);
		return _lrg_tree_load_model (path, error);
	}
	path = resolve (self, plant->mesh != NULL ? plant->mesh : "");
	material = plant->material != NULL ? resolve (self, plant->material) : NULL;
	return _lrg_tree_model_from_mesh (path, material, plant->material_size, error);
}

guint
_lrg_landscape_get_n_parts (LrgLandscape *self)
{
	return 1 + g_list_model_get_n_items (G_LIST_MODEL (self->grounds)) + g_list_model_get_n_items (G_LIST_MODEL (self->plants));
}

void
_lrg_landscape_prepare (const gchar *path,
                        guint        part)
{
	g_autoptr(LrgLandscape) self = NULL;
	guint                   n;

	if (part == 0)
	{
		g_autoptr(LandData) land = _lrg_landscape_load (path, NULL, NULL);

		return;
	}
	self = lrg_landscape_new_from_file (path, NULL);
	if (self == NULL)
		return;
	part--;
	n = g_list_model_get_n_items (G_LIST_MODEL (self->grounds));
	if (part < n)
	{
		/* its pictures stay where they are baked */
		g_autoptr(LrgLandscapeGround) ground = (LrgLandscapeGround *) g_list_model_get_item (G_LIST_MODEL (self->grounds), part);
		g_autofree gchar             *file = ground->texture != NULL ? resolve (self, ground->texture) : NULL;

		if (file != NULL)
			g_free (_lrg_bake_texture_material (file, NULL));
	}
	else
	{
		g_autoptr(TreeModel) model = _lrg_landscape_load_plant (self, part - n, NULL);
	}
}
