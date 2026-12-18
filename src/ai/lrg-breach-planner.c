/* lrg-breach-planner.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The breach planner: corridor tracing against destructible bounds, the
 * cost of opening each obstacle and the choice between walking round and
 * going through. See lrg-breach-planner.h for the model.
 *
 * Everything here is simulation code: no clock, no random numbers, no
 * hash-table order (obstacles come from lrg_destruction_world_query_box()
 * in registration order) and no libm transcendentals (sqrt and ceil are
 * exactly rounded and the same on every machine).
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-breach-planner.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_AI
#include "../lrg-log.h"

/* a segment shorter than this has no direction */
#define TINY_LENGTH (1.0e-9)
/* a direction component smaller than this is parallel to the slab */
#define TINY_SLOPE (1.0e-12)
/* more hits than this is "cannot be opened" */
#define MAX_HITS (1.0e6)
/* how far in front of the surface a projectile starts, beyond its radius */
#define SHOT_STANDOFF (0.25)

G_DEFINE_BOXED_TYPE (LrgBreachAttacker, lrg_breach_attacker, lrg_breach_attacker_copy,
                     lrg_breach_attacker_free)
G_DEFINE_BOXED_TYPE (LrgBreachCandidate, lrg_breach_candidate, lrg_breach_candidate_copy,
                     lrg_breach_candidate_free)
G_DEFINE_BOXED_TYPE (LrgBreachPlan, lrg_breach_plan, lrg_breach_plan_copy, lrg_breach_plan_free)

/* one obstacle on a route, with what it costs */
typedef struct
{
	LrgDestructible *destructible;
	gdouble          point[3];
	gdouble          direction[3];
	gdouble          thickness;
	gdouble          plug;
	gdouble          need;
	gdouble          per_hit;
	guint            hits;
} RouteObstacle;

/* a route: one or two straight legs and everything they cross */
typedef struct
{
	RouteObstacle obstacles[LRG_BREACH_MAX_OBSTACLES];
	guint         n;
	gboolean      passable;   /* every obstacle can be opened, none too many */
	gdouble       length;     /* metres walked */
	guint         total_hits;
	gdouble       time;       /* walking + hitting; only when passable */
} Route;

/* ==========================================================================
 * Small vector helpers
 * ========================================================================== */

static gboolean
finite3 (const gdouble *v)
{
	return isfinite (v[0]) && isfinite (v[1]) && isfinite (v[2]);
}

