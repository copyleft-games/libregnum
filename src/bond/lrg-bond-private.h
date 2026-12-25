/* lrg-bond-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the parts of LrgBond share.  Not installed.
 */

#pragma once

#include "../air/lrg-air-gas-private.h"
#include "../liquid/lrg-liquid-flow-private.h"
#include "../liquid/lrg-liquid-private.h"
#include "lrg-bond.h"

G_BEGIN_DECLS

#define BOND_K          LRG_BOND_MAX_LIQUIDS
#define BOND_N          LRG_AIR_N_SPECIES
#define BOND_SLICES     8           /* of a tall opening */
#define BOND_DRY        (-1e9)      /* the surface where there is no liquid */
#define BOND_COLD       293.15      /* K: what is dissolved, dew and drops count with their heat at that */
#define BOND_LEAST_GAS  1e-4        /* of a vessel that is full */
#define BOND_FILM       1e-6        /* of a room that is full: a film that clings to its ceiling */

typedef struct
{
	gchar         *name;
	LrgLiquid     *liquid;
	LrgVolatility *vol;
	gdouble        base;            /* J/kg: enthalpy = base + heat_capacity T, so that vapour has the
	                                 * latent heat more */
} BondLiquid;

typedef struct
{
	guint    id;
	gfloat   at[3];
	gdouble  area;
	gdouble  height;
	gdouble  volume;
	gdouble  gas[BOND_N];           /* kg */
	gdouble  energy;                /* J of the gas */
	gdouble  liquid[BOND_K];        /* kg */
	gdouble  temperature;           /* of the liquid */
	gdouble  solved[BOND_N];        /* kg of gas in the liquid */
	gdouble  watts;
	gdouble  wall;
	gboolean burning;
	gdouble  steam;                 /* kg/s and W in the last step */
	gdouble  fire;
	/* follow from these */
	AirMix   mix;
	gdouble  wet;                   /* m3 of liquid */
	gdouble  surface;
	gdouble  over;                  /* Pa that a full one is pressed with besides */
	gdouble  sunk;                  /* m3 that things take in its liquid */
	gdouble  swell;                 /* by how much that makes it higher */
	gboolean apart;                 /* it takes no room itself */
	gboolean hidden;                /* nothing floats in it: the body it is part of would */
	LiquidRoom room;                /* that it takes in the liquid around it */
} BondVessel;

typedef struct
{
	guint      id;
	LrgBondWay w;
	gdouble    diameter;            /* of a round one of that area */
	gdouble    content[BOND_K];     /* kg in a pipe */
	gdouble    temperature;         /* of it */
	gdouble    start;               /* m from the beginning to where it begins */
	gdouble    speed;               /* kg/s of liquid */
	gdouble    guess[BOND_SLICES];  /* kg/s in the last part: where the next begins to look */
	/* sums over a step */
	gdouble    liquid;              /* m3 */
	gdouble    gas;                 /* kg */
	gdouble    drop;
	gdouble    fast;
	LrgBondFlow last;
} BondPipe;

/* Gas on its way up. */
typedef struct
{
	gfloat   at[3];
	gdouble  gas[BOND_N];
	gdouble  temperature;
	gdouble  diameter;              /* at the pressure it was let out with */
	gdouble  pressure;              /* that */
	gdouble  spread;                /* m, of the cloud */
	gdouble  age;
	gdouble  share;                 /* of gas in the cloud */
	gdouble  speed;                 /* m/s of a bubble as wide as */
	gdouble  speed_of;              /* that, m */
	gint     vessel;
} BondCloud;

typedef struct
{
	guint    id;
	guint    liquid;
	gfloat   at[3];
	gdouble  mass;
	gdouble  temperature;
	gdouble  radius;
	gdouble  fire;                  /* W */
	gboolean burning;
	gboolean on_water;
	gdouble  sprayed;               /* kg that water threw into the air */
	gboolean lit;                   /* whether they burn: at once */
} BondSlick;

