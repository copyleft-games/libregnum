/* test-vehicle-damage.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVehicleDamage: default parts, dents in the vehicle's own frame,
 * parts that detach (with and without a dynamics world), the handling
 * the damage leaves and its exact baselines, the fuel explosion,
 * collisions, routing through an LrgDestructionWorld and the rollback
 * state. Headless: no window, no audio.
 */

#include <math.h>
#include <string.h>
#include "destruction-fixture.h"

#define STEP (1.0 / 60.0)

/* ==========================================================================
 * Fixtures
 * ========================================================================== */

/* new_car:
 * A 1200 kg vehicle with four standard wheels (0 front left, 1 front
 * right, 2 rear left, 3 rear right) and a box shell derived from them:
 * half extents 0.95 x 0.55 x 2.0, standing on the vehicle's position. */
static LrgVehicleDamage *
new_car (const gchar  *id,
         LrgVehicle  **vehicle_out)
{
	g_autoptr(LrgVehicle) vehicle = lrg_vehicle_new ();
	g_autoptr(GError)     error = NULL;
	LrgVehicleDamage     *damage;

	lrg_vehicle_setup_standard_wheels (vehicle, 2.5f, 1.6f, 0.35f);
	damage = lrg_vehicle_damage_new_box_body (id, vehicle, NULL, NULL, 10, &error);
	g_assert_no_error (error);
	g_assert_nonnull (damage);
	if (vehicle_out != NULL)
		*vehicle_out = vehicle;   /* borrowed: the damage model holds it */
	return damage;
}

/* A world with a dynamics world and a ground plane at y = 0. */
typedef struct
{
	LrgDynamicsWorld    *dynamics;
	LrgDestructionWorld *world;
} Scene;

static void
scene_init (Scene    *s,
            gboolean  with_dynamics)
{
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat g[3] = { 0.0f, -9.81f, 0.0f };
	guint        ground;

	memset (s, 0, sizeof (*s));
	s->world = lrg_destruction_world_new ();
	if (with_dynamics)
	{
		s->dynamics = lrg_dynamics_world_new ();
		lrg_dynamics_world_set_gravity (s->dynamics, g, NULL);
		lrg_dynamics_world_add_plane (s->dynamics, up, 0.0f, &ground, NULL);
		lrg_destruction_world_set_dynamics (s->world, s->dynamics);
	}
}

static void
scene_step (Scene *s)
{
	if (s->dynamics != NULL)
		lrg_dynamics_world_step (s->dynamics, (gfloat) STEP, NULL, NULL);
	lrg_destruction_world_step (s->world, STEP);
}

static void
scene_clear (Scene *s)
{
	g_clear_object (&s->world);
	g_clear_object (&s->dynamics);
}

/* front_of:
 * The middle of the vehicle's front face in the world: the body frame's
 * point (0, 0, half length). */
static void
front_of (LrgVehicleDamage *damage,
          gdouble          *point,
          gdouble          *inward)
{
	gfloat m[16];
	guint  k;

	lrg_vehicle_damage_get_transform (damage, m);
	for (k = 0; k < 3; k++)
	{
		point[k] = (gdouble) (m[8 + k] * 2.0f + m[12 + k]);
		inward[k] = -(gdouble) m[8 + k];
	}
}

/* shell_copy:
 * The shell's vertices now. */
static gfloat *
shell_copy (LrgVehicleDamage *damage,
            guint            *n_floats)
{
	const gfloat *pos = lrg_deformable_mesh_get_positions (lrg_vehicle_damage_get_body (damage), n_floats);

	return (gfloat *) g_memdup2 (pos, *n_floats * sizeof (gfloat));
}

/* moved_between:
 * The largest distance a vertex with rest Z in @z0 .. @z1 moved. */
static gdouble
moved_between (LrgVehicleDamage *damage,
               const gfloat     *rest,
               gdouble           z0,
               gdouble           z1)
{
	guint         n = 0;
	const gfloat *pos = lrg_deformable_mesh_get_positions (lrg_vehicle_damage_get_body (damage), &n);
	gdouble       best = 0.0;
	guint         v;

	for (v = 0; v + 2 < n; v += 3)
	{
		gdouble dx = pos[v] - rest[v];
		gdouble dy = pos[v + 1] - rest[v + 1];
		gdouble dz = pos[v + 2] - rest[v + 2];

		if (rest[v + 2] >= z0 && rest[v + 2] <= z1)
			best = MAX (best, sqrt (dx * dx + dy * dy + dz * dz));
	}
	return best;
}

static guint64
checksum_of (gpointer stateful)
{
	return lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (stateful));
}

static GBytes *
state_of (gpointer stateful)
{
	g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (stateful), b);
	return lrg_state_buffer_to_bytes (b);
}

static gboolean
load_into (gpointer   stateful,
           GBytes    *bytes,
           GError   **error)
{
	g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new_from_bytes (bytes);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (stateful), b, error);
}

/* signal counters */
typedef struct
{
	guint detached;
	guint last_index;
	guint last_body;
	guint fuel;
	guint disabled;
	guint state_changes;
	gdouble fuel_radius;
} Counters;

static void
on_part_detached (LrgVehicleDamage *damage,
                  guint             index,
                  guint             body,
                  gpointer          user_data)
{
	Counters *c = user_data;

	c->detached++;
	c->last_index = index;
	c->last_body = body;
}

static void
on_fuel_exploded (LrgVehicleDamage *damage,
                  LrgDamageEvent   *event,
                  gpointer          user_data)
{
	Counters *c = user_data;

	c->fuel++;
	c->fuel_radius = event->radius;
	g_assert_cmpint (event->kind, ==, LRG_DAMAGE_KIND_EXPLOSION);
}

static void
on_disabled (LrgVehicleDamage *damage,
             gpointer          user_data)
{
	((Counters *) user_data)->disabled++;
}

static void
on_state_changed (LrgDestructible      *d,
                  LrgDestructibleState  old_state,
                  LrgDestructibleState  new_state,
                  gpointer              user_data)
{
	((Counters *) user_data)->state_changes++;
}

static void
watch (LrgVehicleDamage *damage,
       Counters         *c)
{
	memset (c, 0, sizeof (*c));
	c->last_index = G_MAXUINT;
	c->last_body = 0;
	g_signal_connect (damage, "part-detached", G_CALLBACK (on_part_detached), c);
	g_signal_connect (damage, "fuel-exploded", G_CALLBACK (on_fuel_exploded), c);
	g_signal_connect (damage, "disabled", G_CALLBACK (on_disabled), c);
	g_signal_connect (damage, "state-changed", G_CALLBACK (on_state_changed), c);
}

/* ==========================================================================
 * Parts
 * ========================================================================== */

static void
test_default_parts (void)
{
	static const gchar *const names[] = {
		"front_bumper", "rear_bumper", "hood", "left_door", "right_door", "roof", "engine", "fuel_tank",
		"wheel_0", "wheel_1", "wheel_2", "wheel_3"
	};
	LrgVehicle                  *vehicle = NULL;
	g_autoptr(LrgVehicleDamage)  damage = new_car ("car", &vehicle);
	LrgVehicleHandling           h;
	gfloat                       offset[3];
	gdouble                      lo[3];
	gdouble                      hi[3];
	guint                        i;

	g_assert_true (lrg_vehicle_damage_get_vehicle (damage) == vehicle);
	g_assert_nonnull (lrg_vehicle_damage_get_body (damage));
	g_assert_cmpuint (lrg_vehicle_damage_get_n_parts (damage), ==, G_N_ELEMENTS (names));
	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		g_assert_cmpstr (lrg_vehicle_damage_get_part_name (damage, i), ==, names[i]);
		g_assert_cmpint (lrg_vehicle_damage_find_part (damage, names[i]), ==, (gint) i);
		g_assert_cmpfloat (lrg_vehicle_damage_get_part_health (damage, names[i]), >, 0.0);
		g_assert_cmpfloat (lrg_vehicle_damage_get_part_health (damage, names[i]), ==,
		                   lrg_vehicle_damage_get_part_max_health (damage, names[i]));
		g_assert_cmpfloat (lrg_vehicle_damage_get_part_fraction (damage, i), ==, 1.0);
		g_assert_false (lrg_vehicle_damage_is_part_detached (damage, i));
		g_assert_true (lrg_vehicle_damage_get_part_box (damage, i, lo, hi));
		g_assert_true (hi[0] > lo[0] && hi[1] > lo[1] && hi[2] > lo[2]);
	}
	/* past the end and unknown names */
	g_assert_null (lrg_vehicle_damage_get_part_name (damage, 99));
	g_assert_cmpint (lrg_vehicle_damage_find_part (damage, "spoiler"), ==, -1);
	g_assert_cmpfloat (lrg_vehicle_damage_get_part_health (damage, "spoiler"), ==, -1.0);
	g_assert_cmpfloat (lrg_vehicle_damage_get_part_max_health (damage, "spoiler"), ==, -1.0);
	g_assert_cmpfloat (lrg_vehicle_damage_get_part_fraction (damage, 99), ==, -1.0);
	g_assert_false (lrg_vehicle_damage_get_part_box (damage, 99, lo, hi));
	g_assert_false (lrg_vehicle_damage_is_part_detached (damage, 99));
	g_assert_cmpint (lrg_vehicle_damage_get_part_flags (damage, 99), ==, LRG_VEHICLE_PART_NONE);

	/* the roles */
	g_assert_cmpint (lrg_vehicle_damage_get_part_flags (damage, 2), ==, LRG_VEHICLE_PART_DETACHABLE);
	g_assert_cmpint (lrg_vehicle_damage_get_part_flags (damage, 5), ==, LRG_VEHICLE_PART_NONE);
	g_assert_cmpint (lrg_vehicle_damage_get_part_flags (damage, 6), ==, LRG_VEHICLE_PART_CRITICAL);
	g_assert_cmpint (lrg_vehicle_damage_get_part_flags (damage, 7), ==, LRG_VEHICLE_PART_FUEL);
	g_assert_cmpint (lrg_vehicle_damage_get_part_flags (damage, 8), ==,
	                 LRG_VEHICLE_PART_DETACHABLE | LRG_VEHICLE_PART_WHEEL);

	/* the front bumper is at the front, the left door on the left, and
	 * wheel 0 (front left) sits round its wheel's offset below the shell */
	lrg_vehicle_damage_get_part_box (damage, 0, lo, hi);
	g_assert_cmpfloat (lo[2], >, 1.5);
	lrg_vehicle_damage_get_part_box (damage, 3, lo, hi);
	g_assert_cmpfloat (hi[0], <, 0.0);
	lrg_vehicle_damage_get_part_box (damage, 8, lo, hi);
	g_assert_cmpfloat (hi[0], <, 0.0);
	g_assert_cmpfloat (lo[2], >, 0.0);
	lrg_vehicle_damage_get_body_offset (damage, offset);
	g_assert_cmpfloat_with_epsilon (0.5 * (lo[1] + hi[1]), -(gdouble) offset[1], 1e-6);
	g_assert_cmpfloat_with_epsilon (offset[1], 0.55, 1e-6);

	/* adding them again adds nothing */
	g_assert_cmpuint (lrg_vehicle_damage_add_default_parts (damage), ==, 0);

	/* an undamaged vehicle: everything exactly 1 */
	g_assert_cmpfloat (lrg_vehicle_damage_get_total_integrity (damage), ==, 1.0);
	g_assert_false (lrg_vehicle_damage_is_disabled (damage));
	g_assert_false (lrg_vehicle_damage_is_fuel_exploded (damage));
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (damage)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);
	lrg_vehicle_damage_get_handling (damage, &h);
	g_assert_cmpfloat (h.engine_power, ==, 1.0);
	g_assert_cmpfloat (h.top_speed, ==, 1.0);
	g_assert_cmpfloat (h.brake, ==, 1.0);
	g_assert_cmpfloat (h.steering_range, ==, 1.0);
	g_assert_cmpfloat (h.steering_pull, ==, 0.0);
	g_assert_cmpfloat (h.drag, ==, 0.0);
	g_assert_cmpuint (h.n_wheels, ==, 4);
	for (i = 0; i < LRG_VEHICLE_DAMAGE_MAX_WHEELS; i++)
		g_assert_cmpfloat (h.wheel_grip[i], ==, 1.0);
}

