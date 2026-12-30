/* lrg-car-crumple.c - the frame that yields in a car, and the crash it is in
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Bodies of the physics are stiff: one that hits a wall stops within a step.  So a car looks
 * ahead, and when it is about to hit something faster than its bumpers bear, the parts of its
 * shape that crumple are taken out of the physics and the nodes of the frame touch in their
 * place.  When all is at rest the car gets a shape as it now is, and is a stiff body again.
 *
 * All cars of a world that crash are worked out together, in the order in which they came
 * into it (Crash, one a world).
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../physics/lrg-dynamics-private.h"
#include "../physics/lrg-physics-shape.h"
#include "../replay/lrg-sim-stateful.h"
#include "lrg-car-crumple-private.h"
#include "lrg-crash-rules-private.h"
#include "lrg-crumple-private.h"
#include "lrg-vehicle-systems.h"

#define STATE_VERSION 1u
/* m/s along the normal of what is ahead: bumpers bear 8 km/h (ECE R42 asks for 4) */
#define BEARS     2.2
/* a road is not run into, a wall is */
#define STEEPEST  0.75
/* m, how far beyond a step it looks, and behind a node for the surface it is in */
#define AHEAD     0.06
#define BEHIND    0.45
/* m that a node sinks into what it rests on at most: 0.04 were measured. */
#define SINKS 0.06
/* s without a push until it is over, and m/s that the frame may still shake then: it shakes
 * for as long as the springs of the wheels do, so after four times that it is over anyway */
#define OVER      0.2
#define STILL     0.6
/* m/s2 that a push may give it when a crash is over */
#define LEANS     15.0
#define MOST_OTHERS 32

typedef enum
{
	WHOLE,
	CRASHING,
	CRUSHED
} Phase;

enum
{
	FRONT = LRG_CRASH_FRONT,
	REAR = LRG_CRASH_REAR,
	LEFT = LRG_CRASH_LEFT,
	RIGHT = LRG_CRASH_RIGHT,
	N_ZONES = LRG_CRASH_ZONES
};

/* `crumple:' of a vehicle file; numbers of 0 are found when the shape is known. */
typedef struct
{
	gdouble depth[3];           /* m: front, rear, sides */
	gdouble force[3];           /* N at the cell */
	gdouble force_out[3];       /* N at the outer end */
	LrgCrashRules *rules;       /* what breaks */
} Part;

/* how much worse something has to be to be told again */
#define WORSE 0.02

typedef struct
{
	LrgDynamicsWorld *world;    /* has it, so no reference */
	GPtrArray        *cars;     /* CarCrumple, borrowed */
	gulong            handler;
} Crash;

#define CAR_TYPE_CRUMPLE (car_crumple_get_type ())
G_DECLARE_FINAL_TYPE (CarCrumple, car_crumple, CAR, CRUMPLE, GObject)

struct _CarCrumple
{
	GObject           parent_instance;

	Part              part;
	LrgCrumple       *frame;    /* without zones until it has a body */
	GBytes           *waiting;  /* a state of the frame from before it had one */
	LrgDynamicsWorld *world;
	guint             body;
	LrgPhysicsShape  *whole;    /* as it was */
	LrgPhysicsShape  *box;      /* its bounds, for looking ahead */
	LrgPhysicsShape  *cell;     /* what does not crumple */
	LrgPhysicsShape  *cell_shape; /* the same, where it is in the car */
	gfloat            box_at[3];
	gfloat            cell_at[3];
	Phase             phase;
	Phase             shaped;   /* the phase that its shape is of */
	gdouble           quiet;    /* s */
	gdouble           worst;    /* N, of the last crash */
	GArray           *made_of;  /* gdouble: where the nodes were when its shape was made */
	gdouble          *broken;   /* 0 to 1 for each name of the rules: what the frame did to it */
	gdouble          *doors;    /* the same of doors and panes, as a garage left them */
	guint8           *news;     /* got worse in this step */
	gdouble          *look;     /* room to work */
};

static void car_crumple_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (CarCrumple, car_crumple, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, car_crumple_stateful_init))

/* ==== bodies ==== */

static gboolean
read_body (LrgDynamicsWorld *world,
           guint             id,
           LrgCrumpleBody   *out)
{
	LrgSolverBody body;
	gfloat        axes[9];
	guint         i, k;

	if (!lrg_dynamics_world_get_solver_body (world, id, &body, NULL))
		return FALSE;
	for (i = 0; i < 3; i++)
	{
		gfloat axis[3] = { 0.0f, 0.0f, 0.0f };

		axis[i] = 1.0f;
		lrg_solver_body_rotate_to_world (&body, axis, axes + 3 * i);
	}
	for (k = 0; k < 3; k++)
	{
		out->position[k] = (gdouble) body.position[k];
		out->center[k] = (gdouble) body.com_local[k];
		out->velocity[k] = (gdouble) body.linear_velocity[k];
		out->spin[k] = (gdouble) body.angular_velocity[k];
	}
	for (k = 0; k < 9; k++)
	{
		out->axes[k] = (gdouble) axes[k];
		out->inv_inertia[k] = (gdouble) body.inv_inertia[k];
	}
	out->inv_mass = (gdouble) body.inv_mass;
	return TRUE;
}

/* What came of the step.  The physics moves a body on by the speed that it has at the end;
 * it went with a higher one before, and has to come to where the frame has it. */
