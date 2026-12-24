/* lrg-path-tracer-content.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPathTracer: what a world contains besides plain meshes.  Every kind of
 * component is read through the call that also feeds its real-time drawing
 * (the chunk builder of the terrain, the quads of the particle renderers,
 * the palette of a skeleton), so both pictures show the same moment.
 *
 *   terrain      one mesh a chunk without skirts, the painted layers baked
 *   foliage      one mesh a layer and an instance a plant; grass blades of a
 *                layer are one mesh
 *   characters   skinned here, with the end of the frame for motion blur
 *   LOD          the finest level, or the one that is forced
 *   sprites      quads turned to the camera; particles are layers the ray
 *                goes through (PtSpriteMode)
 *   cloth, bent and broken things, voxels, tile maps
 *   decals       boxes that paint what lies in them
 *   water        flat bodies are LrgPathTracerWater, rivers and lakes with an
 *                outline are meshes of clear water
 *   the rest     components of the game: their render items
 *
 * What has no geometry here is reported (_lrg_path_tracer_leave_out()).
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-path-tracer-private.h"
#include "../destruction/lrg-deformable-mesh.h"
#include "../destruction/lrg-destructible.h"
#include "../destruction/lrg-destructible-mesh.h"
#include "../graphics/lrg-billboard-batch.h"
#include "../graphics/lrg-decal.h"
#include "../graphics/lrg-hash-noise-private.h"
#include "../graphics/lrg-lod-group.h"
#include "../graphics/lrg-skinned-mesh-private.h"
#include "../graphics/lrg-terrain-asset-private.h"
#include "../graphics/lrg-tree-mesh.h"
#include "../graphics/lrg-water-body.h"
#include "../graphics/lrg-water-body-private.h"
#include "../groom/lrg-groom-component.h"
#include "../particles/lrg-particle-asset.h"
#include "../particles/lrg-particle-billboard-renderer.h"
#include "../particles/lrg-particle-mesh-renderer.h"
#include "../particles/lrg-particle-ribbon-renderer.h"
#include "../physics/lrg-cloth.h"
#include "../physics/lrg-fracture.h"
#include "../scene/lrg-material3d.h"
#include "../tilemap/lrg-tilemap.h"
#include "../tilemap/lrg-tileset.h"
#include "../voxel/lrg-voxel-block-registry.h"
#include "../voxel/lrg-voxel-components.h"
#include "../voxel/lrg-voxel-mesh-data.h"
#include "../voxel/lrg-voxel-mesher.h"
#include "../landscape/lrg-landscape-private.h"
#include "../voxel/lrg-voxel-model.h"
#include "../voxel/lrg-voxel-private.h"
#include "../voxel/lrg-voxel-renderer.h"
#include "../voxel/lrg-voxel-world.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/components/lrg-billboard-component.h"
#include "../world3d/components/lrg-cloth-component.h"
#include "../world3d/components/lrg-decal-component.h"
#include "../world3d/components/lrg-deformable-component.h"
#include "../world3d/components/lrg-destructible-component.h"
#include "../world3d/components/lrg-destructible-mesh-component.h"
#include "../world3d/components/lrg-foliage-component.h"
#include "../world3d/components/lrg-lod-component.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-particle-component.h"
#include "../world3d/components/lrg-skinned-model-component.h"
#include "../world3d/components/lrg-terrain-component.h"
#include "../world3d/components/lrg-tilemap-component.h"
#include "../world3d/components/lrg-water-component.h"

#include <raylib.h>
#include "../graphics/lrg-gpu-thread-private.h"

/* Blades of one grass layer and particles of one emitter, at most. */
#define GRASS_MAX      (400000u)
#define STREAM_MAX     (500000u)   /* cells of a river's surface */

/* ==========================================================================
 * Helpers
 * ========================================================================== */

/* Whether light meets it, as visibility flags. */
static LrgPathTracerVisibility
visible (gboolean shadows)
{
	return shadows ? LRG_PATH_TRACER_VISIBLE_ALL : LRG_PATH_TRACER_VISIBLE_CAMERA | LRG_PATH_TRACER_VISIBLE_INDIRECT;
}

/* A component's own layer, else its entity's. */
static guint
layer_of (LrgComponent *component)
{
	gint layer = -1;

	if (g_object_class_find_property (G_OBJECT_GET_CLASS (component), "layer") != NULL)
		g_object_get (component, "layer", &layer, NULL);
	return layer >= 0 ? (guint)layer : lrg_entity3d_get_layer (lrg_component_get_entity (component));
}

static gboolean
casts (LrgComponent *component)
{
	gboolean shadows = TRUE;

	if (g_object_class_find_property (G_OBJECT_GET_CLASS (component), "cast-shadows") != NULL)
		g_object_get (component, "cast-shadows", &shadows, NULL);
	return shadows;
}

static void
matrix_of (LrgComponent *component,
           gfloat       *out)
{
	lrg_entity3d_get_world_matrix (lrg_component_get_entity (component), out);
}

/* Places a mesh for @component; returns how many instances that made. */
static guint
place (PtReader     *r,
       guint         mesh,
       LrgMaterial  *material,
       const gfloat *matrix,
       LrgComponent *component,
       guint         part,
       guint         layer,
       gboolean      shadows)
{
	guint id;

	if (mesh == LRG_PATH_TRACER_INVALID_ID)
		return 0;
	id = lrg_path_tracer_add_instance (r->tracer, mesh, (GObject *)material, matrix, NULL);
	if (id == LRG_PATH_TRACER_INVALID_ID)
		return 0;
	lrg_path_tracer_set_instance_visibility (r->tracer, id, visible (shadows));
	_lrg_path_tracer_tag_instance (r->tracer, id, component, layer);
	_lrg_path_tracer_set_part (r->tracer, id, part);
	return 1;
}

static void
tint_last (PtReader     *r,
           const gfloat *display)
{
	guint n = lrg_path_tracer_get_n_instances (r->tracer);

	if (n > 0)
		lrg_path_tracer_set_instance_color (r->tracer, n - 1u, to_linear (display[0]), to_linear (display[1]),
		                                    to_linear (display[2]));
}

/* Some components load their files when they are first drawn.  One that has
 * not been, in a world that was just made, does it now; without a window
 * nothing can be loaded. */
static void
settle (PtReader     *r,
        LrgComponent *component)
{
	LrgComponentClass *klass = LRG_COMPONENT_GET_CLASS (component);
	LrgRenderList     *list;

	if (!IsWindowReady () || klass->collect_render == NULL)
		return;
	list = lrg_render_list_new ();
	lrg_render_list_set_view (list, r->eye, LRG_RENDER_LAYERS_MASK_ALL, NULL);
	klass->collect_render (component, list);
	lrg_render_list_unref (list);
}

static GPtrArray *
components (PtReader *r,
            GType     type)
{
	return lrg_world3d_get_components_of_type (r->world, type);
}

/* A matt material of a display colour. */
static LrgMaterial *
plain (const gfloat *rgba)
{
	LrgMaterial *m = lrg_material_new ();

	lrg_material_set_base_color (m, rgba[0], rgba[1], rgba[2], rgba[3]);
	if (rgba[3] < 1.0f)
		lrg_material_set_blend_mode (m, LRG_MATERIAL_BLEND_ALPHA);
	return m;
}

/* Vertex colours from display bytes. */
static void
colors_from_bytes (LrgMeshData  *mesh,
                   const guint8 *rgba,
                   guint         n)
{
	gfloat *out = lrg_mesh_data_edit_colors (mesh);
	guint   i;
	gint    k;

	for (i = 0; i < n; i++)
	{
		gfloat c[4];

		for (k = 0; k < 4; k++)
			c[k] = (gfloat)rgba[i * 4u + (guint)k] / 255.0f;
		lrg_mesh_data_color_from_srgb (c, out + i * 4u);
	}
}

/* The four corners of a quad, their texture coordinates and one colour. */
static void
add_quad (LrgMeshData  *mesh,
          const gfloat *xyz,
          const gfloat *uv,
          const gfloat *rgba)
{
	guint  first = 0;
	gfloat c[4];
	guint  i;

	if (rgba != NULL)
		lrg_mesh_data_color_from_srgb (rgba, c);
	for (i = 0; i < 4; i++)
	{
		guint v = lrg_mesh_data_add_vertex (mesh, xyz[i * 3u], xyz[i * 3u + 1u], xyz[i * 3u + 2u]);

		if (i == 0)
			first = v;
		lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV, v, uv + i * 2u);
		if (rgba != NULL)
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_COLOR, v, c);
	}
	lrg_mesh_data_add_triangle (mesh, first, first + 1u, first + 2u);
	lrg_mesh_data_add_triangle (mesh, first, first + 2u, first + 3u);
}

/* Gives @material the pixels of a texture of the window or of a file. */
static gboolean
dress (PtReader        *r,
       LrgMaterial     *material,
       LrgMaterialSlot  slot,
       GrlTexture      *texture,
       const gchar     *file)
{
	PtTexture *t = _lrg_path_tracer_load_texture (r->tracer, texture, file);

	if (t == NULL)
		return FALSE;
	_lrg_path_tracer_set_texture (r->tracer, material, slot, t);
	_lrg_pt_texture_unref (t);
	return TRUE;
}

/* The @file behind @path, or NULL when @texture is not what @manager loads
 * for it: the game gave the component a picture although it names a file. */
static const gchar *
file_shown (LrgAssetManager *manager,
            const gchar     *path,
            GrlTexture      *texture,
            const gchar     *file)
{
	if (texture == NULL || file == NULL || manager == NULL)
		return file;
	return lrg_asset_manager_is_cached (manager, path)
	       && lrg_asset_manager_load_texture (manager, path, NULL) == texture ? file : NULL;
}

/* ==========================================================================
 * Terrain
 * ========================================================================== */

/* The changes each chunk of a terrain has seen, so that kept ones are not
 * used after one. */
typedef struct
{
	guint  id;          /* an address may be used again, a number is not */
	guint  nx;
	guint  nz;
	guint  grids;       /* how often the grid had another size */
	guint *changes;
} TerrainMarks;

static void
terrain_marks_free (gpointer data)
{
	g_free (((TerrainMarks *)data)->changes);
	g_free (data);
}

static void
terrain_marks_fit (TerrainMarks    *marks,
                   LrgTerrainAsset *asset)
{
	guint nx = 0;
	guint nz = 0;

	lrg_terrain_asset_get_chunks (asset, &nx, &nz);
	if (marks->changes != NULL && nx == marks->nx && nz == marks->nz)
		return;
	g_free (marks->changes);
	marks->changes = g_new0 (guint, MAX ((gsize)nx * nz, 1u));
	marks->nx = nx;
	marks->nz = nz;
	marks->grids++;
}

static void
terrain_changed (LrgTerrainAsset    *asset,
                 LrgTerrainEditKind  kind,
                 guint               layer,
                 guint               x,
                 guint               z,
                 guint               width,
                 guint               height,
                 TerrainMarks       *marks)
{
	guint res = MAX (lrg_terrain_asset_get_resolution (asset), 1u);
	guint cx;
	guint cz;

	if (kind == LRG_TERRAIN_EDIT_FOLIAGE)
		return;
	terrain_marks_fit (marks, asset);
	/* a sample on the border belongs to both chunks, and a change of height
	 * bends the normals of its neighbours (LrgTerrainComponent) */
	for (cz = (z > 2u ? z - 2u : 0u) / res; cz < marks->nz && cz <= (z + height) / res; cz++)
		for (cx = (x > 2u ? x - 2u : 0u) / res; cx < marks->nx && cx <= (x + width) / res; cx++)
			marks->changes[(gsize)cz * marks->nx + cx]++;
}

static TerrainMarks *
terrain_marks (LrgTerrainAsset *asset)
{
	static guint  serial = 0;
	TerrainMarks *marks = g_object_get_data (G_OBJECT (asset), "lrg-path-tracer-marks");

	if (marks == NULL)
	{
		marks = g_new0 (TerrainMarks, 1);
		marks->id = ++serial;
		g_object_set_data_full (G_OBJECT (asset), "lrg-path-tracer-marks", marks, terrain_marks_free);
		g_signal_connect (asset, "region-changed", G_CALLBACK (terrain_changed), marks);
	}
	terrain_marks_fit (marks, asset);
	return marks;
}

/* What the whole terrain is painted with, which has no signal. */
static gchar *
terrain_paint (LrgTerrainAsset *asset)
{
	GString *s = g_string_new (NULL);
	guint    i;

	g_string_append_printf (s, "%u:%u:%.9g", lrg_terrain_asset_get_bake_resolution (asset),
	                        lrg_terrain_asset_get_resolution (asset), (gdouble)lrg_terrain_asset_get_chunk_size (asset));
	for (i = 0; i < lrg_terrain_asset_get_n_layers (asset); i++)
	{
		LrgTerrainLayer *layer = lrg_terrain_asset_get_layer (asset, i);
		const gchar     *texture = lrg_terrain_layer_get_texture (layer);
		gfloat           c[4];

		lrg_terrain_layer_get_color (layer, c);
		g_string_append_printf (s, ";%.9g,%.9g,%.9g,%.9g,%.9g,%d,%s", (gdouble)c[0], (gdouble)c[1], (gdouble)c[2],
		                        (gdouble)c[3], (gdouble)lrg_terrain_layer_get_tiling (layer),
		                        lrg_terrain_layer_has_pixels (layer), texture != NULL ? texture : "");
	}
	return g_string_free (s, FALSE);
}

/* A chunk at full detail in the painted colours. */
static guint
terrain_chunk (PtReader        *r,
               LrgTerrainAsset *asset,
               const gchar     *paint,
               guint            cx,
               guint            cz)
{
	const TerrainMarks     *marks = terrain_marks (asset);
	g_autofree gchar       *name = g_strdup_printf ("terrain:%u:%u:%u", marks->id, cx, cz);
	g_autofree gchar       *stamp = g_strdup_printf ("%u:%u:%s", marks->grids,
	                                                 marks->changes[(gsize)cz * marks->nx + cx], paint);
	guint                   id = _lrg_path_tracer_recall_mesh (r->tracer, name, stamp);
	guint                   res = lrg_terrain_asset_get_resolution (asset);
	guint                   n_grid = (res + 1u) * (res + 1u);
	guint                   size = lrg_terrain_asset_get_bake_resolution (asset);
	g_autoptr(LrgMeshData)  mesh = NULL;
	g_autoptr(LrgMaterial)  material = NULL;
	g_autoptr(GrlImage)     image = NULL;
	g_autofree guint8      *pixels = NULL;
	g_autofree guint32     *indices = NULL;
	TerrainChunkMesh        cm;
	guint                   n = 0;
	guint                   i;

	if (id != LRG_PATH_TRACER_INVALID_ID || !_lrg_terrain_asset_build_chunk (asset, cx, cz, 0, &cm))
		return id;
	/* without the skirts, which only hide the cracks between levels */
	n_grid = MIN (n_grid, cm.n_vertices);
	indices = g_new (guint32, MAX (cm.n_indices, 1u));
	for (i = 0; i + 2u < cm.n_indices; i += 3u)
	{
		if (cm.indices[i] >= n_grid || cm.indices[i + 1u] >= n_grid || cm.indices[i + 2u] >= n_grid)
			continue;
		indices[n++] = cm.indices[i];
		indices[n++] = cm.indices[i + 1u];
		indices[n++] = cm.indices[i + 2u];
	}
	if (n > 0)
	{
		mesh = lrg_mesh_data_new_from_triangles (cm.positions, (gsize)n_grid * 3u, indices, n, NULL);
		if (mesh != NULL)
		{
			lrg_mesh_data_set_normals (mesh, cm.normals, (gsize)n_grid * 3u);
			lrg_mesh_data_set_uvs (mesh, cm.texcoords, (gsize)n_grid * 2u);
		}
	}
	_lrg_terrain_chunk_mesh_clear (&cm);
	if (mesh == NULL)
		return LRG_PATH_TRACER_INVALID_ID;       /* all of it is a hole */
	id = lrg_path_tracer_add_mesh (r->tracer, mesh);
	if (id == LRG_PATH_TRACER_INVALID_ID)
		return id;
	material = lrg_material_new ();
	pixels = g_malloc ((gsize)size * size * 4u);
	if (lrg_terrain_asset_bake_chunk (asset, cx, cz, pixels))
	{
		image = grl_image_new_from_pixels ((gint)size, (gint)size, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
		if (image != NULL)
		{
			lrg_path_tracer_set_material_image (r->tracer, material, LRG_MATERIAL_SLOT_ALBEDO, image);
			_lrg_path_tracer_clamp_images (r->tracer, material);
		}
	}
	lrg_path_tracer_set_mesh_material (r->tracer, id, 0, G_OBJECT (material));
	_lrg_path_tracer_name_mesh (r->tracer, id, name, stamp, PT_KEEP_LONG);
	return id;
}

/* ==========================================================================
 * Foliage
 * ========================================================================== */

/* Two crossed cards standing on the origin (build_card_mesh()), or a grass
 * blade: the same with three rows and pointed.  Coordinates 0 .. 1. */
static LrgMeshData *
card_mesh (gfloat   width,
           gfloat   height,
           gboolean blade)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        rows = blade ? 3u : 2u;
	guint        q;
	guint        row;
	guint        side;

	lrg_mesh_data_set_smooth (mesh, FALSE);
	for (q = 0; q < 2; q++)
	{
		for (row = 0; row < rows; row++)
		{
			gfloat h = (gfloat)row / (gfloat)(rows - 1u);
			gfloat half = 0.5f * width * (blade ? 1.0f - 0.7f * h : 1.0f);

			for (side = 0; side < 2; side++)
			{
				gfloat x = side == 0 ? -half : half;
				gfloat uv[2];
				guint  v = lrg_mesh_data_add_vertex (mesh, q == 0 ? x : 0.0f, h * height, q == 0 ? 0.0f : x);

				uv[0] = (gfloat)side;
				uv[1] = 1.0f - h;
				lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV, v, uv);
				if (row > 0 && side == 1)
				{
					lrg_mesh_data_add_triangle (mesh, v - 3u, v - 2u, v);
					lrg_mesh_data_add_triangle (mesh, v - 3u, v, v - 1u);
				}
			}
		}
	}
	return mesh;
}

