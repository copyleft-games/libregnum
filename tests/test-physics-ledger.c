/* test-physics-ledger.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Books of what the physics does, step by step, in small real scenes: energy of motion, of
 * height and of what is strained; momentum and spin; and how deep one thing is in another.
 * A scene fails when
 *
 *  - there is more energy than there was at some moment before, and nobody put it in;
 *  - momentum or spin changes with nothing outside that could have done it.  What stands on the
 *    floor may be pushed by it: up, and sideways by no more than friction;
 *  - one thing is deeper in another than is allowed.
 *
 * The limits were set before the first run and are the same for all scenes.  They are not to
 * be loosened.  What is known to fail has its numbers in the table `known`: that is reported
 * and does not stop the suite, unless LRG_LEDGER_STRICT is set.  LRG_LEDGER_TABLE=file gets a line
 * for each number, to compare one branch with another; LRG_LEDGER_SUBSTEPS=32 has soft things go
 * by as many substeps in every frame as they take when something strikes (4 are usual).
 * LRG_LEDGER_KEPT=1 has bodies keep their spin and push at one place, and cloth give steadily:
 * what the parts "dynamics" and "soft" switch on.
 *
 * What the public API does not say, and where it is taken from here (nothing is guessed):
 *
 *  - momentum, spin and centre of mass of a soft thing: from its corners and nodes in
 *    lrg-soft-private.h.  Its skin, which is public, has no masses.  Would do:
 *    lrg_soft_thing_get_momentum (self, out_centre, out_linear, out_angular);
 *  - what the floor pushes the bodies with over a whole frame: the contacts have the impulse of
 *    the last substep alone.  Here only its direction is checked.  Would do:
 *    lrg_dynamics_world_get_body_push (self, body, out_impulse, out_angular);
 *  - what a frame that holds a strand does to it, and so what work it puts in: scenes with a
 *    frame that moves count from when it stands still.  Would do:
 *    lrg_soft_rods_get_frame_push (self, frame, out_force, out_torque);
 *  - what is strained in a cloth: there is no such energy, its edges are put right by their
 *    share (see "relative compliance" in lrg-cloth.c).  Its books have motion and height only;
 *  - what is in the springs of touches of soft things: those between two soft things are nowhere
 *    to be read.  Looked at with a changed copy of the solver it was less than 0.15 J in
 *    the largest case here (two soft balls), which had 0.65 J too much.  Would do: a number
 *    `touching`, J, in LrgSoftReport;
 *  - what cloth and rope lose by their damping and by being put right, what joints take, and what a
 *    step of the solver loses by itself: that is no heat, and stands in the line "not explained";
 *  - what muscles put in.  lrg_living_body_get_joint_torque () has the torque at the end of a step
 *    about axes that are not said.  Here it counts for as much as it could have done: its size by
 *    that of the turning.  Would do: lrg_living_body_get_work (self), J since it was made;
 *  - what flesh3d has strained and moving beside the bones: it is not in the books.
 */

#include "lrg-soft-test.h"
#include "lrg-living-scene.h"
#include "../src/soft/lrg-soft-private.h"

#define G 9.81

/* set before the first run */
#define MORE_ENERGY   (0.02)     /* of what the scene began with */
#define MORE_MOMENTUM (1e-3)     /* of what its things had together, without signs, at most */
#define HOLDS_MOMENTUM (0.02)    /* of the weight, by which the floor may be out */
#define DEEP          (0.010)    /* m */
#define STILL         (0.001)    /* m that a point of a rope that lies there may go in a quarter of a second */
#define DEEP_HAIR     (0.002)    /* m: hair is thin, and so is what it lies on */

#define MOST_THINGS (32u)

typedef struct
{
	gdouble moving, high, strained;
	gdouble early;                /* J: bodies go by where a step leaves their speed, so that the work of
	                               * weight comes half a step early: m g v dt / 2, and back when they stop */
	gdouble heat;                 /* J that materials, rubbing and blows took, since the scene began */
	gdouble on_bodies;            /* J of rigid bodies: motion and height, less early */
	gdouble took;                 /* J of the heat that is of the world of bodies: contacts, joints, muscles */
	gdouble p[3], spin[3];
	gdouble size, spin_size;      /* the same without signs */
	gdouble mass;
	gdouble lowest;               /* m, of all */
} Sum;

typedef struct
{
	const gchar      *name;
	LrgDynamicsWorld *physics;
	LrgSoftWorld     *soft;
	LrgCloth         *cloth;
	gdouble          *cloth_mass;
	guint             bodies[MOST_THINGS];
	const gchar      *body_names[MOST_THINGS];
	gchar            *own_names[MOST_THINGS];
	guint             n_bodies;
	guint             statics[4];
	const gchar      *static_names[4];
	guint             n_statics;
	LrgSoftThing     *things[4];
	const gchar      *thing_names[4];
	guint             n_things;
	guint             head;           /* a collider; 0: none */
	LrgPhysicsShape  *head_shape;
	gfloat            head_at[16];
	gdouble           gravity;
	gdouble           scale;          /* J it begins with */
	gdouble           grip;           /* of the floor */
	gboolean          floor;          /* there is one, at height 0 */
	gboolean          held;           /* something holds it: nothing can be said of momentum */
	gboolean          sideways;       /* something other than a floor may push sideways */
	guint             from;           /* step from which energy is counted */
	guint             steps;
	void            (*turn) (gpointer scene, guint step);
	LrgWorld3D       *level;          /* it is stepped, and the rest with it */
	LrgLivingComponent *living;
	LrgRope          *rope;
	gfloat           *rope_was;       /* where its points were a step ago */
	gfloat           *rope_lay;       /* and a quarter of a second ago */
	gdouble           rope_mass, rope_radius;
	gdouble           heat_before;    /* J that were counted before it began */
	gdouble           worked[3];      /* J: what the soft solver says it did on bodies, by touching and by joints, and unpaid */
	gdouble           frame[MOST_THINGS][3];
	gdouble           put_in;         /* J, by muscles, at most */
	GPtrArray        *kept;           /* objects */
} Scene;

typedef struct
{
	gdouble amount;
	guint   step;
	gchar   what[96];
} Worst;

/* ==== the books ==== */

static void
add_point (Sum           *sum,
           gdouble        mass,
           const gdouble *x,
           const gdouble *v,
           gdouble        gravity)
{
	gdouble t[3];
	guint   k;

	soft_cross (x, v, t);
	for (k = 0; k < 3; k++)
	{
		sum->p[k] += mass * v[k];
		sum->spin[k] += mass * t[k];
	}
	sum->size += mass * soft_length (v);
	sum->spin_size += mass * soft_length (t);
	sum->mass += mass;
	sum->high += mass * gravity * x[1];
	sum->lowest = MIN (sum->lowest, x[1]);
}

static void
add_body (Sum              *sum,
          LrgDynamicsWorld *physics,
          guint             id,
          gdouble           gravity)
{
	LrgSolverBody b;
	gdouble       inverse[9], l[9], x[3], v[3], w[3], own[3], mass;
	gfloat        low[3], high[3];
	guint         i, k;

	g_assert_true (lrg_dynamics_world_get_solver_body (physics, id, &b, NULL));
	mass = 1.0 / b.inv_mass;
	for (k = 0; k < 3; k++)
	{
		x[k] = b.position[k];
		v[k] = b.linear_velocity[k];
		w[k] = own[k] = b.angular_velocity[k];
	}
	add_point (sum, mass, x, v, gravity);
	sum->on_bodies += mass * gravity * x[1] + 0.5 * mass * (soft_dot (v, v) - gravity * v[1] * FRAME);
	sum->early += 0.5 * mass * gravity * v[1] * FRAME;
	sum->moving += 0.5 * mass * soft_dot (v, v);
	/* own = I w */
	for (i = 0; i < 9; i++)
		inverse[i] = b.inv_inertia[i];
	for (i = 0; i < 3; i++)
	{
		guint j;

		for (j = 0; j <= i; j++)
		{
			gdouble all = inverse[3 * i + j];

			for (k = 0; k < j; k++)
				all -= l[3 * i + k] * l[3 * j + k];
			l[3 * i + j] = i == j ? sqrt (all) : all / l[4 * j];
		}
	}
	for (i = 0; i < 3; i++)
	{
		for (k = 0; k < i; k++)
			own[i] -= l[3 * i + k] * own[k];
		own[i] /= l[4 * i];
	}
	for (i = 3; i-- > 0;)
	{
		for (k = i + 1; k < 3; k++)
			own[i] -= l[3 * k + i] * own[k];
		own[i] /= l[4 * i];
	}
	for (k = 0; k < 3; k++)
		sum->spin[k] += own[k];
	sum->spin_size += soft_length (own);
	sum->moving += 0.5 * soft_dot (w, own);
	sum->on_bodies += 0.5 * soft_dot (w, own);
	g_assert_true (lrg_dynamics_world_get_body_aabb (physics, id, low, high, NULL));
	sum->lowest = MIN (sum->lowest, low[1]);
}

