/* lrg-groom-motion-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What LrgGroomComponent takes from LrgGroomMotion.  Not installed.
 */

#pragma once

#include "lrg-groom-motion.h"

G_BEGIN_DECLS

/* m above the skin that a strand stays which moves: as much as the distance field errs.  The
 * vertex shader has the same number */
#define LRG_GROOM_MOTION_ABOVE (0.003f)

/* The way out of the skin and how far it is, below 0 inside: 4 numbers a corner, x first. */
typedef struct
{
	gfloat  low[3];
	gfloat  cell;
	guint   n[3];
	gfloat *data;     /* NULL: there is none */
} GroomField3;

const GroomField3 * _lrg_groom_motion_get_field (LrgGroomMotion *self);
guint               _lrg_groom_motion_get_layer (LrgGroomMotion *self);
guint               _lrg_groom_motion_get_stamp (LrgGroomMotion *self);
/* of its longest guide, m */
gfloat              _lrg_groom_motion_get_length (LrgGroomMotion *self);

/* registers the part "strands" */
G_GNUC_INTERNAL
void                _lrg_groom_motion_know      (void);

G_END_DECLS
