/* lrg-groom-solve-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * GroomSolve: the guides of a coat that swings, as hairs clamped in the skin that take up
 * room, rub dry on each other and lie on whatever is near.  Not installed.
 */

#pragma once

#include "lrg-groom-private.h"

G_BEGIN_DECLS

typedef struct
{
	gfloat x, y, z, w;
} GroomQ;

static inline GroomQ
gq_mul (GroomQ a,
        GroomQ b)
{
	GroomQ r;

	r.x = a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y;
	r.y = a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x;
	r.z = a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w;
	r.w = a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z;
	return r;
}

static inline GroomQ
gq_back (GroomQ a)
{
	a.x = -a.x;
	a.y = -a.y;
	a.z = -a.z;
	return a;
}

static inline GroomV3
gq_turn (GroomQ  q,
         GroomV3 v)
{
	const GroomV3 u = gv (q.x, q.y, q.z);

	return gv_mad (v, gv_cross (u, gv_mad (gv_cross (u, v), v, q.w)), 2.0f);
}

/* the smallest turn that takes unit @a to unit @b */
static inline GroomQ
gq_between (GroomV3 a,
            GroomV3 b)
{
	const GroomV3 c = gv_cross (a, b);
	GroomQ        q = { c.x, c.y, c.z, 1.0f + gv_dot (a, b) };
	gfloat        l = sqrtf (q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);

	if (l < 1e-4f)
	{
		const GroomV3 p = gv_perp (a);
		const GroomQ  half = { p.x, p.y, p.z, 0.0f };

		return half;
	}
	l = 1.0f / l;
	q.x *= l;
	q.y *= l;
	q.z *= l;
	q.w *= l;
	return q;
}