static void
add_thing (Sum          *sum,
           LrgSoftThing *thing,
           gdouble       gravity)
{
	gdouble moving, strained, mass = sum->mass;
	guint   i, k;
	gfloat  low[3], high[3];

	lrg_soft_thing_get_energy (thing, &moving, &strained);
	sum->moving += moving;
	sum->strained += strained;
	if (LRG_IS_SOFT_BODY (thing))
	{
		const struct _LrgSoftBody *body = (gpointer) thing;

		for (i = 0; i < body->n; i++)
			add_point (sum, body->mass[i], body->x + 3 * i, body->v + 3 * i, gravity);
	}
	else
	{
		const struct _LrgSoftRods *rods = (gpointer) thing;

		for (i = 0; i < rods->n; i++)
		{
			gdouble spin[3];

			add_point (sum, rods->mass[i], rods->x + 3 * i, rods->v + 3 * i, gravity);
			soft_quat_apply_back (rods->q + 4 * i, rods->w + 3 * i, spin);
			for (k = 0; k < 3; k++)
				spin[k] *= rods->turns[3 * i + k];
			soft_quat_apply (rods->q + 4 * i, spin, spin);
			for (k = 0; k < 3; k++)
				sum->spin[k] += spin[k];
		}
	}
	/* that those are the masses the library speaks of */
	g_assert_cmpfloat_with_epsilon (sum->mass - mass, lrg_soft_thing_get_mass (thing), 1e-6 * (sum->mass - mass));
	if (lrg_soft_thing_get_bounds (thing, low, high))
		sum->lowest = MIN (sum->lowest, low[1]);
}

/* a third of each triangle to each of its corners, as lrg-cloth.c has it */
static gdouble *
find_cloth_mass (LrgCloth *cloth)
{
	guint          n, m, i, k;
	const gfloat  *rest = lrg_cloth_get_rest_positions (cloth, &n);
	const guint32 *t = lrg_cloth_get_indices (cloth, &m);
	gdouble       *mass = g_new0 (gdouble, n / 3u), all = 0.0;

	for (i = 0; i < m; i += 3)
	{
		gdouble a[3], b[3], c[3];

		for (k = 0; k < 3; k++)
		{
			a[k] = (gdouble) rest[3 * t[i + 1] + k] - rest[3 * t[i] + k];
			b[k] = (gdouble) rest[3 * t[i + 2] + k] - rest[3 * t[i] + k];
		}
		soft_cross (a, b, c);
		for (k = 0; k < 3; k++)
			mass[t[i + k]] += soft_length (c) / 6.0;
		all += soft_length (c) / 2.0;
	}
	for (i = 0; i < n / 3u; i++)
		mass[i] *= lrg_cloth_get_total_mass (cloth) / all;
	return mass;
}

static void
add_cloth (Sum           *sum,
           LrgCloth      *cloth,
           const gdouble *mass,
           gdouble        gravity)
{
	guint         n, i, k;
	const gfloat *p = lrg_cloth_get_positions (cloth, &n), *q = lrg_cloth_get_velocities (cloth, NULL);
	gdouble       moving = 0.0;

	for (i = 0; i < n / 3u; i++)
	{
		gdouble x[3], v[3];

		for (k = 0; k < 3; k++)
		{
			x[k] = p[3 * i + k];
			v[k] = q[3 * i + k];
		}
		add_point (sum, mass[i], x, v, gravity);
		moving += 0.5 * mass[i] * soft_dot (v, v);
	}
	/* the masses are those of the library, or its energy would be another */
	g_assert_cmpfloat_with_epsilon (moving, lrg_cloth_get_kinetic_energy (cloth), 1e-3 * moving + 1e-9);
	sum->moving += moving;
}

/* a rope has places and no speeds: those are of the last step */
static void
add_rope (Sum   *sum,
          Scene *scene)
{
	guint         n, i, k;
	const gfloat *p = lrg_rope_get_points (scene->rope, &n);

	for (i = 0; i < n; i++)
	{
		const gdouble mass = scene->rope_mass / n;
		gdouble       x[3], v[3];

		for (k = 0; k < 3; k++)
		{
			x[k] = p[3 * i + k];
			v[k] = (x[k] - scene->rope_was[3 * i + k]) / FRAME;
		}
		add_point (sum, mass, x, v, scene->gravity);
		sum->moving += 0.5 * mass * soft_dot (v, v);
	}
}

/* what is counted in the world of bodies, muscles below 0 */
static gdouble
find_taken (Scene *scene)
{
	gdouble all = lrg_dynamics_world_get_joint_losses (scene->physics);
	guint   i;

	for (i = 0; i < scene->n_bodies + scene->n_statics; i++)
	{
		gdouble rubbed, struck;

		g_assert_true (lrg_dynamics_world_get_body_losses (scene->physics, i < scene->n_bodies ? scene->bodies[i] : scene->statics[i - scene->n_bodies], &rubbed, &struck));
		all += rubbed + struck;
	}
	return all;
}

/* All that anybody says of where energy went.  Nobody counts: the damping of cloth and rope, what
 * stretching those costs, air, flesh3d, the pull on places that is left when a step ends. */
static gdouble
find_heat (Scene *scene)
{
	gdouble all = 0.0;
	guint   i;

	for (i = 0; i < scene->n_things; i++)
	{
		LrgSoftWarmth books;

		lrg_soft_thing_get_warmth (scene->things[i], &books);
		all += books.damped + books.bent + books.rubbed + books.torn + books.handed;
	}
	for (i = 0; scene->physics != NULL && i < scene->n_bodies + scene->n_statics; i++)
	{
		gdouble rubbed, struck;

		g_assert_true (lrg_dynamics_world_get_body_losses (scene->physics, i < scene->n_bodies ? scene->bodies[i] : scene->statics[i - scene->n_bodies], &rubbed, &struck));
		all += rubbed + struck;
	}
	/* what joints took, less what muscles gave: exact, where put_in is a bound */
	if (scene->physics != NULL)
		all += lrg_dynamics_world_get_joint_losses (scene->physics);
	if (scene->rope != NULL)
		all += scene->rope_mass * lrg_rope_get_rubbed (scene->rope);
	if (scene->cloth != NULL)
		all += lrg_cloth_get_rubbed (scene->cloth);
	return all;
}

static void
sum_up (Scene *scene,
        Sum   *sum)
{
	guint i;

	memset (sum, 0, sizeof *sum);
	sum->lowest = G_MAXDOUBLE;
	for (i = 0; i < scene->n_bodies; i++)
		add_body (sum, scene->physics, scene->bodies[i], scene->gravity);
	for (i = 0; i < scene->n_things; i++)
		add_thing (sum, scene->things[i], scene->gravity);
	if (scene->cloth != NULL)
		add_cloth (sum, scene->cloth, scene->cloth_mass, scene->gravity);
	if (scene->rope != NULL)
		add_rope (sum, scene);
	sum->heat = find_heat (scene) - scene->heat_before;
	sum->took = find_taken (scene);
}

/* ==== how deep ==== */

static const gchar *
name_of (const Scene *scene,
         guint        id)
{
	guint i;

	for (i = 0; i < scene->n_bodies; i++)
		if (scene->bodies[i] == id)
			return scene->body_names[i];
	for (i = 0; i < scene->n_statics; i++)
		if (scene->statics[i] == id)
			return scene->static_names[i];
	return "a body that is not in the books";
}

static void
note (Worst       *worst,
      gdouble      amount,
      guint        step,
      const gchar *a,
      const gchar *b)
{
	if (!(amount > worst->amount) && isfinite (amount))
		return;
	worst->amount = isfinite (amount) ? amount : G_MAXDOUBLE;
	worst->step = step;
	g_snprintf (worst->what, sizeof worst->what, "%s%s%s", a, b != NULL ? " and " : "", b != NULL ? b : "");
}

