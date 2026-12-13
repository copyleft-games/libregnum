/* lrg-deformable-mesh.h - Meshes that dent (metal props, car bodies)
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * An LrgDeformableMesh is a mesh that deforms plastically where it is
 * hit: the vertices near the hit move in, by a depth the hit's energy
 * buys against the material's yield strength, never further than the
 * material's maximum deformation from where they started. Normals and
 * the convex collision shape follow. Damage beyond its tear energy tears
 * it apart along a fracture.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "lrg-destruction-types.h"
#include "lrg-destruction-material.h"
#include "../physics/lrg-fracture.h"

G_BEGIN_DECLS

#define LRG_TYPE_DEFORMABLE_MESH (lrg_deformable_mesh_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDeformableMesh, lrg_deformable_mesh, LRG, DEFORMABLE_MESH, GObject)

/**
 * lrg_deformable_mesh_new:
 * @id: a stable id, unique within the #LrgDestructionWorld
 * @material: (nullable): the material (default: the "metal" preset);
 *   its yield strength and maximum deformation drive the dents
 *
 * Returns: (transfer full): a new #LrgDeformableMesh without a mesh
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDeformableMesh * lrg_deformable_mesh_new (const gchar            *id,
                                             LrgDestructionMaterial *material);

/**
 * lrg_deformable_mesh_set_mesh:
 * @self: an #LrgDeformableMesh
 * @n_vertices: number of vertices (>= 4)
 * @positions: (array) (element-type gfloat): 3 floats per vertex, in the
 *   mesh's own frame
 * @n_indices: number of indices (a multiple of 3)
 * @indices: (array length=n_indices): triangles, counter-clockwise
 * @error: (nullable): return location for an error
 *
 * Sets the undeformed mesh (copied). Dents move vertices, so a mesh with
 * finely spaced vertices dents smoothly; a box of 8 corners barely can
 * (see lrg_deformable_mesh_set_box()). Resets every dent.
 *
 * Returns: %TRUE, or %FALSE with %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_deformable_mesh_set_mesh (LrgDeformableMesh  *self,
                                       guint               n_vertices,
                                       const gfloat       *positions,
                                       guint               n_indices,
                                       const guint32      *indices,
                                       GError            **error);

/**
 * lrg_deformable_mesh_set_box:
 * @self: an #LrgDeformableMesh
 * @half_extents: (array fixed-size=3): half the box's size
 * @subdivisions: quads along each edge of each face (1 .. 64)
 * @error: (nullable): return location for an error
 *
 * A box centred on its origin, each face a grid of @subdivisions²
 * quads with shared vertices, so dents are smooth.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_deformable_mesh_set_box (LrgDeformableMesh  *self,
                                      const gfloat       *half_extents,
                                      guint               subdivisions,
                                      GError            **error);

/**
 * lrg_deformable_mesh_set_transform:
 * @self: an #LrgDeformableMesh
 * @matrix: (array fixed-size=16): the rigid mesh-to-world matrix,
 *   column-major
 *
 * Where a mesh without a body stands.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_deformable_mesh_set_transform (LrgDeformableMesh *self,
                                        const gfloat      *matrix);

/**
 * lrg_deformable_mesh_get_transform:
 * @self: an #LrgDeformableMesh
 * @out: (out caller-allocates) (array fixed-size=16): the mesh-to-world
 *   matrix now (the body's when it follows one)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_deformable_mesh_get_transform (LrgDeformableMesh *self,
                                        gfloat            *out);

/**
 * lrg_deformable_mesh_set_body:
 * @self: an #LrgDeformableMesh
 * @body: a body of the destruction world's dynamics world (a car), or
 *   %G_MAXUINT for none
 *
 * Follows @body: the mesh's frame is the body's, every dent gives the
 * body a new convex hull shape (lrg_dynamics_world_set_shape()), and
 * once the mesh is in a destruction world the body's contacts become
 * damage (a car that crashes dents). Set it before adding the mesh.
 * Without one, adding the mesh to a destruction world with a dynamics
 * world gives it a static body of its own.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_deformable_mesh_set_body (LrgDeformableMesh *self,
                                   guint              body);

/**
 * lrg_deformable_mesh_get_body:
 * @self: an #LrgDeformableMesh
 *
 * Returns: the body followed or owned, or %G_MAXUINT
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_deformable_mesh_get_body (LrgDeformableMesh *self);

/**
 * lrg_deformable_mesh_set_tear_fracture:
 * @self: an #LrgDeformableMesh
 * @fracture: (nullable): a built fracture of the same shape (the mesh's
 *   frame)
 *
 * Without a fracture a mesh only dents; with one, damage beyond
 * #LrgDeformableMesh:tear-energy tears it into the fracture's chunks.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_deformable_mesh_set_tear_fracture (LrgDeformableMesh *self,
                                            LrgFracture       *fracture);

/**
 * lrg_deformable_mesh_dent:
 * @self: an #LrgDeformableMesh
 * @point: (array fixed-size=3): the hit point, world space
 * @direction: (array fixed-size=3) (nullable): the push direction,
 *   world space; %NULL pushes every vertex away from @point (a blast)
 * @radius: the dent's radius in metres (> 0)
 * @depth: how far the centre moves in metres (>= 0)
 *
 * Moves each vertex within @radius of @point by depth (1 - (d / r)²)²
 * along the push, then pulls it back to within the material's maximum
 * deformation of its rest position. The dents of apply_damage go
 * through this.
 *
 * Returns: the number of vertices moved
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_deformable_mesh_dent (LrgDeformableMesh *self,
                                const gdouble     *point,
                                const gdouble     *direction,
                                gdouble            radius,
                                gdouble            depth);

/**
 * lrg_deformable_mesh_get_positions:
 * @self: an #LrgDeformableMesh
 * @n_floats: (out) (optional): 3 * the vertex count
 *
 * Returns: (array length=n_floats) (transfer none) (nullable): the
 *   deformed vertices, in the mesh's frame
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_deformable_mesh_get_positions (LrgDeformableMesh *self,
                                                  guint             *n_floats);

/**
 * lrg_deformable_mesh_get_normals:
 * @self: an #LrgDeformableMesh
 * @n_floats: (out) (optional): 3 * the vertex count
 *
 * Returns: (array length=n_floats) (transfer none) (nullable): smooth
 *   normals of the deformed mesh
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_deformable_mesh_get_normals (LrgDeformableMesh *self,
                                                guint             *n_floats);

/**
 * lrg_deformable_mesh_get_indices:
 * @self: an #LrgDeformableMesh
 * @n_indices: (out) (optional): the index count
 *
 * Returns: (array length=n_indices) (transfer none) (nullable): the
 *   triangles
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
const guint32 * lrg_deformable_mesh_get_indices (LrgDeformableMesh *self,
                                                 guint             *n_indices);

/**
 * lrg_deformable_mesh_get_max_displacement:
 * @self: an #LrgDeformableMesh
 *
 * Returns: the largest distance a vertex moved from its rest position
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_deformable_mesh_get_max_displacement (LrgDeformableMesh *self);

/**
 * lrg_deformable_mesh_get_damage:
 * @self: an #LrgDeformableMesh
 *
 * Returns: the effective damage (J) taken since the last restore
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_deformable_mesh_get_damage (LrgDeformableMesh *self);

/**
 * lrg_deformable_mesh_get_volume:
 * @self: an #LrgDeformableMesh
 *
 * Returns: the deformed mesh's volume (divergence theorem; meaningful
 *   for a closed mesh)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_deformable_mesh_get_volume (LrgDeformableMesh *self);

/**
 * lrg_deformable_mesh_set_color:
 * @self: an #LrgDeformableMesh
 * @rgba: (array fixed-size=4): the vertex colour
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_deformable_mesh_set_color (LrgDeformableMesh *self,
                                    const guint8      *rgba);

/**
 * lrg_deformable_mesh_set_shader:
 * @self: an #LrgDeformableMesh
 * @shader: (nullable): the shader to draw with (lrg_light_set_get_shader()
 *   for lighting)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_deformable_mesh_set_shader (LrgDeformableMesh *self,
                                     GrlShader         *shader);

/**
 * lrg_deformable_mesh_get_gpu_mesh:
 * @self: an #LrgDeformableMesh
 *
 * The uploaded mesh, made on first use and updated in place after dents
 * (needs a graphics context).
 *
 * Returns: (transfer none) (nullable): the mesh, or %NULL without GL or
 *   a mesh
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
GrlMesh * lrg_deformable_mesh_get_gpu_mesh (LrgDeformableMesh *self);

/**
 * lrg_deformable_mesh_draw:
 * @self: an #LrgDeformableMesh
 *
 * Draws the mesh at lrg_deformable_mesh_get_transform() inside a 3D
 * mode, or nothing once it tore.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_deformable_mesh_draw (LrgDeformableMesh *self);

/**
 * lrg_deformable_mesh_release_gpu:
 * @self: an #LrgDeformableMesh
 *
 * Frees the uploaded mesh (before the window closes).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_deformable_mesh_release_gpu (LrgDeformableMesh *self);

G_END_DECLS
