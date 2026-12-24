/* lrg-mesh-data.h
 *
 * Copyright 2025 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshData - the CPU mesh that modelling, groom, bake, export and
 * render code exchange.
 *
 * One vertex buffer (positions plus optional normals, uv, uv2, colours,
 * tangents, skin joints and weights, and any number of named float
 * layers), one 32-bit triangle list, and named submeshes that give runs
 * of triangles a material slot.  Everything here works without a window,
 * except lrg_mesh_data_to_model().
 *
 * It is also the mesh of a custom scene primitive: polygons set with
 * lrg_mesh_data_set_faces() (Blender YAML exports) are kept as given, and
 * the triangle list is always there too.
 *
 * Conventions (all of them hold for every producer and consumer):
 *  - Right-handed, Y up, counter-clockwise front faces.
 *  - Normals and tangents are unit length.  A tangent points along
 *    increasing u; its fourth value w (1 or -1) gives the glTF bitangent
 *    cross (normal, tangent) * w, which points to the top of the image
 *    (against increasing v).
 *  - uv: v = 0 is the first row of the image (glTF, raylib).
 *  - Colours are LINEAR RGBA floats with straight alpha, not sRGB.
 *    lrg_mesh_data_color_from_srgb() converts a picked colour.
 *  - Matrices are 16 column-major floats (lrg-math3d.h).
 *  - An attribute is absent or has one value per vertex; never partial.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../graphics/lrg-uv-unwrap.h"
#include "../lighting/lrg-bake-bvh.h"

G_BEGIN_DECLS

/**
 * LRG_MESH_DATA_MAX_CHUNK_VERTICES:
 *
 * Most vertices one GPU mesh can address with 16-bit indices.  Larger
 * meshes are split (lrg_mesh_data_split_chunks()).
 *
 * Since: 0.34
 */
#define LRG_MESH_DATA_MAX_CHUNK_VERTICES (65535)

/**
 * LrgMeshDataError:
 * @LRG_MESH_DATA_ERROR_EMPTY: the mesh has no triangles
 * @LRG_MESH_DATA_ERROR_INVALID: an index is out of range, a value is not
 *   finite, or the source has no CPU data
 * @LRG_MESH_DATA_ERROR_LIMIT: more vertices or joints than the target can
 *   address
 * @LRG_MESH_DATA_ERROR_MISSING: an attribute the operation needs is absent
 * @LRG_MESH_DATA_ERROR_NO_GPU: no graphics context
 *
 * Errors of #LrgMeshData functions.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_MESH_DATA_ERROR_EMPTY,
	LRG_MESH_DATA_ERROR_INVALID,
	LRG_MESH_DATA_ERROR_LIMIT,
	LRG_MESH_DATA_ERROR_MISSING,
	LRG_MESH_DATA_ERROR_NO_GPU
} LrgMeshDataError;

LRG_AVAILABLE_IN_ALL
GType lrg_mesh_data_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_MESH_DATA_ERROR (lrg_mesh_data_error_get_type ())

/**
 * LRG_MESH_DATA_ERROR:
 *
 * Error domain of #LrgMeshDataError.
 *
 * Since: 0.34
 */
#define LRG_MESH_DATA_ERROR (lrg_mesh_data_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_mesh_data_error_quark (void);

/**
 * LrgMeshAttribute:
 * @LRG_MESH_ATTRIBUTE_POSITION: 3 floats; always present
 * @LRG_MESH_ATTRIBUTE_NORMAL: 3 floats, unit length
 * @LRG_MESH_ATTRIBUTE_UV: 2 floats, the first texture coordinates
 * @LRG_MESH_ATTRIBUTE_UV2: 2 floats, the lightmap coordinates
 * @LRG_MESH_ATTRIBUTE_COLOR: 4 floats, linear RGBA
 * @LRG_MESH_ATTRIBUTE_TANGENT: 4 floats, xyz and the bitangent sign
 * @LRG_MESH_ATTRIBUTE_JOINTS: 4 guint16 skeleton joint indices
 * @LRG_MESH_ATTRIBUTE_WEIGHTS: 4 floats, the weight of each joint
 *
 * The built-in vertex attributes of an #LrgMeshData.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_MESH_ATTRIBUTE_POSITION,
	LRG_MESH_ATTRIBUTE_NORMAL,
	LRG_MESH_ATTRIBUTE_UV,
	LRG_MESH_ATTRIBUTE_UV2,
	LRG_MESH_ATTRIBUTE_COLOR,
	LRG_MESH_ATTRIBUTE_TANGENT,
	LRG_MESH_ATTRIBUTE_JOINTS,
	LRG_MESH_ATTRIBUTE_WEIGHTS
} LrgMeshAttribute;

LRG_AVAILABLE_IN_ALL
GType lrg_mesh_attribute_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_MESH_ATTRIBUTE (lrg_mesh_attribute_get_type ())

#define LRG_TYPE_MESH_DATA (lrg_mesh_data_get_type ())

/**
 * LrgMeshData:
 *
 * An opaque triangle mesh in CPU memory (a boxed type: copy it with
 * lrg_mesh_data_copy(), free it with lrg_mesh_data_free()).
 *
 * The triangle list is the geometry.  lrg_mesh_data_set_faces() also
 * accepts polygons ([n0, v0, v1, ..., n1, v0, v1, ...]) and derives the
 * triangles from them as fans; the polygons are kept until an edit
 * changes the triangles.
 *
 * Getters may run in several threads at once as long as nothing writes,
 * except lrg_mesh_data_get_faces(), which may build its list on demand.
 */
typedef struct _LrgMeshData LrgMeshData;

LRG_AVAILABLE_IN_ALL
GType lrg_mesh_data_get_type (void) G_GNUC_CONST;

/* ==========================================================================
 * Constructors
 * ========================================================================== */

/**
 * lrg_mesh_data_new:
 *
 * Creates a new empty #LrgMeshData.
 *
 * Returns: (transfer full): A new #LrgMeshData
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_new (void);

/**
 * lrg_mesh_data_copy:
 * @self: an #LrgMeshData
 *
 * Creates a deep copy of the mesh data.
 *
 * Returns: (transfer full): A new #LrgMeshData
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_copy (const LrgMeshData *self);

/**
 * lrg_mesh_data_free:
 * @self: an #LrgMeshData
 *
 * Frees the mesh data and all associated memory.
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_free (LrgMeshData *self);

/* ==========================================================================
 * Vertex Data
 * ========================================================================== */

