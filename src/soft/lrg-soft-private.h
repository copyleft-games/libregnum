/* lrg-soft-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the files of src/soft/ share.  Not installed.
 *
 * All of it is one implicit step: with x* what backward differences make of the two steps
 * before, and b = 2h/3 (x* = x, b = h in a first step), the next place x solves
 *
 *     M (x - x^) / b^2 = forces (x),   x^ = x* + b v^,   v = (x - x*) / b
 *
 * by Newton's method with symmetric, positive matrices.
 */

#pragma once

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-soft-body.h"
#include "lrg-soft-filling.h"
#include "lrg-soft-rods.h"
#include "lrg-soft-spring.h"
#include "lrg-soft-thing.h"
#include "lrg-soft-world.h"

G_BEGIN_DECLS

/* ==== small mathematics: columns are not used, matrices go by rows; quaternions x y z w ==== */

static inline gdouble
soft_dot (const gdouble *a,
          const gdouble *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static inline gdouble
soft_length (const gdouble *a)
{
	return sqrt (soft_dot (a, a));
}

static inline void
soft_cross (const gdouble *a,
            const gdouble *b,
            gdouble       *out)
{
	const gdouble x = a[1] * b[2] - a[2] * b[1];
	const gdouble y = a[2] * b[0] - a[0] * b[2];

	out[2] = a[0] * b[1] - a[1] * b[0];
	out[0] = x;
	out[1] = y;
}

static inline void
soft_quat_multiply (const gdouble *a,
                    const gdouble *b,
                    gdouble       *out)
{
	const gdouble x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
	const gdouble y = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
	const gdouble z = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];

	out[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
	out[0] = x;
	out[1] = y;
	out[2] = z;
}

static inline void
soft_quat_normalize (gdouble *q)
{
	const gdouble size = sqrt (q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);

	if (size > 0.0)
	{
		q[0] /= size;
		q[1] /= size;
		q[2] /= size;
		q[3] /= size;
	}
	else
		q[3] = 1.0;
}

/* for what was saved: as it is, to the last bit, unless it is no turn at all */
static inline gboolean
soft_quat_is_good (const gdouble *q)
{
	const gdouble size = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];

	return fabs (size - 1.0) < 1e-9;
}

/* the turn by the vector @r, radians */
static inline void
soft_quat_exp (const gdouble *r,
               gdouble       *out)
{
	const gdouble h = 0.25 * soft_dot (r, r);       /* half the angle, squared */
	gdouble       s, c;

	if (h < 0.02)
	{
		/* mostly it is little: series, good to the last digits there */
		s = 0.5 * (1.0 - h / 6.0 * (1.0 - h / 20.0 * (1.0 - h / 42.0 * (1.0 - h / 72.0))));
		c = 1.0 - h / 2.0 * (1.0 - h / 12.0 * (1.0 - h / 30.0 * (1.0 - h / 56.0 * (1.0 - h / 90.0))));
	}
	else
	{
		const gdouble half = sqrt (h);

		s = 0.5 * lrg_det_sin (half) / half;
		c = lrg_det_cos (half);
	}
	out[0] = s * r[0];
	out[1] = s * r[1];
	out[2] = s * r[2];
	out[3] = c;
}

/* the shorter way round */
static inline void
soft_quat_log (const gdouble *q,
               gdouble       *out)
{
	const gdouble sign = q[3] < 0.0 ? -1.0 : 1.0;
	const gdouble h = soft_dot (q, q);
	gdouble       s;

	if (h < 0.01)
		/* the series of the arc sine */
		s = sign * 2.0 * (1.0 + h * (1.0 / 6.0 + h * (3.0 / 40.0 + h * (15.0 / 336.0 + h * (105.0 / 3456.0 + h * (945.0 / 42240.0 + h * 10395.0 / 599040.0))))));
	else
		s = sign * 2.0 * lrg_det_atan2 (sqrt (h), sign * q[3]) / sqrt (h);

	out[0] = s * q[0];
	out[1] = s * q[1];
	out[2] = s * q[2];
}

/* log (a b^-1): the turn in the world that takes b to a */
static inline void
soft_quat_between (const gdouble *a,
                   const gdouble *b,
                   gdouble       *out)
{
	const gdouble back[4] = { -b[0], -b[1], -b[2], b[3] };
	gdouble       q[4];

	soft_quat_multiply (a, back, q);
	soft_quat_log (q, out);
}

/* q <- exp (r) q */
static inline void
soft_quat_turn (gdouble       *q,
                const gdouble *r)
{
	gdouble by[4];

	soft_quat_exp (r, by);
	soft_quat_multiply (by, q, q);
	soft_quat_normalize (q);
}

static inline void
soft_quat_to_matrix (const gdouble *q,
                     gdouble       *m)
{
	const gdouble x = q[0], y = q[1], z = q[2], w = q[3];

	m[0] = 1.0 - 2.0 * (y * y + z * z);
	m[1] = 2.0 * (x * y - z * w);
	m[2] = 2.0 * (x * z + y * w);
	m[3] = 2.0 * (x * y + z * w);
	m[4] = 1.0 - 2.0 * (x * x + z * z);
	m[5] = 2.0 * (y * z - x * w);
	m[6] = 2.0 * (x * z - y * w);
	m[7] = 2.0 * (y * z + x * w);
	m[8] = 1.0 - 2.0 * (x * x + y * y);
}

static inline void
soft_matrix_apply (const gdouble *m,
                   const gdouble *v,
                   gdouble       *out)
{
	const gdouble x = v[0], y = v[1], z = v[2];

	out[0] = m[0] * x + m[1] * y + m[2] * z;
	out[1] = m[3] * x + m[4] * y + m[5] * z;
	out[2] = m[6] * x + m[7] * y + m[8] * z;
}

static inline void
soft_matrix_apply_back (const gdouble *m,
                        const gdouble *v,
                        gdouble       *out)
{
	const gdouble x = v[0], y = v[1], z = v[2];

	out[0] = m[0] * x + m[3] * y + m[6] * z;
	out[1] = m[1] * x + m[4] * y + m[7] * z;
	out[2] = m[2] * x + m[5] * y + m[8] * z;
}

static inline void
soft_quat_apply (const gdouble *q,
                 const gdouble *v,
                 gdouble       *out)
{
	gdouble t[3];
	gdouble u[3];

	soft_cross (q, v, t);
	t[0] *= 2.0;
	t[1] *= 2.0;
	t[2] *= 2.0;
	soft_cross (q, t, u);
	out[0] = v[0] + q[3] * t[0] + u[0];
	out[1] = v[1] + q[3] * t[1] + u[1];
	out[2] = v[2] + q[3] * t[2] + u[2];
}

static inline void
soft_quat_apply_back (const gdouble *q,
                      const gdouble *v,
                      gdouble       *out)
{
	const gdouble back[4] = { -q[0], -q[1], -q[2], q[3] };

	soft_quat_apply (back, v, out);
}

/* a 4 x 4 matrix by columns, as everybody else has it */
G_GNUC_INTERNAL void _lrg_soft_read_matrix (const gfloat *matrix,
                                            gdouble      *out_place,
                                            gdouble      *out_turn);

/* ==== things ==== */

typedef struct _SoftNumbers SoftNumbers;

/* what each kind of thing does its own way */
typedef struct
{
	const gfloat * (*get_points)     (LrgSoftThing *self, guint *out_n_floats);
	const gfloat * (*get_velocities) (LrgSoftThing *self, guint *out_n_floats);
	gdouble        (*get_mass)       (LrgSoftThing *self);
	void           (*get_energy)     (LrgSoftThing *self, gdouble *out_moving, gdouble *out_strained);
	gboolean       (*push)           (LrgSoftThing *self, guint point, const gdouble *impulse);
	gboolean       (*is_asleep)      (LrgSoftThing *self);
	void           (*wake)           (LrgSoftThing *self);
	void           (*renew)          (LrgSoftThing *self);      /* its material answers otherwise */
	void           (*save)           (LrgSoftThing *self, LrgStateBuffer *buffer);
	gboolean       (*load)           (LrgSoftThing *self, LrgStateBuffer *buffer);
} SoftKind;

