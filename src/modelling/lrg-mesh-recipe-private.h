/* lrg-mesh-recipe-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * For other modules that keep what they make of a mesh in the asset cache.
 * Not installed.
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* Another number whenever lrg_mesh_recipe_load_mesh() makes something else of
 * the same files.  It belongs into the keys of all that is made from meshes. */
G_GNUC_INTERNAL guint _lrg_mesh_recipe_get_version (void);

G_END_DECLS
