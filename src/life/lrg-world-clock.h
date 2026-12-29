/* lrg-world-clock.h - what day and hour it is in the game
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Whole microseconds since midnight of the first of January of the year 0: they add up to
 * the same however the time was cut into steps, on every machine.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

#define LRG_TYPE_WORLD_CLOCK (lrg_world_clock_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWorldClock, lrg_world_clock, LRG, WORLD_CLOCK, GObject)

/**
 * LRG_WORLD_CLOCK_DAY:
 *
 * Seconds of a day of the game.
 *
 * Since: 0.43
 */
#define LRG_WORLD_CLOCK_DAY (86400.0)

/**
 * LRG_WORLD_CLOCK_MOST_YEARS:
 *
 * The last year that a clock can show.
 *
 * Since: 0.43
 */
#define LRG_WORLD_CLOCK_MOST_YEARS (100000)

/**
 * lrg_world_clock_new:
 *
 * A clock at eight in the morning of the first of May of the year 1, a day of which
 * takes twenty minutes.  It has the calendar that we have, leap years and all.
 *
 * It is an #LrgSimStateful and an #LrgSaveable: date, speed and pause are its state, the
 * calendar is not.
 *
 * Returns: (transfer full): a new #LrgWorldClock
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgWorldClock * lrg_world_clock_new (void);

/**
 * lrg_world_clock_set_calendar:
 * @self: an #LrgWorldClock
 * @days: (nullable) (array length=n_months): how many days each month has, 1 to 1000;
 *   %NULL for our own calendar
 * @n_months: how many months there are, 1 to 100, with 1000 days or fewer together
 * @error: (nullable): return location for a #GError
 *
 * Gives the world a calendar of its own, say four months of 28 days.  Such a year has no
 * leap days.  The date stays what it is as far as the new calendar has it: the day of the
 * thirtieth of a month that has 28 now is the twenty-eighth.
 *
 * Returns: %TRUE, or %FALSE with %G_IO_ERROR_INVALID_ARGUMENT for no calendar
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world_clock_set_calendar (LrgWorldClock  *self,
                                       const guint    *days,
                                       guint           n_months,
                                       GError        **error);

/**
 * lrg_world_clock_get_days_in_month:
 * @self: an #LrgWorldClock
 * @year: 0 or later
 * @month: from 1 on
 *
 * Returns: how many days it has, 0 for a month that there is not
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_world_clock_get_days_in_month (LrgWorldClock *self,
                                         guint          year,
                                         guint          month);

/**
 * lrg_world_clock_get_days_in_year:
 * @self: an #LrgWorldClock
 * @year: 0 or later
 *
 * Returns: how many days it has
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_world_clock_get_days_in_year (LrgWorldClock *self,
                                        guint          year);

/**
 * lrg_world_clock_set_date:
 * @self: an #LrgWorldClock
 * @year: 0 to %LRG_WORLD_CLOCK_MOST_YEARS
 * @month: from 1 on
 * @day: of the month, from 1 on
 * @hours: of the day, 0 to below 24
 *
 * Puts the clock.  #LrgWorldClock::jumped tells of it.
 *
 * Returns: %FALSE for a date that there is not; nothing changes then
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world_clock_set_date (LrgWorldClock *self,
                                   guint          year,
                                   guint          month,
                                   guint          day,
                                   gdouble        hours);

/**
 * lrg_world_clock_get_date:
 * @self: an #LrgWorldClock
 * @out_year: (out) (optional): the year
 * @out_month: (out) (optional): the month, from 1 on
 * @out_day: (out) (optional): the day of the month, from 1 on
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_world_clock_get_date (LrgWorldClock *self,
                               guint         *out_year,
                               guint         *out_month,
                               guint         *out_day);

/**
 * lrg_world_clock_get_hours:
 * @self: an #LrgWorldClock
 *
 * Returns: the time of the day, 0 to below 24
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_world_clock_get_hours (LrgWorldClock *self);

/**
 * lrg_world_clock_get_day_number:
 * @self: an #LrgWorldClock
 *
 * Returns: how many days went by since the first of January of the year 0
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gint64 lrg_world_clock_get_day_number (LrgWorldClock *self);

/**
 * lrg_world_clock_get_weekday:
 * @self: an #LrgWorldClock
 *
 * The first of January of the year 0 is a Saturday, as in our calendar if it had gone on
 * backward.
 *
 * Returns: %G_DATE_MONDAY to %G_DATE_SUNDAY, 1 to 7
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_world_clock_get_weekday (LrgWorldClock *self);

/**
 * lrg_world_clock_get_year_share:
 * @self: an #LrgWorldClock
 *
 * Returns: how much of the year is over, 0 to below 1; seasons go by it, whatever the
 *   calendar
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_world_clock_get_year_share (LrgWorldClock *self);

/**
 * lrg_world_clock_get_ticks:
 * @self: an #LrgWorldClock
 *
 * Returns: microseconds of the game since midnight of the first of January of the year 0
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gint64 lrg_world_clock_get_ticks (LrgWorldClock *self);

/**
 * lrg_world_clock_set_day_length:
 * @self: an #LrgWorldClock
 * @seconds: that a day of the game takes, more than 0; 86400 for real time
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_world_clock_set_day_length (LrgWorldClock *self,
                                     gdouble        seconds);

/**
 * lrg_world_clock_get_day_length:
 * @self: an #LrgWorldClock
 *
 * Returns: seconds that a day of the game takes
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_world_clock_get_day_length (LrgWorldClock *self);

/**
 * lrg_world_clock_set_paused:
 * @self: an #LrgWorldClock
 * @paused: whether it stands
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_world_clock_set_paused (LrgWorldClock *self,
                                 gboolean       paused);

/**
 * lrg_world_clock_get_paused:
 * @self: an #LrgWorldClock
 *
 * Returns: whether it stands
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world_clock_get_paused (LrgWorldClock *self);

/**
 * lrg_world_clock_advance:
 * @self: an #LrgWorldClock
 * @seconds: that went by for the player, 0 or more
 *
 * Lets time go by.  #LrgWorldClock::hour-struck and #LrgWorldClock::day-began come for each
 * hour and day on the way, in their order.
 *
 * Returns: how many seconds of the game went by
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_world_clock_advance (LrgWorldClock *self,
                                 gdouble        seconds);

/**
 * lrg_world_clock_skip:
 * @self: an #LrgWorldClock
 * @seconds: of the game, 0 or more
 *
 * Goes ahead at once, as after a night's sleep: no hour strikes, but
 * #LrgWorldClock::jumped says how far it was.  A clock that stands can be put ahead too.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_world_clock_skip (LrgWorldClock *self,
                           gdouble        seconds);

G_END_DECLS
