/* lrg-hull.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHull: rooms with air in them under water, the walls between, what they
 * bear, how they leak and give way, and what then flows: water in, air out or
 * pressed together, from room to room.  It has a place and a tilt but no body
 * and no picture; hull3d and ship3d use it in levels.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../air/lrg-air-gas.h"
#include "../physics/lrg-physics-shape.h"
#include "lrg-hull-wall.h"
#include "lrg-implosion.h"
#include "lrg-sea-column.h"

G_BEGIN_DECLS

/**
 * LRG_HULL_SEA:
 *
 * What is outside, where a hull asks for the number of a room: the sea, and the
 * open air above it.
 *
 * Since: 0.36
 */
#define LRG_HULL_SEA (0u)

/**
 * LrgHullEventKind:
 * @LRG_HULL_EVENT_CREAK: a wall gives a little and is heard
 * @LRG_HULL_EVENT_POP: a wall gives a little at once
 * @LRG_HULL_EVENT_GROAN: a wall that is near its end moves for seconds
 * @LRG_HULL_EVENT_LEAK: a crack goes through and water comes in
 * @LRG_HULL_EVENT_BURST: a wall is torn open
 * @LRG_HULL_EVENT_IMPLODE: a shell gives way and falls in, which takes as long as
 *   the event says
 * @LRG_HULL_EVENT_FLOODED: a room has no air left to speak of
 * @LRG_HULL_EVENT_CRACK: a crack begins, runs by itself or meets another
 * @LRG_HULL_EVENT_DELAMINATE: glued layers of a wall come apart with a bang
 * @LRG_HULL_EVENT_JAM: a door or hatch cannot be turned any more
 *
 * What happens to an #LrgHull.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_HULL_EVENT_CREAK,
	LRG_HULL_EVENT_POP,
	LRG_HULL_EVENT_GROAN,
	LRG_HULL_EVENT_LEAK,
	LRG_HULL_EVENT_BURST,
	LRG_HULL_EVENT_IMPLODE,
	LRG_HULL_EVENT_FLOODED,
	LRG_HULL_EVENT_CRACK,
	LRG_HULL_EVENT_DELAMINATE,
	LRG_HULL_EVENT_JAM
} LrgHullEventKind;

LRG_AVAILABLE_IN_ALL
GType lrg_hull_event_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HULL_EVENT_KIND (lrg_hull_event_kind_get_type ())

typedef struct _LrgHullEvent LrgHullEvent;

/**
 * LrgHullEvent:
 * @kind: what happened
 * @part: the wall, 0 for none
 * @room: the room it happened to: the one the water goes into
 * @position: (array fixed-size=3): where, in the space of the hull
 * @pressure: pascal on the wall
 * @load: that against what it holds
 * @energy: joules that were let go
 * @volume: m3 of the hollow that collapsed
 * @gas: pascal in that hollow
 * @duration: s from now until the walls of a shell that falls in meet: that is
 *   when the wave begins
 * @warning: s since the hull gave its first sign, a creak or a pop, for somebody
 *   to hear
 * @seed: for what is random about its sound
 *
 * Something that happened.
 *
 * Since: 0.36
 */
struct _LrgHullEvent
{
	LrgHullEventKind kind;
	guint            part;
	guint            room;
	gfloat           position[3];
	gdouble          pressure;
	gdouble          load;
	gdouble          energy;
	gdouble          volume;
	gdouble          gas;
	gdouble          duration;
	gdouble          warning;
	guint64          seed;
};

LRG_AVAILABLE_IN_ALL
GType lrg_hull_event_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HULL_EVENT (lrg_hull_event_get_type ())

