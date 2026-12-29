/* test-routine.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * People who keep hours: what is due when, what they drop it for, and what they do when the
 * bed is taken, the oven is gone or the door is locked.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>

static const gchar baker[] =
	"type: routine\n"
	"name: baker\n"
	"breaks: {food: 0.52, company: 0.9}\n"
	"plans:\n"
	"- days: [sun, 12-25, \"2-29\"]\n"
	"  hours:\n"
	"  - {at: \"08:00\", do: pray, place: church}\n"
	"  - {at: 10, do: free}\n"
	"- hours:\n"
	"  - {at: \"20:30\", do: sleep}\n"
	"  - {at: \"04:00\", do: bake, place: oven}\n"
	"  - {at: \"12:00\", do: sell, place: stall, dry: true}\n";

static LrgRoutine *
make_routine (const gchar *text)
{
	g_autoptr(GError) error = NULL;
	LrgRoutine       *routine = lrg_routine_new_from_data (text, &error);

	g_assert_no_error (error);
	return routine;
}

static const gchar *
look_up (LrgRoutine *routine,
         guint       year,
         guint       month,
         guint       day,
         gdouble     hours)
{
	g_autoptr(LrgWorldClock) clock = lrg_world_clock_new ();
	LrgRoutineHour           hour;

	g_assert_true (lrg_world_clock_set_date (clock, year, month, day, hours));
	return lrg_routine_look_up (routine, clock, &hour) ? hour.task : NULL;
}

/* 2026-06-14 is a Sunday. */
static void
test_days (void)
{
	g_autoptr(LrgRoutine)    routine = make_routine (baker);
	g_autoptr(LrgRoutine)    never = make_routine ("type: routine\nname: x\nplans: [{days: [mon], hours: []}]\n");
	g_autoptr(LrgRoutine)    weekly = make_routine ("type: routine\nname: x\nplans: [{days: [MON], hours: [{at: 9, do: a}]}]\n");
	g_autoptr(LrgWorldClock) odd = lrg_world_clock_new ();
	const guint              months[] = { 28, 28 };
	LrgRoutineHour           hour;

	g_assert_cmpstr (lrg_routine_get_name (routine), ==, "baker");
	g_assert_cmpstr (look_up (routine, 2026, 6, 15, 4.0), ==, "bake");
	g_assert_cmpstr (look_up (routine, 2026, 6, 15, 11.99), ==, "bake");
	g_assert_cmpstr (look_up (routine, 2026, 6, 15, 12.0), ==, "sell");
	g_assert_cmpstr (look_up (routine, 2026, 6, 15, 23.9), ==, "sleep");
	/* over midnight, from a Saturday into the Sunday and out of it */
	g_assert_cmpstr (look_up (routine, 2026, 6, 14, 3.0), ==, "sleep");
	g_assert_cmpstr (look_up (routine, 2026, 6, 14, 8.0), ==, "pray");
	g_assert_cmpstr (look_up (routine, 2026, 6, 15, 3.0), ==, "free");
	/* dates, also those that are not in every year */
	g_assert_cmpstr (look_up (routine, 2026, 12, 25, 9.0), ==, "pray");
	g_assert_cmpstr (look_up (routine, 2024, 2, 29, 9.0), ==, "pray");
	g_assert_cmpstr (look_up (routine, 2026, 3, 1, 9.0), ==, "pray");
	g_assert_cmpstr (look_up (routine, 2024, 3, 1, 1.0), ==, "free");
	/* over the year's end, and before all time */
	g_assert_cmpstr (look_up (routine, 2027, 1, 1, 1.0), ==, "sleep");
	g_assert_null (look_up (routine, 0, 1, 1, 1.0));
	g_assert_null (look_up (never, 2026, 6, 15, 12.0));
	/* a whole week back */
	g_assert_cmpstr (look_up (weekly, 2026, 6, 14, 3.0), ==, "a");
	g_assert_cmpstr (look_up (weekly, 2026, 6, 15, 3.0), ==, "a");
	/* a year of two months */
	g_assert_true (lrg_world_clock_set_calendar (odd, months, 2, NULL));
	g_assert_true (lrg_world_clock_set_date (odd, 3, 1, 1, 1.0));
	g_assert_true (lrg_routine_look_up (routine, odd, &hour));
	g_assert_nonnull (hour.task);
}