typedef struct _SoftHeat SoftHeat;       /* lrg-soft-heat.c */

typedef struct
{
	const SoftKind *kind;
	LrgStuff       *stuff;
	LrgSoftWorld   *world;           /* not owned */
	gdouble         detail;
	gboolean        others;
	gboolean        itself;
	gboolean        measured;        /* those are known */
	gdouble         low[3], high[3];
	guint           beside;          /* of the bodies beside it and what they weigh: another one when others are */
	gboolean        slept;           /* a frame ago */
	SoftHeat       *heat;            /* NULL: what it loses is gone */
	guint           heat_layout;
	guint           states;          /* how often its warmth or wetness became another */
} SoftThing;

/* the largest strain that stays in rods */
G_GNUC_INTERNAL gdouble     _lrg_soft_rods_get_set (LrgSoftRods *self);
G_GNUC_INTERNAL SoftThing * _lrg_soft_thing_look (LrgSoftThing *self);
G_GNUC_INTERNAL void        _lrg_soft_write      (LrgStateBuffer *buffer,
                                                  const gdouble  *numbers,
                                                  gsize           n);
/* FALSE when there are not so many, or one of them is no number */
G_GNUC_INTERNAL gboolean    _lrg_soft_read       (LrgStateBuffer *buffer,
                                                  gdouble        *out_numbers,
                                                  gsize           n);

/* ==== one step ==== */

typedef struct
{
	gdouble h;               /* s of a substep */
	gdouble b;               /* 2h/3, or h in a first step */
	gboolean first;          /* no step before this one to go by */
	gboolean known;          /* but there is one, to guess by */
	gdouble back;            /* then: share by which springs push from where the step began, below 0.5 */
	gdouble gravity[3];
	gdouble air;             /* kg/m3 */
	gdouble damping;         /* factors of the laws */
	gdouble yielding;
	gdouble comes_back;
	gdouble at;              /* where in the step of the frame this substep ends, 0 to 1 */
} SoftStep;

/* What is soft on a body that a touch goes through, flesh over bone: it gets stiffer in steps as
 * it is pressed, and brakes. */
#define SOFT_COVER_STEPS (3u)
typedef struct
{
	gdouble deep[SOFT_COVER_STEPS];     /* m it is pressed by, up to where each step holds */
	gdouble stiff[SOFT_COVER_STEPS];    /* N/m each; growing, or energy could come of it */
	gdouble brake;                      /* N s/m */
} SoftCover;

/* @place, @turn: the shape of the body; @p on it, @way out of it, all in the world; @area m2 of what presses there.
 * FALSE: it is hard there.  Asked from several threads at once. */
typedef gboolean (*SoftCoverFunc) (const gdouble *place,
                                   const gdouble *turn,
                                   const gdouble *p,
                                   const gdouble *way,
                                   gdouble        area,
                                   SoftCover     *out,
                                   gpointer       data,
                                   guint          index);

/* @func NULL: none any more */
G_GNUC_INTERNAL void _lrg_soft_world_set_cover (LrgSoftWorld  *self,
                                                guint          body,
                                                SoftCoverFunc  func,
                                                gpointer       data,
                                                guint          index);

/* A rigid body, or a collider, as the solver has it. */
typedef struct
{
	guint    id;             /* LRG_DYNAMICS_WORLD_BODY: a collider */
	gboolean moves;          /* is pushed by what it touches */
	gboolean asleep;
	gdouble  mass;
	gdouble  inertia[9];     /* in the world, as at the start of the frame */
	gdouble  x[3], q[4];     /* centre of mass */
	gdouble  v[3], w[3];
	gdouble  x1[3], q1[4];   /* a substep earlier */
	gdouble  v1[3], w1[3];
	gdouble  xs[3], qs[4];   /* x* */
	gdouble  vh[3], wh[3];   /* v^ */
	gdouble  start_x[3], start_q[4], start_v[3], start_w[3];
	gdouble  gravity[3];
	gdouble  outer[3], outer_w[3];   /* by the second, what others gave it in the frame before */
	gdouble  last[3], last_w[3];     /* and before that */
	gdouble  said_x[3], said_q[4], said_v[3], said_w[3];    /* what it was left with */
	gdouble  later[3], later_w[3];   /* m/s, to be given after the step of the bodies */
	gdouble  push[3];        /* N on it, a mean over the frame */
	gdouble  worked[3];      /* J in the frame that soft things gave it by touching, and joints within the soft step;
	                          * and what of the first nobody had paid for: SoftTouch.unpaid */
	gboolean lies;           /* on something soft that stands on something */
	LrgPhysicsShape *shape;  /* not owned */
	gdouble  place[3], turn[4];      /* of the shape */
	gboolean pushed;         /* somebody pushes it with a force in this step */
	gdouble  round;          /* m, radius of a ball or a capsule; 0: neither */
	gdouble  round_half;     /* of its line */
	gdouble  round_at[3], round_axis[3];    /* its middle and its line, in the space of the body */
	SoftCoverFunc cover;     /* nullable: what is soft on it */
	gpointer cover_data;
	guint    cover_index;
	guint    seen;           /* in which frame */
	guint    number;         /* the same as long as it is known */
	guint    at;             /* its six unknowns in the island */
	gdouble  h;
	gboolean gone_on;        /* there is a substep before this one */
	gdouble  d[36];          /* its block */
	gdouble  g[6];
} SoftGuest;

/* Rayleigh's quotient of how it moves, as the means of its two parts: over a swing that is
 * the square of its pace, whatever hangs on it and wherever it is dented.  A loss factor says
 * what is lost in a swing, however long that takes. */
static inline gdouble
soft_find_pace (gdouble *swing,
                gdouble  strained,
                gdouble  moving,
                gdouble  lowest)
{
	swing[0] += 0.15 * (strained - swing[0]);
	swing[1] += 0.15 * (moving - swing[1]);
	return swing[1] > 0.0 ? CLAMP (swing[0] / swing[1], 1e-4 * lowest * lowest, 1e4 * lowest * lowest) : lowest * lowest;
}

/* What is strained is put at the end of a step, times 1 + this for how far it went in it: damping, by
 * a loss factor.  A step that goes by the one before keeps swings by itself.  One that begins
 * afresh loses a swing's energy times its pace and h, which counts as damping: half of that by the
 * speeds it goes from and to, half by the springs, which push by where they end.  So much is
 * taken off, but no more than @back of the step.  With a half they would push by the middle between
 * both ends and give back all they got, and less would throw things; but then what is too fast for
 * the steps would go to and fro for ever.  With a third each step leaves half of that. */
static inline gdouble
soft_find_slow (const SoftStep *step,
                gdouble         loss,
                gdouble         pace)
{
	const gdouble slow = step->damping * loss / sqrt (MAX (pace, 1e-12)) / step->b;

	return step->first ? MAX (slow - 1.0, -step->back) : slow;
}

/* ==== strands ==== */

typedef struct
{
	LrgSoftHold how;
	guint       frame;
	guint       body;        /* LRG_DYNAMICS_WORLD_BODY: a frame */
	gdouble     x[3];        /* in the space of what holds it */
	gdouble     q[4];
} SoftHold;

