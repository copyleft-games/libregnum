/* lrg-failure-sheet-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-failure-private.h"
#include "lrg-failure-sheet.h"

G_BEGIN_DECLS

/* A place where something happened, in the frame of the panel. */
typedef struct
{
	LrgFailureMark mark;
	gdouble        at[2];
	gdouble        way[3];       /* unit, the flight */
	gdouble        side;         /* +1: hit on the face at +z, -1: on the other */
	guint64        seed;
	/* from here on worked out */
	gdouble        reach;        /* nothing of it is further away */
	gdouble        core;         /* how large cells may be at its hole, 0 without one */
	gdouble        rim;          /* and at what broke out round it */
} FailureScar;

/* what a panel is made of, as far as its looks go */
typedef struct
{
	gdouble  width;
	gdouble  height;
	gdouble  thick;
	gdouble  grain;              /* radians */
	gboolean rough;              /* breaks into grains, not smoothly */
} FailureShape;

G_GNUC_INTERNAL
void _lrg_failure_scar_prepare (FailureScar        *scar,
                                const FailureShape *shape);
/* below 0 in a hole; m to its edge, roughly */
G_GNUC_INTERNAL
gdouble _lrg_failure_scars_open (const GArray       *scars,
                                 const FailureShape *shape,
                                 gdouble             x,
                                 gdouble             y);
/* m that are missing at the face at +z and at the other */
G_GNUC_INTERNAL
void _lrg_failure_scars_missing (const GArray       *scars,
                                 const FailureShape *shape,
                                 gdouble             x,
                                 gdouble             y,
                                 gdouble            *front,
                                 gdouble            *back);
G_GNUC_INTERNAL
LrgMeshData * _lrg_failure_scars_make_mesh (const GArray       *scars,
                                            const FailureShape *shape,
                                            gdouble             detail);

/* what a mesh is made from, to do that elsewhere; free the array */
G_GNUC_INTERNAL
GArray * _lrg_failure_sheet_copy_scars (LrgFailureSheet *self,
                                        FailureShape    *shape);
/* holes of at least @radius; a coarse mesh with those alone, for bodies */
G_GNUC_INTERNAL
guint _lrg_failure_sheet_count_holes (LrgFailureSheet *self,
                                      gdouble          radius);
G_GNUC_INTERNAL
LrgMeshData * _lrg_failure_sheet_make_body (LrgFailureSheet *self,
                                            gdouble          radius);

G_END_DECLS
