/* lrg-condition-look.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a thing that is wet, dirty, rusty or charred looks like: a coat over its own look,
 * spot by spot.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-condition.h"
#include "lrg-condition-component.h"
#include "lrg-substance.h"
#include "lrg-wound-settings.h"

G_BEGIN_DECLS

#define LRG_TYPE_CONDITION_LOOK (lrg_condition_look_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_condition_look_get_type (void) G_GNUC_CONST;

/**
 * LrgConditionShows:
 * @LRG_CONDITION_SHOWS_NOTHING: nothing
 * @LRG_CONDITION_SHOWS_WATER: what is in it
 * @LRG_CONDITION_SHOWS_LAYERS: what lies on it: dust, mud, blood, oil, soot, salt
 * @LRG_CONDITION_SHOWS_RUST: rust, and its streaks
 * @LRG_CONDITION_SHOWS_CHAR: char
 * @LRG_CONDITION_SHOWS_FILM: water that stands on it
 * @LRG_CONDITION_SHOWS_ALL: all of these
 *
 * Which part of a condition is to be seen.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_CONDITION_SHOWS_NOTHING = 0,
	LRG_CONDITION_SHOWS_WATER   = 1 << 0,
	LRG_CONDITION_SHOWS_LAYERS  = 1 << 1,
	LRG_CONDITION_SHOWS_RUST    = 1 << 2,
	LRG_CONDITION_SHOWS_CHAR    = 1 << 3,
	LRG_CONDITION_SHOWS_FILM    = 1 << 4,
	LRG_CONDITION_SHOWS_ALL     = 31
} LrgConditionShows;

LRG_AVAILABLE_IN_ALL
GType lrg_condition_shows_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CONDITION_SHOWS (lrg_condition_shows_get_type ())

typedef struct _LrgConditionLook LrgConditionLook;

/**
 * LrgConditionLook:
 * @color: (array fixed-size=4): red, green and blue as on a screen, and how much of what
 *   is below it hides, all 0 to 1
 * @roughness: 0 to 1
 * @metallic: 0 to 1
 *
 * A coat over the look of a thing.
 *
 * Since: 0.38
 */
struct _LrgConditionLook
{
	gfloat color[4];
	gfloat roughness;
	gfloat metallic;
};

/**
 * lrg_condition_look_copy:
 * @self: an #LrgConditionLook
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgConditionLook * lrg_condition_look_copy (const LrgConditionLook *self);

/**
 * lrg_condition_look_free:
 * @self: (nullable): an #LrgConditionLook
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_look_free (LrgConditionLook *self);

/**
 * lrg_condition_look_put:
 * @self: an #LrgConditionLook
 * @color: (array fixed-size=3): as on a screen
 * @hides: how much of what is below it, 0 to 1
 * @roughness: 0 to 1
 *
 * Puts one more coat over it.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_look_put (LrgConditionLook *self,
                             const gfloat     *color,
                             gdouble           hides,
                             gdouble           roughness);

/**
 * lrg_condition_look_init:
 * @self: (out caller-allocates): an #LrgConditionLook
 * @condition: what a thing has been through
 * @substance: (nullable): what it is made of, for the colour of its rust and how much it
 *   drinks
 * @cell: a spot of its surface
 * @shows: what is to be seen
 *
 * What it looks like at a spot: wet is darker and shines, by how much of the upper three
 * tenths of a millimetre is full; rust has the colours of its material; char is black.
 * How much of each hides what is below is a guess for all of them.  Of a condition that is
 * kept in one record, as it is far away, it gives the mean over the thing: a stain on a
 * tenth of it hides a tenth.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_look_init (LrgConditionLook   *self,
                              const LrgCondition *condition,
                              LrgSubstance       *substance,
                              guint               cell,
                              LrgConditionShows   shows);

/**
 * lrg_condition_look_init_with_blood:
 * @self: (out caller-allocates): an #LrgConditionLook
 * @condition: what a thing has been through
 * @substance: (nullable): what it is made of
 * @cell: a spot of its surface
 * @shows: what is to be seen
 * @blood: (nullable): settings of wounds, for the colour of blood
 *
 * Like lrg_condition_look_init(), and the layer `blood` has the colour lrg_blood_get_color()
 * gives it with those settings: another colour is another colour on things too, and at the
 * level "none", or with "dust" for its colour, there is no blood on them to be seen.  `condition3d` does this with the
 * settings of its level.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_look_init_with_blood (LrgConditionLook   *self,
                                         const LrgCondition *condition,
                                         LrgSubstance       *substance,
                                         guint               cell,
                                         LrgConditionShows   shows,
                                         LrgWoundSettings   *blood);

/**
 * LrgConditionPaintFunc:
 * @component: whose thing it is
 * @condition: what it has been through
 * @cell: a spot of its surface
 * @look: what it would look like there; to be changed
 * @user_data: the data given with it
 *
 * Has the last word on what a spot looks like.  It only looks: nothing can happen to
 * @component while it does, and what is set on it counts when the picture is done.
 *
 * Since: 0.38
 */
typedef void (*LrgConditionPaintFunc) (LrgConditionComponent *component,
                                       const LrgCondition    *condition,
                                       guint                  cell,
                                       LrgConditionLook      *look,
                                       gpointer               user_data);

/**
 * lrg_condition_component_set_painter:
 * @self: an #LrgConditionComponent
 * @paint: (nullable) (scope notified) (closure user_data) (destroy destroy): the
 *   function, %NULL for none
 * @user_data: data for @paint
 * @destroy: (nullable): frees @user_data
 *
 * Changes what the thing looks like where its condition is shown
 * (#LrgConditionComponent:shows): layers and channels of a game's own, or another law of
 * ageing, whose colours are read by spot.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_component_set_painter (LrgConditionComponent *self,
                                          LrgConditionPaintFunc  paint,
                                          gpointer               user_data,
                                          GDestroyNotify         destroy);

/**
 * lrg_condition_component_look_at:
 * @self: an #LrgConditionComponent
 * @position: (array fixed-size=3): a place, in the world
 * @look: (out caller-allocates): what its condition makes of it there
 *
 * Asks what is shown at the spot next to a place, with the painter's word on it.
 *
 * Returns: %FALSE when nothing of it is shown
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_condition_component_look_at (LrgConditionComponent *self,
                                          const gfloat          *position,
                                          LrgConditionLook      *look);

G_END_DECLS
