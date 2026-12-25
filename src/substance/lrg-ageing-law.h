/* lrg-ageing-law.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAgeingLaw: one way in which things age: rust, rot, frost.  A law says how
 * fast it goes in some surroundings and what it changes.  Those of the engine are
 * registered with the same call as those of a game, a mod or a script.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-climate.h"

/*
 * The numbers time and heat ask a material for, beyond the common ones, all in SI units.
 * This list is the reference: whoever registers them takes meaning and unit from here.
 * A name that ends in "-color" is a colour; an #LrgSubstanceAskFunc is asked for its
 * parts with "-red", "-green" and "-blue" in its place, 0 to 1 as on a screen, and for
 * those of "color" with "red", "green" and "blue".  What is not known is guessed as said,
 * or the law leaves the thing alone.
 *
 * Heat (lrg-heating.c)
 *   bound-water             kg/kg  water by dry material that density, heat-capacity and
 *                                  the others have in them at a wetness of 0, which is dry
 *                                  as in a room: 0.12 for wood.  Not known: 0
 *   pyrolysis-heat          J/kg   to take a hot kilogram apart into gas and char, without
 *                                  what warms it.  Not known: 0.3e6 for what chars, 1.1e6
 *   pyrolysis-energy        J/mol  Arrhenius' energy of that.  Not known: 150e3
 *   soot-share              1      of each kg that burns as gas in fresh air, what goes off
 *                                  as soot (Tewarson's yield).  Not known: 0.015 to 0.06 by
 *                                  the burning-heat
 *   slag-share              1      of its mass that floats up as slag when it melts
 *   oxide-growth            m2/s   k of the oxide heat makes on it, thickness^2 = 2 k t; by
 *                                  temperature.  Not known: it has none
 *   oxide-refraction        1      refractive index of that oxide.  Not known: 2.5
 *   oxide-absorption        1      its extinction coefficient.  Not known: 0.25
 *   melt-viscosity (Pa s), melt-density (kg/m3), melt-tension (N/m): of it when molten
 *
 * Corrosion (law "corrosion"; the form is ISO 9223:2012, equations 1 to 4)
 *   corrosion-rate          m/s    lost from one face in the first year in the reference
 *                                  surroundings: 10 C, 75 % humidity, 5 mg/(m2 day) of
 *                                  sulphur dioxide and 3 of chloride
 *   corrosion-rate-sea      m/s    the same under sea water.  Not known: 4.5 times that
 *   corrosion-slowing       1      B: loss goes with years^B (ISO 9224).  Not known: 0.523
 *   corrosion-salt-share    1      share of corrosion-rate that is by salt
 *   corrosion-sulphur-power 1      exponent of the sulphur dioxide
 *   corrosion-sulphur-damp  1      of the humidity in %, in its exponential
 *   corrosion-salt-power    1      exponent of the chloride
 *   corrosion-salt-damp     1      of the humidity in %, in its exponential
 *   corrosion-salt-warm     1/K    of the temperature there, from 10 C
 *   corrosion-cold          1/K    of the temperature in the part by sulphur, below 10 C
 *   corrosion-hot           1/K    and above 10 C, where it falls.  Each of these eight that
 *                                  is not known: that of carbon steel
 *   rust-gain               1      kg of rust or patina for a kg of metal.  Not known: 1
 *   rust-washes             1      share of it that rain takes along.  Not known: 0.3
 *   rust-turns              m      metal lost until its colour is half way from rust-color
 *                                  to old-rust-color.  Not known: 50e-6
 *   rust-color, old-rust-color     of young and of old rust or patina
 *   pitting-rate            m/s    depth of the deepest pit after a year in the warm sea, by
 *                                  that year (law "pitting")
 *   pitting-point           K      colder than this it has none
 *   pitting-air-share       1      how much of that there is in salty air.  Not known: 0.5
 *
 * Years (each has the law of its name or stands beside it)
 *   borer-rate              1/s    share of wood that shipworms eat in the warm sea (law "borers")
 *   rot-rate                1/s    share of its mass lost by a post in the earth, some 20 C and
 *                                  wet through (setting "rot-reference")
 *   rot-delay               s      so long in these conditions before it shows
 *   sun-dose                J/m2   sunlight until it stretches half as far
 *   sun-energy              J/mol  Arrhenius' energy of that.  Not known: 30e3
 *   ageing-life             s      at 23 C in air until the same
 *   ageing-energy           J/mol  Arrhenius' energy of that.  Not known: 90e3
 *   fade-dose               J/m2   sunlight until 1/e of its colour is left
 *   faded-color                    what it fades to.  Not known: a pale grey of its own
 *   chalking-rate           m/s    what 1000 W/m2 of sun take off a paint or bare wood
 *   rain-loss               m/m    metres of it for a metre of clean rain
 *   frost-loss              m      that come off when it freezes once, full of water
 *   carbonation-rate        m      depth after a first year at 65 % humidity, under a roof
 *   chloride-diffusivity    m2/s   at 20 C
 *   creep-rate              m/s    of a coat: how fast rust goes under it from a scratch
 *                                  where bare metal loses 25 um in its first year (setting
 *                                  "creep-loss"), evenly: 12 times that loss a year for
 *                                  epoxy, 4 with a primer of zinc (Pelissier and others 2022)
 *   wear                    1      Archard's number: volume by load, way and hardness
 *
 * None of the laws knows how anything is drawn.  What they give is the amount, the share
 * that is bare and how far rust has crept: lrg_ageing_get_amount(),
 * lrg_ageing_get_bare_share(), lrg_ageing_get_creep().  lrg_ageing_fill_map() is one way
 * to a picture of that, in a file of its own, and nothing else calls it.
 */

