/* lrg-glass-pane.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGlassPane: a pane of a car or a house and what is on it: fog and frost inside; rain,
 * frost, ice, snow and dirt outside.
 *
 * docs/modules/automotive/cabin-and-glass.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_GLASS_CELLS:
 *
 * As many cells a pane can have along each of its sides.
 *
 * Since: 0.48
 */
#define LRG_GLASS_CELLS 96

/**
 * LrgGlassError:
 * @LRG_GLASS_ERROR_VALUE: a number of it cannot be
 * @LRG_GLASS_ERROR_STATE: a saved state is damaged or of another version
 *
 * What can go wrong with an #LrgGlassPane, an #LrgWiper or an #LrgCarGlass.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_GLASS_ERROR_VALUE,
	LRG_GLASS_ERROR_STATE
} LrgGlassError;

/**
 * LRG_GLASS_ERROR:
 *
 * The domain of #LrgGlassError.
 *
 * Since: 0.48
 */
#define LRG_GLASS_ERROR (lrg_glass_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_glass_error_quark (void);

/**
 * LrgGlassLayer:
 * @LRG_GLASS_LAYER_FOG: water inside: fog of tiny drops
 * @LRG_GLASS_LAYER_FROST_INSIDE: fog that froze
 * @LRG_GLASS_LAYER_WATER: rain, dew and melted ice outside
 * @LRG_GLASS_LAYER_FROST: hoar frost outside
 * @LRG_GLASS_LAYER_ICE: water that froze outside
 * @LRG_GLASS_LAYER_SNOW: snow
 * @LRG_GLASS_LAYER_DIRT: dust and dried mud outside
 * @LRG_GLASS_LAYER_ANTIFREEZE: alcohol of the washer in the water outside
 * @LRG_GLASS_LAYER_LAST: how many there are
 *
 * What can be on a pane, each in kg/m2.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_GLASS_LAYER_FOG,
	LRG_GLASS_LAYER_FROST_INSIDE,
	LRG_GLASS_LAYER_WATER,
	LRG_GLASS_LAYER_FROST,
	LRG_GLASS_LAYER_ICE,
	LRG_GLASS_LAYER_SNOW,
	LRG_GLASS_LAYER_DIRT,
	LRG_GLASS_LAYER_ANTIFREEZE,
	LRG_GLASS_LAYER_LAST
} LrgGlassLayer;

#define LRG_TYPE_GLASS_LAYER (lrg_glass_layer_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_glass_layer_get_type (void) G_GNUC_CONST;

typedef struct _LrgGlassSpec   LrgGlassSpec;
typedef struct _LrgGlassInput  LrgGlassInput;
typedef struct _LrgGlassOutput LrgGlassOutput;

/**
 * LrgGlassSpec:
 * @width: m of its lower edge
 * @height: m along the glass from the lower to the upper edge
 * @top: length of the upper edge, as a share of @width
 * @thickness: m
 * @tilt: rad between it and level ground: 0 lies flat, half of pi stands upright
 * @columns: cells across, 4 to %LRG_GLASS_CELLS
 * @rows: cells upward
 * @vents: how many openings along the lower edge blow warm air on it, 0 to 8
 * @wires: how many heated wires lie across it, one above the other, 0 to 64
 * @view_x: m from the middle to where the driver looks through, to the right as seen
 *   from inside
 * @view_y: m from the lower edge up to there
 * @view_width: m of what is looked through; 0: the whole pane
 * @view_height: m of it
 *
 * What a pane is. Places on it are m to the right of its middle, as seen from inside, and
 * m up from its lower edge. Begin with lrg_glass_spec_init().
 *
 * Since: 0.48
 */
struct _LrgGlassSpec
{
	gdouble width;
	gdouble height;
	gdouble top;
	gdouble thickness;
	gdouble tilt;
	guint   columns;
	guint   rows;
	guint   vents;
	guint   wires;
	gdouble view_x;
	gdouble view_y;
	gdouble view_width;
	gdouble view_height;
};

/**
 * LrgGlassInput:
 * @temperature: K of the air outside
 * @humidity: of it, 0 to 1
 * @pressure: Pa
 * @wind: m/s of the air along the pane
 * @rain: kg/(m2 s) that fall on level ground; below 1 °C it is snow
 * @drive: m/s with which the pane goes against the rain, along its own outward side; less
 *   than 0: away from it
 * @sun: W/m2 on level ground
 * @clouds: 0 to 1 of the sky that they cover
 * @dust: kg/(m2 s) of dirt that sticks to it
 * @inside: K of the air inside
 * @vapour: kg of water in a m3 of that
 * @vent_temperature: K of the air that comes from the vents
 * @vent_vapour: kg of water in a m3 of that
 * @vent_flow: kg/s of it on this pane
 * @wire_watts: W that heat its wires
 *
 * What a pane meets in a step. Begin with lrg_glass_input_init().
 *
 * Since: 0.48
 */