static void
test_add_part (void)
{
	g_autoptr(LrgVehicle)        vehicle = lrg_vehicle_new ();
	g_autoptr(LrgVehicleDamage)  damage = lrg_vehicle_damage_new ("bare", vehicle, NULL, NULL);
	g_autoptr(GError)            error = NULL;
	const gdouble                lo[3] = { -0.5, 0.0, -0.5 };
	const gdouble                hi[3] = { 0.5, 1.0, 0.5 };
	const gdouble                flat[3] = { 0.5, 0.0, 0.5 };
	gdouble                      bmin[3];
	gdouble                      bmax[3];
	gchar                        name[16];
	guint                        i;

	/* a vehicle with parts only: no shell */
	g_assert_null (lrg_vehicle_damage_get_body (damage));
	g_assert_cmpuint (lrg_vehicle_damage_get_n_parts (damage), ==, 0);
	g_assert_cmpfloat (lrg_vehicle_damage_get_total_integrity (damage), ==, 1.0);
	lrg_vehicle_damage_sync_pose (damage);
	/* without parts the bounds are the vehicle's position */
	lrg_vehicle_set_position (vehicle, 3.0f, 1.0f, -2.0f);
	lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (damage), bmin, bmax);
	g_assert_cmpfloat (bmin[0], ==, 3.0);
	g_assert_cmpfloat (bmax[2], ==, -2.0);

	g_assert_cmpint (lrg_vehicle_damage_add_part (damage, "cab", lo, hi, 1000.0, LRG_VEHICLE_PART_NONE, 0, &error), ==, 0);
	g_assert_no_error (error);
	lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (damage), bmin, bmax);
	g_assert_cmpfloat (bmin[0], ==, 2.5);
	g_assert_cmpfloat (bmax[1], ==, 2.0);

	/* the body frame's origin moves the part boxes and the matrix with it */
	{
		const gfloat off[3] = { 0.5f, 1.0f, -0.25f };
		const gfloat zero[3] = { 0.0f, 0.0f, 0.0f };
		gfloat       got[3];
		gfloat       m[16];

		lrg_vehicle_damage_set_body_offset (damage, off);
		lrg_vehicle_damage_get_body_offset (damage, got);
		g_assert_cmpint (memcmp (got, off, sizeof (off)), ==, 0);
		lrg_vehicle_damage_get_transform (damage, m);
		g_assert_cmpfloat (m[12], ==, 3.5f);
		g_assert_cmpfloat (m[13], ==, 2.0f);
		g_assert_cmpfloat (m[14], ==, -2.25f);
		lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (damage), bmin, bmax);
		g_assert_cmpfloat (bmin[0], ==, 3.0);
		g_assert_cmpfloat (bmax[1], ==, 3.0);
		g_assert_cmpfloat (bmin[2], ==, -2.75);
		lrg_vehicle_damage_set_body_offset (damage, zero);
	}

	/* a name twice */
	g_assert_cmpint (lrg_vehicle_damage_add_part (damage, "cab", lo, hi, 1000.0, LRG_VEHICLE_PART_NONE, 0, &error), ==, -1);
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_DUPLICATE);
	g_clear_error (&error);
	/* a box without a volume, a health of 0, a NaN, a wheel index too far, no name */
	g_assert_cmpint (lrg_vehicle_damage_add_part (damage, "a", lo, flat, 1000.0, LRG_VEHICLE_PART_NONE, 0, &error), ==, -1);
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_cmpint (lrg_vehicle_damage_add_part (damage, "a", lo, hi, 0.0, LRG_VEHICLE_PART_NONE, 0, NULL), ==, -1);
	g_assert_cmpint (lrg_vehicle_damage_add_part (damage, "a", lo, hi, NAN, LRG_VEHICLE_PART_NONE, 0, NULL), ==, -1);
	g_assert_cmpint (lrg_vehicle_damage_add_part (damage, "a", lo, hi, 10.0, LRG_VEHICLE_PART_WHEEL,
	                                              LRG_VEHICLE_DAMAGE_MAX_WHEELS, NULL), ==, -1);
	g_assert_cmpint (lrg_vehicle_damage_add_part (damage, "", lo, hi, 10.0, LRG_VEHICLE_PART_NONE, 0, NULL), ==, -1);
	g_assert_cmpuint (lrg_vehicle_damage_get_n_parts (damage), ==, 1);

	/* the list is bounded */
	for (i = 1; i < LRG_VEHICLE_DAMAGE_MAX_PARTS; i++)
	{
		g_snprintf (name, sizeof (name), "p%u", i);
		g_assert_cmpint (lrg_vehicle_damage_add_part (damage, name, lo, hi, 10.0, LRG_VEHICLE_PART_NONE, 0, NULL),
		                 ==, (gint) i);
	}
	g_assert_cmpint (lrg_vehicle_damage_add_part (damage, "one-more", lo, hi, 10.0, LRG_VEHICLE_PART_NONE, 0, &error),
	                 ==, -1);
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);

	/* the default layout without a shell or wheels: the eight zones */
	{
		g_autoptr(LrgVehicleDamage) plain = lrg_vehicle_damage_new ("plain", vehicle, NULL, NULL);

		g_assert_cmpuint (lrg_vehicle_damage_add_default_parts (plain), ==, 8);
		g_assert_cmpint (lrg_vehicle_damage_find_part (plain, "fuel_tank"), ==, 7);
	}
	/* a bad box shell is refused */
	{
		const gfloat      bad[3] = { 1.0f, 0.0f, 2.0f };
		g_autoptr(GError) e = NULL;

		g_assert_null (lrg_vehicle_damage_new_box_body ("bad", vehicle, NULL, bad, 8, &e));
		g_assert_error (e, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	}
	/* explicit half extents are taken as they are; no wheels, eight parts */
	{
		const gfloat                half[3] = { 1.0f, 0.7f, 2.4f };
		g_autoptr(LrgVehicleDamage) van = lrg_vehicle_damage_new_box_body ("van", vehicle, NULL, half, 6, NULL);
		gfloat                      off[3];

		g_assert_nonnull (van);
		g_assert_cmpuint (lrg_vehicle_damage_get_n_parts (van), ==, 8);
		lrg_vehicle_damage_get_body_offset (van, off);
		g_assert_cmpfloat (off[1], ==, 0.7f);
	}
}

/* ==========================================================================
 * Dents and frames
 * ========================================================================== */

static void
test_front_impact (void)
{
	g_autoptr(LrgVehicleDamage) damage = new_car ("car", NULL);
	g_autofree gfloat          *rest = NULL;
	gdouble                     point[3];
	gdouble                     inward[3];
	gdouble                     bumper;
	gdouble                     hood;
	guint                       n = 0;

	rest = shell_copy (damage, &n);
	front_of (damage, point, inward);
	g_assert_cmpfloat_with_epsilon (point[2], 2.0, 1e-6);

	/* 10 m/s into a wall: 1200 kg x 10 m/s, 60 kJ, applied at once (no world) */
	g_assert_true (lrg_vehicle_damage_report_collision (damage, point, inward, 10.0, 0.0));

	/* the front is pushed in, the rear did not move */
	g_assert_cmpfloat (moved_between (damage, rest, 1.6, 2.1), >, 0.05);
	g_assert_cmpfloat (moved_between (damage, rest, -2.1, 0.0), ==, 0.0);
	g_assert_cmpfloat (lrg_deformable_mesh_get_max_displacement (lrg_vehicle_damage_get_body (damage)), <=, 0.25 + 1e-6);

	/* the bumper took the most, then the hood behind it; the rear nothing */
	bumper = lrg_vehicle_damage_get_part_max_health (damage, "front_bumper") -
	         lrg_vehicle_damage_get_part_health (damage, "front_bumper");
	hood = lrg_vehicle_damage_get_part_max_health (damage, "hood") - lrg_vehicle_damage_get_part_health (damage, "hood");
	g_assert_cmpfloat (bumper, >, 0.0);
	g_assert_cmpfloat (hood, >, 0.0);
	g_assert_cmpfloat (bumper, >, hood);
	g_assert_cmpfloat (lrg_vehicle_damage_get_part_health (damage, "rear_bumper"), ==,
	                   lrg_vehicle_damage_get_part_max_health (damage, "rear_bumper"));
	g_assert_cmpfloat (lrg_vehicle_damage_get_part_health (damage, "fuel_tank"), ==,
	                   lrg_vehicle_damage_get_part_max_health (damage, "fuel_tank"));
	g_assert_cmpfloat (lrg_vehicle_damage_get_total_integrity (damage), <, 1.0);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (damage)), ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);

	/* a second, harder crash: the bumper fails first and comes off */
	g_assert_true (lrg_vehicle_damage_report_collision (damage, point, inward, 12.0, 0.0));
	g_assert_cmpfloat (lrg_vehicle_damage_get_part_health (damage, "front_bumper"), ==, 0.0);
	g_assert_true (lrg_vehicle_damage_is_part_detached (damage, 0));
	g_assert_cmpfloat (lrg_vehicle_damage_get_part_health (damage, "hood"), >, 0.0);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (damage)), ==, LRG_DESTRUCTIBLE_STATE_BROKEN);
}

static void
test_local_frame (void)
{
	LrgVehicle                  *va = NULL;
	LrgVehicle                  *vb = NULL;
	g_autoptr(LrgVehicleDamage)  a = new_car ("a", &va);
	g_autoptr(LrgVehicleDamage)  b = new_car ("b", &vb);
	g_autofree gfloat           *rest = NULL;
	gfloat                       m[16];
	gfloat                       fx;
	gfloat                       fy;
	gfloat                       fz;
	gdouble                      point[3];
	gdouble                      inward[3];
	gdouble                      lo[3];
	gdouble                      hi[3];
	guint                        n = 0;
	guint                        i;

	/* b stands elsewhere, turned a quarter to the right and a little
	 * nose-up: its forward axis is +X */
	lrg_vehicle_set_position (vb, 50.0f, 3.0f, -20.0f);
	lrg_vehicle_set_rotation (vb, 0.1f, (gfloat) (G_PI / 2.0), 0.0f);
	lrg_vehicle_damage_sync_pose (b);
	rest = shell_copy (b, &n);

	/* the matrix: forward (column 2) is the vehicle's forward vector for
	 * a level vehicle, the origin the position plus the body offset */
	lrg_vehicle_set_rotation (vb, 0.0f, (gfloat) (G_PI / 2.0), 0.0f);
	lrg_vehicle_damage_get_transform (b, m);
	lrg_vehicle_get_forward_vector (vb, &fx, &fy, &fz);
	g_assert_cmpfloat_with_epsilon (m[8], fx, 1e-5);
	g_assert_cmpfloat_with_epsilon (m[9], fy, 1e-5);
	g_assert_cmpfloat_with_epsilon (m[10], fz, 1e-5);
	g_assert_cmpfloat_with_epsilon (m[8], 1.0, 1e-5);
	g_assert_cmpfloat_with_epsilon (m[12], 50.0, 1e-5);
	g_assert_cmpfloat_with_epsilon (m[13], 3.55, 1e-5);
	g_assert_cmpfloat_with_epsilon (m[14], -20.0, 1e-5);
	/* its right (column 0) is then -Z, up stays up */
	g_assert_cmpfloat_with_epsilon (m[2], -1.0, 1e-5);
	g_assert_cmpfloat_with_epsilon (m[5], 1.0, 1e-5);
	lrg_vehicle_set_rotation (vb, 0.1f, (gfloat) (G_PI / 2.0), 0.0f);

	/* the world bounds follow: about 4 m along X, 1.9 m along Z */
	lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (b), lo, hi);
	g_assert_cmpfloat (lo[0], <, 48.2);
	g_assert_cmpfloat (hi[0], >, 51.8);
	g_assert_cmpfloat (lo[2], >, -21.2);
	g_assert_cmpfloat (hi[2], <, -18.8);

	/* the same crash on each one's own front */
	front_of (a, point, inward);
	g_assert_true (lrg_vehicle_damage_report_collision (a, point, inward, 10.0, 0.0));
	front_of (b, point, inward);
	g_assert_cmpfloat (point[0], >, 51.5);
	g_assert_true (lrg_vehicle_damage_report_collision (b, point, inward, 10.0, 0.0));

	/* every part lost the same (the pose's floats cost a little) */
	for (i = 0; i < lrg_vehicle_damage_get_n_parts (a); i++)
	{
		const gchar *name = lrg_vehicle_damage_get_part_name (a, i);

		g_assert_cmpfloat_with_epsilon (lrg_vehicle_damage_get_part_health (a, name),
		                                lrg_vehicle_damage_get_part_health (b, name), 50.0);
	}
	g_assert_cmpfloat (lrg_vehicle_damage_get_part_health (b, "front_bumper"), <,
	                   lrg_vehicle_damage_get_part_max_health (b, "front_bumper"));
	g_assert_cmpfloat (lrg_vehicle_damage_get_part_health (b, "rear_bumper"), ==,
	                   lrg_vehicle_damage_get_part_max_health (b, "rear_bumper"));

	/* and b's shell is dented at its own front (+Z of its frame), not
	 * where the world's +X or +Z happens to be */
	g_assert_cmpfloat (moved_between (b, rest, 1.6, 2.1), >, 0.05);
	g_assert_cmpfloat (moved_between (b, rest, -2.1, 0.0), ==, 0.0);

	/* a shot along the world's -Z passes through b's left door (its
	 * left is the world's +Z): the door loses health, the right one not */
	{
		const gdouble             from[3] = { 50.0, 3.55, -15.0 };
		const gdouble             along[3] = { 0.0, 0.0, -1.0 };
		g_autoptr(LrgDamageEvent) shot = lrg_damage_event_new_projectile (from, along, 20.0, 60.0, 0.1, 4.2);

		g_assert_true (lrg_destructible_apply_damage (LRG_DESTRUCTIBLE (b), shot, NULL, NULL));
		g_assert_cmpfloat (lrg_vehicle_damage_get_part_health (b, "left_door"), <,
		                   lrg_vehicle_damage_get_part_max_health (b, "left_door"));
		g_assert_cmpfloat (lrg_vehicle_damage_get_part_health (b, "right_door"), ==,
		                   lrg_vehicle_damage_get_part_max_health (b, "right_door"));
	}
}

