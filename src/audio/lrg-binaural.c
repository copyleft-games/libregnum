/* lrg-binaural.c - sound from every side, for headphones
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Two ways lead to the ears.  A sound with a filter of its own is delayed for
 * each ear by what the head says and goes through the head's response from there.
 * The others are written into spherical harmonics up to the third order, in the
 * frame of the world; that field is turned as the head is and goes through 16
 * filters for each ear.
 *
 * Those filters are the least squares fit to all directions of the head up to
 * CUTOFF.  Above it 16 numbers cannot follow both level and phase, and ears do not
 * hear the phase there: only the level is fitted, with the phase that the fit has
 * by itself (C. Schoerkhuber, M. Zaunschirm and R. Hoeldrich, "Binaural rendering
 * of Ambisonic signals via magnitude least squares", DAGA 2018).
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-binaural.h"
#include "lrg-binaural-private.h"
#include "../air/lrg-air-convolver-private.h"

#define BLOCK      ((guint) LRG_BINAURAL_BLOCK)
#define N_FIELD    16u        /* harmonics up to the third order */
#define N_POINTS   24u        /* of the design that turns them */
#define KERNEL     16u        /* samples one between them is made of */
#define PHASES     256u
#define EARLIEST   0.0004     /* s an ear can be before the middle of the head: 13.7 cm */
#define LATEST     0.0009     /* and after it */
#define CUTOFF     2000.0     /* Hz: three waves around the head */
#define MOST_LATE  (2u * KERNEL + 256u)   /* samples of the line before a block */
#define MOST_PARTS 4u         /* blocks of the longest filter of the field */
#define FIT        2048u      /* samples the filters are fitted over */
#define STILL      1e-7f      /* what turned less than this did not turn */

G_STATIC_ASSERT (LRG_BINAURAL_BLOCK == AIR_BLOCK);

/* A head as the audio thread needs it. */
typedef struct
{
	gint     refs;            /* atomic: several LrgBinaural can have it */
	LrgHrtf *head;
	guint    n_taps;
	guint    n_parts;
	gfloat  *field;           /* [n_parts][N_FIELD][2 ears][2][AIR_BINS] */
} Ears;

typedef struct
{
	gboolean fed;             /* in this block */
	gboolean rings;
	guint    silent;          /* samples since the last that was none */
	gfloat   toward[3];
	guint    n_taps;
	gfloat   delay[2];
	gfloat   line[MOST_LATE + LRG_BINAURAL_BLOCK];
	gfloat   late[2][LRG_HRTF_MOST_TAPS + LRG_BINAURAL_BLOCK];     /* the line as each ear gets it */
	gfloat   response[2][LRG_HRTF_MOST_TAPS];
} Source;

#define N_GONE (2u)

struct _LrgBinaural
{
	GObject  parent_instance;

	guint    rate;
	guint    n_sources;
	guint    delay;
	gfloat   least;               /* of a delay against @delay */
	gfloat   most;
	gfloat (*kernel)[KERNEL];     /* PHASES + 1 */

	/* the caller's side */
	GMutex   lock;
	LrgHrtf *head;
	Ears    *latest;              /* its filters */

	/* From there to here: the audio thread never waits.  With one place for the
	 * ears that are done, one that is put there while another head is set would
	 * keep that head from ever being taken: this side empties them only then. */
	Ears    *waiting;
	Ears    *gone[N_GONE];
	gint     serial;              /* odd while it is written */
	gint     frame[9];            /* bits of floats: right, up and back in the world */

	/* the audio thread's */
	Ears    *ears;
	Source  *sources;
	gfloat   held[9];             /* how the head was at the end of the last block */
	gfloat   turn[N_FIELD][N_FIELD];
	gfloat   field[N_FIELD][LRG_BINAURAL_BLOCK];
	gboolean field_fed;
	gboolean field_rings;
	guint    field_silent;        /* blocks */
	gfloat   before[N_FIELD][LRG_BINAURAL_BLOCK];
	gfloat (*past)[N_FIELD][2][AIR_BINS];    /* MOST_PARTS spectra */
	guint    past_at;
	AirFft  *fft;
};

G_DEFINE_FINAL_TYPE (LrgBinaural, lrg_binaural, G_TYPE_OBJECT)

/* ==========================================================================
 * Harmonics
 * ========================================================================== */

