/* lrg-sofa-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What there is in a SOFA file (AES69) of head-related impulse responses.
 * Internal: LrgHrtf reads such files with it.
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

typedef struct
{
	/* attributes of the file; %NULL when it has none of the kind */
	gchar   *conventions;          /* "SimpleFreeFieldHRIR" */
	gchar   *data_type;            /* "FIR" */
	gchar   *database;
	gchar   *listener;
	gchar   *license;
	gchar   *organization;

	guint    n_measurements;       /* M */
	guint    n_receivers;          /* R */
	guint    n_emitters;           /* E */
	guint    n_samples;            /* N */

	/* everything that follows is as long as it says, not as M, R and N ask */
	gfloat  *responses;            /* [M][R][N] */
	gsize    n_responses;
	gfloat  *delays;               /* samples, [1 or M][R] */
	gsize    n_delays;
	gfloat  *rates;
	gsize    n_rates;
	gfloat  *sources;              /* [1 or M][3] */
	gsize    n_sources;
	gfloat  *receivers;            /* [R][3][...] */
	gsize    n_receiver_values;
	gfloat  *view;
	gsize    n_view;
	gfloat  *up;
	gsize    n_up;
	gboolean sources_spherical;    /* degrees, degrees, metres */
	gboolean receivers_spherical;
	gboolean view_spherical;
} LrgSofa;

/* Reads @data, which may be anything.  %NULL and why in @problem (static) when
 * it is no SOFA file or a damaged one. */
G_GNUC_INTERNAL LrgSofa * _lrg_sofa_read (const guint8  *data,
                                          gsize          size,
                                          const gchar  **problem);
G_GNUC_INTERNAL void      _lrg_sofa_free (LrgSofa       *sofa);

G_END_DECLS
