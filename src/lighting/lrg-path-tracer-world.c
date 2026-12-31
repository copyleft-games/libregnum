/* lrg-path-tracer-world.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPathTracer: reading an LrgWorld3D.  Mesh renderers become instances;
 * components that show the same shape or file share one mesh.  Geometry
 * comes from where it is without a window: the mesh made in code, the glTF
 * file (with its materials and images) or, when only that exists, the CPU
 * arrays of a loaded model.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#include "../flame/lrg-flame-level-private.h"
#include "lrg-path-tracer-private.h"
#include "../core/lrg-asset-manager.h"
#include "../ecs/lrg-component.h"
#include "../cinematic/lrg-physical-camera.h"
#include "../groom/lrg-groom-component.h"
#include "../groom/lrg-groom-component-private.h"
#include "../graphics/lrg-gltf-geometry.h"
#include "../graphics/lrg-uv-unwrap.h"
#include "../graphics/lrg-water-body.h"
#include "../scene/lrg-material3d.h"
#include "../scene/lrg-obj-writer.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/components/lrg-mesh-renderer-component-private.h"
#include "../world3d/components/lrg-water-component.h"
#include "../liquid/lrg-liquid-renderer.h"
#include "lrg-path-tracer-liquid.h"

#include <raylib.h>
#include "../graphics/lrg-gpu-thread-private.h"

/* A sphere fine enough for a close-up; the built-in one has 24 sides. */
static LrgMeshData *
sphere_mesh (gfloat radius)
{
	enum { RINGS = 64, SIDES = 128 };
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        i;
	guint        j;

	lrg_mesh_data_reserve (mesh, (RINGS + 1) * (SIDES + 1), RINGS * SIDES * 2);
	for (j = 0; j <= RINGS; j++)
	{
		for (i = 0; i <= SIDES; i++)
		{
			gfloat a = 2.0f * BAKE_PI * (gfloat)i / (gfloat)SIDES;
			gfloat t = BAKE_PI * (gfloat)j / (gfloat)RINGS;
			gfloat n[3];
			gfloat uv[2];
			guint  v;

			n[0] = sinf (t) * cosf (a);
			n[1] = cosf (t);
			n[2] = sinf (t) * sinf (a);
			uv[0] = (gfloat)i / (gfloat)SIDES;
			uv[1] = (gfloat)j / (gfloat)RINGS;
			v = lrg_mesh_data_add_vertex (mesh, n[0] * radius, n[1] * radius, n[2] * radius);
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_NORMAL, v, n);
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV, v, uv);
		}
	}
	for (j = 0; j < RINGS; j++)
	{
		for (i = 0; i < SIDES; i++)
		{
			guint a = j * (SIDES + 1) + i;
			guint b = a + SIDES + 1;

			if (j > 0)
				lrg_mesh_data_add_triangle (mesh, a, a + 1, b);
			if (j < RINGS - 1)
				lrg_mesh_data_add_triangle (mesh, a + 1, b + 1, b);
		}
	}
	return mesh;
}

/* One submesh per glTF primitive, its slot the primitive's number. */
static LrgMeshData *
gltf_mesh (LrgGltfGeometry *geo,
           gint             only)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        p;

	if (only >= (gint)lrg_gltf_geometry_get_primitive_count (geo))
		only = -1;
	lrg_mesh_data_set_smooth (mesh, TRUE);
	for (p = 0; p < lrg_gltf_geometry_get_primitive_count (geo); p++)
	{
		g_autoptr(LrgMeshData) part = NULL;
		guint          nv = 0;
		guint          ni = 0;
		const gfloat  *pos = lrg_gltf_geometry_get_positions (geo, p, &nv);
		const guint32 *idx = lrg_gltf_geometry_get_indices (geo, p, &ni);
		const gfloat  *uv = lrg_gltf_geometry_get_texcoords (geo, p);
		const guint8  *col = lrg_gltf_geometry_get_colors (geo, p);
		gint           material = lrg_gltf_geometry_get_primitive_material (geo, p);
		gfloat         m[6];
		guint          i;

		/* the submesh exists even without triangles: numbers must match
		 * the meshes of the loaded model */
		lrg_mesh_data_begin_submesh (mesh, lrg_gltf_geometry_get_primitive_node_name (geo, p), p);
		if (pos == NULL || nv == 0 || (only >= 0 && p != (guint)only))
			continue;
		part = lrg_mesh_data_new_from_triangles (pos, (gsize)nv * 3u, idx, ni, NULL);
		if (part == NULL)
			continue;
		if (lrg_gltf_geometry_get_normals (geo, p) != NULL)
			lrg_mesh_data_set_normals (part, lrg_gltf_geometry_get_normals (geo, p), (gsize)nv * 3u);
		else
			lrg_mesh_data_compute_normals (part, 180.0f);
		if (uv != NULL)
		{
			lrg_mesh_data_set_uvs (part, uv, (gsize)nv * 2u);
			if (material >= 0 && lrg_gltf_geometry_get_material_uv_transform (geo, (guint)material, m))
			{
				gfloat *e = lrg_mesh_data_edit_uvs (part);

				for (i = 0; i < nv; i++)
				{
					gfloat u = e[i * 2u];
					gfloat v = e[i * 2u + 1u];

					e[i * 2u] = m[0] * u + m[1] * v + m[2];
					e[i * 2u + 1u] = m[3] * u + m[4] * v + m[5];
				}
			}
		}
		if (col != NULL)
		{
			gfloat *e = lrg_mesh_data_edit_colors (part);

			for (i = 0; i < nv; i++)
			{
				gfloat c[4];
				gint   k;

				for (k = 0; k < 4; k++)
					c[k] = (gfloat)col[i * 4u + (guint)k] / 255.0f;
				lrg_mesh_data_color_from_srgb (c, e + i * 4u);
			}
		}
		lrg_mesh_data_append (mesh, part, NULL);
	}
	return mesh;
}

