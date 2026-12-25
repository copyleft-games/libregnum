/* lrg-strike-ways.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The ways for one of two things to give when they strike each other that the engine
 * comes with.  Each says at which force it begins and what it takes to go on; which of
 * them comes to pass is worked out in lrg-strike.c.  Sources and limits are in
 * docs/modules/substance/striking.org.
 */

#include "config.h"

#include <math.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-strike-private.h"

#define RULE(self, name) ((self)->rules->k[STRIKE_K_##name])

/* m2 of the largest face the two can touch with */
static gdouble
face_of (const StrikeSide *self)
{
	return G_PI * self->open.radius * self->open.radius;
}

/* ==========================================================================
 * Where they touch
 * ========================================================================== */

/* Whether it is dented by the other at all: by as much as it is softer. */
static gboolean
is_dented (const StrikeSide *self)
{
	return self->pressure <= RULE (self, ALIKE) * self->met;
}

/* A dent of any kind: as hard as the softer of the two presses, over a face that grows
 * until they touch all over.  A ball sinks into a plane by a^2 / 2 R, so the force rises
 * with the depth, 2 pi R p. */
static void
press_in (const StrikeSide *self,
          LrgStrikeWay     *way)
{
	const gdouble p = MIN (self->pressure, self->met);
	const gdouble r = self->open.curve;
	const gdouble full = p * face_of (self);

	if (r > 0.0)
	{
		/* Hertz: the pressure in the middle is 6 F E^2 / (pi^3 R^2), to the third */
		const gdouble flows = RULE (self, YIELDS_AT) * MIN (_lrg_firmness_is_brittle (&self->stuff) ? self->stuff.compressive : self->stuff.yield, p);
		const gdouble first = G_PI * G_PI * G_PI * r * r * flows * flows * flows * self->compliance * self->compliance / 6.0;
		/* two that are as hard as each other give half of it each */
		const gdouble both = self->met <= RULE (self, ALIKE) * self->pressure ? 2.0 : 1.0;

		way->force = MIN (first, 0.5 * full);
		way->rise = both * 2.0 * G_PI * r * p;
		way->most = full;
	}
	else
		way->force = full;
}

static gboolean
way_dent (const LrgStrikeCase *about,
          LrgStrikeWay        *way,
          gpointer             user_data)
{
	const StrikeSide *self = (const StrikeSide *) about;

	if (_lrg_firmness_is_brittle (&self->stuff) || _lrg_firmness_is_springy (&self->stuff) || !is_dented (self))
		return FALSE;
	press_in (self, way);
	way->way = LRG_FAILURE_WAY_DENT;
	return TRUE;
}

/* N that part a thing whose face is touched in its middle: cracks run from the dent as
 * far as (x P / K)^(2/3) (Lawn, Evans and Marshall 1980; Anstis et al. 1981), and it is in
 * two when they get to its sides.  Pressed all over it does not split: by the width of
 * the strips in the Brazilian test, (1 - b^2)^(3/2). */
static gdouble
split_force (const StrikeSide *self)
{
	const LrgStriker *own = self->open.own;
	const gdouble     far = 0.5 * MIN (MIN (own->width, own->height), 2.0 * own->thickness);
	const gdouble     part = RULE (self, RADIAL) * sqrt (self->stuff.stiffness / MIN (MAX (self->pressure, 1.0), self->stuff.stiffness));
	const gdouble     covers = MIN (self->open.radius / MAX (far, 1e-9), RULE (self, COVERS));
	const gdouble     free = 1.0 - covers * covers;

	return self->stuff.toughness * far * sqrt (far) / part / (free * sqrt (free));
}

gdouble
_lrg_strike_get_crack (const StrikeSide *self,
                       gdouble           force)
{
	const gdouble part = RULE (self, RADIAL) * sqrt (self->stuff.stiffness / MIN (MAX (self->pressure, 1.0), self->stuff.stiffness));
	const gdouble root = lrg_det_cbrt (part * MAX (force, 0.0) / self->stuff.toughness);

	return root * root;
}

/* Stone, glass and ice are crushed where metal is dented, and a hole that gets deeper
 * drives them apart like a wedge. */
