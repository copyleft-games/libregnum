/* lrg-impact-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the materials of LrgImpact are, for those who look for the nearest.
 */

#pragma once

#include "lrg-impact.h"

G_BEGIN_DECLS

/* E in Pa, density in kg/m3, hardness in Pa, loss factor */
G_GNUC_INTERNAL
void _lrg_impact_material_get_numbers (LrgImpactMaterial  material,
                                       gdouble           *out);

/* A thing that is hit or hits, by what it is made of (LrgMadeOf) and its sizes. */
typedef struct
{
	LrgImpactMaterial nearest;       /* of the fourteen, for what the library does not say */
	gdouble           stiffness;     /* Pa, as one presses on it: across the grain */
	gdouble           along;         /* Pa, along a bar of it */
	gdouble           density;       /* kg/m3 */
	gdouble           hardness;      /* Pa */
	gdouble           loss;
	gdouble           sheet;         /* kg/m2 of its wall, or of all of it when it is solid */
	gdouble           bends;         /* N m of the same */
	gdouble           wall;          /* m, of what is hollow; 0: solid */
	gdouble           side[3];       /* m, the longest first; 0: not known */
	gdouble           into_boards;   /* share of a blow on a box that makes its boards swing */
} ImpactStuff;

/* Makes of @impact what a body of @stuff is: a box of boards, a plate, a bar or a lump. */
G_GNUC_INTERNAL
void     _lrg_impact_shape              (LrgImpact         *impact,
                                         const ImpactStuff *stuff);

/* lrg_impact_synthesize() with what is known of the two; each may be NULL. */
G_GNUC_INTERNAL
gfloat * _lrg_impact_synthesize_of      (const LrgImpact   *impact,
                                         const ImpactStuff *body,
                                         const ImpactStuff *surface,
                                         guint             *out_n_samples);
/* and how much work that is, in samples */
G_GNUC_INTERNAL
guint    _lrg_impact_count_samples_of   (const LrgImpact   *impact,
                                         const ImpactStuff *body,
                                         const ImpactStuff *surface);

G_END_DECLS
