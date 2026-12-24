/* lrg-air-immersion-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is left of the sound when the head goes under: less of each octave, and
 * the same at both ears.  Private.
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

#define AIR_IMMERSION_BANDS  8
#define AIR_IMMERSION_SHELVES (AIR_IMMERSION_BANDS - 1)

typedef struct
{
	gfloat asked[AIR_IMMERSION_BANDS];        /* of the game */

	/* set by the game, read by the audio thread, each whole by itself */
	gint   share;                             /* ten-thousandths */
	gint   gains[AIR_IMMERSION_BANDS];        /* hundredths of a decibel */

	/* the audio thread's */
	gfloat wet;
	gfloat base;
	gint   known[AIR_IMMERSION_BANDS];
	guint  rate;
	gfloat b0[AIR_IMMERSION_SHELVES];
	gfloat b1[AIR_IMMERSION_SHELVES];
	gfloat a1[AIR_IMMERSION_SHELVES];
	gfloat last[AIR_IMMERSION_SHELVES];
} AirImmersion;

/* From the thread of the game: how much of the head is under, 0 to 1, and what
 * is left there of the pressure in the octaves from 63 Hz to 8 kHz. */
G_GNUC_INTERNAL void _lrg_air_immersion_set (AirImmersion *self,
                                             gfloat        share,
                                             const gfloat *gains);

/* On the audio thread.  Out of the liquid it does nothing at all. */
G_GNUC_INTERNAL void _lrg_air_immersion_run (AirImmersion *self,
                                             gfloat       *samples,
                                             guint         n,
                                             guint         channels,
                                             guint         rate);

G_END_DECLS
