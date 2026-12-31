/* lrg-failure-ways.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The ways to fail under a projectile that the engine comes with.  Each looks at
 * numbers: how far a material stretches before it breaks, how large the zone is in
 * which it crumbles before a crack runs (Irwin's length, (K / f)^2), how much
 * stronger it is along its grain, whether it is fibres.  Sources and limits are in
 * docs/modules/substance/failure.org.
 */

#include "config.h"

#include <string.h>

#include "lrg-failure-ways-private.h"

/* ==========================================================================
 * Numbers
 * ========================================================================== */

void
_lrg_failure_get_stuff (const LrgFailureCase *about,
                        FailureStuff         *out)
{
	const gdouble tensile = lrg_failure_case_ask (about, "tensile-strength", 0.0, NAN);
	const gdouble yield = lrg_failure_case_ask (about, "yield-strength", 0.0, NAN);
	const gdouble cold = lrg_failure_case_ask (about, "brittle-below", 0.0, 0.0);
	gdouble       some;

	/* what one does not know follows from the other */
	some = isfinite (tensile) ? tensile : isfinite (yield) ? 1.2 * yield : 1e7;
	out->density = failure_sane (lrg_failure_case_ask (about, "density", 0.0, 1000.0), 1e-3, 1e6);
	out->tensile = failure_sane (some, 1.0, 1e13);
	out->yield = failure_sane (isfinite (yield) ? yield : 0.8 * some, 1.0, out->tensile);
	out->stiffness = failure_sane (lrg_failure_case_ask (about, "stiffness", 0.0, 200.0 * some), 1.0, 1e14);
	out->poisson = failure_sane (lrg_failure_case_ask (about, "poisson-ratio", 0.0, 0.3), 0.0, 0.499);
	out->stretch = failure_sane (lrg_failure_case_ask (about, "strain-at-break", 0.0, 0.1), 0.0, 100.0);
	/* asked for as across by along, 1 or less; wanted the other way round */
	out->grain = 1.0 / failure_sane (lrg_failure_case_ask (about, "grain-ratio", 0.0, 1.0), 1e-3, 1.0);
	out->compressive = failure_sane (lrg_failure_case_ask (about, "compressive-strength", 0.0, out->stretch < 0.01 ? 10.0 * some : some), 1.0, 1e13);
	out->hardness = failure_sane (lrg_failure_case_ask (about, "hardness", 0.0, 3.0 * out->tensile), 1.0, 1e14);
	out->toughness = failure_sane (lrg_failure_case_ask (about, "toughness", 0.0, out->tensile * 0.05), 1e-3, 1e12);
	/* What holds a pull and gives way to any push is loose: cloth, rope.  Its share of
	 * fibre does not say so, a laminate is full of them too. */
	out->fibres = out->compressive < 0.01 * out->tensile ? 1.0 : 0.0;
	/* tempered glass holds more by what is pressed in at its skin */
	out->locked = failure_sane (lrg_failure_case_ask (about, "locked-stress", 0.0, 0.0), 0.0, 0.95 * out->tensile);
	out->tensile -= out->locked;
	out->yield = MIN (out->yield, out->tensile);
	/* cold steel parts like glass */
	if (about->layer->temperature < cold)
		out->stretch = MIN (out->stretch, 0.005);
	out->pores = failure_sane (lrg_failure_case_ask (about, "porosity", 0.0, 0.0), 0.0, 1.0);
	out->crumbling = pow (out->toughness / out->tensile, 2.0);
}

/* How much more a material holds when it is bent fast, as its description says. */
gdouble
_lrg_failure_get_rate_factor (const LrgFailureCase *about,
                              gdouble               rate)
{
	const gdouble slow = lrg_failure_case_ask (about, "yield-strength", 0.0, NAN);
	const gdouble fast = lrg_failure_case_ask (about, "yield-strength", rate, NAN);

	if (!(rate > 0.0))
		return 1.0;
	return slow > 0.0 && fast > 0.0 ? CLAMP (fast / slow, 0.1, 10.0) : 1.0;
}

/* The pressure to open a hole from nothing in a plate: Forrestal and Warren's
 * cylindrical cavity in a material that flows at its tensile strength. */
gdouble
_lrg_failure_get_cavity (const FailureStuff *stuff)
{
	const gdouble flow = stuff->tensile;

	return flow / sqrt (3.0) * (1.0 + log (MAX (stuff->stiffness / (sqrt (3.0) * flow), 1.0)));
}

/* What presses on the front of a projectile against what its body bears, 0 .. 1:
 * how much of its way to a mushroom it goes. */
static gdouble
softness (const LrgLoad *load,
          gdouble        pressure)
{
	if (!(load->strength > 0.0))
		return 0.0;
	return CLAMP (0.5 * (pressure / load->strength - 1.0), 0.0, 1.0);
}

static gdouble
load_density (const LrgLoad *load)
{
	return load->mass / MAX (0.25 * G_PI * load->diameter * load->diameter * load->length, 1e-18);
}

static gdouble
face (const LrgLoad *load)
{
	return 0.25 * G_PI * load->diameter * load->diameter;
}

/* The most its front can press with: no more than it takes to flatten it. */
static gdouble
front_pressure (const LrgLoad *load)
{
	if (!(load->strength > 0.0))
		return G_MAXDOUBLE;
	return load->strength + 0.5 * load_density (load) * load->speed * load->speed;
}

/* How much larger the face of the projectile gets, up to three times. */
static void
mushroom (const LrgLoad  *load,
          gdouble         face_ratio,
          LrgFailureMark *mark)
{
	const gdouble volume = load->mass / MAX (load_density (load), 1e-3);

	face_ratio = MAX (face_ratio, 1.0);
	mark->diameter_out = load->diameter * sqrt (face_ratio);
	mark->length_out = load->length / face_ratio;
	mark->energy_projectile = load->strength * volume * log (face_ratio);
}

/* The projectile has not come through: it stays in, or falls or springs back. */
static void
stop (const LrgFailureCase *about,
      LrgFailureMark       *mark,
      gdouble               spring)
{
	const LrgLoad *load = &about->load;

	mark->through = FALSE;
	mark->stuck = mark->depth > 0.5 * load->diameter;
	mark->speed_out = 0.0;
	if (mark->stuck)
		return;
	/* what goes along the panel goes on, less what rubs; what goes into it is lost
	 * but for a little */
	{
		const gdouble along = load->speed * sin (load->angle);
		const gdouble into = load->speed * cos (load->angle);
		/* what flattened does not spring: lead that hits steel drops */
		const gdouble back = into * MIN (spring, spring * load->diameter / MAX (mark->diameter_out, load->diameter) * exp (-K (about, FLAT_BOUNCE) * (mark->diameter_out / load->diameter - 1.0)));
		const gdouble slid = MAX (along - K (about, SLIDE_RUBS) * (into + back), 0.0);

		mark->speed_out = sqrt (slid * slid + back * back);
		mark->turn = G_PI - load->angle - atan2 (slid, MAX (back, 1e-12));
		mark->turn = CLAMP (mark->turn, 0.0, G_PI);
	}
}

/* ==========================================================================
 * What stretches: metals, hard plastics
 * ========================================================================== */

/* Grains: what comes apart at a thousandth of what it is stiff, and yet stretches. */
static gboolean
is_loose (const FailureStuff *stuff)
{
	return stuff->stretch >= 0.01 && stuff->tensile < 1e-3 * stuff->stiffness && stuff->tensile < 1e5;
}

/* Bone, horn that dried: gives a little when it is bent, and has pores that it is crushed
 * into; no crumb of it is larger than some millimetres before a crack runs.  It bears more when it is
 * pressed than when it is pulled, which paper does not. */
static gboolean
is_bony (const FailureStuff *stuff)
{
	return stuff->pores > 0.02 && stuff->stretch >= 0.01 && stuff->stretch < 0.03 && stuff->grain < 3.0 && stuff->fibres < 0.5
	       && stuff->tensile > 1e-3 * stuff->stiffness && stuff->crumbling < 5e-3
	       && stuff->compressive > stuff->tensile;
}

