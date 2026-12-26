/* lrg-strike-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Two things of a level strike each other.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-math3d.h"
#include "../physics/lrg-contact-solver.h"
#include "../physics/lrg-dynamics-private.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "lrg-driven-component.h"
#include "lrg-failure-coupling-private.h"
#include "lrg-made-of.h"
#include "lrg-make-level-private.h"
#include "lrg-strike-level-private.h"
#include "lrg-strike-private.h"
#include "lrg-substance-library.h"
#include "lrg-substance-parts.h"

/* ==========================================================================
 * Whether
 * ========================================================================== */

gboolean
lrg_strike_is_on (LrgEntity3D *first,
                  LrgEntity3D *second)
{
	LrgSubstanceSwitch a;
	LrgSubstanceSwitch b;

	g_return_val_if_fail (LRG_IS_ENTITY3D (first) && LRG_IS_ENTITY3D (second), FALSE);
	a = lrg_substance_part_get_state (G_OBJECT (first), STRIKE_PART);
	b = lrg_substance_part_get_state (G_OBJECT (second), STRIKE_PART);
	return (a == LRG_SUBSTANCE_SWITCH_ON && b != LRG_SUBSTANCE_SWITCH_OFF) || (b == LRG_SUBSTANCE_SWITCH_ON && a != LRG_SUBSTANCE_SWITCH_OFF);
}

/* ==========================================================================
 * Who
 * ========================================================================== */

/* kg behind @point along @way, as a body that nothing holds has it; 0: it does not move */
static gdouble
mass_behind (LrgDynamicsWorld *dynamics,
             guint             body,
             const gfloat     *point,
             const gfloat     *way)
{
	LrgDynamicsBodyKind kind = LRG_DYNAMICS_BODY_STATIC;
	LrgSolverBody       it;
	gdouble             arm[3];
	gdouble             across[3];
	gdouble             light;
	guint               i;
	guint               k;

	if (!lrg_dynamics_world_get_body_kind (dynamics, body, &kind, NULL) || kind != LRG_DYNAMICS_BODY_DYNAMIC || !lrg_dynamics_world_get_solver_body (dynamics, body, &it, NULL))
		return 0.0;
	/* position is that of its centre of mass */
	for (k = 0; k < 3; k++)
		arm[k] = (gdouble) point[k] - it.position[k];
	for (k = 0; k < 3; k++)
		across[k] = arm[(k + 1u) % 3u] * way[(k + 2u) % 3u] - arm[(k + 2u) % 3u] * way[(k + 1u) % 3u];
	light = it.inv_mass;
	for (i = 0; i < 3; i++)
		for (k = 0; k < 3; k++)
			light += across[i] * it.inv_inertia[3u * i + k] * across[k];
	return light > 0.0 ? 1.0 / light : 0.0;
}

void
_lrg_strike_get_speed_at (LrgDynamicsWorld *dynamics,
                          guint             body,
                          const gfloat     *point,
                          gdouble          *out)
{
	LrgSolverBody it;
	guint         k;

	out[0] = out[1] = out[2] = 0.0;
	if (!lrg_dynamics_world_get_solver_body (dynamics, body, &it, NULL))
		return;
	for (k = 0; k < 3; k++)
	{
		const guint a = (k + 1u) % 3u;
		const guint b = (k + 2u) % 3u;

		out[k] = it.linear_velocity[k] + (gdouble) it.angular_velocity[a] * (point[b] - it.position[b]) - (gdouble) it.angular_velocity[b] * (point[a] - it.position[a]);
	}
}

/* Its shape where it is touched, from its collider.  @way: unit, what comes at it goes
 * that way; @n_points: how many they touch in, 0 when that is not known. */
