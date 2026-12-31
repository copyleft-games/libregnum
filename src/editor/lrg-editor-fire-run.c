/* lrg-editor-fire-run.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What happens when something in the level is lit.  A copy of the level is made on the main
 * thread and cut down to what a fire has to do with: bodies, walls, air, panes and what burns.  A
 * job makes a world of it on its thread and steps that as a game would, without a graphics card:
 * what decides about fires does not need one.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-air-private.h"
#include "lrg-editor-fire-private.h"
#include "lrg-editor-server-params-private.h"
#include "../air/lrg-air-flow-component.h"
#include "../air/lrg-air-pane-component.h"
#include "../core/lrg-asset-manager.h"
#include "../core/lrg-engine.h"
#include "../destruction/lrg-fire-component.h"
#include "../destruction/lrg-fire-system-private.h"
#include "../flame/lrg-flame-level-private.h"
#include "../flame/lrg-room-fire-private.h"
#include "../level/lrg-level.h"
#include "../level/lrg-level-prepare-private.h"
#include "../level/lrg-node-visual.h"
#include "../substance/lrg-substance-library.h"
#include "../substance/lrg-substance-private.h"
#include "../world3d/lrg-entity3d.h"

#define STEP        (1.0f / 60.0f)
#define LOOK_EVERY  (12u)          /* steps between two looks at the hot smoke, as flame3d does it */
#define LEAST_ROOM  (1.0f)         /* m3: what is smaller is a gap between things */
#define MOST_EVENTS (400u)         /* a fire may starve and flare up for hours */
#define FACE        (1.5f)         /* m over the floor, where somebody breathes */

/* A flame3d */
typedef struct
{
	LrgFlameComponent *flame;      /* ref */
	gchar             *name;
	gchar             *guid;
	gboolean           catches;
	LrgBurnPhase       was;
	gdouble            caught;     /* s, each of these NAN when it did not */
	gdouble            starved;
	gdouble            burnt_out;
	gdouble            peak;       /* W */
	gdouble            peak_at;
} Thing;

typedef struct
{
	LrgAirPaneComponent *pane;     /* ref */
	gchar               *name;
	gchar               *guid;
	gdouble              broke;
} Pane;

typedef struct
{
	guint   id;
	gchar  *name;
	gfloat  volume;
} Room;

typedef struct
{
	/* what it takes along; the thread uses it alone until it ends */
	LrgLevel        *level;
	LrgAssetManager *assets;
	gchar           *dir;
	gchar           *light;        /* GUID, or NULL */
	gdouble          seconds;
	gdouble          every;

	/* on the thread */
	LrgWorld3D      *world;
	gdouble          time;         /* s since it was lit */
	GPtrArray       *things;       /* Thing */
	GPtrArray       *panes;        /* Pane */
	GPtrArray       *rooms;        /* Room */
	JsonArray       *events;
	JsonArray       *samples;
	gdouble          most_flux;    /* W/m2 from hot smoke on something that catches */
	gdouble          most_flux_at;
	const Thing     *most_flux_on;
	gdouble          flashover;    /* s */
	const Thing     *flashed;
	gboolean         in_room;      /* something that catches stands in one */
} Run;

static void
thing_free (gpointer data)
{
	Thing *thing = data;

	g_object_unref (thing->flame);
	g_free (thing->name);
	g_free (thing->guid);
	g_free (thing);
}

static void
pane_free (gpointer data)
{
	Pane *pane = data;

	g_object_unref (pane->pane);
	g_free (pane->name);
	g_free (pane->guid);
	g_free (pane);
}

static void
room_free (gpointer data)
{
	g_free (((Room *) data)->name);
	g_free (data);
}

static void
run_free (gpointer data)
{
	Run *run = data;

	g_clear_object (&run->level);
	g_clear_object (&run->assets);
	g_free (run->dir);
	g_free (run->light);
	g_free (run);
}

/* ==========================================================================
 * Words and numbers
 * ========================================================================== */

static void
set_rounded (JsonObject  *o,
             const gchar *key,
             gdouble      v,
             gdouble      parts)
{
	/* JSON has no numbers that are none: what did not happen is left out */
	if (isfinite (v))
		json_object_set_double_member (o, key, round (v * parts) / parts);
}