/* A leaf looks the same from both sides, whichever the light is on. */
static LrgMaterial *
leaf_material (const gfloat *rgba)
{
	LrgMaterial *m = lrg_material_new ();

	lrg_material_set_base_color (m, rgba[0], rgba[1], rgba[2], 1.0f);
	lrg_material_set_roughness (m, 0.8f);
	lrg_material_set_translucency (m, 0.5f);
	lrg_material_set_double_sided (m, TRUE);
	return m;
}

static LrgMeshData *
tree_mesh (LrgFoliageLayer *layer,
           const gchar     *shape,
           gfloat           height)
{
	g_autoptr(GEnumClass)  klass = g_type_class_ref (LRG_TYPE_TREE_SHAPE);
	g_autoptr(LrgTreeMesh) tree = NULL;
	GEnumValue            *ev = g_enum_get_value_by_nick (klass, shape);
	LrgMeshData           *mesh;
	const gfloat          *pos;
	const guint32         *idx;
	guint                  nv = 0;
	guint                  ni = 0;

	if (ev == NULL)
		return NULL;
	tree = lrg_tree_mesh_new ((LrgTreeShape)ev->value, lrg_foliage_layer_get_seed (layer), height);
	pos = lrg_tree_mesh_get_positions (tree, &nv);
	idx = lrg_tree_mesh_get_indices (tree, &ni);
	mesh = lrg_mesh_data_new_from_triangles (pos, nv, idx, ni, NULL);
	if (mesh == NULL)
		return NULL;
	lrg_mesh_data_set_normals (mesh, lrg_tree_mesh_get_normals (tree, NULL), nv);
	colors_from_bytes (mesh, lrg_tree_mesh_get_colors (tree, NULL), nv / 3u);
	return mesh;
}

/* Grass, with the shading along the blade and the bend of the wind that
 * LrgGrassField's shader has. */
static guint
grass_layer (PtReader        *r,
             LrgFoliage      *foliage,
             guint            index,
             const gfloat    *world,
             LrgComponent    *component,
             guint            render_layer,
             gfloat           time)
{
	LrgFoliageLayer        *layer = lrg_foliage_get_layer (foliage, index);
	guint                   n = lrg_foliage_get_instance_count (foliage, index);
	g_autoptr(LrgMeshData)  mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMeshData)  card = NULL;
	g_autoptr(LrgMaterial)  material = NULL;
	const gfloat           *cp;
	const guint32          *ci;
	gsize                   n_ci = 0;
	guint                   n_card;
	gfloat                  color[4];
	gfloat                  white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	gfloat                  size[2];
	gfloat                  fade[2];
	guint                   kept = 0;
	guint                   i;
	guint                   v;
	gint                    k;

	lrg_foliage_layer_get_color (layer, color);
	lrg_foliage_layer_get_size (layer, &size[0], &size[1]);
	lrg_foliage_layer_get_fade (layer, &fade[0], &fade[1]);
	card = card_mesh (1.0f, 1.0f, TRUE);
	cp = lrg_mesh_data_get_positions (card, NULL);
	ci = lrg_mesh_data_get_indices (card, &n_ci);
	n_card = lrg_mesh_data_get_n_vertices (card);
	lrg_mesh_data_set_smooth (mesh, FALSE);
	for (i = 0; i < n && kept < GRASS_MAX; i++)
	{
		LrgFoliageInstance in;
		gfloat             root[3];
		gfloat             dist = 0.0f;
		gfloat             phase;
		gfloat             shade;
		gfloat             seen;
		gfloat             c;
		gfloat             s;
		guint              first = lrg_mesh_data_get_n_vertices (mesh);
		guint32            hash = lrg_hash_mix (i * 104729u ^ lrg_foliage_layer_get_seed (layer));

		if (!lrg_foliage_get_instance (foliage, index, i, &in))
			continue;
		lrg_math3d_transform_point (world, in.position, root);
		for (k = 0; k < 3; k++)
			dist += (root[k] - r->eye[k]) * (root[k] - r->eye[k]);
		dist = sqrtf (dist);
		/* thinned out where the shader fades it out */
		seen = fade[1] > fade[0] ? CLAMP ((dist - fade[0]) / (fade[1] - fade[0]), 0.0f, 1.0f) : 0.0f;
		seen = 1.0f - seen * seen * (3.0f - 2.0f * seen);
		if (seen <= lrg_hash_unit (hash) * 0.9999f)
			continue;
		phase = root[0] * 0.131f + root[2] * 0.173f;
		shade = 0.85f + 0.3f * lrg_hash_unit (lrg_hash_mix (hash));
		c = cosf (in.yaw);
		s = sinf (in.yaw);
		for (v = 0; v < n_card; v++)
		{
			gfloat x = cp[v * 3u] * size[0] * in.scale;
			gfloat h = cp[v * 3u + 1u];
			gfloat z = cp[v * 3u + 2u] * size[0] * in.scale;
			gfloat bend = 0.08f * h * h;
			gfloat t = (0.45f + 0.55f * h) * shade;
			gfloat srgb[4];
			gfloat lin[4];
			guint  id = lrg_mesh_data_add_vertex (mesh,
			                                      root[0] + c * x + s * z + sinf (time * 1.6f + phase) * bend,
			                                      root[1] + h * size[1] * in.scale,
			                                      root[2] - s * x + c * z
			                                      + cosf (time * 1.6f * 0.83f + phase * 1.37f) * bend * 0.6f);

			for (k = 0; k < 3; k++)
				srgb[k] = CLAMP (color[k] * t, 0.0f, 1.0f);
			srgb[3] = 1.0f;
			lrg_mesh_data_color_from_srgb (srgb, lin);
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_COLOR, id, lin);
		}
		for (v = 0; v + 2u < n_ci; v += 3u)
			lrg_mesh_data_add_triangle (mesh, first + ci[v], first + ci[v + 1u], first + ci[v + 2u]);
		kept++;
	}
	if (kept == GRASS_MAX && i < n)
		_lrg_path_tracer_leave_out (r->tracer, G_OBJECT_TYPE_NAME (component), "grass beyond 400000 blades of a layer");
	if (kept == 0)
		return 0;
	material = leaf_material (white);
	return place (r, lrg_path_tracer_add_mesh (r->tracer, mesh), material, NULL, component, PT_PART_FIXED, render_layer,
	              FALSE);
}

/* One layer of plants: a mesh and an instance each. */
static guint
plant_layer (PtReader        *r,
             LrgFoliage      *foliage,
             guint            index,
             const gfloat    *world,
             LrgComponent    *component,
             guint            render_layer,
             gfloat           time)
{
	LrgFoliageLayer        *layer = lrg_foliage_get_layer (foliage, index);
	LrgFoliageKind          kind = lrg_foliage_layer_get_kind (layer);
	const gchar            *ref = lrg_foliage_layer_get_mesh (layer);
	guint                   n = lrg_foliage_get_instance_count (foliage, index);
	guint                   mesh = LRG_PATH_TRACER_INVALID_ID;
	gfloat                  color[4];
	gfloat                  size[2];
	gfloat                  sway = 0.004f;
	gfloat                  tall;
	guint                   added = 0;
	guint                   i;

	lrg_foliage_layer_get_color (layer, color);
	lrg_foliage_layer_get_size (layer, &size[0], &size[1]);
	tall = size[1];
	if (kind == LRG_FOLIAGE_KIND_BILLBOARD)
	{
		g_autoptr(LrgMeshData)  card = card_mesh (size[0], size[1], FALSE);
		g_autoptr(LrgMaterial)  material = leaf_material (color);
		g_autofree gchar       *file = _lrg_foliage_resolve (foliage, lrg_foliage_layer_get_texture (layer));
		g_autofree gchar       *found = _lrg_pt_find_file (r->tracer, NULL, file);

		sway = 0.04f;
		mesh = lrg_path_tracer_add_mesh (r->tracer, card);
		if (found != NULL && dress (r, material, LRG_MATERIAL_SLOT_ALBEDO, NULL, found))
		{
			lrg_material_set_blend_mode (material, LRG_MATERIAL_BLEND_CUTOUT);
			_lrg_path_tracer_clamp_images (r->tracer, material);
		}
		else if (file != NULL)
			_lrg_path_tracer_leave_out (r->tracer, G_OBJECT_TYPE_NAME (component), "a foliage texture that was not found");
		lrg_path_tracer_set_mesh_material (r->tracer, mesh, 0, G_OBJECT (material));
	}
	else if (ref != NULL && g_str_has_prefix (ref, "builtin:"))
	{
		g_autoptr(LrgMeshData) tree = tree_mesh (layer, ref + strlen ("builtin:"), size[1]);
		g_autoptr(LrgMaterial) material = plain (color);

		lrg_material_set_base_color (material, color[0], color[1], color[2], 1.0f);
		lrg_material_set_blend_mode (material, LRG_MATERIAL_BLEND_OPAQUE);
		lrg_material_set_roughness (material, 1.0f);
		lrg_material_set_double_sided (material, TRUE);
		if (tree != NULL)
			mesh = lrg_path_tracer_add_mesh (r->tracer, tree);
		if (mesh != LRG_PATH_TRACER_INVALID_ID)
			lrg_path_tracer_set_mesh_material (r->tracer, mesh, 0, G_OBJECT (material));
	}
	else if (ref != NULL)
	{
		g_autofree gchar *path = _lrg_foliage_resolve (foliage, ref);
		g_autofree gchar *file = _lrg_pt_find_file (r->tracer, NULL, path);

		/* like the shader: the first mesh of the file */
		if (file != NULL)
			mesh = _lrg_pt_file_mesh (r, file, 0);
	}
	if (mesh == LRG_PATH_TRACER_INVALID_ID)
	{
		_lrg_path_tracer_leave_out (r->tracer, G_OBJECT_TYPE_NAME (component), "a foliage layer without a readable mesh");
		return 0;
	}
	for (i = 0; i < n; i++)
	{
		LrgFoliageInstance in;
		gfloat             m[16];
		gfloat             phase;
		gfloat             dx;
		gfloat             dz;

		if (!lrg_foliage_get_instance (foliage, index, i, &in))
			continue;
		lrg_foliage_instance_get_matrix (&in, m);
		/* the shader bends by the square of the height; a lean that
		 * reaches the same point at the top */
		phase = m[12] * 0.131f + m[14] * 0.173f;
		dx = sinf (time * 1.3f + phase) * sway * tall;
		dz = cosf (time * 1.1f + phase * 1.37f) * sway * tall * 0.6f;
		m[4] += dx;
		m[6] += dz;
		lrg_math3d_multiply (world, m, m);
		if (place (r, mesh, NULL, m, component, PT_PART_FIXED, render_layer, TRUE) == 0)
			continue;
		if (kind == LRG_FOLIAGE_KIND_MESH && (ref == NULL || !g_str_has_prefix (ref, "builtin:")))
			tint_last (r, color);
		added++;
	}
	return added;
}

static guint
add_foliage (PtReader        *r,
             LrgFoliage      *foliage,
             LrgTerrainAsset *terrain,
             LrgComponent    *component,
             gfloat           time)
{
	gfloat world[16];
	guint  layer = layer_of (component);
	guint  added = 0;
	guint  i;

	if (foliage == NULL)
		return 0;
	_lrg_foliage_refresh (foliage, terrain);
	matrix_of (component, world);
	for (i = 0; i < lrg_foliage_get_n_layers (foliage); i++)
	{
		if (lrg_foliage_get_instance_count (foliage, i) == 0)
			continue;
		if (lrg_foliage_layer_get_kind (lrg_foliage_get_layer (foliage, i)) == LRG_FOLIAGE_KIND_GRASS)
			added += grass_layer (r, foliage, i, world, component, layer, time);
		else
			added += plant_layer (r, foliage, i, world, component, layer, time);
	}
	return added;
}

static guint
add_terrain (PtReader     *r,
             LrgComponent *component)
{
	LrgTerrainComponent *tc = LRG_TERRAIN_COMPONENT (component);
	LrgTerrainAsset     *asset;
	g_autofree gchar    *paint = NULL;
	LrgBoundingBox3D     box;
	gfloat               world[16];
	guint                layer = layer_of (component);
	gboolean             shadows = casts (component);
	guint                nx = 0;
	guint                nz = 0;
	guint                cx;
	guint                cz;
	guint                added = 0;

	/* asking for the bounds loads the file */
	(void)lrg_component_get_bounds (component, &box);
	asset = lrg_terrain_component_get_asset (tc);
	if (asset == NULL)
	{
		_lrg_path_tracer_leave_out (r->tracer, G_OBJECT_TYPE_NAME (component), "it has no terrain");
		return 0;
	}
	matrix_of (component, world);
	lrg_terrain_asset_get_chunks (asset, &nx, &nz);
	paint = terrain_paint (asset);
	for (cz = 0; cz < nz; cz++)
		for (cx = 0; cx < nx; cx++)
			added += place (r, terrain_chunk (r, asset, paint, cx, cz), NULL, world, component, PT_PART_ENTITY, layer,
			                shadows);
	if (lrg_terrain_component_get_foliage (tc))
		added += add_foliage (r, lrg_terrain_asset_get_foliage (asset), asset, component,
		                      _lrg_terrain_component_get_time (component));
	return added;
}

/* ==========================================================================
 * Characters
 * ========================================================================== */

/* The vertices of @component as they stand now: 3 floats each, in the space
 * of its entity.  @normals may come back NULL. */
typedef struct
{
	gfloat *positions;
	gfloat *normals;
	guint   n;
} Shape;

static void
shape_clear (Shape *s)
{
	g_clear_pointer (&s->positions, g_free);
	g_clear_pointer (&s->normals, g_free);
	s->n = 0;
}