static void
test_text (void)
{
	g_autoptr(LrgRoutine) one = make_routine (baker);
	g_autofree gchar     *text = lrg_routine_to_data (one);
	g_autoptr(LrgRoutine) two = make_routine (text);
	g_autofree gchar     *again = lrg_routine_to_data (two);
	const gchar *const    wrong[] = {
		"type: routine\nname: x\nspeed: 3\n",
		"type: routine\nname: x\nplans: 3\n",
		"type: routine\nname: x\nplans: [3]\n",
		"type: routine\nname: x\nplans: [{days: [mon]}]\n",
		"type: routine\nname: x\nplans: [{days: mon, hours: []}]\n",
		"type: routine\nname: x\nplans: [{days: [someday], hours: []}]\n",
		"type: routine\nname: x\nplans: [{days: [13-], hours: []}]\n",
		"type: routine\nname: x\nplans: [{hours: [], days: [], else: 1}]\n",
		"type: routine\nname: x\nplans: [{hours: [{do: work}]}]\n",
		"type: routine\nname: x\nplans: [{hours: [{at: \"24:00\", do: work}]}]\n",
		"type: routine\nname: x\nplans: [{hours: [{at: \"8:5\", do: work}]}]\n",
		"type: routine\nname: x\nplans: [{hours: [{at: 8}]}]\n",
		"type: routine\nname: x\nplans: [{hours: [{at: 8, do: work, dry: perhaps}]}]\n",
		"type: routine\nname: x\nplans: [{hours: [{at: 8, do: work, place: \"\"}]}]\n",
		"type: routine\nname: x\nplans: [{hours: [{at: 8, do: work, with: Tom}]}]\n",
		"type: routine\nname: x\nplans: [{hours: [{at: 8, do: a}, {at: \"08:00\", do: b}]}]\n",
		"type: routine\nname: x\nbreaks: {safety: 0.5}\n",
		"type: routine\nname: x\nbreaks: {food: 1.5}\n",
		"type: routine\nname: x\nbreaks: 3\n",
	};
	const gchar *const none[] = { "", "3", "type: creature\nname: x\n", "type: routine\n", "type: routine\nname: [", "[1, 2]" };
	guint              i;
	guint              k;

	g_assert_cmpstr (text, ==, again);
	g_assert_cmpfloat (lrg_routine_get_break (two, LRG_LIFE_NEED_FOOD), ==, 0.52);
	g_assert_cmpstr (look_up (two, 2026, 12, 25, 9.0), ==, "pray");
	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_null (lrg_routine_new_from_data (wrong[i], &error));
		g_assert_error (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_VALUE);
	}
	for (i = 0; i < G_N_ELEMENTS (none); i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_null (lrg_routine_new_from_data (none[i], &error));
		g_assert_error (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_FILE);
	}
	/* cut anywhere, and with a letter changed, it is read or refused */
	for (i = 0; i < strlen (baker); i++)
		for (k = 0; k < 4; k++)
		{
			g_autofree gchar     *cut = g_strndup (baker, k == 0 ? i : strlen (baker));
			g_autoptr(LrgRoutine) read = NULL;

			if (k > 0)
				cut[i] = "x:\"["[k];
			read = lrg_routine_new_from_data (cut, NULL);
			if (read != NULL)
			{
				g_autofree gchar *back = lrg_routine_to_data (read);
				g_autoptr(LrgRoutine) same = make_routine (back);

				g_assert_cmpstr (lrg_routine_get_name (same), ==, lrg_routine_get_name (read));
			}
		}
	{
		g_autoptr(GError) error = NULL;

		g_assert_null (lrg_routine_new_from_file ("/nowhere/x.routine.yaml", &error));
		g_assert_error (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_FILE);
	}
}

