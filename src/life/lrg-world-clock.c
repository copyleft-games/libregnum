/* lrg-world-clock.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The number of the day says all: year and month are worked out of it.
 */

#include "config.h"

#include <gio/gio.h>
#include <math.h>
#include <string.h>

#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "lrg-world-clock.h"
#include "lrg-life-private.h"

#define SECOND        G_GINT64_CONSTANT (1000000)
#define HOUR          (3600 * SECOND)
#define DAY           (24 * HOUR)
#define LAST_YEAR     LRG_WORLD_CLOCK_MOST_YEARS
#define MOST_MONTHS   100u
#define MOST_DAYS     1000u                   /* in a year of one's own */
#define STATE_VERSION 1u

struct _LrgWorldClock
{
	GObject  parent_instance;

	gint64   ticks;
	gdouble  rest;          /* of a microsecond, 0 to below 1 */
	gdouble  day_length;
	gboolean paused;
	guint    months[MOST_MONTHS];
	guint    n_months;      /* 0: ours */
	guint    year_days;
};

enum
{
	PROP_0,
	PROP_DAY_LENGTH,
	PROP_PAUSED,
	N_PROPS
};

enum
{
	HOUR_STRUCK,
	DAY_BEGAN,
	JUMPED,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

static void lrg_world_clock_saveable_init (LrgSaveableInterface *iface);
static void lrg_world_clock_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgWorldClock, lrg_world_clock, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_world_clock_saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_world_clock_stateful_init))

/* ==========================================================================
 * The calendar
 * ========================================================================== */