/* points of a skin in a shape that is convex */
static void
look_into_shape (const gfloat    *points,
                 guint            n,
                 gdouble          radius,
                 LrgPhysicsShape *shape,
                 const gfloat    *matrix,
                 const gfloat    *low,
                 const gfloat    *high,
                 guint            step,
                 const gchar     *a,
                 const gchar     *b,
                 Worst           *worst)
{
	g_autoptr(LrgPhysicsShape) dot = lrg_physics_shape_new_sphere (0.001f);
	gfloat                     at[16], far_off;
	guint                      i;

	lrg_math3d_identity (at);
	for (i = 0; i < n; i++)
	{
		const gfloat *p = points + 3 * i;

		if (p[0] < low[0] || p[1] < low[1] || p[2] < low[2] || p[0] > high[0] || p[1] > high[1] || p[2] > high[2])
			continue;
		at[12] = p[0];
		at[13] = p[1];
		at[14] = p[2];
		if (lrg_collide_closest_points (shape, matrix, dot, at, &far_off, NULL, NULL, NULL))
			note (worst, radius - far_off - 0.001, step, a, b);
	}
}

/* of two soft bodies: from a corner of the skin of one to the nearest of the other, against the
 * way out there.  As good as the mesh is fine. */
static void
look_into_soft (LrgSoftThing *a,
                LrgSoftThing *b,
                guint         step,
                const gchar  *name_a,
                const gchar  *name_b,
                Worst        *worst)
{
	guint         n, m, i, j;
	const gfloat *p = lrg_soft_thing_get_points (a, &n), *q = lrg_soft_thing_get_points (b, &m), *out = lrg_soft_body_get_normals (LRG_SOFT_BODY (b), NULL);
	gdouble       cell;

	(void) lrg_soft_body_get_cage (LRG_SOFT_BODY (b), &cell);
	for (i = 0; i < n; i += 3)
	{
		gdouble least = cell * cell, deep = 0.0;

		for (j = 0; j < m; j += 3)
		{
			const gdouble off[3] = { (gdouble) p[i] - q[j], (gdouble) p[i + 1] - q[j + 1], (gdouble) p[i + 2] - q[j + 2] };

			if (soft_dot (off, off) >= least)
				continue;
			least = soft_dot (off, off);
			deep = -(off[0] * out[j] + off[1] * out[j + 1] + off[2] * out[j + 2]);
		}
		note (worst, deep, step, name_a, name_b);
	}
}

static void
look_for_depth (Scene *scene,
                guint  step,
                Worst *worst)
{
	guint i, j, n;

	for (i = 0; scene->physics != NULL && i < lrg_dynamics_world_get_contact_count (scene->physics); i++)
	{
		LrgDynamicsContact c;

		g_assert_true (lrg_dynamics_world_get_contact_info (scene->physics, i, &c, NULL));
		note (worst, c.depth, step, name_of (scene, c.body_a), name_of (scene, c.body_b));
	}
	for (j = 0; scene->rope != NULL && j < scene->n_statics; j++)
	{
		const gfloat *points = lrg_rope_get_points (scene->rope, &n);
		gfloat        matrix[16], low[3], high[3];

		g_assert_true (lrg_dynamics_world_get_transform (scene->physics, scene->statics[j], matrix, NULL));
		g_assert_true (lrg_dynamics_world_get_body_aabb (scene->physics, scene->statics[j], low, high, NULL));
		look_into_shape (points, n, scene->rope_radius, lrg_dynamics_world_get_shape (scene->physics, scene->statics[j]), matrix, low, high, step, "rope", scene->static_names[j], worst);
	}
	for (i = 0; i < scene->n_things + (scene->cloth != NULL ? 1u : 0u); i++)
	{
		const gboolean is_cloth = i == scene->n_things;
		const gfloat  *points = is_cloth ? lrg_cloth_get_positions (scene->cloth, &n) : lrg_soft_thing_get_points (scene->things[i], &n);
		const gchar   *name = is_cloth ? "cloth" : scene->thing_names[i];
		gdouble        radius = 0.0;

		if (!is_cloth && LRG_IS_SOFT_RODS (scene->things[i]))
			radius = lrg_soft_rods_get_radii (LRG_SOFT_RODS (scene->things[i]), NULL)[0];
		for (j = 0; j < scene->n_bodies + scene->n_statics; j++)
		{
			const guint      id = j < scene->n_bodies ? scene->bodies[j] : scene->statics[j - scene->n_bodies];
			LrgPhysicsShape *shape = lrg_dynamics_world_get_shape (scene->physics, id);
			gfloat           matrix[16], low[3], high[3];

			g_assert_true (lrg_dynamics_world_get_transform (scene->physics, id, matrix, NULL));
			g_assert_true (lrg_dynamics_world_get_body_aabb (scene->physics, id, low, high, NULL));
			look_into_shape (points, n / 3u, radius, shape, matrix, low, high, step, name, name_of (scene, id), worst);
		}
		if (scene->head != 0)
		{
			const gfloat low[3] = { -1.0f, -1.0f, -1.0f }, high[3] = { 1.0f, 1.0f, 1.0f };

			look_into_shape (points, n / 3u, radius, scene->head_shape, scene->head_at, low, high, step, name, "head", worst);
		}
		for (j = 0; !is_cloth && j < scene->n_things; j++)
			if (j != i && LRG_IS_SOFT_BODY (scene->things[i]) && LRG_IS_SOFT_BODY (scene->things[j]))
				look_into_soft (scene->things[i], scene->things[j], step, name, scene->thing_names[j], worst);
	}
}

/* ==== what is known to fail ==== */

typedef struct
{
	const gchar *scene;
	const gchar *what;
	gdouble      was;            /* on the branch and day that it was found */
} Known;

/* soft/proofs with soft/contact at 0882d9b4, 2026-12-26.  What rests on a rigid thing is up to 2 cm in
 * it because the penetration-slop of LrgContactSolver lets it. */
static const Known known[] = {
	{ "ball on block", "overlap", 0.01782 },
	{ "limp on mattress", "overlap", 0.0231 },
	{ "limp, 2.5 cm under it", "overlap", 0.02218 },
	{ "limp, 3 cm under it", "overlap", 0.02153 },
	{ "limp, 4 cm under it", "overlap", 0.02211 },
	{ "living, 2.5 cm under it", "overlap", 0.02164 },
	{ "two soft balls", "spin", 0.005121 },
	/* Heat, 2026-12-26.  Soft things alone: the steps of the solver took the rest, less the shorter they
	 * are (the ball on jelly 49, 36, 24 % of its loss at 4, 16, 32 substeps). */
	{ "ball on soft block", "with heat", 4.202 },
	{ "two soft balls", "with heat", 0.5852 },
	{ "hair after a head turn", "with heat", 1.96e-06 },
	/* Jointed bodies on something soft: that, and what is lost where the soft solver and the bodies hand over
	 * to each other: 17 J of the limp one, 66 of the living, whatever the substeps. */
	{ "limp on mattress", "with heat", 53.19 },
	{ "limp, 2.5 cm under it", "with heat", 60.17 },
	{ "limp, 3 cm under it", "with heat", 64.29 },
	{ "limp, 4 cm under it", "with heat", 65.47 },
	{ "living, 2.5 cm under it", "with heat", 176.7 },
	/* The rope is much heavier than the pillow, and each answers the other a frame late: the plane that a
	 * point is given turns by more than 30 degrees from one frame to the next, or jumps out by up to 4 cm.
	 * With planes that follow by a fiftieth in each frame all of them lie still, but then a rope is a
	 * second behind a pillow that moves.  A rope of hemp lies still from all 24 places. */
	{ "steel rope over a pillow", "lies still", 0.03021 },
	{ "steel rope, placing 5", "energy", 5.793 },
	{ "steel rope, placing 5", "with heat", 6.256 },
	{ "steel rope, placing 5", "lies still", 0.05999 },
	{ "steel rope, placing 8", "energy", 5.828 },
	{ "steel rope, placing 8", "with heat", 7.994 },
	{ "steel rope, placing 8", "lies still", 0.06552 },
	{ "steel rope, placing 13", "energy", 26.43 },
	{ "steel rope, placing 13", "with heat", 29.41 },
	{ "steel rope, placing 13", "lies still", 0.06302 },
	{ "steel rope, placing 20", "lies still", 0.04343 },
	{ "steel rope, placing 22", "energy", 6.214 },
	{ "steel rope, placing 22", "with heat", 7.677 },
	{ "steel rope, placing 22", "lies still", 0.08985 },
	{ "steel rope, placing 22", "overlap", 0.01046 },
	/* It is chaotic: which of its rows fails changes with the last digit of anything before it. */
	{ "steel rope over a pillow", "energy", 26.43 },
	{ "steel rope over a pillow", "with heat", 29.41 },
	{ "steel rope over a pillow", "overlap", 0.01171 },
	{ "steel rope, placing 5", "overlap", 0.01171 },
	{ "steel rope, placing 8", "overlap", 0.01171 },
	{ "steel rope, placing 13", "overlap", 0.01171 },
	{ "steel rope, placing 20", "energy", 26.43 },
	{ "steel rope, placing 20", "with heat", 29.41 },
	{ "steel rope, placing 20", "overlap", 0.01171 },
	{ NULL, NULL, 0.0 }
};

