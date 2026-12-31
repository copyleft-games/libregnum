/* lrg-ground.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGround: ground that gives.  Columns of snow, mud, sand or clay on a firm floor, made
 * only where something touches it; no gram of it is lost.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_GROUND_SOILS:
 *
 * The most kinds of soil in one ground.
 *
 * Since: 0.47
 */
#define LRG_GROUND_SOILS (16)

/**
 * LRG_GROUND_LAYERS:
 *
 * The most layers that lie on each other at one place.
 *
 * Since: 0.47
 */
#define LRG_GROUND_LAYERS (4)

/**
 * LRG_GROUND_TILE:
 *
 * Columns along one side of a tile, the piece that ground is made and drawn in.
 *
 * Since: 0.47
 */
#define LRG_GROUND_TILE (32)

/**
 * LRG_GROUND_ERROR:
 *
 * Errors of ground.
 *
 * Since: 0.47
 */
#define LRG_GROUND_ERROR (lrg_ground_error_quark ())
LRG_AVAILABLE_IN_ALL
GQuark lrg_ground_error_quark (void);

/**
 * LrgGroundError:
 * @LRG_GROUND_ERROR_VALUE: a number that cannot be
 * @LRG_GROUND_ERROR_FULL: there are as many soils as there can be
 * @LRG_GROUND_ERROR_STATE: a saved state that is damaged, or of another ground
 *
 * Since: 0.47
 */
typedef enum
{
	LRG_GROUND_ERROR_VALUE,
	LRG_GROUND_ERROR_FULL,
	LRG_GROUND_ERROR_STATE
} LrgGroundError;

/**
 * LrgGroundSoilKind:
 * @LRG_GROUND_SOIL_SAND: dry sand
 * @LRG_GROUND_SOIL_GRAVEL: gravel
 * @LRG_GROUND_SOIL_LOAM: sandy loam, moist: a field, a forest track
 * @LRG_GROUND_SOIL_CLAY: clayey soil, moist
 * @LRG_GROUND_SOIL_MUD: clay full of water
 * @LRG_GROUND_SOIL_SNOW: soft snow
 *
 * Soils that lrg_ground_soil_init() knows.
 *
 * Since: 0.47
 */
typedef enum
{
	LRG_GROUND_SOIL_SAND,
	LRG_GROUND_SOIL_GRAVEL,
	LRG_GROUND_SOIL_LOAM,
	LRG_GROUND_SOIL_CLAY,
	LRG_GROUND_SOIL_MUD,
	LRG_GROUND_SOIL_SNOW
} LrgGroundSoilKind;

LRG_AVAILABLE_IN_ALL
GType lrg_ground_soil_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GROUND_SOIL_KIND (lrg_ground_soil_kind_get_type ())

typedef struct _LrgGroundSoil LrgGroundSoil;

/**
 * LrgGroundSoil:
 * @density: kg/m3 as it lies there by nature
 * @loose: kg/m3 as it falls: dug out it takes up more room
 * @tightest: kg/m3 that it can be pressed to
 * @packs: 0 to 1, how much of what gives below a load is pressed together; the rest goes
 *   out sideways
 * @angle: radians, its angle of friction, by which it slides too
 * @cohesion: Pa
 * @k_c: N/m^(n+1), by how wide the load is (Bekker)
 * @k_phi: N/m^(n+2), of itself (Bekker)
 * @n: how pressure goes with depth (Bekker)
 * @shear: m of slip until it holds 63 % of what it can (Janosi and Hanamoto)
 *
 * What a soil does.  A plate that is @b wide has sunk by z when it presses with
 * (@k_c / b + @k_phi) z^@n.
 *
 * Since: 0.47
 */
struct _LrgGroundSoil
{
	gdouble density;
	gdouble loose;
	gdouble tightest;
	gdouble packs;
	gdouble angle;
	gdouble cohesion;
	gdouble k_c;
	gdouble k_phi;
	gdouble n;
	gdouble shear;
};

