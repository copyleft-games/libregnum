/* lrg-camera-rig-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Rigs remember, per entity, the pose it was authored with.  A cutscene
 * that borrows the camera has to give that back too.
 */

#pragma once

#include "lrg-camera-rig.h"

G_BEGIN_DECLS

/* What the rigs of @entity remember, or NULL; g_free() */
gpointer _lrg_camera_rig_dup_authored (LrgEntity3D   *entity);

/* Puts it back (NULL: as if no rig ever ran) */
void     _lrg_camera_rig_set_authored (LrgEntity3D   *entity,
                                       gconstpointer  authored);

/* Undoes what the rigs last did to @entity: pose and lens as authored */
gboolean _lrg_camera_rig_unapply      (LrgEntity3D   *entity);

G_END_DECLS
