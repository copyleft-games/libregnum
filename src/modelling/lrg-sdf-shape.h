/* lrg-sdf-shape.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSdfShape - a node of a shape graph: a primitive, a combination of
 * shapes or a deformation of them, with a transform, a colour and a
 * material slot.  Graphs are built in code or read from YAML, and turned
 * into a mesh with lrg_sdf_shape_to_mesh() or an #LrgSdfMesher.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../lrg-types.h"
#include "../lrg-version.h"
#include "../scene/lrg-mesh-data.h"
#include "../shading/lrg-sdf.h"

G_BEGIN_DECLS

/**
 * LRG_SDF_SHAPE_FORMAT_VERSION:
 *
 * The version lrg_sdf_shape_to_data() writes.
 *
 * Since: 0.34
 */
#define LRG_SDF_SHAPE_FORMAT_VERSION (1)

/**
 * LrgSdfShapeType:
 * @LRG_SDF_SHAPE_SPHERE: a ball: radius
 * @LRG_SDF_SHAPE_ELLIPSOID: an ellipsoid: radii (3)
 * @LRG_SDF_SHAPE_BOX: a box: size (3, full), round (edge radius)
 * @LRG_SDF_SHAPE_CAPSULE: a round stick: from (3), to (3), radius
 * @LRG_SDF_SHAPE_ROUND_CONE: a round stick that changes thickness: from (3),
 *   to (3), radius (at from), radius2 (at to)
 * @LRG_SDF_SHAPE_CYLINDER: a cylinder along Y: radius, height, round
 * @LRG_SDF_SHAPE_CONE: a truncated cone along Y: radius (bottom), radius2
 *   (top), height, round
 * @LRG_SDF_SHAPE_TORUS: a ring around Y: radius (of the ring), radius2 (of
 *   the tube)
 * @LRG_SDF_SHAPE_PLANE: everything below a plane: normal (3), offset
 * @LRG_SDF_SHAPE_MESH: a triangle mesh (lrg_sdf_shape_new_mesh())
 * @LRG_SDF_SHAPE_FUNCTION: a C function (lrg_sdf_shape_new_function())
 * @LRG_SDF_SHAPE_UNION: the children together: smooth
 * @LRG_SDF_SHAPE_SUBTRACT: the first child without the others: smooth
 * @LRG_SDF_SHAPE_INTERSECT: what is in every child: smooth
 * @LRG_SDF_SHAPE_ROUND: the children grown (or, negative, shrunk): distance
 * @LRG_SDF_SHAPE_SHELL: only the skin of the children: thickness
 * @LRG_SDF_SHAPE_MIRROR: the children and their mirror image: axis, offset
 *   (of the mirror along the axis), smooth
 * @LRG_SDF_SHAPE_TWIST: the children turned more and more along an axis:
 *   axis, angle (radians per unit)
 * @LRG_SDF_SHAPE_BEND: the children curved along an axis: axis (the
 *   direction that bends), toward (the axis it bends to), angle (radians
 *   per unit), from, to (where along axis it bends; everywhere when equal)
 * @LRG_SDF_SHAPE_TAPER: the children scaled across an axis: axis, from, to
 *   (positions along it), scale_from, scale_to
 * @LRG_SDF_SHAPE_DISPLACE: the surface of the children moved by noise:
 *   amplitude, frequency, octaves, seed
 *
 * What a shape is, with its parameters (lrg_sdf_shape_set_param(),
 * lrg_sdf_shape_set_vector()).  A combination with "smooth" above 0 blends
 * over about that distance.  Deformations treat several children as their
 * union.  An axis is 0, 1 or 2 for X, Y or Z (x, y, z in YAML).
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_SDF_SHAPE_SPHERE,
	LRG_SDF_SHAPE_ELLIPSOID,
	LRG_SDF_SHAPE_BOX,
	LRG_SDF_SHAPE_CAPSULE,
	LRG_SDF_SHAPE_ROUND_CONE,
	LRG_SDF_SHAPE_CYLINDER,
	LRG_SDF_SHAPE_CONE,
	LRG_SDF_SHAPE_TORUS,
	LRG_SDF_SHAPE_PLANE,
	LRG_SDF_SHAPE_MESH,
	LRG_SDF_SHAPE_FUNCTION,
	LRG_SDF_SHAPE_UNION,
	LRG_SDF_SHAPE_SUBTRACT,
	LRG_SDF_SHAPE_INTERSECT,
	LRG_SDF_SHAPE_ROUND,
	LRG_SDF_SHAPE_SHELL,
	LRG_SDF_SHAPE_MIRROR,
	LRG_SDF_SHAPE_TWIST,
	LRG_SDF_SHAPE_BEND,
	LRG_SDF_SHAPE_TAPER,
	LRG_SDF_SHAPE_DISPLACE
} LrgSdfShapeType;

LRG_AVAILABLE_IN_ALL
GType lrg_sdf_shape_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SDF_SHAPE_TYPE (lrg_sdf_shape_type_get_type ())

#define LRG_TYPE_SDF_SHAPE (lrg_sdf_shape_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSdfShape, lrg_sdf_shape, LRG, SDF_SHAPE, GObject)

/* ==========================================================================
 * Construction
 * ========================================================================== */

