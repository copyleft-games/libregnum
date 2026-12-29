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
#include "../core/lrg-asset-cache.h"
#include "../audio/lrg-audio-manager.h"
#include "../audio/lrg-hrtf.h"
#include "../substance/lrg-substance-private.h"
#include "../world3d/components/lrg-audio-listener-component.h"
#include "../world3d/components/lrg-audio-source-component.h"
#include "../world3d/lrg-entity3d.h"

#define LOOK_KEY "lrg-editor-air-look"

/* ==========================================================================
 * The look at the level
 * ========================================================================== */

static GArray *list_sounds (LrgWorld3D *world);
static gboolean find_ear   (LrgWorld3D *world,
                            gfloat     *out_ahead,
                            gfloat     *out_up,
                            gfloat     *out);

static EditorAirFound *
found_ref (EditorAirFound *found)
{
	found->refs++;
	return found;
}

void
editor_air_found_unref (EditorAirFound *found)
{
	if (--found->refs > 0)
		return;
	if (found->level != NULL)
	{
		if (found->prepare != NULL)
			_lrg_level_prepare_end (found->prepare, FALSE);
		lrg_asset_cache_release (lrg_asset_cache_get_default ());
		g_clear_object (&found->level);
	}
	g_free (found->dir);
	/* it points to things of the world */
	g_clear_object (&found->coming);
	g_clear_object (&found->world);
	g_clear_object (&found->report);
	g_clear_object (&found->paths);
	g_clear_pointer (&found->sounds, g_array_unref);
	g_clear_error (&found->error);
	g_free (found);
}

static void
look_free (gpointer data)
{
	EditorAirLook *look = data;

	g_clear_pointer (&look->coming, editor_air_found_unref);
	g_clear_pointer (&look->found, editor_air_found_unref);
	g_free (look);
}

/* Swapped: the signals it hears have different arguments. */
static void
on_level_changed (EditorAirLook *look)
{
	look->changed++;
	look->since = g_get_monotonic_time ();
}

static void
on_level_replaced (EditorAirLook *look)
{
	look->replaced++;
	on_level_changed (look);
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
		g_signal_connect_swapped (editor, "level-replaced", G_CALLBACK (on_level_replaced), look);
	}
	return look;
}

gboolean
editor_air_look_is_new (EditorAirLook *look)
{
	return look->found != NULL && look->found->of == look->changed;
}

/* Whether there is a report; @error says why not. */
static gboolean
has_report (EditorAirFound  *found,
            GError         **error)
{
	if (found->report != NULL)
		return TRUE;
	if (found->error != NULL)
		g_propagate_error (error, g_error_copy (found->error));
	else
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "There is no level to look at");
	return FALSE;
}

static gdouble
seconds_since (gint64 start)
{
	return (gdouble) (g_get_monotonic_time () - start) * 1e-6;
}

/* Makes @found the last look, unless a later one is there. */
static void
keep_found (EditorAirLook  *look,
            EditorAirFound *found)
{
	if (look->coming == found)
		g_clear_pointer (&look->coming, editor_air_found_unref);
	if (look->found != NULL && look->found->of >= found->of)
		return;
	g_clear_pointer (&look->found, editor_air_found_unref);
	look->found = found_ref (found);
}

/* The world of the level, when its meshes are there.  TRUE when that is over, one
 * way or the other. */
static gboolean
enter_world (EditorAirFound *found,
             EditorAirLook  *look,
             gboolean        wait)
{
	const gint64   start = g_get_monotonic_time ();
	SubstanceNotes notes;

	if (found->level == NULL)
		return TRUE;
	if (!wait && !_lrg_level_prepare_is_done (found->prepare))
		return FALSE;
	found->world = lrg_world3d_new ();
	/* the level may be of a project that is closed by now, or be closed itself: a look
	 * does not bring back their materials */
	_lrg_substance_library_keep_notes (&notes);
	if (_lrg_level_instantiate_3d_prepared (found->level, found->world, found->dir, g_steal_pointer (&found->prepare), &found->error))
		found->coming = _lrg_air_report_begin (found->world);
	else
		g_clear_object (&found->world);
	if (found->level_no == look->replaced)
		_lrg_substance_library_return_project (&notes);
	else
		_lrg_substance_library_return_notes (&notes);
	lrg_asset_cache_release (lrg_asset_cache_get_default ());
	g_clear_object (&found->level);
	found->blocked += seconds_since (start);
	look->blocked = found->blocked;
	if (found->coming == NULL)
	{
		found->seconds = seconds_since (found->began);
		keep_found (look, found);
	}
	return TRUE;
}

