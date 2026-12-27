/* lrg-hrtf-fitting.c - finds the measured head that hears most like the player
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every head of a round plays from the same directions, so two heads are compared
 * direction by direction: that one direction is harder than another falls out.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-hrtf-fitting.h"
#include "lrg-binaural.h"
#include "../core/lrg-random-stream.h"

#define PER_ROUND   (6u)       /* directions */
#define LAST_ROUNDS (3u)       /* of the last two heads */
#define MOST_HEADS  (64u)

/* What a wrong answer costs, 1 for the worst.  Guesses: that front and back are heard
 * as each other is what players complain of, and a few degrees nobody notices. */
#define COST_FRONT_BACK (0.4)
#define COST_UP_DOWN    (0.3)
#define COST_ANGLE      (0.3)  /* for 180 degrees */

/* A side counts as such from 15 degrees off the plane between the two on. */
#define CLEAR (0.2588f)

/* Where sounds come from: around, to the right in degrees; and up.  Half of the
 * deck is behind, and none lies straight to the side, where all heads are alike. */
static const gint deck[][2] = {
	{ 0, 0 }, { 180, 0 }, { 40, 0 }, { -140, 0 }, { -30, 45 }, { 150, 45 },
	{ 20, -30 }, { -160, -30 }, { 0, 60 }, { 180, 60 }, { -45, -25 }, { 135, 20 }
};

typedef struct
{
	gfloat   to[3];
	gdouble  angle;              /* degrees */
	gdouble  cost;
	gboolean front_back;         /* there is a difference */
	gboolean front_back_wrong;
	gboolean up_down;
	gboolean up_down_wrong;
	gboolean answered;
} Answer;

typedef struct
{
	gchar       *name;
	LrgHrtf     *head;
	LrgBinaural *plays;          /* at @rate, made when it is needed */
	guint        rate;
	GArray      *answers;        /* Answer, one for each direction it was in */
	gboolean     standing;
} Head;

struct _LrgHrtfFitting
{
	GObject          parent_instance;

	Head            *heads;
	guint            n_heads;
	LrgRandomStream *random;

	guint            order[G_N_ELEMENTS (deck)];
	guint            dealt;      /* of @order */
	guint            first;      /* answer of this round, in every standing head */
	guint           *trials;     /* head * PER_ROUND + direction */
	guint            n_trials;
	guint            at;         /* == n_trials: over */
	guint            finals;     /* rounds of two that were begun */
	guint            n_answers;
	guint32          noise;      /* of this trial */
};

G_DEFINE_FINAL_TYPE (LrgHrtfFitting, lrg_hrtf_fitting, G_TYPE_OBJECT)

static void
shuffle (LrgHrtfFitting *self,
         guint          *x,
         guint           n)
{
	guint i;

	for (i = n; i > 1; i--)
	{
		const guint k = lrg_random_stream_bounded (self->random, i);
		const guint t = x[i - 1];

		x[i - 1] = x[k];
		x[k] = t;
	}
}

static guint
count_standing (LrgHrtfFitting *self)
{
	guint n = 0;
	guint i;

	for (i = 0; i < self->n_heads; i++)
		n += self->heads[i].standing ? 1u : 0u;
	return n;
}

/* Six more directions for all that stand. */
static void
begin_round (LrgHrtfFitting *self)
{
	const guint standing = count_standing (self);
	Answer      asked[PER_ROUND];
	guint       n = 0;
	guint       i, k;

	memset (asked, 0, sizeof asked);
	for (k = 0; k < PER_ROUND; k++)
	{
		const gint *way;
		gdouble     around, up;

		if (self->dealt == G_N_ELEMENTS (deck))
		{
			shuffle (self, self->order, G_N_ELEMENTS (deck));
			self->dealt = 0;
		}
		way = deck[self->order[self->dealt++]];
		around = way[0] * G_PI / 180.0;
		up = way[1] * G_PI / 180.0;
		asked[k].to[0] = (gfloat) (cos (up) * sin (around));
		asked[k].to[1] = (gfloat) sin (up);
		asked[k].to[2] = (gfloat) (-cos (up) * cos (around));
	}
	for (i = 0; i < self->n_heads; i++)
	{
		if (!self->heads[i].standing)
			continue;
		self->first = self->heads[i].answers->len;
		g_array_append_vals (self->heads[i].answers, asked, PER_ROUND);
		for (k = 0; k < PER_ROUND; k++)
			self->trials[n++] = i * PER_ROUND + k;
	}
	shuffle (self, self->trials, n);
	self->n_trials = n;
	self->at = 0;
	if (standing == 2)
		self->finals++;
	self->noise = lrg_random_stream_next_uint (self->random);
}

