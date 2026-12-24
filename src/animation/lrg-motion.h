/* lrg-motion.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Animation clips written by hand: a few keys for bones and for where
 * hands and feet are, in a text file.  Loading solves the limbs and gives
 * ordinary LrgAnimationClips.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-animation-clip.h"
#include "lrg-rig.h"

G_BEGIN_DECLS

/**
 * LRG_MOTION_FORMAT_VERSION:
 *
 * The newest version of motion files this library reads.
 *
 * Since: 0.34
 */
#define LRG_MOTION_FORMAT_VERSION (1)

/**
 * lrg_motion_load_clips:
 * @path: (type filename): a `.motion.yaml` file
 * @error: (nullable): return location for a #GError
 *
 * Makes the clips of a motion file, for the rig the file names.  An
 * #LrgAnimGraph does this for clips whose source ends that way.
 *
 * Returns: (transfer full) (nullable) (element-type LrgAnimationClip): the
 *   clips, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GPtrArray * lrg_motion_load_clips (const gchar  *path,
                                   GError      **error);

/**
 * lrg_motion_read_clips:
 * @data: YAML text
 * @length: bytes of @data, or -1 when it ends with a zero
 * @rig: the bones and limbs the text is about; a `rig` in the text is
 *   not looked at
 * @error: (nullable): return location for a #GError
 *
 * Makes the clips of a motion text.
 *
 * Returns: (transfer full) (nullable) (element-type LrgAnimationClip): the
 *   clips, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GPtrArray * lrg_motion_read_clips (const gchar  *data,
                                   gssize        length,
                                   LrgRig       *rig,
                                   GError      **error);

/**
 * lrg_motion_is_motion_file:
 * @path: (nullable) (type filename): a file name
 *
 * Returns: whether it ends in `.motion.yaml`
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motion_is_motion_file (const gchar *path);

G_END_DECLS
