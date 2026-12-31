/* lrg-stride.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The body is moved from outside; from how fast it goes follow the length of the stride, how
 * long a foot is down, the force on it, and where it has to be put so that the body goes over
 * it.  What goes along the ground follows from where the foot is under the body.  Where that
 * is more than the ground holds, the foot slides, by the force that is too much.
 *
 * Ahead is (cos turn, 0, -sin turn) and right is (sin turn, 0, cos turn), as with rigs.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-footwear-private.h"
#include "lrg-stride.h"

#define G             (9.80665)
#define STATE_VERSION (1u)
#define REACHES       (0.015)   /* m that a sole has to go beyond a soil until what lies under it bears all; a guess */
#define SLOW          (0.06)    /* m/s for a leg of 1 m: that is standing */
#define RUNS          (0.5)     /* v2 / (g leg) where a walk goes over into a run (Alexander) */
#define WALKS         (0.4)     /* and back */
#define SMOOTH        (0.10)    /* s over which the speed of the body is felt */
#define AIMS          (2.3)     /* legs over the ground: there the force on a foot points to; set so that a walk pushes 0.17 to 0.22 of the load along, as measured (Redfern et al. 2001) */
#define APART         (0.085)   /* of the leg from the middle line to a foot; steps are 8 to 16 cm apart */
#define FAR_OFF       (0.16)    /* of the leg: who stands puts a foot back that is so far away */
#define PUT_BACK      (0.36)    /* s that it takes */
#define JUMPED        (15.0)    /* m/s: it did not walk there */
#define STEP_UP       (0.55)    /* of the leg: no foot goes higher or lower than that */
#define EDGE          (0.03)    /* m between heel and toe: that is the edge of a step */
#define FEELS         (0.03)    /* m of a slip that one feels (Strandberg 1983) */
#define TOO_FAR       (0.10)    /* m, and */
#define TOO_FAST      (0.5)     /* m/s: then one falls (the same) */
#define SLIDES_WITH   (0.35)    /* of the body goes along when a foot slides; a guess */
#define SLIDING       (0.85)    /* friction of a sole that slides, by that of one that holds; a guess */
#define CATCHES       (1.7)     /* times as fast comes the next foot when one slips; a guess: 0.2 s instead of 0.35 */
#define CROUCHES      (0.36)    /* of the leg that hips go down at the most */
#define CLOGS         (0.35)    /* of the room between lugs of 2 cm that one step in mud fills; a guess */
#define SHEDS         (0.12)    /* of what is there falls out with a step on hard ground; a guess */
#define GIVES_MUD     (0.32)    /* of the mud on a sole stays on a hard floor with each step; a guess, a trail of 6 to 10 */
#define GIVES_WATER   (0.40)    /* of the water; the same */
#define DRIES         (240.0)   /* s until a third of the water on a sole is left */
#define BURIED        (0.5)     /* of the grooves are full: from there on mud comes over the lugs; a guess */
#define MUDDY         (0.20)    /* friction of a hard floor under a sole full of mud; a guess */
#define WEARS         (1.0e-10) /* m of tread for each J rubbed into it and each m2 of it; a guess */

typedef struct
{
	gboolean        down;
	gdouble         at[3];
	gdouble         normal[3];
	gdouble         turn;
	gdouble         roll;
	gdouble         part;
	gdouble         load;
	gdouble         push[2];
	gdouble         holds;
	gdouble         sunk;
	gdouble         slid;
	gdouble         slide[2];       /* m/s ahead and to the right */
	gdouble         slope;          /* of the slip that the soil feels, m */
	gdouble         from[3];        /* where it was lifted */
	gdouble         from_turn;
	gdouble         to[3];          /* where it goes */
	gdouble         alone;          /* s that a single step while standing has gone on, or -1 */
	gboolean        felt;           /* this slip was counted */
	LrgStrideGround ground;         /* that it is on */
	LrgSoleState    sole;
} Foot;

struct _LrgStride
{
	GObject              parent_instance;
	gdouble              leg;
	gdouble              mass;
	gdouble              care;
	gdouble              crouch;
	gdouble              dir[2];        /* the way it goes, ahead and to the right, 1 long */
	LrgFootwear         *footwear;
	LrgFootwear         *bare;
	LrgFootwearSpec      shoe;
	LrgStrideGroundFunc  func;
	gpointer             func_data;
	GDestroyNotify       func_free;

	gboolean             placed;
	gdouble              at[3];
	gdouble              turn;
	gdouble              way[2];        /* m/s along x and z, smoothed */
	gdouble              turning;       /* rad/s */
	gdouble              phase;
	gdouble              gives;
	gdouble              drop;
	guint                slips;
	gboolean             runs;
	gboolean             walks;         /* or runs: it does not stand */
	gboolean             falls;
	Foot                 feet[2];
};

static void lrg_stride_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgStride, lrg_stride, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_stride_stateful_init))

/* ==========================================================================
 * Laws
 * ========================================================================== */

static gdouble
ease (gdouble x)
{
	x = CLAMP (x, 0.0, 1.0);
	return x * x * (3.0 - 2.0 * x);
}

static gdouble
mix (gdouble a,
     gdouble b,
     gdouble t)
{
	return a + (b - a) * t;
}

/* a line through points, x upwards */
static gdouble
along_points (const gdouble (*points)[2],
              guint           n,
              gdouble         x)
{
	guint i;

	if (x <= points[0][0])
		return points[0][1];
	for (i = 1; i < n; i++)
		if (x < points[i][0])
			return mix (points[i - 1][1], points[i][1], ease ((x - points[i - 1][0]) / (points[i][0] - points[i - 1][0])));
	return points[n - 1][1];
}

gdouble
lrg_stride_get_length (gdouble leg,
                       gdouble speed)
{
	g_return_val_if_fail (leg > 0.0, 0.0);
	if (!(speed > 0.0))
		return 0.0;
	return 2.3 * leg * lrg_det_pow (speed * speed / (G * leg), 0.3);
}

