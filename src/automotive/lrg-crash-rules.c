/* lrg-crash-rules.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-crash-rules-private.h"

#define MOST_RULES 256u

/* Where things are in a car with its engine in front, and how far they may be pushed.  The
 * places are those of common cars, the distances are guesses: the room that is left between
 * a part and the next hard thing. */
typedef struct
{
	const gchar *name;
	gint         zone;       /* or -1 */
	gint         axle;       /* of @x: 0 the first, 1 the last */
	gdouble      at[3];      /* m from that axle, over the road, to the right */
	gdouble      gives;
	gdouble      gone;
} Usual;

static const Usual usual[] = {
	/* behind the grille; its fan is behind it, and the hoses go from there to the engine */
	{ "cooling/radiator", -1, 0, { 0.55, 0.45, 0.0 }, 0.10, 0.30 },
	{ "cooling/fan", -1, 0, { 0.45, 0.45, 0.0 }, 0.15, 0.30 },
	{ "cooling/hose", -1, 0, { 0.35, 0.60, 0.2 }, 0.20, 0.45 },
	{ "cabin/cooler", -1, 0, { 0.60, 0.45, 0.0 }, 0.08, 0.20 },
	{ "electric/belt", -1, 0, { 0.30, 0.50, 0.0 }, 0.30, 0.45 },
	{ "electric/flat", -1, 0, { 0.20, 0.65, -0.5 }, 0.25, 0.45 },
	{ "oil/sump", -1, 0, { 0.10, 0.20, 0.0 }, 0.20, 0.50 },
	/* lamps stand in the corners, left and then right */
	{ "electric/bulb:low:0", -1, 0, { 0.55, 0.65, -0.65 }, 0.05, 0.15 },
	{ "electric/bulb:low:1", -1, 0, { 0.55, 0.65, 0.65 }, 0.05, 0.15 },
	{ "electric/bulb:high:0", -1, 0, { 0.55, 0.65, -0.65 }, 0.05, 0.15 },
	{ "electric/bulb:high:1", -1, 0, { 0.55, 0.65, 0.65 }, 0.05, 0.15 },
	{ "electric/bulb:side:0", -1, 0, { 0.55, 0.65, -0.65 }, 0.05, 0.15 },
	{ "electric/bulb:side:1", -1, 0, { 0.55, 0.65, 0.65 }, 0.05, 0.15 },
	{ "electric/bulb:left:0", -1, 0, { 0.55, 0.65, -0.65 }, 0.05, 0.15 },
	{ "electric/bulb:right:0", -1, 0, { 0.55, 0.65, 0.65 }, 0.05, 0.15 },
	{ "electric/bulb:side:2", -1, 1, { -0.65, 0.75, -0.60 }, 0.05, 0.15 },
	{ "electric/bulb:side:3", -1, 1, { -0.65, 0.75, 0.60 }, 0.05, 0.15 },
	{ "electric/bulb:brake:0", -1, 1, { -0.65, 0.75, -0.60 }, 0.05, 0.15 },
	{ "electric/bulb:brake:1", -1, 1, { -0.65, 0.75, 0.60 }, 0.05, 0.15 },
	{ "electric/bulb:left:1", -1, 1, { -0.65, 0.75, -0.60 }, 0.05, 0.15 },
	{ "electric/bulb:right:1", -1, 1, { -0.65, 0.75, 0.60 }, 0.05, 0.15 },
	/* below the rear seat: well kept, or cars would burn */
	{ "wear/tank", -1, 1, { 0.10, 0.35, 0.0 }, 0.25, 0.45 },
	/* what sits in the cell */
	{ "body/windscreen", LRG_CRASH_FRONT, 0, { 0.0, 0.0, 0.0 }, 0.25, 0.75 },
	{ "body/rear-window", LRG_CRASH_REAR, 0, { 0.0, 0.0, 0.0 }, 0.15, 0.30 },
	{ "body/window-left", LRG_CRASH_LEFT, 0, { 0.0, 0.0, 0.0 }, 0.03, 0.08 },
	{ "body/window-right", LRG_CRASH_RIGHT, 0, { 0.0, 0.0, 0.0 }, 0.03, 0.08 },
	{ "body/bonnet", LRG_CRASH_FRONT, 0, { 0.0, 0.0, 0.0 }, 0.05, 0.25 },
	{ "body/boot", LRG_CRASH_REAR, 0, { 0.0, 0.0, 0.0 }, 0.05, 0.25 },
	/* a front that is used up on its side pushes the post against the door */
	{ "body/door-left", LRG_CRASH_LEFT, 0, { 0.0, 0.0, 0.0 }, 0.04, 0.12 },
	{ "body/door-left", -1, 0, { 0.55, 0.65, -0.65 }, 0.42, 0.68 },
	{ "body/door-right", LRG_CRASH_RIGHT, 0, { 0.0, 0.0, 0.0 }, 0.04, 0.12 },
	{ "body/door-right", -1, 0, { 0.55, 0.65, 0.65 }, 0.42, 0.68 }
};