static gdouble
length3 (const gdouble *v)
{
	return sqrt (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

/* segment_box:
 * The slab test: the part [t0, t1] of the segment @from + t * @delta
 * (t in 0 .. 1) that lies inside the box @lo .. @hi grown by @grow on
 * the first @axes axes. Touching counts as inside. */
static gboolean
segment_box (const gdouble *from,
             const gdouble *delta,
             const gdouble *lo,
             const gdouble *hi,
             guint          axes,
             gdouble        grow,
             gdouble       *t0,
             gdouble       *t1)
{
	gdouble a = 0.0;
	gdouble b = 1.0;
	guint   k;

	for (k = 0; k < axes; k++)
	{
		gdouble mn = lo[k] - grow;
		gdouble mx = hi[k] + grow;

		if (fabs (delta[k]) < TINY_SLOPE)
		{
			/* parallel to this pair of faces: in or out for the whole length */
			if (from[k] < mn || from[k] > mx)
				return FALSE;
		}
		else
		{
			gdouble ta = (mn - from[k]) / delta[k];
			gdouble tb = (mx - from[k]) / delta[k];

			if (ta > tb)
			{
				gdouble swap = ta;

				ta = tb;
				tb = swap;
			}
			if (ta > a)
				a = ta;
			if (tb < b)
				b = tb;
			if (a > b)
				return FALSE;
		}
	}
	*t0 = a;
	*t1 = b;
	return TRUE;
}

/* standing_box:
 * The bounds of a destructible that can block: not destroyed, with a
 * box that is not inside out. @axes is 2 for a 2D destructible. */
static gboolean
standing_box (LrgDestructible *d,
              gdouble         *lo,
              gdouble         *hi,
              guint           *axes)
{
	guint k;

	if (lrg_destructible_get_state (d) == LRG_DESTRUCTIBLE_STATE_DESTROYED)
		return FALSE;
	lrg_destructible_get_bounds (d, lo, hi);
	*axes = lrg_destructible_get_dimension (d) == LRG_DESTRUCTION_DIMENSION_2D ? 2 : 3;
	for (k = 0; k < *axes; k++)
	{
		if (!isfinite (lo[k]) || !isfinite (hi[k]) || lo[k] > hi[k])
			return FALSE;
	}
	return TRUE;
}

/* segment_query:
 * The destructibles whose index box overlaps the segment's box grown by
 * @grow, in registration order. The array is the world's (one
 * allocation per query; the planner makes none of its own besides its
 * results). */
static GPtrArray *
segment_query (LrgDestructionWorld *world,
               const gdouble       *from,
               const gdouble       *to,
               gdouble              grow)
{
	gdouble mn[3];
	gdouble mx[3];
	guint   k;

	for (k = 0; k < 3; k++)
	{
		mn[k] = MIN (from[k], to[k]) - grow;
		mx[k] = MAX (from[k], to[k]) + grow;
	}
	return lrg_destruction_world_query_box (world, mn, mx);
}

/* ==========================================================================
 * Boxed types
 * ========================================================================== */

LrgBreachAttacker *
lrg_breach_attacker_new (LrgDamageKind kind,
                         LrgDamageType type,
                         gdouble       energy,
                         gdouble       radius,
                         gdouble       hits_per_second)
{
	LrgBreachAttacker *self = g_new0 (LrgBreachAttacker, 1);

	self->kind = kind;
	self->type = type;
	/* the falloffs lrg_damage_event_new_impact() and friends use */
	switch (kind)
	{
	case LRG_DAMAGE_KIND_IMPACT:
		self->falloff = LRG_DAMAGE_FALLOFF_QUADRATIC;
		break;
	case LRG_DAMAGE_KIND_EXPLOSION:
		self->falloff = LRG_DAMAGE_FALLOFF_INVERSE_SQUARE;
		/* the momentum a 1 kg piece gets from the energy: sqrt (2 E m) */
		if (isfinite (energy) && energy > 0.0)
			self->impulse = sqrt (2.0 * energy);
		break;
	case LRG_DAMAGE_KIND_PROJECTILE:
	case LRG_DAMAGE_KIND_CRUSH:
	case LRG_DAMAGE_KIND_SLICE:
	default:
		self->falloff = LRG_DAMAGE_FALLOFF_CONSTANT;
		break;
	}
	self->energy = energy;
	self->radius = radius;
	self->hits_per_second = hits_per_second;
	self->walk_speed = 1.4;
	self->corridor_radius = 0.4;
	return self;
}

LrgBreachAttacker *
lrg_breach_attacker_copy (const LrgBreachAttacker *self)
{
	g_return_val_if_fail (self != NULL, NULL);

	return (LrgBreachAttacker *) g_memdup2 (self, sizeof (LrgBreachAttacker));
}

void
lrg_breach_attacker_free (LrgBreachAttacker *self)
{
	g_free (self);
}

gboolean
lrg_breach_attacker_validate (const LrgBreachAttacker  *self,
                              GError                  **error)
{
	const gchar *bad = NULL;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if ((guint) self->kind > LRG_DAMAGE_KIND_SLICE)
		bad = "kind";
	else if ((guint) self->type >= LRG_DAMAGE_TYPE_COUNT)
		bad = "type";
	else if ((guint) self->falloff > LRG_DAMAGE_FALLOFF_INVERSE_SQUARE)
		bad = "falloff";
	else if (!isfinite (self->energy) || self->energy <= 0.0)
		bad = "energy";
	else if (!isfinite (self->impulse) || self->impulse < 0.0)
		bad = "impulse";
	else if (!isfinite (self->radius) || self->radius <= 0.0)
		bad = "radius";
	else if (!isfinite (self->hits_per_second) || self->hits_per_second <= 0.0)
		bad = "hits_per_second";
	else if (!isfinite (self->walk_speed) || self->walk_speed <= 0.0)
		bad = "walk_speed";
	else if (!isfinite (self->corridor_radius) || self->corridor_radius < 0.0)
		bad = "corridor_radius";
	else if (!isfinite (self->detour) || self->detour < 0.0)
		bad = "detour";

	if (bad != NULL)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		             "breach attacker: %s is out of range", bad);
		return FALSE;
	}
	return TRUE;
}