/**
 * lrg_mesh_data_set_vertices:
 * @self: an #LrgMeshData
 * @vertices: (array): Flat array of vertex coordinates [x0,y0,z0, x1,y1,z1, ...]
 * @n_vertices: Number of vertices (array has n_vertices * 3 floats)
 *
 * Sets the vertex positions. The array is copied.
 *
 * With the current vertex count this moves the vertices and keeps
 * everything else.  With another count the other attributes and the
 * layers no longer fit and are dropped; the triangles stay as they are.
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_set_vertices (LrgMeshData  *self,
                                  const gfloat *vertices,
                                  guint         n_vertices);

/**
 * lrg_mesh_data_get_vertices:
 * @self: an #LrgMeshData
 * @n_vertices: (out) (optional): Location for number of vertices
 *
 * Gets the vertex positions as a flat array.
 *
 * Returns: (transfer none) (array) (nullable): The vertex array, or %NULL if empty
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_mesh_data_get_vertices (const LrgMeshData *self,
                                            guint             *n_vertices);

/**
 * lrg_mesh_data_get_n_vertices:
 * @self: an #LrgMeshData
 *
 * Gets the number of vertices.
 *
 * Returns: The vertex count
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_data_get_n_vertices (const LrgMeshData *self);

/* ==========================================================================
 * Face Data
 * ========================================================================== */

/**
 * lrg_mesh_data_set_faces:
 * @self: an #LrgMeshData
 * @faces: (array length=total_indices): Face data in format [n0, v0, v1, ..., n1, v0, v1, ...]
 * @n_faces: Number of faces
 * @total_indices: Total length of the faces array
 *
 * Sets the face data. The array is copied.
 * Each face starts with a vertex count followed by that many vertex indices.
 *
 * The triangle list becomes the fans of the faces (convex polygons), and
 * the submeshes are dropped.  Indices are not checked here, so vertices
 * may be set afterwards; see lrg_mesh_data_validate().
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_set_faces (LrgMeshData *self,
                               const gint  *faces,
                               guint        n_faces,
                               guint        total_indices);

/**
 * lrg_mesh_data_get_faces:
 * @self: an #LrgMeshData
 * @n_faces: (out) (optional): Location for number of faces
 * @total_indices: (out) (optional): Location for total array length
 *
 * Gets the face data: the polygons given to lrg_mesh_data_set_faces(),
 * or one triangle face per triangle for a mesh made of triangles.  Valid
 * until the next change of the mesh.
 *
 * Returns: (transfer none) (array length=total_indices) (nullable): The face array, or %NULL if empty
 */
LRG_AVAILABLE_IN_ALL
const gint * lrg_mesh_data_get_faces (const LrgMeshData *self,
                                       guint             *n_faces,
                                       guint             *total_indices);

/**
 * lrg_mesh_data_get_n_faces:
 * @self: an #LrgMeshData
 *
 * Gets the number of faces (polygons, or triangles for a mesh made of
 * triangles).
 *
 * Returns: The face count
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_data_get_n_faces (const LrgMeshData *self);

/* ==========================================================================
 * Shading
 * ========================================================================== */

/**
 * lrg_mesh_data_set_smooth:
 * @self: an #LrgMeshData
 * @smooth: Whether to use smooth shading
 *
 * Sets the smooth shading flag.
 * When %TRUE, vertex normals are averaged across faces for smooth appearance.
 * When %FALSE, face normals are used for flat shading.
 *
 * It only decides which normals a conversion makes for a mesh that has
 * none (lrg_mesh_data_to_model()).
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_set_smooth (LrgMeshData *self,
                                gboolean     smooth);

/**
 * lrg_mesh_data_get_smooth:
 * @self: an #LrgMeshData
 *
 * Gets the smooth shading flag.
 *
 * Returns: %TRUE if smooth shading is enabled
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_get_smooth (const LrgMeshData *self);

/* ==========================================================================
 * Utility
 * ========================================================================== */

/**
 * lrg_mesh_data_is_empty:
 * @self: an #LrgMeshData
 *
 * Checks if the mesh data is empty (no vertices or faces).
 *
 * Returns: %TRUE if the mesh has no geometry
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_is_empty (const LrgMeshData *self);

/* ==========================================================================
 * Face Winding
 * ========================================================================== */

/**
 * lrg_mesh_data_set_reverse_winding:
 * @self: an #LrgMeshData
 * @reverse: Whether face winding should be reversed during triangulation
 *
 * Sets the reverse winding flag.
 * When %TRUE, triangulation should swap the last two indices of each
 * triangle to correct for mirrored geometry (e.g., Blender Z-up to Y-up).
 *
 * The flag describes the faces of lrg_mesh_data_get_faces().  The
 * triangle list already has the correction applied: never apply it to
 * lrg_mesh_data_get_indices().
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_set_reverse_winding (LrgMeshData *self,
                                         gboolean     reverse);

/**
 * lrg_mesh_data_get_reverse_winding:
 * @self: an #LrgMeshData
 *
 * Gets the reverse winding flag.
 *
 * Returns: %TRUE if face winding should be reversed during triangulation
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_get_reverse_winding (const LrgMeshData *self);

/* ==========================================================================
 * Attributes in bulk
 * ========================================================================== */

