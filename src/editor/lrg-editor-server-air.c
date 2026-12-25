/* lrg-editor-server-air.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The air.* IPC methods: what an air is made of in the open level, what is wrong
 * with it, adding its parts, and baking its responses.  The Air panel uses the
 * same functions.
 *
 * What a level sounds like is worked out on a world of its own, made from a copy
 * of the level.  What was found is kept until the next look; the world is not, for
 * with its air come threads and memory.
 */

#include "config.h"

#include "lrg-editor-air-private.h"
#include "lrg-editor-server-params-private.h"
#include "lrg-editor-server-private.h"
#include "lrg-editor-air-look-private.h"
#include "../air/lrg-air-charge-component.h"
#include "../air/lrg-air-component.h"
#include "../air/lrg-air-gun-component.h"
#include "../air/lrg-air-paths.h"
#include "../air/lrg-air-report-private.h"
#include "../air/lrg-air-responses.h"
#include "../air/lrg-air-responses-private.h"
#include "../world3d/components/lrg-audio-listener-component.h"
#include "../world3d/components/lrg-audio-source-component.h"
#include "../world3d/lrg-entity3d.h"

#define LOOK_KEY "lrg-editor-air-look"

/* ==========================================================================
 * The look at the level
 * ========================================================================== */

static GArray *list_sounds (LrgWorld3D *world);
static gboolean find_ear   (LrgWorld3D *world,
                            gfloat     *out);

static void
drop_coming (EditorAirLook *look)
{
	/* it points to things of the world */
	g_clear_object (&look->coming);
	g_clear_object (&look->world);
}

static void
drop_found (EditorAirLook *look)
{
	g_clear_object (&look->report);
	g_clear_object (&look->paths);
	g_clear_pointer (&look->sounds, g_array_unref);
	g_clear_error (&look->error);
}

static void
look_free (gpointer data)
{
	EditorAirLook *look = data;

	drop_coming (look);
	drop_found (look);
	g_free (look);
}

/* Swapped: the signals it hears have different arguments. */
static void
on_level_changed (EditorAirLook *look)
{
	look->changed++;
	look->since = g_get_monotonic_time ();
}

EditorAirLook *
editor_air_look (LrgEditor *editor)
{
	EditorAirLook *look = g_object_get_data (G_OBJECT (editor), LOOK_KEY);

	if (look == NULL)
	{
		look = g_new0 (EditorAirLook, 1);
		look->changed = 1;
		g_object_set_data_full (G_OBJECT (editor), LOOK_KEY, look, look_free);
		/* the editor owns both: neither outlives it */
		g_signal_connect_swapped (editor, "changed", G_CALLBACK (on_level_changed), look);
		g_signal_connect_swapped (editor, "level-replaced", G_CALLBACK (on_level_changed), look);
	}
	return look;
}

gboolean
editor_air_look_is_new (EditorAirLook *look)
{
	return look->seen == look->changed;
}

/* Whether there is a report; @error says why not. */
static gboolean
has_report (EditorAirLook  *look,
            GError        **error)
{
	if (look->report != NULL)
		return TRUE;
	if (look->error != NULL)
		g_propagate_error (error, g_error_copy (look->error));
	else
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "There is no level to look at");
	return FALSE;
}

static gdouble
seconds_since (gint64 start)
{
	return (gdouble) (g_get_monotonic_time () - start) * 1e-6;
}

gboolean
editor_air_look_begin (LrgEditor    *editor,
                       const gchar  *project_dir,
                       GError      **error)
{
	EditorAirLook *look = editor_air_look (editor);

	if (look->coming != NULL && look->coming_of == look->changed)
		return TRUE;
	drop_coming (look);
	look->began = g_get_monotonic_time ();
	look->coming_of = look->changed;
	{
		g_autoptr(GError) local = NULL;

		look->world = editor_air_make_world (editor, project_dir, &local);
		if (look->world == NULL)
		{
			drop_found (look);
			look->error = g_steal_pointer (&local);
			look->seen = look->changed;
			look->blocked = look->seconds = seconds_since (look->began);
			return has_report (look, error);
		}
	}
	look->coming = _lrg_air_report_begin (look->world);
	look->blocked = seconds_since (look->began);
	return TRUE;
}

