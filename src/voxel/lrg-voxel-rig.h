/* lrg-voxel-rig.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelRig - binds an #LrgVoxelModel to an #LrgSkeleton and builds an
 * #LrgSkinnedMesh from it, so voxel characters are animated by
 * everything that poses a skeleton (#LrgAnimator, state machines, blend
 * trees, IK, retargeting, ragdolls). Parts follow bones by name (rigid
 * parts) or voxel by voxel through a painted or computed bone layer.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../animation/lrg-skeleton.h"
#include "../animation/lrg-retargeter.h"
#include "../graphics/lrg-skinned-mesh.h"
#include "lrg-voxel-model.h"

G_BEGIN_DECLS

#define LRG_TYPE_VOXEL_RIG (lrg_voxel_rig_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelRig, lrg_voxel_rig, LRG, VOXEL_RIG, GObject)

/**
 * lrg_voxel_rig_build_skeleton:
 * @model: an #LrgVoxelModel
 *
 * Suggests a skeleton from the model's part hierarchy: bone i is part
 * i, named after the part's bone (or the part's name), with the part's
 * parent as its parent and its rest position at the part's pivot
 * (scaled by the voxel size, relative to the parent's pivot) and its
 * length the distance to its first child's pivot (0 for leaves). Inverse
 * bind matrices are computed. A model drawn in MagicaVoxel as one group
 * per limb (head, torso, upper_arm.l, ...) with pivots at the joints is
 * ready to animate this way.
 *
 * Returns: (transfer full) (nullable): the skeleton, or %NULL when the
 *   model has no parts or more than %LRG_SKINNED_MESH_MAX_BONES
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgSkeleton *
lrg_voxel_rig_build_skeleton (LrgVoxelModel *model);

/**
 * lrg_voxel_rig_new:
 * @model: the model (referenced)
 * @skeleton: the skeleton (referenced) whose bind pose matches the
 *   model's space (model voxel units x voxel size)
 *
 * Creates a rig and binds every part by name (lrg_voxel_rig_bind()).
 *
 * Returns: (transfer full): a new #LrgVoxelRig
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelRig *
lrg_voxel_rig_new (LrgVoxelModel *model,
                   LrgSkeleton   *skeleton);

/**
 * lrg_voxel_rig_get_model:
 * @self: an #LrgVoxelRig
 *
 * Returns: (transfer none): the model
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelModel *
lrg_voxel_rig_get_model (LrgVoxelRig *self);

/**
 * lrg_voxel_rig_get_skeleton:
 * @self: an #LrgVoxelRig
 *
 * Returns: (transfer none): the skeleton
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgSkeleton *
lrg_voxel_rig_get_skeleton (LrgVoxelRig *self);

/**
 * lrg_voxel_rig_set_bone_map:
 * @self: an #LrgVoxelRig
 * @map: (nullable): name rules and explicit pairs (part or part-bone
 *   name to skeleton bone), or %NULL for the default rules
 *
 * Sets how names are matched by lrg_voxel_rig_bind(): an explicit pair
 * whose source is the part's bone name (or the part's name) wins, then
 * canonical names are compared (lrg_bone_map_normalize_name(): case,
 * separators and sides such as "LeftArm" = "arm.l").
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_rig_set_bone_map (LrgVoxelRig *self,
                            LrgBoneMap  *map);

/**
 * lrg_voxel_rig_bind:
 * @self: an #LrgVoxelRig
 *
 * Matches every part to a skeleton bone by name. A part without a match
 * follows its parent part's bone, or bone 0.
 *
 * Returns: the number of parts matched by name
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_rig_bind (LrgVoxelRig *self);

/**
 * lrg_voxel_rig_get_part_bone:
 * @self: an #LrgVoxelRig
 * @part: a part index
 *
 * Returns: the skeleton bone the part follows, or -1 when @part is out
 *   of range
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gint
lrg_voxel_rig_get_part_bone (LrgVoxelRig *self,
                             guint        part);

/**
 * lrg_voxel_rig_set_part_bone:
 * @self: an #LrgVoxelRig
 * @part: a part index
 * @bone: a skeleton bone index
 *
 * Overrides one part's bone.
 *
 * Returns: %FALSE when @part or @bone is out of range
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_rig_set_part_bone (LrgVoxelRig *self,
                             guint        part,
                             guint        bone);

/**
 * lrg_voxel_rig_auto_assign:
 * @self: an #LrgVoxelRig
 * @part: a part index, or -1 for every part
 *
 * Fills the parts' bone layers (lrg_voxel_model_set_part_bone_layer()):
 * each solid voxel of frame 0 goes to the bone whose rest segment (from
 * the bone to each of its children; a point for leaf bones) is nearest
 * its centre, ties to the lower bone index. Use it for a model drawn in
 * one piece; parts drawn per limb need no layer.
 *
 * Returns: the number of voxels assigned
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_rig_auto_assign (LrgVoxelRig *self,
                           gint         part);

/**
 * lrg_voxel_rig_set_smooth_joints:
 * @self: an #LrgVoxelRig
 * @smooth: whether vertices on bone boundaries blend their bones
 *
 * With smoothing, a vertex of a part with a bone layer takes up to four
 * influences, weighted by how many of the eight voxels around it belong
 * to each bone, so a bending elbow stretches instead of opening a gap.
 * Without it (the default) every vertex follows one bone: rigid voxel
 * blocks, the classic look.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_rig_set_smooth_joints (LrgVoxelRig *self,
                                 gboolean     smooth);

/**
 * lrg_voxel_rig_get_smooth_joints:
 * @self: an #LrgVoxelRig
 *
 * Returns: whether joints are smoothed
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_rig_get_smooth_joints (LrgVoxelRig *self);

/**
 * lrg_voxel_rig_build_skinned_mesh:
 * @self: an #LrgVoxelRig
 * @frame: the model frame to mesh
 * @error: return location for a #GError
 *
 * Greedy-meshes each bone's voxels in bind space (model voxel units x
 * voxel size) and returns one #LrgSkinnedMesh with the palette's colours
 * as vertex colours and the skeleton's inverse bind matrices (computed
 * first when the skeleton has none). Faces between two bones' voxels are
 * kept, so bending never shows a hole. Pose it with
 * lrg_skinned_mesh_apply_skeleton() after posing the skeleton; draw it
 * with lrg_skinned_mesh_draw().
 *
 * Returns: (transfer full) (nullable): the mesh, or %NULL with
 *   %LRG_VOXEL_ERROR_INVALID_ARGUMENT when the skeleton has more than
 *   %LRG_SKINNED_MESH_MAX_BONES bones or the mesh exceeds 65535 vertices
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgSkinnedMesh *
lrg_voxel_rig_build_skinned_mesh (LrgVoxelRig  *self,
                                  guint         frame,
                                  GError      **error);

G_END_DECLS