LrgBreachCandidate *
lrg_breach_candidate_copy (const LrgBreachCandidate *self)
{
	LrgBreachCandidate *copy;

	g_return_val_if_fail (self != NULL, NULL);

	copy = (LrgBreachCandidate *) g_memdup2 (self, sizeof (LrgBreachCandidate));
	copy->obstacle_id = g_strdup (self->obstacle_id);
	return copy;
}

void
lrg_breach_candidate_free (LrgBreachCandidate *self)
{
	if (self == NULL)
		return;
	g_free (self->obstacle_id);
	g_free (self);
}

LrgBreachPlan *
lrg_breach_plan_copy (const LrgBreachPlan *self)
{
	LrgBreachPlan *copy;

	g_return_val_if_fail (self != NULL, NULL);

	copy = (LrgBreachPlan *) g_memdup2 (self, sizeof (LrgBreachPlan));
	copy->obstacle_id = g_strdup (self->obstacle_id);
	return copy;
}

void
lrg_breach_plan_free (LrgBreachPlan *self)
{
	if (self == NULL)
		return;
	g_free (self->obstacle_id);
	g_free (self);
}

gdouble
lrg_breach_state_factor (LrgDestructibleState state)
{
	switch (state)
	{
	case LRG_DESTRUCTIBLE_STATE_INTACT:
		return 1.0;
	case LRG_DESTRUCTIBLE_STATE_DAMAGED:
		return LRG_BREACH_STATE_FACTOR_DAMAGED;
	case LRG_DESTRUCTIBLE_STATE_BROKEN:
		return LRG_BREACH_STATE_FACTOR_BROKEN;
	case LRG_DESTRUCTIBLE_STATE_DESTROYED:
	default:
		return 0.0;
	}
}

/* ==========================================================================
 * The event of one hit
 * ========================================================================== */

/* build_event:
 * One hit of @attacker at @point travelling along the unit @direction
 * through @thickness metres of obstacle. FALSE when the result would not
 * be a valid event (no direction for a kind that needs one). */
static gboolean
build_event (const LrgBreachAttacker *attacker,
             const gdouble           *point,
             const gdouble           *direction,
             gdouble                  thickness,
             guint                    shot,
             LrgDamageEvent          *event)
{
	gboolean has_direction = length3 (direction) > 0.5;
	guint    k;

	memset (event, 0, sizeof (*event));
	event->kind = attacker->kind;
	event->type = attacker->type;
	event->falloff = attacker->falloff;
	event->radius = attacker->radius;
	event->energy = attacker->energy;
	event->impulse = attacker->impulse;
	event->instigator = attacker->instigator;
	/* a different, reproducible seed for every shot of every attacker */
	event->seed = (((guint64) shot + 1u) * G_GUINT64_CONSTANT (0x9e3779b97f4a7c15)) ^ attacker->instigator;
	memcpy (event->position, point, sizeof (event->position));

	if (has_direction)
		memcpy (event->direction, direction, sizeof (event->direction));
	else if (attacker->kind != LRG_DAMAGE_KIND_EXPLOSION)
		return FALSE;   /* an explosion may have no direction; nothing else may */

	if (attacker->kind == LRG_DAMAGE_KIND_PROJECTILE)
	{
		/* start in front of the surface and fly through the obstacle and
		 * as far beyond, so the whole crossed thickness lies on the
		 * flight segment the falloff is measured from */
		gdouble standoff = attacker->radius + SHOT_STANDOFF;

		for (k = 0; k < 3; k++)
			event->position[k] = point[k] - direction[k] * standoff;
		event->length = thickness + 2.0 * standoff;
	}
	return lrg_damage_event_validate (event, NULL);
}

