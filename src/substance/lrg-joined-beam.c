/* lrg-joined-beam.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgJoinedBeam.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-grain.h"
#include "lrg-joined-beam.h"
#include "lrg-make-private.h"

#define PIECES  32u                     /* along it */
#define PLANKS  6u
#define PER     (2u + PLANKS)           /* unknowns at a place: down, slope, and along for each plank */
#define SIZE    ((PIECES + 1u) * PER)
#define BAND    (2u * PER)
#define COLUMNS 64u
#define TEST_TIME 300.0

typedef struct
{
	LrgStuff *stuff;
	gdouble   thickness;
	gdouble   stiffness;
	gdouble   pulled;               /* Pa it bears */
	gdouble   pressed;
	gdouble   age[PIECES];
	gdouble   load[PIECES];         /* share of its strength, in each piece */
	gboolean  broken[PIECES];
} Plank;

typedef struct
{
	gdouble  at;                    /* m */
	gdouble  slip;                  /* m that have stayed, with a sign */
	gdouble  most;                  /* m it has given, there and back */
	gdouble  age;
	gdouble  load;
	gdouble  force;                 /* N */
	gboolean gone;
} Peg;

struct _LrgJoinedBeam
{
	GObject           parent_instance;

	gdouble           length;
	gdouble           width;
	Plank             planks[PLANKS];
	guint             n;
	LrgFastening     *fastening;
	guint             columns;
	guint             rows;
	Peg               pegs[PLANKS][COLUMNS];
	LrgFasteningHold *holds[PLANKS];
	guint             revision;
	gdouble           force;
	gdouble           at;
	gdouble           spread;
	gdouble           everywhere;
	gdouble           x[SIZE];
	gdouble           first_break;          /* 0 to 1; below 0: none */
	gdouble           creaked;              /* m of slip that was not heard yet */
	gdouble           creaked_with;
	gdouble           snapped;              /* N that a plank let go, not heard yet */
	gdouble           popped;               /* N a peg let go */
	guint64           random;
};

G_DEFINE_FINAL_TYPE (LrgJoinedBeam, lrg_joined_beam, G_TYPE_OBJECT)

static void
forget_holds (LrgJoinedBeam *self)
{
	guint i;

	for (i = 0; i < PLANKS; i++)
		g_clear_pointer (&self->holds[i], lrg_fastening_hold_free);
}

static void
lrg_joined_beam_finalize (GObject *object)
{
	LrgJoinedBeam *self = LRG_JOINED_BEAM (object);
	guint          i;

	forget_holds (self);
	for (i = 0; i < self->n; i++)
		lrg_stuff_free (self->planks[i].stuff);
	g_clear_object (&self->fastening);
	G_OBJECT_CLASS (lrg_joined_beam_parent_class)->finalize (object);
}

static void
lrg_joined_beam_class_init (LrgJoinedBeamClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_joined_beam_finalize;
}

static void
lrg_joined_beam_init (LrgJoinedBeam *self)
{
	self->at = 0.5;
	self->first_break = -1.0;
	self->random = 5;
}

LrgJoinedBeam *
lrg_joined_beam_new (gdouble length,
                     gdouble width)
{
	LrgJoinedBeam *self = g_object_new (LRG_TYPE_JOINED_BEAM, NULL);

	self->length = make_within (length, 1e-3, 1e4);
	self->width = make_within (width, 1e-4, 1e3);
	return self;
}

void
lrg_joined_beam_add_plank (LrgJoinedBeam  *self,
                           const LrgStuff *stuff,
                           gdouble         thickness)
{
	Plank   *plank;
	LrgGrain grain;

	g_return_if_fail (LRG_IS_JOINED_BEAM (self) && stuff != NULL);
	if (self->n >= PLANKS)
		return;
	plank = &self->planks[self->n++];
	plank->stuff = lrg_stuff_copy (stuff);
	plank->thickness = make_within (thickness, 1e-5, 10.0);
	lrg_grain_read (&grain, stuff);
	plank->stiffness = grain.stiffness;
	plank->pulled = grain.tension;
	/* Wood that is crushed at one edge does not come apart; what tears does.  So
	 * the pressed side counts only for what is brittle there. */
	plank->pressed = grain.compression * 1.6;
	forget_holds (self);
}