static gboolean
is_ductile (const FailureStuff *stuff)
{
	return !is_loose (stuff) && !is_bony (stuff) && stuff->stretch >= 0.01 && stuff->grain < 3.0 && stuff->fibres < 0.5 && stuff->tensile < 0.05 * stuff->stiffness;
}

gdouble
_lrg_failure_get_bearing (const LrgFailureCase *about,
                          gdouble               stone,
                          gdouble               power,
                          gboolean             *out_crushes)
{
	const gdouble said = lrg_failure_case_ask (about, "hardness", 0.0, INFINITY);
	FailureStuff  stuff;
	gdouble       weak;
	gdouble       strong;

	_lrg_failure_get_stuff (about, &stuff);
	*out_crushes = TRUE;
	if (is_loose (&stuff))
		return K (about, LOOSE_STRENGTH) * stuff.stiffness;
	/* a cloth gives way as a whole */
	if (stuff.fibres >= 0.5)
		return 0.0;
	if (stuff.grain >= 3.0)
		return K (about, WOOD_SPEED_STRENGTH) * stuff.hardness;
	/* what is lighter than the stuff of its cells is full of pores: boards of glued wood */
	*out_crushes = stuff.density < 1300.0;
	if (is_bony (&stuff))
		strong = K (about, BONE_STRENGTH) * stuff.compressive;
	else if (is_ductile (&stuff))
		strong = _lrg_failure_get_cavity (&stuff);
	else if (stuff.stretch >= 0.01)
	{
		*out_crushes = TRUE;
		strong = 5.0 / 6.0 * failure_sane (lrg_failure_case_ask (about, "stretched-stiffness", 0.0, stuff.stiffness), stuff.stiffness, 1e14)
		         + 4.0 * stuff.toughness * stuff.toughness / stuff.stiffness / about->load.diameter;
	}
	else
	{
		/* what is weaker than any concrete crumbles under it */
		weak = CLAMP (2.0 - 2.0 * stuff.compressive / MAX (K (about, WEAK_BELOW), 1e-9), 0.0, 1.0);
		strong = stone * pow (1e-6 * stuff.compressive, power) * stuff.compressive;
		strong += weak * (MIN (K (about, WEAK_STRENGTH) * stuff.compressive, stuff.hardness) - strong);
	}
	/* and where somebody measured how hard that is, it bears no more than wood does of it */
	if (*out_crushes)
		strong = MIN (strong, K (about, WOOD_SPEED_STRENGTH) * said);
	return strong;
}

/* The dent round a hit: a plate that stretches and bends.  @energy of it goes into
 * a dish of radius @wide round a middle of radius @inner. */
gdouble
_lrg_failure_get_dish (const FailureStuff *stuff,
                       gdouble             flow,
                       gdouble             thick,
                       gdouble             inner,
                       gdouble             wide,
                       gdouble             energy)
{
	const gdouble spread = log (MAX (wide / inner, 1.5));
	const gdouble skin = G_PI * flow * thick / spread;                 /* times w^2 */
	const gdouble hinge = 0.5 * G_PI * flow * thick * thick;           /* times w */

	if (!(energy > 0.0) || !(skin > 0.0))
		return 0.0;
	return 2.0 * energy / (hinge + sqrt (hinge * hinge + 4.0 * skin * energy));
}

/* What the plate round a hit takes of the energy, by momentum: the piece of it that
 * moves along weighs so much. */
static gdouble
plate_share (const LrgFailureCase *about,
             const FailureStuff   *stuff,
             gdouble               radius)
{
	const gdouble reach = MIN (3.0 * radius + about->layer->thickness, 0.5 * MIN (about->width, about->height));
	const gdouble along = stuff->density * about->layer->thickness * G_PI * reach * reach;

	return about->load.mass / MAX (about->load.mass + along, 1e-12);
}

static void
dent (const LrgFailureCase *about,
      const FailureStuff   *stuff,
      gdouble               energy,
      LrgFailureMark       *mark)
{
	const LrgLoad *load = &about->load;
	const gdouble  thick = about->layer->thickness;
	const gdouble  inner = 0.5 * MAX (mark->diameter_out, load->diameter);
	const gdouble  wide = MIN (4.0 * inner + 3.0 * thick, 0.5 * MIN (about->width, about->height));
	gdouble        w;

	if (about->backed)
		return;
	w = _lrg_failure_get_dish (stuff, stuff->yield, thick, inner, wide, energy * plate_share (about, stuff, inner));
	/* what springs back of a plate this stiff */
	if (w < 0.5 * stuff->yield / stuff->stiffness * wide * wide / thick)
		return;
	mark->dent_depth = MIN (w, wide);
	mark->dent_radius = wide;
}

/* How much more of itself a bullet shows after @x: a slender pointed one has its weight
 * at the back and flies straight by its spin alone, which is not enough in anything
 * denser than air.  It goes on nose first for a while, turns, and is sideways.  The way
 * to there is that in gelatine, longer in what is lighter (Fackler 1988). */
static gdouble
tumble (const LrgFailureCase *about,
        const FailureStuff   *stuff,
        gdouble               x)
{
	const LrgLoad *load = &about->load;
	const gdouble  slender = load->length / load->diameter;
	gdouble        neck;
	gdouble        side;

	if (load->nose != LRG_LOAD_NOSE_POINTED || slender < K (about, TUMBLE_SLENDER))
		return 1.0;
	neck = K (about, TUMBLE_NECK) * load->diameter * sqrt (1000.0 / stuff->density);
	if (x <= neck)
		return 1.0;
	/* from the side an ogive is three quarters of its box */
	side = MAX (0.75 * slender / (0.25 * G_PI), 1.0);
	return 1.0 + (side - 1.0) * MIN ((x - neck) / MAX (K (about, TUMBLE_TURN) * neck, 1e-6), 1.0);
}

/* What a bullet has to throw aside costs it the more the faster it is: nose x rho v^2 / 2
 * on its face, beside what it takes to open the way slowly.  In a plate thinner than the
 * bullet is wide there is nothing around that would have to move out of the way.
 * Returns that density. */
static gdouble
thrown_aside (const LrgFailureCase *about,
              const FailureStuff   *stuff)
{
	const LrgLoad *load = &about->load;
	const gdouble  deep = CLAMP (about->path / load->diameter - 1.0, 0.0, 1.0);

	switch (load->nose)
	{
	case LRG_LOAD_NOSE_FLAT:
		return deep * K (about, DRAG_FLAT) * stuff->density;
	case LRG_LOAD_NOSE_POINTED:
		return deep * K (about, DRAG_POINTED) * stuff->density;
	default:
		return deep * K (about, DRAG_ROUND) * stuff->density;
	}
}

/* J that just get through @path where it takes @cost slowly: e' = -(s + rho e) A / m */
static gdouble
cost_in_haste (const LrgFailureCase *about,
               const FailureStuff   *stuff,
               gdouble               cost,
               gdouble               area,
               gdouble              *decay)
{
	const gdouble slowed = MIN (thrown_aside (about, stuff) * area * about->path / MAX (about->load.mass, 1e-12), 50.0);

	*decay = slowed;
	return slowed > 1e-6 ? cost * expm1 (slowed) / slowed : cost;
}