/* The geometry of @file, opened once while a world is read however many
 * components show parts of it.  Belongs to the tracer. */
static LrgGltfGeometry *
open_gltf (LrgPathTracer *self,
           const gchar   *file)
{
	g_autofree gchar           *name = g_strdup_printf ("gltf:%s", file);
	LrgGltfGeometry            *known = _lrg_path_tracer_get_held (self, name);
	g_autoptr(LrgGltfGeometry)  geo = NULL;
	g_autoptr(GError)           error = NULL;

	if (known != NULL)
		return known;
	geo = lrg_gltf_geometry_new_from_file (file, &error);
	if (geo == NULL)
	{
		g_warning ("LrgPathTracer: %s: %s", file, error != NULL ? error->message : "unreadable");
		return NULL;
	}
	_lrg_path_tracer_hold (self, name, geo);
	return geo;
}

/* A picture of a glTF file; the materials that use it share its pixels. */
static void
gltf_image (LrgPathTracer   *self,
            LrgGltfGeometry *geo,
            LrgMaterial     *material,
            LrgMaterialSlot  slot,
            gint             image)
{
	g_autofree gchar *name = NULL;
	PtTexture        *t = NULL;

	if (image < 0)
		return;
	/* the tracer holds @geo as long as it knows this name */
	name = g_strdup_printf ("gltf:%p:%d", (gpointer)geo, image);
	if (!_lrg_path_tracer_recall_image (self, name, &t))
	{
		g_autoptr(GError)   error = NULL;
		g_autoptr(GrlImage) img = lrg_gltf_geometry_load_image (geo, (guint)image, &error);

		if (img == NULL)
			g_warning ("LrgPathTracer: glTF image %d: %s", image, error != NULL ? error->message : "unreadable");
		t = _lrg_path_tracer_load_image (self, name, img);
	}
	if (t != NULL)
		_lrg_path_tracer_set_texture (self, material, slot, t);
	_lrg_pt_texture_unref (t);
}

/* A glTF material with its maps.  Factors are taken as the renderer takes
 * them: base colours as display colours, emission as linear light. */
static LrgMaterial *
gltf_material (LrgPathTracer   *self,
               LrgGltfGeometry *geo,
               gint             index)
{
	LrgMaterial     *mat = lrg_material_new ();
	LrgGltfAlphaMode mode;
	gfloat           c[4];
	gfloat           f = 0.0f;
	gfloat           g = 0.0f;
	gfloat           top;
	gint             image;
	gint             k;

	if (index < 0)
		return mat;
	if (lrg_gltf_geometry_get_material_color (geo, (guint)index, c))
		lrg_material_set_base_color (mat, c[0], c[1], c[2], c[3]);
	gltf_image (self, geo, mat, LRG_MATERIAL_SLOT_ALBEDO, lrg_gltf_geometry_get_material_image (geo, (guint)index));
	image = lrg_gltf_geometry_get_material_normal_image (geo, (guint)index, &f);
	if (image >= 0)
	{
		lrg_material_set_normal_scale (mat, f);
		gltf_image (self, geo, mat, LRG_MATERIAL_SLOT_NORMAL, image);
	}
	image = lrg_gltf_geometry_get_material_metallic_image (geo, (guint)index, &f, &g);
	lrg_material_set_metallic (mat, f);
	lrg_material_set_roughness (mat, g);
	gltf_image (self, geo, mat, LRG_MATERIAL_SLOT_ORM, image);
	image = lrg_gltf_geometry_get_material_emissive_image (geo, (guint)index, c);
	top = MAX (c[0], MAX (c[1], c[2]));
	if (top > 0.0f)
	{
		for (k = 0; k < 3; k++)
			c[k] = powf (c[k] / top, 1.0f / 2.2f);
		lrg_material_set_emission_color (mat, c[0], c[1], c[2]);
		lrg_material_set_emission_strength (mat, powf (top, 1.0f / 2.2f));
		gltf_image (self, geo, mat, LRG_MATERIAL_SLOT_EMISSION, image);
	}
	mode = lrg_gltf_geometry_get_material_alpha_mode (geo, (guint)index, &f);
	if (mode == LRG_GLTF_ALPHA_MODE_MASK)
	{
		lrg_material_set_blend_mode (mat, LRG_MATERIAL_BLEND_CUTOUT);
		lrg_material_set_alpha_cutoff (mat, f);
	}
	else if (mode == LRG_GLTF_ALPHA_MODE_BLEND)
		lrg_material_set_blend_mode (mat, LRG_MATERIAL_BLEND_ALPHA);
	lrg_material_set_double_sided (mat, lrg_gltf_geometry_get_material_double_sided (geo, (guint)index));
	return mat;
}

