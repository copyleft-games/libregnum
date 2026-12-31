/* lrg-editor-firearm.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-air-private.h"
#include "lrg-editor-firearm-private.h"
#include "lrg-editor-selection.h"
#include "lrg-editor-server-params-private.h"
#include "lrg-editor-server-private.h"
#include "../audio/lrg-audio-dsp-private.h"
#include "../level/lrg-level.h"

#define GUN_TYPE "firearm3d"
#define ROOM     (293.15)       /* K */
#define WIND     (5.0)          /* m/s, from the left */
#define MOMENT   (1.0 / 240.0)  /* s */

LrgComponentDesc *
editor_firearm_desc (LrgNode *node,
                     guint   *out_index)
{
	LrgComponentDesc *desc = lrg_node_find_component (node, GUN_TYPE);

	if (desc != NULL && out_index != NULL)
		(void) g_ptr_array_find (lrg_node_get_components (node), desc, out_index);
	return desc;
}

LrgNode *
editor_firearm_of (LrgNode *node)
{
	while (node != NULL && editor_firearm_desc (node, NULL) == NULL)
		node = lrg_node_get_parent (node);
	return node;
}

static gboolean
collect (LrgNode  *node,
         gpointer  user_data)
{
	if (editor_firearm_desc (node, NULL) != NULL)
		g_ptr_array_add (user_data, node);
	return TRUE;
}

GPtrArray *
editor_firearm_in_level (LrgEditor *editor)
{
	GPtrArray *all = g_ptr_array_new ();
	LrgLevel  *level = lrg_editor_get_level (editor);

	if (level != NULL && lrg_level_get_root (level) != NULL)
		lrg_node_foreach (lrg_level_get_root (level), collect, all);
	return all;
}

LrgFirearm *
editor_firearm_load (const gchar  *project_dir,
                     const gchar  *text,
                     GError      **error)
{
	if (text == NULL || *text == '\0')
	{
		g_set_error_literal (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE, "it does not say which firearm it is");
		return NULL;
	}
	if (g_str_has_suffix (text, ".yaml") && !g_path_is_absolute (text) && project_dir != NULL)
	{
		g_autofree gchar *path = g_build_filename (project_dir, text, NULL);

		return lrg_firearm_new_from_file (path, error);
	}
	return lrg_firearm_find (text, error);
}

gboolean
editor_firearm_give (LrgEditor    *editor,
                     LrgNode      *node,
                     const gchar  *firearm,
                     GError      **error)
{
	guint index = 0;

	if (node == NULL || lrg_node_get_parent (node) == NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "Select a node first: the one that is the gun");
		return FALSE;
	}
	if (editor_firearm_desc (node, &index) == NULL)
	{
		g_autoptr(LrgComponentDesc) desc = lrg_component_desc_new (GUN_TYPE);

		lrg_component_desc_set_string (desc, "firearm", firearm);
		lrg_editor_add_component (editor, node, desc);
	}
	else
	{
		g_auto(GValue) value = G_VALUE_INIT;

		g_value_init (&value, G_TYPE_STRING);
		g_value_set_string (&value, firearm);
		(void) lrg_editor_set_component_value (editor, node, index, "firearm", &value, FALSE);
	}
	return TRUE;
}

/* ==========================================================================
 * On paper
 * ========================================================================== */