/**
 * lrg_mesh_data_new_from_triangles:
 * @positions: (array length=n_floats): 3 floats per vertex
 * @n_floats: length of @positions
 * @indices: (array length=n_indices) (nullable): triangle list, or %NULL
 *   for sequential triangles (every 3 vertices)
 * @n_indices: length of @indices (a multiple of 3), ignored without
 *   @indices
 * @error: (nullable): return location for a #GError
 *
 * Creates a mesh from copies of the arrays.
 *
 * Returns: (transfer full) (nullable): the mesh, or %NULL when a count is
 *   not a multiple of 3 or an index is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_new_from_triangles (const gfloat   *positions,
                                                gsize           n_floats,
                                                const guint32  *indices,
                                                gsize           n_indices,
                                                GError        **error);

/**
 * lrg_mesh_data_clear:
 * @self: an #LrgMeshData
 *
 * Makes the mesh empty: no vertices, attributes, layers, triangles,
 * submeshes or material slots.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_clear (LrgMeshData *self);

/**
 * lrg_mesh_data_has_attribute:
 * @self: an #LrgMeshData
 * @attribute: the attribute
 *
 * Returns: %TRUE when the mesh has @attribute
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_has_attribute (const LrgMeshData *self,
                                      LrgMeshAttribute   attribute);

/**
 * lrg_mesh_data_remove_attribute:
 * @self: an #LrgMeshData
 * @attribute: the attribute; positions cannot be removed
 *
 * Drops @attribute for every vertex.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_remove_attribute (LrgMeshData      *self,
                                     LrgMeshAttribute  attribute);

/**
 * lrg_mesh_data_get_positions:
 * @self: an #LrgMeshData
 * @n_floats: (out) (optional): 3 x the vertex count, 0 when absent
 *
 * Returns: (transfer none) (array length=n_floats) (nullable): the positions
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_mesh_data_get_positions (const LrgMeshData *self,
                                            gsize             *n_floats);

/**
 * lrg_mesh_data_set_positions:
 * @self: an #LrgMeshData
 * @positions: (array length=n_floats) (nullable): 3 values per vertex, or
 *   %NULL for no vertices
 * @n_floats: length of @positions (a multiple of 3)
 *
 * Sets the positions, like lrg_mesh_data_set_vertices(): another vertex
 * count drops the other attributes and the layers.
 *
 * Returns: %FALSE (nothing changed) when @n_floats is not a multiple of 3
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_set_positions (LrgMeshData  *self,
                                      const gfloat *positions,
                                      gsize         n_floats);

/**
 * lrg_mesh_data_edit_positions: (skip)
 * @self: an #LrgMeshData
 *
 * Gives write access to the positions, 3 values per vertex, creating them
 * with defaults when absent.  The pointer is valid until vertices are
 * added or removed.
 *
 * Returns: (transfer none) (nullable): the values, %NULL without vertices
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_mesh_data_edit_positions (LrgMeshData *self);

/**
 * lrg_mesh_data_get_normals:
 * @self: an #LrgMeshData
 * @n_floats: (out) (optional): 3 x the vertex count, 0 when absent
 *
 * Returns: (transfer none) (array length=n_floats) (nullable): the normals
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_mesh_data_get_normals (const LrgMeshData *self,
                                          gsize             *n_floats);

/**
 * lrg_mesh_data_set_normals:
 * @self: an #LrgMeshData
 * @normals: (array length=n_floats) (nullable): 3 values per vertex, or
 *   %NULL to drop them
 * @n_floats: length of @normals (must be 3 x the vertex count)
 *
 * Sets the normals.
 *
 * Returns: %FALSE (nothing changed) when @n_floats does not match
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_set_normals (LrgMeshData  *self,
                                    const gfloat *normals,
                                    gsize         n_floats);

/**
 * lrg_mesh_data_edit_normals: (skip)
 * @self: an #LrgMeshData
 *
 * Gives write access to the normals, 3 values per vertex, creating them
 * with defaults when absent.  The pointer is valid until vertices are
 * added or removed.
 *
 * Returns: (transfer none) (nullable): the values, %NULL without vertices
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_mesh_data_edit_normals (LrgMeshData *self);

/**
 * lrg_mesh_data_get_uvs:
 * @self: an #LrgMeshData
 * @n_floats: (out) (optional): 2 x the vertex count, 0 when absent
 *
 * Returns: (transfer none) (array length=n_floats) (nullable): the first texture coordinates
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_mesh_data_get_uvs (const LrgMeshData *self,
                                      gsize             *n_floats);

/**
 * lrg_mesh_data_set_uvs:
 * @self: an #LrgMeshData
 * @uvs: (array length=n_floats) (nullable): 2 values per vertex, or
 *   %NULL to drop them
 * @n_floats: length of @uvs (must be 2 x the vertex count)
 *
 * Sets the first texture coordinates.
 *
 * Returns: %FALSE (nothing changed) when @n_floats does not match
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_set_uvs (LrgMeshData  *self,
                                const gfloat *uvs,
                                gsize         n_floats);

/**
 * lrg_mesh_data_edit_uvs: (skip)
 * @self: an #LrgMeshData
 *
 * Gives write access to the first texture coordinates, 2 values per vertex, creating them
 * with defaults when absent.  The pointer is valid until vertices are
 * added or removed.
 *
 * Returns: (transfer none) (nullable): the values, %NULL without vertices
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_mesh_data_edit_uvs (LrgMeshData *self);

/**
 * lrg_mesh_data_get_uv2:
 * @self: an #LrgMeshData
 * @n_floats: (out) (optional): 2 x the vertex count, 0 when absent
 *
 * Returns: (transfer none) (array length=n_floats) (nullable): the second (lightmap) texture coordinates
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_mesh_data_get_uv2 (const LrgMeshData *self,
                                      gsize             *n_floats);

/**
 * lrg_mesh_data_set_uv2:
 * @self: an #LrgMeshData
 * @uv2: (array length=n_floats) (nullable): 2 values per vertex, or
 *   %NULL to drop them
 * @n_floats: length of @uv2 (must be 2 x the vertex count)
 *
 * Sets the second (lightmap) texture coordinates.
 *
 * Returns: %FALSE (nothing changed) when @n_floats does not match
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_set_uv2 (LrgMeshData  *self,
                                const gfloat *uv2,
                                gsize         n_floats);

/**
 * lrg_mesh_data_edit_uv2: (skip)
 * @self: an #LrgMeshData
 *
 * Gives write access to the second (lightmap) texture coordinates, 2 values per vertex, creating them
 * with defaults when absent.  The pointer is valid until vertices are
 * added or removed.
 *
 * Returns: (transfer none) (nullable): the values, %NULL without vertices
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_mesh_data_edit_uv2 (LrgMeshData *self);

/**
 * lrg_mesh_data_get_colors:
 * @self: an #LrgMeshData
 * @n_floats: (out) (optional): 4 x the vertex count, 0 when absent
 *
 * Returns: (transfer none) (array length=n_floats) (nullable): the linear RGBA colours
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_mesh_data_get_colors (const LrgMeshData *self,
                                         gsize             *n_floats);

/**
 * lrg_mesh_data_set_colors:
 * @self: an #LrgMeshData
 * @colors: (array length=n_floats) (nullable): 4 values per vertex, or
 *   %NULL to drop them
 * @n_floats: length of @colors (must be 4 x the vertex count)
 *
 * Sets the linear RGBA colours.
 *
 * Returns: %FALSE (nothing changed) when @n_floats does not match
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_set_colors (LrgMeshData  *self,
                                   const gfloat *colors,
                                   gsize         n_floats);

/**
 * lrg_mesh_data_edit_colors: (skip)
 * @self: an #LrgMeshData
 *
 * Gives write access to the linear RGBA colours, 4 values per vertex, creating them
 * with defaults when absent.  The pointer is valid until vertices are
 * added or removed.
 *
 * Returns: (transfer none) (nullable): the values, %NULL without vertices
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_mesh_data_edit_colors (LrgMeshData *self);

/**
 * lrg_mesh_data_get_tangents:
 * @self: an #LrgMeshData
 * @n_floats: (out) (optional): 4 x the vertex count, 0 when absent
 *
 * Returns: (transfer none) (array length=n_floats) (nullable): the tangents with bitangent sign
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_mesh_data_get_tangents (const LrgMeshData *self,
                                           gsize             *n_floats);

/**
 * lrg_mesh_data_set_tangents:
 * @self: an #LrgMeshData
 * @tangents: (array length=n_floats) (nullable): 4 values per vertex, or
 *   %NULL to drop them
 * @n_floats: length of @tangents (must be 4 x the vertex count)
 *
 * Sets the tangents with bitangent sign.
 *
 * Returns: %FALSE (nothing changed) when @n_floats does not match
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_set_tangents (LrgMeshData  *self,
                                     const gfloat *tangents,
                                     gsize         n_floats);

/**
 * lrg_mesh_data_edit_tangents: (skip)
 * @self: an #LrgMeshData
 *
 * Gives write access to the tangents with bitangent sign, 4 values per vertex, creating them
 * with defaults when absent.  The pointer is valid until vertices are
 * added or removed.
 *
 * Returns: (transfer none) (nullable): the values, %NULL without vertices
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_mesh_data_edit_tangents (LrgMeshData *self);

/**
 * lrg_mesh_data_get_joints:
 * @self: an #LrgMeshData
 * @n_values: (out) (optional): 4 x the vertex count, 0 when absent
 *
 * Returns: (transfer none) (array length=n_values) (nullable): the skin joint indices
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const guint16 * lrg_mesh_data_get_joints (const LrgMeshData *self,
                                          gsize             *n_values);

/**
 * lrg_mesh_data_set_joints:
 * @self: an #LrgMeshData
 * @joints: (array length=n_values) (nullable): 4 values per vertex, or
 *   %NULL to drop them
 * @n_values: length of @joints (must be 4 x the vertex count)
 *
 * Sets the skin joint indices.
 *
 * Returns: %FALSE (nothing changed) when @n_values does not match
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_set_joints (LrgMeshData  *self,
                                   const guint16 *joints,
                                   gsize         n_values);

/**
 * lrg_mesh_data_edit_joints: (skip)
 * @self: an #LrgMeshData
 *
 * Gives write access to the skin joint indices, 4 values per vertex, creating them
 * with defaults when absent.  The pointer is valid until vertices are
 * added or removed.
 *
 * Returns: (transfer none) (nullable): the values, %NULL without vertices
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint16 * lrg_mesh_data_edit_joints (LrgMeshData *self);

/**
 * lrg_mesh_data_get_weights:
 * @self: an #LrgMeshData
 * @n_floats: (out) (optional): 4 x the vertex count, 0 when absent
 *
 * Returns: (transfer none) (array length=n_floats) (nullable): the skin weights
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_mesh_data_get_weights (const LrgMeshData *self,
                                          gsize             *n_floats);

/**
 * lrg_mesh_data_set_weights:
 * @self: an #LrgMeshData
 * @weights: (array length=n_floats) (nullable): 4 values per vertex, or
 *   %NULL to drop them
 * @n_floats: length of @weights (must be 4 x the vertex count)
 *
 * Sets the skin weights.
 *
 * Returns: %FALSE (nothing changed) when @n_floats does not match
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_set_weights (LrgMeshData  *self,
                                    const gfloat *weights,
                                    gsize         n_floats);

/**
 * lrg_mesh_data_edit_weights: (skip)
 * @self: an #LrgMeshData
 *
 * Gives write access to the skin weights, 4 values per vertex, creating them
 * with defaults when absent.  The pointer is valid until vertices are
 * added or removed.
 *
 * Returns: (transfer none) (nullable): the values, %NULL without vertices
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_mesh_data_edit_weights (LrgMeshData *self);

/**
 * lrg_mesh_data_color_from_srgb:
 * @srgb: (array fixed-size=4): a display colour, 0 .. 1 RGBA
 * @out_linear: (out caller-allocates) (array fixed-size=4): the linear
 *   colour (may be @srgb)
 *
 * Converts a colour picked on screen or from an 8-bit image to the linear
 * colour a mesh stores.  Uses the engine's transfer curve, a pure 2.2
 * power (lrg_to_linear() in the lighting shaders); alpha is unchanged.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_color_from_srgb (const gfloat *srgb,
                                    gfloat       *out_linear);

/**
 * lrg_mesh_data_color_to_srgb:
 * @linear: (array fixed-size=4): a linear colour
 * @out_srgb: (out caller-allocates) (array fixed-size=4): the display
 *   colour (may be @linear); values above 1 are not clamped
 *
 * The inverse of lrg_mesh_data_color_from_srgb().
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_color_to_srgb (const gfloat *linear,
                                  gfloat       *out_srgb);

/**
 * lrg_mesh_data_fill_color:
 * @self: an #LrgMeshData
 * @r: linear red
 * @g: linear green
 * @b: linear blue
 * @a: alpha
 *
 * Gives every vertex one linear colour.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_fill_color (LrgMeshData *self,
                               gfloat       r,
                               gfloat       g,
                               gfloat       b,
                               gfloat       a);

/* ==========================================================================
 * Triangles
 * ========================================================================== */

