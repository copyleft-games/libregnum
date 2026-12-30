/* lrg-track-drive.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Two tracks below a body.
 *
 * A track lies on the ground and the machine rolls over it.  So a piece of it holds on to
 * where it was laid down, and the further back it is, the longer it has been pulled at: what
 * it has given (j) grows from the front to the rear, and the hold by the law of Janosi and
 * Hanamoto with it (Wong, Theory of Ground Vehicles, ch. 2).  The same law with a short way
 * serves on hard ground, where it also holds a machine that stands.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../ground/lrg-ground-private.h"
#include "../physics/lrg-dynamics-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-footing-private.h"
#include "lrg-track-drive.h"

#define STATE_VERSION 1u
#define SIDES  2u
#define PLACES (LRG_TRACK_MOST_ROLLERS + 2)
#define INNER  (1.0 / 960.0)    /* s: the longest step that stiff tracks bear */
#define CREEPS 0.008            /* m until hard ground holds 63 % of what it can; a guess */
#define LAGS   0.012            /* s: so much of the speed counts as way, which damps */
#define DAMPS  0.35             /* of critical, up and down; a guess */
#define EAGER  0.12             /* s until a track has the speed that the lever says; a guess */
#define BELT   0.06             /* of the machine's mass is in each track */
#define LEARNS 0.2              /* part of what others do to the body that is believed each step: more
                                 * would swing with a load that is heavier than the machine */
#define SUDDEN 40.0             /* m/s2 and rad/s2: more than that is a blow and not a load */
#define SOFT   0.05             /* m/s from which pressing the ground holds it back whole */

/* What lies below a roller */
typedef struct
{
	gboolean   near;
	gdouble    point[3];
	gdouble    normal[3];
	LrgGround *soil;
	guint      which;
	gdouble    friction;
	gdouble    cohesion;            /* N */
	gdouble    shear;               /* m */
	gdouble    sunk;
	gdouble    load;                /* N, the mean of the step */
	gdouble    j[2];                /* m that it has given, ahead and to the right */
} Place;

typedef struct
{
	gdouble belt;
	gdouble way;
	gdouble drag;                   /* N, smooth */
	gdouble pull;
	gdouble goes;
	gdouble watts;
	Place   places[PLACES];         /* from the rear to the front */
} Track;

typedef struct
{
	gdouble place[3];
	gdouble turn[4];
	gdouble speed[3];
	gdouble spin[3];
	gdouble axes[3][3];             /* ahead, up, right */
	gdouble centre[3];
	gdouble light;
	gdouble slack[9];
	gdouble gravity[3];
	gdouble force[3];
	gdouble torque[3];
} Body;

struct _LrgTrackDrive
{
	GObject parent_instance;

	LrgTrackSpec       spec;
	guint              n;           /* places on a side */
	gdouble            along[PLACES];
	gdouble            up[PLACES];
	gdouble            levers[SIDES];
	Track              tracks[SIDES];
	gdouble            others[6];   /* m/s2, rad/s2: what joints and the like did to the body */
	gdouble            awaits[6];   /* m/s, rad/s that it would have now without them */
	gboolean           knows;

	LrgDynamicsWorld  *world;
	guint              body;
	gulong             before;
	LrgTrackGroundFunc ground;
	gpointer           ground_data;
	GDestroyNotify     ground_destroy;
};

static void lrg_track_drive_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgTrackDrive, lrg_track_drive, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_track_drive_stateful_init))

/* ==== vectors ==== */

