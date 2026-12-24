/* lrg-air-gas-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What LrgAirGas gives to LrgAirFlow: a picture of the rooms at one moment
 * that any thread can read.
 */

#pragma once

#include "lrg-air-gas.h"

G_BEGIN_DECLS

/* Air that goes through an opening one way. */
typedef struct
{
	guint  from;               /* rooms; 0: the outside */
	guint  to;
	gfloat center[3];
	gfloat normal[3];          /* from @from to @to */
	gfloat area;               /* m2, of its share of the opening */
	gfloat flow;               /* m3/s, of the air it comes from */
	gfloat speed;              /* m/s in the narrowest place */
} AirStream;

typedef struct
{
	LrgAirSnapshot *snap;
	LrgAirSample    outside;   /* at 0 m */
	gfloat          gravity;
	guint           n_rooms;   /* of the snapshot */
	LrgAirSample   *rooms;     /* one each, in the order of the snapshot */
	guint           n_index;
	guint          *index;     /* by the number of a room: its place in @rooms + 1, or 0 */
	gfloat         *height;    /* of the middle of each */
	guint          *first;     /* the first of its numbers in @by_room, n_rooms + 1 */
	guint          *by_room;   /* streams that touch it */
	guint           n_streams;
	AirStream      *streams;
} AirGasState;

G_GNUC_INTERNAL AirGasState * _lrg_air_gas_state_new    (LrgAirGas         *self);
G_GNUC_INTERNAL void          _lrg_air_gas_state_free   (AirGasState       *self);
/* The air at a point; its velocity is what streams do in
 * rooms, 0 outside.
 * FALSE in a wall. */
G_GNUC_INTERNAL gboolean      _lrg_air_gas_state_sample (const AirGasState *self,
                                                         const gfloat      *point,
                                                         LrgAirSample      *out);

/* Where the air of a fan is seen to come from or to go, instead of a grille with 5
 * m/s where it takes it: the middle, the way it blows, and m2. */
G_GNUC_INTERNAL void          _lrg_air_gas_set_grille   (LrgAirGas         *self,
                                                         guint              fan,
                                                         const gfloat      *middle,
                                                         const gfloat      *ahead,
                                                         gdouble            area);

/* cp - cv and cv (300 K) of what is in @content: J/(m3 K). */
G_GNUC_INTERNAL void          _lrg_air_heat_capacity    (const gfloat      *content,
                                                         gdouble            temperature,
                                                         gdouble           *out_r,
                                                         gdouble           *out_cv);

/* ----- For LrgBond (src/bond), which alone passes things between air and liquid ----- */

G_GNUC_INTERNAL gdouble  _lrg_air_species_molar    (guint          species);      /* kg/kmol, 0: no gas */
G_GNUC_INTERNAL gdouble  _lrg_air_species_energy   (guint          species,       /* J/kg */
                                                    gdouble        temperature);
G_GNUC_INTERNAL gdouble  _lrg_air_species_enthalpy (guint          species,
                                                    gdouble        temperature);

/* What a kg of it needs of oxygen and makes of carbon dioxide; FALSE when it does not burn. */
G_GNUC_INTERNAL gboolean _lrg_air_species_get_burning (guint       species,
                                                    gdouble       *out_oxygen,
                                                    gdouble       *out_carbon_dioxide);

G_GNUC_INTERNAL LrgAirSnapshot * _lrg_air_gas_ref_snapshot (LrgAirGas *self);     /* or NULL */

/* Air in a closed volume, in double precision. */
typedef struct
{
	gdouble mass[LRG_AIR_N_SPECIES];    /* kg */
	gdouble energy;                     /* J */
	gdouble volume;                     /* m3 */
	gdouble total;                      /* kg */
	gdouble pressure;
	gdouble temperature;
	gdouble density;
	gdouble gamma;
	gdouble enthalpy;                   /* J/kg */
	gdouble height;                     /* of the middle of the room */
	gdouble liquid;                     /* m3 of it that liquid takes */
} AirMix;

/* What follows from masses, energy and volume. */
G_GNUC_INTERNAL void     _lrg_air_mix              (const gdouble *mass,
                                                    gdouble        energy,
                                                    gdouble        volume,
                                                    AirMix        *out);
/* The air of a room; FALSE for one outside, with a m3 of that air. */
G_GNUC_INTERNAL gboolean _lrg_air_gas_get_mix      (LrgAirGas     *self,
                                                    guint          room,
                                                    AirMix        *out);
/* Gives a room mass and energy, or takes them.  Outside they go to what has left
 * (FALSE). */
G_GNUC_INTERNAL gboolean _lrg_air_gas_exchange     (LrgAirGas     *self,
                                                    guint          room,
                                                    const gdouble *mass,         /* one of each species, or NULL */
                                                    gdouble        energy);
/* How many m3 of a room are full of liquid.  Its air is pressed together or drawn
 * apart: returns the joules that did. */
G_GNUC_INTERNAL gdouble  _lrg_air_gas_set_liquid   (LrgAirGas     *self,
                                                    guint          room,
                                                    gdouble        volume);

/* The heights of the liquid on both sides of an opening (-G_MAXDOUBLE: none), against and
 * along @normal; returns its weight in Pa/m, 0 when both are dry. */
typedef gdouble (*AirFloodFunc) (const gfloat *center,
                                 const gfloat *normal,
                                 gdouble       low,
                                 gdouble       high,
                                 gdouble      *out_wet,
                                 gpointer      data);

/* Asks for every opening which liquid stands before it, until it is asked again. */
G_GNUC_INTERNAL void     _lrg_air_gas_flood        (LrgAirGas     *self,
                                                    AirFloodFunc   func,
                                                    gpointer       data);

typedef struct
{
	guint   room;
	guint   material;
	gdouble area;             /* m2 */
	gdouble up;               /* 1: a ceiling, -1: a floor */
	gdouble temperature;      /* of its surface, K */
	gdouble capacity;         /* of the layer that has it, J/(m2 K) */
	gdouble film;             /* kg/m2 of water on it: to be changed */
} AirWall;

/* Returns the joules the wall gets. */
typedef gdouble (*AirWallFunc) (AirWall  *wall,
                                gpointer  data);

G_GNUC_INTERNAL void     _lrg_air_gas_visit_walls  (LrgAirGas     *self,
                                                    AirWallFunc    func,
                                                    gpointer       data);

G_END_DECLS