static void
write_body (LrgDynamicsWorld     *world,
            guint                 id,
            const gdouble        *was,
            const LrgCrumpleBody *is,
            gdouble               seconds)
{
	gfloat       by[3];
	guint        k;
	const gfloat speed[3] = { (gfloat) is->velocity[0], (gfloat) is->velocity[1], (gfloat) is->velocity[2] };
	const gfloat spin[3] = { (gfloat) is->spin[0], (gfloat) is->spin[1], (gfloat) is->spin[2] };

	if (is->inv_mass <= 0.0)
		return;
	for (k = 0; k < 3; k++)
		by[k] = (gfloat) (is->position[k] - was[k] - seconds * is->velocity[k]);
	lrg_dyn_shift_body (world, id, by);
	(void) lrg_dynamics_world_set_linear_velocity (world, id, speed, NULL);
	(void) lrg_dynamics_world_set_angular_velocity (world, id, spin, NULL);
}

static void
speed_of (const LrgCrumpleBody *body,
          const gdouble        *point,
          gdouble              *out)
{
	const gdouble arm[3] = { point[0] - body->position[0], point[1] - body->position[1], point[2] - body->position[2] };

	out[0] = body->velocity[0] + body->spin[1] * arm[2] - body->spin[2] * arm[1];
	out[1] = body->velocity[1] + body->spin[2] * arm[0] - body->spin[0] * arm[2];
	out[2] = body->velocity[2] + body->spin[0] * arm[1] - body->spin[1] * arm[0];
}

static void
to_world (const LrgCrumpleBody *body,
          const gdouble        *local,
          gdouble              *out)
{
	const gdouble way[3] = { local[0] - body->center[0], local[1] - body->center[1], local[2] - body->center[2] };
	guint         k;

	for (k = 0; k < 3; k++)
		out[k] = body->position[k] + body->axes[k] * way[0] + body->axes[3 + k] * way[1] + body->axes[6 + k] * way[2];
}

/* ==== its shape ==== */

/* Another shape, and what it weighs stays. */
static void
put_shape (CarCrumple      *self,
           LrgPhysicsShape *shape)
{
	LrgSolverBody body;
	gfloat        inertia[9], mass;

	if (lrg_dynamics_world_get_shape (self->world, self->body) == shape ||
	    !lrg_dynamics_world_get_solver_body (self->world, self->body, &body, NULL) || !(body.inv_mass > 0.0f) || !lrg_dyn_mat3_invert (body.inv_inertia_local, inertia))
		return;
	mass = 1.0f / body.inv_mass;
	if (lrg_dynamics_world_set_shape (self->world, self->body, shape, NULL))
		(void) lrg_dynamics_world_set_mass_properties (self->world, self->body, mass, body.com_local, inertia, NULL);
}

/* The cell, and around the nodes of each zone a hull. */
static LrgPhysicsShape *
build_shape (CarCrumple *self)
{
	LrgPhysicsShape *shape = lrg_physics_shape_new_compound ();
	const guint      n = lrg_crumple_get_n_nodes (self->frame);
	const gfloat     nowhere[3] = { 0.0f, 0.0f, 0.0f };
	guint            z, i, k;

	(void) lrg_physics_shape_compound_add_child (shape, self->cell, self->cell_at, NULL);
	for (z = 0; z < lrg_crumple_get_n_zones (self->frame); z++)
	{
		g_autoptr(GArray)          points = g_array_new (FALSE, FALSE, sizeof (gfloat));
		g_autoptr(LrgPhysicsShape) hull = NULL;
		guint                      first, count;

		_lrg_crumple_get_range (self->frame, z, &first, &count);
		for (i = first; i < first + count && i < n; i++)
		{
			gdouble at[3];

			(void) lrg_crumple_get_node (self->frame, i, at, NULL, NULL);
			for (k = 0; k < 3; k++)
			{
				const gfloat value = (gfloat) at[k];

				g_array_append_val (points, value);
			}
		}
		hull = lrg_physics_shape_new_convex_hull ((const gfloat *) (gpointer) points->data, points->len, 0.0f, NULL);
		if (hull != NULL)
			(void) lrg_physics_shape_compound_add_child (shape, hull, nowhere, NULL);
	}
	return shape;
}

static void
note_nodes (CarCrumple *self,
            GArray     *into)
{
	guint i;

	g_array_set_size (into, 3 * lrg_crumple_get_n_nodes (self->frame));
	for (i = 0; i < lrg_crumple_get_n_nodes (self->frame); i++)
		(void) lrg_crumple_get_node (self->frame, i, &g_array_index (into, gdouble, 3 * i), NULL, NULL);
}

/* After a phase has changed or a state was loaded.  Not within a substep. */
static void
fit_shape (CarCrumple *self)
{
	if (self->phase == CRUSHED)
	{
		g_autoptr(GArray) now = g_array_new (FALSE, FALSE, sizeof (gdouble));

		note_nodes (self, now);
		if (self->shaped != CRUSHED || now->len != self->made_of->len || memcmp (now->data, self->made_of->data, now->len * sizeof (gdouble)) != 0)
		{
			g_autoptr(LrgPhysicsShape) shape = build_shape (self);

			put_shape (self, shape);
			g_array_set_size (self->made_of, 0);
			g_array_append_vals (self->made_of, now->data, now->len);
		}
	}
	else if (self->shaped != self->phase)
		put_shape (self, self->phase == WHOLE ? self->whole : self->cell_shape);
	self->shaped = self->phase;
}

/* ==== the crash of a world ==== */

static CarCrumple *
find_car (Crash *crash,
          guint  body)
{
	guint i;

	for (i = 0; i < crash->cars->len; i++)
		if (((CarCrumple *) g_ptr_array_index (crash->cars, i))->body == body)
			return (CarCrumple *) g_ptr_array_index (crash->cars, i);
	return NULL;
}

