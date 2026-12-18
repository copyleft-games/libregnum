/* vehicle-damage.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Vehicle damage with LrgVehicleDamage: two box-bodied cars on a flat
 * arena. The red one rams the parked blue one; every crash dents both
 * shells (LrgDeformableMesh), wears the parts near the hit and, when a
 * part's health runs out, throws it off as a debris body. A mine then
 * takes one of the red car's front wheels: it leans on the missing
 * corner, is slower and, with the steering held straight, turns towards
 * the lost wheel. The HUD shows each car from above, every zone coloured
 * by its health.
 *
 * Without --screenshot the red car is yours: W / Up throttle, S / Down
 * brake (held at a standstill: reverse), A / D steer, M sets off a mine
 * under a front wheel, R repairs both cars, right mouse drag orbits, the
 * wheel zooms, Esc quits. With --script (and always with --screenshot)
 * the scripted sequence plays instead.
 *
 * Left and right: LrgVehicle calls its -X side "left" (wheel 0, negative
 * steering). Drawn in raylib's right-handed world with +Z forward, -X is
 * on the driver's right. The example goes by what is seen: A steers to
 * the left of the screen (positive steering), and the HUD's cars are
 * drawn as seen from above (+X on the left).
 *
 * The arcade LrgVehicle has neither collision detection nor a reverse
 * gear; this example does both itself (two circles per car, a wall, and
 * a slow push backwards), and reports each crash once with
 * lrg_vehicle_damage_report_collision().
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>

static const gchar *license_text =
	"vehicle-damage - libregnum vehicle damage example\n"
	"Copyright 2026 Zach Podbielniak\n"
	"\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published\n"
	"by the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n"
	"\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n"
	"\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n";

#define STEP          (1.0 / 60.0)
#define AXLE_HEIGHT   (0.35f)   /* the vehicles' position: wheel centres */
#define CAR_RADIUS    (1.0f)    /* each car is two circles of this radius */
#define CAR_CIRCLE_Z  (1.0f)    /* at +- this along its length */
#define WALL_Z        (45.0f)   /* the barrier's near face */
#define REVERSE_SPEED (5.0f)
#define CRASH_HEIGHT  (0.8)     /* crashes are reported at bonnet height above the axles */
#define N_CARS        (2)
#define PLAYER        (0)
#define TARGET        (1)

/* ==========================================================================
 * The scene (no graphics: the self-test runs it headless)
 * ========================================================================== */

typedef struct
{
	LrgVehicle       *vehicle;
	LrgVehicleDamage *damage;
	gfloat           *rest;       /* the shell's undented vertices */
	guint             n_floats;
	guint8            paint[4];
	const gchar      *label;

	/* drawing */
	Mesh              mesh;
	gboolean          mesh_ready;
	guint64           mesh_mask;  /* the detached parts the mesh was built without */
} Car;

typedef struct
{
	LrgDynamicsWorld    *dynamics;
	LrgDestructionWorld *world;
	Car                  cars[N_CARS];
	GArray              *trail;      /* gfloat x, z pairs: where the player drove */
	GString             *log;        /* what happened, for the self-test */
	guint                frame;
	guint                cooldown;   /* frames until the next crash counts */
	guint                crashes;
	/* the script */
	guint                phase;
	guint                phase_frame;
	const gchar         *caption;
	gboolean             has_straight;   /* the limp phase began: */
	gfloat               straight[4];    /* where (x, z) and which way (x, z) straight ahead was */
} Arena;

static void
car_init (Car                 *car,
          const gchar         *id,
          const gchar         *label,
          LrgDestructionWorld *world,
          gfloat               x,
          gfloat               z,
          gfloat               yaw,
          guint8               r,
          guint8               g,
          guint8               b)
{
	g_autoptr(GError) error = NULL;
	const gfloat     *pos;

	memset (car, 0, sizeof (*car));
	car->vehicle = lrg_vehicle_new ();
	lrg_vehicle_setup_standard_wheels (car->vehicle, 2.5f, 1.6f, AXLE_HEIGHT);
	lrg_vehicle_set_position (car->vehicle, x, AXLE_HEIGHT, z);
	lrg_vehicle_set_rotation (car->vehicle, 0.0f, yaw, 0.0f);
	/* no art: a 1.9 x 1.1 x 4 m box shell derived from the wheels, with
	 * the default parts */
	car->damage = lrg_vehicle_damage_new_box_body (id, car->vehicle, NULL, NULL, 12, &error);
	if (car->damage == NULL)
		g_error ("vehicle-damage: %s", error->message);
	if (!lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (car->damage), &error))
		g_error ("vehicle-damage: %s", error->message);
	/* a crash reaches 0.9 m from where it hit (1.2 m by default): a hit on
	 * the nose stays in the nose and leaves the front wheels mostly alone */
	g_object_set (car->damage, "impact-radius", 0.9, NULL);
	/* the baselines the damage scales */
	lrg_vehicle_damage_apply_handling (car->damage);

	pos = lrg_deformable_mesh_get_positions (lrg_vehicle_damage_get_body (car->damage), &car->n_floats);
	car->rest = (gfloat *) g_memdup2 (pos, car->n_floats * sizeof (gfloat));
	car->paint[0] = r;
	car->paint[1] = g;
	car->paint[2] = b;
	car->paint[3] = 255;
	car->label = label;
}

static void
arena_init (Arena *a)
{
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat gravity[3] = { 0.0f, -9.81f, 0.0f };
	guint        ground;

	memset (a, 0, sizeof (*a));
	/* loose parts fall in a dynamics world with a ground plane */
	a->dynamics = lrg_dynamics_world_new ();
	lrg_dynamics_world_set_gravity (a->dynamics, gravity, NULL);
	lrg_dynamics_world_add_plane (a->dynamics, up, 0.0f, &ground, NULL);
	a->world = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (a->world, a->dynamics);

	/* the red car looks along +Z at the blue one, parked broadside */
	car_init (&a->cars[PLAYER], "red", "red (yours)", a->world, 0.0f, -12.0f, 0.0f, 196, 52, 44);
	car_init (&a->cars[TARGET], "blue", "blue (parked)", a->world, 0.0f, 0.0f, (gfloat) (G_PI / 2.0), 48, 96, 178);
	lrg_vehicle_set_handbrake (a->cars[TARGET].vehicle, TRUE);

	a->trail = g_array_new (FALSE, FALSE, sizeof (gfloat));
	a->log = g_string_new (NULL);
	a->caption = "the red car rams the parked blue one";
}

static void
arena_clear (Arena *a)
{
	guint i;

	for (i = 0; i < N_CARS; i++)
	{
		lrg_destruction_world_remove (a->world, LRG_DESTRUCTIBLE (a->cars[i].damage));
		g_clear_object (&a->cars[i].damage);
		g_clear_object (&a->cars[i].vehicle);
		g_free (a->cars[i].rest);
	}
	g_array_unref (a->trail);
	g_string_free (a->log, TRUE);
	g_clear_object (&a->world);
	g_clear_object (&a->dynamics);
}

