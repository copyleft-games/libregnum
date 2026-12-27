/* lrg-soft-world.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftWorld: finds what touches, puts all that hangs together into one system, and
 * solves it.
 *
 * A frame: bodies near come in; each strand and each soft body looks for what it touches
 * (on threads); what touches is joined to islands; each island goes through its substeps
 * by itself (on threads); bodies get what they are owed.  No island sees another, and
 * nothing is summed across threads, so their number changes nothing.
 */

#include "config.h"

#include "../lrg-log.h"
#include "../physics/lrg-collide.h"
#include "../physics/lrg-dynamics-private.h"
#include "../physics/lrg-joint.h"
#include "lrg-soft-private.h"

#define PUSHED        (0.05)        /* m/s^2 that somebody gives a body by a force: more, and what it touches stays awake */
#define CREEPS        (1e-3)        /* m that something slow goes before it wakes what it comes to */
#define QUIET_FRAMES  (30u)
#define QUIET_SPEED   (0.012)       /* m/s */
#define QUIET_WAY     (6e-4)        /* m, in all of those frames; chosen: a pillow rocks by 0.1 mm for ever on a mattress, its corners by more */
#define FIRM          (30.0)        /* a touch is so much stiffer than what touches */
#define FILM_TOUCH    (2e4)         /* Pa: ten times what lies on an air bed; chosen */
/* Share of a step by which springs push from where it began, where a step goes by itself (see
 * soft_find_slow).  A blow is short and cut fine, and has to give back what the material does. */
#define MEETS         (0.1)
#define OF_A_CUBE     (0.15)        /* that something may go in a substep into what it strikes; chosen */
#define BACK          (1.0 / 3.0)
#define BACK_IN_HIT   (0.45)
#define BACK_FROM     (3u)          /* times the usual substeps: that is a blow */
#define FRICTION_PAYS (0.5)         /* of what rubbing takes, what may push out what is let in; chosen */
#define PULLED        (0.5)         /* m/s^2 that others give a body beside its weight; chosen */
#define COMMON        (1.5)         /* times its share of a swing that all goes one way: from two thirds on it is all; chosen */
#define SAGS          (0.05)        /* of its stiffness, that the weight of what is above presses with; chosen */
#define TURNS         (0.2)         /* of the new way out that counts in a frame; chosen */
#define DEEP_SPEED    (1.5)         /* m/s at which what starts inside comes out */
#define ENOUGH        (1e-5)        /* of the square of what is left over */
/* What is left over is another push in each substep.  On a light corner of a pillow, between threads that
 * are a hundred times as stiff as what is in it, that was 0.15 m/s, for good: it never came to rest and
 * kept whatever lay on it awake.  So what is slow is worked out better; in a fall nobody sees it. */
#define ENOUGH_CALM   (1e-9)
#define ENOUGH_STILL  (1e-7)
#define NEARLY_STILL  (0.03)        /* m/s: chosen, 0.1 mm to and fro in the swings of jelly */
#define CALM          (0.25)        /* m/s, of the fastest point: slower than that; chosen */
#define SETTLED       (1e-5)        /* m that something soft may lift or go in without a further look: chosen */
#define HIT_SPEED     (0.3)         /* m/s: slower ones are no blow */
#define MOST_IN_HIT   (48u)         /* substeps of a frame with a blow */
#define QUIET_ERROR   (2e-3)        /* m/s that a point may be off */
#define STAYS_WAY     (1e-2)        /* m */
#define SLIP_WAY      (1e-5)        /* m */
#define MOST_LOOKS    (16u)         /* at an island that is solved at once */
#define LOOSE         (1e-5)        /* of what a strand moves with, that a look may gain and be the last */
#define MOST_ALONE    (60u)         /* at a strand on its own: it seldom takes them */
#define MOST_ROUGH    (6u)          /* and at others */
#define MOST_CELLS_A_STEP (10.0)
#define FINE_SPEED    (0.1)         /* m/s that such a stretch may be worth */
#define MOST_DENSE    (24u)         /* bodies that are solved at once */
#define AIR_THICKNESS (1.8e-5)      /* Pa s: known */

typedef struct
{
	guint            id;
	LrgPhysicsShape *shape;
	gdouble          x[3], q[4], x0[3], q0[4];
	SoftGuest        guest;
	gdouble          push[3];     /* N on it in the last frame that something touched it */
	gdouble          crept[3];    /* where it was when that last woke somebody */
} Collider;

typedef struct
{
	LrgRope *rope;
	gdouble  mass;
	gdouble  radius;
	GArray  *last;              /* gfloat: where it was */
} RopeIn;

typedef struct
{
	SoftCoverFunc func;
	gpointer      data;
	guint         index;
} CoverIn;

typedef struct
{
	SoftGuest *guest;
	gdouble    hold, slide;
	gdouble    speed;           /* m/s of its fastest point, about */
	gboolean   beside;          /* near enough to lean on */
	gboolean   crept;           /* slow, but by now it is somewhere else */
} Partner;

/* what is solved: a strand or a soft body */
typedef struct
{
	LrgSoftThing *thing;
	LrgSoftRods  *rods;
	SoftStrand   *strand;
	LrgSoftBody  *body;
	GArray       *partners;     /* Partner; of the thing, not owned */
	GArray       *before;       /* touches of the last frame */
	gdouble       reach;
	guint         root;         /* union-find */
	guint         island;
	gdouble       dt;
} Unit;

typedef struct
{
	GArray  *units;             /* guint */
	GArray  *guests;            /* SoftGuest *: those that move */
	GPtrArray *still;           /* SoftGuest: its own copies of those that do not */
	GPtrArray *still_of;        /* and of which */
	GArray  *grains;            /* SoftGrain * */
	GArray  *touches;           /* SoftTouch * */
	gdouble  detail;
	guint    solves, rounds;
	gdouble  error;
	gboolean broke;
	gdouble  spare;             /* J that the last substep lost by itself or by rubbing: what may be spent */
	guint    n_deep;            /* touches that are let in */
} Island;

struct _LrgSoftWorld
{
	GObject           parent_instance;

	LrgDynamicsWorld *physics;
	guint32           mask;
	gulong            handlers[2];
	GPtrArray        *things;
	gdouble           gravity[3];
	guint             substeps;
	guint             rounds;
	guint             threads;
	SoftStep          laws;

	gdouble           hold, slide;
	LrgSoftFrictionFunc friction;
	gpointer          friction_data;
	GDestroyNotify    friction_destroy;
	GHashTable       *frictions;

	gdouble           air;
	gfloat            wind[3];
	LrgSoftAirFunc    blow;
	gpointer          blow_data;
	GDestroyNotify    blow_destroy;

	GPtrArray        *colliders;    /* Collider */
	guint             next_collider;
	GPtrArray        *cloths;
	GArray           *ropes;        /* RopeIn */

	GHashTable       *guests;       /* id -> SoftGuest */
	GHashTable       *covers;       /* nullable: id -> CoverIn */
	guint             next_number;
	GArray           *joints;       /* SoftTouch: joints of bodies that touch something soft, in this frame */
	GArray           *cross;        /* SoftTouch between soft things, and with cloth and rope */
	GArray           *owed;         /* guint: ids that get something after the step */
	guint             frame;
	LrgSoftReport     report;

	/* threads */
	GThreadPool      *pool;
	guint             pool_size;
	GMutex            lock;
	GCond             done;
};

G_DEFINE_FINAL_TYPE (LrgSoftWorld, lrg_soft_world, G_TYPE_OBJECT)

/* ==== threads ==== */

typedef void (*PieceFunc) (gpointer data,
                           guint    index);

typedef struct
{
	PieceFunc     func;
	gpointer      data;
	guint         n;
	gint          next;
	gint          left;         /* helpers at it */
	LrgSoftWorld *world;
} Job;

static void
do_pieces (Job *job)
{
	guint i;

	while ((i = (guint) g_atomic_int_add (&job->next, 1)) < job->n)
		job->func (job->data, i);
}

static void
help (gpointer data,
      gpointer user_data)
{
	Job          *job = data;
	LrgSoftWorld *self = job->world;

	do_pieces (job);
	g_mutex_lock (&self->lock);
	job->left--;
	if (job->left == 0)
		g_cond_signal (&self->done);
	g_mutex_unlock (&self->lock);
}

static void
spread_work (LrgSoftWorld *self,
             PieceFunc     func,
             gpointer      data,
             guint         n)
{
	const guint wanted = self->threads > 0 ? self->threads : MIN (g_get_num_processors (), 8u);
	const guint helpers = MIN (wanted, n) > 0 ? MIN (wanted, n) - 1u : 0u;
	Job         job = { func, data, n, 0, (gint) helpers, self };
	guint       i;

	/* the first one is for this thread */
	job.next = helpers > 0 ? 1 : 0;
	if (helpers > 0 && self->pool_size != wanted)
	{
		if (self->pool != NULL)
			g_thread_pool_free (self->pool, FALSE, TRUE);
		self->pool = g_thread_pool_new (help, NULL, (gint) wanted, FALSE, NULL);
		self->pool_size = wanted;
	}
	for (i = 0; i < helpers; i++)
		g_thread_pool_push (self->pool, &job, NULL);
	if (helpers > 0)
		func (data, 0);
	do_pieces (&job);
	if (helpers == 0)
		return;
	g_mutex_lock (&self->lock);
	while (job.left > 0)
		g_cond_wait (&self->done, &self->lock);
	g_mutex_unlock (&self->lock);
}

/* ==== the two sides of a touch ==== */

static void
find_place (const SoftSide *side,
            gdouble        *out)
{
	guint c, k;

	out[0] = out[1] = out[2] = 0.0;
	switch (side->kind)
	{
	case SOFT_SIDE_STRAND:
	{
		const gdouble *x = side->on.strand.rods->x + 3 * side->on.strand.node;
		const gdouble  t = side->on.strand.share;

		for (k = 0; k < 3; k++)
			out[k] = t > 0.0 ? (1.0 - t) * x[k] + t * x[3 + k] : x[k];
		break;
	}
	case SOFT_SIDE_CELL:
	{
		const LrgSoftBody *body = side->on.cell.body;
		const gfloat      *w = side->on.cell.shares != NULL ? side->on.cell.shares : side->on.cell.own;
		const guint       *corners = body->cells + 8 * side->on.cell.cell;

		for (c = 0; c < 8; c++)
			for (k = 0; k < 3; k++)
				out[k] += w[c] * body->x[3 * corners[c] + k];
		break;
	}
	case SOFT_SIDE_BODY:
		soft_quat_apply (side->on.body.guest->q, side->on.body.at, out);
		for (k = 0; k < 3; k++)
			out[k] += side->on.body.guest->x[k];
		break;
	case SOFT_SIDE_GRAIN:
		memcpy (out, side->on.grain->x, 3 * sizeof *out);
		break;
	case SOFT_SIDE_NONE:
	default:
		break;
	}
}

static inline gboolean
moves (const SoftSide *side)
{
	return side->kind != SOFT_SIDE_NONE && (side->kind != SOFT_SIDE_BODY || side->on.body.guest->moves);
}

/* its own block has what it does to itself */
static inline gboolean
is_kept (const SoftSide *side)
{
	return side->kind != SOFT_SIDE_CELL;
}

/* how far its surface goes when the unknowns go by @p; @arm: from its line to its surface */
static void
find_way (const SoftSide *side,
          const gdouble  *arm,
          const gdouble  *p,
          gdouble        *out)
{
	guint c, k, i;

	out[0] = out[1] = out[2] = 0.0;
	switch (side->kind)
	{
	case SOFT_SIDE_STRAND:
	{
		const SoftStrand *strand = side->on.strand.strand;
		const guint       node = side->on.strand.node - strand->first;

		for (i = 0; i < 2; i++)
		{
			const gdouble  w = i == 0 ? 1.0 - side->on.strand.share : side->on.strand.share;
			const gdouble *q = p + strand->at + 6 * (node + i);
			gdouble        t[3];

			if (w <= 0.0)
				continue;
			soft_cross (q + 3, arm, t);
			for (k = 0; k < 3; k++)
				out[k] += w * (q[k] + t[k]);
		}
		break;
	}
	case SOFT_SIDE_CELL:
	{
		const LrgSoftBody *body = side->on.cell.body;
		const gfloat      *w = side->on.cell.shares != NULL ? side->on.cell.shares : side->on.cell.own;
		const guint       *corners = body->cells + 8 * side->on.cell.cell;

		for (c = 0; c < 8; c++)
			for (k = 0; k < 3; k++)
				out[k] += w[c] * p[body->at + 3 * corners[c] + k];
		break;
	}
	case SOFT_SIDE_BODY:
		if (side->on.body.guest->moves)
		{
			const gdouble *q = p + side->on.body.guest->at;

			soft_cross (q + 3, arm, out);
			for (k = 0; k < 3; k++)
				out[k] += q[k];
		}
		break;
	case SOFT_SIDE_GRAIN:
		memcpy (out, p + side->on.grain->at, 3 * sizeof *out);
		break;
	case SOFT_SIDE_NONE:
	default:
		break;
	}
}

/* the push @f on its surface, into the same unknowns */
static void
add_push (const SoftSide *side,
          const gdouble  *arm,
          const gdouble  *f,
          gdouble        *p)
{
	guint c, k, i;

	switch (side->kind)
	{
	case SOFT_SIDE_STRAND:
	{
		const SoftStrand *strand = side->on.strand.strand;
		const guint       node = side->on.strand.node - strand->first;
		gdouble           t[3];

		soft_cross (arm, f, t);
		for (i = 0; i < 2; i++)
		{
			const gdouble w = i == 0 ? 1.0 - side->on.strand.share : side->on.strand.share;
			const guint   own = w > 0.0 ? _lrg_soft_strand_free (strand, node + i) : 0u;
			gdouble      *q = p + strand->at + 6 * (node + i);

			for (k = 0; k < 3; k++)
			{
				if ((own & 1u) != 0)
					q[k] += w * f[k];
				if ((own & 2u) != 0)
					q[3 + k] += w * t[k];
			}
		}
		break;
	}
	case SOFT_SIDE_CELL:
	{
		const LrgSoftBody *body = side->on.cell.body;
		const gfloat      *w = side->on.cell.shares != NULL ? side->on.cell.shares : side->on.cell.own;
		const guint       *corners = body->cells + 8 * side->on.cell.cell;

		for (c = 0; c < 8; c++)
			if (body->held[corners[c]] == SOFT_NO_FRAME)
				for (k = 0; k < 3; k++)
					p[body->at + 3 * corners[c] + k] += w[c] * f[k];
		break;
	}
	case SOFT_SIDE_BODY:
		if (side->on.body.guest->moves)
		{
			gdouble *q = p + side->on.body.guest->at;
			gdouble  t[3];

			soft_cross (arm, f, t);
			for (k = 0; k < 3; k++)
			{
				q[k] += f[k];
				q[3 + k] += t[k];
			}
		}
		break;
	case SOFT_SIDE_GRAIN:
		for (k = 0; k < 3; k++)
			p[side->on.grain->at + k] += f[k];
		break;
	case SOFT_SIDE_NONE:
	default:
		break;
	}
}

/* J^T H J for a point at @arm from what turns: into a 6 x 6 block */
static void
add_turning (gdouble       *d,
             const gdouble *h,
             const gdouble *arm,
             gdouble        by)
{
	gdouble j[3][6] = { { 0.0 } }, hj[3][6];
	guint   a, b, c;

	for (a = 0; a < 3; a++)
		j[a][a] = 1.0;
	/* t x arm */
	j[0][4] = arm[2];
	j[0][5] = -arm[1];
	j[1][3] = -arm[2];
	j[1][5] = arm[0];
	j[2][3] = arm[1];
	j[2][4] = -arm[0];
	for (a = 0; a < 3; a++)
		for (b = 0; b < 6; b++)
			hj[a][b] = h[3 * a] * j[0][b] + h[3 * a + 1] * j[1][b] + h[3 * a + 2] * j[2][b];
	for (a = 0; a < 6; a++)
		for (b = 0; b < 6; b++)
			for (c = 0; c < 3; c++)
				d[6 * a + b] += by * j[c][a] * hj[c][b];
}

static void
add_to_block (const SoftSide *side,
              const gdouble  *arm,
              const gdouble  *h)
{
	guint c, k;

	switch (side->kind)
	{
	case SOFT_SIDE_STRAND:
	{
		LrgSoftRods  *rods = side->on.strand.rods;
		const guint   node = side->on.strand.node;
		const gdouble t = side->on.strand.share;

		add_turning (rods->d + 36 * node, h, arm, (1.0 - t) * (1.0 - t));
		if (t > 0.0)
		{
			add_turning (rods->d + 36 * (node + 1u), h, arm, t * t);
			add_turning (rods->e + 36 * (node + 1u), h, arm, t * (1.0 - t));
		}
		break;
	}
	case SOFT_SIDE_CELL:
	{
		LrgSoftBody  *body = side->on.cell.body;
		const gfloat *w = side->on.cell.shares != NULL ? side->on.cell.shares : side->on.cell.own;
		const guint  *corners = body->cells + 8 * side->on.cell.cell;

		for (c = 0; c < 8; c++)
			for (k = 0; k < 9; k++)
				body->block[9 * corners[c] + k] += w[c] * w[c] * h[k];
		break;
	}
	case SOFT_SIDE_BODY:
		if (side->on.body.guest->moves)
			add_turning (side->on.body.guest->d, h, arm, 1.0);
		break;
	case SOFT_SIDE_GRAIN:
		for (k = 0; k < 9; k++)
			side->on.grain->block[k] += h[k];
		break;
	case SOFT_SIDE_NONE:
	default:
		break;
	}
}

/* how stiff it is by itself, N/m: G_MAXDOUBLE for what does not move.  It must not hang on
 * how it moves: a touch that gets stiffer while it is pressed makes energy. */
static gdouble
find_firmness (const SoftSide *side,
               gdouble         b)
{
	guint c;

	switch (side->kind)
	{
	case SOFT_SIDE_STRAND:
	{
		const LrgSoftRods *rods = side->on.strand.rods;
		const guint        i = side->on.strand.node;
		const guint        piece = i + 1u < side->on.strand.strand->first + side->on.strand.strand->n ? i : i - 1u;
		const gdouble      l = rods->length[piece];

		/* a bar gives by less than its own bending anyway; more only makes it chatter */
		return rods->mass[i] / (b * b) + 12.0 / FIRM * MAX (rods->stiff[6 * piece + 3], rods->stiff[6 * piece + 4]) / (l * l * l);
	}
	case SOFT_SIDE_CELL:
	{
		const LrgSoftBody *body = side->on.cell.body;
		const guint       *corners = body->cells + 8 * side->on.cell.cell;
		gdouble            mass = 0.0;
		gdouble            more = 0.0;

		for (c = 0; c < 8; c++)
			mass += 0.125 * body->mass[corners[c]];
		/* foam that is pressed flat is a good deal harder */
		if (body->stuffed != NULL)
		{
			/* The same however far it is pressed.  A touch that got a hundred times as stiff with it
			 * threw a head off a pillow to three times the height it came from. */
			return mass / (b * b) + body->numbers.stiffness * body->size;
		}
		/* A bag is as firm as its gas makes it.  Were it touched as hard as its film is, the
		 * load would jump by tons. */
		if (body->film != NULL)
			return mass / (b * b) + MAX (body->numbers.stiffness * body->fill[side->on.cell.cell], FILM_TOUCH) * body->size;
		if (body->numbers.porosity > 0.3 && body->fill[side->on.cell.cell] > 0.0f)
			more = MAX (body->firm[side->on.cell.cell] / (body->fill[side->on.cell.cell] * body->size * body->size * body->size) - body->tame * body->lame, 0.0);
		return mass / (b * b) + (body->numbers.stiffness + more) * body->size * MAX (body->fill[side->on.cell.cell], 0.05f);
	}
	case SOFT_SIDE_BODY:
		return side->on.body.guest->moves ? side->on.body.guest->mass / (b * b) : G_MAXDOUBLE;
	case SOFT_SIDE_GRAIN:
		return side->on.grain->mass / (b * b);
	case SOFT_SIDE_NONE:
	default:
		return G_MAXDOUBLE;
	}
}

/* from the line of a strand, or the middle of a body, to where it touches */
static void
find_arm (const SoftTouch *touch,
          const SoftSide  *side,
          gdouble         *out)
{
	const gdouble way = side == &touch->a ? -1.0 : 1.0;
	gdouble       r = 0.0;
	guint         k;

	if (side->kind == SOFT_SIDE_BODY)
	{
		soft_quat_apply (side->on.body.guest->q, side->on.body.at, out);
		return;
	}
	if (side->kind == SOFT_SIDE_STRAND)
		r = side->on.strand.rods->radius[side->on.strand.node];
	for (k = 0; k < 3; k++)
		out[k] = way * r * touch->now[k];
}

/* how far the surface of a strand was carried along by its turning in this substep */
static void
add_turned (const SoftSide *side,
            const gdouble  *arm,
            gdouble         by,
            gdouble        *out)
{
	gdouble turn[3], t[3];
	guint   k;

	if (side->kind != SOFT_SIDE_STRAND)
		return;
	soft_quat_between (side->on.strand.rods->q + 4 * side->on.strand.node, side->on.strand.rods->q1 + 4 * side->on.strand.node, turn);
	soft_cross (turn, arm, t);
	for (k = 0; k < 3; k++)
		out[k] += by * t[k];
}

static void
find_normal (SoftTouch *touch)
{
	if (touch->b.kind == SOFT_SIDE_BODY)
		soft_quat_apply (touch->b.on.body.guest->q, touch->normal, touch->now);
	else
		memcpy (touch->now, touch->normal, sizeof touch->now);
}

/* What is round and turns about itself has the skin where it was: the way out of a ball or a limb
 * goes from its middle line to the place that touches, wherever that is by now.  Kept as it was found
 * at the beginning of the frame it turned along with the body.  A hand that friction had set spinning
 * with 100 rad/s was then pushed on where it should have been stopped, faster each time, until it took
 * its owner along. */
static void
find_round (SoftTouch *touch)
{
	const SoftGuest *guest = touch->b.on.body.guest;
	gdouble          at[3], axis[3], a[3], off[3], along, size;
	guint            k;

	soft_quat_apply (guest->q, guest->round_at, at);
	soft_quat_apply (guest->q, guest->round_axis, axis);
	find_place (&touch->a, a);
	for (k = 0; k < 3; k++)
		off[k] = a[k] - guest->x[k] - at[k];
	along = CLAMP (soft_dot (off, axis), -guest->round_half, guest->round_half);
	for (k = 0; k < 3; k++)
		off[k] -= along * axis[k];
	size = soft_length (off);
	/* on the line itself, or beyond it: as it was */
	if (size < 0.02 * guest->round || soft_dot (off, touch->found) <= 0.0)
		return;
	for (k = 0; k < 3; k++)
	{
		off[k] /= size;
		at[k] += along * axis[k] + guest->round * off[k];
	}
	soft_quat_apply_back (guest->q, off, touch->normal);
	soft_quat_apply_back (guest->q, at, touch->b.on.body.at);
}

static void find_velocity (const SoftSide *side, gdouble *out);

/* What the material bears where something may go into it.  That is never much, so that
 * nothing has to be let through slowly.  What gives way is let in, see let_in (). */
static void
find_bearing (SoftTouch *touch)
{
	const SoftSide *side = touch->a.kind == SOFT_SIDE_CELL ? &touch->a : &touch->b;
	gdouble         a[3], b[3], bears;
	guint           k;

	find_velocity (&touch->a, a);
	find_velocity (&touch->b, b);
	for (k = 0; k < 3; k++)
		a[k] -= b[k];
	bears = _lrg_soft_body_bears (side->on.cell.body, touch->wide, soft_length (a), touch->inside) + touch->owes;
	touch->most = bears < G_MAXDOUBLE ? touch->area * bears : 0.0;
}

static void
start_touch (SoftTouch      *touch,
             const SoftStep *step)
{
	gdouble a[3], b[3];
	gdouble gap;
	guint   k;

	if (touch->b.kind == SOFT_SIDE_BODY && touch->a.kind == SOFT_SIDE_CELL && touch->b.on.body.guest->round > 0.0)
		find_round (touch);
	find_normal (touch);
	find_place (&touch->a, a);
	find_place (&touch->b, b);
	for (k = 0; k < 3; k++)
		touch->before[k] = a[k] - b[k];
	gap = soft_dot (touch->now, touch->before) - touch->thick;
	touch->start = gap;
	touch->ease = MAX (-gap - DEEP_SPEED * step->h, touch->kept);
	if (touch->covered)
	{
		/* Flesh that is pressed is where it belongs, but only what was pressed already: a touch that
		 * is found deep inside would else begin with all of the force of that, and one such threw
		 * somebody to pieces. */
		/* And no tighter than it was: let out by itself with DEEP_SPEED it was tightened for nothing in
		 * each substep, 18 to 100 J in a second on somebody who lay still, all of it heat. */
		touch->ease = MAX (-gap - (touch->placed ? DEEP_SPEED * step->h : 0.0) - MIN (touch->pressed, 1.5 * touch->cover.deep[SOFT_COVER_STEPS - 1u]), 0.0);
		touch->placed = touch->placed && touch->ease > 0.0;
		touch->began = MAX (-gap - touch->ease, 0.0);
	}
	touch->most = 0.0;
	if (touch->area > 0.0)
		find_bearing (touch);
	memcpy (touch->slipped, touch->slip, sizeof touch->slipped);
	touch->on = FALSE;
	touch->stays = FALSE;
	touch->firm = 0.0;
}

/* where that place comes to in this substep when it stands still from now on: x* */
static void
find_star (const SoftSide *side,
           gdouble         b,
           gdouble        *out)
{
	guint c, k;

	out[0] = out[1] = out[2] = 0.0;
	switch (side->kind)
	{
	case SOFT_SIDE_STRAND:
	{
		const gdouble *x = side->on.strand.rods->xs + 3 * side->on.strand.node;
		const gdouble  t = side->on.strand.share;

		for (k = 0; k < 3; k++)
			out[k] = t > 0.0 ? (1.0 - t) * x[k] + t * x[3 + k] : x[k];
		break;
	}
	case SOFT_SIDE_CELL:
	{
		const LrgSoftBody *body = side->on.cell.body;
		const gfloat      *w = side->on.cell.shares != NULL ? side->on.cell.shares : side->on.cell.own;
		const guint       *corners = body->cells + 8 * side->on.cell.cell;

		for (c = 0; c < 8; c++)
			for (k = 0; k < 3; k++)
				out[k] += w[c] * (body->held[corners[c]] == SOFT_NO_FRAME ? body->xs : body->x)[3 * corners[c] + k];
		break;
	}
	case SOFT_SIDE_BODY:
	{
		const SoftGuest *guest = side->on.body.guest;
		gdouble          turned[3];

		soft_quat_apply (guest->moves ? guest->qs : guest->q, side->on.body.at, out);
		soft_cross (guest->start_w, out, turned);
		for (k = 0; k < 3; k++)
			out[k] += guest->moves ? guest->xs[k] : guest->x[k] - b * (guest->start_v[k] + turned[k]);
		break;
	}
	case SOFT_SIDE_GRAIN:
		memcpy (out, side->on.grain->xs, 3 * sizeof *out);
		break;
	case SOFT_SIDE_NONE:
	default:
		break;
	}
}

/* The spring of a touch is as tight when a substep begins as it was when the last one ended, no
 * more: what is found deeper than that, because the shape or the way out is another now, is let in.
 * Pushed out at once it would be given energy that nobody had. */
static void
let_in (SoftTouch      *touch,
        const SoftStep *step,
        gdouble         spare,
        gdouble        *spent)
{
	gdouble a[3], b[3], gap = -touch->thick, held, more;
	guint   k;

	if (touch->joint)
	{
		touch->firm = FIRM * MIN (find_firmness (&touch->a, step->b), find_firmness (&touch->b, step->b));
		touch->lone = !moves (&touch->b);
		return;
	}
	if (touch->covered)
		return;
	touch->firm = FIRM * MIN (find_firmness (&touch->a, step->b), find_firmness (&touch->b, step->b));
	touch->lone = !moves (&touch->b) && is_kept (&touch->a);
	find_star (&touch->a, step->b, a);
	find_star (&touch->b, step->b, b);
	for (k = 0; k < 3; k++)
		gap += touch->now[k] * (a[k] - b[k]);
	held = touch->held / touch->firm;
	/* what somebody put there inside of it comes out: that is his doing */
	touch->ease = MAX (-gap - held - (touch->placed ? DEEP_SPEED * step->b : 0.0), 0.0);
	touch->placed = touch->placed && touch->ease > 0.0;
	if (touch->ease <= 0.0 || touch->placed)
		return;
	/* It comes out again by what the last substep lost, and by no more: k ((c + d)^2 - c^2) / 2. */
	more = MIN (MIN (sqrt (held * held + 2.0 * spare / touch->firm) - held, touch->ease), DEEP_SPEED * step->b);
	/* where it tore it does not close by itself: what was broken was paid for */
	if (touch->front)
		return;
	touch->ease -= more;
	*spent += touch->firm * more * (held + 0.5 * more);
}

/* how far the two have slid on each other since they touched, less what slipped */
static void
find_slip (SoftTouch *touch,
           gdouble  (*arms)[3],
           gdouble   *out)
{
	gdouble a[3], b[3];
	gdouble size;
	guint   k;

	find_place (&touch->a, a);
	find_place (&touch->b, b);
	for (k = 0; k < 3; k++)
		out[k] = touch->slipped[k] + a[k] - b[k] - touch->before[k];
	add_turned (&touch->a, arms[0], 1.0, out);
	add_turned (&touch->b, arms[1], -1.0, out);
	size = soft_dot (out, touch->now);
	for (k = 0; k < 3; k++)
		out[k] -= size * touch->now[k];
}

