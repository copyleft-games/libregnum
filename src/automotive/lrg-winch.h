/* lrg-winch.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgWinch: a motor, a drum and a brake that wind in an LrgTowLine.
 *
 * docs/modules/automotive/towing.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../physics/lrg-dynamics.h"
#include "lrg-tow-line.h"

G_BEGIN_DECLS

typedef struct _LrgWinchSpec LrgWinchSpec;

/**
 * LrgWinchSpec:
 * @rope: what is on the drum: its length is all of it, and its falls how it is led
 * @thickness: m of the rope, by which it fills the drum
 * @pull: N that it is made for, with the rope on the first layer
 * @speed: m/s without a load, on the first layer
 * @volts: V that @speed and the currents are for; 0: it is turned by oil or by the engine,
 *   keeps its speed up to @pull and stops at a tenth more
 * @amps_idle: A without a load
 * @amps: A at @pull
 * @ohms: of the motor and its cables; it stalls where the current is @volts / @ohms
 * @drum_radius: m from the axis to the middle of the rope on the first layer
 * @drum_width: m between the flanges
 * @rise: m that a layer lies above the one below
 * @holds: N that the brake holds on the first layer; more draws rope off the drum
 * @wraps: turns that stay on the drum, because the end alone would not hold
 * @heat: J that make the motor a kelvin warmer; 0: it never gets too hot
 * @cooling: s in which it gives away most of its warmth
 *
 * A winch.  Begin with lrg_winch_spec_init().
 *
 * Since: 0.49
 */
struct _LrgWinchSpec
{
	LrgTowLineSpec rope;
	gdouble        thickness;
	gdouble        pull;
	gdouble        speed;
	gdouble        volts;
	gdouble        amps_idle;
	gdouble        amps;
	gdouble        ohms;
	gdouble        drum_radius;
	gdouble        drum_width;
	gdouble        rise;
	gdouble        holds;
	gdouble        wraps;
	gdouble        heat;
	gdouble        cooling;
};

