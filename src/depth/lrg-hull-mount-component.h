/* lrg-hull-mount-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHullMountComponent: what is fastened to the walls of a hull, and shows how
 * they move.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"

G_BEGIN_DECLS

/**
 * LrgHullMountKind:
 * @LRG_HULL_MOUNT_THING: something on a wall: it goes with it, and comes off
 * @LRG_HULL_MOUNT_STRING: a string across the room, taut when it is made
 * @LRG_HULL_MOUNT_PIPE: a pipe or rail between two walls, which bends
 *
 * What an #LrgHullMountComponent is.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_HULL_MOUNT_THING,
	LRG_HULL_MOUNT_STRING,
	LRG_HULL_MOUNT_PIPE
} LrgHullMountKind;

LRG_AVAILABLE_IN_ALL
GType lrg_hull_mount_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HULL_MOUNT_KIND (lrg_hull_mount_kind_get_type ())

#define LRG_TYPE_HULL_MOUNT_COMPONENT (lrg_hull_mount_component_get_type ())

/**
 * LrgHullMountComponent:
 *
 * On an entity below a hull3d.  Walls move by millimetres, and what is stretched
 * between them shows it: a string of 2 m that gets 1 mm too long hangs down by
 * 27 mm.  Strings and pipes make a mesh for the mesh renderer of their entity.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHullMountComponent, lrg_hull_mount_component, LRG, HULL_MOUNT_COMPONENT, LrgComponent)

/**
 * lrg_hull_mount_component_new:
 * @kind: what it is
 *
 * Returns: (transfer full): a new component
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgHullMountComponent * lrg_hull_mount_component_new (LrgHullMountKind kind);

/**
 * lrg_hull_mount_component_get_sag:
 * @self: an #LrgHullMountComponent
 * @out_off: (out) (optional): whether it has come off or is torn
 *
 * Returns: m by which the middle of a string hangs down or a pipe is bent; of a
 *   thing, how far its wall has taken it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_hull_mount_component_get_sag (LrgHullMountComponent *self,
                                          gboolean              *out_off);

/**
 * lrg_hull_string_sag:
 * @length: m from one end to the other
 * @slack: m by which the string is longer than that
 *
 * A flat arc: root (3 length slack / 8).
 *
 * Returns: m its middle hangs down
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_hull_string_sag (gdouble length,
                             gdouble slack);

G_END_DECLS
