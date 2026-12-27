/* lrg-routine.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Plans of days.  Nothing of the running day is kept here: what is due follows from the
 * clock alone, so it does not matter whether the clock ran, was put or was loaded.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <yaml-glib.h>

#include "../core/lrg-data-folders-private.h"
#include "lrg-routine.h"

#define DAYS_BACK 7u       /* so far back it looks for something that still holds */

static const gchar *const weekdays[] = { "mon", "tue", "wed", "thu", "fri", "sat", "sun" };

typedef struct
{
	gboolean  every;
	guint     week;         /* a bit for each day */
	GArray   *dates;        /* guint: month * 1000 + day */
	GArray   *hours;        /* LrgRoutineHour, their texts owned, by the hour */
} Plan;

struct _LrgRoutine
{
	GObject    parent_instance;

	gchar     *name;
	gdouble    breaks[LRG_LIFE_N_NEEDS];
	GPtrArray *plans;
};

G_DEFINE_FINAL_TYPE (LrgRoutine, lrg_routine, G_TYPE_OBJECT)
G_DEFINE_QUARK (lrg-routine-error-quark, lrg_routine_error)

GType
lrg_routine_error_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_ROUTINE_ERROR_FILE, "LRG_ROUTINE_ERROR_FILE", "file" },
			{ LRG_ROUTINE_ERROR_VALUE, "LRG_ROUTINE_ERROR_VALUE", "value" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static (g_intern_static_string ("LrgRoutineError"), values));
	}
	return type;
}

/* When something else is more urgent than what is due; by eye.  0.5 is hungry, and 0.52
 * a meal missed. */
static const gdouble usual_breaks[LRG_LIFE_N_NEEDS] =
{
	[LRG_LIFE_NEED_FOOD] = 0.52,
	[LRG_LIFE_NEED_WATER] = 0.52,
	[LRG_LIFE_NEED_SLEEP] = 0.95,
	[LRG_LIFE_NEED_WARMTH] = 0.5,
	[LRG_LIFE_NEED_SAFETY] = 0.0,
	[LRG_LIFE_NEED_COMPANY] = 1.0,
	[LRG_LIFE_NEED_DUTY] = 1.0,
};

static void
clear_hour (gpointer data)
{
	LrgRoutineHour *hour = data;

	g_free ((gchar *) hour->task);
	g_free ((gchar *) hour->place);
}

static void
free_plan (gpointer data)
{
	Plan *plan = data;

	g_array_unref (plan->dates);
	g_array_unref (plan->hours);
	g_free (plan);
}

const gchar *
lrg_routine_get_name (LrgRoutine *self)
{
	g_return_val_if_fail (LRG_IS_ROUTINE (self), NULL);
	return self->name;
}

static gboolean
may_break (LrgLifeNeed need)
{
	return (guint) need < LRG_LIFE_N_NEEDS && need != LRG_LIFE_NEED_SAFETY && need != LRG_LIFE_NEED_DUTY;
}

gboolean
lrg_routine_set_break (LrgRoutine  *self,
                       LrgLifeNeed  need,
                       gdouble      above)
{
	g_return_val_if_fail (LRG_IS_ROUTINE (self), FALSE);

	if (!may_break (need) || !(above >= 0.0 && above <= 1.0))
		return FALSE;
	self->breaks[need] = above;
	return TRUE;
}

gdouble
lrg_routine_get_break (LrgRoutine  *self,
                       LrgLifeNeed  need)
{
	g_return_val_if_fail (LRG_IS_ROUTINE (self), 1.0);
	g_return_val_if_fail ((guint) need < LRG_LIFE_N_NEEDS, 1.0);
	return self->breaks[need];
}