static const gchar *const systems[] = { "body", "brakes", "tires", "cooling", "oil", "wear", "cabin", "glass", "electric" };

static void
clear_rule (gpointer data)
{
	g_free (((LrgCrashRule *) data)->name);
}

static void
add_rule (GArray      *rules,
          const gchar *name,
          gint         zone,
          gdouble      x,
          gdouble      y,
          gdouble      z,
          gdouble      gives,
          gdouble      gone)
{
	LrgCrashRule rule;

	rule.name = g_strdup (name);
	rule.zone = zone;
	rule.at[0] = x;
	rule.at[1] = y;
	rule.at[2] = z;
	rule.gives = gives;
	rule.gone = gone;
	g_array_append_val (rules, rule);
}

/* A trailer has only the lamps at its end, and an electric car no oil, belt or tank. */
static gboolean
has_it (const LrgMotorVehicleSpec *spec,
        const Usual               *one)
{
	if (spec->power == LRG_MOTOR_POWER_NONE)
		return one->axle == 1 && g_str_has_prefix (one->name, "electric/");
	if (spec->power == LRG_MOTOR_POWER_ELECTRIC)
		return !g_str_has_prefix (one->name, "oil/") && strcmp (one->name, "electric/belt") != 0 && strcmp (one->name, "wear/tank") != 0;
	return TRUE;
}

static void
add_usual (GArray                    *rules,
           const LrgMotorVehicleSpec *spec)
{
	guint i, k;

	for (i = 0; i < G_N_ELEMENTS (usual) && spec->n_axles > 0; i++)
	{
		const Usual *one = &usual[i];

		if (!has_it (spec, one))
			continue;
		add_rule (rules, one->name, one->zone, spec->axles[one->axle == 0 ? 0 : spec->n_axles - 1].along + one->at[0], one->at[1], one->at[2], one->gives, one->gone);
	}
	/* brake hoses and rims go with their wheels */
	for (i = 0; i < spec->n_axles; i++)
		for (k = 0; k < 2; k++)
		{
			const LrgMotorAxleSpec *axle = &spec->axles[i];
			g_autofree gchar       *row = i == 0 ? g_strdup ("front") : i == spec->n_axles - 1 ? g_strdup ("rear") : g_strdup_printf ("axle-%u", i + 1);
			g_autofree gchar       *hose = g_strdup_printf ("brakes/%s-%s", row, k == 0 ? "left" : "right");
			g_autofree gchar       *tire = g_strdup_printf ("tires/%s-%s", row, k == 0 ? "left" : "right");
			const gdouble           z = (k == 0 ? -0.5 : 0.5) * axle->suspension.track;

			add_rule (rules, hose, -1, axle->along, axle->height, z, 0.15, 0.35);
			add_rule (rules, tire, -1, axle->along, axle->height, z, 0.20, 0.40);
		}
}

