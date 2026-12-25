/* lrg-air-convolver.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Partitioned convolution: every block of the input is transformed once and
 * kept; the output is the sum of the last blocks, each times its part of the
 * response.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-convolver-private.h"

#if defined (__GNUC__) && !defined (__clang__) && defined (__x86_64__) && defined (__GLIBC__)
/* twice, and the one the processor is good for is taken */
#define AIR_HOT __attribute__ ((optimize ("O3"), target_clones ("arch=x86-64-v3", "default")))
#elif defined (__GNUC__) && !defined (__clang__)
#define AIR_HOT __attribute__ ((optimize ("O3")))
#else
#define AIR_HOT
#endif
#define AIR_ALONE __restrict__

/* ==========================================================================
 * Fourier transform
 * ========================================================================== */

struct _AirFft
{
	guint   size;        /* real samples */
	guint   half;        /* complex ones */
	gfloat *cosine;      /* of the complex transform: half values */
	gfloat *sine;
	gfloat *turn_cos;    /* that part the two halves: half + 1 */
	gfloat *turn_sin;
};

AirFft *
_lrg_air_fft_new (guint size)
{
	AirFft *fft = g_new0 (AirFft, 1);
	guint   i;

	g_return_val_if_fail (size >= 32 && (size & (size - 1u)) == 0, NULL);
	fft->size = size;
	fft->half = size / 2u;
	fft->cosine = g_new (gfloat, fft->half);
	fft->sine = g_new (gfloat, fft->half);
	fft->turn_cos = g_new (gfloat, fft->half + 1u);
	fft->turn_sin = g_new (gfloat, fft->half + 1u);
	for (i = 0; i < fft->half; i++)
	{
		fft->cosine[i] = (gfloat) cos (2.0 * G_PI * i / fft->half);
		fft->sine[i] = (gfloat) -sin (2.0 * G_PI * i / fft->half);
	}
	for (i = 0; i <= fft->half; i++)
	{
		fft->turn_cos[i] = (gfloat) cos (2.0 * G_PI * i / size);
		fft->turn_sin[i] = (gfloat) -sin (2.0 * G_PI * i / size);
	}
	return fft;
}

void
_lrg_air_fft_free (AirFft *fft)
{
	if (fft == NULL)
		return;
	g_free (fft->cosine);
	g_free (fft->sine);
	g_free (fft->turn_cos);
	g_free (fft->turn_sin);
	g_free (fft);
}

/* Stockham's method, radix 2: sorts itself.  @sign -1 for the inverse.  The
 * result is in @re and @im; @re2 and @im2 are used on the way. */
static AIR_HOT void
transform (const AirFft *fft,
           gfloat       *re,
           gfloat       *im,
           gfloat       *re2,
           gfloat       *im2,
           gfloat        sign)
{
	const guint n = fft->half;
	gfloat     *out_re = re;
	gfloat     *out_im = im;
	guint       groups;
	guint       length;

	for (groups = n / 2u, length = 1; groups >= 1; groups /= 2u, length *= 2u)
	{
		guint g;

		for (g = 0; g < groups; g++)
		{
			const gfloat                 c = fft->cosine[g * length];
			const gfloat                 s = sign * fft->sine[g * length];
			const gfloat *AIR_ALONE a_re = re + g * length;
			const gfloat *AIR_ALONE a_im = im + g * length;
			const gfloat *AIR_ALONE b_re = re + (g + groups) * length;
			const gfloat *AIR_ALONE b_im = im + (g + groups) * length;
			gfloat *AIR_ALONE      x_re = re2 + 2u * g * length;
			gfloat *AIR_ALONE      x_im = im2 + 2u * g * length;
			gfloat *AIR_ALONE      y_re = re2 + (2u * g + 1u) * length;
			gfloat *AIR_ALONE      y_im = im2 + (2u * g + 1u) * length;
			guint                        i;

			for (i = 0; i < length; i++)
			{
				const gfloat dr = a_re[i] - b_re[i];
				const gfloat di = a_im[i] - b_im[i];

				x_re[i] = a_re[i] + b_re[i];
				x_im[i] = a_im[i] + b_im[i];
				y_re[i] = dr * c - di * s;
				y_im[i] = dr * s + di * c;
			}
		}
		{
			gfloat *t = re;

			re = re2;
			re2 = t;
			t = im;
			im = im2;
			im2 = t;
		}
	}
	if (re != out_re)
	{
		memcpy (out_re, re, n * sizeof (gfloat));
		memcpy (out_im, im, n * sizeof (gfloat));
	}
}