/* Those that come with it are read, and need places that a level can have. */
static void
test_given (void)
{
	const gchar *const names[] = { "worker", "baker", "farmer", "night-guard" };
	const gchar *const none[] = { "nobody", "", "..", "../routines/baker", ".hidden" };
	guint              i;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		g_autoptr(GError)     error = NULL;
		g_autoptr(LrgRoutine) routine = lrg_routine_new_named (names[i], &error);
		guint                 day;

		g_assert_no_error (error);
		g_assert_cmpstr (lrg_routine_get_name (routine), ==, names[i]);
		/* there is something to do or to rest from at every hour of the week */
		for (day = 14; day < 21; day++)
			g_assert_nonnull (look_up (routine, 2026, 6, day, 0.0));
	}
	for (i = 0; i < G_N_ELEMENTS (none); i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_null (lrg_routine_new_named (none[i], &error));
		g_assert_error (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_FILE);
	}
}

/* Made in code; what is wrong is refused and changes nothing. */
static void
test_made (void)
{
	g_autoptr(LrgRoutine)    routine = lrg_routine_new ("guard");
	g_autoptr(GEnumClass)    errors = g_type_class_ref (LRG_TYPE_ROUTINE_ERROR);
	g_autoptr(GError)        error = NULL;
	const gchar *const       days[] = { "mon", "7-4", NULL };
	const gchar *const       bad[] = { "mon", "0-4", NULL };
	LrgRoutineHour           hour = { 8.0, "guard", "gate", FALSE };

	g_assert_nonnull (g_enum_get_value_by_nick (errors, "value"));
	g_assert_false (lrg_routine_add_hour (routine, &hour, &error));
	g_assert_error (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_VALUE);
	g_clear_error (&error);
	g_assert_false (lrg_routine_add_plan (routine, bad, &error));
	g_assert_error (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_VALUE);
	g_assert_true (lrg_routine_add_plan (routine, days, NULL));
	g_assert_true (lrg_routine_add_hour (routine, &hour, NULL));
	g_assert_false (lrg_routine_add_hour (routine, &hour, NULL));
	hour.at = 24.0;
	g_assert_false (lrg_routine_add_hour (routine, &hour, NULL));
	hour.at = NAN;
	g_assert_false (lrg_routine_add_hour (routine, &hour, NULL));
	hour.at = 6.0;
	hour.task = "";
	g_assert_false (lrg_routine_add_hour (routine, &hour, NULL));
	hour.task = "eat";
	g_assert_true (lrg_routine_add_hour (routine, &hour, NULL));
	g_assert_cmpstr (look_up (routine, 2026, 6, 15, 7.0), ==, "eat");
	g_assert_cmpstr (look_up (routine, 2026, 7, 4, 9.0), ==, "guard");
	g_assert_true (lrg_routine_set_break (routine, LRG_LIFE_NEED_WATER, 1.0));
	g_assert_false (lrg_routine_set_break (routine, LRG_LIFE_NEED_WATER, 1.1));
	g_assert_false (lrg_routine_set_break (routine, LRG_LIFE_NEED_SAFETY, 0.5));
	g_assert_false (lrg_routine_set_break (routine, LRG_LIFE_NEED_DUTY, 0.5));
	g_assert_cmpfloat (lrg_routine_get_break (routine, LRG_LIFE_NEED_WATER), ==, 1.0);
}

/* ==========================================================================
 * A village: an oven, a stall, two beds, a well, a church and a roof
 * ========================================================================== */

typedef struct
{
	LrgLife *life;
	guint    oven;
	guint    stall;
	guint    bed;
	guint    church;
	guint    roof;
	guint    tom;
} Village;

