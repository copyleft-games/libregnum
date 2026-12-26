/* lrg-failure-loads.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The ways to fail under what is no projectile: a blunt blow, a pressure, a blast,
 * heat on one side, a squeeze along the edges.  What a wall holds of a pressure is
 * what LrgHullWall says.
 */

#include "config.h"

#include <string.h>

#include "lrg-failure-ways-private.h"
#include "../depth/lrg-hull-wall.h"

/* ==========================================================================
 * Blows
 * ========================================================================== */

/* N by metre in the middle of a plate: Timoshenko and Woinowsky-Krieger, w = c P b^2 / D */
gdouble
_lrg_failure_get_plate_spring (const LrgFailureCase *about,
                               const FailureStuff   *stuff)
{
	const gdouble b = MIN (about->width, about->height);
	const gdouble h = about->layer->thickness;
	const gdouble long_way = MIN (MAX (about->width, about->height) / b, 3.0) - 1.0;
	const gdouble c = about->held ? 0.0056 + 0.0016 * (1.0 - exp (-2.0 * long_way)) : 0.0116 + 0.0049 * (1.0 - exp (-1.5 * long_way));
	const gdouble rigidity = stuff->stiffness * h * h * h / (12.0 * (1.0 - stuff->poisson * stuff->poisson));

	return rigidity / (c * b * b);
}

/* Pa in the middle for each N on a spot of radius @spot: Roark, table 11.4 */
gdouble
_lrg_failure_get_plate_stress (const LrgFailureCase *about,
                               const FailureStuff   *stuff,
                               gdouble               spot)
{
	const gdouble b = MIN (about->width, about->height);
	const gdouble h = about->layer->thickness;
	const gdouble r = spot < 0.5 * h ? sqrt (1.6 * spot * spot + h * h) - 0.675 * h : spot;
	const gdouble beta = about->held ? -0.238 : 0.435;
	const gdouble shape = (1.0 + stuff->poisson) * log (MAX (2.0 * b / (G_PI * r), 1.0)) + beta;

	return 3.0 / (2.0 * G_PI * h * h) * MAX (shape, 0.3);
}

/* how much of what hits the plate it takes: the middle of the plate, a quarter of it,
 * has to come along */
static gdouble
taken_share (const LrgFailureCase *about,
             const FailureStuff   *stuff)
{
	const gdouble plate = 0.25 * stuff->density * about->width * about->height * about->layer->thickness;

	return about->load.mass / MAX (about->load.mass + plate, 1e-12);
}

gdouble
_lrg_failure_get_blow_stress (const LrgFailureCase *about,
                              const FailureStuff   *stuff,
                              gdouble              *out_force)
{
	const gdouble into = cos (about->load.angle);
	const gdouble energy = lrg_load_get_energy (&about->load) * into * into * taken_share (about, stuff);
	const gdouble spot = 0.5 * about->load.diameter * (about->load.nose == LRG_LOAD_NOSE_FLAT ? 1.0 : 0.2);
	gdouble       force = 0.0;

	/* on the ground it does not bend; it is pressed over the spot alone */
	if (about->backed)
	{
		const gdouble area = G_PI * spot * spot;
		const gdouble spring = stuff->stiffness * area / MAX (about->layer->thickness, spot);

		force = sqrt (2.0 * energy * spring);
		if (out_force != NULL)
			*out_force = force;
		/* a ring of a third of the pressure round the spot pulls (Hertz) */
		return 0.33 * (1.0 - 2.0 * stuff->poisson) * force / MAX (area, 1e-18);
	}
	{
		/* and its skin under the spot, a spring before the other: 2 E r / (1 - nu^2) */
		const gdouble plate = _lrg_failure_get_plate_spring (about, stuff);
		const gdouble skin = 2.0 * stuff->stiffness * spot / (1.0 - stuff->poisson * stuff->poisson);

		force = sqrt (2.0 * energy * plate * skin / (plate + skin));
	}
	/* What is light against the plate is gone before the edges know of it: the plate
	 * is endless and pushes back like a damper, 8 sqrt (D rho h) (Zener 1941).  That is
	 * a thin plate: a thick one is a spring under the spot by then. */
	if (about->layer->thickness < 0.03 * MIN (about->width, about->height) && about->load.mass < 0.25 * stuff->density * about->width * about->height * about->layer->thickness)
	{
		const gdouble h = about->layer->thickness;
		const gdouble rigidity = stuff->stiffness * h * h * h / (12.0 * (1.0 - stuff->poisson * stuff->poisson));

		force = MAX (force, 8.0 * sqrt (rigidity * stuff->density * h) * about->load.speed * into);
	}
	if (out_force != NULL)
		*out_force = force;
	return force * _lrg_failure_get_plate_stress (about, stuff, spot);
}

