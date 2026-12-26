/* lrg-hair-style-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-hair-style.h"

G_BEGIN_DECLS

/* The style that a path names where a groom file is wanted: "style:NAME" is a preset,
 * "FILE#NAME" one of a file of styles; NULL with @out_is_style %FALSE for any other path. */
G_GNUC_INTERNAL
LrgHairStyle * _lrg_hair_style_new_for_path (const gchar  *path,
                                             gboolean     *out_is_style,
                                             GError      **error);

G_END_DECLS
