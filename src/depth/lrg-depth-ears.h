/* lrg-depth-ears.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDepthEars: the eardrum of somebody around whom the pressure changes: in a
 * room that floods, in a lift under water, diving.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

typedef struct _LrgDepthEars LrgDepthEars;

/**
 * LrgDepthEars:
 * @middle: pascal behind the eardrum, 0 before the first step
 * @squeeze: pascal by which it is pressed in; less than 0 outwards
 * @pain: 0 for none, 1 for all there is
 * @torn: whether it has torn, which ends the squeeze and most of the hearing
 *
 * One pair of ears.
 *
 * Since: 0.36
 */
struct _LrgDepthEars
{
	gdouble  middle;
	gdouble  squeeze;
	gdouble  pain;
	gboolean torn;
};

LRG_AVAILABLE_IN_ALL
GType lrg_depth_ears_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DEPTH_EARS (lrg_depth_ears_get_type ())

/**
 * lrg_depth_ears_copy:
 * @self: (nullable): what to copy
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_depth_ears_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgDepthEars * lrg_depth_ears_copy (const LrgDepthEars *self);

/**
 * lrg_depth_ears_free:
 * @self: (nullable) (transfer full): an #LrgDepthEars
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_depth_ears_free (LrgDepthEars *self);

/**
 * lrg_depth_ears_step:
 * @self: (inout): ears; zeros are fresh ones
 * @pressure: around them, absolute, in pascal: that of lrg_hull_sample()
 * @swallows: whether they are being cleared: divers do, and the frightened forget
 * @dt: seconds
 *
 * Air leaves the middle ear by itself from 2 kPa on, but comes in only when
 * somebody swallows, and from 12 kPa on not even then: the tube is pressed shut.
 * It hurts from 8 kPa (60 mmHg) and tears at 35 kPa, in life anywhere between 13
 * and 65.  These are the usual numbers of diving medicine, from memory.
 * *Data only*: nothing in the engine hurts anybody with them.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_depth_ears_step (LrgDepthEars *self,
                          gdouble       pressure,
                          gboolean      swallows,
                          gdouble       dt);

G_END_DECLS