gboolean
lrg_breach_plan_make_event (const LrgBreachPlan     *self,
                            const LrgBreachAttacker *attacker,
                            guint                    shot,
                            LrgDamageEvent          *event)
{
	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (attacker != NULL, FALSE);
	g_return_val_if_fail (event != NULL, FALSE);

	if (self->decision != LRG_BREACH_DECISION_BREACH || !lrg_breach_attacker_validate (attacker, NULL))
		return FALSE;
	return build_event (attacker, self->point, self->direction, self->thickness, shot, event);
}

/* ==========================================================================
 * Tracing
 * ========================================================================== */

/* cross_one:
 * Whether the corridor @from -> @from + @delta (length @len, half width
 * @radius) crosses @d, and where. */
static gboolean
cross_one (LrgDestructible   *d,
           const gdouble     *from,
           const gdouble     *delta,
           gdouble            len,
           gdouble            radius,
           LrgBreachCrossing *out)
{
	gdouble lo[3];
	gdouble hi[3];
	gdouble t0;
	gdouble t1;
	gdouble u0;
	gdouble u1;
	guint   axes;
	guint   k;

	if (!standing_box (d, lo, hi, &axes))
		return FALSE;
	/* the corridor: the centre line against the box grown by the radius */
	if (!segment_box (from, delta, lo, hi, axes, radius, &t0, &t1))
		return FALSE;

	out->destructible = d;
	for (k = 0; k < 3; k++)
		out->direction[k] = len > TINY_LENGTH ? delta[k] / len : 0.0;

	if (segment_box (from, delta, lo, hi, axes, 0.0, &u0, &u1))
	{
		/* the centre line itself goes through: enter at u0, leave at u1 */
		for (k = 0; k < 3; k++)
			out->point[k] = from[k] + delta[k] * u0;
		out->distance = u0 * len;
		out->thickness = (u1 - u0) * len;
	}
	else
	{
		/* a graze: only the corridor's width touches the box. The place
		 * to hit is the box point nearest to where the corridor reaches
		 * it; what is in the way is at least the box's thinnest side */
		gdouble thin = G_MAXDOUBLE;

		for (k = 0; k < 3; k++)
		{
			out->point[k] = from[k] + delta[k] * t0;
			if (k < axes)
			{
				out->point[k] = CLAMP (out->point[k], lo[k], hi[k]);
				thin = MIN (thin, hi[k] - lo[k]);
			}
		}
		out->distance = t0 * len;
		out->thickness = thin;
	}
	return TRUE;
}