static void
matrix_floats (const Matrix *m,
               gfloat       *out)
{
	const gfloat v[16] = {
		m->m0, m->m1, m->m2, m->m3, m->m4, m->m5, m->m6, m->m7,
		m->m8, m->m9, m->m10, m->m11, m->m12, m->m13, m->m14, m->m15
	};

	memcpy (out, v, sizeof v);
}

/* The normal matrix of a bone: the cofactors of its linear part. */
static void
bone_normal (const gfloat *m,
             const gfloat *n,
             gfloat       *out)
{
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];
	gfloat side;
	gint   k;

	cross3 (m + 4, m + 8, a);
	cross3 (m + 8, m, b);
	cross3 (m, m + 4, c);
	side = dot3 (m, a) < 0.0f ? -1.0f : 1.0f;
	for (k = 0; k < 3; k++)
		out[k] = side * (a[k] * n[0] + b[k] * n[1] + c[k] * n[2]);
	normalize3 (out);
}

/* Skins every mesh of a loaded model, one after the other, as
 * lrg_mesh_data_new_from_model() strings them together. */
static gboolean
model_shape (LrgSkinnedModelComponent *sc,
             Shape                    *out)
{
	GrlModel          *grl = lrg_skinned_model_component_get_model (sc);
	const Model       *model = grl != NULL ? (const Model *)grl_model_get_handle (grl) : NULL;
	guint              n_bones = 0;
	const gfloat      *palette = lrg_skinned_model_component_get_palette (sc, &n_bones);
	g_autofree gfloat *own = NULL;
	gfloat             whole[16];
	guint              total = 0;
	guint              at = 0;
	gint               mi;

	if (model == NULL)
		return FALSE;
	if (n_bones == 0 || palette == NULL)
	{
		n_bones = 0;
		if (model->boneMatrices != NULL && model->skeleton.boneCount > 0)
		{
			gint b;

			/* a pose goes through the vertex buffers: only with a window */
			if (IsWindowReady ())
				lrg_skinned_model_component_apply_pose (sc);
			n_bones = (guint)model->skeleton.boneCount;
			own = g_new (gfloat, (gsize)n_bones * 16u);
			for (b = 0; b < (gint)n_bones; b++)
				matrix_floats (&model->boneMatrices[b], own + (gsize)b * 16u);
			palette = own;
		}
	}
	for (mi = 0; mi < model->meshCount; mi++)
		if (model->meshes[mi].vertices != NULL)
			total += (guint)MAX (model->meshes[mi].vertexCount, 0);
	if (total == 0)
		return FALSE;
	matrix_floats (&model->transform, whole);
	out->n = total;
	out->positions = g_new (gfloat, (gsize)total * 3u);
	out->normals = g_new0 (gfloat, (gsize)total * 3u);
	for (mi = 0; mi < model->meshCount; mi++)
	{
		const Mesh *mesh = &model->meshes[mi];
		gint        v;
		gint        j;
		gint        k;

		if (mesh->vertices == NULL)
			continue;
		for (v = 0; v < mesh->vertexCount; v++, at++)
		{
			const gfloat *p = mesh->vertices + (gsize)v * 3u;
			gfloat        up[3] = { 0.0f, 1.0f, 0.0f };
			const gfloat *n = mesh->normals != NULL ? mesh->normals + (gsize)v * 3u : up;
			gfloat        op[3] = { 0.0f, 0.0f, 0.0f };
			gfloat        on[3] = { 0.0f, 0.0f, 0.0f };
			gfloat        sum = 0.0f;

			for (j = 0; j < 4 && mesh->boneIndices != NULL && mesh->boneWeights != NULL; j++)
			{
				gfloat w = mesh->boneWeights[(gsize)v * 4u + (gsize)j];
				guint  b = mesh->boneIndices[(gsize)v * 4u + (gsize)j];
				gfloat q[3];

				if (!(w > 0.0f) || b >= n_bones)
					continue;
				lrg_math3d_transform_point (palette + (gsize)b * 16u, p, q);
				for (k = 0; k < 3; k++)
					op[k] += w * q[k];
				bone_normal (palette + (gsize)b * 16u, n, q);
				for (k = 0; k < 3; k++)
					on[k] += w * q[k];
				sum += w;
			}
			if (!(sum > 0.0f))
			{
				memcpy (op, p, sizeof op);
				memcpy (on, n, sizeof on);
			}
			lrg_math3d_transform_point (whole, op, out->positions + (gsize)at * 3u);
			bone_normal (whole, on, out->normals + (gsize)at * 3u);
		}
	}
	return TRUE;
}

static gboolean
skin_shape (LrgSkinnedMesh *skin,
            const gfloat   *palette,
            guint           n_bones,
            Shape          *out)
{
	LrgSkinnedMeshSurface look;

	if (palette != NULL && n_bones >= lrg_skinned_mesh_get_bone_count (skin) && n_bones > 0)
		lrg_skinned_mesh_set_palette (skin, palette);
	_lrg_skinned_mesh_get_surface (skin, &look);
	out->n = lrg_skinned_mesh_get_vertex_count (skin);
	if (out->n == 0)
		return FALSE;
	out->positions = g_new (gfloat, (gsize)out->n * 3u);
	out->normals = look.has_normals ? g_new (gfloat, (gsize)out->n * 3u) : NULL;
	lrg_skinned_mesh_skin (skin, out->positions, out->normals);
	return TRUE;
}

static guint
skin_mesh (PtReader       *r,
           LrgSkinnedMesh *skin,
           const Shape    *shape)
{
	LrgSkinnedMeshSurface   look;
	g_autoptr(LrgMeshData)  mesh = NULL;
	g_autoptr(LrgMaterial)  material = NULL;
	g_autofree guint32     *indices = NULL;
	guint                   id;
	guint                   i;

	_lrg_skinned_mesh_get_surface (skin, &look);
	indices = g_new (guint32, MAX (look.n_indices, 1u));
	for (i = 0; i < look.n_indices; i++)
		indices[i] = look.indices[i];
	mesh = lrg_mesh_data_new_from_triangles (shape->positions, (gsize)shape->n * 3u, indices, look.n_indices, NULL);
	if (mesh == NULL)
		return LRG_PATH_TRACER_INVALID_ID;
	if (shape->normals != NULL)
		lrg_mesh_data_set_normals (mesh, shape->normals, (gsize)shape->n * 3u);
	if (look.texcoords != NULL)
		lrg_mesh_data_set_uvs (mesh, look.texcoords, (gsize)shape->n * 2u);
	if (look.colors != NULL)
		colors_from_bytes (mesh, look.colors, shape->n);
	id = lrg_path_tracer_add_mesh (r->tracer, mesh);
	if (id == LRG_PATH_TRACER_INVALID_ID)
		return id;
	if (look.material != NULL)
		material = g_object_ref (look.material);
	else
	{
		gfloat c[4];

		for (i = 0; i < 4; i++)
			c[i] = (gfloat)look.tint[i] / 255.0f;
		material = plain (c);
		if (look.texture != NULL)
			(void)dress (r, material, LRG_MATERIAL_SLOT_ALBEDO, look.texture, NULL);
		if (look.alpha_cutoff > 0.0f)
		{
			lrg_material_set_blend_mode (material, LRG_MATERIAL_BLEND_CUTOUT);
			lrg_material_set_alpha_cutoff (material, look.alpha_cutoff);
		}
	}
	lrg_path_tracer_set_mesh_material (r->tracer, id, 0, G_OBJECT (material));
	return id;
}

/* The parts of a character: a mesh in the pose of now. */
static gboolean
character_shape (LrgSkinnedModelComponent *sc,
                 Shape                    *out)
{
	LrgSkinnedMesh *skin = lrg_skinned_model_component_get_skinned_mesh (sc);
	guint           n_bones = 0;
	const gfloat   *palette;

	memset (out, 0, sizeof *out);
	if (lrg_skinned_model_component_get_model (sc) != NULL)
		return model_shape (sc, out);
	if (skin == NULL)
		return FALSE;
	palette = lrg_skinned_model_component_get_palette (sc, &n_bones);
	return skin_shape (skin, palette, n_bones, out);
}

static guint
add_character (PtReader     *r,
               LrgComponent *component)
{
	LrgSkinnedModelComponent *sc = LRG_SKINNED_MODEL_COMPONENT (component);
	GrlModel                 *grl;
	LrgAssetManager          *manager = NULL;
	const gchar              *path = lrg_skinned_model_component_get_model_path (sc);
	g_autofree gchar         *file = NULL;
	gfloat                    world[16];
	gfloat                    color[4];
	guint                     layer = layer_of (component);
	gboolean                  shadows = casts (component);
	guint                     id = LRG_PATH_TRACER_INVALID_ID;
	guint                     source = LRG_PATH_TRACER_INVALID_ID;
	guint                     n_parts;
	guint                     i;
	Shape                     shape;

	matrix_of (component, world);
	g_object_get (component, "color-r", &color[0], "color-g", &color[1], "color-b", &color[2], "color-a", &color[3],
	              "asset-manager", &manager, NULL);
	file = _lrg_pt_find_file (r->tracer, manager, path);
	g_clear_object (&manager);

	if (lrg_skinned_model_component_get_model (sc) == NULL && lrg_skinned_model_component_get_skinned_mesh (sc) == NULL)
		settle (r, component);
	if (!character_shape (sc, &shape))
	{
		shape_clear (&shape);
		/* no loaded model: the file in its rest pose is better than a gap */
		if (file != NULL)
			id = _lrg_pt_file_mesh (r, file, -1);
		_lrg_path_tracer_leave_out (r->tracer, G_OBJECT_TYPE_NAME (component),
		                            id != LRG_PATH_TRACER_INVALID_ID
		                            ? "the pose: the model is not loaded, its rest pose is shown"
		                            : "no model is loaded");
		i = place (r, id, NULL, world, component, PT_PART_ENTITY, layer, shadows);
		if (i > 0)
			tint_last (r, color);
		return i;
	}

	grl = lrg_skinned_model_component_get_model (sc);
	if (grl == NULL)
	{
		id = skin_mesh (r, lrg_skinned_model_component_get_skinned_mesh (sc), &shape);
		shape_clear (&shape);
		i = place (r, id, NULL, world, component, PT_PART_SHAPE, layer, shadows);
		if (i > 0)
			tint_last (r, color);
		return i;
	}

	/* the mesh is this character's alone; the materials come from the file
	 * when there is one, with all their maps, else from the model */
	{
		g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new_from_model (grl, NULL);

		if (mesh != NULL && lrg_mesh_data_get_n_vertices (mesh) == shape.n)
		{
			n_parts = lrg_mesh_data_get_n_submeshes (mesh);
			for (i = 0; i < n_parts; i++)
				lrg_mesh_data_set_submesh (mesh, i, NULL, i);
			lrg_mesh_data_set_positions (mesh, shape.positions, (gsize)shape.n * 3u);
			lrg_mesh_data_set_normals (mesh, shape.normals, (gsize)shape.n * 3u);
			id = lrg_path_tracer_add_mesh (r->tracer, mesh);
		}
		else
			n_parts = 0;
	}
	shape_clear (&shape);
	if (id == LRG_PATH_TRACER_INVALID_ID)
	{
		_lrg_path_tracer_leave_out (r->tracer, G_OBJECT_TYPE_NAME (component), "no geometry in CPU memory");
		return 0;
	}
	source = file != NULL ? _lrg_pt_file_mesh (r, file, -1) : LRG_PATH_TRACER_INVALID_ID;
	if (source == LRG_PATH_TRACER_INVALID_ID || _lrg_path_tracer_get_n_materials (r->tracer, source) != n_parts)
		source = _lrg_pt_model_mesh (r, grl, -1);
	for (i = 0; i < n_parts; i++)
	{
		LrgMaterial *m = lrg_skinned_model_component_get_submesh_material (sc, i);

		if (m == NULL)
			m = lrg_skinned_model_component_get_material (sc);
		if (m != NULL)
			lrg_path_tracer_set_mesh_material (r->tracer, id, i, G_OBJECT (m));
		else if (source != LRG_PATH_TRACER_INVALID_ID)
			lrg_path_tracer_set_mesh_material (r->tracer, id, i,
			                                   _lrg_path_tracer_get_mesh_material (r->tracer, source, i));
	}
	i = place (r, id, NULL, world, component, PT_PART_SHAPE, layer, shadows);
	if (i > 0)
		tint_last (r, color);
	return i;
}

/* ==========================================================================
 * Detail levels
 * ========================================================================== */

static guint
add_lod (PtReader     *r,
         LrgComponent *component)
{
	LrgLodComponent  *lc = LRG_LOD_COMPONENT (component);
	LrgLodGroup      *group = lrg_lod_component_get_group (lc);
	GObject          *material = lrg_lod_component_get_material (lc);
	g_autofree gchar *file = NULL;
	gfloat            world[16];
	gfloat            color[4];
	guint             layer = layer_of (component);
	guint             added = 0;
	guint             level = 0;
	guint             i;

	if (group == NULL)
	{
		settle (r, component);
		group = lrg_lod_component_get_group (lc);
	}
	matrix_of (component, world);
	lrg_lod_component_get_color (lc, color);
	if (group != NULL && lrg_lod_group_get_n_levels (group) > 0)
	{
		GPtrArray *models;

		if (lrg_lod_component_get_force_level (lc) > 0)
			level = MIN ((guint)lrg_lod_component_get_force_level (lc), lrg_lod_group_get_n_levels (group) - 1u);
		models = lrg_lod_group_get_level_models (group, level);
		for (i = 0; models != NULL && i < models->len; i++)
		{
			guint mesh = _lrg_pt_model_mesh (r, g_ptr_array_index (models, i), -1);

			if (mesh == LRG_PATH_TRACER_INVALID_ID)
				continue;
			if (place (r, mesh, (LrgMaterial *)material, world, component, PT_PART_ENTITY, layer, casts (component)) == 0)
				continue;
			if (material == NULL)
				tint_last (r, color);
			added++;
		}
	}
	else
	{
		file = _lrg_pt_find_file (r->tracer, lrg_lod_component_get_asset_manager (lc),
		                          lrg_lod_component_get_mesh_asset (lc));
		if (file != NULL)
			added = place (r, _lrg_pt_file_mesh (r, file, -1), (LrgMaterial *)material, world, component, PT_PART_ENTITY,
			               layer, casts (component));
		if (added > 0 && material == NULL)
			tint_last (r, color);
	}
	if (added == 0)
		_lrg_path_tracer_leave_out (r->tracer, G_OBJECT_TYPE_NAME (component), "no level has geometry in CPU memory");
	return added;
}

/* ==========================================================================
 * Billboards and particles
 * ========================================================================== */