/* Takes over what is there; waits for what is not. */
static void
end_look (EditorAirLook *look)
{
	_lrg_air_report_end (look->coming, look->world);
	drop_found (look);
	look->report = g_steal_pointer (&look->coming);
	look->sounds = list_sounds (look->world);
	look->has_ear = find_ear (look->world, look->ear);
	look->seen = look->coming_of;
	drop_coming (look);
	look->seconds = seconds_since (look->began);
}

gboolean
editor_air_look_turn (LrgEditor *editor)
{
	EditorAirLook *look = editor_air_look (editor);

	if (look->coming == NULL)
		return FALSE;
	if (look->coming_of != look->changed)
	{
		drop_coming (look);
		return FALSE;
	}
	if (!_lrg_air_report_turn (look->coming))
		return FALSE;
	end_look (look);
	return TRUE;
}

void
editor_air_look_stop (LrgEditor *editor)
{
	drop_coming (editor_air_look (editor));
}

gboolean
editor_air_look_now (LrgEditor    *editor,
                     const gchar  *project_dir,
                     GError      **error)
{
	EditorAirLook *look = editor_air_look (editor);

	if (!editor_air_look_is_new (look))
	{
		if (!editor_air_look_begin (editor, project_dir, error))
			return FALSE;
		end_look (look);
	}
	return has_report (look, error);
}

LrgAirReport *
editor_air_look_things (LrgEditor    *editor,
                        const gchar  *project_dir,
                        GError      **error)
{
	EditorAirLook *look = editor_air_look (editor);

	if (editor_air_look_is_new (look))
		return has_report (look, error) ? look->report : NULL;
	return editor_air_look_begin (editor, project_dir, error) ? look->coming : NULL;
}

/* ==========================================================================
 * JSON
 * ========================================================================== */

static JsonArray *
floats (const gfloat *v,
        guint         n)
{
	JsonArray *a = json_array_new ();
	guint      i;

	for (i = 0; i < n; i++)
		json_array_add_double_element (a, floor (v[i] * 1e4 + 0.5) * 1e-4);
	return a;
}

static JsonNode *
look (LrgEditorServer  *server,
      EditorAirLook   **out,
      GError          **error)
{
	g_autoptr(GError) local = NULL;

	*out = editor_air_look (lrg_editor_server_get_editor (server));
	if (!editor_air_look_now (lrg_editor_server_get_editor (server), lrg_editor_server_get_project_dir (server), &local))
		return sp_fail (error, local);
	return NULL;
}

/* For what needs no cells: this does not wait for them. */
static LrgAirReport *
things (LrgEditorServer  *server,
        GError          **error)
{
	g_autoptr(GError)  local = NULL;
	LrgAirReport      *report = editor_air_look_things (lrg_editor_server_get_editor (server), lrg_editor_server_get_project_dir (server), &local);

	if (report == NULL)
		sp_fail (error, local);
	return report;
}

/* Neither ways of sounds nor a bake without a wall anywhere. */
static gpointer
nothing_solid (GError **error)
{
	g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
	                     "There is nothing solid in the level, so there are no rooms that sound could go through");
	return NULL;
}

