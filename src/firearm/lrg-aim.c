/* lrg-aim.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A gun in hands is a mass on springs: arms and shoulder give, and then bring it back.  A
 * shot is over before anybody does anything about it, so it is one push: the gun has a speed
 * at once, and turns about the hands because the barrel lies above them.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-aim.h"

#define DT       (1.0e-3)     /* s of one step inside */
#define CALM     (62.0)       /* beats a minute */
#define HOLDS    (8.0)        /* s that a held breath helps; then it gets worse than before */

GType
lrg_aim_stance_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_AIM_STANCE_HIP, "LRG_AIM_STANCE_HIP", "hip" },
			{ LRG_AIM_STANCE_STANDING, "LRG_AIM_STANCE_STANDING", "standing" },
			{ LRG_AIM_STANCE_KNEELING, "LRG_AIM_STANCE_KNEELING", "kneeling" },
			{ LRG_AIM_STANCE_PRONE, "LRG_AIM_STANCE_PRONE", "prone" },
			{ LRG_AIM_STANCE_REST, "LRG_AIM_STANCE_REST", "rest" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgAimStance", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

void
lrg_aim_body_init (LrgAimBody *body)
{
	g_return_if_fail (body != NULL);
	memset (body, 0, sizeof *body);
	body->mass = 80.0;
	body->strength = 1.0;
	body->skill = 0.5;
	body->hands = 2;
	body->stance = LRG_AIM_STANCE_STANDING;
	body->pulse = CALM;
}

void
lrg_aim_init (LrgAim *self,
              guint64 seed)
{
	g_return_if_fail (self != NULL);
	memset (self, 0, sizeof *self);
	self->luck = seed * G_GUINT64_CONSTANT (0x9e3779b97f4a7c15) + 1u;
	/* two people do not breathe together */
	self->time = (gdouble) (self->luck >> 48) / 65536.0 * 60.0;
}

/* -1 to 1 */
static gdouble
throw_dice (LrgAim *self)
{
	guint64 x = self->luck += G_GUINT64_CONSTANT (0x9e3779b97f4a7c15);

	x = (x ^ (x >> 30)) * G_GUINT64_CONSTANT (0xbf58476d1ce4e5b9);
	x = (x ^ (x >> 27)) * G_GUINT64_CONSTANT (0x94d049bb133111eb);
	x ^= x >> 31;
	return (gdouble) (x >> 11) / (gdouble) (G_GUINT64_CONSTANT (1) << 52) - 1.0;
}

/* What moves along with the gun: hands and part of the arms, and behind a stock some of the
 * shoulder.  Guesses, set so that a pistol in .45 in two hands goes up by some 10 to 15
 * degrees and in one by 20 to 30, as films of shooters show. */
static void
find_weight (const LrgFirearmHandling *gun,
             const LrgAimBody         *body,
             gdouble                  *out_mass,
             gdouble                  *out_inertia)
{
	const gdouble arms = (body->hands > 1u ? 2.0 : 1.0) * 0.012 * body->mass;

	*out_mass = gun->mass + arms + (gun->stock ? 0.045 * body->mass : 0.0);
	/* hands are close to the axis that it turns about */
	*out_inertia = gun->inertia + gun->mass * gun->behind * gun->behind + (body->hands > 1u ? 0.018 : 0.0115) + (gun->stock ? 0.10 : 0.0);
}

/* 1/s: how fast arms bring it back */
static void
find_springs (const LrgFirearmHandling *gun,
              const LrgAimBody         *body,
              gdouble                  *out_back,
              gdouble                  *out_turn)
{
	static const gdouble firm[] = { 0.7, 1.0, 1.1, 1.3, 1.5 };
	const gdouble        by = sqrt (CLAMP (body->strength, 0.2, 3.0)) * firm[CLAMP ((gint) body->stance, 0, 4)] * (0.8 + 0.4 * CLAMP (body->skill, 0.0, 1.0));

	*out_back = 15.0 * by;
	*out_turn = (body->hands > 1u ? 15.0 : 9.5) * by * (gun->stock ? 1.25 : 1.0);
}

void
lrg_aim_kick (LrgAim                   *self,
              const LrgFirearmHandling *gun,
              const LrgAimBody         *body,
              gdouble                   push)
{
	gdouble mass, inertia;

	g_return_if_fail (self != NULL && gun != NULL && body != NULL);

	if (!isfinite (push))
		return;
	find_weight (gun, body, &mass, &inertia);
	self->back_speed += push / mass;
	self->up_speed += push * gun->above / inertia;
	/* it never goes up quite straight: to the side of the hand that holds it, and by chance */
	self->left_speed += push * gun->above / inertia * (0.10 + 0.12 * throw_dice (self)) * (body->hands > 1u ? 1.0 : 1.8);
	self->roll_speed += push * gun->above / inertia * 0.15 * throw_dice (self);
}

void
lrg_aim_step (LrgAim                   *self,
              const LrgFirearmHandling *gun,
              const LrgAimBody         *body,
              gdouble                   seconds)
{
	gdouble back, turn;

	g_return_if_fail (self != NULL && gun != NULL && body != NULL);

	if (!(seconds > 0.0))
		return;
	seconds = MIN (seconds, 10.0);
	find_springs (gun, body, &back, &turn);
	self->time += seconds;
	self->beat += seconds * CLAMP (body->pulse, 20.0, 240.0) / 60.0;
	self->beat -= floor (self->beat);
	self->held = body->holds_breath ? self->held + seconds : MAX (self->held - 2.0 * seconds, 0.0);
	while (seconds > 1e-9)
	{
		const gdouble dt = MIN (seconds, DT);
		/* muscles brake a little less than it takes to come back without going over */
		const gdouble brake = 1.5;

		self->back_speed += (-back * back * self->back - brake * back * self->back_speed) * dt;
		self->up_speed += (-turn * turn * self->up - brake * turn * self->up_speed) * dt;
		self->left_speed += (-turn * turn * self->left - brake * turn * self->left_speed) * dt;
		self->roll_speed += (-turn * turn * self->roll - brake * turn * self->roll_speed) * dt;
		self->back += self->back_speed * dt;
		self->up += self->up_speed * dt;
		self->left += self->left_speed * dt;
		self->roll += self->roll_speed * dt;
		seconds -= dt;
	}
}

void
lrg_aim_get_sway (const LrgAim             *self,
                  const LrgFirearmHandling *gun,
                  const LrgAimBody         *body,
                  gdouble                  *out_up,
                  gdouble                  *out_left)
{
	/* radians that a good hold wanders in the mean: shooters with a trainer that follows
	 * the barrel have some 1 to 4 mrad standing with a rifle and a tenth of that at rest;
	 * a pistol wanders twice as much */
	static const gdouble wander[] = { 9.0e-3, 2.6e-3, 1.3e-3, 0.5e-3, 0.12e-3 };
	gdouble              much, breath, beat, t;

	g_return_if_fail (self != NULL && gun != NULL && body != NULL);
	g_return_if_fail (out_up != NULL && out_left != NULL);

	t = self->time;
	much = wander[CLAMP ((gint) body->stance, 0, 4)] * (gun->stock ? 1.0 : 2.0) * (body->hands > 1u ? 1.0 : 1.7) * (1.7 - CLAMP (body->skill, 0.0, 1.0)) /
	       sqrt (CLAMP (body->strength, 0.2, 3.0));
	/* a heavy gun is steadier at first; what it does to tired arms comes with the breath */
	much *= 1.0 + 1.5 * CLAMP (body->breath, 0.0, 1.0);
	/* breath: up and down, slower than a pendulum; held it stands still for some time */
	breath = body->holds_breath ? (self->held < HOLDS ? 0.15 : 0.15 + 0.25 * (self->held - HOLDS)) : 1.0 + 2.5 * CLAMP (body->breath, 0.0, 1.0);
	/* the heart: a short push with each beat, the stronger the faster it goes */
	beat = lrg_det_exp (-lrg_det_square ((self->beat - 0.15) / 0.05)) - 0.5 * lrg_det_exp (-lrg_det_square ((self->beat - 0.30) / 0.07));
	*out_up = much * (0.9 * breath * lrg_det_sin (2.0 * G_PI * (0.22 + 0.35 * CLAMP (body->breath, 0.0, 1.0)) * t) + 0.55 * lrg_det_sin (2.0 * G_PI * 0.61 * t + 1.3) +
	                  0.25 * lrg_det_sin (2.0 * G_PI * 1.7 * t + 0.4) + 0.08 * lrg_det_sin (2.0 * G_PI * 8.7 * t) + 0.35 * beat * CLAMP (body->pulse / CALM, 0.5, 3.0));
	*out_left = much * (0.75 * lrg_det_sin (2.0 * G_PI * 0.37 * t + 2.1) + 0.45 * lrg_det_sin (2.0 * G_PI * 0.93 * t + 0.7) + 0.2 * lrg_det_sin (2.0 * G_PI * 2.3 * t) +
	                    0.08 * lrg_det_sin (2.0 * G_PI * 9.4 * t + 1.0) + 0.12 * beat);
}