/* What is soft and what it touches, one behind the other: the slower of the two has the say. */
static void
set_cover (SoftTouch      *touch,
           const SoftStep *step)
{
	const gdouble hard = touch->firm;
	gdouble       before = 0.0, went = 0.0, slope = 0.0;
	guint         i;

	for (i = 0; i <= SOFT_COVER_STEPS; i++)
	{
		const gdouble own = i < SOFT_COVER_STEPS ? 1.0 / (1.0 / hard + 1.0 / touch->cover.stiff[i]) : hard;

		if (i == 0)
			touch->firm = own;
		else
			touch->more[i - 1u] = MAX (own - slope, 0.0);
		slope = MAX (own, slope);
		if (i == SOFT_COVER_STEPS)
			break;
		went += (touch->cover.deep[i] - before) * touch->cover.stiff[i] / slope;
		before = touch->cover.deep[i];
		touch->bends[i] = went;
	}
	touch->drag = touch->cover.brake / step->h * (touch->firm / touch->cover.stiff[0]) * (touch->firm / touch->cover.stiff[0]);
}

/* N that it presses with at @gap, and N/m; both only grow with how deep it is */
static gdouble
find_press (const SoftTouch *touch,
            gdouble          gap,
            gdouble         *out_stiff)
{
	gdouble press = -touch->firm * gap, stiff = touch->firm;
	guint   i;

	if (touch->covered)
	{
		for (i = 0; i < SOFT_COVER_STEPS; i++)
			if (-gap > touch->bends[i])
			{
				press += touch->more[i] * (-gap - touch->bends[i]);
				stiff += touch->more[i];
			}
		press += touch->drag * (-gap - touch->began);
		stiff += touch->drag;
	}
	if (touch->most > 0.0 && press > touch->most)
	{
		/* It gives way, with the same push however far; as for what slides, its matrix is
		 * that of a spring to there. */
		press = -gap > touch->room ? 0.0 : touch->most;
		stiff = press / -gap;
	}
	if (out_stiff != NULL)
		*out_stiff = stiff;
	return press;
}

/* a cube and a body: that is in the matrix of the cube */
static inline gboolean
is_summed (const SoftTouch *touch)
{
	return (touch->a.kind == SOFT_SIDE_CELL && touch->b.kind == SOFT_SIDE_BODY) || (touch->b.kind == SOFT_SIDE_CELL && touch->a.kind == SOFT_SIDE_BODY);
}

/* J in its spring at @gap; what flesh brakes with is none of it */
static gdouble
find_tightness (const SoftTouch *touch,
                gdouble          gap)
{
	const gdouble deep = MAX (-gap, 0.0);
	gdouble       all = 0.5 * MAX (touch->firm, 0.0) * deep * deep;
	guint         i;

	for (i = 0; touch->covered && i < SOFT_COVER_STEPS; i++)
		if (deep > touch->bends[i])
			all += 0.5 * touch->more[i] * (deep - touch->bends[i]) * (deep - touch->bends[i]);
	return all;
}

/* what the two do to each other where they are now, into blocks and gradients */
static void
look_at_touch (SoftTouch      *touch,
               const SoftStep *step,
               gdouble        *g)
{
	gdouble a[3], b[3], way[3], along[3], push[3];
	gdouble (*arms)[3] = touch->arms;
	gdouble gap, press, size, grip, pull, most, stiff;
	guint   i, j, k;

	if (touch->joint)
	{
		/* a spring both ways, from how the two lay when the frame began */
		find_place (&touch->a, a);
		find_place (&touch->b, b);
		find_arm (touch, &touch->a, arms[0]);
		find_arm (touch, &touch->b, arms[1]);
		for (i = 0; i < 3; i++)
		{
			push[i] = touch->firm * (a[i] - b[i] - touch->slip[i]);
			touch->force[i] = -push[i];
			for (j = 0; j < 3; j++)
				touch->h[3 * i + j] = i == j ? touch->firm : 0.0;
		}
		touch->on = TRUE;
		add_push (&touch->a, arms[0], push, g);
		add_push (&touch->b, arms[1], touch->force, g);
		add_to_block (&touch->a, arms[0], touch->h);
		add_to_block (&touch->b, arms[1], touch->h);
		return;
	}
	if (touch->firm <= 0.0)
	{
		touch->firm = FIRM * MIN (find_firmness (&touch->a, step->b), find_firmness (&touch->b, step->b));
		touch->lone = !moves (&touch->b) && is_kept (&touch->a);
		if (touch->covered)
			set_cover (touch, step);
	}
	find_normal (touch);
	find_place (&touch->a, a);
	find_place (&touch->b, b);
	for (k = 0; k < 3; k++)
		way[k] = a[k] - b[k];
	gap = soft_dot (touch->now, way) - touch->thick + touch->ease;
	touch->gap = gap;
	/* A stiff rod that turns lands a hair beside where the solution had it.  That is no
	 * parting: taken for one, it would fall in again at the next look, and so on for ever. */
	touch->on = gap < 0.0 || (touch->stays && gap < STAYS_WAY);
	if (!touch->on)
		return;
	press = find_press (touch, gap, &stiff);
	if (touch->covered && press <= 0.0)
	{
		/* flesh comes back slower than what pressed it goes away */
		touch->on = FALSE;
		return;
	}
	find_arm (touch, &touch->a, arms[0]);
	find_arm (touch, &touch->b, arms[1]);
	find_slip (touch, arms, along);
	size = soft_length (along);
	most = (touch->slides ? touch->slide : touch->hold) * MAX (press, 0.0);
	pull = grip = touch->goes ? 0.0 : touch->firm;
	touch->went = 0.0;
	if (grip * size > most)
	{
		/* it slides.  A push that stays the same however far it goes would throw light
		 * things to and fro, so its matrix is that of a spring to there; not of one shorter
		 * than SLIP_WAY, or it could only get going bit by bit. */
		pull = touch->slide * MAX (press, 0.0) / size;
		grip = touch->slide * MAX (press, 0.0) / MAX (size, SLIP_WAY);
		touch->went = size;
	}
	for (i = 0; i < 3; i++)
	{
		touch->force[i] = press * touch->now[i] - pull * along[i];
		push[i] = -touch->force[i];
		for (j = 0; j < 3; j++)
			touch->h[3 * i + j] = (i == j ? grip : 0.0) + (stiff - grip) * touch->now[i] * touch->now[j];
	}
	add_push (&touch->a, arms[0], push, g);
	add_push (&touch->b, arms[1], touch->force, g);
	/* that of a cube comes with its matrix */
	if (touch->a.kind != SOFT_SIDE_CELL || !is_summed (touch))
		add_to_block (&touch->a, arms[0], touch->h);
	if (touch->b.kind != SOFT_SIDE_CELL || !is_summed (touch))
		add_to_block (&touch->b, arms[1], touch->h);
}

/* A block on a table lifts by less than a micrometre here and there: that is let be (SETTLED), or all of
 * it was solved up to six times over, most of all when something struck it above.  Not where all is
 * hard and jointed (@strict).
 *
 * Whether it is as it was taken for: one that was pressed and has parted would have pulled,
 * one that was apart and is in the other did not push.  @strict: and friction goes by how
 * hard it was pressed. */
static gboolean
is_settled (SoftTouch *touch,
            gboolean   strict)
{
	/* not where something may go in: a ball that got half way into jelly went twice as deep, the mean of
	 * ten places */
	const gdouble near_by = strict || moves (&touch->b) || touch->a.kind != SOFT_SIDE_CELL || touch->a.on.cell.body->tearing > 0.0 ? 1e-7 : SETTLED;
	gdouble       a[3], b[3], gap = touch->ease - touch->thick, was, now;
	guint   k;

	if (touch->joint)
		return TRUE;

	find_place (&touch->a, a);
	find_place (&touch->b, b);
	for (k = 0; k < 3; k++)
		gap += touch->now[k] * (a[k] - b[k]);
	if (!touch->on)
		return gap > -near_by || (touch->covered && find_press (touch, gap, NULL) <= 1e-7 * touch->firm);
	was = soft_dot (touch->force, touch->now);
	now = find_press (touch, gap, NULL);
	if (!strict)
		return gap < near_by || touch->stays;
	if (touch->went > 0.0)
	{
		/* and how far it slides, which its push was taken by */
		find_slip (touch, touch->arms, a);
		if (fabs (soft_length (a) - touch->went) > 0.2 * touch->went + 1e-7)
			return FALSE;
	}
	return gap < 1e-7 && fabs (now - was) <= 0.1 * MAX (now, was) + 1e-7 * touch->firm;
}

static void
finish_touch (SoftTouch *touch)
{
	gdouble arms[2][3];
	gdouble size, most, press;
	guint   k;

	if (touch->joint)
		return;
	touch->pressed = touch->on ? MAX (-touch->gap, 0.0) : 0.0;
	touch->rubbed = touch->torn = 0.0;
	{
		const gdouble before = touch->tight;

		touch->unpaid = find_tightness (touch, touch->start + touch->ease) - before;
		touch->tight = touch->on ? find_tightness (touch, touch->gap) : 0.0;
	}
	if (!touch->on)
	{
		memset (touch->slip, 0, sizeof touch->slip);
		memset (touch->force, 0, sizeof touch->force);
		touch->slides = FALSE;
		touch->held = 0.0;
		return;
	}
	find_place (&touch->a, arms[0]);
	find_place (&touch->b, arms[1]);
	for (k = 0, size = touch->ease - touch->thick; k < 3; k++)
		size += touch->now[k] * (arms[0][k] - arms[1][k]);
	touch->held = MAX (-touch->firm * size, 0.0);
	if (touch->most > 0.0 && touch->held > touch->most)
	{
		/* that far it went in */
		touch->given += (touch->held - touch->most) / touch->firm;
		touch->torn = touch->most * (touch->held - touch->most) / touch->firm;
		touch->held = touch->most;
	}
	if (touch->goes)
	{
		/* nothing strains it along, and nothing rubs */
		memset (touch->slip, 0, sizeof touch->slip);
		touch->slides = FALSE;
		return;
	}
	press = MAX (soft_dot (touch->force, touch->now), 0.0);
	find_normal (touch);
	find_arm (touch, &touch->a, arms[0]);
	find_arm (touch, &touch->b, arms[1]);
	find_slip (touch, arms, touch->slip);
	size = soft_length (touch->slip);
	most = touch->slide * press / touch->firm;
	touch->slides = size > (touch->slides ? touch->slide : touch->hold) * press / touch->firm;
	if (touch->slides && size > most)
	{
		/* what is strained along stays strained; the rest it slid in this substep */
		touch->rubbed = touch->slide * press * (size - most);
		for (k = 0; k < 3; k++)
			touch->slip[k] *= most / size;
	}
}

/* ==== one island ==== */

typedef struct
{
	LrgSoftWorld *world;
	GArray       *units;        /* Unit */
	GPtrArray    *islands;
	gdouble       dt;
} Run;

/* a strand and a body that hold or touch each other, with the strand solved out */
typedef struct
{
	const SoftStrand *strand;
	SoftGuest        *guest;
	gdouble          *k;        /* Ksb: six columns for each unknown of the strand */
	gdouble          *w;        /* Kss^-1 Ksb */
} Hang;

typedef struct
{
	Island   *island;
	Unit     *units;            /* all of them */
	guint     n;                /* unknowns */
	guint     bodies;           /* where those of the bodies begin */
	gboolean  dense;
	gboolean  direct;           /* the preconditioner is the inverse */
	gboolean  floats;           /* nothing that does not move holds any of it */
	GArray   *by_strand;        /* SoftTouch *: strands with bodies that move */
	gdouble  *schur;            /* factor of all bodies at once, or six by six each */
	guint8    turn[MOST_DENSE];     /* when each body is eliminated */
	guint32   below[MOST_DENSE];    /* by turn: which later ones it is joined to then */
	GArray   *hangs;
	gboolean  guarded;          /* one strand, that touches nothing that it moves: each step is made sure of */
	gboolean  cross;            /* two soft things touch each other */
	gboolean  loose;            /* a strand is not where it wants to be yet */
	gdouble   enough;           /* of the square of the first error, that may be left over */
	gdouble   fine;             /* how far things may still go at the last look, by their cells */
	gdouble   aim;              /* what the first look at this substep began with */
	gdouble  *g, *x, *r, *z, *p, *ap;
} System;

static void
clear_hang (gpointer data)
{
	Hang *hang = data;

	g_free (hang->k);
	g_free (hang->w);
}

static void
predict_guest (SoftGuest      *guest,
               const SoftStep *step,
               gdouble         dt)
{
	const gdouble third = (guest->h > 0.0 ? step->h / guest->h : 1.0) / 3.0;
	gdouble       turn[3], more[3], more_w[3];
	guint         k;

	guest->h = step->h;
	if (!guest->moves)
	{
		memcpy (guest->x1, guest->x, sizeof guest->x);
		memcpy (guest->q1, guest->q, sizeof guest->q);
		for (k = 0; k < 3; k++)
		{
			guest->x[k] = guest->start_x[k] + step->at * dt * guest->start_v[k];
			turn[k] = step->at * dt * guest->start_w[k];
		}
		memcpy (guest->q, guest->start_q, sizeof guest->q);
		soft_quat_turn (guest->q, turn);
		return;
	}
	soft_quat_between (guest->q, guest->q1, turn);
	for (k = 0; k < 3; k++)
	{
		guest->xs[k] = step->first ? guest->x[k] : guest->x[k] + (guest->x[k] - guest->x1[k]) * third;
		guest->vh[k] = step->first ? guest->v[k] : guest->v[k] + (guest->v[k] - guest->v1[k]) * third;
		guest->wh[k] = step->first ? guest->w[k] : guest->w[k] + (guest->w[k] - guest->w1[k]) * third;
		turn[k] *= step->first ? 0.0 : third;
	}
	memcpy (guest->qs, guest->q, sizeof guest->q);
	soft_quat_turn (guest->qs, turn);
	/* the first guess: it gets faster as it did */
	for (k = 0; k < 3; k++)
	{
		more[k] = step->first && !step->known ? guest->gravity[k] + guest->outer[k] : 3.0 * third * (guest->v[k] - guest->v1[k]) / step->h;
		more_w[k] = step->first && !step->known ? guest->outer_w[k] : 3.0 * third * (guest->w[k] - guest->w1[k]) / step->h;
	}
	memcpy (guest->x1, guest->x, sizeof guest->x);
	memcpy (guest->q1, guest->q, sizeof guest->q);
	memcpy (guest->v1, guest->v, sizeof guest->v);
	memcpy (guest->w1, guest->w, sizeof guest->w);
	for (k = 0; k < 3; k++)
	{
		guest->x[k] = guest->xs[k] + step->b * (guest->vh[k] + step->b * more[k]);
		turn[k] = step->b * (guest->wh[k] + step->b * more_w[k]);
	}
	memcpy (guest->q, guest->qs, sizeof guest->q);
	soft_quat_turn (guest->q, turn);
}

static void
assemble_guest (SoftGuest      *guest,
                const SoftStep *step)
{
	const gdouble by = 1.0 / (step->b * step->b);
	gdouble       turn[3], torque[3];
	guint         i, j;

	memset (guest->d, 0, sizeof guest->d);
	soft_quat_between (guest->q, guest->qs, turn);
	for (i = 0; i < 3; i++)
	{
		guest->d[7 * i] = guest->mass * by;
		guest->g[i] = guest->mass * (by * (guest->x[i] - guest->xs[i] - step->b * guest->vh[i]) - guest->gravity[i] - guest->outer[i]);
		turn[i] = by * (turn[i] - step->b * guest->wh[i]) - guest->outer_w[i];
	}
	soft_matrix_apply (guest->inertia, turn, torque);
	for (i = 0; i < 3; i++)
	{
		guest->g[3 + i] = torque[i];
		for (j = 0; j < 3; j++)
			guest->d[6 * (3 + i) + 3 + j] = by * guest->inertia[3 * i + j];
	}
}

/* ==== bodies that are joined ==== */

/* The parts of a body hang on each other like a tree, and most of the matrix of all of them is empty: in
 * six by six blocks, eliminated from the ends of the limbs inwards, it stays as empty as it was.
 * Block (p, q) of turns p >= q lies at 36 (nb p + q). */
static inline gdouble *
find_block (const System *sys,
            guint         a,
            guint         b)
{
	/* the other half is the same, and nobody asks for it */
	return sys->turn[a] >= sys->turn[b] ? sys->schur + 36 * (sys->island->guests->len * sys->turn[a] + sys->turn[b]) : NULL;
}

/* @joined: for each body a bit for each other that it is joined to.  Always the one with the fewest. */
static void
order_bodies (System  *sys,
              guint32 *joined)
{
	const guint nb = sys->island->guests->len;
	guint32     left = nb >= 32u ? G_MAXUINT32 : (1u << nb) - 1u;
	guint32     by_body[MOST_DENSE];
	guint       t, i;

	for (t = 0; t < nb; t++)
	{
		guint   best = 0, fewest = G_MAXUINT;
		guint32 its;

		for (i = 0; i < nb; i++)
			if ((left >> i & 1u) != 0 && (guint) __builtin_popcount (joined[i] & left) < fewest)
			{
				best = i;
				fewest = (guint) __builtin_popcount (joined[i] & left);
			}
		left &= ~(1u << best);
		its = joined[best] & left;
		by_body[t] = its;
		sys->turn[best] = (guint8) t;
		/* those are joined to each other from now on */
		for (i = 0; i < nb; i++)
			if ((its >> i & 1u) != 0)
				joined[i] |= its & ~(1u << i);
	}
	for (t = 0; t < nb; t++)
	{
		guint32 rows = 0;

		for (i = 0; i < nb; i++)
			if ((by_body[t] >> i & 1u) != 0)
				rows |= 1u << sys->turn[i];
		sys->below[t] = rows;
	}
}

static gboolean
factor_bodies (System *sys)
{
	const guint nb = sys->island->guests->len;
	guint       q, i, j, k;

	for (q = 0; q < nb; q++)
	{
		gdouble *own = sys->schur + 36 * (nb * q + q);
		gdouble  l[36];
		guint32  rows, others;

		if (!_lrg_soft_factor (own, l, 6))
			return FALSE;
		memcpy (own, l, sizeof l);
		for (rows = sys->below[q]; rows != 0; rows &= rows - 1u)
		{
			gdouble *block = sys->schur + 36 * (nb * (guint) __builtin_ctz (rows) + q);

			/* times the inverse of l turned over */
			for (j = 0; j < 6; j++)
				for (i = 0; i < 6; i++)
				{
					gdouble sum = block[6 * i + j];

					for (k = 0; k < j; k++)
						sum -= block[6 * i + k] * l[6 * j + k];
					block[6 * i + j] = sum * l[7 * j];
				}
		}
		for (rows = sys->below[q]; rows != 0; rows &= rows - 1u)
		{
			const guint    p = (guint) __builtin_ctz (rows);
			const gdouble *one = sys->schur + 36 * (nb * p + q);

			for (others = sys->below[q]; others != 0 && (guint) __builtin_ctz (others) <= p; others &= others - 1u)
			{
				const gdouble *other = sys->schur + 36 * (nb * (guint) __builtin_ctz (others) + q);
				gdouble       *to = sys->schur + 36 * (nb * p + (guint) __builtin_ctz (others));

				for (i = 0; i < 6; i++)
					for (j = 0; j < 6; j++)
					{
						gdouble sum = 0.0;

						for (k = 0; k < 6; k++)
							sum += one[6 * i + k] * other[6 * j + k];
						to[6 * i + j] -= sum;
					}
			}
		}
	}
	return TRUE;
}

static void
solve_bodies (const System *sys,
              gdouble      *z)
{
	const guint nb = sys->island->guests->len;
	gdouble     x[6 * MOST_DENSE];
	guint       q, i, k;
	guint32     rows;

	for (i = 0; i < nb; i++)
		memcpy (x + 6 * sys->turn[i], z + 6 * i, 6 * sizeof *x);
	for (q = 0; q < nb; q++)
	{
		const gdouble *l = sys->schur + 36 * (nb * q + q);
		gdouble       *own = x + 6 * q;

		for (i = 0; i < 6; i++)
		{
			for (k = 0; k < i; k++)
				own[i] -= l[6 * i + k] * own[k];
			own[i] *= l[7 * i];
		}
		for (rows = sys->below[q]; rows != 0; rows &= rows - 1u)
		{
			const guint    p = (guint) __builtin_ctz (rows);
			const gdouble *block = sys->schur + 36 * (nb * p + q);

			for (i = 0; i < 6; i++)
				for (k = 0; k < 6; k++)
					x[6 * p + i] -= block[6 * i + k] * own[k];
		}
	}
	for (q = nb; q-- > 0;)
	{
		const gdouble *l = sys->schur + 36 * (nb * q + q);
		gdouble       *own = x + 6 * q;

		for (rows = sys->below[q]; rows != 0; rows &= rows - 1u)
		{
			const guint    p = (guint) __builtin_ctz (rows);
			const gdouble *block = sys->schur + 36 * (nb * p + q);

			for (i = 0; i < 6; i++)
				for (k = 0; k < 6; k++)
					own[k] -= block[6 * i + k] * x[6 * p + i];
		}
		for (i = 6; i-- > 0;)
		{
			for (k = i + 1u; k < 6; k++)
				own[i] -= l[6 * k + i] * own[k];
			own[i] *= l[7 * i];
		}
	}
	for (i = 0; i < nb; i++)
		memcpy (z + 6 * i, x + 6 * sys->turn[i], 6 * sizeof *x);
}

/* z = P^-1 r */
static void
precondition (System        *sys,
              const gdouble *r,
              gdouble       *z)
{
	const guint nb = sys->island->guests->len;
	guint       i, j, k;

	memcpy (z, r, sys->n * sizeof *z);
	for (i = 0; i < sys->island->units->len; i++)
	{
		Unit *unit = &sys->units[g_array_index (sys->island->units, guint, i)];

		if (unit->strand != NULL)
			_lrg_soft_strand_solve (unit->rods, unit->strand, z + unit->strand->at, 1);
		else
			_lrg_soft_body_precondition (unit->body, r + unit->body->at, z + unit->body->at);
	}
	for (i = 0; i < sys->island->grains->len; i++)
	{
		const SoftGrain *grain = g_array_index (sys->island->grains, SoftGrain *, i);

		soft_matrix_apply (grain->block, r + grain->at, z + grain->at);
	}
	for (i = 0; i < sys->hangs->len; i++)
	{
		const Hang    *hang = &g_array_index (sys->hangs, Hang, i);
		const gdouble *from = z + hang->strand->at;
		gdouble       *to = z + hang->guest->at;

		for (j = 0; j < 6 * hang->strand->n; j++)
			for (k = 0; k < 6; k++)
				to[k] -= hang->k[6 * j + k] * from[j];
	}
	if (sys->dense && nb > 0)
		solve_bodies (sys, z + sys->bodies);
	else
		for (i = 0; i < nb; i++)
			_lrg_soft_solve (sys->schur + 36 * i, 6, z + sys->bodies + 6 * i, 1);
	for (i = 0; i < sys->hangs->len; i++)
	{
		const Hang    *hang = &g_array_index (sys->hangs, Hang, i);
		const gdouble *from = z + hang->guest->at;
		gdouble       *to = z + hang->strand->at;

		for (j = 0; j < 6 * hang->strand->n; j++)
			for (k = 0; k < 6; k++)
				to[j] -= hang->w[6 * j + k] * from[k];
	}
}

static void
sum_up (System *sys)
{
	guint i;

	for (i = 0; i < sys->island->units->len; i++)
	{
		const Unit *unit = &sys->units[g_array_index (sys->island->units, guint, i)];

		if (unit->body != NULL)
			_lrg_soft_body_sum (unit->body);
	}
	for (i = 0; i < sys->island->touches->len; i++)
	{
		const SoftTouch *touch = g_array_index (sys->island->touches, SoftTouch *, i);
		const SoftSide  *cell, *body;

		if (!touch->on || touch->lone || !is_summed (touch))
			continue;
		cell = touch->a.kind == SOFT_SIDE_CELL ? &touch->a : &touch->b;
		body = cell == &touch->a ? &touch->b : &touch->a;
		_lrg_soft_body_sum_touch (cell->on.cell.body, cell->on.cell.cell, cell->on.cell.shares != NULL ? cell->on.cell.shares : cell->on.cell.own, touch->h,
		                          body->on.body.guest->moves ? body->on.body.guest->at : G_MAXUINT, touch->arms[body == &touch->a ? 0 : 1]);
	}
	for (i = 0; i < sys->island->units->len; i++)
	{
		const Unit *unit = &sys->units[g_array_index (sys->island->units, guint, i)];

		if (unit->body != NULL)
			_lrg_soft_body_sum_blocks (unit->body);
	}
}

/* ap = A p */
static void
multiply (System        *sys,
          const gdouble *p,
          gdouble       *ap)
{
	guint i, j, k;

	memset (ap, 0, sys->n * sizeof *ap);
	for (i = 0; i < sys->island->units->len; i++)
	{
		Unit *unit = &sys->units[g_array_index (sys->island->units, guint, i)];

		if (unit->strand != NULL)
		{
			const SoftStrand *s = unit->strand;
			const gdouble    *bodies[2] = { NULL, NULL };
			gdouble          *out[2] = { NULL, NULL };

			for (j = 0; j < 2; j++)
				if (s->hold[j].how != LRG_SOFT_HOLD_FREE && s->guest[j] != NULL && s->guest[j]->moves)
				{
					bodies[j] = p + s->guest[j]->at;
					out[j] = ap + s->guest[j]->at;
				}
			_lrg_soft_strand_apply (unit->rods, s, p + s->at, bodies, ap + s->at, out);
		}
		else
			_lrg_soft_body_apply (unit->body, p, ap);
	}
	for (i = 0; i < sys->island->grains->len; i++)
	{
		const SoftGrain *grain = g_array_index (sys->island->grains, SoftGrain *, i);
		gdouble          f[3];

		soft_matrix_apply (grain->g + 3, p + grain->at, f);
		for (k = 0; k < 3; k++)
			ap[grain->at + k] += f[k];
	}
	for (i = 0; i < sys->island->guests->len; i++)
	{
		const SoftGuest *guest = g_array_index (sys->island->guests, SoftGuest *, i);

		for (j = 0; j < 6; j++)
			for (k = 0; k < 6; k++)
				ap[guest->at + j] += guest->d[6 * j + k] * p[guest->at + k];
	}
	for (i = 0; i < sys->island->touches->len; i++)
	{
		const SoftTouch *touch = g_array_index (sys->island->touches, SoftTouch *, i);
		gdouble          a[3], b[3], one[3], other[3], f[3];

		if (!touch->on || touch->lone || is_summed (touch))
			continue;
		find_way (&touch->a, touch->arms[0], p, a);
		find_way (&touch->b, touch->arms[1], p, b);
		for (k = 0; k < 3; k++)
		{
			one[k] = (is_kept (&touch->a) ? 0.0 : a[k]) - b[k];
			other[k] = (is_kept (&touch->b) ? 0.0 : b[k]) - a[k];
		}
		soft_matrix_apply (touch->h, one, f);
		add_push (&touch->a, touch->arms[0], f, ap);
		soft_matrix_apply (touch->h, other, f);
		add_push (&touch->b, touch->arms[1], f, ap);
	}
}

static Hang *
find_hang (System     *sys,
           guint       first,
           SoftStrand *strand,
           SoftGuest  *guest)
{
	Hang  hang = { strand, guest, NULL, NULL };
	guint i;

	for (i = first; i < sys->hangs->len; i++)
		if (g_array_index (sys->hangs, Hang, i).guest == guest)
			return &g_array_index (sys->hangs, Hang, i);
	hang.k = g_new0 (gdouble, 36 * strand->n);
	g_array_append_val (sys->hangs, hang);
	return &g_array_index (sys->hangs, Hang, sys->hangs->len - 1u);
}

/* - Ja^T H Jb of a strand that touches a body */
static void
add_touch_columns (const SoftTouch *touch,
                   gdouble         *out)
{
	const SoftStrand *strand = touch->a.on.strand.strand;
	const guint       node = touch->a.on.strand.node - strand->first;
	guint             c, i, k;

	for (c = 0; c < 6; c++)
	{
		gdouble way[3] = { 0.0, 0.0, 0.0 }, one[3] = { 0.0, 0.0, 0.0 }, f[3], t[3];

		if (c < 3)
			way[c] = 1.0;
		else
		{
			one[c - 3] = 1.0;
			soft_cross (one, touch->arms[1], way);
		}
		soft_matrix_apply (touch->h, way, f);
		soft_cross (touch->arms[0], f, t);
		for (i = 0; i < 2; i++)
		{
			const gdouble w = i == 0 ? 1.0 - touch->a.on.strand.share : touch->a.on.strand.share;
			const guint   own = w > 0.0 ? _lrg_soft_strand_free (strand, node + i) : 0u;

			for (k = 0; k < 3; k++)
			{
				if ((own & 1u) != 0)
					out[6 * (6 * (node + i) + k) + c] -= w * f[k];
				if ((own & 2u) != 0)
					out[6 * (6 * (node + i) + 3 + k) + c] -= w * t[k];
			}
		}
	}
}

