/* lrg-hull.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHull: its rooms and walls, what the walls bear and how they give way.
 * What flows is in lrg-hull-flow.c.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-gas-private.h"
#include "../audio/lrg-audio-dsp-private.h"
#include "../core/lrg-math3d.h"
#include "../liquid/lrg-buoyancy.h"
#include "lrg-hull-private.h"

#define VISCOSITY   1.4e-3       /* Pa s, sea water of 10 degrees */
#define FIRST_GAP   5e-6         /* m, of a seam that begins to weep */
#define MOST_EVENTS 64u          /* in a step */

G_DEFINE_FINAL_TYPE (LrgHull, lrg_hull, G_TYPE_OBJECT)

G_DEFINE_BOXED_TYPE (LrgHullEvent, lrg_hull_event, lrg_hull_event_copy, lrg_hull_event_free)
G_DEFINE_BOXED_TYPE (LrgHullRoomState, lrg_hull_room_state, lrg_hull_room_state_copy, lrg_hull_room_state_free)
G_DEFINE_BOXED_TYPE (LrgHullPartState, lrg_hull_part_state, lrg_hull_part_state_copy, lrg_hull_part_state_free)
G_DEFINE_BOXED_TYPE (LrgHullJet, lrg_hull_jet, lrg_hull_jet_copy, lrg_hull_jet_free)

enum
{
	PROP_0,
	PROP_GRAVITY,
	PROP_DISCHARGE,
	PROP_WALL_HEAT,
	PROP_CREEP,
	PROP_NOISE,
	PROP_FATIGUE,
	PROP_FATIGUE_RATE,
	PROP_SEED,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];
static guint       signal_event;

GType
lrg_hull_event_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_HULL_EVENT_CREAK, "LRG_HULL_EVENT_CREAK", "creak" },
			{ LRG_HULL_EVENT_POP, "LRG_HULL_EVENT_POP", "pop" },
			{ LRG_HULL_EVENT_GROAN, "LRG_HULL_EVENT_GROAN", "groan" },
			{ LRG_HULL_EVENT_LEAK, "LRG_HULL_EVENT_LEAK", "leak" },
			{ LRG_HULL_EVENT_BURST, "LRG_HULL_EVENT_BURST", "burst" },
			{ LRG_HULL_EVENT_IMPLODE, "LRG_HULL_EVENT_IMPLODE", "implode" },
			{ LRG_HULL_EVENT_FLOODED, "LRG_HULL_EVENT_FLOODED", "flooded" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgHullEventKind", values));
	}
	return type;
}

