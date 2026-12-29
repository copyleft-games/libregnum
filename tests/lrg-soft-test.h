/* lrg-soft-test.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the tests of src/soft/ share: materials that are typed in, so that nothing here
 * depends on the library, and a world without air.
 */

#pragma once

#include <math.h>
#include <string.h>

#include <libregnum.h>

#include "lrg-physics-check.h"

#define FRAME (1.0 / 60.0)

G_GNUC_UNUSED static LrgStuff *
soft_stuff (gdouble density,
            gdouble stiffness,
            gdouble poisson,
            gdouble damping)
{
	LrgStuff *stuff = lrg_stuff_new ();

	lrg_stuff_set_number (stuff, "density", density);
	lrg_stuff_set_number (stuff, "stiffness", stiffness);
	lrg_stuff_set_number (stuff, "poisson-ratio", poisson);
	lrg_stuff_set_number (stuff, "damping", damping);
	return stuff;
}

G_GNUC_UNUSED static LrgSoftWorld *
soft_world (gdouble gravity,
            guint   substeps)
{
	LrgSoftWorld *world = lrg_soft_world_new ();
	const gfloat  g[3] = { 0.0f, (gfloat) -gravity, 0.0f };

	lrg_soft_world_set_air (world, 0.0, NULL);
	lrg_soft_world_set_gravity (world, g);
	lrg_soft_world_set_quality (world, substeps, 200);
	return world;
}

/* bodies under the same gravity, and a soft world that goes with them */
G_GNUC_UNUSED static LrgDynamicsWorld *
soft_bodies (LrgSoftWorld *world,
             gdouble       gravity)
{
	LrgDynamicsWorld *physics = lrg_dynamics_world_new ();
	const gfloat      g[3] = { 0.0f, (gfloat) -gravity, 0.0f };

	lrg_dynamics_world_set_gravity (physics, g, NULL);
	lrg_soft_world_set_physics (world, physics, G_MAXUINT32);
	return physics;
}

G_GNUC_UNUSED static guint
soft_box (LrgDynamicsWorld *physics,
          gdouble           mass,
          gdouble           half_x,
          gdouble           half_y,
          gdouble           half_z,
          gdouble           x,
          gdouble           y,
          gdouble           z)
{
	g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_box ((gfloat) half_x, (gfloat) half_y, (gfloat) half_z);
	const gfloat               at[3] = { (gfloat) x, (gfloat) y, (gfloat) z };
	guint                      id = 0;

	g_assert_true (lrg_dynamics_world_add_body (physics, shape, mass > 0.0 ? LRG_DYNAMICS_BODY_DYNAMIC : LRG_DYNAMICS_BODY_STATIC, (gfloat) mass, at, NULL, &id, NULL));
	return id;
}

G_GNUC_UNUSED static void
soft_place (LrgDynamicsWorld *physics,
            guint             body,
            gfloat           *out)
{
	g_assert_true (lrg_dynamics_world_get_position (physics, body, out, NULL));
}

/* a straight strand of @n nodes from a place along x */
G_GNUC_UNUSED static guint
soft_bar (LrgSoftRods *rods,
          gdouble      length,
          gdouble      radius,
          guint        n)
{
	g_autofree gfloat *points = g_new0 (gfloat, 3 * n);
	const gfloat       r = (gfloat) radius;
	guint              i;

	for (i = 0; i < n; i++)
		points[3 * i] = (gfloat) (length * i / (n - 1.0));
	return lrg_soft_rods_add (rods, points, n, &r, 1);
}

G_GNUC_UNUSED static void
soft_matrix (gdouble  x,
             gdouble  y,
             gdouble  z,
             gfloat  *out)
{
	lrg_math3d_identity (out);
	out[12] = (gfloat) x;
	out[13] = (gfloat) y;
	out[14] = (gfloat) z;
}

G_GNUC_UNUSED static void
soft_run (LrgSoftWorld     *world,
          LrgDynamicsWorld *physics,
          gdouble           seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds / FRAME + 0.5); i++)
		if (physics != NULL)
			lrg_dynamics_world_step (physics, (gfloat) FRAME, NULL, NULL);
		else
			lrg_soft_world_step (world, FRAME);
}
