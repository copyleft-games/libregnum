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
                                                         gdouble            soot,
                                                          gdouble            least);
/* The share of oxygen, by volume, below which nothing burns in air of @temperature */
G_GNUC_INTERNAL gdouble       _lrg_air_gas_get_least    (LrgAirGas         *self,
                                                          gdouble            temperature);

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
	gdouble    low;            /* heights of the way */
	gdouble    high;
	gdouble    end[2];         /* of a fan or a tank: the height at each side */
	gdouble    area;           /* m2 */
	gdouble    net;            /* kg/s from side 0 to side 1, the mean of the last step */
	gdouble    heat;           /* and W of enthalpy that went with it */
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

/* Exchanges the air of a room and leaves its walls as warm as they are, unlike
 * lrg_air_gas_fill(): a saved game or a host says what the air is. */
G_GNUC_INTERNAL void          _lrg_air_gas_put_air       (LrgAirGas          *self,
                                                          guint               room,
                                                          const LrgAirSample *air);
/* How warm and wet the walls are, a line for each.  @rooms: the numbers that the rooms
 * have now; in the text they are places in this list, which has to be the same when
 * it is read.  Walls that are not there any more, or damaged lines, are left out. */
G_GNUC_INTERNAL gchar *       _lrg_air_gas_walls_to_text   (LrgAirGas        *self,
                                                            const guint      *rooms,
                                                            guint             n_rooms);
G_GNUC_INTERNAL void          _lrg_air_gas_walls_from_text (LrgAirGas        *self,
                                                            const guint      *rooms,
                                                            guint             n_rooms,
                                                            const gchar      *text);

/* m3 of a room that are full of liquid; @out_whole: with its air. */
G_GNUC_INTERNAL gdouble       _lrg_air_gas_get_liquid    (LrgAirGas        *self,
                                                          guint             room,
                                                          gdouble          *out_whole);

typedef enum
{
	AIR_GIVEN_GAS,          /* a leak, a grenade: mass and the energy it has */
	AIR_GIVEN_TAKEN,        /* a vent, somebody who breathes: mass that went, with its energy */
	AIR_GIVEN_BURNT,        /* one thing became another: some went, some came */
	AIR_GIVEN_HEAT,
	AIR_GIVEN_COLD,
	AIR_GIVEN_N_KINDS
} AirGivenKind;

/* Something that came into a room. */
typedef struct
{
	AirGivenKind kind;
	guint        species;                   /* what most of it is */
	gboolean     placed;                    /* whether the height is known */
	gdouble      height;
	gdouble      mass[LRG_AIR_N_SPECIES];   /* kg */
	gdouble      energy;                    /* J */
} AirGiven;

#define AIR_MOST_GIVEN 14u

/* What came into a room since the last call that no flow brought: sources,
 * fires, lrg_air_gas_release() and the like, at most AIR_MOST_GIVEN of them into
 * @out; returns how many.  @out_to_walls: h A dt of the walls in J/K, and the mean
 * temperature of their surfaces; @out_wall_heat: the joules they took, which are not
 * among the others.  Clears it. */
G_GNUC_INTERNAL guint         _lrg_air_gas_take_given     (LrgAirGas        *self,
                                                           guint             room,
                                                           AirGiven         *out,
                                                           gdouble          *out_to_walls,
                                                           gdouble          *out_wall_temperature,
                                                           gdouble          *out_wall_heat);

/* ----- For LrgBond (src/bond), which alone passes things between air and liquid ----- */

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
/* The same for a room that is all as its layer at @height is, when an LrgAirLayers
 * knows it: what liquid and things at that height have to do with. */
G_GNUC_INTERNAL gboolean _lrg_air_gas_get_mix_at   (LrgAirGas     *self,
                                                    guint          room,
                                                    gdouble        height,
                                                    AirMix        *out);
/* Gives a room mass and energy, or takes them, at a height; NAN: all over it.
 * Outside they go to what has left (FALSE). */
G_GNUC_INTERNAL gboolean _lrg_air_gas_exchange     (LrgAirGas     *self,
                                                    guint          room,
                                                    gdouble        height,
                                                    const gdouble *mass,         /* one of each species, or NULL */
                                                    gdouble        energy);
/* What @kg of the air at a height of a room are made of, for who takes them with
 * _lrg_air_gas_exchange(); returns the enthalpy they have.  It is that of the layer
 * there when an LrgAirLayers knows better than the room. */
G_GNUC_INTERNAL gdouble  _lrg_air_gas_look_at      (LrgAirGas     *self,
                                                    guint          room,
                                                    gdouble        height,
                                                    gdouble        kg,
                                                    gdouble       *out_mass);
typedef gboolean (*AirLookFunc) (guint          room,
                                 gdouble        height,
                                 gdouble       *out_part,        /* of each species, by mass */
                                 gdouble       *out_enthalpy,    /* J/kg */
                                 gpointer       data);
G_GNUC_INTERNAL void     _lrg_air_gas_set_look     (LrgAirGas     *self,
                                                    AirLookFunc    func,
                                                    gpointer       data);
/* Takes back what was set with @data, unless there is another since. */
G_GNUC_INTERNAL void     _lrg_air_gas_drop_look    (LrgAirGas     *self,
                                                    gpointer       data);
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

/* What flames and fires have made of the air of rooms since the beginning, less what they
 * took: kg of each species and J of heat. */
G_GNUC_INTERNAL void     _lrg_air_gas_get_burnt    (LrgAirGas     *self,
                                                    gdouble       *out_mass,
                                                    gdouble       *out_heat);
/* Something burnt in the layers of a room, which held @mass and @energy before it and
 * holds @now_mass and @now_energy: the gas hears of the rest as if it had come from
 * outside. */
G_GNUC_INTERNAL void     _lrg_air_gas_burnt_in     (LrgAirGas     *self,
                                                    const gdouble *mass,
                                                    gdouble        energy,
                                                    const gdouble *now_mass,
                                                    gdouble        now_energy);
G_GNUC_INTERNAL void     _lrg_air_gas_visit_walls  (LrgAirGas     *self,
                                                    AirWallFunc    func,
                                                    gpointer       data);

G_END_DECLS