static gchar *
clock_of (gdouble seconds)
{
	const guint s = (guint) MAX (seconds, 0.0);

	return g_strdup_printf ("%u:%02u", s / 60u, s % 60u);
}

static gchar *
heat_of (gdouble watts)
{
	return watts >= 1e6 ? g_strdup_printf ("%.1f MW", 1e-6 * watts) : watts >= 1e3 ? g_strdup_printf ("%.0f kW", 1e-3 * watts) : g_strdup_printf ("%.0f W", watts);
}

static void tell (Run         *run,
                  const gchar *kind,
                  const gchar *guid,
                  const gchar *format,
                  ...) G_GNUC_PRINTF (4, 5);

static void
tell (Run         *run,
      const gchar *kind,
      const gchar *guid,
      const gchar *format,
      ...)
{
	JsonObject       *o;
	g_autofree gchar *text = NULL;
	va_list           args;

	/* the first flashover is worth more than the hundredth puff */
	if (json_array_get_length (run->events) >= MOST_EVENTS && strcmp (kind, "flashover") != 0)
		return;
	va_start (args, format);
	text = g_strdup_vprintf (format, args);
	va_end (args);
	o = json_object_new ();
	set_rounded (o, "time", run->time, 10.0);
	json_object_set_string_member (o, "kind", kind);
	json_object_set_string_member (o, "text", text);
	if (guid != NULL)
		json_object_set_string_member (o, "node", guid);
	json_array_add_object_element (run->events, o);
}

/* ==========================================================================
 * On the main thread
 * ========================================================================== */

typedef struct
{
	const gchar *type;
	const gchar *name;
	gboolean     on;
} Switch;

static const gchar *const fire_stays[] = {
	"flame3d", "fire3d", "air3d", "air-flow3d", "air-pane3d", "air-surface3d", "air-vent3d", "air-tank3d", "air-source3d", "material-parts3d", "rigid-body3d", "collider3d",
	"joint3d", "landscape3d", "terrain3d", "destructible3d", "destructible-mesh3d", "destructible-terrain3d", NULL
};

/* What a fire has to do with stays, all else goes: nobody walks, shoots or speaks in there, and no
 * code of a game runs beside the editor.  Nothing is heard and nothing is drawn.  @user_data: the
 * types that stay. */
static gboolean
strip_node (LrgNode  *node,
            gpointer  user_data)
{
	const gchar *const *stay = user_data;
	/* these are for the ear and the eye, and take most of the time */
	static const Switch switches[] = {
		{ "air-flow3d", "smoke", FALSE }, { "air3d", "smoke", FALSE }, { "air3d", "sound", FALSE }, { "air3d", "background", FALSE }, { "fire3d", "draws", FALSE }
	};
	GPtrArray     *components = lrg_node_get_components (node);
	LrgNodeVisual *visual = lrg_node_get_visual (node);
	LrgNode       *above;
	guint          i;

	for (i = components->len; i-- > 0;)
	{
		const gchar *type = lrg_component_desc_get_type_name (g_ptr_array_index (components, i));

		if (type == NULL || !g_strv_contains (stay, type))
			lrg_node_remove_component_at (node, i);
	}
	for (i = 0; i < G_N_ELEMENTS (switches); i++)
	{
		LrgComponentDesc *desc = lrg_node_find_component (node, switches[i].type);

		if (desc != NULL)
			lrg_component_desc_set_boolean (desc, switches[i].name, switches[i].on);
	}
	/* a frame of the bench has all the time that it needs */
	if (lrg_node_find_component (node, "air3d") != NULL)
		lrg_component_desc_set_double (lrg_node_find_component (node, "air3d"), "budget", 0.0);
	if (visual == NULL)
		return TRUE;
	/* walls may be what is seen */
	if (lrg_node_visual_get_kind (visual) != LRG_NODE_VISUAL_PRIMITIVE && lrg_node_visual_get_kind (visual) != LRG_NODE_VISUAL_MESH_ASSET)
	{
		lrg_node_set_visual (node, NULL);
		return TRUE;
	}
	/* what a wall is made of is guessed by its look only where nothing says it */
	for (above = node; above != NULL && lrg_node_find_component (above, "air-surface3d") == NULL; above = lrg_node_get_parent (above))
		;
	if (above != NULL)
		lrg_node_visual_set_material_ref (visual, NULL);
	return TRUE;
}