/* a layer holds, and the projectile leaves its trace */
static void
hold_ductile (const LrgFailureCase *about,
              const FailureStuff   *stuff,
              gdouble               cavity,
              gdouble               ratio,
              LrgFailureMark       *mark)
{
	const LrgLoad *load = &about->load;
	const gdouble  into = cos (load->angle);
	const gdouble  energy = lrg_load_get_energy (load) * into * into;
	const gdouble  thick = about->layer->thickness;

	mushroom (load, ratio, mark);
	/* a front that is softer than the plate flattens on it; a harder one digs */
	if (front_pressure (load) > cavity)
	{
		const gdouble rest = MAX (energy * (1.0 - (about->backed ? 0.0 : plate_share (about, stuff, 0.5 * load->diameter))) - mark->energy_projectile, 0.0);
		const gdouble a = 0.5 * mark->diameter_out;

		const gdouble push = thrown_aside (about, stuff) * face (load) * ratio / MAX (load->mass, 1e-12);

		mark->depth = rest / (cavity * face (load) * ratio);
		if (push * mark->depth > 1e-6)
			mark->depth = log1p (push * mark->depth) / push;
		mark->depth = MIN (mark->depth, 0.95 * thick);
		mark->crater_depth = mark->depth;
		mark->crater_radius = mark->depth < a ? sqrt (MAX (mark->depth * (2.0 * a - mark->depth), 0.0)) : a;
	}
	dent (about, stuff, energy, mark);
	stop (about, mark, K (about, BOUNCE_METAL));
	mark->way = mark->dent_depth > 1e-5 || mark->depth > 1e-5 ? LRG_FAILURE_WAY_DENT : LRG_FAILURE_WAY_NOTHING;
}

/* The material is pushed aside: E = A h p.  Recht and Ipson without a plug. */
/* J to push a hole of radius @r into a sheet: it is not squeezed aside as in the depth
 * of a plate but bent and torn open (Woodward 1978, dishing). */
static gdouble
sheet_work (gdouble flow,
            gdouble thick,
            gdouble r)
{
	return 0.5 * G_PI * flow * r * thick * (r + 0.5 * G_PI * thick);
}

/* A bullet flattens on a sheet until the sheet presses no harder than it bears itself:
 * how much larger its face is then, up to three times. */
static gdouble
sheet_ratio (const LrgLoad *load,
             gdouble        flow,
             gdouble        thick,
             gdouble        most)
{
	const gdouble own = 0.5 * load->diameter;
	const gdouble bears = MIN (load->strength, front_pressure (load));
	gdouble       low = 1.0;
	gdouble       high = most;
	guint         i;

	if (!(load->strength > 0.0))
		return 1.0;
	for (i = 0; i < 24; i++)
	{
		const gdouble ratio = i == 0 ? high : 0.5 * (low + high);
		const gdouble r = own * sqrt (ratio);
		const gdouble pressure = sheet_work (flow, thick, r) / (G_PI * r * r * (r + thick));

		if (pressure > bears)
		{
			low = ratio;
			if (i == 0)
				return high;
		}
		else
			high = ratio;
	}
	return low;
}

static gboolean
way_hole (const LrgFailureCase *about,
          LrgFailureMark       *mark,
          gpointer              user_data)
{
	const LrgLoad *load = &about->load;
	const gdouble  thick = about->layer->thickness;
	FailureStuff   stuff;
	gdouble        cavity;
	gdouble        ratio;
	gdouble        energy;
	gdouble        along;           /* kg it takes along, as if all went as fast as it */
	gdouble        decay;

	if (load->kind != LRG_LOAD_PROJECTILE)
		return FALSE;
	_lrg_failure_get_stuff (about, &stuff);
	if (!is_ductile (&stuff) || load->diameter > 20.0 * thick * MAX (1.0, load->speed / 100.0))
		return FALSE;
	cavity = _lrg_failure_get_cavity (&stuff);
	/* it has the time to spread while it goes through */
	ratio = 1.0 + (K (about, FLATTEN_MOST) - 1.0) * softness (load, MIN (front_pressure (load), cavity)) * MIN (about->path / load->diameter, 1.0);
	mark->cost = cavity * face (load) * ratio * about->path;
	if (about->backed)
		mark->cost *= K (about, BACKED);       /* nowhere to go */
	else
	{
		/* What is thinner than half the radius of what comes is a sheet, from a
		 * whole one on a plate; what is between is between (a guess: tests say
		 * nothing about the passage).  Above a thousand a second the heat takes
		 * back what the haste gives. */
		const gdouble plate = CLAMP ((thick / load->diameter - K (about, SHEET_UNTIL)) / MAX (K (about, PLATE_FROM) - K (about, SHEET_UNTIL), 1e-9), 0.0, 1.0);

		if (plate < 1.0)
		{
			const gdouble flow = MAX (stuff.tensile, stuff.yield * _lrg_failure_get_rate_factor (about, MIN (load->speed / load->diameter, K (about, RATE_MOST))));
			const gdouble spread = sheet_ratio (load, flow, about->path, K (about, FLATTEN_MOST));

			ratio = spread + plate * (ratio - spread);
			mushroom (load, spread, mark);
			mark->cost = plate * mark->cost + (1.0 - plate) * (sheet_work (flow, about->path, 0.5 * load->diameter * sqrt (spread)) + mark->energy_projectile);
		}
	}
	/* What is in its way has to be brought to speed too (Recht and Ipson 1963): the tips of
	 * the petals go as fast as the bullet, their roots stay, so a third of them counts
	 * (Lambert and Jonas 1976).  In what is deep that is what it throws aside, and a point
	 * takes nothing along. */
	along = load->nose == LRG_LOAD_NOSE_POINTED ? 0.0 : K (about, PETAL_SHARE) * stuff.density * face (load) * MIN (about->path, load->diameter);
	mark->cost = cost_in_haste (about, &stuff, mark->cost, face (load) * ratio * tumble (about, &stuff, 0.7 * about->path), &decay);
	energy = lrg_load_get_energy (load);
	mark->limit = sqrt (2.0 * mark->cost / MAX (load->mass, 1e-12));
	if (energy <= mark->cost)
	{
		hold_ductile (about, &stuff, cavity, ratio, mark);
		return TRUE;
	}
	mushroom (load, ratio, mark);
	mark->energy_projectile = MIN (mark->energy_projectile, 0.5 * mark->cost);
	mark->way = LRG_FAILURE_WAY_HOLE;
	mark->through = TRUE;
	mark->speed_out = sqrt (2.0 * (energy - mark->cost) * exp (-decay) / load->mass) * load->mass / (load->mass + along);
	mark->depth = thick;
	mark->radius = 0.5 * mark->diameter_out;
	mark->exit_radius = 1.15 * mark->radius;
	mark->open_radius = mark->radius;
	/* faster is through before the plate has moved */
	dent (about, &stuff, mark->cost * mark->limit / load->speed, mark);
	if (thick < 0.75 * mark->diameter_out)
	{
		guint64 luck = load->seed ^ about->index;

		/* a sheet opens like a flower, a thick plate has a lip */
		mark->petals = 4u + (guint) (failure_random (&luck) % 3u);
	}
	/* a rim breaks off: a twentieth of the hole */
	mark->back_mass = K (about, RIM_SHARE) * stuff.density * G_PI * mark->radius * mark->radius * thick;
	mark->back_speed = 0.7 * mark->speed_out;
	mark->piece_size = 0.3 * thick;
	return TRUE;
}

/* A flat front shears a disc out: W = pi D h^2 tau, and the disc has to be brought
 * to speed.  Recht and Ipson 1963. */