static gboolean
is_leap (gint64 year)
{
	return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

/* Days before the first of January of @year; the year 0 is a leap year. */
static gint64
days_before (LrgWorldClock *self,
             gint64         year)
{
	if (self->n_months != 0)
		return year * (gint64) self->year_days;
	return year == 0 ? 0 : year * 365 + (year - 1) / 4 - (year - 1) / 100 + (year - 1) / 400 + 1;
}

static guint
days_in (LrgWorldClock *self,
         gint64         year,
         guint          month)
{
	static const guint8 ours[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

	if (month < 1 || month > (self->n_months != 0 ? self->n_months : 12u))
		return 0;
	if (self->n_months != 0)
		return self->months[month - 1];
	return ours[month - 1] + (month == 2 && is_leap (year) ? 1u : 0u);
}

/* The year of a day, and which day of it that is. */
static gint64
find_year (LrgWorldClock *self,
           gint64         day,
           guint         *out_of_year)
{
	gint64 year;

	if (self->n_months != 0)
		year = day / (gint64) self->year_days;
	else
	{
		/* at most one off, as 400 years have 146097 days */
		year = day * 400 / 146097;
		while (days_before (self, year + 1) <= day)
			year++;
		while (year > 0 && days_before (self, year) > day)
			year--;
	}
	*out_of_year = (guint) (day - days_before (self, year));
	return year;
}

static gint64
last_tick (LrgWorldClock *self)
{
	return days_before (self, LAST_YEAR + 1) * DAY - 1;
}

gboolean
lrg_world_clock_set_calendar (LrgWorldClock  *self,
                              const guint    *days,
                              guint           n_months,
                              GError        **error)
{
	guint  year, month, day, i;
	guint  sum = 0;
	gint64 of_day;

	g_return_val_if_fail (LRG_IS_WORLD_CLOCK (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (days != NULL)
	{
		if (n_months < 1 || n_months > MOST_MONTHS)
		{
			g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "a year has 1 to %u months, not %u", MOST_MONTHS, n_months);
			return FALSE;
		}
		for (i = 0; i < n_months; i++)
		{
			if (days[i] < 1 || days[i] > 1000)
			{
				g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "month %u has %u days; 1 to 1000 are possible", i + 1, days[i]);
				return FALSE;
			}
			sum += days[i];
		}
		/* all of them have to fit into 64 bits of microseconds */
		if (sum > MOST_DAYS)
		{
			g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "a year has at most %u days, not %u", MOST_DAYS, sum);
			return FALSE;
		}
	}
	lrg_world_clock_get_date (self, &year, &month, &day);
	of_day = self->ticks % DAY;
	self->n_months = days != NULL ? n_months : 0;
	self->year_days = sum;
	if (days != NULL)
		memcpy (self->months, days, n_months * sizeof *days);
	month = MIN (month, days != NULL ? n_months : 12u);
	day = MIN (day, days_in (self, year, month));
	self->ticks = (days_before (self, year) + day - 1) * DAY + of_day;
	for (i = 1; i < month; i++)
		self->ticks += (gint64) days_in (self, year, i) * DAY;
	return TRUE;
}

guint
lrg_world_clock_get_days_in_month (LrgWorldClock *self,
                                   guint          year,
                                   guint          month)
{
	g_return_val_if_fail (LRG_IS_WORLD_CLOCK (self), 0);
	return days_in (self, year, month);
}

guint
lrg_world_clock_get_days_in_year (LrgWorldClock *self,
                                  guint          year)
{
	g_return_val_if_fail (LRG_IS_WORLD_CLOCK (self), 0);
	return (guint) (days_before (self, (gint64) year + 1) - days_before (self, year));
}

/* ==========================================================================
 * Date and time
 * ========================================================================== */

gboolean
lrg_world_clock_set_date (LrgWorldClock *self,
                          guint          year,
                          guint          month,
                          guint          day,
                          gdouble        hours)
{
	gint64 days;
	gint64 was;
	guint  i;

	g_return_val_if_fail (LRG_IS_WORLD_CLOCK (self), FALSE);

	if (year > LAST_YEAR || day < 1 || day > days_in (self, year, month) || !(hours >= 0.0 && hours < 24.0))
		return FALSE;
	days = days_before (self, year) + day - 1;
	for (i = 1; i < month; i++)
		days += days_in (self, year, i);
	was = self->ticks;
	/* an hour just below 24 is not yet the next day */
	self->ticks = days * DAY + MIN ((gint64) floor (hours * (gdouble) HOUR + 0.5), DAY - 1);
	self->rest = 0.0;
	g_signal_emit (self, signals[JUMPED], 0, (gdouble) (self->ticks - was) / (gdouble) SECOND);
	return TRUE;
}

void
lrg_world_clock_get_date (LrgWorldClock *self,
                          guint         *out_year,
                          guint         *out_month,
                          guint         *out_day)
{
	guint  day;
	guint  month = 1;
	gint64 year;

	g_return_if_fail (LRG_IS_WORLD_CLOCK (self));

	year = find_year (self, self->ticks / DAY, &day);
	while (day >= days_in (self, year, month))
		day -= days_in (self, year, month++);
	if (out_year != NULL)
		*out_year = (guint) year;
	if (out_month != NULL)
		*out_month = month;
	if (out_day != NULL)
		*out_day = day + 1;
}

gdouble
lrg_world_clock_get_hours (LrgWorldClock *self)
{
	g_return_val_if_fail (LRG_IS_WORLD_CLOCK (self), 0.0);
	return (gdouble) (self->ticks % DAY) / (gdouble) HOUR;
}

gint64
lrg_world_clock_get_day_number (LrgWorldClock *self)
{
	g_return_val_if_fail (LRG_IS_WORLD_CLOCK (self), 0);
	return self->ticks / DAY;
}

guint
lrg_world_clock_get_weekday (LrgWorldClock *self)
{
	g_return_val_if_fail (LRG_IS_WORLD_CLOCK (self), 1);
	return (guint) ((self->ticks / DAY + 5) % 7) + 1;
}

gdouble
_lrg_world_clock_find_year_share (LrgWorldClock *self,
                                  gint64         ticks,
                                  guint         *out_days)
{
	guint        day;
	const gint64 year = find_year (self, ticks / DAY, &day);

	*out_days = lrg_world_clock_get_days_in_year (self, (guint) year);
	return ((gdouble) day + (gdouble) (ticks % DAY) / (gdouble) DAY) / (gdouble) *out_days;
}

gdouble
lrg_world_clock_get_year_share (LrgWorldClock *self)
{
	guint days;

	g_return_val_if_fail (LRG_IS_WORLD_CLOCK (self), 0.0);

	return _lrg_world_clock_find_year_share (self, self->ticks, &days);
}

gint64
lrg_world_clock_get_ticks (LrgWorldClock *self)
{
	g_return_val_if_fail (LRG_IS_WORLD_CLOCK (self), 0);
	return self->ticks;
}

void
lrg_world_clock_set_day_length (LrgWorldClock *self,
                                gdouble        seconds)
{
	g_return_if_fail (LRG_IS_WORLD_CLOCK (self));
	g_return_if_fail (seconds >= 0.001 && seconds <= 1e9);

	if (self->day_length == seconds)
		return;
	self->day_length = seconds;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_DAY_LENGTH]);
}

gdouble
lrg_world_clock_get_day_length (LrgWorldClock *self)
{
	g_return_val_if_fail (LRG_IS_WORLD_CLOCK (self), 0.0);
	return self->day_length;
}