/* Real spherical harmonics, each with a mean square of 1 over the sphere. */
static void
harmonics (gfloat  x,
           gfloat  y,
           gfloat  z,
           gfloat *out)
{
	const gfloat length = sqrtf (x * x + y * y + z * z);

	if (!(length > 1e-9f) || !isfinite (length))
	{
		x = y = 0.0f;
		z = -1.0f;
	}
	else
	{
		x /= length;
		y /= length;
		z /= length;
	}
	out[0] = 1.0f;
	out[1] = 1.7320508f * x;
	out[2] = 1.7320508f * y;
	out[3] = 1.7320508f * z;
	out[4] = 3.8729833f * x * y;
	out[5] = 3.8729833f * y * z;
	out[6] = 3.8729833f * x * z;
	out[7] = 1.1180340f * (3.0f * z * z - 1.0f);
	out[8] = 1.9364917f * (x * x - y * y);
	out[9] = 2.0916501f * y * (3.0f * x * x - y * y);
	out[10] = 10.2469508f * x * y * z;
	out[11] = 1.6201852f * y * (5.0f * z * z - 1.0f);
	out[12] = 1.3228757f * z * (5.0f * z * z - 3.0f);
	out[13] = 1.6201852f * x * (5.0f * z * z - 1.0f);
	out[14] = 5.1234754f * z * (x * x - y * y);
	out[15] = 2.0916501f * x * (x * x - 3.0f * y * y);
}

/* 24 points over which the mean of every polynomial up to the seventh degree is
 * that over the sphere: McLaren's improved snub cube (1963), the even orders of
 * r, s and t with an even number of minus signs and the odd ones with an odd one. */
static void
design_point (guint   i,
              gfloat *p)
{
	static const gfloat rst[3] = { 0.26663540f, 0.42251865f, 0.86624682f };
	static const guint8 order[6][3] = { { 0, 1, 2 }, { 1, 2, 0 }, { 2, 0, 1 }, { 1, 0, 2 }, { 0, 2, 1 }, { 2, 1, 0 } };
	const guint         o = i / 4u;
	const guint         s = i % 4u;
	/* minus on none or two; for the odd ones on one or three */
	const guint8        even[4] = { 0, 3, 5, 6 };
	const guint8        odd[4] = { 1, 2, 4, 7 };
	const guint8        minus = o < 3u ? even[s] : odd[s];
	guint               k;

	for (k = 0; k < 3; k++)
		p[k] = (minus >> k & 1u) ? -rst[order[o][k]] : rst[order[o][k]];
}

/* What the harmonics of a field become when the head is held as @frame says. */
static void
turn_of (const gfloat *frame,
         gfloat       (*turn)[N_FIELD])
{
	/* where each degree begins */
	static const guint8 first[N_FIELD] = { 0, 1, 1, 1, 4, 4, 4, 4, 4, 9, 9, 9, 9, 9, 9, 9 };
	static const guint8 last[N_FIELD] = { 1, 4, 4, 4, 9, 9, 9, 9, 9, 16, 16, 16, 16, 16, 16, 16 };
	guint               p, i, j;

	memset (turn, 0, N_FIELD * sizeof *turn);
	for (p = 0; p < N_POINTS; p++)
	{
		gfloat at[3];
		gfloat here[N_FIELD];
		gfloat there[N_FIELD];

		design_point (p, at);
		harmonics (at[0], at[1], at[2], there);
		harmonics (frame[0] * at[0] + frame[1] * at[1] + frame[2] * at[2], frame[3] * at[0] + frame[4] * at[1] + frame[5] * at[2],
		           frame[6] * at[0] + frame[7] * at[1] + frame[8] * at[2], here);
		for (i = 0; i < N_FIELD; i++)
			for (j = first[i]; j < last[i]; j++)
				turn[i][j] += here[i] * there[j] / (gfloat) N_POINTS;
	}
}

/* ==========================================================================
 * The filters of the field
 * ========================================================================== */

/* Solves @a x = @b for many right sides, where @a is symmetric and positive. */
static void
factor (gdouble (*a)[N_FIELD])
{
	guint i, j, k;

	for (j = 0; j < N_FIELD; j++)
		for (i = j; i < N_FIELD; i++)
		{
			gdouble sum = a[i][j];

			for (k = 0; k < j; k++)
				sum -= a[i][k] * a[j][k];
			a[i][j] = i == j ? sqrt (MAX (sum, 1e-12)) : sum / a[j][j];
		}
}

static void
solve (gdouble (*a)[N_FIELD],
       gdouble  *x)
{
	guint i, k;

	for (i = 0; i < N_FIELD; i++)
	{
		for (k = 0; k < i; k++)
			x[i] -= a[i][k] * x[k];
		x[i] /= a[i][i];
	}
	for (i = N_FIELD; i-- > 0;)
	{
		for (k = i + 1u; k < N_FIELD; k++)
			x[i] -= a[k][i] * x[k];
		x[i] /= a[i][i];
	}
}

