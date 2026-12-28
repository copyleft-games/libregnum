/* lrg-wire-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Cables of a level: the way they go, what they look like, and what tears, cuts or burns
 * them.  Where a bare end is follows from the way alone, so that it is the same in every
 * run; the rope that is drawn swings there and is for the eye only.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../destruction/lrg-destructible.h"
#include "../destruction/lrg-destruction-world.h"
#include "../lrg-log.h"
#include "../modelling/lrg-mesh-profile.h"
#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-rope.h"
#include "../scene/lrg-mesh-data.h"
#include "../substance/lrg-substance-library.h"
#include "../substance/lrg-substance-property.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/lrg-world3d-revision-private.h"
#include "lrg-electric-part-private.h"
#include "lrg-wiring-private.h"

#define PIECES    12u          /* of a line that hangs through */
#define SEGMENTS  16u          /* of an end that swings */
#define HOLD      0.05         /* m around a point of its way in which something can hold it */
#define BULLET    20.0         /* J: a cable stops less than that.  This and the next are guesses */
#define HAMMER    20.0         /* N s of a blow that breaks its insulation, */
#define PRESS     2000.0       /* and N of a load that does */
#define BLAST     0.5          /* of its strength that a blast must have there to tear it */
#define FAR_DOWN  1000.0f

/* All that the way of a cable follows from */
typedef struct
{
	guint64    tree;
	guint64    moves;
	guint64    joins;
	guint      id;
	LrgWiring *wiring;       /* not held: only compared */
} Basis;

struct _LrgWireComponent
{
	LrgElectricPartComponent parent_instance;

	gfloat                   slack;
	gboolean                 breaks;
	LrgWireLaid              laid;
	gboolean                 calm;         /* on basis looked_on there was nothing to be done about it */
	Basis                    looked_on;
	/* for the eye */
	GArray                  *drawn;        /* the way that is drawn now */
	gdouble                  drawn_area;
	gfloat                   drawn_in[4][3];   /* where its entity was then: its middle and its axes */
	LrgRope                 *rope[2];
	gdouble                  drawn_cut;    /* where it was cut then, 0: it was whole */
	guint                    still;        /* frames in which its ends did not move */
	gboolean                 done;         /* on basis drawn_on it is drawn, whole as it is */
	Basis                    drawn_on;
};

G_DEFINE_FINAL_TYPE (LrgWireComponent, lrg_wire_component, LRG_TYPE_ELECTRIC_PART_COMPONENT)

enum
{
	WIRE_SLACK = ELECTRIC_OWN_PROPS,
	WIRE_BREAKS
};

typedef struct
{
	gfloat at[3];
} Point;

#define POINT(way, i) (&g_array_index ((way), Point, (i)))

/* ==========================================================================
 * The way it goes
 * ========================================================================== */

/* FALSE: it is in no wiring, and nobody says when its ends change. */
static gboolean
find_basis (LrgWireComponent *self,
            Basis            *out)
{
	LrgWorld3D *world = lrg_component_get_world3d (LRG_COMPONENT (self));

	out->wiring = lrg_electric_part_component_get_wiring (LRG_ELECTRIC_PART_COMPONENT (self));
	out->id = lrg_electric_part_component_get_id (LRG_ELECTRIC_PART_COMPONENT (self));
	if (world == NULL || out->wiring == NULL || out->id == 0)
		return FALSE;
	out->tree = _lrg_world3d_get_tree_revision (world);
	out->moves = _lrg_entity3d_get_move_revision ();
	out->joins = _lrg_wiring_get_changes (out->wiring);
	return TRUE;
}

static gboolean
is_same_basis (const Basis *a,
               const Basis *b)
{
	return a->tree == b->tree && a->moves == b->moves && a->joins == b->joins && a->id == b->id && a->wiring == b->wiring;
}

/* Where it goes in the level: from what feeds it by the children of its entity to what
 * it leads to.  An end that is not there is where its entity is. */
static GArray *
find_way (LrgWireComponent *self)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgEntity3D  *end;
	GArray       *way = g_array_new (FALSE, FALSE, sizeof (Point));
	LrgWiringPart now;
	Point         p;
	guint         i;

	if (entity == NULL)
		return way;
	_lrg_electric_part_get_now (LRG_ELECTRIC_PART_COMPONENT (self), &now);
	end = _lrg_electric_part_find_end (LRG_ELECTRIC_PART_COMPONENT (self), now.from);
	if (end != NULL || lrg_entity3d_get_n_children (entity) == 0)
	{
		lrg_entity3d_get_world_position (end != NULL ? end : entity, p.at);
		g_array_append_val (way, p);
	}
	for (i = 0; i < lrg_entity3d_get_n_children (entity); i++)
	{
		lrg_entity3d_get_world_position (lrg_entity3d_get_child (entity, i), p.at);
		g_array_append_val (way, p);
	}
	end = _lrg_electric_part_find_end (LRG_ELECTRIC_PART_COMPONENT (self), now.to);
	if (end != NULL)
	{
		lrg_entity3d_get_world_position (end, p.at);
		g_array_append_val (way, p);
	}
	return way;
}

