/* lrg-level-prepare-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Makes everything a level names and that takes time, on all processors,
 * before its nodes become entities one after the other.  Not installed.
 */

#pragma once

#include "lrg-level-instantiate.h"

G_BEGIN_DECLS

/* The file an authored reference names, or NULL. */
typedef gchar * (*LrgLevelResolveFunc) (LrgAssetManager *manager,
                                        const gchar     *base_dir,
                                        const gchar     *ref);

/* Fills the asset cache, which the caller holds, and returns when that is
 * done.  @func (nullable) is called by this thread some 30 times a second.
 * What cannot be made is reported when the level asks for it.  Returns FALSE
 * when @func gave up: what had not been started then was not made. */
G_GNUC_INTERNAL gboolean _lrg_level_prepare (LrgLevel             *level,
                                             LrgAssetManager      *manager,
                                             const gchar          *base_dir,
                                             LrgLevelResolveFunc   resolve,
                                             LrgLevelProgressFunc  func,
                                             gpointer              user_data);

G_END_DECLS
