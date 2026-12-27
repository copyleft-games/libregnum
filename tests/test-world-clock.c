/* test-world-clock.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <libregnum.h>
#include <math.h>

/* Every day of 1200 years as GDate has it. */
static void
test_calendar (void)
{
	g_autoptr(LrgWorldClock) clock = lrg_world_clock_new ();
	g_autoptr(GDate)         date = g_date_new_dmy (1, G_DATE_JANUARY, 1);
	guint                    n;

	g_assert_true (lrg_world_clock_set_date (clock, 1, 1, 1, 12.0));
	for (n = 0; n < 1200 * 366; n++)
	{
		guint year, month, day;

		lrg_world_clock_get_date (clock, &year, &month, &day);
		if (day != g_date_get_day (date) || month != g_date_get_month (date) || year != g_date_get_year (date))
			g_error ("day %u is %u-%u-%u, not %u-%u-%u", n, year, month, day, g_date_get_year (date), g_date_get_month (date), g_date_get_day (date));
		g_assert_cmpuint (lrg_world_clock_get_weekday (clock), ==, g_date_get_weekday (date));
		g_assert_cmpint (lrg_world_clock_get_day_number (clock), ==, 366 + n);
		if (n % 97 == 0)
		{
			g_autoptr(LrgWorldClock) other = lrg_world_clock_new ();

			g_assert_true (lrg_world_clock_set_date (other, year, month, day, 12.0));
			g_assert_cmpint (lrg_world_clock_get_ticks (other), ==, lrg_world_clock_get_ticks (clock));
			g_assert_cmpuint (lrg_world_clock_get_days_in_month (clock, year, month), ==, g_date_get_days_in_month (month, year));
			g_assert_cmpuint (lrg_world_clock_get_days_in_year (clock, year), ==, g_date_is_leap_year (year) ? 366 : 365);
		}
		lrg_world_clock_skip (clock, LRG_WORLD_CLOCK_DAY);
		g_date_add_days (date, 1);
	}
}

static void
test_begins (void)
{
	g_autoptr(LrgWorldClock) clock = lrg_world_clock_new ();
	guint                    year, month, day;

	lrg_world_clock_get_date (clock, &year, &month, &day);
	g_assert_cmpuint (year, ==, 1);
	g_assert_cmpuint (month, ==, 5);
	g_assert_cmpuint (day, ==, 1);
	g_assert_cmpfloat (lrg_world_clock_get_hours (clock), ==, 8.0);
	g_assert_cmpfloat (lrg_world_clock_get_day_length (clock), ==, 1200.0);
	g_assert_false (lrg_world_clock_get_paused (clock));
	/* the very first day there is */
	g_assert_true (lrg_world_clock_set_date (clock, 0, 1, 1, 0.0));
	g_assert_cmpint (lrg_world_clock_get_ticks (clock), ==, 0);
	g_assert_cmpuint (lrg_world_clock_get_weekday (clock), ==, G_DATE_SATURDAY);
	g_assert_cmpfloat (lrg_world_clock_get_year_share (clock), ==, 0.0);
	/* no such day, and nothing changed */
	g_assert_false (lrg_world_clock_set_date (clock, 1, 2, 29, 0.0));
	g_assert_false (lrg_world_clock_set_date (clock, 1, 13, 1, 0.0));
	g_assert_false (lrg_world_clock_set_date (clock, 1, 0, 1, 0.0));
	g_assert_false (lrg_world_clock_set_date (clock, 1, 1, 0, 0.0));
	g_assert_false (lrg_world_clock_set_date (clock, 1, 1, 1, 24.0));
	g_assert_false (lrg_world_clock_set_date (clock, 1, 1, 1, NAN));
	g_assert_false (lrg_world_clock_set_date (clock, LRG_WORLD_CLOCK_MOST_YEARS + 1, 1, 1, 0.0));
	g_assert_cmpint (lrg_world_clock_get_ticks (clock), ==, 0);
	/* the leap day */
	g_assert_true (lrg_world_clock_set_date (clock, 4, 2, 29, 23.9999999999999));
	lrg_world_clock_get_date (clock, NULL, &month, &day);
	g_assert_cmpuint (month, ==, 2);
	g_assert_cmpuint (day, ==, 29);
	g_assert_cmpfloat (lrg_world_clock_get_hours (clock), <, 24.0);
}

