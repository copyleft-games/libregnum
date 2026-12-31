/* test-aim.c - recoil, sway, stances and breath
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

/* the highest that it goes, and s until it is back within a tenth of that */
static gdouble
kick (const LrgFirearmHandling *gun,
      const LrgAimBody         *body,
      gdouble                   push,
      gdouble                  *out_back,
      gdouble                  *out_time)
{
	LrgAim  aim;
	gdouble most = 0.0;
	guint   i;

	lrg_aim_init (&aim, 7);
	lrg_aim_kick (&aim, gun, body, push);
	*out_back = *out_time = 0.0;
	for (i = 0; i < 2000u; i++)
	{
		lrg_aim_step (&aim, gun, body, 1e-3);
		most = MAX (most, aim.up);
		*out_back = MAX (*out_back, aim.back);
		if (fabs (aim.up) > 0.1 * most)
			*out_time = i * 1e-3;
	}
	g_assert_cmpfloat (fabs (aim.up), <, 1e-3);
	return most * 180.0 / G_PI;
}

static void
test_recoil (void)
{
	g_autoptr(LrgFirearm) pistol = lrg_firearm_find ("pistol-1911", NULL);
	LrgFirearmHandling    gun, rifle;
	LrgAimBody            body;
	gdouble               two, one, back, time, long_gun, strong;

	lrg_firearm_get_handling (pistol, &gun);
	lrg_aim_body_init (&body);
	two = kick (&gun, &body, 4.3, &back, &time);
	g_test_message ("two hands: %.1f degrees up, %.0f mm back, over after %.2f s", two, back * 1e3, time);
	physics_check ("firearms", "a pistol in .45 in two hands goes up by", "films of shooters, 10 to 15 degrees", "deg", 12.5, two, 3.5);
	g_assert_cmpfloat (time, >, 0.12);
	g_assert_cmpfloat (time, <, 0.6);
	body.hands = 1;
	one = kick (&gun, &body, 4.3, &back, &time);
	g_test_message ("one hand: %.1f degrees up, %.0f mm back, over after %.2f s", one, back * 1e3, time);
	physics_check ("firearms", "and in one hand by", "the same, 20 to 30 degrees", "deg", 25.0, one, 7.0);
	body.hands = 2;
	body.strength = 1.8;
	body.skill = 1.0;
	strong = kick (&gun, &body, 4.3, &back, &time);
	g_assert_cmpfloat (strong, <, two);
	/* a rifle of 3.4 kg goes to the shoulder: its barrel lies in line with it */
	rifle = gun;
	rifle.mass = 3.4;
	rifle.inertia = 0.18;
	rifle.above = 0.02;
	rifle.behind = 0.3;
	rifle.stock = TRUE;
	lrg_aim_body_init (&body);
	long_gun = kick (&rifle, &body, 6.2, &back, &time);
	g_test_message ("a carbine: %.2f degrees up, %.0f mm back", long_gun, back * 1e3);
	g_assert_cmpfloat (long_gun, <, 2.5);
	g_assert_cmpfloat (back, >, 0.005);
	g_assert_cmpfloat (back, <, 0.06);
}

/* the mean of what it wanders */
static gdouble
wander (const LrgFirearmHandling *gun,
        const LrgAimBody         *body,
        gdouble                   seconds)
{
	LrgAim  aim;
	gdouble sum = 0.0;
	guint   i;

	lrg_aim_init (&aim, 3);
	for (i = 0; i < (guint) (seconds * 100.0); i++)
	{
		gdouble up, left;

		lrg_aim_step (&aim, gun, body, 0.01);
		lrg_aim_get_sway (&aim, gun, body, &up, &left);
		sum += up * up + left * left;
	}
	return sqrt (sum / (seconds * 100.0));
}

static void
test_sway (void)
{
	g_autoptr(LrgFirearm) pistol = lrg_firearm_find ("pistol-1911", NULL);
	LrgFirearmHandling    gun;
	LrgAimBody            body;
	gdouble               last = G_MAXDOUBLE, calm;
	guint                 i;

	lrg_firearm_get_handling (pistol, &gun);
	lrg_aim_body_init (&body);
	for (i = 0; i <= (guint) LRG_AIM_STANCE_REST; i++)
	{
		const gdouble much = (body.stance = (LrgAimStance) i, wander (&gun, &body, 60.0));

		g_assert_cmpfloat (much, <, last);
		last = much;
	}
	body.stance = LRG_AIM_STANCE_STANDING;
	calm = wander (&gun, &body, 60.0);
	g_test_message ("a pistol wanders by %.1f mrad", calm * 1e3);
	g_assert_cmpfloat (calm, >, 1.5e-3);
	g_assert_cmpfloat (calm, <, 15e-3);
	/* after a run */
	body.pulse = 160.0;
	body.breath = 1.0;
	g_assert_cmpfloat (wander (&gun, &body, 60.0), >, 2.0 * calm);
	/* a held breath helps for a little */
	lrg_aim_body_init (&body);
	body.holds_breath = TRUE;
	g_assert_cmpfloat (wander (&gun, &body, 6.0), <, 0.95 * calm);
	g_assert_cmpfloat (wander (&gun, &body, 60.0), >, calm);
	/* and the same dice fall the same way */
	{
		LrgAim a, b;

		lrg_aim_init (&a, 11);
		lrg_aim_init (&b, 11);
		for (i = 0; i < 100u; i++)
		{
			lrg_aim_kick (&a, &gun, &body, 1.0);
			lrg_aim_kick (&b, &gun, &body, 1.0);
			lrg_aim_step (&a, &gun, &body, 1.0 / 60.0);
			lrg_aim_step (&b, &gun, &body, 1.0 / 60.0);
		}
		g_assert_cmpmem (&a, sizeof a, &b, sizeof b);
		lrg_aim_kick (&a, &gun, &body, NAN);
		g_assert_cmpmem (&a, sizeof a, &b, sizeof b);
	}
	g_assert_cmpuint (LRG_TYPE_AIM_STANCE, !=, 0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/aim/recoil", test_recoil);
	g_test_add_func ("/aim/sway", test_sway);
	return g_test_run ();
}