static void
come_back (const LrgFailureCase *about,
           LrgFailureMark       *mark,
           gdouble               spring)
{
	const LrgLoad *load = &about->load;
	const gdouble  along = load->speed * sin (load->angle);
	const gdouble  back = spring * load->speed * cos (load->angle);

	mark->speed_out = sqrt (along * along + back * back);
	mark->turn = CLAMP (G_PI - load->angle - atan2 (along, MAX (back, 1e-12)), 0.0, G_PI);
	mark->through = FALSE;
}

/* J a plate springs back with after @force on its middle.  A thin one stretches as soon
 * as it bulges, Timoshenko: P = k w + 2.04 E h / a^2 w^3. */
static gdouble
spring_energy (const LrgFailureCase *about,
               const FailureStuff   *stuff,
               gdouble               force)
{
	const gdouble a = 0.5 * MIN (about->width, about->height);
	const gdouble bends = _lrg_failure_get_plate_spring (about, stuff);
	const gdouble pulls = 2.04 * stuff->stiffness * about->layer->thickness / (a * a);
	gdouble       low = 0.0;
	gdouble       high = force / bends;
	guint         i;

	for (i = 0; i < 40; i++)
	{
		const gdouble w = 0.5 * (low + high);

		if (bends * w + pulls * w * w * w > force)
			high = w;
		else
			low = w;
	}
	return 0.5 * bends * low * low + 0.25 * pulls * low * low * low * low;
}