/* how much of the stride a foot is down: 0.65 for a stroll, 0.62 for a walk, 0.35 and less
 * for a run */
static gdouble
find_duty (gdouble  froude,
           gboolean runs)
{
	if (runs)
		return MAX (0.42 - 0.075 * sqrt (froude), 0.2);
	return 0.665 - 0.105 * sqrt (froude);
}

gdouble
lrg_stride_get_force (gdouble duty,
                      gdouble part,
                      gdouble care)
{
	/* how deep the saddle is: 0.4 at a usual walk, none where both feet are in the air */
	const gdouble saddle = 0.4 * CLAMP ((duty - 0.5) / 0.1, 0.0, 1.0) * (1.0 - 0.6 * CLAMP (care, 0.0, 1.0));
	const gdouble t = part - 0.5;

	if (!(duty > 0.0) || !(part > 0.0) || !(part < 1.0))
		return 0.0;
	return G_PI / (4.0 * duty * (1.0 + saddle / 3.0)) * (lrg_det_cos (G_PI * t) - saddle * lrg_det_cos (3.0 * G_PI * t));
}

/* How the foot rolls over its time on the ground: down with the heel, flat, up over the ball.
 * As the walk and run of our people have it, in degrees. */
static gdouble
find_roll (gdouble  part,
           gboolean runs,
           gdouble  care)
{
	static const gdouble walk[][2] = { { 0.0, -20.0 }, { 0.13, 0.0 }, { 0.55, 0.0 }, { 0.80, 20.0 }, { 1.0, 50.0 } };
	static const gdouble run[][2] = { { 0.0, -8.0 }, { 0.19, 0.0 }, { 0.50, 0.0 }, { 1.0, 52.0 } };
	gdouble              roll = runs ? along_points (run, G_N_ELEMENTS (run), part) : along_points (walk, G_N_ELEMENTS (walk), part);

	/* one who takes care puts it down flat */
	if (roll < 0.0)
		roll *= 1.0 - care;
	else
		roll *= 1.0 - 0.6 * care;
	return roll * G_PI / 180.0;
}

/* The same in the air: the toes come up, and the heel is ready. */
static gdouble
find_air_roll (gdouble  part,
               gboolean runs,
               gdouble  care)
{
	static const gdouble walk[][2] = { { 0.0, 50.0 }, { 0.35, 26.0 }, { 0.75, -12.0 }, { 1.0, -20.0 } };
	static const gdouble run[][2] = { { 0.0, 52.0 }, { 0.30, 60.0 }, { 0.57, 20.0 }, { 0.83, -10.0 }, { 1.0, -8.0 } };
	gdouble              roll = runs ? along_points (run, G_N_ELEMENTS (run), part) : along_points (walk, G_N_ELEMENTS (walk), part);

	roll *= roll < 0.0 ? 1.0 - care : 1.0 - 0.6 * care;
	return roll * G_PI / 180.0;
}

/* ==========================================================================
 * The ground
 * ========================================================================== */

static gboolean
look (LrgStride       *self,
      gdouble          x,
      gdouble          z,
      LrgStrideGround *out)
{
	gdouble  size;
	gboolean any = TRUE;

	memset (out, 0, sizeof *out);
	out->height = self->at[1];
	out->normal[1] = 1.0;
	out->friction = 0.75;
	out->friction_wet = 0.5;
	if (self->func != NULL)
		any = self->func (x, self->at[1], z, out, self->func_data);
	size = sqrt (out->normal[0] * out->normal[0] + out->normal[1] * out->normal[1] + out->normal[2] * out->normal[2]);
	if (!any || !isfinite (out->height) || !(size > 0.0) || !isfinite (size) || !(out->normal[1] > 0.0) || fabs (out->height - self->at[1]) > STEP_UP * self->leg)
	{
		/* nothing there that a foot could be put on: as high as the body stands */
		out->height = self->at[1];
		out->normal[0] = out->normal[2] = 0.0;
		out->normal[1] = 1.0;
		return FALSE;
	}
	out->normal[0] /= size;
	out->normal[1] /= size;
	out->normal[2] /= size;
	if (!(out->friction > 0.0))
		out->friction = 0.0;
	if (!(out->friction_wet > 0.0))
		out->friction_wet = 0.0;
	return TRUE;
}

/* What there is to stand on at a place.  On the edge of a step a foot is put so that all of
 * it is on one tread; @x and @z change then. */
static void
find_place (LrgStride       *self,
            gdouble         *x,
            gdouble         *z,
            gdouble          turn,
            LrgStrideGround *out)
{
	const gdouble   ahead[2] = { lrg_det_cos (turn), -lrg_det_sin (turn) };
	const gdouble   half = 0.42 * self->shoe.length;
	LrgStrideGround heel;
	LrgStrideGround toe;
	gdouble         slope;
	guint           i;

	(void) look (self, *x, *z, out);
	for (i = 0; i < 3u; i++)
	{
		(void) look (self, *x - half * ahead[0], *z - half * ahead[1], &heel);
		(void) look (self, *x + half * ahead[0], *z + half * ahead[1], &toe);
		/* what is steep all along is a slope and not a step */
		slope = -(out->normal[0] * ahead[0] + out->normal[2] * ahead[1]) / out->normal[1];
		if (fabs (toe.height - out->height - slope * half) <= EDGE && fabs (out->height - heel.height - slope * half) <= EDGE)
			return;
		if (fabs (toe.height - out->height - slope * half) > EDGE)
		{
			/* the toe is over the edge or against a riser: back a little */
			*x -= 0.35 * half * ahead[0];
			*z -= 0.35 * half * ahead[1];
		}
		else
		{
			*x += 0.35 * half * ahead[0];
			*z += 0.35 * half * ahead[1];
		}
		(void) look (self, *x, *z, out);
	}
}

