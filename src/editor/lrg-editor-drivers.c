/* lrg-editor-drivers.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Who drives and where, in the editor: fields and presets of drive-line3d, motor-driver3d and
 * machine-operator3d, what will not work, and the lines to see.  They belong to the vehicles,
 * see lrg-editor-vehicle.c, which asks here.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-math.h"
#include "lrg-editor-vehicle-private.h"
#include "../automotive/lrg-drive-line.h"
#include "../level/lrg-level.h"

#define LINE     "drive-line3d"
#define DRIVER   "motor-driver3d"
#define OPERATOR "machine-operator3d"

static const gchar *const types[] = { LINE, DRIVER, OPERATOR, NULL };

gboolean
editor_drivers_is_type (const gchar *type)
{
	return type != NULL && g_strv_contains (types, type);
}

static const EditorAirField fields[] = {
	{ LINE, "points", "Places, x y z; x y z (empty: the nodes below)", "Line", NULL },
	{ LINE, "closed", "Goes round", "Line", NULL },
	{ LINE, "width", "Wide by (m)", "Line", "range:0.5,1000,0.5" },
	{ LINE, "racing", "Cuts the bends, as in a race", "Racing", NULL },
	{ LINE, "margin", "Kept from the edges (m)", "Racing", "range:0,500,0.1" },
	{ LINE, "finds-way", "Looks for the way between its places", "Across Country", NULL },
	{ LINE, "cell", "Looks as finely as (m)", "Across Country", "range:0.25,50,0.25" },
	{ LINE, "clearance", "Kept from what is in the way (m)", "Across Country", "range:0,100,0.1" },
	{ LINE, "around", "Looks beside its places as far as (m)", "Across Country", "range:0,10000,1" },
	{ LINE, "pressure", "Tires press with (kPa)", "Across Country", "range:10,2000,10" },
	{ DRIVER, "line", "Drives along (name or GUID)", "Driver", NULL },
	{ DRIVER, "job", "What it does", "Driver", NULL },
	{ DRIVER, "laps", "Rounds of a closed line (0: for ever)", "Driver", "range:0,1000,1" },
	{ DRIVER, "right", "Its lane is right of the line by (m)", "Driver", "range:-1000,1000,0.25" },
	{ DRIVER, "most", "Never faster than (m/s)", "How It Drives", "range:0.1,200,0.5" },
	{ DRIVER, "aside", "Takes bends with (m/s2)", "How It Drives", "range:0.1,100,0.1" },
	{ DRIVER, "faster", "Gets faster by (m/s2)", "How It Drives", "range:0.1,100,0.1" },
	{ DRIVER, "slower", "Brakes with (m/s2)", "How It Drives", "range:0.1,100,0.1" },
	{ DRIVER, "backward", "Never faster backward than (m/s)", "How It Drives", "range:0.1,10,0.1" },
	{ DRIVER, "watches", "Minds what is in the way", "Others", NULL },
	{ DRIVER, "gap", "Leaves to who stands ahead (m)", "Others", "range:0,1000,0.5" },
	{ DRIVER, "headway", "Stays behind who drives ahead (s)", "Others", "range:0,60,0.1" },
	{ DRIVER, "locks", "Locks differentials where wheels spin", "Stuck", NULL },
	{ DRIVER, "tries", "Rocks free so often before it gives up", "Stuck", "range:0,1000,1" },
	{ OPERATOR, "job", "What it does", "Operator", NULL },
	{ OPERATOR, "from", "Cuts at (name or GUID)", "Operator", NULL },
	{ OPERATOR, "to", "The earth goes to (name or GUID)", "Operator", NULL },
	{ OPERATOR, "depth", "How deep it is to be (m)", "Hole", "range:0.01,20,0.05" },
	{ OPERATOR, "bite", "Deeper each time by (m, 0: usual)", "Hole", "range:0,2,0.01" },
	{ OPERATOR, "length", "How long the hole is (m)", "Hole", "range:1,10,0.1" },
	{ OPERATOR, "times", "Passes or buckets at most (0: until deep enough)", "Hole", "range:0,1000,1" }
};

const EditorAirField *
editor_drivers_field (const gchar *type,
                      const gchar *property)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (fields); i++)
		if (g_strcmp0 (fields[i].type, type) == 0 && g_strcmp0 (fields[i].property, property) == 0)
			return &fields[i];
	return NULL;
}

static const EditorAirPreset presets[] = {
	{ LINE, "Road with two lanes", "width=7;racing=FALSE;finds-way=FALSE" },
	{ LINE, "Racing line", "width=10;racing=TRUE;margin=1.5;finds-way=FALSE" },
	{ LINE, "Way across country", "width=4;racing=FALSE;finds-way=TRUE;cell=1;clearance=2;around=30" },
	{ DRIVER, "Calm", "job=follow;aside=2;faster=1.5;slower=2.5;most=14;watches=TRUE;gap=5;headway=2" },
	{ DRIVER, "As most drive", "job=follow;aside=3;faster=2.5;slower=3.5;most=25;watches=TRUE;gap=4;headway=1.2" },
	{ DRIVER, "Races", "job=follow;aside=8;faster=10;slower=7;most=80;watches=TRUE;gap=2;headway=0.3" },
	{ DRIVER, "Drifts", "job=drift;aside=8;faster=10;slower=6;most=25" },
	{ DRIVER, "In a convoy, off the road", "job=follow;aside=1.5;faster=1.5;slower=2;most=6;watches=TRUE;gap=8;headway=2;locks=TRUE;tries=6" },
	{ DRIVER, "Backs up", "job=reverse;backward=1.5" },
	{ OPERATOR, "Pushes a slot", "job=push;depth=0.3;bite=0;times=0" },
	{ OPERATOR, "Fills a hole", "job=fill;depth=0.3;bite=0;times=0" },
	{ OPERATOR, "Digs a hole", "job=dig;depth=1;bite=0;length=2.6;times=0" }
};

const EditorAirPreset *
editor_drivers_presets (const gchar *type,
                        guint       *out_n)
{
	const EditorAirPreset *first = NULL;
	guint                  i;

	*out_n = 0;
	for (i = 0; i < G_N_ELEMENTS (presets); i++)
		if (g_strcmp0 (presets[i].type, type) == 0)
		{
			if (first == NULL)
				first = &presets[i];
			(*out_n)++;
		}
	return first;
}

/* ==== where they go ==== */