/* car_axes:
 * The car's forward and right unit vectors on the ground (x, z). */
static void
car_axes (Car    *car,
          gfloat *forward,
          gfloat *right)
{
	gfloat fx;
	gfloat fy;
	gfloat fz;

	lrg_vehicle_get_forward_vector (car->vehicle, &fx, &fy, &fz);
	forward[0] = fx;
	forward[1] = fz;
	/* right = forward turned a quarter towards +X: (z, -x) */
	right[0] = fz;
	right[1] = -fx;
}

/* stop_car:
 * Stops a car dead where it is (the arcade vehicle has no velocity
 * setter: lrg_vehicle_reset() zeroes its motion and inputs). */
static void
stop_car (Car *car)
{
	lrg_vehicle_reset (car->vehicle);
}

/* mine:
 * A small blast under the car's wheel 0 (a front wheel: the one LrgVehicle
 * calls front left). */
static void
mine (Arena *a,
      Car   *car)
{
	g_autoptr(LrgDamageEvent) blast = NULL;
	gfloat                    m[16];
	gfloat                    half[3];
	gdouble                   at[3];
	gint                      wheel = lrg_vehicle_damage_find_part (car->damage, "wheel_0");

	if (wheel < 0 || lrg_vehicle_damage_is_part_detached (car->damage, (guint) wheel))
		return;
	lrg_vehicle_damage_get_part_transform (car->damage, (guint) wheel, m, half);
	at[0] = m[12];
	at[1] = 0.05;
	at[2] = m[14];
	blast = lrg_damage_event_new_explosion (at, 1.2, 150.0e3);
	lrg_destruction_world_queue_damage (a->world, blast, NULL);
	g_string_append_printf (a->log, "frame %u: a mine under a front wheel (wheel_0) of %s\n", a->frame, car->label);
}

/* collide:
 * The example's own collision detection: each car is two circles on the
 * ground. Where a circle of the player's car overlaps one of the other's
 * the cars are pushed apart and stopped, and the crash is reported once,
 * on the player's car: the destruction world hands the event to both. */
static void
collide (Arena *a)
{
	Car    *p = &a->cars[PLAYER];
	Car    *t = &a->cars[TARGET];
	gfloat  pf[2];
	gfloat  pr[2];
	gfloat  tf[2];
	gfloat  tr[2];
	gfloat  px;
	gfloat  py;
	gfloat  pz;
	gfloat  tx;
	gfloat  ty;
	gfloat  tz;
	gfloat  vx;
	gfloat  vy;
	gfloat  vz;
	gdouble sum_point[2] = { 0.0, 0.0 };
	gdouble sum_normal[2] = { 0.0, 0.0 };
	gfloat  hardest = 0.0f;
	guint   touching = 0;
	gint    i;
	gint    j;

	car_axes (p, pf, pr);
	car_axes (t, tf, tr);
	lrg_vehicle_get_position (p->vehicle, &px, &py, &pz);
	lrg_vehicle_get_position (t->vehicle, &tx, &ty, &tz);
	lrg_vehicle_get_velocity (p->vehicle, &vx, &vy, &vz);

	for (i = -1; i <= 1; i += 2)
		for (j = -1; j <= 1; j += 2)
		{
			gfloat ax = px + pf[0] * CAR_CIRCLE_Z * (gfloat) i;
			gfloat az = pz + pf[1] * CAR_CIRCLE_Z * (gfloat) i;
			gfloat bx = tx + tf[0] * CAR_CIRCLE_Z * (gfloat) j;
			gfloat bz = tz + tf[1] * CAR_CIRCLE_Z * (gfloat) j;
			gfloat dx = ax - bx;
			gfloat dz = az - bz;
			gfloat dist = sqrtf (dx * dx + dz * dz);
			gfloat overlap = 2.0f * CAR_RADIUS - dist;
			gfloat closing;

			if (overlap <= 0.0f || dist < 1e-4f)
				continue;
			/* n points from the other car into the player's */
			dx /= dist;
			dz /= dist;
			closing = -(vx * dx + vz * dz);
			if (closing > 0.0f)
			{
				/* several circle pairs can touch in one crash (a hit
				 * square on the middle touches two): the crash is at
				 * their mean, as hard as the hardest */
				sum_point[0] += 0.5 * (gdouble) (ax + bx);
				sum_point[1] += 0.5 * (gdouble) (az + bz);
				sum_normal[0] += (gdouble) dx;
				sum_normal[1] += (gdouble) dz;
				hardest = MAX (hardest, closing);
				touching++;
			}
			/* apart */
			px += dx * overlap;
			pz += dz * overlap;
			lrg_vehicle_set_position (p->vehicle, px, py, pz);
		}
	if (touching > 0)
	{
		if (a->cooldown == 0)
		{
			gdouble point[3];
			gdouble normal[3];

			point[0] = sum_point[0] / (gdouble) touching;
			point[1] = (gdouble) AXLE_HEIGHT + CRASH_HEIGHT;
			point[2] = sum_point[1] / (gdouble) touching;
			/* report_collision normalises it */
			normal[0] = sum_normal[0];
			normal[1] = 0.0;
			normal[2] = sum_normal[1];
			if (lrg_vehicle_damage_report_collision (p->damage, point, normal, (gdouble) hardest,
			                                         (gdouble) lrg_vehicle_get_mass (t->vehicle)))
			{
				a->crashes++;
				a->cooldown = 20;
				g_string_append_printf (a->log, "frame %u: crash %u at %.1f m/s\n", a->frame, a->crashes,
				                        (gdouble) hardest);
			}
		}
		/* and the player stops */
		stop_car (p);
	}

	/* the barrier at the north end: a wall does not move (mass 0) */
	{
		gfloat nose = pz + pf[1] * (CAR_CIRCLE_Z + CAR_RADIUS);

		if (nose > WALL_Z && pf[1] > 0.0f)
		{
			if (vz > 0.0f && a->cooldown == 0)
			{
				gdouble point[3];
				gdouble normal[3] = { 0.0, 0.0, -1.0 };

				point[0] = (gdouble) (px + pf[0] * 2.0f);
				point[1] = (gdouble) AXLE_HEIGHT + CRASH_HEIGHT;
				point[2] = (gdouble) WALL_Z;
				if (lrg_vehicle_damage_report_collision (p->damage, point, normal, (gdouble) vz, 0.0))
				{
					a->crashes++;
					a->cooldown = 20;
					g_string_append_printf (a->log, "frame %u: crash %u into the wall at %.1f m/s\n", a->frame,
					                        a->crashes, (gdouble) vz);
				}
			}
			lrg_vehicle_set_position (p->vehicle, px, py, pz - (nose - WALL_Z));
			stop_car (p);
		}
	}
}

/* lean:
 * A car without a wheel leans on that corner: roll towards the side,
 * pitch towards the end (the damage model reads the vehicle's whole
 * rotation, so the shell and the part boxes lean with it). */