/* air.info: box, rooms with how long they ring, openings, findings */
static JsonNode *
m_info (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	g_autoptr(LrgAirSnapshot) snap = NULL;
	EditorAirLook            *l;
	JsonObject               *o;
	JsonArray                *a;
	gfloat                    min[3];
	gfloat                    max[3];
	guint                     i;

	(void) look (server, &l, error);
	if (l->report == NULL)
		return NULL;
	o = json_object_new ();
	if (lrg_air_report_get_box (l->report, min, max))
	{
		json_object_set_array_member (o, "level_min", floats (min, 3));
		json_object_set_array_member (o, "level_max", floats (max, 3));
	}
	snap = lrg_air_report_ref_snapshot (l->report);
	json_object_set_boolean_member (o, "has_air", _lrg_air_report_has_flow (l->report));
	a = json_array_new ();
	for (i = 0; snap != NULL && i < lrg_air_snapshot_get_n_rooms (snap); i++)
	{
		const LrgAirRoom *room = lrg_air_snapshot_get_room (snap, i);
		JsonObject       *r = json_object_new ();

		json_object_set_int_member (r, "id", room->id);
		json_object_set_boolean_member (r, "outside", room->outside);
		json_object_set_double_member (r, "volume", room->volume);
		json_object_set_double_member (r, "surface", room->surface);
		json_object_set_array_member (r, "center", floats (room->center, 3));
		if (!room->outside)
		{
			json_object_set_double_member (r, "rings_125", lrg_air_room_get_reverberation (room, 1));
			json_object_set_double_member (r, "rings_1000", lrg_air_room_get_reverberation (room, 4));
			json_object_set_double_member (r, "rings_4000", lrg_air_room_get_reverberation (room, 6));
		}
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "rooms", a);
	a = json_array_new ();
	for (i = 0; snap != NULL && i < lrg_air_snapshot_get_n_openings (snap); i++)
	{
		const LrgAirOpening *opening = lrg_air_snapshot_get_opening (snap, i);
		JsonObject          *r = json_object_new ();

		json_object_set_int_member (r, "a", opening->room_a);
		json_object_set_int_member (r, "b", opening->room_b);
		json_object_set_double_member (r, "area", opening->area);
		json_object_set_array_member (r, "center", floats (opening->center, 3));
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "openings", a);
	a = json_array_new ();
	for (i = 0; i < lrg_air_report_get_n_findings (l->report); i++)
	{
		const LrgAirFinding *f = lrg_air_report_get_finding (l->report, i);
		JsonObject          *r = json_object_new ();

		json_object_set_string_member (r, "kind", sp_nick (LRG_TYPE_AIR_FINDING_KIND, f->kind));
		json_object_set_boolean_member (r, "serious", f->serious);
		if (f->guid != NULL)
			json_object_set_string_member (r, "node", f->guid);
		json_object_set_string_member (r, "text", f->text);
		json_object_set_array_member (r, "at", floats (f->point, 3));
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "findings", a);
	json_object_set_double_member (o, "seconds", l->seconds);
	return sp_node (o);
}

/* air.materials: what each thing is taken to be made of, and why */
static JsonNode *
m_materials (LrgEditorServer  *server,
             JsonObject       *params,
             gpointer          user_data,
             GError          **error)
{
	const gchar *const *names = lrg_air_material_list_presets ();
	LrgAirReport       *report;
	JsonObject         *o;
	JsonArray          *a;
	guint               i;
	guint               b;

	report = things (server, error);
	if (report == NULL)
		return NULL;
	o = json_object_new ();
	a = json_array_new ();
	for (i = 0; i < lrg_air_report_get_n_guesses (report); i++)
	{
		const LrgAirGuess *guess = lrg_air_report_get_guess (report, i);
		JsonObject        *r = json_object_new ();

		json_object_set_string_member (r, "node", guess->guid);
		json_object_set_string_member (r, "name", guess->name != NULL ? guess->name : "");
		json_object_set_string_member (r, "material", guess->material);
		json_object_set_string_member (r, "said_by", sp_nick (LRG_TYPE_AIR_GUESS_KIND, guess->kind));
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "things", a);
	a = json_array_new ();
	for (i = 0; names[i] != NULL; i++)
	{
		g_autoptr(LrgAirMaterial) material = lrg_air_material_new_preset (names[i]);
		JsonObject               *r = json_object_new ();
		JsonArray                *bands = json_array_new ();

		for (b = 0; b < LRG_AIR_N_BANDS; b++)
			json_array_add_double_element (bands, floor (1e4 * lrg_air_material_get_absorption (material, b) + 0.5) * 1e-4);
		json_object_set_string_member (r, "name", names[i]);
		json_object_set_array_member (r, "absorption", bands);
		json_object_set_double_member (r, "wall_mass", lrg_air_material_get_wall_mass (material));
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "presets", a);
	return sp_node (o);
}