static gboolean
is_on (LrgComponentDesc *desc,
       const gchar      *property)
{
	const GValue *stored = lrg_component_desc_get_value (desc, property);

	if (stored == NULL)
		return FALSE;
	if (G_VALUE_HOLDS_BOOLEAN (stored))
		return g_value_get_boolean (stored);
	return G_VALUE_HOLDS_STRING (stored) && g_value_get_string (stored) != NULL && g_ascii_strcasecmp (g_value_get_string (stored), "true") == 0;
}

/* the name of a choice, whether it is kept as a word or as a number of its enum */
static gboolean
is_job (LrgComponentDesc *desc,
        const gchar      *which,
        const gchar      *first)
{
	const GValue *stored = lrg_component_desc_get_value (desc, "job");

	if (stored != NULL && G_VALUE_HOLDS_ENUM (stored))
	{
		g_autoptr(GEnumClass)  klass = g_type_class_ref (G_VALUE_TYPE (stored));
		const GEnumValue      *is = g_enum_get_value (klass, g_value_get_enum (stored));

		return is != NULL && strcmp (is->value_nick, which) == 0;
	}
	return strcmp (editor_air_word (desc, "job", first), which) == 0;
}

typedef struct
{
	const gchar *name;
	LrgNode     *is;
} Naming;

static gboolean
has_name (LrgNode  *node,
          gpointer  data)
{
	Naming *of = data;

	if (g_strcmp0 (lrg_node_get_name (node), of->name) != 0)
		return TRUE;
	of->is = node;
	return FALSE;
}