static void
judge (const Scene *scene,
       const gchar *what,
       const gchar *unit,
       const Worst *worst,
       gdouble      allowed)
{
	const gchar *path = g_getenv ("LRG_LEDGER_TABLE");
	const Known *it = NULL;
	const gboolean good = worst->amount <= allowed;
	guint        i;

	for (i = 0; known[i].scene != NULL; i++)
		if (g_str_equal (known[i].scene, scene->name) && g_str_equal (known[i].what, what))
			it = &known[i];
	g_test_message ("%-5s %-28s %-11s %10.4g %-4s of %.3g allowed; step %u, %s%s", good ? "ok" : it != NULL ? "KNOWN" : "FAILS", scene->name, what, worst->amount, unit, allowed,
	                worst->step, worst->what, good && it != NULL ? "  (was known to fail: take it out of the table)" : "");
	if (it != NULL && !good)
		g_test_message ("      it was %.4g when it was written down", it->was);
	if (path != NULL)
	{
		FILE *file = fopen (path, "a");

		if (file != NULL)
		{
			fprintf (file, "%s\t%s\t%.4g\t%s\t%.3g\t%s\t%u\t%s\n", scene->name, what, worst->amount, unit, allowed, good ? "ok" : it != NULL ? "known" : "FAILS", worst->step, worst->what);
			fclose (file);
		}
	}
	if (good)
		return;
	/* known is not forgiven whatever it is: half as much again and it is something new.  The steel ropes
	 * are chaotic, and any of their rows may come out as bad as the worst of them. */
	if (it != NULL && worst->amount > (g_str_has_prefix (scene->name, "steel rope") ? 6.0 : 1.5) * it->was)
	{
		g_test_message ("      that is much more than it was");
		it = NULL;
	}
	if (it == NULL || g_getenv ("LRG_LEDGER_STRICT") != NULL)
		g_test_fail_printf ("%s, %s: %.4g %s at step %u (%s), %.3g is allowed", scene->name, what, worst->amount, unit, worst->step, worst->what, allowed);
}

/* ==== a scene ==== */

static Scene *
scene_new (const gchar *name,
           gdouble      gravity,
           gboolean     soft,
           guint        steps)
{
	Scene *scene = g_new0 (Scene, 1);

	scene->name = name;
	scene->gravity = gravity;
	scene->steps = steps;
	scene->grip = 0.8;
	scene->kept = g_ptr_array_new_with_free_func (g_object_unref);
	if (soft)
	{
		const gchar *substeps = g_getenv ("LRG_LEDGER_SUBSTEPS");

		scene->soft = soft_world (gravity, substeps != NULL ? (guint) g_ascii_strtoull (substeps, NULL, 10) : 4u);
		scene->physics = soft_bodies (scene->soft, gravity);
	}
	else
	{
		const gfloat g[3] = { 0.0f, (gfloat) -gravity, 0.0f };

		scene->physics = lrg_dynamics_world_new ();
		lrg_dynamics_world_set_gravity (scene->physics, g, NULL);
	}
	return scene;
}

static void
scene_floor (Scene *scene)
{
	scene->floor = TRUE;
	scene->statics[scene->n_statics] = soft_box (scene->physics, 0.0, 5.0, 0.5, 5.0, 0.0, -0.5, 0.0);
	scene->static_names[scene->n_statics++] = "floor";
}

static void
scene_body (Scene       *scene,
            guint        id,
            const gchar *name)
{
	/* the air has no part in this */
	g_assert_true (lrg_dynamics_world_set_damping (scene->physics, id, 0.0f, 0.0f, NULL));
	scene->bodies[scene->n_bodies] = id;
	scene->body_names[scene->n_bodies++] = name;
}

static guint
scene_ball (Scene       *scene,
            gdouble      mass,
            gdouble      radius,
            gdouble      x,
            gdouble      y,
            gdouble      z,
            const gchar *name)
{
	g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_sphere ((gfloat) radius);
	const gfloat               at[3] = { (gfloat) x, (gfloat) y, (gfloat) z };
	guint                      id = 0;

	g_assert_true (lrg_dynamics_world_add_body (scene->physics, shape, LRG_DYNAMICS_BODY_DYNAMIC, (gfloat) mass, at, NULL, &id, NULL));
	scene_body (scene, id, name);
	return id;
}

/* takes @thing */
static void
scene_thing (Scene       *scene,
             gpointer     thing,
             const gchar *name)
{
	lrg_soft_world_add (scene->soft, LRG_SOFT_THING (thing));
	scene->things[scene->n_things] = thing;
	scene->thing_names[scene->n_things++] = name;
	g_ptr_array_add (scene->kept, thing);
}

/* what the muscles of somebody can have done in the last step at most, J */
static gdouble
find_work (Scene *scene)
{
	LrgLivingBody *body = lrg_living_component_get_body (scene->living);
	LrgRagdoll    *ragdoll = body != NULL ? lrg_living_body_get_ragdoll (body) : NULL;
	gdouble        all = 0.0;
	guint          i, k;

	for (i = 0; ragdoll != NULL && i < lrg_ragdoll_get_part_count (ragdoll); i++)
	{
		const gint parent = lrg_ragdoll_get_part_parent (ragdoll, i);
		gfloat     torque[3], w[2][3];
		gdouble    t[3], turns[3];

		if (parent < 0 || !lrg_living_body_get_joint_torque (body, scene->body_names[i], torque))
			continue;
		lrg_dynamics_world_get_angular_velocity (scene->physics, lrg_ragdoll_get_body (ragdoll, i), w[0], NULL);
		lrg_dynamics_world_get_angular_velocity (scene->physics, lrg_ragdoll_get_body (ragdoll, (guint) parent), w[1], NULL);
		for (k = 0; k < 3; k++)
		{
			t[k] = torque[k];
			turns[k] = (gdouble) w[0][k] - w[1][k];
		}
		all += soft_length (t) * soft_length (turns) * FRAME;
	}
	return all;
}

static void
look_at_rest (Scene *scene,
              guint  step,
              Worst *goes)
{
	guint         n, i, k;
	const gfloat *p = lrg_rope_get_points (scene->rope, &n);

	for (i = 0; i < n && step % 15u == 0; i++)
	{
		gdouble      off[3];
		gchar        name[16];

		for (k = 0; k < 3; k++)
			off[k] = (gdouble) p[3 * i + k] - scene->rope_lay[3 * i + k];
		g_snprintf (name, sizeof name, "point %u", i);
		note (goes, soft_length (off), step, name, NULL);
	}
	if (step % 15u == 0)
		memcpy (scene->rope_lay, p, 3 * n * sizeof *p);
	memcpy (scene->rope_was, p, 3 * n * sizeof *p);
}

/* What the soft solver did on the bodies in this step.  One that has left its reach keeps its numbers for two
 * frames more: the same three to the bit are old ones. */
static void
add_worked (Scene *scene)
{
	guint i, k;

	for (i = 0; scene->soft != NULL && i < scene->n_bodies; i++)
	{
		gdouble one[3];

		if (!_lrg_soft_world_get_worked (scene->soft, scene->bodies[i], one) || memcmp (one, scene->frame[i], sizeof one) == 0)
			continue;
		memcpy (scene->frame[i], one, sizeof one);
		for (k = 0; k < 3; k++)
			scene->worked[k] += one[k];
	}
}