static AIR_HOT void
forward (const AirFft *fft,
         const gfloat *in,
         gfloat       *re,
         gfloat       *im,
         gfloat       *work)
{
	const guint n = fft->half;
	guint       i;

	for (i = 0; i < n; i++)
	{
		re[i] = in[2u * i];
		im[i] = in[2u * i + 1u];
	}
	transform (fft, re, im, work, work + n, 1.0f);
	re[n] = re[0];
	im[n] = im[0];
	/* the even and the odd samples were one complex signal */
	for (i = 0; i <= n / 2u; i++)
	{
		const guint  j = n - i;
		const gfloat er = 0.5f * (re[i] + re[j]);
		const gfloat ei = 0.5f * (im[i] - im[j]);
		const gfloat or = 0.5f * (im[i] + im[j]);
		const gfloat oi = -0.5f * (re[i] - re[j]);
		const gfloat c = fft->turn_cos[i];
		const gfloat s = fft->turn_sin[i];
		const gfloat tr = or * c - oi * s;
		const gfloat ti = or * s + oi * c;

		re[i] = er + tr;
		im[i] = ei + ti;
		re[j] = er - tr;
		im[j] = ti - ei;
	}
}

static AIR_HOT void
inverse (const AirFft *fft,
         const gfloat *re,
         const gfloat *im,
         gfloat       *out,
         gfloat       *work)
{
	const guint  n = fft->half;
	const gfloat scale = 1.0f / (gfloat) n;
	gfloat      *x = work;
	gfloat      *y = work + n;
	guint        i;

	for (i = 0; i < n; i++)
	{
		const guint  j = n - i;
		const gfloat er = 0.5f * (re[i] + re[j]);
		const gfloat ei = 0.5f * (im[i] - im[j]);
		const gfloat tr = 0.5f * (re[i] - re[j]);
		const gfloat ti = 0.5f * (im[i] + im[j]);
		const gfloat c = fft->turn_cos[i];
		const gfloat s = -fft->turn_sin[i];
		const gfloat or = tr * c - ti * s;
		const gfloat oi = tr * s + ti * c;

		x[i] = er - oi;
		y[i] = ei + or;
	}
	transform (fft, x, y, work + 2u * n, work + 3u * n, -1.0f);
	for (i = 0; i < n; i++)
	{
		out[2u * i] = x[i] * scale;
		out[2u * i + 1u] = y[i] * scale;
	}
}

/* The clones are of static functions: that which picks one of them is seen from
 * outside the library otherwise, whatever the visibility says. */
void
_lrg_air_fft_forward (const AirFft *fft,
                      const gfloat *in,
                      gfloat       *re,
                      gfloat       *im,
                      gfloat       *work)
{
	forward (fft, in, re, im, work);
}

void
_lrg_air_fft_inverse (const AirFft *fft,
                      const gfloat *re,
                      const gfloat *im,
                      gfloat       *out,
                      gfloat       *work)
{
	inverse (fft, re, im, out, work);
}

/* ==========================================================================
 * Filters
 * ========================================================================== */

static const AirFft *
block_fft (void)
{
	static gsize ready = 0;

	if (g_once_init_enter (&ready))
		g_once_init_leave (&ready, (gsize) _lrg_air_fft_new (2u * AIR_BLOCK));
	return (const AirFft *) ready;
}

static void
cut (const gfloat *x,
     guint         n,
     guint         n_blocks,
     gfloat       *out)
{
	gfloat in[2u * AIR_BLOCK];
	gfloat work[4u * AIR_BLOCK];
	guint  i;

	for (i = 0; i < n_blocks; i++)
	{
		const guint first = i * AIR_BLOCK;
		gfloat     *re = out + (gsize) i * 2u * AIR_BINS;

		memset (in, 0, sizeof in);
		if (first < n)
			memcpy (in, x + first, MIN (AIR_BLOCK, n - first) * sizeof (gfloat));
		_lrg_air_fft_forward (block_fft (), in, re, re + AIR_BINS, work);
	}
}