/* the node of that GUID or name, as the components look for it in a world */
static LrgNode *
named (LrgNode     *node,
       const gchar *name)
{
	Naming   of = { name, NULL };
	LrgNode *root = node;

	if (*name == '\0')
		return NULL;
	while (lrg_node_get_parent (root) != NULL)
		root = lrg_node_get_parent (root);
	of.is = lrg_node_find_by_guid (root, name);
	if (of.is == NULL)
		(void) lrg_node_foreach (root, has_name, &of);
	return of.is;
}

/* x, y and z of all places in the level; NULL when what it says cannot be read */
static GArray *
places_of (LrgNode          *node,
           LrgComponentDesc *desc)
{
	g_autoptr(GArray) all = g_array_new (FALSE, FALSE, sizeof (gfloat));
	const gchar      *text = editor_air_word (desc, "points", "");
	gfloat            m[16];
	guint             i;

	if (strspn (text, " \t\n") == strlen (text))
	{
		GPtrArray *below = lrg_node_get_children (node);

		for (i = 0; below != NULL && i < below->len; i++)
		{
			lrg_editor_node_get_world_matrix (g_ptr_array_index (below, i), m);
			g_array_append_vals (all, &m[12], 3);
		}
		return g_steal_pointer (&all);
	}
	lrg_editor_node_get_world_matrix (node, m);
	{
		g_auto(GStrv) parts = g_strsplit (text, ";", -1);

		for (i = 0; parts[i] != NULL; i++)
		{
			const gchar *at = g_strstrip (parts[i]);
			gfloat       is[3], there[3];
			guint        k;

			if (*at == '\0')
				continue;
			for (k = 0; k < 3; k++)
			{
				gchar         *end;
				const gdouble  number = g_ascii_strtod (at, &end);

				if (end == at || !(fabs (number) <= 1e7))
					return NULL;
				is[k] = (gfloat) number;
				while (*end == ',' || g_ascii_isspace (*end))
					end++;
				at = end;
			}
			if (*at != '\0')
				return NULL;
			lrg_editor_math_transform_point (m, is, there);
			g_array_append_vals (all, there, 3);
		}
	}
	return g_steal_pointer (&all);
}

static void
draw_step (LrgDebugDraw   *draw,
           const gdouble  *a,
           const gdouble  *b,
           const GrlColor *color)
{
	const GrlVector3 from = { (gfloat) a[0], (gfloat) a[1] + 0.05f, (gfloat) a[2] }, to = { (gfloat) b[0], (gfloat) b[1] + 0.05f, (gfloat) b[2] };

	lrg_debug_draw_line (draw, &from, &to, color, 0.0f);
}

/* the curve that is driven with both of its edges; between places that a way is looked for
 * only what is known here, which is straight on */
