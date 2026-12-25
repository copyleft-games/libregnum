/* lrg-made-of.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMadeOf: what one thing is made of, layer by layer, with its sizes and the state it
 * is in, and the older descriptions of the modules filled from that.  In a level it is
 * the "made-of" of an LrgWeightComponent; there is no other place to say it:
 *
 *   {type: weight3d, props: {made-of: "plaster 12 mm, brick"}}
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-substance.h"
#include "../air/lrg-air-material.h"
#include "../audio/lrg-foley.h"
#include "../depth/lrg-hull-wall.h"
#include "../destruction/lrg-destruction-material.h"
#include "../destruction/lrg-fire-profile.h"
#include "../graphics/lrg-material.h"
#include "../world3d/lrg-entity3d.h"

G_BEGIN_DECLS

/**
 * LrgMadeOf:
 *
 * What a thing is made of.  It does not change, but for its state
 * (lrg_made_of_set_state()).
 *
 * Since: 0.36
 */
typedef struct _LrgMadeOf LrgMadeOf;

LRG_AVAILABLE_IN_ALL
GType lrg_made_of_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_MADE_OF (lrg_made_of_get_type ())

/**
 * lrg_made_of_new:
 * @text: materials from the outside in, as #LrgWeightComponent:made-of has them:
 *   "pine 20 mm", "plaster 12 mm, brick"
 * @through: m from one side of the thing to the other, the short way; 0 when it is not
 *   known: then the layers alone say it
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): it, %NULL with @error set when the text cannot be
 *   read or nobody knows any of the materials
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgMadeOf * lrg_made_of_new (const gchar  *text,
                             gdouble       through,
                             GError      **error);

/**
 * lrg_made_of_find:
 * @entity: a thing in a level
 *
 * What an #LrgWeightComponent of it says, else its #LrgFailureComponent, else what
 * stands above it in the tree says; with its sizes, and with the state it is in.  It
 * is the same whether anything is switched on or not.
 *
 * Returns: (transfer full) (nullable): it, or %NULL when nobody says anything
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgMadeOf * lrg_made_of_find (LrgEntity3D *entity);

/**
 * lrg_made_of_find_for:
 * @entity: a thing in a level
 * @part: a part of the material system: "breaking", "heat", "sound"
 *
 * What a module calls before it takes its numbers from the material.  While nothing is
 * switched on anywhere it costs next to nothing.
 *
 * Returns: (transfer full) (nullable): lrg_made_of_find(), or %NULL when @part is off
 *   for @entity
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgMadeOf * lrg_made_of_find_for (LrgEntity3D *entity,
                                  const gchar *part);

/**
 * lrg_made_of_ref:
 * @self: an #LrgMadeOf
 *
 * Returns: (transfer full): @self
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgMadeOf * lrg_made_of_ref (LrgMadeOf *self);

/**
 * lrg_made_of_unref:
 * @self: (transfer full) (nullable): an #LrgMadeOf
 *
 * Lets go of it.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_made_of_unref (LrgMadeOf *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgMadeOf, lrg_made_of_unref)

/**
 * lrg_made_of_get_text:
 * @self: an #LrgMadeOf
 *
 * Returns: the words it was made from
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_made_of_get_text (LrgMadeOf *self);

/**
 * lrg_made_of_get_outside:
 * @self: an #LrgMadeOf
 *
 * Returns: (transfer none): the material one sees and touches
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSubstance * lrg_made_of_get_outside (LrgMadeOf *self);

/**
 * lrg_made_of_get_main:
 * @self: an #LrgMadeOf
 *
 * Returns: (transfer none): the material that carries it: the layer that holds most when
 *   it is pulled
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSubstance * lrg_made_of_get_main (LrgMadeOf *self);

/**
 * lrg_made_of_get_n_layers:
 * @self: an #LrgMadeOf
 *
 * Returns: how many layers there are from one side to the other; air between them is none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_made_of_get_n_layers (LrgMadeOf *self);

/**
 * lrg_made_of_get_layer:
 * @self: an #LrgMadeOf
 * @index: from 0, from the front to the back
 * @out_thickness: (out) (optional): m, less what is gone of it
 * @out_gap: (out) (optional): m of air before it
 *
 * Returns: (transfer none) (nullable): its material, %NULL past the last
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSubstance * lrg_made_of_get_layer (LrgMadeOf *self,
                                      guint      index,
                                      gdouble   *out_thickness,
                                      gdouble   *out_gap);

/**
 * lrg_made_of_get_thickness:
 * @self: an #LrgMadeOf
 *
 * Returns: m of solid from one side to the other, less what is gone, without air
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_made_of_get_thickness (LrgMadeOf *self);

/**
 * lrg_made_of_get_area_mass:
 * @self: an #LrgMadeOf
 *
 * Returns: kg by square metre of it, with the water in it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_made_of_get_area_mass (LrgMadeOf *self);

/**
 * lrg_made_of_set_state:
 * @self: an #LrgMadeOf nobody else has
 * @temperature: K
 * @wetness: kg of water by kg of the dry thing
 * @lost: m that rust, wear or fire took off each side
 *
 * Says what it has been through; all that follows from it is worked out for that.  What
 * is no number changes nothing.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_made_of_set_state (LrgMadeOf *self,
                            gdouble    temperature,
                            gdouble    wetness,
                            gdouble    lost);

/**
 * lrg_made_of_get_state:
 * @self: an #LrgMadeOf
 * @out_temperature: (out) (optional): K
 * @out_wetness: (out) (optional): kg/kg
 * @out_lost: (out) (optional): m
 *
 * Reads its state.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_made_of_get_state (LrgMadeOf *self,
                            gdouble   *out_temperature,
                            gdouble   *out_wetness,
                            gdouble   *out_lost);

/**
 * lrg_made_of_get_sound_loss:
 * @self: an #LrgMadeOf
 * @frequency: Hz, the middle of an octave
 *
 * How much quieter it is behind a wall of it.  Below half the pitch at which waves in the
 * wall run as fast as sound in air it goes by mass, above that pitch by stiffness and
 * loss too, and between them along a line (Sharp's method, in Bies, Hansen and Howard,
 * Engineering Noise Control, 7.2.4).  Two leaves with wool between them are one below
 * their resonance and add up above it (there, 7.2.6); with nothing but air between them,
 * as in a box, they count as if they lay on each other.  Studs and ties that join them are
 * not known here, and neither is what leaks round the edges.
 *
 * Returns: dB, 0 or more
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_made_of_get_sound_loss (LrgMadeOf *self,
                                    gdouble    frequency);

/**
 * lrg_made_of_make_air_material:
 * @self: an #LrgMadeOf
 * @otherwise: (nullable): what there was before
 * @sound: whether it swallows, scatters and lets through sound by the material
 * @warmth: whether it holds and passes on warmth by it
 *
 * Returns: (transfer full): a wall of it for an #LrgAirGrid, with the numbers of
 *   @otherwise where nothing was asked for
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirMaterial * lrg_made_of_make_air_material (LrgMadeOf      *self,
                                                LrgAirMaterial *otherwise,
                                                gboolean        sound,
                                                gboolean        warmth);

/**
 * lrg_made_of_make_destruction_material:
 * @self: an #LrgMadeOf
 *
 * That of lrg_made_of_get_main(), as warm and wet as it is, with the weight of all
 * layers.  What is hollow, or thinner than it was, bears by the share of it that is
 * there.
 *
 * Returns: (transfer full): what a destructible of it is made of
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionMaterial * lrg_made_of_make_destruction_material (LrgMadeOf *self);

/**
 * lrg_made_of_make_fire_profile:
 * @self: an #LrgMadeOf
 *
 * That of the layer with most to burn in it, or of the outermost when none burns or when
 * plaster, gypsum or stone keep the heat from what is behind them.  Wet
 * things burn more slowly and pass fire on more slowly, and from 0.3 kg of water by kg on,
 * with what is always in wood, not at all (Rothermel, The spread of fire in wildland
 * fuels, 1972).
 *
 * Returns: (transfer full): how it burns
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgFireProfile * lrg_made_of_make_fire_profile (LrgMadeOf *self);

/**
 * lrg_made_of_fill_hull_material:
 * @self: an #LrgMadeOf
 * @out: (out caller-allocates): the material to fill
 *
 * That of lrg_made_of_get_main(), as warm and wet as it is, for plates and shells.
 *
 * Returns: %FALSE when one of the strengths is not known, with mild steel in @out
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_made_of_fill_hull_material (LrgMadeOf       *self,
                                         LrgHullMaterial *out);

/**
 * lrg_made_of_make_look:
 * @self: an #LrgMadeOf
 *
 * Colour, roughness and metalness for a new thing nobody has given a look: a beginning,
 * and all there is to it.  Nothing in a level is painted by itself.
 *
 * Returns: (transfer full): a material to draw it with
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgMaterial * lrg_made_of_make_look (LrgMadeOf *self);

/**
 * lrg_made_of_get_footstep:
 * @self: an #LrgMadeOf of a floor
 *
 * Returns: the footstep of #LrgFoleyKind that is nearest to a step on it, as wet as it is
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgFoleyKind lrg_made_of_get_footstep (LrgMadeOf *self);

G_END_DECLS
