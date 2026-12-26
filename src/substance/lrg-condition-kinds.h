/* lrg-condition-kinds.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgConditionKinds: what the condition of a thing can be told in: channels
 * with a unit, a range and a precision, and the kinds of layer that lie on
 * things.  Games add their own beside the built-in ones.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_CONDITION_MAX_CHANNELS:
 *
 * Most channels, and most kinds of layer, one #LrgConditionKinds has.
 *
 * Since: 0.38
 */
#define LRG_CONDITION_MAX_CHANNELS (100)

/**
 * LRG_CONDITION_N_EXTRA:
 *
 * Numbers of its own a game can keep in the weather.
 *
 * Since: 0.38
 */
#define LRG_CONDITION_N_EXTRA (4)

/*
 * Names of the built-in channels, in SI units.  All but the levels are amounts by
 * square metre of surface: they add up, and are kept when detail comes and goes.
 */
#define LRG_CONDITION_TEMPERATURE "temperature" /* K, level: follows the surroundings */
#define LRG_CONDITION_WATER       "water"       /* kg/m2 in it, beyond what it has in a dry room: soaks, spreads, dries */
#define LRG_CONDITION_FILM        "film"        /* kg/m2 of water that lies on it: runs, stands, drips, goes in */
#define LRG_CONDITION_RUST        "rust"        /* m of thickness lost */
#define LRG_CONDITION_WEAR        "wear"        /* m of thickness lost */
#define LRG_CONDITION_CHAR        "char"        /* m of thickness turned to char */
#define LRG_CONDITION_ROT         "rot"         /* 0 .. 1, level: share of the strength gone */
#define LRG_CONDITION_DENT        "dent"        /* m, level: how deep it is pressed in */
#define LRG_CONDITION_CRACK       "crack"       /* 0 .. 1, level: 0 whole, 1 parted */

/**
 * LrgConditionLaw:
 * @LRG_CONDITION_LAW_NONE: it stays as it is
 * @LRG_CONDITION_LAW_FOLLOW: it comes to the temperature of the air
 * @LRG_CONDITION_LAW_SOAK: it spreads, sinks and dries; what does not go in runs down
 *   and drips
 * @LRG_CONDITION_LAW_CORRODE: it grows while the thing is damp, ever slower
 *   (d = A t^b, ISO 9224)
 * @LRG_CONDITION_LAW_FADE: it goes back to its initial value by halves, one each
 *   @rate seconds
 * @LRG_CONDITION_LAW_CUSTOM: an #LrgConditionLawFunc of the game says
 * @LRG_CONDITION_LAW_FILM: rain adds to it, it runs down, stands where it is level,
 *   and goes into the thing as "water"
 *
 * What time does to a channel.  All of them can be worked out in one step over any
 * time.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_CONDITION_LAW_NONE,
	LRG_CONDITION_LAW_FOLLOW,
	LRG_CONDITION_LAW_SOAK,
	LRG_CONDITION_LAW_CORRODE,
	LRG_CONDITION_LAW_FADE,
	LRG_CONDITION_LAW_CUSTOM,
	LRG_CONDITION_LAW_FILM
} LrgConditionLaw;

LRG_AVAILABLE_IN_ALL
GType lrg_condition_law_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CONDITION_LAW (lrg_condition_law_get_type ())

typedef struct _LrgConditionSpell LrgConditionSpell;

/**
 * LrgConditionSpell:
 * @duration: s
 * @temperature: of the air, the mean, K
 * @drying: what a wet surface half a metre wide would have lost to the air, kg/m2
 * @rain: what fell, kg/m2 (which is mm)
 * @rain_time: how long it rained, s
 * @showers: how often it began to
 * @damp_time: how long a bare surface was damp: rain, or air of more than 80 %
 *   above freezing (ISO 9223), s
 * @extra: (array fixed-size=4): the game's own numbers, each times seconds
 * @drying_small: what one of 5 cm would have lost, kg/m2
 *
 * A piece of the past of a place, in sums.  Two that follow each other are one by
 * adding (the temperature by its mean).
 *
 * Since: 0.38
 */
struct _LrgConditionSpell
{
	gdouble duration;
	gfloat  temperature;
	gfloat  drying;
	gfloat  rain;
	gfloat  rain_time;
	gfloat  showers;
	gfloat  damp_time;
	gfloat  extra[LRG_CONDITION_N_EXTRA];
	gfloat  drying_small;
};

/**
 * LrgConditionLawFunc:
 * @value: the value at a spot
 * @spell: what the surroundings were like
 * @user_data: the data given with it
 *
 * What a channel of a game becomes over one spell.  It must give the same for one
 * long spell as for the two halves of it, or results depend on who looked when.
 *
 * Returns: the new value
 *
 * Since: 0.38
 */
typedef gdouble (*LrgConditionLawFunc) (gdouble                  value,
                                        const LrgConditionSpell *spell,
                                        gpointer                 user_data);

typedef struct _LrgConditionChannel LrgConditionChannel;

/**
 * LrgConditionChannel:
 * @name: lower case, with dashes
 * @unit: (nullable): for people, "kg/m2"
 * @minimum: least value
 * @maximum: greatest value
 * @initial: what a new thing has; costs nothing to keep
 * @precision: the step it is saved and sent in
 * @is_level: %TRUE for what does not add up (a temperature); %FALSE for an amount
 *   by square metre
 * @thins: whether it is thickness that is gone, m
 * @law: what time does to it
 * @rate: a number for the law: seconds of a half for %LRG_CONDITION_LAW_FADE; for
 *   %LRG_CONDITION_LAW_SOAK how fast it dries, water being 1
 *
 * Something that can be said about each spot of a thing.
 *
 * Since: 0.38
 */