gboolean
lrg_routine_add_plan (LrgRoutine          *self,
                      const gchar * const *days,
                      GError             **error)
{
	Plan *plan;
	guint i;
	guint k;

	g_return_val_if_fail (LRG_IS_ROUTINE (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	plan = g_new0 (Plan, 1);
	plan->dates = g_array_new (FALSE, FALSE, sizeof (guint));
	plan->hours = g_array_new (FALSE, TRUE, sizeof (LrgRoutineHour));
	g_array_set_clear_func (plan->hours, clear_hour);
	plan->every = days == NULL;
	for (i = 0; days != NULL && days[i] != NULL; i++)
	{
		guint64 month = 0;
		guint64 day = 0;
		gchar  *end = NULL;

		for (k = 0; k < G_N_ELEMENTS (weekdays) && g_ascii_strcasecmp (weekdays[k], days[i]) != 0; k++)
			;
		if (k < G_N_ELEMENTS (weekdays))
		{
			plan->week |= 1u << k;
			continue;
		}
		if (g_ascii_isdigit (days[i][0]))
			month = g_ascii_strtoull (days[i], &end, 10);
		if (end != NULL && *end == '-' && g_ascii_isdigit (end[1]))
			day = g_ascii_strtoull (end + 1, &end, 10);
		if (month < 1 || month > 100 || day < 1 || day > 999 || *end != '\0')
		{
			g_set_error (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_VALUE, "\"%s\" is no day: \"mon\" to \"sun\", or a month and a day as \"12-25\"", days[i]);
			free_plan (plan);
			return FALSE;
		}
		k = (guint) (month * 1000 + day);
		g_array_append_val (plan->dates, k);
	}
	g_ptr_array_add (self->plans, plan);
	return TRUE;
}

gboolean
lrg_routine_add_hour (LrgRoutine            *self,
                      const LrgRoutineHour  *hour,
                      GError               **error)
{
	LrgRoutineHour own;
	Plan          *plan;
	guint          i;

	g_return_val_if_fail (LRG_IS_ROUTINE (self), FALSE);
	g_return_val_if_fail (hour != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (self->plans->len == 0)
	{
		g_set_error_literal (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_VALUE, "an hour needs a plan first");
		return FALSE;
	}
	if (!(hour->at >= 0.0 && hour->at < 24.0))
	{
		g_set_error (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_VALUE, "%g is no hour of the day", hour->at);
		return FALSE;
	}
	if (hour->task == NULL || *hour->task == '\0' || (hour->place != NULL && *hour->place == '\0'))
	{
		g_set_error_literal (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_VALUE, "an hour needs a task, and a place has a name");
		return FALSE;
	}
	plan = g_ptr_array_index (self->plans, self->plans->len - 1);
	for (i = 0; i < plan->hours->len && g_array_index (plan->hours, LrgRoutineHour, i).at <= hour->at; i++)
		if (g_array_index (plan->hours, LrgRoutineHour, i).at == hour->at)
		{
			g_set_error (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_VALUE, "there is something at %g already", hour->at);
			return FALSE;
		}
	own.at = hour->at;
	own.task = g_strdup (hour->task);
	own.place = g_strdup (hour->place);
	own.dry = hour->dry;
	g_array_insert_val (plan->hours, i, own);
	return TRUE;
}

/* ==========================================================================
 * What is due
 * ========================================================================== */

static const Plan *
find_plan (LrgRoutine *self,
           guint       month,
           guint       day,
           guint       weekday)
{
	guint i;
	guint k;

	for (i = 0; i < self->plans->len; i++)
	{
		const Plan *plan = g_ptr_array_index (self->plans, i);

		if (plan->every || (plan->week & (1u << (weekday - 1))) != 0)
			return plan;
		for (k = 0; k < plan->dates->len; k++)
			if (g_array_index (plan->dates, guint, k) == month * 1000 + day)
				return plan;
	}
	return NULL;
}

gboolean
lrg_routine_look_up (LrgRoutine     *self,
                     LrgWorldClock  *clock,
                     LrgRoutineHour *out)
{
	gdouble hours;
	guint   weekday;
	guint   year;
	guint   month;
	guint   day;
	guint   back;

	g_return_val_if_fail (LRG_IS_ROUTINE (self), FALSE);
	g_return_val_if_fail (LRG_IS_WORLD_CLOCK (clock), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	memset (out, 0, sizeof *out);
	hours = lrg_world_clock_get_hours (clock);
	weekday = lrg_world_clock_get_weekday (clock);
	lrg_world_clock_get_date (clock, &year, &month, &day);
	for (back = 0; back <= DAYS_BACK; back++)
	{
		const Plan *plan = find_plan (self, month, day, weekday);
		guint       i;

		for (i = plan != NULL ? plan->hours->len : 0; i > 0; i--)
			if (back > 0 || g_array_index (plan->hours, LrgRoutineHour, i - 1).at <= hours)
			{
				*out = g_array_index (plan->hours, LrgRoutineHour, i - 1);
				return TRUE;
			}
		/* the day before */
		weekday = weekday > 1 ? weekday - 1 : 7;
		if (day > 1)
			day--;
		else
		{
			if (month > 1)
				month--;
			else if (year > 0)
			{
				year--;
				/* the last month is the last that has days */
				while (lrg_world_clock_get_days_in_month (clock, year, month + 1) > 0)
					month++;
			}
			else
				return FALSE;
			day = lrg_world_clock_get_days_in_month (clock, year, month);
		}
	}
	return FALSE;
}

/* ==========================================================================
 * Files
 * ========================================================================== */

static const gchar *
get_text (YamlNode *node)
{
	return node != NULL && yaml_node_get_node_type (node) == YAML_NODE_SCALAR ? yaml_node_get_scalar (node) : NULL;
}

static gboolean
fail (GError     **error,
      const gchar *what)
{
	g_set_error_literal (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_VALUE, what);
	return FALSE;
}

/* "04:30", or 4.5 */
static gboolean
read_time (const gchar *text,
           gdouble     *out)
{
	gchar *end = NULL;

	if (text == NULL || !g_ascii_isdigit (text[0]))
		return FALSE;
	if (strchr (text, ':') != NULL)
	{
		const guint64 h = g_ascii_strtoull (text, &end, 10);
		guint64       m;

		if (*end != ':' || !g_ascii_isdigit (end[1]) || !g_ascii_isdigit (end[2]) || end[3] != '\0')
			return FALSE;
		m = g_ascii_strtoull (end + 1, NULL, 10);
		*out = (gdouble) h + (gdouble) m / 60.0;
		return h < 24 && m < 60;
	}
	*out = g_ascii_strtod (text, &end);
	return *end == '\0' && *out < 24.0;
}

static gboolean
read_hour (LrgRoutine  *self,
           YamlNode    *node,
           GError     **error)
{
	g_autoptr(GList) keys = NULL;
	YamlMapping     *map;
	LrgRoutineHour   hour;
	gboolean         has_time = FALSE;
	GList           *l;

	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
		return fail (error, "a line of \"hours\" is {at: \"08:00\", do: work}");
	memset (&hour, 0, sizeof hour);
	map = yaml_node_get_mapping (node);
	keys = yaml_mapping_get_members (map);
	for (l = keys; l != NULL; l = l->next)
	{
		const gchar *key = l->data;
		const gchar *text = get_text (yaml_mapping_get_member (map, key));

		if (strcmp (key, "at") == 0)
		{
			has_time = read_time (text, &hour.at);
			if (!has_time)
				return fail (error, "\"at\" is a time as \"08:30\"");
		}
		else if (strcmp (key, "do") == 0)
			hour.task = text;
		else if (strcmp (key, "place") == 0)
		{
			if (text == NULL || *text == '\0')
				return fail (error, "\"place\" is a name");
			hour.place = text;
		}
		else if (strcmp (key, "dry") == 0)
		{
			if (g_strcmp0 (text, "true") != 0 && g_strcmp0 (text, "false") != 0)
				return fail (error, "\"dry\" is true or false");
			hour.dry = strcmp (text, "true") == 0;
		}
		else
		{
			g_set_error (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_VALUE, "an hour has no \"%s\"", key);
			return FALSE;
		}
	}
	if (!has_time)
		return fail (error, "an hour needs \"at\"");
	return lrg_routine_add_hour (self, &hour, error);
}

static gboolean
read_plan (LrgRoutine  *self,
           YamlNode    *node,
           GError     **error)
{
	g_autoptr(GPtrArray) days = NULL;
	g_autoptr(GList)     keys = NULL;
	YamlMapping         *map;
	YamlNode            *one;
	YamlSequence        *list;
	GList               *l;
	guint                i;

	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
		return fail (error, "a plan has \"days\" and \"hours\"");
	map = yaml_node_get_mapping (node);
	keys = yaml_mapping_get_members (map);
	for (l = keys; l != NULL; l = l->next)
		if (strcmp (l->data, "days") != 0 && strcmp (l->data, "hours") != 0)
		{
			g_set_error (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_VALUE, "a plan has no \"%s\"", (const gchar *) l->data);
			return FALSE;
		}
	one = yaml_mapping_get_member (map, "days");
	if (one != NULL)
	{
		if (yaml_node_get_node_type (one) != YAML_NODE_SEQUENCE)
			return fail (error, "\"days\" is a list");
		days = g_ptr_array_new ();
		list = yaml_node_get_sequence (one);
		for (i = 0; i < yaml_sequence_get_length (list); i++)
		{
			const gchar *text = get_text (yaml_sequence_get_element (list, i));

			g_ptr_array_add (days, (gpointer) (text != NULL ? text : ""));
		}
		g_ptr_array_add (days, NULL);
	}
	if (!lrg_routine_add_plan (self, days != NULL ? (const gchar * const *) days->pdata : NULL, error))
		return FALSE;
	one = yaml_mapping_get_member (map, "hours");
	if (one == NULL || yaml_node_get_node_type (one) != YAML_NODE_SEQUENCE)
		return fail (error, "a plan needs a list of \"hours\"");
	list = yaml_node_get_sequence (one);
	for (i = 0; i < yaml_sequence_get_length (list); i++)
		if (!read_hour (self, yaml_sequence_get_element (list, i), error))
			return FALSE;
	return TRUE;
}

static const gchar *
name_need (guint need)
{
	g_autoptr(GTypeClass) klass = g_type_class_ref (LRG_TYPE_LIFE_NEED);

	/* the names of a static enumeration stay */
	return g_enum_get_value (G_ENUM_CLASS (klass), (gint) need)->value_nick;
}

static gboolean
read_breaks (LrgRoutine  *self,
             YamlNode    *node,
             GError     **error)
{
	g_autoptr(GList) keys = NULL;
	YamlMapping     *map;
	GList           *l;

	if (yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
		return fail (error, "\"breaks\" is a list of needs with 0 to 1");
	map = yaml_node_get_mapping (node);
	keys = yaml_mapping_get_members (map);
	for (l = keys; l != NULL; l = l->next)
	{
		const gchar *text = get_text (yaml_mapping_get_member (map, l->data));
		gchar       *end = NULL;
		gdouble      above = text != NULL ? g_ascii_strtod (text, &end) : NAN;
		guint        need;

		for (need = 0; need < LRG_LIFE_N_NEEDS && strcmp (name_need (need), l->data) != 0; need++)
			;
		if (text == NULL || end == text || *end != '\0' || !lrg_routine_set_break (self, (LrgLifeNeed) need, above))
		{
			g_set_error (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_VALUE, "\"breaks\" has food, water, sleep, warmth and company with 0 to 1, not \"%s\"", (const gchar *) l->data);
			return FALSE;
		}
	}
	return TRUE;
}

LrgRoutine *
lrg_routine_new_from_data (const gchar  *data,
                           GError      **error)
{
	g_autoptr(YamlParser) parser = yaml_parser_new ();
	g_autoptr(LrgRoutine) self = NULL;
	g_autoptr(GError)     local = NULL;
	g_autoptr(GList)      keys = NULL;
	YamlNode             *root;
	YamlMapping          *top;
	const gchar          *name;
	GList                *l;

	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!yaml_parser_load_from_data (parser, data, -1, &local))
	{
		g_set_error (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_FILE, "%s", local->message);
		return NULL;
	}
	root = yaml_parser_get_root (parser);
	top = root != NULL && yaml_node_get_node_type (root) == YAML_NODE_MAPPING ? yaml_node_get_mapping (root) : NULL;
	if (top == NULL || g_strcmp0 (get_text (yaml_mapping_get_member (top, "type")), "routine") != 0)
	{
		g_set_error_literal (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_FILE, "This is no routine: it has no \"type: routine\"");
		return NULL;
	}
	name = get_text (yaml_mapping_get_member (top, "name"));
	if (name == NULL || *name == '\0')
	{
		g_set_error_literal (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_FILE, "This routine has no name");
		return NULL;
	}
	self = lrg_routine_new (name);
	keys = yaml_mapping_get_members (top);
	for (l = keys; l != NULL; l = l->next)
	{
		const gchar *key = l->data;
		YamlNode    *node = yaml_mapping_get_member (top, key);

		if (strcmp (key, "type") == 0 || strcmp (key, "name") == 0)
			continue;
		if (strcmp (key, "breaks") == 0)
		{
			if (!read_breaks (self, node, error))
				return NULL;
		}
		else if (strcmp (key, "plans") == 0)
		{
			YamlSequence *list;
			guint         i;

			if (yaml_node_get_node_type (node) != YAML_NODE_SEQUENCE)
			{
				(void) fail (error, "\"plans\" is a list");
				return NULL;
			}
			list = yaml_node_get_sequence (node);
			for (i = 0; i < yaml_sequence_get_length (list); i++)
				if (!read_plan (self, yaml_sequence_get_element (list, i), error))
					return NULL;
		}
		else
		{
			g_set_error (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_VALUE, "a routine has no \"%s\"", key);
			return NULL;
		}
	}
	return g_steal_pointer (&self);
}

LrgRoutine *
lrg_routine_new_from_file (const gchar  *path,
                           GError      **error)
{
	g_autofree gchar *data = NULL;
	g_autoptr(GError) local = NULL;
	LrgRoutine       *self;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &data, NULL, &local))
	{
		g_set_error (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_FILE, "%s", local->message);
		return NULL;
	}
	self = lrg_routine_new_from_data (data, &local);
	if (self == NULL)
		g_propagate_prefixed_error (error, g_steal_pointer (&local), "%s: ", path);
	return self;
}

/* A text as YAML and JSON both read it. */
static void
write_text (GString     *out,
            const gchar *text)
{
	const gchar *c;

	g_string_append_c (out, '"');
	for (c = text; *c != '\0'; c++)
		if (*c == '"' || *c == '\\')
			g_string_append_printf (out, "\\%c", *c);
		else if ((guchar) *c < 0x20 || *c == 0x7f)
			g_string_append_printf (out, "\\x%02x", (guint) (guchar) *c);
		else
			g_string_append_c (out, *c);
	g_string_append_c (out, '"');
}

static void
write_number (GString *out,
              gdouble  value)
{
	gchar text[G_ASCII_DTOSTR_BUF_SIZE];

	(void) g_ascii_formatd (text, sizeof text, "%.15g", value);
	if (g_ascii_strtod (text, NULL) != value)
		(void) g_ascii_dtostr (text, sizeof text, value);
	g_string_append (out, text);
}

LrgRoutine *
lrg_routine_new_named (const gchar  *name,
                       GError      **error)
{
	g_autofree gchar *path = NULL;

	g_return_val_if_fail (name != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	path = _lrg_data_find ("LRG_ROUTINE_PATH", "routines", name, ".routine.yaml");
	if (path != NULL)
		return lrg_routine_new_from_file (path, error);
	g_set_error (error, LRG_ROUTINE_ERROR, LRG_ROUTINE_ERROR_FILE, "there is no routine called \"%s\"", name);
	return NULL;
}

gchar *
lrg_routine_to_data (LrgRoutine *self)
{
	GString *out;
	gboolean any = FALSE;
	guint    i;
	guint    k;

	g_return_val_if_fail (LRG_IS_ROUTINE (self), NULL);

	out = g_string_new ("type: routine\nname: ");
	write_text (out, self->name);
	g_string_append_c (out, '\n');
	for (i = 0; i < LRG_LIFE_N_NEEDS; i++)
	{
		if (self->breaks[i] == usual_breaks[i])
			continue;
		g_string_append_printf (out, "%s  %s: ", any ? "" : "breaks:\n", name_need (i));
		write_number (out, self->breaks[i]);
		g_string_append_c (out, '\n');
		any = TRUE;
	}
	if (self->plans->len > 0)
		g_string_append (out, "plans:\n");
	for (i = 0; i < self->plans->len; i++)
	{
		const Plan *plan = g_ptr_array_index (self->plans, i);

		if (!plan->every)
		{
			const gchar *between = "";

			g_string_append (out, "- days: [");
			for (k = 0; k < G_N_ELEMENTS (weekdays); k++)
				if ((plan->week & (1u << k)) != 0)
				{
					g_string_append_printf (out, "%s%s", between, weekdays[k]);
					between = ", ";
				}
			for (k = 0; k < plan->dates->len; k++)
			{
				const guint date = g_array_index (plan->dates, guint, k);

				g_string_append_printf (out, "%s\"%02u-%02u\"", between, date / 1000, date % 1000);
				between = ", ";
			}
			g_string_append (out, "]\n  hours:");
		}
		else
			g_string_append (out, "- hours:");
		g_string_append (out, plan->hours->len > 0 ? "\n" : " []\n");
		for (k = 0; k < plan->hours->len; k++)
		{
			const LrgRoutineHour *hour = &g_array_index (plan->hours, LrgRoutineHour, k);
			const guint           minutes = (guint) floor (hour->at * 60.0 + 0.5);

			g_string_append (out, "  - {at: ");
			/* a time where that is the same number */
			if ((gdouble) (minutes / 60) + (gdouble) (minutes % 60) / 60.0 == hour->at)
				g_string_append_printf (out, "\"%02u:%02u\"", minutes / 60, minutes % 60);
			else
				write_number (out, hour->at);
			g_string_append (out, ", do: ");
			write_text (out, hour->task);
			if (hour->place != NULL)
			{
				g_string_append (out, ", place: ");
				write_text (out, hour->place);
			}
			g_string_append (out, hour->dry ? ", dry: true}\n" : "}\n");
		}
	}
	return g_string_free (out, FALSE);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_routine_finalize (GObject *object)
{
	LrgRoutine *self = LRG_ROUTINE (object);

	g_free (self->name);
	g_ptr_array_unref (self->plans);
	G_OBJECT_CLASS (lrg_routine_parent_class)->finalize (object);
}

static void
lrg_routine_class_init (LrgRoutineClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_routine_finalize;
}

static void
lrg_routine_init (LrgRoutine *self)
{
	memcpy (self->breaks, usual_breaks, sizeof self->breaks);
	self->plans = g_ptr_array_new_with_free_func (free_plan);
}

LrgRoutine *
lrg_routine_new (const gchar *name)
{
	LrgRoutine *self;

	g_return_val_if_fail (name != NULL && *name != '\0', NULL);

	self = g_object_new (LRG_TYPE_ROUTINE, NULL);
	self->name = g_strdup (name);
	return self;
}