/**
 * lrg_ground_soil_init:
 * @soil: (out caller-allocates): a soil
 * @kind: which
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_soil_init (LrgGroundSoil     *soil,
                           LrgGroundSoilKind  kind);

/**
 * lrg_ground_soil_check:
 * @soil: a soil
 * @error: return location for an error
 *
 * Returns: whether there can be such a soil
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_soil_check (const LrgGroundSoil  *soil,
                                GError              **error);

/**
 * lrg_ground_soil_get_sinkage:
 * @soil: a soil
 * @width: m, the shorter side of what presses
 * @pressure: Pa
 *
 * Returns: m that it sinks into deep soil of this kind
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ground_soil_get_sinkage (const LrgGroundSoil *soil,
                                     gdouble              width,
                                     gdouble              pressure);

/**
 * lrg_ground_soil_get_shear:
 * @soil: a soil
 * @pressure: Pa on it
 * @slip: m that it was sheared by
 *
 * Mohr and Coulomb's strength, that comes with slip as Janosi and Hanamoto found.
 *
 * Returns: Pa it holds sideways
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ground_soil_get_shear (const LrgGroundSoil *soil,
                                   gdouble              pressure,
                                   gdouble              slip);

typedef struct _LrgGroundCover LrgGroundCover;

/**
 * LrgGroundCover:
 * @surface: m, how high the ground is there before anything touched it
 * @n_layers: how many layers there are, 0: it is firm
 * @soils: (array fixed-size=4): what each is, the lowest first
 * @thickness: (array fixed-size=4): m of each
 *
 * What lies at a place by nature.
 *
 * Since: 0.47
 */
struct _LrgGroundCover
{
	gdouble surface;
	guint   n_layers;
	guint   soils[LRG_GROUND_LAYERS];
	gdouble thickness[LRG_GROUND_LAYERS];
};

/**
 * LrgGroundCoverFunc:
 * @x: m
 * @z: m
 * @cover: (inout): what is there; firm and at 0 before
 * @user_data: what was given with it
 *
 * Says what lies at a place by nature.  The same place has to get the same answer, always.
 *
 * Since: 0.47
 */
typedef void (*LrgGroundCoverFunc) (gdouble         x,
                                    gdouble         z,
                                    LrgGroundCover *cover,
                                    gpointer        user_data);

typedef struct _LrgGroundLayer LrgGroundLayer;

/**
 * LrgGroundLayer:
 * @soil: what it is
 * @thickness: m
 * @density: kg/m3
 * @mass: kg/m2
 * @borne: Pa, the most it has borne: up to there it does not give again
 *
 * A layer at a place.
 *
 * Since: 0.47
 */
struct _LrgGroundLayer
{
	guint   soil;
	gdouble thickness;
	gdouble density;
	gdouble mass;
	gdouble borne;
};

typedef struct _LrgGroundLedger LrgGroundLedger;

/**
 * LrgGroundLedger:
 * @natural: kg that were there when it was first touched
 * @added: kg that came from elsewhere
 * @taken: kg that went elsewhere
 * @present: kg that are there now
 *
 * The books of a soil.  @natural + @added - @taken is @present: ground counts in whole
 * milligrams, so nothing is lost to rounding.  Where more than four soils meet, a fifth
 * is mixed into the one on top: taken from its own books and added to the other's.
 *
 * Since: 0.47
 */
struct _LrgGroundLedger
{
	gdouble natural;
	gdouble added;
	gdouble taken;
	gdouble present;
};

#define LRG_TYPE_GROUND (lrg_ground_get_type ())

