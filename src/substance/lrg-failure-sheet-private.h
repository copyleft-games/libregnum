/* lrg-failure-sheet-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-failure-private.h"
#include "lrg-failure-sheet.h"
#include "../replay/lrg-state-buffer.h"

G_BEGIN_DECLS

/* layers a sheet can have; a "made-of" that names more is made to fit by who reads it */
#define FAILURE_SHEET_MAX_LAYERS (32u)

/* A place where something happened, in the frame of the panel. */
typedef struct
{
	LrgFailureMark mark;
	gdouble        at[2];
	gdouble        way[3];       /* unit, the flight */
	gdouble        side;         /* +1: hit on the face at +z, -1: on the other */
	guint64        seed;
	guint          number;       /* of all that ever hit it: later ones have higher ones */
	/* on a mesh: where it was hit, the way along the grain, the way across it and the way
	 * out, unit vectors one after the other, and how thick it is there */
	gdouble        origin[3];
	gdouble        axes[9];
	gdouble        deep;
	gboolean       inside_out;   /* a hollow thing, hit from the inside */
	/* what came lay across, or slid: not a point but a line, from -line to line, its nose at
	 * the latter; its hole is @thin times as wide as a round one of the same size, and
	 * @nose of that at its nose.  0 for a round scar */
	gdouble        line[2];
	gdouble        thin;
	gdouble        nose;
	/* from here on worked out */
	gdouble        reach;        /* nothing of it is further away */
	gdouble        core;         /* how large cells may be at its hole, 0 without one */
	gdouble        rim;          /* and at what broke out round it */
	gdouble        detail;       /* 1, less for one of long ago */
	/* while it happens: m its cracks have got to, and how far its petals are open; 0 for all
	 * of it, 1 */
	gdouble        grown;
	gdouble        folded;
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

/* What was found out for one mesh of a sheet and holds for the next one, as long as
 * scars are only added; %NULL for none. */
typedef struct _FailureMemo FailureMemo;

G_GNUC_INTERNAL
FailureMemo * _lrg_failure_memo_new (void);
G_GNUC_INTERNAL
void _lrg_failure_memo_free (FailureMemo *self);

/* The next hit slides from where it is to @line further, m in the frame of the panel: its
 * scar is as long as that, and @deep m deep where it ploughed.  NULL: none does. */
G_GNUC_INTERNAL
void _lrg_failure_sheet_set_slide (LrgFailureSheet *self,
                                   const gdouble   *line,
                                   gdouble          deep);

static inline gboolean
failure_scar_is_long (const FailureScar *scar)
{
	return scar->line[0] != 0.0 || scar->line[1] != 0.0;
}

/* what made it slid; else it lay across, and is a little thinner than what is round */
static inline gboolean
failure_scar_slid (const FailureScar *scar)
{
	return failure_scar_is_long (scar) && scar->thin == 1.0 && scar->nose == 1.0;
}

/* From the middle of a scar to the nearest place of its line instead, and how wide it is there
 * by a round one. */
static inline gdouble
failure_scar_along (const FailureScar *scar,
                    gdouble           *dx,
                    gdouble           *dy)
{
	const gdouble square = scar->line[0] * scar->line[0] + scar->line[1] * scar->line[1];
	gdouble       t;

	if (!(square > 0.0))
		return 1.0;
	t = CLAMP ((*dx * scar->line[0] + *dy * scar->line[1]) / square, -1.0, 1.0);
	*dx -= t * scar->line[0];
	*dy -= t * scar->line[1];
	return scar->thin * (t > 0.0 ? 1.0 - (1.0 - scar->nose) * t * t : 1.0);
}

G_GNUC_INTERNAL
void _lrg_failure_scar_prepare (FailureScar        *scar,
                                const FailureShape *shape);
/* one alone: m to the edge of its hole, G_MAXDOUBLE without one; what is missing at the
 * face that was hit and at the other; how far a dent went */
G_GNUC_INTERNAL
gdouble _lrg_failure_scar_open (const FailureScar  *scar,
                                const FailureShape *shape,
                                gdouble             x,
                                gdouble             y);
G_GNUC_INTERNAL
void _lrg_failure_scar_missing (const FailureScar  *scar,
                                const FailureShape *shape,
                                gdouble             x,
                                gdouble             y,
                                gdouble            *hit,
                                gdouble            *far);
G_GNUC_INTERNAL
gdouble _lrg_failure_scar_dent (const FailureScar *scar,
                                gdouble            x,
                                gdouble            y);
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
                                            gdouble             detail,
                                            FailureMemo        *memo);