static gdouble
mean_cost (const Head *head)
{
	gdouble sum = 0.0;
	guint   n = 0;
	guint   i;

	for (i = 0; i < head->answers->len; i++)
	{
		const Answer *a = &g_array_index (head->answers, Answer, i);

		if (a->answered)
		{
			sum += a->cost;
			n++;
		}
	}
	return n > 0 ? sum / n : 0.0;
}

/* By how many of its standard errors @other is worse than @best, over the directions
 * both have played.  The hundredth keeps a few equal answers from being sure of
 * anything. */
static gdouble
how_clearly_worse (const Head *best,
                   const Head *other)
{
	const guint n_both = MIN (best->answers->len, other->answers->len);
	gdouble     sum = 0.0;
	gdouble     squares = 0.0;
	guint       n = 0;
	guint       i;

	for (i = 0; i < n_both; i++)
	{
		const Answer *a = &g_array_index (best->answers, Answer, i);
		const Answer *b = &g_array_index (other->answers, Answer, i);

		if (a->answered && b->answered)
		{
			sum += b->cost - a->cost;
			squares += (b->cost - a->cost) * (b->cost - a->cost);
			n++;
		}
	}
	if (n == 0)
		return 0.0;
	sum /= n;
	return sum / sqrt ((MAX (squares / n - sum * sum, 0.0) + 0.01) / n);
}

/* Of those that stand; the first of equals. */
static guint
find_best (LrgHrtfFitting *self)
{
	guint   best = self->n_heads;
	gdouble least = 0.0;
	guint   i;

	for (i = 0; i < self->n_heads; i++)
	{
		gdouble cost;

		if (!self->heads[i].standing)
			continue;
		cost = mean_cost (&self->heads[i]);
		if (best == self->n_heads || cost < least - 1e-9)
		{
			best = i;
			least = cost;
		}
	}
	return best;
}

/* After a round: who is clearly worse goes, and of more than two the worse half. */
static void
end_round (LrgHrtfFitting *self)
{
	const guint best = find_best (self);
	guint       standing;
	guint       keep;
	guint       i;

	standing = count_standing (self);
	keep = standing > 2 ? (standing + 1u) / 2u : 2u;
	for (i = 0; i < self->n_heads; i++)
		if (i != best && self->heads[i].standing && how_clearly_worse (&self->heads[best], &self->heads[i]) > 2.0)
			self->heads[i].standing = FALSE;
	for (standing = count_standing (self); standing > keep; standing--)
	{
		guint   worst = best;
		gdouble most = -1.0;

		for (i = 0; i < self->n_heads; i++)
			if (i != best && self->heads[i].standing && mean_cost (&self->heads[i]) >= most - 1e-9)
			{
				worst = i;
				most = mean_cost (&self->heads[i]);
			}
		self->heads[worst].standing = FALSE;
	}
	if (standing < 2 || self->finals == LAST_ROUNDS)
	{
		self->n_trials = 0;
		self->at = 0;
		return;
	}
	begin_round (self);
}

static void
lrg_hrtf_fitting_finalize (GObject *object)
{
	LrgHrtfFitting *self = LRG_HRTF_FITTING (object);
	guint           i;

	for (i = 0; i < self->n_heads; i++)
	{
		g_free (self->heads[i].name);
		g_clear_object (&self->heads[i].head);
		g_clear_object (&self->heads[i].plays);
		g_clear_pointer (&self->heads[i].answers, g_array_unref);
	}
	g_free (self->heads);
	g_free (self->trials);
	g_clear_object (&self->random);
	G_OBJECT_CLASS (lrg_hrtf_fitting_parent_class)->finalize (object);
}

