/* lrg-failure-pieces-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Pieces of a broken panel in a level: small ones fly by a few lines of their own
 * and come to rest on what they hit, large ones are bodies of the physics.
 */

#pragma once

#include "lrg-failure-component.h"
#include "lrg-failure-sheet-private.h"
#include "lrg-substance.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

typedef struct _FailurePieces FailurePieces;

/* the material of the library it is made of; (transfer none) (nullable) */
G_GNUC_INTERNAL
LrgSubstance * _lrg_failure_component_get_substance (LrgFailureComponent *self);
/* what is switched on for it; (transfer none) */
G_GNUC_INTERNAL
LrgFailureSettings * _lrg_failure_component_get_rules (LrgFailureComponent *self);

/* Something comes against its face at @point with @load, whose speed is that into the face,
 * against @normal.  Without @line: whether it would get through; nothing happens.  With it
 * it slides that far, m in the world, and leaves a scar as long and @deep m deep. */
G_GNUC_INTERNAL
gboolean _lrg_failure_component_graze (LrgFailureComponent *self,
                                       const LrgLoad       *load,
                                       const gfloat        *point,
                                       const gfloat        *normal,
                                       const gdouble       *line,
                                       gdouble              deep);

G_GNUC_INTERNAL
FailurePieces * _lrg_failure_pieces_new (void);
G_GNUC_INTERNAL
void _lrg_failure_pieces_free (FailurePieces *self);
G_GNUC_INTERNAL
guint _lrg_failure_pieces_get_count (const FailurePieces *self);
/* takes all of them out of @world */
G_GNUC_INTERNAL
void _lrg_failure_pieces_clear (FailurePieces *self,
                                LrgWorld3D    *world);
G_GNUC_INTERNAL
void _lrg_failure_pieces_step (FailurePieces *self,
                               LrgWorld3D    *world,
                               gdouble        dt);
/* what those that are added from now on are made of; with the part "ballistics" they glance
 * off by it.  Nullable */
G_GNUC_INTERNAL
void _lrg_failure_pieces_set_made (FailurePieces *self,
                                   LrgSubstance  *made);
/* a prism over @points (2 floats each, round it counter-clockwise), @thick through z,
 * around its middle; NULL for one without area.  @middle: where that was */
G_GNUC_INTERNAL
LrgMeshData * _lrg_failure_pieces_make_prism (const gdouble *points,
                                              guint          n,
                                              gdouble        thick,
                                              gdouble       *middle,
                                              gdouble       *area);
G_GNUC_INTERNAL
LrgMeshData * _lrg_failure_pieces_make_shape (const LrgFailurePiece *piece,
                                              guint64                seed);
/* From now on what is added is a body of its own shape, however small: chunks of one thing
 * lie on each other and are pushed aside. */
G_GNUC_INTERNAL
void _lrg_failure_pieces_set_solid (FailurePieces *self,
                                    gboolean       solid);
/* @matrix: of the piece in the world, rigid; @size: its box; @material: nullable */
G_GNUC_INTERNAL
void _lrg_failure_pieces_add (FailurePieces     *self,
                              LrgWorld3D        *world,
                              const LrgMeshData *mesh,
                              GObject           *material,
                              const gfloat      *color,
                              const gfloat      *matrix,
                              const gfloat      *size,
                              gdouble            mass,
                              const gfloat      *velocity,
                              const gfloat      *spin,
                              const gchar       *name,
                              guint              most);

G_END_DECLS