static void
lean (Car *car)
{
	gfloat pitch;
	gfloat yaw;
	gfloat roll;
	gfloat want_pitch = 0.0f;
	gfloat want_roll = 0.0f;
	guint  i;

	for (i = 0; i < lrg_vehicle_get_wheel_count (car->vehicle); i++)
	{
		g_autofree gchar *name = g_strdup_printf ("wheel_%u", i);
		gint              part = lrg_vehicle_damage_find_part (car->damage, name);
		const LrgWheel   *w = lrg_vehicle_get_wheel (car->vehicle, i);

		if (part < 0 || !lrg_vehicle_damage_is_part_detached (car->damage, (guint) part))
			continue;
		/* positive roll lifts the +X side; positive pitch drops the nose */
		want_roll += w->offset_x < 0.0f ? 0.07f : -0.07f;
		want_pitch += w->offset_z > 0.0f ? 0.035f : -0.035f;
	}
	lrg_vehicle_get_rotation (car->vehicle, &pitch, &yaw, &roll);
	/* ease into it over a few frames */
	pitch += (want_pitch - pitch) * 0.2f;
	roll += (want_roll - roll) * 0.2f;
	lrg_vehicle_set_rotation (car->vehicle, pitch, yaw, roll);
}

/* arena_step:
 * One fixed step: the player's inputs, both vehicles, the example's
 * collisions, then the worlds and the handling the damage leaves. */
static void
arena_step (Arena    *a,
            gfloat    throttle,
            gfloat    brake,
            gfloat    steering,
            gboolean  reverse)
{
	Car   *p = &a->cars[PLAYER];
	guint  i;

	lrg_vehicle_set_throttle (p->vehicle, throttle);
	lrg_vehicle_set_brake (p->vehicle, brake);
	/* through the damage model: it adds the steering pull */
	lrg_vehicle_damage_set_steering (p->damage, (gdouble) steering);

	for (i = 0; i < N_CARS; i++)
		lrg_vehicle_update (a->cars[i].vehicle, (gfloat) STEP);
	/* the example's reverse gear: a slow push backwards from a standstill */
	if (reverse && lrg_vehicle_get_speed (p->vehicle) < 0.5f)
	{
		gfloat f[2];
		gfloat r[2];
		gfloat x;
		gfloat y;
		gfloat z;

		car_axes (p, f, r);
		lrg_vehicle_get_position (p->vehicle, &x, &y, &z);
		lrg_vehicle_set_position (p->vehicle, x - f[0] * REVERSE_SPEED * (gfloat) STEP, y,
		                          z - f[1] * REVERSE_SPEED * (gfloat) STEP);
	}

	collide (a);
	if (a->cooldown > 0)
		a->cooldown--;
	for (i = 0; i < N_CARS; i++)
	{
		lean (&a->cars[i]);
		lrg_vehicle_damage_sync_pose (a->cars[i].damage);
	}

	lrg_dynamics_world_step (a->dynamics, (gfloat) STEP, NULL, NULL);
	lrg_destruction_world_step (a->world, STEP);
	/* idempotent: baseline x what the parts' health leaves */
	for (i = 0; i < N_CARS; i++)
		lrg_vehicle_damage_apply_handling (a->cars[i].damage);

	/* where the player drove (every third frame) */
	if (a->frame % 3 == 0)
	{
		gfloat x;
		gfloat y;
		gfloat z;

		lrg_vehicle_get_position (p->vehicle, &x, &y, &z);
		g_array_append_val (a->trail, x);
		g_array_append_val (a->trail, z);
	}
	a->frame++;
}

/* The script's phases. */
enum
{
	PHASE_RAM,      /* full throttle until the next crash */
	PHASE_BACK,     /* reverse for a moment */
	PHASE_MINE,     /* the mine goes off, the car stands */
	PHASE_TURN,     /* turn away, towards +X */
	PHASE_LIMP,     /* drive "straight": the car turns towards its lost wheel */
	PHASE_DONE
};

#define SCRIPT_RAMS       (5)
#define SCRIPT_BACK       (95)
#define SCRIPT_BACK_LAST  (160)   /* room to turn away without clipping the blue car */
#define SCRIPT_LIMP       (180)
#define SCRIPT_MINE_WAIT  (50)
#define SCRIPT_TURN       (95)

/* script_step:
 * The scripted sequence, one fixed step. Everything is a function of
 * the frame count and the simulation, so the same frame always shows
 * the same picture. */
static void
script_step (Arena *a)
{
	gfloat   throttle = 0.0f;
	gfloat   brake = 0.0f;
	gfloat   steering = 0.0f;
	gboolean reverse = FALSE;
	guint    before = a->crashes;

	switch (a->phase)
	{
	case PHASE_RAM:
		throttle = 1.0f;
		/* the driver aims at the middle of the blue car, against whatever
		 * pull the damage has given the steering by now */
		{
			gfloat x;
			gfloat y;
			gfloat z;
			gfloat tx;
			gfloat ty;
			gfloat tz;
			gfloat error;

			lrg_vehicle_get_position (a->cars[PLAYER].vehicle, &x, &y, &z);
			lrg_vehicle_get_position (a->cars[TARGET].vehicle, &tx, &ty, &tz);
			error = atan2f (tx - x, tz - z) - lrg_vehicle_get_heading (a->cars[PLAYER].vehicle);
			steering = CLAMP (4.0f * error, -1.0f, 1.0f);
		}
		a->caption = "the red car rams the parked blue one: both shells dent, the parts near the hit lose health";
		break;
	case PHASE_BACK:
		reverse = TRUE;
		a->caption = lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (a->world)) == 0
		             ? "backing off for the next run: both shells are dented, the zones near the hit lost health"
		             : "backing off for the next run; parts whose health ran out lie on the ground";
		break;
	case PHASE_MINE:
		a->caption = "a mine takes one of the red car's front wheels";
		break;
	case PHASE_TURN:
		throttle = 0.6f;
		steering = 1.0f;
		a->caption = "turning away on three wheels: slower, leaning on the missing corner";
		break;
	case PHASE_LIMP:
		throttle = 0.3f;
		a->caption = "steering held straight: the lost wheel drags the car round, away from straight ahead (the yellow line)";
		break;
	default:
		brake = 1.0f;
		a->caption = "steering held straight: the lost wheel dragged the car round, away from straight ahead (the yellow line)";
		break;
	}
	arena_step (a, throttle, brake, steering, reverse);
	a->phase_frame++;

	switch (a->phase)
	{
	case PHASE_RAM:
		if (a->crashes > before)
		{
			a->phase = PHASE_BACK;
			a->phase_frame = 0;
		}
		break;
	case PHASE_BACK:
		if (a->phase_frame >= (a->crashes >= SCRIPT_RAMS ? SCRIPT_BACK_LAST : SCRIPT_BACK))
		{
			if (a->crashes >= SCRIPT_RAMS)
			{
				a->phase = PHASE_MINE;
				mine (a, &a->cars[PLAYER]);
			}
			else
				a->phase = PHASE_RAM;
			a->phase_frame = 0;
		}
		break;
	case PHASE_MINE:
		if (a->phase_frame >= SCRIPT_MINE_WAIT)
		{
			a->phase = PHASE_TURN;
			a->phase_frame = 0;
		}
		break;
	case PHASE_TURN:
		if (a->phase_frame >= SCRIPT_TURN)
		{
			gfloat f[2];
			gfloat r[2];
			gfloat y;

			/* from here the wheel is held straight: remember where
			 * straight ahead points, to draw it beside the real track */
			car_axes (&a->cars[PLAYER], f, r);
			lrg_vehicle_get_position (a->cars[PLAYER].vehicle, &a->straight[0], &y, &a->straight[1]);
			a->straight[2] = f[0];
			a->straight[3] = f[1];
			a->has_straight = TRUE;
			a->phase = PHASE_LIMP;
			a->phase_frame = 0;
		}
		break;
	case PHASE_LIMP:
		if (a->phase_frame >= SCRIPT_LIMP)
		{
			a->phase = PHASE_DONE;
			a->phase_frame = 0;
		}
		break;
	default:
		break;
	}
}

