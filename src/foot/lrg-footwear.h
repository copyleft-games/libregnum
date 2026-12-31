/* lrg-footwear.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is under a foot: a sole with an outline, an arch and a tread, how it grips a hard
 * floor and how it holds in soil.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ground/lrg-ground.h"

G_BEGIN_DECLS

/**
 * LRG_FOOTWEAR_ERROR:
 *
 * Errors of footwear.
 *
 * Since: 0.51
 */
#define LRG_FOOTWEAR_ERROR (lrg_footwear_error_quark ())

/**
 * LrgFootwearError:
 * @LRG_FOOTWEAR_ERROR_SPEC: there can be no such shoe
 * @LRG_FOOTWEAR_ERROR_FILE: a *.footwear.yaml that cannot be read
 *
 * Since: 0.51
 */
typedef enum
{
	LRG_FOOTWEAR_ERROR_SPEC,
	LRG_FOOTWEAR_ERROR_FILE
} LrgFootwearError;

LRG_AVAILABLE_IN_ALL
GQuark lrg_footwear_error_quark (void);

/**
 * LrgFootwearKind:
 * @LRG_FOOTWEAR_KIND_BARE: a bare foot
 * @LRG_FOOTWEAR_KIND_TENNIS: a light shoe with a soft, flat, finely cut sole
 * @LRG_FOOTWEAR_KIND_BOOT: a rugged boot with deep lugs and a heel
 * @LRG_FOOTWEAR_KIND_DRESS: a leather shoe with a smooth, hard sole and a heel
 * @LRG_FOOTWEAR_KIND_RUBBER: a rubber boot, tight and with bars across
 * @LRG_FOOTWEAR_KIND_SNOWSHOE: a wide frame under a boot
 * @LRG_FOOTWEAR_KIND_CRAMPON: a boot on steel points
 *
 * Footwear that lrg_footwear_spec_init() knows.
 *
 * Since: 0.51
 */
typedef enum
{
	LRG_FOOTWEAR_KIND_BARE,
	LRG_FOOTWEAR_KIND_TENNIS,
	LRG_FOOTWEAR_KIND_BOOT,
	LRG_FOOTWEAR_KIND_DRESS,
	LRG_FOOTWEAR_KIND_RUBBER,
	LRG_FOOTWEAR_KIND_SNOWSHOE,
	LRG_FOOTWEAR_KIND_CRAMPON
} LrgFootwearKind;

LRG_AVAILABLE_IN_ALL
GType lrg_footwear_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FOOTWEAR_KIND (lrg_footwear_kind_get_type ())

/**
 * LrgFootwearTread:
 * @LRG_FOOTWEAR_TREAD_SMOOTH: none
 * @LRG_FOOTWEAR_TREAD_HERRINGBONE: narrow bars that go to and fro
 * @LRG_FOOTWEAR_TREAD_LUGS: blocks, every other row set over by half
 * @LRG_FOOTWEAR_TREAD_BARS: straight bars across
 * @LRG_FOOTWEAR_TREAD_TOES: a foot: skin, five toes, and an arch on the inside only
 * @LRG_FOOTWEAR_TREAD_FRAME: a frame with a deck in it, as a snowshoe has
 *
 * What is cut into a sole.
 *
 * Since: 0.51
 */
typedef enum
{
	LRG_FOOTWEAR_TREAD_SMOOTH,
	LRG_FOOTWEAR_TREAD_HERRINGBONE,
	LRG_FOOTWEAR_TREAD_LUGS,
	LRG_FOOTWEAR_TREAD_BARS,
	LRG_FOOTWEAR_TREAD_TOES,
	LRG_FOOTWEAR_TREAD_FRAME
} LrgFootwearTread;

LRG_AVAILABLE_IN_ALL
GType lrg_footwear_tread_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FOOTWEAR_TREAD (lrg_footwear_tread_get_type ())

typedef struct _LrgFootwearSpec LrgFootwearSpec;

/**
 * LrgFootwearSpec:
 * @length: m, of the sole
 * @width: m, at the ball, where it is widest
 * @heel_width: m
 * @waist: m, how wide it is between heel and ball
 * @arch: m that it is higher there, so that it does not touch a flat floor
 * @tread: what is cut into it
 * @depth: m, of the tread when it is new
 * @lugs: 0 to 1, the part of it that is not cut away
 * @pitch: m from one lug to the next
 * @hardness: Shore A of the sole; a bare foot has some 20
 * @grip: friction by that of plain rubber on the same dry floor
 * @spikes: m, steel points below it
 * @stiffness: 0 for one that bends as a sock, 1 for one that does not bend
 * @mass: kg of one
 * @height: m that it goes up the leg
 * @proof: 0 for one that lets all water in, 1 for one that lets none in below its @height
 *
 * One shoe, as far as walking goes.
 *
 * Since: 0.51
 */
struct _LrgFootwearSpec
{
	gdouble          length;
	gdouble          width;
	gdouble          heel_width;
	gdouble          waist;
	gdouble          arch;
	LrgFootwearTread tread;
	gdouble          depth;
	gdouble          lugs;
	gdouble          pitch;
	gdouble          hardness;
	gdouble          grip;
	gdouble          spikes;
	gdouble          stiffness;
	gdouble          mass;
	gdouble          height;
	gdouble          proof;
};