EditorAirFound *
editor_air_look_ask (LrgEditor    *editor,
                     const gchar  *project_dir,
                     GError      **error)
{
	EditorAirLook             *look = editor_air_look (editor);
	g_autoptr(EditorAirFound)  found = NULL;

	if (editor_air_look_is_new (look))
		return has_report (look->found, error) ? found_ref (look->found) : NULL;
	if (look->coming != NULL && look->coming->of == look->changed)
		return found_ref (look->coming);
	g_clear_pointer (&look->coming, editor_air_found_unref);
	found = g_new0 (EditorAirFound, 1);
	found->refs = 1;
	found->of = look->changed;
	found->level_no = look->replaced;
	found->began = g_get_monotonic_time ();
	found->level = editor_air_copy_level (editor, project_dir, &found->dir, &found->error);
	if (found->level != NULL)
	{
		lrg_asset_cache_hold (lrg_asset_cache_get_default ());
		found->prepare = _lrg_level_prepare_3d (found->level, found->dir);
	}
	found->seconds = found->blocked = look->blocked = seconds_since (found->began);
	if (found->level != NULL)
		look->coming = found_ref (found);
	/* a level of plain shapes has nothing to make */
	if (enter_world (found, look, FALSE) && found->coming == NULL)
	{
		keep_found (look, found);
		(void) has_report (found, error);
		return NULL;
	}
	return g_steal_pointer (&found);
}

gboolean
editor_air_found_turn (EditorAirFound *found,
                       LrgEditor      *editor,
                       gboolean        wait)
{
	if (!enter_world (found, editor_air_look (editor), wait))
		return FALSE;
	if (found->coming == NULL)
		return TRUE;
	if (!wait && !_lrg_air_report_turn (found->coming))
		return FALSE;
	/* takes over what is there, and waits for what is not */
	_lrg_air_report_end (found->coming, found->world);
	found->report = g_steal_pointer (&found->coming);
	found->sounds = list_sounds (found->world);
	found->has_ear = find_ear (found->world, found->ahead, found->up, found->ear);
	g_clear_object (&found->world);
	found->seconds = seconds_since (found->began);
	keep_found (editor_air_look (editor), found);
	return TRUE;
}

gboolean
editor_air_look_begin (LrgEditor    *editor,
                       const gchar  *project_dir,
                       GError      **error)
{
	/* the look holds it too */
	g_autoptr(EditorAirFound) found = editor_air_look_ask (editor, project_dir, error);

	return found != NULL;
}

void
editor_air_look_turn (LrgEditor *editor)
{
	EditorAirLook             *look = editor_air_look (editor);
	g_autoptr(EditorAirFound)  coming = NULL;

	if (look->coming != NULL && look->coming->of != look->changed)
		g_clear_pointer (&look->coming, editor_air_found_unref);
	if (look->coming == NULL)
		return;
	coming = found_ref (look->coming);
	(void) editor_air_found_turn (coming, editor, FALSE);
}

void
editor_air_look_stop (LrgEditor *editor)
{
	g_clear_pointer (&editor_air_look (editor)->coming, editor_air_found_unref);
}

gboolean
editor_air_look_now (LrgEditor    *editor,
                     const gchar  *project_dir,
                     GError      **error)
{
	g_autoptr(EditorAirFound) found = editor_air_look_ask (editor, project_dir, error);

	return found != NULL && editor_air_found_turn (found, editor, TRUE) && has_report (found, error);
}

gboolean
editor_air_found_things (EditorAirFound *found,
                         LrgEditor      *editor,
                         gboolean        wait)
{
	return enter_world (found, editor_air_look (editor), wait);
}

/* The report once the things are there, though its cells may still be missing. */
static LrgAirReport *
things_of (EditorAirFound  *found,
           GError         **error)
{
	if (found->coming != NULL)
		return found->coming;
	return has_report (found, error) ? found->report : NULL;
}