void
editor_fire_strip (LrgLevel           *level,
                   const gchar *const *stay)
{
	if (lrg_level_get_root (level) != NULL)
		lrg_node_foreach (lrg_level_get_root (level), strip_node, (gpointer) stay);
}

LrgAssetManager *
editor_fire_copy_assets (const gchar *project_dir)
{
	LrgAssetManager *out = lrg_asset_manager_new ();
	LrgAssetManager *all = lrg_engine_get_asset_manager (lrg_engine_get_default ());
	const GPtrArray *paths;
	const gchar     *root = all != NULL ? lrg_asset_manager_get_project_root (all) : NULL;
	guint            i;

	if (root != NULL || project_dir != NULL)
		lrg_asset_manager_set_project_root (out, root != NULL ? root : project_dir);
	if (all == NULL)
		return out;
	paths = lrg_asset_manager_get_search_paths (all);
	for (i = 0; paths != NULL && i < paths->len; i++)
		if (g_ptr_array_index (paths, i) != NULL)
			lrg_asset_manager_add_search_path (out, g_ptr_array_index (paths, i));
	paths = lrg_asset_manager_get_asset_dirs (all);
	for (i = 0; paths != NULL && i < paths->len; i++)
		lrg_asset_manager_add_asset_dir (out, g_ptr_array_index (paths, i));
	return out;
}

/* What is noted now stays where it is of the open project. */
void
editor_fire_note_level (const gchar *dir,
                        const gchar *project_dir)
{
	SubstanceNotes notes;

	_lrg_substance_library_keep_notes (&notes);
	_lrg_substance_library_note_level (dir);
	_lrg_substance_library_return_project (&notes);
	if (project_dir != NULL)
	{
		g_autofree gchar *manifest = g_build_filename (project_dir, "project.ryaml", NULL);

		_lrg_substance_parts_read_project (g_file_test (manifest, G_FILE_TEST_EXISTS) ? manifest : NULL);
	}
	(void) lrg_substance_library_get_default ();
}

LrgEditorJob *
editor_fire_last_run (LrgEditor *editor)
{
	g_autoptr(GList) all = lrg_editor_job_list (editor);
	GList           *l;

	for (l = g_list_last (all); l != NULL; l = l->prev)
		if (g_strcmp0 (lrg_editor_job_get_kind (l->data), EDITOR_FIRE_RUN) == 0)
			return l->data;
	return NULL;
}

/* ==========================================================================
 * On the thread
 * ========================================================================== */

static Thing *
thing_of (Run               *run,
          LrgFlameComponent *flame)
{
	guint i;

	for (i = 0; i < run->things->len; i++)
		if (((Thing *) g_ptr_array_index (run->things, i))->flame == flame)
			return g_ptr_array_index (run->things, i);
	return NULL;
}

static void
on_caught (LrgFlameComponent *flame,
           Run               *run)
{
	Thing *thing = thing_of (run, flame);

	if (thing == NULL)
		return;
	if (thing->was == LRG_BURN_PHASE_STARVED)
		tell (run, "flared", thing->guid, "%s has air again and burns on", thing->name);
	else
		tell (run, "caught", thing->guid, "%s catches fire", thing->name);
	if (isnan (thing->caught))
		thing->caught = run->time;
	thing->was = LRG_BURN_PHASE_BURNING;
}

static void
on_out (LrgFlameComponent *flame,
        gboolean           burnt,
        Run               *run)
{
	Thing *thing = thing_of (run, flame);

	if (thing == NULL)
		return;
	thing->was = burnt ? LRG_BURN_PHASE_OUT : LRG_BURN_PHASE_STARVED;
	if (burnt)
	{
		thing->burnt_out = run->time;
		tell (run, "burnt-out", thing->guid, "%s is burnt out", thing->name);
		return;
	}
	if (isnan (thing->starved))
		thing->starved = run->time;
	tell (run, "starved", thing->guid, "%s has no air left for flames and glows", thing->name);
}