/**
 * LrgGround:
 *
 * Ground that gives, of any size: only what was touched takes room.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGround, lrg_ground, LRG, GROUND, GObject)

/**
 * lrg_ground_new:
 * @cell: m from one column to the next, 0.005 to 2; 0.1 is right for cars, 0.005 for
 *   prints of soles
 *
 * Returns: (transfer full): firm ground at 0
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgGround * lrg_ground_new (gdouble cell);

/**
 * lrg_ground_get_cell:
 * @self: an #LrgGround
 *
 * Returns: m from one column to the next
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ground_get_cell (LrgGround *self);

/**
 * lrg_ground_add_soil:
 * @self: an #LrgGround
 * @soil: what it does
 * @out_index: (out) (optional): its number, for covers and tools
 * @error: return location for an error
 *
 * Returns: %FALSE for a soil that cannot be, or when there are %LRG_GROUND_SOILS already
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_add_soil (LrgGround            *self,
                              const LrgGroundSoil  *soil,
                              guint                *out_index,
                              GError              **error);

/**
 * lrg_ground_get_n_soils:
 * @self: an #LrgGround
 *
 * Returns: how many there are
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_ground_get_n_soils (LrgGround *self);

/**
 * lrg_ground_get_soil:
 * @self: an #LrgGround
 * @index: which
 * @out: (out caller-allocates): what it does
 *
 * Returns: whether there is one
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_get_soil (LrgGround     *self,
                              guint          index,
                              LrgGroundSoil *out);

/**
 * lrg_ground_set_cover_func:
 * @self: an #LrgGround
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy): says what lies where
 * @user_data: for it
 * @destroy: (nullable): frees @user_data
 *
 * What was touched before is forgotten.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_set_cover_func (LrgGround          *self,
                                LrgGroundCoverFunc  func,
                                gpointer            user_data,
                                GDestroyNotify      destroy);

/**
 * lrg_ground_set_gravity:
 * @self: an #LrgGround
 * @gravity: m/s2 downwards; 9.80665 at first
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_set_gravity (LrgGround *self,
                             gdouble    gravity);

/**
 * lrg_ground_get_height:
 * @self: an #LrgGround
 * @x: m
 * @z: m
 *
 * Returns: m, how high it is there now
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ground_get_height (LrgGround *self,
                               gdouble    x,
                               gdouble    z);

/**
 * lrg_ground_get_floor:
 * @self: an #LrgGround
 * @x: m
 * @z: m
 *
 * Returns: m, how high the firm floor is below it, at the nearest column
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ground_get_floor (LrgGround *self,
                              gdouble    x,
                              gdouble    z);

/**
 * lrg_ground_get_layers:
 * @self: an #LrgGround
 * @x: m
 * @z: m
 * @layers: (out caller-allocates) (array fixed-size=4): the layers of the nearest column,
 *   the lowest first
 *
 * Returns: how many there are
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_ground_get_layers (LrgGround      *self,
                             gdouble         x,
                             gdouble         z,
                             LrgGroundLayer *layers);

/**
 * lrg_ground_press:
 * @self: an #LrgGround
 * @x: m, middle of what presses
 * @z: m
 * @half_x: half its length, m
 * @half_z: half its width, m
 * @turn: radians it is turned by about y
 * @force: N downwards
 *
 * Something stands on it.  It sinks until the soil bears it; what is not pressed together
 * goes out sideways and stands up round it.
 *
 * Returns: m it sank by, on average
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ground_press (LrgGround *self,
                          gdouble    x,
                          gdouble    z,
                          gdouble    half_x,
                          gdouble    half_z,
                          gdouble    turn,
                          gdouble    force);

/**
 * LrgGroundShapeFunc:
 * @along: m from the middle of what presses, along it
 * @aside: m from its middle line, to the right
 * @out_height: (out): m that it is there above its lowest part
 * @user_data: what was given with it
 *
 * Something with a shape, seen from below: a sole, a hoof, a plate with bolts.
 *
 * Returns: %FALSE beside it
 *
 * Since: 0.51
 */
typedef gboolean (*LrgGroundShapeFunc) (gdouble   along,
                                        gdouble   aside,
                                        gdouble  *out_height,
                                        gpointer  user_data);