/* The surface that a node at @place would come to in the direction @local of the car. */
static gboolean
look_from (CarCrumple           *self,
           const LrgCrumpleBody *cell,
           const gdouble        *place,
           const gdouble        *local,
           gdouble               reach,
           LrgRayHit            *hit)
{
	gfloat from[3], way[3];
	guint  k;

	for (k = 0; k < 3; k++)
	{
		const gdouble out = cell->axes[k] * local[0] + cell->axes[3 + k] * local[1] + cell->axes[6 + k] * local[2];

		from[k] = (gfloat) (place[k] - BEHIND * out);
		way[k] = (gfloat) ((BEHIND + reach) * out);
	}
	/* one that is in something from the side has no surface there */
	return lrg_dynamics_world_raycast (self->world, from, way, 1.0f, G_MAXUINT32, self->body, hit) && hit->body != LRG_PHYSICS_NO_BODY &&
	       hit->fraction > 0.0f && hit->normal[0] * way[0] + hit->normal[1] * way[1] + hit->normal[2] * way[2] < 0.0f;
}

/* For each node the surface before it: where its zone looks, or the inner layers would fold
 * through what the outer one rests on, and else to its side. */
static LrgCrumpleTouch *
feel (CarCrumple           *self,
      const LrgCrumpleBody *cell,
      Crash                *crash,
      GPtrArray            *parties,
      LrgCrumpleBody       *others,
      guint                *ids,
      guint                *n_others,
      gdouble               seconds)
{
	const guint      n = lrg_crumple_get_n_nodes (self->frame);
	LrgCrumpleTouch *touches = g_new0 (LrgCrumpleTouch, n);
	guint            i, k;

	for (i = 0; i < n; i++)
	{
		LrgCrumpleTouch *touch = &touches[i];
		gdouble          at[3], radius, out[3], side[3], place[3], speed[3], reach;
		gfloat           material[2];
		LrgRayHit        hit;
		CarCrumple      *other;

		touch->body = -1;
		if (!_lrg_crumple_get_facing (self->frame, i, out, side) || !lrg_crumple_get_node (self->frame, i, at, NULL, &radius))
			continue;
		to_world (cell, at, place);
		speed_of (cell, place, speed);
		reach = AHEAD + radius + 1.5 * seconds * sqrt (speed[0] * speed[0] + speed[1] * speed[1] + speed[2] * speed[2]);
		if (!look_from (self, cell, place, out, reach, &hit) &&
		    (side[0] * side[0] + side[1] * side[1] + side[2] * side[2] <= 0.0 || !look_from (self, cell, place, side, reach, &hit)))
			continue;
		/* deep behind it: it came there from another side, and the whole spring at once would be
		 * energy from nowhere */
		if ((place[0] - (gdouble) hit.point[0]) * (gdouble) hit.normal[0] + (place[1] - (gdouble) hit.point[1]) * (gdouble) hit.normal[1] + (place[2] - (gdouble) hit.point[2]) * (gdouble) hit.normal[2] < -SINKS)
			continue;
		other = find_car (crash, hit.body);
		if (other != NULL && other->phase == CRASHING)
		{
			/* its cell; its zones touch by their nodes */
			for (k = 0; k < parties->len && g_ptr_array_index (parties, k) != (gpointer) other; k++)
				;
			if (k == parties->len)
				continue;
			touch->body = MOST_OTHERS + (gint) k;
		}
		else
		{
			for (k = 0; k < *n_others && ids[k] != hit.body; k++)
				;
			if (k == *n_others)
			{
				if (k == MOST_OTHERS || !read_body (self->world, hit.body, &others[k]))
					continue;
				ids[(*n_others)++] = hit.body;
			}
			touch->body = (gint) k;
		}
		for (k = 0; k < 3; k++)
		{
			touch->point[k] = (gdouble) hit.point[k];
			touch->normal[k] = (gdouble) hit.normal[k];
		}
		touch->friction = lrg_dynamics_world_get_body_material (self->world, hit.body, &material[0], &material[1], NULL) ? CLAMP ((gdouble) material[0], 0.0, 1.5) : 0.4;
	}
	return touches;
}

static void
on_substep (LrgDynamicsWorld *world,
            gfloat            seconds,
            Crash            *crash)
{
	g_autoptr(GPtrArray)       parties = NULL;
	g_autofree LrgCrumpleBody *cells = NULL;
	g_autofree CrumpleParty   *all = NULL;
	g_autofree gdouble        *places = NULL;
	LrgCrumpleBody             others[MOST_OTHERS];
	guint                      ids[MOST_OTHERS], n_others = 0, i, k;

	if (!(seconds > 0.0f))
		return;
	for (i = 0; i < crash->cars->len; i++)
	{
		CarCrumple *car = (CarCrumple *) g_ptr_array_index (crash->cars, i);

		if (car->phase != CRASHING || car->shaped != CRASHING)
			continue;
		if (parties == NULL)
			parties = g_ptr_array_new ();
		g_ptr_array_add (parties, car);
	}
	if (parties == NULL)
		return;
	cells = g_new0 (LrgCrumpleBody, parties->len);
	all = g_new0 (CrumpleParty, parties->len);
	for (i = 0; i < parties->len; i++)
		if (!read_body (world, ((CarCrumple *) g_ptr_array_index (parties, i))->body, &cells[i]))
			return;
	for (i = 0; i < parties->len; i++)
	{
		CarCrumple *car = (CarCrumple *) g_ptr_array_index (parties, i);

		all[i].frame = car->frame;
		all[i].cell = &cells[i];
		all[i].touches = feel (car, &cells[i], crash, parties, others, ids, &n_others, (gdouble) seconds);
	}
	/* the cells come after the other bodies */
	for (i = 0; i < parties->len; i++)
		for (k = 0; k < lrg_crumple_get_n_nodes (all[i].frame); k++)
			if (all[i].touches[k].body >= MOST_OTHERS)
				((LrgCrumpleTouch *) all[i].touches)[k].body += (gint) n_others - MOST_OTHERS;
	places = g_new (gdouble, 3 * (n_others + parties->len));
	for (i = 0; i < n_others + parties->len; i++)
		memcpy (places + 3 * i, i < n_others ? others[i].position : cells[i - n_others].position, 3 * sizeof (gdouble));
	_lrg_crumple_step_all (all, parties->len, others, n_others, (gdouble) seconds);
	for (i = 0; i < parties->len; i++)
	{
		CarCrumple      *car = (CarCrumple *) g_ptr_array_index (parties, i);
		LrgCrumpleLedger ledger;

		write_body (world, car->body, places + 3 * (n_others + i), &cells[i], (gdouble) seconds);
		lrg_crumple_get_ledger (car->frame, &ledger);
		/* a gearbox that creeps may lean on the wall for ever */
		car->quiet = ledger.force * cells[i].inv_mass > LEANS ? 0.0 : car->quiet + (gdouble) seconds;
		car->worst = MAX (car->worst, ledger.force);
		g_free ((gpointer) all[i].touches);
	}
	for (i = 0; i < n_others; i++)
		write_body (world, ids[i], places + 3 * i, &others[i], (gdouble) seconds);
}