/* The colour and textures of a loaded model's material. */
LrgMaterial *
_lrg_pt_model_material (LrgPathTracer *self,
                        gconstpointer  data,
                        gint           mesh)
{
	const Model *model = data;
	static const struct
	{
		gint            map;
		LrgMaterialSlot slot;
	} maps[] = {
		{ MATERIAL_MAP_ALBEDO, LRG_MATERIAL_SLOT_ALBEDO },
		{ MATERIAL_MAP_NORMAL, LRG_MATERIAL_SLOT_NORMAL }
	};
	LrgMaterial *mat = lrg_material_new ();
	gint         index = model->meshMaterial != NULL ? model->meshMaterial[mesh] : 0;
	const Material *raw;
	guint        i;

	if (index < 0 || index >= model->materialCount || model->materials == NULL
	    || model->materials[index].maps == NULL)
		return mat;
	raw = &model->materials[index];
	lrg_material_set_base_color (mat, (gfloat)raw->maps[MATERIAL_MAP_ALBEDO].color.r / 255.0f,
	                             (gfloat)raw->maps[MATERIAL_MAP_ALBEDO].color.g / 255.0f,
	                             (gfloat)raw->maps[MATERIAL_MAP_ALBEDO].color.b / 255.0f,
	                             (gfloat)raw->maps[MATERIAL_MAP_ALBEDO].color.a / 255.0f);
	for (i = 0; i < G_N_ELEMENTS (maps); i++)
	{
		const Texture2D *tex = &raw->maps[maps[i].map].texture;
		PtTexture       *t;

		/* a 1 x 1 texture is raylib's white default */
		if (tex->id == 0 || tex->width <= 1)
			continue;
		t = _lrg_path_tracer_load_raw (self, tex);
		if (t != NULL)
			_lrg_path_tracer_set_texture (self, mat, maps[i].slot, t);
		_lrg_pt_texture_unref (t);
	}
	return mat;
}

/* The file of an asset, or NULL. */
gchar *
_lrg_pt_find_file (LrgPathTracer   *self,
                   LrgAssetManager *manager,
                   const gchar     *asset)
{
	const gchar *dir = lrg_path_tracer_get_base_dir (self);

	if (asset == NULL || *asset == '\0')
		return NULL;
	if (manager != NULL)
	{
		gchar *path = lrg_asset_manager_resolve_reference (manager, asset);

		if (path != NULL)
			return path;
	}
	if (dir != NULL && !g_path_is_absolute (asset))
	{
		g_autofree gchar *path = g_build_filename (dir, asset, NULL);

		if (g_file_test (path, G_FILE_TEST_IS_REGULAR))
			return g_steal_pointer (&path);
	}
	return g_file_test (asset, G_FILE_TEST_IS_REGULAR) ? g_strdup (asset) : NULL;
}

static gboolean
is_gltf (const gchar *path)
{
	g_autofree gchar *low = g_ascii_strdown (path, -1);

	return g_str_has_suffix (low, ".gltf") || g_str_has_suffix (low, ".glb");
}

static gboolean
is_obj (const gchar *path)
{
	g_autofree gchar *low = g_ascii_strdown (path, -1);

	return g_str_has_suffix (low, ".obj");
}

/* What a kept mesh of a file is called, and the state the file is in. */
static gchar *
file_name (const gchar  *file,
           gint          only,
           gchar       **stamp)
{
	GStatBuf st;

	if (g_stat (file, &st) != 0)
		memset (&st, 0, sizeof st);
	*stamp = g_strdup_printf ("%" G_GINT64_FORMAT ":%" G_GINT64_FORMAT, (gint64)st.st_mtime, (gint64)st.st_size);
	return g_strdup_printf ("file:%d:%s", only, file);
}

/* The material of a component's own values, with its switches. */
static LrgMaterial *
scalar_material (LrgMeshRendererComponent *mr,
                 GObject                  *effective)
{
	LrgMaterial *mat = LRG_IS_MATERIAL3D (effective) ? lrg_material3d_to_material (LRG_MATERIAL3D (effective))
	                                                 : lrg_material_new ();
	gboolean     unlit = FALSE;
	gboolean     two_sided = FALSE;

	g_object_get (mr, "unlit", &unlit, "double-sided", &two_sided, NULL);
	if (unlit)
		lrg_material_set_shading_model (mat, LRG_SHADING_MODEL_UNLIT);
	if (two_sided)
		lrg_material_set_double_sided (mat, TRUE);
	return mat;
}

/*
 * The mesh of a component: from @shared when another one showed the same,
 * else new.  @own_materials is set when the mesh brings its materials and
 * the component's colour only tints them.
 */
