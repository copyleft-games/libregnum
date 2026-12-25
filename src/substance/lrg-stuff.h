/* lrg-stuff.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgStuff: what a part is made of and the state it is in, as something that
 * answers with numbers when asked by name.  Joints, straps, layers and changes
 * ask here, and never know which material it is.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-substance-ask.h"

G_BEGIN_DECLS

/**
 * LrgStuff:
 *
 * What a part is made of, how warm and wet it is, and what has gone from its
 * surface.  Numbers set on it win over those of the material.
 *
 * Since: 0.36
 */
typedef struct _LrgStuff LrgStuff;

LRG_AVAILABLE_IN_ALL
GType lrg_stuff_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_STUFF (lrg_stuff_get_type ())

/**
 * LrgStuffFindFunc:
 * @name: a name of a material
 * @user_data: data
 *
 * Finds a material by its name.
 *
 * Returns: (transfer full) (nullable): it, or %NULL when there is none
 *
 * Since: 0.36
 */
typedef LrgStuff * (*LrgStuffFindFunc) (const gchar *name,
                                        gpointer     user_data);

/**
 * LrgStuffConditionFunc:
 * @entity: an #LrgEntity3D
 * @out_temperature: (out): kelvin
 * @out_wetness: (out): kg of water by kg of dry material
 * @out_loss: (out): m that are gone from its surface
 * @user_data: data
 *
 * Tells what a thing in a level has been through; what is not known stays NaN.
 *
 * Returns: %FALSE when nothing is known of it
 *
 * Since: 0.36
 */
typedef gboolean (*LrgStuffConditionFunc) (GObject  *entity,
                                           gdouble  *out_temperature,
                                           gdouble  *out_wetness,
                                           gdouble  *out_loss,
                                           gpointer  user_data);

/**
 * lrg_stuff_new:
 *
 * Something of which nothing is known until lrg_stuff_set_number() says it, at
 * 293.15 K and dry.
 *
 * Returns: (transfer full): new stuff
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgStuff * lrg_stuff_new (void);

/**
 * lrg_stuff_new_asking:
 * @ask: (scope notified) (closure substance) (destroy destroy): who knows the
 *   numbers
 * @substance: (nullable): given to @ask
 * @destroy: (nullable): frees @substance
 *
 * Returns: (transfer full): stuff that asks @ask
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgStuff * lrg_stuff_new_asking (LrgSubstanceAskFunc ask,
                                 gpointer            substance,
                                 GDestroyNotify      destroy);

/**
 * lrg_stuff_copy:
 * @self: an #LrgStuff
 *
 * Returns: (transfer full): the same material with a state of its own
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgStuff * lrg_stuff_copy (const LrgStuff *self);

/**
 * lrg_stuff_free:
 * @self: (transfer full) (nullable): an #LrgStuff
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_stuff_free (LrgStuff *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgStuff, lrg_stuff_free)

/**
 * lrg_stuff_set_number:
 * @self: an #LrgStuff
 * @property: a name
 * @value: in SI units; NaN to forget it
 *
 * Says a number, which then wins over that of the material.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_stuff_set_number (LrgStuff    *self,
                           const gchar *property,
                           gdouble      value);

/**
 * lrg_stuff_ask:
 * @self: an #LrgStuff
 * @property: a name
 *
 * Returns: the number in the state it is in, NaN when nobody knows it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_stuff_ask (const LrgStuff *self,
                       const gchar    *property);

/**
 * lrg_stuff_ask_or:
 * @self: an #LrgStuff
 * @property: a name
 * @otherwise: what is taken when nobody knows it
 *
 * Returns: the number, or @otherwise
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_stuff_ask_or (const LrgStuff *self,
                          const gchar    *property,
                          gdouble         otherwise);

/**
 * lrg_stuff_set_state:
 * @self: an #LrgStuff
 * @temperature: kelvin
 * @wetness: kg of water by kg of dry material
 * @loss: m that rust, rot or wear have taken from its surface
 *
 * Says what has become of it.  What is no number, or below 0, changes nothing.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_stuff_set_state (LrgStuff *self,
                          gdouble   temperature,
                          gdouble   wetness,
                          gdouble   loss);

/**
 * lrg_stuff_get_state:
 * @self: an #LrgStuff
 * @out_temperature: (out) (optional): kelvin
 * @out_wetness: (out) (optional): kg/kg
 * @out_loss: (out) (optional): m
 *
 * Reads its state.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_stuff_get_state (const LrgStuff *self,
                          gdouble        *out_temperature,
                          gdouble        *out_wetness,
                          gdouble        *out_loss);

/**
 * lrg_stuff_set_rate:
 * @self: an #LrgStuff
 * @rate: how fast it is strained, 1/s; 0 at first
 *
 * Says for which rate of loading numbers are asked.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_stuff_set_rate (LrgStuff *self,
                         gdouble   rate);

/**
 * lrg_stuff_set_finder:
 * @find: (nullable) (scope notified) (closure user_data) (destroy destroy):
 *   finds materials by name
 * @user_data: given to @find
 * @destroy: (nullable): frees @user_data
 *
 * Says where names in files and levels are looked up.  One for the program;
 * main thread only.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_stuff_set_finder (LrgStuffFindFunc find,
                           gpointer         user_data,
                           GDestroyNotify   destroy);

/**
 * lrg_stuff_set_condition_reader:
 * @read: (nullable) (scope notified) (closure user_data) (destroy destroy):
 *   tells the state of an entity
 * @user_data: given to @read
 * @destroy: (nullable): frees @user_data
 *
 * Says who knows how warm, wet and rusty the things of a level are.  Joints and
 * straps ask about once a second.  Main thread only.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_stuff_set_condition_reader (LrgStuffConditionFunc read,
                                     gpointer              user_data,
                                     GDestroyNotify        destroy);

/**
 * lrg_stuff_find:
 * @name: (nullable): a name
 *
 * Asks the finder of lrg_stuff_set_finder().
 *
 * Returns: (transfer full) (nullable): the material, %NULL without one
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgStuff * lrg_stuff_find (const gchar *name);

G_END_DECLS