static guint
add_place (LrgLife     *life,
           const gchar *kind,
           gdouble      x,
           gdouble      z,
           guint        seats,
           const gchar *owner)
{
	const gdouble at[3] = { x, 0.0, z };
	LrgLifePlace  place;
	guint         id;

	lrg_life_place_init (&place, kind, at);
	place.radius = 1.0;
	place.seats = seats;
	place.owner = owner;
	id = lrg_life_add_place (life, &place, NULL);
	g_assert_cmpuint (id, !=, 0);
	return id;
}

static guint
add_person (LrgLife     *life,
            const gchar *name,
            gdouble      x)
{
	const gdouble at[3] = { x, 0.0, 5.0 };
	const guint   id = lrg_life_add (life, "person", name, at, NULL);

	g_assert_cmpuint (id, !=, 0);
	g_assert_true (lrg_life_set_need (life, id, LRG_LIFE_NEED_FOOD, 0.0));
	g_assert_true (lrg_life_set_need (life, id, LRG_LIFE_NEED_WATER, 0.0));
	g_assert_true (lrg_life_set_need (life, id, LRG_LIFE_NEED_SLEEP, 0.0));
	return id;
}

static LrgWorldClock *
get_clock (LrgLife *life)
{
	return lrg_outdoors_get_clock (lrg_life_get_outdoors (life));
}

static void
set_up (Village       *v,
        gconstpointer  data)
{
	g_autoptr(LrgWorldClock) clock = lrg_world_clock_new ();
	g_autoptr(LrgOutdoors)   outdoors = NULL;
	g_autoptr(LrgSpecies)    person = lrg_species_new ("person");
	g_autoptr(LrgRoutine)    routine = make_routine (baker);
	const gchar *const       food[] = { "bread", NULL };

	(void) data;
	/* a Monday; an hour is ten seconds */
	g_assert_true (lrg_world_clock_set_date (clock, 2026, 6, 15, 7.0));
	lrg_world_clock_set_day_length (clock, 240.0);
	outdoors = lrg_outdoors_new (clock);
	v->life = lrg_life_new (outdoors);
	lrg_species_set_food (person, food);
	g_assert_true (lrg_species_set_number (person, "walk", 4.0, NULL));
	g_assert_true (lrg_species_set_number (person, "coat", 10.0, NULL));
	g_assert_true (lrg_life_add_species (v->life, person, NULL));
	g_assert_true (lrg_life_add_routine (v->life, routine, NULL));
	v->oven = add_place (v->life, "oven", 20.0, 0.0, 1, NULL);
	v->stall = add_place (v->life, "stall", 0.0, 20.0, 1, NULL);
	v->bed = add_place (v->life, "bed", -20.0, 0.0, 1, NULL);
	v->church = add_place (v->life, "church", 0.0, -20.0, 0, NULL);
	v->roof = add_place (v->life, "shelter", 5.0, 15.0, 0, NULL);
	(void) add_place (v->life, "water", 10.0, 10.0, 0, NULL);
	(void) add_place (v->life, "bread", 10.0, -10.0, 0, NULL);
	v->tom = add_person (v->life, "Tom", 0.0);
	g_assert_true (lrg_life_set_routine (v->life, v->tom, "baker"));
}

static void
tear_down (Village       *v,
           gconstpointer  data)
{
	(void) data;
	g_object_unref (v->life);
}

static LrgLifeReading
look_at (LrgLife *life,
         guint    id)
{
	LrgLifeReading reading;

	g_assert_true (lrg_life_read (life, id, &reading));
	return reading;
}

static void
go_on (LrgLife *life,
       gdouble  seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 30.0 + 0.5); i++)
		lrg_life_step (life, 1.0 / 30.0);
}