static LrgNode *
need_node (LrgEditorServer  *server,
           JsonObject       *params,
           GError          **error)
{
	const gchar *ref;
	LrgNode     *node;

	if (!sp_str (params, "node", TRUE, &ref, error))
		return NULL;
	node = lrg_editor_find_node (lrg_editor_server_get_editor (server), ref);
	if (node == NULL)
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No node '%s'", ref);
	return node;
}

/* air.material {node, material} */
static JsonNode *
m_material (LrgEditorServer  *server,
            JsonObject       *params,
            gpointer          user_data,
            GError          **error)
{
	LrgNode                  *node = need_node (server, params, error);
	g_autoptr(LrgAirMaterial) known = NULL;
	const gchar              *name;
	JsonObject               *o;

	if (node == NULL || !sp_str (params, "material", TRUE, &name, error))
		return NULL;
	known = lrg_air_material_new_preset (name);
	if (known == NULL)
	{
		g_autofree gchar *list = g_strjoinv (", ", (gchar **) lrg_air_material_list_presets ());
		g_autofree gchar *want = g_strdup_printf ("one of %s", list);

		sp_bad (error, "material", want);
		return NULL;
	}
	o = json_object_new ();
	json_object_set_boolean_member (o, "changed", editor_air_set_material (lrg_editor_server_get_editor (server), node, name));
	return sp_node (o);
}

/* air.breathe {quality?} */
static JsonNode *
m_breathe (LrgEditorServer  *server,
           JsonObject       *params,
           gpointer          user_data,
           GError          **error)
{
	LrgAirReport *report;
	JsonObject   *o;
	gint          quality = LRG_AIR_QUALITY_MEDIUM;
	guint         named;
	guint         plain;
	gboolean      changed;

	if (!sp_enum (params, "quality", LRG_TYPE_AIR_QUALITY, &quality, error))
		return NULL;
	/* one that is off breathes nothing, and would hide the one that is missing */
	if (quality == LRG_AIR_QUALITY_OFF)
	{
		sp_bad (error, "quality", "one of low, medium, high, ultra");
		return NULL;
	}
	report = things (server, error);
	if (report == NULL)
		return NULL;
	changed = editor_air_breathe (lrg_editor_server_get_editor (server), report, sp_nick (LRG_TYPE_AIR_QUALITY, quality), &named, &plain);
	o = json_object_new ();
	json_object_set_boolean_member (o, "changed", changed);
	json_object_set_int_member (o, "materials", named);
	json_object_set_int_member (o, "unknown", plain);
	return sp_node (o);
}

/* air.items: what air.create can add; and the presets of its parts */
static JsonNode *
m_items (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	JsonObject          *o = json_object_new ();
	JsonArray           *a = json_array_new ();
	guint                n;
	guint                i;
	const EditorAirItem *items = editor_air_items (&n);

	for (i = 0; i < n; i++)
	{
		JsonObject *r;

		if (items[i].label == NULL)
			continue;
		r = json_object_new ();
		json_object_set_string_member (r, "kind", items[i].id);
		json_object_set_string_member (r, "label", items[i].label);
		json_object_set_string_member (r, "what", items[i].tooltip);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "items", a);
	return sp_node (o);
}