static gdouble
far (const Point *a,
     const Point *b)
{
	const gdouble x = (gdouble) b->at[0] - (gdouble) a->at[0];
	const gdouble y = (gdouble) b->at[1] - (gdouble) a->at[1];
	const gdouble z = (gdouble) b->at[2] - (gdouble) a->at[2];

	return sqrt (x * x + y * y + z * z);
}

static gdouble
measure_way (const GArray *way)
{
	gdouble length = 0.0;
	guint   i;

	for (i = 1; i < way->len; i++)
		length += far (POINT (way, i - 1), POINT (way, i));
	return length;
}

/* The piece in which the place at a share of the whole is, and how far along that. */
static guint
find_piece (const GArray *way,
            gdouble       share,
            gdouble      *along)
{
	gdouble rest = CLAMP (share, 0.0, 1.0) * measure_way (way);
	guint   i;

	*along = 0.0;
	for (i = 1; i < way->len; i++)
	{
		const gdouble piece = far (POINT (way, i - 1), POINT (way, i));

		if (rest <= piece || i + 1 == way->len)
		{
			*along = piece > 0.0 ? MIN (rest / piece, 1.0) : 0.0;
			return i;
		}
		rest -= piece;
	}
	return 0;
}

static void
between (const Point *a,
         const Point *b,
         gdouble      s,
         gfloat      *out)
{
	guint k;

	for (k = 0; k < 3; k++)
		out[k] = (gfloat) ((gdouble) a->at[k] + s * ((gdouble) b->at[k] - (gdouble) a->at[k]));
}

/* The share of its whole at which a place in the piece before point @i is. */
static gdouble
share_of (const GArray *way,
          guint         i,
          gdouble       along)
{
	const gdouble all = measure_way (way);
	gdouble       before = 0.0;
	guint         k;

	for (k = 1; k < i; k++)
		before += far (POINT (way, k - 1), POINT (way, k));
	return all > 0.0 ? CLAMP ((before + along * far (POINT (way, i - 1), POINT (way, i))) / all, 0.0, 1.0) : 0.0;
}

gdouble
lrg_wire_component_measure (LrgWireComponent *self)
{
	g_autoptr(GArray) way = NULL;
	gdouble           length;

	g_return_val_if_fail (LRG_IS_WIRE_COMPONENT (self), 0.0);

	length = _lrg_electric_part_get_part (LRG_ELECTRIC_PART_COMPONENT (self))->length;
	if (length > 0.0)
		return length;
	way = find_way (self);
	return measure_way (way) * (1.0 + (gdouble) self->slack);
}

static void
lrg_wire_component_describe (LrgElectricPartComponent *part,
                             LrgWiringPart            *out)
{
	out->length = MAX (lrg_wire_component_measure (LRG_WIRE_COMPONENT (part)), 0.01);
}

/* ==========================================================================
 * What breaks it
 * ========================================================================== */

const LrgWireLaid *
_lrg_wire_get_laid (LrgWireComponent *self)
{
	return &self->laid;
}

void
_lrg_wire_set_laid (LrgWireComponent  *self,
                    const LrgWireLaid *laid)
{
	self->laid = *laid;
	self->calm = FALSE;
}

static gboolean
read_it (LrgWireComponent *self,
         LrgWiringReading *now)
{
	return lrg_electric_part_component_read (LRG_ELECTRIC_PART_COMPONENT (self), now);
}

/* Gives it a harm at a share of its length.  Returns what is new of it. */
static guint
harm_it (LrgWireComponent *self,
         LrgWiringHarm     harm,
         gdouble           share)
{
	LrgElectricPartComponent *part = LRG_ELECTRIC_PART_COMPONENT (self);
	LrgWiring                *wiring = lrg_electric_part_component_get_wiring (part);
	LrgWiringReading          now;
	guint                     before;

	if (wiring == NULL || !read_it (self, &now))
		return 0;
	before = now.harm;
	if (!lrg_wiring_harm (wiring, lrg_electric_part_component_get_id (part), harm, share) || !read_it (self, &now))
		return 0;
	return now.harm & ~before;
}