/* FALSE when a matrix was no good */
static gboolean
factor (System *sys)
{
	const guint nb = sys->island->guests->len;
	gdouble    *s = sys->schur;
	guint       i, i2, j, k, e, f, first, held;

	g_array_set_size (sys->hangs, 0);
	if (sys->dense)
	{
		guint32 joined[MOST_DENSE] = { 0 };

		/* who is joined to whom: by joints, and by a strand that both hold or touch */
		for (i = 0; i < sys->island->touches->len; i++)
		{
			const SoftTouch *touch = g_array_index (sys->island->touches, SoftTouch *, i);

			if (!touch->joint || touch->lone)
				continue;
			j = (touch->a.on.body.guest->at - sys->bodies) / 6u;
			k = (touch->b.on.body.guest->at - sys->bodies) / 6u;
			joined[j] |= 1u << k;
			joined[k] |= 1u << j;
		}
		for (i = 0; i < sys->island->units->len; i++)
		{
			const SoftStrand *strand = sys->units[g_array_index (sys->island->units, guint, i)].strand;
			guint32           all = 0;

			for (e = 0; strand != NULL && e < 2; e++)
				if (strand->hold[e].how != LRG_SOFT_HOLD_FREE && strand->guest[e] != NULL && strand->guest[e]->moves)
					all |= 1u << (strand->guest[e]->at - sys->bodies) / 6u;
			for (j = 0; strand != NULL && j < sys->by_strand->len; j++)
			{
				const SoftTouch *touch = g_array_index (sys->by_strand, SoftTouch *, j);

				if (touch->on && touch->a.on.strand.strand == strand)
					all |= 1u << (touch->b.on.body.guest->at - sys->bodies) / 6u;
			}
			for (j = 0; j < nb; j++)
				if ((all >> j & 1u) != 0)
					joined[j] |= all & ~(1u << j);
		}
		order_bodies (sys, joined);
		for (i = 0; i < nb; i++)
		{
			guint32 rows;

			memset (s + 36 * (nb * i + i), 0, 36 * sizeof *s);
			for (rows = sys->below[i]; rows != 0; rows &= rows - 1u)
				memset (s + 36 * (nb * (guint) __builtin_ctz (rows) + i), 0, 36 * sizeof *s);
		}
	}
	for (i = 0; i < nb; i++)
	{
		const SoftGuest *guest = g_array_index (sys->island->guests, SoftGuest *, i);

		memcpy (sys->dense ? find_block (sys, i, i) : s + 36 * i, guest->d, 36 * sizeof *s);
	}
	for (i = 0; i < sys->island->grains->len; i++)
	{
		SoftGrain *grain = g_array_index (sys->island->grains, SoftGrain *, i);
		gdouble    l[9], one[9] = { 1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0 };

		memcpy (grain->g + 3, grain->block, sizeof grain->block);
		if (!_lrg_soft_factor (grain->block, l, 3))
			return FALSE;
		_lrg_soft_solve (l, 3, one, 3);
		memcpy (grain->block, one, sizeof one);
	}
	for (i = 0; i < sys->island->units->len; i++)
	{
		Unit *unit = &sys->units[g_array_index (sys->island->units, guint, i)];
		if (unit->strand == NULL)
		{
			if (!_lrg_soft_body_factor (unit->body))
				return FALSE;
			continue;
		}
		if (!_lrg_soft_strand_factor (unit->rods, unit->strand))
			return FALSE;
		first = sys->hangs->len;
		for (e = 0, held = 0; e < 2; e++)
			if (unit->strand->hold[e].how != LRG_SOFT_HOLD_FREE && unit->strand->guest[e] != NULL && unit->strand->guest[e]->moves)
			{
				Hang               *hang = find_hang (sys, first, unit->strand, unit->strand->guest[e]);
				g_autofree gdouble *port = g_new (gdouble, 36 * unit->strand->n);

				_lrg_soft_strand_port (unit->rods, unit->strand, e, port);
				for (j = 0; j < 36 * unit->strand->n; j++)
					hang->k[j] += port[j];
				held++;
			}
		/* two bodies with nothing between them that moves by itself */
		if (held == 2 && unit->strand->n == 2)
			sys->direct = FALSE;
		for (j = 0; j < sys->by_strand->len; j++)
		{
			const SoftTouch *touch = g_array_index (sys->by_strand, SoftTouch *, j);

			if (touch->on && touch->a.on.strand.strand == unit->strand)
				add_touch_columns (touch, find_hang (sys, first, unit->strand, touch->b.on.body.guest)->k);
		}
		for (i2 = first; i2 < sys->hangs->len; i2++)
		{
			Hang *hang = &g_array_index (sys->hangs, Hang, i2);

			hang->w = g_memdup2 (hang->k, 36 * unit->strand->n * sizeof (gdouble));
			_lrg_soft_strand_solve (unit->rods, unit->strand, hang->w, 6);
		}
		for (e = first; e < sys->hangs->len; e++)
			for (f = first; f < sys->hangs->len; f++)
			{
				const Hang *one = &g_array_index (sys->hangs, Hang, e), *other = &g_array_index (sys->hangs, Hang, f);
				const guint a = (one->guest->at - sys->bodies) / 6u, b = (other->guest->at - sys->bodies) / 6u;

				gdouble *to = sys->dense ? find_block (sys, a, b) : s + 36 * a;

				if ((!sys->dense && a != b) || to == NULL)
					continue;
				for (i2 = 0; i2 < 6 * unit->strand->n; i2++)
					for (j = 0; j < 6; j++)
						for (k = 0; k < 6; k++)
							to[6 * j + k] -= one->k[6 * i2 + j] * other->w[6 * i2 + k];
			}
	}
	/* two bodies on one joint */
	for (i = 0; sys->dense && i < sys->island->touches->len; i++)
	{
		const SoftTouch *touch = g_array_index (sys->island->touches, SoftTouch *, i);
		guint            a, b;

		if (!touch->joint || touch->lone)
			continue;
		a = (touch->a.on.body.guest->at - sys->bodies) / 6u;
		b = (touch->b.on.body.guest->at - sys->bodies) / 6u;
		for (e = 0; e < 6; e++)
		{
			gdouble way[3] = { 0.0, 0.0, 0.0 }, one[3] = { 0.0, 0.0, 0.0 }, pull[3], turn[3];

			if (e < 3)
				way[e] = 1.0;
			else
			{
				one[e - 3] = 1.0;
				soft_cross (one, touch->arms[1], way);
			}
			soft_matrix_apply (touch->h, way, pull);
			soft_cross (touch->arms[0], pull, turn);
			for (k = 0; k < 6; k++)
			{
				const gdouble by = k < 3 ? pull[k] : turn[k - 3];

				if (find_block (sys, a, b) != NULL)
					find_block (sys, a, b)[6 * k + e] -= by;
				else
					find_block (sys, b, a)[6 * e + k] -= by;
			}
		}
	}
	if (sys->dense)
		return factor_bodies (sys);
	for (i = 0; i < nb; i++)
	{
		gdouble l[36];

		if (!_lrg_soft_factor (s + 36 * i, l, 6))
			return FALSE;
		memcpy (s + 36 * i, l, sizeof l);
	}
	return TRUE;
}

/* Whether no point is off by more than a small part of its way, or than QUIET_ERROR lets it
 * move.  The sum over all is not enough: beside a crate the push that is left over for the
 * light skin around it is nothing, and shakes that skin. */
static gboolean
is_enough (const System *sys,
           gdouble       b)
{
	gdouble off, way;
	guint   i;

	off = _lrg_soft_find_largest (sys->z, sys->n);
	way = _lrg_soft_find_largest (sys->x, sys->n);
	if (off >= MAX (QUIET_ERROR * b, 3e-3 * way))
		return FALSE;
	/* a body is heavy and what it lies on is hard: what is left over there is held against
	 * its mass alone */
	for (i = 0; i < sys->island->guests->len; i++)
	{
		const SoftGuest *guest = g_array_index (sys->island->guests, SoftGuest *, i);

		if (soft_length (sys->r + guest->at) * b * b / guest->mass > MAX (QUIET_ERROR * b, 3e-3 * way))
			return FALSE;
	}
	return TRUE;
}

/* x = - A^-1 g */
static void
solve (System *sys,
       guint   most,
       gdouble b)
{
	gdouble first, now;
	guint   i, round;

	for (i = 0; i < sys->n; i++)
	{
		sys->r[i] = -sys->g[i];
		sys->x[i] = 0.0;
	}
	sys->island->solves++;
	precondition (sys, sys->r, sys->z);
	if (sys->direct)
	{
		memcpy (sys->x, sys->z, sys->n * sizeof *sys->x);
		return;
	}
	memcpy (sys->p, sys->z, sys->n * sizeof *sys->p);
	first = now = _lrg_soft_sum_products (sys->r, sys->z, sys->n);
	/* a second look has less to do: it need not be better than the first */
	first = sys->aim = MAX (first, sys->aim);
	for (round = 0; round < most && now > 0.0 && (now > sys->enough * first || !is_enough (sys, b)); round++)
	{
		gdouble by, next;

		multiply (sys, sys->p, sys->ap);
		by = _lrg_soft_sum_products (sys->p, sys->ap, sys->n);
		if (!(by > 0.0))
			break;
		by = now / by;
		_lrg_soft_go_on (sys->x, sys->r, sys->p, sys->ap, by, sys->n);
		precondition (sys, sys->r, sys->z);
		next = _lrg_soft_sum_products (sys->r, sys->z, sys->n);
		by = next / now;
		now = next;
		_lrg_soft_turn_way (sys->p, sys->z, by, sys->n);
	}
	sys->island->rounds += round;
	if (first > 0.0)
		sys->island->error = MAX (sys->island->error, sqrt (MAX (now, 0.0) / first));
}

/* a strand, a soft body or a body of an island: what weighs, and where */
typedef struct
{
	guint          n;
	guint          wide;         /* unknowns of each */
	guint          at;
	const gdouble *x;
	const gdouble *mass;
	const gdouble *inertia;      /* NULL: points */
} Weights;

static void
find_weights (const System *sys,
              guint         index,
              Weights      *out)
{
	out->inertia = NULL;
	out->wide = 6;
	if (index >= sys->island->units->len)
	{
		const SoftGuest *guest = g_array_index (sys->island->guests, SoftGuest *, index - sys->island->units->len);

		out->n = 1;
		out->at = guest->at;
		out->x = guest->x;
		out->mass = &guest->mass;
		out->inertia = guest->inertia;
	}
	else
	{
		const Unit *unit = &sys->units[g_array_index (sys->island->units, guint, index)];

		if (unit->strand != NULL)
		{
			out->n = unit->strand->n;
			out->at = unit->strand->at;
			out->x = unit->rods->x + 3 * unit->strand->first;
			out->mass = unit->rods->mass + unit->strand->first;
		}
		else
		{
			out->n = unit->body->n;
			out->wide = 3;
			out->at = unit->body->at;
			out->x = unit->body->x;
			out->mass = unit->body->mass;
		}
	}
}

/* The rounds stop before all is done, and what is left over would be a push from nowhere.
 * For what hangs on nothing it is given back: all of it goes along, and turns, by as much. */
static void
keep_momentum (System         *sys,
               const SoftStep *step)
{
	const guint n = sys->island->units->len + sys->island->guests->len;
	gdouble     left[3] = { 0.0, 0.0, 0.0 }, middle[3] = { 0.0, 0.0, 0.0 }, spin[3] = { 0.0, 0.0, 0.0 };
	gdouble     turns[9] = { 0.0 }, l[9];
	gdouble     mass = 0.0;
	guint       pass, i, j, k, c;

	if (sys->direct || !sys->floats)
		return;
	for (pass = 0; pass < 3; pass++)
	{
		for (i = 0; i < n; i++)
		{
			Weights w;

			find_weights (sys, i, &w);
			for (j = 0; j < w.n; j++)
			{
				const gdouble *r = sys->r + w.at + w.wide * j;
				gdouble       *to = sys->x + w.at + w.wide * j;
				gdouble        arm[3], t[3];

				if (pass == 0)
				{
					mass += w.mass[j];
					for (k = 0; k < 3; k++)
					{
						left[k] += r[k];
						middle[k] += w.mass[j] * w.x[3 * j + k];
					}
					continue;
				}
				for (k = 0; k < 3; k++)
					arm[k] = w.x[3 * j + k] - middle[k];
				if (pass == 1)
				{
					soft_cross (arm, r, t);
					for (k = 0; k < 3; k++)
					{
						spin[k] += t[k] + (w.wide == 6u ? r[3 + k] : 0.0);
						for (c = 0; c < 3; c++)
							turns[3 * k + c] += w.mass[j] * ((k == c ? soft_dot (arm, arm) : 0.0) - arm[k] * arm[c]) + (w.inertia != NULL ? w.inertia[3 * k + c] : 0.0);
					}
					continue;
				}
				soft_cross (spin, arm, t);
				for (k = 0; k < 3; k++)
				{
					to[k] += left[k] + t[k];
					if (w.wide == 6u)
						to[3 + k] += spin[k];
				}
			}
		}
		if (pass == 0)
			for (k = 0; k < 3; k++)
			{
				left[k] *= step->b * step->b / mass;
				middle[k] /= mass;
			}
		else if (pass == 1)
		{
			if (_lrg_soft_factor (turns, l, 3))
				_lrg_soft_solve (l, 3, spin, 1);
			else
				spin[0] = spin[1] = spin[2] = 0.0;
			for (k = 0; k < 3; k++)
				spin[k] *= step->b * step->b;
		}
	}
}

/* J of a touch as it is now: a spring where one is inside the other; friction as large as at the
 * look */
static gdouble
find_touch_potential (SoftTouch *touch)
{
	gdouble a[3], b[3], along[3], gap = touch->ease - touch->thick, size, most, all = 0.0;
	guint   k;

	find_normal (touch);
	find_place (&touch->a, a);
	find_place (&touch->b, b);
	for (k = 0; k < 3; k++)
		gap += touch->now[k] * (a[k] - b[k]);
	if (gap < 0.0 || (touch->on && touch->stays))
		all = 0.5 * touch->firm * gap * gap;
	if (!touch->on)
		return all;
	find_slip (touch, touch->arms, along);
	size = soft_length (along);
	most = (touch->slides ? touch->slide : touch->hold) * MAX (-touch->firm * touch->gap, 0.0);
	if (touch->firm * size > most)
		most = touch->slide * MAX (-touch->firm * touch->gap, 0.0);
	return all + (touch->firm * size > most ? most * size - 0.5 * most * most / touch->firm : 0.5 * touch->firm * size * size);
}

static gdouble
find_potential (const System   *sys,
                const Unit     *unit,
                const SoftStep *step)
{
	const SoftStrand *strand = unit->strand;
	gdouble           all = _lrg_soft_strand_potential (unit->rods, strand, step);
	guint             i;

	for (i = 0; strand->touches != NULL && i < strand->touches->len; i++)
		all += find_touch_potential (&g_array_index (strand->touches, SoftTouch, i));
	/* those that are found for two at once */
	for (i = 0; sys->cross && i < sys->island->touches->len; i++)
	{
		SoftTouch *touch = g_array_index (sys->island->touches, SoftTouch *, i);

		if ((touch->b.kind == SOFT_SIDE_STRAND && touch->b.on.strand.strand == strand) ||
		    (touch->b.kind != SOFT_SIDE_BODY && touch->a.kind == SOFT_SIDE_STRAND && touch->a.on.strand.strand == strand))
			all += find_touch_potential (touch);
	}
	return all;
}

/* A long step of a thin strand may overshoot: it is taken shorter until it gains what it
 * promised.  What holds it has gone where it goes by then: it counts from where that has taken
 * it. */
static gdouble
move_strand (System         *sys,
             Unit           *unit,
             const SoftStep *step)
{
	LrgSoftRods      *rods = unit->rods;
	SoftStrand       *strand = unit->strand;
	const guint       first = strand->first, n = 6 * strand->n;
	gdouble          *way = sys->x + strand->at;
	const gdouble    *g = sys->g + strand->at;
	g_autofree gdouble *kept = NULL;
	gdouble           was, promised = 0.0, turn = 0.0, by = 0.0, share;
	gboolean          leans = FALSE;
	guint             i, tries;

	for (i = 0; i < n; i++)
		promised += g[i] * way[i];
	for (i = 0; i < strand->n; i++)
		turn = MAX (turn, MAX (soft_length (way + 6 * i + 3), soft_length (way + 6 * i) / rods->length[first + (i + 1u < strand->n ? i : i - 1u)]));
	{
		gdouble moving = 0.0, weight = 0.0;
		guint   k;

		for (i = first; i < first + strand->n; i++)
		{
			weight += rods->mass[i] * rods->length[i + 1u < first + strand->n ? i : i - 1u];
			for (k = 0; k < 3; k++)
				moving += 0.5 * rods->mass[i] * pow ((rods->x[3 * i + k] - rods->xs[3 * i + k]) / step->b, 2.0);
		}
		/* what is left after it is less by about as much as this look was short */
		if (-promised * MIN (turn / SOFT_WILD, 1.0) > LOOSE * moving + 1e-6 * weight * soft_length (step->gravity))
			sys->loose = TRUE;
	}
	for (i = 0; strand->touches != NULL && i < strand->touches->len && !leans; i++)
		leans = g_array_index (strand->touches, SoftTouch, i).on;
	if (turn < SOFT_WILD && !strand->folds && !(sys->guarded && leans))
	{
		by = _lrg_soft_strand_move (rods, strand, way, step);
		_lrg_soft_strand_follow (rods, strand, step);
		return by;
	}
	if (sys->island->guests->len > 0)
	{
		g_autofree gdouble *none = g_new0 (gdouble, n);

		(void) _lrg_soft_strand_move (rods, strand, none, step);
		_lrg_soft_strand_follow (rods, strand, step);
		promised = 0.0;
	}
	was = find_potential (sys, unit, step);
	kept = g_new (gdouble, 7 * strand->n);
	memcpy (kept, rods->x + 3 * first, 3 * strand->n * sizeof *kept);
	memcpy (kept + 3 * strand->n, rods->q + 4 * first, 4 * strand->n * sizeof *kept);
	share = turn > 1.0 ? 1.0 / turn : 1.0;
	for (i = 0; i < n; i++)
		way[i] *= share;
	for (tries = 0;; tries++)
	{
		by = _lrg_soft_strand_move (rods, strand, way, step);
		_lrg_soft_strand_follow (rods, strand, step);
		if (tries >= 8u || find_potential (sys, unit, step) <= was + 1e-4 * share * promised + 1e-13 * fabs (was))
			break;
		memcpy (rods->x + 3 * first, kept, 3 * strand->n * sizeof *kept);
		memcpy (rods->q + 4 * first, kept + 3 * strand->n, 4 * strand->n * sizeof *kept);
		share *= 0.5;
		for (i = 0; i < n; i++)
			way[i] *= 0.5;
	}
	return by;
}

static gdouble
move_all (System         *sys,
          const SoftStep *step)
{
	gdouble largest = 0.0;
	guint   i, k;

	for (i = 0; i < sys->island->guests->len; i++)
	{
		SoftGuest *guest = g_array_index (sys->island->guests, SoftGuest *, i);

		for (k = 0; k < 3; k++)
			guest->x[k] += sys->x[guest->at + k];
		soft_quat_turn (guest->q, sys->x + guest->at + 3);
	}
	for (i = 0; i < sys->island->grains->len; i++)
	{
		SoftGrain *grain = g_array_index (sys->island->grains, SoftGrain *, i);

		for (k = 0; k < 3; k++)
			grain->x[k] += sys->x[grain->at + k];
	}
	for (i = 0; i < sys->island->units->len; i++)
	{
		Unit   *unit = &sys->units[g_array_index (sys->island->units, guint, i)];
		gdouble by;

		if (unit->strand != NULL)
			by = move_strand (sys, unit, step);
		else
			by = _lrg_soft_body_move (unit->body, sys->x + unit->body->at);
		largest = MAX (largest, by);
	}
	return largest;
}

/* a substep; FALSE when it could not be done */
static gboolean
do_substep (System         *sys,
            const SoftStep *step,
            const Run      *run,
            guint           looks)
{
	Island *island = sys->island;
	guint   i, k, look;

	for (i = 0; i < island->touches->len; i++)
	{
		SoftTouch *touch = g_array_index (island->touches, SoftTouch *, i);

		start_touch (touch, step);
	}
	for (i = 0; i < island->guests->len; i++)
		predict_guest (g_array_index (island->guests, SoftGuest *, i), step, run->dt);
	for (i = 0; i < island->still->len; i++)
		predict_guest (g_ptr_array_index (island->still, i), step, run->dt);
	for (i = 0; i < island->units->len; i++)
	{
		Unit *unit = &sys->units[g_array_index (island->units, guint, i)];

		if (unit->strand != NULL)
			_lrg_soft_strand_predict (unit->rods, unit->strand, step);
		else
			_lrg_soft_body_predict (unit->body, step);
	}
	for (i = 0; i < island->grains->len; i++)
	{
		SoftGrain *grain = g_array_index (island->grains, SoftGrain *, i);

		for (k = 0; k < 3; k++)
		{
			grain->xs[k] = step->first ? grain->x[k] : grain->x[k] + (grain->x[k] - grain->x1[k]) / 3.0;
			grain->vh[k] = step->first ? grain->v[k] : grain->v[k] + (grain->v[k] - grain->v1[k]) / 3.0;
			grain->x1[k] = grain->x[k];
			grain->v1[k] = grain->v[k];
			grain->x[k] = grain->xs[k] + step->b * (grain->vh[k] + step->b * grain->weight[k]);
		}
	}
	{
		const gdouble each = island->spare / MAX (island->n_deep, 1u);
		gdouble       spent = 0.0;

		island->n_deep = 0;
		for (i = 0; i < island->touches->len; i++)
		{
			SoftTouch *touch = g_array_index (island->touches, SoftTouch *, i);

			let_in (touch, step, each, &spent);
			island->n_deep += touch->ease > 0.0;
		}
		island->spare = 0.0;
	}
	/* small beside what gravity asks for, at least */
	sys->aim = 0.0;
	for (i = 0; i < island->units->len; i++)
	{
		const Unit *unit = &sys->units[g_array_index (island->units, guint, i)];
		const guint n = unit->strand != NULL ? unit->strand->n : unit->body->n;

		for (k = 0; k < n; k++)
			sys->aim += (unit->strand != NULL ? unit->rods->mass[unit->strand->first + k] : unit->body->mass[k]) * step->b * step->b * 96.0;
	}
	for (i = 0; i < island->guests->len; i++)
		sys->aim += g_array_index (island->guests, SoftGuest *, i)->mass * step->b * step->b * 96.0;
	for (look = 0; look < looks; look++)
	{
		gdouble by;

		memset (sys->g, 0, sys->n * sizeof *sys->g);
		sys->direct = sys->dense;
		for (i = 0; i < island->guests->len; i++)
			assemble_guest (g_array_index (island->guests, SoftGuest *, i), step);
		for (i = 0; i < island->grains->len; i++)
		{
			SoftGrain *grain = g_array_index (island->grains, SoftGrain *, i);

			memset (grain->block, 0, sizeof grain->block);
			for (k = 0; k < 3; k++)
			{
				grain->block[4 * k] = grain->mass / (step->b * step->b);
				sys->g[grain->at + k] = grain->mass * ((grain->x[k] - grain->xs[k] - step->b * grain->vh[k]) / (step->b * step->b) - grain->weight[k]);
			}
			sys->direct = FALSE;
		}
		for (i = 0; i < island->units->len; i++)
		{
			Unit *unit = &sys->units[g_array_index (island->units, guint, i)];

			if (unit->strand != NULL)
				_lrg_soft_strand_assemble (unit->rods, unit->strand, step);
			else
			{
				_lrg_soft_body_assemble (unit->body, step);
				memcpy (sys->g + unit->body->at, unit->body->g, 3 * unit->body->n * sizeof *sys->g);
				sys->direct = FALSE;
			}
		}
		for (i = 0; i < island->touches->len; i++)
		{
			SoftTouch *touch = g_array_index (island->touches, SoftTouch *, i);

			look_at_touch (touch, step, sys->g);
			if (touch->on && !touch->lone && !(touch->a.kind == SOFT_SIDE_STRAND && touch->b.kind == SOFT_SIDE_BODY))
				sys->direct = FALSE;
		}
		for (i = 0; i < island->units->len; i++)
		{
			Unit *unit = &sys->units[g_array_index (island->units, guint, i)];

			if (unit->strand == NULL)
				continue;
			_lrg_soft_strand_load (unit->rods, unit->strand);
			for (k = 0; k < 6 * unit->strand->n; k++)
				if ((_lrg_soft_strand_free (unit->strand, k / 6u) & (k % 6u < 3 ? 1u : 2u)) != 0)
					sys->g[unit->strand->at + k] += unit->rods->g[6 * unit->strand->first + k];
		}
		for (i = 0; i < island->guests->len; i++)
		{
			const SoftGuest *guest = g_array_index (island->guests, SoftGuest *, i);

			for (k = 0; k < 6; k++)
				sys->g[guest->at + k] += guest->g[k];
		}
		sum_up (sys);
		if (!factor (sys))
			return FALSE;
		solve (sys, run->world->rounds, step->b);
		for (i = 0; i < island->touches->len; i++)
		{
			SoftTouch *touch = g_array_index (island->touches, SoftTouch *, i);
			gdouble    a[3], b[3];

			if (!touch->on)
			{
				touch->stays = FALSE;
				continue;
			}
			find_way (&touch->a, touch->arms[0], sys->x, a);
			find_way (&touch->b, touch->arms[1], sys->x, b);
			touch->stays = !sys->guarded && touch->gap + soft_dot (touch->now, a) - soft_dot (touch->now, b) < 0.0;
		}
		keep_momentum (sys, step);
		sys->loose = FALSE;
		by = move_all (sys, step);
		/* no sooner: what is left goes with the square of how far it went, and a tenth of that
		 * on each side keeps a hair swinging for ever (measured, with 2e-3) */
		if (look + 1u < looks && by < 1e-5)
			break;
		/* A strand that is left half way gets faster by what is missing.  Hair that is
		 * whipped about takes some ten looks, one that sways two or three. */
		if (look + 1u == looks && looks < (sys->guarded ? MOST_ALONE : MOST_LOOKS) && sys->loose)
		{
			looks++;
			continue;
		}
		/* who touches whom has to be right, or things would stick together and be thrown
		 * aside.  Strands and bodies are hardest on each other, and there a few more looks are
		 * cheap, for all is solved at once. */
		if (look + 1u == looks && looks < (sys->direct ? MOST_LOOKS : MOST_ROUGH) && looks > 1u)
		{
			for (i = 0; i < island->touches->len && is_settled (g_array_index (island->touches, SoftTouch *, i), sys->direct); i++)
				;
			/* and what is turned by a solution is stretched by the square of that, which is a
			 * lot to something hard */
			if (i < island->touches->len || by > sys->fine)
				looks++;
		}
	}
	return TRUE;
}

/* Joints and other bodies pull at it: how its speed changes is not the soft bodies' doing alone. */
static gboolean
is_pulled (const SoftGuest *guest)
{
	return soft_length (guest->last) > PULLED || soft_length (guest->last_w) > PULLED / 0.1;
}

static inline gboolean
stands (const LrgSoftBody *body)
{
	return body->leans && !body->aloft && body->back > 0.0;
}

/* What the step took from the swing of soft bodies that stand on something and of what lies on
 * them, and no material did: all their speeds grow alike by it, see pay_back () of
 * lrg-soft-cage.c.  There is no more than there was, and the floor takes the momentum. */
static void
pay_back_all (System *sys)
{
	Island  *island = sys->island;
	gdouble  lost = 0.0, swings = 0.0, share = 1.0, mass = 0.0, common = 0.0, more;
	guint    i, k, s;

	for (i = 0; i < island->guests->len; i++)
		g_array_index (island->guests, SoftGuest *, i)->lies = FALSE;
	for (i = 0; i < island->touches->len; i++)
	{
		const SoftTouch *touch = g_array_index (island->touches, SoftTouch *, i);

		for (s = 0; s < 2 && touch->on && !touch->joint; s++)
		{
			const SoftSide *side = s == 0 ? &touch->a : &touch->b, *other = s == 0 ? &touch->b : &touch->a;

			if (side->kind == SOFT_SIDE_BODY && side->on.body.guest->moves && other->kind == SOFT_SIDE_CELL && stands (other->on.cell.body))
				side->on.body.guest->lies = TRUE;
		}
	}
	for (i = 0; i < island->units->len; i++)
	{
		const LrgSoftBody *body = sys->units[g_array_index (island->units, guint, i)].body;

		/* rods have their own steps */
		if (body == NULL)
		{
			island->spare = 0.0;
			return;
		}
		for (k = 0; k < body->n; k++)
		{
			swings += 0.5 * body->mass[k] * soft_dot (body->v + 3 * k, body->v + 3 * k);
			mass += body->mass[k];
		}
		if (!stands (body))
			continue;
		share = MIN (share, body->refund);
		lost += body->owed;
	}
	for (i = 0; i < island->guests->len; i++)
	{
		const SoftGuest *guest = g_array_index (island->guests, SoftGuest *, i);
		gdouble          by[3], own;

		if (is_pulled (guest))
			continue;
		for (k = 0; k < 3; k++)
			by[k] = guest->v[k] - guest->v1[k];
		own = 0.5 * guest->mass * soft_dot (by, by);
		swings += 0.5 * guest->mass * soft_dot (guest->v, guest->v);
		mass += guest->mass;
		if (guest->lies)
			lost += share * own;
		island->spare += (guest->lies ? 1.0 - share : 1.0) * own;
	}
	/* What comes to rest is to come to rest: given back, its last trembling fed itself. */
	if (swings < 0.5 * mass * SOFT_SWINGS * SOFT_SWINGS)
	{
		island->spare = 0.0;
		return;
	}
	/* Only those that lost it get it: a pillow that flew off a bed got faster by what that lost. */
	for (i = 0, swings = 0.0; i < island->units->len; i++)
	{
		const LrgSoftBody *body = sys->units[g_array_index (island->units, guint, i)].body;
		gdouble            mean[3] = { 0.0, 0.0, 0.0 }, all = 0.0;

		for (k = 0; stands (body) && k < body->n; k++)
		{
			swings += 0.5 * body->mass[k] * soft_dot (body->v + 3 * k, body->v + 3 * k);
			all += body->mass[k];
			for (s = 0; s < 3; s++)
				mean[s] += body->mass[k] * body->v[3 * k + s];
		}
		/* a cushion counts by what swings on it: a light pillow that hops about by itself has all of
		 * it in its mean, and hopped for good */
		common += all > 0.0 && body->stuffed == NULL ? 0.5 * soft_dot (mean, mean) / all : 0.0;
	}
	for (i = 0; i < island->guests->len; i++)
	{
		const SoftGuest *guest = g_array_index (island->guests, SoftGuest *, i);
		gdouble          turn[3];

		if (!guest->lies || is_pulled (guest))
			continue;
		soft_matrix_apply (guest->inertia, guest->w, turn);
		swings += 0.5 * guest->mass * soft_dot (guest->v, guest->v) + 0.5 * soft_dot (turn, guest->w);
		common += 0.5 * guest->mass * soft_dot (guest->v, guest->v);
	}
	if (!(lost > 0.0) || !(swings > 0.0))
		return;
	/* A load that swings goes one way with what bears it, and even a block that stretches from its foot
	 * has three quarters of it in its mean.  Where one corner goes up and another down it is a flutter:
	 * a pillow went on with one for good, for each step gave back what stills it. */
	lost *= MIN (COMMON * common / swings, 1.0);
	more = MIN (sqrt (1.0 + lost / swings) - 1.0, SOFT_MOST_BACK);
	for (i = 0; i < island->units->len; i++)
	{
		LrgSoftBody *body = sys->units[g_array_index (island->units, guint, i)].body;

		for (k = 0; stands (body) && k < 3 * body->n; k++)
			body->v[k] *= 1.0 + more;
	}
	for (i = 0; i < island->guests->len; i++)
	{
		SoftGuest *guest = g_array_index (island->guests, SoftGuest *, i);

		for (k = 0; k < 3 && guest->lies && !is_pulled (guest); k++)
		{
			guest->v[k] *= 1.0 + more;
			guest->w[k] *= 1.0 + more;
		}
	}
}