/* air.create {kind, location?, parent?} */
static JsonNode *
m_create (LrgEditorServer  *server,
          JsonObject       *params,
          gpointer          user_data,
          GError          **error)
{
	LrgEditor   *editor = lrg_editor_server_get_editor (server);
	const gchar *kind;
	const gchar *parent_ref;
	LrgNode     *parent = NULL;
	LrgNode     *node;
	JsonObject  *o;
	gboolean     placed = FALSE;
	gfloat       at[3] = { 0.0f, 0.0f, 0.0f };

	if (!sp_str (params, "kind", TRUE, &kind, error) || !sp_vec (params, "location", 3, at, &placed, error)
	    || !sp_str (params, "parent", FALSE, &parent_ref, error))
		return NULL;
	if (parent_ref != NULL && (parent = lrg_editor_find_node (editor, parent_ref)) == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No node '%s'", parent_ref);
		return NULL;
	}
	lrg_editor_begin_group (editor, "Add to the Air");
	node = editor_air_create (editor, kind, at, parent);
	/* a place that was named is meant exactly */
	if (node != NULL && placed)
		lrg_node_set_location_xyz (node, at[0], at[1], at[2]);
	lrg_editor_end_group (editor);
	if (node == NULL)
	{
		sp_bad (error, "kind", "one of air.items");
		return NULL;
	}
	lrg_editor_select (editor, node, FALSE);
	o = json_object_new ();
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "name", lrg_node_get_name (node));
	return sp_node (o);
}

/* air.presets {type?}; air.preset {node, name, component?} */
static JsonNode *
m_presets (LrgEditorServer  *server,
           JsonObject       *params,
           gpointer          user_data,
           GError          **error)
{
	static const gchar *const types[] = { "air3d", "air-gun3d", "air-charge3d", "air-pane3d", "air-smoke3d", "air-vent3d", "air-tank3d",
		                                  "air-source3d", "air-surface3d", "liquid3d", "liquid-source3d", "vessel3d", "pipe3d",
		                                  "dew3d", "bond-source3d", "hull3d", "hull-room3d", "hull-part3d",
		                                  "fastening3d", "strap3d", "change3d", "heap3d" };
	const gchar              *only;
	JsonObject               *o;
	guint                     t;
	guint                     i;

	if (!sp_str (params, "type", FALSE, &only, error))
		return NULL;
	o = json_object_new ();
	for (t = 0; t < G_N_ELEMENTS (types); t++)
	{
		guint                  n;
		const EditorAirPreset *presets = editor_air_presets (types[t], &n);
		JsonArray             *a;

		if (only != NULL && strcmp (only, types[t]) != 0)
			continue;
		a = json_array_new ();
		for (i = 0; i < n; i++)
			json_array_add_string_element (a, presets[i].name);
		json_object_set_array_member (o, types[t], a);
	}
	return sp_node (o);
}

static JsonNode *
m_preset (LrgEditorServer  *server,
          JsonObject       *params,
          gpointer          user_data,
          GError          **error)
{
	LrgNode     *node = need_node (server, params, error);
	GPtrArray   *components;
	const gchar *name;
	gint         only = -1;
	guint        c;
	guint        i;

	if (node == NULL || !sp_str (params, "name", TRUE, &name, error) || !sp_int (params, "component", 0, 1000, &only, error))
		return NULL;
	components = lrg_node_get_components (node);
	for (c = 0; c < components->len; c++)
	{
		guint                  n;
		const EditorAirPreset *presets = editor_air_presets (lrg_component_desc_get_type_name (g_ptr_array_index (components, c)), &n);

		if (only >= 0 && (guint) only != c)
			continue;
		for (i = 0; i < n; i++)
			if (g_ascii_strcasecmp (presets[i].name, name) == 0)
			{
				JsonObject *o = json_object_new ();

				json_object_set_boolean_member (o, "changed",
				                                editor_air_apply_preset (lrg_editor_server_get_editor (server), node, c, &presets[i]));
				return sp_node (o);
			}
	}
	g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "Nothing on '%s' has a preset '%s' (air.presets)",
	             lrg_node_get_name (node), name);
	return NULL;
}