typedef struct
{
	guint    first;
	guint    n;              /* 0: gone */
	SoftHold hold[2];
	gdouble  bending;
	gdouble  curl;
	gboolean folds;          /* two of its nodes are turned far against each other */
	gdouble  flat;           /* width by thickness */
	gboolean boxed;
	gdouble  pace;           /* (rad/s)^2 it swings with now */
	gdouble  swing[2];       /* what that is the quotient of, means over some substeps */
	gdouble  lowest;         /* rad/s, about its lowest note */
	gboolean fresh;          /* no step before */
	gboolean lately;         /* the last step went from where it was: a blow, or water that braked it, was in it */
	gboolean asleep;
	guint    quiet;          /* frames */
	SoftGuest *guest[2];     /* only within a step */
	gdouble  h;              /* s of the substep before */
	gdouble  busy;           /* (m/s)^2 at its fastest in this frame */
	gdouble  ridden;         /* J, twice: of bodies that lie on it */
	gboolean leans;          /* on something that does not move */
	guint    at;             /* its unknowns in the island */
	guint    unit;           /* in this frame */
	GArray  *touches;        /* SoftTouch; those of the frame before, for friction */
	gboolean snaps;          /* at @snap_at, after the step */
	guint    snap_at;
} SoftStrand;

typedef struct
{
	gdouble x[3];
	gdouble q[4];
	gdouble x0[3];           /* at the start of the frame */
	gdouble q0[4];
	gboolean known;
} SoftFrame;

/* numbers of the material as it is now */
struct _SoftNumbers
{
	gdouble density;
	gdouble stiffness;
	gdouble shear;
	gdouble poisson;
	gdouble damping;
	gdouble yields;          /* Pa, G_MAXDOUBLE: never */
	gdouble breaks;
	gdouble strain;          /* at break */
	gdouble porosity;
	gdouble wetness;
	gdouble tough;           /* Pa m^1/2, G_MAXDOUBLE: it does not tear */
	gdouble tear_rate;       /* 1/s, 0: as hard however fast */
};

G_GNUC_INTERNAL void _lrg_soft_read_numbers (const LrgStuff *stuff,
                                             SoftNumbers    *out);

struct _LrgSoftRods
{
	LrgSoftThing parent_instance;

	GArray   *strands;       /* SoftStrand */
	GArray   *frames;        /* SoftFrame */
	guint     n;             /* nodes in use, those of strands that are gone too */
	guint     room;
	guint     layout;
	gdouble   drag;

	/* by node */
	gdouble  *x, *q, *v, *w;
	gdouble  *x1, *q1, *v1, *w1;
	gdouble  *xs, *qs, *vh, *wh;     /* x*, v^ */
	gdouble  *radius;
	gdouble  *extra;         /* kg/m */
	gdouble  *mass;          /* kg of the node */
	gdouble  *turns;         /* kg m2, three, in its own space */
	gdouble  *force;         /* N/m */
	gdouble  *air;           /* wind, m/s */
	gdouble  *drags;         /* N s/m across, along */
	gdouble  *still;         /* where it was when it began to be quiet */

	/* by the piece after a node */
	gdouble  *length;
	gdouble  *stiff;         /* six: shear, shear, pull; bend, bend, twist */
	gdouble  *made;          /* six: strain at rest, with its curl */
	gdouble  *set;           /* six: what stayed */
	gdouble  *strain;        /* six: now */
	gdouble  *strain1;       /* a substep earlier */
	gdouble  *stress;        /* six: N and N m */

	/* the system */
	gdouble  *d;             /* 36: K (i, i) */
	gdouble  *e;             /* 36: K (i, i - 1) */
	gdouble  *f;             /* 36: factors of the first */
	gdouble  *l;             /* 36: of the second */
	gdouble  *g;             /* 6 */
	gdouble  *move;          /* 6: where to, while it is moved */

	gfloat   *out_x, *out_v, *out_q, *out_r;
	gboolean  told;          /* those are up to date */
	SoftNumbers numbers;
};

/* masses and stiffness, when material, thickness or water changed */
G_GNUC_INTERNAL void     _lrg_soft_rods_refresh     (LrgSoftRods      *self);
/* all of it from where @from is to @to, as it is; what frame 0 holds goes along with that */
G_GNUC_INTERNAL void     _lrg_soft_rods_carry       (LrgSoftRods      *self,
                                                     const gfloat     *from,
                                                     const gfloat     *to);
/* as lrg_soft_body_place(), and @frame is there at once too: it did not go there */
G_GNUC_INTERNAL void     _lrg_soft_body_put         (LrgSoftBody      *self,
                                                     guint             frame,
                                                     const gfloat     *matrix);
/* at a new substep: x*, v^, first guess, ends that are held */
G_GNUC_INTERNAL void     _lrg_soft_strand_predict   (LrgSoftRods      *self,
                                                     SoftStrand       *strand,
                                                     const SoftStep   *step);
/* its matrix and gradient at x, without what touches it */
G_GNUC_INTERNAL void     _lrg_soft_strand_assemble  (LrgSoftRods      *self,
                                                     SoftStrand       *strand,
                                                     const SoftStep   *step);
/* what its ends add to the bodies that hold them: into d and g of those */
G_GNUC_INTERNAL void     _lrg_soft_strand_load      (LrgSoftRods      *self,
                                                     SoftStrand       *strand);
/* FALSE when the matrix was no good */
G_GNUC_INTERNAL gboolean _lrg_soft_strand_factor    (LrgSoftRods      *self,
                                                     SoftStrand       *strand);
/* solves in place; held unknowns come out as 0 */
G_GNUC_INTERNAL void     _lrg_soft_strand_solve     (const LrgSoftRods *self,
                                                     const SoftStrand *strand,
                                                     gdouble          *r,
                                                     guint             columns);
/* out += K p, with bodies that hold it: @bodies [2] are their six numbers, NULL for none */
G_GNUC_INTERNAL void     _lrg_soft_strand_apply     (const LrgSoftRods *self,
                                                     const SoftStrand *strand,
                                                     const gdouble    *p,
                                                     const gdouble    *bodies[2],
                                                     gdouble          *out,
                                                     gdouble          *out_bodies[2]);
/* the columns of K for the body at @end, six for each unknown */
G_GNUC_INTERNAL void     _lrg_soft_strand_port      (const LrgSoftRods *self,
                                                     const SoftStrand *strand,
                                                     guint             end,
                                                     gdouble          *out);
/* what the body at @end feels of a displacement with @columns columns */
G_GNUC_INTERNAL void     _lrg_soft_strand_port_back (const LrgSoftRods *self,
                                                     const SoftStrand *strand,
                                                     guint             end,
                                                     const gdouble    *u,
                                                     guint             columns,
                                                     gdouble          *out);
/* radians, or lengths of a piece, in a look or a substep: below that a strand is steady and
 * nothing has to be looked after */
#define SOFT_WILD (0.05)
/* J stored in a piece that is nearly folded; 0 for all others */
G_GNUC_INTERNAL gdouble  _lrg_soft_strand_get_fold  (const LrgSoftRods *self,
                                                     guint              piece);
/* J: what is least where the substep ends, without what the strand touches */
G_GNUC_INTERNAL gdouble  _lrg_soft_strand_potential (const LrgSoftRods *self,
                                                     const SoftStrand  *strand,
                                                     const SoftStep    *step);
G_GNUC_INTERNAL gdouble  _lrg_soft_strand_move      (LrgSoftRods      *self,
                                                     SoftStrand       *strand,
                                                     const gdouble    *by,
                                                     const SoftStep   *step);
/* held ends go where their bodies are */
G_GNUC_INTERNAL void     _lrg_soft_strand_follow    (LrgSoftRods      *self,
                                                     SoftStrand       *strand,
                                                     const SoftStep   *step);
