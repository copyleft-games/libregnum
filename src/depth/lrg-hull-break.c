/* lrg-hull-break.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the walls of an LrgHull bear: how they give, speak, crack, come apart, jam
 * and fall in.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../audio/lrg-audio-dsp-private.h"
#include "../core/lrg-math3d.h"
#include "lrg-hull-private.h"

#define MOST_EVENTS 64u          /* in a step */

/* ==========================================================================
 * Where things are on a wall
 * ========================================================================== */

/* A point of a wall: @u along and @v across, 0 to 1. */
void
_lrg_hull_point_on (const HullPart *part,
                    gdouble         u,
                    gdouble         v,
                    gfloat         *out)
{
	const LrgHullWall *w = &part->wall;
	gfloat             p[3] = { 0.0f, 0.0f, 0.0f };

	switch (w->shape)
	{
	case LRG_HULL_DISC:
		p[0] = (gfloat) (w->radius * sqrt (u) * cos (2.0 * G_PI * v));
		p[1] = (gfloat) (w->radius * sqrt (u) * sin (2.0 * G_PI * v));
		break;
	case LRG_HULL_CYLINDER:
		p[0] = (gfloat) (w->radius * cos (2.0 * G_PI * v));
		p[1] = (gfloat) (w->width * (u - 0.5));
		p[2] = (gfloat) (w->radius * sin (2.0 * G_PI * v));
		break;
	case LRG_HULL_SPHERE:
		{
			const gdouble z = 2.0 * u - 1.0;
			const gdouble ring = sqrt (MAX (1.0 - z * z, 0.0));

			p[0] = (gfloat) (w->radius * ring * cos (2.0 * G_PI * v));
			p[1] = (gfloat) (w->radius * z);
			p[2] = (gfloat) (w->radius * ring * sin (2.0 * G_PI * v));
		}
		break;
	default:
		p[0] = (gfloat) (w->width * (u - 0.5));
		p[1] = (gfloat) (w->height * (v - 0.5));
		break;
	}
	lrg_math3d_transform_point (part->matrix, p, out);
}

