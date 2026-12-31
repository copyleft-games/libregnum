/* lrg-trajectory.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A point with a mass, a drag that goes with its Mach number, and a spin.  The drag of the
 * standard projectiles G1 and G7 is that of the tables of the Ballistic Research Laboratory
 * (McCoy, Modern Exterior Ballistics); a bullet has it times a form factor, which is what its
 * ballistic coefficient says.  That a spinning bullet drifts aside is an empirical rule by
 * its stability and time of flight (Litz, Applied Ballistics for Long Range Shooting).
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-trajectory.h"

#define LB_PER_IN2 (703.0696)   /* kg/m2 */
#define LONGEST    (0.005)      /* s of one step inside */
#define FORGETS    (0.035)      /* 1/s: how fast the spin goes at 1.225 kg/m3; a rifle bullet keeps 0.9 of it for 3 s */
#define FILLS      (0.3)        /* of the drag of the base goes while a tracer burns: a guess, 0.2 to 0.5 are measured */
#define BASE       (0.35)       /* of the drag is that of the base; a guess */

typedef struct
{
	gfloat mach;
	gfloat drag;
} Point;

static const Point g1[] = {
	{ 0.0f, 0.2629f }, { 0.05f, 0.2558f }, { 0.10f, 0.2487f }, { 0.15f, 0.2413f }, { 0.20f, 0.2344f }, { 0.25f, 0.2278f }, { 0.30f, 0.2214f }, { 0.35f, 0.2155f },
	{ 0.40f, 0.2104f }, { 0.45f, 0.2061f }, { 0.50f, 0.2032f }, { 0.55f, 0.2020f }, { 0.60f, 0.2034f }, { 0.70f, 0.2165f }, { 0.725f, 0.2230f }, { 0.75f, 0.2313f },
	{ 0.775f, 0.2417f }, { 0.80f, 0.2546f }, { 0.825f, 0.2706f }, { 0.85f, 0.2901f }, { 0.875f, 0.3136f }, { 0.90f, 0.3415f }, { 0.925f, 0.3734f }, { 0.95f, 0.4084f },
	{ 0.975f, 0.4448f }, { 1.0f, 0.4805f }, { 1.025f, 0.5136f }, { 1.05f, 0.5427f }, { 1.075f, 0.5677f }, { 1.10f, 0.5883f }, { 1.125f, 0.6053f }, { 1.15f, 0.6191f },
	{ 1.20f, 0.6393f }, { 1.25f, 0.6518f }, { 1.30f, 0.6589f }, { 1.35f, 0.6621f }, { 1.40f, 0.6625f }, { 1.45f, 0.6607f }, { 1.50f, 0.6573f }, { 1.55f, 0.6528f },
	{ 1.60f, 0.6474f }, { 1.65f, 0.6413f }, { 1.70f, 0.6347f }, { 1.75f, 0.6280f }, { 1.80f, 0.6210f }, { 1.85f, 0.6141f }, { 1.90f, 0.6072f }, { 1.95f, 0.6003f },
	{ 2.00f, 0.5934f }, { 2.05f, 0.5867f }, { 2.10f, 0.5804f }, { 2.15f, 0.5743f }, { 2.20f, 0.5685f }, { 2.25f, 0.5630f }, { 2.30f, 0.5577f }, { 2.35f, 0.5527f },
	{ 2.40f, 0.5481f }, { 2.45f, 0.5438f }, { 2.50f, 0.5397f }, { 2.60f, 0.5325f }, { 2.70f, 0.5264f }, { 2.80f, 0.5211f }, { 2.90f, 0.5168f }, { 3.00f, 0.5133f },
	{ 3.10f, 0.5105f }, { 3.20f, 0.5084f }, { 3.30f, 0.5067f }, { 3.40f, 0.5054f }, { 3.50f, 0.5040f }, { 3.60f, 0.5030f }, { 3.70f, 0.5022f }, { 3.80f, 0.5016f },
	{ 3.90f, 0.5010f }, { 4.00f, 0.5006f }, { 4.20f, 0.4998f }, { 4.40f, 0.4995f }, { 4.60f, 0.4992f }, { 4.80f, 0.4990f }, { 5.00f, 0.4988f }
};