static guint
component_mesh (LrgPathTracer            *self,
                LrgMeshRendererComponent *mr,
                GHashTable               *shared,
                gboolean                 *own_materials)
{
	const LrgMeshData         *data = lrg_mesh_renderer_component_get_mesh_data (mr);
	GrlModel                  *grl = lrg_mesh_renderer_component_get_model (mr);
	GObject                   *material = lrg_mesh_renderer_component_get_material (mr);
	g_autofree gchar          *file = _lrg_pt_find_file (self, lrg_mesh_renderer_component_get_asset_manager (mr),
	                                                             lrg_mesh_renderer_component_get_mesh_asset (mr));
	g_autoptr(LrgMeshData)     mesh = NULL;
	LrgGltfGeometry           *geo = NULL;
	const Model               *model = NULL;
	g_autofree gchar          *key = NULL;
	gboolean                   custom = FALSE;
	gint                       only = -1;
	g_autofree gchar          *name = NULL;
	g_autofree gchar          *stamp = NULL;
	gboolean                   from_file = FALSE;
	guint                      id = LRG_PATH_TRACER_INVALID_ID;
	guint                      n;
	guint                      i;

	*own_materials = FALSE;
	g_object_get (mr, "mesh-index", &only, NULL);

	/* 1. name what it shows, to share it */
	if (data != NULL)
	{
		/* its slots only matter with materials of their own, see below */
		key = _lrg_path_tracer_numbered_key (self, _lrg_mesh_renderer_component_get_mesh_data_serial (mr), data);
	}
	else if (file != NULL && is_gltf (file))
	{
		/* covered with the component's material it is read without its own */
		*own_materials = material == NULL;
		key = g_strdup_printf ("file:%d:%d:%s", only, *own_materials, file);
	}
	else if (file != NULL && is_obj (file))
	{
		/* drawn in the component's colour: its .mtl file is not read */
		key = g_strdup_printf ("obj:%d:%s", only, file);
		if (!g_hash_table_contains (shared, key))
		{
			g_autoptr(GError) error = NULL;

			mesh = lrg_mesh_data_new_from_obj (file, &error);
			if (mesh == NULL)
			{
				g_warning ("LrgPathTracer: %s", error->message);
				return LRG_PATH_TRACER_INVALID_ID;
			}
		}
	}
	else if (grl != NULL && grl_model_get_handle (grl) != NULL)
	{
		model = (const Model *)grl_model_get_handle (grl);
		*own_materials = material == NULL;
		key = g_strdup_printf ("model:%d:%d:%p", only, *own_materials, (gconstpointer)grl);
	}
	else if (lrg_mesh_renderer_component_get_mesh_asset (mr) != NULL)
		return LRG_PATH_TRACER_INVALID_ID;
	else
	{
		LrgPrimitiveType prim = lrg_mesh_renderer_component_get_primitive (mr);
		gfloat           params[4];

		_lrg_trace_primitive_params (mr, prim, params);
		key = g_strdup_printf ("shape:%d:%.9g:%.9g:%.9g", (gint)prim, (gdouble)params[0], (gdouble)params[1],
		                       (gdouble)params[2]);
		if (!g_hash_table_contains (shared, key))
		{
			if (prim == LRG_PRIMITIVE_UV_SPHERE || prim == LRG_PRIMITIVE_ICO_SPHERE)
				mesh = sphere_mesh (params[0]);
			else
			{
				g_autoptr(LrgUvMesh) uv = lrg_uv_mesh_new_primitive (prim, params);

				mesh = uv != NULL ? lrg_mesh_data_new_from_uv_mesh (uv) : NULL;
			}
			if (mesh == NULL)
				return LRG_PATH_TRACER_INVALID_ID;
		}
	}

	/* 2. materials of single meshes make it a mesh of its own */
	custom = lrg_mesh_renderer_component_get_n_submesh_materials (mr) > 0;
	for (i = 0; i < 64u && !custom; i++)
		custom = lrg_mesh_renderer_component_get_slot_material (mr, i) != NULL;
	if (!custom && key != NULL && g_hash_table_contains (shared, key))
		return GPOINTER_TO_UINT (g_hash_table_lookup (shared, key));

	if (!custom && file != NULL && is_gltf (file) && data == NULL)
	{
		name = file_name (file, only, &stamp);
		if (*own_materials)
			id = _lrg_path_tracer_recall_mesh (self, name, stamp);
		if (id != LRG_PATH_TRACER_INVALID_ID)
		{
			g_hash_table_insert (shared, g_steal_pointer (&key), GUINT_TO_POINTER (id));
			return id;
		}
	}
	else if (data != NULL)
	{
		/* a mesh made in code, kept as a shape without materials; with
		 * materials of single parts each part has its slot */
		name = custom ? g_strdup_printf ("parts:%" G_GUINT64_FORMAT, _lrg_mesh_renderer_component_get_mesh_data_serial (mr))
		       : g_strdup (key);
		id = _lrg_path_tracer_recall_mesh (self, name, "");
		if (id != LRG_PATH_TRACER_INVALID_ID && !custom)
		{
			g_hash_table_insert (shared, g_steal_pointer (&key), GUINT_TO_POINTER (id));
			return id;
		}
	}

	from_file = *own_materials;

	/* 3. geometry of files and models */
	if (data != NULL)
		mesh = id == LRG_PATH_TRACER_INVALID_ID ? lrg_mesh_data_copy (data) : NULL;
	else if (mesh == NULL && file != NULL && is_gltf (file))
	{
		geo = open_gltf (self, file);
		if (geo == NULL)
			return LRG_PATH_TRACER_INVALID_ID;
		mesh = gltf_mesh (geo, only);
	}
	else if (mesh == NULL && model != NULL)
	{
		g_autoptr(GError) error = NULL;

		mesh = lrg_mesh_data_new_from_model (grl, &error);
		if (mesh == NULL)
		{
			g_warning ("LrgPathTracer: %s", error->message);
			return LRG_PATH_TRACER_INVALID_ID;
		}
	}
	if (mesh == NULL && id == LRG_PATH_TRACER_INVALID_ID)
		return LRG_PATH_TRACER_INVALID_ID;

	n = lrg_mesh_data_get_n_submeshes (mesh != NULL ? mesh : data);
	if (only >= 0 && data == NULL && (guint)only < n)
	{
		LrgMeshData *part = lrg_mesh_data_extract_submesh (mesh, (guint)only);

		lrg_mesh_data_free (mesh);
		mesh = part;
	}

	/* 4. every submesh in a slot of its own, then its material */
	if (n > 0 && only < 0 && (custom || *own_materials))
	{
		g_autofree guint *slots = g_new0 (guint, n);

		for (i = 0; i < n; i++)
		{
			const gchar      *part = NULL;
			g_autofree gchar *kept = NULL;

			lrg_mesh_data_get_submesh (mesh != NULL ? mesh : data, i, &part, &slots[i], NULL, NULL);
			if (mesh == NULL)
				continue;
			kept = g_strdup (part);
			lrg_mesh_data_set_submesh (mesh, i, kept, i);
		}
		if (mesh != NULL)
		{
			id = lrg_path_tracer_add_mesh (self, mesh);
			if (id == LRG_PATH_TRACER_INVALID_ID)
				return id;
			if (data != NULL)
				_lrg_path_tracer_name_mesh (self, id, name, "", PT_KEEP_LONG);
		}
		{
			GObject               *whole = lrg_mesh_renderer_component_get_effective_material (mr);
			g_autoptr(LrgMaterial) plain = NULL;
			g_autoptr(GPtrArray)   mine = g_ptr_array_new_with_free_func (g_object_unref);
			g_autofree LrgMaterial **by_part = g_new0 (LrgMaterial *, n);

			if (!LRG_IS_MATERIAL (whole) && !*own_materials)
				plain = scalar_material (mr, whole);
			for (i = 0; i < n; i++)
			{
				LrgMaterial           *m = lrg_mesh_renderer_component_get_submesh_material (mr, i);

				if (m == NULL)
				{
					/* the slots of a loaded model are its material numbers */
					guint slot = geo != NULL ? (guint)MAX (lrg_gltf_geometry_get_primitive_material (geo, i) + 1, 0)
					                         : slots[i];

					m = lrg_mesh_renderer_component_get_slot_material (mr, slot);
				}
				if (m == NULL && *own_materials)
				{
					guint j;

					/* primitives of one material share it */
					for (j = 0; geo != NULL && j < i && m == NULL; j++)
					{
						if (lrg_gltf_geometry_get_primitive_material (geo, j)
						    == lrg_gltf_geometry_get_primitive_material (geo, i))
							m = by_part[j];
					}
					if (m == NULL)
					{
						if (geo != NULL)
							m = gltf_material (self, geo, lrg_gltf_geometry_get_primitive_material (geo, i));
						else
							m = _lrg_pt_model_material (self, model, (gint)i);
						g_ptr_array_add (mine, m);
					}
					by_part[i] = m;
				}
				lrg_path_tracer_set_mesh_material (self, id, i, m != NULL ? G_OBJECT (m)
				                                   : LRG_IS_MATERIAL (whole) ? whole : G_OBJECT (plain));
			}
		}
		/* the instance must not cover these with one material */
		*own_materials = TRUE;
	}
	else
	{
		/* a kept one that was named for its parts is the same shape */
		if (mesh != NULL)
			id = lrg_path_tracer_add_mesh (self, mesh);
		if (id == LRG_PATH_TRACER_INVALID_ID)
			return id;
		if (data != NULL)
			_lrg_path_tracer_name_mesh (self, id, name, "", PT_KEEP_LONG);
		if (*own_materials)
		{
			g_autoptr(LrgMaterial) made = NULL;
			gint                   at = MAX (only, 0);

			if (geo != NULL)
				made = gltf_material (self, geo, lrg_gltf_geometry_get_primitive_material (geo, (guint)at));
			else
				made = _lrg_pt_model_material (self, model, at);
			lrg_path_tracer_set_mesh_material (self, id, 0, G_OBJECT (made));
		}
	}
	if (from_file && name != NULL)
		_lrg_path_tracer_name_mesh (self, id, name, stamp, PT_KEEP_LONG);
	if (!custom && key != NULL)
	{
		if (model != NULL)
			_lrg_path_tracer_hold (self, key, grl);
		g_hash_table_insert (shared, g_steal_pointer (&key), GUINT_TO_POINTER (id));
	}
	return id;
}