static gdouble
dot (const gdouble *a,
     const gdouble *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void
cross (const gdouble *a,
       const gdouble *b,
       gdouble       *out)
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

static void
add (gdouble       *to,
     const gdouble *what,
     gdouble        times)
{
	to[0] += times * what[0];
	to[1] += times * what[1];
	to[2] += times * what[2];
}

/* ==== the spec ==== */

void
lrg_track_spec_init (LrgTrackSpec *spec,
                     gdouble       mass)
{
	const gdouble size = lrg_det_pow (CLAMP (mass, 100.0, 5e5) / 20000.0, 1.0 / 3.0);

	g_return_if_fail (spec != NULL);
	/* as bulldozers of 20 t are: about 3.2 m on the ground, 0.56 m wide, 2 m between them,
	 * 10 km/h, 60 kPa below them, and a pull of 0.8 of their weight; others by their size */
	memset (spec, 0, sizeof *spec);
	spec->length = 3.2 * size;
	spec->width = 0.56 * size;
	spec->gauge = 2.0 * size;
	spec->rollers = 7;
	spec->rise = 0.35 * size;
	spec->sag = 0.012;
	spec->grouser = 0.065 * size;
	spec->grip = 0.6;
	spec->rolling = 0.05;
	spec->pull = 0.8 * mass * 9.80665;
	spec->speed = 2.9;
	spec->power = 7.0 * mass;
}

gboolean
lrg_track_spec_check (const LrgTrackSpec  *spec,
                      GError             **error)
{
	guint i;

	g_return_val_if_fail (spec != NULL, FALSE);
	{
		const struct { const gchar *name; gdouble value; gdouble low; gdouble high; } all[] = {
			{ "length", spec->length, 0.1, 50.0 },
			{ "width", spec->width, 0.02, 10.0 },
			{ "gauge", spec->gauge, 0.05, 50.0 },
			{ "along", spec->along, -50.0, 50.0 },
			{ "rollers", spec->rollers, 2.0, LRG_TRACK_MOST_ROLLERS },
			{ "rise", spec->rise, 0.0, 5.0 },
			{ "sag", spec->sag, 0.001, 0.5 },
			{ "grouser", spec->grouser, 0.0, 0.5 },
			{ "grip", spec->grip, 0.0, 5.0 },
			{ "rolling", spec->rolling, 0.0, 1.0 },
			{ "pull", spec->pull, 0.0, 1e8 },
			{ "speed", spec->speed, 0.01, 60.0 },
			{ "power", spec->power, 0.0, 1e8 },
		};

		for (i = 0; i < G_N_ELEMENTS (all); i++)
			if (!(all[i].value >= all[i].low && all[i].value <= all[i].high))
			{
				g_set_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_VALUE, "%s of tracks is %g: it goes from %g to %g",
				             all[i].name, all[i].value, all[i].low, all[i].high);
				return FALSE;
			}
	}
	return TRUE;
}

/* ==== a step ==== */

static void
find_axes (Body *body)
{
	const gdouble x = body->turn[0], y = body->turn[1], z = body->turn[2], w = body->turn[3];

	body->axes[0][0] = 1.0 - 2.0 * (y * y + z * z);
	body->axes[0][1] = 2.0 * (x * y + w * z);
	body->axes[0][2] = 2.0 * (x * z - w * y);
	body->axes[1][0] = 2.0 * (x * y - w * z);
	body->axes[1][1] = 1.0 - 2.0 * (x * x + z * z);
	body->axes[1][2] = 2.0 * (y * z + w * x);
	body->axes[2][0] = 2.0 * (x * z + w * y);
	body->axes[2][1] = 2.0 * (y * z - w * x);
	body->axes[2][2] = 1.0 - 2.0 * (x * x + y * y);
}

static gboolean
read_body (LrgTrackDrive *self,
           Body          *body)
{
	LrgSolverBody is;
	gfloat        gravity[3];
	guint         k;

	if (self->world == NULL || !lrg_dynamics_world_get_solver_body (self->world, self->body, &is, NULL) || !(is.inv_mass > 0.0f))
		return FALSE;
	lrg_dyn_world_get_gravity (self->world, gravity);
	for (k = 0; k < 3u; k++)
	{
		body->place[k] = is.position[k];
		body->speed[k] = is.linear_velocity[k];
		body->spin[k] = is.angular_velocity[k];
		body->centre[k] = is.com_local[k];
		body->gravity[k] = gravity[k];
	}
	for (k = 0; k < 4u; k++)
		body->turn[k] = is.orientation[k];
	for (k = 0; k < 9u; k++)
		body->slack[k] = is.inv_inertia[k];
	body->light = is.inv_mass;
	find_axes (body);
	return TRUE;
}

/* From the balance point to a place below a track */
static void
find_arm (const LrgTrackDrive *self,
          const Body          *body,
          guint                side,
          guint                i,
          gdouble             *arm)
{
	memset (arm, 0, 3u * sizeof *arm);
	add (arm, body->axes[0], self->along[i] - body->centre[0]);
	add (arm, body->axes[1], self->up[i] - body->centre[1]);
	add (arm, body->axes[2], (side == 0 ? -0.5 : 0.5) * self->spec.gauge - body->centre[2]);
}

/* N by m that it goes into the ground */
static gdouble
get_stiffness (const LrgTrackDrive *self,
               const Body          *body)
{
	return 9.80665 / (body->light * self->spec.sag * SIDES * self->spec.rollers);
}