static void
end_crash (gpointer data)
{
	Crash *crash = (Crash *) data;

	g_ptr_array_unref (crash->cars);
	g_free (crash);
}

static Crash *
ensure_crash (LrgDynamicsWorld *world)
{
	Crash *crash = (Crash *) g_object_get_data (G_OBJECT (world), "lrg-crash");

	if (crash != NULL)
		return crash;
	crash = g_new0 (Crash, 1);
	crash->world = world;
	crash->cars = g_ptr_array_new ();
	g_object_set_data_full (G_OBJECT (world), "lrg-crash", crash, end_crash);
	crash->handler = g_signal_connect (world, "pre-substep", G_CALLBACK (on_substep), crash);
	return crash;
}

static void
leave_crash (CarCrumple *self)
{
	Crash *crash = self->world != NULL ? (Crash *) g_object_get_data (G_OBJECT (self->world), "lrg-crash") : NULL;

	if (crash == NULL)
		return;
	(void) g_ptr_array_remove (crash->cars, self);
	if (crash->cars->len > 0)
		return;
	g_signal_handler_disconnect (self->world, crash->handler);
	g_object_set_data (G_OBJECT (self->world), "lrg-crash", NULL);
}

/* ==== the row ==== */

static const gchar *const zone_names[] = { "front", "rear", "side" };

static void
free_part (gpointer data)
{
	Part *part = data;

	if (part == NULL)
		return;
	_lrg_crash_rules_unref (part->rules);
	g_free (part);
}

typedef Part CrumplePart;
G_DEFINE_AUTOPTR_CLEANUP_FUNC (CrumplePart, free_part)

