/* lrg-blood.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How blood falls, lands, looks and dries: published relations of size, height and
 * stain, as functions; and LrgBloodFloor: what lies on a floor: stains of single
 * drops, pools that spread until their edge holds, sink in, set and dry from the rim,
 * prints and smears.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-anatomy.h"
#include "lrg-substance-ask.h"
#include "lrg-wound-settings.h"

G_BEGIN_DECLS

/**
 * lrg_blood_get_drop_volume:
 * @radius: of what it hangs from, m: a fingertip some 0.0024
 *
 * How large a drop is that falls off: Tate's law with the share of Harkins and Brown.
 *
 * Returns: m3
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_blood_get_drop_volume (gdouble radius);

/**
 * lrg_blood_get_fall_speed:
 * @volume: of the drop, m3
 * @height: it fell, m
 *
 * Returns: m/s, never more than what air lets it (MacDonell 1971)
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_blood_get_fall_speed (gdouble volume,
                                  gdouble height);

/**
 * lrg_blood_get_stain:
 * @volume: of the drop, m3
 * @speed: m/s
 * @angle: between its way and the surface, radians: half of pi is straight on
 * @width: (out) (optional): m
 * @length: (out) (optional): m, the larger the flatter it came
 *
 * The stain on something hard and smooth, by the balance of energy of Pasandideh-Fard
 * and others (1996); one that lands aslant is an ellipse whose width by its length is
 * the sine of the angle.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_blood_get_stain (gdouble  volume,
                          gdouble  speed,
                          gdouble  angle,
                          gdouble *width,
                          gdouble *length);

/**
 * lrg_blood_get_fade:
 * @settings: (nullable): constants of the laws
 * @age: s since it left the body
 *
 * How much of the red is gone: the red of blood turns to brown in two parts, a fast and
 * a slow one (Bremmer and others 2011).
 *
 * Returns: 0 for fresh to 1 for brown
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_blood_get_fade (LrgWoundSettings *settings,
                            gdouble           age);

/**
 * lrg_blood_get_color:
 * @settings: (nullable): with a colour of their own, or not
 * @mass: kg/m2 of blood as it was when it was fresh
 * @wet: 0 for dry to 1 for fresh
 * @fade: from lrg_blood_get_fade()
 * @under: (array fixed-size=3): colour of what it lies on or is soaked into, linear
 * @color: (out caller-allocates) (array fixed-size=3): what is seen, linear
 *
 * A thin layer lets through what is below it, a thick one is nearly black.  Dark cloth
 * hides it.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_blood_get_color (LrgWoundSettings *settings,
                          gdouble           mass,
                          gdouble           wet,
                          gdouble           fade,
                          const gfloat     *under,
                          gfloat           *color);

typedef struct _LrgBloodDrop LrgBloodDrop;

/**
 * LrgBloodDrop:
 * @position: (array fixed-size=3): m
 * @velocity: (array fixed-size=3): m/s
 * @volume: m3
 *
 * A drop in the air.
 *
 * Since: 0.38
 */
struct _LrgBloodDrop
{
	gfloat position[3];
	gfloat velocity[3];
	gfloat volume;
};

LRG_AVAILABLE_IN_ALL
GType lrg_blood_drop_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BLOOD_DROP (lrg_blood_drop_get_type ())

/**
 * lrg_blood_make_spatter:
 * @settings: (nullable): constants of the laws
 * @track: the way of a bullet
 * @normal_in: (array fixed-size=3): out of the body where it went in, in the world
 * @normal_out: (array fixed-size=3): the same where it left
 * @seed: the same one gives the same drops
 * @most: how many at most
 *
 * The fine drops of the moment of a hit: few back to where it came from, more behind,
 * most of them below a millimetre; as fast as was filmed (Comiskey, Yarin and Attinger
 * 2017) and slowed by the air within a metre or two.
 *
 * Returns: (transfer full) (element-type LrgBloodDrop): the drops
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
GArray * lrg_blood_make_spatter (LrgWoundSettings    *settings,
                                 const LrgWoundTrack *track,
                                 const gfloat        *normal_in,
                                 const gfloat        *normal_out,
                                 guint32              seed,
                                 guint                most);

/**
 * lrg_blood_drop_advance:
 * @self: an #LrgBloodDrop
 * @gravity: (nullable) (array fixed-size=3): m/s2, (0, -9.81, 0) without
 * @dt: s
 *
 * Lets it fly through still air.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_blood_drop_advance (LrgBloodDrop *self,
                             const gfloat *gravity,
                             gdouble       dt);

/* ------------------------------------------------------------------ */
/* A floor                                                             */
/* ------------------------------------------------------------------ */

/**
 * LRG_BLOOD_TILE:
 *
 * Side of a tile of an #LrgBloodFloor, m.
 *
 * Since: 0.38
 */