static void
finish_substep (System         *sys,
                const SoftStep *step)
{
	Island *island = sys->island;
	guint   i, k;

	for (i = 0; i < island->guests->len; i++)
	{
		SoftGuest *guest = g_array_index (island->guests, SoftGuest *, i);
		gdouble    turn[3];

		soft_quat_between (guest->q, guest->qs, turn);
		for (k = 0; k < 3; k++)
		{
			guest->v[k] = (guest->x[k] - guest->xs[k]) / step->b;
			guest->w[k] = turn[k] / step->b;
			if (!isfinite (guest->v[k]) || !isfinite (guest->w[k]))
				island->broke = TRUE;
		}
		guest->gone_on = TRUE;
	}
	for (i = 0; i < island->grains->len; i++)
	{
		SoftGrain *grain = g_array_index (island->grains, SoftGrain *, i);

		for (k = 0; k < 3; k++)
			grain->v[k] = (grain->x[k] - grain->xs[k]) / step->b;
	}
	for (i = 0; i < island->units->len; i++)
	{
		Unit *unit = &sys->units[g_array_index (island->units, guint, i)];

		if (unit->strand != NULL)
		{
			unit->strand->ridden = 0.0;
			unit->strand->leans = FALSE;
		}
		else
		{
			unit->body->ridden = 0.0;
			unit->body->leans = FALSE;
			unit->body->aloft = TRUE;
			for (k = 0; k < unit->body->n && unit->body->aloft; k++)
				unit->body->aloft = unit->body->held[k] == SOFT_NO_FRAME;
		}
	}
	for (i = 0; i < island->touches->len; i++)
	{
		SoftTouch *touch = g_array_index (island->touches, SoftTouch *, i);
		SoftSide  *sides[2] = { &touch->a, &touch->b };
		guint      s;

		finish_touch (touch);
		if (touch->rubbed > 0.0 || touch->torn > 0.0)
			_lrg_soft_heat_rub (touch, touch->rubbed, touch->torn);
		touch->worked = 0.0;
		if (!touch->joint && touch->b.kind == SOFT_SIDE_BODY)
			touch->b.on.body.guest->worked[2] += touch->unpaid;
		if (!touch->joint && touch->a.kind == SOFT_SIDE_BODY)
			touch->a.on.body.guest->worked[2] += touch->unpaid;
		for (s = 0; s < 2 && touch->on; s++)
			if (sides[s]->kind == SOFT_SIDE_BODY && moves (sides[s]))
			{
				SoftGuest *guest = sides[s]->on.body.guest;
				gdouble    arm[3], turned[3], by = 0.0;

				find_arm (touch, sides[s], arm);
				soft_cross (guest->w, arm, turned);
				for (k = 0; k < 3; k++)
					by += (s == 0 ? 1.0 : -1.0) * touch->force[k] * (guest->v[k] + turned[k]) * step->h;
				touch->worked += by;
				guest->worked[touch->joint ? 1 : 0] += by;
			}
		if (!touch->on || touch->joint)
			continue;
		for (s = 0; s < 2; s++)
		{
			const SoftSide *other = sides[1u - s];
			gdouble         add = 0.0;

			if (other->kind == SOFT_SIDE_BODY && other->on.body.guest->moves)
				/* shared by all places where they touch: the largest would do as well */
				add = other->on.body.guest->mass * soft_dot (other->on.body.guest->v, other->on.body.guest->v);
			if (sides[s]->kind == SOFT_SIDE_CELL)
			{
				sides[s]->on.cell.body->ridden = MAX (sides[s]->on.cell.body->ridden, add);
				sides[s]->on.cell.body->leans = TRUE;
				/* a floor takes what momentum there is */
				sides[s]->on.cell.body->aloft = sides[s]->on.cell.body->aloft && moves (other);
				sides[s]->on.cell.body->borne += soft_length (touch->force) * step->h;
				island->spare += (sides[1u - s]->kind == SOFT_SIDE_CELL ? 0.5 : 1.0) * touch->rubbed * FRICTION_PAYS;
				sides[s]->on.cell.body->rubbed += touch->rubbed;
			}
			else if (sides[s]->kind == SOFT_SIDE_STRAND)
			{
				sides[s]->on.strand.strand->ridden = MAX (sides[s]->on.strand.strand->ridden, add);
				sides[s]->on.strand.strand->leans = TRUE;
			}
			if (sides[s]->kind == SOFT_SIDE_BODY)
				for (k = 0; k < 3; k++)
					sides[s]->on.body.guest->push[k] += (s == 0 ? 1.0 : -1.0) * touch->force[k];
		}
	}
	for (i = 0; i < island->units->len; i++)
	{
		Unit *unit = &sys->units[g_array_index (island->units, guint, i)];

		if (unit->body != NULL && (unit->body->ways != NULL || unit->body->tries != NULL))
			_lrg_soft_body_go_in (unit->body);

		if (unit->strand != NULL ? !_lrg_soft_strand_finish (unit->rods, unit->strand, step) : !_lrg_soft_body_finish (unit->body, step))
			island->broke = TRUE;
		else if (unit->body != NULL)
			island->spare += unit->body->eaten;
	}
	if (step->first && !island->broke)
		pay_back_all (sys);
}

static void
find_velocity (const SoftSide *side,
               gdouble        *out)
{
	guint c, k;

	out[0] = out[1] = out[2] = 0.0;
	if (side->kind == SOFT_SIDE_CELL)
	{
		const LrgSoftBody *body = side->on.cell.body;
		const gfloat      *w = side->on.cell.shares != NULL ? side->on.cell.shares : side->on.cell.own;

		for (c = 0; c < 8; c++)
			for (k = 0; k < 3; k++)
				out[k] += w[c] * body->v[3 * body->cells[8 * side->on.cell.cell + c] + k];
	}
	else if (side->kind == SOFT_SIDE_BODY)
	{
		gdouble from[3];

		soft_quat_apply (side->on.body.guest->q, side->on.body.at, from);
		soft_cross (side->on.body.guest->w, from, out);
		for (k = 0; k < 3; k++)
			out[k] += side->on.body.guest->v[k];
	}
	else if (side->kind == SOFT_SIDE_STRAND)
		memcpy (out, side->on.strand.rods->v + 3 * side->on.strand.node, 3 * sizeof *out);
}

/* (rad/s)^2 of a body, by how fine its swing has to be cut.  A ball that strikes the floor is there
 * for less than a frame, and swings with a third of its lowest note.  One substep takes at most
 * 1.2 radians of that note, and where little is lost no more than makes the loss of the steps, half
 * of what they turn, about that of the material. */
static gdouble
find_note (const LrgSoftBody *body)
{
	const gdouble cut = CLAMP (6.0 * body->numbers.damping, 0.5, 1.2);

	return body->lowest * body->lowest / (cut * cut);
}

/* Whether a soft body is about to throw itself about by what is stored in it. */
static gboolean
is_springing (LrgSoftBody *body)
{
	const SoftKind *kind = _lrg_soft_thing_look (LRG_SOFT_THING (body))->kind;
	gdouble         mean[3] = { 0.0, 0.0, 0.0 }, mass = 0.0, own = 0.0, moving, strained;
	guint           i, k;

	kind->get_energy (LRG_SOFT_THING (body), &moving, &strained);
	for (i = 0; i < body->n; i++)
	{
		mass += body->mass[i];
		for (k = 0; k < 3; k++)
			mean[k] += body->mass[i] * body->v[3 * i + k];
	}
	if (strained < 0.5 * mass * HIT_SPEED * HIT_SPEED)
		return FALSE;
	own = moving - 0.5 * soft_dot (mean, mean) / mass;
	return body->let_go || own > 0.5 * mass * HIT_SPEED * HIT_SPEED;
}

static gdouble find_speed (const gdouble *v, guint n);

static guint
count_substeps (Island     *island,
                const Unit *units,
                guint       usual,
                gdouble     dt)
{
	gdouble fastest = 0.0;
	guint   i, s, k;

	for (i = 0; i < island->touches->len; i++)
	{
		SoftTouch *touch = g_array_index (island->touches, SoftTouch *, i);
		SoftSide  *sides[2] = { &touch->a, &touch->b };
		gdouble    a[3], b[3], v[2][3], gap = -touch->thick, speed = 0.0;

		if (touch->a.kind != SOFT_SIDE_CELL && touch->b.kind != SOFT_SIDE_CELL)
			continue;
		find_normal (touch);
		find_place (&touch->a, a);
		find_place (&touch->b, b);
		find_velocity (&touch->a, v[0]);
		find_velocity (&touch->b, v[1]);
		for (k = 0; k < 3; k++)
		{
			gap += touch->now[k] * (a[k] - b[k]);
			speed += touch->now[k] * (v[0][k] - v[1][k]);
		}
		if (fabs (speed) < HIT_SPEED || (gap > 0.0 && (speed > 0.0 || gap > -1.2 * speed * dt)))
			continue;
		for (s = 0; s < 2; s++)
			if (sides[s]->kind == SOFT_SIDE_CELL)
			{
				const LrgSoftBody *body = sides[s]->on.cell.body;
				const SoftSide    *other = sides[1u - s];
				gdouble            pace = find_note (body), mass = 0.0;

				for (k = 0; k < body->n; k++)
					mass += body->mass[k];
				if (other->kind == SOFT_SIDE_BODY && other->on.body.guest->moves && other->on.body.guest->mass > mass)
					pace *= mass / other->on.body.guest->mass;
				fastest = MAX (fastest, pace);
				/* nor may it go through much of a cube at once: what is bent there swings as fast */
				fastest = MAX (fastest, pow (speed / (OF_A_CUBE * body->size), 2.0));
			}
	}
	/* and what was pressed and is let go does as much by itself */
	for (i = 0; i < island->units->len; i++)
	{
		LrgSoftBody *body = units[g_array_index (island->units, guint, i)].body;

		if (body != NULL && find_note (body) > fastest && is_springing (body))
			fastest = find_note (body);
		/* While it swings on what it touches a step takes w h of a swing's energy, as a loss factor would
		 * (somewhat less by what is taken off again).  Two times that of the material is what it may. */
		if (body != NULL && island->touches->len > 0 && find_speed (body->v, body->n) > HIT_SPEED)
			fastest = MAX (fastest, body->pace / pow (2.0 * MAX (body->numbers.damping, 0.03), 2.0));
	}
	return CLAMP ((guint) ceil (dt * sqrt (fastest)), usual, MAX (usual, MOST_IN_HIT));
}

/* Whether anything touches, or may in a step of @h s; what is only near goes on as it flew. */
static gboolean
will_meet (const Island *island,
           gdouble       h)
{
	guint i, k;

	for (i = 0; i < island->touches->len; i++)
	{
		SoftTouch *touch = g_array_index (island->touches, SoftTouch *, i);
		gdouble    a[3], b[3], v[2][3], gap = -touch->thick, speed = 0.0;

		if (touch->joint)
			continue;
		if (touch->on || touch->held > 0.0)
			return TRUE;
		find_normal (touch);
		find_place (&touch->a, a);
		find_place (&touch->b, b);
		find_velocity (&touch->a, v[0]);
		find_velocity (&touch->b, v[1]);
		for (k = 0; k < 3; k++)
		{
			gap += touch->now[k] * (a[k] - b[k]);
			speed += touch->now[k] * (v[0][k] - v[1][k]);
		}
		if (gap + 2.0 * h * MIN (speed, 0.0) < 100.0 * h * h + 1e-5)
			return TRUE;
	}
	return FALSE;
}

/* How long an island may take: by how much there is in it, and how fast that is, for a blow is cut into
 * more substeps.  Only for who works on what, never for the result. */
static gdouble
guess_work (const Island *island,
            const GArray *units)
{
	gdouble much = 1.0, fast = 0.0;
	guint   i;

	for (i = 0; i < island->units->len; i++)
	{
		const Unit *unit = &g_array_index (units, Unit, g_array_index (island->units, guint, i));

		much += unit->body != NULL ? unit->body->n_cells : 0.2 * unit->strand->n;
		fast = MAX (fast, unit->body != NULL ? find_speed (unit->body->v, unit->body->n) : 0.0);
	}
	for (i = 0; i < island->guests->len; i++)
		fast = MAX (fast, soft_length (g_array_index (island->guests, SoftGuest *, i)->v));
	return much * (1.0 + fast / HIT_SPEED);
}

static void
exchange (GPtrArray *islands,
          guint      at)
{
	gpointer first;

	if (at == 0)
		return;
	first = islands->pdata[0];
	islands->pdata[0] = islands->pdata[at];
	islands->pdata[at] = first;
}

/* The heaviest one first: the thread of the level, which waits for all of them, begins with that.  Says
 * which was exchanged with the first. */
static guint
put_heavy_first (GPtrArray    *islands,
                 const GArray *units)
{
	gdouble heaviest = 0.0;
	guint   i, at = 0;

	for (i = 0; islands->len > 1u && i < islands->len; i++)
	{
		const gdouble work = guess_work (g_ptr_array_index (islands, i), units);

		if (work > heaviest)
		{
			heaviest = work;
			at = i;
		}
	}
	exchange (islands, at);
	return at;
}

static void
run_island (gpointer data,
            guint    index)
{
	Run          *run = data;
	Island       *island = g_ptr_array_index (run->islands, index);
	LrgSoftWorld *self = run->world;
	SoftStep      step = self->laws;
	System        sys = { 0 };
	guint         n = MAX ((guint) ceil (island->detail * self->substeps - 1e-9), 1u);
	const guint   looks = island->detail > 0.5 ? 2u : 1u;
	gboolean      again = FALSE, one = FALSE, lately = FALSE, meets;
	gboolean      fresh = FALSE;
	guint         i, s;

	/* What sags under its own weight and loses little in a swing goes on for twice as long as its
	 * material says in steps of a 240th (measured: 0.022 for jelly's 0.05; 0.044 in half of that, 0.049 in
	 * a quarter).  Why is not known; a block of 20 kPa has nothing of it.  Where nobody sees it swing any
	 * more that may be. */
	for (i = 0; i < island->units->len && island->detail > 0.5 && self->substeps < 8u; i++)
	{
		const LrgSoftBody *body = g_array_index (run->units, Unit, g_array_index (island->units, guint, i)).body;

		if (body != NULL && body->stuffed == NULL && body->shell <= 0.0 && body->numbers.damping < 0.15 &&
		    body->numbers.density * soft_length (self->gravity) * (body->high[1] - body->low[1]) > SAGS * body->numbers.stiffness &&
		    find_speed (body->v, body->n) > NEARLY_STILL)
			n = MAX (n, 8u);
	}
	/* however far away: a stiff cage is no longer safe when sound goes through more than
	 * MOST_CELLS_A_STEP of its cubes in one of them (measured: 14 throw it about) */
	for (i = 0; i < island->units->len; i++)
	{
		const LrgSoftBody *body = g_array_index (run->units, Unit, g_array_index (island->units, guint, i)).body;

		if (body != NULL)
			n = MAX (n, (guint) MIN (ceil (run->dt * sqrt (body->numbers.stiffness / body->numbers.density) / (MOST_CELLS_A_STEP * body->size)), 16.0));
	}
	if (island->detail > 0.5)
		n = count_substeps (island, (const Unit *) (gpointer) run->units->data, n, run->dt);
	sys.island = island;
	sys.units = (Unit *) run->units->data;
	for (i = 0; i < island->units->len; i++)
	{
		Unit *unit = &sys.units[g_array_index (island->units, guint, i)];

		if (unit->strand != NULL)
		{
			unit->strand->at = sys.n;
			sys.n += 6 * unit->strand->n;
			fresh = fresh || unit->strand->fresh;
		}
		else
		{
			unit->body->at = sys.n;
			unit->body->borne = unit->body->rubbed = 0.0;
			sys.n += 3 * unit->body->n;
			fresh = fresh || unit->body->fresh;
		}
	}
	for (i = 0; i < island->grains->len; i++, sys.n += 3)
		g_array_index (island->grains, SoftGrain *, i)->at = sys.n;
	sys.bodies = sys.n;
	for (i = 0; i < island->guests->len; i++, sys.n += 6)
	{
		SoftGuest *guest = g_array_index (island->guests, SoftGuest *, i);

		guest->at = sys.n;
		fresh = fresh || !guest->gone_on;
	}
	sys.floats = island->still->len == 0 && island->grains->len == 0;
	for (i = 0; sys.floats && i < island->units->len; i++)
	{
		const Unit *unit = &sys.units[g_array_index (island->units, guint, i)];

		for (s = 0; unit->body != NULL && s < unit->body->n; s++)
			sys.floats = sys.floats && unit->body->held[s] == SOFT_NO_FRAME;
		for (s = 0; unit->strand != NULL && s < 2; s++)
			sys.floats = sys.floats && unit->strand->hold[s].how == LRG_SOFT_HOLD_FREE;
	}
	sys.dense = island->guests->len <= MOST_DENSE;
	sys.guarded = island->guests->len == 0 && island->grains->len == 0 && island->units->len == 1u && sys.units[g_array_index (island->units, guint, 0)].strand != NULL;
	for (i = 0; i < island->touches->len; i++)
		sys.cross = sys.cross || g_array_index (island->touches, SoftTouch *, i)->b.kind != SOFT_SIDE_BODY;
	for (i = 0; sys.guarded && i < island->touches->len; i++)
		sys.guarded = g_array_index (island->touches, SoftTouch *, i)->a.kind == SOFT_SIDE_STRAND && g_array_index (island->touches, SoftTouch *, i)->b.kind == SOFT_SIDE_BODY;
	sys.enough = ENOUGH;
	for (i = 0; i < island->units->len; i++)
	{
		const LrgSoftBody *body = sys.units[g_array_index (island->units, guint, i)].body;

		if (body != NULL && body->stuffed != NULL && body->stuffed->n_links > 0)
			sys.enough = MIN (sys.enough, ENOUGH_CALM);
		/* and what something stuck in, just before it lies still: its cut cubes trembled the same way */
		else if (body != NULL && body->ways != NULL && find_speed (body->v, body->n) < NEARLY_STILL)
			sys.enough = MIN (sys.enough, ENOUGH_STILL);
	}
	for (i = 0; i < island->units->len; i++)
	{
		const Unit *unit = &sys.units[g_array_index (island->units, guint, i)];

		if ((unit->strand != NULL ? find_speed (unit->rods->v + 3 * unit->strand->first, unit->strand->n) : find_speed (unit->body->v, unit->body->n)) > CALM)
			sys.enough = ENOUGH;
	}
	for (i = 0; i < island->guests->len; i++)
		if (soft_length (g_array_index (island->guests, SoftGuest *, i)->start_v) > CALM)
			sys.enough = ENOUGH;
	sys.fine = G_MAXDOUBLE;
	for (i = 0; i < island->units->len; i++)
	{
		const LrgSoftBody *body = sys.units[g_array_index (island->units, guint, i)].body;

		if (body != NULL)
			sys.fine = MIN (sys.fine, sqrt (FINE_SPEED / sqrt (body->numbers.stiffness / body->numbers.density)));
	}
	sys.schur = g_new (gdouble, MAX (36 * island->guests->len * (sys.dense ? island->guests->len : 1u), 1u));
	sys.by_strand = g_array_new (FALSE, FALSE, sizeof (SoftTouch *));
	for (i = 0; i < island->touches->len; i++)
	{
		SoftTouch *touch = g_array_index (island->touches, SoftTouch *, i);

		if (touch->a.kind == SOFT_SIDE_STRAND && touch->b.kind == SOFT_SIDE_BODY && touch->b.on.body.guest->moves)
			g_array_append_val (sys.by_strand, touch);
	}
	sys.hangs = g_array_new (FALSE, FALSE, sizeof (Hang));
	g_array_set_clear_func (sys.hangs, clear_hang);
	sys.g = g_new (gdouble, 6 * (gsize) sys.n);
	sys.x = sys.g + sys.n;
	sys.r = sys.x + sys.n;
	sys.z = sys.r + sys.n;
	sys.p = sys.z + sys.n;
	sys.ap = sys.p + sys.n;
	step.h = run->dt / n;
	/* by the step before and by this one only when both are as long: a push would be worth more in
	 * fewer steps.  And what is braked that hard within one step would turn round. */
	for (i = 0; i < island->units->len; i++)
	{
		const Unit   *unit = &sys.units[g_array_index (island->units, guint, i)];
		const gdouble before = unit->strand != NULL ? unit->strand->h : unit->body->h, pace = unit->strand != NULL ? unit->strand->pace : unit->body->pace;
		const gdouble loss = step.damping * (unit->strand != NULL ? unit->rods->numbers.damping : unit->body->numbers.damping);

		again = again || (before > 0.0 && fabs (step.h - before) > 1e-6 * before);
		lately = lately || (unit->strand != NULL ? unit->strand->lately : unit->body->lately);
		one = one || loss * sqrt (MAX (pace, 0.0)) * step.h > 1.0;
		/* water that stands still brakes a wire as hard */
		for (s = 0; unit->strand != NULL && s < unit->strand->n && !one; s++)
			one = unit->rods->drags[2 * (unit->strand->first + s)] * step.h > 0.5 * unit->rods->mass[unit->strand->first + s];
	}
	for (i = 0; i < island->guests->len; i++)
	{
		const SoftGuest *guest = g_array_index (island->guests, SoftGuest *, i);

		again = again || (guest->h > 0.0 && fabs (step.h - guest->h) > 1e-6 * guest->h);
	}
	/* cloth and rope come with a place and a speed alone: as if they had flown on evenly */
	for (i = 0; i < island->grains->len; i++)
		for (s = 0; s < 3; s++)
		{
			SoftGrain *grain = g_array_index (island->grains, SoftGrain *, i);

			grain->x1[s] = grain->x[s] - step.h * grain->v[s];
		}
	for (s = 0; s < n; s++)
	{
		step.at = (s + 1.0) / n;
		/* Two steps back carry a blow on after it is over: what is hard left with up to 5/4 of the speed
		 * it came with.  One step back never does (proved for one convex potential in a step), but
		 * eats more of a swing. */
		meets = will_meet (island, step.h);
		/* one more after that, or the next would carry on what was in the last */
		step.first = ((fresh || again) && s == 0) || one || meets || lately;
		lately = one || meets;
		step.known = !fresh || s > 0;
		step.back = !meets || one ? 0.0 : n >= BACK_FROM * self->substeps ? BACK_IN_HIT : BACK;
		step.b = step.first ? step.h : step.h * 2.0 / 3.0;
		if (!do_substep (&sys, &step, run, looks))
			island->broke = TRUE;
		finish_substep (&sys, &step);
	}
	for (i = 0; i < island->still->len; i++)
		for (s = 0; s < 3; s++)
			((SoftGuest *) g_ptr_array_index (island->still, i))->push[s] *= (gdouble) MAX (island->solves, 1u) / n;
	for (i = 0; i < island->units->len; i++)
	{
		Unit        *unit = &sys.units[g_array_index (island->units, guint, i)];
		LrgSoftBody *body = unit->body;

		if (unit->strand != NULL)
			unit->strand->lately = lately;
		if (body != NULL)
			body->lately = lately;
		if (body != NULL)
		{
			body->borne /= run->dt;
			body->rubbed /= run->dt;
		}
	}
	g_free (sys.schur);
	g_free (sys.g);
	g_array_unref (sys.hangs);
	g_array_unref (sys.by_strand);
}

/* ==== finding what touches ==== */

/* a round place of radius @r against a shape: how deep it is in it (below 0: how far away)
 * and the way out; FALSE beyond @reach.  @looks: which way what is there looks, or NULL: it
 * is only stopped by what it looks at.  Without that the skin beside the edge of a crate that
 * sinks in would be pushed aside and down by turns, and tremble. */
static gboolean
probe_shape (LrgPhysicsShape *shape,
             const gdouble   *place,
             const gdouble   *turn,
             const gdouble   *p,
             gdouble          r,
             gdouble          reach,
             const gdouble   *looks,
             gdouble          wide,
             gdouble         *out_depth,
             gdouble         *out_normal)
{
	const LrgPhysicsShapeKind kind = lrg_physics_shape_get_kind (shape);
	gdouble                   off[3], at[3], n[3], size, depth;
	guint                     k;

	for (k = 0; k < 3; k++)
		off[k] = p[k] - place[k];
	if (kind == LRG_PHYSICS_SHAPE_KIND_SPHERE || kind == LRG_PHYSICS_SHAPE_KIND_CAPSULE || kind == LRG_PHYSICS_SHAPE_KIND_BOX || kind == LRG_PHYSICS_SHAPE_KIND_PLANE)
	{
		soft_quat_apply_back (turn, off, at);
		if (kind == LRG_PHYSICS_SHAPE_KIND_PLANE)
		{
			gfloat way[3], far;

			lrg_physics_shape_get_plane (shape, way, &far);
			for (k = 0; k < 3; k++)
				n[k] = way[k];
			depth = r + far - soft_dot (n, at);
		}
		else if (kind == LRG_PHYSICS_SHAPE_KIND_BOX)
		{
			gfloat  half[3];
			gdouble in[3], own[3] = { 0.0, 0.0, 0.0 };
			gdouble nearest = G_MAXDOUBLE;
			guint   best = 0;

			lrg_physics_shape_get_half_extents (shape, half);
			if (looks != NULL)
				soft_quat_apply_back (turn, looks, own);
			for (k = 0; k < 3; k++)
			{
				in[k] = half[k] - fabs (at[k]);
				n[k] = at[k] - CLAMP (at[k], -(gdouble) half[k], (gdouble) half[k]);
				nearest = MIN (nearest, in[k]);
				/* a face it does not look at is no way out */
				if (looks != NULL && in[k] >= 0.0 && (at[k] < 0.0 ? -own[k] : own[k]) > -0.35)
					in[k] += 1e3;
				if (in[k] < in[best])
					best = k;
			}
			size = soft_length (n);
			if (size > 1e-12)
			{
				depth = r - size;
				for (k = 0; k < 3; k++)
					n[k] /= size;
			}
			else
			{
				/* The side of a cushion that dips into the floor by a hair looks at the far
				 * end of the floor: that is not where it came in. */
				if (in[best] >= 1e3 || (in[best] > nearest && in[best] > wide))
					return FALSE;
				depth = r + in[best];
				for (k = 0; k < 3; k++)
					n[k] = k == best ? (at[k] < 0.0 ? -1.0 : 1.0) : 0.0;
			}
		}
		else
		{
			const gdouble half = kind == LRG_PHYSICS_SHAPE_KIND_CAPSULE ? lrg_physics_shape_get_half_height (shape) : 0.0;

			at[1] -= CLAMP (at[1], -half, half);
			size = soft_length (at);
			depth = r + lrg_physics_shape_get_radius (shape) - size;
			for (k = 0; k < 3; k++)
				n[k] = size > 1e-12 ? at[k] / size : (k == 0 ? 1.0 : 0.0);
		}
		if (depth < -reach)
			return FALSE;
		soft_quat_apply (turn, n, out_normal);
		*out_depth = depth;
		return looks == NULL || soft_dot (looks, out_normal) < -0.2;
	}
	else
	{
		g_autoptr(LrgPhysicsShape) ball = lrg_physics_shape_new_sphere ((gfloat) MAX (r, 1e-3));
		g_autoptr(GArray)          manifolds = g_array_new (FALSE, FALSE, sizeof (LrgContactManifold));
		gfloat                     here[16] = { 0.0f }, there[16] = { 0.0f };
		gdouble                    m[9];
		gboolean                   found = FALSE;
		guint                      i, j;

		soft_quat_to_matrix (turn, m);
		for (i = 0; i < 3; i++)
		{
			for (j = 0; j < 3; j++)
				there[4 * j + i] = (gfloat) m[3 * i + j];
			there[12 + i] = (gfloat) place[i];
			here[5 * i] = 1.0f;
			here[12 + i] = (gfloat) p[i];
		}
		here[15] = there[15] = 1.0f;
		*out_depth = -G_MAXDOUBLE;
		if (lrg_collide_shapes_all (shape, there, ball, here, (gfloat) reach, manifolds) == 0)
			return FALSE;
		for (i = 0; i < manifolds->len; i++)
		{
			const LrgContactManifold *one = &g_array_index (manifolds, LrgContactManifold, i);

			for (j = 0; j < one->n_points; j++)
				if (one->depths[j] > *out_depth)
				{
					*out_depth = one->depths[j];
					for (k = 0; k < 3; k++)
						out_normal[k] = one->normal[k];
					found = TRUE;
				}
		}
		*out_depth -= MAX (r, 1e-3) - r;
		return found && *out_depth >= -reach && (looks == NULL || soft_dot (looks, out_normal) < -0.2);
	}
}