/* A nap in the free hours before work ends when work begins, though it is not slept out. */
static void
test_nap (Village       *v,
          gconstpointer  data)
{
	g_autoptr(LrgRoutine) late = make_routine ("type: routine\nname: late\nplans:\n- hours:\n  - {at: 6, do: free}\n  - {at: 8, do: work, place: stall}\n");
	LrgLifeReading        now;
	guint                 ann;

	(void) data;
	g_assert_true (lrg_life_add_routine (v->life, late, NULL));
	ann = add_person (v->life, "Ann", -18.0);
	g_assert_true (lrg_life_set_routine (v->life, ann, "late"));
	g_assert_true (lrg_life_set_need (v->life, ann, LRG_LIFE_NEED_SLEEP, 6.0));
	go_on (v->life, 8.0);
	now = look_at (v->life, ann);
	g_assert_cmpint (now.action, ==, LRG_LIFE_ACTION_SLEEP);
	g_assert_true (now.busy);
	g_assert_null (now.task);
	go_on (v->life, 4.0);
	now = look_at (v->life, ann);
	g_assert_cmpfloat (now.needs[LRG_LIFE_NEED_SLEEP], >, 0.1);
	g_assert_cmpstr (now.task, ==, "work");
}

/* A whole day, and the clock put forward in the middle of it. */
static void
test_day (Village       *v,
          gconstpointer  data)
{
	LrgLifeReading now;

	(void) data;
	/* it starts late: the oven has been due since four */
	go_on (v->life, 1.0);
	now = look_at (v->life, v->tom);
	g_assert_cmpstr (now.routine, ==, "baker");
	g_assert_cmpstr (now.task, ==, "bake");
	g_assert_cmpint (now.action, ==, LRG_LIFE_ACTION_WORK);
	g_assert_cmpint (now.need, ==, LRG_LIFE_NEED_DUTY);
	g_assert_cmpuint (now.place, ==, v->oven);
	g_assert_false (now.busy);
	go_on (v->life, 9.0);
	now = look_at (v->life, v->tom);
	g_assert_true (now.busy);
	g_assert_cmpfloat (hypot (now.position[0] - 20.0, now.position[2]), <, 2.5);
	/* noon */
	go_on (v->life, 55.0);
	now = look_at (v->life, v->tom);
	g_assert_cmpstr (now.task, ==, "sell");
	g_assert_cmpuint (now.place, ==, v->stall);
	/* the evening at once */
	g_assert_true (lrg_world_clock_set_date (get_clock (v->life), 2026, 6, 15, 23.0));
	go_on (v->life, 15.0);
	now = look_at (v->life, v->tom);
	g_assert_cmpstr (now.task, ==, "sleep");
	g_assert_cmpint (now.action, ==, LRG_LIFE_ACTION_SLEEP);
	g_assert_cmpuint (now.place, ==, v->bed);
	g_assert_true (now.busy);
	/* Sunday: church, then nothing */
	g_assert_true (lrg_world_clock_set_date (get_clock (v->life), 2026, 6, 21, 8.5));
	go_on (v->life, 1.0);
	now = look_at (v->life, v->tom);
	g_assert_cmpuint (now.place, ==, v->church);
	g_assert_true (lrg_world_clock_set_date (get_clock (v->life), 2026, 6, 21, 11.0));
	go_on (v->life, 1.0);
	now = look_at (v->life, v->tom);
	g_assert_null (now.task);
	g_assert_cmpint (now.need, !=, LRG_LIFE_NEED_DUTY);
	/* without a routine there is nothing due */
	g_assert_true (lrg_life_set_routine (v->life, v->tom, NULL));
	g_assert_false (lrg_life_set_routine (v->life, v->tom, "smith"));
	g_assert_false (lrg_life_set_routine (v->life, 999, "baker"));
	go_on (v->life, 1.0);
	now = look_at (v->life, v->tom);
	g_assert_null (now.routine);
}

