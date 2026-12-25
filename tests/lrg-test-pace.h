/* lrg-test-pace.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How fast this machine is just now, for tests that have to say that something
 * does not take too long: a slow machine, a sanitizer and a machine that has
 * other work are no faults of what is tested.
 */

#pragma once

#include <glib.h>

/* Milliseconds for a fixed piece of arithmetic, at best of some tries: 0.5 on a
 * laptop of 2026.  Multiply what is allowed with it, and take the best of some
 * tries of what is measured too. */
G_GNUC_UNUSED static gdouble
lrg_test_pace (void)
{
	gdouble best = G_MAXDOUBLE;
	guint   turn;

	for (turn = 0; turn < 9; turn++)
	{
		const gint64     start = g_get_monotonic_time ();
		volatile gdouble x = 1.0;        /* or a compiler sees that nobody asks */
		guint            i;

		for (i = 0; i < 250000; i++)
			x = x * 0.999999 + 1e-6;
		best = MIN (best, (gdouble) (g_get_monotonic_time () - start) * 1e-3);
	}
	return best;
}