static void
lrg_hrtf_fitting_class_init (LrgHrtfFittingClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_hrtf_fitting_finalize;
}

static void
lrg_hrtf_fitting_init (LrgHrtfFitting *self)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (deck); i++)
		self->order[i] = i;
	self->dealt = G_N_ELEMENTS (deck);
}

LrgHrtfFitting *
lrg_hrtf_fitting_new (const gchar * const  *heads,
                      guint64               seed,
                      GError              **error)
{
	g_autoptr(LrgHrtfFitting) self = NULL;
	g_autoptr(GPtrArray)      names = g_ptr_array_new_with_free_func (g_free);
	guint                     i, k;

	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (heads != NULL)
	{
		for (i = 0; heads[i] != NULL; i++)
			g_ptr_array_add (names, g_strdup (heads[i]));
	}
	else
	{
		g_auto(GStrv) all = lrg_hrtf_list_names ();

		/* the one that hears when nobody chose is the one to beat */
		for (i = 0; all[i] != NULL; i++)
			g_ptr_array_insert (names, strcmp (all[i], "ku100") == 0 ? 0 : -1, g_strdup (all[i]));
	}
	for (i = 0; i < names->len; i++)
		for (k = 0; k < i; k++)
			if (strcmp (g_ptr_array_index (names, i), g_ptr_array_index (names, k)) == 0)
			{
				g_set_error (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_INVALID, "the head \"%s\" is there twice",
				             (const gchar *) g_ptr_array_index (names, i));
				return NULL;
			}
	if (names->len < 2 || names->len > MOST_HEADS)
	{
		g_set_error (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_INVALID,
		             "a listening test needs 2 to %u heads, not %u", MOST_HEADS, names->len);
		return NULL;
	}

	self = g_object_new (LRG_TYPE_HRTF_FITTING, NULL);
	self->random = lrg_random_stream_new (seed, 41);
	self->heads = g_new0 (Head, names->len);
	self->trials = g_new0 (guint, names->len * PER_ROUND);
	for (i = 0; i < names->len; i++)
	{
		Head        *head = &self->heads[i];
		const gchar *name = g_ptr_array_index (names, i);

		self->n_heads++;
		head->name = g_strdup (name);
		head->standing = TRUE;
		head->answers = g_array_new (FALSE, TRUE, sizeof (Answer));
		head->head = g_file_test (name, G_FILE_TEST_IS_REGULAR) ? lrg_hrtf_new_from_file (name, error)
		                                                        : lrg_hrtf_new_named (name, error);
		if (head->head == NULL)
			return NULL;
	}
	begin_round (self);
	return g_steal_pointer (&self);
}

/* What is asked now, or NULL when it is over. */
static Answer *
get_asked (LrgHrtfFitting  *self,
           Head           **out_head)
{
	guint trial;

	if (self->at >= self->n_trials)
		return NULL;
	trial = self->trials[self->at];
	*out_head = &self->heads[trial / PER_ROUND];
	return &g_array_index ((*out_head)->answers, Answer, self->first + trial % PER_ROUND);
}

const gchar *
lrg_hrtf_fitting_get_trial (LrgHrtfFitting *self,
                            gfloat         *out_direction)
{
	const Answer *asked;
	Head         *head = NULL;

	g_return_val_if_fail (LRG_IS_HRTF_FITTING (self), NULL);

	asked = get_asked (self, &head);
	if (asked == NULL)
		return NULL;
	if (out_direction != NULL)
		memcpy (out_direction, asked->to, sizeof asked->to);
	return head->name;
}

