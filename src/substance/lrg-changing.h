/* lrg-changing.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgChanging: a thing that becomes another by an LrgChange: hot outside and cold
 * within, dry at its crust, hard at its edge.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-change.h"
#include "lrg-section.h"
#include "lrg-stuff.h"

G_BEGIN_DECLS

/**
 * LrgChangeAround:
 * @temperature: kelvin of what is round it
 * @film: W/(m2 K) from there to its surface: 5 to 10 in still air, 25 in an oven
 *   with a fan, some 1000 in oil, some 5000 in water
 * @emissivity: of its surface, 0 to 1; 0: it does not radiate
 * @vapour: Pa of water vapour in the air there; below 0: it is wrapped up, and
 *   dries only by boiling
 * @pressure: Pa of the air, 101325
 * @press: Pa somebody presses it with
 * @mixing: W/kg somebody kneads or stirs it with
 *
 * What is round a thing that changes.
 *
 * Since: 0.38
 */
typedef struct
{
	gdouble temperature;
	gdouble film;
	gdouble emissivity;
	gdouble vapour;
	gdouble pressure;
	gdouble press;
	gdouble mixing;
} LrgChangeAround;

LRG_AVAILABLE_IN_ALL
GType lrg_change_around_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CHANGE_AROUND (lrg_change_around_get_type ())