/* a word of a system, a stroke, and something */
static gboolean
is_name (const gchar *name)
{
	const gchar *stroke = strchr (name, '/');
	guint        i;

	if (stroke == NULL || stroke[1] == '\0' || strlen (name) > 60)
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS (systems); i++)
		if (strlen (systems[i]) == (gsize) (stroke - name) && strncmp (systems[i], name, (gsize) (stroke - name)) == 0)
			return TRUE;
	return FALSE;
}

static gboolean
read_rule (TerrainReader *rd,
           YamlNode      *node,
           const gchar   *path,
           GArray        *rules)
{
	static const gchar *const keys[] = { "what", "at", "zone", "gives", "gone", NULL };
	static const gchar *const zones[] = { "front", "rear", "left", "right" };
	g_autofree gchar *what_path = g_strconcat (path, "/what", NULL);
	g_autofree gchar *zone_path = g_strconcat (path, "/zone", NULL);
	YamlMapping      *map;
	const gchar      *what = NULL, *word = NULL;
	gdouble           at[3] = { 0.0, 0.0, 0.0 }, gives = 0.1, gone;
	gint              zone = -1;
	guint             i;

	if (!_lrg_terrain_rd_mapping (rd, node, path, &map) || !_lrg_car_read_only (rd, map, path, keys))
		return FALSE;
	if (!yaml_mapping_has_member (map, "what"))
		return _lrg_terrain_rd_fail (rd, what_path, "is needed: a fault such as cooling/radiator");
	if (!_lrg_terrain_rd_string (rd, yaml_mapping_get_member (map, "what"), what_path, &what))
		return FALSE;
	if (!is_name (what))
		return _lrg_terrain_rd_fail (rd, what_path, "'%s' is no fault: it is a system, a stroke and a part, such as cooling/radiator", what);
	if (yaml_mapping_has_member (map, "at") == yaml_mapping_has_member (map, "zone"))
		return _lrg_terrain_rd_fail (rd, path, "has to have one of 'at' and 'zone'");
	if (yaml_mapping_has_member (map, "zone"))
	{
		if (!_lrg_terrain_rd_string (rd, yaml_mapping_get_member (map, "zone"), zone_path, &word))
			return FALSE;
		for (i = 0; i < G_N_ELEMENTS (zones); i++)
			if (strcmp (zones[i], word) == 0)
				zone = (gint) i;
		if (zone < 0)
			return _lrg_terrain_rd_fail (rd, zone_path, "'%s' is none of front, rear, left and right", word);
	}
	if (!_lrg_car_read_place (rd, map, path, "at", at) || !_lrg_car_read_number (rd, map, path, "gives", 0.001, 100.0, &gives))
		return FALSE;
	gone = 2.0 * gives;
	if (!_lrg_car_read_number (rd, map, path, "gone", 0.001, 200.0, &gone))
		return FALSE;
	if (!(gone > gives))
	{
		g_autofree gchar *gone_path = g_strconcat (path, "/gone", NULL);

		return _lrg_terrain_rd_fail (rd, gone_path, "has to be more than 'gives'");
	}
	add_rule (rules, what, zone, at[0], at[1], at[2], gives, gone);
	return TRUE;
}

static LrgCrashRules *
finish (GArray *rules)
{
	LrgCrashRules        *self = g_new0 (LrgCrashRules, 1);
	g_autoptr(GPtrArray)  names = g_ptr_array_new ();
	guint                 i, k;

	self->refs = 1;
	self->n_rules = rules->len;
	self->of = g_new0 (guint, rules->len + 1);
	for (i = 0; i < rules->len; i++)
	{
		const gchar *name = g_array_index (rules, LrgCrashRule, i).name;

		for (k = 0; k < names->len; k++)
			if (strcmp (g_ptr_array_index (names, k), name) == 0)
				break;
		if (k == names->len)
			g_ptr_array_add (names, g_strdup (name));
		self->of[i] = k;
	}
	self->n_names = names->len;
	g_ptr_array_add (names, NULL);
	self->names = (gchar **) g_ptr_array_steal (names, NULL);
	g_array_set_clear_func (rules, NULL);
	self->rules = (LrgCrashRule *) (gpointer) g_array_free (rules, FALSE);
	return self;
}

