/* lrg-failure-skin-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-failure-sheet-private.h"

G_BEGIN_DECLS

typedef struct _FailureSkin FailureSkin;

/* a copy of @mesh to be scarred, in metres; @wall: m of what has nothing in it, else 0 */
G_GNUC_INTERNAL
FailureSkin * _lrg_failure_skin_new (const LrgMeshData *mesh,
                                     gdouble            wall,
                                     gdouble            detail);
G_GNUC_INTERNAL
void _lrg_failure_skin_free (FailureSkin *self);
/* works @scar, with its frame, into it for good */
G_GNUC_INTERNAL
void _lrg_failure_skin_add (FailureSkin        *self,
                            const FailureScar  *scar,
                            const FailureShape *shape);
/* the slots of the mesh it came from, and two more: "inside" and "crack" */
G_GNUC_INTERNAL
LrgMeshData * _lrg_failure_skin_make_mesh (const FailureSkin *self);
G_GNUC_INTERNAL
guint _lrg_failure_skin_get_n_scars (const FailureSkin *self);
G_GNUC_INTERNAL
guint _lrg_failure_skin_get_n_triangles (const FailureSkin *self);

typedef struct
{
	gdouble  way;                /* m along the line, below 0 behind its start */
	gdouble  normal[3];          /* outwards */
	gboolean enters;
} FailureCrossing;

gfloat _lrg_failure_light_of (gfloat a,
                              gfloat b,
                              gfloat c);

G_GNUC_INTERNAL
GArray * _lrg_failure_mesh_cross (const LrgMeshData *mesh,
                                  const gdouble     *from,
                                  const gdouble     *way);

G_END_DECLS