typedef struct
{
	guint   id;
	gfloat  at[3];
	gfloat  behind[3];
	gdouble area;
	gdouble conductance;
	gdouble capacity;
	gdouble temperature;
	gdouble dew;                    /* kg/m2 */
} BondPane;

/* What a room has of liquid. */
typedef struct
{
	guint   room;
	guint   pocket;                 /* number in the flow, from 1 on */
	gdouble liquid;                 /* m3, with what bodies in it take */
	gdouble sunk;                   /* m3 of these */
	gdouble area;                   /* m2 of surface */
	gdouble dry;                    /* m3 that evaporate in this step, for a m2 */
	gdouble point[3];               /* of the largest column */
	gdouble most;
} BondRoom;

/* What is known of a room from one step to the next, while it has liquid in it. */
typedef struct
{
	gdouble space;                  /* m3 as the floors count them, 0: not counted */
	gdouble vacancy;                /* m3 that the liquid leaves, as they count them: may be less than 0 */
	gdouble give;                   /* m3/s of liquid that come to it for each Pa less */
	gdouble whole;                  /* m3 of the room when that was known */
	gboolean known;
} BondTie;

/* Where a column goes through several rooms, one over the other. */
typedef struct
{
	gfloat  top;                    /* m */
	guint32 room;
} BondStorey;

/* Drops that float, by room. */
typedef struct
{
	gdouble mass;                   /* kg of water */
} BondFog;

/* Bubbles that came to the surface in the last step. */
typedef struct
{
	gfloat  at[3];
	gdouble volume;                 /* m3 */
	gdouble diameter;
} BondBurst;

/* What a saved game knows a vessel, way or pane by. */
typedef struct
{
	gchar *key;
	gchar *name;                    /* when nothing has the key */
} BondKey;

struct _LrgBond
{
	GObject         parent_instance;

	BondLiquid      liquids[BOND_K];
	guint           n_liquids;
	LrgAirGas      *gas;
	LrgLiquidFlow  *flow;
	gint            flow_liquid;
	GPtrArray      *waters;         /* LrgLiquidField */
	GArray         *water_liquid;   /* gint */
	AirMix          outside;        /* without rooms: a m3 at 0 m */
	gdouble         gravity;

	GArray         *vessels;        /* BondVessel */
	LrgLiquidField *tanks;          /* the liquid in them, for who floats */
	GArray         *pipes;          /* BondPipe */
	GArray         *clouds;
	GArray         *slicks;
	GArray         *panes;
	guint           next_id;
	GHashTable     *keys;           /* number -> BondKey */
	GArray         *rooms;          /* BondRoom */
	GHashTable     *room_index;     /* room -> index + 1 */
	GHashTable     *ties;           /* room -> BondTie */
	GArray         *storeys;        /* BondStorey; the last of a column has G_MAXFLOAT */
	GHashTable     *fog;            /* room -> BondFog */
	LrgAirSnapshot *place;          /* of the gas, in this step */
	gconstpointer   marked_flow;    /* whose columns know their rooms, only compared */
	guint64         marked_place;   /* the number of the snapshot those are of */
	gboolean        counted;        /* whether the ties know how large their rooms are */
	gdouble         flow_temperature;
	gdouble         flow_solved[BOND_N];
	gdouble         flow_mixed[BOND_K];    /* kg of other liquids in the flow */
	gdouble         flow_given;            /* m3 from here into the flow, net */
	gdouble         flow_strayed;          /* kg that others took from it, when last looked at */
	gdouble         life;                  /* s since evaporation was last worked out */
	gdouble         film;                  /* kg on the walls of rooms */

	/* the books */
	gdouble         liquid_left[BOND_K];
	gdouble         liquid_made[BOND_K];
	gdouble         gas_left[BOND_N];
	gdouble         gas_made[BOND_N];
	gdouble         energy_left;
	gdouble         heat;
	gdouble         work;
	gdouble         impulse[3];