/**
 * lrg_hull_event_copy:
 * @self: (nullable): what to copy
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_hull_event_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgHullEvent * lrg_hull_event_copy (const LrgHullEvent *self);

/**
 * lrg_hull_event_free:
 * @self: (nullable) (transfer full): an #LrgHullEvent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_hull_event_free (LrgHullEvent *self);

typedef struct _LrgHullRoomState LrgHullRoomState;

/**
 * LrgHullRoomState:
 * @volume: m3 of the room
 * @water: kg of water in it
 * @share: how full it is, 0 to 1
 * @level: height of the water in the world; below the room when it is dry
 * @rate: kg of water that came in in the last second, less than 0 when it
 *   leaves
 * @rising: pascal a second by which its pressure changes
 * @air: its air; @content is for a cubic metre of air
 *
 * A room of an #LrgHull.
 *
 * Since: 0.36
 */
struct _LrgHullRoomState
{
	gdouble      volume;
	gdouble      water;
	gdouble      share;
	gdouble      level;
	gdouble      rate;
	gdouble      rising;
	LrgAirSample air;
};

LRG_AVAILABLE_IN_ALL
GType lrg_hull_room_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HULL_ROOM_STATE (lrg_hull_room_state_get_type ())

/**
 * lrg_hull_room_state_copy:
 * @self: (nullable): what to copy
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_hull_room_state_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgHullRoomState * lrg_hull_room_state_copy (const LrgHullRoomState *self);

/**
 * lrg_hull_room_state_free:
 * @self: (nullable) (transfer full): an #LrgHullRoomState
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_hull_room_state_free (LrgHullRoomState *self);

typedef struct _LrgHullPartState LrgHullPartState;

/**
 * LrgHullPartState:
 * @pressure: pascal on it, above 0 from its first side to its second
 * @holds: pascal at which it fails, this way round and as it is now
 * @load: one against the other: at 1 it goes
 * @health: 1 for a sound one, 0 for one that holds nothing
 * @deflection: m its middle has gone in, elastic
 * @dent: m that stay when the load is gone
 * @hole: m2 of all holes in it, without what is patched
 * @flow: kg of water a second through them
 * @leaks: how many cracks let water through
 * @broken: whether it is torn open
 * @open: how far a hatch is open, 0 to 1
 * @squeeze: m the radius of a shell is smaller by, elastic
 * @oval: m a shell is out of round
 * @crack: m of all its cracks
 * @tension: pascal that pull on its welds
 * @split: how much of its glued layers has come apart, 0 to 1
 * @fold: how far a shell has fallen in, 0 to 1
 * @jammed: whether a door cannot be turned
 *
 * A wall of an #LrgHull.
 *
 * Since: 0.36
 */
struct _LrgHullPartState
{
	gdouble  pressure;
	gdouble  holds;
	gdouble  load;
	gdouble  health;
	gdouble  deflection;
	gdouble  dent;
	gdouble  hole;
	gdouble  flow;
	guint    leaks;
	gboolean broken;
	gdouble  open;
	gdouble  squeeze;
	gdouble  oval;
	gdouble  crack;
	gdouble  tension;
	gdouble  split;
	gdouble  fold;
	gboolean jammed;
};

LRG_AVAILABLE_IN_ALL
GType lrg_hull_part_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HULL_PART_STATE (lrg_hull_part_state_get_type ())

/**
 * lrg_hull_part_state_copy:
 * @self: (nullable): what to copy
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_hull_part_state_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgHullPartState * lrg_hull_part_state_copy (const LrgHullPartState *self);

/**
 * lrg_hull_part_state_free:
 * @self: (nullable) (transfer full): an #LrgHullPartState
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_hull_part_state_free (LrgHullPartState *self);

typedef struct _LrgHullJet LrgHullJet;

/**
 * LrgHullJet:
 * @part: the wall it comes through, 0 for a pipe
 * @room: where it goes
 * @position: (array fixed-size=3): in the world
 * @direction: (array fixed-size=3): in the world, 1 m long
 * @area: m2 of the hole
 * @speed: m/s
 * @rate: kg of water a second
 * @force: N on what stands in it: rate times speed
 * @under: whether it comes out under the water of that room
 * @crack: the number of the crack in that wall, 0 for another hole
 * @length: m of the slit it comes out of
 * @width: m the slit is wide on average
 * @along: (array fixed-size=3): which way the slit runs, in the world
 * @breakup: m on which it holds together in air
 * @drops: m, how large the drops are then
 *
 * Water that shoots through a hole.
 *
 * Since: 0.36
 */