/* speeds, what stays bent, its pace; FALSE when it became nonsense and was put back */
G_GNUC_INTERNAL gboolean _lrg_soft_strand_finish    (LrgSoftRods      *self,
                                                     SoftStrand       *strand,
                                                     const SoftStep   *step);
/* the six strains of a piece between two nodes */
G_GNUC_INTERNAL void     _lrg_soft_measure_piece    (const gdouble    *x1,
                                                     const gdouble    *q1,
                                                     const gdouble    *x2,
                                                     const gdouble    *q2,
                                                     gdouble           length,
                                                     gdouble          *out);
/* how a node may move by itself: bit 0 its place, bit 1 its turn */
static inline guint
_lrg_soft_strand_free (const SoftStrand *strand,
                       guint             node)
{
	const LrgSoftHold how = node == 0 ? strand->hold[0].how : node == strand->n - 1u ? strand->hold[1].how : LRG_SOFT_HOLD_FREE;

	return how == LRG_SOFT_HOLD_FREE ? 3u : how == LRG_SOFT_HOLD_PINNED ? 2u : 0u;
}

/* ==== soft bodies ==== */

#define SOFT_NO_FRAME  (G_MAXUINT)
#define SOFT_SWINGS    (0.1)         /* m/s, a mean by weight: slower ones get nothing back; chosen */
#define SOFT_MOST_BACK (0.1)         /* by which speeds grow in a substep for what it lost; chosen */
#define SOFT_CUBE_MOST (128u)

/* ==== fillings: lrg-soft-filling.c ==== */

/* the numbers of what is in a cover */
typedef struct
{
	LrgSoftFillingKind kind;
	gdouble loft, power, loose;      /* fibres: m3/kg; the last: density by loft where nothing presses */
	gdouble stiff, plateau, full;    /* foam: Pa, Pa, the strain at which its cells touch */
	LrgSoftSpring *spring;           /* springs, one of them; not owned */
	gdouble length, wire, width, turns;
	gdouble many;                    /* by m2, where it is asked for */
	guint   n;
	gdouble lost, lumps, loss, slow, time;
} SoftStuffing;

/* what became of it; nothing but gdouble, for saving and mixing */
typedef struct
{
	gdouble flat;            /* share of its loft, until it is shaken */
	gdouble worn;            /* and for good */
	gdouble lumped;          /* the part of that which is lumps */
	gdouble used;            /* how often it was pressed */
	gdouble way;             /* 1: it is being pressed, -1: it comes back */
	gdouble last;            /* strain */
	gdouble slow;            /* strain that comes back slowly */
} SoftUse;

/* Pa at @strain of a layer whose density is @density when it is not strained */
G_GNUC_INTERNAL gdouble  _lrg_soft_stuffing_ask    (const SoftStuffing *law,
                                                    const SoftUse      *use,
                                                    gdouble             density,
                                                    gdouble             strain,
                                                    gdouble            *out_slope);
/* the strain at which it pushes back with @push; that at which it does not */
G_GNUC_INTERNAL gdouble  _lrg_soft_stuffing_find   (const SoftStuffing *law,
                                                    const SoftUse      *use,
                                                    gdouble             density,
                                                    gdouble             push);
G_GNUC_INTERNAL gdouble  _lrg_soft_stuffing_loose  (const SoftStuffing *law,
                                                    const SoftUse      *use,
                                                    gdouble             density);
G_GNUC_INTERNAL void     _lrg_soft_stuffing_use    (const SoftStuffing *law,
                                                    SoftUse            *use,
                                                    gdouble             strain,
                                                    const gdouble      *pace);
G_GNUC_INTERNAL void     _lrg_soft_stuffing_shake  (const SoftStuffing *law,
                                                    SoftUse            *use,
                                                    gdouble             how_well);
G_GNUC_INTERNAL gboolean _lrg_soft_use_is_good     (const SoftUse      *use);
G_GNUC_INTERNAL const SoftStuffing * _lrg_soft_filling_look (LrgSoftFilling *self);
G_GNUC_INTERNAL SoftUse *            _lrg_soft_filling_use  (LrgSoftFilling *self);
G_GNUC_INTERNAL const gdouble *      _lrg_soft_filling_pace (LrgSoftFilling *self);
G_GNUC_INTERNAL gdouble              _lrg_soft_filling_dry  (LrgSoftFilling *self);
G_GNUC_INTERNAL void                 _lrg_soft_filling_set_dry (LrgSoftFilling *self,
                                                                gdouble         mass);
G_GNUC_INTERNAL LrgSoftSpring *      _lrg_soft_filling_make_spring (LrgSoftFilling *self);

/* ==== a cover with what is in it: lrg-soft-stuffed.c ==== */

/* what pushes back has turned round when the height is so much another, by itself: a guess */
#define SOFT_TURNS_IN   (0.04)
#define SOFT_TABLE      (26u)
#define SOFT_TABLE_LOW  (-0.3)
#define SOFT_TABLE_STEP (0.05)

/* what of one filling is in one cube */
typedef struct
{
	guint   layer;
	guint   spring;          /* which stands there */
	gdouble share;           /* of what of the height of the cube is within the mesh */
	gdouble room;            /* m3 */
	gdouble mass;            /* kg, dry */
	SoftUse use;
	SoftUse built;           /* as it is in the table */
	gdouble built_mass;
} SoftPart;

/* cloth between two corners: it only pulls */
typedef struct
{
	guint    a, b;
	gdouble  rest;
	gdouble  firm;           /* N/m */
	gdouble  wide;           /* m of cloth that it stands for */
	gdouble  way[3];
	gdouble  pull;           /* N, now */
	gdouble  side;           /* N/m across it, by that */
	gdouble  along;          /* N/m along it, with what rubs in it */
	gboolean seam;
	gboolean cut;
	gboolean on;             /* counts in the matrix */
	gint     cell;           /* that has both of its corners, or -1 */
	guint8   at[2];          /* which of the eight they are */
} SoftLink;

typedef struct
{
	gdouble  rest[3];        /* of the shape as it was made */
	gdouble  length;         /* m */
	gboolean seam;
	guint    cell;
	guint    point;          /* the nearest corner of the mesh */
} SoftHole;

typedef struct
{
	GPtrArray *fillings;     /* LrgSoftFilling */
	GArray    *heights;      /* gdouble: what each layer has */
	GArray    *asked;        /* gdouble: and what it was to have; 0: what is left */

	guint     *first;        /* the parts of a cube: from here to the next */
	SoftPart  *parts;
	guint      n_parts;
	gfloat    *table;        /* Pa by strain, SOFT_TABLE for each cube */
	gdouble   *soft;         /* Pa: how stiff its shape is */
	gdouble   *way, *last;
	gdouble   *loss, *slow, *time;
	gfloat    *push;         /* Pa, now */
	gdouble   *least;        /* the least of @soft */
	gdouble   *shape;        /* that by the slope of the curve */
	gdouble   *air;          /* Pa s: what it takes to press the air out of it */
	gdouble    gasps;        /* s for which air goes in freely: it was shaken */
	gfloat    *brace;        /* @fill for the matrix, with a bound on what is left out of it */
	gdouble   *rest;         /* Pa that the cover holds in */
	gdouble   *sunk;         /* strain of its height: it is not full */
	GArray    *rooms;        /* gdouble: m3 of each layer */
	GPtrArray *springs;      /* LrgSoftSpring */
	gdouble   *spring_sum;   /* strain, and by how many cubes, while it is added up */
	guint     *beside;       /* two cubes for each pair that share a face */
	guint      n_beside;

	LrgStuff  *cover;
	gdouble    thickness;
	gdouble    seam;         /* N/m that its seams bear; 0: as much as the cloth */
	SoftLink  *links;
	guint      n_links;
	gboolean   fresh;        /* a substep begins */
	gdouble   *cover_mass;   /* by corner */
	gdouble    area;         /* m2 of the mesh as it was made */
	gdouble    tightest;     /* N/m, now */
	GArray    *holes;        /* SoftHole */
	gdouble    spilled;      /* kg since somebody asked */
	gdouble    spilled_ever;
	guint      spilled_hole;
	guint      spilled_layer;
	guint      n_ripped;
} SoftStuffed;