/* Which of the points of its way are in something that can break, or lie on it. */
static guint32
find_holds (LrgWireComponent *self,
            const GArray     *way)
{
	LrgWorld3D          *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgDestructionWorld *destruction = lrg_world3d_get_destruction (world);
	guint32              held = 0;
	guint                i;
	guint                k;

	for (i = 0; i < MIN (way->len, 32u); i++)
	{
		g_autoptr(GPtrArray) near = NULL;
		gdouble              low[3];
		gdouble              high[3];

		for (k = 0; k < 3; k++)
		{
			low[k] = (gdouble) POINT (way, i)->at[k] - HOLD;
			high[k] = (gdouble) POINT (way, i)->at[k] + HOLD;
		}
		near = lrg_destruction_world_query_box (destruction, low, high);
		for (k = 0; k < near->len; k++)
			if (lrg_destructible_get_occupancy (g_ptr_array_index (near, k), low, high, NULL) > 0.0)
				held |= 1u << i;
	}
	return held;
}

#define LEAST_GIVE 0.02

/* How much longer its conductors get before they tear. */
static gdouble
find_give (LrgWireComponent *self)
{
	const LrgWiringPart *is = _lrg_electric_part_get_part (LRG_ELECTRIC_PART_COMPONENT (self));
	LrgSubstance        *metal = lrg_substance_library_get (lrg_substance_library_get_default (),
	                                                        is->conductor != NULL && *is->conductor != '\0' ? is->conductor : "copper", NULL);
	const gdouble        give = metal != NULL ? lrg_substance_get (metal, lrg_substance_property_find ("strain-at-break")) : 0.2;

	return isfinite (give) ? CLAMP (give, LEAST_GIVE, 1.0) : 0.2;
}

gboolean
_lrg_wire_is_calm (LrgWireComponent *self)
{
	Basis now;
	guint harm = 0;

	if (!find_basis (self, &now) || !_lrg_wiring_get_harm (now.wiring, now.id, &harm, NULL))
		return FALSE;
	if (!self->breaks || (harm & LRG_WIRING_HARM_CUT) != 0)
		return !self->laid.known;
	return self->laid.known && self->calm && is_same_basis (&now, &self->looked_on);
}

guint
_lrg_wire_look (LrgWireComponent *self,
                gboolean          shaken,
                gboolean          more)
{
	g_autoptr(GArray) way = NULL;
	LrgWiring        *wiring = lrg_electric_part_component_get_wiring (LRG_ELECTRIC_PART_COMPONENT (self));
	LrgWiringPart     now;
	guint             harm = 0;
	gdouble           length;
	guint             i;

	if (lrg_component_get_world3d (LRG_COMPONENT (self)) == NULL || wiring == NULL ||
	    !_lrg_wiring_get_harm (wiring, lrg_electric_part_component_get_id (LRG_ELECTRIC_PART_COMPONENT (self)), &harm, NULL))
		return 0;
	/* mended, it is laid anew, the way that it goes then */
	if (!self->breaks || (harm & LRG_WIRING_HARM_CUT) != 0)
	{
		self->laid.known = FALSE;
		return 0;
	}
	way = find_way (self);
	if (way->len < 2)
		return 0;
	length = measure_way (way);
	if (!self->laid.known)
	{
		self->laid.known = TRUE;
		self->laid.laid = length;
		self->laid.held = find_holds (self, way);
		return 0;
	}
	/* what it is fastened to went too far away: it tears in its longest piece */
	_lrg_electric_part_get_now (LRG_ELECTRIC_PART_COMPONENT (self), &now);
	/* no metal gives less than LEAST_GIVE: only then is it worth a look at which it is */
	if (length > MAX (now.length, self->laid.laid) * (1.0 + LEAST_GIVE) &&
	    length > MAX (now.length, self->laid.laid) * (1.0 + find_give (self)))
	{
		guint longest = 1;

		for (i = 2; i < way->len; i++)
			if (far (POINT (way, i - 1), POINT (way, i)) > far (POINT (way, longest - 1), POINT (way, longest)))
				longest = i;
		return harm_it (self, LRG_WIRING_HARM_CUT, share_of (way, longest, 0.5));
	}
	self->calm = length <= MAX (now.length, self->laid.laid) * (1.0 + LEAST_GIVE) && find_basis (self, &self->looked_on);
	/* what held it is gone, and took it along */
	if (more || (shaken && self->laid.held != 0))
	{
		const guint32 holds = find_holds (self, way);
		const guint32 gone = self->laid.held & ~holds;

		if (more)
			self->laid.held |= holds;

		self->laid.held &= ~gone;
		for (i = 0; i < MIN (way->len, 32u) && gone != 0; i++)
			if ((gone >> i & 1u) != 0)
				return harm_it (self, LRG_WIRING_HARM_CUT, i == 0 ? 0.0 : share_of (way, i, 1.0));
	}
	return 0;
}