static gint
compare_touches (gconstpointer a,
                 gconstpointer b)
{
	const guint64 x = ((const SoftTouch *) a)->key, y = ((const SoftTouch *) b)->key;

	return x < y ? -1 : x > y;
}

/* it was put where it is, and did not come there */
static gboolean
is_new (const SoftSide *side)
{
	return (side->kind == SOFT_SIDE_CELL && side->on.cell.body->fresh) || (side->kind == SOFT_SIDE_STRAND && side->on.strand.strand->fresh) ||
	       (side->kind == SOFT_SIDE_BODY && side->on.body.guest->moves && !side->on.body.guest->gone_on);
}

/* What it knew of itself in the frame before.  @gap is what it is by how it lies now: for
 * what is bent that is found anew each frame and never quite the same, and a touch that
 * was suddenly deeper would throw the two apart with more than they came with. */
static void
remember (SoftTouch    *touch,
          const GArray *before,
          gdouble       gap)
{
	guint low = 0, high = before != NULL ? before->len : 0;

	while (low < high)
	{
		const guint      middle = (low + high) / 2u;
		const SoftTouch *was = &g_array_index (before, SoftTouch, middle);

		if (was->key < touch->key)
			low = middle + 1u;
		else if (was->key > touch->key)
			high = middle;
		else
		{
			memcpy (touch->slip, was->slip, sizeof touch->slip);
			touch->held = was->held;
			touch->tight = was->tight;
			touch->placed = was->placed;
			touch->slides = was->slides;
			/* The way out of a dent goes by the cube that a place is in, and in the next one it is another:
			 * an arm that lay still was pushed at from all sides by turns, with ten times its weight.
			 * So it turns there by a part of that in each frame. */
			if (was->on && touch->a.kind == SOFT_SIDE_BODY && touch->b.kind == SOFT_SIDE_CELL && was->b.kind == SOFT_SIDE_CELL && soft_dot (was->normal, touch->normal) > 0.0)
			{
				gdouble way[3], size;
				guint   k;

				for (k = 0; k < 3; k++)
					way[k] = was->normal[k] + TURNS * (touch->normal[k] - was->normal[k]);
				size = soft_length (way);
				for (k = 0; k < 3; k++)
					touch->normal[k] = way[k] / size;
			}
			if (was->on)
				touch->pressed = MAX (-was->gap, 0.0);
			if (was->on)
				touch->kept = MAX (0.9 * (MIN (was->gap, 0.0) - gap), 0.0);
			return;
		}
	}
	touch->placed = is_new (&touch->a) || is_new (&touch->b);
}

static const SoftTouch *
find_before (const GArray *before,
             guint64       key)
{
	guint low = 0, high = before != NULL ? before->len : 0;

	while (low < high)
	{
		const guint      middle = (low + high) / 2u;
		const SoftTouch *was = &g_array_index (before, SoftTouch, middle);

		if (was->key == key)
			return was;
		if (was->key < key)
			low = middle + 1u;
		else
			high = middle;
	}
	return NULL;
}

/* What came in from above goes out above.  Past the middle of a pillow its underside is nearer:
 * a rope was pushed out there, through the floor, and thrown about for good.  @was: how it lay in the
 * frame before, and that place on the skin is taken once more. */
static void
leave_as_it_came (LrgSoftBody     *body,
                  const SoftTouch *was,
                  const gdouble   *p,
                  gdouble          radius,
                  SoftTouch       *touch,
                  gdouble         *depth)
{
	gdouble now[3];
	guint   k;

	if (was == NULL || was->b.kind != SOFT_SIDE_CELL || was->b.on.cell.body != body || *depth <= 0.0 || soft_dot (was->now, touch->normal) > 0.0)
		return;
	touch->b = was->b;
	memcpy (touch->normal, was->now, sizeof touch->normal);
	find_place (&touch->b, now);
	*depth = was->thick - radius;
	touch->ahead = 0.0;
	for (k = 0; k < 3; k++)
		touch->ahead += touch->normal[k] * (p[k] - now[k]);
}

/* m2 that a place on its skin stands for */
static gdouble
find_area (const LrgSoftBody *body)
{
	return body->size * body->size;
}

static void
add_body_touch (GArray        *touches,
                const GArray  *before,
                SoftTouch     *touch,
                const Partner *partner,
                guint          index,
                const gdouble *p,
                gdouble        r,
                gdouble        depth,
                const gdouble *normal,
                gdouble        part)
{
	SoftGuest *guest = partner->guest;
	gdouble    on[3];
	guint      k;

	touch->b.kind = SOFT_SIDE_BODY;
	touch->b.on.body.guest = guest;
	for (k = 0; k < 3; k++)
		on[k] = p[k] - normal[k] * (r - depth) - guest->x[k];
	soft_quat_apply_back (guest->q, on, touch->b.on.body.at);
	soft_quat_apply_back (guest->q, normal, touch->normal);
	memcpy (touch->found, normal, sizeof touch->found);
	touch->thick = r;
	touch->hold = partner->hold;
	touch->slide = partner->slide;
	touch->key = ((guint64) guest->number << 32) | index;
	if (guest->cover != NULL && touch->a.kind == SOFT_SIDE_CELL)
		touch->covered = guest->cover (guest->place, guest->turn, p, normal, part * find_area (touch->a.on.cell.body), &touch->cover, guest->cover_data, guest->cover_index);
	remember (touch, before, -depth);
	g_array_append_val (touches, *touch);
}

/* The places of the skin against one body.  What is round and hardly larger than a cube is met by places
 * that lie closer: between two of the usual ones a ball of 1.6 cubes was 1 to 2 cm in a block, held by
 * one touch at its middle. */
static void
touch_skin (Run           *run,
            LrgSoftBody   *body,
            GArray        *touches,
            const GArray  *before,
            const Partner *partner,
            gdouble        reach)
{
	LrgPhysicsShape *const shape = partner->guest->shape;
	const gboolean         round = lrg_physics_shape_get_kind (shape) == LRG_PHYSICS_SHAPE_KIND_SPHERE;
	const SoftSkin        *fine = round ? _lrg_soft_body_get_fine_skin (body, lrg_physics_shape_get_radius (shape)) : NULL;
	const guint            n = fine != NULL ? fine->n : body->n_skin;
	const guint           *cells = fine != NULL ? fine->cell : body->skin_cell;
	const gfloat          *shares = fine != NULL ? fine->shares : body->skin_shares, *ways = fine != NULL ? fine->way : body->skin_way;
	const guint8          *gone = fine != NULL ? fine->gone : body->skin_gone;
	guint                  i, k;

	(void) run;
	for (i = 0; i < n; i++)
	{
		SoftTouch     touch = { 0 };
		gdouble       p[3], normal[3], looks[3], depth;
		const gfloat *m = body->matrix + 9 * cells[i], *w = ways + 3 * i;

		if (fine != NULL && i == fine->first[cells[i]])
		{
			/* a cube that is not near */
			const gfloat *box = body->boxes + 6 * cells[i];
			const gdouble far = partner->guest->round + partner->guest->round_half + reach;

			for (k = 0; k < 3 && partner->guest->place[k] > box[k] - far && partner->guest->place[k] < box[3 + k] + far; k++)
				;
			if (k < 3)
			{
				i = fine->first[cells[i] + 1u] - 1u;
				continue;
			}
		}
		if (gone != NULL && gone[i])
			continue;
		touch.a.kind = SOFT_SIDE_CELL;
		touch.a.on.cell.body = body;
		touch.a.on.cell.cell = cells[i];
		touch.a.on.cell.shares = shares + 8 * i;
		find_place (&touch.a, p);
		for (k = 0; k < 3; k++)
			looks[k] = m[3 * k] * w[0] + m[3 * k + 1] * w[1] + m[3 * k + 2] * w[2];
		if (probe_shape (shape, partner->guest->place, partner->guest->turn, p, 0.0, reach, looks, body->size, &depth, normal))
			add_body_touch (touches, before, &touch, partner, i, p, 0.0, depth, normal, fine != NULL ? fine->part : 1.0);
	}
}

static void
detect (gpointer data,
        guint    index)
{
	Run    *run = data;
	Unit   *unit = &g_array_index (run->units, Unit, index);
	GArray *touches = g_array_new (FALSE, FALSE, sizeof (SoftTouch));
	guint   g, i, k;
	gdouble pushed = 0.0;

	/* A soft body that lies still may be pushed by one of them into another within the frame. */
	for (g = 0; unit->body != NULL && unit->partners != NULL && g < unit->partners->len; g++)
		if (g_array_index (unit->partners, Partner, g).beside)
			pushed = MAX (pushed, g_array_index (unit->partners, Partner, g).speed);
	for (g = 0; unit->partners != NULL && g < unit->partners->len; g++)
	{
		const Partner *partner = &g_array_index (unit->partners, Partner, g);
		const gdouble  reach = unit->reach + MAX (partner->speed, pushed) * run->dt;

		if (unit->strand != NULL)
		{
			LrgSoftRods      *rods = unit->rods;
			const SoftStrand *s = unit->strand;
			const LrgPhysicsShapeKind kind = lrg_physics_shape_get_kind (partner->guest->shape);

			if ((s->hold[0].how != LRG_SOFT_HOLD_FREE && s->guest[0] == partner->guest) || (s->hold[1].how != LRG_SOFT_HOLD_FREE && s->guest[1] == partner->guest))
				continue;
			for (i = 0; i < 2u * s->n - 1u; i++)
			{
				const guint node = s->first + i / 2u;
				const gdouble *x = rods->x + 3 * node;
				SoftTouch   touch = { 0 };
				gdouble     p[3], normal[3], depth, r = rods->radius[node];

				if ((i & 1u) == 0 ? (_lrg_soft_strand_free (s, i / 2u) & 1u) == 0 : kind == LRG_PHYSICS_SHAPE_KIND_PLANE)
					continue;
				if ((i & 1u) != 0)
				{
					/* between two nodes only where something could come through there */
					if ((kind == LRG_PHYSICS_SHAPE_KIND_SPHERE || kind == LRG_PHYSICS_SHAPE_KIND_CAPSULE) &&
					    rods->length[node] < lrg_physics_shape_get_radius (partner->guest->shape))
						continue;
					r = 0.5 * (r + rods->radius[node + 1u]);
				}
				for (k = 0; k < 3; k++)
					p[k] = (i & 1u) != 0 ? 0.5 * (x[k] + x[3 + k]) : x[k];
				if (!probe_shape (partner->guest->shape, partner->guest->place, partner->guest->turn, p, r, reach, NULL, 0.0, &depth, normal))
					continue;
				touch.a.kind = SOFT_SIDE_STRAND;
				touch.a.on.strand.rods = rods;
				touch.a.on.strand.strand = unit->strand;
				touch.a.on.strand.node = node;
				touch.a.on.strand.share = (i & 1u) != 0 ? 0.5 : 0.0;
				add_body_touch (touches, unit->before, &touch, partner, i, p, r, depth, normal, 1.0);
			}
		}
		else
		{
			LrgSoftBody *body = unit->body;
			gfloat       corners[27][3];
			guint        n_corners = 0;
			/* A capsule thinner than a cube is a row of balls: asked at its ends alone, its middle
			 * slipped in between the points of the skin.  There it was pushed from both sides at
			 * once, and a limp foot had a mattress leap about for good. */
			const gboolean bar = lrg_physics_shape_get_kind (partner->guest->shape) == LRG_PHYSICS_SHAPE_KIND_CAPSULE &&
			                     lrg_physics_shape_get_radius (partner->guest->shape) < body->size;
			const guint    n_balls = bar ? (guint) CLAMP (ceil (4.0 * lrg_physics_shape_get_half_height (partner->guest->shape) / body->size), 1.0, 26.0) + 1u : 1u;
			const gboolean goes_in = body->tearing > 0.0 && body->stuffed == NULL && body->shell <= 0.0 &&
			                         lrg_physics_shape_get_kind (partner->guest->shape) == LRG_PHYSICS_SHAPE_KIND_SPHERE;
			SoftWay       *way = goes_in ? _lrg_soft_body_find_way (body, partner->guest->number) : NULL;

			if (way != NULL)
				way->near = TRUE;
			if (way != NULL && way->age->len > 1u && way->alone > 0.03 && !_lrg_soft_way_has (body, way, partner->guest))
			{
				way->done = way->moved = TRUE;
				way = NULL;
			}
			if (goes_in && way == NULL && partner->guest->moves && _lrg_soft_body_breaks (body, partner->guest))
				way = _lrg_soft_body_meet (body, partner->guest, run->dt);
			for (i = 0; way != NULL && i < way->n_front; i++)
			{
				const gdouble radius = lrg_physics_shape_get_radius (partner->guest->shape);
				SoftTouch     touch = { 0 };
				gdouble       p[3], normal[3], far;

				touch.a.kind = SOFT_SIDE_CELL;
				touch.a.on.cell.body = body;
				touch.front = TRUE;
				_lrg_soft_way_set_touch (way, i, &touch);
				find_place (&touch.a, p);
				for (k = 0; k < 3; k++)
					normal[k] = p[k] - partner->guest->place[k];
				far = MAX (soft_length (normal), 1e-9);
				for (k = 0; k < 3; k++)
					normal[k] /= far;
				add_body_touch (touches, unit->before, &touch, partner, 0x20000000u + i, p, touch.thick, touch.thick + radius - far, normal, 1.0);
			}
			/* what goes in has its front, and no skin holds it */
			if (way == NULL)
				touch_skin (run, body, touches, unit->before, partner, reach);
			/* and what sticks out of the body, for it may fit between those */
			for (i = 0; i < 27u && way == NULL && lrg_physics_shape_is_convex (partner->guest->shape); i++)
			{
				const gfloat way[3] = { (gfloat) (i % 3u) - 1.0f, (gfloat) (i / 3u % 3u) - 1.0f, (gfloat) (i / 9u) - 1.0f };
				/* The middle of a ball larger than a cube is too far off to be found: it is asked for
				 * places on its side, as what has corners.  By the skin alone it slipped through
				 * between two places of that, where it is stretched. */
				const gboolean ball = bar || (lrg_physics_shape_get_kind (partner->guest->shape) == LRG_PHYSICS_SHAPE_KIND_SPHERE &&
				                              lrg_physics_shape_get_radius (partner->guest->shape) < body->size);
				const gdouble r = ball ? lrg_physics_shape_get_radius (partner->guest->shape) : 0.0;
				SoftTouch   touch = { 0 };
				gfloat      at[3];
				gdouble     local[3], p[3], normal[3], depth, on[3];
				guint       cell;

				if (bar ? i >= n_balls : ball ? i != 13u : i == 13u)
					continue;
				if (bar)
				{
					at[0] = at[2] = 0.0f;
					at[1] = lrg_physics_shape_get_half_height (partner->guest->shape) * (2.0f * (gfloat) i / (gfloat) (n_balls - 1u) - 1.0f);
				}
				else if (ball)
					at[0] = at[1] = at[2] = 0.0f;
				else if (!lrg_physics_shape_support (partner->guest->shape, way, at))
					continue;
				for (k = 0; k < n_corners && (corners[k][0] != at[0] || corners[k][1] != at[1] || corners[k][2] != at[2]); k++)
					;
				if (k < n_corners)
					continue;
				memcpy (corners[n_corners++], at, sizeof at);
				for (k = 0; k < 3; k++)
					local[k] = at[k];
				soft_quat_apply (partner->guest->turn, local, p);
				for (k = 0; k < 3; k++)
					p[k] += partner->guest->place[k];
				if (!_lrg_soft_body_probe (body, p, r + reach, -1, TRUE, TRUE, &cell, touch.b.on.cell.own, &depth, normal))
					continue;
				touch.a.kind = SOFT_SIDE_BODY;
				touch.a.on.body.guest = partner->guest;
				for (k = 0; k < 3; k++)
					on[k] = p[k] - partner->guest->x[k];
				soft_quat_apply_back (partner->guest->q, on, touch.a.on.body.at);
				touch.b.kind = SOFT_SIDE_CELL;
				touch.b.on.cell.body = body;
				touch.b.on.cell.cell = cell;
				/* the place in the cage goes along with it; what is between it and the skin
				 * stays between them */
				touch.thick = r + depth;
				if (depth < 0.0)
				{
					/* That place is out of the cube, and goes on as if the cube did: when that is
					 * pressed it goes twice as far as the skin, and a ball sank in unseen.  So the
					 * skin below it is asked for, where there is some. */
					gfloat  own[8];
					gdouble skin[3], there, way[3];
					guint   other;

					for (k = 0; k < 3; k++)
						skin[k] = p[k] + depth * normal[k];
					if (_lrg_soft_body_probe (body, skin, 0.25 * body->size, -1, TRUE, TRUE, &other, own, &there, way) && soft_dot (way, normal) > 0.5)
					{
						touch.b.on.cell.cell = other;
						memcpy (touch.b.on.cell.own, own, sizeof own);
						touch.thick = r + there;
					}
				}
				memcpy (touch.normal, normal, sizeof touch.normal);
				touch.hold = partner->hold;
				touch.slide = partner->slide;
				touch.key = ((guint64) partner->guest->number << 32) | (0x40000000u + i);
				if (depth > 0.0)
				{
					leave_as_it_came (body, find_before (unit->before, touch.key), p, r, &touch, &depth);
					touch.thick = r + depth;
				}
				if (partner->guest->cover != NULL)
				{
					const gdouble out[3] = { -normal[0], -normal[1], -normal[2] };

					touch.covered = partner->guest->cover (partner->guest->place, partner->guest->turn, p, out, find_area (body), &touch.cover, partner->guest->cover_data,
					                                       partner->guest->cover_index);
				}
				remember (&touch, unit->before, touch.ahead - touch.thick);
				g_array_append_val (touches, touch);
			}
		}
	}
	g_array_sort (touches, compare_touches);
	if (unit->strand != NULL)
		unit->strand->touches = touches;
	else
		unit->body->touches = touches;
}

/* ==== who is there ==== */

typedef struct
{
	gpointer a, b;
} PairKey;

typedef struct
{
	gdouble hold, slide;
	guint   seen;
} Friction;

static guint
hash_pair (gconstpointer key)
{
	const PairKey *pair = key;

	return g_direct_hash (pair->a) * 31u + g_direct_hash (pair->b);
}

static gboolean
same_pair (gconstpointer a,
           gconstpointer b)
{
	return memcmp (a, b, sizeof (PairKey)) == 0;
}

static void
find_friction (LrgSoftWorld *self,
               LrgSoftThing *thing,
               LrgSoftThing *other,
               guint         body,
               gdouble      *out_hold,
               gdouble      *out_slide)
{
	const PairKey key = { thing, other != NULL ? (gpointer) other : GUINT_TO_POINTER (body) };
	Friction     *known;

	*out_hold = self->hold;
	*out_slide = self->slide;
	if (self->friction == NULL)
		return;
	known = g_hash_table_lookup (self->frictions, &key);
	if (known == NULL)
	{
		known = g_new0 (Friction, 1);
		known->hold = self->hold;
		known->slide = self->slide;
		self->friction (thing, other, body, &known->hold, &known->slide, self->friction_data);
		known->slide = isfinite (known->slide) ? CLAMP (known->slide, 0.0, 10.0) : self->slide;
		known->hold = isfinite (known->hold) ? CLAMP (known->hold, known->slide, 10.0) : known->slide;
		g_hash_table_insert (self->frictions, g_memdup2 (&key, sizeof key), known);
	}
	known->seen = self->frame;
	*out_hold = known->hold;
	*out_slide = known->slide;
}

static gboolean
friction_is_old (gpointer key,
                 gpointer value,
                 gpointer user_data)
{
	const LrgSoftWorld *self = user_data;

	return self->frame - ((Friction *) value)->seen > 60u;
}

/* a body as it is before a step; NULL for one that is not there */
static SoftGuest *
invite (LrgSoftWorld *self,
        guint         id,
        gdouble       dt)
{
	SoftGuest          *guest = g_hash_table_lookup (self->guests, GUINT_TO_POINTER (id));
	LrgSolverBody       body;
	LrgDynamicsBodyKind kind = LRG_DYNAMICS_BODY_STATIC;
	gfloat              matrix[16];
	gdouble             x[3], q[4], turn[3];
	gboolean            sleeping = FALSE;
	guint               i, j, k;

	if (guest != NULL && guest->seen == self->frame)
		return guest;
	if (!lrg_dynamics_world_get_solver_body (self->physics, id, &body, NULL) || !lrg_dynamics_world_get_transform (self->physics, id, matrix, NULL) ||
	    !lrg_dynamics_world_get_body_kind (self->physics, id, &kind, NULL))
		return NULL;
	if (guest == NULL)
	{
		guest = g_new0 (SoftGuest, 1);
		guest->id = id;
		guest->number = ++self->next_number;
		g_hash_table_insert (self->guests, GUINT_TO_POINTER (id), guest);
	}
	for (k = 0; k < 3; k++)
		x[k] = body.position[k];
	for (k = 0; k < 4; k++)
		q[k] = body.orientation[k];
	soft_quat_normalize (q);
	(void) lrg_dynamics_world_get_sleeping (self->physics, id, &sleeping, NULL);
	guest->asleep = sleeping;
	guest->moves = kind == LRG_DYNAMICS_BODY_DYNAMIC && !sleeping && body.inv_mass > 0.0f;
	guest->mass = body.inv_mass > 0.0f ? 1.0 / body.inv_mass : 0.0;
	guest->shape = lrg_dynamics_world_get_shape (self->physics, id);
	{
		const CoverIn *cover = self->covers != NULL ? g_hash_table_lookup (self->covers, GUINT_TO_POINTER (id)) : NULL;

		guest->cover = cover != NULL ? cover->func : NULL;
		guest->cover_data = cover != NULL ? cover->data : NULL;
		guest->cover_index = cover != NULL ? cover->index : 0;
	}
	_lrg_soft_read_matrix (matrix, guest->place, guest->turn);
	{
		const LrgPhysicsShapeKind round = lrg_physics_shape_get_kind (guest->shape);

		guest->round = round == LRG_PHYSICS_SHAPE_KIND_CAPSULE || round == LRG_PHYSICS_SHAPE_KIND_SPHERE ? lrg_physics_shape_get_radius (guest->shape) : 0.0;
		guest->round_half = round == LRG_PHYSICS_SHAPE_KIND_CAPSULE ? lrg_physics_shape_get_half_height (guest->shape) : 0.0;
	}
	/* it was here a step ago, and moves on as it did but for what others did to it */
	if (guest->gone_on && guest->seen + 1u == self->frame && guest->moves)
	{
		gdouble between[3];

		soft_quat_between (q, guest->q, between);
		for (k = 0; k < 3; k++)
		{
			const gdouble v = body.linear_velocity[k] - guest->said_v[k], w = body.angular_velocity[k] - guest->said_w[k];
			const gdouble now = v / dt, now_w = w / dt;

			/* only what goes on counts for the frame to come, and of that the smaller: a
			 * blow is over */
			guest->outer[k] = now * guest->last[k] > 0.0 ? (fabs (now) < fabs (guest->last[k]) ? now : guest->last[k]) : 0.0;
			guest->outer_w[k] = now_w * guest->last_w[k] > 0.0 ? (fabs (now_w) < fabs (guest->last_w[k]) ? now_w : guest->last_w[k]) : 0.0;
			guest->last[k] = now;
			guest->last_w[k] = now_w;
			guest->v1[k] += body.linear_velocity[k] - guest->v[k];
			guest->w1[k] += body.angular_velocity[k] - guest->w[k];
			guest->x1[k] += x[k] - guest->x[k] - guest->h * (body.linear_velocity[k] - guest->v[k]);
		}
		soft_quat_turn (guest->q1, between);
	}
	else
	{
		guest->gone_on = FALSE;
		memset (guest->outer, 0, sizeof guest->outer);
		memset (guest->outer_w, 0, sizeof guest->outer_w);
		memset (guest->last, 0, sizeof guest->last);
		memset (guest->last_w, 0, sizeof guest->last_w);
	}
	guest->seen = self->frame;
	guest->pushed = FALSE;
	for (k = 0; k < 3; k++)
	{
		guest->x[k] = guest->start_x[k] = x[k];
		guest->v[k] = guest->start_v[k] = kind == LRG_DYNAMICS_BODY_STATIC || sleeping ? 0.0 : body.linear_velocity[k];
		guest->w[k] = guest->start_w[k] = kind == LRG_DYNAMICS_BODY_STATIC || sleeping ? 0.0 : body.angular_velocity[k];
		guest->push[k] = 0.0;
		guest->worked[k] = 0.0;
		guest->gravity[k] = self->gravity[k];
	}
	memcpy (guest->q, q, sizeof q);
	memcpy (guest->start_q, q, sizeof q);
	if (guest->round > 0.0)
	{
		static const gdouble up[3] = { 0.0, 1.0, 0.0 };
		gdouble              off[3], axis[3];

		for (k = 0; k < 3; k++)
			off[k] = guest->place[k] - x[k];
		soft_quat_apply (guest->turn, up, axis);
		soft_quat_apply_back (q, off, guest->round_at);
		soft_quat_apply_back (q, axis, guest->round_axis);
	}
	if (guest->moves)
	{
		LrgDynBodyView view;
		gdouble        inverse[9], l[9], one[9] = { 1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0 };

		if (lrg_dyn_world_view_body (self->physics, id, &view))
			for (k = 0; k < 3; k++)
				/* What somebody asked for in this very step is known, and need not be guessed from how
				 * the body went on in the last: taken for nothing, and then for too much, a push of
				 * 100 N on something light shook it out of a mattress with 400 m/s. */
			{
				const gdouble asked = view.mass > 0.0f ? view.force[k] / view.mass : 0.0;

				guest->gravity[k] = view.gravity[k] + asked;
				guest->pushed = guest->pushed || fabs (asked) > PUSHED;
			}
		for (i = 0; i < 3; i++)
			for (j = 0; j < 3; j++)
				inverse[3 * i + j] = 0.5 * ((gdouble) body.inv_inertia[3 * i + j] + body.inv_inertia[3 * j + i]);
		/* one that cannot turn is only very hard to turn here */
		for (i = 0; i < 3; i++)
			inverse[4 * i] += 1e-6 / guest->mass;
		if (_lrg_soft_factor (inverse, l, 3))
			_lrg_soft_solve (l, 3, one, 3);
		memcpy (guest->inertia, one, sizeof one);
	}
	(void) turn;
	return guest;
}

gboolean
_lrg_soft_world_get_pose (LrgSoftWorld *self,
                          guint         body,
                          gdouble      *out_x,
                          gdouble      *out_q)
{
	LrgSolverBody b;
	guint         k;

	if (self->physics == NULL || !lrg_dynamics_world_get_solver_body (self->physics, body, &b, NULL))
		return FALSE;
	for (k = 0; k < 3; k++)
		out_x[k] = b.position[k];
	for (k = 0; k < 4; k++)
		out_q[k] = b.orientation[k];
	soft_quat_normalize (out_q);
	return TRUE;
}

void
_lrg_soft_world_set_cover (LrgSoftWorld  *self,
                           guint          body,
                           SoftCoverFunc  func,
                           gpointer       data,
                           guint          index)
{
	CoverIn *it;

	if (func == NULL)
	{
		if (self->covers != NULL)
			g_hash_table_remove (self->covers, GUINT_TO_POINTER (body));
		return;
	}
	if (self->covers == NULL)
		self->covers = g_hash_table_new_full (NULL, NULL, NULL, g_free);
	it = g_new0 (CoverIn, 1);
	it->func = func;
	it->data = data;
	it->index = index;
	g_hash_table_insert (self->covers, GUINT_TO_POINTER (body), it);
}

static void
measure_thing (LrgSoftThing *thing,
               SoftThing    *it)
{
	guint i, k;

	for (k = 0; k < 3; k++)
	{
		it->low[k] = G_MAXDOUBLE;
		it->high[k] = -G_MAXDOUBLE;
	}
	if (LRG_IS_SOFT_RODS (thing))
	{
		const LrgSoftRods *rods = LRG_SOFT_RODS (thing);

		for (i = 0; i < rods->n; i++)
			for (k = 0; k < 3; k++)
			{
				it->low[k] = MIN (it->low[k], rods->x[3 * i + k] - rods->radius[i]);
				it->high[k] = MAX (it->high[k], rods->x[3 * i + k] + rods->radius[i]);
			}
	}
	else
	{
		LrgSoftBody *body = LRG_SOFT_BODY (thing);

		_lrg_soft_body_sort_cells (body);
		memcpy (it->low, body->low, sizeof it->low);
		memcpy (it->high, body->high, sizeof it->high);
	}
	it->measured = TRUE;
}