/* ==========================================================================
 * How sounds travel
 * ========================================================================== */

/* What makes sounds in a world, without their ways. */
static GArray *
list_sounds (LrgWorld3D *world)
{
	static const gchar *const kinds[] = { "sound", "gun", "charge" };
	GType                     types[3];
	GArray                   *out = g_array_new (FALSE, TRUE, sizeof (EditorAirSound));
	guint                     t;
	guint                     i;

	types[0] = LRG_TYPE_AUDIO_SOURCE_COMPONENT;
	types[1] = LRG_TYPE_AIR_GUN_COMPONENT;
	types[2] = LRG_TYPE_AIR_CHARGE_COMPONENT;
	for (t = 0; t < 3; t++)
	{
		g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, types[t]);

		for (i = 0; i < all->len; i++)
		{
			LrgEntity3D   *entity = lrg_component_get_entity (g_ptr_array_index (all, i));
			gfloat         level = 1.0f;
			EditorAirSound s;

			if (entity == NULL || !lrg_component_get_enabled (g_ptr_array_index (all, i)))
				continue;
			if (t == 0)
				g_object_get (g_ptr_array_index (all, i), "air-level", &level, NULL);
			memset (&s, 0, sizeof s);
			g_strlcpy (s.guid, lrg_entity3d_ensure_guid (entity), sizeof s.guid);
			g_strlcpy (s.name, lrg_entity3d_get_name (entity) != NULL ? lrg_entity3d_get_name (entity) : "", sizeof s.name);
			s.kind = kinds[t];
			s.in_air = level > 0.0f;
			lrg_entity3d_get_world_position (entity, s.at);
			g_array_append_val (out, s);
		}
	}
	return out;
}

static gboolean
find_ear (LrgWorld3D *world,
          gfloat     *out)
{
	LrgEntity3D         *ear = lrg_world3d_get_audio_listener (world);
	g_autoptr(GPtrArray) ears = lrg_world3d_get_components_of_type (world, LRG_TYPE_AUDIO_LISTENER_COMPONENT);

	if (ear == NULL && ears->len > 0)
		ear = lrg_component_get_entity (g_ptr_array_index (ears, 0));
	if (ear != NULL)
		lrg_entity3d_get_world_position (ear, out);
	return ear != NULL;
}

GArray *
editor_air_sounds (EditorAirLook *look,
                   const gfloat  *ear)
{
	GArray *out;
	guint   i;

	if (look->paths == NULL)
	{
		g_autoptr(LrgAirSnapshot) snap = lrg_air_report_ref_snapshot (look->report);

		if (snap == NULL)
			return NULL;
		look->paths = lrg_air_paths_new (snap);
	}
	lrg_air_paths_set_listener (look->paths, ear, 200.0f);
	out = g_array_copy (look->sounds);
	for (i = 0; i < out->len; i++)
	{
		EditorAirSound *s = &g_array_index (out, EditorAirSound, i);

		s->found = lrg_air_paths_find (look->paths, s->at, &s->path);
	}
	return out;
}