guint
lrg_breach_planner_trace (LrgDestructionWorld *world,
                          const gdouble       *from,
                          const gdouble       *to,
                          gdouble              radius,
                          LrgBreachCrossing   *crossings,
                          guint                max_crossings)
{
	g_autoptr(GPtrArray) near = NULL;
	gdouble              delta[3];
	gdouble              len;
	guint                stored = 0;
	guint                count = 0;
	guint                i;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (world), 0);
	g_return_val_if_fail (from != NULL && to != NULL, 0);
	g_return_val_if_fail (crossings != NULL || max_crossings == 0, 0);

	if (!finite3 (from) || !finite3 (to) || !isfinite (radius) || radius < 0.0)
		return 0;

	delta[0] = to[0] - from[0];
	delta[1] = to[1] - from[1];
	delta[2] = to[2] - from[2];
	len = length3 (delta);

	near = segment_query (world, from, to, radius);
	for (i = 0; i < near->len; i++)
	{
		LrgBreachCrossing c;
		guint             at;

		if (!cross_one (LRG_DESTRUCTIBLE (g_ptr_array_index (near, i)), from, delta, len, radius, &c))
			continue;
		count++;

		/* insertion sort by distance; a later obstacle at the same
		 * distance goes after the earlier one (registration order) */
		at = stored;
		while (at > 0 && crossings[at - 1].distance > c.distance)
			at--;
		if (at >= max_crossings)
			continue;   /* farther than everything kept and no room */
		if (stored < max_crossings)
			stored++;
		if (stored - 1 > at)
			memmove (&crossings[at + 1], &crossings[at], (stored - 1 - at) * sizeof (LrgBreachCrossing));
		crossings[at] = c;
	}
	return count;
}

/* ==========================================================================
 * Costs
 * ========================================================================== */

/* cost_obstacle:
 * Fills the plug, need, per-hit damage and hits of one obstacle on a
 * route. Returns FALSE when the attacker cannot open it.
 *
 * The model. To pass, the attacker needs a hole of its weapon's radius r
 * through the thickness t in the way: a cylinder of volume pi r^2 t (in
 * 2D a strip of area 2 r t), never more than the obstacle's whole box.
 * Breaking a volume V of a material takes toughness * V of effective
 * damage (lrg_destruction_material_health_for_volume()); a destructible
 * that is already damaged or broken has a fixed share of that left
 * (lrg_breach_state_factor()). One hit placed on the surface delivers
 * its energy there (lrg_damage_event_energy_at() at the hit point: the
 * falloff at distance 0), which the material turns into effective damage
 * (lrg_destruction_material_effective_damage(): the type's multiplier,
 * minus the hardness). Hits = need / per hit, rounded up. */
static gboolean
cost_obstacle (RouteObstacle           *o,
               const LrgBreachAttacker *attacker)
{
	LrgDestructionMaterial *material = lrg_destructible_get_material (o->destructible);
	LrgDamageEvent          event;
	gdouble                 lo[3];
	gdouble                 hi[3];
	gdouble                 whole;
	gdouble                 ratio;

	o->plug = 0.0;
	o->need = 0.0;
	o->per_hit = 0.0;
	o->hits = 0;

	lrg_destructible_get_bounds (o->destructible, lo, hi);
	if (lrg_destructible_get_dimension (o->destructible) == LRG_DESTRUCTION_DIMENSION_2D)
	{
		whole = (hi[0] - lo[0]) * (hi[1] - lo[1]);
		o->plug = 2.0 * attacker->radius * o->thickness;
	}
	else
	{
		whole = (hi[0] - lo[0]) * (hi[1] - lo[1]) * (hi[2] - lo[2]);
		o->plug = G_PI * attacker->radius * attacker->radius * o->thickness;
	}
	if (o->plug > whole)
		o->plug = whole;

	/* without a material nothing says how tough it is: not a breach site */
	if (material == NULL)
		return FALSE;
	o->need = lrg_destruction_material_health_for_volume (material, o->plug) *
	          lrg_breach_state_factor (lrg_destructible_get_state (o->destructible));

	if (!build_event (attacker, o->point, o->direction, o->thickness, 0, &event))
		return FALSE;
	o->per_hit = lrg_destruction_material_effective_damage (material, attacker->type,
	                                                         lrg_damage_event_energy_at (&event, o->point));
	if (o->per_hit <= 0.0)
		return FALSE;   /* below the hardness, or the material is immune */

	ratio = o->need / o->per_hit;
	if (!isfinite (ratio) || ratio > MAX_HITS)
		return FALSE;
	/* even a paper wall takes one hit */
	o->hits = MAX (1u, (guint) ceil (ratio));
	return TRUE;
}