/**
 * lrg_sdf_shape_new:
 * @type: what the shape is; not %LRG_SDF_SHAPE_MESH or
 *   %LRG_SDF_SHAPE_FUNCTION
 *
 * Creates a shape with default parameters: primitives fit the box from -1
 * to 1, deformations change nothing yet.
 *
 * Returns: (transfer full): a new #LrgSdfShape
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSdfShape * lrg_sdf_shape_new (LrgSdfShapeType type);

/**
 * lrg_sdf_shape_new_combined:
 * @type: %LRG_SDF_SHAPE_UNION, %LRG_SDF_SHAPE_SUBTRACT or
 *   %LRG_SDF_SHAPE_INTERSECT
 * @a: the first shape
 * @b: the second shape
 * @smooth: the blend distance, 0 for a hard edge
 *
 * Combines two shapes.
 *
 * Returns: (transfer full): a new #LrgSdfShape
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSdfShape * lrg_sdf_shape_new_combined (LrgSdfShapeType  type,
                                          LrgSdfShape     *a,
                                          LrgSdfShape     *b,
                                          gfloat           smooth);

/**
 * lrg_sdf_shape_new_mesh:
 * @mesh: a mesh that encloses a volume
 * @error: (nullable): return location for a #GError
 *
 * Makes a copy of a mesh a shape, through an #LrgMeshField.  Its vertex
 * colours and material slots are kept.
 *
 * Returns: (transfer full) (nullable): a new #LrgSdfShape, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSdfShape * lrg_sdf_shape_new_mesh (const LrgMeshData  *mesh,
                                      GError            **error);

/**
 * lrg_sdf_shape_new_function:
 * @func: (scope notified) (closure user_data) (destroy destroy): a distance
 *   field, negative inside
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 * @min: (array fixed-size=3): the lowest corner of a box around the shape
 * @max: (array fixed-size=3): the highest corner
 *
 * Makes a C function a shape.  A graph with one is evaluated on one
 * thread.
 *
 * Returns: (transfer full): a new #LrgSdfShape
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSdfShape * lrg_sdf_shape_new_function (LrgSdf3Func     func,
                                          gpointer        user_data,
                                          GDestroyNotify  destroy,
                                          const gfloat   *min,
                                          const gfloat   *max);

/**
 * lrg_sdf_shape_new_from_data:
 * @data: YAML text
 * @length: its length in bytes, or -1 when it ends with a zero
 * @error: (nullable): return location for a #GError
 *
 * Reads a shape graph.  Unknown keys and values out of range are errors
 * (%LRG_MESH_DATA_ERROR_INVALID) that name the place.
 *
 * Returns: (transfer full) (nullable): the root shape, or %NULL on error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSdfShape * lrg_sdf_shape_new_from_data (const gchar  *data,
                                           gssize        length,
                                           GError      **error);

/**
 * lrg_sdf_shape_new_from_file:
 * @path: (type filename): a YAML file
 * @error: (nullable): return location for a #GError
 *
 * Reads a shape graph from a file.
 *
 * Returns: (transfer full) (nullable): the root shape, or %NULL on error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSdfShape * lrg_sdf_shape_new_from_file (const gchar  *path,
                                           GError      **error);

/**
 * lrg_sdf_shape_to_data:
 * @self: an #LrgSdfShape
 * @length: (out) (optional): length of the text
 * @error: (nullable): return location for a #GError
 *
 * Writes the graph as YAML.  Shapes made from a mesh or a function cannot
 * be written.  A child used twice is written twice.
 *
 * Returns: (transfer full) (nullable): the text, or %NULL on error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_sdf_shape_to_data (LrgSdfShape  *self,
                               gsize        *length,
                               GError      **error);

/**
 * lrg_sdf_shape_save_to_file:
 * @self: an #LrgSdfShape
 * @path: (type filename): the file to write
 * @error: (nullable): return location for a #GError
 *
 * Writes the graph to a YAML file.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sdf_shape_save_to_file (LrgSdfShape  *self,
                                     const gchar  *path,
                                     GError      **error);

/* ==========================================================================
 * The node
 * ========================================================================== */