gboolean
_lrg_failure_way_bend (const LrgFailureCase *about,
                       LrgFailureMark       *mark,
                       gpointer              user_data)
{
	const LrgLoad *load = &about->load;
	const gdouble  h = about->layer->thickness;
	const gdouble  half = 0.5 * MIN (about->width, about->height);
	const gdouble  energy = lrg_load_get_energy (load);
	const gdouble  into = cos (load->angle);
	const gdouble  inner = MIN (0.5 * load->diameter, half);
	FailureStuff   stuff;
	gdouble        share;
	gdouble        stress;
	gdouble        force;
	gdouble        taken;

	if (load->kind != LRG_LOAD_BLOW)
		return FALSE;
	_lrg_failure_get_stuff (about, &stuff);
	share = taken_share (about, &stuff);
	taken = energy * into * into * share;
	stress = _lrg_failure_get_blow_stress (about, &stuff, &force);

	if (stuff.fibres >= 0.5 || (stuff.stretch >= 0.01 && stuff.grain < 3.0))
	{
		/* bends: elastic up to the force that makes a hinge round the spot */
		const gdouble flow = stuff.yield * _lrg_failure_get_rate_factor (about, load->speed / MAX (3.0 * sqrt (2.0) * MAX (inner, h), 1e-6));
		const gdouble hinge = G_PI * flow * h * h * (about->held ? 1.0 : 0.5);
		const gdouble springy = about->backed ? G_MAXDOUBLE : spring_energy (about, &stuff, hinge);
		const gdouble wide = MIN (4.0 * inner + 3.0 * h, half);
		/* A sheet over a ball hangs like a rope from a pole, w ln (R / r): it is steepest
		 * where it leaves the ball, and tears there when it has stretched as far as it
		 * can, half the square of the slope. */
		const gdouble torn = MIN (MAX (inner, 1e-6) * log (MAX (wide / MAX (inner, 1e-9), 1.5)) * sqrt (2.0 * MIN (stuff.stretch, 0.5)), wide);
		const gdouble most = 0.5 * G_PI * flow * h * h * torn + G_PI * flow * h / log (MAX (wide / MAX (inner, 1e-9), 1.5)) * torn * torn;
		gdouble       w;

		if (about->backed)
		{
			/* only its skin gives: a pit of the volume E / H */
			const gdouble volume = energy * into * into / MAX (stuff.hardness, 1.0);
			const gdouble pit = sqrt (volume / (G_PI * MAX (inner, 1e-9)));

			mark->cost = G_MAXDOUBLE;
			if (stuff.tensile > 0.05 * stuff.stiffness || pit < 1e-6)
				mark->way = LRG_FAILURE_WAY_NOTHING;
			else
			{
				mark->way = LRG_FAILURE_WAY_DENT;
				mark->depth = mark->dent_depth = MIN (pit, 0.5 * h);
				mark->dent_radius = MIN (sqrt (MAX (2.0 * inner * pit, 0.0)), half);
			}
			come_back (about, mark, K (about, BLOW_BACKED));
			return TRUE;
		}
		mark->cost = most / MAX (share * into * into, 1e-9);
		if (taken > most)
		{
			mark->way = LRG_FAILURE_WAY_TEAR;
			mark->through = TRUE;
			mark->speed_out = sqrt (2.0 * MAX (energy - mark->cost, 0.0) / MAX (load->mass, 1e-12));
			mark->radius = mark->open_radius = mark->exit_radius = inner;
			mark->petals = 4;
			mark->dent_depth = torn;
			mark->dent_radius = wide;
			return TRUE;
		}
		w = taken > springy ? _lrg_failure_get_dish (&stuff, flow, h, MAX (inner, 1e-6), wide, taken - springy) : 0.0;
		if (stuff.fibres >= 0.5 || w < 0.5 * stuff.yield / stuff.stiffness * wide * wide / h)
			w = 0.0;
		mark->way = w > 0.0 ? LRG_FAILURE_WAY_DENT : LRG_FAILURE_WAY_NOTHING;
		mark->dent_depth = w;
		mark->dent_radius = w > 0.0 ? wide : 0.0;
		come_back (about, mark, w > 0.0 ? K (about, BLOW_BENT) : K (about, BLOW_WHOLE));
		return TRUE;
	}

	/* breaks: wood takes three times the energy it has when its first fibre goes */
	{
		const gdouble holds = stuff.tensile + stuff.locked;
		const gdouble ratio = stress / holds;
		const gdouble first = ratio > 0.0 ? energy / (ratio * ratio) : G_MAXDOUBLE;
		const gdouble whole = stuff.density * h * about->width * about->height;

		mark->cost = first * (stuff.grain >= 3.0 ? K (about, WOOD_BLOW) : 1.0);
		if (energy < first)
		{
			mark->way = LRG_FAILURE_WAY_NOTHING;
			come_back (about, mark, K (about, BLOW_STIFF));
			return TRUE;
		}
		mark->cracks = _lrg_failure_count_cracks (about, &stuff, h, load->speed);
		mark->crack_length = 2.0 * half;
		if (stuff.grain >= 3.0)
		{
			mark->way = LRG_FAILURE_WAY_SPLINTER;
			mark->cracks = 1;
			mark->split_width = MIN (load->diameter, 2.0 * half);
			mark->split_length = MIN (sqrt (stuff.grain) * mark->split_width, MAX (about->width, about->height));
			mark->scab_depth = 0.5 * h;
			mark->scab_radius = 0.5 * mark->split_width;
			if (energy > mark->cost)
			{
				mark->through = TRUE;
				mark->radius = mark->open_radius = mark->exit_radius = inner;
				mark->back_mass = 0.3 * stuff.density * h * mark->split_width * mark->split_length;
			}
			mark->piece_size = 0.2 * mark->split_width;
		}
		else if (about->backed || (stuff.locked < 4e7 && energy < 4.0 * first))
		{
			/* a crack from edge to edge, and nothing falls yet */
			mark->way = LRG_FAILURE_WAY_CRACK;
			come_back (about, mark, K (about, BLOW_CRACKED));
			return TRUE;
		}
		else
		{
			mark->way = LRG_FAILURE_WAY_SHATTER;
			mark->through = TRUE;
			mark->radius = mark->open_radius = mark->exit_radius = half;
			mark->fragment_size = stuff.locked > 4e7 ? K (about, CRUMB_SIZE) * pow (1e8 / stuff.locked, 2.0) * MAX (h / 0.006, 0.5)
			                                         : 2.0 * half * G_PI / MAX (mark->cracks, 3u);
			mark->back_mass = whole;
			mark->piece_size = 0.5 * mark->fragment_size;
		}
		if (mark->through)
		{
			/* It is slowed by what it takes along, as in a blow of dough.  A shard
			 * hangs at the edge and swings: pushed at its tip a triangle is a sixth
			 * as heavy (its inertia about its base is M L^2 / 6). */
			const gdouble share = mark->way == LRG_FAILURE_WAY_SHATTER ? K (about, SHARD_SHARE) : 1.0;
			const gdouble left = sqrt (2.0 * MAX (energy - mark->cost, 0.0) / MAX (load->mass, 1e-12));

			mark->speed_out = left * load->mass / MAX (load->mass + share * mark->back_mass, 1e-12);
			mark->back_speed = sqrt (share) * mark->speed_out;
		}
		else
			come_back (about, mark, K (about, BLOW_CRACKED));
	}
	return TRUE;
}