void
lrg_joined_beam_set_fastening (LrgJoinedBeam *self,
                               LrgFastening  *fastening,
                               guint          columns,
                               guint          rows)
{
	guint i;
	guint j;

	g_return_if_fail (LRG_IS_JOINED_BEAM (self) && (fastening == NULL || LRG_IS_FASTENING (fastening)));
	g_set_object (&self->fastening, fastening);
	self->columns = fastening != NULL ? CLAMP (columns, 1u, COLUMNS) : 0;
	self->rows = CLAMP (rows, 1u, 100u);
	memset (self->pegs, 0, sizeof self->pegs);
	for (i = 0; i < PLANKS; i++)
		for (j = 0; j < self->columns; j++)
			self->pegs[i][j].at = self->length * (j + 0.5) / self->columns;
	forget_holds (self);
}

void
lrg_joined_beam_set_load (LrgJoinedBeam *self,
                          gdouble        force,
                          gdouble        at,
                          gdouble        spread,
                          gdouble        everywhere)
{
	g_return_if_fail (LRG_IS_JOINED_BEAM (self));
	self->force = isfinite (force) ? CLAMP (force, -1e12, 1e12) : 0.0;
	self->at = make_within (at, 0.0, 1.0);
	self->spread = make_within (spread, 0.0, self->length);
	self->everywhere = isfinite (everywhere) ? CLAMP (everywhere, -1e12, 1e12) : 0.0;
}

static const LrgFasteningHold *
hold_between (LrgJoinedBeam *self,
              guint          i)
{
	const guint revision = lrg_fastening_get_revision (self->fastening);

	if (revision != self->revision)
		forget_holds (self);
	self->revision = revision;
	if (self->holds[i] == NULL)
	{
		LrgFasteningCase what = { 0 };

		/* from above: the upper plank is under the heads */
		what.near = self->planks[i + 1u].stuff;
		what.far = self->planks[i].stuff;
		what.near_thickness = self->planks[i + 1u].thickness;
		what.far_thickness = self->planks[i].thickness;
		what.axis_angle = 0.5 * G_PI;
		what.area = self->length * self->width / (self->columns * self->rows);
		what.length = self->length / self->columns;
		self->holds[i] = lrg_fastening_get_hold (self->fastening, &what);
	}
	return self->holds[i];
}

/* Deflection and slope over a piece of length @l at @s, from both its ends. */
static void
bend_shape (gdouble  s,
            gdouble  l,
            gdouble *w,             /* of: down, slope, down, slope */
            gdouble *slope)
{
	if (w != NULL)
	{
		w[0] = 1.0 - 3.0 * s * s + 2.0 * s * s * s;
		w[1] = l * (s - 2.0 * s * s + s * s * s);
		w[2] = 3.0 * s * s - 2.0 * s * s * s;
		w[3] = l * (s * s * s - s * s);
	}
	if (slope != NULL)
	{
		slope[0] = (6.0 * s * s - 6.0 * s) / l;
		slope[1] = 1.0 - 4.0 * s + 3.0 * s * s;
		slope[2] = -slope[0];
		slope[3] = 3.0 * s * s - 2.0 * s;
	}
}

static void
add (gdouble (*k)[BAND],
     guint     row,
     guint     column,
     gdouble   value)
{
	if (column >= row)
		k[row][column - row] += value;
}

/* A push along between two planks: @a u = slip */
static guint
slip_row (LrgJoinedBeam *self,
          guint          between,
          gdouble        at,
          guint         *which,
          gdouble       *a)
{
	const gdouble l = self->length / PIECES;
	const guint   piece = MIN ((guint) (at / l), PIECES - 1u);
	const gdouble s = at / l - piece;
	const gdouble apart = 0.5 * (self->planks[between].thickness + self->planks[between + 1u].thickness);
	gdouble       slope[4];

	/* down is positive, so a plank above moves back by the slope */
	bend_shape (s, l, NULL, slope);
	which[0] = piece * PER;
	which[1] = piece * PER + 1u;
	which[2] = (piece + 1u) * PER;
	which[3] = (piece + 1u) * PER + 1u;
	a[0] = apart * slope[0];
	a[1] = apart * slope[1];
	a[2] = apart * slope[2];
	a[3] = apart * slope[3];
	which[4] = piece * PER + 2u + between;
	which[5] = (piece + 1u) * PER + 2u + between;
	which[6] = which[4] + 1u;
	which[7] = which[5] + 1u;
	a[4] = -(1.0 - s);
	a[5] = -s;
	a[6] = 1.0 - s;
	a[7] = s;
	return 8;
}

