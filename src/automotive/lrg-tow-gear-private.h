/* lrg-tow-gear-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What tow-line3d, vehicle-winch3d and coupling3d share: the two bodies that they hang
 * between, being saved while those are not there yet, and a rope to look at.
 */

#pragma once

#include "../replay/lrg-sim-stateful.h"
#include "../save/lrg-saveable.h"
#include "../substance/lrg-make-level-private.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "lrg-coupling-component.h"
#include "lrg-motor-vehicle-component.h"
#include "lrg-winch.h"

G_BEGIN_DECLS

typedef struct
{
	MakeBodies                bodies;     /* its world, the physics of this step and its target */
	gchar                    *guid;       /* of the target; nullable: the level */
	gfloat                    from[3];    /* in the space of its entity */
	gfloat                    to[3];      /* in that of the target, or of the level */
	gboolean                  on;         /* the two are held: */
	guint                     body, other;
	gfloat                    place[2][3];
	LrgMotorVehicleComponent *felt[2];    /* refs: vehicles that feel it */
	GBytes                   *saved;      /* waits for the bodies */
	gchar                    *save_id;
	gdouble                   seen;       /* what it was drawn as */
	gboolean                  bare;       /* nothing of it is to be seen */
	gboolean                  said;       /* that it cannot be */
} TowGear;

G_GNUC_INTERNAL void     _lrg_tow_gear_clear      (TowGear        *self);
/* Which two bodies those are, and where on them; FALSE while one is not there.  An entity
 * without a body stands for the nearest one above it that has one, and a target without any
 * for its place in the level. */
G_GNUC_INTERNAL gboolean _lrg_tow_gear_find       (TowGear        *self,
                                                   LrgComponent   *component,
                                                   const gfloat   *from,
                                                   const gfloat   *to,
                                                   guint          *body,
                                                   guint          *other,
                                                   gfloat          place[2][3]);
/* the vehicle of the entity of a component, or of one above it; nullable */
G_GNUC_INTERNAL LrgMotorVehicleComponent *_lrg_tow_gear_find_vehicle (LrgEntity3D *entity);
/* it begins or ends to hang on them */
G_GNUC_INTERNAL void     _lrg_tow_gear_hold       (TowGear        *self,
                                                   LrgComponent   *component,
                                                   guint           body,
                                                   guint           other,
                                                   gfloat          place[2][3]);
G_GNUC_INTERNAL void     _lrg_tow_gear_let_go     (TowGear        *self);
G_GNUC_INTERNAL void     _lrg_tow_gear_write      (TowGear        *self,
                                                   LrgStateBuffer *buffer);
/* whether it held, and where; nothing is changed */
G_GNUC_INTERNAL gboolean _lrg_tow_gear_read       (LrgStateBuffer *buffer,
                                                   gboolean       *on,
                                                   gfloat          place[2][3],
                                                   GError        **error);
/* the two calls of LrgSaveable, by those of LrgSimStateful */
G_GNUC_INTERNAL gboolean _lrg_tow_gear_save       (TowGear        *self,
                                                   LrgSimStateful *stateful,
                                                   LrgSaveContext *context);
G_GNUC_INTERNAL gboolean _lrg_tow_gear_load       (TowGear        *self,
                                                   LrgSaveContext *context);
/* what waited: now */
G_GNUC_INTERNAL void     _lrg_tow_gear_put_saved  (TowGear        *self,
                                                   LrgSimStateful *stateful);
/* keeps the state for when the bodies are there again */
G_GNUC_INTERNAL void     _lrg_tow_gear_keep       (TowGear        *self,
                                                   LrgSimStateful *stateful);
/* Draws the rope with the mesh-renderer3d of an entity that has no body: @length m of it. */
G_GNUC_INTERNAL void     _lrg_tow_gear_draw       (TowGear        *self,
                                                   LrgComponent   *component,
                                                   LrgTowLine     *line,
                                                   gdouble         radius);
/* an anchor goes where the end of the rope is */
G_GNUC_INTERNAL void     _lrg_tow_gear_lead_anchor (TowGear       *self,
                                                    LrgTowLine    *line);

/* ==== lrg-coupling.c and lrg-winch.c: for what is loaded, over any distance ==== */

G_GNUC_INTERNAL gboolean _lrg_coupling_lock_anyhow (LrgCoupling       *self,
                                                    LrgDynamicsWorld  *world,
                                                    guint              towing,
                                                    const gfloat      *place,
                                                    guint              trailer,
                                                    const gfloat      *trailer_place,
                                                    GError           **error);
G_GNUC_INTERNAL gboolean _lrg_winch_hook_anyhow    (LrgWinch          *self,
                                                    LrgDynamicsWorld  *world,
                                                    guint              body,
                                                    const gfloat      *place,
                                                    guint              other,
                                                    const gfloat      *other_place,
                                                    GError           **error);

/* ==== lrg-coupling-component.c ==== */

/* the trailer that it holds now, and where the two are fastened; nullable */
G_GNUC_INTERNAL LrgMotorVehicleComponent *_lrg_coupling_component_get_held (LrgCouplingComponent *self,
                                                                            gfloat                place[2][3]);

/* ==== lrg-motor-vehicle-component.c ==== */

/* something begins or ends to hang on it: while there is any, it feels others */
G_GNUC_INTERNAL void     _lrg_motor_vehicle_component_feel (LrgMotorVehicleComponent *self,
                                                            gboolean                  begins);

G_END_DECLS