static void
on_broke (LrgAirPaneComponent *pane,
          gdouble              pressure,
          Run                 *run)
{
	guint i;

	(void) pressure;
	for (i = 0; i < run->panes->len; i++)
	{
		Pane *one = g_ptr_array_index (run->panes, i);

		if (one->pane != pane)
			continue;
		one->broke = run->time;
		tell (run, "broke", one->guid, "%s breaks", one->name);
	}
}

static gchar *
name_of (LrgEntity3D *entity)
{
	const gchar *name = lrg_entity3d_get_name (entity);

	return g_strdup (name != NULL && *name != '\0' ? name : "something");
}

static void
find_all (Run *run)
{
	g_autoptr(GPtrArray) flames = lrg_world3d_get_components_of_type (run->world, LRG_TYPE_FLAME_COMPONENT);
	g_autoptr(GPtrArray) panes = lrg_world3d_get_components_of_type (run->world, LRG_TYPE_AIR_PANE_COMPONENT);
	guint                i;

	for (i = 0; i < flames->len; i++)
	{
		Thing       *thing = g_new0 (Thing, 1);
		LrgEntity3D *entity = lrg_component_get_entity (g_ptr_array_index (flames, i));

		thing->flame = g_object_ref (g_ptr_array_index (flames, i));
		thing->name = name_of (entity);
		thing->guid = g_strdup (lrg_entity3d_ensure_guid (entity));
		thing->was = LRG_BURN_PHASE_COLD;
		thing->caught = thing->starved = thing->burnt_out = NAN;
		g_object_get (thing->flame, "catches", &thing->catches, NULL);
		g_signal_connect (thing->flame, "caught", G_CALLBACK (on_caught), run);
		g_signal_connect (thing->flame, "went-out", G_CALLBACK (on_out), run);
		g_ptr_array_add (run->things, thing);
	}
	for (i = 0; i < panes->len; i++)
	{
		Pane        *pane = g_new0 (Pane, 1);
		LrgEntity3D *entity = lrg_component_get_entity (g_ptr_array_index (panes, i));

		pane->pane = g_object_ref (g_ptr_array_index (panes, i));
		pane->name = name_of (entity);
		pane->guid = g_strdup (lrg_entity3d_ensure_guid (entity));
		pane->broke = NAN;
		g_signal_connect (pane->pane, "broke", G_CALLBACK (on_broke), run);
		g_ptr_array_add (run->panes, pane);
	}
}

/* Holds a flame to what is meant, and says what burns already. */
static void
light_up (Run *run)
{
	LrgEntity3D  *entity = run->light != NULL ? lrg_world3d_find_by_guid (run->world, run->light) : NULL;
	LrgComponent *cells = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_FIRE_COMPONENT) : NULL;
	guint         i;

	for (i = 0; i < run->things->len; i++)
	{
		Thing         *thing = g_ptr_array_index (run->things, i);
		const gboolean meant = entity != NULL && lrg_component_get_entity (LRG_COMPONENT (thing->flame)) == entity;

		if (meant)
			(void) lrg_flame_component_light (thing->flame);
		thing->was = lrg_flame_component_get_phase (thing->flame);
		if (thing->was != LRG_BURN_PHASE_BURNING)
			continue;
		thing->caught = 0.0;
		tell (run, "lit", thing->guid, meant ? "%s is lit" : "%s burns from the start", thing->name);
	}
	if (cells != NULL && lrg_entity3d_get_component (entity, LRG_TYPE_FLAME_COMPONENT) == NULL)
	{
		g_autofree gchar *name = name_of (entity);

		g_object_set (cells, "lit", TRUE, NULL);
		tell (run, "lit", run->light, "%s is lit", name);
	}
}

static void
add_cell (const gdouble *position,
          const gchar   *material,
          gdouble        fuel_fraction,
          gpointer       user_data)
{
	(void) position;
	(void) material;
	/* as what stands beside it feels it */
	*(gdouble *) user_data += BURNING_CELL_WATTS * CLAMP (4.0 * fuel_fraction, 0.15, 1.0);
}