/* Where what is not explained comes in, exactly; J, above 0: gone.  @worked: since @then.
 *  soft side: what soft things lost, less their heat and what they did on bodies;
 *  their joints: those that the soft solver has in its own system;
 *  the rest: what it did on bodies by itself, beside touches (its steps, what it pays back), and what was
 *  lost when it handed them over. */
static void
say_seam (Scene         *scene,
          const gchar   *when,
          const Sum     *then,
          const Sum     *now,
          const gdouble *was)
{
	const gdouble touched = scene->worked[0] - was[0], joined = scene->worked[1] - was[1];
	const gdouble all = now->moving + now->high + now->strained - now->early - then->moving - then->high - then->strained + then->early;
	const gdouble bodies = now->on_bodies - then->on_bodies, took = now->took - then->took;
	const gdouble soft = -(all - bodies) - (now->heat - then->heat - took) - touched;

	if (scene->n_things == 0 || scene->n_bodies == 0 || scene->rope != NULL || scene->cloth != NULL)
		return;
	g_test_message ("%s, %s: not explained %+.4g J = soft side %+.4g, its joints %+.4g, steps and hand-over on bodies %+.4g; bodies got %.4g J by touching (%.4g unpaid), contacts, joints and muscles took %.4g", scene->name, when,
	                -all - (now->heat - then->heat), soft, -joined, touched + joined - (bodies + took), touched, scene->worked[2] - was[2], took);
}

/* by what took it */
static void
say_heat (Scene *scene)
{
	LrgSoftWarmth all = { 0 };
	gdouble       rubbed = 0.0, struck = 0.0, one, other;
	gfloat        most = 0.0f, warmest;
	guint         i;

	for (i = 0; i < scene->n_things; i++)
	{
		LrgSoftWarmth books;

		lrg_soft_thing_get_warmth (scene->things[i], &books);
		all.damped += books.damped;
		all.bent += books.bent;
		all.torn += books.torn;
		all.rubbed += books.rubbed + books.handed;
		(void) lrg_soft_thing_get_temperature (scene->things[i], &warmest, NULL);
		most = MAX (most, warmest - 293.15f);
	}
	for (i = 0; i < scene->n_bodies + scene->n_statics; i++)
	{
		(void) lrg_dynamics_world_get_body_losses (scene->physics, i < scene->n_bodies ? scene->bodies[i] : scene->statics[i - scene->n_bodies], &one, &other);
		rubbed += one;
		struck += other;
	}
	g_test_message ("%s: soft things damped %.3g, bent %.3g, rubbed %.3g, tore %.3g J; bodies rubbed %.3g, struck %.3g, joints took %.3g J; warmest %+.2g K", scene->name, all.damped, all.bent, all.rubbed, all.torn,
	                rubbed, struck, lrg_dynamics_world_get_joint_losses (scene->physics), most);
}

static void
scene_run (Scene *scene)
{
	Sum     before, now, first, late;
	gdouble none[3] = { 0.0, 0.0, 0.0 }, late_worked[3] = { 0.0, 0.0, 0.0 };
	Worst   energy = { 0.0, 0, "" }, linear = { 0.0, 0, "" }, angular = { 0.0, 0, "" }, deep = { 0.0, 0, "" }, goes = { 0.0, 0, "" }, balance = { 0.0, 0, "" };
	gdouble had = 0.0, missing = 0.0;
	gdouble least = 0.0, lost = 0.0, size = 0.0, spin_size = 0.0, jump = 0.0, highest = 0.0;
	guint   i, k, jumped = 0;

	/* nothing is to be put to rest: that would take from the books */
	g_assert_true (lrg_dynamics_world_set_sleep (scene->physics, 0.0f, 100000, NULL));
	if (scene->rope != NULL)
	{
		const gfloat *p = lrg_rope_get_points (scene->rope, &k);

		scene->rope_was = g_memdup2 (p, 3 * k * sizeof *p);
		scene->rope_lay = g_memdup2 (p, 3 * k * sizeof *p);
	}
	if (g_getenv ("LRG_LEDGER_KEPT") != NULL)
	{
		lrg_dynamics_world_set_keeps_spin (scene->physics, TRUE);
		lrg_dynamics_world_set_pushes_at_one_place (scene->physics, TRUE);
		if (scene->cloth != NULL)
			g_object_set (scene->cloth, "steady-compliance", TRUE, NULL);
	}
	/* what is lost warms them.  Nothing moves otherwise for it, until something is a degree warmer */
	lrg_dynamics_world_set_counts_losses (scene->physics, TRUE);
	for (i = 0; i < scene->n_things; i++)
		lrg_soft_thing_set_warms (scene->things[i], 1.0);
	scene->heat_before = find_heat (scene);
	sum_up (scene, &before);
	had = before.moving + before.high + before.strained - before.early;
	first = late = before;
	least = before.moving + before.high + before.strained;
	for (i = 1; i <= scene->steps; i++)
	{
		gdouble all, was = before.moving + before.high + before.strained - scene->put_in, off[3], far_off[3];

		if (scene->turn != NULL)
			scene->turn (scene, i);
		if (scene->level != NULL)
			lrg_world3d_step (scene->level, (gfloat) FRAME);
		else
			lrg_dynamics_world_step (scene->physics, (gfloat) FRAME, NULL, NULL);
		add_worked (scene);
		if (scene->living != NULL)
			scene->put_in += find_work (scene);
		if (scene->cloth != NULL)
			lrg_cloth_step (scene->cloth, (gfloat) FRAME);
		sum_up (scene, &now);
		all = now.moving + now.high + now.strained - scene->put_in;
		if (i <= scene->from)
			least = all;
		else
		{
			gchar parts[96];

			g_snprintf (parts, sizeof parts, "motion %+.3g, height %+.3g, strain %+.3g J in that step", now.moving - before.moving, now.high - before.high, now.strained - before.strained);
			note (&energy, all - least, i, parts, NULL);
			if (all - was > jump)
			{
				jump = all - was;
				jumped = i;
			}
			least = MIN (least, all);
			lost += MAX (was - all, 0.0);
		}
		if (i == scene->from)
		{
			scene->heat_before += now.heat;
			had = now.moving + now.high + now.strained - now.early;
			first = now;
			first.heat = 0.0;
			memset (scene->worked, 0, sizeof scene->worked);
		}
		else if (i > scene->from)
		{
			/* above 0: gone, and nobody says where; below: there is more than there was */
			missing = had - now.moving - now.high - now.strained + now.early - now.heat;
			note (&balance, fabs (missing), i, missing > 0.0 ? "gone without heat" : "more than there was", NULL);
		}
		if (i + 60u == scene->steps)
		{
			late = now;
			memcpy (late_worked, scene->worked, sizeof late_worked);
		}
		highest = MAX (highest, now.moving);
		if (scene->rope != NULL)
			look_at_rest (scene, i, &goes);
		for (k = 0; k < 3; k++)
		{
			off[k] = now.p[k] - before.p[k];
			/* weight turns about the origin as a push at the centre of mass would: its
			 * part is taken out where there is no floor, and there alone it is asked for */
			far_off[k] = now.spin[k] - before.spin[k];
		}
		off[1] += now.mass * scene->gravity * FRAME;
		size = MAX (size, now.size);
		spin_size = MAX (spin_size, now.spin_size);
		if (scene->held)
			;
		else if (scene->floor && (scene->sideways || MIN (now.lowest, before.lowest) < 0.02))
		{
			const gdouble weight = now.mass * scene->gravity * FRAME;

			note (&linear, -off[1] / weight, i, "pulled down by the floor", NULL);
			if (!scene->sideways)
				note (&linear, (sqrt (off[0] * off[0] + off[2] * off[2]) - scene->grip * MAX (off[1], 0.0)) / weight, i, "pushed sideways by more than friction", NULL);
		}
		else if (scene->floor)
			note (&linear, soft_length (off) / (now.mass * scene->gravity * FRAME), i, "in the air", NULL);
		else
		{
			note (&linear, soft_length (off) / MAX (size, 1e-12), i, "nothing outside", NULL);
			note (&angular, soft_length (far_off) / MAX (spin_size, 1e-12), i, "nothing outside", NULL);
		}
		if (g_getenv ("LRG_LEDGER_STEPS") != NULL)
			g_test_message ("%s, step %u: motion %.4g, height %.4g, strain %.4g, all %.4g J", scene->name, i, now.moving, now.high, now.strained, all);
		look_for_depth (scene, i, &deep);
		before = now;
	}
	g_test_message ("%s: began with %.4g J to lose, lost %.4g J; at most %.4g J in motion; most in one step: %+.4g J at step %u; muscles gave %.4g J at most", scene->name, scene->scale, lost, highest, jump, jumped, scene->put_in);
	g_test_message ("%s: %.4g J of heat; in the end %+.4g J (%.1f %% of what was lost) are not explained", scene->name, before.heat, missing,
	                100.0 * missing / MAX (fabs (before.heat + missing), 1e-12));
	say_heat (scene);
	say_seam (scene, "all of it", &first, &before, none);
	say_seam (scene, "the last second", &late, &before, late_worked);
	judge (scene, "energy", "J", &energy, MORE_ENERGY * scene->scale);
	judge (scene, "with heat", "J", &balance, MORE_ENERGY * scene->scale);
	if (!scene->held)
		judge (scene, "momentum", scene->floor ? "Mg dt" : "of p", &linear, scene->floor ? HOLDS_MOMENTUM : MORE_MOMENTUM);
	else
		g_test_message ("not asked: momentum of \"%s\": the push of what holds it is not in the public API", scene->name);
	if (!scene->floor && !scene->held)
		judge (scene, "spin", "of L", &angular, MORE_MOMENTUM);
	if (scene->rope != NULL)
		judge (scene, "lies still", "m", &goes, STILL);
	judge (scene, "overlap", "m", &deep, scene->head != 0 ? DEEP_HAIR : DEEP);

	for (i = 0; i < scene->n_bodies; i++)
		g_free (scene->own_names[i]);
	g_clear_object (&scene->soft);
	g_clear_object (&scene->physics);
	g_clear_object (&scene->level);
	g_ptr_array_unref (scene->kept);
	g_free (scene->cloth_mass);
	g_free (scene->rope_was);
	g_free (scene->rope_lay);
	g_free (scene);
}