/* All in one: K x = f, with pegs as springs that yield at a slip. */
static gboolean
solve (LrgJoinedBeam *self)
{
	g_autofree gdouble *memory = g_new0 (gdouble, SIZE * BAND);
	gdouble           (*k)[BAND] = (gdouble (*)[BAND]) (gpointer) memory;
	gdouble            *f = self->x;
	const gdouble       l = self->length / PIECES;
	gdouble             strongest = 0.0;
	guint               e;
	guint               i;
	guint               j;
	guint               m;

	memset (f, 0, SIZE * sizeof (gdouble));
	for (e = 0; e < PIECES; e++)
	{
		const guint base = e * PER;
		const guint at[4] = { base, base + 1u, base + PER, base + PER + 1u };
		gdouble     bends = 0.0;

		for (i = 0; i < self->n; i++)
		{
			const Plank  *p = &self->planks[i];
			const gdouble left = p->broken[e] ? 1e-7 : 1.0;
			const gdouble area = p->stiffness * self->width * p->thickness * left;

			bends += area * p->thickness * p->thickness / 12.0;
			add (k, base + 2u + i, base + 2u + i, area / l);
			add (k, base + 2u + i, base + PER + 2u + i, -area / l);
			add (k, base + PER + 2u + i, base + PER + 2u + i, area / l);
		}
		{
			const gdouble b = bends / (l * l * l);
			const gdouble own[4][4] = { { 12.0, 6.0 * l, -12.0, 6.0 * l }, { 6.0 * l, 4.0 * l * l, -6.0 * l, 2.0 * l * l },
				                        { -12.0, -6.0 * l, 12.0, -6.0 * l }, { 6.0 * l, 2.0 * l * l, -6.0 * l, 4.0 * l * l } };

			for (i = 0; i < 4; i++)
				for (j = 0; j < 4; j++)
					add (k, at[i], at[j], b * own[i][j]);
		}
		/* loads: those all along, and the part of the one in the middle */
		for (m = 0; m < 4; m++)
		{
			static const gdouble points[4] = { 0.0694318442, 0.3300094782, 0.6699905218, 0.9305681558 };
			static const gdouble weights[4] = { 0.1739274226, 0.3260725774, 0.3260725774, 0.1739274226 };
			const gdouble        spread = MAX (self->spread, 2.0 * l);
			const gdouble        middle = CLAMP (self->at * self->length, 0.5 * spread, self->length - 0.5 * spread);
			const gdouble        x = (e + points[m]) * l;
			gdouble              q = self->everywhere;
			gdouble              w[4];

			if (self->spread > 0.0 && fabs (x - middle) <= 0.5 * spread)
				q += self->force / spread;
			bend_shape (points[m], l, w, NULL);
			for (i = 0; i < 4; i++)
				f[at[i]] += q * weights[m] * l * w[i];
		}
	}
	if (self->spread <= 0.0)
	{
		const guint piece = MIN ((guint) (self->at * PIECES), PIECES - 1u);
		gdouble     w[4];

		bend_shape (self->at * PIECES - piece, l, w, NULL);
		for (i = 0; i < 4; i++)
			f[(piece + i / 2u) * PER + i % 2u] += self->force * w[i];
	}
	for (i = 0; i + 1u < self->n; i++)
		for (j = 0; j < self->columns; j++)
		{
			const LrgFasteningHold *hold = hold_between (self, i);
			const Peg              *peg = &self->pegs[i][j];
			const gdouble           stiff = hold->shear_stiffness * self->rows;
			guint                   which[8];
			gdouble                 a[8];
			guint                   n;

			if (peg->gone)
				continue;
			n = slip_row (self, i, peg->at, which, a);
			for (m = 0; m < n; m++)
			{
				f[which[m]] += stiff * peg->slip * a[m];
				for (e = 0; e < n; e++)
					add (k, which[m], which[e], stiff * a[m] * a[e]);
			}
		}
	/* supports; and each plank is kept from sliding away in its middle, by hardly
	 * anything */
	for (i = 0; i < SIZE; i++)
		strongest = MAX (strongest, k[i][0]);
	k[0][0] += 1e6 * strongest;
	k[PIECES * PER][0] += 1e6 * strongest;
	for (e = 0; e <= PIECES; e++)
		for (i = 0; i < PLANKS; i++)
			k[e * PER + 2u + i][0] += i < self->n ? 1e-9 * strongest : strongest;
	/* Cholesky within the band */
	for (i = 0; i < SIZE; i++)
	{
		const gdouble pivot = k[i][0];

		if (!(pivot > 0.0) || !isfinite (pivot))
			return FALSE;
		for (j = 1; j < BAND && i + j < SIZE; j++)
		{
			const gdouble factor = k[i][j] / pivot;

			if (factor == 0.0)
				continue;
			for (m = j; m < BAND; m++)
				k[i + j][m - j] -= factor * k[i][m];
			f[i + j] -= factor * f[i];
		}
	}
	for (i = SIZE; i-- > 0;)
	{
		for (j = 1; j < BAND && i + j < SIZE; j++)
			f[i] -= k[i][j] * f[i + j];
		f[i] /= k[i][0];
	}
	for (i = 0; i < SIZE; i++)
		if (!isfinite (f[i]))
			return FALSE;
	return TRUE;
}