LrgHullEvent *
lrg_hull_event_copy (const LrgHullEvent *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_hull_event_free (LrgHullEvent *self)
{
	g_free (self);
}

LrgHullRoomState *
lrg_hull_room_state_copy (const LrgHullRoomState *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_hull_room_state_free (LrgHullRoomState *self)
{
	g_free (self);
}

LrgHullPartState *
lrg_hull_part_state_copy (const LrgHullPartState *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_hull_part_state_free (LrgHullPartState *self)
{
	g_free (self);
}

LrgHullJet *
lrg_hull_jet_copy (const LrgHullJet *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_hull_jet_free (LrgHullJet *self)
{
	g_free (self);
}

/* ==========================================================================
 * What it is made of
 * ========================================================================== */

static void
room_free (gpointer data)
{
	HullRoom *room = data;

	g_free (room->name);
	g_clear_object (&room->shape);
	g_free (room);
}

static void
part_free (gpointer data)
{
	g_free (((HullPart *) data)->name);
	g_free (data);
}

static void
opening_free (gpointer data)
{
	g_free (((HullOpening *) data)->name);
	g_free (data);
}

static void
pump_free (gpointer data)
{
	g_free (((HullPump *) data)->name);
	g_free (data);
}

static HullRoom *
room_at (LrgHull *self,
         guint    room)
{
	return room >= 1 && room <= self->rooms->len ? g_ptr_array_index (self->rooms, room - 1u) : NULL;
}

static HullPart *
part_at (LrgHull *self,
         guint    part)
{
	return part >= 1 && part <= self->parts->len ? g_ptr_array_index (self->parts, part - 1u) : NULL;
}

static gboolean
is_place (const gfloat *numbers,
          guint         n)
{
	guint i;

	for (i = 0; i < n; i++)
		if (!(fabsf (numbers[i]) < 1e7f))
			return FALSE;
	return TRUE;
}

/* Air that can be in a room; ordinary air for what cannot. */
static void
take_air (LrgHull            *self,
          HullRoom           *room,
          const LrgAirSample *air)
{
	LrgAirSample plain;
	gdouble      sum = 0.0;
	gboolean     right = air != NULL && air->temperature > 1.0f && air->temperature < 5000.0f;
	guint        i;

	for (i = 0; right && i < LRG_AIR_N_SPECIES; i++)
	{
		right = air->content[i] >= 0.0f && air->content[i] <= 2000.0f;
		sum += air->content[i];
	}
	if (!right || !(sum >= 0.0))
	{
		if (air != NULL)
			g_warning ("LrgHull: that is no air; %s gets ordinary air", room->name != NULL ? room->name : "a room");
		lrg_air_sample_init_standard (&plain, HULL_AIR, 293.15, 0.5);
		air = &plain;
	}
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		room->mass[i] = (gdouble) air->content[i] * MAX (room->space, 0.0);
	_lrg_hull_room_settle (self, room, FALSE);
	room->energy = room->cv * air->temperature;
	_lrg_hull_room_settle (self, room, TRUE);
	room->rising = 0.0;
}

/* Where it is in the world now. */
static void
place_room (LrgHull  *self,
            HullRoom *room)
{
	lrg_math3d_multiply (self->pose, room->local, room->world);
	if (room->shape != NULL)
	{
		const gdouble was = room->bottom;
		gfloat        lo[3];
		gfloat        hi[3];

		lrg_physics_shape_get_world_bounds (room->shape, room->world, lo, hi);
		room->bottom = lo[1];
		room->top = MAX (hi[1], lo[1] + 1e-4f);
		room->level += room->bottom - was;
	}
	else
		room->bottom = room->top = room->level = room->world[13];
}

LrgHull *
lrg_hull_new (void)
{
	return g_object_new (LRG_TYPE_HULL, NULL);
}

void
lrg_hull_set_sea (LrgHull      *self,
                  LrgSeaColumn *column)
{
	LrgSeaState top;
	gdouble     change;
	guint       i;

	g_return_if_fail (LRG_IS_HULL (self) && column != NULL);
	if (column != self->sea)
	{
		lrg_sea_column_ref (column);
		lrg_sea_column_unref (self->sea);
		self->sea = column;
	}
	/* the water that is in it already stays as many cubic metres */
	lrg_sea_column_sample (column, 0.0, &top);
	change = top.density / self->density;
	self->density = top.density;
	for (i = 0; i < self->rooms->len; i++)
	{
		HullRoom *room = g_ptr_array_index (self->rooms, i);

		self->sea_water += room->water * (change - 1.0);
		room->water *= change;
		_lrg_hull_room_settle (self, room, FALSE);
	}
}

LrgSeaColumn *
lrg_hull_get_sea (LrgHull *self)
{
	g_return_val_if_fail (LRG_IS_HULL (self), NULL);
	return self->sea;
}

void
lrg_hull_set_pose (LrgHull      *self,
                   const gfloat *matrix,
                   gdouble       surface)
{
	guint i;

	g_return_if_fail (LRG_IS_HULL (self));
	if ((matrix != NULL && !is_place (matrix, 16)) || !(fabs (surface) < 1e7))
		return;
	if (matrix != NULL)
		memcpy (self->pose, matrix, sizeof self->pose);
	else
		lrg_math3d_identity (self->pose);
	self->surface = surface;
	for (i = 0; i < self->rooms->len; i++)
		place_room (self, g_ptr_array_index (self->rooms, i));
}

void
_lrg_hull_to_world (LrgHull      *self,
                    const gfloat *point,
                    gfloat       *out)
{
	lrg_math3d_transform_point (self->pose, point, out);
}

void
_lrg_hull_to_local (LrgHull      *self,
                    const gfloat *point,
                    gfloat       *out)
{
	const gfloat *m = self->pose;
	gfloat        d[3];
	guint         k;

	for (k = 0; k < 3; k++)
		d[k] = point[k] - m[12 + k];
	for (k = 0; k < 3; k++)
		out[k] = m[4 * k] * d[0] + m[4 * k + 1] * d[1] + m[4 * k + 2] * d[2];
}

guint
lrg_hull_add_room (LrgHull            *self,
                   const gchar        *name,
                   LrgPhysicsShape    *shape,
                   const gfloat       *matrix,
                   const LrgAirSample *air,
                   gdouble             water)
{
	LrgLiquidSubmerged all;
	HullRoom          *room;

	g_return_val_if_fail (LRG_IS_HULL (self) && LRG_IS_PHYSICS_SHAPE (shape), 0);
	if (self->rooms->len >= HULL_ROOMS || (matrix != NULL && !is_place (matrix, 16)))
		return 0;
	if (!lrg_liquid_submerge_shape (shape, NULL, 1e6f, &all) || !(all.total_volume > 1e-6f) || !(all.total_volume < 1e9f))
		return 0;
	room = g_new0 (HullRoom, 1);
	room->name = g_strdup (name);
	room->shape = g_object_ref (shape);
	if (matrix != NULL)
		memcpy (room->local, matrix, sizeof room->local);
	else
		lrg_math3d_identity (room->local);
	room->volume = all.total_volume;
	room->water = room->volume * (water > 0.0 ? MIN (water, 1.0) : 0.0) * self->density;
	room->space = MAX (room->volume - room->water / self->density, 0.0);
	place_room (self, room);
	take_air (self, room, air);
	room->flooded = room->space < 0.03 * room->volume;
	g_ptr_array_add (self->rooms, room);
	return self->rooms->len;
}

guint
lrg_hull_add_bottle (LrgHull            *self,
                     const gchar        *name,
                     const gfloat       *position,
                     gdouble             volume,
                     const LrgAirSample *air)
{
	HullRoom *room;

	g_return_val_if_fail (LRG_IS_HULL (self) && position != NULL, 0);
	if (self->rooms->len >= HULL_ROOMS || !is_place (position, 3) || !(volume > 1e-6 && volume < 1e9))
		return 0;
	room = g_new0 (HullRoom, 1);
	room->name = g_strdup (name);
	lrg_math3d_identity (room->local);
	memcpy (room->local + 12, position, 3 * sizeof (gfloat));
	room->volume = room->space = volume;
	place_room (self, room);
	take_air (self, room, air);
	g_ptr_array_add (self->rooms, room);
	return self->rooms->len;
}

/* A point of a wall: @u along and @v across, 0 to 1. */
static void
point_on (const HullPart *part,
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
static void
way_in (const HullPart *part,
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

static void
turn (LrgHull      *self,
      const gfloat *way,
      gfloat       *out)
{
	const gfloat *m = self->pose;
	guint         k;

	for (k = 0; k < 3; k++)
		out[k] = m[k] * way[0] + m[4 + k] * way[1] + m[8 + k] * way[2];
}

/* The seams of a wall: where they are and when they open is its own. */
static void
make_seams (HullPart *part)
{
	guint i;

	for (i = 0; i < HULL_SEAMS; i++)
	{
		HullSeam     *seam = &part->seams[i];
		const gdouble along = lrg_dsp_rng_unit (&part->luck);
		const gdouble side = lrg_dsp_rng_unit (&part->luck);
		gdouble       u = 0.05 + 0.9 * along;
		gdouble       v = side < 0.5 ? 0.02 : 0.98;

		if (part->wall.shape == LRG_HULL_DISC)
		{
			u = 0.95;
			v = along;
		}
		else if (part->wall.shape != LRG_HULL_PLATE)
			v = side;
		else if (lrg_dsp_rng_unit (&part->luck) < 0.5)
		{
			const gdouble t = u;

			u = v;
			v = t;
		}
		point_on (part, u, v, seam->at);
		seam->from = 0.70 + 0.25 * lrg_dsp_rng_unit (&part->luck);
		seam->length = 0.03 + 0.12 * lrg_dsp_rng_unit (&part->luck);
		seam->gap = 0.0;
	}
}

guint
lrg_hull_add_part (LrgHull           *self,
                   const gchar       *name,
                   const LrgHullWall *wall,
                   const gfloat      *matrix,
                   guint              from,
                   guint              to,
                   gdouble            holds)
{
	HullPart       *part;
	LrgHullStrength strength;

	g_return_val_if_fail (LRG_IS_HULL (self) && wall != NULL && matrix != NULL, 0);
	if (from > self->rooms->len || to > self->rooms->len || !is_place (matrix, 16) || self->parts->len >= 65536u
	    || !lrg_hull_wall_get_strength (wall, &strength))
		return 0;
	part = g_new0 (HullPart, 1);
	part->name = g_strdup (name);
	part->wall = *wall;
	memcpy (part->matrix, matrix, sizeof part->matrix);
	part->from = from;
	part->to = to;
	part->holds = holds > 0.0 && isfinite (holds) ? holds : 0.0;
	part->strength = strength;
	part->health = 1.0;
	part->luck = lrg_dsp_rng_seed ((guint64) self->seed * 65537u + self->parts->len + 1u);
	part->swing[0] = part->swing[1] = 0.0;
	make_seams (part);
	g_ptr_array_add (self->parts, part);
	return self->parts->len;
}

guint
lrg_hull_add_opening (LrgHull      *self,
                      const gchar  *name,
                      guint         a,
                      guint         b,
                      const gfloat *position,
                      gdouble       area,
                      gdouble       height)
{
	HullOpening *o;

	g_return_val_if_fail (LRG_IS_HULL (self) && position != NULL, 0);
	if (a > self->rooms->len || b > self->rooms->len || a == b || !is_place (position, 3) || !(area > 0.0 && area < 1e6)
	    || self->openings->len >= 65536u)
		return 0;
	o = g_new0 (HullOpening, 1);
	o->name = g_strdup (name);
	o->a = a;
	o->b = b;
	memcpy (o->at, position, sizeof o->at);
	o->area = area;
	o->height = height > 0.0 ? MIN (height, 1e4) : 0.0;
	g_ptr_array_add (self->openings, o);
	return self->openings->len;
}

guint
lrg_hull_add_pump (LrgHull      *self,
                   const gchar  *name,
                   guint         from,
                   guint         to,
                   const gfloat *position,
                   gdouble       rate,
                   gdouble       pressure,
                   gboolean      gas)
{
	HullPump *p;

	g_return_val_if_fail (LRG_IS_HULL (self) && position != NULL, 0);
	if (from > self->rooms->len || to > self->rooms->len || from == to || !is_place (position, 3) || !(rate > 0.0 && rate < 1e6)
	    || !(pressure > 0.0 && pressure < 1e12) || self->pumps->len >= 65536u)
		return 0;
	p = g_new0 (HullPump, 1);
	p->name = g_strdup (name);
	p->from = from;
	p->to = to;
	memcpy (p->at, position, sizeof p->at);
	p->most = rate;
	p->pressure = pressure;
	p->gas = gas;
	g_ptr_array_add (self->pumps, p);
	return self->pumps->len;
}

void
lrg_hull_set_opening (LrgHull *self,
                      guint    opening,
                      gdouble  open)
{
	g_return_if_fail (LRG_IS_HULL (self));
	if (opening >= 1 && opening <= self->openings->len && !isnan (open))
		((HullOpening *) g_ptr_array_index (self->openings, opening - 1u))->open = CLAMP (open, 0.0, 1.0);
}

gdouble
lrg_hull_get_opening (LrgHull *self,
                      guint    opening,
                      gdouble *out_water,
                      gdouble *out_gas)
{
	const HullOpening *o;

	g_return_val_if_fail (LRG_IS_HULL (self), 0.0);
	o = opening >= 1 && opening <= self->openings->len ? g_ptr_array_index (self->openings, opening - 1u) : NULL;
	if (out_water != NULL)
		*out_water = o != NULL ? o->water : 0.0;
	if (out_gas != NULL)
		*out_gas = o != NULL ? o->gas : 0.0;
	return o != NULL ? o->open : 0.0;
}

void
lrg_hull_set_pump (LrgHull *self,
                   guint    pump,
                   gdouble  speed)
{
	g_return_if_fail (LRG_IS_HULL (self));
	if (pump >= 1 && pump <= self->pumps->len && !isnan (speed))
		((HullPump *) g_ptr_array_index (self->pumps, pump - 1u))->speed = CLAMP (speed, 0.0, 1.0);
}

gdouble
lrg_hull_get_pump (LrgHull *self,
                   guint    pump,
                   gdouble *out_rate,
                   gdouble *out_power)
{
	const HullPump *p;

	g_return_val_if_fail (LRG_IS_HULL (self), 0.0);
	p = pump >= 1 && pump <= self->pumps->len ? g_ptr_array_index (self->pumps, pump - 1u) : NULL;
	if (out_rate != NULL)
		*out_rate = p != NULL ? p->rate : 0.0;
	if (out_power != NULL)
		*out_power = p != NULL ? p->power : 0.0;
	return p != NULL ? p->speed : 0.0;
}

void
lrg_hull_set_door (LrgHull *self,
                   guint    part,
                   gdouble  open)
{
	HullPart *p;

	g_return_if_fail (LRG_IS_HULL (self));
	p = part_at (self, part);
	if (p != NULL && !isnan (open))
		p->open = CLAMP (open, 0.0, 1.0);
}

/* ==========================================================================
 * Harm and repair
 * ========================================================================== */

void
lrg_hull_pierce (LrgHull      *self,
                 guint         part,
                 const gfloat *position,
                 gdouble       area)
{
	HullPart *p;
	HullHole *hole;

	g_return_if_fail (LRG_IS_HULL (self));
	p = part_at (self, part);
	if (p == NULL || !(area > 0.0) || (position != NULL && !is_place (position, 3)))
		return;
	area = MIN (area, p->strength.opening);
	if (p->n_holes == HULL_HOLES)
	{
		hole = &p->holes[HULL_HOLES - 1u];
		hole->area = MIN (hole->area + area, p->strength.opening);
		return;
	}
	hole = &p->holes[p->n_holes++];
	hole->area = area;
	if (position != NULL)
		memcpy (hole->at, position, sizeof hole->at);
	else
		point_on (p, 0.5, 0.5, hole->at);
}

void
lrg_hull_damage (LrgHull *self,
                 guint    part,
                 gdouble  amount)
{
	HullPart *p;

	g_return_if_fail (LRG_IS_HULL (self));
	p = part_at (self, part);
	if (p != NULL && amount > 0.0)
		p->health = MAX (p->health - MIN (amount, 1.0), 0.0);
}

void
lrg_hull_hit (LrgHull *self,
              guint    part,
              gdouble  peak,
              gdouble  impulse)
{
	HullPart *p;
	gdouble   note;

	g_return_if_fail (LRG_IS_HULL (self));
	p = part_at (self, part);
	if (p == NULL || !(peak > 0.0) || !(impulse > 0.0) || !isfinite (peak) || !isfinite (impulse))
		return;
	note = 2.0 * G_PI * lrg_hull_wall_get_frequency (&p->wall, 1, 1, p->from == LRG_HULL_SEA || p->to == LRG_HULL_SEA ? self->density : 0.0, 0.0);
	p->hit += MIN (2.0 * peak, impulse * note);
}

gboolean
lrg_hull_patch (LrgHull *self,
                guint    part,
                gdouble  holds)
{
	HullPart *p;
	gboolean  leaks;
	guint     i;

	g_return_val_if_fail (LRG_IS_HULL (self), FALSE);
	p = part_at (self, part);
	if (p == NULL || isnan (holds))
		return FALSE;
	leaks = p->n_holes > 0;
	for (i = 0; i < HULL_SEAMS; i++)
		leaks = leaks || p->seams[i].gap > 0.0;
	if (holds > 0.0 && (p->broken || !leaks))
		return FALSE;
	p->patch = MAX (holds, 0.0);
	return leaks;
}

gdouble
lrg_hull_weld (LrgHull *self,
               guint    part,
               gdouble  amount)
{
	HullPart *p;
	guint     i;

	g_return_val_if_fail (LRG_IS_HULL (self), 0.0);
	p = part_at (self, part);
	if (p == NULL)
		return 0.0;
	if (!(amount > 0.0))
		return p->health;
	p->repair += MIN (amount, 1.0);
	if (p->broken)
	{
		if (p->repair < 1.0 - 1e-9)
			return p->health;
		p->broken = FALSE;
		p->n_holes = 0;
		p->health = 1.0;
		p->repair = 0.0;
		for (i = 0; i < HULL_SEAMS; i++)
			p->seams[i].gap = 0.0;
	}
	/* a tenth of the work for each hole or seam */
	while (p->repair >= 0.1 - 1e-9 && p->n_holes > 0)
	{
		p->n_holes--;
		p->repair -= 0.1;
	}
	for (i = 0; i < HULL_SEAMS && p->n_holes == 0; i++)
		if (p->seams[i].gap > 0.0 && p->repair >= 0.1 - 1e-9)
		{
			p->seams[i].gap = 0.0;
			p->repair -= 0.1;
		}
	for (i = 0; i < HULL_SEAMS; i++)
		if (p->seams[i].gap > 0.0)
			return p->health;
	if (p->n_holes == 0)
	{
		const gdouble back = MIN (p->repair, 1.0 - p->health);

		p->health += MAX (back, 0.0);
		p->tired = MAX (p->tired - MAX (p->repair, 0.0), 0.0);
		p->repair = 0.0;
		p->patch = 0.0;
		p->heard = 0.0;
		/* it stays bent */
	}
	return p->health;
}

/* ==========================================================================
 * What the walls bear
 * ========================================================================== */

static void
tell (LrgHull          *self,
      LrgHullEventKind  kind,
      HullPart         *part,
      guint             number,
      guint             room,
      const gfloat     *at,
      gdouble           energy)
{
	LrgHullEvent e;

	if (self->events->len >= MOST_EVENTS && kind < LRG_HULL_EVENT_LEAK)
		return;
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
	g_array_append_val (self->events, e);
}

/* What it fails at now, pressed from its first side or its second. */
static gdouble
holds_now (const HullPart *part,
           gdouble         pressure)
{
	const gdouble sound = part->holds > 0.0 ? part->holds : pressure >= 0.0 ? part->strength.collapse : part->strength.burst;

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
	case LRG_HULL_SPHERE:   area = 4.0 * G_PI * w->radius * w->radius; break;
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
	const gdouble load = MIN (part->load, 1.0);
	const gdouble change = load - before;
	const gdouble fresh = MAX (load - MAX (part->heard, 0.3), 0.0);
	const gdouble again = MAX (change - fresh, 0.0) + MAX (-change, 0.0);
	guint         round;

	if (load > 0.3 || before > 0.3)
	{
		part->due += self->noise * 120.0 * (load - 0.25) * (fresh + 0.1 * again);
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
		point_on (part, 0.1 + 0.8 * lrg_dsp_rng_unit (&part->luck), lrg_dsp_rng_unit (&part->luck), at);
		tell (self, kind, part, number, part->pressure >= 0.0 ? part->to : part->from, at,
		      strain_energy (part, part->pressure) * pow (10.0, -6.0 + 2.5 * pow (lrg_dsp_rng_unit (&part->luck), 4.0)));
	}
}

/* Its end. */
static void
give_way (LrgHull  *self,
          HullPart *part,
          guint     number)
{
	const gboolean shell = part->wall.shape == LRG_HULL_CYLINDER || part->wall.shape == LRG_HULL_SPHERE;
	const guint    into = part->pressure >= 0.0 ? part->to : part->from;
	const guint    out_of = part->pressure >= 0.0 ? part->from : part->to;
	HullRoom      *room = room_at (self, into);
	gfloat         at[3];
	gdouble        wet = 0.0;
	gfloat         world[3];

	point_on (part, 0.5, shell ? lrg_dsp_rng_unit (&part->luck) : 0.5, at);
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
	tell (self, shell && part->pressure >= 0.0 && wet > 0.5 ? LRG_HULL_EVENT_IMPLODE : LRG_HULL_EVENT_BURST, part, number, into, at,
	      strain_energy (part, part->pressure));
	if (room != NULL)
	{
		LrgHullEvent *e = &g_array_index (self->events, LrgHullEvent, self->events->len - 1u);

		e->volume = room->space;
		e->gas = room->pressure;
	}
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
		part->swing[0] = part->swing[1] = p;
		if (part->tired >= 1.0)
		{
			/* the weld has cracked through */
			part->health = MIN (part->health, 0.7);
			if (part->seams[0].gap <= 0.0)
				part->seams[0].gap = 1e-4;
			part->tired = 0.0;
		}
	}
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
	guint         i;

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
		part->load = 0.0;
		part->hit = 0.0;
		return;
	}
	p = part->pressure + (part->pressure >= 0.0 || part->from == LRG_HULL_SEA ? part->hit : -part->hit);
	part->hit = 0.0;
	part->load = fabs (p) / holds_now (part, p);
	if (part->patch > 0.0 && fabs (p) > part->patch)
	{
		part->patch = 0.0;
		tell (self, LRG_HULL_EVENT_LEAK, part, number, part->pressure >= 0.0 ? part->to : part->from,
		      part->n_holes > 0 ? part->holes[0].at : part->seams[0].at, 0.0);
	}
	if (self->fatigue)
		tire (self, part);
	/* bent for good: what is more than elastic, up to where it tears */
	if (part->wall.material.stretch > 0.0 && part->holds <= 0.0 && fabs (p) > part->strength.yield * part->health
	    && (part->wall.shape == LRG_HULL_PLATE || part->wall.shape == LRG_HULL_DISC))
	{
		gdouble a;
		gdouble b;
		gdouble over;

		_lrg_hull_wall_get_bay (&part->wall, &a, &b);
		over = (fabs (p) / part->health - part->strength.yield) / MAX (part->strength.collapse - part->strength.yield, 1.0);
		part->dent = MAX (part->dent, MIN (over, 1.0) * b * sqrt (0.375 * part->wall.material.stretch));
	}
	else if (part->load > 0.8)
		part->dent = MAX (part->dent, 0.5 * part->wall.thickness * (MIN (part->load, 1.0) - 0.8) / 0.2);

	speak (self, part, number, before, dt);
	/* the host says what opens, and when it is over */
	if (self->told)
		return;
	for (i = 0; i < HULL_SEAMS; i++)
	{
		HullSeam *seam = &part->seams[i];

		if (part->load < seam->from)
			continue;
		if (seam->gap <= 0.0)
		{
			seam->gap = FIRST_GAP;
			tell (self, LRG_HULL_EVENT_LEAK, part, number, part->pressure >= 0.0 ? part->to : part->from, seam->at, 0.0);
		}
		/* it opens with what is on it, and the water wears it out */
		seam->gap = MIN (seam->gap + self->creep * dt * (4e-6 + 6e-5 * (part->load - seam->from) / 0.3), 0.02);
	}
	if (part->load > 0.8 && self->creep > 0.0)
		part->health = MAX (part->health - self->creep * 0.003 * dt * pow ((MIN (part->load, 1.0) - 0.8) / 0.2, 2.0), 0.0);
	if (part->load >= 1.0)
		give_way (self, part, number);
}

/* ==========================================================================
 * A step
 * ========================================================================== */

static HullLink *
add_link (LrgHull      *self,
          guint         a,
          guint         b,
          const gfloat *at,
          gdouble       area,
          gdouble       height)
{
	HullLink l;
	gfloat   world[3];

	memset (&l, 0, sizeof l);
	_lrg_hull_to_world (self, at, world);
	l.a = (gint) a - 1;
	l.b = (gint) b - 1;
	l.y = world[1];
	l.area = area;
	l.extent = height * fabsf (self->pose[5]);
	memcpy (l.at, at, sizeof l.at);
	g_array_append_val (self->links, l);
	return &g_array_index (self->links, HullLink, self->links->len - 1u);
}

/* Whether b is above a, for a wall that lies flat. */
static gdouble
upward (LrgHull      *self,
        const gfloat *way)
{
	gfloat world[3];

	turn (self, way, world);
	return world[1] > 0.7f ? 1.0 : world[1] < -0.7f ? -1.0 : 0.0;
}

static void
make_links (LrgHull *self)
{
	guint i;
	guint k;

	g_array_set_size (self->links, 0);
	for (i = 0; i < self->openings->len; i++)
	{
		const HullOpening *o = g_ptr_array_index (self->openings, i);
		const HullRoom    *a = room_at (self, o->a);
		const HullRoom    *b = room_at (self, o->b);
		HullLink          *l;

		if (!(o->open > 0.0))
			continue;
		/* a bottle gives and does not take */
		if (b != NULL && b->shape == NULL)
			l = add_link (self, o->b, o->a, o->at, o->area * o->open, o->height);
		else
			l = add_link (self, o->a, o->b, o->at, o->area * o->open, o->height);
		l->opening = i + 1u;
		l->one_way = (a != NULL && a->shape == NULL) || (b != NULL && b->shape == NULL);
		if (o->height <= 0.0 && !l->one_way)
		{
			const HullRoom *there = l->b >= 0 ? g_ptr_array_index (self->rooms, l->b) : g_ptr_array_index (self->rooms, l->a);
			const gdouble   up = 0.5 * (there->top + there->bottom) > l->y ? 1.0 : -1.0;

			l->up = l->b >= 0 ? up : -up;
		}
	}
	for (i = 0; i < self->parts->len; i++)
	{
		const HullPart *p = g_ptr_array_index (self->parts, i);
		const gboolean  flat = p->wall.shape == LRG_HULL_PLATE || p->wall.shape == LRG_HULL_DISC;
		gfloat          way[3];
		gdouble         up;

		if (p->from == p->to)
			continue;
		way_in (p, p->matrix + 12, way);
		up = flat ? upward (self, way) : 0.0;
		if (p->open > 0.0 && !p->broken)
		{
			const gdouble height = p->wall.shape == LRG_HULL_PLATE ? p->wall.height : 2.0 * p->wall.radius;
			gfloat        y[3] = { p->matrix[4], p->matrix[5], p->matrix[6] };
			gfloat        world[3];
			HullLink     *l;

			turn (self, y, world);
			l = add_link (self, p->from, p->to, p->matrix + 12, p->open * p->strength.opening, height);
			l->extent = height * fabsf (world[1]);
			l->up = up;
			l->part = i + 1u;
			continue;
		}
		for (k = 0; k < p->n_holes; k++)
		{
			HullLink *l;

			if (p->patch > 0.0)
				break;
			l = add_link (self, p->from, p->to, p->holes[k].at, p->holes[k].area,
			              p->holes[k].area > 0.01 && up == 0.0 ? sqrt (p->holes[k].area) : 0.0);
			if (!flat)
			{
				way_in (p, p->holes[k].at, way);
				up = upward (self, way);
			}
			l->up = up;
			l->part = i + 1u;
		}
		for (k = 0; k < HULL_SEAMS && p->patch <= 0.0 && !p->broken; k++)
		{
			const HullSeam *seam = &p->seams[k];
			HullLink       *l;

			if (!(seam->gap > 0.0))
				continue;
			l = add_link (self, p->from, p->to, seam->at, seam->gap * seam->length, 0.0);
			/* flat walls of a crack as deep as the plate is thick (Poiseuille) */
			l->thick = 12.0 * VISCOSITY * p->wall.thickness / (seam->length * seam->gap * seam->gap * seam->gap);
			l->part = i + 1u;
		}
	}
}

void
lrg_hull_step (LrgHull *self,
               gdouble  dt)
{
	g_autoptr(GArray) told = NULL;
	guint             i;

	g_return_if_fail (LRG_IS_HULL (self));
	if (!(dt > 0.0))
		return;
	dt = MIN (dt, 1.0);
	for (i = 0; i < self->pumps->len; i++)
	{
		((HullPump *) g_ptr_array_index (self->pumps, i))->rate = 0.0;
		((HullPump *) g_ptr_array_index (self->pumps, i))->power = 0.0;
	}
	/* levels in a hull that has turned */
	for (i = 0; i < self->rooms->len; i++)
		_lrg_hull_room_settle (self, g_ptr_array_index (self->rooms, i), TRUE);
	make_links (self);
	{
		gdouble *was = g_newa (gdouble, 2 * HULL_ROOMS);

		for (i = 0; i < self->rooms->len; i++)
		{
			const HullRoom *room = g_ptr_array_index (self->rooms, i);

			was[2 * i] = room->water;
			was[2 * i + 1] = room->pressure;
		}
		_lrg_hull_flow (self, dt);
		for (i = 0; i < self->rooms->len; i++)
		{
			HullRoom     *room = g_ptr_array_index (self->rooms, i);
			const gdouble keep = exp (-dt);

			room->rate = keep * room->rate + (1.0 - keep) * (room->water - was[2 * i]) / dt;
			room->rising = (room->pressure - was[2 * i + 1]) / dt;
			if (!room->flooded && room->shape != NULL && room->space < 0.03 * room->volume)
			{
				room->flooded = TRUE;
				if (room->water > was[2 * i])
					tell (self, LRG_HULL_EVENT_FLOODED, NULL, 0, i + 1u, room->local + 12, 0.0);
			}
			else if (room->flooded && room->space > 0.1 * room->volume)
				room->flooded = FALSE;
		}
	}
	for (i = 0; i < self->openings->len; i++)
	{
		HullOpening *o = g_ptr_array_index (self->openings, i);

		o->water = o->gas = 0.0;
	}
	for (i = 0; i < self->parts->len; i++)
		((HullPart *) g_ptr_array_index (self->parts, i))->flow = 0.0;
	for (i = 0; i < self->links->len; i++)
	{
		const HullLink *l = &g_array_index (self->links, HullLink, i);

		if (l->part > 0)
			((HullPart *) g_ptr_array_index (self->parts, l->part - 1u))->flow += (l->water[0] - l->water[1]) / dt;
		if (l->opening > 0)
		{
			HullOpening  *o = g_ptr_array_index (self->openings, l->opening - 1u);
			const gdouble sign = l->a == (gint) o->a - 1 ? 1.0 : -1.0;

			o->water = sign * (l->water[0] - l->water[1]) / dt;
			o->gas = sign * (l->gas[0] - l->gas[1]) / dt;
		}
	}
	for (i = 0; i < self->parts->len; i++)
		bear (self, g_ptr_array_index (self->parts, i), i + 1u, dt);

	if (self->events->len == 0)
		return;
	/* who hears of it may do anything with the hull */
	told = self->events;
	self->events = g_array_new (FALSE, TRUE, sizeof (LrgHullEvent));
	g_object_ref (self);
	for (i = 0; i < told->len; i++)
		g_signal_emit (self, signal_event, 0, &g_array_index (told, LrgHullEvent, i));
	g_object_unref (self);
}

void
_lrg_hull_set_told (LrgHull  *self,
                    gboolean  told)
{
	self->told = told;
}

/* ==========================================================================
 * Questions
 * ========================================================================== */

guint
lrg_hull_get_n_rooms (LrgHull *self)
{
	g_return_val_if_fail (LRG_IS_HULL (self), 0);
	return self->rooms->len;
}

guint
lrg_hull_get_n_parts (LrgHull *self)
{
	g_return_val_if_fail (LRG_IS_HULL (self), 0);
	return self->parts->len;
}

guint
lrg_hull_find_room (LrgHull     *self,
                    const gchar *name)
{
	guint i;

	g_return_val_if_fail (LRG_IS_HULL (self), 0);
	for (i = 0; i < self->rooms->len && name != NULL; i++)
		if (g_strcmp0 (((HullRoom *) g_ptr_array_index (self->rooms, i))->name, name) == 0)
			return i + 1u;
	return 0;
}

guint
lrg_hull_find_part (LrgHull     *self,
                    const gchar *name)
{
	guint i;

	g_return_val_if_fail (LRG_IS_HULL (self), 0);
	for (i = 0; i < self->parts->len && name != NULL; i++)
		if (g_strcmp0 (((HullPart *) g_ptr_array_index (self->parts, i))->name, name) == 0)
			return i + 1u;
	return 0;
}

static void
read_air (const HullRoom *room,
          guint           number,
          LrgAirSample   *out)
{
	const gdouble space = MAX (room->space, 1e-12);
	guint         i;

	memset (out, 0, sizeof *out);
	out->pressure = room->pressure;
	out->temperature = (gfloat) room->temperature;
	out->room = number;
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
	{
		out->content[i] = (gfloat) (room->mass[i] / space);
		out->density += out->content[i];
	}
}

gboolean
lrg_hull_get_room (LrgHull          *self,
                   guint             room,
                   LrgHullRoomState *out)
{
	const HullRoom *r;

	g_return_val_if_fail (LRG_IS_HULL (self) && out != NULL, FALSE);
	memset (out, 0, sizeof *out);
	r = room_at (self, room);
	if (r == NULL)
		return FALSE;
	out->volume = r->volume;
	out->water = r->water;
	out->share = CLAMP (1.0 - r->space / r->volume, 0.0, 1.0);
	if (!(r->water > 0.0))
		out->share = 0.0;
	out->level = r->level;
	out->rate = r->rate;
	out->rising = r->rising;
	read_air (r, room, &out->air);
	return TRUE;
}

gboolean
lrg_hull_get_part (LrgHull          *self,
                   guint             part,
                   LrgHullPartState *out)
{
	const HullPart *p;
	guint           i;

	g_return_val_if_fail (LRG_IS_HULL (self) && out != NULL, FALSE);
	memset (out, 0, sizeof *out);
	p = part_at (self, part);
	if (p == NULL)
		return FALSE;
	out->pressure = p->pressure;
	out->holds = p->broken ? 0.0 : holds_now (p, p->pressure);
	out->load = p->load;
	out->health = p->health;
	out->deflection = p->broken || p->open > 0.0 ? 0.0 : lrg_hull_wall_get_deflection (&p->wall, p->pressure);
	out->dent = p->dent;
	out->flow = p->flow;
	out->broken = p->broken;
	out->open = p->open;
	for (i = 0; i < HULL_SEAMS && !p->broken; i++)
		if (p->seams[i].gap > 0.0)
		{
			out->leaks++;
			out->hole += p->patch > 0.0 ? 0.0 : p->seams[i].gap * p->seams[i].length;
		}
	for (i = 0; i < p->n_holes && p->patch <= 0.0; i++)
		out->hole += p->holes[i].area;
	return TRUE;
}

GArray *
lrg_hull_get_jets (LrgHull *self)
{
	GArray *out;
	guint   i;

	g_return_val_if_fail (LRG_IS_HULL (self), NULL);
	out = g_array_new (FALSE, TRUE, sizeof (LrgHullJet));
	for (i = 0; i < self->links->len; i++)
	{
		const HullLink *l = &g_array_index (self->links, HullLink, i);
		const guint     e = l->water[0] >= l->water[1] ? 0u : 1u;
		LrgHullJet      jet;
		gfloat          way[3] = { 0.0f, 0.0f, 0.0f };
		gdouble         pa;
		gdouble         pb;
		gdouble         wet;
		guint           k;

		if (!(l->water[e] > 0.0))
			continue;
		memset (&jet, 0, sizeof jet);
		jet.part = l->part;
		jet.room = (guint) ((e == 0 ? l->b : l->a) + 1);
		_lrg_hull_to_world (self, l->at, jet.position);
		if (l->part > 0)
			way_in (g_ptr_array_index (self->parts, l->part - 1u), l->at, way);
		else
			way[1] = l->up != 0.0 ? (gfloat) l->up : 1.0f;
		for (k = 0; k < 3; k++)
			way[k] *= e == 0 ? 1.0f : -1.0f;
		turn (self, way, jet.direction);
		pa = _lrg_hull_side_pressure (self, l->a, l->y, 0.02, NULL);
		pb = _lrg_hull_side_pressure (self, l->b, l->y, 0.02, NULL);
		(void) _lrg_hull_side_pressure (self, e == 0 ? l->b : l->a, l->y, 0.02, &wet);
		/* what comes out of a crack has lost some of it to friction */
		{
			const gdouble area = MAX (l->area, 1e-12);
			const gdouble free = sqrt (2.0 * fabs (pa - pb) / self->density);
			const gdouble k2 = self->density / (2.0 * self->discharge * self->discharge * area * area);
			const gdouble r = l->thick + 1e-9;
			const gdouble q = 2.0 * fabs (pa - pb) / (r + sqrt (r * r + 4.0 * k2 * fabs (pa - pb)));

			jet.speed = (gfloat) MIN (q / (self->discharge * area), free);
			jet.rate = (gfloat) (q * self->density);
		}
		jet.area = (gfloat) l->area;
		jet.force = jet.rate * jet.speed;
		jet.under = wet > 0.5;
		g_array_append_val (out, jet);
	}
	return out;
}

void
lrg_hull_set_air (LrgHull            *self,
                  guint               room,
                  const LrgAirSample *air)
{
	HullRoom *r;

	g_return_if_fail (LRG_IS_HULL (self) && air != NULL);
	r = room_at (self, room);
	if (r != NULL)
		take_air (self, r, air);
}

gdouble
lrg_hull_release (LrgHull       *self,
                  guint          room,
                  LrgAirSpecies  species,
                  gdouble        mass,
                  gdouble        temperature)
{
	HullRoom *r;
	gfloat    content[LRG_AIR_N_SPECIES] = { 0.0f };
	gdouble   gas;
	gdouble   cv;

	g_return_val_if_fail (LRG_IS_HULL (self) && (guint) species < LRG_AIR_N_SPECIES, 0.0);
	r = room_at (self, room);
	if (r == NULL || !isfinite (mass) || !(temperature > 0.0 && temperature < 20000.0))
		return 0.0;
	/* a room takes 1000 kg/m3, as those of LrgAirGas do */
	mass = CLAMP (mass, -r->mass[species], MAX (1000.0 * r->space - r->mass[species], 0.0));
	content[species] = 1.0f;
	_lrg_air_heat_capacity (content, 300.0, &gas, &cv);
	r->energy += mass > 0.0 ? mass * (cv + gas) * temperature : mass * cv * r->temperature;
	r->mass[species] += mass;
	_lrg_hull_room_settle (self, r, FALSE);
	return mass;
}

void
lrg_hull_set_water (LrgHull *self,
                    guint    room,
                    gdouble  share)
{
	HullRoom *r;
	gdouble   space;
	gdouble   keep;
	guint     i;

	g_return_if_fail (LRG_IS_HULL (self));
	r = room_at (self, room);
	if (r == NULL || r->shape == NULL || isnan (share))
		return;
	share = CLAMP (share, 0.0, 1.0);
	space = r->volume * (1.0 - share);
	keep = r->space > 1e-9 * r->volume ? space / r->space : 0.0;
	if (keep > 0.0 && r->pressure > 0.0)
	{
		for (i = 0; i < LRG_AIR_N_SPECIES; i++)
			r->mass[i] *= keep;
		r->energy *= keep;
		r->water = r->volume * share * self->density;
		_lrg_hull_room_settle (self, r, TRUE);
	}
	else
	{
		r->water = r->volume * share * self->density;
		r->space = space;
		take_air (self, r, NULL);
	}
}

/* Whether a point is in a shape; for hulls and meshes their box counts. */
static gboolean
shape_has (LrgPhysicsShape *shape,
           const gfloat    *m,
           const gfloat    *point)
{
	const gfloat d[3] = { point[0] - m[12], point[1] - m[13], point[2] - m[14] };
	gfloat       p[3];
	gfloat       lo[3];
	gfloat       hi[3];
	gfloat       off;
	guint        k;

	for (k = 0; k < 3; k++)
		p[k] = m[4 * k] * d[0] + m[4 * k + 1] * d[1] + m[4 * k + 2] * d[2];
	lrg_physics_shape_get_local_bounds (shape, lo, hi);
	for (k = 0; k < 3; k++)
		if (!(p[k] >= lo[k] && p[k] <= hi[k]))
			return FALSE;
	switch (lrg_physics_shape_get_kind (shape))
	{
	case LRG_PHYSICS_SHAPE_KIND_SPHERE:
	case LRG_PHYSICS_SHAPE_KIND_CAPSULE:
		off = lrg_physics_shape_get_kind (shape) == LRG_PHYSICS_SHAPE_KIND_SPHERE ? p[1]
		      : p[1] - CLAMP (p[1], -lrg_physics_shape_get_half_height (shape), lrg_physics_shape_get_half_height (shape));
		return p[0] * p[0] + p[2] * p[2] + off * off <= lrg_physics_shape_get_radius (shape) * lrg_physics_shape_get_radius (shape);
	case LRG_PHYSICS_SHAPE_KIND_CYLINDER:
		return p[0] * p[0] + p[2] * p[2] <= lrg_physics_shape_get_radius (shape) * lrg_physics_shape_get_radius (shape);
	default:
		return TRUE;
	}
}

guint
lrg_hull_sample (LrgHull      *self,
                 const gfloat *point,
                 LrgAirSample *out_air,
                 gboolean     *out_under)
{
	guint i;

	g_return_val_if_fail (LRG_IS_HULL (self) && point != NULL, 0);
	if (out_under != NULL)
		*out_under = FALSE;
	for (i = 0; i < self->rooms->len && is_place (point, 3); i++)
	{
		const HullRoom *room = g_ptr_array_index (self->rooms, i);

		if (room->shape == NULL || !shape_has (room->shape, room->world, point))
			continue;
		if (out_air != NULL)
		{
			read_air (room, i + 1u, out_air);
			out_air->pressure = _lrg_hull_side_pressure (self, (gint) i, point[1], 0.02, NULL);
		}
		if (out_under != NULL)
			*out_under = room->level > room->bottom && point[1] < room->level;
		return i + 1u;
	}
	if (out_air != NULL)
	{
		LrgSeaState sea;

		lrg_sea_column_sample (self->sea, MAX (self->surface - point[1], 0.0), &sea);
		lrg_air_sample_init_standard (out_air, sea.pressure, sea.temperature, 0.5);
		out_air->outside = TRUE;
	}
	if (out_under != NULL)
		*out_under = point[1] < self->surface;
	return 0;
}

gdouble
lrg_hull_get_cargo (LrgHull *self,
                    gfloat  *out_center)
{
	gdouble mass = 0.0;
	gdouble sum[3] = { 0.0, 0.0, 0.0 };
	guint   i;
	guint   k;

	g_return_val_if_fail (LRG_IS_HULL (self), 0.0);
	for (i = 0; i < self->rooms->len; i++)
	{
		const HullRoom *room = g_ptr_array_index (self->rooms, i);

		if (room->shape == NULL || !(room->water > 0.0))
			continue;
		mass += room->water;
		for (k = 0; k < 3; k++)
			sum[k] += room->water * room->center[k];
	}
	for (k = 0; k < 3 && out_center != NULL; k++)
		out_center[k] = mass > 0.0 ? (gfloat) (sum[k] / mass) : self->pose[12 + k];
	return mass;
}

void
lrg_hull_get_total (LrgHull *self,
                    gdouble *out_water,
                    gdouble *out_gas,
                    gdouble *out_energy)
{
	gdouble water;
	gdouble energy;
	guint   i;
	guint   k;

	g_return_if_fail (LRG_IS_HULL (self));
	water = -self->sea_water;
	energy = self->given;
	if (out_gas != NULL)
		memcpy (out_gas, self->sea_gas, sizeof self->sea_gas);
	for (i = 0; i < self->rooms->len; i++)
	{
		const HullRoom *room = g_ptr_array_index (self->rooms, i);

		water += room->water;
		energy += room->energy;
		for (k = 0; k < LRG_AIR_N_SPECIES && out_gas != NULL; k++)
			out_gas[k] += room->mass[k];
	}
	if (out_water != NULL)
		*out_water = water;
	if (out_energy != NULL)
		*out_energy = energy;
}

gdouble
lrg_hull_get_crush_depth (LrgHull *self,
                          guint   *out_part)
{
	gdouble least = G_MAXDOUBLE;
	guint   which = 0;
	guint   i;

	g_return_val_if_fail (LRG_IS_HULL (self), 0.0);
	for (i = 0; i < self->parts->len; i++)
	{
		const HullPart *p = g_ptr_array_index (self->parts, i);
		const guint     in = p->from == LRG_HULL_SEA ? p->to : p->from;
		const HullRoom *room = room_at (self, in);
		gfloat          middle[3];
		gdouble         depth;

		if ((p->from != LRG_HULL_SEA && p->to != LRG_HULL_SEA) || room == NULL || p->broken || p->open > 0.0)
			continue;
		_lrg_hull_to_world (self, p->matrix + 12, middle);
		depth = lrg_sea_column_get_depth (self->sea, holds_now (p, p->from == LRG_HULL_SEA ? 1.0 : -1.0)
		                                             + _lrg_hull_side_pressure (self, (gint) in - 1, middle[1], 0.1, NULL));
		/* of the hull's middle, which may be above or below that of the wall */
		depth += middle[1] - self->pose[13];
		if (depth < least)
		{
			least = depth;
			which = i + 1u;
		}
	}
	if (out_part != NULL)
		*out_part = which;
	return which > 0 ? MAX (least, 0.0) : 0.0;
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

#define SAVED_MAGIC 0x314c5548u         /* HUL1, little endian */
#define ROOM_NUMBERS (LRG_AIR_N_SPECIES + 2u)
#define PART_NUMBERS (10u + 4u * HULL_HOLES + HULL_SEAMS)

static void
put (GByteArray *out,
     gdouble     value)
{
	guint64 bits;

	memcpy (&bits, &value, sizeof bits);
	bits = GUINT64_TO_LE (bits);
	g_byte_array_append (out, (const guint8 *) &bits, sizeof bits);
}

GBytes *
_lrg_hull_save (LrgHull *self)
{
	GByteArray *out = g_byte_array_new ();
	guint       i;
	guint       k;

	put (out, SAVED_MAGIC);
	put (out, self->rooms->len);
	put (out, self->parts->len);
	put (out, self->openings->len);
	put (out, self->pumps->len);
	put (out, self->density);
	for (i = 0; i < self->rooms->len; i++)
	{
		const HullRoom *r = g_ptr_array_index (self->rooms, i);

		put (out, r->water);
		put (out, r->energy);
		for (k = 0; k < LRG_AIR_N_SPECIES; k++)
			put (out, r->mass[k]);
	}
	for (i = 0; i < self->parts->len; i++)
	{
		const HullPart *p = g_ptr_array_index (self->parts, i);

		put (out, p->health);
		put (out, p->dent);
		put (out, p->open);
		put (out, p->broken ? 1.0 : 0.0);
		put (out, p->repair);
		put (out, p->heard);
		put (out, p->patch);
		put (out, p->tired);
		put (out, p->swing[1] > -p->swing[0] ? p->swing[1] : p->swing[0]);
		put (out, p->n_holes);
		for (k = 0; k < HULL_HOLES; k++)
		{
			put (out, p->holes[k].at[0]);
			put (out, p->holes[k].at[1]);
			put (out, p->holes[k].at[2]);
			put (out, p->holes[k].area);
		}
		for (k = 0; k < HULL_SEAMS; k++)
			put (out, p->seams[k].gap);
	}
	for (i = 0; i < self->openings->len; i++)
		put (out, ((HullOpening *) g_ptr_array_index (self->openings, i))->open);
	for (i = 0; i < self->pumps->len; i++)
		put (out, ((HullPump *) g_ptr_array_index (self->pumps, i))->speed);
	return g_byte_array_free_to_bytes (out);
}

gboolean
_lrg_hull_load (LrgHull *self,
                GBytes  *state)
{
	const gsize         want = 6u + self->rooms->len * ROOM_NUMBERS + self->parts->len * PART_NUMBERS + self->openings->len + self->pumps->len;
	gsize               size;
	const guint8       *data = g_bytes_get_data (state, &size);
	g_autofree gdouble *v = NULL;
	const gdouble      *at;
	gdouble             scale;
	guint               i;
	guint               k;

	if (size != want * sizeof (gdouble))
		return FALSE;
	v = g_new (gdouble, want);
	for (i = 0; i < want; i++)
	{
		guint64 bits;

		memcpy (&bits, data + i * sizeof bits, sizeof bits);
		bits = GUINT64_FROM_LE (bits);
		memcpy (&v[i], &bits, sizeof bits);
		if (!(fabs (v[i]) < 1e15))
			return FALSE;
	}
	if (v[0] != SAVED_MAGIC || v[1] != self->rooms->len || v[2] != self->parts->len || v[3] != self->openings->len
	    || v[4] != self->pumps->len || !(v[5] > 1.0))
		return FALSE;
	/* looked through before anything changes */
	at = v + 6;
	for (i = 0; i < self->rooms->len; i++, at += ROOM_NUMBERS)
	{
		gdouble gas = 0.0;

		for (k = 0; k < ROOM_NUMBERS; k++)
			if (at[k] < 0.0)
				return FALSE;
		for (k = 2; k < ROOM_NUMBERS; k++)
			gas += at[k];
		if ((gas > 0.0) != (at[1] > 0.0))
			return FALSE;
	}
	for (i = 0; i < self->parts->len; i++, at += PART_NUMBERS)
	{
		for (k = 0; k < 4; k++)
			if (at[k] < 0.0 || (k != 1 && at[k] > 1.0))
				return FALSE;
		if (at[6] < 0.0 || at[7] < 0.0 || at[9] < 0.0 || at[9] > HULL_HOLES)
			return FALSE;
		for (k = 0; k < HULL_HOLES; k++)
			if (at[10 + 4 * k + 3] < 0.0)
				return FALSE;
		for (k = 0; k < HULL_SEAMS; k++)
			if (at[10 + 4 * HULL_HOLES + k] < 0.0 || at[10 + 4 * HULL_HOLES + k] > 1.0)
				return FALSE;
	}
	scale = self->density / v[5];
	at = v + 6;
	for (i = 0; i < self->rooms->len; i++, at += ROOM_NUMBERS)
	{
		HullRoom *r = g_ptr_array_index (self->rooms, i);

		self->sea_water += at[0] * scale - r->water;
		self->given += r->energy - at[1];
		r->water = r->shape != NULL ? MIN (at[0] * scale, 1.2 * r->volume * self->density) : 0.0;
		r->energy = at[1];
		for (k = 0; k < LRG_AIR_N_SPECIES; k++)
		{
			self->sea_gas[k] += r->mass[k] - at[2 + k];
			r->mass[k] = at[2 + k];
		}
		_lrg_hull_room_settle (self, r, TRUE);
		r->flooded = r->space < 0.03 * r->volume;
		r->rate = r->rising = 0.0;
	}
	for (i = 0; i < self->parts->len; i++, at += PART_NUMBERS)
	{
		HullPart *p = g_ptr_array_index (self->parts, i);

		p->health = at[0];
		p->dent = at[1];
		p->open = at[2];
		p->broken = at[3] > 0.5;
		p->repair = CLAMP (at[4], 0.0, 1.0);
		p->heard = CLAMP (at[5], 0.0, 1.0);
		p->patch = at[6];
		p->tired = at[7];
		p->swing[0] = MIN (at[8], 0.0);
		p->swing[1] = MAX (at[8], 0.0);
		p->n_holes = (guint) at[9];
		for (k = 0; k < HULL_HOLES; k++)
		{
			p->holes[k].at[0] = (gfloat) at[10 + 4 * k];
			p->holes[k].at[1] = (gfloat) at[11 + 4 * k];
			p->holes[k].at[2] = (gfloat) at[12 + 4 * k];
			p->holes[k].area = MIN (at[13 + 4 * k], p->strength.opening);
		}
		for (k = 0; k < HULL_SEAMS; k++)
			p->seams[k].gap = at[10 + 4 * HULL_HOLES + k];
		p->load = p->hit = p->due = 0.0;
	}
	for (i = 0; i < self->openings->len; i++, at++)
		((HullOpening *) g_ptr_array_index (self->openings, i))->open = CLAMP (*at, 0.0, 1.0);
	for (i = 0; i < self->pumps->len; i++, at++)
		((HullPump *) g_ptr_array_index (self->pumps, i))->speed = CLAMP (*at, 0.0, 1.0);
	return TRUE;
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_hull_finalize (GObject *object)
{
	LrgHull *self = LRG_HULL (object);

	g_ptr_array_unref (self->rooms);
	g_ptr_array_unref (self->parts);
	g_ptr_array_unref (self->openings);
	g_ptr_array_unref (self->pumps);
	g_array_unref (self->links);
	g_array_unref (self->events);
	lrg_sea_column_unref (self->sea);
	G_OBJECT_CLASS (lrg_hull_parent_class)->finalize (object);
}

static void
lrg_hull_get_property (GObject    *object,
                       guint       prop_id,
                       GValue     *value,
                       GParamSpec *pspec)
{
	LrgHull *self = LRG_HULL (object);

	switch (prop_id)
	{
	case PROP_GRAVITY:      g_value_set_double (value, self->gravity); break;
	case PROP_DISCHARGE:    g_value_set_double (value, self->discharge); break;
	case PROP_WALL_HEAT:    g_value_set_double (value, self->wall_heat); break;
	case PROP_CREEP:        g_value_set_double (value, self->creep); break;
	case PROP_NOISE:        g_value_set_double (value, self->noise); break;
	case PROP_FATIGUE:      g_value_set_boolean (value, self->fatigue); break;
	case PROP_FATIGUE_RATE: g_value_set_double (value, self->fatigue_rate); break;
	case PROP_SEED:         g_value_set_uint (value, self->seed); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_hull_set_property (GObject      *object,
                       guint         prop_id,
                       const GValue *value,
                       GParamSpec   *pspec)
{
	LrgHull *self = LRG_HULL (object);

	switch (prop_id)
	{
	case PROP_GRAVITY:      self->gravity = g_value_get_double (value); break;
	case PROP_DISCHARGE:    self->discharge = g_value_get_double (value); break;
	case PROP_WALL_HEAT:    self->wall_heat = g_value_get_double (value); break;
	case PROP_CREEP:        self->creep = g_value_get_double (value); break;
	case PROP_NOISE:        self->noise = g_value_get_double (value); break;
	case PROP_FATIGUE:      self->fatigue = g_value_get_boolean (value); break;
	case PROP_FATIGUE_RATE: self->fatigue_rate = g_value_get_double (value); break;
	case PROP_SEED:         self->seed = g_value_get_uint (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_hull_class_init (LrgHullClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_hull_finalize;
	object_class->get_property = lrg_hull_get_property;
	object_class->set_property = lrg_hull_set_property;

	/**
	 * LrgHull:gravity:
	 *
	 * m/s2, for the water in it.  That of the sea is in its #LrgSeaColumn.
	 *
	 * Since: 0.36
	 */
	properties[PROP_GRAVITY] = g_param_spec_double ("gravity", NULL, "m/s2", 0.0, 1000.0, 9.81, flags);

	/**
	 * LrgHull:discharge:
	 *
	 * How much of a hole with sharp edges the flow fills.
	 *
	 * Since: 0.36
	 */
	properties[PROP_DISCHARGE] = g_param_spec_double ("discharge", NULL, "Share of a hole that flows", 0.1, 1.0, 0.61, flags);

	/**
	 * LrgHull:wall-heat:
	 *
	 * What walls and water take from the air of a room, W/(m2 K).
	 *
	 * Since: 0.36
	 */
	properties[PROP_WALL_HEAT] = g_param_spec_double ("wall-heat", NULL, "W/(m2 K)", 0.0, 1e6, 10.0, flags);

	/**
	 * LrgHull:creep:
	 *
	 * How fast seams open and walls lose strength while they bear more than
	 * four fifths of what they hold.  1: a wall at nine tenths lasts for about
	 * a minute; 0: it holds for ever and goes at its limit.
	 *
	 * Since: 0.36
	 */
	properties[PROP_CREEP] = g_param_spec_double ("creep", NULL, "Speed of slow failure", 0.0, 1000.0, 1.0, flags);

	/**
	 * LrgHull:noise:
	 *
	 * How often its walls speak, 0 for never.
	 *
	 * Since: 0.36
	 */
	properties[PROP_NOISE] = g_param_spec_double ("noise", NULL, "Creaks, 1 for the usual number", 0.0, 100.0, 1.0, flags);

	/**
	 * LrgHull:fatigue:
	 *
	 * Whether each dive costs its welds some of their life
	 * (lrg_hull_wall_get_cycles()).
	 *
	 * Since: 0.36
	 */
	properties[PROP_FATIGUE] = g_param_spec_boolean ("fatigue", NULL, "Whether dives add up", FALSE, flags);

	/**
	 * LrgHull:fatigue-rate:
	 *
	 * For how many dives one counts: games are shorter than the lives of ships.
	 *
	 * Since: 0.36
	 */
	properties[PROP_FATIGUE_RATE] = g_param_spec_double ("fatigue-rate", NULL, "Dives that one counts for", 0.0, 1e9, 1.0, flags);

	/**
	 * LrgHull:seed:
	 *
	 * Which seams open first and when it creaks.  For walls that are added
	 * after it was set.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SEED] = g_param_spec_uint ("seed", NULL, "For what is random", 0, G_MAXUINT, 1, flags);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgHull::event:
	 * @self: the hull
	 * @event: what happened
	 *
	 * Comes at the end of lrg_hull_step(), once for each thing.
	 *
	 * Since: 0.36
	 */
	signal_event = g_signal_new ("event", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                             G_TYPE_NONE, 1, LRG_TYPE_HULL_EVENT | G_SIGNAL_TYPE_STATIC_SCOPE);
}

static void
lrg_hull_init (LrgHull *self)
{
	LrgSeaState top;

	self->rooms = g_ptr_array_new_with_free_func (room_free);
	self->parts = g_ptr_array_new_with_free_func (part_free);
	self->openings = g_ptr_array_new_with_free_func (opening_free);
	self->pumps = g_ptr_array_new_with_free_func (pump_free);
	self->links = g_array_new (FALSE, TRUE, sizeof (HullLink));
	self->events = g_array_new (FALSE, TRUE, sizeof (LrgHullEvent));
	self->sea = lrg_sea_column_new (35.0, 10.0, 4.0, 500.0, HULL_AIR, 9.81);
	lrg_sea_column_sample (self->sea, 0.0, &top);
	self->density = top.density;
	self->gravity = 9.81;
	self->discharge = 0.61;
	self->wall_heat = 10.0;
	self->creep = 1.0;
	self->noise = 1.0;
	self->fatigue_rate = 1.0;
	self->seed = 1;
	lrg_math3d_identity (self->pose);
}