/**
 * lrg_mesh_data_get_n_triangles:
 * @self: an #LrgMeshData
 *
 * Returns: the number of triangles
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_data_get_n_triangles (const LrgMeshData *self);

/**
 * lrg_mesh_data_get_indices:
 * @self: an #LrgMeshData
 * @n_indices: (out) (optional): 3 x the triangle count
 *
 * Returns: (transfer none) (array length=n_indices) (nullable): the
 *   triangle list, ordered by submesh
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const guint32 * lrg_mesh_data_get_indices (const LrgMeshData *self,
                                           gsize             *n_indices);

/**
 * lrg_mesh_data_set_indices:
 * @self: an #LrgMeshData
 * @indices: (array length=n_indices) (nullable): triangle list, or %NULL
 *   for no triangles
 * @n_indices: length of @indices, a multiple of 3
 *
 * Replaces the triangles.  With the current triangle count the submeshes
 * are kept; with another they are dropped.
 *
 * Returns: %FALSE (nothing changed) when @n_indices is not a multiple of
 *   3 or an index is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_set_indices (LrgMeshData   *self,
                                    const guint32 *indices,
                                    gsize          n_indices);

/* ==========================================================================
 * Building step by step
 * ========================================================================== */

/**
 * lrg_mesh_data_reserve:
 * @self: an #LrgMeshData
 * @n_vertices: vertices to make room for, in total
 * @n_triangles: triangles to make room for, in total
 *
 * Allocates ahead of time.  Only an optimisation: every append grows the
 * arrays as needed.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_reserve (LrgMeshData *self,
                            guint        n_vertices,
                            guint        n_triangles);

/**
 * lrg_mesh_data_add_vertex:
 * @self: an #LrgMeshData
 * @x: position x
 * @y: position y
 * @z: position z
 *
 * Appends a vertex.  Attributes and layers the mesh has get their
 * defaults: zero normal, uv and tangent, white, joint 0 with weight 1,
 * and each layer's own default.
 *
 * Returns: the index of the new vertex
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_data_add_vertex (LrgMeshData *self,
                                gfloat       x,
                                gfloat       y,
                                gfloat       z);

/**
 * lrg_mesh_data_add_vertices:
 * @self: an #LrgMeshData
 * @positions: (array length=n_floats): 3 floats per vertex
 * @n_floats: length of @positions, a multiple of 3
 *
 * Appends vertices, like lrg_mesh_data_add_vertex() for each.
 *
 * Returns: the index of the first new vertex
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_data_add_vertices (LrgMeshData  *self,
                                  const gfloat *positions,
                                  gsize         n_floats);

/**
 * lrg_mesh_data_set_vertex:
 * @self: an #LrgMeshData
 * @attribute: a float attribute (not %LRG_MESH_ATTRIBUTE_JOINTS)
 * @vertex: the vertex index
 * @values: (array): as many floats as @attribute has
 *
 * Sets one attribute of one vertex, creating the attribute (with defaults
 * for the other vertices) when the mesh does not have it.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_set_vertex (LrgMeshData      *self,
                               LrgMeshAttribute  attribute,
                               guint             vertex,
                               const gfloat     *values);

/**
 * lrg_mesh_data_set_vertex_skin:
 * @self: an #LrgMeshData
 * @vertex: the vertex index
 * @joints: (array fixed-size=4): joint indices
 * @weights: (array fixed-size=4): their weights
 *
 * Sets the skin of one vertex, creating joints and weights when absent.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_set_vertex_skin (LrgMeshData   *self,
                                    guint          vertex,
                                    const guint16 *joints,
                                    const gfloat  *weights);

/**
 * lrg_mesh_data_add_triangle:
 * @self: an #LrgMeshData
 * @a: first vertex
 * @b: second vertex
 * @c: third vertex, counter-clockwise seen from the front
 *
 * Appends a triangle to the last submesh.  The vertices must exist.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_add_triangle (LrgMeshData *self,
                                 guint        a,
                                 guint        b,
                                 guint        c);

/**
 * lrg_mesh_data_add_quad:
 * @self: an #LrgMeshData
 * @a: first vertex
 * @b: second vertex
 * @c: third vertex
 * @d: fourth vertex, counter-clockwise seen from the front
 *
 * Appends the triangles a b c and a c d.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_add_quad (LrgMeshData *self,
                             guint        a,
                             guint        b,
                             guint        c,
                             guint        d);

/**
 * lrg_mesh_data_add_indices:
 * @self: an #LrgMeshData
 * @indices: (array length=n_indices): triangle list
 * @n_indices: length of @indices, a multiple of 3
 *
 * Appends triangles to the last submesh.
 *
 * Returns: %FALSE (nothing changed) when @n_indices is not a multiple of
 *   3 or an index is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_add_indices (LrgMeshData   *self,
                                    const guint32 *indices,
                                    gsize          n_indices);

/**
 * lrg_mesh_data_append:
 * @self: an #LrgMeshData
 * @other: the mesh to add (may be @self)
 * @matrix: (array fixed-size=16) (nullable): transform applied to the
 *   added part (see lrg_mesh_data_transform()), or %NULL
 *
 * Adds the vertices and triangles of @other.
 *
 * The result has every attribute and layer either mesh has; missing
 * values get the defaults of lrg_mesh_data_add_vertex().  Two
 * exceptions: missing normals are computed smooth, and tangents are
 * dropped unless both meshes have them.  A layer present in both must
 * have the same number of components, otherwise @other's is skipped.
 *
 * The submeshes of @other follow @self's (one with the name and
 * material slot of @self's last submesh continues it).  A mesh without
 * submeshes extends the last submesh.  Material slots with the same name
 * are the same slot; new names are added.  A slot without a name keeps its
 * number, or goes to another slot without a name when its number has one in
 * @self.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_append (LrgMeshData       *self,
                           const LrgMeshData *other,
                           const gfloat      *matrix);

/* ==========================================================================
 * Submeshes and material slots
 *
 * Submeshes cut the triangle list into consecutive runs: together they
 * always cover every triangle.  A mesh without explicit submeshes reports
 * one unnamed submesh in slot 0, so a loop over the submeshes always
 * works.  Several submeshes may share a slot.
 * ========================================================================== */