static void
draw_line (LrgDebugDraw     *draw,
           LrgNode          *node,
           LrgComponentDesc *desc)
{
	static const GrlColor   middle = { 110, 190, 255, 255 }, edge = { 110, 190, 255, 110 };
	g_autoptr(GArray)       places = places_of (node, desc);
	g_autoptr(LrgDriveLine) line = NULL;
	const gboolean          closed = is_on (desc, "closed");
	const gdouble           width = lrg_component_desc_get_value (desc, "width") != NULL ? editor_air_number (desc, "width") : 7.0;
	gdouble                 before[3][3] = { { 0.0 } };
	guint                   steps, i, k;

	if (places == NULL || places->len < 6u)
		return;
	for (i = 0; i < places->len; i += 3u)
	{
		const GrlVector3 at = { g_array_index (places, gfloat, i), g_array_index (places, gfloat, i + 1u), g_array_index (places, gfloat, i + 2u) };

		lrg_debug_draw_sphere (draw, &at, 0.2f, &middle, 0.0f);
	}
	if (is_on (desc, "finds-way"))
	{
		const guint n = places->len / 3u;

		for (i = 0; i + (closed ? 0u : 1u) < n; i++)
		{
			const gfloat  *a = &g_array_index (places, gfloat, 3u * i), *b = &g_array_index (places, gfloat, 3u * ((i + 1u) % n));
			const gdouble  from[3] = { (gdouble) a[0], (gdouble) a[1], (gdouble) a[2] }, to[3] = { (gdouble) b[0], (gdouble) b[1], (gdouble) b[2] };

			draw_step (draw, from, to, &edge);
		}
		return;
	}
	line = lrg_drive_line_new ((const gfloat *) (gconstpointer) places->data, places->len, closed && places->len >= 9u, CLAMP (width, 0.5, 1000.0), NULL);
	if (line == NULL)
		return;
	steps = (guint) CLAMP (lrg_drive_line_get_length (line) / 2.0, 8.0, 400.0);
	for (i = 0; i <= steps; i++)
	{
		LrgDriveLinePoint at;
		gdouble           now[3][3];

		lrg_drive_line_sample (line, lrg_drive_line_get_length (line) * i / steps, &at);
		for (k = 0; k < 3; k++)
		{
			const gdouble right = 0.5 * at.width * ((gdouble) k - 1.0);

			now[k][0] = at.position[0] - at.way[2] * right;
			now[k][1] = at.position[1];
			now[k][2] = at.position[2] + at.way[0] * right;
			if (i > 0)
				draw_step (draw, before[k], now[k], k == 1 ? &middle : &edge);
		}
		memcpy (before, now, sizeof before);
	}
}

static gboolean
draw_node (LrgNode  *node,
           gpointer  data)
{
	static const GrlColor cuts = { 240, 110, 80, 255 }, heap = { 190, 150, 90, 255 };
	static const gchar   *const ends[2] = { "from", "to" };
	LrgDebugDraw         *draw = data;
	GPtrArray            *components = lrg_node_get_components (node);
	guint                 i, k;

	for (i = 0; i < components->len; i++)
	{
		LrgComponentDesc *desc = g_ptr_array_index (components, i);
		const gchar      *type = lrg_component_desc_get_type_name (desc);

		if (g_strcmp0 (type, LINE) == 0)
			draw_line (draw, node, desc);
		if (g_strcmp0 (type, OPERATOR) != 0)
			continue;
		for (k = 0; k < 2; k++)
		{
			LrgNode          *there = named (node, editor_air_word (desc, ends[k], ""));
			const GrlVector3  up = { 0.0f, 1.0f, 0.0f };
			GrlVector3        at;
			gfloat            m[16];

			if (there == NULL)
				continue;
			lrg_editor_node_get_world_matrix (there, m);
			at.x = m[12];
			at.y = m[13] + 0.05f;
			at.z = m[14];
			lrg_debug_draw_circle (draw, &at, &up, 0.8f, k == 0 ? &cuts : &heap, 0.0f);
			lrg_debug_draw_text (draw, &at, k == 0 ? "cuts" : "earth", k == 0 ? &cuts : &heap, 0.0f);
		}
	}
	return TRUE;
}

void
editor_drivers_draw (LrgEditor    *editor,
                     LrgDebugDraw *draw)
{
	LrgLevel *level = lrg_editor_get_level (editor);

	if (level != NULL && lrg_level_get_root (level) != NULL)
		(void) lrg_node_foreach (lrg_level_get_root (level), draw_node, draw);
}

/* ==== what will not work ==== */

static void
check_line (GArray           *out,
            LrgNode          *node,
            LrgComponentDesc *desc)
{
	g_autoptr(GArray) places = places_of (node, desc);

	if (places == NULL)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "line-points", node, "The points of %s cannot be read: x y z; x y z", lrg_node_get_name (node));
	else if (places->len < 6u)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "line-short", node, "%s has %u place%s: it takes two, in points or as nodes below it", lrg_node_get_name (node), places->len / 3u,
		                           places->len == 3u ? "" : "s");
	else if (is_on (desc, "closed") && places->len < 9u)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "line-short", node, "%s has two places and cannot go round: it takes three", lrg_node_get_name (node));
}