/* air.sounds {listener?: [x, y, z]} */
static JsonNode *
m_sounds (LrgEditorServer  *server,
          JsonObject       *params,
          gpointer          user_data,
          GError          **error)
{
	g_autoptr(GArray) sounds = NULL;
	EditorAirLook    *l;
	JsonObject       *o;
	JsonArray        *a;
	gfloat            ear[3] = { 0.0f, 1.7f, 0.0f };
	gboolean          given;
	guint             i;

	if (!sp_vec (params, "listener", 3, ear, &given, error))
		return NULL;
	(void) look (server, &l, error);
	if (l->report == NULL)
		return NULL;
	if (!given && l->has_ear)
		memcpy (ear, l->ear, sizeof ear);
	sounds = editor_air_sounds (l, ear);
	if (sounds == NULL)
		return nothing_solid (error);
	o = json_object_new ();
	json_object_set_array_member (o, "listener", floats (ear, 3));
	a = json_array_new ();
	for (i = 0; i < sounds->len; i++)
	{
		const EditorAirSound *s = &g_array_index (sounds, EditorAirSound, i);
		JsonObject           *r = json_object_new ();

		json_object_set_string_member (r, "node", s->guid);
		json_object_set_string_member (r, "name", s->name);
		json_object_set_string_member (r, "kind", s->kind);
		json_object_set_boolean_member (r, "in_air", s->in_air);
		json_object_set_boolean_member (r, "reaches", s->found);
		if (s->found)
		{
			json_object_set_double_member (r, "way", s->path.length);
			json_object_set_boolean_member (r, "in_sight", s->path.in_sight);
			json_object_set_int_member (r, "bends", s->path.n_bends);
			json_object_set_double_member (r, "after", s->path.length / 343.2);
			json_object_set_double_member (r, "loss_250", 20.0 * log10 (MAX (s->path.length, 0.1f)) + s->path.loss[2]);
			json_object_set_double_member (r, "loss_4000", 20.0 * log10 (MAX (s->path.length, 0.1f)) + s->path.loss[6]);
		}
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "sounds", a);
	return sp_node (o);
}

/* ==========================================================================
 * Baking
 * ========================================================================== */

typedef struct
{
	LrgAirSnapshot  *snapshot;
	LrgAirResponses *responses;
	gchar           *output;
	guint            level;
	gfloat           seconds;
	LrgEditorJob    *job;            /* borrowed, while it runs */
	GCancellable    *cancellable;    /* likewise */
} Bake;

static void
bake_free (gpointer data)
{
	Bake *bake = data;

	g_clear_pointer (&bake->snapshot, lrg_air_snapshot_unref);
	g_clear_object (&bake->responses);
	g_free (bake->output);
	g_free (bake);
}

static gboolean
on_place (guint    done,
          guint    total,
          gpointer user_data)
{
	Bake             *bake = user_data;
	g_autofree gchar *stage = g_strdup_printf ("%u of %u places", done, total);

	lrg_editor_job_report (bake->job, 0.98 * done / MAX (total, 1u), stage);
	return !g_cancellable_is_cancelled (bake->cancellable);
}

/* On the job's thread: it owns all it touches, and works on the processor. */
static gboolean
bake_run (LrgEditorJob  *job,
          GCancellable  *cancellable,
          gpointer       user_data,
          GError       **error)
{
	Bake       *bake = user_data;
	JsonObject *result;
	gboolean    done;

	bake->job = job;
	bake->cancellable = cancellable;
	lrg_editor_job_report (job, 0.0, "Finding places");
	(void) lrg_air_responses_add_places (bake->responses, bake->snapshot, NULL, 0.0f, 0.0f);
	done = lrg_air_responses_bake (bake->responses, bake->snapshot, bake->level, bake->seconds, 0.0f, LRG_AIR_BACKEND_CPU, NULL, on_place,
	                               bake, error);
	/* what was done is kept, and the next bake goes on from there */
	if (!lrg_air_responses_save (bake->responses, bake->output, done ? error : NULL))
		done = FALSE;
	if (!done)
		return FALSE;
	result = json_object_new ();
	json_object_set_string_member (result, "output", bake->output);
	json_object_set_int_member (result, "places", lrg_air_responses_get_n_places (bake->responses));
	json_object_set_int_member (result, "pairs", lrg_air_responses_get_n_pairs (bake->responses));
	json_object_set_int_member (result, "bytes", (gint64) lrg_air_responses_get_memory (bake->responses));
	lrg_editor_job_set_result (job, sp_node (result));
	return TRUE;
}