typedef struct
{
	GString *what;
	gdouble  jumped;
	guint    jumps;
} Heard;

static void
on_hour (LrgWorldClock *clock,
         guint          hour,
         gpointer       user_data)
{
	g_assert_cmpfloat (lrg_world_clock_get_hours (clock), ==, (gdouble) hour);
	g_string_append_printf (((Heard *) user_data)->what, " %u", hour);
}

static void
on_day (LrgWorldClock *clock,
        gpointer       user_data)
{
	g_assert_cmpfloat (lrg_world_clock_get_hours (clock), ==, 0.0);
	g_string_append (((Heard *) user_data)->what, " day");
}

static void
on_jumped (LrgWorldClock *clock,
           gdouble        seconds,
           gpointer       user_data)
{
	(void) clock;
	((Heard *) user_data)->jumped = seconds;
	((Heard *) user_data)->jumps++;
}

static void
on_day_go_back (LrgWorldClock *clock,
                gpointer       user_data)
{
	(void) user_data;
	(void) lrg_world_clock_set_date (clock, 1, 1, 1, 6.0);
}

static void
test_signals (void)
{
	g_autoptr(LrgWorldClock) clock = lrg_world_clock_new ();
	Heard                    heard = { NULL, 0.0, 0 };

	heard.what = g_string_new (NULL);
	g_assert_true (lrg_world_clock_set_date (clock, 1, 12, 31, 21.5));
	g_signal_connect (clock, "hour-struck", G_CALLBACK (on_hour), &heard);
	g_signal_connect (clock, "day-began", G_CALLBACK (on_day), &heard);
	g_signal_connect (clock, "jumped", G_CALLBACK (on_jumped), &heard);
	/* four hours of a day of 24 seconds */
	lrg_world_clock_set_day_length (clock, 24.0);
	g_assert_cmpfloat_with_epsilon (lrg_world_clock_advance (clock, 4.0), 4.0 * 3600.0, 1e-5);
	g_assert_cmpstr (heard.what->str, ==, " 22 23 day 0 1");
	g_assert_cmpuint (heard.jumps, ==, 0);
	/* it stands: nothing but a jump moves it */
	g_string_truncate (heard.what, 0);
	lrg_world_clock_set_paused (clock, TRUE);
	g_assert_cmpfloat (lrg_world_clock_advance (clock, 100.0), ==, 0.0);
	lrg_world_clock_skip (clock, 7200.0);
	g_assert_cmpfloat (heard.jumped, ==, 7200.0);
	g_assert_cmpstr (heard.what->str, ==, "");
	g_assert_cmpfloat_with_epsilon (lrg_world_clock_get_hours (clock), 3.5, 1e-9);
	/* put back is less than nothing */
	g_assert_true (lrg_world_clock_set_date (clock, 1, 12, 31, 3.5));
	g_assert_cmpfloat_with_epsilon (heard.jumped, -86400.0, 1e-5);
	/* a day that a handler begins anew goes on where that put it */
	lrg_world_clock_set_paused (clock, FALSE);
	g_signal_connect (clock, "day-began", G_CALLBACK (on_day_go_back), NULL);
	(void) lrg_world_clock_advance (clock, 48.0);
	g_assert_cmpfloat (lrg_world_clock_get_hours (clock), ==, 6.0);
	g_assert_cmpint (lrg_world_clock_get_day_number (clock), ==, 366);
	g_string_free (heard.what, TRUE);
}

/* Cut into steps of any size, it is the same hour in the end, within a microsecond; and cut
 * the same way it is the same to the bit. */