static void
check_driver (GArray           *out,
              LrgNode          *node,
              LrgComponentDesc *desc)
{
	const gchar *name = lrg_node_get_name (node), *line = editor_air_word (desc, "line", "");
	LrgNode     *there = named (node, line);

	if (lrg_node_find_component (node, "motor-vehicle3d") == NULL)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "driver-no-car", node, "%s has a motor-driver3d and no motor-vehicle3d to drive", name);
	if (is_job (desc, "rest", "follow"))
		return;
	/* a program may give it one while it plays */
	if (*line == '\0')
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "driver-no-line", node, "The driver of %s has no line, so it stays where it is", name);
	else if (there == NULL)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "driver-no-line", node, "The driver of %s follows %s, and no node has that name or GUID", name, line);
	else if (lrg_node_find_component (there, LINE) == NULL)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "driver-no-line", node, "The driver of %s follows %s, which has no drive-line3d", name, lrg_node_get_name (there));
}

static void
check_operator (GArray           *out,
                LrgNode          *node,
                LrgComponentDesc *desc)
{
	static const gchar *const ends[2] = { "from", "to" };
	const gchar              *name = lrg_node_get_name (node);
	LrgNode                  *there[2];
	guint                     k;

	if (lrg_node_find_component (node, "track-drive3d") == NULL)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "operator-no-machine", node, "%s has a machine-operator3d and no track-drive3d: put it on the node of the machine", name);
	if (is_job (desc, "rest", "rest"))
		return;
	for (k = 0; k < 2; k++)
	{
		const gchar *where = editor_air_word (desc, ends[k], "");

		there[k] = named (node, where);
		if (there[k] == NULL)
			editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "operator-no-place", node, *where == '\0' ? "%s does not know %s where%s" : "%s works %s %s, and no node has that name or GUID", name, ends[k], where);
	}
	if (there[0] != NULL && there[1] != NULL && (is_job (desc, "push", "rest") || is_job (desc, "fill", "rest")))
	{
		gfloat a[16], b[16];
		gdouble apart;

		lrg_editor_node_get_world_matrix (there[0], a);
		lrg_editor_node_get_world_matrix (there[1], b);
		apart = hypot ((gdouble) (b[12] - a[12]), (gdouble) (b[14] - a[14]));
		if (apart < 3.0)
			editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "operator-near", node, "%s pushes over %.1f m: it takes 3 m to cut and to carry", name, apart);
	}
}

static gboolean
check_node (LrgNode  *node,
            gpointer  data)
{
	GPtrArray *components = lrg_node_get_components (node);
	guint      i;

	for (i = 0; i < components->len; i++)
	{
		LrgComponentDesc *desc = g_ptr_array_index (components, i);
		const gchar      *type = lrg_component_desc_get_type_name (desc);

		if (g_strcmp0 (type, LINE) == 0)
			check_line (data, node, desc);
		else if (g_strcmp0 (type, DRIVER) == 0)
			check_driver (data, node, desc);
		else if (g_strcmp0 (type, OPERATOR) == 0)
			check_operator (data, node, desc);
	}
	return TRUE;
}

void
editor_drivers_check (LrgNode *below,
                      GArray  *out)
{
	(void) lrg_node_foreach (below, check_node, out);
}

/* ==== to begin with ==== */

LrgNode *
editor_drivers_make_line (void)
{
	static const gfloat  none[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	LrgNode             *line = editor_air_make_node ("Line", LINE ":width=7", none, none);
	guint                i;

	for (i = 0; i < 4; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("place-%u", i + 1u);
		LrgNode          *place = lrg_node_new (name);

		lrg_node_set_location_xyz (place, 15.0f * (gfloat) i, 0.0f, i == 1 || i == 2 ? 4.0f : 0.0f);
		lrg_node_add_child (line, place);
		g_object_unref (place);
	}
	return line;
}