static guint
add_billboard (PtReader     *r,
               LrgComponent *component)
{
	static const gfloat     uv[8] = { 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f };
	LrgBillboardComponent  *bc = LRG_BILLBOARD_COMPONENT (component);
	g_autoptr(LrgMeshData)  mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMaterial)  material = NULL;
	g_autofree gchar       *file = NULL;
	LrgAssetManager        *manager = NULL;
	const gchar            *path = lrg_billboard_component_get_texture_path (bc);
	gboolean                cutout = TRUE;
	gfloat                  world[16];
	gfloat                  color[4];
	gfloat                  xyz[12];
	gfloat                  w;
	gfloat                  h;
	gfloat                  right[3];
	gfloat                  up[3];
	const gfloat           *at = world + 12;
	guint                   part = PT_PART_FIXED;
	gint                    k;

	matrix_of (component, world);
	g_object_get (component, "color-r", &color[0], "color-g", &color[1], "color-b", &color[2], "color-a", &color[3],
	              "cutout", &cutout, "asset-manager", &manager, NULL);
	lrg_billboard_component_get_effective_size (bc, &w, &h);
	file = _lrg_pt_find_file (r->tracer, manager, path);
	/* without a manager the component loads nothing: what it has is given */
	if (lrg_billboard_component_get_texture (bc) != NULL
	    && (manager == NULL || file_shown (manager, path, lrg_billboard_component_get_texture (bc), file) == NULL))
		g_clear_pointer (&file, g_free);
	g_clear_object (&manager);

	/* the quads of draw_billboard() */
	memcpy (right, r->right, sizeof right);
	memcpy (up, r->up, sizeof up);
	if (lrg_billboard_component_get_facing (bc) == LRG_BILLBOARD_FACING_AXIS_Y)
	{
		right[1] = 0.0f;
		if (normalize3 (right) < 1e-6f)
		{
			right[0] = 1.0f;
			right[2] = 0.0f;
		}
		up[0] = up[2] = 0.0f;
		up[1] = 1.0f;
	}
	else if (lrg_billboard_component_get_facing (bc) == LRG_BILLBOARD_FACING_FIXED)
	{
		memcpy (right, world, sizeof right);
		memcpy (up, world + 4, sizeof up);
	}
	for (k = 0; k < 3; k++)
	{
		xyz[k] = at[k] - right[k] * w * 0.5f + up[k] * h * 0.5f;
		xyz[3 + k] = at[k] - right[k] * w * 0.5f - up[k] * h * 0.5f;
		xyz[6 + k] = at[k] + right[k] * w * 0.5f - up[k] * h * 0.5f;
		xyz[9 + k] = at[k] + right[k] * w * 0.5f + up[k] * h * 0.5f;
	}
	lrg_mesh_data_set_smooth (mesh, FALSE);
	add_quad (mesh, xyz, uv, NULL);

	material = plain (color);
	lrg_material_set_double_sided (material, TRUE);
	/* drawn in its own colours, whatever the light, like draw_billboard() */
	lrg_material_set_shading_model (material, LRG_SHADING_MODEL_UNLIT);
	if (cutout && color[3] >= 1.0f)
		lrg_material_set_blend_mode (material, LRG_MATERIAL_BLEND_CUTOUT);
	if (dress (r, material, LRG_MATERIAL_SLOT_ALBEDO, lrg_billboard_component_get_texture (bc), file))
		_lrg_path_tracer_clamp_images (r->tracer, material);
	else if (path != NULL || lrg_billboard_component_get_texture (bc) != NULL)
		_lrg_path_tracer_leave_out (r->tracer, G_OBJECT_TYPE_NAME (component), "a texture that cannot be read");
	return place (r, lrg_path_tracer_add_mesh (r->tracer, mesh), material, NULL, component, part, layer_of (component),
	              casts (component));
}

/* The soft dot of LrgParticleBillboardRenderer and the soft edge of
 * LrgParticleRibbonRenderer: white, clearer towards the rim. */
static GrlImage *
soft_image (gboolean edge)
{
	enum { SIZE = 64 };
	guint8 px[SIZE * SIZE * 4];
	gint   x;
	gint   y;

	for (y = 0; y < SIZE; y++)
	{
		for (x = 0; x < SIZE; x++)
		{
			gfloat  dx = ((gfloat)x + 0.5f) / (gfloat)SIZE * 2.0f - 1.0f;
			gfloat  dy = ((gfloat)y + 0.5f) / (gfloat)SIZE * 2.0f - 1.0f;
			gfloat  a = edge ? 1.0f - dy * dy : 1.0f - sqrtf (dx * dx + dy * dy);
			guint8 *p = px + (y * SIZE + x) * 4;

			p[0] = p[1] = p[2] = 255;
			p[3] = (guint8)(CLAMP (a, 0.0f, 1.0f) * 255.0f + 0.5f);
		}
	}
	return grl_image_new_from_pixels (SIZE, SIZE, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px);
}

static LrgMaterial *
sprite_material (PtReader             *r,
                 LrgParticleBlendMode  blend,
                 GrlTexture           *texture,
                 const gchar          *file,
                 gboolean              edge)
{
	LrgMaterial *m = lrg_material_new ();

	lrg_material_set_base_color (m, 1.0f, 1.0f, 1.0f, 1.0f);
	lrg_material_set_shading_model (m, LRG_SHADING_MODEL_UNLIT);
	lrg_material_set_blend_mode (m, LRG_MATERIAL_BLEND_ALPHA);
	lrg_material_set_double_sided (m, TRUE);
	_lrg_pt_material_set_sprite (m, blend == LRG_PARTICLE_BLEND_ADDITIVE ? PT_SPRITE_ADD
	                             : blend == LRG_PARTICLE_BLEND_MULTIPLY ? PT_SPRITE_MULTIPLY : PT_SPRITE_ALPHA);
	if ((texture == NULL && file == NULL) || !dress (r, m, LRG_MATERIAL_SLOT_ALBEDO, texture, file))
	{
		g_autoptr(GrlImage) image = soft_image (edge);

		lrg_path_tracer_set_material_image (r->tracer, m, LRG_MATERIAL_SLOT_ALBEDO, image);
	}
	if (!edge)
		_lrg_path_tracer_clamp_images (r->tracer, m);
	return m;
}

/* Quads of 4 x 9 floats: position, texture coordinates, display colour. */
static LrgMeshData *
quads_mesh (const gfloat *v,
            guint         n)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        q;
	guint        i;
	gint         k;

	lrg_mesh_data_set_smooth (mesh, FALSE);
	lrg_mesh_data_reserve (mesh, n * 4u, n * 2u);
	for (q = 0; q < n; q++)
	{
		for (i = 0; i < 4; i++, v += 9)
		{
			guint  id = lrg_mesh_data_add_vertex (mesh, v[0], v[1], v[2]);
			gfloat srgb[4];
			gfloat c[4];

			for (k = 0; k < 4; k++)
				srgb[k] = CLAMP (v[5 + k], 0.0f, 1.0f);
			lrg_mesh_data_color_from_srgb (srgb, c);
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV, id, v + 3);
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_COLOR, id, c);
		}
		lrg_mesh_data_add_triangle (mesh, q * 4u, q * 4u + 1u, q * 4u + 2u);
		lrg_mesh_data_add_triangle (mesh, q * 4u, q * 4u + 2u, q * 4u + 3u);
	}
	return mesh;
}