	GArray         *bursts;         /* BondBurst */
	GArray         *shown;          /* gfloat, for lrg_bond_get_bubbles() */
	GArray         *listed;         /* LrgBondSlick */
	GHashTable     *books;          /* data -> BondBooksFunc, or NULL */
};

/* A place at the end of a way, or anywhere. */
typedef struct
{
	gint     vessel;                /* index, or -1 */
	guint    room;                  /* of the gas, 0 for outside */
	gfloat   point[3];
	AirMix   mix;                   /* of the gas over it */
	gdouble  middle;                /* the height that pressure is of */
	gboolean finite;                /* whether it changes by what goes in */
	gdouble  give;                  /* m3/s of liquid that come to it for each Pa less */
	/* the liquid */
	gint     liquid;                /* which, or -1; for vessels its layers count */
	gdouble  surface;               /* BOND_DRY: none */
	gdouble  head;                  /* how high it would rise in a pipe */
	gdouble  rho;
	gdouble  area;                  /* of its surface, 0 for a sea */
	gboolean sea;
} BondEnd;

/* lrg-bond.c */
G_GNUC_INTERNAL void     _lrg_bond_find_end     (LrgBond       *self,
                                                 guint          vessel,        /* id */
                                                 const gfloat  *point,
                                                 BondEnd       *out);
G_GNUC_INTERNAL gdouble  _lrg_bond_gas_pressure (LrgBond       *self,
                                                 const BondEnd *end,
                                                 gdouble        y);
G_GNUC_INTERNAL gdouble  _lrg_bond_pressure_at  (LrgBond       *self,
                                                 const BondEnd *end,
                                                 gdouble        y);
/* Gas for a place, or away from it. */
G_GNUC_INTERNAL void     _lrg_bond_give_gas     (LrgBond       *self,
                                                 const BondEnd *end,
                                                 const gdouble *mass,
                                                 gdouble        energy);
/* Liquid for one; returns nothing, for what no floor takes has left. */
G_GNUC_INTERNAL void     _lrg_bond_give_liquid  (LrgBond       *self,
                                                 const BondEnd *end,
                                                 const gdouble *mass,
                                                 gdouble        temperature,
                                                 gdouble        radius,
                                                 const gfloat  *velocity);
/* Tells the air of a room that liquid came to it (m3), or that it went. */
G_GNUC_INTERNAL void     _lrg_bond_flood_room   (LrgBond       *self,
                                                 guint          room,
                                                 gdouble        volume);
/* The room of a column at a height, by its mark. */
G_GNUC_INTERNAL guint    _lrg_bond_storey_at    (LrgBond       *self,
                                                 guint32        mark,
                                                 gfloat         y);
G_GNUC_INTERNAL void     _lrg_bond_settle       (LrgBond       *self,
                                                 BondVessel    *vessel);
G_GNUC_INTERNAL gdouble  _lrg_bond_enthalpy     (LrgBond       *self,
                                                 guint          liquid,
                                                 gdouble        temperature);
/* J/K of the liquid in a vessel. */
G_GNUC_INTERNAL gdouble  _lrg_bond_capacity     (LrgBond       *self,
                                                 const gdouble *mass);
G_GNUC_INTERNAL void     _lrg_bond_mix_in       (LrgBond       *self,
                                                 gdouble       *into,
                                                 gdouble       *temperature,
                                                 const gdouble *mass,
                                                 gdouble        with);
G_GNUC_INTERNAL gdouble  _lrg_bond_flow_mass    (LrgBond       *self);

/* As lrg_bond_get_load(), or only what liquid adds to the air: that is for
 * LrgAirForces. */
G_GNUC_INTERNAL gdouble  _lrg_bond_find_load    (LrgBond       *self,
                                                 const gfloat  *center,
                                                 const gfloat  *normal,
                                                 const gfloat  *up,
                                                 gdouble        width,
                                                 gdouble        height,
                                                 gdouble        reach,
                                                 gboolean       liquid,
                                                 gfloat        *out_center);