/* Pa at the lower and upper face of a plank at both ends of a piece: the most
 * that pulls and the most that presses. */
static void
find_stress (const LrgJoinedBeam *self,
             guint                plank,
             guint                piece,
             gdouble             *pulls,
             gdouble             *presses)
{
	const gdouble  l = self->length / PIECES;
	const gdouble *a = self->x + piece * PER;
	const gdouble *b = a + PER;
	const gdouble  along = (b[2u + plank] - a[2u + plank]) / l;
	const gdouble  half = 0.5 * self->planks[plank].thickness;
	guint          end;

	*pulls = *presses = 0.0;
	for (end = 0; end < 2; end++)
	{
		const gdouble s = end;
		/* w'' of the two slopes and the two places */
		const gdouble curve = ((12.0 * s - 6.0) * (a[0] - b[0]) / l + (6.0 * s - 4.0) * a[1] + (6.0 * s - 2.0) * b[1]) / l;
		const gdouble bends = fabs (curve) * half;

		*pulls = MAX (*pulls, self->planks[plank].stiffness * (along + bends));
		*presses = MAX (*presses, -self->planks[plank].stiffness * (along - bends));
	}
}

guint
lrg_joined_beam_step (LrgJoinedBeam *self,
                      gdouble        seconds)
{
	guint gone = 0;
	guint round;
	guint i;
	guint j;
	guint e;

	g_return_val_if_fail (LRG_IS_JOINED_BEAM (self), 0);
	seconds = make_within (seconds, 0.0, 1e12);
	if (self->n == 0 || lrg_joined_beam_get_broken (self, NULL) >= self->n)
		return 0;
	for (round = 0; round < 400u; round++)
	{
		gdouble  worst = 1.0;
		guint    plank = 0;
		guint    piece = 0;
		gboolean slips = FALSE;

		if (!solve (self))
			break;
		/* pegs that bear more than they can give: all of them at a time, until
		 * nothing moves any more */
		for (i = 0; i + 1u < self->n; i++)
			for (j = 0; j < self->columns; j++)
			{
				const LrgFasteningHold *hold = hold_between (self, i);
				Peg                    *peg = &self->pegs[i][j];
				const gdouble           stiff = hold->shear_stiffness * self->rows;
				const gdouble           most = hold->shear * self->rows * (1.0 + hold->decade * log10 (TEST_TIME / 0.01));
				gdouble                 slip = 0.0;
				gdouble                 a[8];
				guint                   which[8];
				guint                   n;
				guint                   m;

				if (peg->gone)
					continue;
				n = slip_row (self, i, peg->at, which, a);
				for (m = 0; m < n; m++)
					slip += a[m] * self->x[which[m]];
				peg->force = stiff * (slip - peg->slip);
				peg->load = hold->shear > 0.0 ? MIN (fabs (peg->force) / (hold->shear * self->rows), 1e9) : 1e9;
				if (fabs (peg->force) > 1.002 * most)
				{
					const gdouble more = (fabs (peg->force) - most) / stiff;

					peg->slip += copysign (more, peg->force);
					peg->most += more;
					self->creaked += more;
					self->creaked_with = MAX (self->creaked_with, most);
					slips = TRUE;
					if (peg->most > hold->shear_slip)
					{
						peg->gone = TRUE;
						peg->load = 0.0;
						self->popped = MAX (self->popped, most);
						gone++;
					}
				}
			}
		if (slips)
			continue;
		for (i = 0; i < self->n; i++)
			for (e = 0; e < PIECES; e++)
			{
				Plank  *p = &self->planks[i];
				gdouble pulls;
				gdouble presses;

				if (p->broken[e])
				{
					p->load[e] = 0.0;
					continue;
				}
				find_stress (self, i, e, &pulls, &presses);
				p->load[e] = MAX (pulls / p->pulled, presses / p->pressed);
				if (p->load[e] / (1.0 + 0.063 * log10 (TEST_TIME / 0.01)) > worst)
				{
					worst = p->load[e] / (1.0 + 0.063 * log10 (TEST_TIME / 0.01));
					plank = i;
					piece = e;
				}
			}
		if (worst <= 1.0)
			break;
		self->planks[plank].broken[piece] = TRUE;
		if (self->first_break < 0.0)
			self->first_break = (piece + 0.5) / PIECES;
		self->snapped += self->planks[plank].pulled * self->width * self->planks[plank].thickness * 0.25;
		gone++;
		if (lrg_joined_beam_get_broken (self, NULL) >= self->n)
			return gone;
	}
	/* what is loaded for long gives way at less */
	for (i = 0; i < self->n && seconds > 0.0; i++)
	{
		for (e = 0; e < PIECES; e++)
		{
			Plank *p = &self->planks[i];

			if (p->broken[e] || p->load[e] <= 0.0)
				continue;
			p->age[e] += seconds / make_time_to_fail (p->load[e], 0.063);
			if (p->age[e] >= 1.0)
			{
				p->broken[e] = TRUE;
				if (self->first_break < 0.0)
					self->first_break = (e + 0.5) / PIECES;
				self->snapped += p->pulled * self->width * p->thickness * 0.25;
				gone++;
				break;          /* the next step finds out what that does */
			}
		}
		for (j = 0; i + 1u < self->n && j < self->columns; j++)
		{
			const LrgFasteningHold *hold = hold_between (self, i);
			Peg                    *peg = &self->pegs[i][j];

			if (peg->gone || peg->load <= 0.0 || hold->decade <= 0.0)
				continue;
			{
				const gdouble older = MIN (seconds / make_time_to_fail (peg->load, hold->decade), 1.0);
				const gdouble more = older * hold->shear_slip;

				/* a nail creeps before it goes */
				peg->age += older;
				peg->slip += copysign (more, peg->force);
				peg->most += more;
				self->creaked += more;
				self->creaked_with = MAX (self->creaked_with, fabs (peg->force));
				if (peg->age >= 1.0 || peg->most > hold->shear_slip)
				{
					peg->gone = TRUE;
					self->popped = MAX (self->popped, fabs (peg->force));
					gone++;
				}
			}
		}
	}
	return gone;
}