/* ==========================================================================
 * Pressure and blast
 * ========================================================================== */

static void
make_wall (const LrgFailureCase *about,
           const FailureStuff   *stuff,
           LrgHullWall          *wall)
{
	lrg_hull_wall_init (wall, LRG_HULL_PLATE, about->width, MAX (about->layer->thickness, 1e-6), "mild-steel");
	wall->width = about->width;
	wall->height = about->height;
	wall->clamped = about->held;
	wall->quality = 1.0;
	wall->material.density = stuff->density;
	wall->material.modulus = stuff->stiffness;
	wall->material.poisson = stuff->poisson;
	wall->material.toughness = stuff->toughness;
	if (stuff->stretch < 0.01 || stuff->grain >= 3.0)
	{
		wall->material.yield = wall->material.ultimate = stuff->tensile + stuff->locked;
		wall->material.stretch = 0.0;
	}
	else
	{
		wall->material.yield = stuff->yield;
		wall->material.ultimate = stuff->tensile;
		/* a wall tears at its edge long before all of it has stretched so far */
		wall->material.stretch = MIN (K (about, TEAR_SHARE) * stuff->stretch, 0.35);
	}
}

static void
burst (const LrgFailureCase  *about,
       const FailureStuff    *stuff,
       const LrgHullStrength *strength,
       gdouble                pressure,
       LrgFailureMark        *mark)
{
	const gdouble half = 0.5 * MIN (about->width, about->height);
	const gdouble weight = stuff->density * about->layer->thickness;

	mark->through = TRUE;
	mark->opening = strength->opening;
	mark->radius = mark->open_radius = mark->exit_radius = half;
	/* pushed over the way of a hand until the air is past it */
	if (stuff->stretch < 0.01 || stuff->grain >= 3.0)
	{
		mark->way = stuff->grain >= 3.0 ? LRG_FAILURE_WAY_SPLINTER : LRG_FAILURE_WAY_SHATTER;
		mark->cracks = 6;
		mark->crack_length = 2.0 * half;
		mark->fragment_size = stuff->locked > 4e7 ? K (about, CRUMB_SIZE) * pow (1e8 / stuff->locked, 2.0) * MAX (about->layer->thickness / 0.006, 0.5)
		                                          : half * sqrt (strength->burst / MAX (pressure, 1.0));
		mark->split_length = 2.0 * half;
		mark->split_width = 0.2 * half;
		mark->piece_size = 0.5 * mark->fragment_size;
		mark->back_mass = weight * about->width * about->height;
		mark->back_speed = sqrt (2.0 * pressure * 0.1 / MAX (weight, 1e-9));
	}
	else
	{
		mark->way = LRG_FAILURE_WAY_TEAR;
		mark->dent_radius = half;
		mark->petals = 4;
	}
}

