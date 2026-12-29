/* lrg-body-build.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../physics/lrg-ragdoll.h"
#include "lrg-handling.h"

G_BEGIN_DECLS

#define LRG_TYPE_BODY_BUILD (lrg_body_build_get_type ())

typedef struct _LrgBodyBuild LrgBodyBuild;

/**
 * LrgBodyBuild:
 * @height: m
 * @mass: kg, without what they carry
 * @female: 0 for a man, 1 for a woman, or in between
 * @belly: how much of what they weigh more or less than a mean body sits in the trunk, times
 *   what it is in people; 1 as measured
 * @hips: the same for thighs and shanks
 * @shoulders: the same for arms and head, and within the trunk for the chest
 * @muscle: how much of what they weigh more is muscle: 0 as much as in people of that
 *   weight, 1 all of it
 *
 * How somebody is built: how heavy each part of them is, how thick, and how strong they are.
 * The mean body has a body mass index of 24.2, 75 kg at 1.76 m.  Nothing of it is for
 * medical use.
 *
 * Since: 0.45
 */
struct _LrgBodyBuild
{
	gdouble height;
	gdouble mass;
	gdouble female;
	gdouble belly;
	gdouble hips;
	gdouble shoulders;
	gdouble muscle;
};

LRG_AVAILABLE_IN_ALL
GType lrg_body_build_get_type (void) G_GNUC_CONST;

/**
 * lrg_body_build_init:
 * @self: (out caller-allocates): to fill in
 * @height: m
 * @mass: kg
 * @female: 0 for a man, 1 for a woman, or in between
 *
 * Somebody of that height and weight as people are.
 *
 * Returns: %FALSE when height or mass are none of a body's; @self is then the mean one
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_body_build_init (LrgBodyBuild *self,
                              gdouble       height,
                              gdouble       mass,
                              gdouble       female);

/**
 * lrg_body_build_copy:
 * @self: a build
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgBodyBuild * lrg_body_build_copy (const LrgBodyBuild *self);

/**
 * lrg_body_build_free:
 * @self: (transfer full): a build
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_body_build_free (LrgBodyBuild *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgBodyBuild, lrg_body_build_free)

/**
 * lrg_body_build_get_mean_mass:
 * @height: m
 *
 * Returns: kg of a mean body of that height
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_body_build_get_mean_mass (gdouble height);

/**
 * lrg_body_build_get_fat_free_mass:
 * @self: a build
 *
 * Returns: kg of all that is no fat (Janmahasatian et al. 2005), and more with muscle
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_body_build_get_fat_free_mass (const LrgBodyBuild *self);

/**
 * lrg_body_build_get_muscle_mass:
 * @self: a build
 *
 * What #LrgLivingBody:body-mass wants: strength goes with what is no fat, and not with the
 * weight.  Obese men had 16 to 20 per cent more torque in their knees than lean ones, and a
 * third less for each kg (Maffiuletti et al. 2007).
 *
 * Returns: kg of the mean body whose muscles are as strong
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_body_build_get_muscle_mass (const LrgBodyBuild *self);

/**
 * lrg_body_build_get_segment_mass:
 * @self: a build
 * @segment: a part of the body
 *
 * Returns: kg of one of them
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_body_build_get_segment_mass (const LrgBodyBuild *self,
                                         LrgBodySegment      segment);

/**
 * lrg_body_build_get_thickness:
 * @self: a build
 * @segment: a part of the body
 *
 * Returns: how thick it is, times that of the mean body of that height
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_body_build_get_thickness (const LrgBodyBuild *self,
                                      LrgBodySegment      segment);

/**
 * lrg_physics_asset_set_person_build:
 * @self: the parts of a ragdoll, as thick as those of a mean body
 * @build: how the person is built
 *
 * Gives each part the weight and the thickness it has in somebody of that build.  For the
 * mean body it is lrg_physics_asset_set_person_mass().  Not twice: thickness adds up.
 *
 * Returns: %FALSE, and nothing is changed, when a bone cannot be told
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_physics_asset_set_person_build (LrgPhysicsAsset    *self,
                                             const LrgBodyBuild *build);

G_END_DECLS