static void
fill_shape (LrgDynamicsWorld *dynamics,
            guint             body,
            const gfloat     *point,
            const gfloat     *way,
            guint             n_points,
            GObject          *thing,
            LrgStriker       *out)
{
	LrgPhysicsShape *shape = lrg_dynamics_world_get_shape (dynamics, body);
	gfloat           at[3] = { 0.0f, 0.0f, 0.0f };
	gfloat           turn[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gfloat           d[3];
	gfloat           local[3];
	gfloat           into[3];
	gfloat           low[3] = { -0.5f, -0.5f, -0.5f };
	gfloat           high[3] = { 0.5f, 0.5f, 0.5f };
	gdouble          size[3];
	guint            face = 0;
	guint            a;
	guint            b;
	guint            k;

	lrg_dynamics_world_get_position (dynamics, body, at, NULL);
	lrg_dynamics_world_get_orientation (dynamics, body, turn, NULL);
	for (k = 0; k < 3; k++)
	{
		d[k] = point[k] - at[k];
		turn[k] = -turn[k];
	}
	lrg_math3d_quat_rotate_vector (turn, d, local);
	lrg_math3d_quat_rotate_vector (turn, way, into);
	if (shape != NULL)
		lrg_physics_shape_get_local_bounds (shape, low, high);
	else
	{
		(void) lrg_dynamics_world_get_body_aabb (dynamics, body, low, high, NULL);
		for (k = 0; k < 3; k++)
		{
			low[k] -= at[k];
			high[k] -= at[k];
		}
	}
	for (k = 0; k < 3; k++)
	{
		size[k] = (gdouble) high[k] - low[k];
		size[k] = isfinite (size[k]) ? CLAMP (size[k], 1e-4, 1e3) : 1e3;
		if (fabsf (into[k]) > fabsf (into[face]))
			face = k;
	}
	a = (face + 1u) % 3u;
	b = (face + 2u) % 3u;
	out->thickness = size[face];
	out->width = MIN (size[a], size[b]);
	out->height = MAX (size[a], size[b]);
	out->radius = 0.5 * out->width;
	out->nose = LRG_LOAD_NOSE_FLAT;
	out->form = LRG_STRIKER_LUMP;
	switch (shape != NULL ? lrg_physics_shape_get_kind (shape) : LRG_PHYSICS_SHAPE_KIND_SPHERE)
	{
	case LRG_PHYSICS_SHAPE_KIND_SPHERE:
		out->nose = LRG_LOAD_NOSE_ROUND;
		break;
	case LRG_PHYSICS_SHAPE_KIND_CAPSULE:
	case LRG_PHYSICS_SHAPE_KIND_CYLINDER:
		out->radius = lrg_physics_shape_get_radius (shape);
		/* on its end, flat; its rim and its side are round */
		if (lrg_physics_shape_get_kind (shape) == LRG_PHYSICS_SHAPE_KIND_CAPSULE || face != 1u || fabsf (into[1]) < 0.985f)
			out->nose = LRG_LOAD_NOSE_ROUND;
		if (face == 1u && fabsf (into[1]) < 0.985f)
			out->radius *= 0.1;
		if (face == 1u && size[1] > 10.0 * lrg_physics_shape_get_radius (shape))
		{
			out->form = LRG_STRIKER_ROD;
			out->free_length = size[1];
		}
		break;
	case LRG_PHYSICS_SHAPE_KIND_BOX:
	{
		const gboolean along = fabsf (into[face]) > 0.985f;              /* 10 degrees */
		const gboolean inside = fabs (local[a] - 0.5 * ((gdouble) low[a] + high[a])) < 0.45 * size[a] && fabs (local[b] - 0.5 * ((gdouble) low[b] + high[b])) < 0.45 * size[b];

		/* a face, unless it is its edge or its corner that touches */
		if (!along || (!inside && n_points > 0 && n_points < 3u))
		{
			out->nose = n_points == 2u ? LRG_LOAD_NOSE_ROUND : LRG_LOAD_NOSE_POINTED;
			if (out->nose == LRG_LOAD_NOSE_ROUND)
			{
				StrikeRules rules;

				_lrg_strike_read_rules (thing, &rules);
				out->radius = rules.k[STRIKE_K_EDGE] * out->width;
			}
		}
		break;
	}
	default:
		/* of any other shape it is not known how it is just there */
		out->nose = LRG_LOAD_NOSE_ROUND;
		break;
	}
	if (out->form == LRG_STRIKER_LUMP && out->thickness <= 0.42 * out->width && out->nose != LRG_LOAD_NOSE_POINTED)
		out->form = LRG_STRIKER_PLATE;
}

/* What it is made of and has been through.  @keep: what has to live as long as @out. */
static gboolean
fill_substance (LrgEntity3D *entity,
                LrgStriker  *out,
                LrgMadeOf  **keep)
{
	LrgComponent *panel = lrg_entity3d_get_component (entity, LRG_TYPE_FAILURE_COMPONENT);
	FailureState  state;

	*keep = lrg_made_of_find (entity);
	_lrg_failure_coupling_read (entity, &state);
	out->temperature = state.temperature > 0.0 ? state.temperature : 293.15;
	out->wetness = MAX (state.wetness, 0.0);
	if (panel != NULL && _lrg_failure_component_get_ask (LRG_FAILURE_COMPONENT (panel), &out->ask, &out->substance))
	{
		gboolean held;
		gboolean backed;

		g_object_get (panel, "held", &held, "backed", &backed, NULL);
		out->held = held;
		out->backed = backed;
	}
	else if (*keep != NULL)
	{
		out->ask = (LrgSubstanceAskFunc) lrg_substance_ask;
		out->substance = lrg_made_of_get_outside (*keep);
		out->held = TRUE;
	}
	else
		return FALSE;
	/* a tin, a bottle, a box of boards: what is struck is its wall */
	if (*keep != NULL && out->form != LRG_STRIKER_ROD)
	{
		const gdouble all = lrg_made_of_get_thickness (*keep);
		gdouble       first = 0.0;

		if (all > 0.0 && all < 0.6 * out->thickness)
		{
			(void) lrg_made_of_get_layer (*keep, 0, &first, NULL);
			if (first > 0.0 && first < 0.42 * out->width)
			{
				out->form = LRG_STRIKER_PLATE;
				out->thickness = first;
			}
		}
	}
	return TRUE;
}

static gboolean
fill (LrgDynamicsWorld *dynamics,
      guint             body,
      LrgEntity3D      *entity,
      const gfloat     *point,
      const gfloat     *way,
      guint             n_points,
      LrgStriker       *out,
      LrgMadeOf       **keep)
{
	*keep = NULL;
	lrg_striker_init (out, LRG_STRIKER_LUMP, NULL, NULL, 1.0, 1.0, 0.0);
	fill_shape (dynamics, body, point, way, n_points, G_OBJECT (entity), out);
	out->mass = mass_behind (dynamics, body, point, way);
	return fill_substance (entity, out, keep);
}

static gboolean
to_unit (const gfloat *v,
           gfloat       *out)
{
	const gdouble length = sqrt ((gdouble) v[0] * v[0] + (gdouble) v[1] * v[1] + (gdouble) v[2] * v[2]);
	guint         k;

	if (!(length > 1e-9) || !isfinite (length))
		return FALSE;
	for (k = 0; k < 3; k++)
		out[k] = (gfloat) (v[k] / length);
	return TRUE;
}

gboolean
lrg_strike_fill_from_entity (LrgEntity3D  *entity,
                             const gfloat *point,
                             const gfloat *direction,
                             LrgStriker   *striker)
{
	LrgWorld3D           *world;
	LrgDynamicsWorld     *dynamics;
	g_autoptr(LrgMadeOf)  keep = NULL;
	gfloat                way[3];
	guint                 body;

	g_return_val_if_fail (LRG_IS_ENTITY3D (entity) && point != NULL && direction != NULL && striker != NULL, FALSE);
	lrg_striker_init (striker, LRG_STRIKER_LUMP, NULL, NULL, 1.0, 1.0, 0.0);
	world = lrg_entity3d_get_world (entity);
	dynamics = world != NULL ? lrg_world3d_get_physics (world) : NULL;
	body = _lrg_make_body_of (entity);
	if (dynamics == NULL || body == LRG_PHYSICS_NO_BODY || !to_unit (direction, way))
		return FALSE;
	/* its material is the library's or its component's, and stays when the words go */
	return fill (dynamics, body, entity, point, way, 0, striker, &keep);
}

/* ==========================================================================
 * What comes of it
 * ========================================================================== */

static LrgSubstance *
library_substance (const LrgStriker *self)
{
	return self->ask == (LrgSubstanceAskFunc) lrg_substance_ask && self->substance != NULL ? LRG_SUBSTANCE (self->substance) : NULL;
}

void
_lrg_strike_meeting_clear (StrikeMeeting *self)
{
	g_clear_pointer (&self->strike, lrg_strike_free);
}

gboolean
_lrg_strike_meet (LrgWorld3D               *world,
                  LrgDynamicsWorld         *dynamics,
                  const LrgDynamicsContact *contact,
                  guint                     asks,
                  StrikeMeeting            *out)
{
	/* always in the same order, whoever asks */
	const gboolean        turned = contact->body_a > contact->body_b;
	LrgEntity3D          *things[2];
	LrgStriker            two[2];
	g_autoptr(LrgMadeOf)  first = NULL;
	g_autoptr(LrgMadeOf)  second = NULL;
	LrgMadeOf           **keep[2] = { &first, &second };
	StrikeRules           rules;
	gfloat                back[3];
	gdouble               free;
	gdouble               counts;
	gdouble               braked;
	gdouble               apart = 0.0;
	guint                 i;
	guint                 k;

	memset (out, 0, sizeof *out);
	out->bodies[0] = turned ? contact->body_b : contact->body_a;
	out->bodies[1] = turned ? contact->body_a : contact->body_b;
	out->side = asks == out->bodies[0] ? 0u : 1u;
	for (i = 0; i < 2; i++)
	{
		things[i] = lrg_world3d_find_body_entity (world, out->bodies[i]);
		if (things[i] == NULL)
			return FALSE;
	}
	if (!lrg_strike_is_on (things[0], things[1]))
		return FALSE;
	/* the normal goes from A to B; the second comes at the first against it */
	for (k = 0; k < 3; k++)
	{
		out->point[k] = contact->point[k];
		out->way[k] = turned ? contact->normal[k] : -contact->normal[k];
		back[k] = -out->way[k];
	}
	/* a contact that was seen coming, or a body that was swept, was braked before this */
	braked = lrg_dyn_world_get_coming_speed (dynamics, contact->body_a, contact->body_b);
	out->speed = MAX (contact->relative_speed, braked);
	out->depth = CLAMP (contact->depth, 0.0f, 1.0f);
	{
		const gboolean nail[2] = { lrg_entity3d_get_component (things[0], LRG_TYPE_DRIVEN_COMPONENT) != NULL, lrg_entity3d_get_component (things[1], LRG_TYPE_DRIVEN_COMPONENT) != NULL };
		gdouble        v[2][3];

		if (nail[0] && nail[1])
			return FALSE;
		/* a contact is told by any point of its head; it presses with all of it */
		if (nail[0] || nail[1])
			_lrg_driven_component_get_head (things[nail[0] ? 0 : 1], out->point);
		for (i = 0; i < 2; i++)
			if (!nail[i] && !fill (dynamics, out->bodies[i], things[i], out->point, i == 0 ? out->way : back, contact->n_points, &two[i], keep[i]))
				return FALSE;
		_lrg_strike_read_rules (G_OBJECT (world), &rules);
		if (!(out->speed >= rules.k[STRIKE_K_SLOWEST]) || !isfinite (out->speed))
			return TRUE;
		/* The solver knows what else hangs on them, an arm, a hinge: it needed that impulse to
		 * change that speed.  It is never less than what two free bodies have, whom nothing holds, and
		 * what is taken where the solver only slowed them before they touched. */
		{
			const gdouble m = nail[0] ? 0.0 : two[0].mass;
			const gdouble n = nail[1] ? 0.0 : two[1].mass;

			free = m > 0.0 && n > 0.0 ? m * n / (m + n) : m + n;
			_lrg_strike_get_speed_at (dynamics, out->bodies[0], out->point, v[0]);
			_lrg_strike_get_speed_at (dynamics, out->bodies[1], out->point, v[1]);
			for (k = 0; k < 3; k++)
				apart += (v[0][k] - v[1][k]) * out->way[k];
			counts = contact->normal_impulse / MAX (out->speed + MAX (apart, 0.0), 1e-6);
			counts = isfinite (counts) && counts > 0.0 && !(braked > contact->relative_speed) && contact->depth >= 0.0f ? CLAMP (counts, free, 3.0 * free) : free;
			for (i = 0; i < 2 && free > 0.0; i++)
				if (!nail[i])
					two[i].mass *= counts / free;
		}
		if (nail[0] || nail[1])
		{
			const guint own = nail[0] ? 0u : 1u;

			if (!_lrg_driven_component_strike_as (things[own], &two[1u - own], things[1u - own], out->point, own == 0 ? out->way : back, out->speed, FALSE, &out->strike))
				return FALSE;
			/* there the nail is the second */
			out->side = out->side == own ? 1u : 0u;
			if (own == 0)
			{
				out->bodies[0] = out->bodies[1];
				out->bodies[1] = turned ? contact->body_b : contact->body_a;
				for (k = 0; k < 3; k++)
					out->way[k] = back[k];
			}
			return TRUE;
		}
	}
	/* a rod that falls on something slides off by what the two rub */
	for (i = 0; i < 2; i++)
		if (two[i].form == LRG_STRIKER_ROD && library_substance (&two[0]) != NULL && library_substance (&two[1]) != NULL)
		{
			g_autoptr(LrgSubstancePair) pair = lrg_substance_library_get_pair (lrg_substance_library_get_default (), library_substance (&two[0]), library_substance (&two[1]));

			two[i].grip = lrg_substance_pair_get_friction_at_rest (pair, 0.0, NAN);
		}
	out->strike = lrg_strike_new (&two[0], &two[1], out->speed, G_OBJECT (world));
	g_debug ("striking: %s and %s at %.2f m/s, %.3g kg: %.0f N, %s", lrg_entity3d_get_name (things[0]), lrg_entity3d_get_name (things[1]), out->speed, _lrg_strike_get_mass (out->strike),
	         lrg_strike_get_force (out->strike), lrg_strike_is_broken (out->strike, 0) ? "the first breaks" : lrg_strike_is_broken (out->strike, 1) ? "the second breaks" : "neither breaks");
	return TRUE;
}

void
_lrg_strike_set_approach (LrgDynamicsWorld *dynamics,
                          guint             first,
                          guint             second,
                          const gfloat     *point,
                          const gfloat     *way,
                          gdouble           speed)
{
	const gfloat  back[3] = { -way[0], -way[1], -way[2] };
	const gdouble m = mass_behind (dynamics, first, point, back);
	const gdouble n = mass_behind (dynamics, second, point, way);
	const gdouble mass = m > 0.0 && n > 0.0 ? m * n / (m + n) : m + n;
	gdouble       v[2][3];
	gdouble       now = 0.0;
	gdouble       push;
	gfloat        one[3];
	gfloat        two[3];
	guint         k;

	_lrg_strike_get_speed_at (dynamics, first, point, v[0]);
	_lrg_strike_get_speed_at (dynamics, second, point, v[1]);
	for (k = 0; k < 3; k++)
		now += (v[1][k] - v[0][k]) * way[k];
	push = mass * (speed - now);
	if (!isfinite (push) || fabs (push) < 1e-9)
		return;
	for (k = 0; k < 3; k++)
	{
		two[k] = (gfloat) (push * way[k]);
		one[k] = -two[k];
	}
	/* who does not move takes none */
	if (m > 0.0)
		(void) lrg_dynamics_world_apply_impulse (dynamics, first, one, point, NULL);
	if (n > 0.0)
		(void) lrg_dynamics_world_apply_impulse (dynamics, second, two, point, NULL);
}

void
_lrg_strike_meeting_push (const StrikeMeeting *self,
                          LrgDynamicsWorld    *dynamics)
{
	/* said, not added: it is the same when both of them say it */
	_lrg_strike_set_approach (dynamics, self->bodies[0], self->bodies[1], self->point, self->way, lrg_strike_get_speed_after (self->strike));
}

void
_lrg_strike_move_in (LrgDynamicsWorld *dynamics,
                     guint             body,
                     const gfloat     *way,
                     gdouble           depth,
                     gfloat           *point)
{
	LrgSolverBody it;
	gdouble       along = 0.0;
	guint         k;

	if (!lrg_dynamics_world_get_solver_body (dynamics, body, &it, NULL))
		return;
	for (k = 0; k < 3; k++)
		along += ((gdouble) it.position[k] - point[k]) * way[k];
	for (k = 0; k < 3; k++)
		point[k] += (gfloat) (0.05 * ((gdouble) it.position[k] - point[k] - along * way[k]) - (depth + 1e-3) * way[k]);
}

gboolean
_lrg_strike_put (LrgFailureComponent *panel,
                 const LrgStrike     *strike,
                 guint                side,
                 const gfloat        *point,
                 const gfloat        *way,
                 guint64              seed)
{
	LrgFailureMark mark;
	LrgLoad        load;
	gboolean       struck;

	if (!lrg_strike_fill_mark (strike, side, &mark))
		return FALSE;
	_lrg_strike_fill_load (strike, side, &load);
	load.seed = seed;
	_lrg_failure_give (&mark);
	struck = lrg_failure_component_strike (panel, &load, point, way, NULL);
	_lrg_failure_give (NULL);
	return struck;
}

LrgStrike *
lrg_strike_between (LrgEntity3D  *tool,
                    LrgEntity3D  *target,
                    const gfloat *point,
                    const gfloat *direction,
                    gdouble       speed,
                    gdouble       mass)
{
	LrgWorld3D           *world;
	LrgDynamicsWorld     *dynamics;
	LrgStriker            two[2];
	g_autoptr(LrgMadeOf)  first = NULL;
	g_autoptr(LrgMadeOf)  second = NULL;
	LrgMadeOf           **keep[2] = { &first, &second };
	g_autoptr(LrgEntity3D) held = NULL;
	g_autoptr(LrgEntity3D) hit = NULL;
	LrgStrike            *strike = NULL;
	LrgComponent         *panel;
	gfloat                way[3];
	gfloat                back[3];
	guint                 bodies[2];
	guint                 k;

	g_return_val_if_fail (LRG_IS_ENTITY3D (tool) && LRG_IS_ENTITY3D (target) && point != NULL && direction != NULL, NULL);
	world = lrg_entity3d_get_world (tool);
	if (world == NULL || tool == target || lrg_entity3d_get_world (target) != world || !to_unit (direction, way) || !(speed > 0.0) || !lrg_strike_is_on (tool, target))
		return NULL;
	/* whoever hears of the blow may take either of them out of the level */
	held = g_object_ref (tool);
	hit = g_object_ref (target);
	dynamics = lrg_world3d_ensure_physics (world);
	for (k = 0; k < 3; k++)
		back[k] = -way[k];
	bodies[0] = _lrg_make_body_of (tool);
	if (bodies[0] == LRG_PHYSICS_NO_BODY || !fill (dynamics, bodies[0], tool, point, back, 0, &two[0], keep[0]))
		return NULL;
	if (mass > 0.0)
		two[0].mass = mass;
	if (lrg_entity3d_get_component (target, LRG_TYPE_DRIVEN_COMPONENT) != NULL)
	{
		if (!_lrg_driven_component_strike_as (target, &two[0], tool, point, way, speed, TRUE, &strike))
			return NULL;
	}
	else
	{
		bodies[1] = _lrg_make_body_of (target);
		if (bodies[1] == LRG_PHYSICS_NO_BODY || !fill (dynamics, bodies[1], target, point, way, 0, &two[1], keep[1]))
			return NULL;
		strike = lrg_strike_new (&two[0], &two[1], speed, G_OBJECT (world));
		panel = lrg_entity3d_get_component (target, LRG_TYPE_FAILURE_COMPONENT);
		if (panel != NULL)
			(void) _lrg_strike_put (LRG_FAILURE_COMPONENT (panel), strike, 1, point, way, (guint64) (1e6 * speed));
	}
	panel = lrg_entity3d_get_component (tool, LRG_TYPE_FAILURE_COMPONENT);
	if (panel != NULL && lrg_entity3d_get_world (tool) == world)
		(void) _lrg_strike_put (LRG_FAILURE_COMPONENT (panel), strike, 0, point, back, (guint64) (1e6 * speed) + 1u);
	return strike;
}