/* W of all that burns */
static gdouble
all_heat (Run *run)
{
	LrgFireSystem *cells = lrg_fire_component_find (run->world);
	gdouble        sum = 0.0;
	guint          i;

	for (i = 0; i < run->things->len; i++)
		sum += lrg_flame_component_get_heat (((Thing *) g_ptr_array_index (run->things, i))->flame, NULL, NULL, NULL);
	if (cells != NULL)
		_lrg_fire_system_foreach_burning (cells, add_cell, &sum);
	return sum;
}

static LrgAirFlow *
flow_of (Run *run)
{
	LrgAirFlowComponent *air = lrg_air_flow_component_find (run->world);

	return air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
}

/* The room as it is called: by the first thing in it that can burn. */
static const Room *
room_of (Run              *run,
         LrgAirFlow       *flow,
         const LrgAirRoom *is)
{
	Room *room;
	guint i;

	for (i = 0; i < run->rooms->len; i++)
	{
		room = g_ptr_array_index (run->rooms, i);
		if (room->id == is->id)
			return room;
	}
	room = g_new0 (Room, 1);
	room->id = is->id;
	room->volume = is->volume;
	for (i = 0; i < run->things->len && room->name == NULL; i++)
	{
		Thing        *thing = g_ptr_array_index (run->things, i);
		LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (thing->flame));
		LrgAirSample  air;
		gfloat        at[3], near[3];

		if (entity == NULL)
			continue;
		lrg_entity3d_get_world_position (entity, at);
		if (_lrg_room_fire_find (flow, at, TRUE, near, &air) && air.room == is->id)
			room->name = g_strdup_printf ("Room of %s", thing->name);
	}
	if (room->name == NULL)
		room->name = g_strdup_printf ("Room %u", is->id);
	g_ptr_array_add (run->rooms, room);
	return room;
}

/* One line of the timeline.  Returns W. */
static gdouble
take_sample (Run *run)
{
	LrgAirFlow   *flow = flow_of (run);
	JsonObject   *o = json_object_new ();
	JsonArray    *rooms = json_array_new ();
	const gdouble watts = all_heat (run);
	guint         i, k;

	set_rounded (o, "time", run->time, 10.0);
	set_rounded (o, "watts", watts, 1.0);
	if (flow != NULL)
	{
		g_autoptr(LrgAirSnapshot) snapshot = lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (flow));
		LrgAirLayers             *layers = lrg_air_flow_get_layers (flow);

		for (i = 0; snapshot != NULL && i < lrg_air_snapshot_get_n_rooms (snapshot); i++)
		{
			const LrgAirRoom *is = lrg_air_snapshot_get_room (snapshot, i);
			const guint       n = is != NULL && layers != NULL ? lrg_air_layers_get_n_layers (layers, is->id) : 0;
			gdouble           high = -INFINITY, low = INFINITY;
			LrgAirSample      air;
			JsonObject       *r;

			if (is == NULL || is->outside || is->volume < LEAST_ROOM)
				continue;
			for (k = 0; k < n; k++)
				if (lrg_air_layers_get_layer (layers, is->id, k, &air, NULL, NULL, NULL))
				{
					high = MAX (high, (gdouble) air.temperature);
					low = MIN (low, (gdouble) air.temperature);
				}
			if (!(layers != NULL ? lrg_air_layers_get_at (layers, is->id, (gdouble) MIN (is->min[1] + FACE, is->max[1]), &air)
			                     : lrg_air_gas_get_room (lrg_air_flow_get_gas (flow), is->id, &air)))
				continue;
			if (n == 0)
				high = low = (gdouble) air.temperature;
			r = json_object_new ();
			json_object_set_int_member (r, "room", room_of (run, flow, is)->id);
			set_rounded (r, "high", high - 273.15, 10.0);
			set_rounded (r, "low", low - 273.15, 10.0);
			set_rounded (r, "oxygen", 100.0 * lrg_air_sample_get_fraction (&air, LRG_AIR_OXYGEN), 100.0);
			json_array_add_object_element (rooms, r);
		}
	}
	json_object_set_array_member (o, "rooms", rooms);
	json_array_add_object_element (run->samples, o);
	return watts;
}