AirFilter *
_lrg_air_filter_new (const gfloat *early,
                     guint         n_early,
                     const gfloat *left,
                     const gfloat *right,
                     guint         n_late,
                     guint         max_blocks)
{
	AirFilter *filter = g_new0 (AirFilter, 1);
	gsize      size;
	guint      i;

	filter->n_early = MIN ((n_early + AIR_BLOCK - 1u) / AIR_BLOCK, max_blocks);
	filter->n_late = MIN ((n_late + AIR_BLOCK - 1u) / AIR_BLOCK, max_blocks);
	size = (gsize) (filter->n_early + 2u * filter->n_late) * 2u * AIR_BINS;
	filter->data = g_aligned_alloc0 (MAX (size, 1u), sizeof (gfloat), 64);
	cut (early, n_early, filter->n_early, filter->data);
	cut (left, n_late, filter->n_late, filter->data + (gsize) filter->n_early * 2u * AIR_BINS);
	cut (right, n_late, filter->n_late, filter->data + (gsize) (filter->n_early + filter->n_late) * 2u * AIR_BINS);
	for (i = 0; i < n_late; i++)
		filter->energy += left[i] * left[i] + right[i] * right[i];
	return filter;
}

void
_lrg_air_filter_free (AirFilter *filter)
{
	if (filter == NULL)
		return;
	g_aligned_free (filter->data);
	g_free (filter);
}

/* ==========================================================================
 * The convolver
 * ========================================================================== */

struct _AirConvolver
{
	guint      max_blocks;
	gfloat    *input;                   /* [max_blocks][2][AIR_BINS], a ring */
	guint      at;                      /* where the newest is */
	guint      quiet;                   /* blocks since there was sound */
	gfloat     last[AIR_BLOCK];
	AirFilter *now;
	AirFilter *next;
	AirFilter *old;                     /* done with, to be taken back */
	gboolean   changing;
	guint      fade;                    /* blocks done */
	guint      fade_blocks;
};

AirConvolver *
_lrg_air_convolver_new (guint max_blocks)
{
	AirConvolver *self = g_new0 (AirConvolver, 1);

	(void) block_fft ();
	self->max_blocks = MAX (max_blocks, 1u);
	self->input = g_aligned_alloc0 ((gsize) self->max_blocks * 2u * AIR_BINS, sizeof (gfloat), 64);
	self->quiet = self->max_blocks;
	return self;
}

void
_lrg_air_convolver_free (AirConvolver *self)
{
	if (self == NULL)
		return;
	g_aligned_free (self->input);
	g_free (self);
}

void
_lrg_air_convolver_forget (AirConvolver *self)
{
	g_clear_pointer (&self->now, _lrg_air_filter_free);
	g_clear_pointer (&self->next, _lrg_air_filter_free);
}

gboolean
_lrg_air_convolver_is_busy (AirConvolver *self)
{
	return self->changing || self->old != NULL;
}

AirFilter *
_lrg_air_convolver_steal (AirConvolver *self)
{
	AirFilter *old = self->old;

	self->old = NULL;
	return old;
}

void
_lrg_air_convolver_change (AirConvolver *self,
                           AirFilter    *filter,
                           guint         blocks)
{
	/* with nothing ringing in it there is nothing to fade, and a shot that
	 * comes with its own response must not lose the first of it */
	if (self->old == NULL && (self->now == NULL || self->quiet > MAX (self->now->n_early, self->now->n_late)))
	{
		self->old = self->now;
		self->now = filter;
		return;
	}
	self->next = filter;
	self->changing = TRUE;
	self->fade = 0;
	self->fade_blocks = MAX (blocks, 1u);
}

void
_lrg_air_convolver_clear (AirConvolver *self)
{
	memset (self->input, 0, (gsize) self->max_blocks * 2u * AIR_BINS * sizeof (gfloat));
	memset (self->last, 0, sizeof self->last);
	self->quiet = self->max_blocks;
}

/* The sum of the last blocks of the input, each times its part of a
 * response. */