/**
 * lrg_mesh_data_begin_submesh:
 * @self: an #LrgMeshData
 * @name: (nullable): the submesh name
 * @material_slot: its material slot, 0 .. 65535
 *
 * Starts a submesh: triangles added from now on belong to it.  Triangles
 * added before the first call form an unnamed submesh in slot 0.
 *
 * Returns: the index of the submesh
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_data_begin_submesh (LrgMeshData *self,
                                   const gchar *name,
                                   guint        material_slot);

/**
 * lrg_mesh_data_get_n_submeshes:
 * @self: an #LrgMeshData
 *
 * Returns: the number of submeshes (0 only without triangles)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_data_get_n_submeshes (const LrgMeshData *self);

/**
 * lrg_mesh_data_get_submesh:
 * @self: an #LrgMeshData
 * @index: the submesh index
 * @name: (out) (optional) (nullable) (transfer none): its name
 * @material_slot: (out) (optional): its material slot
 * @first_index: (out) (optional): where it starts in the triangle list
 * @n_indices: (out) (optional): its length in the triangle list
 *
 * Returns: %FALSE when there is no submesh @index
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_get_submesh (const LrgMeshData  *self,
                                    guint               index,
                                    const gchar       **name,
                                    guint              *material_slot,
                                    gsize              *first_index,
                                    gsize              *n_indices);

/**
 * lrg_mesh_data_set_submesh:
 * @self: an #LrgMeshData
 * @index: an existing submesh
 * @name: (nullable): its new name
 * @material_slot: its new material slot
 *
 * Renames a submesh and gives it a material slot.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_set_submesh (LrgMeshData *self,
                                guint        index,
                                const gchar *name,
                                guint        material_slot);

/**
 * lrg_mesh_data_find_submesh:
 * @self: an #LrgMeshData
 * @name: a submesh name
 *
 * Returns: the first submesh called @name, or -1
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_mesh_data_find_submesh (const LrgMeshData *self,
                                 const gchar       *name);

/**
 * lrg_mesh_data_get_triangle_submesh:
 * @self: an #LrgMeshData
 * @triangle: a triangle index
 *
 * Returns: the submesh @triangle belongs to
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_data_get_triangle_submesh (const LrgMeshData *self,
                                          guint              triangle);

/**
 * lrg_mesh_data_assign_submeshes:
 * @self: an #LrgMeshData
 * @submeshes: (array length=n_triangles): an existing submesh for each
 *   triangle
 * @n_triangles: length of @submeshes (must be the triangle count)
 *
 * Moves triangles between submeshes, reordering the triangle list (the
 * order inside a submesh is kept).
 *
 * Returns: %FALSE (nothing changed) when the length does not match or a
 *   submesh does not exist
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_assign_submeshes (LrgMeshData   *self,
                                         const guint32 *submeshes,
                                         gsize          n_triangles);

/**
 * lrg_mesh_data_clear_submeshes:
 * @self: an #LrgMeshData
 *
 * Joins all triangles into one unnamed submesh in slot 0 and forgets the
 * material slots.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_clear_submeshes (LrgMeshData *self);

/**
 * lrg_mesh_data_extract_submesh:
 * @self: an #LrgMeshData
 * @index: a submesh
 *
 * Copies one submesh, with only the vertices it uses, all attributes and
 * layers, its name and its material slot.
 *
 * Returns: (transfer full) (nullable): the new mesh, or %NULL when there
 *   is no submesh @index or an index is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_extract_submesh (const LrgMeshData *self,
                                             guint              index);

/**
 * lrg_mesh_data_get_n_material_slots:
 * @self: an #LrgMeshData
 *
 * Returns: the number of material slots, at least one more than the
 *   highest slot in use
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_data_get_n_material_slots (const LrgMeshData *self);

/**
 * lrg_mesh_data_get_material_slot_name:
 * @self: an #LrgMeshData
 * @slot: a material slot
 *
 * Returns: (transfer none) (nullable): the name of the slot
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_mesh_data_get_material_slot_name (const LrgMeshData *self,
                                                    guint              slot);

/**
 * lrg_mesh_data_set_material_slot_name:
 * @self: an #LrgMeshData
 * @slot: a material slot, 0 .. 65535 (created when it does not exist)
 * @name: (nullable): the name, unique by convention
 *
 * Names a material slot.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_set_material_slot_name (LrgMeshData *self,
                                           guint        slot,
                                           const gchar *name);

/**
 * lrg_mesh_data_find_material_slot:
 * @self: an #LrgMeshData
 * @name: a slot name
 *
 * Returns: the slot called @name, or -1
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_mesh_data_find_material_slot (const LrgMeshData *self,
                                       const gchar       *name);

/* ==========================================================================
 * Named layers
 *
 * A layer is 1 to 4 floats per vertex under a name: a mask ("density"), a
 * direction ("comb"), a bone of one's own.  Layers follow their vertices
 * through every operation, are interpolated where vertices are, and are
 * never transformed.
 * ========================================================================== */