/* Whether hot smoke alone would light all that can burn */
static void
look_for_flashover (Run *run)
{
	LrgAirFlow *flow = flow_of (run);
	guint       i;

	if (flow == NULL || isfinite (run->flashover))
		return;
	for (i = 0; i < run->things->len; i++)
	{
		const Thing  *thing = g_ptr_array_index (run->things, i);
		LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (thing->flame));
		LrgAirSample  air;
		gfloat        at[3], near[3];
		gdouble       flux;

		if (!thing->catches || entity == NULL)
			continue;
		lrg_entity3d_get_world_position (entity, at);
		run->in_room = run->in_room || _lrg_room_fire_find (flow, at, TRUE, near, &air);
		flux = _lrg_room_fire_get_flux (flow, at);
		if (flux <= run->most_flux)
			continue;
		run->most_flux = flux;
		run->most_flux_at = run->time;
		run->most_flux_on = thing;
	}
	if (run->most_flux < EDITOR_FIRE_FLASHOVER)
		return;
	run->flashover = run->time;
	run->flashed = run->most_flux_on;
	tell (run, "flashover", run->flashed->guid, "Flashover: 20 kW/m2 of smoke on %s", run->flashed->name);
}

/* Why there was no flashover */
static gchar *
why_not (Run *run)
{
	LrgAirFlowComponent *air = lrg_air_flow_component_find (run->world);
	LrgAirFlow          *flow = flow_of (run);
	const Thing         *first = NULL;
	gboolean             any = FALSE;
	GString             *text;
	guint                i;

	for (i = 0; i < run->things->len; i++)
	{
		const Thing *thing = g_ptr_array_index (run->things, i);

		any = any || thing->catches;
		if (isfinite (thing->starved) && (first == NULL || thing->starved < first->starved))
			first = thing;
	}
	if (!any)
		return g_strdup ("Nothing here has catches, so there is nothing that hot smoke could light");
	if (flow == NULL)
		return g_strdup ("There is no air-flow3d, so there are no rooms that smoke could fill");
	if (!run->in_room)
		return g_strdup ("What can burn stands in the open: smoke does not gather there");
	text = g_string_new (NULL);
	if (run->most_flux_on != NULL)
	{
		g_autofree gchar *when = clock_of (run->most_flux_at);

		g_string_append_printf (text, "Hot smoke shone %.1f kW/m2 at most, on %s at %s; it takes 20", 1e-3 * run->most_flux, run->most_flux_on->name, when);
	}
	else
		g_string_append (text, "The smoke stayed cold");
	if (first != NULL)
	{
		g_autofree gchar *when = clock_of (first->starved);

		g_string_append_printf (text, ". %s ran out of air at %s: a door or a window that is open would feed it", first->name, when);
	}
	if (lrg_air_flow_get_layers (flow) == NULL)
		g_string_append (text, ". The air-flow3d has layers off, so heat does not gather under the ceiling");
	if (!_lrg_flames_are_on (G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (air)))))
		g_string_append (text, ". The switch flames is off, so no pane minds the heat");
	return g_string_free (text, FALSE);
}