static gboolean
boxes_meet (const gdouble *low_a,
            const gdouble *high_a,
            const gdouble *low_b,
            const gdouble *high_b,
            gdouble        reach)
{
	guint k;

	for (k = 0; k < 3; k++)
		if (low_a[k] > high_b[k] + reach || low_b[k] > high_a[k] + reach)
			return FALSE;
	return TRUE;
}

/* how fast anything of it moves, m/s */
static gdouble
find_speed (const gdouble *v,
            guint          n)
{
	gdouble most = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
		most = MAX (most, soft_dot (v + 3 * i, v + 3 * i));
	return sqrt (most);
}

static gint
compare_partners (gconstpointer a,
                  gconstpointer b)
{
	const guint x = ((const Partner *) a)->guest->number, y = ((const Partner *) b)->guest->number;

	return x < y ? -1 : x > y;
}

/* what is near a thing; wakes it when something comes */
static GArray *
find_partners (LrgSoftWorld *self,
               LrgSoftThing *thing,
               SoftThing    *it,
               gdouble       reach,
               gdouble       dt)
{
	GArray *partners = g_array_new (FALSE, FALSE, sizeof (Partner));
	guint   i, k;

	if (!it->others)
		return partners;
	if (self->physics != NULL)
	{
		g_autoptr(GArray) ids = NULL;
		const gdouble     fastest = lrg_dyn_world_get_fastest (self->physics);
		gfloat            low[3], high[3];

		for (k = 0; k < 3; k++)
		{
			/* what comes flying is still far away */
			low[k] = (gfloat) (it->low[k] - reach - fastest * dt);
			high[k] = (gfloat) (it->high[k] + reach + fastest * dt);
		}
		ids = lrg_dynamics_world_overlap_aabb (self->physics, low, high, self->mask);
		for (i = 0; ids != NULL && i < ids->len; i++)
		{
			const guint id = g_array_index (ids, guint, i);
			SoftGuest  *guest;
			Partner     partner;
			gfloat      a[3], b[3];
			gdouble     from[3], to[3];

			if (lrg_dynamics_world_get_sensor (self->physics, id))
				continue;
			guest = invite (self, id, dt);
			if (guest == NULL || guest->shape == NULL || !lrg_dynamics_world_get_body_aabb (self->physics, id, a, b, NULL))
				continue;
			partner.guest = guest;
			partner.speed = soft_length (guest->start_v);
			partner.speed += soft_length (guest->start_w) * 0.5 * sqrt (pow (b[0] - a[0], 2.0) + pow (b[1] - a[1], 2.0) + pow (b[2] - a[2], 2.0));
			for (k = 0; k < 3; k++)
			{
				from[k] = a[k];
				to[k] = b[k];
			}
			if (!boxes_meet (it->low, it->high, from, to, reach + partner.speed * dt))
				continue;
			partner.beside = boxes_meet (it->low, it->high, from, to, 0.02);
			partner.crept = FALSE;
			find_friction (self, thing, NULL, id, &partner.hold, &partner.slide);
			g_array_append_val (partners, partner);
		}
	}
	for (i = 0; i < self->colliders->len; i++)
	{
		Collider *collider = g_ptr_array_index (self->colliders, i);
		Partner   partner = { &collider->guest, 0.0, 0.0, soft_length (collider->guest.start_v), TRUE, FALSE };
		gfloat    low[3], high[3];
		gdouble   far = 0.0, wide = 0.0, away[3];

		partner.speed += soft_length (collider->guest.start_w) * 2.0;
		/* However slowly: what lies there sleeps on until it has come a little way, and only what it is
		 * near to is woken. */
		for (k = 0; k < 3; k++)
			away[k] = collider->x[k] - collider->crept[k];
		if (soft_length (away) > CREEPS && collider->shape != NULL)
		{
			lrg_physics_shape_get_local_bounds (collider->shape, low, high);
			for (k = 0; k < 3; k++)
				wide += pow (MAX (fabs (low[k]), fabs (high[k])), 2.0);
			for (k = 0; k < 3; k++)
				far += pow (MAX (MAX (it->low[k] - collider->x[k], collider->x[k] - it->high[k]), 0.0), 2.0);
			partner.crept = sqrt (far) < sqrt (wide) + 0.02;
		}
		find_friction (self, thing, NULL, LRG_DYNAMICS_WORLD_BODY, &partner.hold, &partner.slide);
		g_array_append_val (partners, partner);
	}
	g_array_sort (partners, compare_partners);
	return partners;
}

/* ==== strands among each other ==== */

typedef struct
{
	LrgSoftRods *rods;
	SoftStrand  *strand;
	guint        node;          /* the piece after it */
	guint        index;         /* of all */
	gdouble      middle[3];
	gdouble      half;          /* m from there to its end, with its thickness */
	gdouble      reach;
} Bit;

typedef struct
{
	GArray     *bits;
	GHashTable *cells;          /* place -> GArray of guint */
	gdouble     size;
} Grid;

static guint64
name_cell (gint x,
           gint y,
           gint z)
{
	return ((guint64) (guint) (x + (1 << 20)) << 42) ^ ((guint64) (guint) (y + (1 << 20)) << 21) ^ (guint64) (guint) (z + (1 << 20));
}

static void
free_cell (gpointer data)
{
	g_array_unref (data);
}

/* @least: how long what is looked up in it is, at least */
static Grid *
make_grid (GArray  *units,
           gdouble  least)
{
	Grid   *grid = g_new0 (Grid, 1);
	gdouble mean[3] = { 0.0, 0.0, 0.0 };
	guint   u, i, k, index = 0, count = 0;

	grid->bits = g_array_new (FALSE, FALSE, sizeof (Bit));
	grid->cells = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, free_cell);
	/* hair that is all on its way with a head is not on its way to itself: what counts is
	 * how each moves against all of them */
	for (u = 0; u < units->len; u++)
	{
		const Unit *unit = &g_array_index (units, Unit, u);

		for (i = 0; unit->strand != NULL && i < unit->strand->n; i++, count++)
			for (k = 0; k < 3; k++)
				mean[k] += unit->rods->v[3 * (unit->strand->first + i) + k];
	}
	for (k = 0; k < 3; k++)
		mean[k] /= MAX (count, 1u);
	for (u = 0; u < units->len; u++)
	{
		const Unit *unit = &g_array_index (units, Unit, u);

		for (i = 0; unit->strand != NULL && i + 1u < unit->strand->n; i++)
		{
			Bit            bit = { unit->rods, unit->strand, unit->strand->first + i, index++, { 0.0 }, 0.0, 0.0 };
			const gdouble *a = unit->rods->x + 3 * bit.node, *v = unit->rods->v + 3 * bit.node;
			gdouble        way[3], own[2][3];

			for (k = 0; k < 3; k++)
			{
				bit.middle[k] = 0.5 * (a[k] + a[3 + k]);
				way[k] = 0.5 * (a[3 + k] - a[k]);
				own[0][k] = v[k] - mean[k];
				own[1][k] = v[3 + k] - mean[k];
			}
			bit.reach = MAX (soft_length (own[0]), soft_length (own[1])) * unit->dt + 1e-4;
			bit.half = soft_length (way) + MAX (unit->rods->radius[bit.node], unit->rods->radius[bit.node + 1u]) + bit.reach;
			grid->size = MAX (grid->size, 2.0 * bit.half);
			g_array_append_val (grid->bits, bit);
		}
	}
	grid->size = MAX (0.5 * grid->size + 0.5 * least, MAX (grid->size, 1e-4));
	for (i = 0; i < grid->bits->len; i++)
	{
		const Bit *bit = &g_array_index (grid->bits, Bit, i);
		guint64    name = name_cell ((gint) floor (bit->middle[0] / grid->size), (gint) floor (bit->middle[1] / grid->size), (gint) floor (bit->middle[2] / grid->size));
		GArray    *cell = g_hash_table_lookup (grid->cells, &name);

		if (cell == NULL)
		{
			cell = g_array_new (FALSE, FALSE, sizeof (guint));
			g_hash_table_insert (grid->cells, g_memdup2 (&name, sizeof name), cell);
		}
		g_array_append_val (cell, i);
	}
	return grid;
}

static void
free_grid (Grid *grid)
{
	if (grid == NULL)
		return;
	g_array_unref (grid->bits);
	g_hash_table_unref (grid->cells);
	g_free (grid);
}

/* nearest places of two pieces: @s and @t along them */
static gdouble
find_nearest (const gdouble *p,
              const gdouble *q,
              gdouble       *out_s,
              gdouble       *out_t,
              gdouble       *out_way)
{
	gdouble a[3], b[3], r[3], aa, bb, ab, ar, br, whole, s, t;
	guint   k;

	for (k = 0; k < 3; k++)
	{
		a[k] = p[3 + k] - p[k];
		b[k] = q[3 + k] - q[k];
		r[k] = p[k] - q[k];
	}
	aa = soft_dot (a, a);
	bb = soft_dot (b, b);
	ab = soft_dot (a, b);
	ar = soft_dot (a, r);
	br = soft_dot (b, r);
	whole = aa * bb - ab * ab;
	s = whole > 1e-9 * aa * bb ? CLAMP ((ab * br - ar * bb) / whole, 0.0, 1.0) : 0.5;
	t = (ab * s + br) / bb;
	if (t < 0.0 || t > 1.0)
	{
		t = CLAMP (t, 0.0, 1.0);
		s = CLAMP ((ab * t - ar) / aa, 0.0, 1.0);
	}
	for (k = 0; k < 3; k++)
		out_way[k] = r[k] + s * a[k] - t * b[k];
	*out_s = s;
	*out_t = t;
	return soft_length (out_way);
}

static void
side_of_bit (const Bit *bit,
             gdouble    share,
             SoftSide  *out)
{
	out->kind = SOFT_SIDE_STRAND;
	out->on.strand.rods = bit->rods;
	out->on.strand.strand = bit->strand;
	out->on.strand.node = bit->node;
	out->on.strand.share = share;
}

static void
keep_touch (LrgSoftWorld *self,
            GArray       *cross,
            SoftTouch    *touch,
            gdouble       gap)
{
	remember (touch, self->cross, gap);
	g_array_append_val (cross, *touch);
}

static void
detect_strands (LrgSoftWorld *self,
                Grid         *grid,
                gdouble       dt,
                GArray       *cross)
{
	guint i, c, j, k;

	for (i = 0; i < grid->bits->len; i++)
	{
		const Bit *a = &g_array_index (grid->bits, Bit, i);
		const gint at[3] = { (gint) floor (a->middle[0] / grid->size), (gint) floor (a->middle[1] / grid->size), (gint) floor (a->middle[2] / grid->size) };

		for (c = 0; c < 27; c++)
		{
			const guint64 name = name_cell (at[0] + (gint) (c % 3u) - 1, at[1] + (gint) (c / 3u % 3u) - 1, at[2] + (gint) (c / 9u) - 1);
			const GArray *cell = g_hash_table_lookup (grid->cells, &name);

			for (j = 0; cell != NULL && j < cell->len; j++)
			{
				const Bit       *b = &g_array_index (grid->bits, Bit, g_array_index (cell, guint, j));
				const SoftThing *ta, *tb;
				SoftTouch        touch = { 0 };
				gdouble          way[3], s, t, far, room, nearer = 0.0;

				if (b->index <= a->index)
					continue;
				ta = _lrg_soft_thing_look (LRG_SOFT_THING (a->rods));
				tb = _lrg_soft_thing_look (LRG_SOFT_THING (b->rods));
				if (a->rods == b->rods ? !ta->itself || ta->detail < 0.5 : !ta->others || !tb->others)
					continue;
				/* a strand is beside itself; only what is further along it can touch it */
				if (a->strand == b->strand && (b->node - a->node < 3u ||
				    (b->node - a->node) * a->rods->length[a->node] < 4.0 * (a->rods->radius[a->node] + b->rods->radius[b->node])))
					continue;
				for (k = 0; k < 3; k++)
					way[k] = a->middle[k] - b->middle[k];
				if (soft_length (way) > a->half + b->half)
					continue;
				far = find_nearest (a->rods->x + 3 * a->node, b->rods->x + 3 * b->node, &s, &t, way);
				room = a->rods->radius[a->node] + b->rods->radius[b->node];
				if (far > room + a->reach + b->reach || far < 1e-9)
					continue;
				/* and they have to come nearer to each other, fast enough to get there */
				for (k = 0; k < 3; k++)
				{
					const gdouble *va = a->rods->v + 3 * a->node, *vb = b->rods->v + 3 * b->node;

					nearer -= ((1.0 - s) * va[k] + s * va[3 + k] - (1.0 - t) * vb[k] - t * vb[3 + k]) * way[k] / far;
				}
				if (far > room + 1.5 * MAX (nearer, 0.0) * dt + 0.5 * room + 1e-4)
					continue;
				side_of_bit (a, s, &touch.a);
				side_of_bit (b, t, &touch.b);
				for (k = 0; k < 3; k++)
					touch.normal[k] = way[k] / far;
				touch.thick = room;
				find_friction (self, LRG_SOFT_THING (a->rods), LRG_SOFT_THING (b->rods), 0, &touch.hold, &touch.slide);
				touch.key = ((guint64) (1u + a->index) << 32) | (1u + b->index);
				keep_touch (self, cross, &touch, far - room);
			}
		}
	}
}

/* places of a strand in a soft body */
/* m that its corners go in a frame, one with another */
static void
find_course (const LrgSoftBody *body,
          gdouble            dt,
          gdouble           *out)
{
	guint i;

	out[0] = out[1] = out[2] = 0.0;
	for (i = 0; i < 3u * body->n; i++)
		out[i % 3u] += dt * body->v[i] / body->n;
}

/* A place against a soft body to which it comes by @way in this frame.  A cube knows what is within
 * one cube of it, and what is fast or meets small cubes comes from further off: it was seen when it
 * was deep inside, and with finer cubes deeper.  So it is asked for where it will be, up to the
 * first that is inside, and the gap is that from where it is. */
static gboolean
probe_ahead (LrgSoftBody   *body,
             const gdouble *p,
             const gdouble *way,
             gdouble        reach,
             SoftTouch     *touch,
             gdouble       *out_depth)
{
	const gboolean near = _lrg_soft_body_probe (body, p, reach, -1, TRUE, FALSE, &touch->b.on.cell.cell, touch->b.on.cell.own, out_depth, touch->normal);
	const gdouble  far = soft_length (way);
	const guint    n = (guint) MIN (ceil (2.0 * far / body->size), 32.0);
	guint          i, k;

	touch->b.kind = SOFT_SIDE_CELL;
	touch->b.on.cell.body = body;
	if (near && *out_depth < 0.0)
	{
		/* out of the cube it would go as far again as the skin does: so the skin below it is taken */
		gdouble skin[3], now[3], depth, normal[3];
		gfloat  own[8];
		guint   cell;

		for (k = 0; k < 3; k++)
			skin[k] = p[k] + *out_depth * touch->normal[k];
		if (_lrg_soft_body_probe (body, skin, 0.25 * body->size, -1, TRUE, FALSE, &cell, own, &depth, normal) && soft_dot (normal, touch->normal) > 0.5)
		{
			touch->b.on.cell.cell = cell;
			memcpy (touch->b.on.cell.own, own, sizeof own);
			memcpy (touch->normal, normal, sizeof normal);
			*out_depth = depth;
			find_place (&touch->b, now);
			for (k = 0; k < 3; k++)
				touch->ahead += normal[k] * (p[k] - now[k]);
		}
	}
	if (near || n < 2u)
		return near;
	for (i = 1; i <= n; i++)
	{
		gdouble there[3], now[3], depth;

		for (k = 0; k < 3; k++)
			there[k] = p[k] + way[k] * i / n;
		if (!_lrg_soft_body_probe (body, there, 0.5 * body->size, -1, TRUE, FALSE, &touch->b.on.cell.cell, touch->b.on.cell.own, &depth, touch->normal) || depth < 0.0)
			continue;
		if (soft_dot (way, touch->normal) >= 0.0)
			return FALSE;
		find_place (&touch->b, now);
		*out_depth = depth;
		for (k = 0; k < 3; k++)
			touch->ahead += touch->normal[k] * (p[k] - now[k]);
		return TRUE;
	}
	return FALSE;
}

static void
detect_strand_in_body (LrgSoftWorld *self,
                       Unit         *one,
                       Unit         *other,
                       gdouble       dt,
                       GArray       *cross)
{
	LrgSoftRods *rods = one->rods;
	gdouble      goes[3];
	guint        i, k;

	find_course (other->body, dt, goes);

	for (i = 0; i < 2u * one->strand->n - 1u; i++)
	{
		const guint    node = one->strand->first + i / 2u;
		const gdouble *x = rods->x + 3 * node;
		SoftTouch      touch = { 0 };
		gdouble        p[3], way[3], depth;

		if ((i & 1u) == 0 && (_lrg_soft_strand_free (one->strand, i / 2u) & 1u) == 0)
			continue;
		if ((i & 1u) != 0 && rods->length[node] < other->body->size)
			continue;
		for (k = 0; k < 3; k++)
		{
			p[k] = (i & 1u) != 0 ? 0.5 * (x[k] + x[3 + k]) : x[k];
			way[k] = dt * rods->v[3 * node + k] - goes[k];
		}
		if (!probe_ahead (other->body, p, way, rods->radius[node] + one->reach + other->reach, &touch, &depth))
			continue;
		touch.a.kind = SOFT_SIDE_STRAND;
		touch.a.on.strand.rods = rods;
		touch.a.on.strand.strand = one->strand;
		touch.a.on.strand.node = node;
		touch.a.on.strand.share = (i & 1u) != 0 ? 0.5 : 0.0;
		touch.b.kind = SOFT_SIDE_CELL;
		touch.b.on.cell.body = other->body;
		touch.thick = rods->radius[node] + depth;
		find_friction (self, one->thing, other->thing, 0, &touch.hold, &touch.slide);
		touch.key = ((guint64) (0x40000000u + node) << 32) | (other->body->unit << 8);
		keep_touch (self, cross, &touch, touch.ahead - touch.thick);
	}
}

/* the skin of one in the other; or in itself */
static void
detect_skin_in_body (LrgSoftWorld *self,
                     Unit         *one,
                     Unit         *other,
                     gdouble       dt,
                     GArray       *cross)
{
	gdouble goes[3];
	guint   i, k, c;

	find_course (other->body, dt, goes);

	for (i = 0; i < one->body->n_skin; i++)
	{
		SoftTouch touch = { 0 };
		gdouble   p[3], way[3], depth;

		touch.a.kind = SOFT_SIDE_CELL;
		touch.a.on.cell.body = one->body;
		touch.a.on.cell.cell = one->body->skin_cell[i];
		touch.a.on.cell.shares = one->body->skin_shares + 8 * i;
		find_place (&touch.a, p);
		for (k = 0; k < 3; k++)
		{
			way[k] = -goes[k];
			for (c = 0; c < 8; c++)
				way[k] += dt * touch.a.on.cell.shares[c] * one->body->v[3 * one->body->cells[8 * touch.a.on.cell.cell + c] + k];
		}
		if (one == other ? !_lrg_soft_body_probe (other->body, p, 0.0, (gint) i, FALSE, FALSE, &touch.b.on.cell.cell, touch.b.on.cell.own, &depth, touch.normal) :
		                   !probe_ahead (other->body, p, way, one->reach + other->reach, &touch, &depth))
			continue;
		/* Two that a touch joins are solved as one, in the substeps of the faster.  How far to look goes by
		 * the fastest corner anywhere: a ball that struck one of four blocks 5 cm apart made one of all
		 * of them, and that frame took 300 ms.  So it goes by what this place does, half as much again, and by
		 * a tenth of the rest for what may still get here (chosen). */
		if (one != other && touch.ahead - depth > 1.5 * soft_length (way) + MEETS * (one->reach + other->reach))
			continue;
		touch.b.kind = SOFT_SIDE_CELL;
		touch.b.on.cell.body = other->body;
		touch.thick = depth;
		find_friction (self, one->thing, other->thing, 0, &touch.hold, &touch.slide);
		touch.key = ((guint64) (0x80000000u + (one->body->unit << 16) + i) << 32) | other->body->unit;
		keep_touch (self, cross, &touch, touch.ahead - touch.thick);
	}
}

/* points of cloth and rope against all of it */
static void
detect_grain (LrgSoftWorld *self,
              SoftGrain    *grain,
              gdouble       radius,
              gdouble       reach,
              GArray       *units,
              Grid         *grid,
              gdouble       dt,
              GArray       *cross)
{
	const guint number = grain->number;
	guint       u, i, c, k;

	for (u = 0; u < units->len; u++)
	{
		Unit     *unit = &g_array_index (units, Unit, u);
		SoftTouch touch = { 0 };
		gdouble   way[3], depth;
		const SoftTouch *was;

		if (unit->body == NULL || !_lrg_soft_thing_look (unit->thing)->others)
			continue;
		find_course (unit->body, dt, way);
		for (k = 0; k < 3; k++)
			way[k] = dt * grain->v[k] - way[k];
		if (!probe_ahead (unit->body, grain->x, way, radius + reach + unit->reach, &touch, &depth))
			continue;
		touch.key = ((guint64) (0xC0000000u + number) << 32) | u;
		was = find_before (self->cross, touch.key);
		leave_as_it_came (unit->body, was, grain->x, radius, &touch, &depth);
		touch.a.kind = SOFT_SIDE_GRAIN;
		touch.a.on.grain = grain;
		touch.b.kind = SOFT_SIDE_CELL;
		touch.b.on.cell.body = unit->body;
		touch.thick = radius + depth;
		touch.apart = touch.ahead - depth - radius;
		touch.hold = self->hold;
		touch.slide = self->slide;
		keep_touch (self, cross, &touch, touch.ahead - touch.thick);
	}
	for (c = 0; grid != NULL && c < 27; c++)
	{
		const guint64 name = name_cell ((gint) floor (grain->x[0] / grid->size) + (gint) (c % 3u) - 1, (gint) floor (grain->x[1] / grid->size) + (gint) (c / 3u % 3u) - 1,
		                                (gint) floor (grain->x[2] / grid->size) + (gint) (c / 9u) - 1);
		const GArray *cell = g_hash_table_lookup (grid->cells, &name);

		for (i = 0; cell != NULL && i < cell->len; i++)
		{
			const Bit     *bit = &g_array_index (grid->bits, Bit, g_array_index (cell, guint, i));
			const gdouble *a = bit->rods->x + 3 * bit->node;
			SoftTouch      touch = { 0 };
			gdouble        way[3], off[3], share, far;

			if (!_lrg_soft_thing_look (LRG_SOFT_THING (bit->rods))->others)
				continue;
			for (k = 0; k < 3; k++)
			{
				way[k] = a[3 + k] - a[k];
				off[k] = grain->x[k] - a[k];
			}
			share = CLAMP (soft_dot (off, way) / soft_dot (way, way), 0.0, 1.0);
			for (k = 0; k < 3; k++)
				off[k] -= share * way[k];
			far = soft_length (off);
			touch.thick = radius + bit->rods->radius[bit->node];
			touch.apart = far - touch.thick;
			if (far > touch.thick + reach || far < 1e-9)
				continue;
			touch.a.kind = SOFT_SIDE_GRAIN;
			touch.a.on.grain = grain;
			side_of_bit (bit, share, &touch.b);
			for (k = 0; k < 3; k++)
				touch.normal[k] = off[k] / far;
			touch.hold = self->hold;
			touch.slide = self->slide;
			touch.key = ((guint64) (0xE0000000u + number) << 32) | bit->index;
			keep_touch (self, cross, &touch, touch.apart);
		}
	}
}

/* A rope has points far apart, and a rod fits between them: both ends of a piece that runs
 * into one are kept off it. */
static void
detect_rope_piece (LrgSoftWorld *self,
                   SoftGrain    *one,
                   SoftGrain    *other,
                   gdouble       radius,
                   gdouble       reach,
                   Grid         *grid,
                   guint         number,
                   GArray       *cross)
{
	gdouble p[6], middle[3];
	guint   c, i, k, e;

	memcpy (p, one->x, sizeof one->x);
	memcpy (p + 3, other->x, sizeof other->x);
	for (k = 0; k < 3; k++)
		middle[k] = 0.5 * (p[k] + p[3 + k]);
	for (c = 0; c < 27; c++)
	{
		const guint64 name = name_cell ((gint) floor (middle[0] / grid->size) + (gint) (c % 3u) - 1, (gint) floor (middle[1] / grid->size) + (gint) (c / 3u % 3u) - 1,
		                                (gint) floor (middle[2] / grid->size) + (gint) (c / 9u) - 1);
		const GArray *cell = g_hash_table_lookup (grid->cells, &name);

		for (i = 0; cell != NULL && i < cell->len; i++)
		{
			const Bit *bit = &g_array_index (grid->bits, Bit, g_array_index (cell, guint, i));
			gdouble    way[3], s, t, far, room;

			if (!_lrg_soft_thing_look (LRG_SOFT_THING (bit->rods))->others)
				continue;
			far = find_nearest (p, bit->rods->x + 3 * bit->node, &s, &t, way);
			room = radius + bit->rods->radius[bit->node];
			/* its points are looked at by themselves */
			if (far > room + reach || far < 1e-9 || s <= 0.0 || s >= 1.0)
				continue;
			for (e = 0; e < 2; e++)
			{
				SoftTouch touch = { 0 };

				touch.a.kind = SOFT_SIDE_GRAIN;
				touch.a.on.grain = e == 0 ? one : other;
				side_of_bit (bit, t, &touch.b);
				for (k = 0; k < 3; k++)
					touch.normal[k] = way[k] / far;
				touch.thick = room;
				touch.apart = far - room;
				touch.hold = self->hold;
				touch.slide = self->slide;
				touch.key = ((guint64) (0xF0000000u + 2u * number + e) << 32) | bit->index;
				keep_touch (self, cross, &touch, touch.apart);
			}
		}
	}
}

/* ==== islands ==== */

static guint
find_root (GArray *units,
           guint   u)
{
	while (g_array_index (units, Unit, u).root != u)
	{
		Unit *unit = &g_array_index (units, Unit, u);

		unit->root = g_array_index (units, Unit, unit->root).root;
		u = unit->root;
	}
	return u;
}

/* the lower number is the root, whatever comes first */
static void
join (GArray *units,
      guint   a,
      guint   b)
{
	a = find_root (units, a);
	b = find_root (units, b);
	if (a < b)
		g_array_index (units, Unit, b).root = a;
	else
		g_array_index (units, Unit, a).root = b;
}

static guint
unit_of (const SoftSide *side)
{
	if (side->kind == SOFT_SIDE_STRAND)
		return side->on.strand.strand->unit;
	if (side->kind == SOFT_SIDE_CELL)
		return side->on.cell.body->unit;
	return G_MAXUINT;
}

static void
free_island (gpointer data)
{
	Island *island = data;

	g_array_unref (island->units);
	g_array_unref (island->guests);
	g_array_unref (island->grains);
	g_array_unref (island->touches);
	g_ptr_array_unref (island->still);
	g_ptr_array_unref (island->still_of);
	g_free (island);
}

/* the island's own of something that does not move; the thing itself else */
static SoftGuest *
take_in (Island    *island,
         SoftGuest *guest)
{
	guint i;

	if (guest->moves)
		return guest;
	for (i = 0; i < island->still_of->len; i++)
		if (g_ptr_array_index (island->still_of, i) == guest)
			return g_ptr_array_index (island->still, i);
	g_ptr_array_add (island->still_of, guest);
	g_ptr_array_add (island->still, g_memdup2 (guest, sizeof *guest));
	return g_ptr_array_index (island->still, island->still->len - 1u);
}

static void
join_guest (GHashTable *owners,
            GArray     *units,
            SoftGuest  *guest,
            guint       unit)
{
	gpointer first;

	if (!guest->moves)
		return;
	first = g_hash_table_lookup (owners, guest);
	if (first == NULL)
		g_hash_table_insert (owners, guest, GUINT_TO_POINTER (unit + 1u));
	else
		join (units, GPOINTER_TO_UINT (first) - 1u, unit);
}

static void
place_side (SoftSide *side,
            Island   *island)
{
	if (side->kind == SOFT_SIDE_BODY)
		side->on.body.guest = take_in (island, side->on.body.guest);
}