/* Every part of @mesh in a slot of its own, with its material from the file
 * or the loaded model. */
static guint
add_parts (LrgPathTracer   *self,
           LrgMeshData     *mesh,
           LrgGltfGeometry *geo,
           const Model     *model,
           gint             only)
{
	g_autoptr(GPtrArray) made = g_ptr_array_new_with_free_func (g_object_unref);
	guint                n = lrg_mesh_data_get_n_submeshes (mesh);
	guint                id;
	guint                i;
	guint                j;

	for (i = 0; i < n; i++)
	{
		const gchar      *name = NULL;
		g_autofree gchar *kept = NULL;

		lrg_mesh_data_get_submesh (mesh, i, &name, NULL, NULL, NULL);
		kept = g_strdup (name);
		lrg_mesh_data_set_submesh (mesh, i, kept, i);
	}
	id = lrg_path_tracer_add_mesh (self, mesh);
	if (id == LRG_PATH_TRACER_INVALID_ID)
		return id;
	for (i = 0; i < MAX (n, 1u); i++)
	{
		gint         part = only >= 0 ? only : (gint)i;
		LrgMaterial *m = NULL;

		/* primitives of one material share it */
		for (j = 0; geo != NULL && only < 0 && j < i && m == NULL; j++)
			if (lrg_gltf_geometry_get_primitive_material (geo, j) == lrg_gltf_geometry_get_primitive_material (geo, i))
				m = g_object_ref (g_ptr_array_index (made, j));
		if (m == NULL)
			m = geo != NULL ? gltf_material (self, geo, lrg_gltf_geometry_get_primitive_material (geo, (guint)part))
			    : _lrg_pt_model_material (self, model, part);
		g_ptr_array_add (made, m);
		lrg_path_tracer_set_mesh_material (self, id, i, G_OBJECT (m));
	}
	return id;
}

