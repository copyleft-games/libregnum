/* lrg-hull-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the parts of LrgHull share.  Not installed.
 */

#pragma once

#include "lrg-hull.h"
#include "lrg-hull-wall-private.h"

G_BEGIN_DECLS

#define HULL_HOLES   8u
#define HULL_CRACKS  5u
#define HULL_LEVELS  32u
#define HULL_ROOMS   64u
#define HULL_SQUEEZE 1e9          /* Pa: how stiff water in a steel room is */
#define HULL_AIR     101325.0

typedef struct
{
	gdouble share;                     /* of the room that is below */
	gdouble plane;                     /* m2 */
	gdouble center[3];                 /* of what is below, from the place of the room */
	guint   turned;                    /* when it was worked out, 0: never */
} HullLevel;

typedef struct
{
	gchar           *name;
	LrgPhysicsShape *shape;            /* NULL: a bottle */
	gfloat           local[16];
	gfloat           world[16];
	gdouble          volume;
	/* what is kept */
	gdouble          water;            /* kg */
	gdouble          mass[LRG_AIR_N_SPECIES];
	gdouble          energy;           /* J */
	/* what follows */
	gdouble          r;                /* J/K of all of it */
	gdouble          cv;
	gdouble          pressure;         /* at the water's surface, or anywhere in the air */
	gdouble          temperature;
	gdouble          space;            /* m3 of air */
	gdouble          bottom;           /* world y */
	gdouble          top;
	gdouble          level;
	gdouble          plane;            /* m2 of the surface */
	gdouble          center[3];        /* of the water */
	gdouble          rate;             /* kg/s, over a second */
	gdouble          rising;           /* Pa/s */
	gboolean         flooded;
	guint            turned;           /* how often it was */
	gfloat           up[3];            /* in the room, as the table is for */
	HullLevel        table[HULL_LEVELS + 1u];
} HullRoom;

typedef struct
{
	gfloat  at[3];
	gdouble area;
} HullHole;

typedef struct
{
	/* its own from the beginning */
	gdouble  u;                        /* where it begins, 0 to 1 along and across the wall */
	gdouble  v;
	gdouble  way;                      /* for how it wanders */
	gdouble  from;                     /* load at which it begins, above 1.5: it is one with another */
	gdouble  start;                    /* m of the flaw that opens */
	gboolean round;                    /* whether it goes along v */
	/* what is kept */
	gdouble  reach[2];                 /* m to each side */
	gdouble  widest;                   /* m it has gaped */
	gboolean told;                     /* that it leaks */
	gboolean ran;
} HullCrack;

typedef struct
{
	gchar          *name;
	LrgHullWall     wall;
	gfloat          matrix[16];
	guint           from;
	guint           to;
	gdouble         holds;             /* > 0: given */
	LrgHullStrength strength;
	guint64         luck;
	/* what is kept */
	gdouble         health;
	gdouble         dent;
	gdouble         open;
	gboolean        broken;
	gdouble         repair;
	gdouble         heard;             /* the largest load so far */
	gdouble         patch;             /* Pa it holds, 0: none */
	gdouble         tired;             /* Miner's sum */
	gdouble         swing[2];          /* Pa, lowest and highest of this dive */
	guint           n_holes;
	HullHole        holes[HULL_HOLES];
	HullCrack       cracks[HULL_CRACKS];
	guint           splits;            /* joints of its layers that have come apart, bits */
	gdouble         split_share;       /* of the wall */
	gdouble         split_from;        /* load at which the next one goes */
	HullFold        fold;              /* a shell that falls in */
	gboolean        folding;
	gdouble         driven;            /* m the dome at the end of such a tube has gone */
	gdouble         drive;             /* m/s */
	gfloat          drive_way[3];
	gdouble         share;             /* of a ball that is there: 0.5 for a dome */
	/* what follows */
	gdouble         pressure;
	gdouble         load;
	gdouble         hit;               /* Pa for one step */
	gdouble         due;               /* sounds it owes */
	gdouble         flow;              /* kg/s of water */
	gdouble         tension;           /* Pa on its welds */
	gdouble         oval;              /* m out of round now */
	gdouble         squeezed;          /* m3 it takes up less, elastic */
	gboolean        jammed;
} HullPart;