/* route_add_leg:
 * Adds what the leg @a -> @b crosses to @route. An obstacle met on an
 * earlier leg (the one a detour goes through the middle of) gets the new
 * thickness on top. */
static void
route_add_leg (Route               *route,
               LrgDestructionWorld *world,
               const gdouble       *a,
               const gdouble       *b,
               gdouble              radius)
{
	LrgBreachCrossing crossings[LRG_BREACH_MAX_OBSTACLES];
	gdouble           d[3];
	guint             count;
	guint             i;
	guint             j;

	d[0] = b[0] - a[0];
	d[1] = b[1] - a[1];
	d[2] = b[2] - a[2];
	route->length += length3 (d);

	count = lrg_breach_planner_trace (world, a, b, radius, crossings, LRG_BREACH_MAX_OBSTACLES);
	if (count > LRG_BREACH_MAX_OBSTACLES)
	{
		route->passable = FALSE;
		count = LRG_BREACH_MAX_OBSTACLES;
	}
	for (i = 0; i < count; i++)
	{
		for (j = 0; j < route->n; j++)
		{
			if (route->obstacles[j].destructible == crossings[i].destructible)
				break;
		}
		if (j < route->n)
		{
			route->obstacles[j].thickness += crossings[i].thickness;
			continue;
		}
		if (route->n == LRG_BREACH_MAX_OBSTACLES)
		{
			route->passable = FALSE;
			continue;
		}
		route->obstacles[j].destructible = crossings[i].destructible;
		memcpy (route->obstacles[j].point, crossings[i].point, sizeof (crossings[i].point));
		memcpy (route->obstacles[j].direction, crossings[i].direction, sizeof (crossings[i].direction));
		route->obstacles[j].thickness = crossings[i].thickness;
		route->n++;
	}
}

/* route_build:
 * The route @start -> @via -> @goal (@via may be NULL for the straight
 * line) with every obstacle costed. */
static void
route_build (Route                   *route,
             LrgDestructionWorld     *world,
             const gdouble           *start,
             const gdouble           *via,
             const gdouble           *goal,
             const LrgBreachAttacker *attacker)
{
	guint i;

	memset (route, 0, sizeof (*route));
	route->passable = TRUE;
	if (via != NULL)
	{
		route_add_leg (route, world, start, via, attacker->corridor_radius);
		route_add_leg (route, world, via, goal, attacker->corridor_radius);
	}
	else
		route_add_leg (route, world, start, goal, attacker->corridor_radius);

	/* cost every obstacle even when one is impassable: overlays show them */
	for (i = 0; i < route->n; i++)
	{
		if (!cost_obstacle (&route->obstacles[i], attacker))
			route->passable = FALSE;
		route->total_hits += route->obstacles[i].hits;
	}
	route->time = route->length / attacker->walk_speed +
	              (gdouble) route->total_hits / attacker->hits_per_second;
}

/* via_point:
 * Where a detour goes through @d: the middle of its box, at the height
 * the attacker walks at (its own Y, kept inside the box; Y is up). A 2D
 * destructible lives in the XY plane: its middle, at the attacker's Z. */
static void
via_point (LrgDestructible *d,
           const gdouble   *start,
           gdouble         *via)
{
	gdouble lo[3];
	gdouble hi[3];

	lrg_destructible_get_bounds (d, lo, hi);
	via[0] = 0.5 * (lo[0] + hi[0]);
	if (lrg_destructible_get_dimension (d) == LRG_DESTRUCTION_DIMENSION_2D)
	{
		via[1] = 0.5 * (lo[1] + hi[1]);
		via[2] = start[2];
	}
	else
	{
		via[1] = CLAMP (start[1], lo[1], hi[1]);
		via[2] = 0.5 * (lo[2] + hi[2]);
	}
}