/* One part of @mesh, which is freed, or all of it. */
static LrgMeshData *
take_part (LrgMeshData *mesh,
           gint         only)
{
	LrgMeshData *part;

	if (only < 0)
		return mesh;
	part = (guint)only < lrg_mesh_data_get_n_submeshes (mesh) ? lrg_mesh_data_extract_submesh (mesh, (guint)only) : NULL;
	lrg_mesh_data_free (mesh);
	return part;
}

guint
_lrg_pt_model_mesh (PtReader *r,
                    GrlModel *model,
                    gint      only)
{
	g_autofree gchar       *key = g_strdup_printf ("own:%d:%p", only, (gconstpointer)model);
	g_autoptr(LrgMeshData)  mesh = NULL;
	const Model            *raw = model != NULL ? (const Model *)grl_model_get_handle (model) : NULL;
	gpointer                known;
	guint                   id;

	if (raw == NULL)
		return LRG_PATH_TRACER_INVALID_ID;
	if (g_hash_table_lookup_extended (r->shared, key, NULL, &known))
		return GPOINTER_TO_UINT (known);
	mesh = lrg_mesh_data_new_from_model (model, NULL);
	if (mesh != NULL)
		mesh = take_part (g_steal_pointer (&mesh), only);
	id = mesh != NULL ? add_parts (r->tracer, mesh, NULL, raw, only) : LRG_PATH_TRACER_INVALID_ID;
	_lrg_path_tracer_hold (r->tracer, key, model);
	g_hash_table_insert (r->shared, g_steal_pointer (&key), GUINT_TO_POINTER (id));
	return id;
}

guint
_lrg_pt_file_mesh (PtReader    *r,
                   const gchar *file,
                   gint         only)
{
	g_autofree gchar           *key = NULL;
	g_autofree gchar           *name = NULL;
	g_autofree gchar           *stamp = NULL;
	g_autoptr(LrgMeshData)      mesh = NULL;
	LrgGltfGeometry            *geo = NULL;
	g_autoptr(GError)           error = NULL;
	gpointer                    known;
	guint                       id = LRG_PATH_TRACER_INVALID_ID;

	key = g_strdup_printf ("own:%d:%s", only, file);
	if (g_hash_table_lookup_extended (r->shared, key, NULL, &known))
		return GPOINTER_TO_UINT (known);
	name = file_name (file, only, &stamp);
	id = _lrg_path_tracer_recall_mesh (r->tracer, name, stamp);
	if (id == LRG_PATH_TRACER_INVALID_ID)
	{
		if (is_gltf (file))
		{
			geo = open_gltf (r->tracer, file);
			mesh = geo != NULL ? gltf_mesh (geo, only) : NULL;
		}
		else if (is_obj (file))
			mesh = lrg_mesh_data_new_from_obj (file, &error);
		if (error != NULL)
			g_warning ("LrgPathTracer: %s: %s", file, error->message);
		if (mesh != NULL)
			mesh = take_part (g_steal_pointer (&mesh), only);
		if (mesh != NULL && geo != NULL)
			id = add_parts (r->tracer, mesh, geo, NULL, only);
		else if (mesh != NULL)
			id = lrg_path_tracer_add_mesh (r->tracer, mesh);
		if (id != LRG_PATH_TRACER_INVALID_ID)
			_lrg_path_tracer_name_mesh (r->tracer, id, name, stamp, PT_KEEP_LONG);
	}
	g_hash_table_insert (r->shared, g_steal_pointer (&key), GUINT_TO_POINTER (id));
	return id;
}

gboolean
_lrg_pt_is_shown (LrgComponent *component)
{
	LrgEntity3D *entity = lrg_component_get_entity (component);

	return entity != NULL && lrg_entity3d_is_active_in_hierarchy (entity)
	       && lrg_entity3d_is_visible_in_hierarchy (entity) && lrg_component_get_enabled (component);
}

