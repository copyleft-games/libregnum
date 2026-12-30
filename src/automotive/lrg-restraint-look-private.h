/* lrg-restraint-look-private.h - belts and airbags of a car, to look at
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-occupant.h"
#include "../person/lrg-person-component.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

typedef struct _LrgRestraintLook LrgRestraintLook;

G_GNUC_INTERNAL LrgRestraintLook * _lrg_restraint_look_new     (void);
G_GNUC_INTERNAL void               _lrg_restraint_look_free    (LrgRestraintLook *self);

/* Adds belt and airbag of a seat to a picture, as the occupant is at @now.  The belt lies on
 * @sitter as they are drawn; without them it hangs where it is when nobody uses it. */
G_GNUC_INTERNAL void               _lrg_restraint_look_collect (LrgRestraintLook         *self,
                                                                LrgComponent             *car,
                                                                LrgOccupant              *occupant,
                                                                LrgOccupantSeat           seat,
                                                                const LrgOccupantReading *now,
                                                                LrgPersonComponent       *sitter,
                                                                LrgRenderList            *list);

/* The way of a belt from @from to @to over @points (3 numbers each), pulled tight: it stays in
 * the plane through both ends and @over, lies @above the points within @half of that plane and
 * takes the side of @over.  Writes @n_out places and the outward normals there. */
G_GNUC_INTERNAL gboolean           _lrg_restraint_find_way     (const gfloat *points,
                                                                guint         n_points,
                                                                const gfloat *from,
                                                                const gfloat *to,
                                                                const gfloat *over,
                                                                gfloat        half,
                                                                gfloat        above,
                                                                guint         n_out,
                                                                gfloat       *out_at,
                                                                gfloat       *out_normals,
                                                                gfloat       *out_across);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgRestraintLook, _lrg_restraint_look_free)

G_END_DECLS