/* ==========================================================================
 * Self-test (headless)
 * ========================================================================== */

static gboolean
part_off (Car         *car,
          const gchar *name)
{
	gint i = lrg_vehicle_damage_find_part (car->damage, name);

	return i >= 0 && lrg_vehicle_damage_is_part_detached (car->damage, (guint) i);
}

static gint
self_test (void)
{
	Arena              a;
	Arena              b;
	LrgVehicleHandling h;
	gdouble            heading_at_limp = 0.0;
	gdouble            heading_end;
	gfloat             top_speed;
	guint              f;
	gint               status = 1;

	arena_init (&a);
	arena_init (&b);
	top_speed = lrg_vehicle_get_max_speed (a.cars[PLAYER].vehicle);
	for (f = 0; f < 1400; f++)
	{
		script_step (&a);
		script_step (&b);
		if (a.phase == PHASE_LIMP && a.phase_frame == 0)
			heading_at_limp = (gdouble) lrg_vehicle_get_heading (a.cars[PLAYER].vehicle);
		/* two runs of the same script never part */
		if (lrg_destruction_world_checksum (a.world) != lrg_destruction_world_checksum (b.world))
		{
			g_printerr ("self-test: two identical runs parted at frame %u\n", f);
			goto out;
		}
	}
	g_print ("%s", a.log->str);
	for (f = 0; f < lrg_vehicle_damage_get_n_parts (a.cars[PLAYER].damage); f++)
		g_print ("  %-12s red %3d %%%s   blue %3d %%%s\n", lrg_vehicle_damage_get_part_name (a.cars[PLAYER].damage, f),
		         (gint) (100.0 * lrg_vehicle_damage_get_part_fraction (a.cars[PLAYER].damage, f) + 0.5),
		         lrg_vehicle_damage_is_part_detached (a.cars[PLAYER].damage, f) ? " (off)" : "      ",
		         (gint) (100.0 * lrg_vehicle_damage_get_part_fraction (a.cars[TARGET].damage, f) + 0.5),
		         lrg_vehicle_damage_is_part_detached (a.cars[TARGET].damage, f) ? " (off)" : "");
	heading_end = (gdouble) lrg_vehicle_get_heading (a.cars[PLAYER].vehicle);
	lrg_vehicle_damage_get_handling (a.cars[PLAYER].damage, &h);

	if (a.crashes < SCRIPT_RAMS)
		g_printerr ("self-test: only %u crashes\n", a.crashes);
	else if (!part_off (&a.cars[PLAYER], "front_bumper") || !part_off (&a.cars[PLAYER], "hood"))
		g_printerr ("self-test: the red car kept its bumper or hood\n");
	else if (!part_off (&a.cars[TARGET], "right_door"))
		g_printerr ("self-test: the blue car kept its right door\n");
	else if (lrg_deformable_mesh_get_max_displacement (lrg_vehicle_damage_get_body (a.cars[TARGET].damage)) < 0.1)
		g_printerr ("self-test: the blue car is not dented\n");
	else if (!part_off (&a.cars[PLAYER], "wheel_0"))
		g_printerr ("self-test: the mine left the wheel on\n");
	else if (!(h.steering_pull < -0.1) || !(h.wheel_grip[0] < 0.2) || !(h.top_speed < 0.9))
		g_printerr ("self-test: losing a wheel did not change the handling (pull %.2f, grip %.2f, top speed %.2f)\n",
		            h.steering_pull, h.wheel_grip[0], h.top_speed);
	else if (!(lrg_vehicle_get_max_speed (a.cars[PLAYER].vehicle) < top_speed))
		g_printerr ("self-test: the handling was not pushed into the vehicle\n");
	else if (a.phase != PHASE_DONE || !(heading_end < heading_at_limp - 0.3))
		g_printerr ("self-test: the car did not turn towards its lost wheel (heading %.2f -> %.2f)\n", heading_at_limp,
		            heading_end);
	else if (lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (a.world)) < 4)
		g_printerr ("self-test: fewer than four loose parts\n");
	else if (lrg_vehicle_damage_is_disabled (a.cars[PLAYER].damage))
		g_printerr ("self-test: the script killed the red car's engine\n");
	else
	{
		/* and a repair gives the vehicle back exactly */
		lrg_vehicle_damage_repair_all (a.cars[PLAYER].damage);
		if (lrg_vehicle_get_max_speed (a.cars[PLAYER].vehicle) != top_speed ||
		    lrg_vehicle_damage_get_total_integrity (a.cars[PLAYER].damage) != 1.0)
			g_printerr ("self-test: the repair did not restore the vehicle\n");
		else
		{
			g_print ("self-test: ok\n");
			status = 0;
		}
	}

out:
	arena_clear (&a);
	arena_clear (&b);
	return status;
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

static Material scene_material;
static Mesh     cube_mesh;
static Mesh     wheel_mesh;
static Mesh     ground_mesh;

static Matrix
to_matrix (const gfloat *f)
{
	Matrix m;

	/* raylib's fields are named by storage index, column-major like ours */
	m.m0 = f[0];   m.m1 = f[1];   m.m2 = f[2];   m.m3 = f[3];
	m.m4 = f[4];   m.m5 = f[5];   m.m6 = f[6];   m.m7 = f[7];
	m.m8 = f[8];   m.m9 = f[9];   m.m10 = f[10]; m.m11 = f[11];
	m.m12 = f[12]; m.m13 = f[13]; m.m14 = f[14]; m.m15 = f[15];
	return m;
}

/* scaled:
 * @m with its three axes scaled: m x S (sx, sy, sz), moved by @offset in
 * its own frame first. */
