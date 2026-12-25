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