/* What a foot can push along with: on something hard by friction, in something soft by what
 * the soil has. */
static gdouble
find_hold (LrgStride *self,
           Foot      *foot,
           gboolean   slides)
{
	LrgFootwear *shoe = lrg_stride_get_footwear (self);

	if (!(foot->load > 0.0))
	{
		foot->sunk = 0.0;
		return 0.0;
	}
	if (foot->ground.soft)
	{
		const gdouble thick = foot->ground.thickness;
		/* it was put down with some slip, which is what makes soil hold */
		const gdouble slip = 0.02 + foot->slid;
		gdouble       sink = lrg_footwear_sink (shoe, &foot->sole, &foot->ground.soil, foot->load);
		gdouble       hold = _lrg_footwear_get_hold_at (shoe, &foot->sole, &foot->ground.soil, foot->load, slip, sink);

		if (thick > 0.0 && sink > thick)
		{
			/* it goes through, and what lies below bears it: lugs reach that */
			const gdouble through = MIN ((sink - thick) / REACHES, 1.0);

			sink = thick;
			if (foot->ground.under_soft)
			{
				const gdouble more = lrg_footwear_sink (shoe, &foot->sole, &foot->ground.under, foot->load);

				sink += through * more;
				hold = mix (hold, _lrg_footwear_get_hold_at (shoe, &foot->sole, &foot->ground.under, foot->load, slip, more), through);
			}
		}
		foot->sunk = MAX (foot->sunk, sink);
		return hold;
	}
	{
		const gdouble film = lrg_footwear_get_film (shoe, &foot->sole, foot->ground.water);
		gdouble       rubber = mix (foot->ground.friction, foot->ground.friction_wet, film);

		/* a tread that is full of mud has it on its face too, and then mud lies on the floor
		 * and not rubber; lugs that stand out of it still reach the floor */
		rubber = mix (rubber, MIN (rubber, MUDDY), foot->sole.mud * ease ((foot->sole.packed - BURIED) / (1.0 - BURIED)));

		foot->sunk = 0.0;
		return lrg_footwear_get_friction (shoe, rubber, foot->ground.ice) * (slides ? SLIDING : 1.0) * foot->load;
	}
}

/* ==========================================================================
 * Feet
 * ========================================================================== */

/* where a foot belongs beside the body, @ahead seconds on */
static void
foresee (LrgStride *self,
         guint      side,
         gdouble    ahead,
         gdouble    along,
         gdouble   *out,
         gdouble   *out_turn)
{
	const gdouble turn = self->turn + self->turning * ahead;
	const gdouble c = lrg_det_cos (turn);
	const gdouble s = lrg_det_sin (turn);
	const gdouble aside = (side == 0 ? -1.0 : 1.0) * APART * self->leg;

	out[0] = self->at[0] + self->way[0] * ahead + (c * self->dir[0] + s * self->dir[1]) * along + s * aside;
	out[1] = self->at[1];
	out[2] = self->at[2] + self->way[1] * ahead + (c * self->dir[1] - s * self->dir[0]) * along + c * aside;
	/* toes look out a little */
	*out_turn = turn + (side == 0 ? 0.11 : -0.11);
}

static void
put_down (LrgStride *self,
          Foot      *foot)
{
	find_place (self, &foot->to[0], &foot->to[2], foot->turn, &foot->ground);
	foot->to[1] = foot->ground.height;
	memcpy (foot->at, foot->to, sizeof foot->at);
	memcpy (foot->normal, foot->ground.normal, sizeof foot->normal);
	foot->down = TRUE;
	foot->part = 0.0;
	foot->slid = 0.0;
	foot->sunk = 0.0;
	foot->slide[0] = foot->slide[1] = 0.0;
	foot->alone = -1.0;
	foot->felt = FALSE;
}

/* what it takes along or loses as it is lifted */
static void
lift (LrgStride *self,
      Foot      *foot)
{
	const gdouble fine = self->shoe.pitch > 0.0 ? CLAMP (0.02 / self->shoe.pitch, 0.5, 4.0) : 1.0;

	if (foot->ground.soft && foot->ground.soil.density < 400.0)
		/* snow sticks and melts */
		foot->sole.water = MAX (foot->sole.water, 0.7);
	else if (foot->ground.soft && foot->ground.soil.cohesion > 0.0 && foot->sunk > 0.0)
	{
		/* what holds together and is wet stays between the lugs, in narrow grooves first */
		const gdouble sticks = CLAMP (1.0 - foot->ground.soil.angle / 0.5, 0.0, 1.0);

		foot->sole.packed += (1.0 - foot->sole.packed) * MIN (CLOGS * fine * sticks, 1.0);
		/* a sole that bends throws it out again, best from between wide lugs */
		foot->sole.packed -= foot->sole.packed * MIN (SHEDS / fine, 1.0);
		foot->sole.mud = MAX (foot->sole.mud, MIN (0.35 + sticks, 1.0));
		foot->sole.water = MAX (foot->sole.water, 0.6 * sticks);
	}
	else if (!foot->ground.soft)
	{
		/* the floor has what was on the sole; water that stands there washes it */
		const gboolean washes = foot->ground.water > 1e-3;

		foot->sole.mud *= washes ? 0.3 : 1.0 - GIVES_MUD;
		foot->sole.water = washes ? 1.0 : foot->sole.water * (1.0 - GIVES_WATER);
		foot->sole.packed -= foot->sole.packed * MIN (SHEDS * (washes ? 3.0 : 1.0) / fine, 1.0);
	}
	foot->down = FALSE;
	foot->part = 0.0;
	foot->load = foot->holds = foot->push[0] = foot->push[1] = 0.0;
	foot->sunk = 0.0;
	foot->slide[0] = foot->slide[1] = 0.0;
	memcpy (foot->from, foot->at, sizeof foot->from);
	foot->from_turn = foot->turn;
}