/* ==========================================================================
 * Parts that fail
 * ========================================================================== */

static void
test_detach (void)
{
	g_autoptr(LrgVehicleDamage) damage = new_car ("car", NULL);
	Counters                    c;
	gfloat                      m[16];
	gfloat                      half[3];
	gint                        hood = lrg_vehicle_damage_find_part (damage, "hood");

	watch (damage, &c);

	/* not enough: it holds */
	g_assert_true (lrg_vehicle_damage_damage_part (damage, "hood", 1000.0));
	g_assert_cmpuint (c.detached, ==, 0);
	g_assert_false (lrg_vehicle_damage_is_part_detached (damage, (guint) hood));
	g_assert_cmpuint (c.state_changes, ==, 1);

	/* the rest of its health: it leaves, once */
	g_assert_true (lrg_vehicle_damage_damage_part (damage, "hood", 1.0e9));
	g_assert_cmpuint (c.detached, ==, 1);
	g_assert_cmpuint (c.last_index, ==, (guint) hood);
	/* in no world there is no body: the game spawns its own */
	g_assert_cmpuint (c.last_body, ==, G_MAXUINT);
	g_assert_true (lrg_vehicle_damage_is_part_detached (damage, (guint) hood));
	g_assert_cmpfloat (lrg_vehicle_damage_get_part_health (damage, "hood"), ==, 0.0);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (damage)), ==, LRG_DESTRUCTIBLE_STATE_BROKEN);

	/* a failed part takes no more; unknown names and bad amounts do nothing */
	g_assert_false (lrg_vehicle_damage_damage_part (damage, "hood", 5.0));
	g_assert_false (lrg_vehicle_damage_damage_part (damage, "spoiler", 5.0));
	g_assert_false (lrg_vehicle_damage_damage_part (damage, "roof", -5.0));
	g_assert_false (lrg_vehicle_damage_damage_part (damage, "roof", NAN));
	g_assert_cmpuint (c.detached, ==, 1);

	/* where the game would spawn it: over the front half, at the top */
	g_assert_true (lrg_vehicle_damage_get_part_transform (damage, (guint) hood, m, half));
	g_assert_cmpfloat (m[14], >, 0.5);
	g_assert_cmpfloat (m[13], >, 0.9);
	g_assert_cmpfloat (half[0], >, 0.5);
	g_assert_false (lrg_vehicle_damage_get_part_transform (damage, 99, m, half));

	/* the roof is not detachable: at 0 it stays */
	g_assert_true (lrg_vehicle_damage_damage_part (damage, "roof", 1.0e9));
	g_assert_false (lrg_vehicle_damage_is_part_detached (damage, 5));
	g_assert_cmpuint (c.detached, ==, 1);

	/* a repair puts the hood back; it can come off again */
	g_assert_true (lrg_vehicle_damage_repair_part (damage, "hood"));
	g_assert_false (lrg_vehicle_damage_repair_part (damage, "spoiler"));
	g_assert_false (lrg_vehicle_damage_is_part_detached (damage, (guint) hood));
	g_assert_cmpfloat (lrg_vehicle_damage_get_part_fraction (damage, (guint) hood), ==, 1.0);
	g_assert_true (lrg_vehicle_damage_damage_part (damage, "hood", 1.0e9));
	g_assert_cmpuint (c.detached, ==, 2);
}

static void
test_detach_debris (void)
{
	Scene                       s;
	LrgVehicle                 *vehicle = NULL;
	g_autoptr(LrgVehicleDamage) damage = new_car ("car", &vehicle);
	LrgDebrisManager           *debris;
	Counters                    c;
	gfloat                      m[16];
	gfloat                      half[3];
	guint                       piece;
	guint                       i;
	gint                        door = lrg_vehicle_damage_find_part (damage, "left_door");

	scene_init (&s, TRUE);
	debris = lrg_destruction_world_get_debris_manager (s.world);
	lrg_vehicle_set_position (vehicle, 0.0f, 0.35f, 0.0f);
	g_assert_true (lrg_destruction_world_add (s.world, LRG_DESTRUCTIBLE (damage), NULL));
	watch (damage, &c);

	g_assert_true (lrg_vehicle_damage_damage_part (damage, "left_door", 1.0e9));
	g_assert_cmpuint (c.detached, ==, 1);
	g_assert_cmpuint (c.last_body, !=, G_MAXUINT);

	/* exactly one piece, owned by the vehicle, tagged with the part */
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (debris), ==, 1);
	piece = lrg_debris_manager_find_piece (debris, "car", (guint) door);
	g_assert_cmpuint (piece, !=, 0);
	g_assert_cmpstr (lrg_debris_manager_get_piece_owner (debris, piece), ==, "car");
	g_assert_cmpuint (lrg_debris_manager_get_piece_body (debris, piece), ==, c.last_body);
	g_assert_cmpfloat (lrg_debris_manager_get_piece_volume (debris, piece), >, 0.0);

	/* it falls to the ground and lies there; its transform follows it */
	for (i = 0; i < 180; i++)
		scene_step (&s);
	g_assert_true (lrg_vehicle_damage_get_part_transform (damage, (guint) door, m, half));
	g_assert_cmpfloat (m[13], <, 0.6);
	g_assert_cmpfloat (m[13], >, 0.0);
	/* the bounds no longer hold the loose door's place... the shell's do */
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (debris), ==, 1);

	/* the repair takes the piece and its body away */
	g_assert_true (lrg_vehicle_damage_repair_part (damage, "left_door"));
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (debris), ==, 0);
	{
		gboolean active = TRUE;

		if (lrg_dynamics_world_body_is_active (s.dynamics, c.last_body, &active, NULL))
			g_assert_false (active);
	}

	/* an event that kills a part throws it too: a blast beside the right door */
	{
		const gdouble             at[3] = { 1.6, 0.9, 0.0 };
		g_autoptr(LrgDamageEvent) blast = lrg_damage_event_new_explosion (at, 3.0, 2.0e6);

		lrg_destruction_world_apply_damage (s.world, blast, NULL);
		g_assert_true (lrg_vehicle_damage_is_part_detached (damage, 4));
		g_assert_cmpuint (lrg_debris_manager_find_piece (debris, "car", 4), !=, 0);
	}

	/* restoring the world removes every loose part */
	lrg_destruction_world_restore_all (s.world);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (debris), ==, 0);
	g_assert_cmpfloat (lrg_vehicle_damage_get_total_integrity (damage), ==, 1.0);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (damage)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);

	lrg_destruction_world_remove (s.world, LRG_DESTRUCTIBLE (damage));
	scene_clear (&s);
}

static void
test_engine_disable (void)
{
	LrgVehicle                 *vehicle = NULL;
	g_autoptr(LrgVehicleDamage) damage = new_car ("car", &vehicle);
	LrgVehicleHandling          h;
	Counters                    c;
	gfloat                      max_speed = lrg_vehicle_get_max_speed (vehicle);

	watch (damage, &c);
	lrg_vehicle_damage_apply_handling (damage);

	/* a half-dead engine: less power, lower top speed, still running */
	g_assert_true (lrg_vehicle_damage_damage_part (damage, "engine",
	                                               0.5 * lrg_vehicle_damage_get_part_max_health (damage, "engine")));
	lrg_vehicle_damage_get_handling (damage, &h);
	g_assert_cmpfloat_with_epsilon (h.engine_power, 0.7, 1e-9);
	g_assert_cmpfloat_with_epsilon (h.top_speed, 0.75, 1e-9);
	g_assert_false (lrg_vehicle_damage_is_disabled (damage));
	g_assert_cmpuint (c.disabled, ==, 0);

	/* dead: disabled, once */
	g_assert_true (lrg_vehicle_damage_damage_part (damage, "engine", 1.0e9));
	g_assert_true (lrg_vehicle_damage_is_disabled (damage));
	g_assert_cmpuint (c.disabled, ==, 1);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (damage)), ==, LRG_DESTRUCTIBLE_STATE_DESTROYED);
	/* the engine is not detachable */
	g_assert_cmpuint (c.detached, ==, 0);
	lrg_vehicle_damage_get_handling (damage, &h);
	g_assert_cmpfloat (h.engine_power, ==, 0.0);
	g_assert_cmpfloat (h.top_speed, >=, 0.3);

	/* pushed into the vehicle: no acceleration, but it still rolls */
	lrg_vehicle_damage_apply_handling (damage);
	g_assert_cmpfloat (lrg_vehicle_get_acceleration (vehicle), ==, 0.0f);
	g_assert_cmpfloat (lrg_vehicle_get_max_speed (vehicle), >, 0.0f);
	g_assert_cmpfloat (lrg_vehicle_get_max_speed (vehicle), <, max_speed);

	/* more damage elsewhere does not announce it again */
	lrg_vehicle_damage_damage_part (damage, "roof", 10.0);
	g_assert_cmpuint (c.disabled, ==, 1);

	/* repaired: it drives again */
	g_assert_true (lrg_vehicle_damage_repair_part (damage, "engine"));
	g_assert_false (lrg_vehicle_damage_is_disabled (damage));
}