LrgWaveData *
lrg_hrtf_fitting_render (LrgHrtfFitting *self,
                         guint           rate)
{
	g_autoptr(LrgRandomStream) random = NULL;
	g_autofree gfloat         *out = NULL;
	const Answer              *asked;
	Head                      *head = NULL;
	guint                      blocks;
	guint                      b, i;
	gdouble                    low = 0.0;
	gdouble                    sum = 0.0;
	gfloat                     loud;

	g_return_val_if_fail (LRG_IS_HRTF_FITTING (self), NULL);
	g_return_val_if_fail (rate >= 8000 && rate <= 192000, NULL);

	asked = get_asked (self, &head);
	if (asked == NULL)
		return NULL;
	if (head->plays == NULL || head->rate != rate)
	{
		g_clear_object (&head->plays);
		head->plays = lrg_binaural_new (head->head, rate, 1, NULL);
		head->rate = rate;
		if (head->plays == NULL)
			return NULL;
	}
	lrg_binaural_clear (head->plays);
	random = lrg_random_stream_new (self->noise, 42);
	blocks = rate / LRG_BINAURAL_BLOCK + 2u;
	out = g_new0 (gfloat, 2u * LRG_BINAURAL_BLOCK * blocks);
	for (b = 0; b < blocks; b++)
	{
		gfloat in[LRG_BINAURAL_BLOCK];

		for (i = 0; i < LRG_BINAURAL_BLOCK; i++)
		{
			/* a quarter of a second, a tenth of silence; edges of a hundredth */
			const gdouble t = (gdouble) (b * LRG_BINAURAL_BLOCK + i) / rate;
			const gdouble in_burst = t < 0.95 ? fmod (t, 0.35) : 1.0;
			const gdouble edge = CLAMP (MIN (in_burst, 0.25 - in_burst) / 0.01, 0.0, 1.0);
			const gdouble white = 2.0 * lrg_random_stream_next_double (random) - 1.0;

			/* nothing is told apart by what is below 300 Hz */
			low += (1.0 - exp (-2.0 * G_PI * 300.0 / rate)) * (white - low);
			in[i] = (gfloat) (edge * edge * (3.0 - 2.0 * edge) * (white - low));
		}
		lrg_binaural_add (head->plays, 0, in, asked->to);
		(void) lrg_binaural_render (head->plays, out + 2u * LRG_BINAURAL_BLOCK * b);
	}
	/* a head that is louder must not seem better for it */
	for (i = 0; i < 2u * LRG_BINAURAL_BLOCK * blocks; i++)
		sum += (gdouble) out[i] * out[i];
	loud = (gfloat) (0.06 / sqrt (sum / (2.0 * LRG_BINAURAL_BLOCK * blocks) + 1e-20));
	for (i = 0; i < 2u * LRG_BINAURAL_BLOCK * blocks; i++)
		out[i] = CLAMP (out[i] * loud, -1.0f, 1.0f);
	return lrg_wave_data_new_from_samples (rate, 32, 2, (const guint8 *) out,
	                                       2u * LRG_BINAURAL_BLOCK * blocks * sizeof (gfloat));
}

gboolean
lrg_hrtf_fitting_answer (LrgHrtfFitting *self,
                         const gfloat   *direction)
{
	Answer *asked;
	Head   *head = NULL;
	gdouble size = 0.0;
	gfloat  heard[3] = { 0.0f, 0.0f, 0.0f };
	guint   i;

	g_return_val_if_fail (LRG_IS_HRTF_FITTING (self), FALSE);

	asked = get_asked (self, &head);
	if (asked == NULL)
		return FALSE;
	if (direction != NULL)
		size = sqrt ((gdouble) direction[0] * direction[0] + (gdouble) direction[1] * direction[1]
		             + (gdouble) direction[2] * direction[2]);
	asked->answered = TRUE;
	asked->front_back = fabsf (asked->to[2]) > CLEAR;
	asked->up_down = fabsf (asked->to[1]) > CLEAR;
	if (size > 1e-12 && isfinite (size))
	{
		gdouble along = 0.0;

		for (i = 0; i < 3; i++)
		{
			heard[i] = (gfloat) (direction[i] / size);
			along += (gdouble) heard[i] * asked->to[i];
		}
		asked->angle = acos (CLAMP (along, -1.0, 1.0)) * 180.0 / G_PI;
		asked->front_back_wrong = asked->front_back && heard[2] * asked->to[2] < 0.0f;
		asked->up_down_wrong = asked->up_down && heard[1] * asked->to[1] < 0.0f;
		asked->cost = (asked->front_back_wrong ? COST_FRONT_BACK : 0.0) + (asked->up_down_wrong ? COST_UP_DOWN : 0.0)
		              + COST_ANGLE * asked->angle / 180.0;
	}
	else
	{
		/* could not be told: as bad as it gets */
		asked->angle = 90.0;
		asked->front_back_wrong = asked->front_back;
		asked->up_down_wrong = asked->up_down;
		asked->cost = COST_FRONT_BACK + COST_UP_DOWN + COST_ANGLE;
	}
	self->n_answers++;
	self->noise = lrg_random_stream_next_uint (self->random);
	if (++self->at == self->n_trials)
		end_round (self);
	return self->at < self->n_trials;
}