gboolean
_lrg_failure_way_press (const LrgFailureCase *about,
                        LrgFailureMark       *mark,
                        gpointer              user_data)
{
	const gdouble   pressure = fabs (about->load.pressure);
	const gdouble   area = about->width * about->height;
	FailureStuff    stuff;
	LrgHullWall     wall;
	LrgHullStrength strength;
	gdouble         w;

	if (about->load.kind != LRG_LOAD_PRESSURE)
		return FALSE;
	if (about->backed)
		return TRUE;
	_lrg_failure_get_stuff (about, &stuff);
	make_wall (about, &stuff, &wall);
	if (!lrg_hull_wall_get_strength (&wall, &strength))
		return FALSE;
	w = lrg_hull_wall_get_deflection (&wall, MIN (pressure, strength.burst));
	w = failure_sane (w, 0.0, 0.5 * MIN (about->width, about->height));
	mark->energy_in = 0.25 * pressure * area * w;
	mark->push = 0.0;
	if (pressure >= strength.burst)
	{
		burst (about, &stuff, &strength, pressure, mark);
		mark->dent_depth = stuff.stretch < 0.01 || stuff.grain >= 3.0 ? 0.0 : w;
		mark->energy_in += 0.5 * mark->back_mass * mark->back_speed * mark->back_speed;
	}
	else if (pressure > strength.yield && stuff.stretch >= 0.01 && stuff.grain < 3.0)
	{
		mark->way = LRG_FAILURE_WAY_DENT;
		mark->dent_depth = MAX (w - lrg_hull_wall_get_deflection (&wall, strength.yield), 0.0);
		mark->dent_radius = 0.5 * MIN (about->width, about->height);
	}
	return TRUE;
}

/* A blast that is over before the plate has moved bends it by its impulse; one that
 * lasts is a pressure, up to twice as bad because it is there at once. */
gboolean
_lrg_failure_way_blast (const LrgFailureCase *about,
                        LrgFailureMark       *mark,
                        gpointer              user_data)
{
	const gdouble   pressure = fabs (about->load.pressure);
	const gdouble   duration = about->load.duration;
	const gdouble   h = MAX (about->layer->thickness, 1e-6);
	const gdouble   area = about->width * about->height;
	const gdouble   half = 0.5 * MIN (about->width, about->height);
	const gdouble   impulse = 0.5 * pressure * duration;           /* a triangle, Pa s */
	FailureStuff    stuff;
	LrgHullWall     wall;
	LrgHullStrength strength;
	gdouble         turns;
	gdouble         like;
	gdouble         kick;

	if (about->load.kind != LRG_LOAD_BLAST)
		return FALSE;
	if (about->backed)
		return TRUE;
	_lrg_failure_get_stuff (about, &stuff);
	make_wall (about, &stuff, &wall);
	if (!lrg_hull_wall_get_strength (&wall, &strength))
		return FALSE;
	turns = duration * failure_sane (lrg_hull_wall_get_frequency (&wall, 1, 1, 0.0, 0.0), 0.0, 1e9);
	/* Biggs 1964: the largest answer of a spring to a triangle */
	like = pressure * MIN (G_PI * turns, 2.0 - MIN (0.5 / MAX (turns, 1e-9) / G_PI, 1.0));
	kick = 0.5 * impulse * impulse / (stuff.density * h) * area;
	mark->push = impulse * area;
	mark->energy_in = kick;
	if (stuff.stretch < 0.01 || stuff.grain >= 3.0)
	{
		if (like >= strength.burst)
		{
			burst (about, &stuff, &strength, like, mark);
			mark->back_speed = impulse / (stuff.density * h);
			mark->energy_in = MAX (kick, 0.5 * mark->back_mass * mark->back_speed * mark->back_speed);
		}
		return TRUE;
	}
	if (turns < 0.5)
	{
		/* Nurick and Martin 1989, about a hundred tests of thin square plates */
		const gdouble number = impulse * area / (2.0 * h * h * sqrt (area * stuff.density * stuff.yield));
		const gdouble w = (K (about, BLAST_DENT) * number + K (about, BLAST_DENT_REST)) * h;

		if (like < strength.yield)
			return TRUE;
		mark->dent_radius = half;
		mark->dent_depth = MIN (w, half);
		mark->way = LRG_FAILURE_WAY_DENT;
		/* a strip that has gone w is longer by 8/3 (w / b)^2 */
		if (8.0 / 3.0 * pow (w / (2.0 * half), 2.0) > wall.material.stretch)
		{
			burst (about, &stuff, &strength, like, mark);
			mark->dent_depth = 2.0 * half * sqrt (0.375 * wall.material.stretch);
		}
		return TRUE;
	}
	/* long: what yields under it does so faster and is stronger for it */
	{
		const gdouble harder = _lrg_failure_get_rate_factor (about, turns > 0.0 ? 4.0 * stuff.yield / stuff.stiffness * turns / duration : 0.0);

		wall.material.yield *= harder;
		wall.material.ultimate = MAX (wall.material.ultimate, wall.material.yield);
		if (!lrg_hull_wall_get_strength (&wall, &strength))
			return FALSE;
		if (like >= strength.burst)
		{
			burst (about, &stuff, &strength, like, mark);
			mark->dent_depth = 2.0 * half * sqrt (0.375 * wall.material.stretch);
		}
		else if (like > strength.yield)
		{
			mark->way = LRG_FAILURE_WAY_DENT;
			mark->dent_depth = failure_sane (lrg_hull_wall_get_deflection (&wall, like) - lrg_hull_wall_get_deflection (&wall, strength.yield), 0.0, half);
			mark->dent_radius = half;
		}
	}
	return TRUE;
}