static gpointer
read_part (TerrainReader             *rd,
           YamlNode                  *node,
           const LrgMotorVehicleSpec *spec,
           gdouble                    mass)
{
	static const gchar *const keys[] = { "front", "rear", "side", "breaks", NULL };
	static const gchar *const zone_keys[] = { "depth", "force", "force_out", NULL };
	/* N for each kg, at the cell and at the outer end: a guess that crushes a car by 0.56 m
	 * at 56 km/h, as crash tests do */
	static const gdouble usual[3][2] = { { 280.0, 113.0 }, { 250.0, 105.0 }, { 130.0, 90.0 } };
	g_autoptr(CrumplePart) part = g_new0 (Part, 1);
	YamlMapping     *map, *one;
	guint            i;

	for (i = 0; i < 3; i++)
	{
		part->force[i] = CLAMP (usual[i][0] * mass, 100.0, 1e8);
		part->force_out[i] = CLAMP (usual[i][1] * mass, 100.0, 1e8);
	}
	if (node == NULL)
	{
		part->rules = _lrg_crash_rules_read (rd, NULL, spec);
		return g_steal_pointer (&part);
	}
	if (yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
	{
		(void) _lrg_terrain_rd_fail (rd, "/crumple", "has to be a map");
		return NULL;
	}
	map = yaml_node_get_mapping (node);
	if (!_lrg_car_read_only (rd, map, "/crumple", keys))
		return NULL;
	for (i = 0; i < 3; i++)
	{
		g_autofree gchar *path = g_strdup_printf ("/crumple/%s", zone_names[i]);

		if (!yaml_mapping_has_member (map, zone_names[i]))
			continue;
		if (yaml_node_get_node_type (yaml_mapping_get_member (map, zone_names[i])) != YAML_NODE_MAPPING)
		{
			(void) _lrg_terrain_rd_fail (rd, path, "has to be a map");
			return NULL;
		}
		one = yaml_node_get_mapping (yaml_mapping_get_member (map, zone_names[i]));
		if (!_lrg_car_read_only (rd, one, path, zone_keys) ||
		    !_lrg_car_read_number (rd, one, path, "depth", 0.05, 5.0, &part->depth[i]) ||
		    !_lrg_car_read_number (rd, one, path, "force", 100.0, 1e8, &part->force[i]))
			return NULL;
		/* it folds from outside, also with a force of one's own */
		if (yaml_mapping_has_member (one, "force"))
			part->force_out[i] = MAX (part->force[i] * usual[i][1] / usual[i][0], 100.0);
		if (!_lrg_car_read_number (rd, one, path, "force_out", 100.0, 1e8, &part->force_out[i]))
			return NULL;
	}
	part->rules = _lrg_crash_rules_read (rd, yaml_mapping_has_member (map, "breaks") ? yaml_mapping_get_member (map, "breaks") : NULL, spec);
	if (part->rules == NULL)
		return NULL;
	return g_steal_pointer (&part);
}

static GObject *
make (LrgCarCase     *of,
      gconstpointer   data,
      GError        **error)
{
	CarCrumple *self = (CarCrumple *) g_object_new (CAR_TYPE_CRUMPLE, NULL);

	(void) of;
	(void) error;
	self->part = *(const Part *) data;
	(void) _lrg_crash_rules_ref (self->part.rules);
	self->broken = g_new0 (gdouble, self->part.rules->n_names + 1);
	self->doors = g_new0 (gdouble, self->part.rules->n_names + 1);
	self->look = g_new0 (gdouble, self->part.rules->n_names + 1);
	self->news = g_new0 (guint8, self->part.rules->n_names + 1);
	return G_OBJECT (self);
}

static GBytes *
save_frame (CarCrumple *self)
{
	g_autoptr(LrgStateBuffer) buffer = NULL;

	if (self->waiting != NULL)
		return g_bytes_ref (self->waiting);
	buffer = lrg_state_buffer_new ();
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->frame), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static void
let_go (CarCrumple *self)
{
	if (self->world == NULL)
		return;
	leave_crash (self);
	if (self->shaped != WHOLE)
		put_shape (self, self->whole);
	self->shaped = WHOLE;
	g_clear_object (&self->whole);
	g_clear_object (&self->box);
	g_clear_object (&self->cell);
	g_clear_object (&self->cell_shape);
	g_clear_object (&self->world);
}

/* The zones, from the bounds of its shape. */
static gboolean
add_zones (CarCrumple    *self,
           const gfloat  *low,
           const gfloat  *high,
           const gdouble *depth,
           gdouble        mass,
           GError       **error)
{
	const gdouble length = (gdouble) (high[0] - low[0]), wide = (gdouble) (high[2] - low[2]);
	/* a hood is lower than a roof */
	const gdouble tall = MIN ((gdouble) (high[1] - low[1]), 0.45 * wide);
	guint         i;

	for (i = 0; i < N_ZONES; i++)
	{
		const guint    kind = MIN (i, 2);
		LrgCrumpleZone zone;

		memset (&zone, 0, sizeof zone);
		zone.depth = depth[kind];
		zone.force = self->part.force[kind];
		zone.force_out = self->part.force_out[kind];
		zone.base[1] = (gdouble) low[1] + 0.5 * tall;
		if (i <= REAR)
		{
			zone.out[0] = i == FRONT ? 1.0 : -1.0;
			zone.base[0] = i == FRONT ? (gdouble) high[0] - zone.depth : (gdouble) low[0] + zone.depth;
			zone.base[2] = 0.5 * (gdouble) (low[2] + high[2]);
			zone.across[0] = tall;
			zone.across[1] = wide;
			zone.layers = 4;
			zone.cells[0] = 2;
			zone.cells[1] = 4;
			zone.mass = (i == FRONT ? 0.17 : 0.10) * mass;
		}
		else
		{
			zone.out[2] = i == LEFT ? -1.0 : 1.0;
			zone.base[2] = i == LEFT ? (gdouble) low[2] + zone.depth : (gdouble) high[2] - zone.depth;
			zone.base[0] = 0.5 * (((gdouble) high[0] - depth[0]) + ((gdouble) low[0] + depth[1]));
			zone.across[0] = MAX (length - depth[0] - depth[1], 0.05);
			zone.across[1] = tall;
			zone.layers = 1;
			zone.cells[0] = 5;
			zone.cells[1] = 2;
			zone.mass = 0.04 * mass;
		}
		if (lrg_crumple_add_zone (self->frame, &zone, error) < 0)
			return FALSE;
	}
	return TRUE;
}

/* Takes the body that its vehicle has now; FALSE while there is none that can crumple. */
static gboolean
bind (CarCrumple *self,
      LrgCarCase *of)
{
	LrgDynamicsWorld  *world = NULL;
	const guint        body = lrg_motor_vehicle_get_body (of->vehicle, &world);
	LrgPhysicsShape   *shape;
	LrgCrumpleBody     is;
	g_autoptr(GBytes)  bent = NULL;
	g_autoptr(GError)  error = NULL;
	gfloat             low[3], high[3];
	gdouble            length, tall, wide, depth[3];
	guint              i;

	if (world == NULL || body == LRG_PHYSICS_NO_BODY)
		return FALSE;
	if (world == self->world && body == self->body)
		return TRUE;
	if (self->phase != WHOLE)
		bent = save_frame (self);
	let_go (self);
	g_clear_pointer (&self->waiting, g_bytes_unref);
	g_clear_object (&self->frame);
	self->frame = lrg_crumple_new ();
	shape = lrg_dynamics_world_get_shape (world, body);
	if (shape == NULL || !read_body (world, body, &is) || !(is.inv_mass > 0.0))
	{
		/* it may come to have one */
		self->waiting = g_steal_pointer (&bent);
		return FALSE;
	}
	lrg_physics_shape_get_local_bounds (shape, low, high);
	length = (gdouble) (high[0] - low[0]);
	tall = (gdouble) (high[1] - low[1]);
	wide = (gdouble) (high[2] - low[2]);
	/* a quarter of its length ahead, a fifth behind; doors are thin */
	depth[0] = CLAMP (self->part.depth[0] > 0.0 ? self->part.depth[0] : 0.24 * length, 0.03, 0.4 * length);
	depth[1] = CLAMP (self->part.depth[1] > 0.0 ? self->part.depth[1] : 0.19 * length, 0.03, 0.4 * length);
	depth[2] = CLAMP (self->part.depth[2] > 0.0 ? self->part.depth[2] : 0.10 * wide, 0.03, 0.3 * wide);
	if (!add_zones (self, low, high, depth, 1.0 / is.inv_mass, &error))
	{
		g_warning ("motor-vehicle3d: crumple: %s", error->message);
		g_clear_object (&self->frame);
		self->frame = lrg_crumple_new ();
	}
	self->world = (LrgDynamicsWorld *) g_object_ref (world);
	self->body = body;
	self->whole = (LrgPhysicsShape *) g_object_ref (shape);
	/* a little lower than it is, so that the road is not in the way */
	self->box = lrg_physics_shape_new_box (0.5f * (gfloat) length, 0.45f * (gfloat) tall, 0.5f * (gfloat) wide);
	self->cell = lrg_physics_shape_new_box (0.5f * (gfloat) (length - depth[0] - depth[1]), 0.5f * (gfloat) tall, 0.5f * (gfloat) (wide - 2.0 * depth[2]));
	for (i = 0; i < 3; i++)
		self->box_at[i] = self->cell_at[i] = 0.5f * (low[i] + high[i]);
	self->cell_at[0] += 0.5f * (gfloat) (depth[1] - depth[0]);
	self->cell_shape = lrg_physics_shape_new_compound ();
	(void) lrg_physics_shape_compound_add_child (self->cell_shape, self->cell, self->cell_at, NULL);
	if (bent != NULL)
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bent);

		if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->frame), buffer, &error))
		{
			g_warning ("motor-vehicle3d: crumple: how it was bent does not fit: %s", error->message);
			lrg_crumple_reset (self->frame);
			self->phase = WHOLE;
		}
	}
	if (lrg_crumple_get_n_zones (self->frame) == N_ZONES)
		g_ptr_array_add (ensure_crash (world)->cars, self);
	return TRUE;
}