gdouble
lrg_joined_beam_get_deflection (LrgJoinedBeam *self,
                                gdouble        at)
{
	guint   piece;
	gdouble w[4];

	g_return_val_if_fail (LRG_IS_JOINED_BEAM (self), 0.0);
	at = make_within (at, 0.0, 1.0) * PIECES;
	piece = MIN ((guint) at, PIECES - 1u);
	bend_shape (at - piece, self->length / PIECES, w, NULL);
	return w[0] * self->x[piece * PER] + w[1] * self->x[piece * PER + 1u] + w[2] * self->x[(piece + 1u) * PER] + w[3] * self->x[(piece + 1u) * PER + 1u];
}

gdouble
lrg_joined_beam_get_shift (LrgJoinedBeam *self,
                           guint          plank,
                           gdouble        at)
{
	guint piece;

	g_return_val_if_fail (LRG_IS_JOINED_BEAM (self) && plank < self->n, 0.0);
	at = make_within (at, 0.0, 1.0) * PIECES;
	piece = MIN ((guint) at, PIECES - 1u);
	return self->x[piece * PER + 2u + plank] * (piece + 1.0 - at) + self->x[(piece + 1u) * PER + 2u + plank] * (at - piece);
}

gdouble
lrg_joined_beam_get_stress (LrgJoinedBeam *self,
                            guint          plank,
                            gdouble        at)
{
	g_return_val_if_fail (LRG_IS_JOINED_BEAM (self) && plank < self->n, 0.0);
	return self->planks[plank].load[MIN ((guint) (make_within (at, 0.0, 1.0) * PIECES), PIECES - 1u)];
}

