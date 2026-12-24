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

/* ==========================================================================
 * What LrgAirLayers needs of it: the air of a room by height is worked out
 * there, and this is what it reads and writes (lrg-air-layers.c).
 * ========================================================================== */

/* kg/kmol of a species; 0 for what is no gas (soot, a tracer). */
G_GNUC_INTERNAL gdouble       _lrg_air_species_molar    (guint              species);
/* J/kg of it at a temperature, and with the work of its pressure. */
G_GNUC_INTERNAL gdouble       _lrg_air_species_energy   (guint              species,
                                                         gdouble            temperature);
G_GNUC_INTERNAL gdouble       _lrg_air_species_enthalpy (guint              species,
                                                         gdouble            temperature);
/* Of @mass kg of each species: the energy of a temperature, the temperature of
 * an energy, and sum of m R: p V = that times T. */
G_GNUC_INTERNAL gdouble       _lrg_air_energy_of        (const gdouble     *mass,
                                                         gdouble            temperature);
G_GNUC_INTERNAL gdouble       _lrg_air_temperature_of   (const gdouble     *mass,
                                                         gdouble            energy);
G_GNUC_INTERNAL gdouble       _lrg_air_gas_constant     (const gdouble     *mass);
/* Burns @share of the fuel in @mass as far as there is oxygen, with its heat
 * into @energy; returns the kg.  And how fast a flame goes through it. */
G_GNUC_INTERNAL gdouble       _lrg_air_burn_mixture     (gdouble           *mass,
                                                         gdouble           *energy,
                                                         gdouble            share);
G_GNUC_INTERNAL gdouble       _lrg_air_flame_speed      (const gdouble     *mass);
/* A fire of solid things in @mass: 13.1 MJ for a kg of oxygen, as
 * lrg_air_gas_burn() says.  Returns the joules there was oxygen for. */
G_GNUC_INTERNAL gdouble       _lrg_air_burn_solid       (gdouble           *mass,
                                                         gdouble           *energy,
                                                         gdouble            joules,
                                                         gdouble            soot);

typedef enum
{
	AIR_WAY_OPENING,
	AIR_WAY_CRACK,
	AIR_WAY_FAN,
	AIR_WAY_TANK
} AirWayKind;

/* A way in or out of a room as the last step left it. */
typedef struct
{
	AirWayKind kind;
	guint      source;         /* the number of the opening or wall, the id of a fan or tank */
	guint      room[2];        /* 0: the outside, or a tank */
	guint      tank[2];        /* the id of a tank on that side, 0 for none */
	gdouble    low;            /* heights of the way; the same for a fan or a tank */
	gdouble    high;
	gdouble    area;           /* m2 */
	gdouble    net;            /* kg/s from side 0 to side 1 */
} AirGasWay;

/* Fills @out (AirGasWay) with all of them; returns how many. */
G_GNUC_INTERNAL guint         _lrg_air_gas_get_ways     (LrgAirGas         *self,
                                                         GArray            *out);

/* The coefficient of openings (LrgAirGas:discharge) and the gravity. */
G_GNUC_INTERNAL gdouble       _lrg_air_gas_get_discharge (LrgAirGas        *self);
G_GNUC_INTERNAL gdouble       _lrg_air_gas_get_gravity   (LrgAirGas        *self);

/* The masses, energy, volume and middle height of a room; FALSE when there is
 * no such room with air of its own. */
G_GNUC_INTERNAL gboolean      _lrg_air_gas_get_room_state (LrgAirGas        *self,
                                                           guint             room,
                                                           gdouble          *out_mass,
                                                           gdouble          *out_energy,
                                                           gdouble          *out_volume,
                                                           gdouble          *out_height);

/* Gives a room the masses and energy that the layers have worked out.  What
 * that changes goes into the ledger of lrg_air_gas_get_total(), so that it
 * still adds up. */
G_GNUC_INTERNAL void          _lrg_air_gas_set_room_state (LrgAirGas        *self,
                                                           guint             room,
                                                           const gdouble    *mass,
                                                           gdouble           energy);

/* What came into a room since the last call that no flow brought: sources,
 * fires, lrg_air_gas_release() and the like.  @out_height is the height it
 * came in at for each species, or a number that is none where that is not
 * known.  Clears it. */
G_GNUC_INTERNAL void          _lrg_air_gas_take_given     (LrgAirGas        *self,
                                                           guint             room,
                                                           gdouble          *out_mass,
                                                           gdouble          *out_height,
                                                           gdouble          *out_energy,
                                                           gdouble          *out_energy_height);

G_END_DECLS
