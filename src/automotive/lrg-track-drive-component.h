/* lrg-track-drive-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tracks below a body of a level.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-track-drive.h"

G_BEGIN_DECLS

#define LRG_TYPE_TRACK_DRIVE_COMPONENT (lrg_track_drive_component_get_type ())

/**
 * LrgTrackDriveComponent:
 *
 * `track-drive3d` in levels, on an entity with a dynamic #LrgRigidBodyComponent. What is
 * not said of the tracks follows from the mass of the body. Its colliders have to end above
 * the ground: the tracks bear it.
 *
 * It is an #LrgSaveable for saved games and an #LrgSimStateful for rollback.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTrackDriveComponent, lrg_track_drive_component, LRG, TRACK_DRIVE_COMPONENT, LrgComponent)

/**
 * lrg_track_drive_component_new:
 *
 * Returns: (transfer full): a new #LrgTrackDriveComponent
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgTrackDriveComponent * lrg_track_drive_component_new (void);

/**
 * lrg_track_drive_component_get_drive:
 * @self: an #LrgTrackDriveComponent
 *
 * The tracks themselves, for what they do. Drive them with the properties of @self.
 *
 * Returns: (transfer none) (nullable): them; %NULL while they are below no body
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgTrackDrive * lrg_track_drive_component_get_drive (LrgTrackDriveComponent *self);

G_END_DECLS
