/* lrg-physics-check.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A number of the physics against a known one.  The check is part of a test; and
 * where LRG_PHYSICS_TABLE names a file it is also a line of a table there, which
 * "make physics" (build-aux/physics-suite.sh) prints and the documentation has.
 */

#pragma once

#include <glib.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>

/* @area: gas, wind, forces ...; @what: in a few words; @source: who says so;
 * @allowed: how far apart they may be, in @unit.  No tabs in any of them. */
static inline void
physics_note (const gchar *area,
              const gchar *what,
              const gchar *source,
              const gchar *unit,
              gdouble      expected,
              gdouble      measured,
              gdouble      allowed,
              gboolean     known)
{
	const gchar *path = g_getenv ("LRG_PHYSICS_TABLE");
	const gboolean good = fabs (measured - expected) <= allowed;

	g_test_message ("%s: %.5g %s, expected %.5g within %.3g (%s)", what, measured, unit, expected, allowed, source);
	if (path != NULL)
	{
		FILE *file = fopen (path, "a");

		if (file != NULL)
		{
			fprintf (file, "%s\t%s\t%s\t%s\t%.6g\t%.6g\t%.6g\t%s\n", area, what, source, unit, expected, measured, allowed, good ? "ok" : known ? "known" : "WRONG");
			fclose (file);
		}
	}
}

/* Words with numbers in them for @what; good until the next call. */
G_GNUC_PRINTF (1, 2) G_GNUC_UNUSED static const gchar *
physics_words (const gchar *format,
               ...)
{
	static gchar words[160];
	va_list      args;

	va_start (args, format);
	g_vsnprintf (words, sizeof words, format, args);
	va_end (args);
	return words;
}

#define physics_check(area, what, source, unit, expected, measured, allowed) \
	G_STMT_START { \
		const gdouble physics_expected = (expected); \
		const gdouble physics_measured = (measured); \
		const gdouble physics_allowed = (allowed); \
		physics_note (area, what, source, unit, physics_expected, physics_measured, physics_allowed, FALSE); \
		g_assert_cmpfloat (fabs (physics_measured - physics_expected), <=, physics_allowed); \
	} G_STMT_END

/* A number that is known to be further off than its source allows: the table shows it as
 * that.  It must stay within @most of it, and when it comes within @allowed this has to
 * become a physics_check() again. */
#define physics_off(area, what, source, unit, expected, measured, allowed, most) \
	G_STMT_START { \
		const gdouble physics_expected = (expected); \
		const gdouble physics_measured = (measured); \
		physics_note (area, what, source, unit, physics_expected, physics_measured, (allowed), TRUE); \
		g_assert_cmpfloat (fabs (physics_measured - physics_expected), >, (allowed)); \
		g_assert_cmpfloat (fabs (physics_measured - physics_expected), <=, (most)); \
	} G_STMT_END