typedef struct
{
	gchar  *name;
	guint   a;
	guint   b;
	gfloat  at[3];
	gdouble area;
	gdouble height;
	gdouble open;
	gdouble water;                     /* kg/s from a to b */
	gdouble gas;
} HullOpening;

typedef struct
{
	gchar  *name;
	guint   from;
	guint   to;
	gfloat  at[3];
	gdouble most;                      /* m3/s */
	gdouble pressure;
	gboolean gas;
	gdouble speed;
	gdouble rate;
	gdouble power;
} HullPump;

/* A way for water and air in this step. */
typedef struct
{
	gint     a;                        /* index of a room, -1: the sea */
	gint     b;
	gdouble  y;                        /* world, of its middle */
	gdouble  extent;                   /* m it is high in the world */
	gdouble  area;
	gdouble  thick;                    /* Pa for a m3/s, of a crack */
	gdouble  up;                       /* 1: b is above a, -1: below, 0: beside */
	gboolean one_way;                  /* only from a to b */
	/* kg in this step */
	gdouble  water[2];                 /* from a, from b */
	gdouble  gas[2];
	/* for whom */
	guint    part;
	guint    opening;
	gfloat   at[3];                    /* in the hull */
	gdouble  speed;                    /* m/s of water */
	guint    crack;                    /* 1 + its number */
} HullLink;

/* Gas on its way to what is around the hull, or from there, until somebody takes note of
 * it: _lrg_hull_component_... does, for the rooms of a level. */
typedef enum
{
	HULL_BREATH_OUT,                   /* into the air over the sea */
	HULL_BREATH_BUBBLES,               /* into the water */
	HULL_BREATH_IN,                    /* from the air over the sea */
	HULL_N_BREATHS
} HullBreathKind;

typedef struct
{
	gdouble mass[LRG_AIR_N_SPECIES];   /* kg */
	gdouble energy;                    /* J: cp T of it, as the rooms of a hull count */
	gfloat  at[3];                     /* the world: where most of it goes through */
	gdouble most;                      /* kg that did there in one step */
} HullBreath;

struct _LrgHull
{
	GObject       parent_instance;

	GPtrArray    *rooms;               /* HullRoom */
	GPtrArray    *parts;               /* HullPart */
	GPtrArray    *openings;            /* HullOpening */
	GPtrArray    *pumps;               /* HullPump */
	GArray       *links;               /* HullLink of the last step */
	GArray       *events;              /* LrgHullEvent, to be told */
	LrgSeaColumn *sea;
	gfloat        pose[16];
	gdouble       surface;
	LrgAirSample  outside;             /* the air over the sea; no density: ordinary air */
	gdouble       over;                /* Pa that it has more than the column says */
	HullBreath    breaths[HULL_N_BREATHS];
	gdouble       density;             /* of the water in it */
	gdouble       gravity;
	gdouble       discharge;
	gdouble       wall_heat;
	gdouble       creep;
	gdouble       noise;
	gboolean      fatigue;
	gdouble       fatigue_rate;
	guint         seed;
	gdouble       clearance;
	gdouble       warned;              /* s since the first sign, 0: none */
	gdouble       calm;
	gboolean      told;                /* somebody else decides what gives way */
	/* the books */
	gdouble       sea_water;           /* kg that came from the sea */
	gdouble       sea_gas[LRG_AIR_N_SPECIES];
	gdouble       given;               /* J that left the air */
};

/* Works out pressure, temperature and level of a room from what is kept. */
G_GNUC_INTERNAL void     _lrg_hull_room_settle   (LrgHull       *self,
                                                  HullRoom      *room,
                                                  gboolean       level);
/* Pressure at a height, and the share of water there over @smooth metres. */
G_GNUC_INTERNAL gdouble  _lrg_hull_side_pressure (LrgHull       *self,
                                                  gint           room,
                                                  gdouble        y,
                                                  gdouble        smooth,
                                                  gdouble       *out_wet);