static JsonNode *
say_all (Run    *run,
         gint64  began)
{
	JsonObject *o = json_object_new ();
	JsonArray  *a = json_array_new ();
	guint       i;

	set_rounded (o, "seconds", run->time, 10.0);
	set_rounded (o, "every", run->every, 10.0);
	if (run->light != NULL)
		json_object_set_string_member (o, "light", run->light);
	for (i = 0; i < run->things->len; i++)
	{
		const Thing *thing = g_ptr_array_index (run->things, i);
		JsonObject  *r = json_object_new ();
		gdouble      burnt = 0.0;

		(void) lrg_flame_component_get_heat (thing->flame, NULL, NULL, &burnt);
		json_object_set_string_member (r, "node", thing->guid);
		json_object_set_string_member (r, "name", thing->name);
		json_object_set_string_member (r, "phase", sp_nick (LRG_TYPE_BURN_PHASE, (gint) lrg_flame_component_get_phase (thing->flame)));
		set_rounded (r, "caught", thing->caught, 10.0);
		set_rounded (r, "peak_watts", thing->peak, 1.0);
		if (thing->peak > 0.0)
			set_rounded (r, "peak_at", thing->peak_at, 10.0);
		set_rounded (r, "starved", thing->starved, 10.0);
		set_rounded (r, "burnt_out", thing->burnt_out, 10.0);
		set_rounded (r, "burnt_kg", burnt, 1e3);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "fires", a);
	a = json_array_new ();
	for (i = 0; i < run->panes->len; i++)
	{
		const Pane *pane = g_ptr_array_index (run->panes, i);
		JsonObject *r = json_object_new ();

		json_object_set_string_member (r, "node", pane->guid);
		json_object_set_string_member (r, "name", pane->name);
		set_rounded (r, "broke", pane->broke, 10.0);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "panes", a);
	if (isfinite (run->flashover))
	{
		set_rounded (o, "flashover", run->flashover, 10.0);
		json_object_set_string_member (o, "flashover_on", run->flashed->guid);
	}
	else
	{
		g_autofree gchar *why = why_not (run);

		json_object_set_string_member (o, "no_flashover", why);
	}
	a = json_array_new ();
	for (i = 0; i < run->rooms->len; i++)
	{
		const Room *room = g_ptr_array_index (run->rooms, i);
		JsonObject *r = json_object_new ();

		json_object_set_int_member (r, "room", room->id);
		json_object_set_string_member (r, "name", room->name);
		set_rounded (r, "volume", (gdouble) room->volume, 10.0);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "rooms", a);
	json_object_set_array_member (o, "events", json_array_ref (run->events));
	json_object_set_array_member (o, "samples", json_array_ref (run->samples));
	set_rounded (o, "took", 1e-6 * (gdouble) (g_get_monotonic_time () - began), 100.0);
	return sp_node (o);
}

static gboolean
burn (Run           *run,
      LrgEditorJob  *job,
      GCancellable  *cancellable,
      GError       **error)
{
	const guint steps = (guint) (run->seconds * 60.0 + 0.5);
	const guint every = MAX ((guint) (run->every * 60.0 + 0.5), 1u);
	guint       i, k;

	lrg_editor_job_report (job, 0.0, "Making the level");
	if (!_lrg_level_instantiate_3d_aside (run->level, run->world, run->assets, run->dir, error))
		return FALSE;
	(void) lrg_world3d_ensure_physics (run->world);
	find_all (run);
	/* in the first step the level gets its bodies, in the second its air */
	for (i = 0; i < 2; i++)
	{
		if (g_cancellable_set_error_if_cancelled (cancellable, error))
			return FALSE;
		lrg_world3d_step (run->world, STEP);
	}
	light_up (run);
	(void) take_sample (run);
	for (i = 1; i <= steps; i++)
	{
		if (g_cancellable_set_error_if_cancelled (cancellable, error))
			return FALSE;
		run->time = (gdouble) i / 60.0;
		lrg_world3d_step (run->world, STEP);
		for (k = 0; k < run->things->len; k++)
		{
			Thing        *thing = g_ptr_array_index (run->things, k);
			const gdouble watts = lrg_flame_component_get_heat (thing->flame, NULL, NULL, NULL);

			if (watts <= thing->peak)
				continue;
			thing->peak = watts;
			thing->peak_at = run->time;
		}
		if (i % LOOK_EVERY == 0)
			look_for_flashover (run);
		if (i % every == 0 || i == steps)
			(void) take_sample (run);
		if (i % 60u == 0)
		{
			g_autofree gchar *now = clock_of (run->time);
			g_autofree gchar *end = clock_of (run->seconds);
			g_autofree gchar *heat = heat_of (all_heat (run));
			g_autofree gchar *stage = g_strdup_printf ("%s of %s: %s", now, end, heat);

			lrg_editor_job_report (job, 0.99 * i / steps, stage);
		}
	}
	return TRUE;
}

