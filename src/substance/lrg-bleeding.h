/* lrg-bleeding.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgBleeding: the blood of one person: how much there is, how hard the heart drives
 * it, and what comes out of each wound.  Numbers and signals only: health, fainting and
 * medicine belong to the game.  For games; no medical use.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-anatomy.h"
#include "lrg-wound-settings.h"

G_BEGIN_DECLS

typedef struct _LrgBleedingFlow LrgBleedingFlow;

/**
 * LrgBleedingFlow:
 * @rate: m3/s that leave the vessels now
 * @arterial: of these, out of arteries: they come in pulses
 * @inside: m3 that went under the skin or into chest and belly in the last step
 * @front: m3 that came out where the bullet went in, in the last step
 * @back: m3 that came out where it left, in the last step
 * @lost: m3 this wound has lost in all
 * @kept: m3 of these that are still under the skin or in chest and belly
 * @age: s since it was made
 * @clot: how far small vessels are shut, 0 to 1
 *
 * What one wound does.
 *
 * Since: 0.38
 */
struct _LrgBleedingFlow
{
	gdouble rate;
	gdouble arterial;
	gdouble inside;
	gdouble front;
	gdouble back;
	gdouble lost;
	gdouble kept;
	gdouble age;
	gdouble clot;
};

#define LRG_TYPE_BLEEDING (lrg_bleeding_get_type ())

/**
 * LrgBleeding:
 *
 * Signals: `stage` (a guint, 1 to 4) when the loss comes to another of the four stages
 * trauma courses teach, `stopped` (a guint: the wound) when one does not bleed any more.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBleeding, lrg_bleeding, LRG, BLEEDING, GObject)

/**
 * lrg_bleeding_new:
 * @mass: of the person, kg; 7 % of it are blood
 *
 * Returns: (transfer full): somebody well
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgBleeding * lrg_bleeding_new (gdouble mass);

/**
 * lrg_bleeding_set_settings:
 * @self: an #LrgBleeding
 * @settings: (nullable): constants of the laws
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_bleeding_set_settings (LrgBleeding      *self,
                                LrgWoundSettings *settings);

/**
 * lrg_bleeding_add_wound:
 * @self: an #LrgBleeding
 * @track: the way of a bullet
 *
 * Returns: the number of the wound, -1 when there is nothing to bleed
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gint lrg_bleeding_add_wound (LrgBleeding         *self,
                             const LrgWoundTrack *track);

/**
 * lrg_bleeding_get_n_wounds:
 * @self: an #LrgBleeding
 *
 * Returns: how many there are, with those that stopped
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_bleeding_get_n_wounds (LrgBleeding *self);

/**
 * lrg_bleeding_get_track:
 * @self: an #LrgBleeding
 * @wound: a number
 *
 * Returns: (transfer none) (nullable): how the wound was made
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const LrgWoundTrack * lrg_bleeding_get_track (LrgBleeding *self,
                                              guint        wound);

/**
 * lrg_bleeding_get_flow:
 * @self: an #LrgBleeding
 * @wound: a number
 * @flow: (out caller-allocates): what it does
 *
 * Returns: %FALSE when there is no such wound
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_bleeding_get_flow (LrgBleeding     *self,
                                guint            wound,
                                LrgBleedingFlow *flow);

/**
 * lrg_bleeding_press:
 * @self: an #LrgBleeding
 * @wound: a number
 * @pressure: Pa from outside: a hand some 10000 to 20000, a tourniquet 30000; 0 to let go
 *
 * Holds against the blood.  It clots under it as it does otherwise.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_bleeding_press (LrgBleeding *self,
                         guint        wound,
                         gdouble      pressure);

/**
 * lrg_bleeding_dress:
 * @self: an #LrgBleeding
 * @wound: a number
 * @share: of the flow that a dressing stops, 0 to 1
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_bleeding_dress (LrgBleeding *self,
                         guint        wound,
                         gdouble      share);

/**
 * lrg_bleeding_advance:
 * @self: an #LrgBleeding
 * @dt: s, a frame or an hour
 *
 * Lets the time pass.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_bleeding_advance (LrgBleeding *self,
                           gdouble      dt);

/**
 * lrg_bleeding_give:
 * @self: an #LrgBleeding
 * @volume: m3 of blood that comes back, a transfusion
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_bleeding_give (LrgBleeding *self,
                        gdouble      volume);

/**
 * lrg_bleeding_get_volume:
 * @self: an #LrgBleeding
 *
 * Returns: m3 of blood in the vessels
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_bleeding_get_volume (LrgBleeding *self);

/**
 * lrg_bleeding_get_loss:
 * @self: an #LrgBleeding
 *
 * Returns: the share of the blood that is gone, 0 to 1
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_bleeding_get_loss (LrgBleeding *self);

/**
 * lrg_bleeding_get_pressure:
 * @self: an #LrgBleeding
 * @mean: whether over a beat; otherwise as it is now
 *
 * Returns: Pa in large arteries
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_bleeding_get_pressure (LrgBleeding *self,
                                   gboolean     mean);

/**
 * lrg_bleeding_set_beating:
 * @self: an #LrgBleeding
 * @beating: %FALSE when the heart stands still or only quivers
 *
 * Without a beat there is no pressure, and blood only seeps. It is not in a saved state:
 * whoever stops the heart says so again after loading, as an #LrgShockComponent does.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_bleeding_set_beating (LrgBleeding *self,
                               gboolean     beating);

/**
 * lrg_bleeding_get_heart_rate:
 * @self: an #LrgBleeding
 *
 * Returns: beats a minute, 0 when it stands still
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_bleeding_get_heart_rate (LrgBleeding *self);

/**
 * lrg_bleeding_get_stage:
 * @self: an #LrgBleeding
 *
 * Returns: 1 up to 15 % lost, 2 up to 30, 3 up to 40, 4 above
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_bleeding_get_stage (LrgBleeding *self);

/**
 * lrg_bleeding_get_strength:
 * @self: an #LrgBleeding
 *
 * What is left of somebody's strength: all of it up to a loss of 40 %, where trauma
 * courses begin the fourth stage, in which people are lethargic and then faint; none
 * from 50 % on.
 *
 * Returns: 1 to 0
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_bleeding_get_strength (LrgBleeding *self);

/**
 * lrg_bleeding_save:
 * @self: an #LrgBleeding
 *
 * Returns: (transfer full): the wounds and the blood, for a save or another player
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_bleeding_save (LrgBleeding *self);

/**
 * lrg_bleeding_load:
 * @self: an #LrgBleeding
 * @bytes: from lrg_bleeding_save()
 * @error: (nullable): return location for a #GError
 *
 * Returns: %FALSE when it makes no sense; nothing has changed then
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_bleeding_load (LrgBleeding  *self,
                            GBytes       *bytes,
                            GError      **error);

G_END_DECLS