struct _LrgConditionChannel
{
	const gchar    *name;
	const gchar    *unit;
	gdouble         minimum;
	gdouble         maximum;
	gdouble         initial;
	gdouble         precision;
	gboolean        is_level;
	gboolean        thins;
	LrgConditionLaw law;
	gdouble         rate;
};

typedef struct _LrgConditionLayerKind LrgConditionLayerKind;

/**
 * LrgConditionLayerKind:
 * @name: lower case, with dashes
 * @precision: the step it is saved and sent in, kg/m2
 * @moisture: kg of water that must dry off a kilogram of it until it is dry
 * @wash: share of it that a kilogram of rain on a square metre takes while it is wet
 * @wash_dry: the same once it has dried
 * @seal: kg/m2 of it that keep water and air from what is below; 0: it never does
 *
 * Something that can lie on things.
 *
 * Since: 0.38
 */
struct _LrgConditionLayerKind
{
	const gchar *name;
	gdouble      precision;
	gdouble      moisture;
	gdouble      wash;
	gdouble      wash_dry;
	gdouble      seal;
};

/**
 * LRG_CONDITION_ERROR:
 *
 * Error domain of the conditions of things.
 *
 * Since: 0.38
 */
#define LRG_CONDITION_ERROR (lrg_condition_error_quark ())

/**
 * LrgConditionError:
 * @LRG_CONDITION_ERROR_INVALID: a channel, a layer or a shape that makes no sense
 * @LRG_CONDITION_ERROR_FULL: there is no room for another kind, or in a save for all that
 *   is remembered
 * @LRG_CONDITION_ERROR_CORRUPT: data that was not written by this, or is broken
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_CONDITION_ERROR_INVALID,
	LRG_CONDITION_ERROR_FULL,
	LRG_CONDITION_ERROR_CORRUPT
} LrgConditionError;

LRG_AVAILABLE_IN_ALL
GQuark lrg_condition_error_quark (void);

#define LRG_TYPE_CONDITION_KINDS (lrg_condition_kinds_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgConditionKinds, lrg_condition_kinds, LRG, CONDITION_KINDS, GObject)

/**
 * lrg_condition_kinds_new:
 *
 * The built-in channels (`temperature`, `water`, `rust`, `wear`, `char`, `rot`,
 * `dent`, `crack`) and layers (`dust`, `mud`, `blood`, `paint`, `oil`, `soot`,
 * `salt`).
 *
 * Returns: (transfer full): a new #LrgConditionKinds
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgConditionKinds * lrg_condition_kinds_new (void);

/**
 * lrg_condition_kinds_add_channel:
 * @self: an #LrgConditionKinds
 * @channel: what to add; it is copied
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy): for
 *   %LRG_CONDITION_LAW_CUSTOM
 * @user_data: for @func
 * @destroy: (nullable): frees @user_data
 * @error: return location for a #GError
 *
 * Adds a channel, or changes the one of that name.  Things that exist keep what
 * they have.  Add all of them before things are made or loaded.
 *
 * Returns: its number, -1 with @error set when it makes no sense
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gint lrg_condition_kinds_add_channel (LrgConditionKinds          *self,
                                      const LrgConditionChannel  *channel,
                                      LrgConditionLawFunc         func,
                                      gpointer                    user_data,
                                      GDestroyNotify              destroy,
                                      GError                    **error);

/**
 * lrg_condition_kinds_add_liquid:
 * @self: an #LrgConditionKinds
 * @liquid: one of lrg_liquid_list_presets()
 * @error: return location for a #GError
 *
 * Adds a channel for being wet with that liquid, named as it is.  It soaks as water
 * does and dries by its own vapour (#LrgVolatility); oil never does.
 *
 * Returns: its number, -1 with @error set
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gint lrg_condition_kinds_add_liquid (LrgConditionKinds  *self,
                                     const gchar        *liquid,
                                     GError            **error);

/**
 * lrg_condition_kinds_add_layer:
 * @self: an #LrgConditionKinds
 * @layer: what to add; it is copied
 * @error: return location for a #GError
 *
 * Adds a kind of layer, or changes the one of that name.
 *
 * Returns: its number, -1 with @error set when it makes no sense
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gint lrg_condition_kinds_add_layer (LrgConditionKinds            *self,
                                    const LrgConditionLayerKind  *layer,
                                    GError                      **error);

/**
 * lrg_condition_kinds_find_channel:
 * @self: an #LrgConditionKinds
 * @name: a name
 *
 * Returns: the number of that channel, -1 when there is none
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gint lrg_condition_kinds_find_channel (LrgConditionKinds *self,
                                       const gchar       *name);

/**
 * lrg_condition_kinds_find_layer:
 * @self: an #LrgConditionKinds
 * @name: a name
 *
 * Returns: the number of that kind of layer, -1 when there is none
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gint lrg_condition_kinds_find_layer (LrgConditionKinds *self,
                                     const gchar       *name);

/**
 * lrg_condition_kinds_get_channel:
 * @self: an #LrgConditionKinds
 * @channel: a number
 *
 * Returns: (transfer none) (nullable): what it is, %NULL past the last one
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const LrgConditionChannel * lrg_condition_kinds_get_channel (LrgConditionKinds *self,
                                                             guint              channel);

/**
 * lrg_condition_kinds_get_layer:
 * @self: an #LrgConditionKinds
 * @layer: a number
 *
 * Returns: (transfer none) (nullable): what it is, %NULL past the last one
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const LrgConditionLayerKind * lrg_condition_kinds_get_layer (LrgConditionKinds *self,
                                                             guint              layer);

G_END_DECLS