/* The way in at a point of it. */
void
_lrg_hull_way_in (const HullPart *part,
                  const gfloat   *at,
                  gfloat         *out)
{
	const gfloat *m = part->matrix;
	gfloat        length;
	guint         k;

	for (k = 0; k < 3; k++)
		out[k] = part->wall.shape == LRG_HULL_PLATE || part->wall.shape == LRG_HULL_DISC ? m[8 + k] : m[12 + k] - at[k];
	if (part->wall.shape == LRG_HULL_CYLINDER)
	{
		const gfloat along = out[0] * m[4] + out[1] * m[5] + out[2] * m[6];

		for (k = 0; k < 3; k++)
			out[k] -= along * m[4 + k];
	}
	length = sqrtf (out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
	for (k = 0; k < 3; k++)
		out[k] = length > 1e-6f ? out[k] / length : (k == 1 ? -1.0f : 0.0f);
}

/* Metres of the wall along and across the way of a crack. */
static void
crack_scale (const HullPart  *part,
             const HullCrack *crack,
             gdouble         *out_along,
             gdouble         *out_across)
{
	const LrgHullWall *w = &part->wall;
	gdouble            u = 1.0;
	gdouble            v = 1.0;

	switch (w->shape)
	{
	case LRG_HULL_DISC:
		u = w->radius;
		v = 2.0 * G_PI * w->radius * sqrt (crack->u);
		break;
	case LRG_HULL_CYLINDER:
		u = w->width;
		v = 2.0 * G_PI * w->radius;
		break;
	case LRG_HULL_SPHERE:
		u = 2.0 * w->radius;
		v = 2.0 * G_PI * w->radius * sqrt (MAX (1.0 - pow (2.0 * crack->u - 1.0, 2.0), 0.01));
		break;
	default:
		u = w->width;
		v = w->height;
		break;
	}
	*out_along = crack->round ? v : u;
	*out_across = crack->round ? u : v;
}

/* A crack begins straight along its weld and leaves it further out, with the teeth
 * that tearing has.  @s: metres from where it began, to both sides. */
void
_lrg_hull_crack_uv (const HullPart  *part,
                    const HullCrack *crack,
                    gdouble          s,
                    gdouble         *out_u,
                    gdouble         *out_v)
{
	const gdouble a = crack->way;
	const gdouble side = s < 0.0 ? 2.4 : 0.0;
	const gdouble off = MAX (fabs (s) - 0.05, 0.0);
	gdouble       along;
	gdouble       across;
	gdouble       aside;

	crack_scale (part, crack, &along, &across);
	aside = 0.45 * off * sin (a + side) * MIN (off / 0.4, 1.0) + MIN (0.25 * off, 0.035) * sin (17.0 * s + 3.0 * a)
	        + MIN (0.3 * fabs (s), 0.007) * sin (71.0 * s + 5.0 * a) + MIN (0.3 * fabs (s), 0.003) * sin (211.0 * s + 7.0 * a);
	*out_u = crack->round ? crack->u + aside / across : crack->u + s / along;
	*out_v = crack->round ? crack->v + s / along : crack->v + aside / across;
	*out_u = CLAMP (*out_u, 0.004, 0.996);
	if (part->wall.shape == LRG_HULL_PLATE)
		*out_v = CLAMP (*out_v, 0.004, 0.996);
}

void
_lrg_hull_crack_at (const HullPart  *part,
                    const HullCrack *crack,
                    gdouble          s,
                    gfloat          *out)
{
	gdouble u;
	gdouble v;

	_lrg_hull_crack_uv (part, crack, s, &u, &v);
	_lrg_hull_point_on (part, u, v, out);
}

gdouble
_lrg_hull_crack_length (const HullCrack *crack)
{
	return crack->reach[0] + crack->reach[1];
}

/* Whether water comes through: a crack goes as deep as to each side. */
gboolean
_lrg_hull_crack_leaks (const HullPart  *part,
                       const HullCrack *crack)
{
	return 0.5 * _lrg_hull_crack_length (crack) >= part->wall.thickness;
}

/* m it gapes in its middle now. */
gdouble
_lrg_hull_crack_gap (const HullPart  *part,
                     const HullCrack *crack)
{
	const gdouble now = lrg_hull_material_get_crack_gap (&part->wall.material, part->tension, _lrg_hull_crack_length (crack));

	/* what has torn does not fit any more: a fourth stays, an estimate */
	return MIN (MAX (now, 0.25 * crack->widest), 0.05);
}

/* The weak points of a wall, where cracks begin: its welds.  Where on them, at what
 * load and how long the flaw in the weld is that opens are its own. */
void
_lrg_hull_make_cracks (HullPart *part)
{
	const LrgHullWall *w = &part->wall;
	const gdouble      brittle = lrg_hull_material_get_crack_size (&w->material, w->material.ultimate);
	const guint        bays = w->shape == LRG_HULL_CYLINDER && w->spacing > 0.0 ? (guint) CLAMP (floor (w->width / w->spacing + 0.5), 1.0, 200.0) : 1u;
	guint              i;

	for (i = 0; i < HULL_CRACKS; i++)
	{
		HullCrack    *crack = &part->cracks[i];
		const gdouble along = lrg_dsp_rng_unit (&part->luck);
		const gdouble side = lrg_dsp_rng_unit (&part->luck);

		memset (crack, 0, sizeof *crack);
		crack->way = 6.28 * lrg_dsp_rng_unit (&part->luck);
		crack->from = 0.70 + (i < 3 ? 0.20 : 0.27) * lrg_dsp_rng_unit (&part->luck) + (i < 3 ? 0.0 : 0.05);
		crack->start = 0.04 + 0.08 * lrg_dsp_rng_unit (&part->luck);
		crack->round = TRUE;
		switch (w->shape)
		{
		case LRG_HULL_DISC:
			crack->u = 0.94;
			crack->v = along;
			break;
		case LRG_HULL_CYLINDER:
			/* beside a frame, or beside the bulkheads without any */
			crack->u = bays > 1 ? (1.0 + floor (side * (bays - 1.0))) / bays : side < 0.5 ? 0.02 : 0.98;
			crack->u += 0.02 / w->width;
			crack->v = along;
			break;
		case LRG_HULL_SPHERE:
			/* the weld round its middle, by which a dome sits on its tube */
			crack->u = 0.53;
			crack->v = along;
			break;
		default:
			crack->round = side >= 0.5;
			crack->u = crack->round ? (side < 0.75 ? 0.02 : 0.98) : 0.1 + 0.8 * along;
			crack->v = crack->round ? 0.1 + 0.8 * along : (side < 0.25 ? 0.02 : 0.98);
			break;
		}
		if (w->material.stretch <= 0.0)
		{
			/* a scratch in the pulled side of what breaks: with the whole load of its
			 * strength it runs at once */
			crack->start = 0.95 * brittle;
			crack->from = 0.30 + 0.25 * lrg_dsp_rng_unit (&part->luck);
			if (w->shape == LRG_HULL_PLATE || w->shape == LRG_HULL_DISC)
				crack->u = w->clamped ? crack->u : 0.35 + 0.3 * side;
		}
		/* the second begins on the weld of the first and may find it */
		if (i == 1)
		{
			crack->u = part->cracks[0].u;
			crack->round = part->cracks[0].round;
			crack->v = crack->round ? fmod (part->cracks[0].v + 0.06 + 0.05 * along, 1.0) : part->cracks[0].v;
			if (!crack->round)
				crack->u = fmod (part->cracks[0].u + 0.2, 0.9) + 0.05;
			else if (w->shape == LRG_HULL_PLATE)
				crack->v = CLAMP (crack->v, 0.05, 0.95);
		}
	}
}

/* ==========================================================================
 * What is told
 * ========================================================================== */

LrgHullEvent *
_lrg_hull_tell (LrgHull          *self,
                LrgHullEventKind  kind,
                HullPart         *part,
                guint             number,
                guint             room,
                const gfloat     *at,
                gdouble           energy)
{
	LrgHullEvent e;

	if (self->events->len >= MOST_EVENTS && kind < LRG_HULL_EVENT_LEAK)
		return NULL;
	memset (&e, 0, sizeof e);
	e.kind = kind;
	e.part = number;
	e.room = room;
	if (at != NULL)
		memcpy (e.position, at, sizeof e.position);
	if (part != NULL)
	{
		e.pressure = part->pressure;
		e.load = part->load;
		e.seed = lrg_dsp_rng_next (&part->luck);
	}
	e.energy = energy;
	e.warning = self->warned;
	g_array_append_val (self->events, e);
	return &g_array_index (self->events, LrgHullEvent, self->events->len - 1u);
}

/* ==========================================================================
 * What it bears
 * ========================================================================== */

static gboolean
is_shell (const HullPart *part)
{
	return part->wall.shape == LRG_HULL_CYLINDER || part->wall.shape == LRG_HULL_SPHERE;
}

/* The share of its longest weld that is torn. */
static gdouble
torn_share (const HullPart *part)
{
	const LrgHullWall *w = &part->wall;
	const gdouble      round = w->shape == LRG_HULL_PLATE ? 2.0 * (w->width + w->height) : 2.0 * G_PI * w->radius;
	gdouble            sum = 0.0;
	guint              i;

	for (i = 0; i < HULL_CRACKS; i++)
		if (_lrg_hull_crack_leaks (part, &part->cracks[i]))
			sum += _lrg_hull_crack_length (&part->cracks[i]);
	return MIN (sum / round, 0.8);
}

/* What it fails at now, pressed from its first side or its second. */
gdouble
_lrg_hull_holds_now (const HullPart *part,
                     gdouble         pressure)
{
	gdouble sound = part->holds > 0.0 ? part->holds : pressure >= 0.0 ? part->strength.collapse : part->strength.burst;

	/* What is torn holds nothing up.  A crack along a frame leaves the skin between
	 * its ends as it is: that it takes a third as much strength as length is an
	 * estimate */
	sound *= 1.0 - 0.35 * torn_share (part);
	if (part->split_share > 0.0 && pressure >= 0.0)
		sound *= lrg_hull_wall_get_split_strength (&part->wall, part->splits, part->split_share) / part->strength.collapse;
	return MAX (sound * part->health, 1.0);
}

/* J that are in it because it is bent. */
static gdouble
strain_energy (const HullPart *part,
               gdouble         pressure)
{
	const LrgHullWall *w = &part->wall;
	const gdouble      way = fabs (lrg_hull_wall_get_deflection (w, pressure));
	gdouble            area;

	switch (w->shape)
	{
	case LRG_HULL_CYLINDER: area = 2.0 * G_PI * w->radius * w->width; break;
	case LRG_HULL_SPHERE:   area = 4.0 * G_PI * w->radius * w->radius * part->share; break;
	/* the bulge of a plate is a third as large as its middle is deep */
	case LRG_HULL_DISC:     area = G_PI * w->radius * w->radius / 3.0; break;
	default:                area = w->width * w->height * 0.3; break;
	}
	return 0.5 * fabs (pressure) * way * area;
}

/* It speaks where it is bent further than ever before (Kaiser 1950) and, near its
 * end, all the time.  How often, and how much is let go, are estimates: sizes
 * spread over decades, as those of all cracking do. */
static void
speak (LrgHull  *self,
       HullPart *part,
       guint     number,
       gdouble   before,
       gdouble   dt)
{
	const gdouble  load = MIN (part->load, 1.0);
	const gdouble  change = load - before;
	const gdouble  fresh = MAX (load - MAX (part->heard, 0.3), 0.0);
	const gdouble  again = MAX (change - fresh, 0.0) + MAX (-change, 0.0);
	const gboolean fibres = part->wall.material.layers > 1u;
	guint          round;

	if (load > 0.3 || before > 0.3)
	{
		/* fibres snap one by one */
		part->due += self->noise * (fibres ? 240.0 : 120.0) * (load - 0.25) * (fresh + 0.1 * again);
		if (load > 0.75)
			part->due += self->noise * 2.0 * pow ((load - 0.75) / 0.25, 2.0) * dt;
	}
	part->heard = MAX (part->heard, load);
	part->due = CLAMP (part->due, 0.0, 6.0);
	for (round = 0; round < 6 && part->due > 0.0; round++)
	{
		/* one is due after a wait that is never the same */
		const gdouble    wait = 0.2 - log (1.0 - 0.99 * lrg_dsp_rng_unit (&part->luck)) * 0.8;
		LrgHullEventKind kind;
		gfloat           at[3];
		gdouble          luck;

		if (part->due < wait)
			break;
		part->due -= wait;
		luck = lrg_dsp_rng_unit (&part->luck);
		kind = load > 0.7 && luck < 0.8 * (load - 0.7) ? LRG_HULL_EVENT_GROAN : luck < 0.55 ? LRG_HULL_EVENT_CREAK : LRG_HULL_EVENT_POP;
		if (part->wall.material.stretch <= 0.0)
			kind = LRG_HULL_EVENT_POP;
		_lrg_hull_point_on (part, 0.1 + 0.8 * lrg_dsp_rng_unit (&part->luck), lrg_dsp_rng_unit (&part->luck), at);
		(void) _lrg_hull_tell (self, kind, part, number, part->pressure >= 0.0 ? part->to : part->from, at,
		                       strain_energy (part, part->pressure) * pow (10.0, -6.0 + 2.5 * pow (lrg_dsp_rng_unit (&part->luck), 4.0)));
	}
}

/* m3 of hollow that fall in with it. */
static gdouble
hollow_of (const HullPart *part)
{
	const LrgHullWall *w = &part->wall;

	return w->shape == LRG_HULL_CYLINDER ? G_PI * w->radius * w->radius * w->width
	                                     : 4.0 / 3.0 * G_PI * pow (w->radius, 3.0) * part->share;
}

/* Its end. */
static void
give_way (LrgHull  *self,
          HullPart *part,
          guint     number)
{
	const guint   into = part->pressure >= 0.0 ? part->to : part->from;
	const guint   out_of = part->pressure >= 0.0 ? part->from : part->to;
	HullRoom     *room = into > 0 ? g_ptr_array_index (self->rooms, into - 1u) : NULL;
	gfloat        at[3];
	gdouble       wet = 0.0;
	gfloat        world[3];
	gboolean      folds;
	LrgHullEvent *e;

	_lrg_hull_point_on (part, 0.5, is_shell (part) ? lrg_dsp_rng_unit (&part->luck) : 0.5, at);
	_lrg_hull_to_world (self, at, world);
	(void) _lrg_hull_side_pressure (self, (gint) out_of - 1, world[1], 0.1, &wet);
	part->broken = TRUE;
	part->health = 0.0;
	part->patch = 0.0;
	part->repair = 0.0;
	part->n_holes = 1;
	memcpy (part->holes[0].at, at, sizeof at);
	/* what stretches tears along some of its edges; what is brittle is gone */
	part->holes[0].area = part->strength.opening * (part->wall.material.stretch > 0.0 && part->holds <= 0.0 ? 0.5 : 1.0);
	folds = is_shell (part) && part->pressure >= 0.0 && wet > 0.5 && room != NULL && room->shape != NULL && room->pressure < 0.9 * (room->pressure + part->pressure);
	e = _lrg_hull_tell (self, folds ? LRG_HULL_EVENT_IMPLODE : LRG_HULL_EVENT_BURST, part, number, into, at, strain_energy (part, part->pressure));
	if (room != NULL && e != NULL)
	{
		e->volume = folds ? MIN (hollow_of (part), room->space) : room->space;
		e->gas = room->pressure;
	}
	if (folds)
	{
		LrgHullWall like = part->wall;

		like.out_of_round = part->oval;
		part->folding = TRUE;
		part->fold.x = _lrg_hull_fold_begin (&part->wall, part->oval);
		part->fold.v = 0.0;
		if (e != NULL)
			e->duration = lrg_hull_wall_get_collapse_time (&like, room->pressure + part->pressure, room->pressure, self->density, NULL, NULL);
	}
}

/* ==========================================================================
 * A shell that falls in
 * ========================================================================== */

/* Water takes the place of @volume of a room's air, which is pressed together and
 * loses no heat meanwhile. */
static void
press_room (LrgHull  *self,
            HullRoom *room,
            gdouble   volume)
{
	const gdouble left = MAX (room->space - volume, 0.004 * room->volume);
	const gdouble in = MAX (room->space - left, 0.0);
	gdouble       hotter;

	if (!(in > 0.0))
		return;
	if (room->energy > 0.0 && room->cv > 1e-12)
	{
		hotter = room->energy * (pow (room->space / left, MIN (room->r / room->cv, 0.7)) - 1.0);
		room->energy += hotter;
		self->given -= hotter;
	}
	room->water += in * self->density;
	self->sea_water += in * self->density;
	_lrg_hull_room_settle (self, room, TRUE);
}

/* The domes at the ends of a tube that gives way are pushed in by the sea. */
static void
drive_ends (LrgHull  *self,
            HullPart *tube,
            gdouble   dt)
{
	guint i;
	guint k;

	for (i = 0; i < self->parts->len; i++)
	{
		HullPart     *end = g_ptr_array_index (self->parts, i);
		const gdouble r = end->wall.radius;
		const gdouble most = 0.40 * tube->wall.width;
		gdouble       way[3];
		gdouble       length = 0.0;
		gdouble       mass;
		gdouble       push;

		if (end->wall.shape != LRG_HULL_SPHERE || end->from != LRG_HULL_SEA || end->to != tube->to || end->driven >= most)
			continue;
		for (k = 0; k < 3; k++)
		{
			way[k] = tube->matrix[12 + k] - end->matrix[12 + k];
			length += way[k] * way[k];
		}
		length = sqrt (length);
		if (!(length > 1e-3))
			continue;
		mass = 2.0 * G_PI * r * r * end->wall.thickness * end->wall.material.density + 2.0 / 3.0 * G_PI * r * r * r * self->density;
		push = tube->folding ? MAX (tube->pressure, 0.0) * G_PI * r * r * _lrg_hull_fold_share (tube->strength.lobes, tube->fold.x) : 0.0;
		end->drive += push / mass * dt;
		if (!tube->folding)
			end->drive *= exp (-dt / 0.02);
		end->driven = MIN (end->driven + end->drive * dt, most);
		for (k = 0; k < 3; k++)
			end->drive_way[k] = (gfloat) (way[k] / length);
		if (end->driven > 0.02 * most && !end->broken && end->n_holes == 0)
		{
			/* torn off the tube, whole as it is */
			end->n_holes = 1;
			_lrg_hull_point_on (end, 0.5, 0.25, end->holes[0].at);
			end->holes[0].area = 0.5 * G_PI * r * r;
		}
	}
}

static void
fall_in (LrgHull  *self,
         HullPart *part,
         gdouble   dt)
{
	HullRoom     *room = part->to > 0 ? g_ptr_array_index (self->rooms, part->to - 1u) : NULL;
	const gdouble volume = hollow_of (part);
	const gdouble was = _lrg_hull_fold_share (part->strength.lobes, part->fold.x);
	gfloat        middle[3];
	gdouble       outside;

	if (!part->folding)
	{
		/* the sea presses it flat while the last air leaves */
		if (part->fold.x > 0.0 && part->fold.x < 0.95)
			part->fold.x += (0.95 - part->fold.x) * (1.0 - exp (-dt / 0.2));
		if (part->wall.shape == LRG_HULL_CYLINDER && part->fold.x > 0.0)
			drive_ends (self, part, dt);
		return;
	}
	if (room == NULL)
	{
		part->folding = FALSE;
		return;
	}
	_lrg_hull_to_world (self, part->matrix + 12, middle);
	outside = _lrg_hull_side_pressure (self, (gint) part->from - 1, middle[1], 0.1, NULL);
	if (_lrg_hull_fold_step (&part->wall, part->strength.lobes, volume, outside, MIN (room->pressure, 0.999 * outside), self->density, dt, &part->fold, NULL))
		part->folding = FALSE;
	press_room (self, room, volume * (_lrg_hull_fold_share (part->strength.lobes, part->fold.x) - was));
	if (!part->folding && !room->flooded && room->space < 0.03 * room->volume)
	{
		room->flooded = TRUE;
		(void) _lrg_hull_tell (self, LRG_HULL_EVENT_FLOODED, NULL, 0, part->to, room->local + 12, 0.0);
	}
	if (part->wall.shape == LRG_HULL_CYLINDER)
		drive_ends (self, part, dt);
}

/* ==========================================================================
 * Cracks and layers
 * ========================================================================== */

static gdouble
longest_crack (const HullPart  *part,
               const HullCrack *crack)
{
	gdouble along;
	gdouble across;

	crack_scale (part, crack, &along, &across);
	/* A ring that begins to fold in four is pulled in every other eighth of it only,
	 * and pressed between: there a crack stops */
	switch (part->wall.shape)
	{
	case LRG_HULL_CYLINDER:
	case LRG_HULL_SPHERE:   return 0.125 * along;
	case LRG_HULL_DISC:     return 0.45 * along;
	default:                return 0.9 * along;
	}
}

static void
crack_on (LrgHull  *self,
          HullPart *part,
          guint     number,
          gdouble   dt)
{
	const guint into = part->pressure >= 0.0 ? part->to : part->from;
	gboolean    breaks = FALSE;
	guint       i;
	guint       k;

	for (i = 0; i < HULL_CRACKS && !breaks; i++)
	{
		HullCrack *crack = &part->cracks[i];
		gboolean   leaked;
		gboolean   runs;
		gdouble    was;
		gdouble    now;
		gdouble    limit;
		gfloat     at[3];

		if (_lrg_hull_crack_length (crack) <= 0.0)
		{
			/* glued layers that are pressed together split, and do not tear */
			if (part->load < crack->from || !(part->tension > 0.0))
				continue;
			crack->reach[0] = crack->reach[1] = 0.5 * crack->start;
			_lrg_hull_crack_at (part, crack, 0.0, at);
			crack->told = _lrg_hull_crack_leaks (part, crack);
			(void) _lrg_hull_tell (self, crack->told ? LRG_HULL_EVENT_LEAK : LRG_HULL_EVENT_CRACK, part, number, into, at,
			                       1e-3 * strain_energy (part, part->pressure) * crack->start);
		}
		leaked = _lrg_hull_crack_leaks (part, crack);
		was = _lrg_hull_crack_length (crack);
		/* the longer it is, the less pulls at it: the skin has moved */
		limit = longest_crack (part, crack);
		now = self->creep > 0.0 ? lrg_hull_material_grow_crack (&part->wall.material, part->tension * sqrt (MAX (1.0 - pow (was / limit, 2.0), 0.0)), was,
		                                                       dt * self->creep, limit, &runs)
		                        : was;
		if (!(self->creep > 0.0))
			runs = FALSE;
		/* one tip is a little faster than the other */
		{
			const gdouble more = MAX (now - was, 0.0);
			const gdouble share = 0.5 + 0.2 * sin (5.0 * crack->way + 8.0 * was);

			crack->reach[0] += share * more;
			crack->reach[1] += (1.0 - share) * more;
		}
		crack->widest = MAX (crack->widest, lrg_hull_material_get_crack_gap (&part->wall.material, part->tension, now));
		_lrg_hull_crack_at (part, crack, 0.5 * (crack->reach[1] - crack->reach[0]), at);
		if (!leaked && _lrg_hull_crack_leaks (part, crack) && !crack->told)
		{
			crack->told = TRUE;
			(void) _lrg_hull_tell (self, LRG_HULL_EVENT_LEAK, part, number, into, at, 0.0);
		}
		if (runs && !crack->ran)
		{
			/* 2 K^2 / E for each m2 of it is let go (Irwin) */
			const gdouble k2 = part->tension * part->tension * 0.5 * G_PI * now;

			crack->ran = TRUE;
			(void) _lrg_hull_tell (self, LRG_HULL_EVENT_CRACK, part, number, into, at,
			                       k2 / part->wall.material.modulus * part->wall.thickness * MAX (now - was, 0.01));
			/* what breaks does not stop */
			breaks = part->wall.material.stretch <= 0.0;
		}
		/* tips on the same weld that are nearer than twice its thickness: one */
		for (k = 0; k < i; k++)
		{
			HullCrack *first = &part->cracks[k];
			gdouble    along;
			gdouble    across;
			gdouble    apart;

			if (first->round != crack->round || fabs (first->round ? first->u - crack->u : first->v - crack->v) > 1e-3
			    || _lrg_hull_crack_length (first) <= 0.0 || _lrg_hull_crack_length (crack) <= 0.0 || crack->from > 1.5)
				continue;
			crack_scale (part, crack, &along, &across);
			apart = first->round ? crack->v - first->v : crack->u - first->u;
			if (part->wall.shape != LRG_HULL_PLATE)
				apart -= floor (apart + 0.5);
			apart *= along;
			if (fabs (apart) - first->reach[apart > 0.0 ? 1 : 0] - crack->reach[apart > 0.0 ? 0 : 1] > 2.0 * part->wall.thickness)
				continue;
			first->reach[1] = MAX (first->reach[1], apart + crack->reach[1]);
			first->reach[0] = MAX (first->reach[0], crack->reach[0] - apart);
			first->widest = MAX (first->widest, crack->widest);
			first->ran = FALSE;
			crack->reach[0] = crack->reach[1] = crack->widest = 0.0;
			crack->from = 2.0;
			(void) _lrg_hull_tell (self, LRG_HULL_EVENT_CRACK, part, number, into, at, 1e-3 * strain_energy (part, part->pressure));
			break;
		}
	}
	if (breaks)
		part->health = 0.0;
}

/* Glued layers come apart, one joint after the other: at a load of its own a joint
 * goes over some of the wall at once, which is heard as a bang, and peels on from
 * there.  Where and how fast are estimates; what is left of the strength is not. */
static void
split_on (LrgHull  *self,
          HullPart *part,
          guint     number,
          gdouble   dt)
{
	const guint joints = MIN (part->wall.material.layers, 32u) - 1u;
	guint       done = 0;
	guint       i;

	for (i = 0; i < joints; i++)
		done += (part->splits >> i) & 1u;
	if (done < joints && part->load > part->split_from)
	{
		guint  which = (guint) (lrg_dsp_rng_unit (&part->luck) * joints);
		gfloat at[3];

		while ((part->splits >> which) & 1u)
			which = (which + 1u) % joints;
		part->splits |= 1u << which;
		part->split_share = MIN (part->split_share + 0.15 + 0.15 * lrg_dsp_rng_unit (&part->luck), 1.0);
		part->split_from = part->load + 0.06 + 0.25 * (1.0 - MIN (part->load, 1.0)) * lrg_dsp_rng_unit (&part->luck);
		_lrg_hull_point_on (part, 0.2 + 0.6 * lrg_dsp_rng_unit (&part->luck), lrg_dsp_rng_unit (&part->luck), at);
		(void) _lrg_hull_tell (self, LRG_HULL_EVENT_DELAMINATE, part, number, part->to, at, 3e-3 * strain_energy (part, part->pressure));
	}
	if (part->splits != 0)
		part->split_share = MIN (part->split_share + self->creep * dt * 0.05 * pow (MIN (part->load, 1.0), 8.0), 1.0);
}

/* Dives add up: Miner's sum over the largest swing of the pressure since it was
 * last let go. */
static void
tire (LrgHull  *self,
      HullPart *part)
{
	const gdouble p = part->pressure;

	part->swing[0] = MIN (part->swing[0], p);
	part->swing[1] = MAX (part->swing[1], p);
	if (part->swing[1] - part->swing[0] > 1e4 && fabs (p) < 0.2 * MAX (part->swing[1], -part->swing[0]))
	{
		part->tired += self->fatigue_rate / lrg_hull_wall_get_cycles (&part->wall, part->swing[1] - part->swing[0]);
		/* glued joints: the fatigue of the resin, an estimate.  Titan's hull went to
		 * 3840 m thirteen times before one of them opened (NTSB MIR-25-36) */
		if (part->wall.material.layers > 1u)
		{
			const gdouble deep = MIN ((part->swing[1] - part->swing[0]) / part->strength.collapse, 1.0);

			part->split_from = MAX (part->split_from - 0.02 * self->fatigue_rate * pow (deep / 0.45, 4.0), 0.2);
			if (part->splits != 0)
				part->split_share = MIN (part->split_share + 0.08 * self->fatigue_rate * pow (deep / 0.45, 4.0), 1.0);
		}
		part->swing[0] = part->swing[1] = p;
		if (part->tired >= 1.0)
		{
			HullCrack *crack = &part->cracks[0];

			/* the weld has cracked through */
			part->health = MIN (part->health, 0.7);
			if (_lrg_hull_crack_length (crack) <= 0.0)
				crack->reach[0] = crack->reach[1] = MAX (0.5 * crack->start, part->wall.thickness);
			crack->widest = MAX (crack->widest, 4e-4);
			crack->told = TRUE;
			part->tired = 0.0;
		}
	}
}

/* ==========================================================================
 * A step of all of them
 * ========================================================================== */

/* How far it has gone in for good. */
static void
stay_bent (HullPart *part,
           gdouble   p)
{
	const LrgHullWall *w = &part->wall;

	if (is_shell (part))
	{
		/* the skin between the frames begins to yield long before all of it folds.
		 * One thickness at the end is an estimate from pictures of old boats */
		if (w->material.stretch > 0.0 && part->load > 0.65)
			part->dent = MAX (part->dent, w->thickness * pow ((MIN (part->load, 1.0) - 0.65) / 0.35, 2.0));
	}
	else if (w->material.stretch > 0.0 && part->holds <= 0.0 && fabs (p) > part->strength.yield * part->health)
	{
		gdouble a;
		gdouble b;
		gdouble over;

		/* what is more than elastic, up to where it tears */
		_lrg_hull_wall_get_bay (w, &a, &b);
		over = (fabs (p) / MAX (part->health, 1e-3) - part->strength.yield) / MAX (part->strength.collapse - part->strength.yield, 1.0);
		part->dent = MAX (part->dent, MIN (over, 1.0) * b * sqrt (0.375 * w->material.stretch));
	}
	else if (w->material.stretch > 0.0 && part->load > 0.8)
		part->dent = MAX (part->dent, 0.5 * w->thickness * (MIN (part->load, 1.0) - 0.8) / 0.2);
}

static void
bear (LrgHull  *self,
      HullPart *part,
      guint     number,
      gdouble   dt)
{
	const gdouble before = part->load;
	gfloat        middle[3];
	gdouble       p;

	_lrg_hull_to_world (self, part->matrix + 12, middle);
	part->pressure = _lrg_hull_side_pressure (self, (gint) part->from - 1, middle[1], 0.1, NULL)
	                 - _lrg_hull_side_pressure (self, (gint) part->to - 1, middle[1], 0.1, NULL);
	/* one that holds nothing any more is gone, whatever is on it */
	if (!part->broken && part->health <= 0.0 && !self->told)
	{
		give_way (self, part, number);
		return;
	}
	if (part->broken || part->open > 0.0)
	{
		part->load = part->tension = part->squeezed = 0.0;
		part->hit = 0.0;
		return;
	}
	p = part->pressure + (part->pressure >= 0.0 || part->from == LRG_HULL_SEA ? part->hit : -part->hit);
	part->hit = 0.0;
	part->load = fabs (p) / _lrg_hull_holds_now (part, p);
	if (is_shell (part))
	{
		const gdouble buckling = part->strength.overall > 0.0 ? MIN (part->strength.overall, part->strength.buckling) : part->strength.buckling;

		part->oval = (part->wall.out_of_round > 0.0 ? part->wall.out_of_round : 0.005 * part->wall.radius / MAX (part->wall.quality, 0.1))
		             / (1.0 - CLAMP (part->pressure / buckling, -1.0, 0.98));
		part->squeezed = part->share * lrg_hull_wall_get_squeeze (&part->wall, part->pressure, NULL, NULL);
		part->tension = part->pressure < 0.0 ? _lrg_hull_wall_tension_for (&part->wall, &part->strength, part->pressure)
		                : (part->wall.material.stretch > 0.0 ? part->wall.material.yield : 0.0) * pow (MIN (part->load, 1.0), 2.0);
	}
	else
	{
		part->tension = part->holds > 0.0 ? 0.8 * part->wall.material.yield * MIN (part->load, 1.0)
		                                  : _lrg_hull_wall_tension_for (&part->wall, &part->strength, part->pressure);
		part->squeezed = part->from == LRG_HULL_SEA || part->to == LRG_HULL_SEA
		                 ? (part->from == LRG_HULL_SEA ? 0.3 : -0.3) * lrg_hull_wall_get_deflection (&part->wall, part->pressure)
		                   * (part->wall.shape == LRG_HULL_DISC ? G_PI * part->wall.radius * part->wall.radius : part->wall.width * part->wall.height)
		                 : 0.0;
	}
	/* what is torn hands its load on, a third of it to the welds */
	part->tension = MIN (part->tension / (1.0 - 0.35 * torn_share (part)), part->wall.material.ultimate);
	if (part->patch > 0.0 && fabs (p) > part->patch)
	{
		gfloat at[3];

		part->patch = 0.0;
		_lrg_hull_crack_at (part, &part->cracks[0], 0.0, at);
		(void) _lrg_hull_tell (self, LRG_HULL_EVENT_LEAK, part, number, part->pressure >= 0.0 ? part->to : part->from,
		                       part->n_holes > 0 ? part->holes[0].at : at, 0.0);
	}
	if (self->fatigue)
		tire (self, part);
	stay_bent (part, p);
	speak (self, part, number, before, dt);
	/* the host says what opens, and when it is over */
	if (self->told)
		return;
	if (part->load >= 1.0)
	{
		give_way (self, part, number);
		return;
	}
	crack_on (self, part, number, dt);
	if (part->wall.material.layers > 1u && is_shell (part))
		split_on (self, part, number, dt);
	if (part->load > 0.8 && self->creep > 0.0)
		part->health = MAX (part->health - self->creep * 0.003 * dt * pow ((MIN (part->load, 1.0) - 0.8) / 0.2, 2.0), 0.0);
}

/* Doors do not turn in a frame that has moved more than they have room. */
static void
jam_doors (LrgHull *self)
{
	gdouble *moved = g_newa0 (gdouble, HULL_ROOMS + 1u);
	guint    i;

	for (i = 0; i < self->parts->len; i++)
	{
		const HullPart *p = g_ptr_array_index (self->parts, i);
		gdouble         way;

		if (!is_shell (p) || p->to == 0)
			continue;
		way = p->broken ? 1.0 : p->dent + p->oval - (p->wall.out_of_round > 0.0 ? p->wall.out_of_round : 0.005 * p->wall.radius / MAX (p->wall.quality, 0.1))
		                        + fabs (lrg_hull_wall_get_deflection (&p->wall, p->pressure));
		moved[p->to] = MAX (moved[p->to], way);
	}
	for (i = 0; i < self->parts->len; i++)
	{
		HullPart *p = g_ptr_array_index (self->parts, i);
		gdouble   way;

		if (is_shell (p) || p->from == p->to || p->wall.clamped)
			continue;
		way = MAX (moved[p->from], moved[p->to]) + p->dent;
		if (!p->jammed && way > self->clearance && !p->broken)
		{
			p->jammed = TRUE;
			(void) _lrg_hull_tell (self, LRG_HULL_EVENT_JAM, p, i + 1u, p->to, p->matrix + 12, 0.0);
		}
		/* dents stay, and what is elastic does not */
		else if (p->jammed && way < 0.8 * self->clearance)
			p->jammed = FALSE;
	}
}

void
_lrg_hull_bear (LrgHull *self,
                gdouble  dt)
{
	gdouble most = 0.0;
	guint   first = self->events->len;
	guint   i;

	for (i = 0; i < self->parts->len; i++)
	{
		HullPart *part = g_ptr_array_index (self->parts, i);

		bear (self, part, i + 1u, dt);
		if (part->broken || part->fold.x > 0.0)
			fall_in (self, part, dt);
		most = MAX (most, part->load);
	}
	jam_doors (self);
	/* what somebody in it had to notice, from the first sign on */
	if (self->warned > 0.0)
		self->warned += dt;
	for (i = first; i < self->events->len && self->warned <= 0.0; i++)
		if (g_array_index (self->events, LrgHullEvent, i).kind != LRG_HULL_EVENT_FLOODED)
			self->warned = dt;
	self->calm = most < 0.3 ? self->calm + dt : 0.0;
	if (self->calm > 60.0)
		self->warned = 0.0;
}
