/* lrg-substance.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSubstance: what a thing is made of, read from a small text file.  Numbers
 * that are not in the file come from the material it is based on, from a rule or
 * from its class, and each says which.  What a thing has been through (wet, hot,
 * worn) is not kept here: it is what a number is asked for with.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../liquid/lrg-liquid.h"
#include "lrg-substance-property.h"

G_BEGIN_DECLS

typedef struct _LrgSubstanceLibrary LrgSubstanceLibrary;

/**
 * LRG_SUBSTANCE_USUAL_TEMPERATURE:
 *
 * Kelvin at which a material is asked when no temperature is given: 20 C.
 *
 * Since: 0.36
 */
#define LRG_SUBSTANCE_USUAL_TEMPERATURE (293.15)

/**
 * LRG_SUBSTANCE_USUAL_RATE:
 *
 * Strain by second at which a material is asked when no rate is given: that of a
 * slow test in a machine.
 *
 * Since: 0.36
 */
#define LRG_SUBSTANCE_USUAL_RATE (1e-3)

/**
 * LrgSubstanceOrigin:
 * @LRG_SUBSTANCE_ORIGIN_UNKNOWN: nobody knows: the number is %NAN
 * @LRG_SUBSTANCE_ORIGIN_GIVEN: written in its own file
 * @LRG_SUBSTANCE_ORIGIN_TAKEN_OVER: written in the file of what it is based on
 * @LRG_SUBSTANCE_ORIGIN_WORKED_OUT: follows from others by a rule
 * @LRG_SUBSTANCE_ORIGIN_GUESSED: what is usual in its class, or for anything
 *
 * Where a value comes from.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_SUBSTANCE_ORIGIN_UNKNOWN,
	LRG_SUBSTANCE_ORIGIN_GIVEN,
	LRG_SUBSTANCE_ORIGIN_TAKEN_OVER,
	LRG_SUBSTANCE_ORIGIN_WORKED_OUT,
	LRG_SUBSTANCE_ORIGIN_GUESSED
} LrgSubstanceOrigin;

LRG_AVAILABLE_IN_ALL
GType lrg_substance_origin_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SUBSTANCE_ORIGIN (lrg_substance_origin_get_type ())

/**
 * LrgSubstanceAxis:
 * @LRG_SUBSTANCE_AXIS_TEMPERATURE: kelvin
 * @LRG_SUBSTANCE_AXIS_WETNESS: kg of water by kg of dry material
 * @LRG_SUBSTANCE_AXIS_RATE: strain by second
 * @LRG_SUBSTANCE_AXIS_FREQUENCY: Hz, of sound
 *
 * What a value may change with.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_SUBSTANCE_AXIS_TEMPERATURE,
	LRG_SUBSTANCE_AXIS_WETNESS,
	LRG_SUBSTANCE_AXIS_RATE,
	LRG_SUBSTANCE_AXIS_FREQUENCY
} LrgSubstanceAxis;

LRG_AVAILABLE_IN_ALL
GType lrg_substance_axis_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SUBSTANCE_AXIS (lrg_substance_axis_get_type ())

/**
 * LrgSubstanceAskFunc:
 * @substance: whom to ask
 * @property: a name of the registry
 * @temperature: kelvin, %NAN for the usual one
 * @wetness: kg of water by kg of dry material, %NAN for dry
 * @rate: strain by second, %NAN for slow
 *
 * How the modules ask for a number; lrg_substance_ask() is one.
 *
 * Returns: the number in the unit of the registry, %NAN when it is not known
 *
 * Since: 0.36
 */
typedef gdouble (*LrgSubstanceAskFunc) (gpointer     substance,
                                        const gchar *property,
                                        gdouble      temperature,
                                        gdouble      wetness,
                                        gdouble      rate);

#define LRG_TYPE_SUBSTANCE (lrg_substance_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSubstance, lrg_substance, LRG, SUBSTANCE, GObject)