static gdouble
get_area (const LrgTrackDrive *self)
{
	return self->spec.length / self->spec.rollers * self->spec.width;
}

static LrgGroundPrint
get_print (const LrgTrackDrive *self,
           const Body          *body,
           const Place         *place,
           gdouble              half)
{
	const gdouble  size = MAX (sqrt (body->axes[0][0] * body->axes[0][0] + body->axes[0][2] * body->axes[0][2]), 1e-6);
	LrgGroundPrint print = { place->point[0], place->point[2], body->axes[0][0] / size, body->axes[0][2] / size, { half, 0.5 * self->spec.width } };

	return print;
}

/* What lies below each roller, once in a step of the world */
static void
feel (LrgTrackDrive *self,
      const Body    *body,
      gdouble        seconds)
{
	const gdouble stiffness = get_stiffness (self, body);
	gfloat        down[3];
	guint         side, i, k;

	for (k = 0; k < 3u; k++)
		down[k] = (gfloat) -body->axes[1][k];
	for (side = 0; side < SIDES; side++)
		for (i = 0; i < self->n; i++)
		{
			Place         *place = &self->tracks[side].places[i];
			const gboolean was = place->near;
			const gdouble  above = 0.6 + self->spec.rise;
			gdouble        arm[3], at[3];
			gfloat         from[3];
			LrgMotorGround what = { 1.0, 0.0, 0.0, 0.0, NULL, 0.0 };
			LrgRayHit      hit;

			find_arm (self, body, side, i, arm);
			memcpy (at, body->place, sizeof at);
			add (at, arm, 1.0);
			for (k = 0; k < 3u; k++)
				from[k] = (gfloat) (at[k] + above * body->axes[1][k]);
			place->near = lrg_dynamics_world_raycast (self->world, from, down, (gfloat) (above + 0.3 + seconds * sqrt (dot (body->speed, body->speed))), 0xffffffffu, self->body, &hit);
			place->soil = NULL;
			place->which = G_MAXUINT;
			place->sunk = 0.0;
			place->cohesion = 0.0;
			place->shear = CREEPS;
			if (place->near)
			{
				for (k = 0; k < 3u; k++)
				{
					place->point[k] = hit.point[k];
					place->normal[k] = hit.normal[k];
				}
				/* the side of a wall is no ground */
				place->near = dot (place->normal, body->axes[1]) > 0.3;
			}
			if (!place->near)
			{
				place->load = place->j[0] = place->j[1] = 0.0;
				continue;
			}
			if (!was)
				place->load = 0.0;
			if (self->ground != NULL)
				self->ground (self, &hit, &what, self->ground_data);
			place->friction = CLAMP (isfinite (what.friction) ? what.friction : 1.0, 0.0, 10.0) * self->spec.grip;
			if (!LRG_IS_GROUND (what.soil))
				continue;
			{
				/* where the ground bears as much as the track presses */
				const LrgGroundPrint foot = get_print (self, body, place, 0.5 * self->spec.length);
				const gdouble        top = _lrg_ground_get_pressed (what.soil, place->point[0], place->point[2], &foot, 0.0);
				const gdouble        in = (top - at[1]) * place->normal[1];
				gdouble              low = 0.0, high = MAX (in, 0.0);
				LrgGroundSoil        soil;

				place->soil = what.soil;
				place->point[1] = top;
				for (k = 0; k < 12u && high - low > 1e-5; k++)
				{
					const gdouble middle = 0.5 * (low + high);
					const gdouble load = stiffness * (in - middle);

					if (top - _lrg_ground_get_pressed (what.soil, place->point[0], place->point[2], &foot, load / get_area (self)) > middle)
						low = middle;
					else
						high = middle;
				}
				place->sunk = high;
				place->point[1] -= high;
				if (_lrg_ground_get_tread (what.soil, place->point[0], place->point[2], &foot, stiffness * MAX (in - high, 0.0) / get_area (self), high,
				                           self->spec.grouser, &place->which, &soil))
				{
					place->friction = lrg_det_tan (soil.angle);
					place->cohesion = soil.cohesion * get_area (self);
					place->shear = soil.shear;
				}
			}
		}
}

