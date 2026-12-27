/* lrg-shock.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgShock: what current does to somebody: the body as a resistance, muscles that do not
 * let go, breath, the heart.  Numbers of IEC 60479-1; for games, not for safety.
 *
 * docs/modules/electric/water-and-shock.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

typedef struct _LrgShock LrgShock;

/**
 * LrgShockPath:
 * @LRG_SHOCK_PATH_LEFT_HAND_TO_FEET: the one the curves are for
 * @LRG_SHOCK_PATH_RIGHT_HAND_TO_FEET: the heart gets 0.8 of that
 * @LRG_SHOCK_PATH_HANDS_TO_FEET: both hands
 * @LRG_SHOCK_PATH_HAND_TO_HAND: 0.4
 * @LRG_SHOCK_PATH_CHEST_TO_LEFT_HAND: 1.5, the worst
 * @LRG_SHOCK_PATH_CHEST_TO_RIGHT_HAND: 1.3
 * @LRG_SHOCK_PATH_BACK_TO_LEFT_HAND: 0.7
 * @LRG_SHOCK_PATH_BACK_TO_RIGHT_HAND: 0.3
 * @LRG_SHOCK_PATH_SEAT_TO_HAND: 0.7
 * @LRG_SHOCK_PATH_FOOT_TO_FOOT: 0.04: somebody who walks over live ground
 *
 * The way current takes through a body.
 *
 * Since: 0.42
 */
typedef enum
{
	LRG_SHOCK_PATH_LEFT_HAND_TO_FEET,
	LRG_SHOCK_PATH_RIGHT_HAND_TO_FEET,
	LRG_SHOCK_PATH_HANDS_TO_FEET,
	LRG_SHOCK_PATH_HAND_TO_HAND,
	LRG_SHOCK_PATH_CHEST_TO_LEFT_HAND,
	LRG_SHOCK_PATH_CHEST_TO_RIGHT_HAND,
	LRG_SHOCK_PATH_BACK_TO_LEFT_HAND,
	LRG_SHOCK_PATH_BACK_TO_RIGHT_HAND,
	LRG_SHOCK_PATH_SEAT_TO_HAND,
	LRG_SHOCK_PATH_FOOT_TO_FOOT
} LrgShockPath;

#define LRG_TYPE_SHOCK_PATH (lrg_shock_path_get_type ())
LRG_AVAILABLE_IN_ALL
GType lrg_shock_path_get_type (void) G_GNUC_CONST;

/**
 * LrgShock:
 * @amps: through the body now
 * @seconds: for how long, since it began or became twice as strong
 * @square: the heart's share of it squared, times seconds, since then
 * @pause: seconds without current
 * @zone: 1 not felt, 2 felt, 3 cramps, 4 the heart may fibrillate; 0 without current
 * @worst: the highest zone so far
 * @held: whether the hand cannot open
 * @breathless: seconds without breath
 * @fibrillating: whether the heart only quivers; it does not stop to by itself
 * @lost: seconds since then
 * @joules: of heat in the body, of all shocks
 *
 * What current has done to one body. All of it is data: it may be copied and saved.
 *
 * Since: 0.42
 */
struct _LrgShock
{
	gdouble  amps;
	gdouble  seconds;
	gdouble  square;
	gdouble  pause;
	guint    zone;
	guint    worst;
	gboolean held;
	gdouble  breathless;
	gboolean fibrillating;
	gdouble  lost;
	gdouble  joules;
};

#define LRG_TYPE_SHOCK (lrg_shock_get_type ())
LRG_AVAILABLE_IN_ALL
GType lrg_shock_get_type (void) G_GNUC_CONST;

/**
 * lrg_shock_new:
 *
 * Returns: (transfer full): somebody unhurt
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgShock * lrg_shock_new (void);

/**
 * lrg_shock_copy:
 * @self: (nullable): an #LrgShock
 *
 * Returns: (transfer full) (nullable): a copy
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgShock * lrg_shock_copy (const LrgShock *self);

/**
 * lrg_shock_free:
 * @self: (nullable) (transfer full): an #LrgShock
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_shock_free (LrgShock *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgShock, lrg_shock_free)

/**
 * lrg_shock_get_body_ohms:
 * @volts: across the body
 * @wetness: of the skin, 0 dry to 1 wet with something that conducts
 * @share: of people who have less than this, 0.05 to 0.95; 0.5 is the middle one
 *
 * From hand to hand or hand to foot. Skin gives way as the volts rise.
 *
 * Returns: ohms
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_shock_get_body_ohms (gdouble volts,
                                 gdouble wetness,
                                 gdouble share);

/**
 * lrg_shock_path_get_factor:
 * @path: a way through the body
 *
 * Returns: how dangerous it is to the heart, 1 for left hand to feet
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_shock_path_get_factor (LrgShockPath path);

/**
 * lrg_shock_get_zone:
 * @amps: from the left hand to the feet, 50 or 60 Hz
 * @seconds: for how long
 *
 * Returns: the zone, 1 to 4
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
guint lrg_shock_get_zone (gdouble amps,
                          gdouble seconds);

/**
 * lrg_shock_get_chance:
 * @amps: from the left hand to the feet, 50 or 60 Hz
 * @seconds: for how long
 *
 * Returns: how likely the heart fibrillates, 0 to 1
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_shock_get_chance (gdouble amps,
                              gdouble seconds);

/**
 * lrg_shock_step:
 * @self: an #LrgShock
 * @amps: through the body
 * @volts: across it, for the heat
 * @path: the way it takes
 * @resilience: the heart gives in when that is likelier than this: 0.5 for the middle
 *   one of all people
 * @step: seconds
 *
 * Lets time pass. There is no chance in it: the same person falls the same way.
 *
 * Returns: whether the heart began to fibrillate in this step
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_shock_step (LrgShock     *self,
                         gdouble       amps,
                         gdouble       volts,
                         LrgShockPath  path,
                         gdouble       resilience,
                         gdouble       step);

/**
 * lrg_shock_is_awake:
 * @self: an #LrgShock
 *
 * Returns: %FALSE from 10 s without a heartbeat or a minute without breath on
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_shock_is_awake (const LrgShock *self);

/**
 * lrg_shock_revive:
 * @self: an #LrgShock
 *
 * A defibrillator: the heart beats again and breath comes back.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_shock_revive (LrgShock *self);

G_END_DECLS