gboolean
editor_air_found_breathe (EditorAirFound  *found,
                          LrgEditor       *editor,
                          const gchar     *quality,
                          guint           *out_named,
                          guint           *out_plain,
                          GError         **error)
{
	const EditorAirLook *look = editor_air_look (editor);
	LrgAirReport        *report = things_of (found, error);

	*out_named = *out_plain = 0;
	if (report == NULL)
		return FALSE;
	if (found->level_no != look->replaced)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
		                     "The level was closed before it could be given air");
		return FALSE;
	}
	return editor_air_breathe (editor, report, quality, found->of != look->changed, out_named, out_plain);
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

/* What was asked about a level, kept until it was looked at. */
typedef struct
{
	EditorAirFound *found;
	JsonNode *    (*say) (LrgEditorServer *server, gpointer data, GError **error);
	gboolean        things;          /* it needs no cells, and does not wait for them */
	const gchar    *quality;         /* air.breathe */
	gfloat          ear[3];          /* air.sounds */
	gboolean        given;
	gfloat          ahead[3];
	gboolean        turned;
	gchar          *output;          /* air.bake */
	gint            level;
	gdouble         seconds;
} Question;

static void
question_free (gpointer data)
{
	Question *q = data;

	g_clear_pointer (&q->found, editor_air_found_unref);
	g_free (q->output);
	g_free (q);
}

static gboolean
question_turn (LrgEditorServer  *server,
               gpointer          data,
               gboolean          wait,
               JsonNode        **result,
               GError          **error)
{
	Question          *q = data;
	LrgEditor         *editor = lrg_editor_server_get_editor (server);
	g_autoptr(GError)  local = NULL;

	if (!(q->things ? editor_air_found_things (q->found, editor, wait) : editor_air_found_turn (q->found, editor, wait)))
		return FALSE;
	*result = things_of (q->found, &local) != NULL ? q->say (server, q, error) : sp_fail (error, local);
	return TRUE;
}

/* Answers @q, which this takes, when the level as it is now has been looked at. */
static JsonNode *
look_and_say (LrgEditorServer  *server,
              Question         *q,
              GError          **error)
{
	g_autoptr(GError) local = NULL;

	q->found = editor_air_look_ask (lrg_editor_server_get_editor (server), lrg_editor_server_get_project_dir (server), &local);
	if (q->found == NULL)
	{
		question_free (q);
		return sp_fail (error, local);
	}
	return editor_server_later (server, question_turn, q, question_free, error);
}

/* Neither ways of sounds nor a bake without a wall anywhere. */
static gpointer
nothing_solid (GError **error)
{
	g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
	                     "There is nothing solid in the level, so there are no rooms that sound could go through");
	return NULL;
}