/* Whether lrg_bond_load() would take it. */
G_GNUC_INTERNAL gboolean _lrg_bond_is_save      (LrgBond       *self,
                                                 const gchar   *text);
/* The next word of a line of a saved game, unescaped: %NULL for "=", which is none.
 * Frees what was in @out. */
G_GNUC_INTERNAL gboolean _lrg_bond_read_word    (const gchar  **at,
                                                 gchar        **out);
G_GNUC_INTERNAL void     _lrg_bond_write_word   (GString       *out,
                                                 const gchar   *word);

/* lrg-bond-tanks.c: nobody floats in them any more */
G_GNUC_INTERNAL void     _lrg_bond_drop_tanks   (LrgBond       *self);
/* Leaves a vessel out of lrg_bond_get_vessels(). */
G_GNUC_INTERNAL void     _lrg_bond_hide_vessel  (LrgBond       *self,
                                                 guint          vessel,
                                                 gboolean       hidden);

/* lrg-bond-life.c: evaporation, boiling, dew, bubbles, solution, fire */
G_GNUC_INTERNAL void     _lrg_bond_live         (LrgBond       *self,
                                                 gdouble        dt);
G_GNUC_INTERNAL void     _lrg_bond_add_cloud    (LrgBond       *self,
                                                 const BondEnd *end,
                                                 const gdouble *mass,
                                                 gdouble        energy,
                                                 gdouble        diameter);
G_GNUC_INTERNAL void     _lrg_bond_add_slick    (LrgBond       *self,
                                                 const gfloat  *point,
                                                 guint          liquid,
                                                 gdouble        mass,
                                                 gdouble        temperature,
                                                 gboolean       on_water);

static inline BondVessel *
bond_vessel (LrgBond *self,
             gint     index)
{
	return &g_array_index (self->vessels, BondVessel, index);
}

static inline gdouble
bond_density (LrgBond *self,
              guint    liquid)
{
	return self->liquids[liquid].liquid->density;
}

/* ----- What goes through holes, for hulls as well (src/depth) ----- */

/* x of a x |x| + b x = c: what a pressure drives against a square and a linear
 * resistance; @out_slope: how it grows with c. */
G_GNUC_INTERNAL gdouble _lrg_bond_root      (gdouble  a,
                                             gdouble  b,
                                             gdouble  c,
                                             gdouble *out_slope);
/* kg/(s m2) of gas in a nozzle from @p to @p - @drop, no faster than sound. */
G_GNUC_INTERNAL gdouble _lrg_bond_nozzle    (gdouble  p,
                                             gdouble  rho,
                                             gdouble  gamma,
                                             gdouble  drop);

/* ----- Rooms that keep their own books, such as those of a hull ----- */

typedef struct
{
	gdouble water;                  /* kg there */
	gdouble water_left;
	gdouble gas[BOND_N];
	gdouble gas_left[BOND_N];
	gdouble energy;                 /* of the gas, J */
	gdouble energy_left;
} BondBooks;

/* Adds what it has to @books. */
typedef void (*BondBooksFunc) (BondBooks *books,
                               gpointer   data);
/* lrg_bond_get_ledger() counts them too, until @func is NULL. */
G_GNUC_INTERNAL void    _lrg_bond_set_books (LrgBond       *self,
                                             gpointer       data,
                                             BondBooksFunc  func);
/* Gas that comes from there into the place at @point, in bubbles where that is under
 * water, or that it takes (@takes) of the air there or over the water there; in kg.
 * Returns the part of it that was to be had. */
G_GNUC_INTERNAL gdouble _lrg_bond_pass_gas  (LrgBond       *self,
                                             const gfloat  *point,
                                             const gdouble *mass,
                                             gdouble        temperature,
                                             gboolean       takes);
/* The air at @point, or over the water there, as at that height.  Returns the m3 of it
 * that there are, 0 for the open sky. */
G_GNUC_INTERNAL gdouble _lrg_bond_look_over (LrgBond       *self,
                                             const gfloat  *point,
                                             LrgAirSample  *out);

G_END_DECLS
