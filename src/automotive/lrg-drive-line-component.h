/* lrg-drive-line-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDriveLineComponent: `drive-line3d` in levels.
 * docs/modules/automotive/ai.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-drive-line.h"

G_BEGIN_DECLS

#define LRG_TYPE_DRIVE_LINE_COMPONENT (lrg_drive_line_component_get_type ())

/**
 * LrgDriveLineComponent:
 *
 * `drive-line3d` in levels: where to drive. Its places are those of the entities below its
 * own, in their order, or the ones in `points`. It can look for the way between them itself,
 * around what stands there and where the ground bears.
 *
 * It is an #LrgSaveable for saved games and an #LrgSimStateful for rollback: a way that was
 * found stays that way, whatever the ground is like by then.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDriveLineComponent, lrg_drive_line_component, LRG, DRIVE_LINE_COMPONENT, LrgComponent)

/**
 * lrg_drive_line_component_new:
 *
 * Returns: (transfer full): a new #LrgDriveLineComponent
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgDriveLineComponent * lrg_drive_line_component_new (void);

/**
 * lrg_drive_line_component_get_line:
 * @self: an #LrgDriveLineComponent
 *
 * The line as it is now, in the space of the level. It is another object when its places
 * have moved.
 *
 * Returns: (transfer none) (nullable): the line, or %NULL when there are no two places, or
 *   no way between them
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgDriveLine * lrg_drive_line_component_get_line (LrgDriveLineComponent *self);

/**
 * lrg_drive_line_component_search:
 * @self: an #LrgDriveLineComponent
 * @error: (nullable): return location for a #GError
 *
 * Looks for the way again, as the country is now. Without `finds-way` there is nothing to
 * look for.
 *
 * Returns: %FALSE when there is none; it keeps the one it had
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_drive_line_component_search (LrgDriveLineComponent  *self,
                                          GError                **error);

G_END_DECLS
