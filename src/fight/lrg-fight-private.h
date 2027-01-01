/* lrg-fight-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the editor shows of fighters besides what games can ask: why a place is cover, and all prints.
 */

#pragma once

#include "../substance/lrg-substance.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-fighter-component.h"
#include "lrg-trail.h"

G_BEGIN_DECLS

/* What stands between two places; borrowed, good until the world goes on */
typedef struct
{
	LrgEntity3D  *what;         /* NULL for nothing */
	LrgSubstance *made;         /* NULL: nobody says of what, or it is ground */
	gdouble       thick;        /* mm there; INFINITY for ground, which goes on */
	gdouble       needs;        /* mm that stop a bullet of a rifle */
} FighterShield;

typedef struct
{
	gboolean      covered;      /* where they are */
	gboolean      has;          /* another place */
	gdouble       place[3];
	FighterShield shield;       /* what stops bullets there */
	FighterShield weak;         /* what is near and comes closest to it, but does not */
} FighterCover;

/* lrg_fighter_component_stops() with its reason: @out is what stops it, else what comes closest */
G_GNUC_INTERNAL gboolean _lrg_fighter_component_ask_shield (LrgFighterComponent *self,
                                                            const gfloat        *from,
                                                            const gfloat        *to,
                                                            FighterShield       *out);
/* Where somebody at @at would hide from who has the middle of their body at @foe */
G_GNUC_INTERNAL void     _lrg_fighter_component_find_cover (LrgFighterComponent *self,
                                                            const gdouble       *at,
                                                            const gdouble       *foe,
                                                            FighterCover        *out);

/* The oldest first; NULL after the last one */
G_GNUC_INTERNAL const LrgTrailPrint * _lrg_trail_peek (LrgTrail *self,
                                                       guint     index);

G_END_DECLS