#define LRG_BLOOD_TILE (0.64)

/**
 * LrgBloodPrint:
 * @LRG_BLOOD_PRINT_SOLE: a shoe
 * @LRG_BLOOD_PRINT_HAND: a hand
 * @LRG_BLOOD_PRINT_SMEAR: something that is dragged
 *
 * What touches a floor.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_BLOOD_PRINT_SOLE,
	LRG_BLOOD_PRINT_HAND,
	LRG_BLOOD_PRINT_SMEAR
} LrgBloodPrint;

LRG_AVAILABLE_IN_ALL
GType lrg_blood_print_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BLOOD_PRINT (lrg_blood_print_get_type ())

typedef struct _LrgBloodTotals LrgBloodTotals;

/**
 * LrgBloodTotals:
 * @added: kg of blood that came
 * @pools: kg that lie in pools
 * @stains: kg in stains, prints and smears
 * @sunk: kg that sank in
 * @dried: kg of its water that went into the air
 * @taken: kg that soles and hands took along
 *
 * Where it is; @added is the sum of all others.
 *
 * Since: 0.38
 */
struct _LrgBloodTotals
{
	gdouble added;
	gdouble pools;
	gdouble stains;
	gdouble sunk;
	gdouble dried;
	gdouble taken;
};

#define LRG_TYPE_BLOOD_FLOOR (lrg_blood_floor_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBloodFloor, lrg_blood_floor, LRG, BLOOD_FLOOR, GObject)