static JsonNode *
say_info (LrgEditorServer  *server,
          gpointer          data,
          GError          **error)
{
	g_autoptr(LrgAirSnapshot) snap = NULL;
	const EditorAirFound     *l = ((Question *) data)->found;
	JsonObject               *o;
	JsonArray                *a;
	gfloat                    min[3];
	gfloat                    max[3];
	guint                     i;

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

/* air.info: box, rooms with how long they ring, openings, findings */
static JsonNode *
m_info (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	Question *q = g_new0 (Question, 1);

	q->say = say_info;
	return look_and_say (server, q, error);
}

static JsonNode *
say_materials (LrgEditorServer  *server,
               gpointer          data,
               GError          **error)
{
	const gchar *const *names = lrg_air_material_list_presets ();
	LrgAirReport       *report = things_of (((Question *) data)->found, NULL);
	JsonObject         *o;
	JsonArray          *a;
	guint               i;
	guint               b;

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

/* air.materials: what each thing is taken to be made of, and why */
static JsonNode *
m_materials (LrgEditorServer  *server,
             JsonObject       *params,
             gpointer          user_data,
             GError          **error)
{
	Question *q = g_new0 (Question, 1);

	q->say = say_materials;
	q->things = TRUE;
	return look_and_say (server, q, error);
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

static JsonNode *
say_breathe (LrgEditorServer  *server,
             gpointer          data,
             GError          **error)
{
	Question          *q = data;
	g_autoptr(GError)  local = NULL;
	JsonObject        *o;
	guint              named;
	guint              plain;
	gboolean           changed;

	changed = editor_air_found_breathe (q->found, lrg_editor_server_get_editor (server), q->quality, &named, &plain, &local);
	if (local != NULL)
		return sp_fail (error, local);
	o = json_object_new ();
	json_object_set_boolean_member (o, "changed", changed);
	json_object_set_int_member (o, "materials", named);
	json_object_set_int_member (o, "unknown", plain);
	return sp_node (o);
}

/* air.breathe {quality?} */
static JsonNode *
m_breathe (LrgEditorServer  *server,
           JsonObject       *params,
           gpointer          user_data,
           GError          **error)
{
	Question *q;
	gint      quality = LRG_AIR_QUALITY_MEDIUM;

	if (!sp_enum (params, "quality", LRG_TYPE_AIR_QUALITY, &quality, error))
		return NULL;
	/* one that is off breathes nothing, and would hide the one that is missing */
	if (quality == LRG_AIR_QUALITY_OFF)
	{
		sp_bad (error, "quality", "one of low, medium, high, ultra");
		return NULL;
	}
	q = g_new0 (Question, 1);
	q->say = say_breathe;
	q->things = TRUE;
	q->quality = sp_nick (LRG_TYPE_AIR_QUALITY, quality);
	return look_and_say (server, q, error);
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
		                                  "fastening3d", "driven3d", "strap3d", "rod3d", "spring3d", "softbody3d", "cushion3d", "inflatable3d", "rope3d", "change3d", "heap3d" };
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
          gfloat     *out_ahead,
          gfloat     *out_up,
          gfloat     *out)
{
	LrgEntity3D         *ear = lrg_world3d_get_audio_listener (world);
	g_autoptr(GPtrArray) ears = lrg_world3d_get_components_of_type (world, LRG_TYPE_AUDIO_LISTENER_COMPONENT);

	if (ear == NULL && ears->len > 0)
		ear = lrg_component_get_entity (g_ptr_array_index (ears, 0));
	out_ahead[2] = -1.0f;
	out_up[1] = 1.0f;
	if (ear != NULL)
	{
		lrg_entity3d_get_world_position (ear, out);
		lrg_entity3d_get_forward (ear, out_ahead);
		lrg_entity3d_get_up (ear, out_up);
	}
	return ear != NULL;
}

/* Where @toward is for a head that looks along @ahead.  One that looks along @up, as
 * the camera of the top view does, has north (-z) at its top. */
static void
side_of (const gfloat *toward,
         const gfloat *ahead,
         const gfloat *crown,
         gfloat       *out_right,
         gfloat       *out_above)
{
	const gfloat north[3] = { 0.0f, 0.0f, -1.0f };
	const gfloat c[3] = { ahead[1] * crown[2] - ahead[2] * crown[1], ahead[2] * crown[0] - ahead[0] * crown[2],
		                  ahead[0] * crown[1] - ahead[1] * crown[0] };
	const gfloat a2 = ahead[0] * ahead[0] + ahead[1] * ahead[1] + ahead[2] * ahead[2];
	const gfloat *up = c[0] * c[0] + c[1] * c[1] + c[2] * c[2] > 1e-8f * a2 ? crown : north;
	/* the top of the head square to where it looks, as a listener has it */
	const gfloat right[3] = { ahead[1] * up[2] - ahead[2] * up[1], ahead[2] * up[0] - ahead[0] * up[2], ahead[0] * up[1] - ahead[1] * up[0] };
	const gfloat top[3] = { right[1] * ahead[2] - right[2] * ahead[1], right[2] * ahead[0] - right[0] * ahead[2],
		                    right[0] * ahead[1] - right[1] * ahead[0] };
	gdouble      along[3] = { 0.0, 0.0, 0.0 };
	gdouble      size[3] = { 0.0, 0.0, 0.0 };
	guint        k;

	for (k = 0; k < 3; k++)
	{
		along[0] += (gdouble) toward[k] * right[k];
		along[1] += (gdouble) toward[k] * top[k];
		along[2] += (gdouble) toward[k] * ahead[k];
		size[0] += (gdouble) right[k] * right[k];
		size[1] += (gdouble) top[k] * top[k];
		size[2] += (gdouble) ahead[k] * ahead[k];
	}
	for (k = 0; k < 3; k++)
		along[k] /= sqrt (MAX (size[k], 1e-20));
	*out_right = (gfloat) (atan2 (along[0], along[2]) * 180.0 / G_PI);
	*out_above = (gfloat) (atan2 (along[1], hypot (along[0], along[2])) * 180.0 / G_PI);
}

GArray *
editor_air_sounds (EditorAirFound *found,
                   const gfloat   *ear,
                   const gfloat   *ahead,
                   const gfloat   *up)
{
	GArray *out;
	guint   i;

	if (found->paths == NULL)
	{
		g_autoptr(LrgAirSnapshot) snap = lrg_air_report_ref_snapshot (found->report);

		if (snap == NULL)
			return NULL;
		found->paths = lrg_air_paths_new (snap);
	}
	lrg_air_paths_set_listener (found->paths, ear, 200.0f);
	out = g_array_copy (found->sounds);
	for (i = 0; i < out->len; i++)
	{
		EditorAirSound *s = &g_array_index (out, EditorAirSound, i);

		s->found = lrg_air_paths_find (found->paths, s->at, &s->path);
		if (s->found)
			side_of (s->path.toward, ahead, up, &s->right, &s->above);
	}
	return out;
}

static JsonNode *
say_sounds (LrgEditorServer  *server,
            gpointer          data,
            GError          **error)
{
	Question         *q = data;
	const gfloat      upward[3] = { 0.0f, 1.0f, 0.0f };
	gfloat           *ear = q->ear;
	g_autoptr(GArray) sounds = NULL;
	JsonObject       *o;
	JsonArray        *a;
	guint             i;

	if (!q->given && q->found->has_ear)
		memcpy (ear, q->found->ear, sizeof q->ear);
	sounds = editor_air_sounds (q->found, ear, q->turned ? q->ahead : q->found->ahead, q->turned ? upward : q->found->up);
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
			json_object_set_double_member (r, "right", s->right);
			json_object_set_double_member (r, "above", s->above);
			json_object_set_double_member (r, "after", s->path.length / 343.2);
			json_object_set_double_member (r, "loss_250", 20.0 * log10 (MAX (s->path.length, 0.1f)) + s->path.loss[2]);
			json_object_set_double_member (r, "loss_4000", 20.0 * log10 (MAX (s->path.length, 0.1f)) + s->path.loss[6]);
		}
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "sounds", a);
	return sp_node (o);
}