static void
scaled (const gfloat *m,
        gfloat        sx,
        gfloat        sy,
        gfloat        sz,
        const gfloat *offset,
        gfloat       *out)
{
	guint k;

	memcpy (out, m, 16 * sizeof (gfloat));
	if (offset != NULL)
		for (k = 0; k < 3; k++)
			out[12 + k] += m[k] * offset[0] + m[4 + k] * offset[1] + m[8 + k] * offset[2];
	for (k = 0; k < 3; k++)
	{
		out[k] *= sx;
		out[4 + k] *= sy;
		out[8 + k] *= sz;
	}
}

static void
draw_solid (Mesh          mesh,
            const gfloat *matrix,
            Color         color)
{
	scene_material.maps[MATERIAL_MAP_DIFFUSE].color = color;
	DrawMesh (mesh, scene_material, to_matrix (matrix));
}

/* panel_gone:
 * Whether the point @p of the undented shell lies in the box of a body
 * panel that came off (the wheels are not part of the shell). */
static gboolean
panel_gone (Car          *car,
            const gfloat *p)
{
	guint n = lrg_vehicle_damage_get_n_parts (car->damage);
	guint i;

	for (i = 0; i < n; i++)
	{
		gdouble lo[3];
		gdouble hi[3];

		if (!lrg_vehicle_damage_is_part_detached (car->damage, i) ||
		    (lrg_vehicle_damage_get_part_flags (car->damage, i) & LRG_VEHICLE_PART_WHEEL) != 0)
			continue;
		lrg_vehicle_damage_get_part_box (car->damage, i, lo, hi);
		if (p[0] >= lo[0] - 0.02 && p[0] <= hi[0] + 0.02 && p[1] >= lo[1] - 0.02 && p[1] <= hi[1] + 0.02 &&
		    p[2] >= lo[2] - 0.02 && p[2] <= hi[2] + 0.02)
			return TRUE;
	}
	return FALSE;
}

/* car_mesh_update:
 * The shell as a raylib mesh with dynamic buffers: the dented positions
 * and normals, a vertex colour that darkens with the depth of the dent,
 * and only the triangles outside the boxes of detached panels (the
 * shell itself cannot hide a region, so the example leaves the holes). */
static void
car_mesh_update (Car *car)
{
	LrgDeformableMesh *shell = lrg_vehicle_damage_get_body (car->damage);
	const gfloat      *pos = lrg_deformable_mesh_get_positions (shell, NULL);
	const gfloat      *nrm = lrg_deformable_mesh_get_normals (shell, NULL);
	guint              n_indices = 0;
	const guint32     *idx = lrg_deformable_mesh_get_indices (shell, &n_indices);
	guint              n_vertices = car->n_floats / 3;
	guint              n_parts = lrg_vehicle_damage_get_n_parts (car->damage);
	guint64            mask = 0;
	guint              i;
	guint              v;

	for (i = 0; i < n_parts; i++)
		if (lrg_vehicle_damage_is_part_detached (car->damage, i))
			mask |= G_GUINT64_CONSTANT (1) << i;

	if (!car->mesh_ready || mask != car->mesh_mask)
	{
		Mesh  m;
		guint kept = 0;
		guint t;

		if (car->mesh_ready)
			UnloadMesh (car->mesh);
		memset (&m, 0, sizeof (m));
		m.vertexCount = (int) n_vertices;
		m.vertices = (float *) RL_MALLOC (3 * sizeof (float) * n_vertices);
		m.normals = (float *) RL_MALLOC (3 * sizeof (float) * n_vertices);
		m.colors = (unsigned char *) RL_MALLOC (4 * n_vertices);
		m.indices = (unsigned short *) RL_MALLOC (sizeof (unsigned short) * n_indices);
		/* The box shell is made of quads, two triangles each (a, b, c and
		 * a, c, d): a quad stays or goes as a whole, judged by the middle
		 * of its diagonal a-c, or the hole's edge would be a saw. */
		for (t = 0; t + 5 < n_indices; t += 6)
		{
			gfloat centre[3];
			guint  k;

			for (k = 0; k < 3; k++)
				centre[k] = 0.5f * (car->rest[3 * idx[t] + k] + car->rest[3 * idx[t + 2] + k]);
			if (panel_gone (car, centre))
				continue;
			for (k = 0; k < 6; k++)
				m.indices[kept++] = (unsigned short) idx[t + k];
		}
		m.triangleCount = (int) (kept / 3);
		memcpy (m.vertices, pos, 3 * sizeof (float) * n_vertices);
		memcpy (m.normals, nrm, 3 * sizeof (float) * n_vertices);
		memset (m.colors, 255, 4 * n_vertices);
		UploadMesh (&m, true);
		car->mesh = m;
		car->mesh_ready = TRUE;
		car->mesh_mask = mask;
	}

	memcpy (car->mesh.vertices, pos, 3 * sizeof (float) * n_vertices);
	memcpy (car->mesh.normals, nrm, 3 * sizeof (float) * n_vertices);
	for (v = 0; v < n_vertices; v++)
	{
		gfloat dx = pos[3 * v] - car->rest[3 * v];
		gfloat dy = pos[3 * v + 1] - car->rest[3 * v + 1];
		gfloat dz = pos[3 * v + 2] - car->rest[3 * v + 2];
		/* scuffed where it is pushed in: down to 45 % of the paint at 25 cm */
		gfloat shade = 1.0f - 0.55f * MIN (1.0f, sqrtf (dx * dx + dy * dy + dz * dz) / 0.25f);
		guint  k;

		for (k = 0; k < 3; k++)
			car->mesh.colors[4 * v + k] = (unsigned char) ((gfloat) car->paint[k] * shade);
		car->mesh.colors[4 * v + 3] = 255;
	}
	UpdateMeshBuffer (car->mesh, 0, car->mesh.vertices, (int) (3 * sizeof (float) * n_vertices), 0);
	UpdateMeshBuffer (car->mesh, 2, car->mesh.normals, (int) (3 * sizeof (float) * n_vertices), 0);
	UpdateMeshBuffer (car->mesh, 3, car->mesh.colors, (int) (4 * n_vertices), 0);
}