/* A foot in the air: @part of the way is over, it is put down in @ahead seconds. */
static void
swing (LrgStride *self,
       guint      side,
       gdouble    part,
       gdouble    ahead,
       gdouble    along,
       gdouble    high)
{
	Foot           *foot = &self->feet[side];
	const gdouble   t = ease (part);
	LrgStrideGround there;
	gdouble         turn;
	gdouble         off;
	gdouble         rise;
	guint           k;

	foresee (self, side, ahead, along, foot->to, &turn);
	find_place (self, &foot->to[0], &foot->to[2], turn, &there);
	foot->to[1] = there.height;
	foot->part = part;
	foot->at[0] = mix (foot->from[0], foot->to[0], t);
	foot->at[2] = mix (foot->from[2], foot->to[2], t);
	rise = foot->to[1] - foot->from[1];
	/* up a step first and ahead then, down one the other way about */
	foot->at[1] = foot->from[1] + rise * (rise > 0.0 ? ease (1.8 * part) : ease (1.8 * part - 0.8)) + high * lrg_det_sin (G_PI * lrg_det_pow (MAX (part, 1e-6), 0.8));
	/* and never through what lies between */
	(void) look (self, foot->at[0], foot->at[2], &there);
	if (part < 0.95)
		foot->at[1] = MAX (foot->at[1], there.height + 0.2 * high * lrg_det_sin (G_PI * part));
	off = turn - foot->from_turn;
	off -= 2.0 * G_PI * floor (off / (2.0 * G_PI) + 0.5);
	foot->turn = foot->from_turn + off * t;
	for (k = 0; k < 3u; k++)
		foot->normal[k] = mix (foot->normal[k], there.normal[k], MIN (3.0 * part, 1.0));
	/* backwards it is the toe that comes down first */
	foot->roll = self->dir[0] >= -0.3 ? find_air_roll (part, self->runs, self->care) : find_air_roll (1.0 - part, FALSE, self->care);
}

/* A floor gets wet under somebody who stands there, and a lift goes up with them. */
static void
feel (LrgStride *self,
      Foot      *foot)
{
	LrgStrideGround now;

	if (!look (self, foot->at[0], foot->at[2], &now))
		return;
	/* what gives has gone down under the foot: that is in how deep it is */
	if (now.soft || foot->ground.soft)
		now.height = foot->ground.height;
	else if (foot->slide[0] == 0.0 && foot->slide[1] == 0.0)
		foot->at[1] += now.height - foot->ground.height;
	foot->ground = now;
}

/* The forces on a foot that is down, and what becomes of it in @seconds. */
static void
bear (LrgStride *self,
      Foot      *foot,
      gdouble    share,
      gdouble    seconds)
{
	const gdouble c = lrg_det_cos (self->turn);
	const gdouble s = lrg_det_sin (self->turn);
	const gdouble weight = self->mass * G;
	const gdouble dx = foot->at[0] - self->at[0];
	const gdouble dz = foot->at[2] - self->at[2];
	const gdouble slope[2] = { -(foot->normal[0] * c - foot->normal[2] * s) / foot->normal[1], -(foot->normal[0] * s + foot->normal[2] * c) / foot->normal[1] };
	/* the force points to a place over the hip, so ahead of the body it holds back */
	const gdouble lean[2] = { -(c * dx - s * dz) / (AIMS * self->leg), -0.4 * (s * dx + c * dz) / (AIMS * self->leg) };
	const gdouble steep = sqrt (1.0 + slope[0] * slope[0] + slope[1] * slope[1]);
	gdouble       wants;
	gboolean      slides = foot->slide[0] != 0.0 || foot->slide[1] != 0.0;

	feel (self, foot);
	/* across the slope and along it: on a slope the weight pulls along */
	foot->load = share * weight * MAX (1.0 + lean[0] * slope[0] + lean[1] * slope[1], 0.0) / steep;
	foot->push[0] = share * weight * (lean[0] - slope[0]) / steep;
	foot->push[1] = share * weight * (lean[1] - slope[1]) / steep;
	/* what the foot pushes with is turned about: ground pushes the body ahead */
	foot->holds = find_hold (self, foot, slides);
	wants = sqrt (foot->push[0] * foot->push[0] + foot->push[1] * foot->push[1]);
	if (wants > foot->holds || slides)
	{
		/* It slides against the push of the ground.  What is too much for the ground makes it
		 * faster, and friction slows it down again. */
		const gdouble with = SLIDES_WITH * self->mass;
		gdouble       speed;
		guint         k;

		for (k = 0; k < 2u; k++)
			foot->slide[k] -= foot->push[k] / with * seconds;
		speed = sqrt (foot->slide[0] * foot->slide[0] + foot->slide[1] * foot->slide[1]);
		{
			const gdouble slower = MAX (speed - foot->holds / with * seconds, 0.0);
			const gdouble keep = speed > 0.0 ? slower / speed : 0.0;
			const gdouble far = slower * seconds;

			foot->slide[0] *= keep;
			foot->slide[1] *= keep;
			foot->at[0] += (c * foot->slide[0] + s * foot->slide[1]) * seconds;
			foot->at[2] += (-s * foot->slide[0] + c * foot->slide[1]) * seconds;
			foot->at[1] += (slope[0] * foot->slide[0] + slope[1] * foot->slide[1]) * seconds;
			foot->slid += far;
			if (foot->holds > 0.0)
				foot->sole.worn += WEARS * foot->holds * far / lrg_footwear_get_area (lrg_stride_get_footwear (self), &foot->sole, 0.0);
			if (foot->slid > FEELS && !foot->felt)
			{
				foot->felt = TRUE;
				self->slips++;
			}
			if (foot->slid > TOO_FAR && slower > TOO_FAST)
				self->falls = TRUE;
		}
	}
}