/**
 * lrg_change_around_init:
 * @self: (out caller-allocates): an #LrgChangeAround
 *
 * Still air of 293.15 K, half full of vapour.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_change_around_init (LrgChangeAround *self);

/**
 * lrg_change_around_copy:
 * @self: an #LrgChangeAround
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgChangeAround * lrg_change_around_copy (const LrgChangeAround *self);

/**
 * lrg_change_around_free:
 * @self: (nullable): an #LrgChangeAround
 *
 * Frees a copy.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_change_around_free (LrgChangeAround *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgChangeAround, lrg_change_around_free)

/**
 * LrgChangingShape:
 * @LRG_CHANGING_PLATE: a plate, heated from both faces
 * @LRG_CHANGING_LAYER: a layer on something that lets no heat through
 * @LRG_CHANGING_BAR: a round bar
 * @LRG_CHANGING_BALL: a ball, or a loaf
 *
 * What something that changes is like.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_CHANGING_PLATE,
	LRG_CHANGING_LAYER,
	LRG_CHANGING_BAR,
	LRG_CHANGING_BALL
} LrgChangingShape;

LRG_AVAILABLE_IN_ALL
GType lrg_changing_shape_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CHANGING_SHAPE (lrg_changing_shape_get_type ())

#define LRG_TYPE_CHANGING (lrg_changing_get_type ())

/**
 * LrgChanging:
 *
 * Cut into cells from its surface to its middle, each with a temperature, water
 * and shares of phases.  Heat goes through it, water moves and dries, steps take
 * and give heat, water and gas.  Mass and heat are kept: what is not in it any
 * more is in lrg_changing_get_given().
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgChanging, lrg_changing, LRG, CHANGING, GObject)

/**
 * lrg_changing_new:
 * @change: the rule
 * @shape: what it is like
 * @size: m of its thickness or diameter
 * @cells: from surface to middle, 1 to 64; 1 for what is the same all through
 *
 * Returns: (transfer full): a thing in the phase the rule starts with, at 293.15 K
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgChanging * lrg_changing_new (LrgChange        *change,
                                LrgChangingShape  shape,
                                gdouble           size,
                                guint             cells);

/**
 * lrg_changing_get_change:
 * @self: an #LrgChanging
 *
 * Returns: (transfer none): the rule
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgChange * lrg_changing_get_change (LrgChanging *self);

/**
 * lrg_changing_set_temperature:
 * @self: an #LrgChanging
 * @temperature: kelvin
 *
 * Makes all of it as warm as that, without asking where the heat is from.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_changing_set_temperature (LrgChanging *self,
                                   gdouble      temperature);

/**
 * lrg_changing_set_water:
 * @self: an #LrgChanging
 * @water: kg by kg of the dry thing
 *
 * Makes all of it as wet as that.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_changing_set_water (LrgChanging *self,
                             gdouble      water);

/**
 * lrg_changing_set_below:
 * @self: an #LrgChanging of a layer
 * @below: (nullable): what its lower side is on; %NULL: nothing that warms or cools it
 *
 * A layer has two sides: a loaf has the hot air of the oven above and the stone below.
 * Of @below only temperature, film and emissivity count: it does not dry downwards.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_changing_set_below (LrgChanging           *self,
                             const LrgChangeAround *below);

/**
 * lrg_changing_get_swell:
 * @self: an #LrgChanging
 * @depth: 0 at the surface, 1 in the middle; below 0: the mean of all
 *
 * How far it has risen.  Only a change that says `gas-share` rises.
 *
 * Returns: its volume by what it was at first
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_changing_get_swell (LrgChanging *self,
                                gdouble      depth);

/**
 * lrg_changing_get_ice:
 * @self: an #LrgChanging
 * @depth: 0 at the surface, 1 in the middle; below 0: the mean of all
 *
 * Returns: kg of its water that are frozen, by kg of the dry thing
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_changing_get_ice (LrgChanging *self,
                              gdouble      depth);

/**
 * lrg_changing_get_depth_of:
 * @self: an #LrgChanging
 * @phase: a phase, such as "crust"
 * @share: how much of it a place must have, 0.5 for most of it
 *
 * Returns: m from the surface inwards that are of @phase
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_changing_get_depth_of (LrgChanging *self,
                                   const gchar *phase,
                                   gdouble      share);

/**
 * lrg_changing_step:
 * @self: an #LrgChanging
 * @around: what is round it
 * @seconds: any time; it is cut up as finely as it takes
 *
 * Lets time pass.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_changing_step (LrgChanging           *self,
                        const LrgChangeAround *around,
                        gdouble                seconds);

/**
 * lrg_changing_get_temperature:
 * @self: an #LrgChanging
 * @depth: 0 at its surface to 1 in its middle; below 0: the mean
 *
 * Returns: kelvin
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_changing_get_temperature (LrgChanging *self,
                                      gdouble      depth);

/**
 * lrg_changing_get_water:
 * @self: an #LrgChanging
 * @depth: 0 at its surface to 1 in its middle; below 0: the mean
 *
 * Returns: kg by kg of the dry thing it was at first
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_changing_get_water (LrgChanging *self,
                                gdouble      depth);

/**
 * lrg_changing_get_ripeness:
 * @self: an #LrgChanging
 * @depth: 0 at its surface to 1 in its middle; below 0: the mean
 *
 * Returns: the number the rule's own law lets grow, such as that of tempering
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_changing_get_ripeness (LrgChanging *self,
                                   gdouble      depth);

/**
 * lrg_changing_get_share:
 * @self: an #LrgChanging
 * @phase: the name of a phase
 * @depth: 0 at its surface to 1 in its middle; below 0: of all of it
 *
 * Returns: how much of what is there it is, by mass
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_changing_get_share (LrgChanging *self,
                                const gchar *phase,
                                gdouble      depth);

/**
 * lrg_changing_get_name:
 * @self: an #LrgChanging
 * @depth: 0 at its surface to 1 in its middle; below 0: of all of it
 *
 * Returns: (transfer none): the material most of it is: what the largest phase
 *   `becomes`, or its own name
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_changing_get_name (LrgChanging *self,
                                     gdouble      depth);

/**
 * lrg_changing_get_flaw:
 * @self: an #LrgChanging
 * @name: the name of a flaw
 *
 * Returns: how much of it has that flaw, 0 to 1 by volume
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_changing_get_flaw (LrgChanging *self,
                               const gchar *name);

/**
 * lrg_changing_get_stress:
 * @self: an #LrgChanging
 * @depth: 0 at its surface to 1 in its middle
 *
 * Returns: Pa it is pulled with there by the rest of it; below 0: pressed
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_changing_get_stress (LrgChanging *self,
                                 gdouble      depth);

/**
 * lrg_changing_get_mass:
 * @self: an #LrgChanging
 *
 * Returns: kg that are left of each kg it was, dry, water counted
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_changing_get_mass (LrgChanging *self);

/**
 * lrg_changing_get_given:
 * @self: an #LrgChanging
 * @out_vapour: (out) (optional): kg of water that dried or boiled away
 * @out_gas: (out) (optional): kg of other gas
 * @out_heat: (out) (optional): J that came in from round it, and by kneading,
 *   less what vapour has taken along above its heat of boiling
 * @out_steps: (out) (optional): J that its steps have taken; below 0: given
 *
 * All since it was made, for each kg it was, dry.  What dries takes its heat along.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_changing_get_given (LrgChanging *self,
                             gdouble     *out_vapour,
                             gdouble     *out_gas,
                             gdouble     *out_heat,
                             gdouble     *out_steps);

/**
 * lrg_changing_get_heat:
 * @self: an #LrgChanging
 *
 * Returns: J in each kg it was, above 0 K, by the present heat capacity
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_changing_get_heat (LrgChanging *self);

/**
 * lrg_changing_ask:
 * @self: an #LrgChanging
 * @property: a name
 * @depth: 0 at its surface to 1 in its middle; below 0: the mean of all
 *
 * A number of what it is now: the mean of its phases by mass.  Of `toughness` and
 * `strain-at-break` it is the mean of their inverses: the brittle one decides.
 *
 * Returns: the number, NaN when no phase knows it
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_changing_ask (LrgChanging *self,
                          const gchar *property,
                          gdouble      depth);

/**
 * lrg_changing_get_stuff:
 * @self: an #LrgChanging
 * @depth: 0 at its surface to 1 in its middle; below 0: the mean of all
 *
 * Returns: (transfer full): it as a material, for joints and layers; it follows what
 *   becomes of @self
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgStuff * lrg_changing_get_stuff (LrgChanging *self,
                                   gdouble      depth);

/**
 * lrg_changing_make_section:
 * @self: an #LrgChanging that is a plate or layer
 * @width: m
 *
 * Returns: (transfer full): a strip of it to be bent, hard where it is hard and with
 *   the cracks it has
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSection * lrg_changing_make_section (LrgChanging *self,
                                        gdouble      width);

/**
 * lrg_changing_get_color:
 * @self: an #LrgChanging
 * @depth: 0 at its surface to 1 in its middle
 * @out_color: (out caller-allocates) (array fixed-size=3): linear red, green, blue
 *
 * How it looks, without what glows (lrg_liquid_get_glow()): the colours of its
 * phases, and at the surface the tint its hottest moment has left.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_changing_get_color (LrgChanging *self,
                             gdouble      depth,
                             gdouble     *out_color);

/**
 * lrg_changing_polish:
 * @self: an #LrgChanging
 *
 * Rubs the tint off.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_changing_polish (LrgChanging *self);

/**
 * lrg_changing_save_state:
 * @self: an #LrgChanging
 * @buffer: a buffer
 *
 * Writes all of its cells.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_changing_save_state (LrgChanging    *self,
                              LrgStateBuffer *buffer);

/**
 * lrg_changing_load_state:
 * @self: an #LrgChanging of the same rule with as many cells
 * @buffer: a buffer
 * @error: return location for an error
 *
 * Reads what lrg_changing_save_state() has written.
 *
 * Returns: %FALSE when it does not fit; nothing is changed then
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_changing_load_state (LrgChanging     *self,
                                  LrgStateBuffer  *buffer,
                                  GError         **error);

G_END_DECLS