/* The coats of the world, layer by layer, each strand its own geometry. */
static guint
add_grooms (LrgPathTracer *self,
            LrgWorld3D    *world)
{
	g_autoptr(GPtrArray) comps = lrg_world3d_get_components_of_type (world, LRG_TYPE_GROOM_COMPONENT);
	guint                added = 0;
	guint                i;
	guint                k;

	for (i = 0; i < comps->len; i++)
	{
		LrgGroomComponent *groom = g_ptr_array_index (comps, i);
		LrgGroomCoat      *coat = lrg_groom_component_get_coat (groom);
		LrgEntity3D       *entity;
		gfloat             matrix[16];
		gboolean           shadows = TRUE;
		gint               layer = -1;

		if (!_lrg_pt_is_shown (LRG_COMPONENT (groom)) || coat == NULL)
			continue;
		entity = lrg_component_get_entity (LRG_COMPONENT (groom));
		lrg_entity3d_get_world_matrix (entity, matrix);
		g_object_get (groom, "cast-shadows", &shadows, "layer", &layer, NULL);
		for (k = 0; k < lrg_groom_coat_get_n_layers (coat); k++)
		{
			g_autoptr(LrgMaterial) material = NULL;
			guint64                serial = _lrg_groom_component_get_layer_serial (groom, k);
			g_autofree gchar      *name = g_strdup_printf ("coat:%" G_GUINT64_FORMAT ":%u", serial, k);
			guint                  id = LRG_PATH_TRACER_INVALID_ID;

			/* a coat at rest is the one of the picture before */
			if (serial != 0)
				id = _lrg_path_tracer_recall_mesh (self, name, "");
			if (id != LRG_PATH_TRACER_INVALID_ID)
				material = _lrg_groom_component_get_layer_material (groom, k, LRG_GROOM_DETAIL_FULL);
			else
			{
				g_autoptr(LrgMeshData) mesh = _lrg_groom_component_build_layer (groom, k, LRG_GROOM_DETAIL_FULL, &material);

				id = lrg_path_tracer_add_mesh (self, mesh);
				if (serial != 0 && id != LRG_PATH_TRACER_INVALID_ID)
					_lrg_path_tracer_name_mesh (self, id, name, "", PT_KEEP_LONG);
			}
			if (id == LRG_PATH_TRACER_INVALID_ID)
				continue;
			id = lrg_path_tracer_add_instance (self, id, G_OBJECT (material), matrix, NULL);
			if (id == LRG_PATH_TRACER_INVALID_ID)
				continue;
			if (!shadows)
				lrg_path_tracer_set_instance_visibility (self, id,
					LRG_PATH_TRACER_VISIBLE_CAMERA | LRG_PATH_TRACER_VISIBLE_INDIRECT);
			_lrg_path_tracer_tag_instance (self, id, LRG_COMPONENT (groom),
			                               layer >= 0 ? (guint)layer : lrg_entity3d_get_layer (entity));
			added++;
		}
	}
	return added;
}