static void
test_steps (void)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (43);
	guint            round;

	for (round = 0; round < 1000; round++)
	{
		g_autoptr(LrgWorldClock) once = lrg_world_clock_new ();
		g_autoptr(LrgWorldClock) many = lrg_world_clock_new ();
		const gdouble            length = g_rand_double_range (rand, 1.0, 1e5);
		const guint              n = (guint) g_rand_int_range (rand, 1, 300);
		gdouble                  sum = 0.0;
		guint                    i;

		lrg_world_clock_set_day_length (once, length);
		lrg_world_clock_set_day_length (many, length);
		for (i = 0; i < n; i++)
		{
			const gdouble dt = g_rand_double (rand) * 0.1;

			sum += dt;
			(void) lrg_world_clock_advance (many, dt);
		}
		(void) lrg_world_clock_advance (once, sum);
		g_assert_cmpint (ABS (lrg_world_clock_get_ticks (once) - lrg_world_clock_get_ticks (many)), <=, 1);
	}
}

static void
test_own_calendar (void)
{
	static const guint       seasons[] = { 28, 28, 28, 28 };
	static const guint       bad[] = { 28, 0 };
	g_autoptr(LrgWorldClock) clock = lrg_world_clock_new ();
	g_autoptr(GError)        error = NULL;
	guint                    year, month, day;

	g_assert_true (lrg_world_clock_set_date (clock, 3, 11, 30, 7.0));
	g_assert_true (lrg_world_clock_set_calendar (clock, seasons, G_N_ELEMENTS (seasons), &error));
	g_assert_no_error (error);
	lrg_world_clock_get_date (clock, &year, &month, &day);
	g_assert_cmpuint (year, ==, 3);
	g_assert_cmpuint (month, ==, 4);
	g_assert_cmpuint (day, ==, 28);
	g_assert_cmpfloat (lrg_world_clock_get_hours (clock), ==, 7.0);
	g_assert_cmpuint (lrg_world_clock_get_days_in_year (clock, 4), ==, 112);
	g_assert_cmpuint (lrg_world_clock_get_days_in_month (clock, 4, 5), ==, 0);
	lrg_world_clock_skip (clock, LRG_WORLD_CLOCK_DAY);
	lrg_world_clock_get_date (clock, &year, &month, &day);
	g_assert_cmpuint (year, ==, 4);
	g_assert_cmpuint (month, ==, 1);
	g_assert_cmpuint (day, ==, 1);
	lrg_world_clock_skip (clock, 56.0 * LRG_WORLD_CLOCK_DAY - 7.0 * 3600.0);
	g_assert_cmpfloat_with_epsilon (lrg_world_clock_get_year_share (clock), 0.5, 1e-12);

	g_assert_false (lrg_world_clock_set_calendar (clock, bad, 2, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_false (lrg_world_clock_set_calendar (clock, seasons, 0, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_false (lrg_world_clock_set_calendar (clock, seasons, 101, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_assert_cmpuint (lrg_world_clock_get_days_in_year (clock, 4), ==, 112);
	/* and ours again */
	g_assert_true (lrg_world_clock_set_calendar (clock, NULL, 0, NULL));
	g_assert_cmpuint (lrg_world_clock_get_days_in_year (clock, 4), ==, 366);
}

/* The longest year there is still ends within what the clock can count. */
static void
test_long_year (void)
{
	g_autoptr(LrgWorldClock) clock = lrg_world_clock_new ();
	g_autoptr(GError)        error = NULL;
	guint                    months[11];
	guint                    year, month, day;
	guint                    i;

	for (i = 0; i < G_N_ELEMENTS (months); i++)
		months[i] = 100;
	g_assert_false (lrg_world_clock_set_calendar (clock, months, 11, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_true (lrg_world_clock_set_calendar (clock, months, 10, &error));
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_world_clock_advance (clock, 1.0), >, 0.0);
	g_assert_true (lrg_world_clock_set_date (clock, LRG_WORLD_CLOCK_MOST_YEARS, 10, 100, 23.0));
	g_assert_cmpint (lrg_world_clock_get_ticks (clock), >, 0);
	lrg_world_clock_skip (clock, 10.0 * LRG_WORLD_CLOCK_DAY);
	lrg_world_clock_get_date (clock, &year, &month, &day);
	g_assert_cmpuint (year, ==, LRG_WORLD_CLOCK_MOST_YEARS);
	g_assert_cmpuint (month, ==, 10);
	g_assert_cmpuint (day, ==, 100);
}

/* At the end of all time it stands. */
static void
test_end (void)
{
	g_autoptr(LrgWorldClock) clock = lrg_world_clock_new ();
	guint                    year;

	g_assert_true (lrg_world_clock_set_date (clock, LRG_WORLD_CLOCK_MOST_YEARS, 12, 31, 23.0));
	(void) lrg_world_clock_advance (clock, 1e6);
	lrg_world_clock_get_date (clock, &year, NULL, NULL);
	g_assert_cmpuint (year, ==, LRG_WORLD_CLOCK_MOST_YEARS);
	g_assert_cmpfloat (lrg_world_clock_get_hours (clock), >, 23.99);
	lrg_world_clock_skip (clock, 1e300);
	lrg_world_clock_get_date (clock, &year, NULL, NULL);
	g_assert_cmpuint (year, ==, LRG_WORLD_CLOCK_MOST_YEARS);
}

static void
test_saved (void)
{
	g_autoptr(LrgWorldClock)  clock = lrg_world_clock_new ();
	g_autoptr(LrgWorldClock)  other = lrg_world_clock_new ();
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) again = lrg_state_buffer_new ();
	g_autoptr(LrgSaveContext) save = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) load = NULL;
	g_autoptr(LrgWorldClock)  third = lrg_world_clock_new ();
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	const guint8             *bytes;
	gsize                     size;
	guint                     i;

	lrg_world_clock_set_day_length (clock, 777.7);
	(void) lrg_world_clock_advance (clock, 123.456789);
	lrg_world_clock_set_paused (clock, TRUE);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (clock), buffer);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), buffer, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_world_clock_get_paused (other));
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (other), again);
	g_assert_cmpuint (lrg_state_buffer_checksum (buffer), ==, lrg_state_buffer_checksum (again));

	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (clock), save, &error));
	text = lrg_save_context_to_string (save, &error);
	g_assert_no_error (error);
	load = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (third), load, &error));
	g_assert_no_error (error);
	g_assert_cmpint (lrg_world_clock_get_ticks (third), ==, lrg_world_clock_get_ticks (clock));
	g_assert_cmpfloat (lrg_world_clock_get_day_length (third), ==, 777.7);

	/* cut off anywhere it is refused, and the clock goes on as it was */
	bytes = lrg_state_buffer_get_data (buffer, &size);
	for (i = 0; i < size; i++)
	{
		g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_data (bytes, i);

		g_clear_error (&error);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), cut, &error));
		g_assert_nonnull (error);
		g_assert_cmpint (lrg_world_clock_get_ticks (other), ==, lrg_world_clock_get_ticks (clock));
	}
	/* a time that there is not */
	lrg_state_buffer_reset (again);
	lrg_state_buffer_write_uint32 (again, 1);
	lrg_state_buffer_write_int64 (again, -1);
	lrg_state_buffer_write_double (again, 0.0);
	lrg_state_buffer_write_double (again, 1200.0);
	lrg_state_buffer_write_boolean (again, FALSE);
	g_clear_error (&error);
	g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), again, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/world-clock/calendar", test_calendar);
	g_test_add_func ("/world-clock/begins", test_begins);
	g_test_add_func ("/world-clock/signals", test_signals);
	g_test_add_func ("/world-clock/steps", test_steps);
	g_test_add_func ("/world-clock/own-calendar", test_own_calendar);
	g_test_add_func ("/world-clock/long-year", test_long_year);
	g_test_add_func ("/world-clock/end", test_end);
	g_test_add_func ("/world-clock/saved", test_saved);
	return g_test_run ();
}