/* ==========================================================================
 * Walking
 * ========================================================================== */

/* steps of one who takes care or crouches are shorter; how much is a guess */
static gdouble
shorten (const LrgStride *self)
{
	return (1.0 - 0.3 * self->care) * (1.0 - 0.3 * self->crouch);
}

/* Hips go down until the foot that is furthest away is reached. */
static void
find_drop (LrgStride *self,
           gdouble    seconds)
{
	const gdouble most = 0.985 * self->leg;
	gdouble       drop = 0.0;
	guint         i;

	for (i = 0; i < 2u; i++)
	{
		const Foot   *foot = &self->feet[i];
		const gdouble dx = foot->at[0] - self->at[0];
		const gdouble dz = foot->at[2] - self->at[2];
		/* the ankle comes up as the foot rolls */
		const gdouble up = foot->at[1] - foot->sunk - self->at[1] + 0.5 * self->shoe.length * lrg_det_sin (MIN (fabs (foot->roll), 1.2));
		const gdouble flat = MIN (sqrt (dx * dx + dz * dz), 0.95 * most);

		if (!foot->down)
			continue;
		drop = MAX (drop, self->leg - up - sqrt (most * most - flat * flat));
	}
	drop = CLAMP (MAX (drop, CROUCHES * self->crouch * self->leg), 0.0, 0.5 * self->leg);
	self->drop += (drop - self->drop) * -lrg_det_expm1 (-seconds / 0.05);
}

/* Somebody who stands: the weight is on both, and a foot that is far off is put back. */
static void
stand (LrgStride *self,
       gdouble    seconds)
{
	guint i;
	guint worst = 2;
	gdouble far = FAR_OFF * self->leg;

	for (i = 0; i < 2u; i++)
	{
		Foot   *foot = &self->feet[i];
		gdouble want[3];
		gdouble turn;
		gdouble off;

		if (foot->alone >= 0.0 || !foot->down)
		{
			worst = 3;
			continue;
		}
		foresee (self, i, 0.0, 0.0, want, &turn);
		off = turn - foot->turn;
		off -= 2.0 * G_PI * floor (off / (2.0 * G_PI) + 0.5);
		off = sqrt (lrg_det_square (want[0] - foot->at[0]) + lrg_det_square (want[2] - foot->at[2])) + 0.25 * self->leg * fabs (off);
		if (worst < 3u && off > far)
		{
			far = off;
			worst = i;
		}
	}
	if (worst < 2u)
	{
		lift (self, &self->feet[worst]);
		self->feet[worst].alone = 0.0;
	}
	for (i = 0; i < 2u; i++)
	{
		Foot *foot = &self->feet[i];

		if (!foot->down)
		{
			if (foot->alone < 0.0)
				foot->alone = PUT_BACK * foot->part;
			foot->alone += seconds;
			swing (self, i, MIN (foot->alone / PUT_BACK, 1.0), MAX (PUT_BACK - foot->alone, 0.0), 0.0, 0.05 * self->leg);
			if (foot->alone >= PUT_BACK)
				put_down (self, foot);
			continue;
		}
		foot->part = 0.5;
		foot->roll *= lrg_det_exp (-seconds / 0.08);
		bear (self, foot, self->feet[1u - i].down ? 0.5 : 1.0, seconds);
	}
}

static void
walk (LrgStride *self,
      gdouble    speed,
      gdouble    stride,
      gdouble    seconds)
{
	const gdouble froude = speed * speed / (G * self->leg);
	const gdouble duty = find_duty (froude, self->runs);
	const gdouble time = stride / speed;
	const gdouble before = self->phase;
	/* a foot is put down as far ahead as the body goes in half the time that it is down,
	 * and that is a little less, as the walk of our people has it */
	const gdouble back = 0.045 * stride;
	const gdouble high = (self->runs ? 0.16 : 0.075) * self->leg * (1.0 + 0.5 * self->care);
	gdouble       hurry = 1.0;
	guint         i;

	for (i = 0; i < 2u; i++)
		if (self->feet[i].down && self->feet[i].felt)
			hurry = CATCHES;
	self->phase = before + hurry * seconds / time;
	self->phase -= floor (self->phase);
	for (i = 0; i < 2u; i++)
	{
		Foot   *foot = &self->feet[i];
		gdouble own = self->phase + (i == 0 ? 0.0 : 0.5);

		own -= floor (own);
		foot->alone = -1.0;
		if (own < duty)
		{
			const gdouble part = own / duty;

			if (!foot->down)
				put_down (self, foot);
			/* one that comes from standing goes on from where it is */
			foot->part = part;
			foot->roll = self->dir[0] >= -0.3 ? find_roll (part, self->runs, self->care) : find_roll (1.0 - part, FALSE, self->care);
			bear (self, foot, lrg_stride_get_force (duty, part, self->care), seconds);
		}
		else
		{
			const gdouble part = (own - duty) / (1.0 - duty);
			const gdouble ahead = (1.0 - own) * time;

			if (foot->down)
				lift (self, foot);
			swing (self, i, part, ahead, 0.5 * duty * stride - back, high);
		}
	}
}

/* What the ground leaves of the speed: work goes into what is pressed down and pushed off,
 * and a foot that slides back takes the body with it. */
static void
find_gives (LrgStride *self,
            gdouble    stride,
            gdouble    seconds)
{
	gdouble gives = 1.0;
	guint   i;

	for (i = 0; i < 2u; i++)
	{
		const Foot *foot = &self->feet[i];

		if (!foot->down)
			continue;
		/* deep steps are short steps */
		gives = MIN (gives, 1.0 - 0.85 * ease (foot->sunk / (0.45 * self->leg)));
		if (foot->part > 0.5 && foot->slide[0] * self->dir[0] + foot->slide[1] * self->dir[1] < 0.0 && stride > 0.0)
			gives = MIN (gives, 1.0 - CLAMP (2.0 * foot->slid / stride, 0.0, 0.9));
	}
	self->gives += (gives - self->gives) * -lrg_det_expm1 (-seconds / 0.4);
}