static void
test_fuel_explosion (void)
{
	Scene                       s;
	LrgVehicle                 *vehicle = NULL;
	g_autoptr(LrgVehicleDamage) damage = new_car ("car", &vehicle);
	/* a brick box three metres behind the tank, and one far away */
	const gdouble               near_lo[3] = { -0.5, 0.0, -5.5 };
	const gdouble               near_hi[3] = { 0.5, 1.0, -4.5 };
	const gdouble               far_lo[3] = { 40.0, 0.0, 40.0 };
	const gdouble               far_hi[3] = { 41.0, 1.0, 41.0 };
	g_autoptr(TestBox)          neighbour = test_box_new ("neighbour", near_lo, near_hi, "brick");
	g_autoptr(TestBox)          bystander = test_box_new ("bystander", far_lo, far_hi, "brick");
	Counters                    c;
	gdouble                     radius = 0.0;

	scene_init (&s, FALSE);
	lrg_vehicle_set_position (vehicle, 0.0f, 0.35f, 0.0f);
	g_assert_true (lrg_destruction_world_add (s.world, LRG_DESTRUCTIBLE (damage), NULL));
	g_assert_true (lrg_destruction_world_add (s.world, LRG_DESTRUCTIBLE (neighbour), NULL));
	g_assert_true (lrg_destruction_world_add (s.world, LRG_DESTRUCTIBLE (bystander), NULL));
	watch (damage, &c);
	g_object_get (damage, "fuel-explosion-radius", &radius, NULL);
	g_assert_cmpfloat (radius, ==, 6.0);
	g_object_set (damage, "fuel-explosion-radius", 7.0, "fuel-explosion-energy", 500.0e3, NULL);

	/* the tank fails: the blast is queued, not applied */
	g_assert_true (lrg_vehicle_damage_damage_part (damage, "fuel_tank", 1.0e9));
	g_assert_true (lrg_vehicle_damage_is_fuel_exploded (damage));
	g_assert_cmpuint (c.fuel, ==, 1);
	g_assert_cmpfloat (c.fuel_radius, ==, 7.0);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (s.world), ==, 1);
	g_assert_cmpfloat (neighbour->health, ==, neighbour->max_health);

	/* the next step delivers it: the neighbour and the vehicle itself are
	 * hit, the bystander is not */
	scene_step (&s);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (s.world), ==, 0);
	g_assert_cmpfloat (neighbour->health, <, neighbour->max_health);
	g_assert_cmpfloat (bystander->health, ==, bystander->max_health);
	g_assert_cmpfloat (lrg_vehicle_damage_get_part_health (damage, "rear_bumper"), <,
	                   lrg_vehicle_damage_get_part_max_health (damage, "rear_bumper"));

	/* once: its own blast and more steps queue nothing more */
	scene_step (&s);
	scene_step (&s);
	g_assert_cmpuint (c.fuel, ==, 1);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (s.world), ==, 0);

	/* a repaired tank is armed again */
	g_assert_true (lrg_vehicle_damage_repair_part (damage, "fuel_tank"));
	g_assert_false (lrg_vehicle_damage_is_fuel_exploded (damage));
	g_assert_true (lrg_vehicle_damage_damage_part (damage, "fuel_tank", 1.0e9));
	g_assert_cmpuint (c.fuel, ==, 2);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (s.world), ==, 1);

	lrg_destruction_world_remove (s.world, LRG_DESTRUCTIBLE (damage));
	scene_clear (&s);

	/* outside a world the signal carries the blast and nothing is queued */
	{
		g_autoptr(LrgVehicleDamage) lone = new_car ("lone", NULL);
		Counters                    lc;

		watch (lone, &lc);
		g_assert_true (lrg_vehicle_damage_damage_part (lone, "fuel_tank", 1.0e9));
		g_assert_cmpuint (lc.fuel, ==, 1);
		g_assert_true (lrg_vehicle_damage_is_fuel_exploded (lone));
	}
}

/* ==========================================================================
 * Handling
 * ========================================================================== */

/* drift_after:
 * Drives straight (steering input 0 through the damage model) for two
 * seconds and returns the heading. */
static gdouble
drift_after (LrgVehicleDamage *damage)
{
	LrgVehicle *vehicle = lrg_vehicle_damage_get_vehicle (damage);
	guint       i;

	lrg_vehicle_set_throttle (vehicle, 1.0f);
	for (i = 0; i < 120; i++)
	{
		lrg_vehicle_damage_set_steering (damage, 0.0);
		lrg_vehicle_update (vehicle, (gfloat) STEP);
	}
	return (gdouble) lrg_vehicle_get_heading (vehicle);
}

static void
test_steering_pull (void)
{
	g_autoptr(LrgVehicleDamage) left = new_car ("left", NULL);
	g_autoptr(LrgVehicleDamage) right = new_car ("right", NULL);
	g_autoptr(LrgVehicleDamage) straight = new_car ("straight", NULL);
	LrgVehicleHandling          hl;
	LrgVehicleHandling          hr;
	gdouble                     half = 0.5 * lrg_vehicle_damage_get_part_max_health (left, "wheel_0");

	/* wheel 0 is the front left one (negative X), wheel 1 the front right */
	g_assert_true (lrg_vehicle_damage_damage_part (left, "wheel_0", half));
	g_assert_true (lrg_vehicle_damage_damage_part (right, "wheel_1", half));
	lrg_vehicle_damage_get_handling (left, &hl);
	lrg_vehicle_damage_get_handling (right, &hr);
	g_assert_cmpfloat (hl.steering_pull, <, 0.0);
	g_assert_cmpfloat (hr.steering_pull, >, 0.0);
	g_assert_cmpfloat (hl.steering_pull, ==, -hr.steering_pull);
	g_assert_cmpfloat_with_epsilon (hl.steering_pull, -0.15, 1e-9);
	/* the front wheels steer: a bad one narrows the range */
	g_assert_cmpfloat (hl.steering_range, <, 1.0);

	/* a rear wheel pulls less than a front one; a door a little */
	{
		g_autoptr(LrgVehicleDamage) rear = new_car ("rear", NULL);
		g_autoptr(LrgVehicleDamage) door = new_car ("door", NULL);
		LrgVehicleHandling          h;

		lrg_vehicle_damage_damage_part (rear, "wheel_2", half);
		lrg_vehicle_damage_get_handling (rear, &h);
		g_assert_cmpfloat (h.steering_pull, <, 0.0);
		g_assert_cmpfloat (h.steering_pull, >, hl.steering_pull);
		g_assert_cmpfloat (h.steering_range, ==, 1.0);
		lrg_vehicle_damage_damage_part (door, "right_door", 1000.0);
		lrg_vehicle_damage_get_handling (door, &h);
		g_assert_cmpfloat (h.steering_pull, >, 0.0);
	}

	/* on the road, wheel held straight: the damaged cars turn towards
	 * their bad wheel (positive steering turns towards +X, the right) */
	g_assert_cmpfloat (drift_after (straight), ==, 0.0);
	g_assert_cmpfloat (drift_after (left), <, -0.05);
	g_assert_cmpfloat (drift_after (right), >, 0.05);

	/* the driver's input still counts and is clamped; a NaN steers straight */
	lrg_vehicle_damage_set_steering (left, 5.0);
	lrg_vehicle_damage_set_steering (left, NAN);
}

static void
test_wheel_loss (void)
{
	LrgVehicle                 *vehicle = NULL;
	g_autoptr(LrgVehicleDamage) damage = new_car ("car", &vehicle);
	LrgVehicleHandling          h;
	g_autoptr(LrgVehicleHandling) copy = NULL;
	gfloat                      friction = lrg_vehicle_get_wheel (vehicle, 2)->friction;
	gfloat                      braking = lrg_vehicle_get_braking (vehicle);

	g_assert_true (g_type_is_a (LRG_TYPE_VEHICLE_HANDLING, G_TYPE_BOXED));

	/* the rear left wheel comes off */
	g_assert_true (lrg_vehicle_damage_damage_part (damage, "wheel_2", 1.0e9));
	g_assert_true (lrg_vehicle_damage_is_part_detached (damage, (guint) lrg_vehicle_damage_find_part (damage, "wheel_2")));
	lrg_vehicle_damage_get_handling (damage, &h);
	g_assert_cmpfloat (h.wheel_grip[2], ==, 0.15);
	g_assert_cmpfloat (h.wheel_grip[0], ==, 1.0);
	g_assert_cmpfloat (h.wheel_grip[1], ==, 1.0);
	g_assert_cmpfloat (h.wheel_grip[3], ==, 1.0);
	/* one of four wheels: a quarter of the wheel losses */
	g_assert_cmpfloat_with_epsilon (h.brake, 1.0 - 0.75 * 0.25, 1e-9);
	g_assert_cmpfloat_with_epsilon (h.top_speed, 1.0 - 0.5 * 0.25, 1e-9);
	g_assert_cmpfloat (h.drag, >, 0.0);
	g_assert_cmpfloat (h.steering_pull, <, 0.0);
	g_assert_cmpfloat (h.engine_power, ==, 1.0);

	/* a worn wheel grips less than a whole one, more than none */
	g_assert_true (lrg_vehicle_damage_damage_part (damage, "wheel_3",
	                                               0.5 * lrg_vehicle_damage_get_part_max_health (damage, "wheel_3")));
	lrg_vehicle_damage_get_handling (damage, &h);
	g_assert_cmpfloat_with_epsilon (h.wheel_grip[3], 0.75, 1e-9);

	/* a copy is equal and its own */
	copy = lrg_vehicle_handling_copy (&h);
	g_assert_true (copy != &h);
	g_assert_cmpint (memcmp (copy, &h, sizeof (h)), ==, 0);
	lrg_vehicle_handling_free (NULL);

	/* pushed into the wheels and the vehicle */
	lrg_vehicle_damage_apply_handling (damage);
	g_assert_cmpfloat (lrg_vehicle_get_wheel (vehicle, 2)->friction, ==, (gfloat) ((gdouble) friction * 0.15));
	g_assert_cmpfloat (lrg_vehicle_get_wheel (vehicle, 0)->friction, ==, friction);
	g_assert_cmpfloat (lrg_vehicle_get_braking (vehicle), <, braking);

	/* missing panels add drag */
	{
		gdouble before = h.drag;

		lrg_vehicle_damage_damage_part (damage, "hood", 1.0e9);
		lrg_vehicle_damage_damage_part (damage, "left_door", 1.0e9);
		lrg_vehicle_damage_get_handling (damage, &h);
		g_assert_cmpfloat_with_epsilon (h.drag, before + 0.16, 1e-9);
	}
}

