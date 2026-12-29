/* lrg-air-convolver-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Convolution with long responses while they change: uniform partitions, in
 * the frequency domain, one input and three outputs (what comes first, from
 * one direction, and the rest for the left and the right ear).  A filter is
 * made on any thread; the convolver runs on the audio thread and neither
 * allocates nor frees.
 */

#pragma once

#include <glib.h>

#if defined (__GNUC__) && !defined (__clang__) && defined (__x86_64__) && defined (__GLIBC__)
/* twice, and the one the processor is good for is taken */
#define AIR_HOT __attribute__ ((optimize ("O3"), target_clones ("arch=x86-64-v3", "default")))
#elif defined (__GNUC__) && !defined (__clang__)
#define AIR_HOT __attribute__ ((optimize ("O3")))
#else
#define AIR_HOT
#endif

G_BEGIN_DECLS

#define AIR_BLOCK 256u                     /* samples */
#define AIR_BINS  (AIR_BLOCK + 8u)         /* of a spectrum, padded */

/* A real Fourier transform of a power of two, 32 to 2^20 samples. */
typedef struct _AirFft AirFft;

G_GNUC_INTERNAL AirFft * _lrg_air_fft_new     (guint         size);
G_GNUC_INTERNAL void     _lrg_air_fft_free    (AirFft       *fft);
/* @re and @im have size / 2 + 1 values.  @work: 2 x size floats.  The inverse
 * of the forward transform is the input. */
G_GNUC_INTERNAL void     _lrg_air_fft_forward (const AirFft *fft,
                                               const gfloat *in,
                                               gfloat       *re,
                                               gfloat       *im,
                                               gfloat       *work);
G_GNUC_INTERNAL void     _lrg_air_fft_inverse (const AirFft *fft,
                                               const gfloat *re,
                                               const gfloat *im,
                                               gfloat       *out,
                                               gfloat       *work);

/* A response cut in blocks, as spectra. */
typedef struct
{
	guint   n_early;      /* blocks */
	guint   n_late;
	gfloat *data;         /* [n_early + 2 n_late][2][AIR_BINS] */
	gfloat  energy;       /* sum of squares of the late part, both ears */
} AirFilter;

G_GNUC_INTERNAL AirFilter * _lrg_air_filter_new  (const gfloat *early,
                                                  guint         n_early,
                                                  const gfloat *left,
                                                  const gfloat *right,
                                                  guint         n_late,
                                                  guint         max_blocks);
G_GNUC_INTERNAL void        _lrg_air_filter_free (AirFilter    *filter);

typedef struct _AirConvolver AirConvolver;

G_GNUC_INTERNAL AirConvolver * _lrg_air_convolver_new     (guint         max_blocks);
/* The filters are not freed. */
G_GNUC_INTERNAL void           _lrg_air_convolver_free    (AirConvolver *self);
/* Goes over to @filter (or silence, %NULL) in @blocks blocks.  Returns the
 * filter that is no longer used, if there is one now; while a change is
 * going on, _lrg_air_convolver_is_busy(), there must be no other. */
G_GNUC_INTERNAL void           _lrg_air_convolver_change  (AirConvolver *self,
                                                           AirFilter    *filter,
                                                           guint         blocks);
G_GNUC_INTERNAL gboolean       _lrg_air_convolver_is_busy (AirConvolver *self);
/* The one that was faded out, once. */
G_GNUC_INTERNAL AirFilter    * _lrg_air_convolver_steal   (AirConvolver *self);
/* AIR_BLOCK samples in, added to the outputs.  Returns FALSE when it did
 * nothing: no sound in it any more. */
G_GNUC_INTERNAL gboolean       _lrg_air_convolver_run     (AirConvolver *self,
                                                           const gfloat *in,
                                                           gfloat       *early,
                                                           gfloat       *left,
                                                           gfloat       *right);
G_GNUC_INTERNAL void           _lrg_air_convolver_clear   (AirConvolver *self);
/* Frees the filters it plays; only when nothing runs it any more. */
G_GNUC_INTERNAL void           _lrg_air_convolver_forget  (AirConvolver *self);

G_END_DECLS
