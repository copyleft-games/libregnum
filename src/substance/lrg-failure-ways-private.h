/* lrg-failure-ways-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-failure-private.h"
#include "lrg-failure-settings-private.h"

/* a constant of the laws, as it is set for this case */
#define K(about, name) _lrg_failure_settings_k ((about)->settings, FAILURE_K_##name)

G_BEGIN_DECLS

/* the numbers most ways look at, with what follows from others where one is
 * missing */
typedef struct
{
	gdouble density;
	gdouble stiffness;
	gdouble poisson;
	gdouble yield;
	gdouble tensile;        /* without what is locked */
	gdouble compressive;
	gdouble hardness;
	gdouble toughness;
	gdouble stretch;        /* strain at break */
	gdouble grain;          /* strength along it by that across, 1 or more */
	gdouble fibres;         /* 1 for cloth and rope, else 0 */
	gdouble locked;         /* pressed in at its skin when it was made */
	gdouble pores;          /* share of it that is none */
	gdouble crumbling;      /* m, (toughness / tensile)^2 */
} FailureStuff;

G_GNUC_INTERNAL
void _lrg_failure_get_stuff (const LrgFailureCase *about,
                             FailureStuff         *out);
G_GNUC_INTERNAL
gdouble _lrg_failure_get_rate_factor (const LrgFailureCase *about,
                                      gdouble               rate);
G_GNUC_INTERNAL
gdouble _lrg_failure_get_cavity (const FailureStuff *stuff);
/* What it bears, Pa, of something small and fast that pushes or ploughs through it: for each
 * kind of material the law its hole goes by.  Stone: @stone (fc / MPa)^@power fc.
 * @out_crushes: it is crushed into its own pores or pushed aside whatever comes: wood,
 * sand, foam, not metal, stone and glass, on which what is softer flattens. */
G_GNUC_INTERNAL
gdouble _lrg_failure_get_bearing (const LrgFailureCase *about,
                                  gdouble               stone,
                                  gdouble               power,
                                  gboolean             *out_crushes);
G_GNUC_INTERNAL
gdouble _lrg_failure_get_dish (const FailureStuff *stuff,
                               gdouble             flow,
                               gdouble             thick,
                               gdouble             inner,
                               gdouble             wide,
                               gdouble             energy);
G_GNUC_INTERNAL
guint _lrg_failure_count_cracks (const LrgFailureCase *about,
                                 const FailureStuff *stuff,
                                 gdouble             thick,
                                 gdouble             speed);
/* the largest stress of a plate that is hit and does not break; @out_force: N */
/* N by metre in the middle of a plate */
G_GNUC_INTERNAL
gdouble _lrg_failure_get_plate_spring (const LrgFailureCase *about,
                                       const FailureStuff   *stuff);
/* Pa in the middle for each N on a spot of radius @spot */
G_GNUC_INTERNAL
gdouble _lrg_failure_get_plate_stress (const LrgFailureCase *about,
                                       const FailureStuff   *stuff,
                                       gdouble               spot);
G_GNUC_INTERNAL
gdouble _lrg_failure_get_blow_stress (const LrgFailureCase *about,
                                      const FailureStuff   *stuff,
                                      gdouble              *out_force);

G_GNUC_INTERNAL
gboolean _lrg_failure_way_bend (const LrgFailureCase *about,
                                LrgFailureMark       *mark,
                                gpointer              user_data);
G_GNUC_INTERNAL
gboolean _lrg_failure_way_press (const LrgFailureCase *about,
                                 LrgFailureMark       *mark,
                                 gpointer              user_data);
G_GNUC_INTERNAL
gboolean _lrg_failure_way_blast (const LrgFailureCase *about,
                                 LrgFailureMark       *mark,
                                 gpointer              user_data);
G_GNUC_INTERNAL
gboolean _lrg_failure_way_heat (const LrgFailureCase *about,
                                LrgFailureMark       *mark,
                                gpointer              user_data);
G_GNUC_INTERNAL
gboolean _lrg_failure_way_squeeze (const LrgFailureCase *about,
                                   LrgFailureMark       *mark,
                                   gpointer              user_data);

G_END_DECLS