static void
begin (CarCrumple *self)
{
	if (self->phase == CRASHING)
		return;
	self->phase = CRASHING;
	self->quiet = 0.0;
	self->worst = 0.0;
	fit_shape (self);
}

/* Whether it runs into something within the step: a cast of its bounds. */
static void
look_ahead (CarCrumple *self,
            gdouble     seconds)
{
	LrgCrumpleBody is, other;
	gdouble        speed, middle[3], place[3], point[3], own[3], its[3], closing;
	gfloat         from[3], way[3];
	LrgSolverBody  body;
	LrgRayHit      hit;
	CarCrumple    *car;
	guint          k;

	if (!read_body (self->world, self->body, &is))
		return;
	speed = sqrt (is.velocity[0] * is.velocity[0] + is.velocity[1] * is.velocity[1] + is.velocity[2] * is.velocity[2]);
	if (speed < BEARS || !lrg_dynamics_world_get_solver_body (self->world, self->body, &body, NULL))
		return;
	for (k = 0; k < 3; k++)
		middle[k] = (gdouble) self->box_at[k];
	to_world (&is, middle, place);
	for (k = 0; k < 3; k++)
	{
		from[k] = (gfloat) place[k];
		way[k] = (gfloat) (is.velocity[k] * (1.3 * seconds + AHEAD / speed));
	}
	if (!lrg_dynamics_world_shape_cast (self->world, self->box, from, body.orientation, way, 1.0f, G_MAXUINT32, self->body, &hit) ||
	    hit.body == LRG_PHYSICS_NO_BODY || fabs ((gdouble) hit.normal[1]) > STEEPEST || !read_body (self->world, hit.body, &other))
		return;
	for (k = 0; k < 3; k++)
		point[k] = (gdouble) hit.point[k];
	speed_of (&is, point, own);
	speed_of (&other, point, its);
	closing = 0.0;
	for (k = 0; k < 3; k++)
		closing += (its[k] - own[k]) * (gdouble) hit.normal[k];
	if (fabs (closing) < BEARS)
		return;
	begin (self);
	car = find_car (ensure_crash (self->world), hit.body);
	if (car != NULL)
		begin (car);
}

/* The wheels hang on the frame. */
static void
bend_wheels (CarCrumple *self,
             LrgCarCase *of)
{
	guint i;

	for (i = 0; i < of->spec->n_axles * 2; i++)
	{
		const LrgMotorAxleSpec *axle = &of->spec->axles[i / 2];
		const gdouble           sign = i % 2 == 0 ? -1.0 : 1.0;
		const gdouble           mount[3] = { axle->along, axle->height, sign * 0.5 * axle->suspension.track };
		gdouble                 moved[3], ahead[3], behind[3], above[3];
		gdouble                 near_[3], front[3], back[3];
		const gdouble           round = lrg_tire_get_radius (lrg_motor_vehicle_get_tire (of->vehicle, i / 2, i % 2));

		if (self->phase == WHOLE)
		{
			lrg_motor_vehicle_bend_wheel (of->vehicle, i / 2, i % 2, NULL, 0.0, 0.0);
			continue;
		}
		lrg_crumple_follow (self->frame, mount, moved);
		/* its arms are half a metre apart, and the strut is as long */
		memcpy (near_, mount, sizeof near_);
		near_[0] += 0.25;
		lrg_crumple_follow (self->frame, near_, ahead);
		near_[0] -= 0.5;
		lrg_crumple_follow (self->frame, near_, behind);
		memcpy (near_, mount, sizeof near_);
		near_[1] += 0.5;
		lrg_crumple_follow (self->frame, near_, above);
		/* a wheel does not get shorter: what pushes on its front pushes all of it */
		memcpy (near_, mount, sizeof near_);
		near_[0] += round;
		lrg_crumple_follow (self->frame, near_, front);
		near_[0] -= 2.0 * round;
		lrg_crumple_follow (self->frame, near_, back);
		moved[0] = MIN (moved[0], front[0]) + MAX (back[0] - MAX (moved[0], 0.0), 0.0);
		lrg_motor_vehicle_bend_wheel (of->vehicle, i / 2, i % 2, moved, sign * (above[2] - moved[2]) / 0.5, -sign * (ahead[2] - behind[2]) / 0.5);
	}
}

