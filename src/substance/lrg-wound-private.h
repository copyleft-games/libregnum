/* lrg-wound-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the files of wounds share.
 */

#pragma once

#include "lrg-anatomy.h"

G_BEGIN_DECLS

#define LRG_WOUND_TRACK_VARIANT "(sssad)"

G_GNUC_INTERNAL
GVariant *_lrg_wound_track_to_variant   (const LrgWoundTrack *track);
G_GNUC_INTERNAL
gboolean  _lrg_wound_track_from_variant (LrgWoundTrack       *track,
                                         GVariant            *variant);

G_END_DECLS