static GPtrArray *
make_islands (GArray *units,
              GArray *cross,
              GArray *grains,
              GArray *joints)
{
	GPtrArray             *islands = g_ptr_array_new_with_free_func (free_island);
	g_autoptr(GHashTable)  owners = g_hash_table_new (NULL, NULL);
	g_autoptr(GHashTable)  placed = g_hash_table_new (NULL, NULL);
	g_autofree guint      *grain_unit = g_new (guint, MAX (grains->len, 1u));
	guint                  u, i, e;
	gboolean               more;

	for (i = 0; i < grains->len; i++)
		grain_unit[i] = G_MAXUINT;
	for (u = 0; u < units->len; u++)
	{
		const Unit   *unit = &g_array_index (units, Unit, u);
		const GArray *touches = unit->strand != NULL ? unit->strand->touches : unit->body->touches;

		for (i = 0; i < touches->len; i++)
		{
			const SoftTouch *touch = &g_array_index (touches, SoftTouch, i);

			join_guest (owners, units, touch->b.kind == SOFT_SIDE_BODY ? touch->b.on.body.guest : touch->a.on.body.guest, u);
		}
		for (e = 0; unit->strand != NULL && e < 2; e++)
			if (unit->strand->hold[e].how != LRG_SOFT_HOLD_FREE && unit->strand->guest[e] != NULL)
				join_guest (owners, units, unit->strand->guest[e], u);
	}
	for (i = 0; i < cross->len; i++)
	{
		const SoftTouch *touch = &g_array_index (cross, SoftTouch, i);
		const guint      a = unit_of (&touch->a), b = unit_of (&touch->b);

		if (a != G_MAXUINT && b != G_MAXUINT)
			join (units, a, b);
		else if (touch->a.kind == SOFT_SIDE_GRAIN)
		{
			guint *owner = &grain_unit[touch->a.on.grain - (SoftGrain *) grains->data];

			if (*owner == G_MAXUINT)
				*owner = b;
			else
				join (units, *owner, b);
		}
	}
	/* a body on a joint goes with the other one */
	for (i = 0, more = TRUE; more && i <= joints->len; i++)
	{
		more = FALSE;
		for (e = 0; e < joints->len; e++)
		{
			const SoftTouch *joint = &g_array_index (joints, SoftTouch, e);
			SoftGuest       *a = joint->a.on.body.guest, *b = joint->b.on.body.guest;
			const guint      of_a = GPOINTER_TO_UINT (g_hash_table_lookup (owners, a)), of_b = GPOINTER_TO_UINT (g_hash_table_lookup (owners, b));

			if (of_a != 0 && b->moves && of_b == 0)
				join_guest (owners, units, b, of_a - 1u);
			else if (of_b != 0 && of_a == 0)
				join_guest (owners, units, a, of_b - 1u);
			else if (of_a != 0 && of_b != 0)
			{
				join (units, of_a - 1u, of_b - 1u);
				continue;
			}
			else
				continue;
			more = TRUE;
		}
	}
	/* in the order of their first unit */
	for (u = 0; u < units->len; u++)
	{
		Unit        *unit = &g_array_index (units, Unit, u);
		const guint  root = find_root (units, u);
		Island      *island;
		GArray      *touches = unit->strand != NULL ? unit->strand->touches : unit->body->touches;

		if (root == u)
		{
			island = g_new0 (Island, 1);
			island->units = g_array_new (FALSE, FALSE, sizeof (guint));
			island->guests = g_array_new (FALSE, FALSE, sizeof (SoftGuest *));
			island->grains = g_array_new (FALSE, FALSE, sizeof (SoftGrain *));
			island->touches = g_array_new (FALSE, FALSE, sizeof (SoftTouch *));
			island->still = g_ptr_array_new_with_free_func (g_free);
			island->still_of = g_ptr_array_new ();
			unit->island = islands->len;
			g_ptr_array_add (islands, island);
		}
		unit->island = g_array_index (units, Unit, root).island;
		island = g_ptr_array_index (islands, unit->island);
		g_array_append_val (island->units, u);
		island->detail = MAX (island->detail, _lrg_soft_thing_look (unit->thing)->detail);
		for (i = 0; i < touches->len; i++)
		{
			SoftTouch *touch = &g_array_index (touches, SoftTouch, i);
			SoftGuest *guest = touch->b.kind == SOFT_SIDE_BODY ? touch->b.on.body.guest : touch->a.on.body.guest;

			if (guest->moves && g_hash_table_add (placed, guest))
				g_array_append_val (island->guests, guest);
			place_side (&touch->a, island);
			place_side (&touch->b, island);
			g_array_append_val (island->touches, touch);
		}
		for (e = 0; unit->strand != NULL && e < 2; e++)
			if (unit->strand->hold[e].how != LRG_SOFT_HOLD_FREE && unit->strand->guest[e] != NULL)
			{
				SoftGuest *guest = unit->strand->guest[e];

				if (guest->moves && g_hash_table_add (placed, guest))
					g_array_append_val (island->guests, guest);
				unit->strand->guest[e] = take_in (island, guest);
			}
	}
	for (i = 0; i < cross->len; i++)
	{
		SoftTouch   *touch = &g_array_index (cross, SoftTouch, i);
		const guint  a = unit_of (&touch->a), b = unit_of (&touch->b);
		Island      *island = g_ptr_array_index (islands, g_array_index (units, Unit, a != G_MAXUINT ? a : b).island);

		if (touch->a.kind == SOFT_SIDE_GRAIN && g_hash_table_add (placed, touch->a.on.grain))
			g_array_append_val (island->grains, touch->a.on.grain);
		g_array_append_val (island->touches, touch);
	}
	for (i = 0; i < joints->len; i++)
	{
		SoftTouch  *joint = &g_array_index (joints, SoftTouch, i);
		const guint owner = GPOINTER_TO_UINT (g_hash_table_lookup (owners, joint->a.on.body.guest));
		SoftSide   *sides[2] = { &joint->a, &joint->b };
		Island     *island;

		if (owner == 0)
			continue;
		island = g_ptr_array_index (islands, g_array_index (units, Unit, owner - 1u).island);
		for (e = 0; e < 2; e++)
		{
			SoftGuest *guest = sides[e]->on.body.guest;

			if (guest->moves && g_hash_table_add (placed, guest))
				g_array_append_val (island->guests, guest);
			place_side (sides[e], island);
		}
		g_array_append_val (island->touches, joint);
	}
	return islands;
}

/* The joints of all bodies that touch something soft, and of those on the other side of these.  Solved
 * apart, each side took the bodies for free and learned a frame later what the other had done: a limp
 * arm on a mattress rocked from one end to the other for ever. */
static void
gather_joints (LrgSoftWorld *self,
               const GArray *units,
               gdouble       dt)
{
	g_autoptr(GHashTable) known = g_hash_table_new (NULL, NULL);
	g_autoptr(GPtrArray)  all = g_ptr_array_new ();
	guint                 u, i, k, n;
	gboolean              more = TRUE;

	g_array_set_size (self->joints, 0);
	if (self->physics == NULL || (n = lrg_dynamics_world_get_constraint_count (self->physics)) == 0)
		return;
	for (u = 0; u < units->len; u++)
	{
		const Unit   *unit = &g_array_index (units, Unit, u);
		const GArray *touches = unit->body != NULL ? unit->body->touches : NULL;

		for (i = 0; touches != NULL && i < touches->len; i++)
		{
			const SoftTouch *touch = &g_array_index (touches, SoftTouch, i);
			const SoftGuest *guest = touch->b.kind == SOFT_SIDE_BODY ? touch->b.on.body.guest : touch->a.on.body.guest;

			if (guest->moves)
				g_hash_table_add (known, GUINT_TO_POINTER (guest->id));
		}
	}
	if (g_hash_table_size (known) == 0)
		return;
	for (i = 0; i < n; i++)
	{
		LrgPhysicsConstraint *one = lrg_dynamics_world_get_constraint (self->physics, i);

		if (LRG_IS_JOINT (one) && lrg_physics_constraint_get_enabled (one) && !lrg_joint_is_broken (LRG_JOINT (one)) &&
		    lrg_physics_constraint_get_body_a (one) != LRG_DYNAMICS_WORLD_BODY && lrg_physics_constraint_get_body_b (one) != LRG_DYNAMICS_WORLD_BODY &&
		    lrg_joint_get_kind (LRG_JOINT (one)) != LRG_JOINT_DISTANCE &&
		    lrg_joint_get_axis_mode (LRG_JOINT (one), LRG_JOINT_AXIS_TRANSLATION_X) == LRG_JOINT_AXIS_LOCKED &&
		    lrg_joint_get_axis_mode (LRG_JOINT (one), LRG_JOINT_AXIS_TRANSLATION_Y) == LRG_JOINT_AXIS_LOCKED &&
		    lrg_joint_get_axis_mode (LRG_JOINT (one), LRG_JOINT_AXIS_TRANSLATION_Z) == LRG_JOINT_AXIS_LOCKED)
			g_ptr_array_add (all, one);
	}
	while (more)
	{
		more = FALSE;
		for (i = 0; i < all->len; i++)
		{
			LrgPhysicsConstraint *one = g_ptr_array_index (all, i);
			const guint           ids[2] = { one != NULL ? lrg_physics_constraint_get_body_a (one) : 0, one != NULL ? lrg_physics_constraint_get_body_b (one) : 0 };
			SoftTouch             joint = { 0 };
			SoftGuest            *a, *b;
			gfloat                at[2][3];
			gdouble               p[2][3];

			if (one == NULL || (!g_hash_table_contains (known, GUINT_TO_POINTER (ids[0])) && !g_hash_table_contains (known, GUINT_TO_POINTER (ids[1]))))
				continue;
			g_ptr_array_index (all, i) = NULL;
			more = TRUE;
			a = invite (self, ids[0], dt);
			b = invite (self, ids[1], dt);
			if (a == NULL || b == NULL)
				continue;
			lrg_joint_get_frame_a (LRG_JOINT (one), at[0], NULL);
			lrg_joint_get_frame_b (LRG_JOINT (one), at[1], NULL);
			joint.joint = TRUE;
			joint.a.kind = joint.b.kind = SOFT_SIDE_BODY;
			/* the first is one that moves */
			joint.a.on.body.guest = a->moves ? a : b;
			joint.b.on.body.guest = a->moves ? b : a;
			for (k = 0; k < 3; k++)
			{
				joint.a.on.body.at[k] = at[a->moves ? 0 : 1][k];
				joint.b.on.body.at[k] = at[a->moves ? 1 : 0][k];
			}
			joint.normal[1] = 1.0;
			find_place (&joint.a, p[0]);
			find_place (&joint.b, p[1]);
			for (k = 0; k < 3; k++)
				joint.slip[k] = p[0][k] - p[1][k];
			for (k = 0; k < 2; k++)
				if ((k == 0 ? a : b)->moves)
					g_hash_table_add (known, GUINT_TO_POINTER (ids[k]));
			g_array_append_val (self->joints, joint);
		}
	}
}

/* ==== a frame ==== */

static void
find_drag (LrgSoftWorld *self,
           LrgSoftRods  *rods)
{
	g_autofree gfloat *points = NULL;
	g_autofree gfloat *wind = g_new0 (gfloat, 3 * MAX (rods->n, 1u));
	guint              s, i, k;

	if (self->air <= 0.0 || rods->drag <= 0.0)
	{
		memset (rods->drags, 0, 2 * rods->n * sizeof *rods->drags);
		return;
	}
	if (self->blow != NULL)
	{
		points = g_new (gfloat, 3 * MAX (rods->n, 1u));
		for (i = 0; i < 3 * rods->n; i++)
			points[i] = (gfloat) rods->x[i];
		self->blow (points, wind, 3 * rods->n, self->blow_data);
	}
	else
		for (i = 0; i < 3 * rods->n; i++)
			wind[i] = self->wind[i % 3u];
	for (s = 0; s < rods->strands->len; s++)
	{
		SoftStrand *strand = &g_array_index (rods->strands, SoftStrand, s);

		for (i = strand->first; i < strand->first + strand->n; i++)
		{
			const gdouble l = 0.5 * ((i > strand->first ? rods->length[i - 1u] : 0.0) + (i + 1u < strand->first + strand->n ? rods->length[i] : 0.0));
			const gdouble wide = 2.0 * rods->radius[i] * rods->drag * (0.5 + 0.5 * strand->flat);
			gdouble       off[3], speed, reynolds, thin;

			for (k = 0; k < 3; k++)
			{
				rods->air[3 * i + k] = isfinite (wind[3 * i + k]) ? CLAMP (wind[3 * i + k], -200.0f, 200.0f) : 0.0;
				off[k] = rods->air[3 * i + k] - rods->v[3 * i + k];
			}
			speed = MAX (soft_length (off), 0.01);
			reynolds = self->air * speed * wide / AIR_THICKNESS;
			/* a round bar across the wind: drag by 1 + 10 / Re^(2/3) (known, not looked up);
			 * along it only what clings counts, half as much as across (a guess) */
			thin = 10.0 / pow (MAX (reynolds, 1e-3), 2.0 / 3.0);
			rods->drags[2 * i] = 0.5 * self->air * speed * wide * l * (1.0 + thin);
			rods->drags[2 * i + 1] = 0.5 * self->air * speed * wide * l * 0.5 * MIN (thin, 10.0 / pow (MAX (reynolds, 1e-3), 0.5));
			/* a breeze keeps nobody asleep */
			if (strand->asleep && soft_length (rods->air + 3 * i) > 0.3)
			{
				strand->asleep = FALSE;
				strand->quiet = 0;
			}
		}
	}
}

/* the wind where a soft body is */
static void
find_blow (LrgSoftWorld *self,
           LrgSoftBody  *body)
{
	const SoftThing *it = _lrg_soft_thing_look (LRG_SOFT_THING (body));
	gfloat           at[3], wind[3] = { 0.0f, 0.0f, 0.0f };
	guint            k;

	for (k = 0; k < 3; k++)
		at[k] = (gfloat) (0.5 * (it->low[k] + it->high[k]));
	if (self->blow != NULL)
		self->blow (at, wind, 3, self->blow_data);
	else
		memcpy (wind, self->wind, sizeof wind);
	for (k = 0; k < 3; k++)
		body->blown[k] = isfinite (wind[k]) ? wind[k] : 0.0;
}

static void
add_unit (GArray       *units,
          LrgSoftThing *thing,
          SoftStrand   *strand,
          GArray       *partners,
          gdouble       reach,
          gdouble       dt)
{
	Unit    unit = { 0 };
	GArray **touches;

	unit.thing = thing;
	unit.partners = partners;
	unit.reach = reach;
	unit.dt = dt;
	unit.root = units->len;
	if (strand != NULL)
	{
		unit.rods = LRG_SOFT_RODS (thing);
		unit.strand = strand;
		strand->unit = units->len;
		touches = &strand->touches;
	}
	else
	{
		unit.body = LRG_SOFT_BODY (thing);
		unit.body->unit = units->len;
		touches = &unit.body->touches;
	}
	unit.before = *touches;
	*touches = NULL;
	g_array_append_val (units, unit);
}

/* the corners of cloth and the points of ropes that are near something soft */
static GArray *
gather_grains (LrgSoftWorld *self,
               GArray       *units,
               gdouble       dt)
{
	GArray *grains = g_array_new (FALSE, TRUE, sizeof (SoftGrain));
	gdouble low[3] = { G_MAXDOUBLE, G_MAXDOUBLE, G_MAXDOUBLE }, high[3] = { -G_MAXDOUBLE, -G_MAXDOUBLE, -G_MAXDOUBLE };
	guint   c, i, k, number = 0;

	if (units->len == 0)
		return grains;
	for (i = 0; i < units->len; i++)
	{
		const SoftThing *it = _lrg_soft_thing_look (g_array_index (units, Unit, i).thing);

		for (k = 0; k < 3; k++)
		{
			low[k] = MIN (low[k], it->low[k] - 0.1);
			high[k] = MAX (high[k], it->high[k] + 0.1);
		}
	}
	for (c = 0; c < self->cloths->len; c++)
	{
		LrgCloth     *cloth = g_ptr_array_index (self->cloths, c);
		guint         n = 0;
		const gfloat *x = lrg_cloth_get_positions (cloth, &n), *v = lrg_cloth_get_velocities (cloth, NULL);
		const gdouble mass = lrg_cloth_get_total_mass (cloth) / MAX (n / 3u, 1u);
		gfloat        gravity[3];

		lrg_cloth_get_gravity (cloth, gravity);
		for (i = 0; x != NULL && v != NULL && i < n / 3u && mass > 0.0; i++)
		{
			SoftGrain grain = { 0 };

			if (x[3 * i] < low[0] || x[3 * i] > high[0] || x[3 * i + 1] < low[1] || x[3 * i + 1] > high[1] || x[3 * i + 2] < low[2] || x[3 * i + 2] > high[2] ||
			    lrg_cloth_is_pinned (cloth, i))
				continue;
			grain.owner = G_OBJECT (cloth);
			grain.index = i;
			grain.number = number + i;
			grain.mass = mass;
			for (k = 0; k < 3; k++)
			{
				grain.x[k] = x[3 * i + k];
				grain.v[k] = grain.v1[k] = v[3 * i + k];
				grain.weight[k] = gravity[k];
			}
			g_array_append_val (grains, grain);
		}
		number += n / 3u;
	}
	for (c = 0; c < self->ropes->len; c++)
	{
		RopeIn       *in = &g_array_index (self->ropes, RopeIn, c);
		guint         n = 0;
		const gfloat *x = lrg_rope_get_points (in->rope, &n);
		const gdouble mass = in->mass * lrg_rope_get_length (in->rope) / MAX (n, 1u);
		gboolean      known = in->last->len == 3 * n;

		/* its ends are held */
		for (i = 1; i + 1u < n; i++)
		{
			SoftGrain grain = { 0 };

			if (x[3 * i] < low[0] || x[3 * i] > high[0] || x[3 * i + 1] < low[1] || x[3 * i + 1] > high[1] || x[3 * i + 2] < low[2] || x[3 * i + 2] > high[2])
				continue;
			grain.owner = G_OBJECT (in->rope);
			grain.index = i;
			grain.number = number + i;
			grain.mass = mass;
			for (k = 0; k < 3; k++)
			{
				grain.x[k] = x[3 * i + k];
				grain.v[k] = grain.v1[k] = known ? (x[3 * i + k] - g_array_index (in->last, gfloat, 3 * i + k)) / dt : 0.0;
				grain.weight[k] = self->gravity[k];
			}
			g_array_append_val (grains, grain);
		}
		number += n;
		g_array_set_size (in->last, 0);
		g_array_append_vals (in->last, x, 3 * n);
	}
	return grains;
}

/* What a point of cloth or rope runs into.  Cloth keeps itself off that: it is stiff, and a
 * push for one corner alone is gone after a few of its own substeps. */
static void
give_back_grains (GPtrArray *islands)
{
	guint i, j, k;

	for (i = 0; i < islands->len; i++)
	{
		const Island *island = g_ptr_array_index (islands, i);

		for (j = 0; j < island->touches->len; j++)
		{
			const SoftTouch *touch = g_array_index (island->touches, SoftTouch *, j);
			SoftGrain       *grain = touch->a.on.grain;
			gdouble          b[3];

			if (touch->a.kind != SOFT_SIDE_GRAIN)
				continue;
			if (grain->kept && touch->apart >= grain->near)
				continue;
			find_place (&touch->b, b);
			grain->kept = TRUE;
			grain->near = touch->apart;
			grain->holds = MIN (touch->slide, 1.0);
			for (k = 0; k < 3; k++)
				grain->plane[k] = (gfloat) touch->now[k];
			grain->plane[3] = (gfloat) (soft_dot (touch->now, b) + touch->thick);
		}
		for (j = 0; j < island->grains->len; j++)
		{
			const SoftGrain *grain = g_array_index (island->grains, SoftGrain *, j);

			if (!grain->kept)
				continue;
			if (LRG_IS_CLOTH (grain->owner))
				(void) lrg_cloth_set_vertex_plane (LRG_CLOTH (grain->owner), grain->index, grain->plane);
			else
				(void) lrg_rope_set_point_plane (LRG_ROPE (grain->owner), grain->index, grain->plane, (gfloat) grain->holds);
		}
	}
}

/* what the bodies get now, and what later */
static void
give_back (LrgSoftWorld *self,
           Island       *island,
           gdouble       dt)
{
	guint i, k;

	for (i = 0; i < island->guests->len; i++)
	{
		SoftGuest *guest = g_array_index (island->guests, SoftGuest *, i);
		gdouble    turn[3], torque[3], more[3];
		gfloat     impulse[3], twist[3];

		if (island->broke)
		{
			guest->gone_on = FALSE;
			continue;
		}
		soft_quat_between (guest->q, guest->start_q, turn);
		for (k = 0; k < 3; k++)
		{
			const gdouble mean = (guest->x[k] - guest->start_x[k]) / dt, mean_w = turn[k] / dt;

			impulse[k] = (gfloat) (guest->mass * (mean - guest->start_v[k] - (guest->gravity[k] + guest->outer[k]) * dt));
			more[k] = mean_w - guest->start_w[k] - guest->outer_w[k] * dt;
			guest->later[k] = guest->v[k] - mean;
			guest->later_w[k] = guest->w[k] - mean_w;
			guest->said_v[k] = guest->v[k] - guest->outer[k] * dt;
			guest->said_w[k] = guest->w[k] - guest->outer_w[k] * dt;
		}
		soft_matrix_apply (guest->inertia, more, torque);
		for (k = 0; k < 3; k++)
			twist[k] = (gfloat) torque[k];
		lrg_dynamics_world_apply_impulse (self->physics, guest->id, impulse, NULL, NULL);
		lrg_dynamics_world_apply_angular_impulse (self->physics, guest->id, twist, NULL);
		g_array_append_val (self->owed, guest->id);
	}
	/* a body that sleeps wakes when it is pushed in earnest */
	for (i = 0; i < island->still->len; i++)
	{
		const SoftGuest *copy = g_ptr_array_index (island->still, i);

		if (copy->asleep && copy->mass > 0.0 && soft_length (copy->push) / MAX (island->solves, 1u) > 0.05 * copy->mass * MAX (soft_length (copy->gravity), 1.0))
			lrg_dynamics_world_wake_body (self->physics, copy->id, NULL);
	}
}

static void
rest (LrgSoftWorld *self,
      GArray       *units,
      Island       *island)
{
	gboolean quiet = !island->broke && island->grains->len == 0;       /* cloth and rope never sleep */
	guint    i, k;

	for (i = 0; i < island->units->len; i++)
	{
		Unit         *unit = &g_array_index (units, Unit, g_array_index (island->units, guint, i));
		const gdouble speed = unit->strand != NULL ? find_speed (unit->rods->v + 3 * unit->strand->first, unit->strand->n) : find_speed (unit->body->v, unit->body->n);
		guint        *count = unit->strand != NULL ? &unit->strand->quiet : &unit->body->quiet;
		const guint    n = 3 * (unit->strand != NULL ? unit->strand->n : unit->body->n);
		const gdouble *x = unit->strand != NULL ? unit->rods->x + 3 * unit->strand->first : unit->body->x;
		gdouble       *still = unit->strand != NULL ? unit->rods->still + 3 * unit->strand->first : unit->body->still;

		/* slow is not yet at rest: it must not get anywhere either */
		for (k = 0; *count > 0 && k < n; k++)
			if (fabs (x[k] - still[k]) > QUIET_WAY)
				*count = 0;
		if (speed >= QUIET_SPEED)
			*count = 0;
		else if ((*count)++ == 0)
			memcpy (still, x, n * sizeof *still);
		quiet = quiet && *count >= QUIET_FRAMES;
	}
	for (i = 0; quiet && i < island->guests->len; i++)
	{
		const SoftGuest *guest = g_array_index (island->guests, SoftGuest *, i);

		/* 3 mm/s at the side of something small and round, which is more than 0.1 rad/s */
		quiet = soft_length (guest->v) < 2.0 * QUIET_SPEED && soft_length (guest->w) < (guest->round > 0.0 && guest->round_half <= 0.0 ? MAX (0.25 * QUIET_SPEED / guest->round, 0.1) : 0.1);
	}
	for (i = 0; quiet && i < island->still->len; i++)
	{
		const SoftGuest *guest = g_ptr_array_index (island->still, i);

		quiet = soft_length (guest->start_v) < QUIET_SPEED && soft_length (guest->start_w) < 0.02;
	}
	if (!quiet)
		return;
	for (i = 0; i < island->units->len; i++)
	{
		Unit *unit = &g_array_index (units, Unit, g_array_index (island->units, guint, i));

		if (unit->strand != NULL)
		{
			memset (unit->rods->v + 3 * unit->strand->first, 0, 3 * unit->strand->n * sizeof (gdouble));
			memset (unit->rods->w + 3 * unit->strand->first, 0, 3 * unit->strand->n * sizeof (gdouble));
			unit->strand->asleep = unit->strand->fresh = TRUE;
		}
		else
		{
			memset (unit->body->v, 0, 3 * unit->body->n * sizeof (gdouble));
			unit->body->asleep = unit->body->fresh = TRUE;
		}
	}
	for (i = 0; i < island->guests->len; i++)
	{
		SoftGuest *guest = g_array_index (island->guests, SoftGuest *, i);

		memset (guest->later, 0, sizeof guest->later);
		memset (guest->later_w, 0, sizeof guest->later_w);
		guest->asleep = TRUE;          /* once the step is over */
	}
}

/* How heavy it is, as bits: a load can change where it lies */
static guint
hash_weight (const SoftGuest *guest)
{
	const gfloat weight[3] = { (gfloat) (guest->mass * guest->gravity[0]), (gfloat) (guest->mass * guest->gravity[1]), (gfloat) (guest->mass * guest->gravity[2]) };
	guint32      bits[3];

	memcpy (bits, weight, sizeof bits);
	return ((bits[0] * 31u + bits[1]) * 31u + bits[2]) | 1u;
}

/* What lay on a thing that wakes slept with it.  Left asleep it would count as a wall in this frame,
 * be woken by the push at its end with nothing below that holds it, and fall for a frame: a crate
 * of 3 kg went 6 mm into its pillow. */
static void
rouse (LrgSoftWorld *self,
       const GArray *partners,
       gdouble       dt)
{
	guint i;

	for (i = 0; i < partners->len; i++)
	{
		const Partner *partner = &g_array_index (partners, Partner, i);

		if (!partner->beside || !partner->guest->asleep || !(partner->guest->mass > 0.0))
			continue;
		lrg_dynamics_world_wake_body (self->physics, partner->guest->id, NULL);
		partner->guest->seen = 0;
		(void) invite (self, partner->guest->id, dt);
	}
}

/* something moves that is near a thing which sleeps */
static gboolean
is_disturbed (const GArray *partners,
              SoftThing    *it,
              gdouble       dt)
{
	const guint was = it->beside;
	guint       i;
	gboolean    fast = FALSE;

	(void) dt;
	it->beside = 0;
	for (i = 0; i < partners->len; i++)
	{
		const Partner *partner = &g_array_index (partners, Partner, i);

		/* what is pushed is not at rest, however slow it is: the legs of a table that somebody
		 * leaned on slept, gave way for a frame when it was woken, and it swung for ever */
		fast = fast || partner->crept || partner->guest->pushed || (partner->speed > 2.0 * QUIET_SPEED && !partner->guest->asleep);
		if (partner->beside)
			it->beside += partner->guest->number * 2654435761u + (partner->guest->mass > 0.0 ? hash_weight (partner->guest) : 0u);
	}
	/* what it lay on or under may be gone, or heavier */
	return fast || (was != 0 && it->beside != was);
}

/* cloth or a rope is there */
static gboolean
is_draped (LrgSoftWorld    *self,
           const SoftThing *it)
{
	guint c, i, k;

	for (c = 0; c < self->cloths->len + self->ropes->len; c++)
	{
		gdouble low[3] = { G_MAXDOUBLE, G_MAXDOUBLE, G_MAXDOUBLE }, high[3] = { -G_MAXDOUBLE, -G_MAXDOUBLE, -G_MAXDOUBLE };
		guint   n = 0;
		const gfloat *x = c < self->cloths->len ? lrg_cloth_get_positions (g_ptr_array_index (self->cloths, c), &n) : NULL;

		if (c >= self->cloths->len)
		{
			x = lrg_rope_get_points (g_array_index (self->ropes, RopeIn, c - self->cloths->len).rope, &n);
			n *= 3;
		}
		for (i = 0; x != NULL && i < n; i++)
		{
			k = i % 3u;
			low[k] = MIN (low[k], x[i]);
			high[k] = MAX (high[k], x[i]);
		}
		if (n > 0 && boxes_meet (it->low, it->high, low, high, 0.05))
			return TRUE;
	}
	return FALSE;
}

static void
clear_unit (gpointer data)
{
	Unit *unit = data;

	g_clear_pointer (&unit->before, g_array_unref);
}