/**
 * lrg_substance_new_from_data:
 * @library: (nullable): where it looks for what it is based on, %NULL for the
 *   default one
 * @name: what to call it
 * @data: the text of a material file
 * @length: its bytes, -1 when it ends with a zero
 * @error: (nullable): return location for a #GError
 *
 * A material of its own, not in the library.
 *
 * Returns: (transfer full): a new #LrgSubstance, %NULL with @error set
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSubstance * lrg_substance_new_from_data (LrgSubstanceLibrary  *library,
                                            const gchar          *name,
                                            const gchar          *data,
                                            gssize                length,
                                            GError              **error);

/**
 * lrg_substance_get_name:
 * @self: an #LrgSubstance
 *
 * Returns: the name of its file: "mild-steel"
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_substance_get_name (LrgSubstance *self);

/**
 * lrg_substance_get_title:
 * @self: an #LrgSubstance
 *
 * Returns: what people read, its name when it has no other
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_substance_get_title (LrgSubstance *self);

/**
 * lrg_substance_get_class_name:
 * @self: an #LrgSubstance
 *
 * Returns: "metal", "wood", ...
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_substance_get_class_name (LrgSubstance *self);

/**
 * lrg_substance_get_lineage:
 * @self: an #LrgSubstance
 *
 * Returns: (transfer none) (array zero-terminated=1): its name, what it is based
 *   on, what that is based on, and so on, its class last
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * const * lrg_substance_get_lineage (LrgSubstance *self);

/**
 * lrg_substance_get_path:
 * @self: an #LrgSubstance
 *
 * Returns: (transfer full) (nullable): the file it was read from
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_substance_get_path (LrgSubstance *self);

/**
 * lrg_substance_get:
 * @self: an #LrgSubstance
 * @property: a handle of lrg_substance_property_find()
 *
 * A number as it is dry, at 20 C and loaded slowly.  This is a look into a table:
 * no lock, no allocation, from any thread, also while the file is read again.
 *
 * Returns: the number in the unit of the registry, %NAN when it is not known
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_get (LrgSubstance *self,
                           guint         property);

/**
 * lrg_substance_get_at:
 * @self: an #LrgSubstance
 * @property: a handle of lrg_substance_property_find()
 * @temperature: kelvin, %NAN for the usual one
 * @wetness: kg of water by kg of dry material, %NAN for dry
 * @rate: strain by second, %NAN for slow
 *
 * A number in the state a thing is in, by the curves of the material.  Outside
 * the points of a curve its last value holds.  As fast and safe as
 * lrg_substance_get().
 *
 * Returns: the number in the unit of the registry, %NAN when it is not known
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_get_at (LrgSubstance *self,
                              guint         property,
                              gdouble       temperature,
                              gdouble       wetness,
                              gdouble       rate);

/**
 * lrg_substance_get_along:
 * @self: an #LrgSubstance
 * @property: a handle
 * @axis: what it changes with
 * @x: where on that, in the unit of @axis
 *
 * Returns: the number there, with all else as usual
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_get_along (LrgSubstance     *self,
                                 guint             property,
                                 LrgSubstanceAxis  axis,
                                 gdouble           x);

/**
 * lrg_substance_ask:
 * @self: (type LrgSubstance): an #LrgSubstance
 * @property: a name of the registry
 * @temperature: kelvin, %NAN for the usual one
 * @wetness: kg of water by kg of dry material, %NAN for dry
 * @rate: strain by second, %NAN for slow
 *
 * lrg_substance_get_at() by name: slower by looking the name up.  It has the
 * shape of an #LrgSubstanceAskFunc.
 *
 * Returns: the number, %NAN when it is not known
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_ask (gpointer     self,
                           const gchar *property,
                           gdouble      temperature,
                           gdouble      wetness,
                           gdouble      rate);

/**
 * lrg_substance_get_text:
 * @self: an #LrgSubstance
 * @property: a handle of a text
 *
 * Returns: (transfer none) (nullable): the text; it stays valid as long as @self
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_substance_get_text (LrgSubstance *self,
                                      guint         property);

/**
 * lrg_substance_get_color:
 * @self: an #LrgSubstance
 * @property: a handle of a colour
 * @out_color: (out caller-allocates) (array fixed-size=4): red, green, blue and
 *   alpha, 0 to 1, as on a screen
 *
 * Returns: %FALSE when it has none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_get_color (LrgSubstance *self,
                                  guint         property,
                                  gfloat       *out_color);

/**
 * lrg_substance_get_origin:
 * @self: an #LrgSubstance
 * @property: a handle
 *
 * Returns: where the value comes from
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSubstanceOrigin lrg_substance_get_origin (LrgSubstance *self,
                                             guint         property);

/**
 * lrg_substance_is_guess:
 * @self: an #LrgSubstance
 * @property: a handle
 *
 * Whether a value stands on no source: its file says so, it comes from the class,
 * or from a rule of thumb, or from others that do.
 *
 * Returns: %TRUE for a guess
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_is_guess (LrgSubstance *self,
                                 guint         property);

/**
 * lrg_substance_get_source:
 * @self: an #LrgSubstance
 * @property: a handle
 *
 * Returns: (transfer none) (nullable): the handbook, standard or page a value is
 *   from, or the rule it follows from
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_substance_get_source (LrgSubstance *self,
                                        guint         property);

/**
 * lrg_substance_get_giver:
 * @self: an #LrgSubstance
 * @property: a handle
 *
 * Returns: (transfer none) (nullable): name of the material or class in whose
 *   file the value stands
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_substance_get_giver (LrgSubstance *self,
                                       guint         property);

/**
 * lrg_substance_has_curve:
 * @self: an #LrgSubstance
 * @property: a handle
 * @axis: an axis
 *
 * Returns: whether the value changes with @axis
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_has_curve (LrgSubstance     *self,
                                  guint             property,
                                  LrgSubstanceAxis  axis);

/**
 * lrg_substance_describe:
 * @self: an #LrgSubstance
 * @property: a handle
 *
 * Returns: (transfer full): the value with its unit and where it comes from, for
 *   people: "7850 kg/m3, taken over from steel (EN 1991-1-1)"
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_substance_describe (LrgSubstance *self,
                                guint         property);

/**
 * lrg_substance_set:
 * @self: an #LrgSubstance
 * @property: a name, also one nobody has used yet
 * @value: (nullable): as it would be written in a file, "210 GPa"; %NULL takes
 *   the line out, so that it is taken over, worked out or guessed again
 * @source: (nullable): where it is from; "guess" for a guess
 * @error: (nullable): return location for a #GError
 *
 * Changes the material while the game runs, for everybody who uses it, and emits
 * #LrgSubstance::changed.  The file is left alone: lrg_substance_save().
 *
 * Returns: %FALSE with @error set, and nothing changed, when it makes no sense
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_set (LrgSubstance  *self,
                            const gchar   *property,
                            const gchar   *value,
                            const gchar   *source,
                            GError       **error);

/**
 * lrg_substance_to_data:
 * @self: an #LrgSubstance
 *
 * Returns: (transfer full): the text of its file: what is given, not what
 *   follows from it.  Comments are lost
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_substance_to_data (LrgSubstance *self);

/**
 * lrg_substance_save:
 * @self: an #LrgSubstance
 * @path: where to; it should end in `.material.yaml`
 * @error: (nullable): return location for a #GError
 *
 * Returns: %FALSE with @error set when it cannot be written
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_save (LrgSubstance  *self,
                             const gchar   *path,
                             GError       **error);

/* ---- worked out, never typed in ---- */