static gboolean
is_body (const gchar *name)
{
	return g_str_has_prefix (name, "body/");
}

/* What the frame tears and squeezes as it moves.  A part that a garage mended breaks again
 * when the frame gets worse, and not by how bent it still is. */
static void
break_things (CarCrumple *self)
{
	const LrgCrashRules *rules = self->part.rules;
	guint                i;

	_lrg_crash_rules_look (rules, self->frame, self->look);
	for (i = 0; i < rules->n_names; i++)
	{
		if (self->look[i] < self->broken[i] + WORSE && !(self->look[i] >= 1.0 && self->broken[i] < 1.0))
			continue;
		self->broken[i] = self->look[i];
		if (is_body (rules->names[i]))
			self->doors[i] = MAX (self->doors[i], self->look[i]);
		self->news[i] = TRUE;
	}
}

static void
before (GObject    *object,
        LrgCarCase *of,
        gdouble     seconds)
{
	CarCrumple *self = CAR_CRUMPLE (object);

	if (!bind (self, of) || lrg_crumple_get_n_zones (self->frame) != N_ZONES)
		return;
	if (self->phase == CRASHING)
		break_things (self);
	if (self->phase == CRASHING && self->quiet > OVER && (self->quiet > 4.0 * OVER || lrg_crumple_get_speed (self->frame) < STILL))
	{
		lrg_crumple_rest (self->frame);
		self->phase = CRUSHED;
	}
	if (self->phase != WHOLE || self->shaped != WHOLE)
		bend_wheels (self, of);
	fit_shape (self);
	if (self->phase != CRASHING)
		look_ahead (self, seconds);
}

static void
drop (GObject    *object,
      LrgCarCase *of)
{
	if (object == NULL)
		return;
	CAR_CRUMPLE (object)->phase = WHOLE;
	bend_wheels (CAR_CRUMPLE (object), of);
	let_go (CAR_CRUMPLE (object));
}

const LrgCarSystemClass _lrg_car_crumple_row = {
	{ LRG_VEHICLE_SYSTEM_CRUMPLE },
	"crumple",
	read_part,
	free_part,
	make,
	NULL,
	before,
	NULL,
	drop,
	NULL,
	NULL
};

LrgCrumple *
_lrg_car_crumple_get_frame (GObject *object)
{
	return CAR_IS_CRUMPLE (object) ? CAR_CRUMPLE (object)->frame : NULL;
}

const gchar *
_lrg_car_crumple_next_news (GObject *object,
                            gdouble *amount)
{
	CarCrumple *self;
	guint       i;

	if (!CAR_IS_CRUMPLE (object))
		return NULL;
	self = CAR_CRUMPLE (object);
	if (self->phase == WHOLE)
		return NULL;
	for (i = 0; i < self->part.rules->n_names; i++)
		if (self->news[i])
		{
			self->news[i] = FALSE;
			*amount = self->broken[i];
			return self->part.rules->names[i];
		}
	return NULL;
}

gboolean
_lrg_car_crumple_is_broken (GObject *object)
{
	CarCrumple *self;
	guint       i;

	if (!CAR_IS_CRUMPLE (object))
		return FALSE;
	self = CAR_CRUMPLE (object);
	for (i = 0; i < self->part.rules->n_names; i++)
		if (self->broken[i] > 0.0 || self->doors[i] > 0.0)
			return TRUE;
	return FALSE;
}

const gchar * const *
_lrg_car_crumple_get_names (GObject *object)
{
	g_return_val_if_fail (CAR_IS_CRUMPLE (object), NULL);

	return (const gchar * const *) CAR_CRUMPLE (object)->part.rules->names;
}

gdouble
_lrg_car_crumple_get_broken (GObject     *object,
                             const gchar *name)
{
	CarCrumple *self;
	gint        i;

	if (!CAR_IS_CRUMPLE (object))
		return 0.0;
	self = CAR_CRUMPLE (object);
	i = _lrg_crash_rules_find (self->part.rules, name);
	if (i < 0)
		return 0.0;
	return is_body (name) ? self->doors[i] : self->broken[i];
}

void
_lrg_car_crumple_set_broken (GObject     *object,
                             const gchar *name,
                             gdouble      amount)
{
	gint i;

	g_return_if_fail (CAR_IS_CRUMPLE (object));

	i = _lrg_crash_rules_find (CAR_CRUMPLE (object)->part.rules, name);
	if (i >= 0)
		CAR_CRUMPLE (object)->doors[i] = amount;
}

static void
forget_broken (CarCrumple *self)
{
	const guint n = self->part.rules != NULL ? self->part.rules->n_names : 0;
	guint       i;

	for (i = 0; i < n; i++)
	{
		self->broken[i] = self->doors[i] = 0.0;
		self->news[i] = FALSE;
	}
}