static void
do_frame (LrgSoftWorld *self,
          gdouble       dt)
{
	gpointer asked = NULL;
	gfloat   thick = 0.0f;
	g_autoptr(GArray)    units = g_array_new (FALSE, FALSE, sizeof (Unit));
	g_autoptr(GPtrArray) lists = g_ptr_array_new_with_free_func ((GDestroyNotify) g_array_unref);
	g_autoptr(GArray)    grains = NULL;
	g_autoptr(GPtrArray) islands = NULL;
	g_autoptr(GPtrArray) things = NULL;
	GArray              *cross;
	Grid                *grid = NULL;
	gdouble              fall = soft_length (self->gravity) * dt * dt;
	gboolean             among = FALSE;
	gdouble              longest = 0.0;
	Run                  run = { self, units, NULL, dt };
	guint                t, i, j, heavy;

	g_array_set_clear_func (units, clear_unit);
	self->frame++;
	memset (&self->report, 0, sizeof self->report);
	self->report.stiffness = 1.0;
	memcpy (self->laws.gravity, self->gravity, sizeof self->gravity);
	self->laws.air = self->air;
	/* somebody who hears of a break may take things away */
	things = g_ptr_array_copy (self->things, (GCopyFunc) (void (*) (void)) g_object_ref, NULL);
	g_ptr_array_set_free_func (things, g_object_unref);
	for (i = 0; i < self->colliders->len; i++)
	{
		Collider *collider = g_ptr_array_index (self->colliders, i);
		guint     k;
		gdouble   turn[3];

		soft_quat_between (collider->q, collider->q0, turn);
		memcpy (collider->guest.x, collider->x0, sizeof collider->x0);
		memcpy (collider->guest.q, collider->q0, sizeof collider->q0);
		memcpy (collider->guest.start_x, collider->x0, sizeof collider->x0);
		memcpy (collider->guest.start_q, collider->q0, sizeof collider->q0);
		memcpy (collider->guest.place, collider->x0, sizeof collider->x0);
		memcpy (collider->guest.turn, collider->q0, sizeof collider->q0);
		for (k = 0; k < 3; k++)
		{
			collider->guest.v[k] = collider->guest.start_v[k] = (collider->x[k] - collider->x0[k]) / dt;
			collider->guest.w[k] = collider->guest.start_w[k] = turn[k] / dt;
		}
		memcpy (collider->x0, collider->x, sizeof collider->x);
		memcpy (collider->q0, collider->q, sizeof collider->q);
	}
	/* who is awake, and near what */
	for (t = 0; t < things->len; t++)
	{
		LrgSoftThing *thing = g_ptr_array_index (things, t);
		SoftThing    *it = _lrg_soft_thing_look (thing);
		GArray       *partners;
		gdouble       reach;

		if (LRG_IS_SOFT_RODS (thing))
		{
			LrgSoftRods *rods = LRG_SOFT_RODS (thing);

			if (rods->n == 0)
				continue;
			if (!it->measured || !lrg_soft_thing_is_asleep (thing))
				measure_thing (thing, it);
			reach = find_speed (rods->v, rods->n) * dt + 2.0 * fall;
			find_drag (self, rods);
			partners = find_partners (self, thing, it, reach, dt);
			g_ptr_array_add (lists, partners);
			it->slept = it->slept || lrg_soft_thing_is_asleep (thing);
			if (is_disturbed (partners, it, dt))
				lrg_soft_thing_wake (thing);
			if (it->slept && !lrg_soft_thing_is_asleep (thing))
			{
				rouse (self, partners, dt);
				it->slept = FALSE;
			}
			for (i = 0; i < rods->strands->len; i++)
			{
				SoftStrand *strand = &g_array_index (rods->strands, SoftStrand, i);
				guint       e;

				if (strand->n == 0)
					continue;
				for (e = 0; e < 2; e++)
				{
					strand->guest[e] = NULL;
					if (strand->hold[e].how == LRG_SOFT_HOLD_FREE || strand->hold[e].body == LRG_DYNAMICS_WORLD_BODY)
						continue;
					strand->guest[e] = self->physics != NULL ? invite (self, strand->hold[e].body, dt) : NULL;
					if (strand->guest[e] == NULL)
						/* what held it is gone */
						strand->hold[e].how = LRG_SOFT_HOLD_FREE;
					else if (strand->asleep && !strand->guest[e]->asleep && (soft_length (strand->guest[e]->v) > QUIET_SPEED || soft_length (strand->guest[e]->w) > QUIET_SPEED))
						strand->asleep = FALSE;
				}
				if (strand->asleep)
					continue;
				add_unit (units, thing, strand, partners, reach, dt);
				self->report.n_points += strand->n;
			}
			self->report.n_awake += lrg_soft_thing_is_asleep (thing) ? 0u : 1u;
		}
		else
		{
			LrgSoftBody *body = LRG_SOFT_BODY (thing);

			if (!it->measured || !body->asleep)
				measure_thing (thing, it);
			reach = find_speed (body->v, body->n) * dt + 2.0 * fall;
			partners = find_partners (self, thing, it, reach, dt);
			g_ptr_array_add (lists, partners);
			it->slept = it->slept || body->asleep;
			body->let_go = is_disturbed (partners, it, dt);
			if (body->let_go)
				lrg_soft_thing_wake (thing);
			if (body->asleep)
				continue;
			if (it->slept)
				rouse (self, partners, dt);
			it->slept = FALSE;
			if (body->lifts)
				find_blow (self, body);
			add_unit (units, thing, NULL, partners, reach, dt);
			self->report.n_awake++;
			self->report.n_points += body->n;
		}
	}
	/* everybody has seen them where they are */
	for (i = 0; i < self->colliders->len; i++)
	{
		Collider *collider = g_ptr_array_index (self->colliders, i);
		gdouble   away[3];
		guint     k;

		for (k = 0; k < 3; k++)
			away[k] = collider->x[k] - collider->crept[k];
		if (soft_length (away) > CREEPS)
			memcpy (collider->crept, collider->x, sizeof collider->x);
	}
	/* one that moves wakes others that sleep beside it, for the frame to come */
	for (t = 0; t < things->len; t++)
	{
		LrgSoftThing *thing = g_ptr_array_index (things, t);
		SoftThing    *it = _lrg_soft_thing_look (thing);

		if (!it->others || !it->measured || !lrg_soft_thing_is_asleep (thing))
			continue;
		for (i = 0; i < units->len; i++)
		{
			const Unit      *unit = &g_array_index (units, Unit, i);
			const SoftThing *other = _lrg_soft_thing_look (unit->thing);

			if (unit->thing != thing && other->others && unit->reach > 2.0 * fall + 2.0 * QUIET_SPEED * dt && boxes_meet (it->low, it->high, other->low, other->high, unit->reach))
			{
				lrg_soft_thing_wake (thing);
				break;
			}
		}
	}
	for (t = 0; t < things->len; t++)
	{
		LrgSoftThing *thing = g_ptr_array_index (things, t);
		SoftThing    *it = _lrg_soft_thing_look (thing);

		if (it->others && it->measured && lrg_soft_thing_is_asleep (thing) && is_draped (self, it))
			lrg_soft_thing_wake (thing);
	}
	if (units->len == 0)
		goto out;
	spread_work (self, detect, &run, units->len);
	/* soft things among each other */
	cross = g_array_new (FALSE, FALSE, sizeof (SoftTouch));
	grains = gather_grains (self, units, dt);
	for (i = 0; i < self->ropes->len; i++)
	{
		LrgRope *rope = g_array_index (self->ropes, RopeIn, i).rope;

		longest = MAX (longest, 1.2 * lrg_rope_get_length (rope) / (lrg_rope_get_point_count (rope) - 1.0));
	}
	{
		LrgSoftThing *first = NULL;

		for (i = 0; i < units->len; i++)
		{
			const Unit *unit = &g_array_index (units, Unit, i);

			if (unit->strand == NULL)
				continue;
			among = among || _lrg_soft_thing_look (unit->thing)->itself || (first != NULL && first != unit->thing) || grains->len > 0;
			first = unit->thing;
		}
	}
	if (among)
	{
		grid = make_grid (units, longest);
		detect_strands (self, grid, dt, cross);
	}
	for (i = 0; i < units->len; i++)
	{
		Unit            *a = &g_array_index (units, Unit, i);
		const SoftThing *one = _lrg_soft_thing_look (a->thing);

		if (a->body != NULL && one->itself && one->detail >= 0.5)
			detect_skin_in_body (self, a, a, dt, cross);
		for (j = 0; one->others && j < units->len; j++)
		{
			Unit            *b = &g_array_index (units, Unit, j);
			const SoftThing *other = _lrg_soft_thing_look (b->thing);

			if (i == j || b->body == NULL || !other->others || !boxes_meet (one->low, one->high, other->low, other->high, a->reach + b->reach))
				continue;
			if (a->strand != NULL)
				detect_strand_in_body (self, a, b, dt, cross);
			else
				detect_skin_in_body (self, a, b, dt, cross);
		}
	}
	for (i = 0; i < grains->len; i++)
	{
		SoftGrain    *grain = &g_array_index (grains, SoftGrain, i);
		gdouble       radius = 0.005;
		const gdouble reach = find_speed (grain->v, 1) * dt + 2.0 * fall;

		if (LRG_IS_CLOTH (grain->owner))
		{
			/* its middle lies half its thickness off; asked once for each cloth */
			if (grain->owner != asked)
				g_object_get (grain->owner, "thickness", &thick, NULL);
			asked = grain->owner;
			radius = MAX (0.5 * thick, 0.005);
		}
		if (LRG_IS_ROPE (grain->owner))
			for (j = 0; j < self->ropes->len; j++)
				if ((GObject *) g_array_index (self->ropes, RopeIn, j).rope == grain->owner)
					radius = g_array_index (self->ropes, RopeIn, j).radius;
		detect_grain (self, grain, radius, reach, units, grid, dt, cross);
		if (grid != NULL && LRG_IS_ROPE (grain->owner) && i + 1u < grains->len && (grain + 1)->owner == grain->owner && (grain + 1)->index == grain->index + 1u)
			detect_rope_piece (self, grain, grain + 1, radius, reach, grid, grain->number, cross);
	}
	free_grid (grid);
	g_array_sort (cross, compare_touches);
	gather_joints (self, units, dt);
	islands = run.islands = make_islands (units, cross, grains, self->joints);
	heavy = put_heavy_first (islands, units);
	spread_work (self, run_island, &run, islands->len);
	/* the sums that follow go in the order that they had */
	exchange (islands, heavy);
	for (i = 0; i < units->len; i++)
		if (g_array_index (units, Unit, i).body != NULL)
			_lrg_soft_body_tear (g_array_index (units, Unit, i).body, dt);
	for (i = 0; i < islands->len; i++)
	{
		Island *island = g_ptr_array_index (islands, i);

		self->report.n_solves += island->solves;
		self->report.n_rounds += island->rounds;
		self->report.error = MAX (self->report.error, island->error);
		for (j = 0; j < island->touches->len; j++)
			self->report.n_touches += g_array_index (island->touches, SoftTouch *, j)->on && !g_array_index (island->touches, SoftTouch *, j)->joint;
		if (island->broke)
			lrg_debug (LRG_LOG_DOMAIN_PHYSICS, "a soft thing was put back: it could not be solved");
		for (j = 0; j < island->units->len; j++)
		{
			const LrgSoftBody *body = g_array_index (units, Unit, g_array_index (island->units, guint, j)).body;

			if (body != NULL)
				self->report.stiffness = MIN (self->report.stiffness, body->tame);
		}
		rest (self, units, island);
		if (self->physics != NULL)
			give_back (self, island, dt);
	}
	for (t = 0; t < self->colliders->len; t++)
	{
		Collider *collider = g_ptr_array_index (self->colliders, t);
		guint     k;

		memset (collider->push, 0, sizeof collider->push);
		for (i = 0; i < islands->len; i++)
		{
			const Island *island = g_ptr_array_index (islands, i);

			for (j = 0; j < island->still_of->len; j++)
				for (k = 0; g_ptr_array_index (island->still_of, j) == &collider->guest && k < 3; k++)
					collider->push[k] += ((const SoftGuest *) g_ptr_array_index (island->still, j))->push[k] / MAX (island->solves, 1u);
		}
	}
	give_back_grains (islands);
	g_array_unref (self->cross);
	self->cross = cross;
	/* the copies are gone after this */
	for (i = 0; i < units->len; i++)
	{
		Unit *unit = &g_array_index (units, Unit, i);

		if (unit->strand != NULL)
			unit->strand->guest[0] = unit->strand->guest[1] = NULL;
	}
out:
	for (t = 0; t < things->len; t++)
	{
		LrgSoftThing *thing = g_ptr_array_index (things, t);

		if (LRG_IS_SOFT_RODS (thing))
			_lrg_soft_rods_end_step (LRG_SOFT_RODS (thing), dt);
		else
			_lrg_soft_body_end_step (LRG_SOFT_BODY (thing), dt);
	}
	if (self->friction != NULL && self->frame % 64u == 0)
		g_hash_table_foreach_remove (self->frictions, friction_is_old, self);
}

static gboolean
guest_is_gone (gpointer key,
               gpointer value,
               gpointer user_data)
{
	return ((LrgSoftWorld *) user_data)->frame - ((SoftGuest *) value)->seen > 2u;
}

static void
before_bodies (LrgDynamicsWorld *physics,
               gfloat            dt,
               LrgSoftWorld     *self)
{
	gfloat gravity[3];
	guint  k;

	lrg_dyn_world_get_gravity (physics, gravity);
	for (k = 0; k < 3; k++)
		self->gravity[k] = gravity[k];
	g_array_set_size (self->owed, 0);
	do_frame (self, dt);
	g_hash_table_foreach_remove (self->guests, guest_is_gone, self);
}

static void
after_bodies (LrgDynamicsWorld *physics,
              gfloat            dt,
              LrgSoftWorld     *self)
{
	guint i, k;

	(void) dt;
	for (i = 0; i < self->owed->len; i++)
	{
		SoftGuest *guest = g_hash_table_lookup (self->guests, GUINT_TO_POINTER (g_array_index (self->owed, guint, i)));
		gdouble    torque[3];
		gfloat     impulse[3], twist[3];

		if (guest == NULL)
			continue;
		if (guest->asleep)
		{
			static const gfloat still[3] = { 0.0f, 0.0f, 0.0f };

			/* what holds it sleeps, so it has to as well */
			lrg_dynamics_world_set_linear_velocity (physics, guest->id, still, NULL);
			lrg_dynamics_world_set_angular_velocity (physics, guest->id, still, NULL);
			lrg_dyn_set_body_rest (physics, guest->id, G_MAXUINT16, TRUE, FALSE);
			guest->gone_on = FALSE;
			continue;
		}
		soft_matrix_apply (guest->inertia, guest->later_w, torque);
		for (k = 0; k < 3; k++)
		{
			impulse[k] = (gfloat) (guest->mass * guest->later[k]);
			twist[k] = (gfloat) torque[k];
		}
		lrg_dynamics_world_apply_impulse (physics, guest->id, impulse, NULL, NULL);
		lrg_dynamics_world_apply_angular_impulse (physics, guest->id, twist, NULL);
	}
	g_array_set_size (self->owed, 0);
}

/* ==== the object ==== */

static void
free_collider (gpointer data)
{
	Collider *collider = data;

	g_object_unref (collider->shape);
	g_free (collider);
}

static void
clear_rope (gpointer data)
{
	RopeIn *in = data;

	g_clear_object (&in->rope);
	g_clear_pointer (&in->last, g_array_unref);
}

static void
lrg_soft_world_dispose (GObject *object)
{
	LrgSoftWorld *self = LRG_SOFT_WORLD (object);

	while (self->things != NULL && self->things->len > 0)
		lrg_soft_world_remove (self, g_ptr_array_index (self->things, self->things->len - 1u));
	lrg_soft_world_set_physics (self, NULL, 0);
	lrg_soft_world_set_air_func (self, NULL, NULL, NULL);
	lrg_soft_world_set_friction_func (self, NULL, NULL, NULL);
	G_OBJECT_CLASS (lrg_soft_world_parent_class)->dispose (object);
}

static void
lrg_soft_world_finalize (GObject *object)
{
	LrgSoftWorld *self = LRG_SOFT_WORLD (object);

	if (self->pool != NULL)
		g_thread_pool_free (self->pool, FALSE, TRUE);
	g_mutex_clear (&self->lock);
	g_cond_clear (&self->done);
	g_ptr_array_unref (self->things);
	g_ptr_array_unref (self->colliders);
	g_ptr_array_unref (self->cloths);
	g_array_unref (self->ropes);
	g_array_unref (self->joints);
	g_array_unref (self->cross);
	g_array_unref (self->owed);
	g_hash_table_unref (self->guests);
	g_clear_pointer (&self->covers, g_hash_table_unref);
	g_hash_table_unref (self->frictions);
	G_OBJECT_CLASS (lrg_soft_world_parent_class)->finalize (object);
}

static void
lrg_soft_world_class_init (LrgSoftWorldClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_soft_world_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_soft_world_finalize;
}

static void
lrg_soft_world_init (LrgSoftWorld *self)
{
	g_mutex_init (&self->lock);
	g_cond_init (&self->done);
	self->things = g_ptr_array_new_with_free_func (g_object_unref);
	self->colliders = g_ptr_array_new_with_free_func (free_collider);
	self->cloths = g_ptr_array_new_with_free_func (g_object_unref);
	self->joints = g_array_new (FALSE, FALSE, sizeof (SoftTouch));
	self->ropes = g_array_new (FALSE, FALSE, sizeof (RopeIn));
	g_array_set_clear_func (self->ropes, clear_rope);
	self->cross = g_array_new (FALSE, FALSE, sizeof (SoftTouch));
	self->owed = g_array_new (FALSE, FALSE, sizeof (guint));
	self->guests = g_hash_table_new_full (NULL, NULL, NULL, g_free);
	self->frictions = g_hash_table_new_full (hash_pair, same_pair, g_free, g_free);
	self->gravity[1] = -9.81;
	self->substeps = 4;
	self->rounds = 60;
	self->hold = 0.6;
	self->slide = 0.5;
	self->air = 1.2;
	self->laws.damping = 1.0;
	self->laws.yielding = 1.0;
	self->laws.comes_back = 1.5;
}

G_DEFINE_BOXED_TYPE (LrgSoftReport, lrg_soft_report, lrg_soft_report_copy, lrg_soft_report_free)

LrgSoftReport *
lrg_soft_report_copy (const LrgSoftReport *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_soft_report_free (LrgSoftReport *self)
{
	g_free (self);
}

LrgSoftWorld *
lrg_soft_world_new (void)
{
	return g_object_new (LRG_TYPE_SOFT_WORLD, NULL);
}

void
lrg_soft_world_set_physics (LrgSoftWorld     *self,
                            LrgDynamicsWorld *physics,
                            guint32           layer_mask)
{
	guint i;

	g_return_if_fail (LRG_IS_SOFT_WORLD (self));
	g_return_if_fail (physics == NULL || LRG_IS_DYNAMICS_WORLD (physics));
	self->mask = layer_mask;
	if (physics == self->physics)
		return;
	for (i = 0; i < 2 && self->physics != NULL; i++)
		g_clear_signal_handler (&self->handlers[i], self->physics);
	g_hash_table_remove_all (self->guests);
	g_set_object (&self->physics, physics);
	if (physics == NULL)
		return;
	self->handlers[0] = g_signal_connect (physics, "pre-substep", G_CALLBACK (before_bodies), self);
	self->handlers[1] = g_signal_connect (physics, "post-substep", G_CALLBACK (after_bodies), self);
}

LrgDynamicsWorld *
lrg_soft_world_get_physics (LrgSoftWorld *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_WORLD (self), NULL);
	return self->physics;
}

void
lrg_soft_world_add (LrgSoftWorld *self,
                    LrgSoftThing *thing)
{
	SoftThing *it;

	g_return_if_fail (LRG_IS_SOFT_WORLD (self));
	g_return_if_fail (LRG_IS_SOFT_THING (thing));
	it = _lrg_soft_thing_look (thing);
	g_return_if_fail (it->world == NULL);
	it->world = self;
	it->measured = FALSE;
	g_ptr_array_add (self->things, g_object_ref (thing));
}

gboolean
lrg_soft_world_remove (LrgSoftWorld *self,
                       LrgSoftThing *thing)
{
	SoftThing *it;
	guint      i;

	g_return_val_if_fail (LRG_IS_SOFT_WORLD (self), FALSE);
	g_return_val_if_fail (LRG_IS_SOFT_THING (thing), FALSE);
	if (!g_ptr_array_find (self->things, thing, &i))
		return FALSE;
	it = _lrg_soft_thing_look (thing);
	it->world = NULL;
	/* others may have rested on it */
	for (; it->measured && self->things->len > 0;)
	{
		guint j;

		for (j = 0; j < self->things->len; j++)
		{
			LrgSoftThing    *other = g_ptr_array_index (self->things, j);
			const SoftThing *look = _lrg_soft_thing_look (other);

			if (other != thing && look->measured && boxes_meet (it->low, it->high, look->low, look->high, 0.05))
				lrg_soft_thing_wake (other);
		}
		if (self->physics != NULL)
		{
			g_autoptr(GArray) ids = NULL;
			gfloat            low[3], high[3];

			for (j = 0; j < 3; j++)
			{
				low[j] = (gfloat) it->low[j] - 0.05f;
				high[j] = (gfloat) it->high[j] + 0.05f;
			}
			ids = lrg_dynamics_world_overlap_aabb (self->physics, low, high, self->mask);
			for (j = 0; ids != NULL && j < ids->len; j++)
				(void) lrg_dynamics_world_wake_body (self->physics, g_array_index (ids, guint, j), NULL);
		}
		break;
	}
	g_array_set_size (self->cross, 0);
	g_hash_table_remove_all (self->frictions);
	g_ptr_array_remove_index (self->things, i);
	return TRUE;
}

guint
lrg_soft_world_get_n_things (LrgSoftWorld *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_WORLD (self), 0);
	return self->things->len;
}

LrgSoftThing *
lrg_soft_world_get_thing (LrgSoftWorld *self,
                          guint         index)
{
	g_return_val_if_fail (LRG_IS_SOFT_WORLD (self), NULL);
	return index < self->things->len ? g_ptr_array_index (self->things, index) : NULL;
}

void
lrg_soft_world_step (LrgSoftWorld *self,
                     gdouble       dt)
{
	g_return_if_fail (LRG_IS_SOFT_WORLD (self));
	if (self->physics != NULL || !(dt > 0.0) || !isfinite (dt))
		return;
	do_frame (self, MIN (dt, 0.1));
}

void
lrg_soft_world_set_gravity (LrgSoftWorld *self,
                            const gfloat *gravity)
{
	guint k;

	g_return_if_fail (LRG_IS_SOFT_WORLD (self));
	g_return_if_fail (gravity != NULL && isfinite (gravity[0]) && isfinite (gravity[1]) && isfinite (gravity[2]));
	for (k = 0; k < 3; k++)
		self->gravity[k] = gravity[k];
	for (k = 0; k < self->things->len; k++)
		lrg_soft_thing_wake (g_ptr_array_index (self->things, k));
}

void
lrg_soft_world_set_quality (LrgSoftWorld *self,
                            guint         substeps,
                            guint         rounds)
{
	g_return_if_fail (LRG_IS_SOFT_WORLD (self));
	self->substeps = CLAMP (substeps, 1u, LRG_SOFT_MAX_SUBSTEPS);
	self->rounds = CLAMP (rounds, 1u, 1000u);
}

void
lrg_soft_world_get_quality (LrgSoftWorld *self,
                            guint        *out_substeps,
                            guint        *out_rounds)
{
	g_return_if_fail (LRG_IS_SOFT_WORLD (self));
	if (out_substeps != NULL)
		*out_substeps = self->substeps;
	if (out_rounds != NULL)
		*out_rounds = self->rounds;
}

void
lrg_soft_world_set_threads (LrgSoftWorld *self,
                            guint         threads)
{
	g_return_if_fail (LRG_IS_SOFT_WORLD (self));
	self->threads = MIN (threads, 64u);
}

void
lrg_soft_world_set_laws (LrgSoftWorld *self,
                         gdouble       damping,
                         gdouble       yielding,
                         gdouble       comes_back)
{
	g_return_if_fail (LRG_IS_SOFT_WORLD (self));
	self->laws.damping = isfinite (damping) ? MAX (damping, 0.0) : 1.0;
	self->laws.yielding = isfinite (yielding) ? CLAMP (yielding, 0.0, 1.0) : 1.0;
	self->laws.comes_back = isfinite (comes_back) ? MAX (comes_back, 0.0) : 1.5;
}

void
lrg_soft_world_set_friction (LrgSoftWorld *self,
                             gdouble       at_rest,
                             gdouble       sliding)
{
	g_return_if_fail (LRG_IS_SOFT_WORLD (self));
	g_return_if_fail (isfinite (at_rest) && isfinite (sliding));
	self->slide = CLAMP (sliding, 0.0, 10.0);
	self->hold = CLAMP (at_rest, self->slide, 10.0);
}

void
lrg_soft_world_set_friction_func (LrgSoftWorld        *self,
                                  LrgSoftFrictionFunc  func,
                                  gpointer             user_data,
                                  GDestroyNotify       destroy)
{
	g_return_if_fail (LRG_IS_SOFT_WORLD (self));
	if (self->friction_destroy != NULL)
		self->friction_destroy (self->friction_data);
	self->friction = func;
	self->friction_data = user_data;
	self->friction_destroy = destroy;
	g_hash_table_remove_all (self->frictions);
}

void
lrg_soft_world_set_air (LrgSoftWorld *self,
                        gdouble       density,
                        const gfloat *wind)
{
	guint k;

	g_return_if_fail (LRG_IS_SOFT_WORLD (self));
	self->air = isfinite (density) ? CLAMP (density, 0.0, 2000.0) : 1.2;
	for (k = 0; k < 3; k++)
		self->wind[k] = wind != NULL && isfinite (wind[k]) ? wind[k] : 0.0f;
}

void
lrg_soft_world_set_air_func (LrgSoftWorld   *self,
                             LrgSoftAirFunc  func,
                             gpointer        user_data,
                             GDestroyNotify  destroy)
{
	g_return_if_fail (LRG_IS_SOFT_WORLD (self));
	if (self->blow_destroy != NULL)
		self->blow_destroy (self->blow_data);
	self->blow = func;
	self->blow_data = user_data;
	self->blow_destroy = destroy;
}

guint
lrg_soft_world_add_collider (LrgSoftWorld    *self,
                             LrgPhysicsShape *shape,
                             const gfloat    *matrix)
{
	Collider *collider;

	g_return_val_if_fail (LRG_IS_SOFT_WORLD (self), 0);
	g_return_val_if_fail (LRG_IS_PHYSICS_SHAPE (shape) && matrix != NULL, 0);
	collider = g_new0 (Collider, 1);
	collider->id = ++self->next_collider;
	collider->shape = g_object_ref (shape);
	_lrg_soft_read_matrix (matrix, collider->x, collider->q);
	memcpy (collider->x0, collider->x, sizeof collider->x);
	memcpy (collider->q0, collider->q, sizeof collider->q);
	memcpy (collider->crept, collider->x, sizeof collider->x);
	collider->guest.id = LRG_DYNAMICS_WORLD_BODY;
	collider->guest.number = ++self->next_number;
	collider->guest.shape = shape;
	collider->guest.h = 0.0;
	g_ptr_array_add (self->colliders, collider);
	return collider->id;
}

static Collider *
find_collider (LrgSoftWorld *self,
               guint         collider,
               guint        *out_index)
{
	guint i;

	for (i = 0; i < self->colliders->len; i++)
		if (((Collider *) g_ptr_array_index (self->colliders, i))->id == collider)
		{
			*out_index = i;
			return g_ptr_array_index (self->colliders, i);
		}
	return NULL;
}

gboolean
lrg_soft_world_move_collider (LrgSoftWorld *self,
                              guint         collider,
                              const gfloat *matrix)
{
	Collider *c;
	guint     i;

	g_return_val_if_fail (LRG_IS_SOFT_WORLD (self), FALSE);
	g_return_val_if_fail (matrix != NULL, FALSE);
	c = find_collider (self, collider, &i);
	if (c == NULL)
		return FALSE;
	_lrg_soft_read_matrix (matrix, c->x, c->q);
	return TRUE;
}

gboolean
lrg_soft_world_get_collider_push (LrgSoftWorld *self,
                                  guint         collider,
                                  gfloat       *out_push)
{
	const Collider *c;
	guint           i, k;

	g_return_val_if_fail (out_push != NULL, FALSE);
	out_push[0] = out_push[1] = out_push[2] = 0.0f;
	g_return_val_if_fail (LRG_IS_SOFT_WORLD (self), FALSE);
	c = find_collider (self, collider, &i);
	if (c == NULL)
		return FALSE;
	for (k = 0; k < 3; k++)
		out_push[k] = (gfloat) c->push[k];
	return TRUE;
}

gboolean
lrg_soft_world_remove_collider (LrgSoftWorld *self,
                                guint         collider)
{
	guint i, k;

	g_return_val_if_fail (LRG_IS_SOFT_WORLD (self), FALSE);
	if (find_collider (self, collider, &i) == NULL)
		return FALSE;
	g_ptr_array_remove_index (self->colliders, i);
	for (k = 0; k < self->things->len; k++)
		lrg_soft_thing_wake (g_ptr_array_index (self->things, k));
	return TRUE;
}

void
lrg_soft_world_add_cloth (LrgSoftWorld *self,
                          LrgCloth     *cloth)
{
	g_return_if_fail (LRG_IS_SOFT_WORLD (self));
	g_return_if_fail (LRG_IS_CLOTH (cloth));
	if (!g_ptr_array_find (self->cloths, cloth, NULL))
		g_ptr_array_add (self->cloths, g_object_ref (cloth));
}

gboolean
lrg_soft_world_remove_cloth (LrgSoftWorld *self,
                             LrgCloth     *cloth)
{
	g_return_val_if_fail (LRG_IS_SOFT_WORLD (self), FALSE);
	return g_ptr_array_remove (self->cloths, cloth);
}

gboolean
_lrg_soft_world_get_worked (LrgSoftWorld *self,
                            guint         body,
                            gdouble      *out)
{
	const SoftGuest *guest = g_hash_table_lookup (self->guests, GUINT_TO_POINTER (body));

	/* it is kept for some frames after it has left */
	if (guest != NULL && guest->seen != self->frame)
		guest = NULL;
	out[0] = guest != NULL ? guest->worked[0] : 0.0;
	out[1] = guest != NULL ? guest->worked[1] : 0.0;
	out[2] = guest != NULL ? guest->worked[2] : 0.0;
	return guest != NULL;
}

void
lrg_soft_world_add_rope (LrgSoftWorld *self,
                         LrgRope      *rope,
                         gdouble       mass,
                         gdouble       radius)
{
	RopeIn in;

	g_return_if_fail (LRG_IS_SOFT_WORLD (self));
	g_return_if_fail (LRG_IS_ROPE (rope));
	g_return_if_fail (mass > 0.0 && isfinite (mass) && radius > 0.0 && isfinite (radius));
	lrg_soft_world_remove_rope (self, rope);
	in.rope = g_object_ref (rope);
	in.mass = mass;
	in.radius = radius;
	in.last = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_array_append_val (self->ropes, in);
}

gboolean
lrg_soft_world_remove_rope (LrgSoftWorld *self,
                            LrgRope      *rope)
{
	guint i;

	g_return_val_if_fail (LRG_IS_SOFT_WORLD (self), FALSE);
	for (i = 0; i < self->ropes->len; i++)
		if (g_array_index (self->ropes, RopeIn, i).rope == rope)
		{
			g_array_remove_index (self->ropes, i);
			return TRUE;
		}
	return FALSE;
}

void
lrg_soft_world_get_report (LrgSoftWorld  *self,
                           LrgSoftReport *out_report)
{
	g_return_if_fail (LRG_IS_SOFT_WORLD (self));
	g_return_if_fail (out_report != NULL);
	*out_report = self->report;
}