static gboolean
way_plug (const LrgFailureCase *about,
          LrgFailureMark       *mark,
          gpointer              user_data)
{
	const LrgLoad *load = &about->load;
	const gdouble  thick = about->layer->thickness;
	const gdouble  energy = lrg_load_get_energy (load);
	FailureStuff   stuff;
	gdouble        shear;
	gdouble        plug;
	gdouble        share;
	gdouble        cavity;

	if (load->kind != LRG_LOAD_PROJECTILE || load->nose != LRG_LOAD_NOSE_FLAT || about->backed)
		return FALSE;
	_lrg_failure_get_stuff (about, &stuff);
	if (!is_ductile (&stuff) || load->diameter > 20.0 * thick * MAX (1.0, load->speed / 100.0))
		return FALSE;
	cavity = _lrg_failure_get_cavity (&stuff);
	/* what flattens on it cannot punch it */
	if (front_pressure (load) < stuff.hardness)
		return FALSE;
	shear = failure_sane (lrg_failure_case_ask (about, "shear-strength", 0.0, stuff.tensile / sqrt (3.0)), 1.0, 1e13);
	plug = stuff.density * face (load) * thick;
	share = load->mass / (load->mass + plug);
	mark->cost = G_PI * load->diameter * about->path * about->path * shear / share;
	mark->limit = sqrt (2.0 * mark->cost / MAX (load->mass, 1e-12));
	if (energy <= mark->cost)
	{
		hold_ductile (about, &stuff, cavity, 1.0, mark);
		return TRUE;
	}
	mark->way = LRG_FAILURE_WAY_HOLE;
	mark->through = TRUE;
	mark->speed_out = share * sqrt (load->speed * load->speed - mark->limit * mark->limit);
	mark->depth = thick;
	mark->radius = mark->open_radius = 0.5 * load->diameter;
	mark->exit_radius = 1.05 * mark->radius;
	mark->back_mass = plug;
	mark->back_speed = mark->speed_out;
	mark->piece_size = load->diameter;
	dent (about, &stuff, 0.3 * mark->cost * mark->limit / load->speed, mark);
	return TRUE;
}

/* ==========================================================================
 * What is soft and springs back, or flows: rubber, flesh, clay
 * ========================================================================== */

/* March of a projectile through what it pushes and cuts: the face times
 * (@strength + @drag rho v^2 / 2), Poncelet.  Returns the energy left; @out_depth is how far
 * it came, @ratio its face in the end against that it came with. */
static gdouble
march (const LrgFailureCase *about,
       const FailureStuff   *stuff,
       gdouble               strength,
       gdouble               drag,
       gdouble               path,
       gdouble               speed,
       gdouble              *out_depth,
       gdouble              *ratio)
{
	const LrgLoad *load = &about->load;
	const guint    n = 64;
	const gdouble  step = path / n;
	const gdouble  density = MAX (drag, 1e-6) * stuff->density;
	gdouble        half_square = 0.5 * speed * speed;      /* energy by kilogram */
	guint          i;

	*ratio = 1.0;
	*out_depth = 0.0;
	if (!(load->mass > 0.0) || !(speed > 0.0))
		return 0.0;
	for (i = 0; i < n; i++)
	{
		const gdouble pressure = strength + density * half_square;
		const gdouble spread = 1.0 + (K (about, FLATTEN_MOST) - 1.0) * softness (load, pressure) * MIN ((i + 0.5) * step / load->diameter, 1.0);
		gdouble       a;
		gdouble       all;
		gdouble       after;

		*ratio = MAX (*ratio, spread);
		/* over one step both terms at once: e' = -(s + rho e) A / m */
		a = face (load) * *ratio * tumble (about, stuff, (i + 0.5) * step) * density / load->mass;
		all = strength / density;
		after = (half_square + all) * exp (-a * step) - all;
		if (after <= 0.0)
		{
			*out_depth += MIN (log1p (half_square / all) / a, step);
			return 0.0;
		}
		half_square = after;
		*out_depth += step;
	}
	return load->mass * half_square;
}

/* The speed that just gets through @path: the same march from its end to its beginning. */
static gdouble
march_limit (const LrgFailureCase *about,
             const FailureStuff   *stuff,
             gdouble               strength,
             gdouble               drag,
             gdouble               path)
{
	const LrgLoad *load = &about->load;
	const guint    n = 64;
	const gdouble  step = path / n;
	const gdouble  density = MAX (drag, 1e-6) * stuff->density;
	const gdouble  all = strength / density;
	gdouble        half_square = 0.0;
	guint          i;
	guint          k;

	if (!(load->mass > 0.0))
		return 1e5;
	for (i = n; i > 0 && half_square < 5e9; i--)
	{
		const gdouble turned = tumble (about, stuff, (i - 0.5) * step);
		const gdouble deep = MIN ((i - 0.5) * step / load->diameter, 1.0);
		gdouble       before = half_square;

		/* what its face was like depends on how fast it was before the step */
		for (k = 0; k < 3; k++)
		{
			const gdouble spread = 1.0 + (K (about, FLATTEN_MOST) - 1.0) * softness (load, strength + density * before) * deep;
			const gdouble a = face (load) * spread * turned * density / load->mass;

			before = (half_square + all) * exp (MIN (a * step, 100.0)) - all;
		}
		half_square = before;
	}
	return sqrt (2.0 * MIN (half_square, 5e9));
}

static gboolean
way_soft (const LrgFailureCase *about,
          LrgFailureMark       *mark,
          gpointer              user_data)
{
	const LrgLoad *load = &about->load;
	const gdouble  thick = about->layer->thickness;
	const gdouble  energy = lrg_load_get_energy (load);
	const gdouble  into = cos (load->angle);
	FailureStuff   stuff;
	gdouble        strength;
	gdouble        left;
	gdouble        ratio;
	gdouble        path;

	if (load->kind != LRG_LOAD_PROJECTILE)
		return FALSE;
	_lrg_failure_get_stuff (about, &stuff);
	if (stuff.stretch < 0.01 || stuff.grain >= 3.0 || stuff.fibres >= 0.5 || is_ductile (&stuff) || is_bony (&stuff))
		return FALSE;
	/* It opens like a bubble in rubber, 5 E / 6 (Gent and Lindley 1959), and a ring
	 * is cut (Shergold and Fleck 2004), 4 J / D with J = K^2 / E. */
	/* it is opened as far as it stretches: what it is stiff by then counts */
	strength = 5.0 / 6.0 * failure_sane (lrg_failure_case_ask (about, "stretched-stiffness", 0.0, stuff.stiffness), stuff.stiffness, 1e14)
	           + 4.0 * stuff.toughness * stuff.toughness / stuff.stiffness / load->diameter;
	/* grains that are pushed aside lock: a cone that is pressed into sand meets a third
	 * of its stiffness, by which that is measured (Robertson and Campanella 1983) */
	if (is_loose (&stuff))
		strength = K (about, LOOSE_STRENGTH) * stuff.stiffness;
	left = march (about, &stuff, strength, K (about, SOFT_DRAG), about->path, load->speed, &path, &ratio);
	mark->limit = march_limit (about, &stuff, strength, K (about, SOFT_DRAG), about->path);
	mark->cost = 0.5 * load->mass * mark->limit * mark->limit;
	mushroom (load, ratio, mark);
	mark->depth = path * into;
	/* what stretches far comes back: a hole of a tenth of the bullet */
	{
		const gdouble back = CLAMP (stuff.stretch / (1.0 + stuff.stretch) * K (about, RUBBER_CLOSES), 0.0, 0.9);

		mark->radius = 0.5 * mark->diameter_out * (1.0 - back);
	}
	if (left > 0.0)
	{
		mark->way = LRG_FAILURE_WAY_HOLE;
		mark->through = TRUE;
		mark->speed_out = sqrt (2.0 * left / load->mass);
		mark->exit_radius = 1.3 * mark->radius;
		mark->open_radius = mark->radius;
		/* crumbs */
		mark->back_mass = 0.1 * stuff.density * face (load) * MIN (thick, load->diameter);
		mark->back_speed = 0.4 * mark->speed_out;
		mark->piece_size = 0.25 * load->diameter;
		/* the hole closes, the cut stays: a small star, on both sides (a guess) */
		mark->cracks = 3;
		mark->crack_length = K (about, RUBBER_CUT) * load->diameter;
		return TRUE;
	}
	if (energy <= 0.0 || path < 0.5 * load->diameter)
		mark->radius = mark->depth = 0.0;
	/* what did not cut springs off */
	stop (about, mark, K (about, BOUNCE_RUBBER));
	mark->way = mark->stuck ? LRG_FAILURE_WAY_HOLE : LRG_FAILURE_WAY_NOTHING;
	return TRUE;
}

/* ==========================================================================
 * Wood: fibres that are crushed in front and split behind
 * ========================================================================== */