/**
 * lrg_footwear_spec_init:
 * @spec: (out caller-allocates): a shoe for a foot of 27 cm
 * @kind: which
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
void lrg_footwear_spec_init (LrgFootwearSpec *spec,
                             LrgFootwearKind  kind);

/**
 * lrg_footwear_spec_check:
 * @spec: a shoe
 * @error: return location for an error
 *
 * Returns: whether there can be such a shoe (%LRG_FOOTWEAR_ERROR_SPEC)
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_footwear_spec_check (const LrgFootwearSpec  *spec,
                                  GError                **error);

typedef struct _LrgSoleState LrgSoleState;

/**
 * LrgSoleState:
 * @worn: m of the tread that are gone
 * @packed: 0 to 1, how full of mud the grooves are
 * @mud: 0 to 1, how much of what comes off with the next steps is on it
 * @water: 0 to 1, how wet it is
 *
 * What walking has done to a sole.  All zero is a new and clean one.
 *
 * Since: 0.51
 */
struct _LrgSoleState
{
	gdouble worn;
	gdouble packed;
	gdouble mud;
	gdouble water;
};

#define LRG_TYPE_FOOTWEAR (lrg_footwear_get_type ())

/**
 * LrgFootwear:
 *
 * A shoe.  It never changes once it is made, so all who wear such a one may share it; what
 * happens to a sole is in #LrgSoleState.
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFootwear, lrg_footwear, LRG, FOOTWEAR, GObject)

/**
 * lrg_footwear_new:
 * @spec: a shoe
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the shoe, or %NULL when there can be no such one
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
LrgFootwear * lrg_footwear_new (const LrgFootwearSpec  *spec,
                                GError                **error);

/**
 * lrg_footwear_new_from_data:
 * @data: the text of a *.footwear.yaml
 * @length: its length, or -1
 * @source: (nullable): what errors call it
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the shoe, or %NULL (%LRG_FOOTWEAR_ERROR)
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
LrgFootwear * lrg_footwear_new_from_data (const gchar  *data,
                                          gssize        length,
                                          const gchar  *source,
                                          GError      **error);

/**
 * lrg_footwear_new_from_file:
 * @path: a *.footwear.yaml
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the shoe, or %NULL
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
LrgFootwear * lrg_footwear_new_from_file (const gchar  *path,
                                          GError      **error);

/**
 * lrg_footwear_get_name:
 * @self: an #LrgFootwear
 *
 * Returns: (nullable): what its file calls it
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_footwear_get_name (LrgFootwear *self);

/**
 * lrg_footwear_get_spec:
 * @self: an #LrgFootwear
 * @out: (out caller-allocates): what it is like
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
void lrg_footwear_get_spec (LrgFootwear     *self,
                            LrgFootwearSpec *out);

/**
 * lrg_footwear_get_profile:
 * @self: an #LrgFootwear
 * @state: (nullable): what has happened to it
 * @along: m from the middle of the sole to its toe
 * @aside: m from its middle line to the outside of the foot
 * @out_height: (out): m that the sole is there above the lowest part of it
 *
 * The sole from below, which is also what a print of it looks like.  Points are not in it.
 *
 * Returns: %FALSE beside the sole
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_footwear_get_profile (LrgFootwear        *self,
                                   const LrgSoleState *state,
                                   gdouble             along,
                                   gdouble             aside,
                                   gdouble            *out_height);

/**
 * lrg_footwear_get_area:
 * @self: an #LrgFootwear
 * @state: (nullable): what has happened to it
 * @sunk: m that it has sunk into something soft; 0 for a hard floor
 *
 * Returns: m² of it that touch
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_footwear_get_area (LrgFootwear        *self,
                               const LrgSoleState *state,
                               gdouble             sunk);

/**
 * lrg_footwear_get_film:
 * @self: an #LrgFootwear
 * @state: (nullable): what has happened to it
 * @water: m of water that stand on the floor
 *
 * A tread takes up water, so that the lugs come down to the floor.
 *
 * Returns: 0 to 1 of the water that stays between them, for #LrgTouchSide.water
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_footwear_get_film (LrgFootwear        *self,
                               const LrgSoleState *state,
                               gdouble             water);

/**
 * lrg_footwear_get_friction:
 * @self: an #LrgFootwear
 * @rubber: friction of plain rubber on that floor, as wet as lrg_footwear_get_film() says
 * @ice: whether it is ice, which points go into
 *
 * Returns: the friction of this sole on it: force along by force across
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_footwear_get_friction (LrgFootwear *self,
                                   gdouble      rubber,
                                   gboolean     ice);

/**
 * lrg_footwear_sink:
 * @self: an #LrgFootwear
 * @state: (nullable): what has happened to it
 * @soil: a soil
 * @load: N on it
 *
 * First the lugs go in, then what is between them bears too, by the law of Bekker for each
 * part of the sole.
 *
 * Returns: m that its lowest part goes into flat, deep ground; at most 1
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_footwear_sink (LrgFootwear         *self,
                           const LrgSoleState  *state,
                           const LrgGroundSoil *soil,
                           gdouble              load);

/**
 * lrg_footwear_get_hold:
 * @self: an #LrgFootwear
 * @state: (nullable): what has happened to it
 * @soil: a soil
 * @load: N on it
 * @slip: m that it has slid there
 *
 * What it can push along with before the ground gives way.  A smooth sole slides over the
 * soil; lugs that are in it take the soil between them along, so that it has to break
 * within itself.
 *
 * Returns: N
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_footwear_get_hold (LrgFootwear         *self,
                               const LrgSoleState  *state,
                               const LrgGroundSoil *soil,
                               gdouble              load,
                               gdouble              slip);

G_END_DECLS