/* ==========================================================================
 * Heat
 * ========================================================================== */

/* Heat that goes into the front of a plate whose back is kept from none. */
gboolean
_lrg_failure_way_heat (const LrgFailureCase *about,
                       LrgFailureMark       *mark,
                       gpointer              user_data)
{
	const LrgLoad *load = &about->load;
	const gdouble  h = MAX (about->layer->thickness, 1e-6);
	const gdouble  b = MIN (about->width, about->height);
	const gdouble  start = about->layer->temperature;
	FailureStuff   stuff;
	gdouble        conducts;
	gdouble        holds;
	gdouble        grows;
	gdouble        melts;
	gdouble        burns;
	gdouble        mean;
	gdouble        front;
	gdouble        deep;

	if (load->kind != LRG_LOAD_HEAT)
		return FALSE;
	_lrg_failure_get_stuff (about, &stuff);
	conducts = failure_sane (lrg_failure_case_ask (about, "conductivity", 0.0, 1.0), 1e-4, 1e5);
	holds = failure_sane (lrg_failure_case_ask (about, "heat-capacity", 0.0, 1000.0), 1.0, 1e6);
	grows = failure_sane (lrg_failure_case_ask (about, "expansion", 0.0, 1e-5), 0.0, 1e-2);
	melts = lrg_failure_case_ask (about, "melting-point", 0.0, G_MAXDOUBLE);
	burns = lrg_failure_case_ask (about, "ignition-point", 0.0, G_MAXDOUBLE);
	mark->energy_in = load->flux * load->duration * about->width * about->height;
	if (!(mark->energy_in > 0.0))
		return TRUE;
	/* Carslaw and Jaeger: into the deep the front warms with the root of the time; a
	 * thin plate warms as a whole, q h / 3 k warmer in front than in the mean */
	mean = load->flux * load->duration / (stuff.density * holds * h);
	deep = sqrt (conducts * load->duration / (stuff.density * holds));
	front = deep < 0.5 * h ? 2.0 * load->flux * deep / (conducts * sqrt (G_PI)) : mean + load->flux * h / (3.0 * conducts);
	mark->cost = 0.0;

	/* the colder part is pulled by the warmer one: E a dT, over the edge of a pane in
	 * a frame, whose edge stays as cold as it was */
	if (stuff.stretch < 0.01 && stuff.grain < 3.0)
	{
		const gdouble pull = stuff.stiffness * grows * (deep < 0.5 * h ? front / (1.0 - stuff.poisson) * 0.5 : MAX (mean, front - mean));

		if (pull > stuff.tensile + stuff.locked)
		{
			mark->way = stuff.locked > 4e7 ? LRG_FAILURE_WAY_SHATTER : LRG_FAILURE_WAY_CRACK;
			mark->cracks = 3;
			mark->crack_length = 0.7 * b;
			mark->fragment_size = mark->way == LRG_FAILURE_WAY_SHATTER ? K (about, CRUMB_SIZE) * pow (1e8 / stuff.locked, 2.0) * MAX (h / 0.006, 0.5) : 0.0;
			mark->through = mark->way == LRG_FAILURE_WAY_SHATTER;
			mark->cost = mark->energy_in * (stuff.tensile + stuff.locked) / pull;
		}
	}
	if (start + front > melts)
	{
		const gdouble takes = failure_sane (lrg_failure_case_ask (about, "melting-heat", 0.0, 2e5), 0.0, 1e8) + holds * MAX (melts - start, 0.0);

		mark->way = LRG_FAILURE_WAY_MELT;
		mark->depth = MIN (load->flux * load->duration / (stuff.density * takes), h);
		mark->through = mark->depth >= h;
		return TRUE;
	}
	if (start + front > burns)
	{
		/* EN 1995-1-2: 0.65 mm a minute for softwood of 450 kg/m3 in a fire that
		 * gives some 50 kW/m2; with the root of the flux (Mikkola 1991) */
		mark->way = LRG_FAILURE_WAY_CHAR;
		mark->depth = MIN (K (about, CHAR_RATE) * sqrt (load->flux / 5e4) * (450.0 / stuff.density) * load->duration, h);
		mark->through = mark->depth >= h;
		return TRUE;
	}
	if (mark->way != LRG_FAILURE_WAY_NOTHING || !about->held || stuff.stretch < 0.01)
		return TRUE;
	/* held at its edges it has nowhere to go: a dT (1 + nu) against the strain at
	 * which a plate buckles, 5.33 pi^2 / 12 (h / b)^2 for one clamped all round */
	{
		const gdouble longer = grows * mean;
		const gdouble least = 5.33 * G_PI * G_PI / (12.0 * (1.0 + stuff.poisson)) * (h / b) * (h / b);

		if (longer > least)
		{
			mark->way = LRG_FAILURE_WAY_BUCKLE;
			/* a half wave that is longer by that: (pi w / 2 b)^2 */
			mark->dent_depth = 2.0 * b / G_PI * sqrt (longer - least);
			mark->dent_radius = 0.5 * b;
		}
	}
	return TRUE;
}