/**
 * lrg_mesh_data_add_layer:
 * @self: an #LrgMeshData
 * @name: the layer name
 * @n_components: floats per vertex, 1 .. 4
 * @default_value: value of every component for all vertices, now and
 *   when more are added
 *
 * Creates a layer.  An existing layer with as many components is left as
 * it is, except for its default.
 *
 * Returns: %FALSE when a layer @name with another number of components
 *   exists
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_add_layer (LrgMeshData *self,
                                  const gchar *name,
                                  guint        n_components,
                                  gfloat       default_value);

/**
 * lrg_mesh_data_set_layer:
 * @self: an #LrgMeshData
 * @name: the layer name
 * @n_components: floats per vertex, 1 .. 4
 * @values: (array length=n_floats): the values
 * @n_floats: length of @values (must be @n_components x the vertex count)
 *
 * Creates or replaces a layer.  A new layer's default is 0.
 *
 * Returns: %FALSE (nothing changed) when @n_floats does not match
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_set_layer (LrgMeshData  *self,
                                  const gchar  *name,
                                  guint         n_components,
                                  const gfloat *values,
                                  gsize         n_floats);

/**
 * lrg_mesh_data_get_layer:
 * @self: an #LrgMeshData
 * @name: the layer name
 * @n_components: (out) (optional): floats per vertex, 0 when absent
 * @n_floats: (out) (optional): number of floats, 0 when absent
 *
 * Returns: (transfer none) (array length=n_floats) (nullable): the values
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_mesh_data_get_layer (const LrgMeshData *self,
                                        const gchar       *name,
                                        guint             *n_components,
                                        gsize             *n_floats);

/**
 * lrg_mesh_data_edit_layer: (skip)
 * @self: an #LrgMeshData
 * @name: the layer name
 *
 * Gives write access to a layer until vertices are added or removed.
 *
 * Returns: (transfer none) (nullable): the values, %NULL when absent
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_mesh_data_edit_layer (LrgMeshData *self,
                                   const gchar *name);

/**
 * lrg_mesh_data_remove_layer:
 * @self: an #LrgMeshData
 * @name: the layer name
 *
 * Returns: %TRUE when there was such a layer
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_remove_layer (LrgMeshData *self,
                                     const gchar *name);

/**
 * lrg_mesh_data_get_n_layers:
 * @self: an #LrgMeshData
 *
 * Returns: the number of layers
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_data_get_n_layers (const LrgMeshData *self);

/**
 * lrg_mesh_data_get_layer_name:
 * @self: an #LrgMeshData
 * @index: 0 .. lrg_mesh_data_get_n_layers() - 1
 *
 * Returns: (transfer none) (nullable): the name, in creation order
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_mesh_data_get_layer_name (const LrgMeshData *self,
                                            guint              index);

/* ==========================================================================
 * Values inside a triangle
 *
 * u and v are the weights of the triangle's second and third vertex, like
 * in #LrgBakeHit; the first weighs 1 - u - v.
 * ========================================================================== */

/**
 * lrg_mesh_data_interpolate:
 * @self: an #LrgMeshData
 * @attribute: a float attribute (not %LRG_MESH_ATTRIBUTE_JOINTS; blend
 *   skins with lrg_mesh_data_interpolate_skin())
 * @triangle: a triangle index
 * @u: weight of the second vertex
 * @v: weight of the third vertex
 * @out: (out caller-allocates) (array fixed-size=4): the value; unused
 *   components are set to 0
 *
 * Interpolates an attribute.  Normals and tangents come out unit length.
 *
 * Returns: %FALSE (@out zero) when the attribute is absent
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_interpolate (const LrgMeshData *self,
                                    LrgMeshAttribute   attribute,
                                    guint              triangle,
                                    gfloat             u,
                                    gfloat             v,
                                    gfloat            *out);

/**
 * lrg_mesh_data_interpolate_layer:
 * @self: an #LrgMeshData
 * @name: the layer name
 * @triangle: a triangle index
 * @u: weight of the second vertex
 * @v: weight of the third vertex
 * @out: (out caller-allocates) (array fixed-size=4): the value; unused
 *   components are set to 0
 *
 * Returns: %FALSE (@out zero) when the layer is absent
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_interpolate_layer (const LrgMeshData *self,
                                          const gchar       *name,
                                          guint              triangle,
                                          gfloat             u,
                                          gfloat             v,
                                          gfloat            *out);

/**
 * lrg_mesh_data_interpolate_skin:
 * @self: an #LrgMeshData
 * @triangle: a triangle index
 * @u: weight of the second vertex
 * @v: weight of the third vertex
 * @joints: (out caller-allocates) (array fixed-size=4): joint indices
 * @weights: (out caller-allocates) (array fixed-size=4): their weights,
 *   summing to 1
 *
 * Blends the skins of the three vertices and keeps the four strongest
 * joints: what a feather or a decal on a skinned mesh follows.
 *
 * Returns: %FALSE (joint 0, weight 1) when the mesh has no skin
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_interpolate_skin (const LrgMeshData *self,
                                         guint              triangle,
                                         gfloat             u,
                                         gfloat             v,
                                         guint16           *joints,
                                         gfloat            *weights);

/* ==========================================================================
 * Measuring and checking
 * ========================================================================== */