gboolean
lrg_joined_beam_get_fastened (LrgJoinedBeam *self,
                              guint          between,
                              guint          column,
                              gdouble       *out_at,
                              gdouble       *out_load,
                              gdouble       *out_slip)
{
	const Peg *peg;

	g_return_val_if_fail (LRG_IS_JOINED_BEAM (self) && between + 1u < self->n && column < self->columns, FALSE);
	peg = &self->pegs[between][column];
	if (out_at != NULL)
		*out_at = peg->at / self->length;
	if (out_load != NULL)
		*out_load = peg->load;
	if (out_slip != NULL)
		*out_slip = peg->most;
	return !peg->gone;
}

gdouble
lrg_joined_beam_get_left (LrgJoinedBeam *self)
{
	guint left = 0;
	guint all = 0;
	guint i;
	guint j;

	g_return_val_if_fail (LRG_IS_JOINED_BEAM (self), 0.0);
	for (i = 0; i + 1u < self->n; i++)
		for (j = 0; j < self->columns; j++)
		{
			all++;
			left += !self->pegs[i][j].gone;
		}
	return all > 0 ? (gdouble) left / all : 1.0;
}

gboolean
lrg_joined_beam_plank_is_broken (LrgJoinedBeam *self,
                                 guint          plank)
{
	guint e;

	g_return_val_if_fail (LRG_IS_JOINED_BEAM (self) && plank < self->n, FALSE);
	for (e = 0; e < PIECES; e++)
		if (self->planks[plank].broken[e])
			return TRUE;
	return FALSE;
}

guint
lrg_joined_beam_get_broken (LrgJoinedBeam *self,
                            gdouble       *out_at)
{
	guint n = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_JOINED_BEAM (self), 0);
	for (i = 0; i < self->n; i++)
		n += lrg_joined_beam_plank_is_broken (self, i);
	if (out_at != NULL)
		*out_at = MAX (self->first_break, 0.0);
	return n;
}

guint
lrg_joined_beam_get_n_planks (LrgJoinedBeam *self)
{
	g_return_val_if_fail (LRG_IS_JOINED_BEAM (self), 0);
	return self->n;
}

LrgAirPulse *
lrg_joined_beam_make_sound (LrgJoinedBeam *self,
                            const gfloat  *position,
                            gdouble        time)
{
	const guint         n = LRG_AIR_PULSE_RATE / 6u;
	const guint         slips = (guint) MIN (self->creaked / 4e-5, 40.0);
	g_autofree gdouble *steps = NULL;
	g_autofree gfloat  *force = NULL;
	LrgSoundingPlate    plate;
	gdouble             now = 0.0;
	gdouble             thickness = 0.0;
	guint               i;

	g_return_val_if_fail (LRG_IS_JOINED_BEAM (self) && position != NULL, NULL);
	if (self->n == 0 || (slips == 0 && self->snapped <= 0.0 && self->popped <= 0.0))
		return NULL;
	for (i = 0; i < self->n; i++)
		thickness += self->planks[i].thickness;
	lrg_sounding_plate_init (&plate, self->planks[0].stuff, self->length, self->width, self->fastening != NULL ? thickness : self->planks[0].thickness);
	steps = g_new0 (gdouble, n);
	force = g_new0 (gfloat, n);
	/* A nail bites and lets go again, each time by a bit of its load. */
	for (i = 0; i < slips; i++)
		steps[(guint) (make_unit (&self->random) * (n - 1u))] += 0.05 * self->creaked_with * (0.3 + make_unit (&self->random));
	/* A plank tears fibre by fibre within some milliseconds, the last at once. */
	for (i = 0; i < 24u && self->snapped > 0.0; i++)
		steps[(guint) (pow (make_unit (&self->random), 2.0) * LRG_AIR_PULSE_RATE / 60.0)] += self->snapped / 24.0;
	if (self->popped > 0.0)
		steps[(guint) (make_unit (&self->random) * LRG_AIR_PULSE_RATE / 50.0)] += self->popped;
	for (i = 0; i < n; i++)
	{
		now = now * (1.0 - 1.0 / 500.0) + steps[i];
		force[i] = (gfloat) -now;
	}
	self->creaked = self->creaked_with = self->snapped = self->popped = 0.0;
	return lrg_sounding_plate_strike (&plate, force, n, position, time);
}