static void
test_handling_baselines (void)
{
	LrgVehicle                 *vehicle = NULL;
	g_autoptr(LrgVehicleDamage) damage = new_car ("car", &vehicle);
	gfloat                      acc;
	gfloat                      top;
	gfloat                      brake;
	gfloat                      steer;
	gfloat                      friction[4];
	gfloat                      seen[8];
	guint                       i;
	guint                       round;

	/* awkward numbers on purpose: nothing that multiplies back by luck */
	lrg_vehicle_set_acceleration (vehicle, 17.3f);
	lrg_vehicle_set_max_speed (vehicle, 61.7f);
	lrg_vehicle_set_braking (vehicle, 28.9f);
	lrg_vehicle_set_max_steering_angle (vehicle, 0.57f);
	for (i = 0; i < 4; i++)
		lrg_wheel_set_friction (lrg_vehicle_get_wheel (vehicle, i), 0.83f + 0.07f * (gfloat) i);
	acc = lrg_vehicle_get_acceleration (vehicle);
	top = lrg_vehicle_get_max_speed (vehicle);
	brake = lrg_vehicle_get_braking (vehicle);
	steer = lrg_vehicle_get_max_steering_angle (vehicle);
	for (i = 0; i < 4; i++)
		friction[i] = lrg_vehicle_get_wheel (vehicle, i)->friction;

	/* undamaged: applying changes nothing, to the bit */
	lrg_vehicle_damage_apply_handling (damage);
	g_assert_cmpfloat (lrg_vehicle_get_acceleration (vehicle), ==, acc);
	g_assert_cmpfloat (lrg_vehicle_get_max_speed (vehicle), ==, top);
	g_assert_cmpfloat (lrg_vehicle_get_braking (vehicle), ==, brake);
	g_assert_cmpfloat (lrg_vehicle_get_max_steering_angle (vehicle), ==, steer);

	/* damaged: every value drops */
	lrg_vehicle_damage_damage_part (damage, "engine", 100.0e3);
	lrg_vehicle_damage_damage_part (damage, "wheel_0", 30.0e3);
	lrg_vehicle_damage_damage_part (damage, "wheel_3", 1.0e9);
	lrg_vehicle_damage_damage_part (damage, "hood", 1.0e9);
	lrg_vehicle_damage_apply_handling (damage);
	g_assert_cmpfloat (lrg_vehicle_get_acceleration (vehicle), <, acc);
	g_assert_cmpfloat (lrg_vehicle_get_max_speed (vehicle), <, top);
	g_assert_cmpfloat (lrg_vehicle_get_braking (vehicle), <, brake);
	g_assert_cmpfloat (lrg_vehicle_get_max_steering_angle (vehicle), <, steer);
	g_assert_cmpfloat (lrg_vehicle_get_wheel (vehicle, 0)->friction, <, friction[0]);
	g_assert_cmpfloat (lrg_vehicle_get_wheel (vehicle, 3)->friction, <, friction[3]);
	g_assert_cmpfloat (lrg_vehicle_get_wheel (vehicle, 1)->friction, ==, friction[1]);

	/* applying again and again gives the same vehicle: no drift */
	seen[0] = lrg_vehicle_get_acceleration (vehicle);
	seen[1] = lrg_vehicle_get_max_speed (vehicle);
	seen[2] = lrg_vehicle_get_braking (vehicle);
	seen[3] = lrg_vehicle_get_max_steering_angle (vehicle);
	for (i = 0; i < 4; i++)
		seen[4 + i] = lrg_vehicle_get_wheel (vehicle, i)->friction;
	for (round = 0; round < 1000; round++)
		lrg_vehicle_damage_apply_handling (damage);
	g_assert_cmpfloat (lrg_vehicle_get_acceleration (vehicle), ==, seen[0]);
	g_assert_cmpfloat (lrg_vehicle_get_max_speed (vehicle), ==, seen[1]);
	g_assert_cmpfloat (lrg_vehicle_get_braking (vehicle), ==, seen[2]);
	g_assert_cmpfloat (lrg_vehicle_get_max_steering_angle (vehicle), ==, seen[3]);
	for (i = 0; i < 4; i++)
		g_assert_cmpfloat (lrg_vehicle_get_wheel (vehicle, i)->friction, ==, seen[4 + i]);

	/* damage, repair, damage, repair: the baselines come back exactly */
	for (round = 0; round < 50; round++)
	{
		lrg_vehicle_damage_repair_all (damage);
		g_assert_cmpfloat (lrg_vehicle_get_acceleration (vehicle), ==, acc);
		g_assert_cmpfloat (lrg_vehicle_get_max_speed (vehicle), ==, top);
		g_assert_cmpfloat (lrg_vehicle_get_braking (vehicle), ==, brake);
		g_assert_cmpfloat (lrg_vehicle_get_max_steering_angle (vehicle), ==, steer);
		for (i = 0; i < 4; i++)
			g_assert_cmpfloat (lrg_vehicle_get_wheel (vehicle, i)->friction, ==, friction[i]);
		g_assert_cmpfloat (lrg_vehicle_damage_get_total_integrity (damage), ==, 1.0);
		g_assert_false (lrg_vehicle_damage_is_part_detached (damage, 2));

		lrg_vehicle_damage_damage_part (damage, "engine", 1000.0 * (gdouble) (round + 1));
		lrg_vehicle_damage_damage_part (damage, "wheel_1", 700.0 * (gdouble) (round + 1));
		lrg_vehicle_damage_damage_part (damage, "wheel_2", 1.0e9);
		lrg_vehicle_damage_apply_handling (damage);
		g_assert_cmpfloat (lrg_vehicle_get_max_speed (vehicle), <, top);
	}

	/* reset writes the baselines whatever the damage, and forgets them */
	lrg_vehicle_damage_reset_handling (damage);
	g_assert_cmpfloat (lrg_vehicle_get_acceleration (vehicle), ==, acc);
	g_assert_cmpfloat (lrg_vehicle_get_wheel (vehicle, 2)->friction, ==, friction[2]);
	lrg_vehicle_damage_reset_handling (damage);   /* nothing remembered: nothing happens */
	g_assert_cmpfloat (lrg_vehicle_get_acceleration (vehicle), ==, acc);

	/* a new baseline (an upgrade) is what the next apply scales */
	lrg_vehicle_damage_repair_all (damage);
	lrg_vehicle_set_max_speed (vehicle, 80.0f);
	lrg_vehicle_damage_capture_baseline (damage);
	lrg_vehicle_damage_damage_part (damage, "wheel_0", 1.0e9);
	lrg_vehicle_damage_apply_handling (damage);
	g_assert_cmpfloat (lrg_vehicle_get_max_speed (vehicle), <, 80.0f);
	g_assert_cmpfloat (lrg_vehicle_get_max_speed (vehicle), >, 61.7f * 0.8f);
	lrg_vehicle_damage_repair_all (damage);
	g_assert_cmpfloat (lrg_vehicle_get_max_speed (vehicle), ==, 80.0f);
}

/* ==========================================================================
 * Collisions and the world
 * ========================================================================== */

static void
test_collision_threshold (void)
{
	Scene                       s;
	LrgVehicle                 *vehicle = NULL;
	g_autoptr(LrgVehicleDamage) damage = new_car ("car", &vehicle);
	const gdouble               none[3] = { 0.0, 0.0, 0.0 };
	gdouble                     point[3];
	gdouble                     inward[3];
	gdouble                     threshold = 0.0;
	gdouble                     wall;
	gdouble                     light;

	front_of (damage, point, inward);
	g_object_get (damage, "min-collision-speed", &threshold, NULL);
	g_assert_cmpfloat (threshold, ==, 2.0);

	/* a parking bump, no speed, a NaN: ignored */
	g_assert_false (lrg_vehicle_damage_report_collision (damage, point, inward, 1.9, 0.0));
	g_assert_false (lrg_vehicle_damage_report_collision (damage, point, inward, 0.0, 0.0));
	g_assert_false (lrg_vehicle_damage_report_collision (damage, point, inward, NAN, 0.0));
	g_assert_cmpfloat (lrg_vehicle_damage_get_total_integrity (damage), ==, 1.0);
	g_assert_cmpfloat (lrg_deformable_mesh_get_max_displacement (lrg_vehicle_damage_get_body (damage)), ==, 0.0);

	/* a raised threshold ignores more */
	g_object_set (damage, "min-collision-speed", 9.0, NULL);
	g_assert_false (lrg_vehicle_damage_report_collision (damage, point, inward, 8.0, 0.0));
	g_object_set (damage, "min-collision-speed", 2.0, NULL);

	/* against a wall the whole mass counts; against a light thing (a
	 * 100 kg cart) far less: mu = 1200 x 100 / 1300 */
	g_assert_true (lrg_vehicle_damage_report_collision (damage, point, inward, 8.0, 0.0));
	wall = 1.0 - lrg_vehicle_damage_get_total_integrity (damage);
	g_assert_cmpfloat (wall, >, 0.0);
	lrg_vehicle_damage_repair_all (damage);
	g_assert_cmpfloat (lrg_deformable_mesh_get_max_displacement (lrg_vehicle_damage_get_body (damage)), ==, 0.0);
	g_assert_true (lrg_vehicle_damage_report_collision (damage, point, inward, 8.0, 100.0));
	light = 1.0 - lrg_vehicle_damage_get_total_integrity (damage);
	g_assert_cmpfloat (light, <, wall);
	lrg_vehicle_damage_repair_all (damage);

	/* no normal: the blow aims at the middle of the body, and still dents */
	g_assert_true (lrg_vehicle_damage_report_collision (damage, point, none, 8.0, 0.0));
	g_assert_cmpfloat (lrg_deformable_mesh_get_max_displacement (lrg_vehicle_damage_get_body (damage)), >, 0.0);
	lrg_vehicle_damage_repair_all (damage);

	/* a wider reach hands more parts a share */
	{
		gdouble radius = 0.0;
		gdouble narrow;

		g_object_get (damage, "impact-radius", &radius, NULL);
		g_assert_cmpfloat (radius, ==, 1.2);
		lrg_vehicle_damage_report_collision (damage, point, inward, 10.0, 0.0);
		narrow = lrg_vehicle_damage_get_part_health (damage, "engine");
		lrg_vehicle_damage_repair_all (damage);
		g_object_set (damage, "impact-radius", 3.0, NULL);
		lrg_vehicle_damage_report_collision (damage, point, inward, 10.0, 0.0);
		g_assert_cmpfloat (lrg_vehicle_damage_get_part_health (damage, "engine"), <, narrow);
		lrg_vehicle_damage_repair_all (damage);
		g_object_set (damage, "impact-radius", 1.2, NULL);
	}

	/* in a world the crash is queued and lands at the next step */
	scene_init (&s, FALSE);
	g_assert_true (lrg_destruction_world_add (s.world, LRG_DESTRUCTIBLE (damage), NULL));
	g_assert_true (lrg_vehicle_damage_report_collision (damage, point, inward, 10.0, 0.0));
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (s.world), ==, 1);
	g_assert_cmpfloat (lrg_vehicle_damage_get_total_integrity (damage), ==, 1.0);
	scene_step (&s);
	g_assert_cmpfloat (lrg_vehicle_damage_get_total_integrity (damage), <, 1.0);
	lrg_destruction_world_remove (s.world, LRG_DESTRUCTIBLE (damage));
	scene_clear (&s);
}

/* Two vehicles nose to nose in one world: one report damages both, and
 * both shells go in. */
static void
test_shared_crash (void)
{
	Scene                       s;
	LrgVehicle                 *va = NULL;
	LrgVehicle                 *vb = NULL;
	g_autoptr(LrgVehicleDamage) a = new_car ("a", &va);
	g_autoptr(LrgVehicleDamage) b = new_car ("b", &vb);
	g_autofree gfloat          *rest = NULL;
	const gfloat               *pos;
	gdouble                     point[3];
	gdouble                     inward[3];
	gdouble                     deepest = 0.0;
	guint                       n = 0;
	guint                       v;

	scene_init (&s, FALSE);
	/* a looks along +Z from the origin; b stands 4.05 m ahead, turned round */
	lrg_vehicle_set_position (va, 0.0f, 0.35f, 0.0f);
	lrg_vehicle_set_position (vb, 0.0f, 0.35f, 4.05f);
	lrg_vehicle_set_rotation (vb, 0.0f, (gfloat) G_PI, 0.0f);
	g_assert_true (lrg_destruction_world_add (s.world, LRG_DESTRUCTIBLE (a), NULL));
	g_assert_true (lrg_destruction_world_add (s.world, LRG_DESTRUCTIBLE (b), NULL));
	rest = shell_copy (b, &n);

	front_of (a, point, inward);
	g_assert_true (lrg_vehicle_damage_report_collision (a, point, inward, 12.0,
	                                                    (gdouble) lrg_vehicle_get_mass (vb)));
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (s.world), ==, 1);
	scene_step (&s);

	/* both front bumpers took it, about alike */
	g_assert_cmpfloat (lrg_vehicle_damage_get_part_health (a, "front_bumper"), <,
	                   lrg_vehicle_damage_get_part_max_health (a, "front_bumper"));
	g_assert_cmpfloat_with_epsilon (lrg_vehicle_damage_get_part_health (a, "front_bumper"),
	                                lrg_vehicle_damage_get_part_health (b, "front_bumper"), 2000.0);
	g_assert_cmpfloat (lrg_vehicle_damage_get_part_health (b, "rear_bumper"), ==,
	                   lrg_vehicle_damage_get_part_max_health (b, "rear_bumper"));

	/* b's front went in (towards -Z of its own frame), not out, though
	 * the event points away from b */
	pos = lrg_deformable_mesh_get_positions (lrg_vehicle_damage_get_body (b), &n);
	for (v = 0; v + 2 < n; v += 3)
	{
		g_assert_cmpfloat (pos[v + 2], <=, rest[v + 2] + 1e-6f);
		deepest = MAX (deepest, (gdouble) (rest[v + 2] - pos[v + 2]));
	}
	g_assert_cmpfloat (deepest, >, 0.05);
	g_assert_cmpfloat (lrg_deformable_mesh_get_max_displacement (lrg_vehicle_damage_get_body (a)), >, 0.05);

	lrg_destruction_world_remove (s.world, LRG_DESTRUCTIBLE (a));
	lrg_destruction_world_remove (s.world, LRG_DESTRUCTIBLE (b));
	scene_clear (&s);
}