static Ears *
ears_new (LrgBinaural *self,
          LrgHrtf     *head)
{
	Ears               *ears = g_new0 (Ears, 1);
	guint               n, bins, length, d, i, j, k, ear, part;
	g_autofree gfloat  *y = NULL;         /* [n][N_FIELD] */
	g_autofree gfloat  *fit = NULL;       /* [N_FIELD][n]: harmonics to coefficients */
	g_autofree gfloat  *re = NULL;        /* [n][bins] */
	g_autofree gfloat  *im = NULL;
	g_autofree gfloat  *time = g_new0 (gfloat, FIT);
	g_autofree gfloat  *work = g_new (gfloat, 2u * FIT);
	g_autofree gfloat  *line_re = NULL;   /* [N_FIELD][bins] */
	g_autofree gfloat  *line_im = NULL;
	gdouble             a[N_FIELD][N_FIELD];
	AirFft             *fft = _lrg_air_fft_new (FIT);

	ears->refs = 1;
	ears->head = lrg_hrtf_resampled (head, self->rate);
	ears->n_taps = lrg_hrtf_get_n_taps (ears->head);
	length = MIN (ears->n_taps + self->delay + (guint) ceilf (self->most), MOST_PARTS * BLOCK);
	ears->n_parts = (length + BLOCK - 1u) / BLOCK;
	/* what is left of the last block is there anyway */
	length = ears->n_parts * BLOCK;
	ears->field = g_aligned_alloc0 ((gsize) ears->n_parts * N_FIELD * 4u * AIR_BINS, sizeof (gfloat), 64);

	n = lrg_hrtf_get_n_directions (ears->head);
	bins = FIT / 2u + 1u;
	y = g_new (gfloat, (gsize) n * N_FIELD);
	fit = g_new (gfloat, (gsize) n * N_FIELD);
	re = g_new (gfloat, (gsize) n * bins);
	im = g_new (gfloat, (gsize) n * bins);
	line_re = g_new (gfloat, N_FIELD * bins);
	line_im = g_new (gfloat, N_FIELD * bins);
	memset (a, 0, sizeof a);
	for (d = 0; d < n; d++)
	{
		gfloat at[3];

		lrg_hrtf_get_direction (ears->head, d, &at[0], &at[1], &at[2]);
		harmonics (at[0], at[1], at[2], y + (gsize) d * N_FIELD);
		for (i = 0; i < N_FIELD; i++)
			for (j = 0; j < N_FIELD; j++)
				a[i][j] += (gdouble) y[(gsize) d * N_FIELD + i] * y[(gsize) d * N_FIELD + j];
	}
	factor (a);
	for (d = 0; d < n; d++)
	{
		gdouble x[N_FIELD];

		for (i = 0; i < N_FIELD; i++)
			x[i] = y[(gsize) d * N_FIELD + i];
		solve (a, x);
		for (i = 0; i < N_FIELD; i++)
			fit[(gsize) d * N_FIELD + i] = (gfloat) x[i];
	}
	for (ear = 0; ear < 2; ear++)
	{
		gfloat last_re[N_FIELD] = { 0 };
		gfloat last_im[N_FIELD] = { 0 };

		/* the spectrum of every direction, with its time from ear to ear */
		for (d = 0; d < n; d++)
		{
			gfloat  at[3];
			gfloat  late[2];
			gfloat *r = re + (gsize) d * bins;
			gfloat *m = im + (gsize) d * bins;

			lrg_hrtf_get_direction (ears->head, d, &at[0], &at[1], &at[2]);
			memset (time, 0, FIT * sizeof *time);
			lrg_hrtf_sample (ears->head, at[0], at[1], at[2], ear == 0 ? time : NULL, ear == 1 ? time : NULL, &late[0], &late[1]);
			_lrg_air_fft_forward (fft, time, r, m, work);
			for (k = 0; k < bins; k++)
			{
				const gfloat turn = -2.0f * (gfloat) G_PI * (gfloat) k / (gfloat) FIT * CLAMP (late[ear], self->least, self->most);
				const gfloat c = cosf (turn);
				const gfloat s = sinf (turn);
				const gfloat was = r[k];

				r[k] = was * c - m[k] * s;
				m[k] = was * s + m[k] * c;
			}
		}
		for (k = 0; k < bins; k++)
		{
			/* half an octave to go from one to the other */
			const gdouble f = (gdouble) k * self->rate / FIT;
			const gfloat  only_level = (gfloat) CLAMP (2.0 * log2 (MAX (f, 1.0) / CUTOFF) + 0.5, 0.0, 1.0);
			gfloat        sum_re[N_FIELD] = { 0 };
			gfloat        sum_im[N_FIELD] = { 0 };
			const gdouble shift = -2.0 * G_PI * k / FIT * self->delay;
			const gfloat  c = (gfloat) cos (shift);
			const gfloat  s = (gfloat) sin (shift);

			for (d = 0; d < n; d++)
			{
				const gfloat *basis = y + (gsize) d * N_FIELD;
				const gfloat *share = fit + (gsize) d * N_FIELD;
				gfloat        r = re[(gsize) d * bins + k];
				gfloat        m = im[(gsize) d * bins + k];

				if (only_level > 0.0f)
				{
					const gfloat size = sqrtf (r * r + m * m);
					gfloat       to_re = 0.0f;
					gfloat       to_im = 0.0f;
					gfloat       to;

					for (i = 0; i < N_FIELD; i++)
					{
						to_re += basis[i] * last_re[i];
						to_im += basis[i] * last_im[i];
					}
					to = sqrtf (to_re * to_re + to_im * to_im);
					if (to > 1e-12f)
					{
						r += only_level * (size * to_re / to - r);
						m += only_level * (size * to_im / to - m);
					}
				}
				for (i = 0; i < N_FIELD; i++)
				{
					sum_re[i] += share[i] * r;
					sum_im[i] += share[i] * m;
				}
			}
			for (i = 0; i < N_FIELD; i++)
			{
				last_re[i] = sum_re[i];
				last_im[i] = sum_im[i];
				line_re[i * bins + k] = sum_re[i] * c - sum_im[i] * s;
				line_im[i * bins + k] = sum_re[i] * s + sum_im[i] * c;
			}
		}
		for (i = 0; i < N_FIELD; i++)
		{
			line_im[i * bins] = 0.0f;
			line_im[i * bins + bins - 1u] = 0.0f;
			_lrg_air_fft_inverse (fft, line_re + i * bins, line_im + i * bins, time, work);
			/* it is cut where next to nothing is left, softly */
			for (k = 0; k < 32u; k++)
				time[length - 1u - k] *= 0.5f - 0.5f * cosf ((gfloat) G_PI * ((gfloat) k + 0.5f) / 32.0f);
			for (k = 0; k < 4u; k++)
				time[k] *= ((gfloat) k + 0.5f) / 4.0f;
			for (part = 0; part < ears->n_parts; part++)
			{
				gfloat  both[2u * AIR_BLOCK] = { 0 };
				gfloat *to = ears->field + ((((gsize) part * N_FIELD + i) * 2u + ear) * 2u) * AIR_BINS;

				memcpy (both, time + part * BLOCK, BLOCK * sizeof (gfloat));
				_lrg_air_fft_forward (self->fft, both, to, to + AIR_BINS, work);
			}
		}
	}
	_lrg_air_fft_free (fft);
	return ears;
}

