/* lrg-mass.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMass: how heavy something is, where it balances and how it resists being
 * turned.  Masses can be put together and taken apart; the sums stay.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../physics/lrg-physics-shape.h"

G_BEGIN_DECLS

typedef struct _LrgMass LrgMass;

/**
 * LrgMass:
 * @mass: kg
 * @volume: of matter, m3
 * @center: (array fixed-size=3): the balance point, m
 * @inertia: (array fixed-size=6): about the balance point: xx, yy, zz, xy, xz, yz,
 *   kg m2.  The last three are elements of the tensor, that is minus the products
 *   of inertia
 *
 * All of it in the coordinates of the thing.
 *
 * Since: 0.38
 */
struct _LrgMass
{
	gdouble mass;
	gdouble volume;
	gdouble center[3];
	gdouble inertia[6];
};

LRG_AVAILABLE_IN_ALL
GType lrg_mass_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_MASS (lrg_mass_get_type ())

/**
 * LrgMassMesh:
 * @LRG_MASS_MESH_CLOSED: every edge has a face on both sides: the volume is exact
 * @LRG_MASS_MESH_CAPPED: it has holes; they were closed with flat fans, so that a
 *   cup is taken for a full one
 * @LRG_MASS_MESH_FLAT: a sheet: there is no volume to be found
 * @LRG_MASS_MESH_INSIDE_OUT: closed, but its faces look inwards; turned round
 *
 * What came of looking for the volume of triangles.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_MASS_MESH_CLOSED,
	LRG_MASS_MESH_CAPPED,
	LRG_MASS_MESH_FLAT,
	LRG_MASS_MESH_INSIDE_OUT
} LrgMassMesh;

LRG_AVAILABLE_IN_ALL
GType lrg_mass_mesh_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_MASS_MESH (lrg_mass_mesh_get_type ())

/**
 * lrg_mass_new:
 *
 * Returns: (transfer full): nothing: 0 kg at the origin
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgMass * lrg_mass_new (void);

/**
 * lrg_mass_copy:
 * @self: an #LrgMass
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgMass * lrg_mass_copy (const LrgMass *self);

/**
 * lrg_mass_free:
 * @self: (transfer full) (nullable): an #LrgMass
 *
 * Frees it.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_mass_free (LrgMass *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgMass, lrg_mass_free)

/**
 * lrg_mass_init_shape:
 * @self: (out caller-allocates): an #LrgMass
 * @shape: a shape with a volume, or a triangle mesh
 * @density: kg/m3
 * @wall: how thick its wall is, m; 0 for solid through and through
 *
 * The mass of a shape, by exact formulas for boxes, balls, cylinders, capsules and
 * what is put together of them, solid or hollow, and for solid hulls and meshes.
 * The wall of a hull or mesh is exact where three faces meet at each corner, as long
 * as it is thinner than its smallest face is wide, and close to it elsewhere.  The
 * wall lies inside the shape.
 *
 * Returns: %FALSE when no volume can be found (a plane, a height field, a sheet
 *   without a wall, numbers that are none): @self is then 0 kg
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mass_init_shape (LrgMass         *self,
                              LrgPhysicsShape *shape,
                              gdouble          density,
                              gdouble          wall);

/**
 * lrg_mass_init_mesh:
 * @self: (out caller-allocates): an #LrgMass
 * @positions: (array length=n_floats): x, y, z by corner, m
 * @n_floats: how many numbers @positions has
 * @indices: (array length=n_indices) (nullable): three by triangle; %NULL when each
 *   three corners are one
 * @n_indices: how many
 * @density: kg/m3
 * @wall: how thick its wall is, m; 0 for solid
 * @out_mesh: (out) (optional): what kind of mesh it is
 *
 * The mass of triangles, by the divergence theorem.  Corners at the same place are
 * one.  With a @wall a mesh that is open or flat weighs its area times that.
 *
 * Returns: %FALSE when it has neither volume nor wall
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mass_init_mesh (LrgMass       *self,
                             const gfloat  *positions,
                             guint          n_floats,
                             const guint   *indices,
                             guint          n_indices,
                             gdouble        density,
                             gdouble        wall,
                             LrgMassMesh   *out_mesh);

/**
 * lrg_mass_init_point:
 * @self: (out caller-allocates): an #LrgMass
 * @mass: kg
 * @position: (array fixed-size=3) (nullable): where, %NULL for the origin
 *
 * All of it in one point.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_mass_init_point (LrgMass       *self,
                          gdouble        mass,
                          const gdouble *position);

/**
 * lrg_mass_add:
 * @self: an #LrgMass
 * @other: another, in the same coordinates
 *
 * Puts the two together (Huygens and Steiner).
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_mass_add (LrgMass       *self,
                   const LrgMass *other);

/**
 * lrg_mass_subtract:
 * @self: an #LrgMass
 * @part: a part of it, in the same coordinates
 *
 * Takes a part away: what is left and the part are the whole again.
 *
 * Returns: %FALSE, and nothing is changed, when @part cannot be a part of it: when
 *   less than nothing would be left
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mass_subtract (LrgMass       *self,
                            const LrgMass *part);

/**
 * lrg_mass_scale:
 * @self: an #LrgMass
 * @factor: 0 or more
 *
 * The same thing of another density.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_mass_scale (LrgMass *self,
                     gdouble  factor);

/**
 * lrg_mass_transform:
 * @self: an #LrgMass
 * @position: (array fixed-size=3) (nullable): where its origin comes to
 * @rotation: (array fixed-size=4) (nullable): how it is turned about its origin
 *   first, a quaternion x, y, z, w
 *
 * Puts it into other coordinates.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_mass_transform (LrgMass       *self,
                         const gdouble *position,
                         const gdouble *rotation);

/**
 * lrg_mass_get_inertia_about:
 * @self: an #LrgMass
 * @point: (array fixed-size=3): a point of the axis
 * @axis: (array fixed-size=3): its direction, any length but 0
 *
 * What a door has about its hinges.
 *
 * Returns: kg m2, 0 without a direction
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_mass_get_inertia_about (const LrgMass *self,
                                    const gdouble *point,
                                    const gdouble *axis);

/**
 * lrg_mass_is_real:
 * @self: an #LrgMass
 *
 * Whether there can be such a thing: all numbers are numbers, there is some mass,
 * and none of the three main moments is larger than the two others together.
 *
 * Returns: %TRUE when a body can have it
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mass_is_real (const LrgMass *self);

G_END_DECLS
