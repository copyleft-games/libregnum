/* lrg-firmness-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How hard one thing is against another: the pressure at which each gives way where
 * they touch.  Whoever has two materials that press on each other asks here, so that a
 * hammer on a nail and a bullet on a plate go by the same numbers.
 */

#pragma once

#include "lrg-failure-ways-private.h"

G_BEGIN_DECLS

/* it bends or flows before it breaks */
G_GNUC_INTERNAL
gboolean _lrg_firmness_is_ductile (const FailureStuff *stuff);
/* it breaks without a warning: glass, stone, ice, cast iron */
G_GNUC_INTERNAL
gboolean _lrg_firmness_is_brittle (const FailureStuff *stuff);
/* it stretches so far that nothing stays: rubber */
G_GNUC_INTERNAL
gboolean _lrg_firmness_is_springy (const FailureStuff *stuff);

/* Pa on the face between two things at which this one gives way.  @width: m of it across
 * the blow; @radius: m of the face they touch with.  As wide as the face it flows like a
 * post that is pressed; @narrow times as wide what is round it holds it, and it takes its
 * hardness.  @rate: 1/s, how fast it is strained.  G_MAXDOUBLE for what springs back. */
G_GNUC_INTERNAL
gdouble _lrg_firmness_get_pressure (const LrgFailureCase *about,
                                    const FailureStuff   *stuff,
                                    gdouble               width,
                                    gdouble               radius,
                                    gdouble               narrow,
                                    gdouble               rate);

/* 1/Pa: how much it gives where it is touched, (1 - nu^2) / E.  Those of two add up. */
G_GNUC_INTERNAL
gdouble _lrg_firmness_get_compliance (const FailureStuff *stuff);

G_END_DECLS
