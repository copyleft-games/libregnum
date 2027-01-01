/* lrg-air-smoke-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirSmoke inside: the box, its two solvers and its drawing.
 */

#pragma once

#include "lrg-smoke-threads-private.h"
#include "lrg-air-smoke.h"
#include "lrg-air-flow-private.h"
#include "lrg-air-poisson-private.h"

G_BEGIN_DECLS

#define SMOKE_BLOCK     8            /* cells it moves by */
#define SMOKE_REFERENCE 293.15f      /* K, that temperatures are kept against */
#define SMOKE_EXTINCT   8700.0f      /* m2/kg: Mulholland and Croarkin 2000 */
#define SMOKE_SOURCES   64
#define SMOKE_HOTTEST   20000.0f     /* K over the reference; in emit_source too */

/* A ball in which something comes into the air in this step. */
typedef struct
{
	gfloat center[3];            /* cells */
	gfloat radius;
	gfloat velocity[3];
	gfloat blend;                /* of the velocity, 0 .. 1 */
	gfloat smoke;                /* kg/m3 that is added at its middle */
	gfloat heat;                 /* K */
	gfloat swells;               /* 1/s at its middle */
	gfloat pad;
} SmokeBall;

/* Gas that swells, or draws together. */
typedef struct
{
	gfloat point[3];
	gfloat radius;
	gfloat volume;               /* m3 that are still to come */
	gfloat left;                 /* s */
} SmokeBurst;

/* What the air round the box says about a cell. */
typedef struct
{
	guint32 cell;
	gfloat  weight;              /* 0: nothing any more */
	gfloat  heat;                /* K over the reference */
	gfloat  smoke;
	gfloat  velocity[4];
} SmokeEdge;

typedef struct
{
	guint  id;                   /* 0: only now */
	gfloat point[3];
	gfloat radius;
	gfloat velocity[3];
	gboolean blows;
	gfloat smoke;                /* kg/s */
	gfloat watts;
	gfloat owed_smoke;           /* kg that have not come out yet */
	gfloat owed_heat;            /* J */
	gboolean done;
	gboolean seen;               /* only that: the room has it from somebody else */
} SmokeSource;

typedef struct _SmokeGpu SmokeGpu;
typedef struct _SmokeMove SmokeMove;

struct _LrgAirSmoke
{
	GObject          parent_instance;

	LrgAirFlow      *flow;
	LrgAirSnapshot  *snap;
	guint64          serial;
	guint            level;
	gfloat           h;
	gint             n[3];
	gint             first[3];       /* the cell of the grid that cell 0 is */
	gsize            total;
	LrgAirBackend    backend;

	/* the place: ring cells (at the sides of the box) have volume -1 */
	gfloat          *g[3];
	gfloat          *volume;
	gboolean         place_new;
	AirPoisson      *poisson;

	/* the processor's */
	LrgWorkerTeam   *team;
	gfloat          *u[3];           /* through the face to the next cell, m/s */
	gfloat          *w[3];
	gfloat          *x[3];
	gfloat          *heat;           /* K over the reference */
	gfloat          *smoke;          /* kg/m3 */
	gfloat          *heat2;
	gfloat          *smoke2;
	gfloat          *pressure;
	gfloat          *rhs;
	SmokeEdge       *edge;           /* a cell each */

	GArray          *patches;        /* SmokeEdge, of this step */
	GArray          *openings;       /* guint32: cells led by streams */
	guint            turn;
	gfloat           fastest;        /* sum of |u| out of a cell, m/s */
	gint             shift[3];       /* cells it has to move before the next step */
	SmokeMove       *moving;         /* a new place that another thread reads */
	gboolean         live;           /* moves that way */
	gboolean         offline;        /* waits for the card in each step: films */
	gboolean         has_wish;       /* a center that was asked for meanwhile */
	gfloat           wish[3];

	GArray          *sources;        /* SmokeSource */
	guint            next_id;
	guint            next_source;    /* whose turn it is */
	GArray          *bursts;         /* SmokeBurst */
	GArray          *wakes;          /* SmokeThread, the oldest first */
	LrgFireSystem   *fire;
	gfloat           fire_watts;
	gfloat           fire_smoke;