GArray *
editor_firearm_table (LrgFirearm *firearm)
{
	/* where it still matters: a pistol and shot, or a rifle */
	static const gdouble near[] = { 0.0, 10.0, 25.0, 50.0, 75.0, 100.0, 150.0 };
	static const gdouble far[] = { 0.0, 50.0, 100.0, 200.0, 300.0, 500.0, 800.0 };
	GArray            *out = g_array_new (FALSE, TRUE, sizeof (EditorFirearmLine));
	LrgCartridge      *cartridge = lrg_firearm_get_cartridge (firearm);
	LrgFirearmHandling handling;
	LrgTrajectoryBody  body;
	LrgBarrelSpec      barrel;
	LrgActionSpec      parts;
	LrgInteriorSetup   setup;
	LrgInteriorShot    shot;
	LrgTrajectoryAir   still, windy;
	LrgTrajectory      one, blown;
	const gdouble     *rows;
	gdouble            up, aside = 0.0;
	gdouble            from[3], velocity[3];
	guint              i, k;

	lrg_firearm_get_handling (firearm, &handling);
	lrg_firearm_get_bullet (firearm, &body);
	lrg_firearm_get_barrel (firearm, &barrel);
	lrg_firearm_get_action (firearm, &parts);
	lrg_interior_setup_init (&setup, barrel.length);
	setup.port = parts.port;
	setup.gap = parts.gap;
	lrg_interior_fire (cartridge, &setup, &shot);
	lrg_trajectory_air_init (&still);
	windy = still;
	windy.wind[0] = WIND;
	up = lrg_trajectory_find_elevation (&body, &still, shot.speed, barrel.twist, handling.sight, handling.zero, &aside);
	if (!isfinite (up))
		up = aside = 0.0;
	/* along -Z, with the sight at 0 */
	from[0] = from[2] = 0.0;
	from[1] = -handling.sight;
	velocity[0] = -shot.speed * cos (up) * sin (aside);
	velocity[1] = shot.speed * sin (up);
	velocity[2] = -shot.speed * cos (up) * cos (aside);
	lrg_trajectory_init (&one, &body, from, velocity, barrel.twist);
	blown = one;
	rows = handling.stock && body.curve != LRG_DRAG_CURVE_BALL ? far : near;
	for (i = 0; i < G_N_ELEMENTS (near); i++)
	{
		EditorFirearmLine line;

		while (-one.position[2] < rows[i] && one.time < 20.0)
		{
			const gdouble left = (rows[i] + one.position[2]) / MAX (-one.velocity[2], 1.0);
			const gdouble dt = CLAMP (left, 1e-6, 0.005);

			(void) lrg_trajectory_step (&one, &body, &still, dt);
			(void) lrg_trajectory_step (&blown, &body, &windy, dt);
		}
		line.distance = rows[i];
		line.time = one.time;
		line.speed = 0.0;
		for (k = 0; k < 3; k++)
			line.speed += one.velocity[k] * one.velocity[k];
		line.energy = 0.5 * one.mass * line.speed;
		line.speed = sqrt (line.speed);
		line.high = one.position[1];
		line.drifts = blown.position[0] - one.position[0];
		g_array_append_val (out, line);
	}
	return out;
}

/* ==========================================================================
 * A series
 * ========================================================================== */