static void
car_draw (Car *car)
{
	gfloat       body[16];
	gfloat       m[16];
	gfloat       half[3];
	guint        n_parts = lrg_vehicle_damage_get_n_parts (car->damage);
	guint        i;

	lrg_vehicle_damage_get_transform (car->damage, body);

	/* the dented shell */
	car_mesh_update (car);
	scene_material.maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
	DrawMesh (car->mesh, scene_material, to_matrix (body));

	/* what shows through a hole: a dark block well inside the shell (a
	 * dent goes 25 cm deep at most) */
	scaled (body, 1.3f, 0.55f, 3.3f, NULL, m);
	draw_solid (cube_mesh, m, (Color) { 34, 34, 38, 255 });

	for (i = 0; i < n_parts; i++)
	{
		gboolean wheel = (lrg_vehicle_damage_get_part_flags (car->damage, i) & LRG_VEHICLE_PART_WHEEL) != 0;
		gboolean loose = lrg_vehicle_damage_is_part_detached (car->damage, i);

		if (!wheel && !loose)
			continue;
		/* on the vehicle, or where the loose part's body lies */
		lrg_vehicle_damage_get_part_transform (car->damage, i, m, half);
		if (wheel)
		{
			gfloat w[16];
			guint  k;

			/* The cylinder mesh has radius 1 and stands along Y from 0 to
			 * 1. Its axis goes along the part's X (the axle), from one
			 * side of the box to the other; its X becomes the part's -Y
			 * so that the three columns stay right-handed (a mirrored
			 * matrix would turn the faces inside out). */
			memset (w, 0, sizeof (w));
			/* a little wider than its box: the tyre's outer face would
			 * otherwise lie exactly in the shell's side and flicker */
			for (k = 0; k < 3; k++)
			{
				w[k] = -m[4 + k] * half[1];
				w[4 + k] = m[k] * 2.0f * (half[0] + 0.04f);
				w[8 + k] = m[8 + k] * half[2];
				w[12 + k] = m[12 + k] - m[k] * (half[0] + 0.04f);
			}
			w[15] = 1.0f;
			draw_solid (wheel_mesh, w, (Color) { 28, 28, 30, 255 });
		}
		else
		{
			gfloat p[16];

			scaled (m, 2.0f * half[0], 2.0f * half[1], 2.0f * half[2], NULL, p);
			draw_solid (cube_mesh, p, (Color) { (unsigned char) (car->paint[0] * 3 / 4),
			                                    (unsigned char) (car->paint[1] * 3 / 4),
			                                    (unsigned char) (car->paint[2] * 3 / 4), 255 });
		}
	}
}

/* health_color:
 * Green at full health through yellow to red at none. */
static Color
health_color (gdouble fraction)
{
	Color c;

	fraction = CLAMP (fraction, 0.0, 1.0);
	c.r = (unsigned char) (fraction > 0.5 ? 60.0 + (1.0 - fraction) * 2.0 * 180.0 : 240.0);
	c.g = (unsigned char) (fraction > 0.5 ? 200.0 : 50.0 + fraction * 2.0 * 150.0);
	c.b = 56;
	c.a = 255;
	return c;
}

/* draw_diagram:
 * A car from above (front up), every part's box coloured by its health;
 * a part that came off is a hollow outline with a cross. */
static void
draw_diagram (Car   *car,
              gint   x,
              gint   y,
              gfloat scale)
{
	LrgVehicleHandling h;
	guint              n = lrg_vehicle_damage_get_n_parts (car->damage);
	guint              i;
	gint               line;

	DrawRectangle (x - 160, y - 190, 320, 480, (Color) { 0, 0, 0, 150 });
	DrawText (car->label, x - 146, y - 182, 22, (Color) { car->paint[0], car->paint[1], car->paint[2], 255 });
	DrawText ("front", x - 22, y - 152, 16, LIGHTGRAY);
	for (i = 0; i < n; i++)
	{
		gdouble      lo[3];
		gdouble      hi[3];
		gdouble      fraction = lrg_vehicle_damage_get_part_fraction (car->damage, i);
		const gchar *name = lrg_vehicle_damage_get_part_name (car->damage, i);
		Rectangle    r;

		lrg_vehicle_damage_get_part_box (car->damage, i, lo, hi);
		/* as seen from above in a right-handed world: forward (+Z) is up
		 * the screen and +X is to the left */
		r.x = (float) x - (float) hi[0] * scale;
		r.y = (float) y - (float) hi[2] * scale;
		r.width = (float) (hi[0] - lo[0]) * scale;
		r.height = (float) (hi[2] - lo[2]) * scale;
		/* thin panels (doors, bumpers) get a width one can see */
		if (r.width < 9.0f)
		{
			r.x -= (9.0f - r.width) * 0.5f;
			r.width = 9.0f;
		}
		if (r.height < 9.0f)
		{
			r.y -= (9.0f - r.height) * 0.5f;
			r.height = 9.0f;
		}
		if (lrg_vehicle_damage_is_part_detached (car->damage, i))
		{
			DrawRectangleLinesEx (r, 2.0f, (Color) { 235, 70, 60, 255 });
			DrawLine ((int) r.x, (int) r.y, (int) (r.x + r.width), (int) (r.y + r.height), (Color) { 235, 70, 60, 255 });
			DrawLine ((int) (r.x + r.width), (int) r.y, (int) r.x, (int) (r.y + r.height), (Color) { 235, 70, 60, 255 });
		}
		else
		{
			DrawRectangleRec (r, health_color (fraction));
			DrawRectangleLinesEx (r, 1.0f, (Color) { 16, 16, 16, 255 });
		}
		/* the two parts inside the body are named */
		if (g_strcmp0 (name, "engine") == 0)
			DrawText ("engine", (int) r.x + 4, (int) (r.y + r.height * 0.5f) - 7, 14, BLACK);
		else if (g_strcmp0 (name, "fuel_tank") == 0)
			DrawText ("fuel", (int) r.x + 6, (int) (r.y + r.height * 0.5f) - 7, 14, BLACK);
	}

	lrg_vehicle_damage_get_handling (car->damage, &h);
	line = y + 150;
	DrawText (TextFormat ("integrity %3d %%  speed %4.1f m/s",
	                      (gint) (100.0 * lrg_vehicle_damage_get_total_integrity (car->damage) + 0.5),
	                      (gdouble) lrg_vehicle_get_speed (car->vehicle)), x - 146, line, 18, RAYWHITE);
	DrawText (TextFormat ("engine %3d %%  top speed %3d %%", (gint) (100.0 * h.engine_power + 0.5),
	                      (gint) (100.0 * h.top_speed / (1.0 + h.drag) + 0.5)), x - 146, line + 24, 18, RAYWHITE);
	DrawText (TextFormat ("brakes %3d %%  steering %3d %%", (gint) (100.0 * h.brake + 0.5),
	                      (gint) (100.0 * h.steering_range + 0.5)), x - 146, line + 48, 18, RAYWHITE);
	if (h.steering_pull < -0.005 || h.steering_pull > 0.005)
		DrawText (TextFormat ("steering pull %+.2f", h.steering_pull), x - 146, line + 72, 18,
		          (Color) { 255, 200, 80, 255 });
	else
		DrawText ("no steering pull", x - 146, line + 72, 18, RAYWHITE);
	if (lrg_vehicle_damage_is_disabled (car->damage))
		DrawText ("ENGINE DEAD", x - 146, line + 96, 20, (Color) { 240, 60, 50, 255 });
}