/* what a mesh is made from, to be taken along to a thread */
typedef struct
{
	FailureShape shape;
	gdouble      offset;         /* z of its middle */
	gboolean     gone;
	GArray      *scars;
	FailureMemo *memo;           /* or NULL */
} FailurePlanLayer;

typedef struct
{
	gdouble           detail;
	guint             n_layers;
	FailurePlanLayer *layers;
	LrgMeshData      *base;      /* nullable */
	gdouble           wall;
	guint             epoch;
	struct _FailureSkin *skin;   /* that of an earlier plan of the same epoch, or NULL */
} FailurePlan;

G_GNUC_INTERNAL
FailurePlan * _lrg_failure_sheet_plan (LrgFailureSheet *self,
                                       gdouble          detail);
G_GNUC_INTERNAL
void _lrg_failure_plan_free (FailurePlan *plan);
G_GNUC_INTERNAL
LrgMeshData * _lrg_failure_plan_make_mesh (FailurePlan *plan);

/* while "struck" is told: the layer it is about, with its own size */
G_GNUC_INTERNAL
LrgFailureSheet * _lrg_failure_sheet_get_struck (LrgFailureSheet *self,
                                                 guint           *index);
/* the same on a mesh: along the grain, across it, out of the face; how thick it is there */
G_GNUC_INTERNAL
void _lrg_failure_sheet_get_struck_frame (LrgFailureSheet *self,
                                          gdouble         *axes,
                                          gdouble         *deep);
/* the number the next scar gets */
G_GNUC_INTERNAL
guint _lrg_failure_sheet_get_next (LrgFailureSheet *self);
/* m of the first of several layers of a solid mesh, when another one fills the rest */
G_GNUC_INTERNAL
void _lrg_failure_sheet_set_first (LrgFailureSheet *self,
                                   gdouble          thickness);
G_GNUC_INTERNAL
const LrgMeshData * _lrg_failure_sheet_get_base (LrgFailureSheet *self);
/* m from where a bullet hit a mesh to where it left it for good */
G_GNUC_INTERNAL
gdouble _lrg_failure_sheet_get_way_out (LrgFailureSheet *self);

/* the newest scar of a layer, as put_scar() reads it; nothing is believed there */
G_GNUC_INTERNAL
void _lrg_failure_sheet_write_last (LrgFailureSheet *self,
                                    LrgStateBuffer  *buffer);
G_GNUC_INTERNAL
gboolean _lrg_failure_sheet_put_scar (LrgFailureSheet *self,
                                      guint            index,
                                      LrgStateBuffer  *buffer);
/* Who it asks for its numbers goes: somebody may still hold the sheet.  It keeps its scars,
 * and nothing hits it any more. */
G_GNUC_INTERNAL
void _lrg_failure_sheet_detach (LrgFailureSheet *self);
/* with @guest a hit is worked out and leaves nothing: another one says what happens */
G_GNUC_INTERNAL
void _lrg_failure_sheet_set_guest (LrgFailureSheet *self,
                                   gboolean         guest);
/* holes of at least @radius; a coarse mesh with those alone, for bodies */
G_GNUC_INTERNAL
guint _lrg_failure_sheet_count_holes (LrgFailureSheet *self,
                                      gdouble          radius);
G_GNUC_INTERNAL
LrgMeshData * _lrg_failure_sheet_make_body (LrgFailureSheet *self,
                                            gdouble          radius);

G_END_DECLS