/**
 * lrg_substance_get_wet_density:
 * @self: an #LrgSubstance
 * @wetness: kg of water by kg of dry material
 *
 * What it weighs with water in it, swollen by its share of #swelling.
 *
 * Returns: kg/m3
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_get_wet_density (LrgSubstance *self,
                                       gdouble       wetness);

/**
 * lrg_substance_get_wall_mass:
 * @self: an #LrgSubstance
 * @thickness: m
 * @wetness: kg of water by kg of dry material
 *
 * Returns: kg by square metre
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_get_wall_mass (LrgSubstance *self,
                                     gdouble       thickness,
                                     gdouble       wetness);

/**
 * lrg_substance_get_sound_loss:
 * @self: an #LrgSubstance
 * @thickness: m of a tight wall of it
 * @frequency: Hz
 *
 * How much quieter it is behind a wall in air: the law of mass for sound from
 * all sides, 20 log (m f) - 47.  Thin stiff walls let through more near the note
 * at which they swing along, which is not in here.
 *
 * Returns: dB, not below 0
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_get_sound_loss (LrgSubstance *self,
                                      gdouble       thickness,
                                      gdouble       frequency);

/**
 * lrg_substance_get_sound_speed:
 * @self: an #LrgSubstance
 * @block: in a block that is large against the wave, instead of a thin bar
 *
 * Returns: m/s, %NAN when it is not known
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_get_sound_speed (LrgSubstance *self,
                                       gboolean      block);

/**
 * lrg_substance_get_bar_note:
 * @self: an #LrgSubstance
 * @length: m
 * @thickness: m, in the direction it swings
 *
 * The lowest note of a bar that lies free, as that of a xylophone (Euler and
 * Bernoulli).
 *
 * Returns: Hz, %NAN when it is not known
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_get_bar_note (LrgSubstance *self,
                                    gdouble       length,
                                    gdouble       thickness);

/**
 * lrg_substance_get_plate_note:
 * @self: an #LrgSubstance
 * @width: m
 * @height: m
 * @thickness: m
 *
 * The lowest note of a plate that rests on its four edges (Leissa 1969).
 *
 * Returns: Hz, %NAN when it is not known
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_get_plate_note (LrgSubstance *self,
                                      gdouble       width,
                                      gdouble       height,
                                      gdouble       thickness);

/**
 * lrg_substance_get_lift:
 * @self: an #LrgSubstance
 * @liquid: (nullable): what it is in, %NULL for water
 * @wetness: kg of water by kg of dry material
 *
 * How strongly a solid piece of it is held up.  Trapped air is the thing's, not
 * the material's.
 *
 * Returns: kg a cubic metre of it can carry before it goes under; below 0 it sinks
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_get_lift (LrgSubstance    *self,
                                const LrgLiquid *liquid,
                                gdouble          wetness);

/**
 * lrg_substance_get_water_mark:
 * @self: an #LrgSubstance
 * @liquid: (nullable): what it floats in, %NULL for water
 * @wetness: kg of water by kg of dry material
 *
 * Returns: the share of it that is under the surface when it floats, 1 when it
 *   sinks
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_get_water_mark (LrgSubstance    *self,
                                      const LrgLiquid *liquid,
                                      gdouble          wetness);

/**
 * lrg_substance_get_liquid_angle:
 * @self: an #LrgSubstance
 * @liquid: (nullable): what lies on it, %NULL for water
 *
 * At which angle the edge of a drop meets the surface: 0 spreads, 180 is a ball.
 * Water's is the property "water-angle"; that of others follows by the two parts
 * of the surface energy (Owens and Wendt 1969), within some 10 degrees on smooth
 * surfaces.
 *
 * Returns: degrees, %NAN when it is not known
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_get_liquid_angle (LrgSubstance    *self,
                                        const LrgLiquid *liquid);

G_END_DECLS