/* ==== the scenes ==== */

/* a ball that falls on a block, which is free to go */
static void
test_ball_on_block (void)
{
	Scene *scene = scene_new ("ball on block", G, FALSE, 120);

	scene_floor (scene);
	scene_body (scene, soft_box (scene->physics, 8.0, 0.2, 0.1, 0.2, 0.0, 0.1, 0.0), "block");
	(void) scene_ball (scene, 2.0, 0.1, 0.05, 0.8, 0.0, "ball");
	scene->scale = 2.0 * G * 0.5;
	scene_run (scene);
}

/* and one that falls on a soft one */
static void
test_ball_on_jelly (void)
{
	Scene              *scene = scene_new ("ball on soft block", G, TRUE, 120);
	g_autoptr(LrgStuff) stuff = soft_stuff (1000.0, 3e4, 0.45, 0.2);
	const gfloat        half[3] = { 0.2f, 0.1f, 0.2f };
	LrgSoftBody        *block = lrg_soft_body_new_box (stuff, half, 0.1);
	gfloat              m[16];

	scene_floor (scene);
	soft_matrix (0, 0.1, 0, m);
	lrg_soft_body_place (block, m);
	scene_thing (scene, block, "soft block");
	(void) scene_ball (scene, 2.0, 0.08, 0.03, 0.68, 0.0, "ball");
	scene->scale = 2.0 * G * 0.4;
	scene_run (scene);
}

/* a sheet over a box, and a ball on it */
static void
test_ball_on_cloth (void)
{
	Scene       *scene = scene_new ("ball on cloth over a box", G, FALSE, 150);
	const gfloat start[3] = { -0.5f, 0.42f, -0.5f }, u[3] = { 1.0f / 24.0f, 0.0f, 0.0f }, w[3] = { 0.0f, 0.0f, 1.0f / 24.0f }, down[3] = { 0.0f, (gfloat) -G, 0.0f };

	scene_floor (scene);
	scene->statics[scene->n_statics] = soft_box (scene->physics, 0.0, 0.3, 0.2, 0.3, 0.0, 0.2, 0.0);
	scene->static_names[scene->n_statics++] = "box";
	scene->sideways = TRUE;
	scene->cloth = lrg_cloth_new ();
	g_ptr_array_add (scene->kept, scene->cloth);
	g_assert_true (lrg_cloth_set_grid (scene->cloth, 25, 25, start, u, w, NULL));
	lrg_cloth_set_gravity (scene->cloth, down);
	lrg_cloth_set_dynamics_world (scene->cloth, scene->physics, G_MAXUINT32);
	lrg_cloth_set_keeps_apart (scene->cloth, TRUE);
	g_object_set (scene->cloth, "damping", 0.0f, "drag", 0.0f, NULL);
	scene->cloth_mass = find_cloth_mass (scene->cloth);
	(void) scene_ball (scene, 2.0, 0.1, 0.05, 1.2, 0.0, "ball");
	scene->scale = 2.0 * G * 0.7;
	scene_run (scene);
}

/* 20 cm of springs, foam and cover */
static LrgSoftBody *
make_mattress (void)
{
	g_autoptr(LrgStuff)       steel = lrg_stuff_find ("hard-steel"), cotton = lrg_stuff_find ("cotton"), foam_stuff = lrg_stuff_find ("seat-foam");
	const gfloat              half[3] = { 0.95f, 0.1f, 0.45f };
	LrgSoftBody              *body = lrg_soft_body_new_box (cotton, half, 0.1);
	g_autoptr(LrgSoftFilling) springs = lrg_soft_filling_new_springs (steel, 0.0019, 0.055, 5, 0.15, (guint) (250 * 1.9 * 0.9 + 0.5));
	g_autoptr(LrgSoftFilling) foam = lrg_soft_filling_new (foam_stuff, 38.8 * 1.9 * 0.9 * 0.05);

	g_assert_true (lrg_soft_body_add_filling (body, springs, 0.15));
	g_assert_true (lrg_soft_body_add_filling (body, foam, 0.05));
	g_assert_true (lrg_soft_body_set_cover (body, cotton, 4e-4, 0.0));
	return body;
}

/* somebody without strength falls flat on the back, on a mattress that has @gap under it */
static void
fall_on_mattress (const gchar *name,
                  gdouble      gap)
{
	Scene                     *scene = scene_new (name, G, TRUE, 180);
	g_autofree gchar          *path = g_test_build_filename (G_TEST_DIST, "..", "examples", "data", "photoreal-game", "people", "person.rig.yaml", NULL);
	g_autoptr(GError)          error = NULL;
	g_autoptr(LrgRig)          rig = lrg_rig_new_from_file (path, &error);
	g_autoptr(LrgSkeleton)     skeleton = NULL;
	g_autoptr(LrgPhysicsAsset) asset = NULL;
	LrgRagdoll                *limp;
	LrgSoftBody               *bed = make_mattress ();
	LrgBonePose                root;
	gfloat                     m[16];
	guint                      i;

	g_assert_no_error (error);
	scene_floor (scene);
	soft_matrix (0, 0.1 + gap + 1e-4, 0, m);
	lrg_soft_body_place (bed, m);
	scene_thing (scene, bed, "mattress");
	skeleton = lrg_rig_create_skeleton (rig);
	asset = lrg_physics_asset_new_for_person (rig, 75.0, 0.0, &error);
	g_assert_no_error (error);
	limp = lrg_ragdoll_new (asset, skeleton, &error);
	g_assert_no_error (error);
	g_ptr_array_add (scene->kept, limp);
	/* the head towards -x, the face up */
	lrg_bone_pose_set_identity (&root);
	root.position_x = 0.85f;
	root.position_y = (gfloat) (0.2 + gap + 0.2 + 0.2);
	root.rotation_z = root.rotation_w = 0.70710678f;
	lrg_ragdoll_set_root_transform (limp, &root);
	g_assert_true (lrg_ragdoll_add_to_world (limp, scene->physics, &error));
	g_assert_no_error (error);
	for (i = 0; i < lrg_ragdoll_get_part_count (limp); i++)
	{
		scene->own_names[i] = g_strdup (lrg_physics_asset_get_part (asset, i)->bone);
		scene_body (scene, lrg_ragdoll_get_body (limp, i), scene->own_names[i]);
	}
	scene->scale = 75.0 * G * 0.3;
	scene_run (scene);
}