/* Hungry it stays; very hungry it goes and eats, and then goes back to work. */
static void
test_breaks (Village       *v,
             gconstpointer  data)
{
	LrgLifeReading now;
	gboolean       ate = FALSE;
	guint          i;

	(void) data;
	go_on (v->life, 10.0);
	g_assert_true (lrg_life_set_need (v->life, v->tom, LRG_LIFE_NEED_FOOD, 9.0));
	go_on (v->life, 1.0);
	now = look_at (v->life, v->tom);
	g_assert_cmpfloat (now.needs[LRG_LIFE_NEED_FOOD], >, 0.4);
	g_assert_cmpstr (now.task, ==, "bake");
	g_assert_true (lrg_life_set_need (v->life, v->tom, LRG_LIFE_NEED_FOOD, 20.0));
	go_on (v->life, 1.0);
	now = look_at (v->life, v->tom);
	g_assert_null (now.task);
	g_assert_cmpint (now.action, ==, LRG_LIFE_ACTION_EAT);
	for (i = 0; i < 400 && now.task == NULL; i++)
	{
		go_on (v->life, 0.1);
		now = look_at (v->life, v->tom);
		ate = ate || (now.action == LRG_LIFE_ACTION_EAT && now.busy);
	}
	g_assert_true (ate);
	g_assert_cmpfloat (now.needs[LRG_LIFE_NEED_FOOD], <, 0.1);
	g_assert_cmpstr (now.task, ==, "bake");
}

/* One bed for two: the second sleeps where it stands, or in its own when there is one. */
static void
test_one_bed (Village       *v,
              gconstpointer  data)
{
	const guint    ann = add_person (v->life, "Ann", -2.0);
	guint          own;
	LrgLifeReading one;
	LrgLifeReading two;

	(void) data;
	g_assert_true (lrg_life_set_routine (v->life, ann, "baker"));
	g_assert_true (lrg_world_clock_set_date (get_clock (v->life), 2026, 6, 15, 21.0));
	go_on (v->life, 12.0);
	one = look_at (v->life, v->tom);
	two = look_at (v->life, ann);
	g_assert_cmpuint ((one.place == v->bed) + (two.place == v->bed), ==, 1);
	g_assert_cmpuint (lrg_life_count_users (v->life, v->bed), ==, 1);
	g_assert_cmpint (one.action, ==, LRG_LIFE_ACTION_SLEEP);
	g_assert_cmpint (two.action, ==, LRG_LIFE_ACTION_SLEEP);
	/* hers, further away than the other */
	own = add_place (v->life, "bed", -40.0, 0.0, 1, "Ann");
	go_on (v->life, 20.0);
	two = look_at (v->life, ann);
	one = look_at (v->life, v->tom);
	g_assert_cmpuint (two.place, ==, own);
	g_assert_cmpuint (one.place, ==, v->bed);
}

/* The oven is gone: its time is its own.  There is a new one: back to work. */
static void
test_place_gone (Village       *v,
                 gconstpointer  data)
{
	LrgLifeReading now;
	guint          other;

	(void) data;
	go_on (v->life, 5.0);
	g_assert_true (lrg_life_remove_place (v->life, v->oven));
	go_on (v->life, 1.0);
	now = look_at (v->life, v->tom);
	g_assert_null (now.task);
	g_assert_cmpuint (now.place, ==, 0);
	other = add_place (v->life, "oven", 30.0, 0.0, 1, NULL);
	go_on (v->life, 1.0);
	now = look_at (v->life, v->tom);
	g_assert_cmpstr (now.task, ==, "bake");
	g_assert_cmpuint (now.place, ==, other);
	/* its door is locked: not there for an hour, then again */
	g_assert_true (lrg_life_refuse_place (v->life, v->tom, other, 1.0));
	g_assert_false (lrg_life_refuse_place (v->life, 999, other, 1.0));
	g_assert_false (lrg_life_refuse_place (v->life, v->tom, 999, 1.0));
	g_assert_false (lrg_life_refuse_place (v->life, v->tom, other, 0.0));
	go_on (v->life, 5.0);
	now = look_at (v->life, v->tom);
	g_assert_null (now.task);
	go_on (v->life, 7.0);
	now = look_at (v->life, v->tom);
	g_assert_cmpuint (now.place, ==, other);
}