G_BEGIN_DECLS

typedef struct _LrgAgeing LrgAgeing;   /* lrg-ageing.h */
typedef struct _LrgAgeingRate LrgAgeingRate;

/**
 * LrgAgeingRate:
 * @first: how much there is after the first year in such surroundings
 * @slowing: the power of time it grows with: 1 for steadily, 0.5 for what its
 *   own crust slows down; as ISO 9224 has it
 * @least: what it does not get slower than, a year; 0 for no such thing
 *
 * How fast a thing ages: @first times years to the power of @slowing, until it is
 * as slow as @least.  The unit is that of the law.
 *
 * Since: 0.36
 */
struct _LrgAgeingRate
{
	gdouble first;
	gdouble slowing;
	gdouble least;
};

LRG_AVAILABLE_IN_ALL
GType lrg_ageing_rate_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AGEING_RATE (lrg_ageing_rate_get_type ())

/**
 * lrg_ageing_rate_copy:
 * @self: (nullable): an #LrgAgeingRate
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_ageing_rate_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAgeingRate * lrg_ageing_rate_copy (const LrgAgeingRate *self);

/**
 * lrg_ageing_rate_free:
 * @self: (transfer full) (nullable): an #LrgAgeingRate
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_rate_free (LrgAgeingRate *self);

/**
 * lrg_ageing_rate_after:
 * @self: an #LrgAgeingRate
 * @amount: how much there is
 * @years: how much longer it goes on
 *
 * Steps add up: two halves of a time give what the whole of it gives.
 *
 * Returns: how much there is then
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ageing_rate_after (const LrgAgeingRate *self,
                               gdouble              amount,
                               gdouble              years);

#define LRG_TYPE_AGEING_LAW (lrg_ageing_law_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_DERIVABLE_TYPE (LrgAgeingLaw, lrg_ageing_law, LRG, AGEING_LAW, GObject)

/**
 * LrgAgeingLawClass:
 * @parent_class: the parent class
 * @get_rate: how fast it goes: @numbers are those of the material for the
 *   properties of the law, in their order, %NAN for what is not known; @amount is
 *   how much there is already.  @out is 0 before.
 * @change: what @amount of it makes of a property of the material, or of "thickness"
 *   in metres, or of the colour "red", "green" and "blue", 0 to 1.  It returns
 *   @value for what it does not touch.
 *
 * What a law does.
 *
 * Since: 0.36
 */
struct _LrgAgeingLawClass
{
	GObjectClass parent_class;

	/**
	 * LrgAgeingLawClass::get_rate:
	 * @self: an #LrgAgeingLaw
	 * @thing: what ages
	 * @numbers: (array length=n_numbers): of its material
	 * @n_numbers: how many
	 * @around: its surroundings
	 * @amount: how much there is
	 * @out: (out caller-allocates): the rate
	 */
	void    (*get_rate) (LrgAgeingLaw          *self,
	                     LrgAgeing             *thing,
	                     const gdouble         *numbers,
	                     guint                  n_numbers,
	                     const LrgSurroundings *around,
	                     gdouble                amount,
	                     LrgAgeingRate         *out);
	/**
	 * LrgAgeingLawClass::change:
	 * @self: an #LrgAgeingLaw
	 * @thing: what ages
	 * @numbers: (array length=n_numbers): of its material
	 * @n_numbers: how many
	 * @amount: how much there is
	 * @property: a common name
	 * @value: what it is without this law
	 *
	 * Returns: what it is with it
	 */
	gdouble (*change)   (LrgAgeingLaw          *self,
	                     LrgAgeing             *thing,
	                     const gdouble         *numbers,
	                     guint                  n_numbers,
	                     gdouble                amount,
	                     const gchar           *property,
	                     gdouble                value);

	/*< private >*/
	gpointer _reserved[8];
};

/**
 * lrg_ageing_law_get_name:
 * @self: an #LrgAgeingLaw
 *
 * Returns: (transfer none): its name
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_ageing_law_get_name (LrgAgeingLaw *self);

/**
 * lrg_ageing_law_get_unit:
 * @self: an #LrgAgeingLaw
 *
 * Returns: (transfer none): what its amounts are in: "m", "1"
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_ageing_law_get_unit (LrgAgeingLaw *self);

/**
 * lrg_ageing_law_get_properties:
 * @self: an #LrgAgeingLaw
 *
 * The numbers of a material it goes by.  The first one decides: a material for
 * which it is not known or 0 is left alone by the law.
 *
 * Returns: (transfer none) (array zero-terminated=1): their names
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * const * lrg_ageing_law_get_properties (LrgAgeingLaw *self);

/**
 * lrg_ageing_law_register:
 * @self: a law with a name nobody else has, or one that takes the place of that of
 *   this name
 *
 * Lets things age by it from now on.  No game thing names a law: its material has
 * the properties a law goes by, or not.
 *
 * Returns: %FALSE when it has no name or no properties, or there are 32 laws
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ageing_law_register (LrgAgeingLaw *self);

/**
 * lrg_ageing_law_unregister:
 * @name: the name of a law
 *
 * Takes a law away.  What it did to things stays in them until it is back.
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ageing_law_unregister (const gchar *name);

/**
 * lrg_ageing_law_find:
 * @name: a name
 *
 * Returns: (transfer none) (nullable): the law
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAgeingLaw * lrg_ageing_law_find (const gchar *name);

/**
 * lrg_ageing_law_list:
 *
 * Returns: (transfer container) (element-type LrgAgeingLaw): all laws, in the
 *   order they came
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
GPtrArray * lrg_ageing_law_list (void);

G_END_DECLS