/**
 * lrg_mesh_data_get_bounds:
 * @self: an #LrgMeshData
 * @out_min: (out caller-allocates) (array fixed-size=3): smallest corner
 * @out_max: (out caller-allocates) (array fixed-size=3): largest corner
 *
 * Computes the box around all vertices.  Vertices that are not finite are
 * ignored.
 *
 * Returns: %FALSE (outputs zero) without finite vertices
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_get_bounds (const LrgMeshData *self,
                                   gfloat            *out_min,
                                   gfloat            *out_max);

/**
 * lrg_mesh_data_get_surface_area:
 * @self: an #LrgMeshData
 *
 * Returns: the summed area of the (finite) triangles
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_mesh_data_get_surface_area (const LrgMeshData *self);

/**
 * lrg_mesh_data_get_volume:
 * @self: an #LrgMeshData
 *
 * Returns: the enclosed volume; negative when a closed mesh is inside
 *   out, meaningless for an open one
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_mesh_data_get_volume (const LrgMeshData *self);

/**
 * lrg_mesh_data_validate:
 * @self: an #LrgMeshData
 * @error: (nullable): return location for a #GError
 *
 * Checks that every index is in range and every float (attributes and
 * layers) is finite.  An empty mesh is valid.
 *
 * Returns: %TRUE when the mesh is sound; otherwise @error names the first
 *   problem
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_validate (const LrgMeshData  *self,
                                 GError            **error);

/* ==========================================================================
 * Repairing and reshaping
 *
 * Unless noted, these need indices in range: with a bad index they warn
 * and do nothing.
 * ========================================================================== */

/**
 * lrg_mesh_data_clean:
 * @self: an #LrgMeshData
 *
 * Makes any mesh sound (lrg_mesh_data_validate() passes afterwards):
 * removes triangles with an index out of range, a repeated vertex, no
 * area or a position that is not finite, then the vertices nothing uses,
 * and sets other values that are not finite to their defaults.
 *
 * Returns: the number of triangles removed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_data_clean (LrgMeshData *self);

/**
 * lrg_mesh_data_transform:
 * @self: an #LrgMeshData
 * @matrix: (array fixed-size=16): column-major transform
 *
 * Transforms positions, normals (by the inverse transpose) and tangents.
 * A mirroring matrix also turns the triangles around, so front faces
 * stay in front.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_transform (LrgMeshData  *self,
                              const gfloat *matrix);

/**
 * lrg_mesh_data_flip:
 * @self: an #LrgMeshData
 *
 * Turns the mesh inside out: reverses every triangle and negates the
 * normals.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_flip (LrgMeshData *self);

/**
 * lrg_mesh_data_compute_normals:
 * @self: an #LrgMeshData
 * @crease_angle: degrees between two faces from which their shared edge
 *   stays sharp: 180 for smooth everywhere, 0 for flat, 30 .. 60 for most
 *   models
 *
 * Replaces the normals with angle-weighted averages of the faces around
 * each vertex.  Vertices at the same position count as one, so uv seams
 * do not show.  Below 180 vertices on sharp edges are split; the copies
 * are appended with all their attributes and existing indices keep their
 * meaning.  Tangents are dropped: compute them afterwards.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_data_compute_normals (LrgMeshData *self,
                                    gfloat       crease_angle);

/**
 * lrg_mesh_data_compute_tangents:
 * @self: an #LrgMeshData
 * @error: (nullable): return location for a #GError
 *
 * Computes tangents along increasing u.  Needs uvs; missing normals are
 * computed smooth.  Vertices shared by mirrored and unmirrored triangles
 * are split.
 *
 * Returns: %FALSE without uvs (%LRG_MESH_DATA_ERROR_MISSING) or with an
 *   index out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_compute_tangents (LrgMeshData  *self,
                                         GError      **error);

/**
 * lrg_mesh_data_orient_to_normals:
 * @self: an #LrgMeshData
 *
 * Reverses every triangle that faces away from the normals of its
 * vertices.  Use it when the normals are right and the winding is not (a
 * mesher that takes normals from a field gradient).
 *
 * Returns: the number of triangles reversed (0 without normals)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_data_orient_to_normals (LrgMeshData *self);

/**
 * lrg_mesh_data_orient_outward:
 * @self: an #LrgMeshData
 *
 * Makes the winding of each connected part consistent and closed parts
 * face outward, from the geometry alone.  An open part keeps the
 * orientation most of its triangles had.  Normals are not touched:
 * compute them afterwards when anything was reversed.
 *
 * Returns: the number of triangles reversed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_data_orient_outward (LrgMeshData *self);

/**
 * lrg_mesh_data_weld:
 * @self: an #LrgMeshData
 * @distance: vertices at most this far apart are merged (0: only equal
 *   positions)
 * @tolerance: largest difference in any component of any other attribute
 *   or layer between vertices to merge; negative to ignore them and keep
 *   the values of the first vertex.  Skins must be equal when it is not
 *   negative
 *
 * Merges vertices, then removes triangles left with a repeated vertex.
 * Vertices that are not finite are never merged.
 *
 * Returns: the number of vertices removed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_data_weld (LrgMeshData *self,
                          gfloat       distance,
                          gfloat       tolerance);

/**
 * lrg_mesh_data_remove_unused_vertices:
 * @self: an #LrgMeshData
 *
 * Removes vertices no triangle uses.  The others keep their order.
 *
 * Returns: the number of vertices removed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_data_remove_unused_vertices (LrgMeshData *self);

/**
 * lrg_mesh_data_remove_triangles:
 * @self: an #LrgMeshData
 * @remove: (array length=n_triangles): for each triangle, whether to
 *   remove it
 * @n_triangles: length of @remove (must be the triangle count)
 *
 * Removes triangles.  Submeshes shrink and are kept even when empty;
 * vertices stay.
 *
 * Returns: the number of triangles removed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_data_remove_triangles (LrgMeshData    *self,
                                      const gboolean *remove,
                                      gsize           n_triangles);

/**
 * lrg_mesh_data_unwrap:
 * @self: an #LrgMeshData
 * @unwrap: (nullable): the unwrapper, %NULL for default settings
 * @target: %LRG_MESH_ATTRIBUTE_UV or %LRG_MESH_ATTRIBUTE_UV2
 * @error: (nullable): return location for a #GError
 *
 * Gives the mesh non-overlapping texture coordinates.  Vertices are split
 * along chart seams with all their attributes and layers; triangles and
 * submeshes stay as they are.  Writing uv drops the tangents.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_unwrap (LrgMeshData       *self,
                               LrgUvUnwrap       *unwrap,
                               LrgMeshAttribute   target,
                               GError           **error);

/**
 * lrg_mesh_data_split_chunks:
 * @self: an #LrgMeshData
 * @max_vertices: most vertices per chunk, at least 3
 *   (%LRG_MESH_DATA_MAX_CHUNK_VERTICES for 16-bit indices)
 *
 * Splits the mesh into meshes of one submesh and at most @max_vertices
 * vertices each, in triangle order, with every attribute and layer.  Each
 * chunk carries the name and material slot of its submesh.  Empty
 * submeshes give no chunk.
 *
 * Returns: (transfer full) (element-type LrgMeshData): the chunks (the
 *   array frees them); empty without triangles or with an index out of
 *   range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GPtrArray * lrg_mesh_data_split_chunks (const LrgMeshData *self,
                                        guint              max_vertices);

/* ==========================================================================
 * Conversion
 * ========================================================================== */