/* Lets everything flow through self->links and the pumps for @dt. */
G_GNUC_INTERNAL void     _lrg_hull_flow          (LrgHull       *self,
                                                  gdouble        dt);
/* What the walls bear, and what gives. */
G_GNUC_INTERNAL void     _lrg_hull_bear          (LrgHull       *self,
                                                  gdouble        dt);
G_GNUC_INTERNAL void     _lrg_hull_make_cracks   (HullPart      *part);
G_GNUC_INTERNAL gdouble  _lrg_hull_holds_now     (const HullPart *part,
                                                  gdouble        pressure);
G_GNUC_INTERNAL LrgHullEvent *
                         _lrg_hull_tell          (LrgHull       *self,
                                                  LrgHullEventKind kind,
                                                  HullPart      *part,
                                                  guint          number,
                                                  guint          room,
                                                  const gfloat  *at,
                                                  gdouble        energy);
/* Places on a wall, in the hull: @u along, @v across or round about, 0 to 1. */
G_GNUC_INTERNAL void     _lrg_hull_point_on      (const HullPart *part,
                                                  gdouble        u,
                                                  gdouble        v,
                                                  gfloat        *out);
G_GNUC_INTERNAL void     _lrg_hull_way_in        (const HullPart *part,
                                                  const gfloat  *at,
                                                  gfloat        *out);
/* A crack: @s metres from where it began, from -reach[0] to reach[1]. */
G_GNUC_INTERNAL void     _lrg_hull_crack_uv      (const HullPart *part,
                                                  const HullCrack *crack,
                                                  gdouble        s,
                                                  gdouble       *out_u,
                                                  gdouble       *out_v);
G_GNUC_INTERNAL void     _lrg_hull_crack_at      (const HullPart *part,
                                                  const HullCrack *crack,
                                                  gdouble        s,
                                                  gfloat        *out);
G_GNUC_INTERNAL gdouble  _lrg_hull_crack_length  (const HullCrack *crack);
G_GNUC_INTERNAL gboolean _lrg_hull_crack_leaks   (const HullPart *part,
                                                  const HullCrack *crack);
G_GNUC_INTERNAL gdouble  _lrg_hull_crack_gap     (const HullPart *part,
                                                  const HullCrack *crack);

G_GNUC_INTERNAL void     _lrg_hull_to_world      (LrgHull       *self,
                                                  const gfloat  *point,
                                                  gfloat        *out);
G_GNUC_INTERNAL void     _lrg_hull_to_local      (LrgHull       *self,
                                                  const gfloat  *point,
                                                  gfloat        *out);

/* The air over the sea where that is no open sky: a hall, a cave, the cabin of a larger
 * ship.  @air: NULL for ordinary air at the pressure of the column; its pressure counts
 * at the surface. */
G_GNUC_INTERNAL void     _lrg_hull_set_outside   (LrgHull       *self,
                                                  const LrgAirSample *air);
/* Water (kg) or gas that something in a room takes from it or gives it, with the energy it
 * has there; returns the part of it that was to be had. */
G_GNUC_INTERNAL gdouble  _lrg_hull_pass          (LrgHull       *self,
                                                  guint          room,
                                                  gdouble        water,
                                                  const gdouble *mass,         /* or NULL */
                                                  gdouble        energy,
                                                  gboolean       takes);
/* Where the hull has a way to the air over the sea, or its middle. */
G_GNUC_INTERNAL void     _lrg_hull_find_mouth    (LrgHull       *self,
                                                  gfloat        *out);
G_GNUC_INTERNAL void     _lrg_hull_set_told      (LrgHull       *self,
                                                  gboolean       told);

/* All that is kept, as numbers, and back; FALSE for a state of another hull, and
 * nothing changes then. */
G_GNUC_INTERNAL GBytes * _lrg_hull_save          (LrgHull       *self);
G_GNUC_INTERNAL gboolean _lrg_hull_load          (LrgHull       *self,
                                                  GBytes        *state);

G_END_DECLS
