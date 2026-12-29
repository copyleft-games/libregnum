/* lrg-routine.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What somebody does all day: hours, tasks and places, by the kind of day, and how urgent
 * something else has to be before it is dropped for that.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "lrg-life.h"
#include "lrg-world-clock.h"

G_BEGIN_DECLS

/**
 * LrgRoutineError:
 * @LRG_ROUTINE_ERROR_FILE: a file cannot be read or is no routine
 * @LRG_ROUTINE_ERROR_VALUE: an hour, a day, a need or a number that there is not
 *
 * Since: 0.43
 */
typedef enum
{
	LRG_ROUTINE_ERROR_FILE,
	LRG_ROUTINE_ERROR_VALUE
} LrgRoutineError;

#define LRG_ROUTINE_ERROR (lrg_routine_error_quark ())
#define LRG_TYPE_ROUTINE_ERROR (lrg_routine_error_get_type ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_routine_error_quark (void);
LRG_AVAILABLE_IN_ALL
GType lrg_routine_error_get_type (void) G_GNUC_CONST;

typedef struct _LrgRoutineHour LrgRoutineHour;

/**
 * LrgRoutineHour:
 * @at: from which hour of the day on, 0 to below 24
 * @task: what is done: "sleep", "eat", "drink", "shelter", "free", or a word of the game's
 *   own, which is work
 * @place: (nullable): the kind of place that it is done at; %NULL for the usual one: "bed",
 *   something it eats, "water", "shelter" and "work"
 * @dry: whether it is dropped while it rains
 *
 * One line of a plan.  It holds until the next one, also over midnight.
 *
 * Since: 0.43
 */
struct _LrgRoutineHour
{
	gdouble      at;
	const gchar *task;
	const gchar *place;
	gboolean     dry;
};

#define LRG_TYPE_ROUTINE (lrg_routine_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgRoutine, lrg_routine, LRG, ROUTINE, GObject)

/**
 * lrg_routine_new:
 * @name: what it is called, as "baker"
 *
 * Returns: (transfer full): a routine of nothing at all
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgRoutine * lrg_routine_new (const gchar *name);

/**
 * lrg_routine_new_from_data:
 * @data: the text of a .routine.yaml file
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): a new #LrgRoutine, or %NULL with %LRG_ROUTINE_ERROR
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgRoutine * lrg_routine_new_from_data (const gchar  *data,
                                        GError      **error);

/**
 * lrg_routine_new_from_file:
 * @path: a .routine.yaml file
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): a new #LrgRoutine, or %NULL with %LRG_ROUTINE_ERROR
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgRoutine * lrg_routine_new_from_file (const gchar  *path,
                                        GError      **error);

/**
 * lrg_routine_new_named:
 * @name: what it is called: "baker"
 * @error: (nullable): return location for a #GError
 *
 * Reads NAME.routine.yaml from the first folder that has it: those of the environment
 * variable `LRG_ROUTINE_PATH`, `libregnum/routines` of the user's data, `routines` or
 * `data/routines` beside the program, and the installed one.
 *
 * Returns: (transfer full) (nullable): a new #LrgRoutine, or %NULL with
 *   %LRG_ROUTINE_ERROR
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgRoutine * lrg_routine_new_named (const gchar  *name,
                                    GError      **error);

/**
 * lrg_routine_to_data:
 * @self: an #LrgRoutine
 *
 * Returns: (transfer full): what lrg_routine_new_from_data() reads back
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_routine_to_data (LrgRoutine *self);

/**
 * lrg_routine_get_name:
 * @self: an #LrgRoutine
 *
 * Returns: (transfer none): what it is called
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_routine_get_name (LrgRoutine *self);

/**
 * lrg_routine_set_break:
 * @self: an #LrgRoutine
 * @need: any but %LRG_LIFE_NEED_SAFETY, for which everything is dropped, and
 *   %LRG_LIFE_NEED_DUTY
 * @above: how urgent it has to be, 0 to 1; 1 for never
 *
 * For what the routine is broken off.  When the need is stilled it goes on with what is due
 * then.
 *
 * Returns: %FALSE for another need or number
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_routine_set_break (LrgRoutine  *self,
                                LrgLifeNeed  need,
                                gdouble      above);

/**
 * lrg_routine_get_break:
 * @self: an #LrgRoutine
 * @need: an #LrgLifeNeed
 *
 * Returns: how urgent it has to be
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_routine_get_break (LrgRoutine  *self,
                               LrgLifeNeed  need);

/**
 * lrg_routine_add_plan:
 * @self: an #LrgRoutine
 * @days: (nullable) (array zero-terminated=1): "mon" to "sun" and dates as "12-25"; %NULL
 *   for every day
 * @error: (nullable): return location for a #GError
 *
 * Of several plans the first that has the day counts, so the one for every day comes last.
 *
 * Returns: %FALSE with %LRG_ROUTINE_ERROR_VALUE for a day that there is not
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_routine_add_plan (LrgRoutine          *self,
                               const gchar * const *days,
                               GError             **error);

/**
 * lrg_routine_add_hour:
 * @self: an #LrgRoutine with a plan
 * @hour: what is done from when on
 * @error: (nullable): return location for a #GError
 *
 * Adds to the plan that was added last.  They may come in any order.
 *
 * Returns: %FALSE with %LRG_ROUTINE_ERROR_VALUE for no hour of the day, one that is taken,
 *   or no task
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_routine_add_hour (LrgRoutine            *self,
                               const LrgRoutineHour  *hour,
                               GError               **error);

/**
 * lrg_routine_look_up:
 * @self: an #LrgRoutine
 * @clock: what time it is
 * @out: (out caller-allocates): what is due; its texts are good as long as the routine
 *
 * Before the first line of a day the last one of the days before still holds.
 *
 * Returns: %FALSE when nothing is
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_routine_look_up (LrgRoutine     *self,
                              LrgWorldClock  *clock,
                              LrgRoutineHour *out);

G_END_DECLS
