/* lrg-rig.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgRig: a hand-made skeleton as a file: bones with the flesh around
 * them, limbs that reach for things, chains that swing, and small places
 * of the skin (lids, lips) that follow bones of their own.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../scene/lrg-mesh-data.h"
#include "lrg-skeleton.h"

G_BEGIN_DECLS

/**
 * LRG_RIG_FORMAT_VERSION:
 *
 * The newest version of rig files this library reads.
 *
 * Since: 0.34
 */
#define LRG_RIG_FORMAT_VERSION (1)

#define LRG_TYPE_RIG (lrg_rig_get_type ())
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgRig, lrg_rig, LRG, RIG, GObject)

/**
 * lrg_rig_new_from_data:
 * @data: YAML text
 * @length: bytes of @data, or -1 when it ends with a zero
 * @error: (nullable): return location for a #GError
 *
 * Reads a rig.  Unknown keys and values out of range are errors
 * (%LRG_MESH_DATA_ERROR_INVALID) that name their place.
 *
 * Returns: (transfer full) (nullable): a new #LrgRig
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgRig * lrg_rig_new_from_data (const gchar  *data,
                                gssize        length,
                                GError      **error);

/**
 * lrg_rig_new_from_file:
 * @path: (type filename): a `.rig.yaml` file
 * @error: (nullable): return location for a #GError
 *
 * Reads a rig from a file.
 *
 * Returns: (transfer full) (nullable): a new #LrgRig
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgRig * lrg_rig_new_from_file (const gchar  *path,
                                GError      **error);

/**
 * lrg_rig_new_scaled:
 * @self: a #LrgRig
 * @scale: times all lengths, above 0
 *
 * The same bones for somebody smaller or taller.  How chains swing stays as it was.
 *
 * Returns: (transfer full): the bones
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgRig * lrg_rig_new_scaled (LrgRig  *self,
                             gdouble  scale);

/**
 * lrg_rig_get_name:
 * @self: an #LrgRig
 *
 * Returns: (transfer none) (nullable): its name
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_rig_get_name (LrgRig *self);

/**
 * lrg_rig_get_n_bones:
 * @self: an #LrgRig
 *
 * Returns: the number of bones
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_rig_get_n_bones (LrgRig *self);

/**
 * lrg_rig_get_bone_name:
 * @self: an #LrgRig
 * @bone: a bone, below lrg_rig_get_n_bones()
 *
 * Returns: (transfer none) (nullable): its name
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_rig_get_bone_name (LrgRig *self,
                                     guint   bone);

/**
 * lrg_rig_find_bone:
 * @self: an #LrgRig
 * @name: the name of a bone
 *
 * Returns: its number, or -1
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_rig_find_bone (LrgRig      *self,
                        const gchar *name);

/**
 * lrg_rig_create_skeleton:
 * @self: an #LrgRig
 *
 * Makes the skeleton: bone i of it is bone i of the rig, none is turned at
 * rest, and the inverse bind matrices are set.
 *
 * Returns: (transfer full): a new #LrgSkeleton
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSkeleton * lrg_rig_create_skeleton (LrgRig *self);

/**
 * lrg_rig_bind:
 * @self: an #LrgRig
 * @mesh: the mesh; its joints and weights are replaced
 * @bones: (nullable): names of the bones it may follow, separated by
 *   spaces, with `*` and `?` as wildcards; %NULL for all
 * @error: (nullable): return location for a #GError
 *
 * Gives every vertex up to four bones.  It follows the bone whose flesh it
 * is nearest to and, near a joint, those around it; then the areas of the
 * rig take their share.  Vertices at one place get the same weights, so
 * seams stay closed.
 *
 * Returns: %TRUE on success, %FALSE when no bone fits @bones
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_rig_bind (LrgRig       *self,
                       LrgMeshData  *mesh,
                       const gchar  *bones,
                       GError      **error);

G_END_DECLS