void
lrg_stride_place (LrgStride *self,
                  gdouble    x,
                  gdouble    y,
                  gdouble    z,
                  gdouble    turn)
{
	guint i;

	g_return_if_fail (LRG_IS_STRIDE (self));
	if (!isfinite (x) || !isfinite (y) || !isfinite (z) || !(fabs (turn) < 1e6))
		return;
	self->at[0] = x;
	self->at[1] = y;
	self->at[2] = z;
	self->turn = turn;
	self->way[0] = self->way[1] = self->turning = 0.0;
	self->phase = 0.0;
	self->gives = 1.0;
	self->drop = 0.0;
	self->runs = self->walks = self->falls = FALSE;
	self->placed = TRUE;
	for (i = 0; i < 2u; i++)
	{
		Foot *foot = &self->feet[i];

		foresee (self, i, 0.0, 0.0, foot->to, &foot->turn);
		foot->roll = 0.0;
		foot->load = foot->holds = foot->push[0] = foot->push[1] = 0.0;
		put_down (self, foot);
		foot->part = 0.5;
	}
}

void
lrg_stride_step (LrgStride *self,
                 gdouble    x,
                 gdouble    y,
                 gdouble    z,
                 gdouble    turn,
                 gdouble    seconds)
{
	gdouble far;
	gdouble speed;
	gdouble stride;
	gdouble froude;
	gdouble turned;
	gdouble felt;

	g_return_if_fail (LRG_IS_STRIDE (self));
	if (!isfinite (x) || !isfinite (y) || !isfinite (z) || !(fabs (turn) < 1e6) || !(seconds > 0.0) || !isfinite (seconds))
		return;
	seconds = MIN (seconds, 0.1);
	far = sqrt (lrg_det_square (x - self->at[0]) + lrg_det_square (y - self->at[1]) + lrg_det_square (z - self->at[2]));
	if (!self->placed || far > JUMPED * seconds)
	{
		lrg_stride_place (self, x, y, z, turn);
		return;
	}
	felt = -lrg_det_expm1 (-seconds / SMOOTH);
	self->way[0] += ((x - self->at[0]) / seconds - self->way[0]) * felt;
	self->way[1] += ((z - self->at[2]) / seconds - self->way[1]) * felt;
	turned = turn - self->turn;
	turned -= 2.0 * G_PI * floor (turned / (2.0 * G_PI) + 0.5);
	self->turning += (turned / seconds - self->turning) * felt;
	self->at[0] = x;
	self->at[1] = y;
	self->at[2] = z;
	self->turn = turn;

	speed = sqrt (self->way[0] * self->way[0] + self->way[1] * self->way[1]);
	froude = speed * speed / (G * self->leg);
	self->runs = froude > (self->runs ? WALKS : RUNS);
	stride = lrg_stride_get_length (self->leg, speed) * shorten (self);
	if (speed > SLOW * sqrt (self->leg))
	{
		const gdouble c = lrg_det_cos (turn);
		const gdouble s = lrg_det_sin (turn);

		self->dir[0] = (c * self->way[0] - s * self->way[1]) / speed;
		self->dir[1] = (s * self->way[0] + c * self->way[1]) / speed;
	}
	else
	{
		self->dir[0] = 1.0;
		self->dir[1] = 0.0;
	}
	if (speed > SLOW * sqrt (self->leg))
	{
		if (!self->walks)
		{
			/* it sets out with the foot that is further behind */
			const gdouble c = lrg_det_cos (self->turn);
			const gdouble s = lrg_det_sin (self->turn);
			const gdouble dx = self->feet[0].at[0] - self->feet[1].at[0];
			const gdouble dz = self->feet[0].at[2] - self->feet[1].at[2];
			const gdouble ahead = (c * dx - s * dz) * self->dir[0];
			const gdouble duty = find_duty (froude, self->runs);

			self->phase = ahead <= 0.0 ? duty - 1e-3 : duty + 0.5 - 1e-3;
			self->phase -= floor (self->phase);
		}
		self->walks = TRUE;
		walk (self, speed, stride, seconds);
	}
	else
	{
		self->walks = FALSE;
		stand (self, seconds);
	}
	self->feet[0].sole.water *= lrg_det_exp (-seconds / DRIES);
	self->feet[1].sole.water *= lrg_det_exp (-seconds / DRIES);
	find_drop (self, seconds);
	find_gives (self, stride, seconds);
}

/* ==========================================================================
 * What it says
 * ========================================================================== */

void
lrg_stride_read (LrgStride        *self,
                 LrgStrideReading *out)
{
	g_return_if_fail (LRG_IS_STRIDE (self));
	g_return_if_fail (out != NULL);

	out->speed = sqrt (self->way[0] * self->way[0] + self->way[1] * self->way[1]);
	out->runs = self->runs && self->walks;
	out->stride = self->walks ? lrg_stride_get_length (self->leg, out->speed) * shorten (self) : 0.0;
	out->phase = self->phase;
	out->duty = self->walks ? find_duty (out->speed * out->speed / (G * self->leg), self->runs) : 1.0;
	out->gives = self->gives;
	out->drop = self->drop;
	out->slips = self->slips;
	out->falls = self->falls;
}