void
lrg_world_clock_set_paused (LrgWorldClock *self,
                            gboolean       paused)
{
	g_return_if_fail (LRG_IS_WORLD_CLOCK (self));

	if (self->paused == !!paused)
		return;
	self->paused = !!paused;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_PAUSED]);
}

gboolean
lrg_world_clock_get_paused (LrgWorldClock *self)
{
	g_return_val_if_fail (LRG_IS_WORLD_CLOCK (self), FALSE);
	return self->paused;
}

gdouble
lrg_world_clock_advance (LrgWorldClock *self,
                         gdouble        seconds)
{
	gdouble          way;
	gint64           end;
	gint64           was;

	g_return_val_if_fail (LRG_IS_WORLD_CLOCK (self), 0.0);
	g_return_val_if_fail (seconds >= 0.0, 0.0);

	if (self->paused || seconds == 0.0)
		return 0.0;
	way = self->rest + seconds * (gdouble) DAY / self->day_length;
	was = self->ticks;
	if (way >= (gdouble) (last_tick (self) - was))
	{
		end = last_tick (self);
		self->rest = 0.0;
	}
	else
	{
		end = was + (gint64) floor (way);
		self->rest = way - floor (way);
	}
	g_object_ref (self);
	/* one that is put by a handler goes on from there no further */
	while (self->ticks / HOUR < end / HOUR)
	{
		const gint64 hour = self->ticks / HOUR + 1;

		self->ticks = hour * HOUR;
		if (hour % 24 == 0)
			g_signal_emit (self, signals[DAY_BEGAN], 0);
		if (self->ticks == hour * HOUR)
			g_signal_emit (self, signals[HOUR_STRUCK], 0, (guint) (hour % 24));
		if (self->ticks != hour * HOUR)
		{
			end = self->ticks;
			was = end;
		}
	}
	self->ticks = end;
	g_object_unref (self);
	return (gdouble) (end - was) / (gdouble) SECOND;
}

void
lrg_world_clock_skip (LrgWorldClock *self,
                      gdouble        seconds)
{
	gint64 was;

	g_return_if_fail (LRG_IS_WORLD_CLOCK (self));
	g_return_if_fail (seconds >= 0.0);

	was = self->ticks;
	if (seconds * (gdouble) SECOND >= (gdouble) (last_tick (self) - was))
		self->ticks = last_tick (self);
	else
		self->ticks += (gint64) floor (seconds * (gdouble) SECOND + 0.5);
	g_signal_emit (self, signals[JUMPED], 0, (gdouble) (self->ticks - was) / (gdouble) SECOND);
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

static gboolean
is_sane (LrgWorldClock *self,
         gint64         ticks,
         gdouble        rest,
         gdouble        day_length)
{
	return ticks >= 0 && ticks <= last_tick (self) && rest >= 0.0 && rest < 1.0 && day_length >= 0.001 && day_length <= 1e9;
}

static const gchar *
lrg_world_clock_get_save_id (LrgSaveable *saveable)
{
	(void) saveable;
	return "world-clock";
}

static gboolean
lrg_world_clock_save (LrgSaveable     *saveable,
                      LrgSaveContext  *context,
                      GError         **error)
{
	LrgWorldClock *self = LRG_WORLD_CLOCK (saveable);

	(void) error;
	lrg_save_context_write_int (context, "ticks", self->ticks);
	lrg_save_context_write_double (context, "rest", self->rest);
	lrg_save_context_write_double (context, "day-length", self->day_length);
	lrg_save_context_write_boolean (context, "paused", self->paused);
	return TRUE;
}

static void
put (LrgWorldClock *self,
     gint64         ticks,
     gdouble        rest,
     gdouble        day_length,
     gboolean       paused)
{
	self->ticks = ticks;
	self->rest = rest;
	lrg_world_clock_set_day_length (self, day_length);
	lrg_world_clock_set_paused (self, paused);
}

static gboolean
lrg_world_clock_load (LrgSaveable     *saveable,
                      LrgSaveContext  *context,
                      GError         **error)
{
	LrgWorldClock *self = LRG_WORLD_CLOCK (saveable);
	const gint64   ticks = lrg_save_context_read_int (context, "ticks", self->ticks);
	const gdouble  rest = lrg_save_context_read_double (context, "rest", 0.0);
	const gdouble  length = lrg_save_context_read_double (context, "day-length", self->day_length);

	if (!is_sane (self, ticks, rest, length))
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "the saved clock shows no time that there is");
		return FALSE;
	}
	put (self, ticks, rest, length, lrg_save_context_read_boolean (context, "paused", self->paused));
	return TRUE;
}