/* air.sounds {listener?: [x, y, z], forward?: [x, y, z]} */
static JsonNode *
m_sounds (LrgEditorServer  *server,
          JsonObject       *params,
          gpointer          user_data,
          GError          **error)
{
	Question *q = g_new0 (Question, 1);

	q->say = say_sounds;
	q->ear[1] = 1.7f;
	if (!sp_vec (params, "listener", 3, q->ear, &q->given, error)
	    || !sp_vec (params, "forward", 3, q->ahead, &q->turned, error))
	{
		question_free (q);
		return NULL;
	}
	if (q->turned && q->ahead[0] == 0.0f && q->ahead[1] == 0.0f && q->ahead[2] == 0.0f)
	{
		question_free (q);
		sp_bad (error, "forward", "a direction, not 0, 0, 0");
		return NULL;
	}
	return look_and_say (server, q, error);
}

/* air.heads: whose ears there are for "binaural", and what the player listens with */
static JsonNode *
m_heads (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	static const gchar *const listening[] = { "game", "speakers", "headphones" };
	LrgAudioManager          *manager = lrg_audio_manager_get_default ();
	JsonObject               *o = json_object_new ();
	JsonArray                *a = json_array_new ();
	g_auto(GStrv)             names = lrg_hrtf_list_names ();
	const gchar              *head = NULL;
	guint                     i;

	(void) server;
	(void) params;
	(void) user_data;
	(void) error;
	for (i = 0; names[i] != NULL; i++)
	{
		g_autoptr(GError)  broken = NULL;
		g_autoptr(LrgHrtf) it = lrg_hrtf_new_named (names[i], &broken);
		JsonObject        *r = json_object_new ();

		json_object_set_string_member (r, "head", names[i]);
		if (it == NULL)
			json_object_set_string_member (r, "error", broken->message);
		else
		{
			gfloat left, right;

			lrg_hrtf_sample (it, 1.0f, 0.0f, 0.0f, NULL, NULL, &left, &right);
			json_object_set_string_member (r, "origin", lrg_hrtf_get_origin (it));
			json_object_set_int_member (r, "rate", lrg_hrtf_get_rate (it));
			json_object_set_int_member (r, "directions", lrg_hrtf_get_n_directions (it));
			json_object_set_double_member (r, "ear_to_ear_us", (left - right) * 1e6 / lrg_hrtf_get_rate (it));
		}
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "heads", a);
	json_object_set_string_member (o, "listening", listening[lrg_audio_manager_get_listening (manager, &head)]);
	if (head != NULL)
		json_object_set_string_member (o, "player_head", head);
	json_object_set_boolean_member (o, "mono", lrg_audio_manager_get_mono (manager));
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
	/* a large one takes a while to read; one that was stopped goes on, one that
	 * broke is made anew */
	if (g_file_test (bake->output, G_FILE_TEST_EXISTS))
		bake->responses = lrg_air_responses_load (bake->output, NULL);
	if (bake->responses == NULL)
		bake->responses = lrg_air_responses_new ();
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

/* One at a time, for two would write into the same file. */
static gboolean
bake_is_free (LrgEditor  *editor,
              GError    **error)
{
	if (lrg_editor_job_find_running (editor, "air.bake") == NULL)
		return TRUE;
	g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "The air is being baked already");
	return FALSE;
}