/**
 * lrg_winch_spec_init:
 * @spec: (out caller-allocates): to fill
 *
 * An electric winch of 8000 lb (35.6 kN) for 12 V with 30 m of steel rope, as many
 * off-road cars have.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_winch_spec_init (LrgWinchSpec *spec);

/**
 * lrg_winch_spec_scale:
 * @spec: a winch
 * @pull: N that it is to be made for
 *
 * Makes it stronger or weaker: rope, brake, drum and motor go with it, and its speed stays.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_winch_spec_scale (LrgWinchSpec *spec,
                           gdouble       pull);

/**
 * lrg_winch_spec_check:
 * @spec: what it is to be
 * @error: (nullable): return location for a #GError
 *
 * Returns: whether there can be such a winch, and its rope fits on it
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_winch_spec_check (const LrgWinchSpec  *spec,
                               GError             **error);

/**
 * lrg_winch_spec_get_layer:
 * @spec: a winch
 * @out: m of rope that are off the drum
 *
 * Returns: the layer from which it comes, 1 is the lowest
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
guint lrg_winch_spec_get_layer (const LrgWinchSpec *spec,
                                gdouble             out);

/**
 * lrg_winch_spec_get_pull:
 * @spec: a winch
 * @layer: the layer the rope comes from, 1 is the lowest
 *
 * The drum is a lever: the more rope is on it, the less it pulls.
 *
 * Returns: N that it is made for with the rope there
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_winch_spec_get_pull (const LrgWinchSpec *spec,
                                 guint               layer);

/**
 * lrg_winch_spec_get_speed:
 * @spec: a winch
 * @layer: the layer the rope comes from
 * @tension: N in the rope
 * @volts: V at the winch
 * @amps: (out) (optional): A that it takes
 *
 * Returns: m/s that it winds in; 0: it stalls
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_winch_spec_get_speed (const LrgWinchSpec *spec,
                                  guint               layer,
                                  gdouble             tension,
                                  gdouble             volts,
                                  gdouble            *amps);

#define LRG_TYPE_WINCH (lrg_winch_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWinch, lrg_winch, LRG, WINCH, GObject)

/**
 * lrg_winch_new:
 * @spec: what it is
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): a new #LrgWinch, with all its rope on the drum
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgWinch * lrg_winch_new (const LrgWinchSpec  *spec,
                          GError             **error);

/**
 * lrg_winch_get_spec:
 * @self: an #LrgWinch
 * @out: (out caller-allocates): what it is
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_winch_get_spec (LrgWinch     *self,
                         LrgWinchSpec *out);

/**
 * lrg_winch_hook:
 * @self: an #LrgWinch
 * @world: the world of both
 * @body: what the winch is on
 * @place: (array fixed-size=3): m, where the rope leaves it, in the frame of @body
 * @other: what its hook is put on, or %LRG_DYNAMICS_WORLD_BODY
 * @other_place: (array fixed-size=3): m, in the frame of @other, or in the world
 * @error: (nullable): return location for a #GError
 *
 * Draws as much rope off the drum as it takes, and hooks it on.  Not from within a step of
 * the world.
 *
 * Returns: %FALSE when the rope is too short, or an end cannot be
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_winch_hook (LrgWinch          *self,
                         LrgDynamicsWorld  *world,
                         guint              body,
                         const gfloat      *place,
                         guint              other,
                         const gfloat      *other_place,
                         GError           **error);

/**
 * lrg_winch_unhook:
 * @self: an #LrgWinch
 *
 * Takes the hook off and winds the rope up.  Not from within a step of the world.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_winch_unhook (LrgWinch *self);

/**
 * lrg_winch_get_line:
 * @self: an #LrgWinch
 *
 * Returns: (transfer none) (nullable): its rope while that is hooked on
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgTowLine * lrg_winch_get_line (LrgWinch *self);

/**
 * lrg_winch_set_drive:
 * @self: an #LrgWinch
 * @drive: 1: in, -1: out, 0: it stands and its brake holds; between for a winch by oil
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_winch_set_drive (LrgWinch *self,
                          gdouble   drive);

/**
 * lrg_winch_get_drive:
 * @self: an #LrgWinch
 *
 * Returns: what lrg_winch_set_drive() was given
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_winch_get_drive (LrgWinch *self);

/**
 * lrg_winch_set_free:
 * @self: an #LrgWinch
 * @free: the drum is let off its gears, and the rope can be drawn out by hand
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_winch_set_free (LrgWinch *self,
                         gboolean  free);

/**
 * lrg_winch_get_free:
 * @self: an #LrgWinch
 *
 * Returns: whether its drum turns freely
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_winch_get_free (LrgWinch *self);

/**
 * lrg_winch_step:
 * @self: an #LrgWinch
 * @volts: V at the winch: that of the battery under its load; for one without a motor of
 *   its own anything above 0 is on
 * @seconds: until the next one
 *
 * Works out what the drum does.  Call it ahead of each step of the world.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_winch_step (LrgWinch *self,
                     gdouble   volts,
                     gdouble   seconds);

/**
 * lrg_winch_get_amps:
 * @self: an #LrgWinch
 * @back_volts: (out) (optional): V that its motor makes against that: for the battery it is
 *   a source of so many volts behind the ohms of the spec
 *
 * Returns: A that it takes
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_winch_get_amps (LrgWinch *self,
                            gdouble  *back_volts);

/**
 * lrg_winch_get_out:
 * @self: an #LrgWinch
 *
 * Returns: m of rope that are off the drum, without a load
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_winch_get_out (LrgWinch *self);

/**
 * lrg_winch_get_speed:
 * @self: an #LrgWinch
 *
 * Returns: m/s at which it winds in; less than 0: out
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_winch_get_speed (LrgWinch *self);

/**
 * lrg_winch_get_temperature:
 * @self: an #LrgWinch
 *
 * Returns: K of its motor above that of the air
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_winch_get_temperature (LrgWinch *self);

/**
 * lrg_winch_is_stalled:
 * @self: an #LrgWinch
 *
 * Returns: whether it should turn, and the load is too much for it
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_winch_is_stalled (LrgWinch *self);

/**
 * lrg_winch_is_cut_out:
 * @self: an #LrgWinch
 *
 * Returns: whether its motor got too hot, and has to cool first
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_winch_is_cut_out (LrgWinch *self);

G_END_DECLS
