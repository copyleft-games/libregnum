/* lrg-firearm-look-private.h - what shines on a firearm: tracers and a hot barrel
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-barrel.h"
#include "../world3d/lrg-entity3d.h"

G_BEGIN_DECLS

typedef struct _FirearmLook FirearmLook;

G_GNUC_INTERNAL FirearmLook * _lrg_firearm_look_new    (void);
G_GNUC_INTERNAL void          _lrg_firearm_look_free   (FirearmLook          *self);
/* Before the tracers of a step are shown */
G_GNUC_INTERNAL void          _lrg_firearm_look_begin  (FirearmLook          *self);
/* A tracer that flew from @from to @to */
G_GNUC_INTERNAL void          _lrg_firearm_look_trace  (FirearmLook          *self,
                                                        LrgWorld3D           *world,
                                                        const gfloat         *from,
                                                        const gfloat         *to);
/* A bullet that is at @at and flies along @way, for who looks slowly enough.  @mesh looks along
 * -Z with its base @base m before the origin. */
G_GNUC_INTERNAL void          _lrg_firearm_look_bullet (FirearmLook          *self,
                                                        LrgWorld3D           *world,
                                                        LrgMeshData          *mesh,
                                                        LrgMaterial          *material,
                                                        gfloat                base,
                                                        const gfloat         *at,
                                                        const gfloat         *way);
/* After the last one: those that are not needed go out */
G_GNUC_INTERNAL void          _lrg_firearm_look_end    (FirearmLook          *self);
/* The barrel of @gun, from @breech in its space forwards, is @kelvin hot outside */
G_GNUC_INTERNAL void          _lrg_firearm_look_glow   (FirearmLook          *self,
                                                        LrgEntity3D          *gun,
                                                        const gfloat         *breech,
                                                        const LrgBarrelSpec  *barrel,
                                                        gdouble               kelvin);
/* The colour that steel of @kelvin shines in, 0 to 1, and black below what is seen */
G_GNUC_INTERNAL void          _lrg_firearm_look_color  (gdouble               kelvin,
                                                        gfloat               *out);

G_END_DECLS
