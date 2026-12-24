/* lrg-auto-rig.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAutoRig - gives a mesh a skeleton and skin weights.
 *
 * lrg_auto_rig_fit() places the joints of a template (biped, quadruped,
 * bird) inside a mesh from its shape; markers put single joints where you
 * want them, and the joints between follow.  lrg_auto_rig_bind() computes
 * the weights, for that skeleton or any other: distance to each bone is
 * measured through the inside of the body, so an arm hanging beside the
 * hip does not pull on it.
 *
 * Works without a window and on meshes with holes, several parts or
 * duplicate vertices.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../animation/lrg-skeleton.h"
#include "lrg-mesh-data.h"

G_BEGIN_DECLS

/**
 * LrgRigTemplate:
 * @LRG_RIG_TEMPLATE_BIPED: hips, spine, chest, neck, head, and on each
 *   side shoulder, upper_arm, lower_arm, hand, upper_leg, lower_leg, foot,
 *   toes; for a figure standing with its arms away from the body
 * @LRG_RIG_TEMPLATE_QUADRUPED: hips, spine, chest, neck, head, tail_1 ..
 *   tail_3, and on each side front_upper_leg, front_lower_leg, front_foot,
 *   back_upper_leg, back_lower_leg, back_foot
 * @LRG_RIG_TEMPLATE_BIRD: hips, chest, neck, head, tail, and on each side
 *   wing_upper, wing_lower, wing_tip, upper_leg, lower_leg, foot; wings
 *   spread or folded
 *
 * The skeletons #LrgAutoRig can fit.  Bones on a side end in ".L" or
 * ".R", the figure's own left and right.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_RIG_TEMPLATE_BIPED,
	LRG_RIG_TEMPLATE_QUADRUPED,
	LRG_RIG_TEMPLATE_BIRD
} LrgRigTemplate;

LRG_AVAILABLE_IN_ALL
GType lrg_rig_template_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_RIG_TEMPLATE (lrg_rig_template_get_type ())

#define LRG_TYPE_AUTO_RIG (lrg_auto_rig_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAutoRig, lrg_auto_rig, LRG, AUTO_RIG, GObject)

/**
 * lrg_auto_rig_new:
 * @rig_template: the skeleton to fit
 *
 * Creates a rigger for meshes that stand upright (+Y) and look along +Z.
 *
 * Returns: (transfer full): a new #LrgAutoRig
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAutoRig * lrg_auto_rig_new (LrgRigTemplate rig_template);

/**
 * lrg_auto_rig_get_template:
 * @self: an #LrgAutoRig
 *
 * Returns: the template
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgRigTemplate lrg_auto_rig_get_template (LrgAutoRig *self);

/**
 * lrg_auto_rig_list_markers:
 * @self: an #LrgAutoRig
 *
 * Lists the names lrg_auto_rig_set_marker() knows: every bone of the
 * template (its joint), and "NAME_end" for the far end of the bones at the
 * tips ("head_end", "hand_end.L").
 *
 * Returns: (transfer full) (array zero-terminated=1): the names
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_auto_rig_list_markers (LrgAutoRig *self);

/**
 * lrg_auto_rig_set_marker:
 * @self: an #LrgAutoRig
 * @name: a name of lrg_auto_rig_list_markers()
 * @x: position in the mesh's space
 * @y: position in the mesh's space
 * @z: position in the mesh's space
 *
 * Fixes a joint.  Joints that depend on it follow: with only "hand.L" set
 * the elbow goes between it and the shoulder.
 *
 * Returns: %FALSE when the template has no such name
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_auto_rig_set_marker (LrgAutoRig  *self,
                                  const gchar *name,
                                  gfloat       x,
                                  gfloat       y,
                                  gfloat       z);

/**
 * lrg_auto_rig_get_marker:
 * @self: an #LrgAutoRig
 * @name: a marker name
 * @out_position: (out caller-allocates) (array fixed-size=3): its position
 *
 * Returns: %FALSE (zero) when the marker is not set
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_auto_rig_get_marker (LrgAutoRig  *self,
                                  const gchar *name,
                                  gfloat      *out_position);

/**
 * lrg_auto_rig_clear_markers:
 * @self: an #LrgAutoRig
 *
 * Forgets every marker.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_auto_rig_clear_markers (LrgAutoRig *self);

/**
 * lrg_auto_rig_set_symmetric:
 * @self: an #LrgAutoRig
 * @symmetric: whether a marker on one side also counts, mirrored, for the
 *   other (the default) unless that has its own
 *
 * Sets whether the two sides share markers.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_auto_rig_set_symmetric (LrgAutoRig *self,
                                 gboolean    symmetric);

/**
 * lrg_auto_rig_get_symmetric:
 * @self: an #LrgAutoRig
 *
 * Returns: whether the two sides share markers
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_auto_rig_get_symmetric (LrgAutoRig *self);

/**
 * lrg_auto_rig_set_forward:
 * @self: an #LrgAutoRig
 * @x: x of the direction the figure looks in
 * @z: z of that direction
 *
 * Tells which way the mesh faces.  The default is (0, 1).
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_auto_rig_set_forward (LrgAutoRig *self,
                               gfloat      x,
                               gfloat      z);

/**
 * lrg_auto_rig_set_resolution:
 * @self: an #LrgAutoRig
 * @resolution: cells along the mesh's largest side, 16 .. 256 (default 96)
 *
 * Sets how finely the inside of the body is divided.  Gaps thinner than a
 * cell (fingers, legs that touch) close up; time and memory grow with the
 * cube.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_auto_rig_set_resolution (LrgAutoRig *self,
                                  guint       resolution);

/**
 * lrg_auto_rig_get_resolution:
 * @self: an #LrgAutoRig
 *
 * Returns: cells along the largest side
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_auto_rig_get_resolution (LrgAutoRig *self);

/**
 * lrg_auto_rig_set_smoothing:
 * @self: an #LrgAutoRig
 * @passes: 0 .. 100 (default 4)
 *
 * Sets how often weights are averaged with their neighbours'.  More makes
 * wider, softer bends; dense meshes take more passes for the same effect.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_auto_rig_set_smoothing (LrgAutoRig *self,
                                 guint       passes);

/**
 * lrg_auto_rig_get_smoothing:
 * @self: an #LrgAutoRig
 *
 * Returns: the number of smoothing passes
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_auto_rig_get_smoothing (LrgAutoRig *self);

/**
 * lrg_auto_rig_fit:
 * @self: an #LrgAutoRig
 * @mesh: the mesh
 * @error: (nullable): return location for a #GError
 *
 * Makes a skeleton whose joints lie inside the mesh.  Bones are numbered
 * parents first and have no rotation in the bind pose, so a rotation about
 * X, Y or Z means the same for every bone.  Inverse bind matrices are set.
 *
 * Returns: (transfer full) (nullable): the skeleton, or %NULL when the
 *   mesh has no triangles, is not sound, or is smaller than 1e-5 or too far
 *   from the origin for its size (%LRG_MESH_DATA_ERROR_LIMIT)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSkeleton * lrg_auto_rig_fit (LrgAutoRig         *self,
                                const LrgMeshData  *mesh,
                                GError            **error);

/**
 * lrg_auto_rig_bind:
 * @self: an #LrgAutoRig
 * @mesh: the mesh; its joints and weights are replaced
 * @skeleton: a skeleton in its bind pose around the mesh, with bone
 *   indices 0 .. count - 1; from lrg_auto_rig_fit() or anywhere else
 * @error: (nullable): return location for a #GError
 *
 * Computes skin weights: at most four joints per vertex, summing to 1.
 * The bones of a fitted skeleton may be moved before: the end of a tip
 * goes along with its bone.
 * Vertices at the same position get the same weights, so seams stay
 * closed.  A part that does not touch the rest (a hat, an eye) follows,
 * stiffly, the place it is nearest to.
 *
 * Returns: %TRUE on success; %FALSE also for a skeleton that lacks an
 *   index or has a bone at no place (%LRG_MESH_DATA_ERROR_INVALID)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_auto_rig_bind (LrgAutoRig   *self,
                            LrgMeshData  *mesh,
                            LrgSkeleton  *skeleton,
                            GError      **error);

/**
 * lrg_auto_rig_rig:
 * @self: an #LrgAutoRig
 * @mesh: the mesh; its joints and weights are replaced
 * @error: (nullable): return location for a #GError
 *
 * Fits a skeleton and binds the mesh to it.
 *
 * Returns: (transfer full) (nullable): the skeleton
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSkeleton * lrg_auto_rig_rig (LrgAutoRig   *self,
                                LrgMeshData  *mesh,
                                GError      **error);

/**
 * lrg_mesh_data_new_posed:
 * @self: an #LrgMeshData with joints and weights
 * @skeleton: the skeleton they refer to
 * @error: (nullable): return location for a #GError
 *
 * Bends a copy of the mesh into the skeleton's current pose (the bones'
 * local poses), on the CPU: for stills, tests, and tools that take no
 * skeleton.  The copy keeps joints and weights.
 *
 * Returns: (transfer full) (nullable): the posed mesh, or %NULL without
 *   joints and weights or when a joint has no bone
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_new_posed (const LrgMeshData  *self,
                                       LrgSkeleton        *skeleton,
                                       GError            **error);

G_END_DECLS
