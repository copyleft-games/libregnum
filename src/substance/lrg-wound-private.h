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

/* The bone of the rig a place of the body as it was made moves with, -1 without a rig. */
G_GNUC_INTERNAL
gint      _lrg_anatomy_find_bone        (LrgAnatomy          *self,
                                         const gfloat        *rest);

/* Which way is out of the body next to a place of it. */
G_GNUC_INTERNAL
void      _lrg_anatomy_get_outward      (LrgAnatomy          *self,
                                         const gfloat        *rest,
                                         gfloat              *normal);

/* How fast blood soaks into something, by water: the root of tension by viscosity
 * (Washburn 1921), 56.8 by 72.8 mN/m and 5.8 by 1.0 mPa s. */
#define LRG_BLOOD_BY_WATER (0.367)

/* The colour of blood, looked up once for many spots. */
typedef struct
{
	gboolean painted;
	gfloat   paint[3];
	gboolean dusty;
} LrgBloodLook;

G_GNUC_INTERNAL
void      _lrg_blood_look_init          (LrgBloodLook        *look,
                                         LrgWoundSettings    *settings);
G_GNUC_INTERNAL
void      _lrg_blood_look_color         (const LrgBloodLook  *look,
                                         gfloat               mass,
                                         gfloat               wet,
                                         gfloat               fade,
                                         const gfloat        *under,
                                         gfloat              *color);

G_END_DECLS