/* where something went into a body, in its shape at rest: lrg-soft-tear.c */
#define SOFT_FRONT (17u)
typedef struct
{
	GArray  *at;             /* gdouble, 3 each: where the middle of it was */
	GArray  *age;            /* gdouble: s since it left that place */
	guint    who;            /* SoftGuest.number */
	gdouble  radius;
	gdouble  way[3];         /* which way it goes */
	gboolean done;           /* it is out */
	guint    idle;           /* frames without a touch */
	gdouble  alone;          /* s without one */
	guint    n_front;        /* places at its front, to be touched: 0 or SOFT_FRONT */
	guint    front_cell[SOFT_FRONT];
	gfloat   front_shares[8 * SOFT_FRONT];
	gdouble  front_part[SOFT_FRONT];     /* of its cross-section, as the push along its normal has it */
	gboolean front_on[SOFT_FRONT];       /* there is material */
	gdouble  front_off[SOFT_FRONT];      /* m from the side of the hole to that place */
	gdouble  speed;          /* m/s, at the end of the last frame */
	gdouble  ahead;          /* m of it before the front */
	gdouble  owes;           /* J of breaking the skin, still to be paid */
	gboolean moved;          /* in this frame */
	gboolean near;           /* what made it was near the body in this frame */
	gdouble  pays;           /* m along which it pays them */
	gdouble  went;           /* m further in, in this frame */
	gdouble  stands;         /* s since it went in any faster than it creeps */
} SoftWay;

/* a body that touches a cube: the columns of its place and turn beside the 24 rows of that */
typedef struct
{
	guint  at;               /* its first unknown */
	gint   next;             /* another one at the same cube, or -1 */
	gfloat m[6 * 24];
} SoftBeside;

/* places of the skin that lie closer, for what is small and round: lrg-soft-body.c */
#define SOFT_FINE_SKINS (2u)
typedef struct
{
	guint   n;
	guint  *first;           /* of each cube: they lie in that order; one more than there are cubes */
	guint  *cell;
	gfloat *shares;
	gfloat *way;             /* which way it looks at rest */
	guint8 *gone;            /* there is a hole; NULL: nowhere */
	gdouble part;            /* of the cloth, foam or skin that one of the usual places stands for */
} SoftSkin;

struct _LrgSoftBody
{
	LrgSoftThing parent_instance;

	/* the cage: cubes of one size */
	gdouble   size;
	guint     n;             /* corners */
	guint     n_cells;
	guint    *cells;         /* eight corners for each: x fastest, then y, then z */
	gdouble  *rest;          /* 3 for each corner */
	gdouble  *x, *v, *x1, *v1, *xs, *vh;
	gdouble  *still;         /* where it was when it began to be quiet */
	gdouble  *mass;
	guint    *held;          /* by which frame, SOFT_NO_FRAME */
	gdouble  *held_at;       /* where in it */
	GArray   *frames;        /* SoftFrame */

	/* by cell */
	gfloat   *solid;         /* how much of it is within the mesh */
	gfloat   *fill;          /* how much of it is there, as stiffness counts it */
	gdouble  *turn;          /* quaternion */
	gfloat   *matrix;        /* the same, 9, by rows */
	gfloat   *strained;      /* 24: displacement in its own space, now; and a step earlier */
	gfloat   *strained1;
	gdouble  *set;           /* six: strain that stayed; xx yy zz yz zx xy */
	gfloat   *swell;         /* 24: dJ/dx */
	gfloat   *firm;          /* what multiplies swell swell^T */
	gdouble  *was_even;      /* its volume by that at rest when the step began; of a filling its push then */
	gdouble   was_press;     /* Pa of the gas then */
	gdouble   owed;          /* J that is to go back into its swing: of one that stands on something */
	gdouble   eaten;         /* J that the last substep took by itself, and did not give back */
	gdouble   refund;        /* share of what the step takes by its speeds that is no loss of the material */
	gboolean  aloft;         /* something that moves touches it: what they have together stays */
	gboolean  lately;        /* the last step went from where it was: a blow may have been in it */
	gdouble   back;          /* that of this step; 0: they push by where it ends */
	/* of one cell of stiffness 1 and size 1, less its even swelling: the few numbers that are
	 * not 0 when the corners are put as sums and differences along x, y and z */
	gfloat    cube[SOFT_CUBE_MOST];
	guint8    cube_at[2 * SOFT_CUBE_MOST];     /* row and column */
	guint     n_cube;
	gfloat    whole_cube[576];   /* the same, not thinned out */
	gfloat   *sums;          /* 576 for each cube: lrg-soft-sum.c; NULL: not yet */
	gint     *first_beside;
	GArray   *besides;       /* SoftBeside */
	gfloat    corner[2];     /* and of the block of one corner: along itself, and between two ways */
	gdouble   lame;          /* Pa, of even swelling */

	/* the mesh */
	guint     n_vertices;
	guint     n_triangles;
	guint    *triangles;
	guint    *in_cell;
	gfloat   *shares;        /* eight for each vertex */
	gfloat   *out_x, *out_v, *out_n;
	gboolean  told;

	/* its skin, for touching: places spread over the mesh */
	guint     n_skin;
	guint    *skin_cell;
	gfloat   *skin_shares;
	gfloat   *skin_way;      /* which way it looks at rest */
	SoftSkin *fine[SOFT_FINE_SKINS];     /* half and a quarter as far apart; NULL: nobody asked */
	gdouble   mesh_low[3], mesh_high[3];

	/* how far inside, in the shape at rest */
	gint      room[3];
	gdouble   origin[3];
	gdouble   low_rest[3];   /* of the cage */
	gdouble   grain;         /* m between two samples */
	gfloat   *inside;        /* m, above 0 within */
	gint      cage[3];
	gint     *cell_at;       /* of each cube of the grid, -1 */

	/* gas */
	gdouble   volume;        /* at rest, m3 */
	gdouble   shell;         /* m; 0: solid */
	gdouble   pressure;      /* Pa above the air outside, at rest */
	gdouble   leak;          /* 1/s */
	gdouble   gas;           /* share of what was in it at first */
	gdouble   press;         /* now, above the air */
	gdouble   gas_firm;      /* Pa/m3 */
	gdouble  *gas_way;       /* dV/dx, 3 for each corner */

	/* the system */
	gdouble  *g;
	gdouble  *block;         /* 9: its diagonal, then the inverse of that */

	gdouble   pace;
	gdouble   swing[2];
	gdouble   lowest;
	gdouble   h;
	gboolean  let_go;        /* what it leaned on is gone since the last frame, or going */
	gdouble   tame;          /* its stiffness by that of its material, 1 unless that is too much */
	gdouble   b;             /* of this step */
	gdouble   slow;          /* damping by stiffness in this step */
	gdouble   busy;
	gdouble   ridden;
	gboolean  leans;
	gboolean  leant;         /* a substep earlier */
	gfloat   *boxes;         /* six for each cell: where it is, for probes */
	gdouble   low[3], high[3];
	gboolean  fresh;
	gboolean  asleep;
	guint     quiet;
	guint     at;            /* its unknowns in the island */
	guint     unit;          /* in this frame */
	GArray   *touches;
	SoftNumbers numbers;
	gboolean  crumples;      /* a foam: yields when pressed together */
	gboolean  recovers;