/* The file beside the level, by custom LEVEL.rair, relative where it can be. */
gchar *
editor_air_default_output (LrgEditor *editor)
{
	const gchar      *path = lrg_editor_get_path (editor);
	g_autofree gchar *stem = path != NULL ? g_strdup (path) : NULL;
	gchar            *dot = stem != NULL ? strrchr (stem, '.') : NULL;

	if (stem == NULL)
		return g_strdup ("levels/untitled.rair");
	if (dot != NULL && strchr (dot, G_DIR_SEPARATOR) == NULL)
		*dot = '\0';
	return g_strconcat (stem, ".rair", NULL);
}

LrgEditorJob *
editor_air_bake_start (LrgEditorServer  *server,
                       const gchar      *output,
                       guint             level,
                       gfloat            seconds,
                       GError          **error)
{
	LrgEditor         *editor = lrg_editor_server_get_editor (server);
	g_autoptr(GError)  local = NULL;
	g_autofree gchar  *label = NULL;
	g_autofree gchar  *name = NULL;
	g_autofree gchar  *own = NULL;
	EditorAirLook     *l;
	Bake              *bake;
	LrgEditorJob      *job;

	if (lrg_editor_job_find_running (editor, "air.bake") != NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "The air is being baked already");
		return NULL;
	}
	(void) look (server, &l, error);
	if (l->report == NULL)
		return NULL;
	bake = g_new0 (Bake, 1);
	bake->snapshot = lrg_air_report_ref_snapshot (l->report);
	if (bake->snapshot == NULL)
	{
		bake_free (bake);
		return nothing_solid (error);
	}
	if (output == NULL || *output == '\0')
		output = own = editor_air_default_output (editor);
	bake->output = sp_resolve (server, output);
	bake->level = level;
	bake->seconds = seconds;
	if (!sp_make_parent (bake->output, error))
	{
		bake_free (bake);
		return NULL;
	}
	/* one that was stopped goes on; one that broke is made anew, but a file
	 * that was never one is somebody else's */
	if (g_file_test (bake->output, G_FILE_TEST_EXISTS))
	{
		bake->responses = lrg_air_responses_load (bake->output, NULL);
		if (bake->responses == NULL && !_lrg_air_responses_is_ours (bake->output))
		{
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
			             "%s is no baked air and is not overwritten", bake->output);
			bake_free (bake);
			return NULL;
		}
	}
	if (bake->responses == NULL)
		bake->responses = lrg_air_responses_new ();
	name = g_path_get_basename (bake->output);
	label = g_strdup_printf ("Bake %s", name);
	job = lrg_editor_job_start (editor, "air.bake", label, bake_run, bake, bake_free, &local);
	if (job == NULL)
		sp_fail (error, local);
	return job;
}

/* air.bake {output?, level?: 0 to 2, seconds?} */
static JsonNode *
m_bake (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	static const gchar *const exts[] = { ".rair", NULL };
	g_autofree gchar         *output = NULL;
	LrgEditorJob             *job;
	gint                      level = 1;
	gdouble                   seconds = 0.8;

	if (!sp_out_file (server, params, "output", FALSE, exts, &output, error) || !sp_int (params, "level", 0, 2, &level, error)
	    || !sp_num (params, "seconds", 0.05, 10.0, &seconds, error))
		return NULL;
	job = editor_air_bake_start (server, output, (guint) level, (gfloat) seconds, error);
	return job != NULL ? editor_job_reply (job, NULL, error) : NULL;
}

void
editor_server_register_air (LrgEditorServer *self)
{
	static const struct { const gchar *name; LrgEditorServerMethod func; } table[] = {
		{ "air.info", m_info }, { "air.materials", m_materials }, { "air.material", m_material }, { "air.breathe", m_breathe },
		{ "air.items", m_items }, { "air.create", m_create }, { "air.presets", m_presets }, { "air.preset", m_preset },
		{ "air.sounds", m_sounds }, { "air.bake", m_bake }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (table); i++)
		lrg_editor_server_register_method (self, table[i].name, table[i].func, NULL, NULL);
}