	gfloat           swirl;
	gfloat           mixing;
	gfloat           cooling;
	gfloat           fading;
	guint            cycles;

	SmokeGpu        *gpu;
	gdouble          ms;

	/* drawing: lrg-air-smoke-draw.c */
	gfloat           color[3];
	guint            steps;
	gpointer         draw;
	guint            version;        /* of what is in the box */
};

/* lrg-air-smoke-gpu.c */
G_GNUC_INTERNAL SmokeGpu * _lrg_air_smoke_gpu_new   (LrgAirSmoke     *self,
                                                     LrgGpuCompute   *compute,
                                                     GError         **error);
G_GNUC_INTERNAL void       _lrg_air_smoke_gpu_free  (SmokeGpu        *gpu);
G_GNUC_INTERNAL gfloat   * _lrg_air_smoke_gpu_prepare_place (const LrgAirSmoke *self);
G_GNUC_INTERNAL void       _lrg_air_smoke_gpu_step  (LrgAirSmoke     *self,
                                                     gfloat           dt,
                                                     const SmokeBall *balls,
                                                     guint            n_balls);
/* Velocity (at the middle of the cells), heat and smoke, 5 a cell: of now, or
 * of some steps ago without waiting. */
G_GNUC_INTERNAL void       _lrg_air_smoke_gpu_read  (LrgAirSmoke     *self,
                                                     gboolean         now,
                                                     gfloat          *out);
/* Velocity, heat and smoke, 5 numbers a cell, into all cells; or into those that
 * were not in the box before it went by @by cells, the others keep theirs. */
G_GNUC_INTERNAL void       _lrg_air_smoke_gpu_fill  (LrgAirSmoke     *self,
                                                     const gfloat    *fresh);
G_GNUC_INTERNAL void       _lrg_air_smoke_gpu_move  (LrgAirSmoke     *self,
                                                     const gint      *by,
                                                     const gfloat    *fresh,
                                                     const gfloat    *prepared);
/* Makes the picture of it for drawing: a 3D texture, GL id. */
G_GNUC_INTERNAL guint      _lrg_air_smoke_gpu_texture (LrgAirSmoke   *self,
                                                       const gfloat  *to_sun);
G_GNUC_INTERNAL LrgGpuCompute * _lrg_air_smoke_gpu_compute (SmokeGpu *gpu);

/* In a game that runs the box moves some steps after it was asked to: another
 * thread looks at the new place. */
G_GNUC_INTERNAL void       _lrg_air_smoke_set_live (LrgAirSmoke      *self,
                                                    gboolean          live);

/* Films wait for what the card has worked out in each step. */
G_GNUC_INTERNAL void       _lrg_air_smoke_set_offline (LrgAirSmoke   *self,
                                                       gboolean       offline);

/* lrg-air-smoke-draw.c */
G_GNUC_INTERNAL void       _lrg_air_smoke_draw_free (LrgAirSmoke     *self);
/* Extinction (1/m), kelvin, and what reaches it of the sun, 4 a cell; on the
 * processor. */
G_GNUC_INTERNAL gfloat   * _lrg_air_smoke_picture   (LrgAirSmoke     *self,
                                                     const gfloat    *to_sun);

/* lrg_air_smoke_puff() that is only seen: the room of the place gets nothing, for it has the heat
 * and the soot from who burns there.  The smoke takes on @color, by and by. */
G_GNUC_INTERNAL void _lrg_air_smoke_show (LrgAirSmoke  *self,
                                          const gfloat *point,
                                          gfloat        radius,
                                          const gfloat *velocity,
                                          gfloat        smoke,
                                          gfloat        joules,
                                          const gfloat *color);

/* The part of a picture of @width x @height, x y w h from below, that a box may be seen in, and
 * @more pixels round it; all of it when the eye is in the box or beside it.  @vp: projection times
 * view.  Returns FALSE when nothing of it is in the picture. */
G_GNUC_INTERNAL gboolean _lrg_air_smoke_find_part (const gfloat *vp,
                                                   const gfloat *lo,
                                                   const gfloat *hi,
                                                   gint          width,
                                                   gint          height,
                                                   gint          more,
                                                   gint         *part);

G_END_DECLS