static void
test_mattress (void)
{
	fall_on_mattress ("limp on mattress", 0.0);
}

static void
test_mattress_gap (void)
{
	fall_on_mattress ("limp, 2.5 cm under it", 0.025);
	fall_on_mattress ("limp, 3 cm under it", 0.03);
	fall_on_mattress ("limp, 4 cm under it", 0.04);
}

/* somebody who lives, with muscles and flesh, is pushed onto a mattress of coarse cells that is held
 * at its underside, 2.5 cm over the bedstead.  Its hands press on it as they catch the fall.  Of twelve
 * such pushes three flung somebody away on epic/soft at 5d37402e; this is one of them. */
static void
test_living (void)
{
	Scene                        *scene = g_new0 (Scene, 1);
	gchar                        *dir = living_write_person ();
	g_autoptr(LrgLevelSerializer) reader = lrg_level_serializer_new ();
	g_autoptr(LrgLevel)           level = NULL;
	g_autoptr(GArray)             ids = NULL;
	g_autoptr(GPtrArray)          found = NULL;
	g_autoptr(GError)             error = NULL;
	const gfloat                  push[3] = { -80.75f, 0.0f, -6.0f };
	LrgRagdoll                   *ragdoll;
	guint                         i;

	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	scene->name = "living, 2.5 cm under it";
	scene->gravity = G;
	scene->steps = 200;
	scene->kept = g_ptr_array_new_with_free_func (g_object_unref);
	scene->floor = scene->held = TRUE;
	scene->level = lrg_world3d_new ();
	level = lrg_level_serializer_load_from_data (reader,
	                                             "type: level\nname: t\nmaterials: {flesh: on, living: on, soft: on, heat: {from-losses: 1}}\nnodes:\n"
	                                             "  - name: Floor\n    transform: {location: [0, -0.5, 0]}\n"
	                                             "    physics: {body: static, shapes: [{kind: box, half_extents: [20, 0.5, 20]}]}\n"
	                                             "  - name: Bedstead\n    transform: {location: [-0.95, 0.1275, 0]}\n"
	                                             "    physics: {body: static, shapes: [{kind: box, half_extents: [0.62, 0.1275, 0.97]}]}\n"
	                                             "  - name: Mattress\n    transform: {location: [-0.95, 0.38, 0]}\n    components:\n"
	                                             "    - {type: mesh-renderer, props: {}}\n"
	                                             "    - {type: cushion3d, props: {shape: box, layers: \"springs 0.14, seat-foam 0.04, wool-filling\", size-x: 1.2, size-y: 0.2, size-z: 1.9, held: bottom, cell: 0.24, sounds: false}}\n"
	                                             "  - name: Sam\n    components:\n"
	                                             "      - {type: person3d, props: {person-path: p.person.yaml, body-mass: 68, wait: true}}\n"
	                                             "      - {type: living3d, props: {female: 0.5, rises: false}}\n"
	                                             "      - {type: flesh3d, props: {female: 0.5}}\n",
	                                             -1, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_level_instantiate_3d_with_base_dir (level, scene->level, NULL, dir, &error));
	scene->physics = g_object_ref (lrg_world3d_ensure_physics (scene->level));
	scene->soft = g_object_ref (lrg_soft_world_get_for_level (scene->level));
	found = lrg_world3d_find_with_component (scene->level, LRG_TYPE_LIVING_COMPONENT);
	g_assert_cmpuint (found->len, ==, 1);
	scene->living = LRG_LIVING_COMPONENT (lrg_entity3d_get_component (g_ptr_array_index (found, 0), LRG_TYPE_LIVING_COMPONENT));
	ids = lrg_dynamics_world_get_body_ids (scene->physics);
	for (i = 0; i < ids->len && scene->n_statics < 2; i++)
	{
		const guint         id = g_array_index (ids, guint, i);
		LrgDynamicsBodyKind kind;

		if (lrg_dynamics_world_get_body_kind (scene->physics, id, &kind, NULL) && kind == LRG_DYNAMICS_BODY_STATIC)
		{
			gfloat at[3];

			soft_place (scene->physics, id, at);
			scene->static_names[scene->n_statics] = at[1] < 0.0f ? "floor" : "bedstead";
			scene->statics[scene->n_statics++] = id;
		}
	}
	for (i = 0; i < 5; i++)
		lrg_world3d_step (scene->level, (gfloat) FRAME);
	g_assert_true (lrg_living_component_push (scene->living, "chest", push, NULL));
	for (i = 0; i < 8; i++)
		lrg_world3d_step (scene->level, (gfloat) FRAME);
	g_assert_nonnull (lrg_living_component_get_body (scene->living));
	ragdoll = lrg_living_body_get_ragdoll (lrg_living_component_get_body (scene->living));
	for (i = 0; i < lrg_ragdoll_get_part_count (ragdoll); i++)
	{
		scene->own_names[i] = g_strdup (lrg_physics_asset_get_part (lrg_ragdoll_get_asset (ragdoll), i)->bone);
		scene_body (scene, lrg_ragdoll_get_body (ragdoll, i), scene->own_names[i]);
	}
	{
		LrgCushionComponent *bed = LRG_CUSHION_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (scene->level, "Mattress"), LRG_TYPE_CUSHION_COMPONENT));

		scene->things[0] = LRG_SOFT_THING (lrg_cushion_component_get_body (bed));
		scene->thing_names[0] = "mattress";
		scene->n_things = 1;
	}
	scene->scale = 68.0 * G * 0.5;
	scene_run (scene);
	living_remove_person (dir);
}

/* A rope that was let down over something, has had four seconds to come to rest, and lies there. */
static void
lie_there (const gchar *name,
           const gchar *what,
           const gchar *material,
           gdouble      radius,
           gdouble      aside,
           gdouble      along)
{
	static const gchar *const over[] = {
		"",
		"  - name: Under\n    transform: {location: [0, 0.12, 0]}\n    physics: {body: static, shapes: [{kind: box, half_extents: [0.25, 0.12, 0.3]}]}\n", ""
	};
	const guint                   which = g_str_equal (what, "pillow") ? 0 : g_str_equal (what, "box") ? 1 : 2;
	Scene                        *scene = g_new0 (Scene, 1);
	g_autoptr(LrgLevelSerializer) reader = lrg_level_serializer_new ();
	g_autoptr(LrgLevel)           level = NULL;
	g_autoptr(LrgStuff)           stuff = lrg_stuff_find (material);
	g_autoptr(GArray)             ids = NULL;
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *text = NULL;
	g_autofree gchar             *under = NULL;
	LrgRopeComponent             *rope;
	guint                         i;

	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	scene->name = name;
	scene->gravity = G;
	scene->steps = 240;
	scene->kept = g_ptr_array_new_with_free_func (g_object_unref);
	scene->floor = scene->held = TRUE;
	scene->level = lrg_world3d_new ();
	/* the pillow is put aside a little, for what a rope does there hangs on millimetres */
	under = which == 0 ? g_strdup_printf ("  - name: Under\n    transform: {location: [%g, 0.1, %g]}\n    components:\n    - {type: mesh-renderer, props: {}}\n    - {type: cushion3d, props: {sounds: false}}\n", aside, along) : g_strdup (over[which]);
	text = g_strdup_printf ("type: level\nname: t\nmaterials: {soft: on, heat: {from-losses: 1}}\nnodes:\n"
	                        "  - name: Floor\n    transform: {location: [0, -0.5, 0]}\n"
	                        "    physics: {body: static, shapes: [{kind: box, half_extents: [20, 0.5, 20]}]}\n%s"
	                        "  - name: Rope\n    transform: {location: [0, 0.4, 0.02]}\n    components:\n    - {type: mesh-renderer, props: {}}\n"
	                        "    - {type: rope3d, props: {from-x: -0.6, from-y: 0.8, to-x: 0.6, to-y: 1.2, to-z: 0.02, length: 1.7, radius: %g, segments: 32, material: %s}}\n",
	                        under, radius, material);
	level = lrg_level_serializer_load_from_data (reader, text, -1, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_level_instantiate_3d (level, scene->level, NULL, &error));
	scene->physics = g_object_ref (lrg_world3d_ensure_physics (scene->level));
	scene->soft = g_object_ref (lrg_soft_world_get_for_level (scene->level));
	rope = LRG_ROPE_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (scene->level, "Rope"), LRG_TYPE_ROPE_COMPONENT));
	for (i = 0; i <= 300; i++)
	{
		const gfloat down = 0.8f * MIN (i, 60u) / 60.0f;

		g_object_set (rope, "from-y", 0.8f - down, "to-y", 1.2f - down, NULL);
		lrg_world3d_step (scene->level, (gfloat) FRAME);
	}
	scene->rope = lrg_rope_component_get_rope (rope);
	scene->rope_radius = radius;
	scene->rope_mass = lrg_stuff_ask (stuff, "density") * G_PI * radius * radius * 1.7;
	ids = lrg_dynamics_world_get_body_ids (scene->physics);
	for (i = 0; i < ids->len; i++)
	{
		gfloat at[3];

		soft_place (scene->physics, g_array_index (ids, guint, i), at);
		scene->static_names[scene->n_statics] = at[1] < 0.0f ? "floor" : "box";
		scene->statics[scene->n_statics++] = g_array_index (ids, guint, i);
	}
	if (which == 0)
	{
		scene->things[0] = LRG_SOFT_THING (lrg_cushion_component_get_body (LRG_CUSHION_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (scene->level, "Under"), LRG_TYPE_CUSHION_COMPONENT))));
		scene->thing_names[0] = "pillow";
		scene->n_things = 1;
	}
	scene->scale = scene->rope_mass * G * 0.4;
	scene_run (scene);
}