/* ==========================================================================
 * main
 * ========================================================================== */

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = NULL;
	g_autoptr(GError)         error = NULL;
	g_autoptr(GrlWindow)      window = NULL;
	g_autoptr(LrgCamera3D)    camera = NULL;
	g_autoptr(LrgLightSet)    lights = NULL;
	g_autoptr(LrgSkyDome)     sky = NULL;
	g_autofree gchar         *opt_screenshot = NULL;
	gint                      opt_frames = 120;
	gint                      opt_width = 1920;
	gint                      opt_height = 1080;
	gboolean                  opt_script = FALSE;
	gboolean                  opt_self_test = FALSE;
	gboolean                  opt_license = FALSE;
	Arena                     arena;
	RenderTexture2D           target = { 0 };
	gboolean                  offscreen = FALSE;
	gint                      view_w;
	gint                      view_h;
	gfloat                    focus[3] = { 0.0f, 0.8f, -5.0f };
	gfloat                    yaw = -2.05f;
	gfloat                    pitch = 0.5f;
	gfloat                    distance = 14.0f;
	guint                     i;
	GOptionEntry entries[] = {
		{ "screenshot", 's', 0, G_OPTION_ARG_FILENAME, &opt_screenshot,
		  "Play the script in fixed steps, save a PNG after --frames frames and exit", "PATH" },
		{ "frames", 'f', 0, G_OPTION_ARG_INT, &opt_frames, "Frames before --screenshot (default 120)", "N" },
		{ "script", 0, 0, G_OPTION_ARG_NONE, &opt_script, "Play the scripted sequence instead of driving", NULL },
		{ "width", 0, 0, G_OPTION_ARG_INT, &opt_width, "Window width (default 1920)", "W" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &opt_height, "Window height (default 1080)", "H" },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &opt_self_test, "Run the script headless and check it", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license and exit", NULL },
		{ NULL }
	};

	context = g_option_context_new ("- dents, parts that come off and damage that changes handling");
	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Examples:\n"
		"  vehicle-damage                 drive the red car: W/S/A/D, M mine, R repair\n"
		"  vehicle-damage --script        watch the scripted sequence\n"
		"  vehicle-damage --frames 40 --screenshot before.png\n"
		"  vehicle-damage --frames 112 --screenshot dented.png\n"
		"  vehicle-damage --frames 800 --screenshot wrecked.png\n"
		"  vehicle-damage --frames 1160 --screenshot limp.png\n"
		"  vehicle-damage --self-test\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("%s\n", error->message);
		return 1;
	}
	if (opt_license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (opt_self_test)
		return self_test ();
	if (opt_screenshot != NULL)
		opt_script = TRUE;

	arena_init (&arena);

	SetConfigFlags (FLAG_MSAA_4X_HINT);
	window = grl_window_new (opt_width, opt_height, "libregnum - vehicle damage");
	grl_window_set_target_fps (window, 60);
	camera = lrg_camera3d_new ();
	lrg_camera3d_set_fovy (camera, 50.0f);
	lights = lrg_light_set_new ();
	sky = lrg_sky_dome_new ();
	lrg_sky_dome_set_time_of_day (sky, 10.0f);
	{
		GrlVector3 sun;
		GrlColor   sun_color;
		GrlColor   ambient = { 110, 114, 128, 255 };
		GrlVector3 dir;

		lrg_sky_dome_get_sun_direction (sky, &sun);
		lrg_sky_dome_get_sun_color (sky, &sun_color);
		dir.x = -sun.x;
		dir.y = -sun.y;
		dir.z = -sun.z;
		lrg_light_set_set_ambient (lights, &ambient);
		lrg_light_set_set_directional (lights, &dir, &sun_color);
	}
	/* one material for everything, lit by the light set's shader when the
	 * driver compiled it */
	scene_material = LoadMaterialDefault ();
	if (lrg_light_set_get_shader (lights) != NULL)
		scene_material.shader = *(Shader *) grl_shader_get_handle (lrg_light_set_get_shader (lights));
	cube_mesh = GenMeshCube (1.0f, 1.0f, 1.0f);
	wheel_mesh = GenMeshCylinder (1.0f, 1.0f, 20);
	ground_mesh = GenMeshPlane (160.0f, 160.0f, 1, 1);
	/* A window's size is a request: a tiling or headless compositor may
	 * hand out less. A screenshot is drawn into a texture of exactly the
	 * size asked for, whatever the window got. */
	if (opt_screenshot != NULL)
	{
		target = LoadRenderTexture (opt_width, opt_height);
		offscreen = target.id != 0;
	}

	while (!grl_window_should_close (window))
	{
		Car        *player = &arena.cars[PLAYER];
		gfloat      eye[3];
		gfloat      px;
		gfloat      py;
		gfloat      pz;
		gfloat      identity[16];
		GrlVector3  cam;
		GrlColor    horizon;

		/* --- one fixed step: the script or the keys --- */
		if (opt_script)
		{
			/* the script's camera: behind the red car, off to one side
			 * for the rams, closer for the mine, higher and further for
			 * the drive away */
			gfloat want_yaw = -2.05f;
			gfloat want_pitch = 0.5f;
			gfloat want_distance = 14.0f;

			script_step (&arena);
			if (arena.phase == PHASE_MINE)
			{
				want_yaw = -2.5f;
				want_pitch = 0.42f;
				want_distance = 10.0f;
			}
			else if (arena.phase > PHASE_MINE)
			{
				want_yaw = -2.5f;
				want_pitch = 0.85f;
				want_distance = 26.0f;
			}
			yaw += (want_yaw - yaw) * 0.05f;
			pitch += (want_pitch - pitch) * 0.05f;
			distance += (want_distance - distance) * 0.05f;
		}
		else
		{
			gfloat throttle = (IsKeyDown (KEY_W) || IsKeyDown (KEY_UP)) ? 1.0f : 0.0f;
			gfloat brake = (IsKeyDown (KEY_S) || IsKeyDown (KEY_DOWN)) ? 1.0f : 0.0f;
			gfloat steering = 0.0f;

			/* to the left of the screen is towards +X: positive steering */
			if (IsKeyDown (KEY_A) || IsKeyDown (KEY_LEFT))
				steering += 1.0f;
			if (IsKeyDown (KEY_D) || IsKeyDown (KEY_RIGHT))
				steering -= 1.0f;
			if (IsKeyPressed (KEY_M))
				mine (&arena, player);
			if (IsKeyPressed (KEY_R))
				for (i = 0; i < N_CARS; i++)
					lrg_vehicle_damage_repair_all (arena.cars[i].damage);
			if (IsMouseButtonDown (MOUSE_BUTTON_RIGHT))
			{
				Vector2 md = GetMouseDelta ();

				yaw += md.x * 0.005f;
				pitch = CLAMP (pitch + md.y * 0.005f, 0.08f, 1.45f);
			}
			distance = CLAMP (distance * (1.0f - 0.1f * GetMouseWheelMove ()), 5.0f, 60.0f);
			arena.caption = "W/S throttle and brake (S at a standstill: reverse)   A/D steer   M mine   R repair   right drag: orbit";
			arena_step (&arena, throttle, brake, steering, brake > 0.0f);
		}

		/* --- the camera looks at the middle of the action: between the
		 * cars while they are close, at the player once it drives off --- */
		lrg_vehicle_get_position (player->vehicle, &px, &py, &pz);
		{
			gfloat away = sqrtf (px * px + pz * pz);
			gfloat mix = CLAMP ((away - 9.0f) / 8.0f, 0.5f, 1.0f);
			gfloat want[3];
			guint  k;

			want[0] = px * mix;
			want[1] = 0.8f;
			want[2] = pz * mix;
			for (k = 0; k < 3; k++)
				focus[k] += (want[k] - focus[k]) * 0.08f;
		}
		eye[0] = focus[0] + distance * cosf (pitch) * sinf (yaw);
		eye[1] = focus[1] + distance * sinf (pitch);
		eye[2] = focus[2] + distance * cosf (pitch) * cosf (yaw);
		lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
		lrg_camera3d_set_target_xyz (camera, focus[0], focus[1], focus[2]);
		lrg_sky_dome_get_horizon_color (sky, &horizon);

		/* --- draw --- */
		grl_window_begin_drawing (window);
		view_w = offscreen ? opt_width : GetScreenWidth ();
		view_h = offscreen ? opt_height : GetScreenHeight ();
		if (offscreen)
			BeginTextureMode (target);
		lrg_light_set_apply (lights, eye[0], eye[1], eye[2]);
		ClearBackground ((Color) { horizon.r, horizon.g, horizon.b, 255 });
		lrg_camera_begin (LRG_CAMERA (camera));
		cam.x = eye[0];
		cam.y = eye[1];
		cam.z = eye[2];
		lrg_sky_dome_draw (sky, &cam);

		/* the arena: asphalt, a painted grid, the barrier */
		lrg_math3d_identity (identity);
		draw_solid (ground_mesh, identity, (Color) { 92, 94, 98, 255 });
		{
			gfloat at[16];
			gfloat wall[16];
			gint   g;

			lrg_math3d_identity (at);
			at[13] = 0.6f;
			at[14] = WALL_Z + 0.4f;
			scaled (at, 90.0f, 1.2f, 0.8f, NULL, wall);
			draw_solid (cube_mesh, wall, (Color) { 176, 172, 164, 255 });
			for (g = -45; g <= 45; g += 5)
			{
				DrawLine3D ((Vector3) { (float) g, 0.01f, -45.0f }, (Vector3) { (float) g, 0.01f, WALL_Z },
				            (Color) { 120, 122, 126, 255 });
				DrawLine3D ((Vector3) { -45.0f, 0.01f, (float) g }, (Vector3) { 45.0f, 0.01f, (float) g },
				            (Color) { 120, 122, 126, 255 });
			}
		}
		/* the player's track: two dark lines a wheel's width apart would
		 * need the heading; one wide stripe of short strokes does */
		for (i = 2; i + 1 < arena.trail->len; i += 2)
		{
			gfloat x0 = g_array_index (arena.trail, gfloat, i - 2);
			gfloat z0 = g_array_index (arena.trail, gfloat, i - 1);
			gfloat x1 = g_array_index (arena.trail, gfloat, i);
			gfloat z1 = g_array_index (arena.trail, gfloat, i + 1);
			gfloat dx = x1 - x0;
			gfloat dz = z1 - z0;
			gfloat len = sqrtf (dx * dx + dz * dz);
			gfloat nx;
			gfloat nz;

			if (len < 1e-3f || len > 2.0f)
				continue;
			/* the two wheel tracks, 0.8 m to each side */
			nx = dz / len * 0.8f;
			nz = -dx / len * 0.8f;
			DrawLine3D ((Vector3) { x0 + nx, 0.02f, z0 + nz }, (Vector3) { x1 + nx, 0.02f, z1 + nz },
			            (Color) { 30, 30, 32, 255 });
			DrawLine3D ((Vector3) { x0 - nx, 0.02f, z0 - nz }, (Vector3) { x1 - nx, 0.02f, z1 - nz },
			            (Color) { 30, 30, 32, 255 });
		}
		/* straight ahead from where the wheel was let go, dashed */
		if (arena.has_straight)
			for (i = 0; i < 30; i++)
			{
				gfloat from = 2.0f * (gfloat) i;

				DrawLine3D ((Vector3) { arena.straight[0] + arena.straight[2] * from, 0.03f,
				                        arena.straight[1] + arena.straight[3] * from },
				            (Vector3) { arena.straight[0] + arena.straight[2] * (from + 1.2f), 0.03f,
				                        arena.straight[1] + arena.straight[3] * (from + 1.2f) },
				            (Color) { 255, 214, 64, 255 });
			}
		rlDrawRenderBatchActive ();

		for (i = 0; i < N_CARS; i++)
			car_draw (&arena.cars[i]);
		lrg_camera_end (LRG_CAMERA (camera));

		/* --- the HUD: what is shown, and each car from above --- */
		DrawRectangle (12, 12, 1180, 72, (Color) { 0, 0, 0, 150 });
		DrawText ("Vehicle damage: a shell that dents, parts with health that come off, handling from what is left",
		          24, 20, 22, RAYWHITE);
		DrawText (arena.caption, 24, 52, 20, (Color) { 255, 220, 130, 255 });
		/* the two cars from above, one under the other at the right edge */
		draw_diagram (&arena.cars[PLAYER], view_w - 176, 290, 62.0f);
		draw_diagram (&arena.cars[TARGET], view_w - 176, 786, 62.0f);
		DrawRectangle (12, view_h - 50, 900, 38, (Color) { 0, 0, 0, 150 });
		DrawText (TextFormat ("green: healthy   red: failing   crossed outline: came off   loose parts: %u   crashes: %u",
		                      lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (arena.world)),
		                      arena.crashes), 24, view_h - 42, 20, RAYWHITE);
		if (offscreen)
			EndTextureMode ();

		if (opt_screenshot != NULL && (gint) arena.frame >= opt_frames)
		{
			Image image;

			if (offscreen)
			{
				/* a render texture is stored bottom up, and the HUD's
				 * translucent panels left their alpha in it */
				image = LoadImageFromTexture (target.texture);
				ImageFlipVertical (&image);
				ImageFormat (&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
			}
			else
			{
				rlDrawRenderBatchActive ();
				image = LoadImageFromScreen ();
			}
			if (!ExportImage (image, opt_screenshot))
				g_printerr ("vehicle-damage: could not write %s\n", opt_screenshot);
			UnloadImage (image);
			grl_window_end_drawing (window);
			break;
		}
		grl_window_end_drawing (window);
	}

	/* GPU data goes before the window does */
	for (i = 0; i < N_CARS; i++)
		if (arena.cars[i].mesh_ready)
			UnloadMesh (arena.cars[i].mesh);
	UnloadMesh (cube_mesh);
	UnloadMesh (wheel_mesh);
	UnloadMesh (ground_mesh);
	if (offscreen)
		UnloadRenderTexture (target);
	RL_FREE (scene_material.maps);
	arena_clear (&arena);
	return 0;
}