struct _LrgHullJet
{
	guint    part;
	guint    room;
	gfloat   position[3];
	gfloat   direction[3];
	gfloat   area;
	gfloat   speed;
	gfloat   rate;
	gfloat   force;
	gboolean under;
	guint    crack;
	gfloat   length;
	gfloat   width;
	gfloat   along[3];
	gfloat   breakup;
	gfloat   drops;
};

LRG_AVAILABLE_IN_ALL
GType lrg_hull_jet_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HULL_JET (lrg_hull_jet_get_type ())

/**
 * lrg_hull_jet_copy:
 * @self: (nullable): what to copy
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_hull_jet_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgHullJet * lrg_hull_jet_copy (const LrgHullJet *self);

/**
 * lrg_hull_jet_free:
 * @self: (nullable) (transfer full): an #LrgHullJet
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_hull_jet_free (LrgHullJet *self);

/**
 * lrg_hull_jet_break_up:
 * @self: an #LrgHullJet with its speed and width
 * @air: kg/m3 of the air it flies through
 *
 * Fills in @breakup and @drops.  A slow jet falls into drops after 13 widths times
 * the root of its Weber number (Rayleigh, Weber 1931), a fast one is torn up by
 * the air after 7 widths times the root of the densities (Levich 1962, as Reitz
 * and Bracco measured it).  Air leaves drops up to a Weber number of 12.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_hull_jet_break_up (LrgHullJet *self,
                            gdouble     air);

#define LRG_TYPE_HULL (lrg_hull_get_type ())

/**
 * LrgHull:
 *
 * Rooms, walls, openings and pumps are called by numbers from 1 on, each kind
 * by its own.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHull, lrg_hull, LRG, HULL, GObject)

/**
 * lrg_hull_new:
 *
 * Returns: (transfer full): a hull without rooms, in an ocean of 10 °C
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgHull * lrg_hull_new (void);

/**
 * lrg_hull_set_sea:
 * @self: an #LrgHull
 * @column: the water around it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_hull_set_sea (LrgHull      *self,
                       LrgSeaColumn *column);

/**
 * lrg_hull_get_sea:
 * @self: an #LrgHull
 *
 * Returns: (transfer none): the water around it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSeaColumn * lrg_hull_get_sea (LrgHull *self);

/**
 * lrg_hull_set_pose:
 * @self: an #LrgHull
 * @matrix: (array fixed-size=16) (nullable): where it is and how it is turned,
 *   column-major and without scale; %NULL for the origin
 * @surface: height of the sea above it, world y
 *
 * Moves it.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_hull_set_pose (LrgHull      *self,
                        const gfloat *matrix,
                        gdouble       surface);

/**
 * lrg_hull_add_room:
 * @self: an #LrgHull
 * @name: (nullable): what it is called
 * @shape: a box, sphere, capsule, cylinder, convex hull or closed mesh
 * @matrix: (array fixed-size=16) (nullable): where in the hull
 * @air: (nullable): what is in it, %NULL for air at 20 °C and one atmosphere
 * @water: how much of it is water, 0 to 1
 *
 * A room or a ballast tank.
 *
 * Returns: its number, 0 for a shape without a volume
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hull_add_room (LrgHull            *self,
                         const gchar        *name,
                         LrgPhysicsShape    *shape,
                         const gfloat       *matrix,
                         const LrgAirSample *air,
                         gdouble             water);

/**
 * lrg_hull_add_bottle:
 * @self: an #LrgHull
 * @name: (nullable): what it is called
 * @position: (array fixed-size=3): where in the hull
 * @volume: m3
 * @air: what is in it, with its pressure
 *
 * Compressed air.  It counts as a room, into which no water gets.
 *
 * Returns: the number of the room
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hull_add_bottle (LrgHull            *self,
                           const gchar        *name,
                           const gfloat       *position,
                           gdouble             volume,
                           const LrgAirSample *air);

/**
 * lrg_hull_add_part:
 * @self: an #LrgHull
 * @name: (nullable): what it is called
 * @wall: what it is
 * @matrix: (array fixed-size=16): where in the hull.  Its z goes through a flat
 *   wall from @from to @to; its y is the axis of a cylinder
 * @from: a room or %LRG_HULL_SEA: the outside of a shell
 * @to: the room on the other side
 * @holds: pascal at which it fails when that is known, a door for instance; 0
 *   to work it out
 *
 * Returns: its number, 0 for a wall that is none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hull_add_part (LrgHull           *self,
                         const gchar       *name,
                         const LrgHullWall *wall,
                         const gfloat      *matrix,
                         guint              from,
                         guint              to,
                         gdouble            holds);

/**
 * lrg_hull_add_opening:
 * @self: an #LrgHull
 * @name: (nullable): what it is called
 * @a: a room or %LRG_HULL_SEA
 * @b: another
 * @position: (array fixed-size=3): where in the hull
 * @area: m2
 * @height: m it is high, along y of the hull; 0 for one that lies flat
 *
 * A hole that belongs to the hull: a flood port, a vent, the valve of a bottle.
 * What stands higher on one side than on the other flows, air and water at once
 * in a high one.
 *
 * Returns: its number
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hull_add_opening (LrgHull      *self,
                            const gchar  *name,
                            guint         a,
                            guint         b,
                            const gfloat *position,
                            gdouble       area,
                            gdouble       height);

/**
 * lrg_hull_add_pump:
 * @self: an #LrgHull
 * @name: (nullable): what it is called
 * @from: a room or %LRG_HULL_SEA
 * @to: where it pumps to
 * @position: (array fixed-size=3): its mouth, in the hull: it takes water only
 *   while that is under water
 * @rate: m3/s with nothing against it
 * @pressure: pascal against which it moves nothing
 * @gas: whether it is a compressor, which takes air
 *
 * It stands still until lrg_hull_set_pump().
 *
 * Returns: its number
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hull_add_pump (LrgHull      *self,
                         const gchar  *name,
                         guint         from,
                         guint         to,
                         const gfloat *position,
                         gdouble       rate,
                         gdouble       pressure,
                         gboolean      gas);

/**
 * lrg_hull_set_opening:
 * @self: an #LrgHull
 * @opening: its number
 * @open: 0 to 1
 *
 * Turns a valve.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_hull_set_opening (LrgHull *self,
                           guint    opening,
                           gdouble  open);

/**
 * lrg_hull_get_opening:
 * @self: an #LrgHull
 * @opening: its number
 * @out_water: (out) (optional): kg of water a second from its first side to its
 *   second
 * @out_gas: (out) (optional): kg of air a second
 *
 * Returns: how far it is open
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_hull_get_opening (LrgHull *self,
                              guint    opening,
                              gdouble *out_water,
                              gdouble *out_gas);

/**
 * lrg_hull_set_pump:
 * @self: an #LrgHull
 * @pump: its number
 * @speed: 0 to 1
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_hull_set_pump (LrgHull *self,
                        guint    pump,
                        gdouble  speed);

/**
 * lrg_hull_get_pump:
 * @self: an #LrgHull
 * @pump: its number
 * @out_rate: (out) (optional): m3/s it moves
 * @out_power: (out) (optional): watts it does with that: flow times pressure
 *
 * Returns: its speed, 0 to 1
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_hull_get_pump (LrgHull *self,
                           guint    pump,
                           gdouble *out_rate,
                           gdouble *out_power);

/**
 * lrg_hull_set_door:
 * @self: an #LrgHull
 * @part: the number of a wall that is a hatch or a door
 * @open: 0 to 1
 *
 * Opens and shuts it, unless it is jammed.  What it weighs to push it open against
 * a pressure is up
 * to a game (@pressure of #LrgHullPartState).
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_hull_set_door (LrgHull *self,
                        guint    part,
                        gdouble  open);

/**
 * lrg_hull_pierce:
 * @self: an #LrgHull
 * @part: the number of a wall
 * @position: (array fixed-size=3) (nullable): where in the hull, %NULL for its
 *   middle
 * @area: m2
 *
 * Makes a hole.  A wall has 8 at most; more make the last one larger.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_hull_pierce (LrgHull      *self,
                      guint         part,
                      const gfloat *position,
                      gdouble       area);

/**
 * lrg_hull_damage:
 * @self: an #LrgHull
 * @part: the number of a wall
 * @amount: what it loses of its strength, 0 to 1
 *
 * A blow, a fire, rust.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_hull_damage (LrgHull *self,
                      guint    part,
                      gdouble  amount);

/**
 * lrg_hull_hit:
 * @self: an #LrgHull
 * @part: the number of a wall
 * @peak: pascal of a wave that meets it
 * @impulse: Pa s of it
 *
 * A wave is over before a wall has moved: it counts as its impulse times the
 * wall's lowest note in rad/s, and as twice its peak at most.  That comes on
 * top of the water's pressure once.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_hull_hit (LrgHull *self,
                   guint    part,
                   gdouble  peak,
                   gdouble  impulse);

/**
 * lrg_hull_patch:
 * @self: an #LrgHull
 * @part: the number of a wall
 * @holds: pascal the patch holds from behind, it is blown off above; 0 takes
 *   patches away
 *
 * Something pressed on the holes of a wall: quick, and it holds only so much.
 * A wall that is torn open cannot be patched.
 *
 * Returns: whether there was a hole to patch
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hull_patch (LrgHull *self,
                         guint    part,
                         gdouble  holds);

/**
 * lrg_hull_weld:
 * @self: an #LrgHull
 * @part: the number of a wall
 * @amount: how much of the work, 1 for a new wall
 *
 * Closes holes, one after the other, and gives strength back.  A wall that is
 * torn open is whole again after 1 in all.
 *
 * Returns: its health now
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_hull_weld (LrgHull *self,
                       guint    part,
                       gdouble  amount);

/**
 * lrg_hull_step:
 * @self: an #LrgHull
 * @dt: seconds
 *
 * Goes on in time, at any @dt; more than 1 s is cut to it.  Signals come at its
 * end.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_hull_step (LrgHull *self,
                    gdouble  dt);

/**
 * lrg_hull_get_n_rooms:
 * @self: an #LrgHull
 *
 * Returns: how many rooms and bottles
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hull_get_n_rooms (LrgHull *self);

/**
 * lrg_hull_get_n_parts:
 * @self: an #LrgHull
 *
 * Returns: how many walls
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hull_get_n_parts (LrgHull *self);

/**
 * lrg_hull_find_room:
 * @self: an #LrgHull
 * @name: a name
 *
 * Returns: the number of the first room called so, 0 for none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hull_find_room (LrgHull     *self,
                          const gchar *name);

/**
 * lrg_hull_find_part:
 * @self: an #LrgHull
 * @name: a name
 *
 * Returns: the number of the first wall called so, 0 for none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hull_find_part (LrgHull     *self,
                          const gchar *name);

/**
 * lrg_hull_get_room:
 * @self: an #LrgHull
 * @room: its number
 * @out: (out caller-allocates): how it is
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hull_get_room (LrgHull          *self,
                            guint             room,
                            LrgHullRoomState *out);

/**
 * lrg_hull_get_part:
 * @self: an #LrgHull
 * @part: its number
 * @out: (out caller-allocates): how it is
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hull_get_part (LrgHull          *self,
                            guint             part,
                            LrgHullPartState *out);

/**
 * lrg_hull_get_jets:
 * @self: an #LrgHull
 *
 * Returns: (transfer full) (element-type LrgHullJet): the water that comes
 *   through holes and openings now
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
GArray * lrg_hull_get_jets (LrgHull *self);

/**
 * lrg_hull_set_air:
 * @self: an #LrgHull
 * @room: its number
 * @air: what it gets
 *
 * Exchanges the air of a room.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_hull_set_air (LrgHull            *self,
                       guint               room,
                       const LrgAirSample *air);

/**
 * lrg_hull_release:
 * @self: an #LrgHull
 * @room: its number
 * @species: what
 * @mass: kg; less than 0 takes it away, as far as there is any
 * @temperature: its temperature in kelvin
 *
 * Puts gas into a room: people who breathe, a cylinder of oxygen, a fire.
 *
 * Returns: the kg that came in
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_hull_release (LrgHull       *self,
                          guint          room,
                          LrgAirSpecies  species,
                          gdouble        mass,
                          gdouble        temperature);

/**
 * lrg_hull_set_water:
 * @self: an #LrgHull
 * @room: its number
 * @share: how much of it is water, 0 to 1
 *
 * Fills or empties a room at once.  Its air keeps its pressure.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_hull_set_water (LrgHull *self,
                         guint    room,
                         gdouble  share);

/**
 * lrg_hull_sample:
 * @self: an #LrgHull
 * @point: (array fixed-size=3): in the world
 * @out_air: (out caller-allocates) (optional): the air of the room, with the
 *   pressure at the point: in its water that of the water
 * @out_under: (out) (optional): whether the point is in the water of the room
 *
 * Whether a place is in one of the rooms, and what somebody there breathes and
 * has on the ears.
 *
 * Returns: the number of the room, 0 for the sea
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hull_sample (LrgHull      *self,
                       const gfloat *point,
                       LrgAirSample *out_air,
                       gboolean     *out_under);

/**
 * lrg_hull_get_cargo:
 * @self: an #LrgHull
 * @out_center: (out caller-allocates) (array fixed-size=3): the middle of it, in
 *   the world
 *
 * Returns: kg of water in all rooms
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_hull_get_cargo (LrgHull *self,
                            gfloat  *out_center);

/**
 * lrg_hull_get_total:
 * @self: an #LrgHull
 * @out_water: (out) (optional): kg of water in it, less what came from the sea
 * @out_gas: (out caller-allocates) (array fixed-size=12) (optional): kg of each
 *   #LrgAirSpecies in it, with what has left
 * @out_energy: (out) (optional): joules in its air, with what left, what the
 *   walls took and the work done on the water
 *
 * The books: what has to stay the same but for lrg_hull_set_air() and
 * lrg_hull_set_water().
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_hull_get_total (LrgHull *self,
                         gdouble *out_water,
                         gdouble *out_gas,
                         gdouble *out_energy);

/**
 * lrg_hull_get_squeeze:
 * @self: an #LrgHull
 *
 * What pressure takes from its volume while it is elastic: so much lift is gone.
 * Water that is in it counts in lrg_hull_get_cargo().
 *
 * Returns: m3
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_hull_get_squeeze (LrgHull *self);

/**
 * lrg_hull_get_crack:
 * @self: an #LrgHull
 * @part: the number of a wall
 * @crack: which of its cracks, 1 to 5
 *
 * The way of a crack, a point each centimetre or so, in the space of the hull.
 *
 * Returns: (transfer full) (element-type gfloat): x, y, z of its points, from end
 *   to end; empty when there is none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
GArray * lrg_hull_get_crack (LrgHull *self,
                             guint    part,
                             guint    crack);

/**
 * lrg_hull_get_crush_depth:
 * @self: an #LrgHull
 * @out_part: (out) (optional): the wall that goes first
 *
 * The depth at which the first wall to the sea fails as the hull is now, with
 * the air it has inside.
 *
 * Returns: metres, 0 without such a wall
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_hull_get_crush_depth (LrgHull *self,
                                  guint   *out_part);

G_END_DECLS