guint
lrg_path_tracer_add_world (LrgPathTracer *self,
                           LrgWorld3D    *world)
{
	g_autoptr(GHashTable) shared = NULL;
	g_autoptr(GPtrArray)  comps = NULL;
	g_autoptr(GPtrArray)  lights = NULL;
	PtReader              reader;
	guint                 added = 0;
	guint                 i;

	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), 0);
	g_return_val_if_fail (LRG_IS_WORLD3D (world), 0);

	_lrg_path_tracer_forget_read (self);
	/* the camera first: sprites turn to it */
	if (!_lrg_path_tracer_has_view (self) && lrg_world3d_get_active_camera (world) != NULL
	    && LRG_IS_CAMERA3D (lrg_world3d_get_active_camera (world)))
	{
		LrgCamera3D   *camera = LRG_CAMERA3D (lrg_world3d_get_active_camera (world));
		LrgCameraShot  shot;
		guint          width = 0;
		guint          height = 0;

		g_object_get (lrg_path_tracer_get_settings (self), "width", &width, "height", &height, NULL);
		lrg_camera_shot_init_from_camera (&shot, camera, (gint)width, (gint)height, 0.0f);
		if (shot.f_number > 0.0f || shot.shutter_angle > 0.0f)
			_lrg_path_tracer_borrow_shot (self, &shot);
		else
			lrg_path_tracer_set_camera (self, camera, NULL);
	}
	shared = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	comps = lrg_world3d_get_components_of_type (world, LRG_TYPE_MESH_RENDERER_COMPONENT);
	for (i = 0; i < comps->len; i++)
	{
		LrgMeshRendererComponent *mr = g_ptr_array_index (comps, i);
		LrgEntity3D              *entity;
		GObject                  *effective;
		g_autoptr(LrgMaterial)    plain = NULL;
		gboolean                  own = FALSE;
		gfloat                    matrix[16];
		gint                      layer;
		guint                     mesh;
		guint                     id;

		if (!_lrg_pt_is_shown (LRG_COMPONENT (mr)))
			continue;
		entity = lrg_component_get_entity (LRG_COMPONENT (mr));
		mesh = component_mesh (self, mr, shared, &own);
		if (mesh == LRG_PATH_TRACER_INVALID_ID)
		{
			_lrg_path_tracer_leave_out (self, G_OBJECT_TYPE_NAME (mr), "no geometry in CPU memory or in a file");
			if (lrg_mesh_renderer_component_get_mesh_asset (mr) != NULL)
				g_warning ("LrgPathTracer: no geometry for %s",
				           lrg_mesh_renderer_component_get_mesh_asset (mr));
			continue;
		}
		effective = lrg_mesh_renderer_component_get_effective_material (mr);
		if (!own && !LRG_IS_MATERIAL (effective))
		{
			plain = scalar_material (mr, effective);
			effective = G_OBJECT (plain);
		}
		lrg_entity3d_get_world_matrix (entity, matrix);
		id = lrg_path_tracer_add_instance (self, mesh, own ? NULL : effective, matrix, NULL);
		if (id == LRG_PATH_TRACER_INVALID_ID)
			continue;
		/* the component's colour tints the materials of a file */
		if (own && lrg_mesh_renderer_component_get_mesh_data (mr) == NULL
		    && lrg_mesh_renderer_component_get_material (mr) == NULL)
		{
			gfloat c[4];

			lrg_mesh_renderer_component_get_color (mr, c);
			lrg_path_tracer_set_instance_color (self, id, to_linear (c[0]), to_linear (c[1]), to_linear (c[2]));
		}
		if (!lrg_mesh_renderer_component_get_cast_shadows (mr))
			lrg_path_tracer_set_instance_visibility (self, id,
				LRG_PATH_TRACER_VISIBLE_CAMERA | LRG_PATH_TRACER_VISIBLE_INDIRECT);
		layer = lrg_mesh_renderer_component_get_layer (mr);
		_lrg_path_tracer_tag_instance (self, id, LRG_COMPONENT (mr),
		                               layer >= 0 ? (guint)layer : lrg_entity3d_get_layer (entity));
		added++;
	}

	added += add_grooms (self, world);

	lights = lrg_world3d_get_lights (world);
	for (i = 0; i < lights->len; i++)
	{
		const LrgLight3DDesc *d = g_ptr_array_index (lights, i);
		gfloat                radius = -1.0f;

		if (d->source != NULL && G_IS_OBJECT (d->source))
		{
			GParamSpec *ps = g_object_class_find_property (G_OBJECT_GET_CLASS (d->source), "source-radius");

			if (ps != NULL && ps->value_type == G_TYPE_FLOAT)
				g_object_get (d->source, "source-radius", &radius, NULL);
		}
		lrg_path_tracer_add_light (self, d, radius);
	}

	if (lrg_world3d_get_environment (world) != NULL)
	{
		lrg_path_tracer_set_environment (self, lrg_world3d_get_environment (world));
		lrg_path_tracer_set_atmosphere (self, lrg_world3d_get_environment (world));
	}
	/* where LrgAirFlowComponent leaves it */
	if (g_object_get_data (G_OBJECT (world), "lrg-air-smoke") != NULL)
		lrg_path_tracer_set_smoke (self, g_object_get_data (G_OBJECT (world), "lrg-air-smoke"));
	{
		FlameLevel          *fires = _lrg_flame_level_of (world, FALSE);
		g_autoptr(GPtrArray) flames = g_ptr_array_new ();
		guint                k;

		if (fires != NULL)
			_lrg_flame_level_list (fires, flames);
		for (k = 0; k < flames->len; k++)
			lrg_path_tracer_add_flame (self, g_ptr_array_index (flames, k));
	}
	{
		g_autoptr(GPtrArray) wet = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_PARTICLES_COMPONENT);
		guint                k;

		for (k = 0; k < wet->len; k++)
		{
			LrgLiquidParticles *p = lrg_liquid_particles_component_get_particles (g_ptr_array_index (wet, k));

			if (p != NULL && lrg_component_get_enabled (g_ptr_array_index (wet, k)))
				lrg_path_tracer_add_liquid (self, p);
		}
	}
	reader.tracer = self;
	reader.world = world;
	reader.shared = shared;
	_lrg_path_tracer_get_axes (self, reader.eye, reader.forward, reader.right, reader.up);
	added += _lrg_pt_add_content (&reader);
	_lrg_path_tracer_forget_read (self);
	return added;
}

guint
lrg_path_tracer_set_world_end (LrgPathTracer *self,
                               LrgWorld3D    *world)
{
	g_autoptr(GPtrArray)  comps = NULL;
	g_autoptr(GPtrArray)  grooms = NULL;
	g_autoptr(GHashTable) alive = NULL;
	guint                 moved = 0;
	guint                 i;

	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), 0);
	g_return_val_if_fail (LRG_IS_WORLD3D (world), 0);

	/* components may have left the world by now */
	comps = lrg_world3d_get_components_of_type (world, LRG_TYPE_MESH_RENDERER_COMPONENT);
	alive = g_hash_table_new (NULL, NULL);
	for (i = 0; i < comps->len; i++)
		g_hash_table_add (alive, g_ptr_array_index (comps, i));
	grooms = lrg_world3d_get_components_of_type (world, LRG_TYPE_GROOM_COMPONENT);
	for (i = 0; i < grooms->len; i++)
		g_hash_table_add (alive, g_ptr_array_index (grooms, i));
	/* the shapes first; the loop below moves the instances of the rest */
	moved = _lrg_pt_end_content (self, world);
	for (i = 0; i < lrg_path_tracer_get_n_instances (self); i++)
	{
		g_autoptr(LrgComponent) tag = _lrg_path_tracer_get_tag (self, i);
		LrgEntity3D            *entity;
		gfloat                  matrix[16];

		if (tag == NULL || !g_hash_table_contains (alive, tag))
			continue;
		entity = lrg_component_get_entity (tag);
		if (entity == NULL)
			continue;
		lrg_entity3d_get_world_matrix (entity, matrix);
		if (_lrg_path_tracer_end_instance (self, i, matrix))
			moved++;
	}
	return moved;
}