/* Little solid things: instances of a mesh, lit like the rest. */
static guint
mesh_particles (PtReader                *r,
                LrgParticleMeshRenderer *renderer,
                LrgParticleSystem       *system,
                const gchar             *mesh_file,
                const gchar             *texture_file,
                LrgComponent            *component,
                guint                    layer)
{
	guint                   n = lrg_particle_system_get_active_count (system);
	g_autofree gfloat      *v = g_new (gfloat, (gsize)MAX (n, 1u) * LRG_PARTICLE_MESH_FLOATS_PER_INSTANCE);
	LrgParticleBlendMode    blend = lrg_particle_system_get_blend_mode (system);
	GrlMesh                *mesh = NULL;
	LrgParticleMeshPrimitive shape = LRG_PARTICLE_MESH_PRIMITIVE_CUBE;
	g_autoptr(LrgMeshData)  data = NULL;
	guint                   id = LRG_PATH_TRACER_INVALID_ID;
	g_autoptr(GPtrArray)    by_alpha = g_ptr_array_new_with_free_func (g_object_unref);
	LrgMaterial            *of[256];
	guint                   added = 0;
	guint                   i;

	n = lrg_particle_mesh_renderer_build (renderer, system, v, n);
	if (n == 0)
		return 0;
	g_object_get (renderer, "mesh", &mesh, "primitive", &shape, NULL);
	if (mesh_file != NULL)
		id = _lrg_pt_file_mesh (r, mesh_file, 0);
	else if (mesh != NULL)
		data = lrg_mesh_data_new_from_mesh (mesh, NULL);
	g_clear_object (&mesh);
	if (id == LRG_PATH_TRACER_INVALID_ID && data == NULL)
	{
		static const gfloat  box[4] = { 1.0f, 1.0f, 1.0f, 0.0f };
		static const gfloat  round[4] = { 0.5f, 1.0f, 0.0f, 0.0f };
		LrgPrimitiveType     kind = shape == LRG_PARTICLE_MESH_PRIMITIVE_SPHERE ? LRG_PRIMITIVE_UV_SPHERE
		                            : shape == LRG_PARTICLE_MESH_PRIMITIVE_CYLINDER ? LRG_PRIMITIVE_CYLINDER
		                            : shape == LRG_PARTICLE_MESH_PRIMITIVE_CONE ? LRG_PRIMITIVE_CONE
		                            : shape == LRG_PARTICLE_MESH_PRIMITIVE_PLANE ? LRG_PRIMITIVE_PLANE : LRG_PRIMITIVE_CUBE;
		g_autoptr(LrgUvMesh) uv = lrg_uv_mesh_new_primitive (kind, kind == LRG_PRIMITIVE_CUBE || kind == LRG_PRIMITIVE_PLANE
		                                                     ? box : round);

		data = uv != NULL ? lrg_mesh_data_new_from_uv_mesh (uv) : NULL;
	}
	if (data != NULL)
		id = lrg_path_tracer_add_mesh (r->tracer, data);
	if (id == LRG_PATH_TRACER_INVALID_ID)
		return 0;
	memset (of, 0, sizeof of);
	for (i = 0; i < n; i++)
	{
		const gfloat *p = v + (gsize)i * LRG_PARTICLE_MESH_FLOATS_PER_INSTANCE;
		gfloat        tint[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
		guint         a;
		guint         k;

		if (!(p[19] > 0.0f))
			continue;
		/* a material for each step of opacity, the colour in the instance:
		 * thousands of sparks share a few */
		a = MAX ((guint)(MIN (p[19], 1.0f) * 255.0f + 0.5f), 1u);
		if (of[a] == NULL)
		{
			tint[3] = (gfloat)a / 255.0f;
			if (blend == LRG_PARTICLE_BLEND_ALPHA)
				of[a] = plain (tint);
			else
			{
				of[a] = sprite_material (r, blend, NULL, NULL, FALSE);
				lrg_path_tracer_set_material_image (r->tracer, of[a], LRG_MATERIAL_SLOT_ALBEDO, NULL);
				lrg_material_set_base_color (of[a], 1.0f, 1.0f, 1.0f, tint[3]);
			}
			g_ptr_array_add (by_alpha, of[a]);
			if (texture_file != NULL || lrg_particle_mesh_renderer_get_texture (renderer) != NULL)
				(void)dress (r, of[a], LRG_MATERIAL_SLOT_ALBEDO, lrg_particle_mesh_renderer_get_texture (renderer),
				             texture_file);
		}
		if (place (r, id, of[a], p, component, PT_PART_FIXED, layer, blend == LRG_PARTICLE_BLEND_ALPHA) == 0)
			continue;
		for (k = 0; k < 3; k++)
			tint[k] = CLAMP (p[16 + k], 0.0f, 1.0f);
		tint_last (r, tint);
		added++;
	}
	return added;
}

static guint
add_particles (PtReader     *r,
               LrgComponent *component)
{
	LrgParticleComponent *pc = LRG_PARTICLE_COMPONENT (component);
	LrgParticleEffect    *effect = lrg_particle_component_get_effect (pc);
	LrgAssetManager      *manager = NULL;
	guint                 added = 0;
	guint                 i;

	if (effect == NULL)
		return 0;
	g_object_get (component, "asset-manager", &manager, NULL);
	for (i = 0; i < lrg_particle_effect_get_n_systems (effect); i++)
	{
		LrgParticleSystem         *system = lrg_particle_effect_get_system (effect, i);
		GObject                   *renderer = lrg_particle_effect_get_renderer (effect, i);
		LrgParticleAssetEmitter   *emitter = lrg_particle_asset_get_emitter (lrg_particle_effect_get_asset (effect), i);
		LrgParticleRenderSettings *rs = emitter != NULL ? lrg_particle_asset_emitter_get_renderer (emitter) : NULL;
		g_autofree gchar          *texture = NULL;
		g_autoptr(LrgMeshData)     mesh = NULL;
		gfloat                     lo[3];
		gfloat                     hi[3];
		gint                       own = -1;
		guint                      layer;

		if (renderer == NULL || !lrg_particle_effect_get_emitter_bounds (effect, i, lo, hi))
			continue;
		g_object_get (component, "layer", &own, NULL);
		layer = own >= 0 ? (guint)own : lrg_particle_system_get_layer (system);
		if (rs != NULL)
			texture = _lrg_pt_find_file (r->tracer, manager, lrg_particle_render_settings_get_texture (rs));
		if (LRG_IS_PARTICLE_MESH_RENDERER (renderer))
		{
			g_autofree gchar *ref = NULL;
			g_autofree gchar *file = NULL;

			if (rs != NULL)
				g_object_get (rs, "mesh", &ref, NULL);
			file = _lrg_pt_find_file (r->tracer, manager, ref);
			added += mesh_particles (r, LRG_PARTICLE_MESH_RENDERER (renderer), system, file, texture, component, layer);
		}
		else if (LRG_IS_PARTICLE_BILLBOARD_RENDERER (renderer))
		{
			LrgParticleBillboardRenderer *br = LRG_PARTICLE_BILLBOARD_RENDERER (renderer);
			guint                         n = lrg_particle_system_get_active_count (system);
			g_autofree gfloat            *v = NULL;
			g_autoptr(LrgMaterial)        material = NULL;

			if (n == 0)
				continue;
			v = g_new (gfloat, (gsize)n * LRG_PARTICLE_BILLBOARD_FLOATS_PER_QUAD);
			n = lrg_particle_billboard_renderer_build (br, system, r->eye, r->up, v, n);
			if (n == 0)
				continue;
			mesh = quads_mesh (v, n);
			material = sprite_material (r, lrg_particle_system_get_blend_mode (system),
			                            lrg_particle_billboard_renderer_get_texture (br), texture, FALSE);
			added += place (r, lrg_path_tracer_add_mesh (r->tracer, mesh), material, NULL, component, PT_PART_FIXED, layer,
			                FALSE);
		}
		else if (LRG_IS_PARTICLE_RIBBON_RENDERER (renderer))
		{
			LrgParticleRibbonRenderer *rr = LRG_PARTICLE_RIBBON_RENDERER (renderer);
			g_autoptr(GArray)          v = g_array_new (FALSE, FALSE, sizeof (gfloat));
			g_autoptr(LrgMaterial)     material = NULL;
			guint                      n = lrg_particle_ribbon_renderer_build (rr, system, r->eye, v);

			if (n == 0)
				continue;
			mesh = quads_mesh ((const gfloat *)(gpointer)v->data, n);
			material = sprite_material (r, lrg_particle_system_get_blend_mode (system),
			                            lrg_particle_ribbon_renderer_get_texture (rr), texture, TRUE);
			added += place (r, lrg_path_tracer_add_mesh (r->tracer, mesh), material, NULL, component, PT_PART_FIXED, layer,
			                FALSE);
		}
		else
			_lrg_path_tracer_leave_out (r->tracer, G_OBJECT_TYPE_NAME (renderer), "an unknown kind of particle");
	}
	g_clear_object (&manager);
	return added;
}

/* ==========================================================================
 * Tile maps
 * ========================================================================== */

static guint
add_tilemap (PtReader     *r,
             LrgComponent *component)
{
	LrgTilemapComponent   *tc = LRG_TILEMAP_COMPONENT (component);
	LrgTileset            *tiles = lrg_tilemap_component_get_tileset (tc);
	GrlTexture            *texture;
	LrgAssetManager       *manager = NULL;
	g_autofree gchar      *file = NULL;
	g_autoptr(LrgMaterial) material = NULL;
	gfloat                 world[16];
	guint                  w = 0;
	guint                  h = 0;
	guint                  added = 0;
	gboolean               dressed;
	guint                  l;
	guint                  x;
	guint                  y;
	guint                  i;

	if (tiles == NULL)
	{
		settle (r, component);
		tiles = lrg_tilemap_component_get_tileset (tc);
	}
	matrix_of (component, world);
	lrg_tilemap_component_get_grid_size (tc, &w, &h);
	texture = tiles != NULL ? lrg_tileset_get_texture (tiles) : NULL;
	material = lrg_material_new ();
	lrg_material_set_base_color (material, 1.0f, 1.0f, 1.0f, 1.0f);
	lrg_material_set_double_sided (material, TRUE);
	lrg_material_set_blend_mode (material, LRG_MATERIAL_BLEND_CUTOUT);
	g_object_get (component, "asset-manager", &manager, NULL);
	if (tiles != NULL)
		file = _lrg_pt_find_file (r->tracer, manager, lrg_tileset_get_image_path (tiles));
	g_clear_object (&manager);
	/* the cells' texture coordinates need the size of the loaded texture */
	dressed = texture != NULL && dress (r, material, LRG_MATERIAL_SLOT_ALBEDO, texture, file);
	if (!dressed)
		_lrg_path_tracer_leave_out (r->tracer, G_OBJECT_TYPE_NAME (component),
		                            "the picture of the tiles: it is not loaded, plain colours are shown");
	for (l = 0; l < lrg_tilemap_component_get_n_layers (tc); l++)
	{
		g_autoptr(LrgMeshData)  mesh = lrg_mesh_data_new ();
		gboolean                shown = TRUE;
		const guint            *cells = lrg_tilemap_component_get_layer_cells (tc, l, &shown);
		gfloat                  z = LRG_TILEMAP_COMPONENT_LAYER_GAP * (gfloat)l;

		if (cells == NULL || !shown)
			continue;
		lrg_mesh_data_set_smooth (mesh, FALSE);
		for (y = 0; y < h; y++)
		{
			for (x = 0; x < w; x++)
			{
				gfloat  xy[8];
				gfloat  uv[8];
				gfloat  xyz[12];
				gfloat  c[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
				guint32 hue;

				if (!lrg_tilemap_component_get_cell_quad (tc, l, x, y, xy, uv))
					continue;
				for (i = 0; i < 4; i++)
				{
					xyz[i * 3u] = xy[i * 2u];
					xyz[i * 3u + 1u] = xy[i * 2u + 1u];
					xyz[i * 3u + 2u] = z;
				}
				if (!dressed)
				{
					hue = lrg_hash_mix (lrg_tile_get_id (cells[(gsize)y * w + x]));
					c[0] = 0.4f + 0.5f * (gfloat)(hue & 255u) / 255.0f;
					c[1] = 0.4f + 0.5f * (gfloat)((hue >> 8) & 255u) / 255.0f;
					c[2] = 0.4f + 0.5f * (gfloat)((hue >> 16) & 255u) / 255.0f;
				}
				add_quad (mesh, xyz, uv, c);
			}
		}
		if (lrg_mesh_data_get_n_triangles (mesh) > 0)
			added += place (r, lrg_path_tracer_add_mesh (r->tracer, mesh), material, world, component, PT_PART_ENTITY,
			                layer_of (component), casts (component));
	}
	return added;
}

/* ==========================================================================
 * Cloth, bent and broken things
 * ========================================================================== */

/* The material of the mesh renderer beside a component, else plain grey. */
static LrgMaterial *
sibling_material (LrgComponent *component)
{
	LrgComponent *source = lrg_entity3d_get_component (lrg_component_get_entity (component),
	                                                   LRG_TYPE_MESH_RENDERER_COMPONENT);
	GObject      *m = source != NULL
	                  ? lrg_mesh_renderer_component_get_effective_material (LRG_MESH_RENDERER_COMPONENT (source)) : NULL;

	if (m != NULL && LRG_IS_MATERIAL (m))
		return LRG_MATERIAL (g_object_ref (m));
	if (m != NULL && LRG_IS_MATERIAL3D (m))
		return lrg_material3d_to_material (LRG_MATERIAL3D (m));
	return lrg_material_new ();
}

static gboolean
sibling_casts (LrgComponent *component)
{
	LrgComponent *source = lrg_entity3d_get_component (lrg_component_get_entity (component),
	                                                   LRG_TYPE_MESH_RENDERER_COMPONENT);

	return source == NULL || lrg_mesh_renderer_component_get_cast_shadows (LRG_MESH_RENDERER_COMPONENT (source));
}

static gboolean
cloth_shape (LrgClothComponent *cc,
             Shape             *out)
{
	LrgCloth         *cloth;
	LrgBoundingBox3D  box;
	guint             np = 0;
	guint             nn = 0;
	const gfloat     *p;
	const gfloat     *n;

	/* asking for the bounds places a cloth that was never stepped */
	(void)lrg_component_get_bounds (LRG_COMPONENT (cc), &box);
	cloth = lrg_cloth_component_get_cloth (cc);
	memset (out, 0, sizeof *out);
	p = cloth != NULL ? lrg_cloth_get_positions (cloth, &np) : NULL;
	if (p == NULL || np < 9u)
		return FALSE;
	n = lrg_cloth_get_normals (cloth, &nn);
	out->n = np / 3u;
	out->positions = g_memdup2 (p, (gsize)np * sizeof (gfloat));
	out->normals = n != NULL && nn == np ? g_memdup2 (n, (gsize)nn * sizeof (gfloat)) : NULL;
	return TRUE;
}

static guint
add_cloth (PtReader     *r,
           LrgComponent *component)
{
	LrgClothComponent      *cc = LRG_CLOTH_COMPONENT (component);
	LrgCloth               *cloth;
	g_autoptr(LrgMeshData)  mesh = NULL;
	g_autoptr(LrgMaterial)  material = NULL;
	const guint32          *indices;
	const gfloat           *uv;
	gfloat                  color[4];
	guint                   n_uv = 0;
	guint                   ni = 0;
	Shape                   shape;

	if (!cloth_shape (cc, &shape))
		return 0;
	cloth = lrg_cloth_component_get_cloth (cc);
	indices = lrg_cloth_get_indices (cloth, &ni);
	uv = lrg_cloth_get_texcoords (cloth, &n_uv);
	mesh = lrg_mesh_data_new_from_triangles (shape.positions, (gsize)shape.n * 3u, indices, ni, NULL);
	if (mesh != NULL && shape.normals != NULL)
		lrg_mesh_data_set_normals (mesh, shape.normals, (gsize)shape.n * 3u);
	if (mesh != NULL && uv != NULL && n_uv == shape.n * 2u)
		lrg_mesh_data_set_uvs (mesh, uv, n_uv);
	shape_clear (&shape);
	if (mesh == NULL)
		return 0;
	g_object_get (component, "color-r", &color[0], "color-g", &color[1], "color-b", &color[2], "color-a", &color[3], NULL);
	material = plain (color);
	lrg_material_set_double_sided (material, TRUE);
	/* the particles are in world space */
	return place (r, lrg_path_tracer_add_mesh (r->tracer, mesh), material, NULL, component, PT_PART_SHAPE_WORLD,
	              layer_of (component), casts (component));
}

/* The entity's matrix without its scale, which the deformable has applied. */
static void
rigid_matrix (LrgComponent *component,
              gfloat       *out)
{
	guint c;
	guint k;

	matrix_of (component, out);
	for (c = 0; c < 3; c++)
	{
		gfloat len = sqrtf (dot3 (out + c * 4u, out + c * 4u));

		for (k = 0; k < 3 && len > 0.0f; k++)
			out[c * 4u + k] /= len;
	}
}

static gboolean
bent_shape (LrgDeformableComponent *dc,
            Shape                  *out)
{
	LrgDeformableMesh *mesh = lrg_deformable_component_get_deformable (dc);
	guint              np = 0;
	guint              nn = 0;
	const gfloat      *p;
	const gfloat      *n;

	memset (out, 0, sizeof *out);
	if (mesh == NULL || lrg_destructible_get_state (LRG_DESTRUCTIBLE (mesh)) == LRG_DESTRUCTIBLE_STATE_DESTROYED)
		return FALSE;
	p = lrg_deformable_mesh_get_positions (mesh, &np);
	n = lrg_deformable_mesh_get_normals (mesh, &nn);
	if (p == NULL || np < 9u)
		return FALSE;
	out->n = np / 3u;
	out->positions = g_memdup2 (p, (gsize)np * sizeof (gfloat));
	out->normals = n != NULL && nn == np ? g_memdup2 (n, (gsize)nn * sizeof (gfloat)) : NULL;
	return TRUE;
}

static guint
add_bent (PtReader     *r,
          LrgComponent *component)
{
	LrgDeformableComponent *dc = LRG_DEFORMABLE_COMPONENT (component);
	g_autoptr(LrgMeshData)  mesh = NULL;
	g_autoptr(LrgMaterial)  material = NULL;
	const guint32          *indices;
	gfloat                  world[16];
	guint                   ni = 0;
	Shape                   shape;

	if (!bent_shape (dc, &shape))
		return 0;
	indices = lrg_deformable_mesh_get_indices (lrg_deformable_component_get_deformable (dc), &ni);
	mesh = lrg_mesh_data_new_from_triangles (shape.positions, (gsize)shape.n * 3u, indices, ni, NULL);
	if (mesh != NULL && shape.normals != NULL)
		lrg_mesh_data_set_normals (mesh, shape.normals, (gsize)shape.n * 3u);
	shape_clear (&shape);
	if (mesh == NULL)
		return 0;
	rigid_matrix (component, world);
	material = sibling_material (component);
	return place (r, lrg_path_tracer_add_mesh (r->tracer, mesh), material, world, component, PT_PART_SHAPE_RIGID,
	              layer_of (component), sibling_casts (component));
}

/* A piece of something broken, about its centre of mass. */
static guint
piece_mesh (PtReader               *r,
            const LrgFractureChunk *chunk)
{
	g_autofree gchar       *key = g_strdup_printf ("piece:%p", (gconstpointer)chunk);
	g_autoptr(LrgMeshData)  mesh = NULL;
	const gfloat           *p;
	const gfloat           *values;
	const guint32          *indices;
	gpointer                known;
	gfloat                  com[3];
	guint                   np = 0;
	guint                   n = 0;
	guint                   ni = 0;
	guint                   id = LRG_PATH_TRACER_INVALID_ID;
	guint                   i;

	if (g_hash_table_lookup_extended (r->shared, key, NULL, &known))
		return GPOINTER_TO_UINT (known);
	p = lrg_fracture_chunk_get_positions (chunk, &np);
	indices = lrg_fracture_chunk_get_indices (chunk, &ni);
	mesh = lrg_mesh_data_new_from_triangles (p, np, indices, ni, NULL);
	if (mesh != NULL)
	{
		gfloat *e = lrg_mesh_data_edit_positions (mesh);

		lrg_fracture_chunk_get_center_of_mass (chunk, com);
		for (i = 0; i < np; i++)
			e[i] -= com[i % 3u];
		values = lrg_fracture_chunk_get_normals (chunk, &n);
		if (values != NULL && n == np)
			lrg_mesh_data_set_normals (mesh, values, n);
		values = lrg_fracture_chunk_get_texcoords (chunk, &n);
		if (values != NULL && n == np / 3u * 2u)
			lrg_mesh_data_set_uvs (mesh, values, n);
		id = lrg_path_tracer_add_mesh (r->tracer, mesh);
	}
	g_hash_table_insert (r->shared, g_steal_pointer (&key), GUINT_TO_POINTER (id));
	return id;
}

/* The pose of piece @index of a broken component. */
static gboolean
piece_matrix (LrgDestructibleComponent *dc,
              guint                     index,
              gfloat                   *out)
{
	static const gfloat one[3] = { 1.0f, 1.0f, 1.0f };
	LrgWorld3D         *world = lrg_component_get_world3d (LRG_COMPONENT (dc));
	LrgDynamicsWorld   *physics = world != NULL ? lrg_world3d_get_physics (world) : NULL;
	guint               body = lrg_destructible_component_get_chunk_body (dc, index);
	gfloat              pos[3];
	gfloat              rot[4];

	if (physics == NULL)
		return FALSE;
	if (lrg_world3d_get_physics_interpolation (world))
	{
		if (!lrg_dynamics_world_get_interpolated_pose (physics, body, pos, rot, NULL))
			return FALSE;
		lrg_math3d_compose_quat (pos, rot, one, out);
		return TRUE;
	}
	return lrg_dynamics_world_get_transform (physics, body, out, NULL);
}

static guint
add_pieces (PtReader     *r,
            LrgComponent *component)
{
	LrgDestructibleComponent *dc = LRG_DESTRUCTIBLE_COMPONENT (component);
	LrgFracture              *fracture = lrg_destructible_component_get_fracture (dc);
	g_autoptr(LrgMaterial)    material = NULL;
	guint                     added = 0;
	guint                     i;

	if (!lrg_destructible_component_is_broken (dc) || fracture == NULL)
		return 0;
	material = sibling_material (component);
	for (i = 0; i < lrg_destructible_component_get_chunk_count (dc); i++)
	{
		const LrgFractureChunk *chunk = lrg_fracture_get_chunk (fracture, i);
		gfloat                  m[16];

		if (chunk != NULL && piece_matrix (dc, i, m))
			added += place (r, piece_mesh (r, chunk), material, m, component, i, layer_of (component),
			                sibling_casts (component));
	}
	return added;
}

/* Piece @index: the chunks, then the shards. */
static const LrgFractureChunk *
rubble_piece (LrgDestructibleMeshComponent *dc,
              guint                         index,
              gfloat                       *out)
{
	LrgDestructibleMesh    *mesh = lrg_destructible_mesh_component_get_destructible (dc);
	guint                   n = lrg_destructible_mesh_get_chunk_count (mesh);
	const LrgFractureChunk *chunk;
	guint                   part = 0;

	if (index < n)
	{
		chunk = lrg_destructible_mesh_get_chunk (mesh, index, &part);
		if (chunk == NULL || part != lrg_destructible_mesh_component_get_part (dc)
		    || !lrg_destructible_mesh_get_chunk_matrix (mesh, index, out))
			return NULL;
		return chunk;
	}
	if (index - n >= lrg_destructible_mesh_get_shard_count (mesh))
		return NULL;
	chunk = lrg_destructible_mesh_get_shard (mesh, index - n, &part, out);
	return part == lrg_destructible_mesh_component_get_part (dc) ? chunk : NULL;
}

static guint
add_rubble (PtReader     *r,
            LrgComponent *component)
{
	LrgDestructibleMeshComponent *dc = LRG_DESTRUCTIBLE_MESH_COMPONENT (component);
	LrgDestructibleMesh          *mesh = lrg_destructible_mesh_component_get_destructible (dc);
	g_autoptr(LrgMaterial)        material = NULL;
	guint                         added = 0;
	guint                         i;

	if (mesh == NULL)
		return 0;
	material = sibling_material (component);
	for (i = 0; i < lrg_destructible_mesh_get_chunk_count (mesh) + lrg_destructible_mesh_get_shard_count (mesh); i++)
	{
		gfloat                  m[16];
		const LrgFractureChunk *chunk = rubble_piece (dc, i, m);

		if (chunk != NULL)
			added += place (r, piece_mesh (r, chunk), material, m, component, i, layer_of (component),
			                sibling_casts (component));
	}
	return added;
}

/* ==========================================================================
 * Voxels
 * ========================================================================== */

static LrgMeshData *
voxel_mesh (LrgVoxelMeshData *data)
{
	LrgMeshData   *mesh;
	const gfloat  *p;
	const gfloat  *v;
	const guint8  *c;
	const guint32 *idx;
	guint          np = 0;
	guint          ni = 0;
	guint          n = 0;

	if (data == NULL || lrg_voxel_mesh_data_is_empty (data))
		return NULL;
	p = lrg_voxel_mesh_data_get_positions (data, &np);
	idx = lrg_voxel_mesh_data_get_indices (data, &ni);
	mesh = lrg_mesh_data_new_from_triangles (p, np, idx, ni, NULL);
	if (mesh == NULL)
		return NULL;
	v = lrg_voxel_mesh_data_get_normals (data, &n);
	if (v != NULL && n == np)
		lrg_mesh_data_set_normals (mesh, v, n);
	v = lrg_voxel_mesh_data_get_texcoords (data, &n);
	if (v != NULL && n == np / 3u * 2u)
		lrg_mesh_data_set_uvs (mesh, v, n);
	c = lrg_voxel_mesh_data_get_colors (data, &n);
	if (c != NULL && n == np / 3u * 4u)
		colors_from_bytes (mesh, c, np / 3u);
	return mesh;
}

static guint
add_voxel_world (PtReader     *r,
                 LrgComponent *component)
{
	LrgVoxelWorldComponent *vc = LRG_VOXEL_WORLD_COMPONENT (component);
	LrgVoxelWorld          *world = lrg_voxel_world_component_get_world (vc);
	LrgVoxelRenderer       *renderer = lrg_voxel_world_component_get_renderer (vc);
	g_autoptr(GArray)       chunks = NULL;
	g_autoptr(LrgMaterial)  solid = NULL;
	g_autoptr(LrgMaterial)  clear = NULL;
	guint                   added = 0;
	guint                   missing = 0;
	gfloat                  s;
	guint                   i;
	guint                   k;

	if (world == NULL || renderer == NULL)
		return 0;
	/* chunks nobody has drawn yet are meshed here, all of them; a world that
	 * streams in while the game runs is shown as far as it has come */
	if (!lrg_voxel_renderer_is_meshing_idle (renderer)
	    && (!IsWindowReady () || lrg_voxel_world_component_get_streamer (vc) == NULL))
	{
		guint budget = lrg_voxel_renderer_get_mesh_budget (renderer);
		guint workers = lrg_voxel_renderer_get_mesh_workers (renderer);

		lrg_voxel_renderer_set_mesh_workers (renderer, 0);
		lrg_voxel_renderer_set_mesh_budget (renderer, G_MAXUINT);
		lrg_voxel_renderer_update (renderer, r->eye[0], r->eye[1], r->eye[2]);
		lrg_voxel_renderer_set_mesh_budget (renderer, budget);
		lrg_voxel_renderer_set_mesh_workers (renderer, workers);
	}
	solid = lrg_material_new ();
	lrg_material_set_base_color (solid, 1.0f, 1.0f, 1.0f, 1.0f);
	lrg_material_set_blend_mode (solid, LRG_MATERIAL_BLEND_CUTOUT);
	clear = lrg_material_new ();
	lrg_material_set_base_color (clear, 1.0f, 1.0f, 1.0f, 1.0f);
	lrg_material_set_blend_mode (clear, LRG_MATERIAL_BLEND_ALPHA);
	lrg_material_set_double_sided (clear, TRUE);
	{
		LrgVoxelBlockRegistry *registry = lrg_voxel_mesher_get_registry (lrg_voxel_renderer_get_mesher (renderer));
		const gchar           *atlas = registry != NULL ? lrg_voxel_block_registry_get_atlas (registry, NULL, NULL) : NULL;
		g_autofree gchar      *file = _lrg_pt_find_file (r->tracer, NULL, atlas);

		if (lrg_voxel_renderer_get_texture_array (renderer))
			_lrg_path_tracer_leave_out (r->tracer, G_OBJECT_TYPE_NAME (component),
			                            "block textures of the texture-array mode: plain colours are shown");
		else if (file != NULL)
		{
			(void)dress (r, solid, LRG_MATERIAL_SLOT_ALBEDO, NULL, file);
			(void)dress (r, clear, LRG_MATERIAL_SLOT_ALBEDO, NULL, file);
		}
	}
	s = lrg_voxel_world_get_voxel_size (world);
	chunks = lrg_voxel_world_get_chunk_coords (world);
	for (i = 0; chunks != NULL && i + 2u < chunks->len; i += 3u)
	{
		gint              c[3];
		gfloat            m[16];
		LrgVoxelMeshData *part[2] = { NULL, NULL };

		for (k = 0; k < 3; k++)
			c[k] = g_array_index (chunks, gint, i + k);
		if (!lrg_voxel_renderer_get_chunk_mesh (renderer, c[0], c[1], c[2], &part[0], &part[1]))
		{
			missing++;
			continue;
		}
		lrg_math3d_identity (m);
		m[0] = m[5] = m[10] = s;
		lrg_voxel_renderer_get_chunk_offset (renderer, c[0], c[1], c[2], &m[12]);
		for (k = 0; k < 2; k++)
		{
			g_autoptr(LrgMeshData) mesh = voxel_mesh (part[k]);

			if (mesh != NULL)
				added += place (r, lrg_path_tracer_add_mesh (r->tracer, mesh), k == 0 ? solid : clear, m, component,
				                PT_PART_FIXED, layer_of (component), k == 0 && casts (component));
		}
	}
	/* empty chunks have no mesh either */
	if (missing > 0 && !lrg_voxel_renderer_is_meshing_idle (renderer))
		_lrg_path_tracer_leave_out (r->tracer, G_OBJECT_TYPE_NAME (component), "chunks that are still being meshed");
	return added;
}

static guint
add_voxel_model (PtReader     *r,
                 LrgComponent *component)
{
	LrgVoxelModelComponent     *vc = LRG_VOXEL_MODEL_COMPONENT (component);
	LrgVoxelModel              *model = lrg_voxel_model_component_get_model (vc);
	LrgSkinnedMesh             *skin = _lrg_voxel_model_component_get_skinned (vc);
	g_autoptr(LrgVoxelMeshData) data = NULL;
	g_autoptr(LrgMeshData)      mesh = NULL;
	g_autoptr(LrgMaterial)      material = NULL;
	gfloat                      world[16];

	if (model == NULL)
	{
		_lrg_path_tracer_leave_out (r->tracer, G_OBJECT_TYPE_NAME (component), "it has no model");
		return 0;
	}
	matrix_of (component, world);
	if (skin != NULL)
	{
		Shape shape;
		guint id;

		memset (&shape, 0, sizeof shape);
		if (!skin_shape (skin, NULL, 0, &shape))
			return 0;
		id = skin_mesh (r, skin, &shape);
		shape_clear (&shape);
		return place (r, id, NULL, world, component, PT_PART_SHAPE, layer_of (component), TRUE);
	}
	data = lrg_voxel_mesh_data_new ();
	lrg_voxel_model_mesh (model, lrg_voxel_model_component_get_frame (vc), NULL, data, data);
	mesh = voxel_mesh (data);
	if (mesh == NULL)
		return 0;
	material = lrg_material_new ();
	lrg_material_set_base_color (material, 1.0f, 1.0f, 1.0f, 1.0f);
	return place (r, lrg_path_tracer_add_mesh (r->tracer, mesh), material, world, component, PT_PART_ENTITY,
	              layer_of (component), casts (component));
}

/* ==========================================================================
 * Decals
 * ========================================================================== */

/* A decal as numbers; its textures from the window or their files. */
static void
add_decal (PtReader          *r,
           LrgDecal          *decal,
           LrgDecalComponent *component,
           guint32            receivers)
{
	PtDecal      d;
	const gchar *paths[3] = { NULL, NULL, NULL };
	GrlTexture  *textures[3];
	gfloat       lo[3];
	gfloat       hi[3];
	gfloat       cs;
	gint         k;

	if (!lrg_decal_get_enabled (decal))
		return;
	memset (&d, 0, sizeof d);
	{
		gfloat m[16];

		lrg_decal_get_transform (decal, m);
		if (!_lrg_pt_invert (m, d.inv))
			return;
		/* the rows of the inverse: where a coordinate grows (the shader) */
		for (k = 0; k < 3; k++)
		{
			d.x[k] = d.inv[k * 4];
			d.up[k] = d.inv[k * 4 + 1];
			d.z[k] = d.inv[k * 4 + 2];
		}
	}
	normalize3 (d.x);
	normalize3 (d.up);
	normalize3 (d.z);
	lrg_decal_get_color (decal, d.color);
	d.opacity = lrg_decal_get_opacity (decal);
	cs = lrg_decal_get_fade_angle (decal) * BAKE_PI / 180.0f;
	d.fade_start = cosf (cs);
	d.fade_end = cosf (MIN (cs + lrg_decal_get_fade_width (decal) * BAKE_PI / 180.0f, BAKE_PI));
	d.depth_fade = lrg_decal_get_depth_fade (decal);
	d.blend = (gint)lrg_decal_get_blend (decal);
	d.channels = (guint)lrg_decal_get_channels (decal);
	d.normal_strength = lrg_decal_get_normal_strength (decal);
	d.roughness = lrg_decal_get_roughness (decal);
	d.metallic = lrg_decal_get_metallic (decal);
	lrg_decal_get_uv_rect (decal, d.rect);
	d.order = lrg_decal_get_sort_order (decal);
	d.layers = lrg_decal_get_layer_mask (decal) & receivers;
	lrg_decal_get_world_bounds (decal, lo, hi);
	memcpy (d.box, lo, sizeof lo);
	memcpy (d.box + 3, hi, sizeof hi);
	for (k = 0; k < 6; k++)
		if (!isfinite (d.box[k]))
			return;

	textures[0] = lrg_decal_get_albedo_texture (decal);
	textures[1] = lrg_decal_get_normal_texture (decal);
	textures[2] = lrg_decal_get_orm_texture (decal);
	if (component != NULL)
	{
		paths[0] = lrg_decal_component_get_albedo_path (component);
		paths[1] = lrg_decal_component_get_normal_path (component);
		paths[2] = lrg_decal_component_get_orm_path (component);
	}
	for (k = 0; k < 3; k++)
	{
		LrgAssetManager  *manager = component != NULL ? lrg_decal_component_get_asset_manager (component) : NULL;
		g_autofree gchar *file = component != NULL ? _lrg_pt_find_file (r->tracer, manager, paths[k]) : NULL;

		if (textures[k] == NULL && paths[k] == NULL)
			continue;
		d.tex[k] = _lrg_path_tracer_load_texture (r->tracer, textures[k], file_shown (manager, paths[k], textures[k], file));
		if (d.tex[k] == NULL)
		{
			_lrg_path_tracer_leave_out (r->tracer, "LrgDecal", "a texture that cannot be read");
			/* a plain square of paint would be worse than nothing */
			if (k == 0)
				return;
		}
	}
	_lrg_path_tracer_add_decal (r->tracer, &d);
}

static void
add_decals (PtReader *r)
{
	LrgDecalSet           *set = lrg_decal_component_get_world_set (r->world);
	g_autoptr(GPtrArray)   comps = components (r, LRG_TYPE_DECAL_COMPONENT);
	g_autoptr(GHashTable)  owner = g_hash_table_new (NULL, NULL);
	guint32                receivers = lrg_decal_set_get_receiver_layers (set);
	guint                  i;

	for (i = 0; i < comps->len; i++)
	{
		LrgDecalComponent *dc = g_ptr_array_index (comps, i);

		lrg_decal_component_sync (dc);
		g_hash_table_insert (owner, lrg_decal_component_get_decal (dc), dc);
		if (_lrg_pt_is_shown (LRG_COMPONENT (dc)))
			add_decal (r, lrg_decal_component_get_decal (dc), dc, receivers);
	}
	/* and the ones the game put into the world's set itself */
	for (i = 0; i < lrg_decal_set_get_count (set); i++)
	{
		LrgDecal *decal = lrg_decal_set_get_decal (set, i);

		if (!g_hash_table_contains (owner, decal))
			add_decal (r, decal, NULL, receivers);
	}
}

/* ==========================================================================
 * Water
 * ========================================================================== */

/* Turns the light @surface loses per unit into the display colour (@color,
 * else left alone) white light has after the distance returned. */
static gfloat
absorption_color (LrgWaterSurface *surface,
                  gfloat          *color)
{
	gfloat lost[3];
	gfloat top;
	guint  k;

	lrg_water_surface_get_absorption (surface, &lost[0], &lost[1], &lost[2]);
	top = MAX (lost[0], MAX (lost[1], lost[2]));
	if (top <= 0.0f)
		return 2.0f;
	for (k = 0; k < 3; k++)
		color[k] = powf (expf (-lost[k] / top), 1.0f / 2.2f);
	return 1.0f / top;
}

/* The still surface of a river or lake: cells with their centre inside the
 * outline, as in real time.  Finding them takes far longer than moving
 * them, so a body keeps its own until it changes. */
typedef struct
{
	gchar   *key;
	guint    n;
	gfloat  *rest;       /* x, y, z in the space of the body */
	gfloat  *shore;      /* 1 at the edge .. 0 where the foam ends */
	GArray  *indices;    /* guint32 */
} Stream;

static void
stream_free (gpointer data)
{
	Stream *s = data;

	g_free (s->key);
	g_free (s->rest);
	g_free (s->shore);
	g_array_unref (s->indices);
	g_free (s);
}

static Stream *
stream_new (LrgWaterBody *body,
            const gfloat *lo,
            const gfloat *hi,
            gfloat        cell)
{
	Stream            *s = g_new0 (Stream, 1);
	g_autoptr(GArray)  rest = g_array_new (FALSE, FALSE, 3 * sizeof (gfloat));
	g_autoptr(GArray)  shore = g_array_new (FALSE, FALSE, sizeof (gfloat));
	guint              nx = MAX (1u, (guint)ceilf ((hi[0] - lo[0]) / cell));
	guint              nz = MAX (1u, (guint)ceilf ((hi[2] - lo[2]) / cell));
	g_autofree guint32 *row0 = g_new (guint32, nx + 1u);
	g_autofree guint32 *row1 = g_new (guint32, nx + 1u);
	gfloat             foam_width = 0.0f;
	guint              i;
	guint              j;
	guint              k;

	lrg_water_body_get_foam (body, &foam_width, NULL);
	s->indices = g_array_new (FALSE, FALSE, sizeof (guint32));
	for (i = 0; i <= nx; i++)
		row0[i] = row1[i] = G_MAXUINT32;
	for (j = 0; j < nz; j++)
	{
		for (i = 0; i < nx; i++)
		{
			gfloat  level;
			guint32 id[4];
			guint32 tri[6];

			if (!lrg_water_body_contains (body, lo[0] + ((gfloat)i + 0.5f) * cell, lo[2] + ((gfloat)j + 0.5f) * cell,
			                              &level))
				continue;
			for (k = 0; k < 4; k++)
			{
				guint    ci = i + (k & 1u);
				guint    cj = j + (k >> 1);
				guint32 *slot = (cj == j ? row0 : row1) + ci;

				if (*slot == G_MAXUINT32)
				{
					gfloat p[3];
					gfloat edge = 0.0f;
					gfloat near_edge = 0.0f;

					p[0] = lo[0] + (gfloat)ci * cell;
					p[2] = lo[2] + (gfloat)cj * cell;
					(void)lrg_water_body_contains (body, p[0], p[2], &level);
					p[1] = level;
					_lrg_water_body_get_edge (body, p[0], p[2], &edge);
					if (foam_width > 0.0f)
						near_edge = 1.0f - CLAMP (edge / foam_width, 0.0f, 1.0f);
					*slot = rest->len;
					g_array_append_vals (rest, p, 1);
					g_array_append_val (shore, near_edge);
				}
				id[k] = *slot;
			}
			/* seen from above against the clock */
			tri[0] = id[0];
			tri[1] = id[2];
			tri[2] = id[3];
			tri[3] = id[0];
			tri[4] = id[3];
			tri[5] = id[1];
			g_array_append_vals (s->indices, tri, 6);
		}
		memcpy (row0, row1, (gsize)(nx + 1u) * sizeof (guint32));
		for (i = 0; i <= nx; i++)
			row1[i] = G_MAXUINT32;
	}
	s->n = rest->len;
	s->rest = (gfloat *)(gpointer)g_array_free (g_steal_pointer (&rest), FALSE);
	s->shore = (gfloat *)(gpointer)g_array_free (g_steal_pointer (&shore), FALSE);
	return s;
}

#define STREAM_RUN (4096u)

typedef struct
{
	const Stream    *stream;
	LrgWaterSurface *waves;
	const gfloat    *at;
	gfloat           time;
	gfloat           rise;
	gfloat          *pos;
	gfloat          *nrm;
	gfloat          *uv;
	gfloat          *col;
} StreamMove;

/* Moves a run of vertices as the vertex shader does.  The way to the shore
 * and the height of the waves go along for the foam. */
static void
move_stream (guint    run,
             gpointer data)
{
	StreamMove *m = data;
	guint       v;

	for (v = run * STREAM_RUN; v < MIN ((run + 1u) * STREAM_RUN, m->stream->n); v++)
	{
		const gfloat *p = m->stream->rest + (gsize)v * 3u;
		gfloat       *o = m->pos + (gsize)v * 3u;
		gfloat        x = p[0] + m->at[0];
		gfloat        z = p[2] + m->at[2];
		gfloat        off[3];

		lrg_water_surface_evaluate (m->waves, x, z, m->time, off, m->nrm + (gsize)v * 3u);
		o[0] = x + off[0];
		o[1] = p[1] + m->at[1] + off[1];
		o[2] = z + off[2];
		m->uv[(gsize)v * 2u] = m->rise > 1e-4f ? CLAMP (off[1] / m->rise, -1.0f, 1.0f) : 0.0f;
		m->uv[(gsize)v * 2u + 1u] = 0.0f;
		m->col[(gsize)v * 4u] = m->col[(gsize)v * 4u + 1u] = m->col[(gsize)v * 4u + 2u] = 1.0f;
		m->col[(gsize)v * 4u + 3u] = m->stream->shore[v];
	}
}

/*
 * The surface of a river or of a lake with an outline: a mesh in cells of
 * an eighth of the shortest wave in clear water that is open below, where
 * the bed closes it.
 */
static LrgMeshData *
stream_mesh (LrgWaterBody    *body,
             LrgWaterSurface *waves,
             const gfloat    *at,
             gfloat           time)
{
	Stream            *s;
	StreamMove         m;
	LrgMeshData       *mesh;
	g_autofree gchar  *text = NULL;
	g_autofree gchar  *key = NULL;
	gfloat             lo[3];
	gfloat             hi[3];
	gfloat             cell = lrg_water_body_get_cell_size (body);
	guint              n_own = lrg_water_surface_get_wave_count (waves);
	guint              n = n_own + lrg_water_surface_get_n_extra_waves (waves);
	guint              i;

	if (!lrg_water_body_get_bounds (body, lo, hi))
		return NULL;
	for (i = 0; i < n && lrg_water_surface_get_max_height (waves) > 0.0f; i++)
	{
		LrgWaterWave w;

		if (!(i < n_own ? lrg_water_surface_get_wave (waves, i, &w)
		      : lrg_water_surface_get_extra_wave (waves, i - n_own, &w)))
			continue;
		if (w.amplitude > 0.0f && w.wavelength > 0.0f)
			cell = MIN (cell, w.wavelength / 8.0f);
	}
	/* no finer than a long river can bear */
	cell = MAX (cell, sqrtf (MAX (hi[0] - lo[0], 0.1f) * MAX (hi[2] - lo[2], 0.1f) / (gfloat)STREAM_MAX));

	text = lrg_water_body_to_data (body, NULL, NULL);
	key = g_strdup_printf ("%.9g:%s", (gdouble)cell, text != NULL ? text : "");
	s = g_object_get_data (G_OBJECT (body), "lrg-path-tracer-stream");
	if (s == NULL || strcmp (s->key, key) != 0)
	{
		s = stream_new (body, lo, hi, cell);
		s->key = g_steal_pointer (&key);
		g_object_set_data_full (G_OBJECT (body), "lrg-path-tracer-stream", s, stream_free);
	}
	if (s->n == 0)
		return NULL;

	m.stream = s;
	m.waves = waves;
	m.at = at;
	m.time = time;
	m.rise = lrg_water_surface_get_max_height (waves);
	m.pos = g_new (gfloat, (gsize)s->n * 3u);
	m.nrm = g_new (gfloat, (gsize)s->n * 3u);
	m.uv = g_new (gfloat, (gsize)s->n * 2u);
	m.col = g_new (gfloat, (gsize)s->n * 4u);
	_lrg_pt_parallel ((s->n + STREAM_RUN - 1u) / STREAM_RUN, MAX ((guint)g_get_num_processors (), 1u), move_stream, &m);
	mesh = lrg_mesh_data_new_from_triangles (m.pos, (gsize)s->n * 3u, (const guint32 *)(gpointer)s->indices->data,
	                                         s->indices->len, NULL);
	if (mesh != NULL)
	{
		lrg_mesh_data_set_normals (mesh, m.nrm, (gsize)s->n * 3u);
		lrg_mesh_data_set_uvs (mesh, m.uv, (gsize)s->n * 2u);
		lrg_mesh_data_set_colors (mesh, m.col, (gsize)s->n * 4u);
	}
	g_free (m.pos);
	g_free (m.nrm);
	g_free (m.uv);
	g_free (m.col);
	return mesh;
}

static guint
add_water (PtReader     *r,
           LrgComponent *component)
{
	LrgWaterComponent          *wc = LRG_WATER_COMPONENT (component);
	LrgWaterSurface            *surface = lrg_water_component_get_surface (wc);
	LrgBoundingBox3D            box;
	LrgWaterBody               *body;
	LrgWaterWave                extra[LRG_WATER_SURFACE_MAX_EXTRA_WAVES];
	g_autoptr(LrgWaterSurface)  waves = NULL;
	guint                       n_extra;
	GrlColor                    shallow;
	GrlColor                    deep;
	GrlColor                    foam;
	gfloat                      at[3];
	gfloat                      lo[3];
	gfloat                      hi[3];
	gfloat                      a[3];
	gfloat                      b[3];
	gfloat                      absorption;
	gfloat                      time = lrg_water_component_get_time (wc);
	PtDetail                    detail;
	guint                       added = 0;
	guint                       k;

	/* asking for the bounds loads the body */
	(void)lrg_component_get_bounds (component, &box);
	body = lrg_water_component_get_body (wc);
	if (body == NULL || !lrg_water_body_get_bounds (body, lo, hi))
	{
		_lrg_path_tracer_leave_out (r->tracer, G_OBJECT_TYPE_NAME (component), "its outline has too few points");
		return 0;
	}
	lrg_entity3d_get_world_position (lrg_component_get_entity (component), at);
	waves = lrg_water_surface_new ();
	lrg_water_body_apply_to_surface (body, waves);
	n_extra = lrg_water_surface_get_n_extra_waves (surface);
	for (k = 0; k < n_extra; k++)
		lrg_water_surface_get_extra_wave (surface, k, &extra[k]);
	lrg_water_surface_set_extra_waves (waves, extra, n_extra);
	lrg_water_body_get_colors (body, &shallow, &deep, &foam);
	a[0] = (gfloat)shallow.r / 255.0f;
	a[1] = (gfloat)shallow.g / 255.0f;
	a[2] = (gfloat)shallow.b / 255.0f;
	b[0] = (gfloat)deep.r / 255.0f;
	b[1] = (gfloat)deep.g / 255.0f;
	b[2] = (gfloat)deep.b / 255.0f;
	absorption = absorption_color (surface, a);
	_lrg_pt_detail_init (&detail, surface, time);
	lrg_water_body_get_foam (body, &detail.foam_width, NULL);
	detail.foam[0] = to_linear ((gfloat)foam.r / 255.0f);
	detail.foam[1] = to_linear ((gfloat)foam.g / 255.0f);
	detail.foam[2] = to_linear ((gfloat)foam.b / 255.0f);

	if (lrg_water_body_get_shape (body) == LRG_WATER_BODY_PLANE)
	{
		g_autoptr(LrgPathTracerWater) water = lrg_path_tracer_water_new (at[1] + lrg_water_body_get_level (body));

		lrg_path_tracer_water_set_bounds (water, at[0] + lo[0], at[2] + lo[2], at[0] + hi[0], at[2] + hi[2]);
		lrg_path_tracer_water_add_surface_waves (water, waves);
		g_object_set (water, "time", time, NULL);
		lrg_path_tracer_water_set_color (water, a, absorption, b);
		_lrg_pt_water_set_detail (water, &detail);
		_lrg_pt_water_set_layers (water, LRG_RENDER_LAYERS_BIT (layer_of (component)));
		lrg_path_tracer_add_water (r->tracer, water);
	}
	else
	{
		g_autoptr(LrgMeshData) mesh = stream_mesh (body, waves, at, time);
		g_autoptr(LrgMaterial) material = lrg_material_new ();

		for (k = 0; k < 3; k++)
			b[k] = to_linear (b[k]);
		lrg_material_set_base_color (material, 1.0f, 1.0f, 1.0f, 1.0f);
		lrg_material_set_transmission (material, 1.0f);
		lrg_material_set_roughness (material, 0.0f);
		lrg_material_set_metallic (material, 0.0f);
		lrg_material_set_ior (material, 1.33f);
		lrg_material_set_double_sided (material, TRUE);
		lrg_material_set_attenuation_color (material, a[0], a[1], a[2]);
		lrg_material_set_attenuation_distance (material, absorption);
		_lrg_pt_material_set_water (material, b, &detail);
		if (mesh != NULL)
			added = place (r, lrg_path_tracer_add_mesh (r->tracer, mesh), material, NULL, component, PT_PART_FIXED,
			               layer_of (component), TRUE);
		else
			_lrg_path_tracer_leave_out (r->tracer, G_OBJECT_TYPE_NAME (component), "its outline holds no cell");
	}
	g_clear_pointer (&detail.map, _lrg_pt_texture_unref);
	return added;
}

/* ==========================================================================
 * Everything else that draws
 * ========================================================================== */

/* The material of a render item. */
static LrgMaterial *
item_material (PtReader            *r,
               const LrgRenderItem *item)
{
	LrgMaterial *m;

	if (item->material != NULL && LRG_IS_MATERIAL (item->material))
		m = LRG_MATERIAL (g_object_ref (item->material));
	else
	{
		m = item->material != NULL && LRG_IS_MATERIAL3D (item->material)
		    ? lrg_material3d_to_material (LRG_MATERIAL3D (item->material)) : lrg_material_new ();
		lrg_material_set_base_color (m, item->color[0], item->color[1], item->color[2], item->color[3]);
		if (item->flags & LRG_RENDER_ITEM_FLAG_TRANSPARENT)
			lrg_material_set_blend_mode (m, LRG_MATERIAL_BLEND_ALPHA);
		else if (item->flags & LRG_RENDER_ITEM_FLAG_CUTOUT)
			lrg_material_set_blend_mode (m, LRG_MATERIAL_BLEND_CUTOUT);
		if (item->flags & LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED)
			lrg_material_set_double_sided (m, TRUE);
		if (item->flags & LRG_RENDER_ITEM_FLAG_UNLIT)
			lrg_material_set_shading_model (m, LRG_SHADING_MODEL_UNLIT);
		if (item->texture != NULL && GRL_IS_TEXTURE (item->texture))
			(void)dress (r, m, LRG_MATERIAL_SLOT_ALBEDO, GRL_TEXTURE (item->texture), NULL);
	}
	return m;
}

static guint
add_item (PtReader            *r,
          const LrgRenderItem *item,
          LrgComponent        *component)
{
	static const gfloat     uv[8] = { 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f };
	g_autoptr(LrgMaterial)  material = NULL;
	g_autoptr(LrgMeshData)  mesh = NULL;
	gboolean                shadows = (item->flags & LRG_RENDER_ITEM_FLAG_CAST_SHADOW) != 0;
	guint                   id = LRG_PATH_TRACER_INVALID_ID;
	guint                   made;

	/* the thing itself casts the shadows here */
	if (item->flags & LRG_RENDER_ITEM_FLAG_SHADOW_ONLY)
		return 0;
	switch (item->kind)
	{
	case LRG_RENDER_ITEM_PRIMITIVE:
	{
		g_autoptr(LrgUvMesh) shape = lrg_uv_mesh_new_primitive (item->primitive, item->params);

		mesh = shape != NULL ? lrg_mesh_data_new_from_uv_mesh (shape) : NULL;
		break;
	}
	case LRG_RENDER_ITEM_MESH:
		if (item->mesh != NULL && GRL_IS_MESH (item->mesh))
			mesh = lrg_mesh_data_new_from_mesh (GRL_MESH (item->mesh), NULL);
		break;
	case LRG_RENDER_ITEM_MODEL:
		if (item->model == NULL || !GRL_IS_MODEL (item->model))
			break;
		id = _lrg_pt_model_mesh (r, GRL_MODEL (item->model), item->mesh_index);
		if (item->material == NULL && id != LRG_PATH_TRACER_INVALID_ID)
		{
			made = place (r, id, NULL, item->world_matrix, component, PT_PART_FIXED, item->layer, shadows);
			if (made > 0)
				tint_last (r, item->color);
			return made;
		}
		break;
	case LRG_RENDER_ITEM_BILLBOARD:
	{
		gfloat xyz[12];
		gfloat hw = (item->params[0] > 0.0f ? item->params[0] : 1.0f) * 0.5f;
		gfloat hh = (item->params[1] > 0.0f ? item->params[1] : hw * 2.0f) * 0.5f;
		gfloat right[3];
		gfloat up[3];
		gint   k;

		memcpy (right, r->right, sizeof right);
		memcpy (up, r->up, sizeof up);
		if ((gint)item->params[2] == LRG_BILLBOARD_MODE_AXIS_Y)
		{
			right[1] = 0.0f;
			normalize3 (right);
			up[0] = up[2] = 0.0f;
			up[1] = 1.0f;
		}
		for (k = 0; k < 3; k++)
		{
			xyz[k] = item->world_matrix[12 + k] - right[k] * hw + up[k] * hh;
			xyz[3 + k] = item->world_matrix[12 + k] - right[k] * hw - up[k] * hh;
			xyz[6 + k] = item->world_matrix[12 + k] + right[k] * hw - up[k] * hh;
			xyz[9 + k] = item->world_matrix[12 + k] + right[k] * hw + up[k] * hh;
		}
		mesh = lrg_mesh_data_new ();
		lrg_mesh_data_set_smooth (mesh, FALSE);
		add_quad (mesh, xyz, uv, NULL);
		material = item_material (r, item);
		if (item->material == NULL)
			lrg_material_set_shading_model (material, LRG_SHADING_MODEL_UNLIT);
		return place (r, lrg_path_tracer_add_mesh (r->tracer, mesh), material, NULL, component, PT_PART_FIXED, item->layer,
		              shadows);
	}
	case LRG_RENDER_ITEM_CUSTOM:
	default:
		_lrg_path_tracer_leave_out (r->tracer, G_OBJECT_TYPE_NAME (component), "it draws with its own GPU code");
		return 0;
	}
	if (mesh != NULL)
		id = lrg_path_tracer_add_mesh (r->tracer, mesh);
	if (id == LRG_PATH_TRACER_INVALID_ID)
	{
		_lrg_path_tracer_leave_out (r->tracer, G_OBJECT_TYPE_NAME (component), "no geometry in CPU memory");
		return 0;
	}
	material = item_material (r, item);
	return place (r, id, material, item->world_matrix, component, PT_PART_FIXED, item->layer, shadows);
}

/* What a component of the game submits for drawing. */
static guint
add_other (PtReader     *r,
           LrgComponent *component)
{
	LrgComponentClass *klass = LRG_COMPONENT_GET_CLASS (component);
	LrgRenderList     *list;
	guint              added = 0;
	guint              c;
	guint              i;

	if (klass->collect_render == NULL)
		return 0;
	list = lrg_render_list_new ();
	lrg_render_list_set_view (list, r->eye, LRG_RENDER_LAYERS_MASK_ALL, NULL);
	klass->collect_render (component, list);
	for (c = LRG_RENDER_CATEGORY_OPAQUE; c <= LRG_RENDER_CATEGORY_TRANSPARENT; c++)
		for (i = 0; i < lrg_render_list_get_n_items (list, (LrgRenderCategory)c); i++)
			added += add_item (r, lrg_render_list_get_item (list, (LrgRenderCategory)c, i), component);
	lrg_render_list_unref (list);
	return added;
}

/* ==========================================================================
 * The world
 * ========================================================================== */

typedef guint (*ReadFunc) (PtReader *r, LrgComponent *component);

static guint
add_foliage_component (PtReader     *r,
                       LrgComponent *component)
{
	LrgFoliageComponent *fc = LRG_FOLIAGE_COMPONENT (component);

	return add_foliage (r, lrg_foliage_component_get_foliage_set (fc), lrg_foliage_component_get_terrain (fc), component,
	                    _lrg_foliage_component_get_time (component));
}

/* ==========================================================================
 * Landscapes
 * ========================================================================== */

/* trees further away than this are few pixels in a picture */
#define LAND_TREES_REACH (1100.0f)

static void
wear (PtReader        *r,
      LrgMaterial     *material,
      LrgMaterialSlot  slot,
      const gchar     *name,
      GrlImage        *image)
{
	g_autofree gchar *full = g_strdup_printf ("%s:%d", name, (gint)slot);
	PtTexture        *t = _lrg_path_tracer_load_image (r->tracer, full, image);

	if (t == NULL)
		return;
	_lrg_path_tracer_set_texture (r->tracer, material, slot, t);
	_lrg_pt_texture_unref (t);
}

/* One square of the ground, kept as long as the eye stays near. */
static guint
land_ground (PtReader          *r,
             const LandData    *land,
             LrgLandscape      *document,
             LandGrounds      **grounds,
             const gchar       *name,
             gfloat             wetness,
             const gfloat      *middle,
             guint              part)
{
	static const LrgMaterialSlot slots[3] = { LRG_MATERIAL_SLOT_ALBEDO, LRG_MATERIAL_SLOT_NORMAL, LRG_MATERIAL_SLOT_ORM };
	g_autoptr(LrgMeshData)       mesh = NULL;
	g_autoptr(LrgMaterial)       material = NULL;
	GrlImage                    *images[3] = { NULL, NULL, NULL };
	guint                        id = _lrg_path_tracer_recall_mesh (r->tracer, name, "");
	guint                        k;

	if (id != LRG_PATH_TRACER_INVALID_ID)
		return id;
	if (*grounds == NULL)
		*grounds = _lrg_landscape_load_grounds (document);
	mesh = _lrg_landscape_trace_ground (land, *grounds, wetness, middle, part, images);
	id = lrg_path_tracer_add_mesh (r->tracer, mesh);
	material = lrg_material_new ();
	lrg_material_set_metallic (material, 1.0f);
	lrg_material_set_roughness (material, 1.0f);
	for (k = 0; k < G_N_ELEMENTS (slots); k++)
	{
		wear (r, material, slots[k], name, images[k]);
		g_object_unref (images[k]);
	}
	_lrg_path_tracer_clamp_images (r->tracer, material);
	if (id != LRG_PATH_TRACER_INVALID_ID)
	{
		lrg_path_tracer_set_mesh_material (r->tracer, id, 0, G_OBJECT (material));
		_lrg_path_tracer_name_mesh (r->tracer, id, name, "", PT_KEEP_SPOT);
	}
	return id;
}

/* One individual of a tree in one detail. */
static guint
land_tree (PtReader        *r,
           const TreeModel *model,
           guint            variant,
           guint            detail)
{
	g_autofree gchar      *name = g_strdup_printf ("tree:%s:%u:%u", model->name, variant, detail);
	g_autofree gchar      *pictures = g_strdup_printf ("tree:%s", model->name);
	g_autoptr(LrgMaterial) bark = NULL;
	g_autoptr(LrgMaterial) leaves = NULL;
	g_autoptr(GrlImage)    color = NULL;
	g_autoptr(GrlImage)    normal = NULL;
	guint                  id = _lrg_path_tracer_recall_mesh (r->tracer, name, "");

	if (id != LRG_PATH_TRACER_INVALID_ID)
		return id;
	id = lrg_path_tracer_add_mesh (r->tracer, model->mesh[variant][detail]);
	if (id == LRG_PATH_TRACER_INVALID_ID)
		return id;
	color = grl_image_new_from_pixels ((gint)model->size, (gint)model->size, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, model->color);
	bark = lrg_material_new ();
	lrg_material_set_roughness (bark, 0.9f);
	wear (r, bark, LRG_MATERIAL_SLOT_ALBEDO, pictures, color);
	leaves = lrg_material_new ();
	lrg_material_set_roughness (leaves, 0.8f);
	lrg_material_set_translucency (leaves, model->translucency);
	lrg_material_set_translucency_color (leaves, model->glow[0], model->glow[1], model->glow[2]);
	lrg_material_set_double_sided (leaves, TRUE);
	lrg_material_set_blend_mode (leaves, LRG_MATERIAL_BLEND_CUTOUT);
	lrg_material_set_alpha_cutoff (leaves, 0.45f);
	wear (r, leaves, LRG_MATERIAL_SLOT_ALBEDO, pictures, color);
	lrg_path_tracer_set_mesh_material (r->tracer, id, 0, G_OBJECT (bark));
	lrg_path_tracer_set_mesh_material (r->tracer, id, 1, G_OBJECT (leaves));
	_lrg_path_tracer_name_mesh (r->tracer, id, name, "", PT_KEEP_LONG);
	return id;
}

static guint
add_landscape (PtReader     *r,
               LrgComponent *component)
{
	LrgLandscape  *document = NULL;
	LandData      *land = _lrg_landscape_component_get_land (LRG_LANDSCAPE_COMPONENT (component), &document);
	LandGrounds   *grounds = NULL;
	const guint    layer = layer_of (component);
	LrgEntity3D   *entity = lrg_component_get_entity (component);
	LrgWorld3D    *around = entity != NULL ? lrg_entity3d_get_world (entity) : NULL;
	LrgEnvironment *look = around != NULL ? lrg_world3d_get_environment (around) : NULL;
	LrgWetWeather *rain = look != NULL ? lrg_environment_get_wet_weather (look) : NULL;
	gfloat         world[16], origin[16], eye[2], middle[2];
	gfloat         wetness;
	guint          added = 0;
	guint          i, k, id;

	if (land == NULL)
		return 0;
	/* as the live picture: the weather's puddles, or those of the document */
	wetness = rain != NULL ? lrg_wet_weather_get_puddles (rain) : document->wetness;
	matrix_of (component, world);
	/* only the place of the entity counts */
	lrg_math3d_identity (origin);
	memcpy (origin + 12, world + 12, 3 * sizeof (gfloat));
	eye[0] = r->eye[0] - origin[12];
	eye[1] = r->eye[2] - origin[14];
	/* the same squares serve for eyes that are near each other */
	for (k = 0; k < 2; k++)
		middle[k] = roundf (eye[k] / 8.0f) * 8.0f;
	for (i = 0; i < LAND_TRACE_PARTS; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("land:%u:%u:%g:%g:%.2f", land->serial, i, (gdouble)middle[0], (gdouble)middle[1],
		                                          (gdouble)wetness);

		id = land_ground (r, land, document, &grounds, name, wetness, middle, i);
		added += place (r, id, NULL, origin, component, PT_PART_FIXED, layer, TRUE);
	}
	if (document->grass > 0.0f)
	{
		g_autofree gchar      *name = g_strdup_printf ("grass:%u:%g:%g", land->serial, (gdouble)middle[0], (gdouble)middle[1]);
		const gfloat           white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
		g_autoptr(LrgMaterial) material = leaf_material (white);

		id = _lrg_path_tracer_recall_mesh (r->tracer, name, "");
		if (id == LRG_PATH_TRACER_INVALID_ID)
		{
			g_autoptr(LrgMeshData) mesh = NULL;

			if (grounds == NULL)
				grounds = _lrg_landscape_load_grounds (document);
			mesh = _lrg_landscape_trace_grass (land, grounds, document->grass, middle);
			id = lrg_path_tracer_add_mesh (r->tracer, mesh);
			if (id != LRG_PATH_TRACER_INVALID_ID)
				_lrg_path_tracer_name_mesh (r->tracer, id, name, "", PT_KEEP_SPOT);
		}
		lrg_material_set_translucency (material, 0.35f);
		added += place (r, id, material, origin, component, PT_PART_FIXED, layer, FALSE);
	}
	_lrg_land_grounds_free (grounds);

	for (k = 0; k < land->n_plants; k++)
	{
		g_autoptr(TreeModel) model = _lrg_landscape_load_plant (document, k, NULL);
		guint                ids[TREE_MAX_VARIANTS][LRG_TREE_N_DETAILS];

		if (model == NULL)
			continue;
		memset (ids, 0xff, sizeof ids);
		for (i = 0; i < land->plants[k].n; i++)
		{
			const LandInstance *one = &land->plants[k].instances[i];
			const gfloat        away = hypotf (one->x - eye[0], one->z - eye[1]);
			const guint         variant = (guint)one->code % model->n_variants;
			const guint         detail = away < 45.0f ? 0 : away < 170.0f ? 1 : 2;
			gfloat              m[16];

			if (away > LAND_TREES_REACH)
				continue;
			if (ids[variant][detail] == LRG_PATH_TRACER_INVALID_ID)
				ids[variant][detail] = land_tree (r, model, variant, detail);
			memset (m, 0, sizeof m);
			m[0] = m[10] = one->turn[0] * one->scale;
			m[2] = -one->turn[1] * one->scale;
			m[8] = one->turn[1] * one->scale;
			m[5] = one->scale;
			m[12] = one->x + origin[12];
			m[13] = one->y + origin[13];
			m[14] = one->z + origin[14];
			m[15] = 1.0f;
			added += place (r, ids[variant][detail], NULL, m, component, PT_PART_FIXED, layer, TRUE);
		}
	}
	return added;
}

/* Read by lrg-path-tracer-world.c, or not a picture. */
static guint
read_elsewhere (PtReader     *r,
                LrgComponent *component)
{
	return 0;
}

guint
_lrg_pt_add_content (PtReader *r)
{
	struct
	{
		GType    type;
		ReadFunc read;
	} kinds[] = {
		{ LRG_TYPE_MESH_RENDERER_COMPONENT, read_elsewhere },
		{ LRG_TYPE_GROOM_COMPONENT, read_elsewhere },
		{ LRG_TYPE_DECAL_COMPONENT, read_elsewhere },
		{ LRG_TYPE_TERRAIN_COMPONENT, add_terrain },
		{ LRG_TYPE_FOLIAGE_COMPONENT, add_foliage_component },
		{ LRG_TYPE_LANDSCAPE_COMPONENT, add_landscape },
		{ LRG_TYPE_SKINNED_MODEL_COMPONENT, add_character },
		{ LRG_TYPE_LOD_COMPONENT, add_lod },
		{ LRG_TYPE_BILLBOARD_COMPONENT, add_billboard },
		{ LRG_TYPE_PARTICLE_COMPONENT, add_particles },
		{ LRG_TYPE_TILEMAP_COMPONENT, add_tilemap },
		{ LRG_TYPE_CLOTH_COMPONENT, add_cloth },
		{ LRG_TYPE_DEFORMABLE_COMPONENT, add_bent },
		{ LRG_TYPE_DESTRUCTIBLE_COMPONENT, add_pieces },
		{ LRG_TYPE_DESTRUCTIBLE_MESH_COMPONENT, add_rubble },
		{ LRG_TYPE_VOXEL_WORLD_COMPONENT, add_voxel_world },
		{ LRG_TYPE_VOXEL_MODEL_COMPONENT, add_voxel_model },
		{ LRG_TYPE_WATER_COMPONENT, add_water }
	};
	g_autoptr(GPtrArray) comps = components (r, LRG_TYPE_COMPONENT);
	guint                added = 0;
	guint                i;
	guint                k;

	for (i = 0; i < comps->len; i++)
	{
		LrgComponent *c = g_ptr_array_index (comps, i);
		ReadFunc      read = add_other;

		if (!_lrg_pt_is_shown (c))
			continue;
		for (k = 0; k < G_N_ELEMENTS (kinds); k++)
			if (g_type_is_a (G_OBJECT_TYPE (c), kinds[k].type))
				read = kinds[k].read;
		added += read (r, c);
	}
	add_decals (r);
	return added;
}

/* Whether instance @id moved or changed its shape since add_world(). */
static gboolean
end_instance (LrgPathTracer *self,
              guint          id,
              LrgComponent  *c)
{
	guint    part = _lrg_path_tracer_get_part (self, id);
	gboolean moved = FALSE;
	gboolean bent = FALSE;
	gfloat   m[16];
	Shape    shape;

	memset (&shape, 0, sizeof shape);
	if (part == PT_PART_FIXED)
		return FALSE;
	if (part == PT_PART_ENTITY || part == PT_PART_SHAPE)
	{
		matrix_of (c, m);
		moved = _lrg_path_tracer_end_instance (self, id, m);
	}
	if (LRG_IS_SKINNED_MODEL_COMPONENT (c) && part == PT_PART_SHAPE)
		bent = character_shape (LRG_SKINNED_MODEL_COMPONENT (c), &shape);
	else if (LRG_IS_VOXEL_MODEL_COMPONENT (c) && part == PT_PART_SHAPE)
	{
		LrgSkinnedMesh *skin = _lrg_voxel_model_component_get_skinned (LRG_VOXEL_MODEL_COMPONENT (c));

		bent = skin != NULL && skin_shape (skin, NULL, 0, &shape);
	}
	else if (LRG_IS_CLOTH_COMPONENT (c))
		bent = cloth_shape (LRG_CLOTH_COMPONENT (c), &shape);
	else if (LRG_IS_DEFORMABLE_COMPONENT (c))
	{
		rigid_matrix (c, m);
		moved = _lrg_path_tracer_end_instance (self, id, m);
		bent = bent_shape (LRG_DEFORMABLE_COMPONENT (c), &shape);
	}
	else if (LRG_IS_DESTRUCTIBLE_COMPONENT (c))
		moved = piece_matrix (LRG_DESTRUCTIBLE_COMPONENT (c), part, m) && _lrg_path_tracer_end_instance (self, id, m);
	else if (LRG_IS_DESTRUCTIBLE_MESH_COMPONENT (c))
		moved = lrg_destructible_mesh_component_get_destructible (LRG_DESTRUCTIBLE_MESH_COMPONENT (c)) != NULL
		        && rubble_piece (LRG_DESTRUCTIBLE_MESH_COMPONENT (c), part, m) != NULL
		        && _lrg_path_tracer_end_instance (self, id, m);
	if (bent)
		bent = _lrg_path_tracer_bend_mesh (self, _lrg_path_tracer_get_mesh_of (self, id), shape.positions, shape.normals,
		                                   shape.n);
	shape_clear (&shape);
	return moved || bent;
}

guint
_lrg_pt_end_content (LrgPathTracer *self,
                     LrgWorld3D    *world)
{
	g_autoptr(GPtrArray)  comps = lrg_world3d_get_components_of_type (world, LRG_TYPE_COMPONENT);
	g_autoptr(GHashTable) alive = g_hash_table_new (NULL, NULL);
	guint                 moved = 0;
	guint                 i;

	for (i = 0; i < comps->len; i++)
	{
		LrgComponent *c = g_ptr_array_index (comps, i);

		if (!LRG_IS_MESH_RENDERER_COMPONENT (c) && !LRG_IS_GROOM_COMPONENT (c) && lrg_component_get_entity (c) != NULL)
			g_hash_table_add (alive, c);
	}
	for (i = 0; i < lrg_path_tracer_get_n_instances (self); i++)
	{
		g_autoptr(LrgComponent) tag = _lrg_path_tracer_get_tag (self, i);

		if (tag != NULL && g_hash_table_contains (alive, tag) && end_instance (self, i, tag))
			moved++;
	}
	return moved;
}