/* near_corridor:
 * Whether a standing @d lies within @reach of the segment. */
static gboolean
near_corridor (LrgDestructible *d,
               const gdouble   *start,
               const gdouble   *delta,
               gdouble          reach)
{
	gdouble lo[3];
	gdouble hi[3];
	gdouble t0;
	gdouble t1;
	guint   axes;

	return standing_box (d, lo, hi, &axes) && segment_box (start, delta, lo, hi, axes, reach, &t0, &t1);
}

/* check_arguments:
 * The shared argument checks of the two entry points. */
static gboolean
check_arguments (const gdouble            *start,
                 const gdouble            *goal,
                 const LrgBreachAttacker  *attacker,
                 GError                  **error)
{
	if (!finite3 (start) || !finite3 (goal))
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "breach planner: start and goal must be finite");
		return FALSE;
	}
	return lrg_breach_attacker_validate (attacker, error);
}

/* route_find:
 * The index of @d on @route, or the route's count. */
static guint
route_find (const Route     *route,
            LrgDestructible *d)
{
	guint i;

	for (i = 0; i < route->n; i++)
	{
		if (route->obstacles[i].destructible == d)
			break;
	}
	return i;
}

GPtrArray *
lrg_breach_planner_candidates (LrgDestructionWorld      *world,
                               const gdouble            *start,
                               const gdouble            *goal,
                               const LrgBreachAttacker  *attacker,
                               GError                  **error)
{
	g_autoptr(GPtrArray) near = NULL;
	GPtrArray           *out;
	Route                direct;
	gdouble              delta[3];
	gdouble              reach;
	guint                i;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (world), NULL);
	g_return_val_if_fail (start != NULL && goal != NULL && attacker != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!check_arguments (start, goal, attacker, error))
		return NULL;

	delta[0] = goal[0] - start[0];
	delta[1] = goal[1] - start[1];
	delta[2] = goal[2] - start[2];
	reach = attacker->corridor_radius + attacker->detour;

	route_build (&direct, world, start, NULL, goal, attacker);
	out = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_breach_candidate_free);
	near = segment_query (world, start, goal, reach);
	for (i = 0; i < near->len; i++)
	{
		LrgDestructible    *d = LRG_DESTRUCTIBLE (g_ptr_array_index (near, i));
		LrgBreachCandidate *c;
		const RouteObstacle *o;
		Route               detour;
		const Route        *route = &direct;
		guint               at;

		if (!near_corridor (d, start, delta, reach))
			continue;
		/* with a detour allowed, the route through this obstacle's
		 * middle; without, the straight line (it is on it) */
		if (attacker->detour > 0.0)
		{
			gdouble via[3];

			via_point (d, start, via);
			route_build (&detour, world, start, via, goal, attacker);
			route = &detour;
		}
		at = route_find (route, d);
		if (at == route->n)
			continue;   /* its route does not cross it after all (too many obstacles) */
		o = &route->obstacles[at];

		c = g_new0 (LrgBreachCandidate, 1);
		c->obstacle_id = g_strdup (lrg_destructible_get_destructible_id (d));
		memcpy (c->point, o->point, sizeof (c->point));
		memcpy (c->direction, o->direction, sizeof (c->direction));
		c->thickness = o->thickness;
		c->on_direct_line = route_find (&direct, d) < direct.n;
		c->passable = route->passable;
		c->energy_needed = o->need;
		c->damage_per_hit = o->per_hit;
		c->hits = o->hits;
		c->time = (gdouble) o->hits / attacker->hits_per_second;
		c->route_obstacles = route->n;
		c->route_hits = route->total_hits;
		c->route_time = route->passable ? route->time : -1.0;
		g_ptr_array_add (out, c);
	}
	return out;
}