/**
 * lrg_ground_press_shape:
 * @self: an #LrgGround
 * @x: m, middle of what presses
 * @z: m
 * @half_x: half its length, m
 * @half_z: half its width, m
 * @turn: radians it is turned by about y
 * @tilt: radians that its far end is higher
 * @func: (scope call) (closure user_data): how it is from below
 * @user_data: for @func
 * @force: N downwards
 *
 * As lrg_ground_press(), for something that is not flat: each column gives as far as the
 * shape comes down on it, and all of them together bear the force.  It leaves a print where
 * the columns are finer than the shape.
 *
 * Returns: m that its lowest part went down after it touched
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ground_press_shape (LrgGround          *self,
                                gdouble             x,
                                gdouble             z,
                                gdouble             half_x,
                                gdouble             half_z,
                                gdouble             turn,
                                gdouble             tilt,
                                LrgGroundShapeFunc  func,
                                gpointer            user_data,
                                gdouble             force);

/**
 * lrg_ground_pour:
 * @self: an #LrgGround
 * @x: m
 * @z: m
 * @radius: m of the place it falls on
 * @soil: what
 * @mass: kg
 *
 * Returns: kg that came: @mass, but for less than a gram
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ground_pour (LrgGround *self,
                         gdouble    x,
                         gdouble    z,
                         gdouble    radius,
                         guint      soil,
                         gdouble    mass);

/**
 * lrg_ground_dig:
 * @self: an #LrgGround
 * @x: m
 * @z: m
 * @radius: m
 * @height: m; everything above this height is taken, down to the firm floor
 * @masses: (out caller-allocates) (array fixed-size=16) (nullable): kg of each soil that
 *   was taken
 *
 * Returns: kg that were taken
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ground_dig (LrgGround *self,
                        gdouble    x,
                        gdouble    z,
                        gdouble    radius,
                        gdouble    height,
                        gdouble   *masses);

/**
 * lrg_ground_step:
 * @self: an #LrgGround
 * @seconds: how long
 *
 * Lets slide what is too steep and was touched.  At rest it costs next to nothing.
 *
 * Returns: whether anything moved
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_step (LrgGround *self,
                          gdouble    seconds);

/**
 * lrg_ground_reset:
 * @self: an #LrgGround
 * @x: m, middle of a rectangle
 * @z: m
 * @half_x: half its length, m
 * @half_z: half its width, m
 *
 * Makes it there as it was by nature, to the last bit.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_reset (LrgGround *self,
                       gdouble    x,
                       gdouble    z,
                       gdouble    half_x,
                       gdouble    half_z);

/**
 * lrg_ground_clear:
 * @self: an #LrgGround
 *
 * Makes all of it as it was by nature.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_clear (LrgGround *self);

/**
 * lrg_ground_get_ledger:
 * @self: an #LrgGround
 * @soil: which
 * @out: (out caller-allocates): its books
 *
 * Returns: whether there is such a soil
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_get_ledger (LrgGround       *self,
                                guint            soil,
                                LrgGroundLedger *out);

/**
 * lrg_ground_balances:
 * @self: an #LrgGround
 *
 * Counts every column.
 *
 * Returns: whether the books of all soils are right, to the milligram
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_balances (LrgGround *self);

/**
 * lrg_ground_get_n_tiles:
 * @self: an #LrgGround
 *
 * Returns: how many tiles were touched
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_ground_get_n_tiles (LrgGround *self);

/**
 * lrg_ground_get_tile:
 * @self: an #LrgGround
 * @index: which, in the order of z and then x
 * @out_column: (out) (optional): the number of its first column along x; it is at that
 *   times the cell
 * @out_row: (out) (optional): the same along z
 * @out_revision: (out) (optional): another number whenever something in it is another
 *
 * Returns: whether there is one
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_get_tile (LrgGround *self,
                              guint      index,
                              gint      *out_column,
                              gint      *out_row,
                              guint     *out_revision);

/**
 * lrg_ground_get_work:
 * @self: an #LrgGround
 *
 * Returns: how many columns lrg_ground_step() has looked at since it was made
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint64 lrg_ground_get_work (LrgGround *self);

G_END_DECLS