/* A frame that is straight again.  Its shape and its wheels follow before the next step. */
void
_lrg_car_crumple_repair (GObject *object)
{
	CarCrumple *self;

	g_return_if_fail (CAR_IS_CRUMPLE (object));

	self = CAR_CRUMPLE (object);
	lrg_crumple_reset (self->frame);
	g_clear_pointer (&self->waiting, g_bytes_unref);
	self->phase = WHOLE;
	self->quiet = 0.0;
	self->worst = 0.0;
	forget_broken (self);
}

gboolean
_lrg_car_crumple_is_crashing (GObject *object)
{
	return CAR_IS_CRUMPLE (object) && CAR_CRUMPLE (object)->phase == CRASHING;
}

/* ==== state ==== */

static const gchar *
car_crumple_get_state_id (LrgSimStateful *stateful)
{
	return "car-crumple";
}

static void
car_crumple_save_state (LrgSimStateful *stateful,
                        LrgStateBuffer *buffer)
{
	CarCrumple *self = CAR_CRUMPLE (stateful);
	guint32     n = 0;
	guint       i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint8 (buffer, (guint8) self->phase);
	lrg_state_buffer_write_double (buffer, self->quiet);
	lrg_state_buffer_write_double (buffer, self->worst);
	/* a car that never crashed says no more */
	if (self->phase != WHOLE)
	{
		g_autoptr(GBytes) bent = save_frame (self);

		lrg_state_buffer_write_data (buffer, g_bytes_get_data (bent, NULL), g_bytes_get_size (bent));
	}
	/* by name, for the file of a car may have learnt of others since */
	for (i = 0; i < self->part.rules->n_names; i++)
		n += self->broken[i] > 0.0 || self->doors[i] > 0.0;
	lrg_state_buffer_write_uint32 (buffer, n);
	for (i = 0; i < self->part.rules->n_names; i++)
	{
		if (!(self->broken[i] > 0.0 || self->doors[i] > 0.0))
			continue;
		lrg_state_buffer_write_string (buffer, self->part.rules->names[i]);
		lrg_state_buffer_write_double (buffer, self->broken[i]);
		lrg_state_buffer_write_double (buffer, self->doors[i]);
	}
}

static gboolean
car_crumple_load_state (LrgSimStateful  *stateful,
                        LrgStateBuffer  *buffer,
                        GError         **error)
{
	CarCrumple *self = CAR_CRUMPLE (stateful);
	guint32     version = lrg_state_buffer_read_uint32 (buffer);
	guint8      phase = lrg_state_buffer_read_uint8 (buffer);
	gdouble     quiet = lrg_state_buffer_read_double (buffer), worst = lrg_state_buffer_read_double (buffer);
	guint32     n, i;

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION || phase > CRUSHED || !(quiet >= 0.0 && quiet < 1e3) || !(worst >= 0.0 && worst < 1e15))
	{
		g_set_error_literal (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_STATE, "The state of a crash is damaged");
		return FALSE;
	}
	if (phase == WHOLE)
	{
		lrg_crumple_reset (self->frame);
		g_clear_pointer (&self->waiting, g_bytes_unref);
	}
	else
	{
		g_autoptr(GBytes) bent = lrg_state_buffer_read_data (buffer);

		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
		if (self->world == NULL)
		{
			g_clear_pointer (&self->waiting, g_bytes_unref);
			self->waiting = g_steal_pointer (&bent);
		}
		else
		{
			g_autoptr(LrgStateBuffer) own = lrg_state_buffer_new_from_bytes (bent);

			if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->frame), own, error))
				return FALSE;
		}
	}
	forget_broken (self);
	n = lrg_state_buffer_read_uint32 (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	for (i = 0; i < n; i++)
	{
		g_autofree gchar *name = lrg_state_buffer_read_string (buffer);
		const gdouble     by_frame = lrg_state_buffer_read_double (buffer), now = lrg_state_buffer_read_double (buffer);
		gint              index;

		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
		if (name == NULL || !(by_frame >= 0.0 && by_frame <= 1.0) || !(now >= 0.0 && now <= 1.0))
		{
			g_set_error_literal (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_STATE, "The state of a crash is damaged");
			return FALSE;
		}
		index = _lrg_crash_rules_find (self->part.rules, name);
		if (index < 0)
			continue;
		self->broken[index] = by_frame;
		self->doors[index] = now;
	}
	self->phase = (Phase) phase;
	self->quiet = quiet;
	self->worst = worst;
	/* its shape follows before the next step */
	return TRUE;
}

static void
car_crumple_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = car_crumple_get_state_id;
	iface->save_state = car_crumple_save_state;
	iface->load_state = car_crumple_load_state;
}

/* ==== object ==== */

static void
car_crumple_dispose (GObject *object)
{
	CarCrumple *self = CAR_CRUMPLE (object);

	let_go (self);
	g_clear_pointer (&self->waiting, g_bytes_unref);
	g_clear_object (&self->frame);
	G_OBJECT_CLASS (car_crumple_parent_class)->dispose (object);
}

static void
car_crumple_finalize (GObject *object)
{
	CarCrumple *self = CAR_CRUMPLE (object);

	g_array_unref (self->made_of);
	_lrg_crash_rules_unref (self->part.rules);
	g_free (self->broken);
	g_free (self->doors);
	g_free (self->look);
	g_free (self->news);
	G_OBJECT_CLASS (car_crumple_parent_class)->finalize (object);
}

static void
car_crumple_class_init (CarCrumpleClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = car_crumple_dispose;
	G_OBJECT_CLASS (klass)->finalize = car_crumple_finalize;
}

static void
car_crumple_init (CarCrumple *self)
{
	self->frame = lrg_crumple_new ();
	self->made_of = g_array_new (FALSE, FALSE, sizeof (gdouble));
}