static gdouble
dot (const gdouble *a,
     const gdouble *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* How near the segment from @p along @u comes to that from @q along @v, and where on the
 * second that is. */
static gdouble
nearest (const gdouble *p,
         const gdouble *u,
         const gdouble *q,
         const gdouble *v,
         gdouble       *t)
{
	const gdouble w[3] = { p[0] - q[0], p[1] - q[1], p[2] - q[2] };
	const gdouble a = dot (u, u);
	const gdouble b = dot (u, v);
	const gdouble c = dot (v, v);
	const gdouble d = dot (u, w);
	const gdouble e = dot (v, w);
	const gdouble f = a * c - b * b;
	gdouble       s = f > 1e-12 * a * c ? CLAMP ((b * e - c * d) / f, 0.0, 1.0) : 0.0;
	gdouble       apart[3];
	guint         k;

	*t = c > 0.0 ? CLAMP ((b * s + e) / c, 0.0, 1.0) : 0.0;
	s = a > 0.0 ? CLAMP ((b * *t - d) / a, 0.0, 1.0) : 0.0;
	*t = c > 0.0 ? CLAMP ((b * s + e) / c, 0.0, 1.0) : 0.0;
	for (k = 0; k < 3; k++)
		apart[k] = w[k] + s * u[k] - *t * v[k];
	return sqrt (dot (apart, apart));
}

guint
_lrg_wire_strike (LrgWireComponent     *self,
                  const LrgDamageEvent *event)
{
	const LrgWiringPart *is = _lrg_electric_part_get_part (LRG_ELECTRIC_PART_COMPONENT (self));
	g_autoptr(GArray)    way = NULL;
	const gdouble        thick = 1e-3 * sqrt (is->area);
	gdouble              reach = event->radius + thick;
	gdouble              path[3] = { 0.0, 0.0, 0.0 };
	gdouble              best = INFINITY;
	gdouble              where = 0.0;
	gdouble              along = 0.0;
	LrgWiringHarm        harm = LRG_WIRING_HARM_CUT;
	LrgWiringReading     now;
	guint                i;
	guint                k;

	if (!self->breaks || !read_it (self, &now) || (now.harm & LRG_WIRING_HARM_CUT) != 0)
		return 0;
	switch (event->kind)
	{
	case LRG_DAMAGE_KIND_PROJECTILE:
		if (event->energy < BULLET)
			return 0;
		for (k = 0; k < 3; k++)
			path[k] = event->direction[k] * event->length;
		break;
	case LRG_DAMAGE_KIND_EXPLOSION:
		reach = event->radius;
		break;
	case LRG_DAMAGE_KIND_IMPACT:
		if (event->type != LRG_DAMAGE_TYPE_CUT)
		{
			if (event->impulse < HAMMER)
				return 0;
			harm = LRG_WIRING_HARM_SHORT;
		}
		break;
	case LRG_DAMAGE_KIND_CRUSH:
		if (event->force < PRESS)
			return 0;
		harm = LRG_WIRING_HARM_SHORT;
		break;
	case LRG_DAMAGE_KIND_SLICE:
	default:
		break;
	}
	way = find_way (self);
	for (i = 1; i < way->len; i++)
	{
		const gdouble from[3] = { POINT (way, i - 1)->at[0], POINT (way, i - 1)->at[1], POINT (way, i - 1)->at[2] };
		const gdouble v[3] = { (gdouble) POINT (way, i)->at[0] - from[0], (gdouble) POINT (way, i)->at[1] - from[1], (gdouble) POINT (way, i)->at[2] - from[2] };
		gdouble       t = 0.0;
		gdouble       d;

		if (event->kind == LRG_DAMAGE_KIND_SLICE)
		{
			/* where it goes through the plane, if that is within the disc */
			const gdouble w[3] = { event->position[0] - from[0], event->position[1] - from[1], event->position[2] - from[2] };
			const gdouble through = dot (v, event->direction);
			gdouble       off[3];

			t = through != 0.0 ? dot (w, event->direction) / through : -1.0;
			if (!(t >= 0.0 && t <= 1.0))
				continue;
			for (k = 0; k < 3; k++)
				off[k] = t * v[k] - w[k];
			d = sqrt (dot (off, off));
		}
		else
			d = nearest (event->position, path, from, v, &t);
		if (d < best)
		{
			best = d;
			where = share_of (way, i, t);
			along = d;
		}
	}
	if (!(best <= reach) || (event->kind == LRG_DAMAGE_KIND_EXPLOSION && lrg_damage_event_falloff_at (event, along) < BLAST))
		return 0;
	return harm_it (self, harm, where);
}

gboolean
lrg_wire_component_cut (LrgWireComponent *self,
                        const gfloat     *at)
{
	g_autoptr(GArray) way = NULL;
	const gdouble     none[3] = { 0.0, 0.0, 0.0 };
	gdouble           point[3];
	gdouble           best = INFINITY;
	gdouble           where = 0.5;
	guint             harm;
	guint             i;

	g_return_val_if_fail (LRG_IS_WIRE_COMPONENT (self), FALSE);
	g_return_val_if_fail (at != NULL, FALSE);

	if (lrg_electric_part_component_get_wiring (LRG_ELECTRIC_PART_COMPONENT (self)) == NULL || !isfinite (at[0]) || !isfinite (at[1]) || !isfinite (at[2]))
		return FALSE;
	point[0] = at[0];
	point[1] = at[1];
	point[2] = at[2];
	way = find_way (self);
	for (i = 1; i < way->len; i++)
	{
		const gdouble from[3] = { POINT (way, i - 1)->at[0], POINT (way, i - 1)->at[1], POINT (way, i - 1)->at[2] };
		const gdouble v[3] = { (gdouble) POINT (way, i)->at[0] - from[0], (gdouble) POINT (way, i)->at[1] - from[1], (gdouble) POINT (way, i)->at[2] - from[2] };
		gdouble       t;
		const gdouble d = nearest (point, none, from, v, &t);

		if (d < best)
		{
			best = d;
			where = share_of (way, i, t);
		}
	}
	harm = harm_it (self, LRG_WIRING_HARM_CUT, where);
	if (harm != 0)
	{
		g_object_ref (self);
		_lrg_electric_part_harmed (LRG_ELECTRIC_PART_COMPONENT (self), harm);
		g_object_unref (self);
		return TRUE;
	}
	return FALSE;
}

/* ==========================================================================
 * Where its ends are
 * ========================================================================== */

/* What hangs loose of a cable that is cut at a share of its length: from which point of
 * its way, how long, and towards which side it was. */
static gboolean
find_loose (LrgWireComponent *self,
            const GArray     *way,
            gdouble           share,
            gboolean          outlet,
            Point            *from,
            gdouble          *long_,
            gdouble          *side)
{
	gdouble along;
	guint   i;
	guint   k;
	gdouble level;

	i = way->len >= 2 ? find_piece (way, share, &along) : 0;
	if (i == 0)
		return FALSE;
	*from = *POINT (way, outlet ? i : i - 1);
	*long_ = far (POINT (way, i - 1), POINT (way, i)) * (outlet ? 1.0 - along : along) * (1.0 + (gdouble) self->slack);
	for (k = 0; k < 3; k++)
		side[k] = (outlet ? -1.0 : 1.0) * ((gdouble) POINT (way, i)->at[k] - (gdouble) POINT (way, i - 1)->at[k]);
	side[1] = 0.0;
	level = sqrt (dot (side, side));
	for (k = 0; k < 3; k++)
		side[k] = level > 1e-6 ? side[k] / level : k == 0 ? 1.0 : 0.0;
	return TRUE;
}

/* How far under @from there is something; more than 1 km when there is nothing. */
static gdouble
find_floor (LrgWireComponent *self,
            const Point      *from)
{
	LrgWorld3D       *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgDynamicsWorld *physics = world != NULL ? lrg_world3d_get_physics (world) : NULL;
	const gfloat      down[3] = { 0.0f, -1.0f, 0.0f };
	const gfloat      start[3] = { from->at[0], from->at[1] - 0.02f, from->at[2] };
	LrgRayHit         hit;

	if (physics == NULL || !lrg_dynamics_world_raycast (physics, start, down, FAR_DOWN, G_MAXUINT32, G_MAXUINT, &hit))
		return 2.0 * (gdouble) FAR_DOWN;
	return (gdouble) hit.fraction + 0.02;
}

gboolean
lrg_wire_component_get_end (LrgWireComponent *self,
                            gboolean          outlet,
                            gfloat           *out)
{
	g_autoptr(GArray) way = NULL;
	LrgWiringReading  now;
	Point             from;
	gdouble           loose;
	gdouble           side[3];
	gdouble           deep;
	gdouble           rest;

	g_return_val_if_fail (LRG_IS_WIRE_COMPONENT (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	if (!read_it (self, &now) || (now.harm & LRG_WIRING_HARM_CUT) == 0)
		return FALSE;
	way = find_way (self);
	if (!find_loose (self, way, now.where, outlet, &from, &loose, side))
		return FALSE;
	deep = MIN (find_floor (self, &from), loose);
	/* what does not hang lies on the ground, the way it went */
	rest = loose - deep;
	out[0] = (gfloat) ((gdouble) from.at[0] + rest * side[0]);
	out[1] = (gfloat) ((gdouble) from.at[1] - deep);
	out[2] = (gfloat) ((gdouble) from.at[2] + rest * side[2]);
	return TRUE;
}

void
_lrg_wire_get_at (LrgWireComponent *self,
                  gdouble           share,
                  gfloat           *out)
{
	g_autoptr(GArray) way = find_way (self);
	gdouble           along;
	const guint       i = find_piece (way, share, &along);

	if (i > 0)
		between (POINT (way, i - 1), POINT (way, i), along, out);
	else if (way->len > 0)
		memcpy (out, POINT (way, 0)->at, 3 * sizeof (gfloat));
	else
		out[0] = out[1] = out[2] = 0.0f;
}

gdouble
_lrg_wire_get_near (LrgWireComponent *self,
                    const gfloat     *low,
                    gfloat            high,
                    gfloat           *out,
                    gdouble          *share)
{
	g_autoptr(GArray) way = find_way (self);
	gdouble           best = G_MAXDOUBLE;
	guint             i;

	for (i = 1; i < way->len; i++)
	{
		/* nine places of each piece, then between the neighbours of the best */
		gdouble from = 0.0;
		gdouble span = 1.0;
		guint   round;
		guint   k;

		for (round = 0; round < 4; round++)
		{
			gdouble near = G_MAXDOUBLE;
			gdouble at = 0.0;

			for (k = 0; k <= 8; k++)
			{
				const gdouble t = CLAMP (from + span * k / 8.0, 0.0, 1.0);
				gfloat        p[3];
				gdouble       x;
				gdouble       y;
				gdouble       z;
				gdouble       d;

				between (POINT (way, i - 1), POINT (way, i), t, p);
				x = (gdouble) p[0] - (gdouble) low[0];
				y = (gdouble) p[1] - (gdouble) CLAMP (p[1], low[1], high);
				z = (gdouble) p[2] - (gdouble) low[2];
				d = sqrt (x * x + y * y + z * z);
				if (d < near)
				{
					near = d;
					at = t;
				}
			}
			if (near < best)
			{
				best = near;
				between (POINT (way, i - 1), POINT (way, i), at, out);
				*share = share_of (way, i, at);
			}
			from = at - span / 8.0;
			span *= 0.25;
		}
	}
	return best;
}

gdouble
_lrg_wire_get_warmth (LrgWireComponent *self,
                      LrgFireSystem    *fire,
                      LrgAirFlow       *air,
                      gdouble           least)
{
	LrgAirSample sample;
	gdouble      warm = least;
	guint        k;

	for (k = 1; k <= 3; k++)
	{
		gfloat at[3];

		_lrg_wire_get_at (self, 0.25 * k, at);
		if (air != NULL && k == 2 && lrg_air_flow_sample (air, at, &sample) && sample.temperature > 1.0)
			warm = MAX (sample.temperature, warm == least ? 0.0 : warm);
		if (fire != NULL)
		{
			const gdouble there[3] = { at[0], at[1], at[2] };

			warm = MAX (warm, lrg_fire_system_sample_temperature (fire, there));
		}
	}
	return CLAMP (warm, 1.0, 5000.0);
}

/* ==========================================================================
 * What it looks like
 * ========================================================================== */

/* Puts a line through @points, in the space of its entity, to @mesh. */
static void
sweep (LrgEntity3D        *entity,
       const GArray       *points,
       LrgMeshProfile     *profile,
       LrgMeshData       **mesh)
{
	g_autoptr(LrgMeshPath) path = lrg_mesh_path_new (FALSE);
	LrgMeshData           *more;
	guint                  i;

	for (i = 0; i < points->len; i++)
	{
		gfloat local[3];

		if (i > 0 && far (POINT (points, i - 1), POINT (points, i)) < 1e-4)
			continue;
		lrg_entity3d_inverse_transform_point (entity, POINT (points, i)->at, local);
		lrg_mesh_path_add_point (path, local[0], local[1], local[2], FALSE);
	}
	if (lrg_mesh_path_get_n_points (path) < 2)
		return;
	more = lrg_mesh_data_new_sweep (profile, path, TRUE, NULL);
	if (more == NULL)
		return;
	if (*mesh == NULL)
	{
		*mesh = more;
		return;
	}
	lrg_mesh_data_append (*mesh, more, NULL);
	lrg_mesh_data_free (more);
}

/* The points of the bows between those of @way from @first to @last. */
static void
hang_through (LrgWireComponent *self,
              const GArray     *way,
              guint             first,
              guint             last,
              GArray           *out)
{
	guint i;
	guint k;

	if (first < way->len)
		g_array_append_val (out, *POINT (way, first));
	for (i = first + 1; i <= last && i < way->len; i++)
	{
		const Point  *a = POINT (way, i - 1);
		const Point  *b = POINT (way, i);
		const gdouble x = (gdouble) b->at[0] - (gdouble) a->at[0];
		const gdouble z = (gdouble) b->at[2] - (gdouble) a->at[2];
		/* a flat bow that is longer than its chord by the slack; none where it goes
		 * straight up */
		const gdouble deep = far (a, b) > 0.0 ? sqrt (x * x + z * z) * sqrt (0.375 * (gdouble) self->slack) : 0.0;
		const guint   n = deep > 1e-3 ? PIECES : 1u;

		for (k = 1; k <= n; k++)
		{
			const gdouble s = (gdouble) k / (gdouble) n;
			Point         p;

			between (a, b, s, p.at);
			p.at[1] -= (gfloat) (4.0 * deep * s * (1.0 - s));
			g_array_append_val (out, p);
		}
	}
}

static void
drop_ropes (LrgWireComponent *self)
{
	g_clear_object (&self->rope[0]);
	g_clear_object (&self->rope[1]);
	self->still = 0;
}

/* Lets the two ends swing.  Whether one has moved. */
static gboolean
swing (LrgWireComponent *self,
       const GArray     *way,
       gdouble           share,
       gfloat            delta)
{
	gboolean moved = FALSE;
	gfloat   at[3];
	guint    k;

	_lrg_wire_get_at (self, share, at);
	for (k = 0; k < 2; k++)
	{
		Point   from;
		gdouble loose;
		gdouble side[3];
		gfloat  before[3];
		gfloat  after[3];

		if (!find_loose (self, way, share, k == 1, &from, &loose, side) || loose < 0.02)
		{
			g_clear_object (&self->rope[k]);
			continue;
		}
		if (self->rope[k] == NULL)
		{
			const gdouble deep = find_floor (self, &from);

			self->rope[k] = lrg_rope_new (SEGMENTS, (gfloat) loose);
			lrg_rope_set_loose (self->rope[k], TRUE);
			if (deep < (gdouble) FAR_DOWN)
				lrg_rope_set_floor (self->rope[k], TRUE, from.at[1] - (gfloat) deep);
			moved = TRUE;
		}
		lrg_rope_set_anchors (self->rope[k], from.at, at);
		memcpy (before, lrg_rope_get_points (self->rope[k], NULL) + 3 * SEGMENTS, sizeof before);
		lrg_rope_step (self->rope[k], delta);
		memcpy (after, lrg_rope_get_points (self->rope[k], NULL) + 3 * SEGMENTS, sizeof after);
		moved = moved || fabsf (after[0] - before[0]) + fabsf (after[1] - before[1]) + fabsf (after[2] - before[2]) > 2e-4f;
	}
	return moved;
}

/* Draws it when it or what it is fastened to has moved. */
static void
lrg_wire_component_late_update (LrgComponent *component,
                                gfloat        delta)
{
	LrgWireComponent         *self = LRG_WIRE_COMPONENT (component);
	LrgEntity3D              *entity = lrg_component_get_entity (component);
	LrgComponent             *renderer;
	const LrgWiringPart      *is = _lrg_electric_part_get_part (LRG_ELECTRIC_PART_COMPONENT (self));
	g_autoptr(GArray)         way = NULL;
	g_autoptr(LrgMeshProfile) profile = NULL;
	LrgMeshData              *mesh = NULL;
	LrgWiringReading          now;
	Basis                     basis;
	guint                     harm;
	gdouble                   across;
	gdouble                   cut = 0.0;
	gboolean                  same;
	guint                     i;
	gfloat                    in[4][3];

	if (self->done && self->drawn != NULL && self->drawn_area == is->area && find_basis (self, &basis) && is_same_basis (&basis, &self->drawn_on) &&
	    _lrg_wiring_get_harm (basis.wiring, basis.id, &harm, NULL) && (harm & LRG_WIRING_HARM_CUT) == 0)
		return;
	self->done = FALSE;
	renderer = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT) : NULL;
	if (renderer == NULL)
		return;
	way = find_way (self);
	for (i = 0; i < 4; i++)
	{
		const gfloat at[3] = { i == 1 ? 1.0f : 0.0f, i == 2 ? 1.0f : 0.0f, i == 3 ? 1.0f : 0.0f };

		lrg_entity3d_inverse_transform_point (entity, at, in[i]);
	}
	if (read_it (self, &now) && (now.harm & LRG_WIRING_HARM_CUT) != 0)
		cut = now.where;
	same = self->drawn != NULL && self->drawn->len == way->len && self->drawn_area == is->area && way->len > 0 && self->drawn_cut == cut &&
	       memcmp (self->drawn->data, way->data, way->len * sizeof (Point)) == 0 && memcmp (self->drawn_in, in, sizeof in) == 0;
	if (cut == 0.0)
		self->done = find_basis (self, &self->drawn_on);
	if (same && (cut == 0.0 || self->still > 30))
		return;
	if (self->drawn_cut != cut)
		drop_ropes (self);
	if (cut > 0.0 && way->len > 1)
		self->still = swing (self, way, cut, delta) || !same ? 0 : self->still + 1;
	g_clear_pointer (&self->drawn, g_array_unref);
	self->drawn = g_steal_pointer (&way);
	self->drawn_area = is->area;
	self->drawn_cut = cut;
	memcpy (self->drawn_in, in, sizeof in);
	if (self->drawn->len < 2)
		return;
	/* round all its cores with their insulation */
	across = 1e-3 * (2.0 * sqrt (is->area / G_PI) + (is->insulation != NULL && *is->insulation != '\0' ? 1.2 + 0.22 * sqrt (is->area) : 0.0)) *
	         (is->cores < 2 ? 1.0 : 2.15);
	profile = lrg_mesh_profile_new_circle ((gfloat) (0.5 * across), 8);
	for (i = 0; i < 2; i++)
	{
		g_autoptr(GArray) points = g_array_new (FALSE, FALSE, sizeof (Point));
		gdouble           along;
		const guint       piece = cut > 0.0 ? find_piece (self->drawn, cut, &along) : 0;

		if (cut == 0.0)
			hang_through (self, self->drawn, 0, self->drawn->len - 1, points);
		else if (i == 0)
			hang_through (self, self->drawn, 0, piece - 1, points);
		else
			hang_through (self, self->drawn, piece, self->drawn->len - 1, points);
		if (self->rope[i] != NULL)
		{
			const gfloat *swung = lrg_rope_get_points (self->rope[i], NULL);
			guint         k;

			/* the loose end is after the first half and before the second */
			for (k = 1; k <= SEGMENTS; k++)
			{
				Point p;

				memcpy (p.at, swung + 3 * k, sizeof p.at);
				if (i == 0)
					g_array_append_val (points, p);
				else
					g_array_prepend_val (points, p);
			}
		}
		sweep (entity, points, profile, &mesh);
		if (cut == 0.0)
			break;
	}
	if (mesh == NULL)
		return;
	lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (renderer), mesh);
	lrg_mesh_data_free (mesh);
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_wire_component_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	if (prop_id == WIRE_SLACK)
		g_value_set_float (value, LRG_WIRE_COMPONENT (object)->slack);
	else if (prop_id == WIRE_BREAKS)
		g_value_set_boolean (value, LRG_WIRE_COMPONENT (object)->breaks);
	else
		_lrg_electric_part_get_property (object, prop_id, value, pspec);
}

static void
lrg_wire_component_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgWireComponent *self = LRG_WIRE_COMPONENT (object);

	if (prop_id == WIRE_BREAKS)
	{
		self->breaks = g_value_get_boolean (value);
		return;
	}
	if (prop_id != WIRE_SLACK)
	{
		_lrg_electric_part_set_property (object, prop_id, value, pspec);
		return;
	}
	if (!isfinite (g_value_get_float (value)))
		return;
	self->slack = g_value_get_float (value);
	g_clear_pointer (&self->drawn, g_array_unref);
	_lrg_electric_part_changed (LRG_ELECTRIC_PART_COMPONENT (self));
}