static Ears *
ears_ref (Ears *ears)
{
	g_atomic_int_inc (&ears->refs);
	return ears;
}

/* Lets go of it; the last one frees it. */
static void
ears_free (Ears *ears)
{
	if (ears == NULL || !g_atomic_int_dec_and_test (&ears->refs))
		return;
	g_object_unref (ears->head);
	g_aligned_free (ears->field);
	g_free (ears);
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_binaural_finalize (GObject *object)
{
	LrgBinaural *self = LRG_BINAURAL (object);
	guint        i;

	ears_free (self->ears);
	ears_free (self->waiting);
	for (i = 0; i < N_GONE; i++)
		ears_free (self->gone[i]);
	ears_free (self->latest);
	g_clear_object (&self->head);
	g_clear_pointer (&self->fft, _lrg_air_fft_free);
	g_aligned_free (self->sources);
	g_aligned_free (self->past);
	g_free (self->kernel);
	g_mutex_clear (&self->lock);
	G_OBJECT_CLASS (lrg_binaural_parent_class)->finalize (object);
}

static void
lrg_binaural_class_init (LrgBinauralClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_binaural_finalize;
}

static void
lrg_binaural_init (LrgBinaural *self)
{
	static const gfloat ahead[9] = { 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f };

	g_mutex_init (&self->lock);
	memcpy (self->held, ahead, sizeof ahead);
	memcpy (self->frame, ahead, sizeof ahead);
	turn_of (ahead, self->turn);
}

/* All but the head. */
static LrgBinaural *
new_deaf (guint rate,
          guint n_sources)
{
	LrgBinaural *self = g_object_new (LRG_TYPE_BINAURAL, NULL);
	guint        p, k;

	self->rate = rate;
	self->n_sources = n_sources;
	self->least = (gfloat) (-EARLIEST * rate);
	self->most = (gfloat) (LATEST * rate);
	self->delay = (guint) ceil (EARLIEST * rate) + KERNEL / 2u;
	self->fft = _lrg_air_fft_new (2u * AIR_BLOCK);
	self->sources = g_aligned_alloc0 (MAX (n_sources, 1u), sizeof (Source), 64);
	self->past = g_aligned_alloc0 (MOST_PARTS, sizeof *self->past, 64);
	/* a sinc in a window of Kaiser's, for what lies between two samples */
	self->kernel = g_malloc (sizeof *self->kernel * (PHASES + 1u));
	for (p = 0; p <= PHASES; p++)
	{
		gdouble sum = 0.0;

		for (k = 0; k < KERNEL; k++)
		{
			const gdouble d = (gdouble) p / PHASES + KERNEL / 2u - 1.0 - k;
			const gdouble w = d / (KERNEL / 2u);
			gdouble       window = 0.0;
			gdouble       term = 1.0;
			guint         i;

			if (fabs (w) < 1.0)
				for (i = 1; i < 24u; i++)
				{
					window += term;
					term *= (0.25 * 6.0 * 6.0 * (1.0 - w * w)) / ((gdouble) i * i);
				}
			self->kernel[p][k] = (gfloat) (window * (fabs (d) < 1e-9 ? 1.0 : sin (G_PI * d) / (G_PI * d)));
			sum += self->kernel[p][k];
		}
		for (k = 0; k < KERNEL; k++)
			self->kernel[p][k] = (gfloat) (self->kernel[p][k] / sum);
	}
	return self;
}

LrgBinaural *
lrg_binaural_new (LrgHrtf  *head,
                  guint     rate,
                  guint     n_sources,
                  GError  **error)
{
	g_autoptr(LrgHrtf) own = NULL;
	LrgBinaural       *self;

	g_return_val_if_fail (head == NULL || LRG_IS_HRTF (head), NULL);
	g_return_val_if_fail (rate >= 8000u && rate <= 192000u, NULL);
	g_return_val_if_fail (n_sources <= 256u, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	own = head != NULL ? g_object_ref (head) : lrg_hrtf_new_named ("ku100", error);
	if (own == NULL)
		return NULL;
	self = new_deaf (rate, n_sources);
	self->head = g_steal_pointer (&own);
	self->ears = ears_new (self, self->head);
	self->latest = ears_ref (self->ears);
	return self;
}

LrgBinaural *
_lrg_binaural_new_like (LrgBinaural *other,
                        guint        n_sources)
{
	LrgBinaural *self = new_deaf (other->rate, n_sources);

	g_mutex_lock (&other->lock);
	self->head = g_object_ref (other->head);
	self->ears = ears_ref (other->latest);
	self->latest = ears_ref (other->latest);
	g_mutex_unlock (&other->lock);
	return self;
}

guint
lrg_binaural_get_rate (LrgBinaural *self)
{
	g_return_val_if_fail (LRG_IS_BINAURAL (self), 0);
	return self->rate;
}

guint
lrg_binaural_get_n_sources (LrgBinaural *self)
{
	g_return_val_if_fail (LRG_IS_BINAURAL (self), 0);
	return self->n_sources;
}

guint
lrg_binaural_get_delay (LrgBinaural *self)
{
	g_return_val_if_fail (LRG_IS_BINAURAL (self), 0);
	return self->delay;
}

/* @next is given away. */
static void
hear_with (LrgBinaural *self,
           Ears        *next)
{
	guint i;

	g_mutex_lock (&self->lock);
	g_set_object (&self->head, next->head);
	ears_free (self->latest);
	self->latest = ears_ref (next);
	/* one that never came to sound can go at once */
	ears_free (g_atomic_pointer_exchange (&self->waiting, next));
	for (i = 0; i < N_GONE; i++)
		ears_free (g_atomic_pointer_exchange (&self->gone[i], NULL));
	g_mutex_unlock (&self->lock);
}

void
lrg_binaural_set_head (LrgBinaural *self,
                       LrgHrtf     *head)
{
	g_return_if_fail (LRG_IS_BINAURAL (self) && LRG_IS_HRTF (head));

	hear_with (self, ears_new (self, head));
}

void
_lrg_binaural_take_head (LrgBinaural *self,
                         LrgBinaural *other)
{
	Ears *next;

	g_return_if_fail (self->rate == other->rate);

	g_mutex_lock (&other->lock);
	next = ears_ref (other->latest);
	g_mutex_unlock (&other->lock);
	hear_with (self, next);
}

gboolean
_lrg_binaural_is_settled (LrgBinaural *self)
{
	return g_atomic_pointer_get (&self->waiting) == NULL;
}

LrgHrtf *
lrg_binaural_get_head (LrgBinaural *self)
{
	LrgHrtf *head;

	g_return_val_if_fail (LRG_IS_BINAURAL (self), NULL);
	g_mutex_lock (&self->lock);
	head = g_object_ref (self->head);
	g_mutex_unlock (&self->lock);
	return head;
}

void
lrg_binaural_turn (LrgBinaural  *self,
                   const gfloat *forward,
                   const gfloat *up)
{
	union { gfloat f[9]; gint i[9]; } frame;
	gfloat *right = frame.f;
	gfloat *above = frame.f + 3;
	gfloat *back = frame.f + 6;
	gfloat  length;
	guint   k;

	g_return_if_fail (LRG_IS_BINAURAL (self) && forward != NULL && up != NULL);

	length = sqrtf (forward[0] * forward[0] + forward[1] * forward[1] + forward[2] * forward[2]);
	if (!(length > 1e-9f) || !isfinite (length))
		return;
	for (k = 0; k < 3; k++)
		back[k] = -forward[k] / length;
	right[0] = up[1] * back[2] - up[2] * back[1];
	right[1] = up[2] * back[0] - up[0] * back[2];
	right[2] = up[0] * back[1] - up[1] * back[0];
	length = sqrtf (right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
	if (!(length > 1e-6f) || !isfinite (length))
		return;
	for (k = 0; k < 3; k++)
		right[k] /= length;
	above[0] = back[1] * right[2] - back[2] * right[1];
	above[1] = back[2] * right[0] - back[0] * right[2];
	above[2] = back[0] * right[1] - back[1] * right[0];

	g_mutex_lock (&self->lock);
	g_atomic_int_inc (&self->serial);
	for (k = 0; k < 9; k++)
		g_atomic_int_set (&self->frame[k], frame.i[k]);
	g_atomic_int_inc (&self->serial);
	g_mutex_unlock (&self->lock);
}

/* ==========================================================================
 * The audio thread
 * ========================================================================== */

/* How the head is held now; as before while somebody writes. */
static gboolean
read_frame (LrgBinaural *self,
            gfloat      *out)
{
	guint tries;

	for (tries = 0; tries < 4u; tries++)
	{
		union { gfloat f[9]; gint i[9]; } frame;
		const gint serial = g_atomic_int_get (&self->serial);
		guint      k;

		if (serial & 1)
			continue;
		for (k = 0; k < 9; k++)
			frame.i[k] = g_atomic_int_get (&self->frame[k]);
		if (g_atomic_int_get (&self->serial) != serial)
			continue;
		memcpy (out, frame.f, sizeof frame.f);
		return TRUE;
	}
	return FALSE;
}

static gboolean
is_silent (const gfloat *x,
           guint         n)
{
	guint i;

	for (i = 0; i < n; i++)
		if (x[i] != 0.0f)
			return FALSE;
	return TRUE;
}

void
lrg_binaural_add (LrgBinaural  *self,
                  guint         source,
                  const gfloat *samples,
                  const gfloat *toward)
{
	Source *to;

	g_return_if_fail (LRG_IS_BINAURAL (self) && source < self->n_sources);
	to = &self->sources[source];
	memcpy (to->line + MOST_LATE, samples, BLOCK * sizeof (gfloat));
	memcpy (to->toward, toward, sizeof to->toward);
	to->fed = !is_silent (samples, BLOCK);
}

static AIR_HOT void
add_to_field (gfloat      (*field)[LRG_BINAURAL_BLOCK],
              const gfloat *samples,
              const gfloat *a,
              const gfloat *b)
{
	guint c, i;

	for (c = 0; c < N_FIELD; c++)
	{
		const gfloat step = (b[c] - a[c]) / (gfloat) BLOCK;
		const gfloat from = a[c];
		gfloat      *to = field[c];

		for (i = 0; i < BLOCK; i++)
			to[i] += samples[i] * (from + step * ((gfloat) (gint) i + 1.0f));
	}
}

void
lrg_binaural_add_around (LrgBinaural  *self,
                         const gfloat *samples,
                         const gfloat *from,
                         const gfloat *toward)
{
	gfloat a[N_FIELD];
	gfloat b[N_FIELD];

	g_return_if_fail (LRG_IS_BINAURAL (self));
	if (is_silent (samples, BLOCK))
		return;
	harmonics (from[0], from[1], from[2], a);
	harmonics (toward[0], toward[1], toward[2], b);
	add_to_field (self->field, samples, a, b);
	self->field_fed = TRUE;
}

gboolean
lrg_binaural_is_idle (LrgBinaural *self,
                      guint        source)
{
	g_return_val_if_fail (LRG_IS_BINAURAL (self) && source < self->n_sources, FALSE);
	return !self->sources[source].rings && !self->sources[source].fed;
}

/* A block of @line, as late as an ear gets it; the delay goes from @from to @to. */
static AIR_HOT void
delay_line (const gfloat (*kernel)[KERNEL],
            const gfloat  *line,
            gfloat         from,
            gfloat         to,
            gfloat        *out)
{
	const gfloat step = 1.0f - (to - from) / (gfloat) BLOCK;
	const gfloat start = (gfloat) MOST_LATE - from;
	guint        i, k;

	for (i = 0; i < BLOCK; i++)
	{
		const gfloat  at = start + step * (gfloat) (gint) i;
		const guint   base = (guint) at;
		const gfloat  phase = (at - (gfloat) base) * (gfloat) PHASES;
		const guint   p = MIN ((guint) phase, PHASES - 1u);
		const gfloat  t = phase - (gfloat) p;
		const gfloat *a = kernel[p];
		const gfloat *b = kernel[p + 1u];
		const gfloat *x = line + base - (KERNEL / 2u - 1u);
		gfloat        sum = 0.0f;

		for (k = 0; k < KERNEL; k++)
			sum += x[k] * (a[k] + t * (b[k] - a[k]));
		out[i] = sum;
	}
}

/* @out = @x through a filter; @x has the samples before it too. */
static AIR_HOT void
filter_block (const gfloat *response,
              guint         n_taps,
              const gfloat *x,
              gfloat       *out)
{
	guint i, k;

	memset (out, 0, BLOCK * sizeof *out);
	for (k = 0; k + 4u <= n_taps; k += 4u)
	{
		const gfloat  a = response[k];
		const gfloat  b = response[k + 1u];
		const gfloat  c = response[k + 2u];
		const gfloat  d = response[k + 3u];
		const gfloat *from = x - k - 3;

		for (i = 0; i < BLOCK; i++)
			out[i] += a * from[i + 3u] + b * from[i + 2u] + c * from[i + 1u] + d * from[i];
	}
	for (; k < n_taps; k++)
		for (i = 0; i < BLOCK; i++)
			out[i] += response[k] * x[(gint) i - (gint) k];
}

/* A sound with a filter of its own, added to the ears. */
static void
render_source (LrgBinaural  *self,
               Source       *source,
               const gfloat *frame,
               gboolean      changed,
               gfloat       *out)
{
	const guint  n_taps = self->ears->n_taps;
	const gfloat x = frame[0] * source->toward[0] + frame[1] * source->toward[1] + frame[2] * source->toward[2];
	const gfloat y = frame[3] * source->toward[0] + frame[4] * source->toward[1] + frame[5] * source->toward[2];
	const gfloat z = frame[6] * source->toward[0] + frame[7] * source->toward[1] + frame[8] * source->toward[2];
	gfloat       fresh[2][LRG_HRTF_MOST_TAPS];
	gfloat       delay[2];
	guint        ear, i;

	lrg_hrtf_sample (self->ears->head, x, y, z, fresh[0], fresh[1], &delay[0], &delay[1]);
	for (ear = 0; ear < 2; ear++)
	{
		const gfloat late = (gfloat) self->delay + CLAMP (delay[ear], self->least, self->most);
		gfloat      *line = source->late[ear] + LRG_HRTF_MOST_TAPS;
		gfloat       is[LRG_BINAURAL_BLOCK];
		gfloat       was[LRG_BINAURAL_BLOCK];

		if (!source->rings)
		{
			/* its first block: as if it had always been there */
			source->delay[ear] = late;
			memcpy (source->response[ear], fresh[ear], n_taps * sizeof (gfloat));
		}
		delay_line ((const gfloat (*)[KERNEL]) self->kernel, source->line, source->delay[ear], late, line);
		source->delay[ear] = late;
		filter_block (fresh[ear], n_taps, line, is);
		if (source->rings && (changed || memcmp (fresh[ear], source->response[ear], n_taps * sizeof (gfloat)) != 0))
		{
			filter_block (source->response[ear], source->n_taps, line, was);
			for (i = 0; i < BLOCK; i++)
				is[i] = was[i] + (is[i] - was[i]) * ((gfloat) (gint) i + 1.0f) / (gfloat) BLOCK;
			memcpy (source->response[ear], fresh[ear], n_taps * sizeof (gfloat));
		}
		for (i = 0; i < BLOCK; i++)
			out[2u * i + ear] += is[i];
		memmove (source->late[ear], source->late[ear] + BLOCK, LRG_HRTF_MOST_TAPS * sizeof (gfloat));
	}
	source->n_taps = n_taps;
	source->rings = TRUE;
}

/* The field as the ears hear it, through the filters of @ears. */
static AIR_HOT void
filter_field (const Ears   *ears,
              const gfloat (*past)[N_FIELD][2][AIR_BINS],
              guint         at,
              guint         ear,
              gfloat       *re,
              gfloat       *im)
{
	guint part, c, k;

	memset (re, 0, AIR_BINS * sizeof *re);
	memset (im, 0, AIR_BINS * sizeof *im);
	for (part = 0; part < ears->n_parts; part++)
		for (c = 0; c < N_FIELD; c++)
		{
			const gfloat *a = past[(at + MOST_PARTS - part) % MOST_PARTS][c][0];
			const gfloat *b = a + AIR_BINS;
			const gfloat *f = ears->field + ((((gsize) part * N_FIELD + c) * 2u + ear) * 2u) * AIR_BINS;
			const gfloat *g = f + AIR_BINS;

			for (k = 0; k < AIR_BINS; k++)
			{
				re[k] += a[k] * f[k] - b[k] * g[k];
				im[k] += a[k] * g[k] + b[k] * f[k];
			}
		}
}

static AIR_HOT void
turn_field (const gfloat (*was)[N_FIELD],
            const gfloat (*is)[N_FIELD],
            const gfloat (*field)[LRG_BINAURAL_BLOCK],
            guint         c,
            gfloat       *out)
{
	static const guint8 first[N_FIELD] = { 0, 1, 1, 1, 4, 4, 4, 4, 4, 9, 9, 9, 9, 9, 9, 9 };
	static const guint8 last[N_FIELD] = { 1, 4, 4, 4, 9, 9, 9, 9, 9, 16, 16, 16, 16, 16, 16, 16 };
	guint               j, i;

	memset (out, 0, BLOCK * sizeof *out);
	for (j = first[c]; j < last[c]; j++)
	{
		const gfloat  from = was[c][j];
		const gfloat  step = (is[c][j] - from) / (gfloat) BLOCK;
		const gfloat *x = field[j];

		for (i = 0; i < BLOCK; i++)
			out[i] += x[i] * (from + step * ((gfloat) (gint) i + 1.0f));
	}
}

static void
render_field (LrgBinaural *self,
              const Ears  *old,
              gfloat     (*turn)[N_FIELD],
              gfloat      *out)
{
	gfloat both[2u * AIR_BLOCK] __attribute__ ((aligned (64)));
	gfloat work[4u * AIR_BLOCK] __attribute__ ((aligned (64)));
	gfloat re[AIR_BINS] __attribute__ ((aligned (64)));
	gfloat im[AIR_BINS] __attribute__ ((aligned (64)));
	gfloat was[2u * AIR_BLOCK] __attribute__ ((aligned (64)));
	guint  c, ear, i;

	self->past_at = (self->past_at + 1u) % MOST_PARTS;
	for (c = 0; c < N_FIELD; c++)
	{
		gfloat (*to)[AIR_BINS] = self->past[self->past_at][c];

		memcpy (both, self->before[c], BLOCK * sizeof (gfloat));
		turn_field ((const gfloat (*)[N_FIELD]) self->turn, (const gfloat (*)[N_FIELD]) turn,
		            (const gfloat (*)[LRG_BINAURAL_BLOCK]) self->field, c, both + BLOCK);
		memcpy (self->before[c], both + BLOCK, BLOCK * sizeof (gfloat));
		_lrg_air_fft_forward (self->fft, both, to[0], to[1], work);
	}
	for (ear = 0; ear < 2; ear++)
	{
		filter_field (self->ears, (const gfloat (*)[N_FIELD][2][AIR_BINS]) self->past, self->past_at, ear, re, im);
		_lrg_air_fft_inverse (self->fft, re, im, both, work);
		if (old != NULL)
		{
			filter_field (old, (const gfloat (*)[N_FIELD][2][AIR_BINS]) self->past, self->past_at, ear, re, im);
			_lrg_air_fft_inverse (self->fft, re, im, was, work);
			for (i = BLOCK; i < 2u * BLOCK; i++)
				both[i] = was[i] + (both[i] - was[i]) * ((gfloat) (gint) (i - BLOCK) + 1.0f) / (gfloat) BLOCK;
		}
		for (i = 0; i < BLOCK; i++)
			out[2u * i + ear] += both[BLOCK + i];
	}
}

gboolean
lrg_binaural_render (LrgBinaural *self,
                     gfloat      *out)
{
	Ears    *old = NULL;
	gfloat   frame[9];
	gfloat   turn[N_FIELD][N_FIELD];
	gboolean any = FALSE;
	gboolean turned = FALSE;
	guint    room, i, k;

	g_return_val_if_fail (LRG_IS_BINAURAL (self) && out != NULL, FALSE);

	/* another head, when there is room for the one it takes the place of */
	for (room = 0; room < N_GONE && g_atomic_pointer_get (&self->gone[room]) != NULL; room++)
		;
	if (room < N_GONE && g_atomic_pointer_get (&self->waiting) != NULL)
	{
		Ears *next = g_atomic_pointer_exchange (&self->waiting, NULL);

		if (next != NULL)
		{
			old = self->ears;
			self->ears = next;
		}
	}
	memcpy (frame, self->held, sizeof frame);
	(void) read_frame (self, frame);
	for (k = 0; k < 9; k++)
		turned |= fabsf (frame[k] - self->held[k]) > STILL;
	if (turned)
		turn_of (frame, turn);
	else
		memcpy (turn, self->turn, sizeof turn);

	for (i = 0; i < self->n_sources; i++)
	{
		Source *source = &self->sources[i];

		if (!source->fed && !source->rings)
			continue;
		if (!source->fed)
			memset (source->line + MOST_LATE, 0, BLOCK * sizeof (gfloat));
		source->silent = source->fed ? 0 : source->silent + BLOCK;
		render_source (self, source, frame, old != NULL, out);
		memmove (source->line, source->line + BLOCK, MOST_LATE * sizeof (gfloat));
		source->fed = FALSE;
		any = TRUE;
		if (source->silent > MOST_LATE + LRG_HRTF_MOST_TAPS)
			source->rings = FALSE;
	}
	if (self->field_fed || self->field_rings)
	{
		self->field_silent = self->field_fed ? 0 : self->field_silent + 1u;
		render_field (self, old, turn, out);
		if (self->field_fed)
			memset (self->field, 0, sizeof self->field);
		self->field_rings = self->field_silent <= MOST_PARTS;
		self->field_fed = FALSE;
		any = TRUE;
	}
	memcpy (self->held, frame, sizeof frame);
	memcpy (self->turn, turn, sizeof turn);
	if (old != NULL)
		g_atomic_pointer_set (&self->gone[room], old);
	return any;
}

void
lrg_binaural_clear (LrgBinaural *self)
{
	guint i;

	g_return_if_fail (LRG_IS_BINAURAL (self));
	for (i = 0; i < self->n_sources; i++)
		memset (&self->sources[i], 0, sizeof (Source));
	memset (self->field, 0, sizeof self->field);
	memset (self->before, 0, sizeof self->before);
	memset (self->past, 0, MOST_PARTS * sizeof *self->past);
	self->field_fed = self->field_rings = FALSE;
	self->field_silent = 0;
}