static gboolean
way_crumble (const LrgStrikeCase *about,
             LrgStrikeWay        *way,
             gpointer             user_data)
{
	const StrikeSide *self = (const StrikeSide *) about;
	const LrgStriker *own = about->own;

	if (!_lrg_firmness_is_brittle (&self->stuff) || own->form == LRG_STRIKER_ROD || !is_dented (self))
		return FALSE;
	press_in (self, way);
	way->way = LRG_FAILURE_WAY_CRATER;
	if (own->form == LRG_STRIKER_LUMP && !own->backed)
	{
		const gdouble full = MIN (self->pressure, self->met) * face_of (self);
		const gdouble splits = split_force (self);

		if (splits > full && splits < 1e30 && RULE (self, DEEP) > 0.0)
		{
			way->travel = about->radius * (splits / full - 1.0) / RULE (self, DEEP);
			if (way->rise > 0.0)
				way->travel += (full - way->force) / way->rise;
			way->ends = TRUE;
		}
	}
	return TRUE;
}

/* The skin beside a contact is pulled apart.  A ring crack opens when that pull, over a
 * depth that goes with the size of the contact, is more than its toughness: what is small
 * bears far more than its tensile strength (Auerbach 1891). */
static gboolean
way_crack (const LrgStrikeCase *about,
           LrgStrikeWay        *way,
           gpointer             user_data)
{
	const StrikeSide *self = (const StrikeSide *) about;
	const gdouble     skin = (1.0 - 2.0 * self->stuff.poisson) / (2.0 * G_PI);
	const gdouble     bears = self->stuff.toughness / (RULE (self, RING) * MAX (skin, 1e-3));
	const gdouble     flat = bears * about->radius * sqrt (about->radius);
	gdouble           force = flat;

	if (!_lrg_firmness_is_brittle (&self->stuff) || about->own->form == LRG_STRIKER_ROD)
		return FALSE;
	/* a = (3 F R / 4 E)^(1/3): the pull times the root of a goes with the root of F / R */
	if (about->curve > 0.0)
		force = MIN (bears * bears * 0.75 * about->curve * self->compliance, flat);
	/* and the skin has to be pulled as hard as it bears, over what is touched all over */
	force = MAX (force, about->curve > 0.0 ? 0.0 : (self->stuff.tensile + self->stuff.locked) * about->radius * about->radius / MAX (skin, 1e-3));
	way->way = LRG_FAILURE_WAY_CRACK;
	way->event = TRUE;
	way->force = force;
	return TRUE;
}

static gdouble
cracks_take (const StrikeSide *self,
             gdouble           faces)
{
	const LrgStriker *own = self->open.own;

	return faces * MIN (own->width, own->height) * own->thickness * self->stuff.toughness * self->stuff.toughness / self->stuff.stiffness;
}

static gboolean
way_split (const LrgStrikeCase *about,
           LrgStrikeWay        *way,
           gpointer             user_data)
{
	const StrikeSide *self = (const StrikeSide *) about;

	if (!_lrg_firmness_is_brittle (&self->stuff) || about->own->form != LRG_STRIKER_LUMP || about->own->backed)
		return FALSE;
	way->way = LRG_FAILURE_WAY_SHATTER;
	way->event = TRUE;
	way->ends = TRUE;
	way->force = split_force (self);
	way->energy = cracks_take (self, RULE (self, FACES));
	return way->force < 1e30;
}

/* ==========================================================================
 * Rods
 * ========================================================================== */

/* A rod is pressed together over all of its length, or crushed. */
static gboolean
way_squash (const LrgStrikeCase *about,
            LrgStrikeWay        *way,
            gpointer             user_data)
{
	const StrikeSide *self = (const StrikeSide *) about;
	const LrgStriker *own = about->own;
	const gdouble     area = 0.25 * G_PI * own->width * own->width;

	if (own->form != LRG_STRIKER_ROD || _lrg_firmness_is_springy (&self->stuff))
		return FALSE;
	if (_lrg_firmness_is_brittle (&self->stuff))
	{
		way->whole = TRUE;
		way->way = LRG_FAILURE_WAY_SHATTER;
		way->event = TRUE;
		way->ends = TRUE;
		way->force = self->stuff.compressive * area;
		way->energy = 2.0 * area * self->stuff.toughness * self->stuff.toughness / self->stuff.stiffness;
		return TRUE;
	}
	way->whole = TRUE;
	way->way = LRG_FAILURE_WAY_DENT;
	way->force = (self->stuff.grain >= 3.0 ? self->stuff.compressive : self->stuff.yield) * area;
	way->travel = 0.5 * MAX (own->free_length, own->width);
	return TRUE;
}

/* What is long and thin gives way sideways: straight by Euler, shorter ones by Johnson's
 * parabola; struck aslant, beside its middle or when it is bent already, as soon as that
 * bends it at its foot.  Then it folds there, for as much as the hinge takes. */
