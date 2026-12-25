/* lrg-ageing.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAgeing: how a thing has aged, by every #LrgAgeingLaw that knows its material:
 * a plate, a beam, a coat of paint.  Nothing is worked out until somebody looks;
 * then all the time since the last look is caught up at once.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-substance-ask.h"
#include "lrg-climate.h"
#include "lrg-ageing-law.h"
#include "lrg-ageing-settings.h"

G_BEGIN_DECLS

/**
 * LRG_AGEING_MAX_COATS:
 *
 * How many coats can lie on a thing.
 *
 * Since: 0.37
 */
#define LRG_AGEING_MAX_COATS (4)

#define LRG_TYPE_AGEING (lrg_ageing_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAgeing, lrg_ageing, LRG, AGEING, GObject)

/**
 * lrg_ageing_new:
 * @ask: (scope notified) (closure substance) (destroy destroy): tells the numbers
 *   of its material
 * @substance: (nullable): what @ask belongs to
 * @destroy: (nullable): frees @substance
 * @thickness: of the thing in metres
 * @faces: from how many sides it is attacked, 1 or 2
 *
 * A thing that is new, at the time 0, in the climate "country".  It has the default
 * settings, in which every law is off: see lrg_ageing_set_settings().
 *
 * Returns: (transfer full): a new #LrgAgeing
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgAgeing * lrg_ageing_new (LrgSubstanceAskFunc ask,
                            gpointer            substance,
                            GDestroyNotify      destroy,
                            gdouble             thickness,
                            guint               faces);

/**
 * lrg_ageing_set_settings:
 * @self: an #LrgAgeing
 * @settings: (nullable): which laws count for it, and how fast; %NULL for the default
 *   ones (lrg_ageing_settings_get_default()), which is what a new thing has
 *
 * Coats and what is inside have settings of their own.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_set_settings (LrgAgeing         *self,
                              LrgAgeingSettings *settings);

/**
 * lrg_ageing_set_climate:
 * @self: an #LrgAgeing
 * @climate: where it is from now on
 *
 * Call lrg_ageing_look() before, so that the time until now was spent in the old
 * one.  Coats, and what is inside of it, go with it.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_set_climate (LrgAgeing  *self,
                             LrgClimate *climate);

/**
 * lrg_ageing_get_climate:
 * @self: an #LrgAgeing
 *
 * Returns: (transfer none): where it is
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgClimate * lrg_ageing_get_climate (LrgAgeing *self);

/**
 * lrg_ageing_start:
 * @self: an #LrgAgeing
 * @time: seconds since the first of January of the year 0
 *
 * Says when it is, without anything getting older: for a thing that was made then.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_start (LrgAgeing *self,
                       gdouble    time);

/**
 * lrg_ageing_look:
 * @self: an #LrgAgeing
 * @time: seconds since the first of January of the year 0; the time of a game may
 *   run as fast as it likes
 *
 * Lets it age up to @time.  One look after ten years gives what a look in every
 * frame gives.  A time that is past does nothing.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_look (LrgAgeing *self,
                      gdouble    time);

/**
 * lrg_ageing_get_time:
 * @self: an #LrgAgeing
 *
 * Returns: the time of the last look
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ageing_get_time (LrgAgeing *self);

/**
 * lrg_ageing_set_speed:
 * @self: an #LrgAgeing
 * @law: (nullable): the name of a law, %NULL for all
 * @speed: 1 as in life, 0 never
 *
 * How fast a thing ages here.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_set_speed (LrgAgeing   *self,
                           const gchar *law,
                           gdouble      speed);

/**
 * lrg_ageing_get_amount:
 * @self: an #LrgAgeing
 * @law: the name of a law
 * @out_deepest: (out) (optional): the same where it is worst: where a coat went
 *   first
 *
 * Returns: how much it has done, on the mean of the face, in the unit of the law
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ageing_get_amount (LrgAgeing   *self,
                               const gchar *law,
                               gdouble     *out_deepest);

/**
 * lrg_ageing_set_amount:
 * @self: an #LrgAgeing
 * @law: the name of a law
 * @amount: in the unit of the law
 *
 * Makes a thing old at once, or new again.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_set_amount (LrgAgeing   *self,
                            const gchar *law,
                            gdouble      amount);

/**
 * lrg_ageing_get_thickness:
 * @self: an #LrgAgeing
 *
 * Returns: what is left of it, in metres
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ageing_get_thickness (LrgAgeing *self);

/**
 * lrg_ageing_get_new_thickness:
 * @self: an #LrgAgeing
 *
 * Returns: how thick it was when it was new, in metres
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ageing_get_new_thickness (LrgAgeing *self);

/**
 * lrg_ageing_take:
 * @self: an #LrgAgeing
 * @depth: metres
 *
 * Takes something off it that no law took: a file, a fire, a chisel.  Coats go
 * first.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_take (LrgAgeing *self,
                      gdouble    depth);

/**
 * lrg_ageing_rub:
 * @self: an #LrgAgeing
 * @pressure: of what rubs on it, Pa
 * @way: how far it slides over a place, in metres
 * @wear: Archard's number for the two, %NAN for that of its material ("wear")
 *
 * Wears it by rubbing: wear times pressure times way by its hardness (Archard
 * 1953).  Coats go first, each with its own numbers.
 *
 * Returns: how deep it went, in metres, coats and all
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ageing_rub (LrgAgeing *self,
                        gdouble    pressure,
                        gdouble    way,
                        gdouble    wear);

/**
 * lrg_ageing_ask:
 * @self: (type LrgAgeing): an #LrgAgeing
 * @property: a common name; also "thickness", "crack-width", "bare-share", and
 *   "red", "green" and "blue"
 * @temperature: in kelvin
 * @wetness: kg/kg
 * @rate: 1/s
 *
 * What the thing has of a property now that it is old.  It is an
 * #LrgSubstanceAskFunc: whoever takes a material takes an aged thing as well.
 *
 * Returns: the number, %NAN when it is not known
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ageing_ask (gpointer     self,
                        const gchar *property,
                        gdouble      temperature,
                        gdouble      wetness,
                        gdouble      rate);

/**
 * lrg_ageing_set_color:
 * @self: an #LrgAgeing
 * @red: 0 to 1, as on a screen
 * @green: 0 to 1
 * @blue: 0 to 1
 *
 * What it looks like when new.  Without this it is that of its material ("red",
 * "green" and "blue"), or grey.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_set_color (LrgAgeing *self,
                           gdouble    red,
                           gdouble    green,
                           gdouble    blue);

/**
 * lrg_ageing_add_coat:
 * @self: an #LrgAgeing
 * @coat: (transfer none): paint, zinc, oil: a thing of its own material and
 *   thickness, put on top of all
 *
 * A coat keeps everything off until it is worn: it ages by the same laws.  A metal
 * that is baser than the thing goes on protecting it where it is scratched.
 *
 * Returns: %FALSE when there are %LRG_AGEING_MAX_COATS already
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ageing_add_coat (LrgAgeing *self,
                              LrgAgeing *coat);

/**
 * lrg_ageing_get_coat:
 * @self: an #LrgAgeing
 * @number: 0 for the lowest
 *
 * Returns: (transfer none) (nullable): the coat
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgAgeing * lrg_ageing_get_coat (LrgAgeing *self,
                                 guint      number);

/**
 * lrg_ageing_remove_coats:
 * @self: an #LrgAgeing
 *
 * Strips it.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_remove_coats (LrgAgeing *self);

/**
 * lrg_ageing_scratch:
 * @self: an #LrgAgeing
 * @length: of scratches through all coats, metres for a square metre
 * @width: of them, in metres
 *
 * Bares it along lines.  From them rust creeps under the coat, by its
 * "creep-rate".
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_scratch (LrgAgeing *self,
                         gdouble    length,
                         gdouble    width);

/**
 * lrg_ageing_get_bare_share:
 * @self: an #LrgAgeing
 *
 * Returns: how much of its face no coat protects, 0 to 1; 1 without coats
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ageing_get_bare_share (LrgAgeing *self);

/**
 * lrg_ageing_get_creep:
 * @self: an #LrgAgeing
 *
 * Returns: how far rust has gone under the coat from a scratch, in metres
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ageing_get_creep (LrgAgeing *self);

/**
 * lrg_ageing_set_partner:
 * @self: an #LrgAgeing
 * @partner: (nullable): a metal it touches, %NULL for none
 * @ratio: the area of the partner by its own, as far as one water wets both
 *
 * Two metals in one water: the baser one ("electrode-potential") is eaten for
 * both, by 1 + @ratio times its own rate (Uhlig's catchment principle), and the
 * other is spared.  Tell both of each other.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_set_partner (LrgAgeing *self,
                             LrgAgeing *partner,
                             gdouble    ratio);

/**
 * lrg_ageing_set_inside:
 * @self: an #LrgAgeing, of concrete or stone
 * @inside: (nullable): what lies in it: a bar of steel, its thickness the diameter
 * @cover: how deep, in metres
 *
 * Nothing happens to what is inside until carbonation or salt have come so deep
 * (laws "carbonation" and "salting").  Then it rusts, and its rust bursts what is
 * around it.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_set_inside (LrgAgeing *self,
                            LrgAgeing *inside,
                            gdouble    cover);

/**
 * lrg_ageing_get_crack_width:
 * @self: an #LrgAgeing
 *
 * How wide the cracks over the bar inside are: they begin when it has lost 7.53 +
 * 9.32 cover / diameter micrometres (Alonso and others 1998) and open by 10 um for
 * each more (DuraCrete 2000).
 *
 * Returns: metres, 0 for none
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ageing_get_crack_width (LrgAgeing *self);

/**
 * lrg_ageing_get_mass:
 * @self: an #LrgAgeing
 * @out_crust: (out) (optional): kg/m2 of rust or patina that lies on it
 * @out_washed: (out) (optional): kg/m2 of material that rain has taken along
 *
 * The books of a face, or of both: what is left, what the crust took of it
 * and what went away are what it was.
 *
 * Returns: kg/m2 of material that is left
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ageing_get_mass (LrgAgeing *self,
                             gdouble   *out_crust,
                             gdouble   *out_washed);

/**
 * lrg_ageing_save:
 * @self: an #LrgAgeing
 *
 * What it went through, with its coats and what is inside.  Materials, climates and
 * partners are no part of it.
 *
 * Returns: (transfer full): a text for lrg_ageing_load()
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_ageing_save (LrgAgeing *self);

/**
 * lrg_ageing_load:
 * @self: an #LrgAgeing made as the one that was saved, with as many coats
 * @text: what lrg_ageing_save() gave
 *
 * Returns: %FALSE, and nothing is changed, when @text is no such text
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ageing_load (LrgAgeing   *self,
                          const gchar *text);

G_END_DECLS