/**
 * lrg_blood_floor_new:
 * @origin: (array fixed-size=3): a point of it
 * @normal: (array fixed-size=3): out of it; (0, 1, 0) for a floor
 *
 * A plane without end.  On one that is steep there are stains, but no pools.
 *
 * Returns: (transfer full): a clean floor of tiles
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgBloodFloor * lrg_blood_floor_new (const gfloat *origin,
                                     const gfloat *normal);

/**
 * lrg_blood_floor_set_settings:
 * @self: an #LrgBloodFloor
 * @settings: (nullable): constants, colour and limits
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_blood_floor_set_settings (LrgBloodFloor    *self,
                                   LrgWoundSettings *settings);

/**
 * lrg_blood_floor_set_substance:
 * @self: an #LrgBloodFloor
 * @ask: (scope call) (closure substance): asked for density, water-capacity,
 *   water-uptake, water-angle and color
 * @substance: (nullable): what it is asked about
 *
 * What it is made of: what it drinks, and how thick a pool stands on it.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_blood_floor_set_substance (LrgBloodFloor       *self,
                                    LrgSubstanceAskFunc  ask,
                                    gpointer             substance);

/**
 * lrg_blood_floor_set_material:
 * @self: an #LrgBloodFloor
 * @name: a material of the library: "tile", "oak", "carpet", "soil"
 *
 * Returns: %FALSE when there is none of that name, and nothing changed
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_blood_floor_set_material (LrgBloodFloor *self,
                                       const gchar   *name);

/**
 * lrg_blood_floor_set_joints:
 * @self: an #LrgBloodFloor
 * @spacing: (array fixed-size=2): m between joints along x and z, 0 for none
 * @width: of a joint, m
 * @depth: of it, m
 *
 * Boards and tiles have joints: a pool runs along them and sinks into them.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_blood_floor_set_joints (LrgBloodFloor *self,
                                 const gfloat  *spacing,
                                 gdouble        width,
                                 gdouble        depth);

/**
 * lrg_blood_floor_set_air:
 * @self: an #LrgBloodFloor
 * @difference: kg/m3 of vapour, see lrg_surface_drops_get_vapour_difference()
 * @transfer: m/s, 0.003 in a still room
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_blood_floor_set_air (LrgBloodFloor *self,
                              gdouble        difference,
                              gdouble        transfer);

/**
 * lrg_blood_floor_add_drop:
 * @self: an #LrgBloodFloor
 * @position: (array fixed-size=3): where it lands
 * @velocity: (array fixed-size=3): m/s
 * @volume: m3
 *
 * A drop lands.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_blood_floor_add_drop (LrgBloodFloor *self,
                               const gfloat  *position,
                               const gfloat  *velocity,
                               gdouble        volume);

/**
 * lrg_blood_floor_pour:
 * @self: an #LrgBloodFloor
 * @position: (array fixed-size=3): where
 * @radius: m
 * @volume: m3
 *
 * Blood that runs onto the floor without falling.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_blood_floor_pour (LrgBloodFloor *self,
                           const gfloat  *position,
                           gdouble        radius,
                           gdouble        volume);

/**
 * lrg_blood_floor_press:
 * @self: an #LrgBloodFloor
 * @print: what it is
 * @position: (array fixed-size=3): its middle
 * @direction: (array fixed-size=3): where its toes point to, or where it goes
 * @size: (array fixed-size=2): its length and width, m
 * @carried: (inout): kg of blood that stick to it: it takes some of what is wet, and
 *   leaves some of what it has
 *
 * Something touches the floor once: a step, a hand, a stretch of the way of something
 * that is dragged.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_blood_floor_press (LrgBloodFloor *self,
                            LrgBloodPrint  print,
                            const gfloat  *position,
                            const gfloat  *direction,
                            const gfloat  *size,
                            gdouble       *carried);

/**
 * lrg_blood_floor_rain:
 * @self: an #LrgBloodFloor
 * @position: (array fixed-size=3): the middle of where it rains
 * @radius: how far round it, m
 * @depth: how much rain has fallen there since the last time, m
 *
 * Rain takes blood away, fresh blood first; it counts as taken in #LrgBloodTotals.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_blood_floor_rain (LrgBloodFloor *self,
                           const gfloat  *position,
                           gdouble        radius,
                           gdouble        depth);

/**
 * lrg_blood_floor_advance:
 * @self: an #LrgBloodFloor
 * @dt: s, a frame or an hour
 *
 * Lets it spread, sink, set and dry.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_blood_floor_advance (LrgBloodFloor *self,
                              gdouble        dt);

/**
 * lrg_blood_floor_get_totals:
 * @self: an #LrgBloodFloor
 * @totals: (out caller-allocates): all that ever came to it, by where it is now
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_blood_floor_get_totals (LrgBloodFloor  *self,
                                 LrgBloodTotals *totals);

/**
 * lrg_blood_floor_get_pool:
 * @self: an #LrgBloodFloor
 * @area: (out) (optional): m2 that pools cover
 * @depth: (out) (optional): their mean depth, m
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_blood_floor_get_pool (LrgBloodFloor *self,
                               gdouble       *area,
                               gdouble       *depth);

/**
 * lrg_blood_floor_get_n_stains:
 * @self: an #LrgBloodFloor
 *
 * Returns: stains of drops that are kept one by one
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_blood_floor_get_n_stains (LrgBloodFloor *self);

/**
 * lrg_blood_floor_get_n_tiles:
 * @self: an #LrgBloodFloor
 *
 * There are up to 256.  One that is clean again is given back after some seconds, and when
 * there are as many, new blood takes the place of what no blood came to for longest.
 *
 * Returns: tiles of 0.64 m that have something on them
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_blood_floor_get_n_tiles (LrgBloodFloor *self);

/**
 * lrg_blood_floor_get_tile:
 * @self: an #LrgBloodFloor
 * @tile: a number
 * @corner: (out caller-allocates) (array fixed-size=3) (nullable): its first corner
 * @along: (out caller-allocates) (array fixed-size=3) (nullable): the way of its first
 *   axis; the second is across it and the normal
 * @version: (out) (optional): another one each time it looks different
 *
 * A piece of the floor with something on it, %LRG_BLOOD_TILE long and wide.  Its number is
 * another one when tiles were given back in between; no two tiles of a floor ever have the
 * same @version, so a picture that was kept by both is the right one.
 *
 * Returns: %FALSE when there is none of that number
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_blood_floor_get_tile (LrgBloodFloor *self,
                                   guint          tile,
                                   gfloat        *corner,
                                   gfloat        *along,
                                   guint         *version);

/**
 * lrg_blood_floor_draw_tile:
 * @self: an #LrgBloodFloor
 * @tile: a number
 * @side: of the pictures, pixels
 * @first: the first row to draw
 * @n_rows: how many rows
 * @color: (out caller-allocates) (array): 4 bytes a pixel of all rows, colour as the
 *   screen has it and how much it covers
 * @normal: (out caller-allocates) (array) (nullable): 4 bytes a pixel: which way it faces
 * @orm: (out caller-allocates) (array) (nullable): 4 bytes a pixel: 255, roughness, 0
 *
 * Pictures for a square over the floor.  Only the rows asked for are written.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_blood_floor_draw_tile (LrgBloodFloor *self,
                                guint          tile,
                                guint          side,
                                guint          first,
                                guint          n_rows,
                                guint8        *color,
                                guint8        *normal,
                                guint8        *orm);

/**
 * lrg_blood_floor_save:
 * @self: an #LrgBloodFloor
 *
 * Returns: (transfer full): all that lies on it
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_blood_floor_save (LrgBloodFloor *self);

/**
 * lrg_blood_floor_load:
 * @self: an #LrgBloodFloor
 * @bytes: from lrg_blood_floor_save()
 * @error: (nullable): return location for an error
 *
 * Returns: %FALSE and nothing changed when they are not that
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_blood_floor_load (LrgBloodFloor  *self,
                               GBytes         *bytes,
                               GError        **error);

G_END_DECLS
