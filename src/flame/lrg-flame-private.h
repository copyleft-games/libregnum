/* lrg-flame-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFlame inside: the box, and what its drawing reads of it.
 */

#pragma once

#include <math.h>

#include "../air/lrg-smoke-threads-private.h"
#include "lrg-flame.h"

G_BEGIN_DECLS

#define FLAME_BURNERS   64u
#define FLAME_SOLIDS    128u
#define FLAME_LEVELS    7u
#define FLAME_COLD      293.15f

typedef struct
{
	guint    id;
	gfloat   point[3];
	gfloat   radius;
	gfloat   velocity[3];
	gboolean blows;
	gdouble  rate;
	gfloat   wide;               /* cells that it reaches */
	gdouble  volume;             /* m3 that it gives into; 0: to be counted */
} FlameBurner;

typedef struct
{
	guint  id;
	gfloat rows[12];             /* from the world into a cube of 1 */
	gfloat low[3];               /* round it, in the world */
	gfloat high[3];
	guint  round;
} FlameSolid;

typedef struct
{
	gfloat  point[3];
	gfloat  radius;
	gfloat  speed;
	gdouble joules;
} FlamePush;

typedef struct
{
	gfloat point[3];
	gfloat radius;
	gfloat lasts;       /* s until it is so wide */
	gfloat keeps;       /* the share of what was in it that is still seen */
	gfloat age;
} FlameHole;

/* What all flames of one card share */
typedef struct
{
	guint          refs;
	LrgGpuCompute *compute;
	LrgGpuProgram *program[20];
} FlamePrograms;

G_GNUC_INTERNAL FlamePrograms * _lrg_flame_programs_ref   (LrgGpuCompute  *compute,
                                                           GError        **error);
G_GNUC_INTERNAL void            _lrg_flame_programs_unref (FlamePrograms  *self);

struct _LrgFlame
{
	GObject          parent_instance;

	LrgGpuCompute   *compute;
	FlamePrograms   *programs;
	LrgGpuProgram   *program[20];    /* theirs */
	gfloat           corner[3];
	gfloat           layers_corner[3];   /* where it was when the layers were asked for */
	gfloat           h;
	gint             n[3];
	gsize            total;

	LrgFlameFuel     fuel;
	GArray          *burners;        /* FlameBurner */
	GArray          *solids;         /* FlameSolid */
	GArray          *pushes;         /* FlamePush */
	GArray          *holes;          /* FlameHole */
	GArray          *threads;        /* SmokeThread */
	gboolean         solids_new;
	guint8          *shut;           /* of each cell: 0 for air */
	gfloat           wind[3];
	gfloat           wind_was[3];
	gboolean         fresh;          /* nothing was in it yet */
	gboolean         offline;
	gboolean         unlit;
	gboolean         shaded;         /* its smoke throws shadows on itself: large clouds by day */
	gfloat           spreads;        /* s that the flame still runs through what was there */

	LrgGpuTexture3D *v;              /* through the lower faces of each cell, m/s */
	LrgGpuTexture3D *w;
	LrgGpuTexture3D *x;
	LrgGpuTexture3D *s;              /* density by that of the air; fuel, air left and soot by the volume */
	LrgGpuTexture3D *r;
	LrgGpuTexture3D *q;
	LrgGpuTexture3D *g;              /* what swells (1/s), heat set free (K/s), swirl, solid */
	LrgGpuTexture3D *solid;          /* 1 in something solid */
	LrgGpuBuffer    *p;              /* all levels */
	LrgGpuBuffer    *b;
	LrgGpuBuffer    *m;              /* open share of the faces to the next cells, and what leads outside */
	LrgGpuBuffer    *givers;
	LrgGpuBuffer    *layers;
	LrgGpuBuffer    *out;
	LrgGpuReadback  *layers_later;
	guint            n_levels;
	gint             size[FLAME_LEVELS][3];
	gint             offset[FLAME_LEVELS];
	gsize            all;

	LrgFlameState    state;
	gdouble          time;
	guint            count;

	/* lrg-flame-draw.c */
	gfloat           brightness;
	gfloat           detail;
	guint            steps;
	gint               coarse;         /* pixels of the screen, each way, for one that is looked through */
	gfloat             ahead;          /* s that the level is before the gas */
	gpointer         draw;
};

/* Intensity of a point light for a fire of @watts: a guess, by eye: a camp fire lights some
 * metres round it */
static inline gfloat
_lrg_flame_get_lamp (gdouble watts)
{
	return (gfloat) (0.10 * pow (MAX (watts, 0.0) * 1e-3, 0.55));
}

G_GNUC_INTERNAL void _lrg_flame_draw_free (LrgFlame *self);

G_END_DECLS