static gboolean
way_splinter (const LrgFailureCase *about,
              LrgFailureMark       *mark,
              gpointer              user_data)
{
	const LrgLoad *load = &about->load;
	const gdouble  thick = about->layer->thickness;
	const gdouble  energy = lrg_load_get_energy (load);
	const gdouble  into = cos (load->angle);
	FailureStuff   stuff;
	gdouble        strength;
	gdouble        left;
	gdouble        ratio;
	gdouble        path;
	gdouble        slender;
	gdouble        width;
	gdouble        deep;

	if (load->kind != LRG_LOAD_PROJECTILE)
		return FALSE;
	_lrg_failure_get_stuff (about, &stuff);
	if (stuff.grain < 3.0 || stuff.fibres >= 0.5)
		return FALSE;
	/* Koene and Broekhuis 2017: what stops a bullet goes with the Janka hardness.  How
	 * much of it, and how much of the push of what is thrown aside, is from balls of
	 * steel in cross-laminated spruce and pine (Sanborn et al. 2019). */
	strength = K (about, WOOD_SPEED_STRENGTH) * stuff.hardness;
	left = march (about, &stuff, strength, K (about, WOOD_DRAG), about->path, load->speed, &path, &ratio);
	mark->limit = march_limit (about, &stuff, strength, K (about, WOOD_DRAG), about->path);
	mark->cost = 0.5 * load->mass * mark->limit * mark->limit;
	mushroom (load, ratio, mark);
	mark->depth = path * into;
	/* a split runs so much further along the grain than it is wide */
	slender = sqrt (stuff.grain);
	/* fibres bend back into the hole */
	mark->radius = 0.45 * load->diameter;
	width = 1.6 * mark->diameter_out;
	deep = MIN (0.5 * thick, 1.5 * load->diameter);
	mark->way = energy > 0.0 && mark->depth > 1e-4 ? LRG_FAILURE_WAY_SPLINTER : LRG_FAILURE_WAY_NOTHING;
	if (left > 0.0)
	{
		mark->through = TRUE;
		mark->speed_out = sqrt (2.0 * left / load->mass);
		mark->exit_radius = 0.5 * mark->diameter_out;
		mark->open_radius = mark->radius;
	}
	else if (thick - mark->depth < 1.5 * load->diameter && mark->depth > load->diameter && !about->backed)
		deep = 0.5 * (thick - mark->depth);       /* it bulges out behind */
	else
		deep = 0.0;
	if (mark->way == LRG_FAILURE_WAY_NOTHING)
		mark->radius = 0.0;
	else if (deep > 0.0 && !about->backed)
	{
		mark->split_width = width;
		mark->split_length = width * slender;
		mark->scab_depth = deep;
		mark->scab_radius = width;
		/* a wedge, thinner to its ends */
		if (mark->through)
		{
			mark->back_mass = stuff.density * deep * width * mark->split_length / 3.0;
			mark->back_speed = 0.15 * mark->speed_out;
		}
		mark->piece_size = 0.25 * width;
	}
	/* chips come out in front too */
	if (mark->way != LRG_FAILURE_WAY_NOTHING)
	{
		mark->front_mass = 0.1 * stuff.density * face (load) * MIN (mark->depth, 2.0 * load->diameter);
		mark->front_speed = K (about, CHIP_SPEED) * load->speed;
		mark->crater_radius = 0.7 * load->diameter;
		mark->crater_depth = MIN (0.25 * load->diameter, 0.25 * thick);
		mark->piece_size = MAX (mark->piece_size, 0.2 * load->diameter);
	}
	if (!mark->through)
		stop (about, mark, K (about, BOUNCE_WOOD));
	return TRUE;
}

/* ==========================================================================
 * Bone: crushed in front, and it breaks out behind
 * ========================================================================== */

/* A round hole in front, a cone behind, and cracks along the grain.  Forensic medicine
 * reckons P = 0.44 G (V - 60)^2 / (100 C^2) mm (g, m/s, mm; Di Mizio et al. 2012, printed
 * without the square, without which it is no length): a face that bears 145 MPa at any
 * depth, which is what compact bone bears when it is pressed, and 60 m/s that are lost at
 * its surface. */
static gboolean
way_bone (const LrgFailureCase *about,
          LrgFailureMark       *mark,
          gpointer              user_data)
{
	const LrgLoad *load = &about->load;
	const gdouble  thick = about->layer->thickness;
	const gdouble  energy = lrg_load_get_energy (load);
	const gdouble  into = cos (load->angle);
	FailureStuff   stuff;
	gdouble        strength;
	gdouble        begins;
	gdouble        ratio = 1.0;
	gdouble        path = 0.0;

	(void) user_data;
	if (load->kind != LRG_LOAD_PROJECTILE)
		return FALSE;
	_lrg_failure_get_stuff (about, &stuff);
	if (!is_bony (&stuff))
		return FALSE;
	strength = K (about, BONE_STRENGTH) * stuff.compressive;
	/* a shell much thinner than the bullet is wide is no ground to bounce off (a guess) */
	begins = K (about, BONE_BREAKS_IN) * MIN (about->path / MAX (load->diameter, 1e-9), 1.0);
	(void) march (about, &stuff, strength, K (about, BONE_DRAG), about->path, MAX (load->speed - begins, 0.0), &path, &ratio);
	mark->limit = begins + march_limit (about, &stuff, strength, K (about, BONE_DRAG), about->path);
	mark->cost = 0.5 * load->mass * mark->limit * mark->limit;
	/* what is thrown aside costs a fast one more than one that just gets through */
	{
		gdouble deep, wide;
		gdouble left = march (about, &stuff, strength, K (about, BONE_DRAG), about->path, load->speed, &deep, &wide);

		if (energy > mark->cost)
			mark->cost = MAX (mark->cost, energy - left);
	}
	mushroom (load, ratio, mark);
	mark->depth = MIN (path * into, thick);
	mark->way = mark->depth > 1e-4 ? LRG_FAILURE_WAY_SPLINTER : LRG_FAILURE_WAY_NOTHING;
	if (energy > mark->cost)
	{
		mark->way = LRG_FAILURE_WAY_SPLINTER;
		mark->through = TRUE;
		mark->depth = thick;
		mark->speed_out = sqrt (2.0 * (energy - mark->cost) / load->mass);
	}
	if (mark->way == LRG_FAILURE_WAY_NOTHING)
	{
		mark->radius = 0.0;
		stop (about, mark, K (about, BOUNCE_GLASS));
		return TRUE;
	}
	/* as wide as the bullet */
	mark->radius = 0.5 * load->diameter;
	mark->piece_size = MIN (0.5 * load->diameter, thick);
	mark->front_mass = 0.1 * stuff.density * face (load) * mark->depth;
	mark->front_speed = K (about, CHIP_SPEED) * load->speed;
	if (mark->through || (!about->backed && thick - mark->depth < load->diameter && mark->depth > 0.5 * load->diameter))
	{
		const gdouble near = 0.5 * mark->diameter_out;
		const gdouble deep = MIN (0.5 * thick, load->diameter);
		const gdouble wide = near + K (about, BONE_BEVEL) * deep;

		mark->scab_depth = deep;
		mark->scab_radius = wide;
		mark->split_width = 2.0 * near;
		mark->split_length = 2.0 * wide * sqrt (stuff.grain);
		if (mark->through)
		{
			mark->exit_radius = wide;
			mark->open_radius = mark->radius;
			mark->back_mass = stuff.density * G_PI * deep * (wide * wide + wide * near + near * near) / 3.0;
			/* it cannot have more than the bullet left behind */
			mark->back_speed = MIN (0.3 * mark->speed_out, sqrt (mark->cost / MAX (mark->back_mass, 1e-12)));
		}
	}
	if (!mark->through)
		stop (about, mark, K (about, BOUNCE_GLASS));
	return TRUE;
}

/* ==========================================================================
 * Cloth: fibres that are pulled
 * ========================================================================== */