guint
lrg_hrtf_fitting_get_n_answers (LrgHrtfFitting *self)
{
	g_return_val_if_fail (LRG_IS_HRTF_FITTING (self), 0);
	return self->n_answers;
}

guint
lrg_hrtf_fitting_get_n_left (LrgHrtfFitting *self)
{
	guint standing;
	guint finals;
	guint left;

	g_return_val_if_fail (LRG_IS_HRTF_FITTING (self), 0);

	left = self->n_trials - self->at;
	if (left == 0)
		return 0;
	finals = self->finals;
	for (standing = count_standing (self); standing > 2; )
	{
		standing = (standing + 1u) / 2u;
		left += standing * PER_ROUND;
		if (standing == 2)
			finals++;
	}
	return left + (LAST_ROUNDS - finals) * 2u * PER_ROUND;
}

const gchar *
lrg_hrtf_fitting_get_best (LrgHrtfFitting *self,
                           gdouble        *out_certainty)
{
	guint   best;
	gdouble least = G_MAXDOUBLE;
	guint   i;

	if (out_certainty != NULL)
		*out_certainty = 0.5;
	g_return_val_if_fail (LRG_IS_HRTF_FITTING (self), NULL);

	best = find_best (self);
	for (i = 0; i < self->n_heads; i++)
		if (i != best)
			least = MIN (least, how_clearly_worse (&self->heads[best], &self->heads[i]));
	/* the part of a normal distribution that lies below */
	if (out_certainty != NULL)
		*out_certainty = 0.5 * erfc (-MAX (least, 0.0) / G_SQRT2);
	return self->heads[best].name;
}

guint
lrg_hrtf_fitting_get_score (LrgHrtfFitting *self,
                            const gchar    *head,
                            gdouble        *out_angle,
                            gdouble        *out_front_back,
                            gdouble        *out_up_down)
{
	gdouble angle = 0.0;
	guint   n = 0;
	guint   sides[2] = { 0, 0 };
	guint   wrong[2] = { 0, 0 };
	guint   i, k;

	g_return_val_if_fail (LRG_IS_HRTF_FITTING (self), 0);
	g_return_val_if_fail (head != NULL, 0);

	for (i = 0; i < self->n_heads; i++)
	{
		if (strcmp (self->heads[i].name, head) != 0)
			continue;
		for (k = 0; k < self->heads[i].answers->len; k++)
		{
			const Answer *a = &g_array_index (self->heads[i].answers, Answer, k);

			if (!a->answered)
				continue;
			n++;
			angle += a->angle;
			sides[0] += a->front_back ? 1u : 0u;
			wrong[0] += a->front_back_wrong ? 1u : 0u;
			sides[1] += a->up_down ? 1u : 0u;
			wrong[1] += a->up_down_wrong ? 1u : 0u;
		}
	}
	if (out_angle != NULL)
		*out_angle = n > 0 ? angle / n : 0.0;
	if (out_front_back != NULL)
		*out_front_back = sides[0] > 0 ? (gdouble) wrong[0] / sides[0] : 0.0;
	if (out_up_down != NULL)
		*out_up_down = sides[1] > 0 ? (gdouble) wrong[1] / sides[1] : 0.0;
	return n;
}