static void
lrg_wire_component_finalize (GObject *object)
{
	drop_ropes (LRG_WIRE_COMPONENT (object));
	g_clear_pointer (&LRG_WIRE_COMPONENT (object)->drawn, g_array_unref);
	G_OBJECT_CLASS (lrg_wire_component_parent_class)->finalize (object);
}

static void
lrg_wire_component_class_init (LrgWireComponentClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	_lrg_electric_part_install (object_class, LRG_WIRING_KIND_CABLE,
	                            ELECTRIC_CLOSED | ELECTRIC_LENGTH | ELECTRIC_AREA | ELECTRIC_CORES | ELECTRIC_STUFF | ELECTRIC_COOLING);
	object_class->get_property = lrg_wire_component_get_property;
	object_class->set_property = lrg_wire_component_set_property;
	object_class->finalize = lrg_wire_component_finalize;
	LRG_COMPONENT_CLASS (klass)->late_update = lrg_wire_component_late_update;
	LRG_ELECTRIC_PART_COMPONENT_CLASS (klass)->describe = lrg_wire_component_describe;

	/**
	 * LrgWireComponent:slack:
	 *
	 * How much longer it is than the way it goes; by that it hangs through between
	 * two points. 0 is taut.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, WIRE_SLACK,
	                                 g_param_spec_float ("slack", NULL, "Longer than its way by this share", 0.0f, 1.0f, 0.01f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
	/**
	 * LrgWireComponent:breaks:
	 *
	 * Whether blows, bullets, blades and blasts of the level break it, whether it
	 * tears when what it is fastened to moves away, and is torn off with what it is
	 * fastened to when that breaks. Too much current breaks it always.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, WIRE_BREAKS,
	                                 g_param_spec_boolean ("breaks", NULL, "Whether blows and pulls break it", TRUE, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
}

static void
lrg_wire_component_init (LrgWireComponent *self)
{
	_lrg_electric_part_begin (LRG_ELECTRIC_PART_COMPONENT (self), LRG_WIRING_KIND_CABLE);
	_lrg_electric_part_get_part (LRG_ELECTRIC_PART_COMPONENT (self))->length = 0.0;
	self->slack = 0.01f;
	self->breaks = TRUE;
}

LrgWireComponent *
lrg_wire_component_new (const gchar *from,
                        const gchar *to)
{
	return g_object_new (LRG_TYPE_WIRE_COMPONENT, "from", from, "to", to, NULL);
}