/* Cunniff 1999: V50 = (s e / 2 rho sqrt (E / rho))^(1/3) f (Ad Ap / mp). */
static gboolean
way_fibre (const LrgFailureCase *about,
           LrgFailureMark       *mark,
           gpointer              user_data)
{
	const LrgLoad *load = &about->load;
	FailureStuff   stuff;
	gdouble        energy;
	gdouble        fibre;
	gdouble        speed;
	gdouble        weight;
	gdouble        shape;

	if (load->kind != LRG_LOAD_PROJECTILE)
		return FALSE;
	_lrg_failure_get_stuff (about, &stuff);
	if (stuff.fibres < 0.5)
		return FALSE;
	/* Cunniff's numbers are those of the thread, a material says those of its cloth with
	 * the air in it.  Half the threads lie along a pull and weaving costs a fifth of
	 * their strength (a guess of the library), so by weight a thread has 2.5 times what
	 * the cloth has. */
	fibre = failure_sane (stuff.density / K (about, THREAD_BY_CLOTH), 1.0, 1e5);
	energy = lrg_load_get_energy (load);
	speed = cbrt (stuff.tensile * MAX (stuff.stretch, 1e-4) / (2.0 * fibre) * sqrt (stuff.stiffness / fibre));
	weight = stuff.density * about->path * face (load) / MAX (load->mass, 1e-12);
	/* the shape of Cunniff's curve, fitted to 9 mm and to a fragment on aramid: see the page */
	shape = K (about, CLOTH_CURVE) * pow (MAX (weight, 0.01), K (about, CLOTH_CURVE_POWER)) * sqrt (MIN (weight / 0.01, 1.0));
	/* a point slips between the threads */
	if (load->nose == LRG_LOAD_NOSE_POINTED && softness (load, front_pressure (load)) < 0.5)
		shape *= K (about, CLOTH_POINT);
	mark->limit = speed * shape;
	mark->cost = 0.5 * load->mass * mark->limit * mark->limit;
	if (energy > mark->cost)
	{
		/* What pulls along a thread runs along it as fast as sound does.  From a speed on it
		 * is stretched too far at once and breaks where it is hit, before the rest of the
		 * cloth has heard of it (Smith, McCrackin and Schiefer 1958): V^2 = c^2 (2 e sqrt
		 * (e (1 + e)) - e^2).  Then the bullet pays for the threads it breaks and for the
		 * piece it takes along, which gets its speed; between its limit and there it pays
		 * by degrees less, as is measured (Shim, Tan and Tay 1995). */
		const gdouble stretch = CLAMP (stuff.stretch, 1e-4, 1.0);
		const gdouble sound = sqrt (stuff.stiffness / fibre);
		const gdouble snaps = sound * sqrt (MAX (2.0 * stretch * sqrt (stretch * (1.0 + stretch)) - stretch * stretch, 0.0));
		const gdouble heavy = stuff.density * about->path;
		const gdouble threads = heavy * load->diameter * load->diameter * (1.0 + 2.0 * K (about, CLOTH_REACH)) * stuff.tensile * stretch / (2.0 * fibre);
		const gdouble fast = MIN (threads + heavy * face (load) * load->speed * load->speed, mark->cost);

		mark->cost += (snaps > mark->limit ? MIN ((load->speed - mark->limit) / (snaps - mark->limit), 1.0) : 1.0) * (fast - mark->cost);
		mark->way = LRG_FAILURE_WAY_HOLE;
		mark->through = TRUE;
		mark->speed_out = sqrt (2.0 * (energy - mark->cost) / load->mass);
		mark->depth = about->layer->thickness;
		mark->radius = mark->exit_radius = 0.45 * load->diameter;
		mark->open_radius = 0.35 * load->diameter;       /* frayed */
		mark->back_mass = 0.2 * stuff.density * face (load) * about->layer->thickness;
		mark->back_speed = 0.3 * mark->speed_out;
		mark->piece_size = 0.2 * load->diameter;
		return TRUE;
	}
	mushroom (load, 1.0 + (K (about, FLATTEN_MOST) - 1.0) * softness (load, front_pressure (load)), mark);
	mark->energy_projectile = MIN (mark->energy_projectile, 0.5 * energy);
	/* a tent whose sides are stretched as far as they go: w^2 = 2 e R^2 */
	mark->dent_radius = MIN (8.0 * load->diameter, 0.5 * MIN (about->width, about->height));
	mark->dent_depth = mark->dent_radius * sqrt (2.0 * MIN (stuff.stretch, 0.3)) * sqrt (energy / MAX (mark->cost, 1e-12));
	mark->way = mark->dent_depth > 1e-4 ? LRG_FAILURE_WAY_DENT : LRG_FAILURE_WAY_NOTHING;
	stop (about, mark, K (about, BOUNCE_CLOTH));
	return TRUE;
}

/* ==========================================================================
 * What breaks before it bends
 * ========================================================================== */

static gboolean
is_brittle (const FailureStuff *stuff)
{
	return stuff->stretch < 0.01 && stuff->grain < 3.0 && stuff->fibres < 0.5;
}

/* Whether cracks run through it at once.  A zone as long as (K / f)^2 crumbles ahead
 * of a crack: a hair in glass, a hand in concrete.  Where the projectile is much
 * larger than that zone the crack runs off; where it is smaller it crumbles. */
static gboolean
cracks_run (const FailureStuff *stuff,
            gdouble             size)
{
	return size > 2.0 * stuff->crumbling;
}

/* Vandenberghe, Vermorel and Villermaux 2013: n = c (V / V1)^(1/2) with
 * V1 = sqrt (G / (E h)) times the speed of sound, G = K^2 / E; c from their 11 cracks
 * at 120 m/s in 1 mm of acrylic. */
guint
_lrg_failure_count_cracks (const LrgFailureCase *about,
                           const FailureStuff *stuff,
                           gdouble             thick,
                           gdouble             speed)
{
	const gdouble sound = sqrt (stuff->stiffness / stuff->density);
	const gdouble tear = stuff->toughness * stuff->toughness / stuff->stiffness;
	const gdouble own = sound * sqrt (tear / (stuff->stiffness * MAX (thick, 1e-6)));

	if (!(speed > 0.0) || !(own > 0.0))
		return 0;
	return (guint) CLAMP (K (about, CRACK_COUNT) * sqrt (speed / own) + 0.5, MIN (3.0, K (about, CRACK_MOST)), K (about, CRACK_MOST));
}

/* Glass, tiles, armour of ceramic: a cone is crushed and driven out, cracks run
 * from it. */