/* ==========================================================================
 * Squeeze
 * ========================================================================== */

/* A force along the panel on two edges: Bryan's plate, 4 pi^2 E / (12 (1 - nu^2)) (h / b)^2 */
gboolean
_lrg_failure_way_squeeze (const LrgFailureCase *about,
                          LrgFailureMark       *mark,
                          gpointer              user_data)
{
	const gdouble h = MAX (about->layer->thickness, 1e-6);
	const gdouble b = MIN (about->width, about->height);
	FailureStuff  stuff;
	gdouble       stress;
	gdouble       buckles;

	if (about->load.kind != LRG_LOAD_SQUEEZE)
		return FALSE;
	_lrg_failure_get_stuff (about, &stuff);
	stress = about->load.force / h;
	/* what is held from behind cannot go sideways */
	buckles = about->backed ? G_MAXDOUBLE
	                        : (about->held ? K (about, BUCKLE_HELD) : K (about, BUCKLE_FREE)) * G_PI * G_PI * stuff.stiffness / (12.0 * (1.0 - stuff.poisson * stuff.poisson)) * (h / b) * (h / b);
	if (stress > buckles)
	{
		const gdouble w = 2.0 * b / G_PI * sqrt ((stress - buckles) / stuff.stiffness);

		mark->way = LRG_FAILURE_WAY_BUCKLE;
		mark->dent_depth = MIN (w, 0.5 * b);
		mark->dent_radius = 0.5 * b;
		mark->energy_in = 0.5 * stress * stress / stuff.stiffness * h * about->width * about->height;
		/* it breaks where it bends most */
		if (stuff.stretch < 0.01 && stuff.stiffness * h * G_PI * G_PI * mark->dent_depth / (2.0 * b * b) > stuff.tensile)
		{
			mark->way = LRG_FAILURE_WAY_SHATTER;
			mark->through = TRUE;
			mark->fragment_size = 0.3 * b;
			mark->back_mass = stuff.density * h * about->width * about->height;
			mark->piece_size = 0.15 * b;
		}
	}
	else if (stress > (stuff.stretch < 0.01 ? stuff.compressive : stuff.yield))
	{
		mark->way = stuff.stretch < 0.01 ? LRG_FAILURE_WAY_SHATTER : LRG_FAILURE_WAY_DENT;
		mark->fragment_size = stuff.stretch < 0.01 ? h : 0.0;
		mark->energy_in = 0.5 * stress * stress / stuff.stiffness * h * about->width * about->height;
	}
	return TRUE;
}