/* One fine step: the ground pushes, the motors pull, and the body goes on by it. */
static void
step_inner (LrgTrackDrive *self,
            Body          *body,
            gdouble        seconds)
{
	const gdouble stiffness = get_stiffness (self, body);
	const gdouble damping = 2.0 * DAMPS * sqrt (stiffness / (body->light * SIDES * self->spec.rollers));
	const gdouble spacing = self->spec.length / self->spec.rollers;
	const gdouble heavy = BELT / body->light;
	guint         side, i, m;

	memset (body->force, 0, sizeof body->force);
	memset (body->torque, 0, sizeof body->torque);
	for (side = 0; side < SIDES; side++)
	{
		Track        *track = &self->tracks[side];
		const gdouble goal = self->levers[side] * self->spec.speed;
		gdouble       holds = 0.0, load = 0.0, goes = 0.0, most, drive, loss;
		guint         down = 0;

		for (i = 0; i < self->n; i++)
		{
			/* the front is laid down first */
			const guint   at = track->belt >= 0.0 ? self->n - 1u - i : i;
			Place        *place = &track->places[at];
			const Place  *ahead_of = i == 0 ? NULL : &track->places[track->belt >= 0.0 ? at + 1u : at - 1u];
			gdouble       arm[3], point[3], speed[3], ahead[3], aside[3], force[3] = { 0.0, 0.0, 0.0 }, torque[3];
			gdouble       in, normal, flows, slips[2], size, hold, e[2];

			if (!place->near)
				continue;
			find_arm (self, body, side, at, arm);
			cross (body->spin, arm, speed);
			add (speed, body->speed, 1.0);
			for (m = 0; m < 3u; m++)
				point[m] = place->point[m] - body->place[m] - arm[m];
			in = dot (point, place->normal);
			normal = in > 0.0 ? MAX (stiffness * in - damping * dot (speed, place->normal), 0.0) : 0.0;
			place->load += normal * seconds;      /* the mean is made in the end */
			if (normal <= 0.0)
			{
				place->j[0] = place->j[1] = 0.0;
				continue;
			}
			load += normal;
			cross (body->axes[2], place->normal, ahead);
			size = -sqrt (dot (ahead, ahead));
			for (m = 0; m < 3u; m++)
				ahead[m] /= size;
			cross (ahead, place->normal, aside);
			slips[0] = dot (speed, ahead);
			goes += slips[0];
			down++;
			slips[0] -= track->belt;
			slips[1] = dot (speed, aside);
			/* what the next one had given comes here with the track */
			flows = seconds * fabs (track->belt) / spacing;
			hold = place->cohesion + normal * place->friction;
			for (m = 0; m < 2u; m++)
			{
				place->j[m] = (place->j[m] + seconds * slips[m] + flows * (ahead_of != NULL && ahead_of->near ? ahead_of->j[m] : 0.0)) / (1.0 + flows);
				e[m] = place->j[m] + LAGS * slips[m];
			}
			size = sqrt (place->j[0] * place->j[0] + place->j[1] * place->j[1]);
			if (size > 6.0 * place->shear)
			{
				place->j[0] *= 6.0 * place->shear / size;
				place->j[1] *= 6.0 * place->shear / size;
			}
			size = sqrt (e[0] * e[0] + e[1] * e[1]);
			hold *= size > 1e-12 ? (1.0 - lrg_det_exp (-size / place->shear)) / size : 0.0;
			add (force, place->normal, normal);
			add (force, ahead, -hold * e[0]);
			add (force, aside, -hold * e[1]);
			holds -= hold * e[0];
			cross (arm, force, torque);
			add (body->force, force, 1.0);
			add (body->torque, torque, 1.0);
		}
		goes = down > 0 ? goes / down : track->belt;
		/* pressing the ground holds the body back, at its front */
		if (track->drag > 0.0 && down > 0)
		{
			const gdouble back = -track->drag * CLAMP (goes / SOFT, -1.0, 1.0);
			gdouble       arm[3], force[3] = { 0.0, 0.0, 0.0 }, torque[3];

			find_arm (self, body, side, goes >= 0.0 ? self->n - 2u : 1u, arm);
			add (force, body->axes[0], back);
			cross (arm, force, torque);
			add (body->force, force, 1.0);
			add (body->torque, torque, 1.0);
		}
		/* the motor wants a speed and has a force and a power */
		loss = self->spec.rolling * load * CLAMP (track->belt / SOFT, -1.0, 1.0);
		most = 0.5 * self->spec.pull;
		if (goal != 0.0)
			most = MIN (most, 0.5 * self->spec.power / MAX (fabs (track->belt), 0.05));
		drive = CLAMP (heavy * (goal - track->belt) / EAGER + holds + loss, -most, most);
		track->belt += seconds * (drive - holds - loss) / heavy;
		track->way += seconds * track->belt;
		track->pull += holds * seconds;
		track->goes = goes;
		track->watts += drive * track->belt * seconds;
	}
	/* and the body goes on by it, and by what hangs on it */
	for (m = 0; m < 3u; m++)
	{
		body->speed[m] += seconds * (body->force[m] * body->light + body->gravity[m] + self->others[m]);
		body->spin[m] += seconds * (body->slack[3u * m] * body->torque[0] + body->slack[3u * m + 1u] * body->torque[1] + body->slack[3u * m + 2u] * body->torque[2] + self->others[3u + m]);
	}
	add (body->place, body->speed, seconds);
	{
		const gdouble  x = body->turn[0], y = body->turn[1], z = body->turn[2], w = body->turn[3], h = 0.5 * seconds;
		const gdouble *s = body->spin;
		gdouble        size;

		body->turn[0] += h * (s[0] * w + s[1] * z - s[2] * y);
		body->turn[1] += h * (s[1] * w + s[2] * x - s[0] * z);
		body->turn[2] += h * (s[2] * w + s[0] * y - s[1] * x);
		body->turn[3] -= h * (s[0] * x + s[1] * y + s[2] * z);
		size = sqrt (body->turn[0] * body->turn[0] + body->turn[1] * body->turn[1] + body->turn[2] * body->turn[2] + body->turn[3] * body->turn[3]);
		for (m = 0; m < 4u; m++)
			body->turn[m] /= size;
	}
	find_axes (body);
}