static void
test_world_routing (void)
{
	Scene                       s;
	LrgVehicle                 *vehicle = NULL;
	g_autoptr(LrgVehicleDamage) damage = new_car ("car", &vehicle);
	g_autoptr(LrgVehicleDamage) twin = new_car ("car", NULL);
	g_autoptr(GError)           error = NULL;
	const gdouble               far_away[3] = { 60.0, 1.0, 60.0 };
	const gdouble               beside[3] = { 2.5, 1.0, 0.0 };
	const gdouble               old_place[3] = { 2.5, 1.0, 0.0 };
	const gdouble               new_place[3] = { 102.5, 1.0, 30.0 };
	g_autoptr(LrgDamageEvent)   far_blast = lrg_damage_event_new_explosion (far_away, 5.0, 500.0e3);
	g_autoptr(LrgDamageEvent)   near_blast = lrg_damage_event_new_explosion (beside, 5.0, 500.0e3);
	g_autoptr(LrgDamageEvent)   stale = lrg_damage_event_new_explosion (old_place, 5.0, 500.0e3);
	g_autoptr(LrgDamageEvent)   fresh = lrg_damage_event_new_explosion (new_place, 5.0, 500.0e3);
	gdouble                     before;

	scene_init (&s, FALSE);
	lrg_vehicle_set_position (vehicle, 0.0f, 0.35f, 0.0f);
	g_assert_true (lrg_destruction_world_add (s.world, LRG_DESTRUCTIBLE (damage), &error));
	g_assert_no_error (error);
	g_assert_true (lrg_destruction_world_lookup (s.world, "car") == LRG_DESTRUCTIBLE (damage));
	g_assert_cmpstr (lrg_destructible_get_destructible_id (LRG_DESTRUCTIBLE (damage)), ==, "car");
	g_assert_cmpint (lrg_destructible_get_dimension (LRG_DESTRUCTIBLE (damage)), ==, LRG_DESTRUCTION_DIMENSION_3D);
	g_assert_nonnull (lrg_destructible_get_material (LRG_DESTRUCTIBLE (damage)));
	/* one id, one vehicle */
	g_assert_false (lrg_destruction_world_add (s.world, LRG_DESTRUCTIBLE (twin), &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_DUPLICATE);

	/* a blast far away: nothing */
	g_assert_cmpuint (lrg_destruction_world_apply_damage (s.world, far_blast, NULL), ==, 0);
	g_assert_cmpfloat (lrg_vehicle_damage_get_total_integrity (damage), ==, 1.0);

	/* a blast beside the right door: the vehicle is damaged, the right
	 * side more than the left, and the shell is pushed in */
	g_assert_cmpuint (lrg_destruction_world_apply_damage (s.world, near_blast, NULL), ==, 1);
	g_assert_cmpfloat (lrg_vehicle_damage_get_total_integrity (damage), <, 1.0);
	g_assert_cmpfloat (lrg_vehicle_damage_get_part_health (damage, "right_door"), <,
	                   lrg_vehicle_damage_get_part_health (damage, "left_door"));
	g_assert_cmpfloat (lrg_deformable_mesh_get_max_displacement (lrg_vehicle_damage_get_body (damage)), >, 0.0);

	/* the vehicle drives off: after a step the world finds it at its new
	 * place and no longer at the old one */
	lrg_vehicle_set_position (vehicle, 100.0f, 0.35f, 30.0f);
	lrg_vehicle_damage_sync_pose (damage);
	scene_step (&s);
	before = lrg_vehicle_damage_get_total_integrity (damage);
	g_assert_cmpuint (lrg_destruction_world_apply_damage (s.world, stale, NULL), ==, 0);
	g_assert_cmpfloat (lrg_vehicle_damage_get_total_integrity (damage), ==, before);
	g_assert_cmpuint (lrg_destruction_world_apply_damage (s.world, fresh, NULL), ==, 1);
	g_assert_cmpfloat (lrg_vehicle_damage_get_total_integrity (damage), <, before);

	/* restore through the interface: whole again */
	lrg_destructible_restore (LRG_DESTRUCTIBLE (damage));
	g_assert_cmpfloat (lrg_vehicle_damage_get_total_integrity (damage), ==, 1.0);
	g_assert_cmpfloat (lrg_deformable_mesh_get_max_displacement (lrg_vehicle_damage_get_body (damage)), ==, 0.0);

	g_assert_true (lrg_destruction_world_remove (s.world, LRG_DESTRUCTIBLE (damage)));
	scene_clear (&s);
}

/* ==========================================================================
 * State
 * ========================================================================== */

/* A derby in a box: one car, crashes and blasts on fixed ticks, loose
 * parts falling in a dynamics world. */
typedef struct
{
	Scene             scene;
	LrgVehicle       *vehicle;
	LrgVehicleDamage *damage;
} Run;

static void
run_init (Run *r)
{
	scene_init (&r->scene, TRUE);
	r->damage = new_car ("car", &r->vehicle);
	lrg_vehicle_set_position (r->vehicle, 0.0f, 0.35f, 0.0f);
	g_assert_true (lrg_destruction_world_add (r->scene.world, LRG_DESTRUCTIBLE (r->damage), NULL));
}

/* run_tick:
 * What happens at tick @t (the car stands still, so that the vehicle,
 * which is not part of the saved state, is the same before and after a
 * load). */
static void
run_tick (Run   *r,
          guint  t)
{
	gdouble point[3];
	gdouble inward[3];

	front_of (r->damage, point, inward);
	if (t == 3)
		lrg_vehicle_damage_report_collision (r->damage, point, inward, 9.0, 0.0);
	if (t == 20)
		lrg_vehicle_damage_report_collision (r->damage, point, inward, 14.0, 0.0);
	if (t == 40)
	{
		const gdouble             at[3] = { -1.8, 0.8, -0.3 };
		g_autoptr(LrgDamageEvent) blast = lrg_damage_event_new_explosion (at, 3.0, 250.0e3);

		lrg_destruction_world_queue_damage (r->scene.world, blast, NULL);
	}
	lrg_vehicle_damage_sync_pose (r->damage);
	scene_step (&r->scene);
}

static void
run_clear (Run *r)
{
	lrg_destruction_world_remove (r->scene.world, LRG_DESTRUCTIBLE (r->damage));
	g_clear_object (&r->damage);
	scene_clear (&r->scene);
}

static void
test_state_round_trip (void)
{
	Run               a;
	Run               b;
	g_autoptr(GBytes) mid = NULL;
	g_autoptr(GBytes) again = NULL;
	g_autoptr(GBytes) world_mid = NULL;
	g_autoptr(GError) error = NULL;
	guint64           mid_sum;
	guint64           end_sum;
	guint             mid_pieces;
	guint             t;

	run_init (&a);
	run_init (&b);
	g_assert_cmpstr (lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (a.damage)), ==, "car");

	/* two identical runs: equal checksums at every tick */
	for (t = 0; t < 60; t++)
	{
		run_tick (&a, t);
		run_tick (&b, t);
		g_assert_cmpuint (checksum_of (a.damage), ==, checksum_of (b.damage));
		g_assert_cmpuint (lrg_destruction_world_checksum (a.scene.world), ==,
		                  lrg_destruction_world_checksum (b.scene.world));
	}
	/* by now something is dented, damaged and tumbling on the ground */
	g_assert_cmpfloat (lrg_vehicle_damage_get_total_integrity (a.damage), <, 0.9);
	g_assert_true (lrg_vehicle_damage_is_part_detached (a.damage, 0));
	g_assert_false (lrg_vehicle_damage_is_part_detached (a.damage, 4));
	g_assert_false (lrg_vehicle_damage_is_disabled (a.damage));
	mid_pieces = lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (a.scene.world));
	g_assert_cmpuint (mid_pieces, >=, 2);

	/* the vehicle's own state, mid-damage: save, wreck further, load.
	 * Every byte comes back, the loose parts' poses included */
	mid = state_of (a.damage);
	mid_sum = checksum_of (a.damage);
	lrg_vehicle_damage_damage_part (a.damage, "engine", 1.0e9);
	lrg_vehicle_damage_damage_part (a.damage, "fuel_tank", 1.0e9);
	lrg_vehicle_damage_damage_part (a.damage, "right_door", 1.0e9);
	g_assert_cmpuint (checksum_of (a.damage), !=, mid_sum);
	g_assert_true (load_into (a.damage, mid, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (checksum_of (a.damage), ==, mid_sum);
	again = state_of (a.damage);
	g_assert_true (g_bytes_equal (mid, again));
	g_assert_false (lrg_vehicle_damage_is_disabled (a.damage));
	g_assert_false (lrg_vehicle_damage_is_fuel_exploded (a.damage));
	g_assert_false (lrg_vehicle_damage_is_part_detached (a.damage, 4));
	g_assert_true (lrg_vehicle_damage_is_part_detached (a.damage, 0));
	/* the door that came off after the save has no piece any more; the
	 * ones from before the save kept theirs */
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (a.scene.world)),
	                  ==, mid_pieces);
	/* part by part it is b again (b never loaded) */
	for (t = 0; t < lrg_vehicle_damage_get_n_parts (a.damage); t++)
		g_assert_cmpfloat (lrg_vehicle_damage_get_part_fraction (a.damage, t), ==,
		                   lrg_vehicle_damage_get_part_fraction (b.damage, t));

	/* A rollback: both peers load the same world state (it also drops
	 * the fuel blast a queued after the save) and go on tick for tick
	 * alike, loose parts and all. */
	world_mid = state_of (b.scene.world);
	g_assert_true (load_into (a.scene.world, world_mid, &error));
	g_assert_no_error (error);
	g_assert_true (load_into (b.scene.world, world_mid, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_destruction_world_checksum (a.scene.world), ==,
	                  lrg_destruction_world_checksum (b.scene.world));
	for (t = 60; t < 150; t++)
	{
		run_tick (&a, t);
		run_tick (&b, t);
		g_assert_cmpuint (checksum_of (a.damage), ==, checksum_of (b.damage));
	}
	g_assert_cmpuint (lrg_destruction_world_checksum (a.scene.world), ==,
	                  lrg_destruction_world_checksum (b.scene.world));
	end_sum = checksum_of (a.damage);

	/* rolling back again and replaying gives the same end, every time */
	g_assert_true (load_into (a.scene.world, world_mid, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_destruction_world_get_tick (a.scene.world), ==, 60);
	for (t = 60; t < 150; t++)
		run_tick (&a, t);
	g_assert_cmpuint (checksum_of (a.damage), ==, end_sum);
	g_assert_cmpuint (lrg_destruction_world_checksum (a.scene.world), ==,
	                  lrg_destruction_world_checksum (b.scene.world));

	/* a state loads into a fresh vehicle of the same build (a save file) */
	{
		Run               c;
		g_autoptr(GBytes) end = state_of (a.damage);
		g_autoptr(GBytes) back = NULL;

		run_init (&c);
		g_assert_true (load_into (c.damage, end, &error));
		g_assert_no_error (error);
		back = state_of (c.damage);
		g_assert_true (g_bytes_equal (end, back));
		g_assert_cmpuint (lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (c.scene.world)),
		                  ==,
		                  lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (a.scene.world)));
		run_clear (&c);
	}

	run_clear (&a);
	run_clear (&b);
}

/* quiet_tick:
 * A calmer script than run_tick(): one crash, then the front bumper
 * falls off at tick 20 and the left door at tick 130. */
static void
quiet_tick (Run   *r,
            guint  t)
{
	gdouble point[3];
	gdouble inward[3];

	front_of (r->damage, point, inward);
	if (t == 5)
		lrg_vehicle_damage_report_collision (r->damage, point, inward, 9.0, 0.0);
	if (t == 20)
		lrg_vehicle_damage_damage_part (r->damage, "front_bumper", 1.0e9);
	if (t == 130)
		lrg_vehicle_damage_damage_part (r->damage, "left_door", 1.0e9);
	lrg_vehicle_damage_sync_pose (r->damage);
	scene_step (&r->scene);
}

/* A run that loaded goes on exactly like one that never loaded, while
 * the loose parts are in the air or asleep. (A part that is still
 * rocking on the ground at the moment of the load is rebuilt with the
 * same pose, velocity and rest counters, but the dynamics world's
 * contact cache for it, which is no part of any state, starts empty, so
 * its pose can differ in the last bits from the run that kept the body.
 * Peers that load the same state agree with each other regardless, and
 * the vehicle's own state, health, flags and dents, is exact either way:
 * see the round trip above.) */