static inline GroomQ
gq_unit (GroomQ q)
{
	const gfloat l = sqrtf (q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
	const GroomQ none = { 0.0f, 0.0f, 0.0f, 1.0f };

	if (!(l > 1e-9f))
		return none;
	q.x /= l;
	q.y /= l;
	q.z /= l;
	q.w /= l;
	return q;
}

/* of one that is almost */
static inline GroomQ
gq_near_unit (GroomQ q)
{
	const gfloat s = 1.5f - 0.5f * (q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);

	q.x *= s;
	q.y *= s;
	q.z *= s;
	q.w *= s;
	return q;
}

/* where the skin is: @turn, @scale, then @at */
typedef struct
{
	GroomQ  turn;
	GroomV3 at;
	gfloat  scale;
} GroomFrame;

/* Something hair can touch, as it is at the end of a step: the nearest place of it, the way
 * out there, how round it is (0: flat), how fast it goes there. */
typedef struct
{
	GroomV3 at;
	GroomV3 normal;
	gfloat  radius;
	GroomV3 velocity;
	gfloat  grip;       /* dry friction */
	gboolean is_long;     /* a rope, and not a ball */
} GroomTouch;

#define GROOM_TOUCHES (3u)

/* The places of hair that ask what is near: nodes and the middles between them. */
typedef struct
{
	guint       n;
	gfloat     *points;     /* 3 each, in the world: where they will be, about */
	gfloat     *from;       /* 3 each: where they are */
	gfloat     *reach;      /* m, how far away something still counts */
	GroomTouch *touches;    /* GROOM_TOUCHES each */
	gfloat     *over;       /* how far over each of them it is */
	guint8     *many;
	gfloat      low[3];     /* of all, with their reach */
	gfloat      high[3];
	guint       turn;       /* how often it was asked */
	GroomV3    *last;       /* the way out of the nearest thing in the step before, or nothing */
	guint       per;        /* of these belong to one strand, one after the other */
} GroomSpots;

/* Keeps the nearest ones.  Ignored when it is out of reach. */
void _lrg_groom_spots_add (GroomSpots       *spots,
                           guint             spot,
                           const GroomTouch *touch);

/* The way out of the skin and how far it is, below 0 inside: 4 numbers a corner, x first. */
typedef struct
{
	gfloat  low[3];
	gfloat  cell;
	guint   n[3];
	gfloat *data;     /* NULL: there is none */
} GroomField3;

/* gradient and distance at @p; FALSE beyond the field */
static inline gboolean
_lrg_groom_field_at (const GroomField3 *f,
                     GroomV3            p,
                     gfloat            *out)
{
	const gfloat  by = 1.0f / f->cell, x = (p.x - f->low[0]) * by, y = (p.y - f->low[1]) * by, z = (p.z - f->low[2]) * by;
	const gfloat *v;
	gsize         row, layer;
	gfloat        tx, ty, tz;
	guint         i, j, l, k;

	if (f->data == NULL || !(x >= 0.0f && x < (gfloat) (f->n[0] - 1) && y >= 0.0f && y < (gfloat) (f->n[1] - 1) && z >= 0.0f && z < (gfloat) (f->n[2] - 1)))
		return FALSE;
	i = (guint) x;
	j = (guint) y;
	l = (guint) z;
	tx = x - (gfloat) i;
	ty = y - (gfloat) j;
	tz = z - (gfloat) l;
	row = 4 * (gsize) f->n[0];
	layer = row * f->n[1];
	v = f->data + l * layer + j * row + 4 * (gsize) i;
	for (k = 0; k < 4; k++, v++)
	{
		const gfloat a = v[0] + tx * (v[4] - v[0]), b = v[row] + tx * (v[row + 4] - v[row]);
		const gfloat c = v[layer] + tx * (v[layer + 4] - v[layer]), d = v[layer + row] + tx * (v[layer + row + 4] - v[layer + row]);
		const gfloat e = a + ty * (b - a), g = c + ty * (d - c);

		out[k] = e + tz * (g - e);
	}
	return TRUE;
}

typedef struct
{
	/* what a strand is */
	gdouble line;          /* kg/m */
	gdouble bends;         /* N m2 */
	gdouble room;          /* m: as wide as the hairs are together that a guide stands for */
	gdouble apart;         /* m between the roots of guides */
	/* and what they do to each other */
	gdouble rub_wet;       /* wet hair rubs by this times more */
	gdouble rub;           /* m2/s2: shear stress at which hair slides on hair, by its density */
	gdouble drags;         /* m2/s: what is added to that by how fast it is sheared */
	gdouble press;         /* m2/s2: what presses them together at rest, by its density */
	gdouble grip;          /* on the skin it grew on */
	gdouble above;         /* m over the skin that a guide keeps, or as at rest when that is less */
	gdouble comb;          /* 0 .. 1: how much of its weight the style carries */
	gdouble gravity[3];
	guint   parts;         /* of a step */
} GroomLaws;

typedef struct
{
	guint a;               /* node */
	guint b;               /* node before the place on the other strand */
	gfloat t;
	gfloat rub;            /* m/s2 */
	gfloat drags;          /* 1/s */
	gfloat room;           /* m that they keep apart */
} GroomPair;

typedef struct
{
	guint       n;         /* strands */
	guint       m;         /* nodes of each */
	guint      *many;      /* that are left of each */
	guint      *of;        /* the strand of each node */
	GroomV3    *rest;      /* in the space of the skin */
	GroomV3    *ways;      /* unit: from each node to the next at rest */
	gfloat     *kink;      /* 2 a node: cosine and sine of the bend there at rest */
	gfloat     *length;    /* m from each node to the next, by the scale of the skin */
	GroomV3    *carried;   /* m/s2 by which the style carries them, in the space of the skin */
	gfloat     *clear;     /* 2 a node: m over the skin at rest, there and half way on */
	gfloat     *stiff;     /* by strand: bending, 1 as its material */
	gfloat     *hold;      /* by node: m/s2 that draw it back to the style */
	gfloat     *bound;     /* by node, 0 .. 1: tied to the skin at rest, as below a hair tie */
	gfloat     *heavy;     /* by strand: mass, 1 dry */
	gfloat     *wet;       /* by strand, 0 .. 1 */
	guint32    *tail;      /* by node: what it is tied up with, 0 for none */
	gfloat     *tail_on;   /* by node: how firmly, 0 .. 1 */

	GroomV3    *x;         /* from @origin */
	GroomV3    *v;
	GroomV3    *was;
	GroomV3    *seen;      /* what others may look at: x at the beginning of the last step, from @seen_from */
	GroomV3    *seen_v;
	gdouble     seen_from[3];
	gboolean    is_seen;
	GroomQ     *turn;      /* by node: of the piece from there on, from rest to now */
	GroomV3    *push;      /* m/s2: what else acts on each */
	GroomV3    *air;       /* m/s2: by drag, @air = how fast it blows times how much it takes hold */
	gfloat     *hold_air;  /* 2 a node: 1/s, across and along */
	gfloat     *dense;     /* what is round each node */
	gfloat     *dense_rest;
	gfloat      dense_mean;
	gfloat      reach;     /* m within which others are beside a node; 0: not known yet */
	gdouble     origin[3];
	GroomFrame  frame;     /* of the skin at the end of the last step, from the world's origin */
	GroomV3     down_rest; /* gravity at rest, in the space of the skin */
	GArray     *pairs;     /* GroomPair */
	guint       quiet;     /* steps in which nothing moved */
	guint       some;      /* so many strands are worked out, the others lie beside one of them */
	gfloat     *near_root; /* 1 at the root, by node; nothing far from it */
	guint      *lead;      /* which one, by strand */
	gfloat      fastest;   /* m/s, in the last step */
	gfloat      busy;      /* m/s: the root of the mean square of all */
	guint       paired;    /* steps since it was asked who is beside whom */
	gfloat      deepest;   /* m */
} GroomSolve;

GroomSolve * _lrg_groom_solve_new   (guint             n,
                                     guint             m,
                                     const gfloat     *rest);
void         _lrg_groom_solve_free  (GroomSolve       *self);
GroomFrame   _lrg_groom_frame_from  (const gfloat     *matrix);
/* Puts all strands where they are at rest. */
void         _lrg_groom_solve_place (GroomSolve        *self,
                                     const GroomFrame  *frame,
                                     const GroomLaws   *laws,
                                     const GroomField3 *field);
/* It is combed otherwise from now on, and stays where it is. */
void         _lrg_groom_solve_comb  (GroomSolve        *self,
                                     const gfloat      *rest,
                                     const GroomField3 *field);
/* Lays node @node of all strands on what @spots found there, from roots to tips one after
 * the other: hair that was combed without knowing of shoulders comes to lie on them. */
void         _lrg_groom_solve_drape (GroomSolve        *self,
                                     const GroomLaws   *laws,
                                     guint              node,
                                     const GroomSpots  *spots);
/* the skin was put elsewhere, and its hair with it */
void         _lrg_groom_solve_jump  (GroomSolve        *self,
                                     const GroomFrame  *frame);
/* What is dense now is how dense it is at rest. */
void         _lrg_groom_solve_learn (GroomSolve        *self,
                                     const GroomLaws   *laws);
/* the places that ask, before a step to @frame */
void         _lrg_groom_solve_ask   (GroomSolve        *self,
                                     const GroomFrame  *frame,
                                     gfloat             dt,
                                     GroomSpots        *spots);
void         _lrg_groom_spots_clear (GroomSpots        *spots);
void         _lrg_groom_solve_step  (GroomSolve        *self,
                                     const GroomFrame  *frame,
                                     const GroomLaws   *laws,
                                     const GroomField3 *field,
                                     const GroomSpots  *spots,
                                     gfloat             dt);
/* Only the first @some strands are worked out from now on. */
void         _lrg_groom_solve_thin    (GroomSolve      *self,
                                       guint            some,
                                       const GroomLaws *laws);
static inline guint
_lrg_groom_solve_lead (const GroomSolve *self,
                       guint             strand)
{
	return strand < self->some ? strand : self->lead[strand];
}
/* Others see it as it is now until this is called again. */
void         _lrg_groom_solve_publish (GroomSolve      *self);
static inline GroomV3
_lrg_groom_solve_get_seen (const GroomSolve *self,
                           guint             node)
{
	return gv ((gfloat) (self->seen[node].x + self->seen_from[0]), (gfloat) (self->seen[node].y + self->seen_from[1]), (gfloat) (self->seen[node].z + self->seen_from[2]));
}
static inline GroomV3
_lrg_groom_solve_get (const GroomSolve *self,
                      guint             node)
{
	return gv ((gfloat) (self->x[node].x + self->origin[0]), (gfloat) (self->x[node].y + self->origin[1]), (gfloat) (self->x[node].z + self->origin[2]));
}

G_END_DECLS