	SoftStuffed *stuffed;    /* NULL: it is of one material all through */
	gfloat   *film;          /* what of each cube is skin, when that is only as firm as its gas makes it; else NULL */
	gdouble   gives;         /* strain that the gas gives it */
	gdouble   tuned;         /* Pa that it was pumped up to: no firmer than that makes it */
	gboolean  pumped;        /* in this step */
	guint     ripped;
	gboolean  guest;         /* what rips, spills and wears is decided elsewhere */
	gdouble   hole;          /* m2 that gas gets out by */
	gdouble   lost;          /* share of the gas since it was woken for that */
	gdouble   keeps, eats;   /* Pa that its skin adds to the gas, and that a bounce takes; 0: not said */
	gboolean  lifts;         /* it is weighed against the air */
	gdouble   gas_density;   /* kg/m3 of its gas under 1 bar */
	gdouble   drag;
	gdouble   blown[3];      /* m/s of the wind where it is */
	gdouble   tearing;       /* factor on what it bears before something goes in; 0: nothing does */
	GPtrArray *ways;         /* SoftWay; NULL: never any */
	GPtrArray *tries;        /* the same, of what presses and has not got in */
	guint8   *skin_gone;     /* there is a hole */
	guint     whole_n, whole_t;          /* the mesh before it had holes; NULL: it has none */
	gdouble  *whole_points;
	guint    *whole_triangles;
	guint     shapes;        /* another number when the mesh is another */
	gdouble   borne;         /* N of all that touches it, a mean over the last step */
	gdouble   rubbed;        /* W that rubbing took */
};

/* of a ball that is dropped 1 m, -ln e^2 = 0.22 + 1.6 x loss factor: fitted to runs */
#define SOFT_BALL_FREE    (0.22)
#define SOFT_BALL_LOSS    (1.6)
/* the share of its deflection that a load that stays takes from a spring for good in each ten
 * times as long: a guess */
#define SOFT_SAGGING      (0.02)
/* measured with blocks that tumble: 20 cubes a step hold, 30 mostly */
#define SOFT_MOST_CELLS   (20.0)
/* the largest Poisson's ratio that is worked out */
#define SOFT_MOST_POISSON (0.49)

/* mass and the matrix of a cube, when the material or what is in it changed */
G_GNUC_INTERNAL void     _lrg_soft_body_refresh      (LrgSoftBody    *self);
/* the turn nearest to a matrix, from @q on */
G_GNUC_INTERNAL void     _lrg_soft_find_turn         (const gdouble  *f,
                                                      gdouble        *q);
G_GNUC_INTERNAL gdouble  _lrg_soft_body_measure_volume (LrgSoftBody  *self);
G_GNUC_INTERNAL gdouble  _lrg_soft_body_measure_energy (LrgSoftBody  *self);
G_GNUC_INTERNAL void     _lrg_soft_body_predict      (LrgSoftBody    *self,
                                                      const SoftStep *step);
G_GNUC_INTERNAL void     _lrg_soft_body_assemble     (LrgSoftBody    *self,
                                                      const SoftStep *step);
/* once what touches it is in its blocks */
G_GNUC_INTERNAL gboolean _lrg_soft_body_factor       (LrgSoftBody    *self);
G_GNUC_INTERNAL void     _lrg_soft_body_precondition (LrgSoftBody    *self,
                                                      const gdouble  *r,
                                                      gdouble        *out);
G_GNUC_INTERNAL void     _lrg_soft_body_apply        (LrgSoftBody    *self,
                                                      const gdouble  *p,
                                                      gdouble        *out);
G_GNUC_INTERNAL gdouble  _lrg_soft_body_move         (LrgSoftBody    *self,
                                                      const gdouble  *by);
G_GNUC_INTERNAL gboolean _lrg_soft_body_finish       (LrgSoftBody    *self,
                                                      const SoftStep *step);
G_GNUC_INTERNAL void     _lrg_soft_body_end_step     (LrgSoftBody    *self,
                                                      gdouble         dt);
/* lrg-soft-stuffed.c: after a frame, with nothing else going on */
G_GNUC_INTERNAL void     _lrg_soft_stuffed_end       (LrgSoftBody    *self,
                                                      gdouble         dt);
G_GNUC_INTERNAL void     _lrg_soft_stuffed_free      (SoftStuffed    *stuffed);
/* Places close enough for something with radius @radius; NULL: the usual ones are.  Makes them at first,
 * so not from two threads for one body. */
G_GNUC_INTERNAL const SoftSkin * _lrg_soft_body_get_fine_skin (LrgSoftBody *self,
                                                               gdouble      radius);
/* lrg-soft-tear.c: which of them are where a hole is */
G_GNUC_INTERNAL void      _lrg_soft_body_mark_fine   (LrgSoftBody    *self);
/* lrg-soft-sum.c: puts all that acts on each cube together, after the body was assembled; then each
 * touch, with the first unknown of the body that touches or G_MAXUINT and the way from its middle; and
 * out += that times all */
G_GNUC_INTERNAL void      _lrg_soft_body_sum         (LrgSoftBody    *self);
G_GNUC_INTERNAL void      _lrg_soft_body_sum_blocks  (LrgSoftBody    *self);
G_GNUC_INTERNAL void      _lrg_soft_body_push_cube   (const LrgSoftBody *self,
                                                      const gfloat   *v,
                                                      gfloat         *out);
G_GNUC_INTERNAL gdouble   _lrg_soft_sum_products     (const gdouble  *a,
                                                      const gdouble  *b,
                                                      guint           n);
G_GNUC_INTERNAL void      _lrg_soft_go_on            (gdouble        *x,
                                                      gdouble        *r,
                                                      const gdouble  *p,
                                                      const gdouble  *ap,
                                                      gdouble         by,
                                                      guint           n);
G_GNUC_INTERNAL void      _lrg_soft_turn_way         (gdouble        *p,
                                                      const gdouble  *z,
                                                      gdouble         by,
                                                      guint           n);
G_GNUC_INTERNAL gdouble   _lrg_soft_find_largest     (const gdouble  *a,
                                                      guint           n);
G_GNUC_INTERNAL void      _lrg_soft_times_blocks     (const gdouble  *blocks,
                                                      const gdouble  *r,
                                                      gdouble        *out,
                                                      guint           n);
G_GNUC_INTERNAL void      _lrg_soft_add_weights      (const gdouble  *mass,
                                                      gdouble         by,
                                                      const gdouble  *p,
                                                      gdouble        *out,
                                                      guint           n);
G_GNUC_INTERNAL void      _lrg_soft_body_sum_touch   (LrgSoftBody    *self,
                                                      guint           cell,
                                                      const gfloat   *shares,
                                                      const gdouble  *h,
                                                      guint           at,
                                                      const gdouble  *arm);
G_GNUC_INTERNAL void      _lrg_soft_body_sum_apply   (const LrgSoftBody *self,
                                                      const gdouble  *all,
                                                      gdouble        *out);
/* lrg-soft-tear.c: Pa that it bears of something so wide and fast; G_MAXDOUBLE: any */
G_GNUC_INTERNAL gdouble   _lrg_soft_body_bears       (const LrgSoftBody *self,
                                                      gdouble         radius,
                                                      gdouble         speed,
                                                      gboolean        inside);
/* whether what comes there gets through the skin */
G_GNUC_INTERNAL gboolean  _lrg_soft_body_breaks      (const LrgSoftBody *self,
                                                      const SoftGuest *guest);
/* that of a guest which is in it; NULL: it is not */
/* that of one that lay in it when a state was saved, and lies there now; NULL: none */
G_GNUC_INTERNAL SoftWay * _lrg_soft_body_claim_way   (LrgSoftBody     *self,
                                                      const SoftGuest *guest);