static AIR_HOT void
multiply (const AirConvolver *self,
          const gfloat       *parts,
          guint               n,
          gfloat             *AIR_ALONE re,
          gfloat             *AIR_ALONE im)
{
	guint i;
	guint k;

	memset (re, 0, AIR_BINS * sizeof (gfloat));
	memset (im, 0, AIR_BINS * sizeof (gfloat));
	for (i = 0; i < n; i++)
	{
		const guint                  at = (self->at + self->max_blocks - i) % self->max_blocks;
		const gfloat *AIR_ALONE x = __builtin_assume_aligned (self->input + (gsize) at * 2u * AIR_BINS, 32);
		const gfloat *AIR_ALONE h = __builtin_assume_aligned (parts + (gsize) i * 2u * AIR_BINS, 32);

		for (k = 0; k < AIR_BINS; k++)
		{
			re[k] += x[k] * h[k] - x[AIR_BINS + k] * h[AIR_BINS + k];
			im[k] += x[k] * h[AIR_BINS + k] + x[AIR_BINS + k] * h[k];
		}
	}
}

/* Adds what @filter makes of the input, times a gain that goes from @g0 to
 * @g1. */
static void
add_filter (const AirConvolver *self,
            const AirFilter    *filter,
            gfloat              g0,
            gfloat              g1,
            gfloat            **out)
{
	gfloat re[AIR_BINS] __attribute__ ((aligned (32)));
	gfloat im[AIR_BINS] __attribute__ ((aligned (32)));
	gfloat time[2u * AIR_BLOCK];
	gfloat work[4u * AIR_BLOCK];
	guint  c;
	guint  i;

	if (filter == NULL)
		return;
	for (c = 0; c < 3; c++)
	{
		const guint n = MIN (c == 0 ? filter->n_early : filter->n_late, self->max_blocks);
		const guint first = c == 0 ? 0 : filter->n_early + (c - 1u) * filter->n_late;

		if (n == 0)
			continue;
		multiply (self, filter->data + (gsize) first * 2u * AIR_BINS, n, re, im);
		_lrg_air_fft_inverse (block_fft (), re, im, time, work);
		for (i = 0; i < AIR_BLOCK; i++)
			out[c][i] += time[AIR_BLOCK + i] * (g0 + (g1 - g0) * ((gfloat) i + 1.0f) / (gfloat) AIR_BLOCK);
	}
}

gboolean
_lrg_air_convolver_run (AirConvolver *self,
                        const gfloat *in,
                        gfloat       *early,
                        gfloat       *left,
                        gfloat       *right)
{
	gfloat *out[3] = { early, left, right };
	gfloat  both[2u * AIR_BLOCK];
	gfloat  work[4u * AIR_BLOCK];
	gfloat *re;
	gfloat  peak = 0.0f;
	guint   i;

	for (i = 0; i < AIR_BLOCK; i++)
		peak = MAX (peak, fabsf (in[i]));
	self->quiet = peak > 0.0f ? 0 : MIN (self->quiet + 1u, self->max_blocks + 1u);
	if (self->quiet > self->max_blocks)
	{
		/* nothing left in it: a change is done at once */
		if (self->changing && self->old == NULL)
		{
			self->old = self->now;
			self->now = self->next;
			self->next = NULL;
			self->changing = FALSE;
		}
		return FALSE;
	}
	self->at = (self->at + 1u) % self->max_blocks;
	re = self->input + (gsize) self->at * 2u * AIR_BINS;
	memcpy (both, self->last, sizeof self->last);
	memcpy (both + AIR_BLOCK, in, sizeof self->last);
	memcpy (self->last, in, sizeof self->last);
	_lrg_air_fft_forward (block_fft (), both, re, re + AIR_BINS, work);
	if (!self->changing)
	{
		add_filter (self, self->now, 1.0f, 1.0f, out);
		return TRUE;
	}
	{
		const gfloat g0 = (gfloat) self->fade / (gfloat) self->fade_blocks;
		const gfloat g1 = (gfloat) (self->fade + 1u) / (gfloat) self->fade_blocks;

		add_filter (self, self->now, 1.0f - g0, 1.0f - g1, out);
		add_filter (self, self->next, g0, g1, out);
	}
	if (++self->fade >= self->fade_blocks && self->old == NULL)
	{
		self->old = self->now;
		self->now = self->next;
		self->next = NULL;
		self->changing = FALSE;
	}
	return TRUE;
}