static gboolean
way_star (const LrgFailureCase *about,
          LrgFailureMark       *mark,
          gpointer              user_data)
{
	const LrgLoad *load = &about->load;
	const gdouble  thick = about->layer->thickness;
	const gdouble  energy = lrg_load_get_energy (load);
	const gdouble  a = 0.5 * load->diameter;
	const gdouble  half = 0.5 * MIN (about->width, about->height);
	FailureStuff   stuff;
	gdouble        ratio;
	gdouble        decay;

	if (load->kind != LRG_LOAD_PROJECTILE)
		return FALSE;
	_lrg_failure_get_stuff (about, &stuff);
	if (!is_brittle (&stuff) || !cracks_run (&stuff, load->diameter))
		return FALSE;
	ratio = 1.0 + (K (about, FLATTEN_MOST) - 1.0) * softness (load, MIN (front_pressure (load), stuff.compressive)) * MIN (about->path / load->diameter, 1.0);
	/* broken glass still has to be crushed out of the way: half of what it bears
	 * whole (Osnes et al. 2021 find 283 J for 11.4 mm of it and a 7.62 mm bullet).  It
	 * gives way before a soft bullet has flattened: some 20 mm of laminated glass
	 * stop 9 mm, not a third of that. */
	mark->cost = K (about, GLASS_CRUSHED) * stuff.compressive * face (load) * about->path;
	/* armour of ceramic holds for longer than that: lead flattens on it first, and what is
	 * crushed has nowhere to go for as long as that takes (the 1.6 a guess, so that some 10 mm
	 * stop rifle bullets, as plates of that thickness on a backing do) */
	mark->cost *= 1.0 + (1.6 * ratio - 1.0) * CLAMP ((stuff.compressive - 1.5e9) / 1.0e9, 0.0, 1.0);
	mark->cost = cost_in_haste (about, &stuff, mark->cost, face (load) * tumble (about, &stuff, 0.7 * about->path), &decay);
	mark->limit = sqrt (2.0 * mark->cost / MAX (load->mass, 1e-12));
	mark->cracks = _lrg_failure_count_cracks (about, &stuff, thick, load->speed);
	/* cracks run as long as the plate is still being pushed */
	{
		const gdouble run = K (about, CRACK_SPEED) * sqrt (stuff.stiffness / stuff.density);
		const gdouble pushed = 3.0 * (load->length + thick) / MAX (load->speed, 1e-3);

		mark->crack_length = MIN (run * pushed, 2.0 * half);
	}
	mark->rings = load->speed > 20.0 ? 2u + (guint) (load->seed & 1u) : 0u;
	/* what is under stress inside goes all at once, into the smaller pieces the
	 * more there is: EN 12150 asks 40 in 5 cm x 5 cm of 100 MPa */
	if (stuff.locked > 4e7)
	{
		mark->way = LRG_FAILURE_WAY_SHATTER;
		mark->fragment_size = K (about, CRUMB_SIZE) * pow (1e8 / stuff.locked, 2.0) * MAX (thick / 0.006, 0.5);
		mark->crack_length = 2.0 * half;
	}
	else if (mark->crack_length >= half && thick < 0.01 * half && !about->backed)
	{
		mark->way = LRG_FAILURE_WAY_SHATTER;       /* the shards have nothing that holds them */
		mark->fragment_size = 2.0 * half * G_PI / MAX (mark->cracks, 3u);
	}
	else
		mark->way = LRG_FAILURE_WAY_CRACK;
	if (energy > mark->cost)
	{
		const gdouble hole = MIN (a + K (about, GLASS_CONE) * thick, K (about, GLASS_HOLE) * a);

		mushroom (load, ratio, mark);
		mark->through = TRUE;
		mark->speed_out = sqrt (2.0 * (energy - mark->cost) * exp (-decay) / load->mass);
		mark->depth = thick;
		mark->radius = mark->open_radius = MAX (hole, 0.5 * mark->diameter_out);
		mark->exit_radius = MAX (a + K (about, GLASS_CONE) * thick, mark->radius);
		if (mark->way == LRG_FAILURE_WAY_SHATTER)
			mark->back_mass = stuff.density * thick * about->width * about->height;
		else
			mark->back_mass = stuff.density * thick * G_PI * (mark->radius * mark->radius + mark->radius * mark->exit_radius + mark->exit_radius * mark->exit_radius) / 3.0;
		mark->front_mass = 0.15 * mark->back_mass;
		mark->back_mass *= 0.85;
		/* the cone goes along with some of the speed, the rest of a pane falls */
		{
			const gdouble cone = stuff.density * thick * G_PI * mark->exit_radius * mark->exit_radius;
			const gdouble share = MIN (cone / MAX (mark->back_mass, 1e-12), 1.0);

			mark->back_speed = 0.3 * mark->speed_out * sqrt (share);
			mark->front_speed = 0.08 * mark->speed_out * sqrt (share);
		}
		mark->piece_size = 0.6 * thick;
		return TRUE;
	}
	mushroom (load, ratio, mark);
	mark->energy_projectile = MIN (mark->energy_projectile, 0.5 * energy);
	/* A plate holds a slow one without a crack: Roark's stress under it, and round
	 * what presses on its skin a ring that pulls with (1 - 2 nu) / 2 of the pressure
	 * (Hertz).  A soft one presses as hard as it flows against it. */
	{
		const gdouble bends = _lrg_failure_get_blow_stress (about, &stuff, NULL);
		const gdouble rings = load->strength > 0.0 ? 0.5 * (1.0 - 2.0 * stuff.poisson) * MIN (front_pressure (load), stuff.compressive) : 0.0;

		if (MAX (bends, rings) < stuff.tensile + stuff.locked)
		{
			mark->way = LRG_FAILURE_WAY_NOTHING;
			mark->cracks = mark->rings = 0;
			mark->crack_length = mark->fragment_size = 0.0;
			stop (about, mark, K (about, BOUNCE_GLASS));
			return TRUE;
		}
	}
	/* It crushes its way in as far as its energy goes, and a cone as steep as that of
	 * a hole flakes off round it.  Nothing holds a bullet in glass: it falls. */
	{
		const gdouble deep = MIN (thick * energy / MAX (mark->cost, 1e-12), 0.5 * thick);

		mark->crater_depth = MIN (0.5 * deep, 0.5 * thick);
		mark->crater_radius = MIN (a + K (about, GLASS_CONE) * mark->crater_depth, half);
		mark->depth = 0.0;
	}
	mark->front_mass = stuff.density * G_PI * mark->crater_radius * mark->crater_radius * mark->crater_depth / 3.0;
	mark->front_speed = K (about, CHIP_SPEED) * load->speed;
	if (mark->way == LRG_FAILURE_WAY_SHATTER)
	{
		mark->back_mass = stuff.density * thick * about->width * about->height - mark->front_mass;
		mark->back_speed = 0.02 * load->speed;
	}
	mark->piece_size = MIN (0.4 * thick, 0.5 * mark->crater_radius);
	stop (about, mark, K (about, BOUNCE_BROKEN));
	return TRUE;
}

/* The nose of NDRC's rule. */
static gdouble
nose_number (const LrgFailureCase *about)
{
	switch (about->load.nose)
	{
	case LRG_LOAD_NOSE_FLAT:
		return K (about, NOSE_FLAT);
	case LRG_LOAD_NOSE_POINTED:
		return K (about, NOSE_POINTED);
	default:
		return K (about, NOSE_ROUND);
	}
}

/* How deep a hard projectile @d across gets into thick concrete, in diameters: the
 * rule of the NDRC (1946) in SI units, as Kennedy (1976) and UKAEA print it. */
static gdouble
ndrc_depth (gdouble rule,
            gdouble nose,
            gdouble mass,
            gdouble d,
            gdouble speed,
            gdouble strength)
{
	const gdouble g = rule * nose * mass * pow (speed, 1.8) / (pow (d, 2.8) * sqrt (strength));

	return g <= 1.0 ? 2.0 * sqrt (g) : g + 1.0;
}

/* and the speed for a depth */
static gdouble
ndrc_speed (gdouble rule,
            gdouble nose,
            gdouble mass,
            gdouble d,
            gdouble depth,
            gdouble strength)
{
	const gdouble g = depth <= 2.0 ? 0.25 * depth * depth : depth - 1.0;

	return pow (g * pow (d, 2.8) * sqrt (strength) / (rule * nose * MAX (mass, 1e-12)), 1.0 / 1.8);
}

/* thickness that is just gone through, in diameters: a parabola up to a depth of 1.35,
 * a line after it */
static gdouble
ndrc_perforation (const LrgFailureCase *about,
                  gdouble               depth)
{
	return depth <= 1.35 ? K (about, THROUGH_RISE) * depth - K (about, THROUGH_BEND) * depth * depth : K (about, THROUGH_FROM) + K (about, THROUGH_SLOPE) * depth;
}

/* and the one that just stays whole behind */
static gdouble
ndrc_scabbing (const LrgFailureCase *about,
               gdouble               depth)
{
	return depth <= 0.65 ? K (about, SCAB_RISE) * depth - K (about, SCAB_BEND) * depth * depth : K (about, SCAB_FROM) + K (about, SCAB_SLOPE) * depth;
}

/* the depth that goes with a thickness; halved, for with constants of a game's own the
 * two parts need not meet */
static gdouble
ndrc_depth_for (const LrgFailureCase *about,
                gdouble               thickness)
{
	gdouble low = 0.0;
	gdouble high = MAX (thickness, 1.0);
	guint   i;

	while (high < 1e9 && ndrc_perforation (about, high) < thickness)
		high *= 2.0;
	for (i = 0; i < 48; i++)
	{
		const gdouble middle = 0.5 * (low + high);

		if (ndrc_perforation (about, middle) < thickness)
			low = middle;
		else
			high = middle;
	}
	return high;
}