/**
 * lrg_sdf_shape_get_shape_type:
 * @self: an #LrgSdfShape
 *
 * Returns: what the shape is
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSdfShapeType lrg_sdf_shape_get_shape_type (LrgSdfShape *self);

/**
 * lrg_sdf_shape_set_name:
 * @self: an #LrgSdfShape
 * @name: (nullable): a name
 *
 * Names the shape for lrg_sdf_shape_find().
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sdf_shape_set_name (LrgSdfShape *self,
                             const gchar *name);

/**
 * lrg_sdf_shape_get_name:
 * @self: an #LrgSdfShape
 *
 * Returns: (nullable): the name
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_sdf_shape_get_name (LrgSdfShape *self);

/**
 * lrg_sdf_shape_find:
 * @self: an #LrgSdfShape
 * @name: a name
 *
 * Looks for a shape in the graph below and including @self.
 *
 * Returns: (transfer none) (nullable): the first one called @name
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSdfShape * lrg_sdf_shape_find (LrgSdfShape *self,
                                  const gchar *name);

/**
 * lrg_sdf_shape_get_param_names:
 * @self: an #LrgSdfShape
 *
 * Returns: (transfer full) (array zero-terminated=1): the parameters a
 *   shape of this type has
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_sdf_shape_get_param_names (LrgSdfShape *self);

/**
 * lrg_sdf_shape_set_param:
 * @self: an #LrgSdfShape
 * @name: a parameter with one value
 * @value: the value
 *
 * Sets a parameter.
 *
 * Returns: %FALSE (nothing changed) when this type of shape has no such
 *   parameter or @value is out of its range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sdf_shape_set_param (LrgSdfShape *self,
                                  const gchar *name,
                                  gfloat       value);

/**
 * lrg_sdf_shape_get_param:
 * @self: an #LrgSdfShape
 * @name: a parameter with one value
 *
 * Returns: the value, or 0 when there is no such parameter
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_sdf_shape_get_param (LrgSdfShape *self,
                                const gchar *name);

/**
 * lrg_sdf_shape_set_vector:
 * @self: an #LrgSdfShape
 * @name: a parameter with three values
 * @x: the first value
 * @y: the second value
 * @z: the third value
 *
 * Sets a parameter of three values.
 *
 * Returns: %FALSE (nothing changed) when this type of shape has no such
 *   parameter or a value is out of its range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sdf_shape_set_vector (LrgSdfShape *self,
                                   const gchar *name,
                                   gfloat       x,
                                   gfloat       y,
                                   gfloat       z);

/**
 * lrg_sdf_shape_get_vector:
 * @self: an #LrgSdfShape
 * @name: a parameter with three values
 * @out: (out caller-allocates) (array fixed-size=3): the values
 *
 * Returns: %FALSE when there is no such parameter
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sdf_shape_get_vector (LrgSdfShape *self,
                                   const gchar *name,
                                   gfloat      *out);

/**
 * lrg_sdf_shape_add_child:
 * @self: a combination or a deformation
 * @child: (transfer none): the shape to add; it may have other parents
 *
 * Adds a child.  @self takes its own reference.
 *
 * Returns: %FALSE when @self is a primitive or the graph would contain
 *   itself
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sdf_shape_add_child (LrgSdfShape *self,
                                  LrgSdfShape *child);

/**
 * lrg_sdf_shape_remove_child:
 * @self: an #LrgSdfShape
 * @index: a child index
 *
 * Removes a child.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sdf_shape_remove_child (LrgSdfShape *self,
                                 guint        index);

/**
 * lrg_sdf_shape_get_n_children:
 * @self: an #LrgSdfShape
 *
 * Returns: the number of children
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_sdf_shape_get_n_children (LrgSdfShape *self);

/**
 * lrg_sdf_shape_get_child:
 * @self: an #LrgSdfShape
 * @index: a child index
 *
 * Returns: (transfer none) (nullable): the child, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSdfShape * lrg_sdf_shape_get_child (LrgSdfShape *self,
                                       guint        index);

/**
 * lrg_sdf_shape_set_location:
 * @self: an #LrgSdfShape
 * @x: X
 * @y: Y
 * @z: Z
 *
 * Moves the shape (in its parent's space).
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sdf_shape_set_location (LrgSdfShape *self,
                                 gfloat       x,
                                 gfloat       y,
                                 gfloat       z);

/**
 * lrg_sdf_shape_set_rotation:
 * @self: an #LrgSdfShape
 * @x: angle about X in radians
 * @y: angle about Y in radians
 * @z: angle about Z in radians
 *
 * Turns the shape, first about X, then Y, then Z, as
 * lrg_math3d_compose() does.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sdf_shape_set_rotation (LrgSdfShape *self,
                                 gfloat       x,
                                 gfloat       y,
                                 gfloat       z);

/**
 * lrg_sdf_shape_set_scale:
 * @self: an #LrgSdfShape
 * @x: factor along X, not 0
 * @y: factor along Y, not 0
 * @z: factor along Z, not 0
 *
 * Scales the shape.  With three different factors the distances become
 * estimates, which makes blends narrower along the stretched axis.
 *
 * Returns: %FALSE (nothing changed) for a factor of 0
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sdf_shape_set_scale (LrgSdfShape *self,
                                  gfloat       x,
                                  gfloat       y,
                                  gfloat       z);

/**
 * lrg_sdf_shape_get_transform:
 * @self: an #LrgSdfShape
 * @out_location: (out caller-allocates) (array fixed-size=3) (optional): the
 *   location
 * @out_rotation: (out caller-allocates) (array fixed-size=3) (optional):
 *   Euler radians
 * @out_scale: (out caller-allocates) (array fixed-size=3) (optional): the
 *   factors
 *
 * Gets the transform.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sdf_shape_get_transform (LrgSdfShape *self,
                                  gfloat      *out_location,
                                  gfloat      *out_rotation,
                                  gfloat      *out_scale);

/**
 * lrg_sdf_shape_set_color:
 * @self: an #LrgSdfShape
 * @r: red, 0 .. 1
 * @g: green, 0 .. 1
 * @b: blue, 0 .. 1
 * @a: alpha, 0 .. 1
 *
 * Sets the colour of the shape as seen on screen (like the base colour of
 * an #LrgMaterial).  Shapes below without a colour of their own take it.
 * Smooth combinations blend the colours, in linear light.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sdf_shape_set_color (LrgSdfShape *self,
                              gfloat       r,
                              gfloat       g,
                              gfloat       b,
                              gfloat       a);

/**
 * lrg_sdf_shape_unset_color:
 * @self: an #LrgSdfShape
 *
 * Makes the shape take the colour of its parent again.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sdf_shape_unset_color (LrgSdfShape *self);

/**
 * lrg_sdf_shape_get_color:
 * @self: an #LrgSdfShape
 * @out: (out caller-allocates) (array fixed-size=4): the colour
 *
 * Returns: %FALSE when the shape has no colour of its own
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sdf_shape_get_color (LrgSdfShape *self,
                                  gfloat      *out);

/**
 * lrg_sdf_shape_set_material_slot:
 * @self: an #LrgSdfShape
 * @slot: a material slot, or -1 to take that of the parent
 *
 * Sets the material slot of the mesh triangles this shape makes.  Slots do
 * not blend: the nearest shape wins.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sdf_shape_set_material_slot (LrgSdfShape *self,
                                      gint         slot);

/**
 * lrg_sdf_shape_get_material_slot:
 * @self: an #LrgSdfShape
 *
 * Returns: the material slot, or -1 without one
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_sdf_shape_get_material_slot (LrgSdfShape *self);

/* ==========================================================================
 * Use
 * ========================================================================== */