G_GNUC_INTERNAL SoftWay * _lrg_soft_body_find_way    (const LrgSoftBody *self,
                                                      guint           number);
/* after a frame */
G_GNUC_INTERNAL void      _lrg_soft_body_tear        (LrgSoftBody    *self,
                                                      gdouble         dt);
G_GNUC_INTERNAL void      _lrg_soft_body_open        (LrgSoftBody    *self);
G_GNUC_INTERNAL void      _lrg_soft_body_save_ways   (LrgSoftBody    *self,
                                                      LrgStateBuffer *buffer);
G_GNUC_INTERNAL GPtrArray * _lrg_soft_body_read_ways (LrgStateBuffer *buffer);
G_GNUC_INTERNAL void      _lrg_soft_body_take_ways   (LrgSoftBody    *self,
                                                      GPtrArray      *ways);
/* lrg-soft-body.c: the cube for a place at rest, and its shares of the corners */
G_GNUC_INTERNAL guint     _lrg_soft_body_find_cell   (const LrgSoftBody *self,
                                                      const gdouble  *p,
                                                      gfloat         *out_shares);
/* m that a place at rest is within the mesh as it was made */
G_GNUC_INTERNAL gdouble   _lrg_soft_body_get_inside  (const LrgSoftBody *self,
                                                      const gdouble  *p);
/* 1 while it is pressed, -1 while it comes back; @pressed: by how much it is smaller now */
G_GNUC_INTERNAL gdouble  _lrg_soft_stuffed_turn      (const SoftStuffed *stuffed,
                                                      guint           cell,
                                                      gdouble         pressed);
/* Pa at a strain of a cube, and the slope of that */
G_GNUC_INTERNAL gdouble  _lrg_soft_stuffed_ask       (const SoftStuffed *stuffed,
                                                      guint           cell,
                                                      gdouble         strain,
                                                      gdouble         pressed,
                                                      gdouble        *out_slope);
G_GNUC_INTERNAL void     _lrg_soft_stuffed_stiffen   (LrgSoftBody    *self,
                                                      guint           cell,
                                                      gdouble         strain,
                                                      gdouble         dt);
G_GNUC_INTERNAL gdouble  _lrg_soft_stuffed_measure_energy (LrgSoftBody *self);
/* the numbers that a cage goes by, and what each corner weighs */
G_GNUC_INTERNAL void     _lrg_soft_stuffed_refresh   (LrgSoftBody    *self);
G_GNUC_INTERNAL void     _lrg_soft_stuffed_assemble_links (LrgSoftBody *self);
G_GNUC_INTERNAL void     _lrg_soft_stuffed_apply_links (const LrgSoftBody *self,
                                                      const gdouble  *p,
                                                      gdouble        *out);
G_GNUC_INTERNAL void     _lrg_soft_stuffed_save      (LrgSoftBody    *self,
                                                      LrgStateBuffer *buffer);
/* reads it into something that is taken or freed afterwards; NULL: nonsense */
G_GNUC_INTERNAL gpointer _lrg_soft_stuffed_read      (LrgSoftBody    *self,
                                                      LrgStateBuffer *buffer);
G_GNUC_INTERNAL void     _lrg_soft_stuffed_take      (LrgSoftBody    *self,
                                                      gpointer        read);
G_GNUC_INTERNAL void     _lrg_soft_stuffed_forget    (gpointer        read);
/* F of a cube, by rows */
G_GNUC_INTERNAL void     _lrg_soft_find_stretch      (const LrgSoftBody *self,
                                                      guint           cell,
                                                      gdouble        *out);
/* a place in the world against its skin: FALSE when it is further out than @reach.  The
 * depth is above 0 within; the normal goes out. */
/* Each open slit as a sheet on the skin: SOFT_SLIT places along one lip, as many in each of
 * the SOFT_ACROSS rows to the other one, from the same end; three corners of the skin and
 * their shares for each place. */
#define SOFT_SLIT   (9u)
#define SOFT_ACROSS (7u)
G_GNUC_INTERNAL guint    _lrg_soft_body_find_slits   (LrgSoftBody    *self,
                                                      GArray         *out_corners,
                                                      GArray         *out_shares);
G_GNUC_INTERNAL gboolean _lrg_soft_body_probe        (LrgSoftBody    *self,
                                                      const gdouble  *place,
                                                      gdouble         reach,
                                                      gint            not_near,     /* a skin place, or -1 */
                                                      gboolean        within,       /* a cube that holds the place goes before the deepest */
                                                      gboolean        nearest,      /* and when none does, the nearest one */
                                                      guint          *out_cell,
                                                      gfloat         *out_shares,
                                                      gdouble        *out_depth,
                                                      gdouble        *out_normal);
/* the way out at a place of the shape at rest */
G_GNUC_INTERNAL void     _lrg_soft_body_find_way_out (const LrgSoftBody *self,
                                                      const gdouble  *rest,
                                                      gfloat         *out);
/* before a frame of probes: where its cells are now */
G_GNUC_INTERNAL void     _lrg_soft_body_sort_cells   (LrgSoftBody    *self);

/* ==== what touches ==== */

typedef enum
{
	SOFT_SIDE_NONE,
	SOFT_SIDE_STRAND,
	SOFT_SIDE_CELL,
	SOFT_SIDE_BODY,
	SOFT_SIDE_GRAIN
} SoftSideKind;

/* a point of cloth or rope */
typedef struct
{
	GObject *owner;
	guint    index;
	guint    number;         /* the same in each frame, whoever else is near */
	gdouble  mass;
	gdouble  x[3], v[3], xs[3], vh[3], x1[3], v1[3];
	gdouble  block[9];       /* its block, then the inverse of that */
	gdouble  g[12];          /* what pulls at it, and its block as it was */
	guint    at;
	gdouble  weight[3];      /* gravity as it has it */
	gfloat   plane[4];       /* what it is kept off: the nearest of all it may run into */
	gdouble  near;           /* m from there to that thing itself */
	gdouble  holds;
	gboolean kept;
} SoftGrain;

typedef struct
{
	SoftSideKind  kind;
	union
	{
		struct { LrgSoftRods *rods; SoftStrand *strand; guint node; gdouble share; } strand;   /* share: of the node after */
		struct { LrgSoftBody *body; guint cell; const gfloat *shares; gfloat own[8]; } cell;
		struct { SoftGuest *guest; gdouble at[3]; } body;                                     /* in its space */
		SoftGrain *grain;
	} on;
} SoftSide;

