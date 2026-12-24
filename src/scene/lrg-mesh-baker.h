/* lrg-mesh-baker.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshBaker - bakes the detail of a dense mesh into textures of a
 * light one: normals, ambient occlusion, colour, curvature and height.
 *
 * For every texel of the low mesh a ray looks for the high mesh, inward
 * from a little outside the surface.  Without a high mesh the low one is
 * baked onto itself (occlusion, curvature and vertex colours of a single
 * model).
 *
 * Runs on all processors and without a window.  The result does not
 * depend on the number of threads.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-mesh-data.h"

G_BEGIN_DECLS

/**
 * LrgMeshBakeMap:
 * @LRG_MESH_BAKE_NORMAL: tangent-space normal map of the low mesh (red
 *   along increasing u, green to the top of the image, as in glTF)
 * @LRG_MESH_BAKE_OCCLUSION: ambient occlusion, white where open
 * @LRG_MESH_BAKE_COLOR: vertex colour x texture x slot colour of the high
 *   mesh, for display (sRGB), with alpha
 * @LRG_MESH_BAKE_CURVATURE: grey where flat, lighter on ridges, darker in
 *   grooves
 * @LRG_MESH_BAKE_HEIGHT: distance of the high mesh from the low one:
 *   black is the ray distance below, grey on it, white the ray distance
 *   above
 *
 * What #LrgMeshBaker can bake.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_MESH_BAKE_NORMAL,
	LRG_MESH_BAKE_OCCLUSION,
	LRG_MESH_BAKE_COLOR,
	LRG_MESH_BAKE_CURVATURE,
	LRG_MESH_BAKE_HEIGHT
} LrgMeshBakeMap;

LRG_AVAILABLE_IN_ALL
GType lrg_mesh_bake_map_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_MESH_BAKE_MAP (lrg_mesh_bake_map_get_type ())

#define LRG_TYPE_MESH_BAKER (lrg_mesh_baker_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMeshBaker, lrg_mesh_baker, LRG, MESH_BAKER, GObject)

/**
 * lrg_mesh_baker_new:
 * @low: the mesh whose uvs the textures are for (copied)
 * @high: (nullable): the mesh with the detail (copied), in the same place,
 *   or %NULL to bake @low itself
 * @error: (nullable): return location for a #GError
 *
 * Creates a baker for 1024 x 1024 textures.  Missing normals are computed
 * smooth or flat, see lrg_mesh_data_set_smooth().
 *
 * Returns: (transfer full) (nullable): the baker, or %NULL when a mesh has
 *   no triangles or is not sound, or @low has no uvs
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshBaker * lrg_mesh_baker_new (const LrgMeshData  *low,
                                   const LrgMeshData  *high,
                                   GError            **error);

/**
 * lrg_mesh_baker_set_size:
 * @self: an #LrgMeshBaker
 * @width: width of the textures, 1 .. 16384
 * @height: height of the textures
 *
 * Sets the size of the textures.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_baker_set_size (LrgMeshBaker *self,
                              guint         width,
                              guint         height);

/**
 * lrg_mesh_baker_get_size:
 * @self: an #LrgMeshBaker
 * @width: (out) (optional): width of the textures
 * @height: (out) (optional): height of the textures
 *
 * Gets the size of the textures.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_baker_get_size (LrgMeshBaker *self,
                              guint        *width,
                              guint        *height);

/**
 * lrg_mesh_baker_set_supersampling:
 * @self: an #LrgMeshBaker
 * @factor: 1 .. 4 (default 1); factor x factor points per texel
 *
 * Smooths the textures by baking them larger and averaging.  Width x
 * height x factor x factor may be at most 16384 x 16384.  A bake needs
 * about 65 bytes for each of these points: 1 GiB for 4096 x 4096.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_baker_set_supersampling (LrgMeshBaker *self,
                                       guint         factor);

/**
 * lrg_mesh_baker_get_supersampling:
 * @self: an #LrgMeshBaker
 *
 * Returns: points per texel along each side
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_baker_get_supersampling (LrgMeshBaker *self);

/**
 * lrg_mesh_baker_set_padding:
 * @self: an #LrgMeshBaker
 * @padding: texels to fill around each chart (default 8)
 *
 * Sets how far the edge of a chart is repeated outward.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_baker_set_padding (LrgMeshBaker *self,
                                 guint         padding);

/**
 * lrg_mesh_baker_get_padding:
 * @self: an #LrgMeshBaker
 *
 * Returns: texels filled around each chart
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_baker_get_padding (LrgMeshBaker *self);

/**
 * lrg_mesh_baker_set_ray_distance:
 * @self: an #LrgMeshBaker
 * @distance: how far before and behind the low mesh the high one is
 *   looked for; 0 for 5 % of the low mesh's diagonal (the default)
 *
 * Sets the reach of the rays.  Too short leaves holes
 * (lrg_mesh_baker_get_miss_ratio()), too long picks up other parts.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_baker_set_ray_distance (LrgMeshBaker *self,
                                      gfloat        distance);

/**
 * lrg_mesh_baker_get_ray_distance:
 * @self: an #LrgMeshBaker
 *
 * Returns: the distance in use (never 0)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_mesh_baker_get_ray_distance (LrgMeshBaker *self);

/**
 * lrg_mesh_baker_set_flip_green:
 * @self: an #LrgMeshBaker
 * @flip: %TRUE for green to the bottom of the image (DirectX)
 *
 * Chooses the direction of the green channel of normal maps.  Off by
 * default, as in glTF: use that for exported files.
 *
 * Turn it on for maps the engine's own lit shader shows
 * (%LRG_MATERIAL_SLOT_NORMAL): it derives the second tangent along
 * increasing v, so it reads green as down.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_baker_set_flip_green (LrgMeshBaker *self,
                                    gboolean      flip);

/**
 * lrg_mesh_baker_get_flip_green:
 * @self: an #LrgMeshBaker
 *
 * Returns: whether green points to the bottom of the image
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_baker_get_flip_green (LrgMeshBaker *self);

/**
 * lrg_mesh_baker_set_occlusion:
 * @self: an #LrgMeshBaker
 * @n_rays: rays per point, 1 .. 65536 (default 64)
 * @distance: how far away geometry still darkens; 0 for any distance (the
 *   default)
 *
 * Sets how ambient occlusion is measured.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_baker_set_occlusion (LrgMeshBaker *self,
                                   guint         n_rays,
                                   gfloat        distance);

/**
 * lrg_mesh_baker_set_curvature_radius:
 * @self: an #LrgMeshBaker
 * @radius: a ridge as round as a ball of this radius becomes white, a
 *   groove as round black; 0 for 2 % of the high mesh's diagonal (the
 *   default)
 *
 * Sets the contrast of curvature maps.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_baker_set_curvature_radius (LrgMeshBaker *self,
                                          gfloat        radius);

/**
 * lrg_mesh_baker_set_n_threads:
 * @self: an #LrgMeshBaker
 * @n_threads: threads to use, 0 for one per processor (the default)
 *
 * Limits how many processors a bake uses.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_baker_set_n_threads (LrgMeshBaker *self,
                                   guint         n_threads);

/**
 * lrg_mesh_baker_set_slot_color:
 * @self: an #LrgMeshBaker
 * @slot: a material slot of the high mesh
 * @r: red, 0 .. 1, as shown on screen (sRGB)
 * @g: green
 * @b: blue
 * @a: alpha
 *
 * Sets the material colour of a slot for %LRG_MESH_BAKE_COLOR (white by
 * default).
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_baker_set_slot_color (LrgMeshBaker *self,
                                    guint         slot,
                                    gfloat        r,
                                    gfloat        g,
                                    gfloat        b,
                                    gfloat        a);

/**
 * lrg_mesh_baker_set_slot_image:
 * @self: an #LrgMeshBaker
 * @slot: a material slot of the high mesh, which needs uvs
 * @image: (nullable): the texture of the slot (copied), or %NULL
 *
 * Sets the texture of a slot for %LRG_MESH_BAKE_COLOR.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_baker_set_slot_image (LrgMeshBaker *self,
                                    guint         slot,
                                    GrlImage     *image);

/**
 * lrg_mesh_baker_bake:
 * @self: an #LrgMeshBaker
 * @map: what to bake
 * @error: (nullable): return location for a #GError
 *
 * Bakes a texture.  Several maps after each other share the search for the
 * high mesh.  Texels outside the charts get a neutral value (for
 * %LRG_MESH_BAKE_COLOR: transparent).
 *
 * Errors are #LrgMeshDataError: uvs that repeat the texture too often, or
 * too many points (lrg_mesh_baker_set_supersampling()).
 *
 * To see a normal map as it was baked, keep the low mesh's normals and
 * uvs.  Its tangents are the mesh's own, or those of
 * lrg_mesh_data_compute_tangents().
 *
 * Returns: (transfer full) (nullable): the texture (RGBA8)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage * lrg_mesh_baker_bake (LrgMeshBaker    *self,
                                LrgMeshBakeMap   map,
                                GError         **error);

/**
 * lrg_mesh_baker_get_miss_ratio:
 * @self: an #LrgMeshBaker
 *
 * Returns: the part of the points of the last bake, 0 .. 1, for which no
 *   high surface was in reach; they are neutral, as the low mesh is
 *   (for %LRG_MESH_BAKE_COLOR: transparent)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_mesh_baker_get_miss_ratio (LrgMeshBaker *self);

G_END_DECLS
