/* lrg-car-glass.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCarGlass: the panes of a car with their wipers and washer.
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
#include "lrg-wiper.h"

G_BEGIN_DECLS

/**
 * LrgCarPane:
 * @LRG_CAR_PANE_WINDSCREEN: before the driver, with vents, wipers and washer
 * @LRG_CAR_PANE_REAR: behind, with heated wires
 * @LRG_CAR_PANE_LEFT: all windows on the left as one
 * @LRG_CAR_PANE_RIGHT: all windows on the right as one
 * @LRG_CAR_PANE_LAST: how many there are
 *
 * The panes of a car.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_CAR_PANE_WINDSCREEN,
	LRG_CAR_PANE_REAR,
	LRG_CAR_PANE_LEFT,
	LRG_CAR_PANE_RIGHT,
	LRG_CAR_PANE_LAST
} LrgCarPane;

#define LRG_TYPE_CAR_PANE (lrg_car_pane_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_car_pane_get_type (void) G_GNUC_CONST;

typedef struct _LrgCarGlassSpec   LrgCarGlassSpec;
typedef struct _LrgCarGlassInput  LrgCarGlassInput;
typedef struct _LrgCarGlassOutput LrgCarGlassOutput;

/**
 * LrgCarGlassSpec:
 * @panes: (array fixed-size=4): what each #LrgCarPane is
 * @has: (array fixed-size=4): whether there is one; a van has no rear window
 * @wipers: those of the windscreen; none with 0 arms
 * @tank: l of water for the washer
 * @washer: l/s that its pump gives
 * @antifreeze: share of alcohol in that, 0 to 1: 0.3 is good to -20 °C
 * @wire_watts: W of the wires in the rear window at full voltage
 *
 * What the glass of a car is. Begin with lrg_car_glass_spec_init().
 *
 * Since: 0.48
 */
struct _LrgCarGlassSpec
{
	LrgGlassSpec panes[LRG_CAR_PANE_LAST];
	gboolean     has[LRG_CAR_PANE_LAST];
	LrgWiperSpec wipers;
	gdouble      tank;
	gdouble      washer;
	gdouble      antifreeze;
	gdouble      wire_watts;
};

/**
 * LrgCarGlassInput:
 * @air: what all panes meet; @wind, @drive, @vent_flow and @wire_watts of it are not used
 * @speed: m/s ahead of the car
 * @wind: m/s of the wind over the road
 * @screen_flow: kg/s of the air of the vents that blow on the windscreen
 * @rear_heater: 0 to 1: how well the wires in the rear window work
 * @wipers: 0 off, 1 now and then, 2 slow, 3 fast
 * @wiper_power: 0 to 1: how fast their motor turns
 * @washer: 0 to 1: how fast the pump of the washer turns
 *
 * What the glass of a car meets in a step. Begin with lrg_car_glass_input_init().
 *
 * Since: 0.48
 */
struct _LrgCarGlassInput
{
	LrgGlassInput air;
	gdouble       speed;
	gdouble       wind;
	gdouble       screen_flow;
	gdouble       rear_heater;
	guint         wipers;
	gdouble       wiper_power;
	gdouble       washer;
};

/**
 * LrgCarGlassOutput:
 * @joules: J that all panes took from the air of the cabin in this step
 * @vapour: kg of water that they took from it; less than 0: gave
 * @clearness: 0 to 1 of what the driver sees through the windscreen
 * @wiper: what the wipers did
 * @washed: l that the washer gave in this step
 *
 * What the glass of a car did in a step.
 *
 * Since: 0.48
 */
struct _LrgCarGlassOutput
{
	gdouble        joules;
	gdouble        vapour;
	gdouble        clearness;
	LrgWiperOutput wiper;
	gdouble        washed;
};