LrgEditorJob *
editor_air_bake_start (LrgEditorServer  *server,
                       EditorAirFound   *found,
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
	Bake              *bake;
	LrgEditorJob      *job;

	if (!bake_is_free (editor, error))
		return NULL;
	bake = g_new0 (Bake, 1);
	bake->snapshot = lrg_air_report_ref_snapshot (found->report);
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
	/* one that was never a bake is somebody else's */
	if (g_file_test (bake->output, G_FILE_TEST_EXISTS) && !_lrg_air_responses_is_ours (bake->output))
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
		             "%s is no baked air and is not overwritten", bake->output);
		bake_free (bake);
		return NULL;
	}
	name = g_path_get_basename (bake->output);
	label = g_strdup_printf ("Bake %s", name);
	job = lrg_editor_job_start (editor, "air.bake", label, bake_run, bake, bake_free, &local);
	if (job == NULL)
		sp_fail (error, local);
	return job;
}

static JsonNode *
say_bake (LrgEditorServer  *server,
          gpointer          data,
          GError          **error)
{
	const Question *q = data;
	LrgEditorJob   *job = editor_air_bake_start (server, q->found, q->output, (guint) q->level, (gfloat) q->seconds, error);

	return job != NULL ? editor_job_reply (job, NULL, error) : NULL;
}

/* air.bake {output?, level?: 0 to 2, seconds?} */
static JsonNode *
m_bake (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	static const gchar *const exts[] = { ".rair", NULL };
	Question                 *q = g_new0 (Question, 1);

	q->say = say_bake;
	q->level = 1;
	q->seconds = 0.8;
	if (!sp_out_file (server, params, "output", FALSE, exts, &q->output, error) || !sp_int (params, "level", 0, 2, &q->level, error)
	    || !sp_num (params, "seconds", 0.05, 10.0, &q->seconds, error)
	    || !bake_is_free (lrg_editor_server_get_editor (server), error))
	{
		question_free (q);
		return NULL;
	}
	/* another level may be open when the rooms are found */
	if (q->output == NULL || *q->output == '\0')
	{
		g_autofree gchar *own = editor_air_default_output (lrg_editor_server_get_editor (server));

		g_free (q->output);
		q->output = sp_resolve (server, own);
	}
	return look_and_say (server, q, error);
}

void
editor_server_register_air (LrgEditorServer *self)
{
	static const struct { const gchar *name; LrgEditorServerMethod func; } table[] = {
		{ "air.info", m_info }, { "air.materials", m_materials }, { "air.material", m_material }, { "air.breathe", m_breathe },
		{ "air.items", m_items }, { "air.create", m_create }, { "air.presets", m_presets }, { "air.preset", m_preset },
		{ "air.sounds", m_sounds }, { "air.heads", m_heads }, { "air.bake", m_bake }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (table); i++)
		lrg_editor_server_register_method (self, table[i].name, table[i].func, NULL, NULL);
}