static void
test_state_loaded_like_unloaded (void)
{
	Run               loaded;
	Run               never;
	g_autoptr(GError) error = NULL;
	guint             t;

	run_init (&loaded);
	run_init (&never);
	for (t = 0; t < 260; t++)
	{
		/* tick 22: the bumper is falling; tick 120: it sleeps */
		if (t == 22 || t == 120)
		{
			LrgDebrisManager  *debris = lrg_destruction_world_get_debris_manager (loaded.scene.world);
			g_autoptr(GBytes)  now = state_of (loaded.scene.world);
			guint              body = lrg_debris_manager_get_piece_body (debris,
			                                                             lrg_debris_manager_find_piece (debris, "car", 0));
			gboolean           sleeping = FALSE;

			g_assert_true (lrg_dynamics_world_get_sleeping (loaded.scene.dynamics, body, &sleeping, NULL));
			g_assert_cmpint (sleeping, ==, t == 120);
			g_assert_true (load_into (loaded.scene.world, now, &error));
			g_assert_no_error (error);
			/* the rebuilt body is a new one, and it rests as the old one did */
			g_assert_cmpuint (lrg_debris_manager_get_piece_body (debris, lrg_debris_manager_find_piece (debris, "car", 0)),
			                  !=, body);
			body = lrg_debris_manager_get_piece_body (debris, lrg_debris_manager_find_piece (debris, "car", 0));
			g_assert_true (lrg_dynamics_world_get_sleeping (loaded.scene.dynamics, body, &sleeping, NULL));
			g_assert_cmpint (sleeping, ==, t == 120);
		}
		quiet_tick (&loaded, t);
		quiet_tick (&never, t);
		g_assert_cmpuint (checksum_of (loaded.damage), ==, checksum_of (never.damage));
		g_assert_cmpuint (lrg_destruction_world_checksum (loaded.scene.world), ==,
		                  lrg_destruction_world_checksum (never.scene.world));
	}
	/* things did happen after the last load: the door left at tick 130 */
	g_assert_true (lrg_vehicle_damage_is_part_detached (loaded.damage, 3));
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (loaded.scene.world)),
	                  ==, 2);
	run_clear (&loaded);
	run_clear (&never);
}

static void
test_state_handling_follows (void)
{
	LrgVehicle                 *vehicle = NULL;
	g_autoptr(LrgVehicleDamage) damage = new_car ("car", &vehicle);
	g_autoptr(GBytes)           whole = NULL;
	g_autoptr(GBytes)           hurt = NULL;
	gfloat                      top = lrg_vehicle_get_max_speed (vehicle);
	gfloat                      hurt_top;

	/* handling was applied once, so a load pushes the loaded handling */
	lrg_vehicle_damage_apply_handling (damage);
	whole = state_of (damage);
	lrg_vehicle_damage_damage_part (damage, "wheel_0", 1.0e9);
	lrg_vehicle_damage_apply_handling (damage);
	hurt = state_of (damage);
	hurt_top = lrg_vehicle_get_max_speed (vehicle);
	g_assert_cmpfloat (hurt_top, <, top);

	g_assert_true (load_into (damage, whole, NULL));
	g_assert_cmpfloat (lrg_vehicle_get_max_speed (vehicle), ==, top);
	g_assert_true (load_into (damage, hurt, NULL));
	g_assert_cmpfloat (lrg_vehicle_get_max_speed (vehicle), ==, hurt_top);
	g_assert_true (lrg_vehicle_damage_is_part_detached (damage, 8));
}

static void
test_state_refused (void)
{
	LrgVehicle                 *vehicle = NULL;
	g_autoptr(LrgVehicleDamage) damage = new_car ("car", &vehicle);
	g_autoptr(GBytes)           good = NULL;
	g_autoptr(GError)           error = NULL;
	const guint8               *data;
	gsize                       size = 0;
	gsize                       cut;
	guint64                     sum;
	gdouble                     point[3];
	gdouble                     inward[3];

	front_of (damage, point, inward);
	lrg_vehicle_damage_report_collision (damage, point, inward, 11.0, 0.0);
	lrg_vehicle_damage_damage_part (damage, "left_door", 1.0e9);
	good = state_of (damage);
	data = g_bytes_get_data (good, &size);

	/* change it, then try every truncation: each is refused and leaves
	 * the vehicle as it was */
	lrg_vehicle_damage_damage_part (damage, "roof", 5000.0);
	sum = checksum_of (damage);
	for (cut = 0; cut < size; cut += (cut < 64 ? 1 : 97))
	{
		g_autoptr(GBytes) part = g_bytes_new (data, cut);
		g_autoptr(GError) e = NULL;

		g_assert_false (load_into (damage, part, &e));
		g_assert_nonnull (e);
		g_assert_cmpuint (checksum_of (damage), ==, sum);
	}
	{
		g_autoptr(GBytes) part = g_bytes_new (data, size - 1);

		g_assert_false (load_into (damage, part, NULL));
		g_assert_cmpuint (checksum_of (damage), ==, sum);
	}

	/* a wrong magic */
	{
		g_autofree guint8 *bad = g_memdup2 (data, size);
		g_autoptr(GBytes)  bytes = NULL;

		bad[0] ^= 0xff;
		bytes = g_bytes_new (bad, size);
		g_assert_false (load_into (damage, bytes, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		g_clear_error (&error);
		g_assert_cmpuint (checksum_of (damage), ==, sum);
	}

	/* a health no part can have (the first part's health follows the
	 * 13-byte header: magic, version, count, fuel flag) */
	{
		g_autofree guint8 *bad = g_memdup2 (data, size);
		g_autoptr(GBytes)  bytes = NULL;
		gdouble            huge = 1.0e12;

		memcpy (bad + 13, &huge, sizeof (huge));
		bytes = g_bytes_new (bad, size);
		g_assert_false (load_into (damage, bytes, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		g_clear_error (&error);
		g_assert_cmpuint (checksum_of (damage), ==, sum);
	}

	/* the state of a vehicle with another part list */
	{
		g_autoptr(LrgVehicleDamage) other = new_car ("other", NULL);
		const gdouble               lo[3] = { -0.2, 0.6, -1.9 };
		const gdouble               hi[3] = { 0.2, 0.9, -1.6 };

		g_assert_cmpint (lrg_vehicle_damage_add_part (other, "spoiler", lo, hi, 5000.0,
		                                              LRG_VEHICLE_PART_DETACHABLE, 0, NULL), >=, 0);
		g_assert_false (load_into (other, good, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		g_clear_error (&error);
		g_assert_cmpfloat (lrg_vehicle_damage_get_total_integrity (other), ==, 1.0);
	}

	/* a shell of another mesh: the shell refuses, nothing of ours moved */
	{
		const gfloat                half[3] = { 0.9f, 0.55f, 2.0f };
		g_autoptr(LrgVehicleDamage) coarse = lrg_vehicle_damage_new_box_body ("coarse", vehicle, NULL, half, 4, NULL);

		g_assert_cmpuint (lrg_vehicle_damage_get_n_parts (coarse), ==, lrg_vehicle_damage_get_n_parts (damage));
		g_assert_false (load_into (coarse, good, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
		g_assert_cmpfloat (lrg_vehicle_damage_get_total_integrity (coarse), ==, 1.0);
		g_assert_false (lrg_vehicle_damage_is_part_detached (coarse, 3));
	}

	/* and the good one still loads */
	g_assert_true (load_into (damage, good, &error));
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_vehicle_damage_get_part_health (damage, "roof"), ==,
	                   lrg_vehicle_damage_get_part_max_health (damage, "roof"));
}

/* ==========================================================================
 * Snapshot (0.18.1): the loose parts for another process
 * ========================================================================== */

/* snap_init:
 * A run on rough ground (parts that slide come to rest), the derby
 * script of run_tick(). */
static void
snap_init (Run *r)
{
	g_autoptr(LrgDestructionMaterial) metal = lrg_destruction_material_new_preset ("metal", NULL);
	g_autoptr(LrgVehicle)             vehicle = lrg_vehicle_new ();
	g_autoptr(GError)                 error = NULL;

	/* loose parts live 8 s and fade for 1 s (the manager's default): the
	 * run covers their removal */
	g_assert_nonnull (metal);
	g_object_set (metal, "debris-lifetime", 8.0, NULL);
	scene_init (&r->scene, TRUE);
	g_assert_true (lrg_dynamics_world_set_material (r->scene.dynamics, 0.0f, 0.9f, NULL));
	lrg_vehicle_setup_standard_wheels (vehicle, 2.5f, 1.6f, 0.35f);
	r->damage = lrg_vehicle_damage_new_box_body ("car", vehicle, metal, NULL, 10, &error);
	g_assert_no_error (error);
	g_assert_nonnull (r->damage);
	r->vehicle = vehicle;   /* borrowed: the damage model holds it */
	lrg_vehicle_set_position (r->vehicle, 0.0f, 0.35f, 0.0f);
	g_assert_true (lrg_destruction_world_add (r->scene.world, LRG_DESTRUCTIBLE (r->damage), NULL));
}

/* snap_tick:
 * A tick of a side that only follows: no crash, no blast. */
static void
snap_tick (Run *r)
{
	lrg_vehicle_damage_sync_pose (r->damage);
	scene_step (&r->scene);
}

static GBytes *
snap_records (Run *r)
{
	return lrg_debris_manager_save_owner (lrg_destruction_world_get_debris_manager (r->scene.world), "car");
}

/* snap_equal:
 * The vehicle's state (health, flags, dents, every loose part's pose,
 * velocity and rest), its pieces' debris records, and the loose bodies'
 * stored poses bit for bit. */
static gboolean
snap_equal (Run *a,
            Run *b)
{
	g_autoptr(GBytes) ra = snap_records (a);
	g_autoptr(GBytes) rb = snap_records (b);
	LrgDebrisManager *da = lrg_destruction_world_get_debris_manager (a->scene.world);
	LrgDebrisManager *db = lrg_destruction_world_get_debris_manager (b->scene.world);
	guint             i;

	if (checksum_of (a->damage) != checksum_of (b->damage) || !g_bytes_equal (ra, rb))
		return FALSE;
	for (i = 0; i < lrg_vehicle_damage_get_n_parts (a->damage); i++)
	{
		guint  pa = lrg_debris_manager_find_piece (da, "car", i);
		guint  pb = lrg_debris_manager_find_piece (db, "car", i);
		gfloat ma[16];
		gfloat mb[16];

		if ((pa == 0) != (pb == 0))
			return FALSE;
		if (pa == 0)
			continue;
		if (!lrg_dynamics_world_get_transform (a->scene.dynamics, lrg_debris_manager_get_piece_body (da, pa), ma, NULL) ||
		    !lrg_dynamics_world_get_transform (b->scene.dynamics, lrg_debris_manager_get_piece_body (db, pb), mb, NULL) ||
		    memcmp (ma, mb, sizeof (ma)) != 0)
			return FALSE;
	}
	return TRUE;
}

/* What the loose parts are doing. */
typedef enum
{
	SNAP_AIRBORNE,   /* parts in flight, well above the ground */
	SNAP_CONTACT,    /* all down, touching and still moving */
	SNAP_REST        /* all asleep */
} SnapMoment;

static gboolean
snap_moment_is (Run        *r,
                SnapMoment  moment)
{
	LrgDebrisManager  *debris = lrg_destruction_world_get_debris_manager (r->scene.world);
	g_autoptr(GArray)  ids = lrg_debris_manager_get_piece_ids (debris);
	guint              awake = 0;
	guint              flying = 0;
	guint              i;

	if (ids->len < 2)
		return FALSE;
	for (i = 0; i < ids->len; i++)
	{
		guint    body = lrg_debris_manager_get_piece_body (debris, g_array_index (ids, guint, i));
		gboolean sleeping = FALSE;
		gfloat   at[3] = { 0.0f, 0.0f, 0.0f };

		if (lrg_dynamics_world_get_sleeping (r->scene.dynamics, body, &sleeping, NULL) && !sleeping)
			awake++;
		/* no part lying or standing on the ground has its middle this
		 * high: this one is off the ground */
		if (lrg_dynamics_world_get_position (r->scene.dynamics, body, at, NULL) && at[1] > 0.9f)
			flying++;
	}
	switch (moment)
	{
	case SNAP_AIRBORNE:
		return flying >= 2;
	case SNAP_CONTACT:
		return flying == 0 && awake >= 2 && lrg_dynamics_world_get_manifold_count (r->scene.dynamics) >= 2;
	case SNAP_REST:
	default:
		return awake == 0;
	}
}

/* A client that loads a vehicle's snapshot mid-crash is the server's copy
 * on that tick and after every step that follows, to the end of the
 * parts' debris lives, with no further data: taken with the parts in the
 * air, with them tumbling on the ground and on each other (the dynamics
 * world's contact state travels), and with them asleep. Each client
 * holds the bodies in other slots than the server (its world never saw
 * the parts leave one by one). */
static void
test_snapshot_late_joiner (void)
{
	Run               server;
	Run               clients[3];
	gboolean          joined[3] = { FALSE, FALSE, FALSE };
	guint             joined_at[3] = { 0, 0, 0 };
	g_autoptr(GError) error = NULL;
	guint             most_pieces = 0;
	guint             t;
	guint             k;

	snap_init (&server);
	for (k = 0; k < 3; k++)
	{
		g_autoptr(LrgPhysicsShape) pebble = lrg_physics_shape_new_sphere (0.1f);
		const gfloat               far_away[3] = { 300.0f, 0.5f, 300.0f };
		guint                      j;

		/* bodies of the client's own in the slots the server's parts
		 * have: every part's body gets another slot there */
		snap_init (&clients[k]);
		for (j = 0; j <= k; j++)
		{
			guint own = 0;

			g_assert_true (lrg_dynamics_world_add_body (clients[k].scene.dynamics, pebble, LRG_DYNAMICS_BODY_STATIC, 0.0f,
			                                            far_away, NULL, &own, NULL));
		}
	}

	for (t = 0; t < 900; t++)
	{
		run_tick (&server, t);
		most_pieces = MAX (most_pieces,
		                   lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (server.scene.world)));
		for (k = 0; k < 3; k++)
		{
			if (joined[k])
			{
				snap_tick (&clients[k]);
				if (!snap_equal (&server, &clients[k]))
					g_error ("client %u (joined at tick %u) parted from the server at tick %u", k, joined_at[k], t);
				continue;
			}
			/* after the last scripted event, at the first tick the parts
			 * are doing what this client waits for */
			if (t > 40 && snap_moment_is (&server, (SnapMoment) k))
			{
				g_autoptr(GBytes) snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (server.damage));
				guint             body_s;
				guint             body_c;

				g_assert_false (snap_equal (&server, &clients[k]));
				g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (clients[k].damage), snapshot, &error));
				g_assert_no_error (error);
				g_assert_true (snap_equal (&server, &clients[k]));
				g_assert_cmpuint (lrg_dynamics_world_get_manifold_count (clients[k].scene.dynamics), ==,
				                  lrg_dynamics_world_get_manifold_count (server.scene.dynamics));
				/* what it would send on is what it was sent */
				{
					g_autoptr(GBytes) again = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (clients[k].damage));

					g_assert_true (g_bytes_equal (snapshot, again));
				}
				/* same parts, other bodies */
				body_s = lrg_debris_manager_get_piece_body (
					lrg_destruction_world_get_debris_manager (server.scene.world),
					lrg_debris_manager_find_piece (lrg_destruction_world_get_debris_manager (server.scene.world), "car",
					                               0));
				body_c = lrg_debris_manager_get_piece_body (
					lrg_destruction_world_get_debris_manager (clients[k].scene.world),
					lrg_debris_manager_find_piece (lrg_destruction_world_get_debris_manager (clients[k].scene.world),
					                               "car", 0));
				g_assert_cmpuint (body_s, !=, body_c);
				joined[k] = TRUE;
				joined_at[k] = t;
				g_test_message ("client %u joined at tick %u", k, t);
			}
		}
	}
	/* all three moments came, in that order, and the run went on until
	 * the debris manager had removed every part */
	g_assert_true (joined[SNAP_AIRBORNE] && joined[SNAP_CONTACT] && joined[SNAP_REST]);
	g_assert_cmpuint (joined_at[SNAP_AIRBORNE], <, joined_at[SNAP_CONTACT]);
	g_assert_cmpuint (joined_at[SNAP_CONTACT], <, joined_at[SNAP_REST]);
	g_assert_cmpuint (most_pieces, >=, 3);
	g_assert_cmpuint (lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (server.scene.world)),
	                  ==, 0);
	for (k = 0; k < 3; k++)
	{
		g_assert_true (snap_equal (&server, &clients[k]));
		g_assert_cmpuint (lrg_debris_manager_get_piece_count (
		                      lrg_destruction_world_get_debris_manager (clients[k].scene.world)), ==, 0);
		run_clear (&clients[k]);
	}
	run_clear (&server);
}

static guint64
snap_fnv1a (const guint8 *data,
            gsize         size)
{
	guint64 h = G_GUINT64_CONSTANT (0xcbf29ce484222325);
	gsize   i;

	for (i = 0; i < size; i++)
	{
		h ^= data[i];
		h *= G_GUINT64_CONSTANT (0x100000001b3);
	}
	return h;
}

/* Untrusted bytes: every truncation, flipped bytes, a block cut out with
 * the checksum made right again, another vehicle's snapshot: all refused,
 * and the client (state, debris records, bodies, what it would save)
 * is as it was. The client has loose parts of its own in contact when
 * the bad bytes come, so "as it was" includes a pile. */
static void
test_snapshot_refused (void)
{
	Run                server;
	Run                client;
	Run                twin;
	g_autoptr(GBytes)  snapshot = NULL;
	g_autoptr(GBytes)  before = NULL;
	g_autoptr(GBytes)  after = NULL;
	g_autoptr(GError)  error = NULL;
	g_autofree guint8 *work = NULL;
	const guint8      *data;
	gsize              size = 0;
	gsize              cut;
	guint              bodies_before;
	guint              t;

	snap_init (&server);
	snap_init (&client);
	snap_init (&twin);
	for (t = 0; t < 60 || !snap_moment_is (&server, SNAP_CONTACT); t++)
	{
		g_assert_cmpuint (t, <, 400);
		run_tick (&server, t);
	}
	/* the client and its twin: the same crash, cut short (other parts
	 * loose, elsewhere) */
	for (t = 0; t < 30; t++)
	{
		run_tick (&client, t);
		run_tick (&twin, t);
	}
	g_assert_true (snap_equal (&client, &twin));
	g_assert_false (snap_equal (&server, &client));

	snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (server.damage));
	data = g_bytes_get_data (snapshot, &size);
	before = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (client.damage));
	bodies_before = lrg_dynamics_world_get_body_count (client.scene.dynamics);