static void
lrg_world_clock_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_world_clock_get_save_id;
	iface->save = lrg_world_clock_save;
	iface->load = lrg_world_clock_load;
}

static const gchar *
lrg_world_clock_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "world-clock";
}

static void
lrg_world_clock_save_state (LrgSimStateful *stateful,
                            LrgStateBuffer *buffer)
{
	LrgWorldClock *self = LRG_WORLD_CLOCK (stateful);

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_int64 (buffer, self->ticks);
	lrg_state_buffer_write_double (buffer, self->rest);
	lrg_state_buffer_write_double (buffer, self->day_length);
	lrg_state_buffer_write_boolean (buffer, self->paused);
}

static gboolean
lrg_world_clock_load_state (LrgSimStateful  *stateful,
                            LrgStateBuffer  *buffer,
                            GError         **error)
{
	LrgWorldClock *self = LRG_WORLD_CLOCK (stateful);
	const guint32  version = lrg_state_buffer_read_uint32 (buffer);
	const gint64   ticks = lrg_state_buffer_read_int64 (buffer);
	const gdouble  rest = lrg_state_buffer_read_double (buffer);
	const gdouble  length = lrg_state_buffer_read_double (buffer);
	const gboolean paused = lrg_state_buffer_read_boolean (buffer);

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION || !is_sane (self, ticks, rest, length))
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "this is no state of a clock");
		return FALSE;
	}
	put (self, ticks, rest, length, paused);
	return TRUE;
}

static void
lrg_world_clock_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_world_clock_get_state_id;
	iface->save_state = lrg_world_clock_save_state;
	iface->load_state = lrg_world_clock_load_state;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_world_clock_get_property (GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
	LrgWorldClock *self = LRG_WORLD_CLOCK (object);

	switch (prop_id)
	{
	case PROP_DAY_LENGTH: g_value_set_double (value, self->day_length); break;
	case PROP_PAUSED: g_value_set_boolean (value, self->paused); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); break;
	}
}

static void
lrg_world_clock_set_property (GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
	LrgWorldClock *self = LRG_WORLD_CLOCK (object);

	switch (prop_id)
	{
	case PROP_DAY_LENGTH: lrg_world_clock_set_day_length (self, g_value_get_double (value)); break;
	case PROP_PAUSED: lrg_world_clock_set_paused (self, g_value_get_boolean (value)); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); break;
	}
}

static void
lrg_world_clock_class_init (LrgWorldClockClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_world_clock_get_property;
	object_class->set_property = lrg_world_clock_set_property;

	/**
	 * LrgWorldClock:day-length:
	 *
	 * Seconds that a day of the game takes.
	 *
	 * Since: 0.43
	 */
	properties[PROP_DAY_LENGTH] = g_param_spec_double ("day-length", "Day length", "Seconds that a day of the game takes",
	                                                   0.001, 1e9, 1200.0, flags);
	/**
	 * LrgWorldClock:paused:
	 *
	 * Whether it stands.
	 *
	 * Since: 0.43
	 */
	properties[PROP_PAUSED] = g_param_spec_boolean ("paused", "Paused", "Whether it stands", FALSE, flags);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgWorldClock::hour-struck:
	 * @self: the clock
	 * @hour: 0 to 23
	 *
	 * An hour began as time went by.
	 *
	 * Since: 0.43
	 */
	signals[HOUR_STRUCK] = g_signal_new ("hour-struck", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                     G_TYPE_NONE, 1, G_TYPE_UINT);
	/**
	 * LrgWorldClock::day-began:
	 * @self: the clock
	 *
	 * It became midnight as time went by; it comes before that hour strikes.
	 *
	 * Since: 0.43
	 */
	signals[DAY_BEGAN] = g_signal_new ("day-began", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	/**
	 * LrgWorldClock::jumped:
	 * @self: the clock
	 * @seconds: of the game, below 0 when it was put back
	 *
	 * The clock was put, or time was skipped.
	 *
	 * Since: 0.43
	 */
	signals[JUMPED] = g_signal_new ("jumped", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                G_TYPE_NONE, 1, G_TYPE_DOUBLE);
}

static void
lrg_world_clock_init (LrgWorldClock *self)
{
	self->day_length = 1200.0;
	/* the first of May of the year 1, which has 120 days before it */
	self->ticks = (days_before (self, 1) + 120) * DAY + 8 * HOUR;
}

LrgWorldClock *
lrg_world_clock_new (void)
{
	return g_object_new (LRG_TYPE_WORLD_CLOCK, NULL);
}