/* The ground keeps what it bore. */
static void
press (LrgTrackDrive *self,
       const Body    *body,
       gdouble        seconds)
{
	guint side, i;

	for (side = 0; side < SIDES; side++)
	{
		Track        *track = &self->tracks[side];
		const gdouble way = fabs (track->goes) * seconds;
		gdouble       work = 0.0;
		gboolean      soft = FALSE;

		for (i = 0; i < self->n; i++)
		{
			const Place         *place = &track->places[i];
			const LrgGroundPrint foot = get_print (self, body, place, 0.5 * self->spec.length);
			const LrgGroundPrint strip = get_print (self, body, place, 0.5 * self->spec.length / self->spec.rollers);

			if (place->soil == NULL || !place->near)
				continue;
			soft = TRUE;
			if (place->load > 0.0)
				work += _lrg_ground_press_strip (place->soil, &strip, &foot, place->load / get_area (self));
		}
		if (!soft)
			track->drag = 0.0;
		else if (way > 1e-6)
		{
			/* over the length of a roller: columns are pressed one after the other */
			const gdouble part = MIN (way / (self->spec.length / self->spec.rollers), 1.0);

			track->drag += part * (MIN (work / way, 0.5 * self->spec.pull + 1.0) - track->drag);
		}
	}
}

/* A blade, an arm or a load hangs on the body by joints, which are solved after the tracks.
 * What they do is learned from how the body moves other than the tracks alone would have it:
 * without that a machine that stands creeps, since its tracks hold it where it never is. */
static void
learn (LrgTrackDrive *self,
       const Body    *body,
       gdouble        dt)
{
	guint m;

	for (m = 0; m < 6u; m++)
	{
		const gdouble now = m < 3u ? body->speed[m] : body->spin[m - 3u];
		const gdouble by = self->knows ? (now - self->awaits[m]) / dt : 0.0;

		if (fabs (by) < SUDDEN)
			self->others[m] = CLAMP (self->others[m] + LEARNS * by, -10.0 * SUDDEN, 10.0 * SUDDEN);
	}
}