/**
 * lrg_car_glass_spec_init:
 * @spec: (out caller-allocates): to fill
 * @width: m of the windscreen at its lower edge: 1.4 of a compact car, 2.2 of a truck
 *
 * Returns: %FALSE when no car is so wide
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_car_glass_spec_init (LrgCarGlassSpec *spec,
                                  gdouble          width);

/**
 * lrg_car_glass_spec_check:
 * @spec: glass
 * @error: (nullable): return location for a #GError
 *
 * Returns: whether there can be such glass; else %LRG_GLASS_ERROR_VALUE names the number
 *   that is wrong
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_car_glass_spec_check (const LrgCarGlassSpec  *spec,
                                   GError                **error);

/**
 * lrg_car_glass_input_init:
 * @input: (out caller-allocates): to fill
 *
 * lrg_glass_input_init() for a car that stands with all switched off.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_glass_input_init (LrgCarGlassInput *input);

#define LRG_TYPE_CAR_GLASS (lrg_car_glass_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCarGlass, lrg_car_glass, LRG, CAR_GLASS, GObject)

/**
 * lrg_car_glass_new:
 * @spec: what it is
 * @temperature: K of the glass
 * @error: (nullable): return location for a #GError
 *
 * Clean panes and a full tank. It is an #LrgSimStateful: its state holds all of its data.
 *
 * Returns: (transfer full) (nullable): glass, or %NULL with @error set
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgCarGlass * lrg_car_glass_new (const LrgCarGlassSpec  *spec,
                                 gdouble                 temperature,
                                 GError                **error);

/**
 * lrg_car_glass_step:
 * @self: an #LrgCarGlass
 * @input: what it meets
 * @seconds: how long, up to 1 s
 * @out: (out caller-allocates) (nullable): what it did
 *
 * While the washer works and for three wipes after that, the wipers wipe, whatever they
 * are switched to.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_glass_step (LrgCarGlass            *self,
                         const LrgCarGlassInput *input,
                         gdouble                 seconds,
                         LrgCarGlassOutput      *out);

/**
 * lrg_car_glass_get_pane:
 * @self: an #LrgCarGlass
 * @pane: which
 *
 * Returns: (transfer none) (nullable): the pane, or %NULL when it has none there
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgGlassPane * lrg_car_glass_get_pane (LrgCarGlass *self,
                                       LrgCarPane   pane);

/**
 * lrg_car_glass_get_wiper:
 * @self: an #LrgCarGlass
 *
 * Returns: (transfer none) (nullable): the wipers, or %NULL when it has none
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgWiper * lrg_car_glass_get_wiper (LrgCarGlass *self);

/**
 * lrg_car_glass_get_washer:
 * @self: an #LrgCarGlass
 *
 * Returns: l that are left in the tank of the washer
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_car_glass_get_washer (LrgCarGlass *self);

/**
 * lrg_car_glass_fill_washer:
 * @self: an #LrgCarGlass
 * @litres: l poured in; more than fits runs over
 * @antifreeze: share of alcohol in what is poured in, 0 to 1
 *
 * Returns: l that went in
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_car_glass_fill_washer (LrgCarGlass *self,
                                   gdouble      litres,
                                   gdouble      antifreeze);

/**
 * lrg_car_glass_get_antifreeze:
 * @self: an #LrgCarGlass
 *
 * Returns: share of alcohol in the tank of the washer
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_car_glass_get_antifreeze (LrgCarGlass *self);

/**
 * lrg_car_glass_read:
 * @self: an #LrgCarGlass
 * @out: (out caller-allocates): how it is now; nothing taken and nothing moved
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_glass_read (LrgCarGlass       *self,
                         LrgCarGlassOutput *out);

/**
 * lrg_car_glass_is_wiping:
 * @self: an #LrgCarGlass
 *
 * Returns: whether the motor of the wipers wants current though they may be switched off:
 *   they are on their way to where they park, or wipe after the washer
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_car_glass_is_wiping (LrgCarGlass *self);

G_END_DECLS