/**
 * lrg_mesh_data_new_from_uv_mesh:
 * @mesh: an #LrgUvMesh
 *
 * Copies positions, triangles, normals, uv and uv2.
 *
 * Returns: (transfer full): a new mesh
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_new_from_uv_mesh (LrgUvMesh *mesh);

/**
 * lrg_mesh_data_to_uv_mesh:
 * @self: an #LrgMeshData
 * @error: (nullable): return location for a #GError
 *
 * Copies positions, triangles, normals, uv and uv2.  An #LrgUvMesh holds
 * nothing else; to unwrap without losing colours, layers and submeshes
 * use lrg_mesh_data_unwrap().
 *
 * Returns: (transfer full) (nullable): the mesh, or %NULL without
 *   triangles or with an index out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgUvMesh * lrg_mesh_data_to_uv_mesh (const LrgMeshData  *self,
                                      GError            **error);

/**
 * lrg_mesh_data_new_from_raylib:
 * @mesh: (not nullable): a raylib `Mesh *` with CPU data
 * @error: (nullable): return location for a #GError
 *
 * Copies the bind pose, triangles and every attribute of a raylib mesh.
 * Its 8-bit display colours become linear.  Needs no window.
 *
 * Returns: (transfer full) (nullable): the mesh, or %NULL without CPU
 *   vertices
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_new_from_raylib (gconstpointer   mesh,
                                             GError        **error);

/**
 * lrg_mesh_data_new_from_mesh:
 * @mesh: a #GrlMesh
 * @error: (nullable): return location for a #GError
 *
 * Copies a #GrlMesh, see lrg_mesh_data_new_from_raylib().
 *
 * Returns: (transfer full) (nullable): the mesh, or %NULL without CPU
 *   vertices
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_new_from_mesh (GrlMesh  *mesh,
                                           GError  **error);

/**
 * lrg_mesh_data_new_from_model:
 * @model: a #GrlModel
 * @error: (nullable): return location for a #GError
 *
 * Copies every mesh of a model in its bind pose, with the model's own
 * transform applied.  Submesh i is mesh i of the model and has its
 * material index as slot.  Chunks of a model made by
 * lrg_mesh_data_to_model() stay separate; lrg_mesh_data_weld() with
 * (0, 0) joins their vertices again.
 *
 * Returns: (transfer full) (nullable): the mesh, or %NULL when no mesh of
 *   the model has CPU vertices
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_new_from_model (GrlModel  *model,
                                            GError   **error);

/**
 * lrg_mesh_data_to_raylib:
 * @self: an #LrgMeshData with at most %LRG_MESH_DATA_MAX_CHUNK_VERTICES
 *   vertices
 * @out_mesh: (not nullable): a raylib `Mesh *` to fill
 * @error: (nullable): return location for a #GError
 *
 * Fills @out_mesh (zeroed first) with newly allocated raylib arrays that
 * UnloadMesh() frees: positions, indices and every attribute the mesh
 * has.  Colours are written for display and clamped to 0 .. 1.  Submeshes
 * and layers have no place there.  Nothing is uploaded; needs no window.
 *
 * Returns: %FALSE without triangles, with an index out of range, too many
 *   vertices or a joint above 255
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_to_raylib (const LrgMeshData  *self,
                                  gpointer            out_mesh,
                                  GError            **error);

/**
 * lrg_mesh_data_to_model:
 * @self: an #LrgMeshData of any size
 * @error: (nullable): return location for a #GError
 *
 * Uploads the mesh as a model: one model mesh per chunk of
 * lrg_mesh_data_split_chunks(), with every attribute, and one default
 * (white) material per material slot.  A mesh without normals gets smooth
 * or flat ones, see lrg_mesh_data_set_smooth().  Layers are not uploaded.
 * The model has skin attributes but no skeleton.
 *
 * Needs a graphics context.  To put a mesh in a world, give it to
 * lrg_mesh_renderer_component_set_mesh_data() instead.
 *
 * Returns: (transfer full) (nullable): the model
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlModel * lrg_mesh_data_to_model (const LrgMeshData  *self,
                                   GError            **error);

/**
 * lrg_mesh_data_to_bvh:
 * @self: an #LrgMeshData
 * @error: (nullable): return location for a #GError
 *
 * Builds a ray tracing hierarchy.  #LrgBakeHit.triangle is the index of a
 * triangle of this mesh.  Triangles with a vertex that is not finite are
 * kept but never hit.  An empty mesh gives an empty hierarchy.
 *
 * #LrgMeshSurface wraps one with sampling and closest points.
 *
 * Returns: (transfer full) (nullable): the hierarchy, or %NULL with an
 *   index out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgBakeBvh * lrg_mesh_data_to_bvh (const LrgMeshData  *self,
                                   GError            **error);

/* ==========================================================================
 * Files
 * ========================================================================== */

/**
 * lrg_mesh_data_to_bytes:
 * @self: an #LrgMeshData
 *
 * Packs the mesh with all its attributes, layers and submeshes, exactly.
 * The bytes can be read on every machine.
 *
 * Returns: (transfer full): the bytes
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_mesh_data_to_bytes (const LrgMeshData *self);

/**
 * lrg_mesh_data_new_from_bytes: (constructor)
 * @bytes: what lrg_mesh_data_to_bytes() gave
 * @error: (nullable): return location for a #GError
 *
 * Reads a packed mesh.  Bytes from others are safe to read: everything is
 * checked, and arrays that unpack to far more than the number of vertices
 * and triangles accounts for are refused.
 *
 * Returns: (transfer full) (nullable): the mesh, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_new_from_bytes (GBytes  *bytes,
                                            GError **error);

/**
 * lrg_mesh_data_save_to_file:
 * @self: an #LrgMeshData
 * @path: the file to write, by custom with the ending .rmesh
 * @error: (nullable): return location for a #GError
 *
 * Writes lrg_mesh_data_to_bytes() to a file, which a level can name as a
 * mesh.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_save_to_file (const LrgMeshData  *self,
                                     const gchar        *path,
                                     GError            **error);

/**
 * lrg_mesh_data_new_from_file: (constructor)
 * @path: a .rmesh file
 * @error: (nullable): return location for a #GError
 *
 * Reads a file written by lrg_mesh_data_save_to_file().
 *
 * Returns: (transfer full) (nullable): the mesh, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_new_from_file (const gchar  *path,
                                           GError      **error);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgMeshData, lrg_mesh_data_free)

G_END_DECLS