static void
before_substep (LrgDynamicsWorld *world,
                gfloat            dt,
                LrgTrackDrive    *self)
{
	const guint   n = MAX ((guint) ceil (dt / INNER - 1e-6), 1u);
	const gdouble seconds = (gdouble) dt / n;
	gdouble       force[3] = { 0.0, 0.0, 0.0 }, torque[3] = { 0.0, 0.0, 0.0 };
	gfloat        push[3], turn[3];
	gboolean      sleeps = FALSE;
	Body          body;
	guint         side, i, m;

	if (!(dt > 0.0f) || (lrg_dynamics_world_get_sleeping (world, self->body, &sleeps, NULL) && sleeps) || !read_body (self, &body))
	{
		self->knows = FALSE;
		return;
	}
	learn (self, &body, dt);
	feel (self, &body, dt);
	for (side = 0; side < SIDES; side++)
	{
		self->tracks[side].pull = self->tracks[side].watts = 0.0;
		for (i = 0; i < self->n; i++)
			self->tracks[side].places[i].load = 0.0;
	}
	for (i = 0; i < n; i++)
	{
		step_inner (self, &body, seconds);
		for (m = 0; m < 3u; m++)
		{
			force[m] += body.force[m] / n;
			torque[m] += body.torque[m] / n;
		}
	}
	for (m = 0; m < 3u; m++)
	{
		push[m] = (gfloat) force[m];
		turn[m] = (gfloat) torque[m];
	}
	lrg_dyn_world_add_quiet_force (world, self->body, push, turn);
	for (side = 0; side < SIDES; side++)
	{
		self->tracks[side].pull /= dt;
		self->tracks[side].watts /= dt;
		for (i = 0; i < self->n; i++)
			self->tracks[side].places[i].load /= dt;
	}
	for (m = 0; m < 3u; m++)
	{
		self->awaits[m] = body.speed[m];
		self->awaits[3u + m] = body.spin[m];
	}
	self->knows = TRUE;
	press (self, &body, dt);
	(void) lrg_dynamics_world_set_allow_sleep (world, self->body, self->levers[0] == 0.0 && self->levers[1] == 0.0, NULL);
}

/* ==== the object ==== */

LrgTrackDrive *
lrg_track_drive_new (const LrgTrackSpec  *spec,
                     GError             **error)
{
	LrgTrackDrive *self;
	guint          i;

	g_return_val_if_fail (spec != NULL, NULL);
	if (!lrg_track_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_TRACK_DRIVE, NULL);
	self->spec = *spec;
	self->n = spec->rollers + 2u;
	for (i = 0; i < spec->rollers; i++)
		self->along[i + 1u] = spec->along + ((i + 0.5) / spec->rollers - 0.5) * spec->length;
	/* where it goes up round the sprocket and the idler */
	self->along[0] = spec->along - 0.5 * spec->length - 0.6 * spec->rise;
	self->along[self->n - 1u] = spec->along + 0.5 * spec->length + 0.6 * spec->rise;
	self->up[0] = self->up[self->n - 1u] = 0.4 * spec->rise;
	return self;
}

void
lrg_track_drive_get_spec (LrgTrackDrive *self,
                          LrgTrackSpec  *spec)
{
	g_return_if_fail (LRG_IS_TRACK_DRIVE (self));
	g_return_if_fail (spec != NULL);
	*spec = self->spec;
}

gboolean
lrg_track_drive_attach (LrgTrackDrive     *self,
                        LrgDynamicsWorld  *world,
                        guint              body,
                        GError           **error)
{
	LrgDynamicsBodyKind kind;

	g_return_val_if_fail (LRG_IS_TRACK_DRIVE (self), FALSE);
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (world), FALSE);
	if (!lrg_dynamics_world_get_body_kind (world, body, &kind, NULL) || kind != LRG_DYNAMICS_BODY_DYNAMIC)
	{
		g_set_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_BODY, "There is no body %u that moves", body);
		return FALSE;
	}
	lrg_track_drive_detach (self);
	self->world = g_object_ref (world);
	self->body = body;
	self->before = g_signal_connect (world, "pre-substep", G_CALLBACK (before_substep), self);
	/* what slows any body a little is no part of a machine */
	(void) lrg_dynamics_world_set_damping (world, body, 0.0f, 0.0f, NULL);
	memset (self->tracks, 0, sizeof self->tracks);
	memset (self->others, 0, sizeof self->others);
	self->knows = FALSE;
	return TRUE;
}

void
lrg_track_drive_detach (LrgTrackDrive *self)
{
	g_return_if_fail (LRG_IS_TRACK_DRIVE (self));
	if (self->world == NULL)
		return;
	g_signal_handler_disconnect (self->world, self->before);
	self->before = 0;
	(void) lrg_dynamics_world_set_allow_sleep (self->world, self->body, TRUE, NULL);
	g_clear_object (&self->world);
	self->body = LRG_PHYSICS_NO_BODY;
}

void
lrg_track_drive_set_levers (LrgTrackDrive *self,
                            gdouble        left,
                            gdouble        right)
{
	g_return_if_fail (LRG_IS_TRACK_DRIVE (self));
	left = isfinite (left) ? CLAMP (left, -1.0, 1.0) : 0.0;
	right = isfinite (right) ? CLAMP (right, -1.0, 1.0) : 0.0;
	if (left == self->levers[0] && right == self->levers[1])
		return;
	self->levers[0] = left;
	self->levers[1] = right;
	if (self->world != NULL && (left != 0.0 || right != 0.0))
	{
		(void) lrg_dynamics_world_set_allow_sleep (self->world, self->body, FALSE, NULL);
		(void) lrg_dynamics_world_wake_body (self->world, self->body, NULL);
	}
}