GArray *
editor_firearm_fire (LrgFirearm          *firearm,
                     guint                shots,
                     gdouble              rate,
                     gdouble              distance,
                     EditorFirearmSeries *out)
{
	const LrgBarrelAir   air = { ROOM, 0.0, 0.0 };
	const gdouble        every = 60.0 / CLAMP (rate, 1.0, 1200.0);
	GArray              *hits = g_array_new (FALSE, TRUE, sizeof (EditorFirearmHit));
	g_autoptr(LrgAction) action = NULL;
	LrgActionSpec        parts;
	LrgBarrelSpec        barrel;
	LrgCartridgeSpec     round;
	LrgBarrelHeat        heat;
	LrgFirearmDirt       dirt;
	guint64              rng = 0x5eedu;
	gdouble              time = 0.0, next = 0.0, squares = 0.0, last;
	gboolean             pulled = FALSE;
	guint                i, k, flown = 0;

	memset (out, 0, sizeof *out);
	shots = MIN (shots, EDITOR_FIREARM_MOST_SHOTS);
	lrg_firearm_get_action (firearm, &parts);
	lrg_firearm_get_barrel (firearm, &barrel);
	lrg_cartridge_get_spec (lrg_firearm_get_cartridge (firearm), &round);
	action = lrg_action_new (&parts, lrg_firearm_get_cartridge (firearm), NULL);
	if (action == NULL)
		return hits;
	lrg_barrel_heat_init (&heat, ROOM);
	lrg_firearm_dirt_init (&dirt);
	(void) lrg_action_do (action, LRG_ACTION_HAND_RACK);
	/* who waits longer than half a minute for each shot waits for ever */
	last = 30.0 * (shots + 1u) + every * shots;
	while (out->shots < shots && time < last)
	{
		LrgActionState   state;
		LrgActionReading now;
		LrgActionEvent   events;

		lrg_action_state_init (&state);
		lrg_firearm_dirt_get_state (&dirt, &heat, &parts, &round, &state);
		lrg_action_set_state (action, &state);
		lrg_action_read (action, &now);
		if (!pulled && now.hand == LRG_ACTION_HAND_NONE)
		{
			const LrgActionHand hand = lrg_action_get_remedy (action);

			if (hand != LRG_ACTION_HAND_NONE)
				(void) lrg_action_do (action, hand);
			else if (time >= next && now.loaded && !now.spent)
			{
				pulled = TRUE;
				next = time + every;
			}
		}
		/* a finger lets go after a while, whatever happened */
		else if (pulled && time >= next - 0.4 * every)
			pulled = FALSE;
		lrg_action_set_trigger (action, pulled);
		events = lrg_action_step (action, MOMENT);
		if (events & LRG_ACTION_EVENT_JAMMED)
		{
			lrg_action_read (action, &now);
			out->jams++;
			out->jam_kinds[MIN ((guint) now.jam, G_N_ELEMENTS (out->jam_kinds) - 1u)]++;
		}
		if (events & LRG_ACTION_EVENT_FIRED)
		{
			EditorFirearmHit hit;
			LrgInteriorShot  shot;
			const gdouble    wide = 1.4142 * lrg_barrel_heat_get_spread (&heat, &barrel) * sqrt (lrg_dsp_rng_unit (&rng));
			const gdouble    turn = 2.0 * G_PI * lrg_dsp_rng_unit (&rng);

			(void) lrg_action_get_shot (action, &shot);
			hit.speed = shot.stuck ? 0.0 : shot.speed;
			hit.at[0] = distance * wide * cos (turn);
			hit.at[1] = distance * (wide * sin (turn) + lrg_barrel_heat_get_bend (&heat, &barrel));
			lrg_barrel_heat_fire (&heat, &barrel, &shot);
			lrg_firearm_dirt_fire (&dirt, &parts, &round, &shot);
			hit.hot = heat.kelvin[LRG_BARREL_LAYERS - 1] - 273.15;
			g_array_append_val (hits, hit);
			out->shots++;
		}
		(void) lrg_barrel_heat_step (&heat, &barrel, &air, MOMENT);
		lrg_firearm_dirt_step (&dirt, heat.kelvin[LRG_BARREL_LAYERS - 1], MOMENT);
		time += MOMENT;
	}
	out->seconds = time;
	out->hot = heat.kelvin[LRG_BARREL_LAYERS - 1] - 273.15;
	for (i = 0; i < hits->len; i++)
	{
		const EditorFirearmHit *a = &g_array_index (hits, EditorFirearmHit, i);

		if (!(a->speed > 0.0))
			continue;
		flown++;
		out->speed += a->speed;
		squares += a->speed * a->speed;
		for (k = 0; k < i; k++)
		{
			const EditorFirearmHit *b = &g_array_index (hits, EditorFirearmHit, k);

			if (b->speed > 0.0)
				out->group = MAX (out->group, hypot (a->at[0] - b->at[0], a->at[1] - b->at[1]));
		}
	}
	if (flown > 0)
	{
		out->speed /= flown;
		out->spread = sqrt (MAX (squares / flown - out->speed * out->speed, 0.0));
	}
	return hits;
}

/* ==========================================================================
 * What will not work
 * ========================================================================== */

static void
clear_finding (gpointer data)
{
	g_free (((EditorVehicleFinding *) data)->text);
}

static gint
worst_first (gconstpointer a,
             gconstpointer b)
{
	return (gint) ((const EditorVehicleFinding *) b)->weight - (gint) ((const EditorVehicleFinding *) a)->weight;
}

typedef struct
{
	const gchar *type;       /* of a component, or NULL */
	const gchar *name;       /* of a node, or NULL */
	LrgNode     *found;
} Seek;

static gboolean
seek (LrgNode  *node,
      gpointer  user_data)
{
	Seek *what = user_data;

	if (what->found == NULL && ((what->type != NULL && lrg_node_find_component (node, what->type) != NULL) ||
	                            (what->name != NULL && g_strcmp0 (lrg_node_get_name (node), what->name) == 0)))
		what->found = node;
	return what->found == NULL;
}

static LrgNode *
below (LrgNode     *node,
       const gchar *type,
       const gchar *name)
{
	Seek what = { type, name, NULL };

	lrg_node_foreach (node, seek, &what);
	return what.found;
}