/**
 * lrg_sdf_shape_distance:
 * @self: an #LrgSdfShape
 * @point: (array fixed-size=3): a point
 *
 * Evaluates the graph.  May be called from several threads while nothing
 * changes the graph, unless it contains a function that may not.
 *
 * Returns: the signed distance to the shape, negative inside; an estimate
 *   where the graph blends, deforms or scales unevenly
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_sdf_shape_distance (LrgSdfShape  *self,
                               const gfloat *point);

/**
 * lrg_sdf_shape_get_bounds:
 * @self: an #LrgSdfShape
 * @out_min: (out caller-allocates) (array fixed-size=3): the lowest corner
 * @out_max: (out caller-allocates) (array fixed-size=3): the highest corner
 *
 * Gets a box that contains the whole shape.  It may be larger than needed.
 * An empty shape gives a box of size 0.
 *
 * Returns: %FALSE when the shape has no end (a plane)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sdf_shape_get_bounds (LrgSdfShape *self,
                                   gfloat      *out_min,
                                   gfloat      *out_max);

/**
 * lrg_sdf_shape_to_mesh:
 * @self: an #LrgSdfShape
 * @resolution: cells along the longest side of the shape (fewer for some
 *   strong deformations, see lrg_sdf_mesher_build_shape())
 * @error: (nullable): return location for a #GError
 *
 * Meshes the shape on all processors.  Use an #LrgSdfMesher for sharp
 * edges, a fixed cell size or a shape without end.
 *
 * Returns: (transfer full) (nullable): a new mesh with normals (and colours
 *   and submeshes when the graph has them), or %NULL on error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_sdf_shape_to_mesh (LrgSdfShape  *self,
                                     guint         resolution,
                                     GError      **error);

G_END_DECLS