gboolean
lrg_stride_get_foot (LrgStride     *self,
                     guint          side,
                     LrgStrideFoot *out)
{
	const Foot *foot;

	g_return_val_if_fail (LRG_IS_STRIDE (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	memset (out, 0, sizeof *out);
	if (side > 1u)
		return FALSE;
	foot = &self->feet[side];
	out->down = foot->down;
	memcpy (out->at, foot->at, sizeof out->at);
	memcpy (out->normal, foot->normal, sizeof out->normal);
	out->turn = foot->turn;
	out->roll = foot->roll;
	out->part = foot->part;
	out->load = foot->load;
	memcpy (out->push, foot->push, sizeof out->push);
	out->holds = foot->holds;
	out->sunk = foot->sunk;
	out->slid = foot->slid;
	return TRUE;
}

gboolean
lrg_stride_get_sole (LrgStride    *self,
                     guint         side,
                     LrgSoleState *out)
{
	g_return_val_if_fail (LRG_IS_STRIDE (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	memset (out, 0, sizeof *out);
	if (side > 1u)
		return FALSE;
	*out = self->feet[side].sole;
	return TRUE;
}

void
lrg_stride_set_sole (LrgStride          *self,
                     guint               side,
                     const LrgSoleState *state)
{
	const LrgSoleState clean = { 0.0, 0.0, 0.0, 0.0 };
	LrgSoleState      *sole;

	g_return_if_fail (LRG_IS_STRIDE (self));
	g_return_if_fail (side <= 1u);

	sole = &self->feet[side].sole;
	*sole = state != NULL ? *state : clean;
	sole->worn = sole->worn > 0.0 ? MIN (sole->worn, 1.0) : 0.0;
	sole->packed = sole->packed > 0.0 ? MIN (sole->packed, 1.0) : 0.0;
	sole->mud = sole->mud > 0.0 ? MIN (sole->mud, 1.0) : 0.0;
	sole->water = sole->water > 0.0 ? MIN (sole->water, 1.0) : 0.0;
}

void
lrg_stride_set_footwear (LrgStride   *self,
                         LrgFootwear *footwear)
{
	g_return_if_fail (LRG_IS_STRIDE (self));
	g_return_if_fail (footwear == NULL || LRG_IS_FOOTWEAR (footwear));

	if (!g_set_object (&self->footwear, footwear))
		return;
	lrg_footwear_get_spec (lrg_stride_get_footwear (self), &self->shoe);
	lrg_stride_set_sole (self, 0, NULL);
	lrg_stride_set_sole (self, 1, NULL);
}

LrgFootwear *
lrg_stride_get_footwear (LrgStride *self)
{
	g_return_val_if_fail (LRG_IS_STRIDE (self), NULL);
	return self->footwear != NULL ? self->footwear : self->bare;
}

void
lrg_stride_set_mass (LrgStride *self,
                     gdouble    mass)
{
	g_return_if_fail (LRG_IS_STRIDE (self));
	g_return_if_fail (mass > 0.0 && isfinite (mass));
	self->mass = mass;
}

void
lrg_stride_set_care (LrgStride *self,
                     gdouble    care)
{
	g_return_if_fail (LRG_IS_STRIDE (self));
	self->care = care > 0.0 ? MIN (care, 1.0) : 0.0;
}

void
lrg_stride_set_crouch (LrgStride *self,
                       gdouble    crouch)
{
	g_return_if_fail (LRG_IS_STRIDE (self));
	self->crouch = crouch > 0.0 ? MIN (crouch, 1.0) : 0.0;
}

void
lrg_stride_set_ground (LrgStride           *self,
                       LrgStrideGroundFunc  func,
                       gpointer             user_data,
                       GDestroyNotify       destroy)
{
	g_return_if_fail (LRG_IS_STRIDE (self));

	if (self->func_free != NULL)
		self->func_free (self->func_data);
	self->func = func;
	self->func_data = user_data;
	self->func_free = destroy;
}

/* ==========================================================================
 * State
 * ========================================================================== */

#define FOOT_NUMBERS (57u)

/* All of a foot but its ground, which is asked for again, in one order. */
static void
list_foot (Foot     *foot,
           gdouble **out)
{
	gdouble *const list[] = {
		&foot->at[0], &foot->at[1], &foot->at[2], &foot->normal[0], &foot->normal[1], &foot->normal[2], &foot->turn, &foot->roll, &foot->part, &foot->load,
		&foot->push[0], &foot->push[1], &foot->holds, &foot->sunk, &foot->slid, &foot->slide[0], &foot->slide[1], &foot->from[0], &foot->from[1], &foot->from[2],
		&foot->from_turn, &foot->to[0], &foot->to[1], &foot->to[2], &foot->alone, &foot->sole.worn, &foot->sole.packed, &foot->sole.mud, &foot->sole.water,
		/* the ground that it was put down on: it stays that one until it is lifted */
		&foot->ground.height, &foot->ground.normal[0], &foot->ground.normal[1], &foot->ground.normal[2], &foot->ground.friction, &foot->ground.friction_wet,
		&foot->ground.water, &foot->ground.soil.density, &foot->ground.soil.loose, &foot->ground.soil.tightest, &foot->ground.soil.packs, &foot->ground.soil.angle,
		&foot->ground.soil.cohesion, &foot->ground.soil.k_c, &foot->ground.soil.k_phi, &foot->ground.soil.n, &foot->ground.soil.shear, &foot->ground.thickness,
		&foot->ground.under.density, &foot->ground.under.loose, &foot->ground.under.tightest, &foot->ground.under.packs, &foot->ground.under.angle,
		&foot->ground.under.cohesion, &foot->ground.under.k_c, &foot->ground.under.k_phi, &foot->ground.under.n, &foot->ground.under.shear
	};

	G_STATIC_ASSERT (G_N_ELEMENTS (list) == FOOT_NUMBERS);
	memcpy (out, list, sizeof list);
}

static void
list_body (LrgStride *self,
           gdouble  **out)
{
	gdouble *const list[] = { &self->at[0], &self->at[1], &self->at[2], &self->turn, &self->way[0], &self->way[1], &self->turning, &self->phase, &self->gives,
		                  &self->drop, &self->mass, &self->care, &self->crouch };

	G_STATIC_ASSERT (G_N_ELEMENTS (list) == 13);
	memcpy (out, list, sizeof list);
}

#define BODY_NUMBERS (13u)

static guint32
get_flags (LrgStride *self)
{
	guint32 flags = (self->placed ? 1u : 0u) | (self->runs ? 2u : 0u) | (self->walks ? 4u : 0u) | (self->falls ? 8u : 0u);
	guint   i;

	for (i = 0; i < 2u; i++)
		flags |= ((self->feet[i].down ? 1u : 0u) | (self->feet[i].felt ? 2u : 0u) | (self->feet[i].ground.ice ? 4u : 0u) | (self->feet[i].ground.soft ? 8u : 0u)) << (4u + 4u * i);
	for (i = 0; i < 2u; i++)
		flags |= self->feet[i].ground.under_soft ? 1u << (12u + i) : 0u;
	return flags;
}

static const gchar *
lrg_stride_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "stride";
}

static void
lrg_stride_save_state (LrgSimStateful *stateful,
                       LrgStateBuffer *buffer)
{
	LrgStride *self = LRG_STRIDE (stateful);
	gdouble   *numbers[FOOT_NUMBERS];
	guint      i;
	guint      k;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, get_flags (self));
	lrg_state_buffer_write_uint32 (buffer, self->slips);
	list_body (self, numbers);
	for (i = 0; i < BODY_NUMBERS; i++)
		lrg_state_buffer_write_double (buffer, *numbers[i]);
	for (k = 0; k < 2u; k++)
	{
		list_foot (&self->feet[k], numbers);
		for (i = 0; i < FOOT_NUMBERS; i++)
			lrg_state_buffer_write_double (buffer, *numbers[i]);
	}
}

static gboolean
lrg_stride_load_state (LrgSimStateful  *stateful,
                       LrgStateBuffer  *buffer,
                       GError         **error)
{
	LrgStride *self = LRG_STRIDE (stateful);
	gdouble    body[BODY_NUMBERS];
	gdouble    feet[2][FOOT_NUMBERS];
	gdouble   *numbers[FOOT_NUMBERS];
	guint32    version = 0;
	guint32    flags = 0;
	guint32    slips = 0;
	gboolean   good = TRUE;
	guint      i;
	guint      k;

	version = lrg_state_buffer_read_uint32 (buffer);
	flags = lrg_state_buffer_read_uint32 (buffer);
	slips = lrg_state_buffer_read_uint32 (buffer);
	for (i = 0; i < BODY_NUMBERS; i++)
	{
		body[i] = lrg_state_buffer_read_double (buffer);
		good = good && fabs (body[i]) <= 1e8;
	}
	for (k = 0; k < 2u; k++)
		for (i = 0; i < FOOT_NUMBERS; i++)
		{
			feet[k][i] = lrg_state_buffer_read_double (buffer);
			good = good && fabs (feet[k][i]) <= 1e12;
		}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	/* a slope is worked out of the ground under a foot that is down: that is no wall */
	for (k = 0; k < 2u; k++)
		good = good && ((flags >> (4u + 4u * k) & 1u) == 0 || feet[k][4] > 0.01);
	if (version != STATE_VERSION || !good || !(body[10] > 0.0) || (flags >> 14u) != 0u)
	{
		g_set_error (error, LRG_FOOTWEAR_ERROR, LRG_FOOTWEAR_ERROR_FILE, "this is no state of a stride");
		return FALSE;
	}
	list_body (self, numbers);
	for (i = 0; i < BODY_NUMBERS; i++)
		*numbers[i] = body[i];
	for (k = 0; k < 2u; k++)
	{
		const guint32 own = flags >> (4u + 4u * k);

		list_foot (&self->feet[k], numbers);
		for (i = 0; i < FOOT_NUMBERS; i++)
			*numbers[i] = feet[k][i];
		self->feet[k].down = (own & 1u) != 0;
		self->feet[k].felt = (own & 2u) != 0;
		self->feet[k].ground.ice = (own & 4u) != 0;
		self->feet[k].ground.soft = (own & 8u) != 0;
		self->feet[k].ground.under_soft = ((flags >> (12u + k)) & 1u) != 0;
	}
	self->placed = (flags & 1u) != 0;
	self->runs = (flags & 2u) != 0;
	self->walks = (flags & 4u) != 0;
	self->falls = (flags & 8u) != 0;
	self->slips = slips;
	return TRUE;
}

static void
lrg_stride_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_stride_get_state_id;
	iface->save_state = lrg_stride_save_state;
	iface->load_state = lrg_stride_load_state;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_stride_finalize (GObject *object)
{
	LrgStride *self = LRG_STRIDE (object);

	if (self->func_free != NULL)
		self->func_free (self->func_data);
	g_clear_object (&self->footwear);
	g_clear_object (&self->bare);
	G_OBJECT_CLASS (lrg_stride_parent_class)->finalize (object);
}

static void
lrg_stride_class_init (LrgStrideClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_stride_finalize;
}

static void
lrg_stride_init (LrgStride *self)
{
	LrgFootwearSpec spec;

	lrg_footwear_spec_init (&spec, LRG_FOOTWEAR_KIND_BARE);
	self->bare = lrg_footwear_new (&spec, NULL);
	self->shoe = spec;
	self->leg = 0.9;
	self->dir[0] = 1.0;
	self->mass = 75.0;
	self->gives = 1.0;
}

LrgStride *
lrg_stride_new (gdouble leg,
                gdouble mass)
{
	LrgStride *self;

	g_return_val_if_fail (leg >= 0.2 && leg <= 3.0, NULL);
	g_return_val_if_fail (mass > 0.0 && isfinite (mass), NULL);

	self = g_object_new (LRG_TYPE_STRIDE, NULL);
	self->leg = leg;
	self->mass = mass;
	lrg_stride_place (self, 0.0, 0.0, 0.0, 0.0);
	return self;
}
