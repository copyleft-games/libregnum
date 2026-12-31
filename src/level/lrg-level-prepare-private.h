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

/* The same beside a program that goes on.  Start finds what is to be made, on the
 * thread of the level; the level is not touched after that.  End frees it: with
 * @wait when all is made, else at once, and what has not begun is left out. */
typedef struct _LrgLevelPrepare LrgLevelPrepare;

G_GNUC_INTERNAL LrgLevelPrepare * _lrg_level_prepare_start   (LrgLevel            *level,
                                                              LrgAssetManager     *manager,
                                                              const gchar         *base_dir,
                                                              LrgLevelResolveFunc  resolve);
G_GNUC_INTERNAL gboolean          _lrg_level_prepare_is_done (LrgLevelPrepare     *self);
G_GNUC_INTERNAL void              _lrg_level_prepare_end     (LrgLevelPrepare     *self,
                                                              gboolean             wait);

/* lrg-level-instantiate.c: lrg_level_instantiate_3d_with_base_dir() in two halves,
 * with the default engine.  The first starts the slow part, the second makes the
 * entities, for which it waits when it is not done.  Between them the caller holds
 * the asset cache (lrg_asset_cache_hold()). */
G_GNUC_INTERNAL LrgLevelPrepare * _lrg_level_prepare_3d              (LrgLevel        *level,
                                                                      const gchar     *base_dir);
G_GNUC_INTERNAL gboolean          _lrg_level_instantiate_3d_prepared (LrgLevel        *level,
                                                                      LrgWorld3D      *world,
                                                                      const gchar     *base_dir,
                                                                      LrgLevelPrepare *prepare,
                                                                      GError         **error);
/* The things of a level in a world of a thread of its own, to work something out while the
 * program goes on: without its look, navigation and mixer, and nothing that counts for the
 * whole program is changed.  Files are found by @assets, which nobody else uses meanwhile.
 * Somebody has started the default engine and noted the folder of the level before. */
G_GNUC_INTERNAL gboolean          _lrg_level_instantiate_3d_aside    (LrgLevel        *level,
                                                                      LrgWorld3D      *world,
                                                                      LrgAssetManager *assets,
                                                                      const gchar     *base_dir,
                                                                      GError         **error);

G_END_DECLS