static gboolean
run_job (LrgEditorJob  *job,
         GCancellable  *cancellable,
         gpointer       user_data,
         GError       **error)
{
	Run          *run = user_data;
	const gint64  began = g_get_monotonic_time ();
	gboolean      good;

	run->things = g_ptr_array_new_with_free_func (thing_free);
	run->panes = g_ptr_array_new_with_free_func (pane_free);
	run->rooms = g_ptr_array_new_with_free_func (room_free);
	run->events = json_array_new ();
	run->samples = json_array_new ();
	run->flashover = NAN;
	run->world = lrg_world3d_new ();
	good = burn (run, job, cancellable, error);
	if (good)
		lrg_editor_job_set_result (job, say_all (run, began));
	/* the world goes on the thread that made it */
	for (; run->panes->len > 0; g_ptr_array_remove_index (run->panes, run->panes->len - 1u))
		g_signal_handlers_disconnect_by_data (((Pane *) g_ptr_array_index (run->panes, run->panes->len - 1u))->pane, run);
	for (; run->things->len > 0; g_ptr_array_remove_index (run->things, run->things->len - 1u))
		g_signal_handlers_disconnect_by_data (((Thing *) g_ptr_array_index (run->things, run->things->len - 1u))->flame, run);
	g_clear_pointer (&run->things, g_ptr_array_unref);
	g_clear_pointer (&run->panes, g_ptr_array_unref);
	g_clear_pointer (&run->rooms, g_ptr_array_unref);
	g_clear_pointer (&run->events, json_array_unref);
	g_clear_pointer (&run->samples, json_array_unref);
	g_clear_object (&run->world);
	return good;
}

/* ==========================================================================
 * Starting it
 * ========================================================================== */

LrgEditorJob *
editor_fire_run (LrgEditor    *editor,
                 const gchar  *project_dir,
                 LrgNode      *light,
                 gdouble       seconds,
                 gdouble       every,
                 GError      **error)
{
	g_autoptr(GPtrArray) fires = editor_fire_in_level (editor, "flame3d");
	g_autoptr(GPtrArray) cells = editor_fire_in_level (editor, "fire3d");
	g_autofree gchar    *label = NULL;
	gboolean             burns = FALSE;
	LrgNode             *fire = light;
	Run                 *run;
	guint                i;

	if (lrg_editor_job_find_running (editor, EDITOR_FIRE_RUN) != NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "A fire is being worked out already: wait for it, or cancel its job");
		return NULL;
	}
	if (fires->len + cells->len == 0)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "Nothing in this level has a flame3d: fire.give gives it one");
		return NULL;
	}
	for (i = 0; i < fires->len; i++)
		burns = burns || editor_fire_is_on (editor_fire_desc (g_ptr_array_index (fires, i)), "lit");
	for (i = 0; i < cells->len; i++)
		burns = burns || editor_fire_is_on (lrg_node_find_component (g_ptr_array_index (cells, i), "fire3d"), "lit");
	if (light != NULL && lrg_node_find_component (light, "fire3d") == NULL)
		fire = editor_fire_of (light);
	if (light != NULL && fire == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "'%s' has no flame3d, so it cannot be lit: fire.give gives it one",
		             lrg_node_get_name (light) != NULL ? lrg_node_get_name (light) : "It");
		return NULL;
	}
	if (fire == NULL && !burns)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "Nothing burns in this level: say what is lit");
		return NULL;
	}
	run = g_new0 (Run, 1);
	run->level = editor_air_copy_level (editor, project_dir, &run->dir, error);
	if (run->level == NULL)
	{
		run_free (run);
		return NULL;
	}
	editor_fire_strip (run->level, fire_stays);
	editor_fire_note_level (run->dir, project_dir);
	run->assets = editor_fire_copy_assets (project_dir);
	run->light = fire != NULL ? g_strdup (lrg_node_get_guid (fire)) : NULL;
	run->seconds = CLAMP (seconds, 1.0, EDITOR_FIRE_MOST_SECONDS);
	run->every = CLAMP (every, 1.0, 60.0);
	label = fire != NULL && lrg_node_get_name (fire) != NULL ? g_strdup_printf ("Burn %s", lrg_node_get_name (fire)) : g_strdup ("Burn what is lit");
	return lrg_editor_job_start (editor, EDITOR_FIRE_RUN, label, run_job, run, run_free, error);
}