static const Point g7[] = {
	{ 0.0f, 0.1198f }, { 0.05f, 0.1197f }, { 0.10f, 0.1196f }, { 0.15f, 0.1194f }, { 0.20f, 0.1193f }, { 0.25f, 0.1194f }, { 0.30f, 0.1194f }, { 0.35f, 0.1194f },
	{ 0.40f, 0.1193f }, { 0.45f, 0.1193f }, { 0.50f, 0.1194f }, { 0.55f, 0.1193f }, { 0.60f, 0.1194f }, { 0.65f, 0.1197f }, { 0.70f, 0.1202f }, { 0.725f, 0.1207f },
	{ 0.75f, 0.1215f }, { 0.775f, 0.1226f }, { 0.80f, 0.1242f }, { 0.825f, 0.1266f }, { 0.85f, 0.1306f }, { 0.875f, 0.1368f }, { 0.90f, 0.1464f }, { 0.925f, 0.1660f },
	{ 0.95f, 0.2054f }, { 0.975f, 0.2993f }, { 1.0f, 0.3803f }, { 1.025f, 0.4015f }, { 1.05f, 0.4043f }, { 1.075f, 0.4034f }, { 1.10f, 0.4014f }, { 1.125f, 0.3987f },
	{ 1.15f, 0.3955f }, { 1.20f, 0.3884f }, { 1.25f, 0.3810f }, { 1.30f, 0.3732f }, { 1.35f, 0.3657f }, { 1.40f, 0.3580f }, { 1.50f, 0.3440f }, { 1.55f, 0.3376f },
	{ 1.60f, 0.3315f }, { 1.65f, 0.3260f }, { 1.70f, 0.3209f }, { 1.75f, 0.3160f }, { 1.80f, 0.3117f }, { 1.85f, 0.3078f }, { 1.90f, 0.3042f }, { 1.95f, 0.3010f },
	{ 2.00f, 0.2980f }, { 2.05f, 0.2951f }, { 2.10f, 0.2922f }, { 2.15f, 0.2892f }, { 2.20f, 0.2864f }, { 2.25f, 0.2835f }, { 2.30f, 0.2807f }, { 2.35f, 0.2779f },
	{ 2.40f, 0.2752f }, { 2.45f, 0.2725f }, { 2.50f, 0.2697f }, { 2.55f, 0.2670f }, { 2.60f, 0.2643f }, { 2.65f, 0.2615f }, { 2.70f, 0.2588f }, { 2.75f, 0.2561f },
	{ 2.80f, 0.2533f }, { 2.85f, 0.2506f }, { 2.90f, 0.2479f }, { 2.95f, 0.2451f }, { 3.00f, 0.2424f }, { 3.10f, 0.2368f }, { 3.20f, 0.2313f }, { 3.30f, 0.2258f },
	{ 3.40f, 0.2205f }, { 3.50f, 0.2154f }, { 3.60f, 0.2106f }, { 3.70f, 0.2060f }, { 3.80f, 0.2017f }, { 3.90f, 0.1975f }, { 4.00f, 0.1935f }, { 4.20f, 0.1861f },
	{ 4.40f, 0.1793f }, { 4.60f, 0.1730f }, { 4.80f, 0.1672f }, { 5.00f, 0.1618f }
};

/* Miller and Bailey 1979, read off their curve for balls of the size of shot */
static const Point ball[] = {
	{ 0.0f, 0.47f }, { 0.4f, 0.47f }, { 0.6f, 0.52f }, { 0.8f, 0.63f }, { 0.9f, 0.71f }, { 1.0f, 0.80f }, { 1.2f, 0.93f }, { 1.5f, 1.00f }, { 2.0f, 1.00f },
	{ 2.5f, 0.97f }, { 3.0f, 0.95f }, { 4.0f, 0.92f }, { 5.0f, 0.92f }
};