LrgCrashRules *
_lrg_crash_rules_read (TerrainReader             *rd,
                       YamlNode                  *node,
                       const LrgMotorVehicleSpec *spec)
{
	g_autoptr(GArray) own = g_array_new (FALSE, FALSE, sizeof (LrgCrashRule));
	GArray           *all;
	YamlSequence     *list = NULL;
	guint             i, k;

	g_array_set_clear_func (own, clear_rule);
	if (node != NULL)
	{
		if (!_lrg_terrain_rd_sequence (rd, node, "/crumple/breaks", &list))
			return NULL;
		if (yaml_sequence_get_length (list) > MOST_RULES)
		{
			(void) _lrg_terrain_rd_fail (rd, "/crumple/breaks", "has more than %u entries", MOST_RULES);
			return NULL;
		}
		for (i = 0; i < yaml_sequence_get_length (list); i++)
		{
			g_autofree gchar *path = g_strdup_printf ("/crumple/breaks/%u", i);

			if (!read_rule (rd, yaml_sequence_get_element (list, i), path, own))
				return NULL;
		}
	}
	/* what a file says of a part takes the place of all that is usual for it */
	all = g_array_new (FALSE, FALSE, sizeof (LrgCrashRule));
	g_array_set_clear_func (all, clear_rule);
	add_usual (all, spec);
	for (i = all->len; i-- > 0; )
		for (k = 0; k < own->len; k++)
			if (strcmp (g_array_index (all, LrgCrashRule, i).name, g_array_index (own, LrgCrashRule, k).name) == 0)
			{
				g_array_remove_index (all, i);
				break;
			}
	for (k = 0; k < own->len; k++)
	{
		const LrgCrashRule *rule = &g_array_index (own, LrgCrashRule, k);

		add_rule (all, rule->name, rule->zone, rule->at[0], rule->at[1], rule->at[2], rule->gives, rule->gone);
	}
	return finish (all);
}

LrgCrashRules *
_lrg_crash_rules_ref (LrgCrashRules *self)
{
	g_atomic_int_inc (&self->refs);
	return self;
}

void
_lrg_crash_rules_unref (LrgCrashRules *self)
{
	guint i;

	if (self == NULL || !g_atomic_int_dec_and_test (&self->refs))
		return;
	for (i = 0; i < self->n_rules; i++)
		g_free (self->rules[i].name);
	g_free (self->rules);
	g_free (self->of);
	g_strfreev (self->names);
	g_free (self);
}

gint
_lrg_crash_rules_find (const LrgCrashRules *self,
                       const gchar         *name)
{
	guint i;

	for (i = 0; i < self->n_names; i++)
		if (strcmp (self->names[i], name) == 0)
			return (gint) i;
	return -1;
}

void
_lrg_crash_rules_look (const LrgCrashRules *self,
                       LrgCrumple          *frame,
                       gdouble             *out)
{
	guint i;

	for (i = 0; i < self->n_names; i++)
		out[i] = 0.0;
	for (i = 0; i < self->n_rules; i++)
	{
		const LrgCrashRule *rule = &self->rules[i];
		gdouble             off[3], way;

		if (rule->zone >= 0)
			way = lrg_crumple_get_crush (frame, (guint) rule->zone);
		else
		{
			lrg_crumple_follow (frame, rule->at, off);
			way = sqrt (off[0] * off[0] + off[1] * off[1] + off[2] * off[2]);
		}
		way = CLAMP ((way - rule->gives) / (rule->gone - rule->gives), 0.0, 1.0);
		out[self->of[i]] = MAX (out[self->of[i]], way);
	}
}
