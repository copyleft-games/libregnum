/* lrg-substance-property.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The registry of what can be said about a substance: names with a unit, a
 * range, a meaning and a rule for what is not given.  Those of the engine are
 * registered with the same call as those of a game or a mod.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LrgSubstanceError:
 * @LRG_SUBSTANCE_ERROR_NOT_FOUND: no such material, class or file
 * @LRG_SUBSTANCE_ERROR_PARSE: not a material file, or a line of it makes no sense
 * @LRG_SUBSTANCE_ERROR_UNIT: a unit that is none, or one of something else
 * @LRG_SUBSTANCE_ERROR_RANGE: a number no material can have
 * @LRG_SUBSTANCE_ERROR_CIRCLE: based on itself, over whatever detour
 * @LRG_SUBSTANCE_ERROR_IO: a file that cannot be read or written
 * @LRG_SUBSTANCE_ERROR_EXISTS: a property or file of that name is there and
 *   says something else
 *
 * What can be wrong with a material.  The message says what, where and why.
 *
 * Since: 0.37
 */
typedef enum
{
	LRG_SUBSTANCE_ERROR_NOT_FOUND,
	LRG_SUBSTANCE_ERROR_PARSE,
	LRG_SUBSTANCE_ERROR_UNIT,
	LRG_SUBSTANCE_ERROR_RANGE,
	LRG_SUBSTANCE_ERROR_CIRCLE,
	LRG_SUBSTANCE_ERROR_IO,
	LRG_SUBSTANCE_ERROR_EXISTS
} LrgSubstanceError;

#define LRG_SUBSTANCE_ERROR (lrg_substance_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_substance_error_quark (void);

LRG_AVAILABLE_IN_ALL
GType lrg_substance_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SUBSTANCE_ERROR (lrg_substance_error_get_type ())

/**
 * LrgSubstanceKind:
 * @LRG_SUBSTANCE_KIND_NUMBER: a number with a unit, or a curve of them
 * @LRG_SUBSTANCE_KIND_COLOR: a colour
 * @LRG_SUBSTANCE_KIND_TEXT: a word or a name
 *
 * What a property holds.
 *
 * Since: 0.37
 */
typedef enum
{
	LRG_SUBSTANCE_KIND_NUMBER,
	LRG_SUBSTANCE_KIND_COLOR,
	LRG_SUBSTANCE_KIND_TEXT
} LrgSubstanceKind;

LRG_AVAILABLE_IN_ALL
GType lrg_substance_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SUBSTANCE_KIND (lrg_substance_kind_get_type ())

typedef struct _LrgSubstanceProperty LrgSubstanceProperty;

/**
 * LrgSubstanceProperty:
 * @name: lower case, with dashes: "yield-strength"
 * @unit: the unit numbers are kept in: "Pa", "W/(m K)", "1" for none
 * @meaning: one line for people
 * @group: a heading it stands under in tools: "strength", "heat", "water"
 * @aliases: (nullable): other names people look for, with blanks between them
 * @kind: a number, a colour or a text
 * @minimum: the least a material can have; less is refused
 * @maximum: the most
 * @usual_minimum: less than this is taken, with a word in the log
 * @usual_maximum: more than this likewise
 * @fallback: what holds when nobody says anything, %NAN for "not known"
 * @rule: (nullable): how it follows from others, "stiffness / (2 * (1 + poisson-ratio))"
 * @exact: the rule is a law of physics; otherwise a rule of thumb, and what it
 *   gives is marked as a guess
 * @worked_out: it always follows from the rule and cannot be written in a file
 * @declared: %FALSE for a name that so far only stands in a file
 *
 * One thing that can be said about materials.
 *
 * Since: 0.37
 */