/* It sells while it is dry. */
static void
test_rain (Village       *v,
           gconstpointer  data)
{
	g_autoptr(LrgWeatherField) wet = NULL;
	LrgLifeReading             now;

	(void) data;
	g_assert_true (lrg_world_clock_set_date (get_clock (v->life), 2026, 6, 15, 13.0));
	go_on (v->life, 1.0);
	now = look_at (v->life, v->tom);
	g_assert_cmpuint (now.place, ==, v->stall);
	wet = lrg_weather_field_new (1, 1, 1);
	lrg_weather_field_set_cell (wet, 0, 0, 1.0f, 1.0f);
	lrg_outdoors_set_weather (lrg_life_get_outdoors (v->life), wet, -500.0, -500.0, 1000.0);
	go_on (v->life, 1.0);
	now = look_at (v->life, v->tom);
	g_assert_cmpuint (now.place, ==, v->roof);
	g_assert_cmpint (now.action, ==, LRG_LIFE_ACTION_SHELTER);
	lrg_outdoors_set_weather (lrg_life_get_outdoors (v->life), NULL, 0.0, 0.0, 1.0);
	go_on (v->life, 1.0);
	now = look_at (v->life, v->tom);
	g_assert_cmpuint (now.place, ==, v->stall);
}

/* Saved at any time it goes on as if it had not been, and only where the same routines are. */
static void
test_saved (Village       *v,
            gconstpointer  data)
{
	Village               other;
	guint                 i;
	g_autoptr(LrgRoutine) more = lrg_routine_new ("smith");
	g_autoptr(LrgRoutine) same = lrg_routine_new ("baker");
	g_autoptr(GError)     error = NULL;

	set_up (&other, data);
	for (i = 0; i < 50; i++)
	{
		g_autoptr(LrgStateBuffer) state = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) one = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) two = lrg_state_buffer_new ();
		g_autoptr(GBytes)         a = NULL;
		g_autoptr(GBytes)         b = NULL;

		if (i == 20)
			g_assert_true (lrg_life_refuse_place (v->life, v->tom, v->stall, 3.0));
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (v->life), state);
		lrg_state_buffer_rewind (state);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other.life), state, NULL));
		g_assert_cmpstr (look_at (other.life, other.tom).task, ==, look_at (v->life, v->tom).task);
		go_on (v->life, 4.9);
		go_on (other.life, 4.9);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (v->life), one);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (other.life), two);
		a = lrg_state_buffer_to_bytes (one);
		b = lrg_state_buffer_to_bytes (two);
		g_assert_true (g_bytes_equal (a, b));
	}
	g_assert_false (lrg_life_add_routine (other.life, same, &error));
	g_assert_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_NAME);
	g_clear_error (&error);
	g_assert_true (lrg_life_add_routine (other.life, more, NULL));
	g_assert_true (lrg_life_add_routine (other.life, more, NULL));
	{
		g_autoptr(LrgStateBuffer) state = lrg_state_buffer_new ();

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (v->life), state);
		lrg_state_buffer_rewind (state);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other.life), state, &error));
		g_assert_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE);
	}
	tear_down (&other, data);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/routine/days", test_days);
	g_test_add_func ("/routine/text", test_text);
	g_test_add_func ("/routine/given", test_given);
	g_test_add_func ("/routine/made", test_made);
#define ADD(name, func) g_test_add ("/routine/" name, Village, NULL, set_up, func, tear_down)
	ADD ("day", test_day);
	ADD ("breaks", test_breaks);
	ADD ("one-bed", test_one_bed);
	ADD ("place-gone", test_place_gone);
	ADD ("rain", test_rain);
	ADD ("nap", test_nap);
	ADD ("saved", test_saved);
#undef ADD
	return g_test_run ();
}