static gboolean
way_buckle (const LrgStrikeCase *about,
            LrgStrikeWay        *way,
            gpointer             user_data)
{
	const StrikeSide *self = (const StrikeSide *) about;
	const LrgStriker *own = about->own;
	const gdouble     d = own->width;
	const gdouble     length = own->free_length;
	const gdouble     flow = self->stuff.yield;
	const gdouble     hinge = flow * d * d * d / 6.0;
	const gdouble     squashes = flow * 0.25 * G_PI * d * d;
	const gdouble     slender = RULE (self, HEAD_HELD) * length / (0.25 * d);
	const gdouble     euler = G_PI * G_PI * self->stuff.stiffness / MAX (slender * slender, 1e-9);
	const gdouble     straight = (euler < 0.5 * flow ? euler : flow * (1.0 - 0.25 * flow / euler)) * 0.25 * G_PI * d * d;
	/* Struck aslant its head is taken along sideways while it goes in: as far as a beam
	 * that is held at its foot bends for that, 3 E I u / L^2, and no harder than the
	 * two rub on each other. */
	const gdouble     lean = MIN (own->lean, 1.5);
	const gdouble     into = MIN (own->gives > 0.0 ? about->energy / own->gives : length, MAX (own->gives_room, 0.1 * length));
	const gdouble     aside = lrg_det_sin (lean) / lrg_det_cos (lean) * into;
	const gdouble     bends = length + RULE (self, FOOT) * d;
	const gdouble     taken = 3.0 * self->stuff.stiffness * G_PI * d * d * d * d / 64.0 * aside / (bends * bends);
	const gdouble     rubs = own->grip > 0.0 ? own->grip : 0.3;
	const gdouble     arm = fabs (own->offset) + length * lrg_det_sin (MIN (own->bent, 0.5 * G_PI));
	const gdouble     most = 0.5 * G_PI - MIN (own->bent, 0.5 * G_PI);
	const gdouble     folds = RULE (self, FOLDS) * self->stuff.stretch;
	gdouble           low = 0.0;
	gdouble           high = MIN (straight, squashes);
	guint             i;

	if (own->form != LRG_STRIKER_ROD || !(length > 0.0) || _lrg_firmness_is_springy (&self->stuff) || most <= 1e-3)
		return FALSE;
	for (i = 0; i < 48 && (arm > 0.0 || taken > 0.0); i++)
	{
		const gdouble p = 0.5 * (low + high);
		const gdouble used = p / squashes;

		if (p * arm / MAX (1.0 - p / straight, 1e-9) + MIN (taken, rubs * p * bends) > hinge * (1.0 - used * used))
			high = p;
		else
			low = p;
	}
	way->force = high;
	way->after = MIN (hinge * 0.5 * G_PI / length, 0.999 * high);
	/* that force over this way is the hinge times the angle */
	way->travel = MIN (most, folds) * hinge / way->after;
	way->whole = TRUE;
	way->way = LRG_FAILURE_WAY_BUCKLE;
	/* snapped, or laid flat: either way it is out of the way */
	way->ends = TRUE;
	return TRUE;
}

/* ==========================================================================
 * Plates
 * ========================================================================== */

static gboolean
is_free_plate (const LrgStrikeCase *about)
{
	return about->own->form == LRG_STRIKER_PLATE && !about->own->backed;
}

/* m, the radius of the spot a plate is pushed on */
static gdouble
spot_of (const StrikeSide *self)
{
	return self->open.radius * (self->open.curve > 0.0 ? 0.2 : 1.0);
}

gdouble
_lrg_strike_get_spring (const StrikeSide *self)
{
	const LrgStriker *own = self->open.own;

	if (own->form == LRG_STRIKER_ROD)
		return own->free_length / (self->stuff.stiffness * 0.25 * G_PI * own->width * own->width);
	if (is_free_plate (&self->open))
		return 1.0 / _lrg_failure_get_plate_spring (&self->about, &self->stuff);
	return 0.0;
}

/* Metal bends round the spot, then stretches like a drum, and tears when it has gone so
 * far that its slope stretches it as far as it can: the laws of "bend" of breaking. */
static gboolean
way_bend (const LrgStrikeCase *about,
          LrgStrikeWay        *way,
          gpointer             user_data)
{
	const StrikeSide *self = (const StrikeSide *) about;
	const gdouble     h = about->own->thickness;
	const gdouble     half = 0.5 * MIN (about->own->width, about->own->height);
	const gdouble     inner = CLAMP (about->radius, 1e-6, half);
	const gdouble     wide = MIN (4.0 * inner + 3.0 * h, half);
	const gdouble     flow = self->stuff.yield * _lrg_failure_get_rate_factor (&self->about, about->speed / (3.0 * G_SQRT2 * MAX (inner, h)));
	const gdouble     spread = lrg_det_log (MAX (wide / inner, 1.5));

	if (!is_free_plate (about) || !_lrg_firmness_is_ductile (&self->stuff))
		return FALSE;
	way->whole = TRUE;
	way->way = LRG_FAILURE_WAY_DENT;
	way->force = G_PI * flow * h * h * (about->own->held ? 1.0 : 0.5);
	way->rise = 2.0 * G_PI * flow * h / spread;
	way->travel = MIN (inner * spread * sqrt (2.0 * MIN (self->stuff.stretch, 0.5)), wide);
	way->ends = TRUE;
	return TRUE;
}