static void
test_rope (void)
{
	lie_there ("rope on the floor", "floor", "hemp-rope", 0.006, 0.0, 0.0);
	lie_there ("rope over a box", "box", "hemp-rope", 0.006, 0.0, 0.0);
	lie_there ("steel rope over a box", "box", "mild-steel", 0.02, 0.0, 0.0);
	lie_there ("rope over a pillow", "pillow", "hemp-rope", 0.006, 0.0, 0.0);
	/* 16.8 kg of it, from places a centimetre or so apart: of 24 such, 20 crept by more than 1 mm, and in
	 * 12 the books of heat were over the limit */
	lie_there ("steel rope over a pillow", "pillow", "mild-steel", 0.02, 0.0, 0.0);
	lie_there ("steel rope, placing 5", "pillow", "mild-steel", 0.02, 0.060, 0.0);
	lie_there ("steel rope, placing 8", "pillow", "mild-steel", 0.02, 0.024, 0.017);
	lie_there ("steel rope, placing 13", "pillow", "mild-steel", 0.02, 0.012, 0.034);
	lie_there ("steel rope, placing 20", "pillow", "mild-steel", 0.02, 0.024, 0.051);
	lie_there ("steel rope, placing 22", "pillow", "mild-steel", 0.02, 0.048, 0.051);
}

/* a rod that hangs by one end and swings, without damping */
static void
test_rod (void)
{
	Scene              *scene = scene_new ("rod swinging", G, TRUE, 240);
	g_autoptr(LrgStuff) stuff = soft_stuff (1000.0, 1e8, 0.35, 0.0);
	LrgSoftRods        *rods = lrg_soft_rods_new (stuff);

	(void) soft_bar (rods, 0.5, 0.005, 11);
	g_assert_true (lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_PINNED, 0));
	scene_thing (scene, rods, "rod");
	scene->held = TRUE;
	scene->scale = lrg_soft_thing_get_mass (LRG_SOFT_THING (rods)) * G * 0.25;
	scene_run (scene);
}

/* two soft balls meet in empty space, not quite head on */
static void
test_two_soft (void)
{
	Scene              *scene = scene_new ("two soft balls", 0.0, TRUE, 90);
	g_autoptr(LrgStuff) stuff = soft_stuff (1000.0, 5e4, 0.4, 0.2);
	guint               i;

	for (i = 0; i < 2; i++)
	{
		LrgSoftBody *ball = lrg_soft_body_new_ball (stuff, 0.1, 0.05);
		const gfloat fast[3] = { i == 0 ? 1.0f : -1.0f, 0.0f, 0.0f };
		gfloat       m[16];

		soft_matrix (i == 0 ? -0.2 : 0.2, i == 0 ? -0.03 : 0.03, 0, m);
		lrg_soft_body_place (ball, m);
		lrg_soft_body_set_velocity (ball, fast, NULL);
		scene_thing (scene, ball, i == 0 ? "left ball" : "right ball");
	}
	{
		Sum sum;

		sum_up (scene, &sum);
		scene->scale = sum.moving;
	}
	scene_run (scene);
}

/* the head goes round by a right angle in a quarter of a second and stands still */
static void
turn_head (gpointer data,
           guint    step)
{
	Scene        *scene = data;
	const gdouble t = MIN (step / 15.0, 1.0), turn = 0.5 * G_PI * t * t * (3.0 - 2.0 * t);

	soft_matrix (0.0, 0.0, 0.0, scene->head_at);
	scene->head_at[0] = scene->head_at[10] = (gfloat) cos (turn);
	scene->head_at[8] = (gfloat) sin (turn);
	scene->head_at[2] = -scene->head_at[8];
	lrg_soft_rods_set_frame (LRG_SOFT_RODS (scene->things[0]), 0, scene->head_at);
	g_assert_true (lrg_soft_world_move_collider (scene->soft, scene->head, scene->head_at));
}

static void
test_hair (void)
{
	Scene              *scene = scene_new ("hair after a head turn", G, TRUE, 180);
	g_autoptr(LrgStuff) stuff = soft_stuff (1320.0, 4e9, 0.35, 0.1);
	LrgSoftRods        *rods = lrg_soft_rods_new (stuff);
	const gfloat        r = 5e-5f;
	guint               i, j;

	for (j = 0; j < 12; j++)
	{
		const gdouble way = 2.0 * G_PI * j / 12.0;
		gfloat        points[3 * 9];

		for (i = 0; i < 9; i++)
		{
			/* from the crown over the round of the head and down */
			const gdouble s = 0.25 * i / 8.0, a = MIN (0.35 + s / 0.0905, 0.5 * G_PI), down = MAX (s - 0.0905 * (0.5 * G_PI - 0.35), 0.0);

			points[3 * i] = (gfloat) (0.0905 * sin (a) * cos (way));
			points[3 * i + 1] = (gfloat) (0.0905 * cos (a) - down);
			points[3 * i + 2] = (gfloat) (0.0905 * sin (a) * sin (way));
		}
		g_assert_cmpuint (lrg_soft_rods_add (rods, points, 9, &r, 1), ==, j);
	}
	soft_matrix (0, 0, 0, scene->head_at);
	lrg_soft_rods_jump_frame (rods, 0, scene->head_at);
	for (j = 0; j < 12; j++)
		g_assert_true (lrg_soft_rods_hold (rods, j, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0));
	scene_thing (scene, rods, "hair");
	scene->head_shape = lrg_physics_shape_new_sphere (0.09f);
	g_ptr_array_add (scene->kept, scene->head_shape);
	scene->head = lrg_soft_world_add_collider (scene->soft, scene->head_shape, scene->head_at);
	scene->turn = turn_head;
	scene->from = 16;
	scene->held = TRUE;
	/* as if all of it fell by its length: what the turn puts in is not in the API */
	scene->scale = lrg_soft_thing_get_mass (LRG_SOFT_THING (rods)) * G * 0.25;
	scene_run (scene);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/physics-ledger/ball-on-block", test_ball_on_block);
	g_test_add_func ("/physics-ledger/ball-on-jelly", test_ball_on_jelly);
	g_test_add_func ("/physics-ledger/ball-on-cloth", test_ball_on_cloth);
	g_test_add_func ("/physics-ledger/mattress", test_mattress);
	g_test_add_func ("/physics-ledger/mattress-gap", test_mattress_gap);
	g_test_add_func ("/physics-ledger/living", test_living);
	g_test_add_func ("/physics-ledger/rope", test_rope);
	g_test_add_func ("/physics-ledger/rod", test_rod);
	g_test_add_func ("/physics-ledger/two-soft", test_two_soft);
	g_test_add_func ("/physics-ledger/hair", test_hair);
	return g_test_run ();
}