struct _LrgSubstanceProperty
{
	gchar            *name;
	gchar            *unit;
	gchar            *meaning;
	gchar            *group;
	gchar            *aliases;
	LrgSubstanceKind  kind;
	gdouble           minimum;
	gdouble           maximum;
	gdouble           usual_minimum;
	gdouble           usual_maximum;
	gdouble           fallback;
	gchar            *rule;
	gboolean          exact;
	gboolean          worked_out;
	gboolean          declared;
};

LRG_AVAILABLE_IN_ALL
GType lrg_substance_property_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SUBSTANCE_PROPERTY (lrg_substance_property_get_type ())

/**
 * lrg_substance_property_new:
 * @name: lower case, with dashes
 * @unit: (nullable): its unit, %NULL for a number without one
 * @meaning: (nullable): one line for people
 *
 * A number with any value.  Set the other fields and hand it to
 * lrg_substance_property_register().
 *
 * Returns: (transfer full): a new description
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgSubstanceProperty * lrg_substance_property_new (const gchar *name,
                                                   const gchar *unit,
                                                   const gchar *meaning);

/**
 * lrg_substance_property_copy:
 * @self: an #LrgSubstanceProperty
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgSubstanceProperty * lrg_substance_property_copy (const LrgSubstanceProperty *self);

/**
 * lrg_substance_property_free:
 * @self: (nullable): an #LrgSubstanceProperty of your own
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_property_free (LrgSubstanceProperty *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgSubstanceProperty, lrg_substance_property_free)

/**
 * lrg_substance_property_register:
 * @self: what it is; a copy is kept
 * @error: (nullable): return location for a #GError
 *
 * Makes a property known: from then on files are checked against its unit and
 * range, tools show it, and materials that do not mention it answer with its
 * rule or fallback.  Materials that are loaded learn of it by themselves.
 * Registering the same again is allowed; the same name with another unit is not.
 *
 * Returns: its handle, for lrg_substance_get(); 0 with @error set
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
guint lrg_substance_property_register (const LrgSubstanceProperty  *self,
                                       GError                     **error);

/**
 * lrg_substance_property_find:
 * @name: a name
 *
 * Resolves a name once, so that asking in a frame is a look into a table.
 * Handles stay the same until the program ends; keep them out of files.
 *
 * Returns: the handle, 0 when nobody has used that name yet
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
guint lrg_substance_property_find (const gchar *name);

/**
 * lrg_substance_property_get:
 * @property: a handle
 *
 * Returns: (transfer none) (nullable): what it is
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
const LrgSubstanceProperty * lrg_substance_property_get (guint property);

/**
 * lrg_substance_property_get_count:
 *
 * Returns: the highest handle there is; the lowest is 1
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
guint lrg_substance_property_get_count (void);

/**
 * lrg_substance_property_suggest:
 * @name: a name nobody knows
 *
 * Returns: (transfer none) (nullable): the known property it is probably a
 *   misspelling or another name of
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_substance_property_suggest (const gchar *name);

/**
 * lrg_substance_parse_number:
 * @text: "7.85 g/cm3", "210 GPa", "20 C", "0.3"
 * @unit: (nullable): the unit wanted; a number without one is taken to be in it
 * @out_value: (out): the number in @unit
 * @error: (nullable): return location for a #GError
 *
 * Reads a number with its unit.  Units are products of symbols with the usual
 * prefixes and exponents: "W/(m K)", "MPa m^1/2", "mm/year", "%".  Temperatures
 * may be in C or F, hardness in HB or HV.
 *
 * Returns: %FALSE with @error set when it is no number, or a unit of something
 *   else
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_parse_number (const gchar  *text,
                                     const gchar  *unit,
                                     gdouble      *out_value,
                                     GError      **error);

/**
 * lrg_substance_format_number:
 * @value: a number in @unit
 * @unit: (nullable): its unit
 *
 * Writes it as people do, "210 GPa" for 2.1e11 "Pa", so that
 * lrg_substance_parse_number() reads the same again to six digits.
 *
 * Returns: (transfer full): the text
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_substance_format_number (gdouble      value,
                                     const gchar *unit);

G_END_DECLS