/* N at which the skin behind the spot is pulled apart */
static gdouble
first_crack (const StrikeSide *self)
{
	return (self->stuff.tensile + self->stuff.locked) / _lrg_failure_get_plate_stress (&self->about, &self->stuff, MAX (spot_of (self), 1e-6));
}

static gboolean
way_fissure (const LrgStrikeCase *about,
             LrgStrikeWay        *way,
             gpointer             user_data)
{
	const StrikeSide *self = (const StrikeSide *) about;

	if (!is_free_plate (about) || _lrg_firmness_is_springy (&self->stuff) || (self->stuff.stretch >= 0.01 && self->stuff.grain < 3.0) || self->stuff.fibres >= 0.5)
		return FALSE;
	way->whole = TRUE;
	way->way = LRG_FAILURE_WAY_CRACK;
	way->event = TRUE;
	way->force = first_crack (self);
	return TRUE;
}

/* A pane falls to pieces at twice the force of its first crack, tempered glass at once;
 * wood takes three times the energy of its first fibre: as "bend" of breaking has it. */
static gboolean
way_break (const LrgStrikeCase *about,
           LrgStrikeWay        *way,
           gpointer             user_data)
{
	const StrikeSide *self = (const StrikeSide *) about;
	const gboolean    wood = self->stuff.grain >= 3.0;

	if (!is_free_plate (about) || _lrg_firmness_is_springy (&self->stuff) || (self->stuff.stretch >= 0.01 && !wood) || self->stuff.fibres >= 0.5)
		return FALSE;
	way->whole = TRUE;
	way->way = wood ? LRG_FAILURE_WAY_SPLINTER : LRG_FAILURE_WAY_SHATTER;
	way->event = TRUE;
	way->ends = TRUE;
	way->force = first_crack (self) * (wood ? sqrt (_lrg_failure_settings_k (NULL, FAILURE_K_WOOD_BLOW)) : self->stuff.locked > 4e7 ? 1.0 : 2.0);
	/* fibres that break one after the other take as much again as was wound up; glass
	 * takes next to nothing */
	way->energy = wood ? 0.5 * way->force * way->force * _lrg_strike_get_spring (self) : cracks_take (self, RULE (self, FACES));
	return TRUE;
}

/* ==========================================================================
 * What stands in something
 * ========================================================================== */

static gboolean
way_goes_in (const LrgStrikeCase *about,
             LrgStrikeWay        *way,
             gpointer             user_data)
{
	const LrgStriker *own = about->own;

	if (!(own->gives > 0.0) || !(own->gives_room > 0.0))
		return FALSE;
	way->whole = TRUE;
	way->way = LRG_FAILURE_WAY_OTHER;
	way->force = own->gives;
	way->rise = MAX (own->gives_rise, 0.0);
	way->knee = MAX (own->gives_knee, 0.0);
	way->rise_after = MAX (own->gives_rise_after, 0.0);
	way->travel = own->gives_room;
	/* nothing behind it: it goes on */
	way->ends = own->seat < 0.0;
	return TRUE;
}

static gboolean
way_seat (const LrgStrikeCase *about,
          LrgStrikeWay        *way,
          gpointer             user_data)
{
	const LrgStriker *own = about->own;

	if (!(own->seat > 0.0) || !(own->seat_room > 0.0))
		return FALSE;
	way->whole = TRUE;
	way->way = LRG_FAILURE_WAY_DENT;
	/* not before it is all the way in */
	way->force = own->seat;
	way->travel = own->seat_room;
	return TRUE;
}

const StrikeBuiltin *
_lrg_strike_get_builtins (void)
{
	static const StrikeBuiltin builtins[] = {
		{ "goes in", way_goes_in },
		{ "seat", way_seat },
		{ "dent", way_dent },
		{ "crumble", way_crumble },
		{ "crack", way_crack },
		{ "split", way_split },
		{ "squash", way_squash },
		{ "buckle", way_buckle },
		{ "bend", way_bend },
		{ "fissure", way_fissure },
		{ "break", way_break },
		{ NULL, NULL }
	};

	return builtins;
}