typedef struct
{
	guint64  key;            /* who with whom, for the frame after */
	SoftSide a, b;
	gdouble  normal[3];      /* from b to a; in the space of a body that is b */
	gdouble  found[3];       /* the same in the world, when it was found; of bodies */
	gdouble  most;           /* N that the material bears there; 0: any */
	gdouble  area;           /* m2 that it stands for, where something may go in; 0: nothing does */
	gdouble  wide;           /* m, the radius of that */
	gdouble  room;           /* m of material before it */
	gboolean inside;         /* that is in already */
	gboolean goes;           /* and goes on: what it tears is all that holds it back, and no friction */
	gboolean front;          /* a place at the front of what goes in; its number is in the key */
	gdouble  given;          /* m that it gave way in this substep */
	gdouble  owes;           /* Pa more than that, while the work of breaking the skin is paid */
	gdouble  thick;          /* m between the two when they touch */
	gdouble  apart;          /* m that they were apart when they were found; only of grains */
	gdouble  ahead;          /* m that its first place was off the second when it was found: that was sought ahead */
	gdouble  firm;           /* N/m */
	gdouble  hold;           /* friction */
	gdouble  slide;
	gdouble  slip[3];        /* m that they are strained along each other */
	gdouble  slipped[3];     /* the same at the start of the substep */
	gdouble  before[3];      /* a - b then */
	gdouble  ease;           /* m let through, so that what starts inside comes out slowly */
	gdouble  kept;           /* m let through because it was not so deep a frame ago */
	gdouble  gap;            /* m, when it was looked at last */
	gboolean slides;
	gboolean on;
	gboolean stays;          /* it would still be pressed where the last solution takes it */
	gdouble  rubbed;         /* J that friction took in the last substep, for good */
	gdouble  torn;           /* J that giving way took in it, of what something goes into */
	gdouble  start;          /* m between the two when the substep began, without what is let in */
	gdouble  tight;          /* J in its spring at the end of it */
	gdouble  unpaid;         /* J that its spring had more when the substep began than at the end of the one before:
	                          * nobody's work, for only how the touch was found is another */
	gdouble  worked;         /* not all that the step does to a body: its own loss and what is paid back are beside it;
	                          * J that its push did in it on the bodies that it has: by the way of the place where it
	                          * pushes; above 0 it gives them energy.  Of joints as well */
	gdouble  went;           /* m it had slid when it was looked at; 0: it holds */
	gboolean lone;           /* the other side does not move, and the matrix of the first has it */
	gdouble  force[3];       /* N on a */
	gboolean joint;          /* it is none: a joint of the bodies, which holds the two places together */
	gboolean placed;         /* it began inside */
	gdouble  held;           /* N that its spring is tight with where the last substep ended */
	gdouble  h[9];           /* its matrix */
	gdouble  now[3];         /* normal in the world */
	gdouble  arms[2][3];     /* from what turns to where it touches, for each side */
	gboolean covered;        /* through something soft: */
	SoftCover cover;
	gdouble  bends[SOFT_COVER_STEPS];      /* m into it from which on it is stiffer */
	gdouble  more[SOFT_COVER_STEPS];       /* N/m that it then is stiffer by */
	gdouble  drag;           /* N/m: its brake by the length of the substep */
	gdouble  began;          /* m into it as the substep began */
	gdouble  pressed;        /* m it was pressed by a substep ago; 0: it is new */
} SoftTouch;

/* lrg-soft-world.c: J that the last frame gave a body, by touching and by joints, and what of the first
 * was unpaid; %FALSE: it was not there */
G_GNUC_INTERNAL gboolean  _lrg_soft_world_get_worked (LrgSoftWorld    *self,
                                                      guint            body,
                                                      gdouble         *out);
/* lrg-soft-tear.c: what comes gets a way in, when it has enough for that; NULL: it has not */
G_GNUC_INTERNAL SoftWay * _lrg_soft_body_meet        (LrgSoftBody     *self,
                                                      const SoftGuest *guest,
                                                      gdouble          dt);
G_GNUC_INTERNAL gboolean  _lrg_soft_way_has          (LrgSoftBody     *self,
                                                      SoftWay         *way,
                                                      const SoftGuest *guest);
G_GNUC_INTERNAL void      _lrg_soft_way_set_touch    (const SoftWay   *way,
                                                      guint            i,
                                                      SoftTouch       *touch);
/* after a substep, with what touches it */
G_GNUC_INTERNAL void      _lrg_soft_body_go_in       (LrgSoftBody     *self);

/* the frames are where they were to go; what snapped is cut */
G_GNUC_INTERNAL void     _lrg_soft_rods_end_step    (LrgSoftRods      *self,
                                                     gdouble           dt);

/* ==== the world, for things ==== */

/* the centre of mass of a body and how it is turned; FALSE when there is none */
G_GNUC_INTERNAL gboolean _lrg_soft_world_get_pose   (LrgSoftWorld     *self,
                                                     guint             body,
                                                     gdouble          *out_x,
                                                     gdouble          *out_q);

/* the symmetric 6 x 6 matrix as L L^T; FALSE when it has none */
G_GNUC_INTERNAL gboolean _lrg_soft_factor   (const gdouble *a,
                                             gdouble       *out,
                                             guint          n);
G_GNUC_INTERNAL void     _lrg_soft_solve    (const gdouble *l,
                                             guint          n,
                                             gdouble       *r,
                                             guint          columns);

/* ==== warmth ==== */

typedef enum
{
	SOFT_LOST_DAMPED,        /* swings and fillings */
	SOFT_LOST_BENT,          /* what stays bent or dented */
	SOFT_LOST_RUBBED,
	SOFT_LOST_TORN,
	SOFT_LOST_HANDED,        /* that part of rubbing which the other one got */
	SOFT_LOST_KINDS
} SoftLost;

/* from @temperature, in air of @around, K */
G_GNUC_INTERNAL SoftHeat * _lrg_soft_heat_new             (gdouble          share,
                                                           gdouble          temperature,
                                                           gdouble          around);
G_GNUC_INTERNAL void       _lrg_soft_heat_free            (SoftHeat        *self);
/* J/K and W/K into the air by element, and W/K between two; all four are taken */
G_GNUC_INTERNAL void       _lrg_soft_heat_lay_out         (SoftHeat        *self,
                                                           guint            n,
                                                           gdouble         *holds,
                                                           gdouble         *airs,
                                                           guint           *links,
                                                           gdouble         *conducts,
                                                           guint            n_links);
G_GNUC_INTERNAL guint      _lrg_soft_heat_get_n           (const SoftHeat  *self);
G_GNUC_INTERNAL void       _lrg_soft_heat_add             (SoftHeat        *self,
                                                           guint            element,
                                                           SoftLost         why,
                                                           gdouble          joules);
G_GNUC_INTERNAL void       _lrg_soft_heat_hand_over       (SoftHeat        *self,
                                                           gdouble          joules);
G_GNUC_INTERNAL void       _lrg_soft_heat_advance         (SoftHeat        *self,
                                                           gdouble          dt);
G_GNUC_INTERNAL gdouble    _lrg_soft_heat_get_temperature (const SoftHeat  *self,
                                                           guint            element);
G_GNUC_INTERNAL gdouble    _lrg_soft_heat_get_mean        (const SoftHeat  *self,
                                                           guint           *out_warmest);
G_GNUC_INTERNAL void       _lrg_soft_heat_get_books       (const SoftHeat  *self,
                                                           LrgSoftWarmth   *out);
/* what a touch lost in a substep: from the thread of its island */
G_GNUC_INTERNAL void       _lrg_soft_heat_rub             (const SoftTouch *touch,
                                                           gdouble          rubbed,
                                                           gdouble          torn);
/* once a frame; only of things that have a SoftHeat */
G_GNUC_INTERNAL void       _lrg_soft_thing_warm           (LrgSoftThing    *thing,
                                                           gdouble          dt);

/* a rope or a cloth of a level, that is as warm all through; zeros at first */
typedef struct
{
	SoftHeat *heat;          /* NULL: what it rubs off is gone */
	gdouble   seen;          /* J */
	guint     asked;         /* generation of the switches, and one */
} SoftLump;

/* @thing says whether, by the part "heat"; @holds J/K, @skin m2, @rubbed J over all.  Half of it goes to
 * what it rubs on, which is not asked. */
G_GNUC_INTERNAL void       _lrg_soft_lump_follow          (SoftLump        *self,
                                                           GObject         *thing,
                                                           gdouble          holds,
                                                           gdouble          skin,
                                                           gdouble          rubbed,
                                                           gdouble          dt);
G_GNUC_INTERNAL gdouble    _lrg_soft_lump_get_temperature (const SoftLump  *self);
G_GNUC_INTERNAL void       _lrg_soft_lump_clear           (SoftLump        *self);

G_END_DECLS