static void
check_one (GArray      *out,
           const gchar *project_dir,
           LrgNode     *node)
{
	LrgComponentDesc     *desc = editor_firearm_desc (node, NULL);
	const gchar          *name = lrg_node_get_name (node) != NULL ? lrg_node_get_name (node) : "It";
	g_autoptr(GError)     error = NULL;
	g_autoptr(LrgFirearm) firearm = editor_firearm_load (project_dir, editor_air_word (desc, "firearm", ""), &error);
	LrgFirearmHandling    handling;
	LrgFirearmPart        part;
	GString              *missing;
	guint                 i;

	if (firearm == NULL)
	{
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "firearm", node, "%s is no gun that can be read: %s", name, error->message);
		return;
	}
	if (below (node, "air-gun3d", NULL) == NULL)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "no-muzzle", node, "%s has no air-gun3d below it: its parts move, and no bullet, flame or bang comes out", name);
	missing = g_string_new (NULL);
	for (i = 0; lrg_firearm_get_part (firearm, i, &part); i++)
		if (below (node, NULL, part.node) == NULL)
			g_string_append_printf (missing, "%s%s", missing->len > 0 ? ", " : "", part.node);
	if (missing->len > 0)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_INFO, "parts", node, "The model of %s has no %s: nothing is seen to move there", name, missing->str);
	g_string_free (missing, TRUE);
	lrg_firearm_get_handling (firearm, &handling);
	if (below (node, NULL, "GripRight") == NULL || (handling.hands > 1u && below (node, NULL, "GripLeft") == NULL))
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_INFO, "grips", node, "%s has no GripRight and GripLeft: a shooter3d has nothing to hold it by", name);
}

GArray *
editor_firearm_check (LrgEditor   *editor,
                      const gchar *project_dir,
                      LrgNode     *node)
{
	GArray *out = g_array_new (FALSE, TRUE, sizeof (EditorVehicleFinding));

	g_array_set_clear_func (out, clear_finding);
	if (node != NULL)
		check_one (out, project_dir, node);
	else
	{
		g_autoptr(GPtrArray) all = editor_firearm_in_level (editor);
		guint                i;

		for (i = 0; i < all->len; i++)
			check_one (out, project_dir, g_ptr_array_index (all, i));
	}
	g_array_sort (out, worst_first);
	return out;
}

/* ==========================================================================
 * firearm.*
 * ========================================================================== */

/* the node that a method means: the one it names, the selected one, or the only one */
static LrgNode *
named (LrgEditor   *editor,
       JsonObject  *params,
       GError     **error)
{
	g_autoptr(GPtrArray) all = NULL;
	const gchar         *ref;
	LrgNode             *node;

	if (!sp_str (params, "node", FALSE, &ref, error))
		return NULL;
	if (ref != NULL)
	{
		node = lrg_editor_find_node (editor, ref);
		if (node == NULL)
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No node '%s'", ref);
		return node;
	}
	node = editor_firearm_of (lrg_editor_selection_get_primary (lrg_editor_get_selection (editor)));
	if (node != NULL)
		return node;
	all = editor_firearm_in_level (editor);
	if (all->len == 1)
		return g_ptr_array_index (all, 0);
	g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
	             all->len == 0 ? "Nothing in this level has a firearm3d" : "Which? Name the node: there are %u firearms", all->len);
	return NULL;
}

/* the gun that a method means: `firearm`, or that of a node */
static LrgFirearm *
meant (LrgEditorServer  *server,
       JsonObject       *params,
       const gchar     **out_text,
       GError          **error)
{
	LrgNode *node;

	if (!sp_str (params, "firearm", FALSE, out_text, error))
		return NULL;
	if (*out_text == NULL)
	{
		node = named (lrg_editor_server_get_editor (server), params, error);
		if (node == NULL)
			return NULL;
		if (editor_firearm_desc (node, NULL) == NULL)
		{
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "'%s' has no firearm3d: firearm.give gives it one", lrg_node_get_name (node));
			return NULL;
		}
		*out_text = editor_air_word (editor_firearm_desc (node, NULL), "firearm", "");
	}
	return editor_firearm_load (lrg_editor_server_get_project_dir (server), *out_text, error);
}

static void
set_number (JsonObject  *o,
            const gchar *key,
            gdouble      v)
{
	/* a tenth of a thousandth is plenty, and JSON has no numbers that are none */
	if (isfinite (v))
		json_object_set_double_member (o, key, round (v * 1e4) / 1e4);
}