struct _LrgGlassInput
{
	gdouble temperature;
	gdouble humidity;
	gdouble pressure;
	gdouble wind;
	gdouble rain;
	gdouble drive;
	gdouble sun;
	gdouble clouds;
	gdouble dust;
	gdouble inside;
	gdouble vapour;
	gdouble vent_temperature;
	gdouble vent_vapour;
	gdouble vent_flow;
	gdouble wire_watts;
};

/**
 * LrgGlassOutput:
 * @joules: J that it took from the air inside in this step
 * @vapour: kg of water that it took from that; less than 0: gave
 * @dripped: kg that ran down inside in this step
 * @temperature: K, the mean of its cells
 * @clearness: 0 to 1, what the whole pane lets one see
 * @view: 0 to 1, the same of the place where the driver looks through
 *
 * What a pane did in a step.
 *
 * Since: 0.48
 */
struct _LrgGlassOutput
{
	gdouble joules;
	gdouble vapour;
	gdouble dripped;
	gdouble temperature;
	gdouble clearness;
	gdouble view;
};

/**
 * lrg_glass_spec_init:
 * @spec: (out caller-allocates): to fill
 * @width: m across
 * @height: m along the glass
 *
 * A pane of 4 mm that stands upright, with cells of some 3 cm and no vents and wires.
 *
 * Returns: %FALSE when there can be no such pane
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_glass_spec_init (LrgGlassSpec *spec,
                              gdouble       width,
                              gdouble       height);

/**
 * lrg_glass_spec_check:
 * @spec: a pane
 * @error: (nullable): return location for a #GError
 *
 * Returns: whether there can be such a pane; else %LRG_GLASS_ERROR_VALUE names the number
 *   that is wrong
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_glass_spec_check (const LrgGlassSpec  *spec,
                               GError             **error);

/**
 * lrg_glass_input_init:
 * @input: (out caller-allocates): to fill
 *
 * 10 °C and 75 % humidity outside, 20 °C and 40 % inside, no wind, no rain, dark and
 * overcast.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_glass_input_init (LrgGlassInput *input);

#define LRG_TYPE_GLASS_PANE (lrg_glass_pane_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGlassPane, lrg_glass_pane, LRG, GLASS_PANE, GObject)

/**
 * lrg_glass_pane_new:
 * @spec: what it is
 * @temperature: K of the glass
 * @error: (nullable): return location for a #GError
 *
 * A clean pane. It is an #LrgSimStateful: its state holds all of its data.
 *
 * Returns: (transfer full) (nullable): a pane, or %NULL with @error set
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgGlassPane * lrg_glass_pane_new (const LrgGlassSpec  *spec,
                                   gdouble              temperature,
                                   GError             **error);

/**
 * lrg_glass_pane_get_spec:
 * @self: an #LrgGlassPane
 * @out: (out caller-allocates): what it is
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_glass_pane_get_spec (LrgGlassPane *self,
                              LrgGlassSpec *out);

/**
 * lrg_glass_pane_step:
 * @self: an #LrgGlassPane
 * @input: what it meets
 * @seconds: how long, up to 1 s
 * @out: (out caller-allocates) (nullable): what it did
 *
 * Glass changes slowly: it is worked out ten times a second, whatever the steps are, so
 * most steps cost nothing and tell nothing taken. Numbers of @input that cannot be count
 * as the nearest that can.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_glass_pane_step (LrgGlassPane        *self,
                          const LrgGlassInput *input,
                          gdouble              seconds,
                          LrgGlassOutput      *out);

/**
 * lrg_glass_pane_add:
 * @self: an #LrgGlassPane
 * @layer: of what
 * @amount: kg/m2, everywhere; less than 0 takes away
 *
 * 0.005 of fog is a pane one hardly sees through, 0.05 of frost a white one, 5 of snow
 * a night of it.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_glass_pane_add (LrgGlassPane  *self,
                         LrgGlassLayer  layer,
                         gdouble        amount);

/**
 * lrg_glass_pane_spray:
 * @self: an #LrgGlassPane
 * @water: kg
 * @antifreeze: share of alcohol in it, 0 to 1
 * @x: m where it hits, to the right of the middle
 * @y: m up from the lower edge
 * @radius: m that it spreads to
 *
 * Water of a washer or a bucket. Without antifreeze it freezes on cold glass.
 *
 * Returns: kg that stayed on the pane
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_glass_pane_spray (LrgGlassPane *self,
                              gdouble       water,
                              gdouble       antifreeze,
                              gdouble       x,
                              gdouble       y,
                              gdouble       radius);

/**
 * lrg_glass_pane_scrape:
 * @self: an #LrgGlassPane
 * @from_x: m where the scraper is put on
 * @from_y: m
 * @to_x: m to where it is pushed
 * @to_y: m
 * @width: m of its edge
 *
 * One stroke by hand outside: snow and frost go, and nine tenths of the ice.
 *
 * Returns: kg that came off
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_glass_pane_scrape (LrgGlassPane *self,
                               gdouble       from_x,
                               gdouble       from_y,
                               gdouble       to_x,
                               gdouble       to_y,
                               gdouble       width);

/**
 * lrg_glass_pane_wipe:
 * @self: an #LrgGlassPane
 * @pivot_x: m to the right of the middle: what the blade turns about
 * @pivot_y: m up from the lower edge
 * @inner: m from there to the near end of the blade
 * @outer: m to its far end
 * @from: rad that it stands at: 0 to the right as seen from inside, half of pi up
 * @to: rad that it goes to, less than half a turn away
 * @wear: 0 a new blade, 1 one that leaves half of the water, in streaks
 *
 * What a blade sweeps outside is pushed before it and stays where the blade turns back.
 * Frost and ice stay. A blade that goes on from where it was has wiped every place once.
 *
 * Returns: kg that it pushed
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_glass_pane_wipe (LrgGlassPane *self,
                             gdouble       pivot_x,
                             gdouble       pivot_y,
                             gdouble       inner,
                             gdouble       outer,
                             gdouble       from,
                             gdouble       to,
                             gdouble       wear);

/**
 * lrg_glass_pane_get_hold:
 * @self: an #LrgGlassPane
 * @pivot_x: m
 * @pivot_y: m
 * @inner: m
 * @outer: m
 * @angle: rad that the blade stands at
 * @ahead: rad that it is to go; the sign says to which side
 *
 * What is in the way of a blade: snow before it, and ice that it is frozen to.
 *
 * Returns: 0 free; 1 or more: the motor of a wiper cannot
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_glass_pane_get_hold (LrgGlassPane *self,
                                 gdouble       pivot_x,
                                 gdouble       pivot_y,
                                 gdouble       inner,
                                 gdouble       outer,
                                 gdouble       angle,
                                 gdouble       ahead);

/**
 * lrg_glass_pane_get_at:
 * @self: an #LrgGlassPane
 * @layer: of what
 * @x: m to the right of the middle
 * @y: m up from the lower edge
 *
 * Returns: kg/m2 there; 0 beside the pane
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_glass_pane_get_at (LrgGlassPane  *self,
                               LrgGlassLayer  layer,
                               gdouble        x,
                               gdouble        y);

/**
 * lrg_glass_pane_get_temperature_at:
 * @self: an #LrgGlassPane
 * @x: m to the right of the middle
 * @y: m up from the lower edge
 *
 * Returns: K of the glass there; 0 beside the pane
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_glass_pane_get_temperature_at (LrgGlassPane *self,
                                           gdouble       x,
                                           gdouble       y);

/**
 * lrg_glass_pane_get_clearness_at:
 * @self: an #LrgGlassPane
 * @x: m to the right of the middle
 * @y: m up from the lower edge
 *
 * Returns: 0 to 1, how well one sees through there; 1 beside the pane
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_glass_pane_get_clearness_at (LrgGlassPane *self,
                                         gdouble       x,
                                         gdouble       y);

/**
 * lrg_glass_pane_get_total:
 * @self: an #LrgGlassPane
 * @layer: of what
 *
 * Returns: kg of it on the whole pane
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_glass_pane_get_total (LrgGlassPane  *self,
                                  LrgGlassLayer  layer);

/**
 * lrg_glass_pane_get_area:
 * @self: an #LrgGlassPane
 *
 * Returns: m2 of its cells
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_glass_pane_get_area (LrgGlassPane *self);

/**
 * lrg_glass_pane_get_flows:
 * @self: an #LrgGlassPane
 * @gained: (out) (optional): kg of water, ice and snow that came to it so far
 * @lost: (out) (optional): kg that ran, dried, blew or were pushed off it
 *
 * @gained less @lost is what is on it.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_glass_pane_get_flows (LrgGlassPane *self,
                               gdouble      *gained,
                               gdouble      *lost);

/**
 * lrg_glass_pane_read:
 * @self: an #LrgGlassPane
 * @out: (out caller-allocates): how it is now; nothing taken
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_glass_pane_read (LrgGlassPane   *self,
                          LrgGlassOutput *out);

/**
 * lrg_glass_pane_get_revision:
 * @self: an #LrgGlassPane
 *
 * Returns: another number whenever what is on it may have changed, for those who draw it
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
guint lrg_glass_pane_get_revision (LrgGlassPane *self);

/**
 * lrg_glass_pane_clean:
 * @self: an #LrgGlassPane
 *
 * Takes all off, inside and outside. The glass stays as warm as it is.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_glass_pane_clean (LrgGlassPane *self);

G_END_DECLS