void
lrg_track_drive_get_levers (LrgTrackDrive *self,
                            gdouble       *left,
                            gdouble       *right)
{
	g_return_if_fail (LRG_IS_TRACK_DRIVE (self));
	if (left != NULL)
		*left = self->levers[0];
	if (right != NULL)
		*right = self->levers[1];
}

void
lrg_track_drive_set_ground_func (LrgTrackDrive      *self,
                                 LrgTrackGroundFunc  func,
                                 gpointer            user_data,
                                 GDestroyNotify      destroy)
{
	g_return_if_fail (LRG_IS_TRACK_DRIVE (self));
	if (self->ground_destroy != NULL)
		self->ground_destroy (self->ground_data);
	self->ground = func;
	self->ground_data = user_data;
	self->ground_destroy = destroy;
}

gboolean
_lrg_track_drive_get_footing (LrgTrackDrive *self,
                              guint          side,
                              LrgFooting    *out)
{
	const Track *track;
	const Place *front = NULL;
	const Place *rear = NULL;
	gdouble      size;
	guint        i;
	guint        n = 0;

	if (side >= SIDES)
		return FALSE;
	track = &self->tracks[side];
	memset (out, 0, sizeof *out);
	for (i = 0; i < self->n; i++)
	{
		const Place *place = &track->places[i];

		if (place->soil == NULL || !place->near || !(place->load > 0.0))
			continue;
		if (rear == NULL)
			rear = place;
		front = place;
		out->sunk += place->sunk;
		n++;
	}
	/* one point tells no direction */
	if (n < 2u)
		return FALSE;
	out->ahead[0] = front->point[0] - rear->point[0];
	out->ahead[1] = front->point[2] - rear->point[2];
	size = sqrt (out->ahead[0] * out->ahead[0] + out->ahead[1] * out->ahead[1]);
	if (!(size > 1e-3))
		return FALSE;
	out->ahead[0] /= size;
	out->ahead[1] /= size;
	out->at[0] = 0.5 * (front->point[0] + rear->point[0]);
	out->at[1] = 0.5 * (front->point[2] + rear->point[2]);
	out->ground = front->soil;
	out->soil = rear->which;
	out->height = track->belt >= 0.0 ? rear->point[1] : front->point[1];
	out->length = size;
	out->width = self->spec.width;
	out->along = track->way;
	out->goes = track->goes;
	out->slides = track->belt - track->goes;
	out->lug = self->spec.grouser;
	out->sunk /= n;
	out->crawler = TRUE;
	return TRUE;
}