#define REFUSED(bytes_, what) \
	G_STMT_START { \
		if (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (client.damage), (bytes_), &error)) \
			g_error ("a vehicle snapshot with %s was accepted", (what)); \
		g_assert_nonnull (error); \
		g_clear_error (&error); \
	} G_STMT_END

	/* every shorter length */
	for (cut = 1; cut <= size; cut++)
	{
		g_autoptr(GBytes) bad = g_bytes_new (data, size - cut);

		REFUSED (bad, "a truncated end");
	}
	/* a flipped byte every 23 bytes, and each of the last 64 */
	work = g_malloc (size);
	for (cut = 0; cut < size; cut += (cut + 64 >= size) ? 1 : 23)
	{
		g_autoptr(GBytes) bad = NULL;

		memcpy (work, data, size);
		work[cut] ^= 0x5a;
		bad = g_bytes_new (work, size);
		REFUSED (bad, "a flipped byte");
	}
	/* bytes cut out before the checksum (the end of the contact state),
	 * the checksum made right: the blocks' own checks refuse it */
	for (cut = 4; cut <= 44; cut += 8)
	{
		guint64           sum;
		g_autoptr(GBytes) bad = NULL;

		memcpy (work, data, size - cut - 8);
		sum = GUINT64_TO_LE (snap_fnv1a (work, size - cut - 8));
		memcpy (work + size - cut - 8, &sum, 8);
		bad = g_bytes_new (work, size - cut);
		REFUSED (bad, "a shortened contact state");
	}
	/* another version, the checksum made right */
	{
		guint32           version = GUINT32_TO_LE (2);
		guint64           sum;
		g_autoptr(GBytes) bad = NULL;

		memcpy (work, data, size);
		memcpy (work + 4, &version, 4);
		sum = GUINT64_TO_LE (snap_fnv1a (work, size - 8));
		memcpy (work + size - 8, &sum, 8);
		bad = g_bytes_new (work, size);
		REFUSED (bad, "another version");
	}
	/* a fractured mesh's kind of bytes: not a vehicle snapshot at all */
	{
		g_autoptr(GBytes) bad = state_of (server.damage);

		REFUSED (bad, "state bytes instead");
	}
#undef REFUSED

	/* nothing changed: the client would save what it would have saved,
	 * holds the bodies it held, and goes on like its twin */
	after = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (client.damage));
	g_assert_true (g_bytes_equal (before, after));
	g_assert_cmpuint (lrg_dynamics_world_get_body_count (client.scene.dynamics), ==, bodies_before);
	g_assert_true (snap_equal (&client, &twin));
	for (t = 30; t < 200; t++)
	{
		run_tick (&client, t);
		run_tick (&twin, t);
		g_assert_true (snap_equal (&client, &twin));
	}

	/* and the real bytes still load into it */
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (client.damage), snapshot, &error));
	g_assert_no_error (error);
	g_assert_true (snap_equal (&server, &client));

	run_clear (&twin);
	run_clear (&client);
	run_clear (&server);
}

/* Without a world, and without a dynamics world: the snapshot is the
 * state (no records, no poses, no contacts) and round trips. */
static void
test_snapshot_bare (void)
{
	LrgVehicleDamage  *a = new_car ("car", NULL);
	LrgVehicleDamage  *b = new_car ("car", NULL);
	g_autoptr(GBytes)  snapshot = NULL;
	g_autoptr(GError)  error = NULL;

	lrg_vehicle_damage_damage_part (a, "front_bumper", 1.0e9);
	lrg_vehicle_damage_damage_part (a, "engine", 40.0);
	g_assert_cmpuint (checksum_of (a), !=, checksum_of (b));
	snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (a));
	g_assert_true (lrg_destructible_load_snapshot (LRG_DESTRUCTIBLE (b), snapshot, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (checksum_of (a), ==, checksum_of (b));
	g_assert_true (lrg_vehicle_damage_is_part_detached (b, 0));
	g_object_unref (a);
	g_object_unref (b);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/vehicle-damage/default-parts", test_default_parts);
	g_test_add_func ("/vehicle-damage/add-part", test_add_part);
	g_test_add_func ("/vehicle-damage/front-impact", test_front_impact);
	g_test_add_func ("/vehicle-damage/local-frame", test_local_frame);
	g_test_add_func ("/vehicle-damage/detach", test_detach);
	g_test_add_func ("/vehicle-damage/detach-debris", test_detach_debris);
	g_test_add_func ("/vehicle-damage/engine-disable", test_engine_disable);
	g_test_add_func ("/vehicle-damage/fuel-explosion", test_fuel_explosion);
	g_test_add_func ("/vehicle-damage/steering-pull", test_steering_pull);
	g_test_add_func ("/vehicle-damage/wheel-loss", test_wheel_loss);
	g_test_add_func ("/vehicle-damage/handling-baselines", test_handling_baselines);
	g_test_add_func ("/vehicle-damage/collision-threshold", test_collision_threshold);
	g_test_add_func ("/vehicle-damage/shared-crash", test_shared_crash);
	g_test_add_func ("/vehicle-damage/world-routing", test_world_routing);
	g_test_add_func ("/vehicle-damage/state/round-trip", test_state_round_trip);
	g_test_add_func ("/vehicle-damage/state/loaded-like-unloaded", test_state_loaded_like_unloaded);
	g_test_add_func ("/vehicle-damage/state/handling-follows", test_state_handling_follows);
	g_test_add_func ("/vehicle-damage/state/refused", test_state_refused);
	g_test_add_func ("/vehicle-damage/snapshot/late-joiner", test_snapshot_late_joiner);
	g_test_add_func ("/vehicle-damage/snapshot/refused", test_snapshot_refused);
	g_test_add_func ("/vehicle-damage/snapshot/bare", test_snapshot_bare);

	return g_test_run ();
}
