/* lrg-wiper.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgWiper: a motor that swings one to three arms over an LrgGlassPane.
 *
 * docs/modules/automotive/cabin-and-glass.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-glass-pane.h"

G_BEGIN_DECLS

/**
 * LRG_WIPER_ARMS:
 *
 * As many arms a motor can have.
 *
 * Since: 0.48
 */
#define LRG_WIPER_ARMS 3

typedef struct _LrgWiperArm    LrgWiperArm;
typedef struct _LrgWiperSpec   LrgWiperSpec;
typedef struct _LrgWiperOutput LrgWiperOutput;

/**
 * LrgWiperArm:
 * @pivot_x: m to the right of the middle of the pane, as seen from inside: what it turns
 *   about
 * @pivot_y: m up from the lower edge of the pane; less than 0: below it
 * @inner: m from there to the near end of the blade
 * @outer: m to its far end
 * @park: rad that it lies at when it is off: 0 to the right as seen from inside, half of
 *   pi up, pi to the left
 * @sweep: rad that it swings from there; less than 0: to the other side
 *
 * An arm with its blade.
 *
 * Since: 0.48
 */
struct _LrgWiperArm
{
	gdouble pivot_x;
	gdouble pivot_y;
	gdouble inner;
	gdouble outer;
	gdouble park;
	gdouble sweep;
};

/**
 * LrgWiperSpec:
 * @arms: (array fixed-size=3): the arms; all swing at once
 * @n_arms: how many of them there are, 1 to %LRG_WIPER_ARMS
 * @rate: times to and fro in a second at full speed
 * @pause: s that they lie still between two wipes when they wipe now and then
 *
 * What wipers are. Begin with lrg_wiper_spec_init().
 *
 * Since: 0.48
 */
struct _LrgWiperSpec
{
	LrgWiperArm arms[LRG_WIPER_ARMS];
	guint       n_arms;
	gdouble     rate;
	gdouble     pause;
};

/**
 * LrgWiperOutput:
 * @moving: the arms moved in this step
 * @stuck: they should and cannot: frozen on, or under snow
 * @pushed: kg of water and snow that the blades pushed in this step
 * @wipes: how often they went to and fro since they were made
 *
 * What wipers did in a step.
 *
 * Since: 0.48
 */
struct _LrgWiperOutput
{
	gboolean moving;
	gboolean stuck;
	gdouble  pushed;
	guint    wipes;
};

/**
 * lrg_wiper_spec_init:
 * @spec: (out caller-allocates): to fill
 * @pane: what they wipe
 * @opposed: two arms at the sides that swing away from each other, as on many vans; else
 *   two that swing side by side for a driver on the left
 *
 * Wipers that fit a windscreen.
 *
 * Returns: %FALSE when there can be no such pane
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wiper_spec_init (LrgWiperSpec       *spec,
                              const LrgGlassSpec *pane,
                              gboolean            opposed);

/**
 * lrg_wiper_spec_check:
 * @spec: wipers
 * @error: (nullable): return location for a #GError
 *
 * Returns: whether there can be such wipers; else %LRG_GLASS_ERROR_VALUE names the number
 *   that is wrong
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wiper_spec_check (const LrgWiperSpec  *spec,
                               GError             **error);

#define LRG_TYPE_WIPER (lrg_wiper_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWiper, lrg_wiper, LRG, WIPER, GObject)

/**
 * lrg_wiper_new:
 * @spec: what they are
 * @error: (nullable): return location for a #GError
 *
 * Wipers that lie where they park. It is an #LrgSimStateful: its state holds all of its
 * data.
 *
 * Returns: (transfer full) (nullable): wipers, or %NULL with @error set
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgWiper * lrg_wiper_new (const LrgWiperSpec  *spec,
                          GError             **error);

/**
 * lrg_wiper_get_spec:
 * @self: an #LrgWiper
 * @out: (out caller-allocates): what they are
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_wiper_get_spec (LrgWiper     *self,
                         LrgWiperSpec *out);

/**
 * lrg_wiper_step:
 * @self: an #LrgWiper
 * @pane: (nullable): what they wipe; %NULL: they only move
 * @level: 0 off, 1 now and then, 2 and 3 all the time
 * @power: how fast the motor turns: 1 full speed, 0.65 the slow one, 0 no current
 * @seconds: how long, up to 1 s
 * @out: (out caller-allocates) (nullable): what they did
 *
 * Switched off, they still go to where they park, for which the motor needs @power.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_wiper_step (LrgWiper       *self,
                     LrgGlassPane   *pane,
                     guint           level,
                     gdouble         power,
                     gdouble         seconds,
                     LrgWiperOutput *out);

/**
 * lrg_wiper_get_angle:
 * @self: an #LrgWiper
 * @arm: which
 *
 * Returns: rad that it stands at, as @park of #LrgWiperArm
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_wiper_get_angle (LrgWiper *self,
                             guint     arm);

/**
 * lrg_wiper_get_swing:
 * @self: an #LrgWiper
 *
 * Returns: 0 where the arms park, 1 where they turn back
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_wiper_get_swing (LrgWiper *self);

/**
 * lrg_wiper_is_parked:
 * @self: an #LrgWiper
 *
 * Returns: whether they lie where they park
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wiper_is_parked (LrgWiper *self);

/**
 * lrg_wiper_set_wear:
 * @self: an #LrgWiper
 * @wear: 0 new blades; 1: torn, they leave streaks
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_wiper_set_wear (LrgWiper *self,
                         gdouble   wear);

/**
 * lrg_wiper_get_wear:
 * @self: an #LrgWiper
 *
 * Returns: 0 to 1
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_wiper_get_wear (LrgWiper *self);

G_END_DECLS