/* firearm.list: the guns of the level, and those that there are */
static JsonNode *
m_list (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	g_autoptr(GPtrArray) all = editor_firearm_in_level (lrg_editor_server_get_editor (server));
	g_auto(GStrv)        names = lrg_firearm_list ();
	JsonObject          *o = json_object_new ();
	JsonArray           *a = json_array_new ();
	guint                i;

	(void) params;
	(void) user_data;
	(void) error;
	for (i = 0; i < all->len; i++)
	{
		LrgNode    *node = g_ptr_array_index (all, i);
		JsonObject *r = json_object_new ();

		json_object_set_string_member (r, "node", lrg_node_get_guid (node));
		json_object_set_string_member (r, "name", lrg_node_get_name (node) != NULL ? lrg_node_get_name (node) : "");
		json_object_set_string_member (r, "firearm", editor_air_word (editor_firearm_desc (node, NULL), "firearm", ""));
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "in_level", a);
	a = json_array_new ();
	for (i = 0; names[i] != NULL; i++)
		json_array_add_string_element (a, names[i]);
	json_object_set_array_member (o, "firearms", a);
	return sp_node (o);
}

/* firearm.info {node? | firearm?}: pressure, speed, and where it hits */
static JsonNode *
m_info (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	const gchar          *text;
	g_autoptr(LrgFirearm) firearm = meant (server, params, &text, error);
	g_autoptr(GArray)     lines = NULL;
	GEnumClass           *kinds;
	LrgFirearmHandling    handling;
	LrgCartridgeSpec      round;
	LrgBarrelSpec         barrel;
	LrgActionSpec         parts;
	LrgInteriorSetup      setup;
	LrgInteriorShot       shot;
	JsonObject           *o;
	JsonArray            *a;
	guint                 i;

	(void) user_data;
	if (firearm == NULL)
		return NULL;
	lrg_firearm_get_handling (firearm, &handling);
	lrg_firearm_get_barrel (firearm, &barrel);
	lrg_firearm_get_action (firearm, &parts);
	lrg_cartridge_get_spec (lrg_firearm_get_cartridge (firearm), &round);
	lrg_interior_setup_init (&setup, barrel.length);
	setup.port = parts.port;
	setup.gap = parts.gap;
	lrg_interior_fire (lrg_firearm_get_cartridge (firearm), &setup, &shot);
	o = json_object_new ();
	json_object_set_string_member (o, "firearm", text);
	json_object_set_string_member (o, "name", lrg_firearm_get_name (firearm) != NULL ? lrg_firearm_get_name (firearm) : text);
	kinds = g_type_class_ref (LRG_TYPE_ACTION_KIND);
	json_object_set_string_member (o, "action", g_enum_get_value (kinds, parts.kind)->value_nick);
	g_type_class_unref (kinds);
	json_object_set_int_member (o, "capacity", parts.capacity);
	set_number (o, "mass", handling.mass);
	set_number (o, "barrel", barrel.length);
	set_number (o, "zero", handling.zero);
	set_number (o, "bullet_g", 1e3 * round.bullet_mass);
	json_object_set_int_member (o, "pellets", round.n_pellets);
	set_number (o, "speed", shot.speed);
	set_number (o, "energy", 0.5 * round.bullet_mass * shot.speed * shot.speed);
	set_number (o, "pressure_mpa", 1e-6 * shot.peak);
	set_number (o, "muzzle_mpa", 1e-6 * shot.muzzle);
	set_number (o, "in_barrel_ms", 1e3 * shot.time);
	set_number (o, "recoil_ns", shot.push);
	lines = editor_firearm_table (firearm);
	a = json_array_new ();
	for (i = 0; i < lines->len; i++)
	{
		const EditorFirearmLine *line = &g_array_index (lines, EditorFirearmLine, i);
		JsonObject              *r = json_object_new ();

		set_number (r, "distance", line->distance);
		set_number (r, "time", line->time);
		set_number (r, "speed", line->speed);
		set_number (r, "energy", line->energy);
		set_number (r, "high_cm", 1e2 * line->high);
		set_number (r, "wind_cm", 1e2 * line->drifts);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "flight", a);
	return sp_node (o);
}

