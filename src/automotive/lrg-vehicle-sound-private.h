/* lrg-vehicle-sound-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the sounds of a vehicle share: numbers handed to the audio thread, noise, and
 * things that ring when they are hit.
 */

#pragma once

#include <math.h>

#include <glib.h>

G_BEGIN_DECLS

/* Both sounds are worked out in blocks of this many samples whatever is asked for, so
 * the samples do not hang on how many are fetched at a time. */
#define SOUND_BLOCK 64u
#define SOUND_TAU   (2.0f * (gfloat) G_PI)

typedef union
{
	gfloat f;
	gint   i;
} SoundBits;

/* A number for the audio thread; what is no number is @otherwise. */
static inline void
sound_put (gint  *to,
           gfloat v,
           gfloat low,
           gfloat high,
           gfloat otherwise)
{
	SoundBits b;

	b.f = isfinite (v) ? CLAMP (v, low, high) : otherwise;
	g_atomic_int_set (to, b.i);
}

static inline gfloat
sound_get (gint *from)
{
	SoundBits b;

	b.i = g_atomic_int_get (from);
	return b.f;
}

/* -1 to 1, xorshift */
static inline gfloat
sound_random (guint32 *state)
{
	*state ^= *state << 13;
	*state ^= *state >> 17;
	*state ^= *state << 5;
	return (gfloat) *state * (2.0f / 4294967296.0f) - 1.0f;
}

/* 0 to 1 without corners */
static inline gfloat
sound_ease (gfloat x)
{
	x = CLAMP (x, 0.0f, 1.0f);
	return x * x * (3.0f - 2.0f * x);
}

static inline gfloat
sound_pascal (gfloat decibel)
{
	return 2e-5f * powf (10.0f, decibel / 20.0f);
}

static inline gfloat
sound_decibel (gfloat pascal)
{
	return pascal > 2e-5f ? 20.0f * log10f (pascal / 2e-5f) : 0.0f;
}

/* Something that rings: y = c y1 - d y2 + x */
typedef struct
{
	gfloat c;
	gfloat d;
	gfloat y1;
	gfloat y2;
	gfloat sine;
} SoundRing;

/* @seconds until a third (1/e) is left of it. What it already does goes on. */
static inline void
sound_ring_tune (SoundRing *ring,
                 gfloat     hertz,
                 gfloat     seconds,
                 gfloat     rate)
{
	const gfloat w = SOUND_TAU * MIN (hertz, 0.42f * rate) / rate;
	const gfloat r = expf (-1.0f / MAX (seconds * rate, 1.0f));

	ring->c = 2.0f * r * cosf (w);
	ring->d = r * r;
	ring->sine = sinf (w);
}

/* One sample; a @hit of 1 rings with an amplitude of 1. */
static inline gfloat
sound_ring_step (SoundRing *ring,
                 gfloat     hit)
{
	const gfloat y = ring->c * ring->y1 - ring->d * ring->y2 + hit * ring->sine;

	ring->y2 = ring->y1;
	ring->y1 = y;
	return y;
}

G_END_DECLS