/* Concrete, brick, stone, plaster: it crumbles in front and breaks out behind. */
static gboolean
way_crater (const LrgFailureCase *about,
            LrgFailureMark       *mark,
            gpointer              user_data)
{
	const LrgLoad *load = &about->load;
	const gdouble  thick = about->layer->thickness;
	const gdouble  nose = nose_number (about);
	const gdouble  slope = K (about, CRATER_SLOPE);      /* sides of the craters, 60 degrees off the axis */
	const gdouble  into = cos (load->angle);
	FailureStuff   stuff;
	gdouble        ratio;
	gdouble        d;
	gdouble        depth;
	gdouble        whole;
	gdouble        weak;
	gdouble        rest = 0.0;      /* m/s behind it, if it were all weak */

	/* a hammer chips it as well; what is wider than it is thick bends it */
	if (load->kind != LRG_LOAD_PROJECTILE && (load->kind != LRG_LOAD_BLOW || load->diameter > thick))
		return FALSE;
	_lrg_failure_get_stuff (about, &stuff);
	if (!is_brittle (&stuff) || cracks_run (&stuff, load->diameter))
		return FALSE;
	/* a body of lead is a flat lump before it is a diameter deep */
	ratio = 1.0 + (K (about, FLATTEN_MOST) - 1.0) * softness (load, MIN (front_pressure (load), 5.0 * stuff.compressive + 0.5 * stuff.density * load->speed * load->speed));
	mushroom (load, ratio, mark);
	d = mark->diameter_out;
	depth = ndrc_depth (K (about, NDRC), nose, load->mass, d, load->speed * into, stuff.compressive);
	/* with the ground behind it nothing breaks out there: it has to be gone through */
	whole = about->backed ? depth * d : ndrc_perforation (about, depth) * d;
	mark->limit = about->backed ? ndrc_speed (K (about, NDRC), nose, load->mass, d, MAX (thick / d, 0.0), stuff.compressive) / into
	                            : ndrc_speed (K (about, NDRC), nose, load->mass, d, ndrc_depth_for (about, thick / d), stuff.compressive) / into;
	/* The rule goes with the root of the strength, for it was found with concretes that
	 * differ by four at most.  Plaster, adobe and foamed stone are far below them: there a
	 * bullet crushes its way and throws aside what is in it. */
	weak = load->kind == LRG_LOAD_PROJECTILE ? CLAMP (2.0 - 2.0 * stuff.compressive / MAX (K (about, WEAK_BELOW), 1e-9), 0.0, 1.0) : 0.0;
	if (weak > 0.0)
	{
		const gdouble strength = K (about, WEAK_STRENGTH) * stuff.compressive * (about->backed ? K (about, BACKED) : 1.0);
		gdouble       path;
		gdouble       wide;
		const gdouble left = march (about, &stuff, strength, K (about, WEAK_DRAG), about->path, load->speed, &path, &wide);
		const gdouble limit = march_limit (about, &stuff, strength, K (about, WEAK_DRAG), about->path);

		rest = sqrt (2.0 * left / MAX (load->mass, 1e-12));
		mark->limit += weak * (limit - mark->limit);
		depth += weak * (path * into / d - depth);
		/* what is just gone through, so that the two agree on whether it is */
		whole = load->speed > mark->limit ? MAX (whole, thick * 1.0001) : MIN (whole, thick);
		if (weak >= 1.0 && load->speed > mark->limit)
			whole = G_MAXDOUBLE;
	}
	/* and what is much stronger than concrete has at least to be crushed, as glass has */
	{
		const gdouble crush = sqrt (2.0 * K (about, GLASS_CRUSHED) * stuff.compressive * face (load) * about->path / MAX (load->mass, 1e-12));

		if (crush > mark->limit)
		{
			mark->limit = crush;
			whole = load->speed > crush ? MAX (thick * load->speed / crush, thick * 1.0001) : MIN (whole, thick);
			depth *= load->speed > crush ? 1.0 : MIN (thick / MAX (depth * d, 1e-12), 1.0);
		}
	}
	mark->cost = 0.5 * load->mass * mark->limit * mark->limit;
	mark->way = load->speed > 0.0 && depth * d > 1e-4 ? LRG_FAILURE_WAY_CRATER : LRG_FAILURE_WAY_NOTHING;
	if (mark->way == LRG_FAILURE_WAY_NOTHING)
	{
		stop (about, mark, K (about, BOUNCE_STONE));
		return TRUE;
	}
	mark->depth = MIN (depth * d, thick);
	/* the crater ends where it is held in from all sides, some two diameters deep
	 * (Forrestal et al. 1994) */
	mark->crater_depth = MIN (MIN (mark->depth, K (about, CRATER_DEPTH) * load->diameter), 0.5 * thick);
	mark->crater_radius = 0.5 * d + slope * mark->crater_depth;
	mark->front_mass = stuff.density * G_PI / 3.0 * mark->crater_depth
	                   * (mark->crater_radius * mark->crater_radius + mark->crater_radius * 0.5 * d + 0.25 * d * d);
	mark->piece_size = MAX (0.6 * mark->crater_depth, 0.5 * load->diameter);
	mark->cracks = 4u + (guint) (load->seed % 4u);
	mark->crack_length = 2.0 * mark->crater_radius;
	/* chips jump off with a few to some tens of metres a second */
	mark->front_speed = K (about, STONE_CHIP_SPEED) * load->speed;
	if (thick < whole)
	{
		const gdouble t = thick / MAX (whole, 1e-9);

		mark->through = TRUE;
		/* UFC 4-023-07, equation 5-9 */
		mark->speed_out = load->speed * pow (1.0 - t, K (about, CONCRETE_REST));
		mark->speed_out += weak * (rest - mark->speed_out);
		mark->radius = mark->open_radius = 0.5 * d;
		mark->scab_depth = MAX (thick - mark->crater_depth, 0.3 * thick);
		mark->scab_depth = MIN (mark->scab_depth, 2.5 * d);
	}
	else
	{
		mark->radius = 0.5 * d;
		if (!about->backed && thick < ndrc_scabbing (about, depth) * d)
			/* a cone breaks off behind; a third of what was left stays (a guess: the
			 * rules say when, not how deep) */
			mark->scab_depth = MIN (K (about, SCAB_SHARE) * (thick - mark->depth), 2.0 * d);
		stop (about, mark, K (about, BOUNCE_BROKEN));
	}
	if (mark->scab_depth > 0.0)
	{
		mark->scab_radius = 0.5 * d + slope * mark->scab_depth;
		mark->exit_radius = mark->through ? 0.5 * d : 0.0;
		mark->back_mass = stuff.density * G_PI / 3.0 * mark->scab_depth
		                  * (mark->scab_radius * mark->scab_radius + mark->scab_radius * 0.5 * d + 0.25 * d * d);
		mark->back_speed = mark->through ? MIN (0.25 * mark->speed_out, 60.0) + 3.0 : 3.0;
	}
	return TRUE;
}

/* ==========================================================================
 * The list
 * ========================================================================== */

const FailureBuiltin *
_lrg_failure_get_builtins (void)
{
	static const FailureBuiltin builtins[] = {
		{ "hole", way_hole },
		{ "plug", way_plug },
		{ "splinter", way_splinter },
		{ "bone", way_bone },
		{ "crater", way_crater },
		{ "star", way_star },
		{ "soft", way_soft },
		{ "fibre", way_fibre },
		{ "bend", _lrg_failure_way_bend },
		{ "press", _lrg_failure_way_press },
		{ "blast", _lrg_failure_way_blast },
		{ "heat", _lrg_failure_way_heat },
		{ "squeeze", _lrg_failure_way_squeeze },
		{ NULL, NULL }
	};

	return builtins;
}
