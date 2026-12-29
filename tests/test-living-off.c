/* test-living-off.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Nobody braces, stumbles or gets up until somebody switches it on: ragdolls and people
 * whose strength goes fall as they fell before, to the last bit.
 */

#include "lrg-living-scene.h"

/* what the library of 10dd5490 gives, built from the same file with the same compiler */
static const gchar ragdolls_before[] = "c16397e4dafbb74a9770b6ea2334b2f4e11c5daa80a168c2eda38cf1c5e36360";
static const gchar person_before[] = "78e7e5bdb1ae249d8c24b0b6d861f26c2a360af1bcac7d1908287d55cfa5cf8d";

static void
is_as_before (gchar       *now,
              const gchar *before)
{
#ifdef __x86_64__
	g_assert_cmpstr (now, ==, before);
#else
	(void) before;
	g_test_skip ("the sums are those of x86-64: other processors have other last digits in the oldest parts");
#endif
	g_free (now);
}

static void
test_before (void)
{
	is_as_before (living_sum_ragdolls (), ragdolls_before);
	is_as_before (living_sum_person (NULL), person_before);
}

static void
add_living (LrgWorld3D  *world,
            LrgEntity3D *entity)
{
	g_autoptr(LrgLivingComponent) living = lrg_living_component_new ();

	(void) world;
	lrg_entity3d_add_component (entity, LRG_COMPONENT (living));
}

/* somebody who has the component, in a level that does not switch it on */
static void
test_switched_off (void)
{
	is_as_before (living_sum_person (add_living), person_before);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/living-off/before", test_before);
	g_test_add_func ("/living-off/switched-off", test_switched_off);
	return g_test_run ();
}