gboolean
lrg_track_drive_read (LrgTrackDrive   *self,
                      guint            side,
                      LrgTrackReading *out)
{
	const Track *track;
	guint        i;
	guint        n = 0;

	g_return_val_if_fail (LRG_IS_TRACK_DRIVE (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	memset (out, 0, sizeof *out);
	if (side >= SIDES)
		return FALSE;
	track = &self->tracks[side];
	out->belt = track->belt;
	out->way = track->way;
	out->goes = track->goes;
	out->pull = track->pull;
	out->drag = track->drag;
	out->power = track->watts;
	for (i = 0; i < self->n; i++)
		if (track->places[i].load > 0.0)
		{
			out->load += track->places[i].load;
			out->sunk += track->places[i].sunk;
			n++;
		}
	if (n > 0)
		out->sunk /= n;
	return TRUE;
}

gboolean
lrg_track_drive_get_place (LrgTrackDrive *self,
                           guint          side,
                           guint          roller,
                           LrgTrackPlace *out)
{
	const Place *place;

	g_return_val_if_fail (LRG_IS_TRACK_DRIVE (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	memset (out, 0, sizeof *out);
	out->soil = G_MAXUINT;
	if (side >= SIDES || roller >= self->spec.rollers)
		return FALSE;
	place = &self->tracks[side].places[roller + 1u];
	if (!place->near || !(place->load > 0.0))
		return FALSE;
	memcpy (out->point, place->point, sizeof out->point);
	out->load = place->load;
	out->sunk = place->sunk;
	out->soil = place->which;
	return TRUE;
}

/* ==== its state ==== */

static const gchar *
lrg_track_drive_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "track-drive";
}

static void
lrg_track_drive_save_state (LrgSimStateful *stateful,
                            LrgStateBuffer *buffer)
{
	LrgTrackDrive *self = LRG_TRACK_DRIVE (stateful);
	guint          side, i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, self->n);
	for (side = 0; side < SIDES; side++)
	{
		const Track *track = &self->tracks[side];

		lrg_state_buffer_write_double (buffer, self->levers[side]);
		lrg_state_buffer_write_double (buffer, track->belt);
		lrg_state_buffer_write_double (buffer, track->way);
		lrg_state_buffer_write_double (buffer, track->drag);
		for (i = 0; i < self->n; i++)
		{
			lrg_state_buffer_write_double (buffer, track->places[i].j[0]);
			lrg_state_buffer_write_double (buffer, track->places[i].j[1]);
		}
	}
	lrg_state_buffer_write_boolean (buffer, self->knows);
	for (i = 0; i < G_N_ELEMENTS (self->others); i++)
	{
		lrg_state_buffer_write_double (buffer, self->others[i]);
		lrg_state_buffer_write_double (buffer, self->knows ? self->awaits[i] : 0.0);
	}
}

static gboolean
lrg_track_drive_load_state (LrgSimStateful  *stateful,
                            LrgStateBuffer  *buffer,
                            GError         **error)
{
	LrgTrackDrive *self = LRG_TRACK_DRIVE (stateful);
	const guint32  version = lrg_state_buffer_read_uint32 (buffer);
	const guint32  n = lrg_state_buffer_read_uint32 (buffer);
	Track          tracks[SIDES];
	gdouble        levers[SIDES], others[6], awaits[6];
	gboolean       sane = TRUE, knows;
	guint          side, i;

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION || n != self->n)
	{
		g_set_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_STATE, "The state is not of these tracks: version %u and %u places", version, n);
		return FALSE;
	}
	memset (tracks, 0, sizeof tracks);
	for (side = 0; side < SIDES; side++)
	{
		Track *track = &tracks[side];

		levers[side] = lrg_state_buffer_read_double (buffer);
		track->belt = lrg_state_buffer_read_double (buffer);
		track->way = lrg_state_buffer_read_double (buffer);
		track->drag = lrg_state_buffer_read_double (buffer);
		sane = sane && fabs (levers[side]) <= 1.0 && fabs (track->belt) <= 1e3 && fabs (track->way) <= 1e12 && track->drag >= 0.0 && track->drag <= 1e9;
		for (i = 0; i < n; i++)
		{
			track->places[i].j[0] = lrg_state_buffer_read_double (buffer);
			track->places[i].j[1] = lrg_state_buffer_read_double (buffer);
			sane = sane && fabs (track->places[i].j[0]) <= 100.0 && fabs (track->places[i].j[1]) <= 100.0;
			track->places[i].near = TRUE;
		}
	}
	knows = lrg_state_buffer_read_boolean (buffer);
	for (i = 0; i < G_N_ELEMENTS (others); i++)
	{
		others[i] = lrg_state_buffer_read_double (buffer);
		awaits[i] = lrg_state_buffer_read_double (buffer);
		sane = sane && fabs (others[i]) <= 1e4 && fabs (awaits[i]) <= 1e4;
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!sane)
	{
		g_set_error_literal (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_STATE, "The state of tracks is damaged");
		return FALSE;
	}
	memcpy (self->tracks, tracks, sizeof tracks);
	memcpy (self->levers, levers, sizeof levers);
	memcpy (self->others, others, sizeof others);
	memcpy (self->awaits, awaits, sizeof awaits);
	self->knows = knows;
	return TRUE;
}

static void
lrg_track_drive_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_track_drive_get_state_id;
	iface->save_state = lrg_track_drive_save_state;
	iface->load_state = lrg_track_drive_load_state;
}

static void
lrg_track_drive_finalize (GObject *object)
{
	LrgTrackDrive *self = LRG_TRACK_DRIVE (object);

	lrg_track_drive_detach (self);
	if (self->ground_destroy != NULL)
		self->ground_destroy (self->ground_data);
	G_OBJECT_CLASS (lrg_track_drive_parent_class)->finalize (object);
}

static void
lrg_track_drive_class_init (LrgTrackDriveClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_track_drive_finalize;
}

static void
lrg_track_drive_init (LrgTrackDrive *self)
{
	self->body = LRG_PHYSICS_NO_BODY;
}