/* firearm.fire {node? | firearm?, shots?, rate?, distance?}: a series on the bench */
static JsonNode *
m_fire (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	const gchar          *text;
	g_autoptr(LrgFirearm) firearm = NULL;
	g_autoptr(GArray)     hits = NULL;
	GEnumClass           *jams;
	EditorFirearmSeries   series;
	gdouble               rate = 30.0, distance = 25.0, shots = 10.0;
	JsonObject           *o, *r;
	JsonArray            *a;
	guint                 i;

	(void) user_data;
	if (!sp_num (params, "shots", 1.0, EDITOR_FIREARM_MOST_SHOTS, &shots, error) || !sp_num (params, "rate", 1.0, 1200.0, &rate, error) ||
	    !sp_num (params, "distance", 1.0, 2000.0, &distance, error))
		return NULL;
	firearm = meant (server, params, &text, error);
	if (firearm == NULL)
		return NULL;
	hits = editor_firearm_fire (firearm, (guint) shots, rate, distance, &series);
	o = json_object_new ();
	json_object_set_string_member (o, "firearm", text);
	json_object_set_int_member (o, "shots", series.shots);
	set_number (o, "distance", distance);
	set_number (o, "seconds", series.seconds);
	set_number (o, "speed", series.speed);
	set_number (o, "speed_deviation", series.spread);
	set_number (o, "group_cm", 1e2 * series.group);
	set_number (o, "barrel_celsius", series.hot);
	json_object_set_int_member (o, "jams", series.jams);
	jams = g_type_class_ref (LRG_TYPE_ACTION_JAM);
	r = json_object_new ();
	for (i = 0; i < G_N_ELEMENTS (series.jam_kinds); i++)
		if (series.jam_kinds[i] > 0 && g_enum_get_value (jams, (gint) i) != NULL)
			json_object_set_int_member (r, g_enum_get_value (jams, (gint) i)->value_nick, series.jam_kinds[i]);
	g_type_class_unref (jams);
	json_object_set_object_member (o, "jam_kinds", r);
	a = json_array_new ();
	for (i = 0; i < hits->len; i++)
	{
		const EditorFirearmHit *hit = &g_array_index (hits, EditorFirearmHit, i);

		r = json_object_new ();
		set_number (r, "right_cm", 1e2 * hit->at[0]);
		set_number (r, "high_cm", 1e2 * hit->at[1]);
		set_number (r, "speed", hit->speed);
		set_number (r, "celsius", hit->hot);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "hits", a);
	return sp_node (o);
}

/* firearm.give {node?, firearm} */
static JsonNode *
m_give (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditor            *editor = lrg_editor_server_get_editor (server);
	g_autoptr(LrgFirearm) firearm = NULL;
	LrgNode              *node;
	const gchar          *text;
	JsonObject           *o;

	(void) user_data;
	if (!sp_str (params, "firearm", TRUE, &text, error))
		return NULL;
	node = named (editor, params, error);
	if (node == NULL)
		return NULL;
	/* nothing is written that could not be fired */
	firearm = editor_firearm_load (lrg_editor_server_get_project_dir (server), text, error);
	if (firearm == NULL || !editor_firearm_give (editor, node, text, error))
		return NULL;
	o = json_object_new ();
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "firearm", text);
	return sp_node (o);
}

/* firearm.problems {node?} */
static JsonNode *
m_problems (LrgEditorServer  *server,
            JsonObject       *params,
            gpointer          user_data,
            GError          **error)
{
	static const gchar *const weights[] = { "info", "warning", "error" };
	LrgEditor         *editor = lrg_editor_server_get_editor (server);
	LrgNode           *node = NULL;
	g_autoptr(GArray)  findings = NULL;
	JsonObject        *o;
	JsonArray         *a;
	guint              i;

	(void) user_data;
	if (sp_has (params, "node"))
	{
		node = named (editor, params, error);
		if (node == NULL)
			return NULL;
		node = editor_firearm_of (node);
		if (node == NULL)
		{
			g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "It has no firearm3d: firearm.give gives it one");
			return NULL;
		}
	}
	findings = editor_firearm_check (editor, lrg_editor_server_get_project_dir (server), node);
	a = json_array_new ();
	for (i = 0; i < findings->len; i++)
	{
		const EditorVehicleFinding *finding = &g_array_index (findings, EditorVehicleFinding, i);
		JsonObject                 *r = json_object_new ();

		json_object_set_string_member (r, "severity", weights[finding->weight]);
		json_object_set_string_member (r, "kind", finding->kind);
		json_object_set_string_member (r, "text", finding->text);
		json_object_set_string_member (r, "node", finding->guid);
		json_array_add_object_element (a, r);
	}
	o = json_object_new ();
	json_object_set_array_member (o, "findings", a);
	return sp_node (o);
}

void
editor_server_register_firearm (LrgEditorServer *self)
{
	lrg_editor_server_register_method (self, "firearm.list", m_list, NULL, NULL);
	lrg_editor_server_register_method (self, "firearm.info", m_info, NULL, NULL);
	lrg_editor_server_register_method (self, "firearm.fire", m_fire, NULL, NULL);
	lrg_editor_server_register_method (self, "firearm.give", m_give, NULL, NULL);
	lrg_editor_server_register_method (self, "firearm.problems", m_problems, NULL, NULL);
}