LrgBreachPlan *
lrg_breach_planner_plan (LrgDestructionWorld      *world,
                         const gdouble            *start,
                         const gdouble            *goal,
                         const LrgBreachAttacker  *attacker,
                         gdouble                   around_length,
                         GError                  **error)
{
	LrgBreachPlan *plan;
	Route          best;
	Route          route;
	gboolean       have_best = FALSE;
	gdouble        best_via[3];
	gdouble        delta[3];

	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (world), NULL);
	g_return_val_if_fail (start != NULL && goal != NULL && attacker != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!check_arguments (start, goal, attacker, error))
		return NULL;
	if (isnan (around_length))
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "breach planner: the walking path length is not a number");
		return NULL;
	}

	delta[0] = goal[0] - start[0];
	delta[1] = goal[1] - start[1];
	delta[2] = goal[2] - start[2];

	plan = g_new0 (LrgBreachPlan, 1);
	plan->straight_length = length3 (delta);
	/* a negative or infinite length: there is no way round */
	plan->around_time = around_length >= 0.0 && isfinite (around_length) ? around_length / attacker->walk_speed : -1.0;
	plan->breach_time = -1.0;
	memcpy (plan->via, goal, sizeof (plan->via));

	/* the straight line first: it wins ties */
	route_build (&route, world, start, NULL, goal, attacker);
	if (route.n == 0)
	{
		plan->decision = LRG_BREACH_DECISION_CLEAR;
		plan->breach_time = route.time;
		return plan;
	}
	if (route.passable)
	{
		best = route;
		memcpy (best_via, goal, sizeof (best_via));
		have_best = TRUE;
	}

	/* then a detour through every obstacle near enough, in registration
	 * order; only a strictly quicker route replaces the best */
	if (attacker->detour > 0.0)
	{
		g_autoptr(GPtrArray) near = NULL;
		gdouble              reach = attacker->corridor_radius + attacker->detour;
		guint                i;

		near = segment_query (world, start, goal, reach);
		for (i = 0; i < near->len; i++)
		{
			LrgDestructible *d = LRG_DESTRUCTIBLE (g_ptr_array_index (near, i));
			gdouble          via[3];

			if (!near_corridor (d, start, delta, reach))
				continue;
			via_point (d, start, via);
			route_build (&route, world, start, via, goal, attacker);
			if (!route.passable || route.n == 0)
				continue;
			if (!have_best || route.time < best.time)
			{
				best = route;
				memcpy (best_via, via, sizeof (best_via));
				have_best = TRUE;
			}
		}
	}

	if (have_best)
	{
		const RouteObstacle *o = &best.obstacles[0];

		/* obstacles are stored in the order the route meets them: the
		 * first one is the one to open now */
		plan->obstacle_id = g_strdup (lrg_destructible_get_destructible_id (o->destructible));
		memcpy (plan->point, o->point, sizeof (plan->point));
		memcpy (plan->direction, o->direction, sizeof (plan->direction));
		memcpy (plan->via, best_via, sizeof (plan->via));
		plan->thickness = o->thickness;
		plan->plug_volume = o->plug;
		plan->energy_needed = o->need;
		plan->damage_per_hit = o->per_hit;
		plan->hits = o->hits;
		plan->route_obstacles = best.n;
		plan->total_hits = best.total_hits;
		plan->breach_time = best.time;
	}

	/* walking round wins when it is no slower: no ammunition, no noise */
	if (plan->around_time >= 0.0 && (!have_best || plan->around_time <= plan->breach_time))
		plan->decision = LRG_BREACH_DECISION_GO_AROUND;
	else if (have_best)
		plan->decision = LRG_BREACH_DECISION_BREACH;
	else
		plan->decision = LRG_BREACH_DECISION_IMPOSSIBLE;

	if (plan->decision != LRG_BREACH_DECISION_BREACH)
		lrg_debug (LRG_LOG_DOMAIN_AI, "breach planner: decision %d (around %.2f s, breach %.2f s)",
		           (gint) plan->decision, plan->around_time, plan->breach_time);
	return plan;
}