/* fragments that tumble, by their mean area: McCleskey 1988 */
static const Point rough[] = {
	{ 0.0f, 0.90f }, { 0.6f, 0.95f }, { 0.8f, 1.05f }, { 1.0f, 1.22f }, { 1.2f, 1.32f }, { 1.5f, 1.33f }, { 2.0f, 1.25f }, { 3.0f, 1.17f }, { 5.0f, 1.13f }
};

GType
lrg_drag_curve_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_DRAG_CURVE_G1, "LRG_DRAG_CURVE_G1", "g1" },
			{ LRG_DRAG_CURVE_G7, "LRG_DRAG_CURVE_G7", "g7" },
			{ LRG_DRAG_CURVE_BALL, "LRG_DRAG_CURVE_BALL", "ball" },
			{ LRG_DRAG_CURVE_ROUGH, "LRG_DRAG_CURVE_ROUGH", "rough" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgDragCurve", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

gdouble
lrg_drag_curve_get (LrgDragCurve curve,
                    gdouble      mach)
{
	static const struct { const Point *points; guint n; } curves[] = {
		{ g1, G_N_ELEMENTS (g1) }, { g7, G_N_ELEMENTS (g7) }, { ball, G_N_ELEMENTS (ball) }, { rough, G_N_ELEMENTS (rough) }
	};
	const Point *points;
	guint        low = 0;
	guint        high;
	gdouble      by;

	g_return_val_if_fail ((gint) curve >= 0 && (gint) curve < (gint) G_N_ELEMENTS (curves), 0.0);

	points = curves[curve].points;
	high = curves[curve].n - 1u;
	if (!(mach > 0.0))
		return (gdouble) points[0].drag;
	if (mach >= (gdouble) points[high].mach)
		return (gdouble) points[high].drag;
	while (high - low > 1u)
	{
		const guint middle = (low + high) / 2u;

		if (mach < (gdouble) points[middle].mach)
			high = middle;
		else
			low = middle;
	}
	by = (mach - (gdouble) points[low].mach) / ((gdouble) points[high].mach - (gdouble) points[low].mach);
	return (gdouble) points[low].drag + by * ((gdouble) points[high].drag - (gdouble) points[low].drag);
}

/* ==========================================================================
 * Air
 * ========================================================================== */

void
lrg_trajectory_air_init (LrgTrajectoryAir *air)
{
	g_return_if_fail (air != NULL);
	memset (air, 0, sizeof *air);
	air->gravity = 9.80665;
	lrg_trajectory_air_set_weather (air, 15.0, 101325.0, 0.0);
}

void
lrg_trajectory_air_set_weather (LrgTrajectoryAir *air,
                                gdouble           celsius,
                                gdouble           pressure,
                                gdouble           humidity)
{
	const gdouble kelvin = CLAMP (celsius, -100.0, 100.0) + 273.15;
	gdouble       steam;

	g_return_if_fail (air != NULL);
	/* what water there is in it makes it lighter (Magnus) */
	steam = CLAMP (humidity, 0.0, 1.0) * 610.94 * lrg_det_exp (17.625 * (kelvin - 273.15) / (kelvin - 273.15 + 243.04));
	air->density = (MAX (pressure, 0.0) - 0.378 * steam) / (287.05 * kelvin);
	air->sound = sqrt (1.4 * 287.05 * kelvin * (1.0 + 0.16 * steam / MAX (pressure, 1.0)));
}

/* ==========================================================================
 * Flight
 * ========================================================================== */

/* 1/m: the speed it loses in a metre, by the speed it has, for a drag coefficient of 1 */
static gdouble
find_slowing (const LrgTrajectoryBody *body,
              const LrgTrajectoryAir  *air,
              gdouble                  mass)
{
	const gdouble mean = body->coefficient > 0.0 ? body->coefficient * LB_PER_IN2 : body->mass / (body->diameter * body->diameter);

	/* a coefficient is mass by bore and form: lighter ones are slowed more */
	return air->density * G_PI / 8.0 / mean * (body->mass / mass);
}

gdouble
lrg_trajectory_get_mach (const LrgTrajectory    *self,
                         const LrgTrajectoryAir *air)
{
	g_return_val_if_fail (self != NULL && air != NULL, 0.0);
	return sqrt (lrg_det_square (self->velocity[0] - air->wind[0]) + lrg_det_square (self->velocity[1] - air->wind[1]) + lrg_det_square (self->velocity[2] - air->wind[2])) / air->sound;
}

gdouble
lrg_trajectory_get_stability (const LrgTrajectory     *self,
                              const LrgTrajectoryBody *body,
                              const LrgTrajectoryAir  *air)
{
	gdouble v, calibres, turn, stability;

	g_return_val_if_fail (self != NULL && body != NULL && air != NULL, 0.0);

	if (!(body->length > 0.0) || !(body->diameter > 0.0))
		return G_MAXDOUBLE;
	v = MAX (lrg_trajectory_get_mach (self, air) * air->sound, 1.0);
	calibres = body->length / body->diameter;
	/* in bores that it goes for one turn */
	turn = 2.0 * G_PI * v / MAX (fabs (self->spin), 1e-6) / body->diameter;
	/* 30 m / (t2 d3 l (1 + l2)) in grains and inches, at 2800 feet a second */
	stability = 30.0 * (self->mass / 64.79891e-6) / (turn * turn * lrg_det_cube (body->diameter / 0.0254) * calibres * (1.0 + calibres * calibres));
	return stability * lrg_det_cbrt (v / 853.44) * 1.225 / MAX (air->density, 1e-3);
}

void
lrg_trajectory_init (LrgTrajectory           *self,
                     const LrgTrajectoryBody *body,
                     const gdouble           *position,
                     const gdouble           *velocity,
                     gdouble                  twist)
{
	g_return_if_fail (self != NULL && body != NULL && position != NULL && velocity != NULL);

	memset (self, 0, sizeof *self);
	memcpy (self->position, position, sizeof self->position);
	memcpy (self->velocity, velocity, sizeof self->velocity);
	self->mass = body->mass;
	if (fabs (twist) > 1e-6)
		self->spin = 2.0 * G_PI * sqrt (lrg_det_square (velocity[0]) + lrg_det_square (velocity[1]) + lrg_det_square (velocity[2])) / twist;
}

/* m/s2 at a speed */
static void
find_push (const LrgTrajectoryBody *body,
           const LrgTrajectoryAir  *air,
           gdouble                  slowing,
           const gdouble           *aside,
           const gdouble           *velocity,
           gdouble                 *out)
{
	gdouble by[3];
	gdouble v = 0.0;
	gdouble drag;
	guint   i;

	for (i = 0; i < 3u; i++)
	{
		by[i] = velocity[i] - air->wind[i];
		v += by[i] * by[i];
	}
	v = sqrt (v);
	drag = slowing * lrg_drag_curve_get (body->curve, v / air->sound) * v;
	for (i = 0; i < 3u; i++)
		out[i] = -drag * by[i] + aside[i] - (i == 1u ? air->gravity : 0.0);
}

gboolean
lrg_trajectory_step (LrgTrajectory           *self,
                     const LrgTrajectoryBody *body,
                     const LrgTrajectoryAir  *air,
                     gdouble                  seconds)
{
	const gdouble before = body != NULL ? body->mass - body->tracer : 0.0;
	gboolean      glows = FALSE;
	guint         n;
	guint         k;

	g_return_val_if_fail (self != NULL && body != NULL && air != NULL, FALSE);

	if (!(seconds > 0.0))
		return FALSE;
	n = (guint) MIN (ceil (seconds / LONGEST - 1e-9), 1e6);
	n = MAX (n, 1u);
	for (k = 0; k < n; k++)
	{
		const gdouble dt = seconds / n;
		const gdouble v = sqrt (lrg_det_square (self->velocity[0]) + lrg_det_square (self->velocity[1]) + lrg_det_square (self->velocity[2]));
		const gdouble level = lrg_det_hypot (self->velocity[0], self->velocity[2]);
		gdouble       aside[3] = { 0.0, 0.0, 0.0 };
		gdouble       slowing = find_slowing (body, air, self->mass);
		gdouble       at[4][3];
		gdouble       middle[3];
		guint         i;

		if (body->tracer > 0.0 && body->burns > 0.0 && self->time >= body->dark && self->time < body->dark + body->burns)
		{
			glows = TRUE;
			self->mass = MAX (self->mass - body->tracer * dt / body->burns, before);
			/* the hot gas fills what pulls behind it */
			slowing *= 1.0 - BASE * FILLS;
		}
		if (self->spin != 0.0 && level > 1.0 && body->length > 0.0)
		{
			/* 1.25 (S + 1.2) t^1.83 inches to the side of its spin: twice that by the time */
			const gdouble stability = MIN (lrg_trajectory_get_stability (self, body, air), 5.0);
			const gdouble much = 0.0254 * 1.25 * (stability + 1.2) * 1.83 * 0.83 * lrg_det_pow (self->time + 0.5 * dt, -0.17) * (self->spin > 0.0 ? 1.0 : -1.0);

			aside[0] = -self->velocity[2] / level * much;
			aside[2] = self->velocity[0] / level * much;
		}
		/* Runge and Kutta */
		find_push (body, air, slowing, aside, self->velocity, at[0]);
		for (i = 0; i < 3u; i++)
			middle[i] = self->velocity[i] + 0.5 * dt * at[0][i];
		find_push (body, air, slowing, aside, middle, at[1]);
		for (i = 0; i < 3u; i++)
			middle[i] = self->velocity[i] + 0.5 * dt * at[1][i];
		find_push (body, air, slowing, aside, middle, at[2]);
		for (i = 0; i < 3u; i++)
			middle[i] = self->velocity[i] + dt * at[2][i];
		find_push (body, air, slowing, aside, middle, at[3]);
		for (i = 0; i < 3u; i++)
		{
			self->position[i] += dt * self->velocity[i] + dt * dt / 6.0 * (at[0][i] + at[1][i] + at[2][i]);
			self->velocity[i] += dt / 6.0 * (at[0][i] + 2.0 * at[1][i] + 2.0 * at[2][i] + at[3][i]);
		}
		self->spin *= lrg_det_exp (-FORGETS * air->density / 1.225 * dt * MIN (v / 800.0, 1.0));
		self->time += dt;
	}
	return glows;
}

gdouble
lrg_trajectory_find_elevation (const LrgTrajectoryBody *body,
                               const LrgTrajectoryAir  *air,
                               gdouble                  speed,
                               gdouble                  twist,
                               gdouble                  sight,
                               gdouble                  distance,
                               gdouble                 *out_aside)
{
	gdouble up = 0.0;
	gdouble left = 0.0;
	guint   i;

	g_return_val_if_fail (body != NULL && air != NULL, NAN);
	g_return_val_if_fail (speed > 0.0 && distance > 0.0, NAN);

	if (out_aside != NULL)
		*out_aside = 0.0;
	/* it is wrong by what it hits too low; three or four times that is nothing any more */
	for (i = 0; i < 12u; i++)
	{
		const gdouble at[3] = { 0.0, -sight, 0.0 };
		const gdouble way[3] = { speed * lrg_det_cos (up) * lrg_det_cos (left), speed * lrg_det_sin (up), -speed * lrg_det_cos (up) * lrg_det_sin (left) };
		LrgTrajectory now;
		LrgTrajectory last;
		gdouble       by;
		gdouble       high;
		gdouble       aside;

		lrg_trajectory_init (&now, body, at, way, twist);
		last = now;
		while (now.position[0] < distance)
		{
			last = now;
			lrg_trajectory_step (&now, body, air, LONGEST);
			if (now.time > 60.0 || now.velocity[0] < 1.0)
				return NAN;
		}
		by = (distance - last.position[0]) / (now.position[0] - last.position[0]);
		high = last.position[1] + by * (now.position[1] - last.position[1]);
		aside = last.position[2] + by * (now.position[2] - last.position[2]);
		up -= high / distance;
		left += aside / distance;
		if (fabs (high) < 1e-6 * distance && fabs (aside) < 1e-6 * distance)
			break;
		if (fabs (up) > 0.8)
			return NAN;
	}
	if (out_aside != NULL)
		*out_aside = left;
	return up;
}
