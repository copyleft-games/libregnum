/* lrg-editor-fight.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-air-private.h"
#include "lrg-editor-bench-private.h"
#include "lrg-editor-fight-private.h"
#include "lrg-editor-fire-private.h"
#include "lrg-editor-firearm-private.h"
#include "lrg-editor-life-private.h"
#include "lrg-editor-selection.h"
#include "lrg-editor-server-params-private.h"
#include "lrg-editor-server-private.h"
#include "../explosive/lrg-grenade-component.h"
#include "../fight/lrg-fight-private.h"
#include "../fight/lrg-fighter-component.h"
#include "../firearm/lrg-firearm-component.h"
#include "../firearm/lrg-shooter-component.h"
#include "../flame/lrg-smoke-veil-private.h"
#include "../level/lrg-level.h"
#include "../level/lrg-level-instantiate.h"
#include "../level/lrg-node-visual.h"
#include "../life/lrg-creature-component.h"
#include "../life/lrg-life-component.h"
#include "../life/lrg-species.h"
#include "../substance/lrg-substance-private.h"
#include "../world3d/lrg-entity3d.h"

#define FIGHTER_TYPE "fighter3d"
#define PERCEPTS     (16u)
#define NEAR_BY      (8.0)       /* m within which fighters look for cover */
#define SAME         (2.0)       /* m within which a thing noticed is the one that they mean */

/* Reaction, courage, patience and range are guesses for games: a guard stays near their post, a
 * recruit is soon kept down, a veteran is not. */
static const EditorFightPreset presets[] = {
	{ "guard", "Guard", "reaction=0.5;courage=0.5;patience=12;range=150" },
	{ "soldier", "Soldier", "reaction=0.4;courage=0.5;patience=25;range=300" },
	{ "recruit", "Recruit", "reaction=0.9;courage=0.1;patience=15;range=150" },
	{ "veteran", "Veteran", "reaction=0.25;courage=0.9;patience=60;range=400" }
};

const EditorFightPreset *
editor_fight_presets (guint *out_n)
{
	*out_n = G_N_ELEMENTS (presets);
	return presets;
}

/* ==========================================================================
 * In the level
 * ========================================================================== */

GPtrArray *
editor_fight_in_level (LrgEditor *editor)
{
	return editor_fire_in_level (editor, FIGHTER_TYPE);
}

static gboolean
find_type (LrgNode  *node,
           gpointer  data)
{
	LrgNode **found = data;

	if (lrg_node_find_component (node, FIGHTER_TYPE) != NULL)
		*found = node;
	return *found == NULL;
}

LrgNode *
editor_fight_of (LrgNode *node)
{
	LrgNode *found = NULL;

	/* all of the level is nobody */
	if (node == NULL || lrg_node_get_parent (node) == NULL)
		return NULL;
	lrg_node_foreach (node, find_type, &found);
	while (found == NULL && node != NULL)
	{
		if (lrg_node_find_component (node, FIGHTER_TYPE) != NULL)
			found = node;
		node = lrg_node_get_parent (node);
	}
	return found;
}

static const gchar *
name_of (LrgNode *node)
{
	return lrg_node_get_name (node) != NULL ? lrg_node_get_name (node) : "Somebody";
}

static gboolean
find_gun_below (LrgNode  *node,
                gpointer  data)
{
	LrgNode **found = data;

	if (lrg_node_find_component (node, "firearm3d") != NULL)
		*found = node;
	return *found == NULL;
}

/* As fighter3d finds it: what a shooter3d holds, else a gun on the node or below it */
static LrgNode *
find_gun (LrgEditor *editor,
          LrgNode   *node)
{
	LrgComponentDesc *shooter = lrg_node_find_component (node, "shooter3d");
	const gchar      *name = shooter != NULL ? editor_air_word (shooter, "gun", "") : "";
	LrgNode          *gun = NULL;

	if (*name != '\0')
	{
		g_autoptr(GPtrArray) all = editor_firearm_in_level (editor);
		guint                i;

		for (i = 0; i < all->len; i++)
			if (g_strcmp0 (lrg_node_get_name (g_ptr_array_index (all, i)), name) == 0)
				return g_ptr_array_index (all, i);
	}
	lrg_node_foreach (node, find_gun_below, &gun);
	return gun;
}

gboolean
editor_fight_read_node (LrgEditor       *editor,
                        LrgNode         *node,
                        EditorFightSpec *out)
{
	LrgComponentDesc *desc = node != NULL ? lrg_node_find_component (node, FIGHTER_TYPE) : NULL;
	LrgComponentDesc *creature = node != NULL ? lrg_node_find_component (node, "creature3d") : NULL;

	memset (out, 0, sizeof *out);
	out->team = out->foes = out->firearm = "";
	lrg_fighter_nature_init (&out->nature);
	if (desc == NULL)
		return FALSE;
	out->team = editor_air_word (desc, "team", "");
	out->foes = editor_air_word (desc, "foes", "");
	out->nature.reaction = editor_air_number (desc, "reaction");
	out->nature.courage = editor_air_number (desc, "courage");
	out->nature.patience = editor_air_number (desc, "patience");
	out->nature.range = editor_air_number (desc, "range");
	if (creature != NULL)
	{
		out->species = editor_air_word (creature, "species", "");
		if (*out->species == '\0')
			out->species = editor_air_word (creature, "species-path", "");
	}
	out->gun = find_gun (editor, node);
	if (out->gun != NULL)
		out->firearm = editor_air_word (editor_firearm_desc (out->gun, NULL), "firearm", "");
	return TRUE;
}

/* ==========================================================================
 * Making one
 * ========================================================================== */

static guint
index_of (LrgNode     *node,
          const gchar *type)
{
	guint index = G_MAXUINT;

	(void) g_ptr_array_find (lrg_node_get_components (node), lrg_node_find_component (node, type), &index);
	return index;
}

/* Gives it the component when it has none, and the values */
static void
put (LrgEditor   *editor,
     LrgNode     *node,
     const gchar *type,
     const gchar *name,
     const gchar *values)
{
	const EditorAirPreset preset = { type, name, values };

	if (lrg_node_find_component (node, type) == NULL)
	{
		g_autoptr(LrgComponentDesc) desc = lrg_component_desc_new (type);

		lrg_editor_add_component (editor, node, desc);
	}
	(void) editor_air_apply_preset (editor, node, index_of (node, type), &preset);
}

gboolean
editor_fight_give (LrgEditor    *editor,
                   LrgNode      *node,
                   const gchar  *preset,
                   const gchar  *team,
                   GError      **error)
{
	const EditorFightPreset *is = NULL;
	guint                    i;

	if (node == NULL || lrg_node_get_parent (node) == NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "Select a node first: the one that shall be somebody with a gun");
		return FALSE;
	}
	for (i = 0; i < G_N_ELEMENTS (presets) && is == NULL; i++)
		if (g_strcmp0 (presets[i].name, preset) == 0)
			is = &presets[i];
	if (is == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS, "'preset' must be guard, soldier, recruit or veteran, not '%s'", preset);
		return FALSE;
	}
	lrg_editor_begin_group (editor, "Make a Fighter");
	/* nobody lives in a level without one, as with Create > Living World */
	if (editor_life_find_node (editor, NULL) == NULL)
		(void) editor_life_create (editor, "life", (const gfloat[3]) { 0.0f, 0.0f, 0.0f }, NULL);
	/* a creature that somebody chose stays what it is, unless it would run from the first shot */
	if (lrg_node_find_component (node, "creature3d") == NULL || g_strcmp0 (editor_air_word (lrg_node_find_component (node, "creature3d"), "species", ""), "person") == 0 ||
	    (*editor_air_word (lrg_node_find_component (node, "creature3d"), "species", "") == '\0' && *editor_air_word (lrg_node_find_component (node, "creature3d"), "species-path", "") == '\0'))
		put (editor, node, "creature3d", is->name, "species=soldier");
	put (editor, node, FIGHTER_TYPE, is->name, is->values);
	if (team != NULL)
	{
		g_auto(GValue) value = G_VALUE_INIT;

		g_value_init (&value, G_TYPE_STRING);
		g_value_set_string (&value, team);
		(void) lrg_editor_set_component_value (editor, node, index_of (node, FIGHTER_TYPE), "team", &value, FALSE);
	}
	lrg_editor_end_group (editor);
	return TRUE;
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

static gboolean
find_muzzle (LrgNode  *node,
             gpointer  data)
{
	gboolean *found = data;

	*found = *found || lrg_node_find_component (node, "air-gun3d") != NULL;
	return !*found;
}

static void
check_one (GArray    *out,
           LrgEditor *editor,
           LrgNode   *node)
{
	const gchar      *name = name_of (node);
	LrgComponentDesc *shooter = lrg_node_find_component (node, "shooter3d");
	EditorFightSpec   spec;

	(void) editor_fight_read_node (editor, node, &spec);
	if (spec.species == NULL)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "creature", node, "%s has no creature3d: it is that which sees, hears and walks, so they do nothing: give it one with species: soldier", name);
	else if (strcmp (spec.species, "person") == 0)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "species", node, "%s is a person, who fears shots and runs from them: species: soldier does not", name);
	if (spec.gun == NULL && shooter != NULL && *editor_air_word (shooter, "gun", "") != '\0')
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "gun", node, "%s has no gun: nothing with a firearm3d is called '%s'", name, editor_air_word (shooter, "gun", ""));
	else if (spec.gun == NULL)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "gun", node, "%s has no gun, so they only watch: put one of firearms/*.rprefab below the node, or name one in a shooter3d", name);
	else
	{
		gboolean muzzle = FALSE;

		lrg_node_foreach (spec.gun, find_muzzle, &muzzle);
		if (!muzzle)
			editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "muzzle", spec.gun, "%s, the gun of %s, has no air-gun3d below it: it shoots, and no bullet comes out", name_of (spec.gun), name);
	}
	if (shooter != NULL && lrg_node_find_component (node, "person3d") == NULL)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "person", node, "%s has a shooter3d but no person3d: there are no hands to hold the gun, and it points wherever it did", name);
}

/* Whether there is somebody to fight: another team, or a kind that one of them has for a foe */
static void
check_sides (GArray    *out,
             LrgEditor *editor,
             GPtrArray *all)
{
	EditorFightSpec first;
	guint           i;

	(void) editor_fight_read_node (editor, g_ptr_array_index (all, 0), &first);
	for (i = 0; i < all->len; i++)
	{
		EditorFightSpec spec;

		(void) editor_fight_read_node (editor, g_ptr_array_index (all, i), &spec);
		if (*spec.foes != '\0' || strcmp (spec.team, first.team) != 0)
			return;
	}
	if (*first.team == '\0')
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "sides", g_ptr_array_index (all, 0), "Nobody has a team, so all are friends: write team: red and team: blue, or foes: player");
	else
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "sides", g_ptr_array_index (all, 0), "All fighters are of the team %s: there is nobody to fight. Give some another team, or name foes", first.team);
}

/* Something that smokes, for who hides behind it */
static LrgNode *
find_smoke (LrgEditor *editor)
{
	static const gchar *const types[] = { "smoke3d", "flame3d", "blowout3d", "grenade3d" };
	guint                     i, k;

	for (i = 0; i < G_N_ELEMENTS (types); i++)
	{
		g_autoptr(GPtrArray) all = editor_fire_in_level (editor, types[i]);

		for (k = 0; k < all->len; k++)
			if (strcmp (types[i], "grenade3d") != 0 || strcmp (editor_air_word (lrg_node_find_component (g_ptr_array_index (all, k), types[i]), "kind", ""), "smoke") == 0)
				return g_ptr_array_index (all, k);
	}
	return NULL;
}

GArray *
editor_fight_check (LrgEditor   *editor,
                    const gchar *project_dir,
                    LrgNode     *node)
{
	GArray              *out = g_array_new (FALSE, TRUE, sizeof (EditorVehicleFinding));
	g_autoptr(GPtrArray) all = editor_fight_in_level (editor);
	g_autoptr(GPtrArray) walkers = editor_fire_in_level (editor, "walker3d");
	LrgNode             *smoke = find_smoke (editor);
	const gchar         *who = NULL;
	guint                i;

	g_array_set_clear_func (out, clear_finding);
	/* a level where nobody fights has none of these faults */
	if (all->len == 0)
		return out;
	for (i = 0; i < all->len; i++)
		if (node == NULL || node == g_ptr_array_index (all, i))
			check_one (out, editor, g_ptr_array_index (all, i));
	if (editor_life_find_node (editor, NULL) == NULL)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "life", NULL, "The level has no life3d, so nobody lives and nobody fights: Create > Living World > Life");
	check_sides (out, editor, all);
	if (walkers->len > 0)
		/* it is asked of who walks and of who follows, so of each of them */
		for (i = 0; i < all->len; i++)
		{
			if (editor_bench_decide (editor, project_dir, g_ptr_array_index (all, i), LRG_FIGHT_SYSTEM_TRACKING, &who) == LRG_SUBSTANCE_SWITCH_ON)
				continue;
			editor_vehicle_find_fault (out, EDITOR_VEHICLE_INFO, "tracking", g_ptr_array_index (all, i),
			                           "The switch tracking is not on for %s: they hear no step and follow no print, though somebody walks here: write materials: {tracking: on} into the level",
			                           name_of (g_ptr_array_index (all, i)));
			break;
		}
	if (smoke != NULL && editor_bench_decide (editor, project_dir, NULL, LRG_FLAME_SYSTEM_SMOKE_HIDES, &who) != LRG_SUBSTANCE_SWITCH_ON)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "smoke-hides", smoke,
		                           "The switch smoke-hides is not on: they see through the smoke of %s: write materials: {smoke-hides: on} into the level", name_of (smoke));
	g_array_sort (out, worst_first);
	return out;
}

/* ==========================================================================
 * A look
 * ========================================================================== */

static EditorFightLook *
new_look (void)
{
	EditorFightLook *look = g_new0 (EditorFightLook, 1);

	look->fighters = g_array_new (FALSE, TRUE, sizeof (EditorFighter));
	look->prints = g_array_new (FALSE, TRUE, sizeof (EditorFightPrint));
	look->puffs = g_array_new (FALSE, TRUE, sizeof (EditorFightPuff));
	look->texts = g_string_chunk_new (2048);
	return look;
}

void
editor_fight_look_free (EditorFightLook *look)
{
	g_array_unref (look->fighters);
	g_array_unref (look->prints);
	g_array_unref (look->puffs);
	g_string_chunk_free (look->texts);
	g_free (look);
}

const EditorFighter *
editor_fight_look_find (EditorFightLook *look,
                        const gchar     *guid)
{
	guint i;

	for (i = 0; look != NULL && guid != NULL && i < look->fighters->len; i++)
		if (strcmp (g_array_index (look->fighters, EditorFighter, i).guid, guid) == 0)
			return &g_array_index (look->fighters, EditorFighter, i);
	return NULL;
}

static const gchar *
keep (EditorFightLook *look,
      const gchar     *text)
{
	return text != NULL ? g_string_chunk_insert_const (look->texts, text) : NULL;
}

static gdouble
apart (const gdouble *a,
       const gdouble *b)
{
	return hypot (a[0] - b[0], a[2] - b[2]);
}

/* The entity of a creature, by its number; NULL for one that a region bred */
static LrgEntity3D *
find_creature (LrgWorld3D *world,
               guint       id)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_CREATURE_COMPONENT);
	guint                i;

	for (i = 0; id != 0 && i < all->len; i++)
		if (lrg_creature_component_get_id (g_ptr_array_index (all, i)) == id)
			return lrg_component_get_entity (g_ptr_array_index (all, i));
	return NULL;
}

static const gchar *
entity_name (LrgEntity3D *entity)
{
	const gchar *name = entity != NULL ? lrg_entity3d_get_name (entity) : NULL;

	return name != NULL && *name != '\0' ? name : NULL;
}

/* What is meant by a place that they know of: the nearest of what they have noticed */
static gboolean
find_percept (LrgLife        *life,
              guint           id,
              const gdouble  *at,
              gboolean        seen,
              LrgLifePercept *out)
{
	LrgLifePercept all[PERCEPTS];
	const guint    n = MIN (lrg_life_get_percepts (life, id, all, PERCEPTS), PERCEPTS);
	gdouble        nearest = SAME;
	guint          i;

	for (i = 0; i < n; i++)
	{
		const gdouble far = apart (all[i].position, at);

		if (far >= nearest || (seen && all[i].how != LRG_LIFE_SENSE_SIGHT))
			continue;
		nearest = far;
		*out = all[i];
	}
	return nearest < SAME;
}

static void
name_foe (EditorFightLook *look,
          EditorFighter   *one,
          LrgWorld3D      *world,
          LrgLife         *life)
{
	const gdouble  *at = one->view.sees ? one->view.foe : one->mind.last;
	LrgLifePercept  is;
	LrgEntity3D    *entity;

	if (!(one->view.sees || one->mind.knows) || !find_percept (life, one->id, at, one->view.sees, &is))
		return;
	entity = find_creature (world, is.who);
	/* a noise is nobody yet */
	if (entity == NULL && !one->view.sees)
		return;
	one->foe = keep (look, entity_name (entity) != NULL ? entity_name (entity) : is.kind);
	one->foe_guid = entity != NULL ? keep (look, lrg_entity3d_get_guid (entity)) : NULL;
}

/* A creature fears what its species does and what has hurt it, whatever the fighter wants */
static void
read_dread (EditorFightLook *look,
            EditorFighter   *one,
            LrgWorld3D      *world,
            LrgLife         *life)
{
	LrgLifePercept all[PERCEPTS];
	const guint    n = MIN (lrg_life_get_percepts (life, one->id, all, PERCEPTS), PERCEPTS);
	gdouble        most = 0.0;
	guint          i;

	for (i = 0; i < n; i++)
	{
		LrgEntity3D *entity = find_creature (world, all[i].who);

		if (!(all[i].fear > most))
			continue;
		most = all[i].fear;
		one->dread = keep (look, entity_name (entity) != NULL ? entity_name (entity) : all[i].kind);
	}
}

static void
read_senses (EditorFightLook *look,
             EditorFighter   *one,
             LrgWorld3D      *world,
             LrgLife         *life)
{
	LrgLifePercept is;

	name_foe (look, one, world, life);
	read_dread (look, one, world, life);
	if (one->view.hears)
	{
		const gboolean found = find_percept (life, one->id, one->view.heard, FALSE, &is);
		LrgEntity3D   *entity = found ? find_creature (world, is.who) : NULL;

		one->heard = keep (look, entity_name (entity) != NULL ? entity_name (entity) : found ? is.kind : "something");
	}
	if (one->view.danger)
		one->danger = keep (look, find_percept (life, one->id, one->view.danger_at, FALSE, &is) && (strcmp (is.kind, "fire") == 0 || strcmp (is.kind, "gas") == 0) ? is.kind : "grenade");
}

static void
read_shield (EditorFightLook     *look,
             const FighterShield *from,
             EditorFightShield   *out)
{
	if (from->what == NULL)
		return;
	out->name = keep (look, entity_name (from->what) != NULL ? entity_name (from->what) : "something");
	out->guid = keep (look, lrg_entity3d_get_guid (from->what));
	out->made = from->made != NULL ? keep (look, lrg_substance_get_name (from->made)) : NULL;
	out->thick = from->thick;
	out->needs = from->needs;
}

/* Whom they would hide from: whom they know of, else the nearest who is not of their team */
static gboolean
find_threat (EditorFightLook *look,
             EditorFighter   *one,
             LrgWorld3D      *world,
             gdouble         *out)
{
	g_autoptr(GPtrArray) all = NULL;
	gdouble              nearest = G_MAXDOUBLE;
	guint                i, k;

	if (one->view.sees || one->mind.knows)
	{
		memcpy (out, one->view.sees ? one->view.foe : one->mind.last, 3 * sizeof *out);
		one->against = one->foe != NULL ? one->foe : keep (look, "whom they heard");
		return TRUE;
	}
	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_FIGHTER_COMPONENT);
	for (i = 0; i < all->len; i++)
	{
		LrgEntity3D      *entity = lrg_component_get_entity (g_ptr_array_index (all, i));
		LrgComponent     *creature = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_CREATURE_COMPONENT) : NULL;
		g_autofree gchar *team = NULL;
		gfloat            at[3];
		gdouble           place[3];

		g_object_get (g_ptr_array_index (all, i), "team", &team, NULL);
		if (entity == NULL || strcmp (team != NULL ? team : "", one->team) == 0)
			continue;
		if (creature != NULL && lrg_creature_component_get_id (LRG_CREATURE_COMPONENT (creature)) != 0)
		{
			LrgLifeReading them;

			if (lrg_creature_component_read (LRG_CREATURE_COMPONENT (creature), &them) && !them.alive)
				continue;
		}
		lrg_entity3d_get_world_position (entity, at);
		for (k = 0; k < 3; k++)
			place[k] = (gdouble) at[k];
		if (apart (place, one->now.position) >= nearest)
			continue;
		nearest = apart (place, one->now.position);
		memcpy (out, place, sizeof place);
		/* the middle of the body, as fighters have it */
		out[1] += 1.25;
		one->against = keep (look, entity_name (entity) != NULL ? entity_name (entity) : "somebody");
	}
	return nearest < G_MAXDOUBLE;
}

static void
read_cover (EditorFightLook     *look,
            EditorFighter       *one,
            LrgFighterComponent *fighter,
            LrgWorld3D          *world)
{
	FighterCover cover;
	gdouble      threat[3];

	one->searched = TRUE;
	if (!find_threat (look, one, world, threat))
		return;
	_lrg_fighter_component_find_cover (fighter, one->now.position, threat, &cover);
	one->covered = cover.covered;
	one->has_cover = cover.has;
	memcpy (one->cover, cover.has ? cover.place : one->now.position, sizeof one->cover);
	read_shield (look, &cover.shield, &one->shield);
	read_shield (look, &cover.weak, &one->weak);
}

LrgFirearmComponent *
editor_fight_gun_of (LrgEntity3D *entity)
{
	LrgComponent        *shooter = lrg_entity3d_get_component (entity, LRG_TYPE_SHOOTER_COMPONENT);
	LrgComponent        *gun = lrg_entity3d_get_component (entity, LRG_TYPE_FIREARM_COMPONENT);
	g_autoptr(GPtrArray) all = NULL;
	guint                i;

	if (shooter != NULL && lrg_shooter_component_get_gun (LRG_SHOOTER_COMPONENT (shooter)) != NULL)
		return lrg_shooter_component_get_gun (LRG_SHOOTER_COMPONENT (shooter));
	all = lrg_entity3d_get_children (entity);
	for (i = 0; all != NULL && i < all->len && gun == NULL; i++)
		gun = (LrgComponent *) editor_fight_gun_of (g_ptr_array_index (all, i));
	return (LrgFirearmComponent *) gun;
}

const gchar *
editor_fight_say_does (LrgFighterDoes does)
{
	static const gchar *const words[] = { "waits", "watches", "searches", "follows prints", "fights", "keeps down", "reloads", "clears a jam", "flees" };

	return (guint) does < G_N_ELEMENTS (words) ? words[does] : "";
}

/* Goes on after their name */
static const gchar *
say_why (EditorFightLook     *look,
         const EditorFighter *one)
{
	const LrgFighterView *view = &one->view;
	const LrgFighterMind *mind = &one->mind;
	const gdouble         foe = apart (one->now.position, view->sees ? view->foe : mind->last);
	const gchar          *who = one->foe != NULL ? one->foe : "somebody";
	g_autoptr(GString)    s = g_string_new (NULL);

	if (one->id == 0)
		return keep (look, "does nothing: nobody lives in there");
	if (!one->now.alive)
		return keep (look, "is dead");
	/* what a creature learns to fear it runs from, whatever it was told */
	if (one->now.action == LRG_LIFE_ACTION_FLEE)
	{
		g_string_append_printf (s, "runs away in fear of %s: the creature does that, whatever the fighter wants", one->dread != NULL ? one->dread : "something");
		return keep (look, s->str);
	}
	switch (mind->does)
	{
	case LRG_FIGHTER_DOES_WAIT:
		if (one->now.pace > 0.0)
			g_string_append_printf (s, "goes back to their post, %.0f m away", apart (one->now.position, view->post));
		else
			g_string_append (s, "stays at their post: sees and hears nobody whom they fight");
		break;
	case LRG_FIGHTER_DOES_WATCH:
		if (view->sees)
			g_string_append_printf (s, "sees %s, %.0f m away, and takes %.2g s to act", who, foe, one->nature.reaction);
		else
			g_string_append_printf (s, "looks to where %s was, %.0f m away", one->heard != NULL ? "the noise" : who, foe);
		break;
	case LRG_FIGHTER_DOES_SEARCH:
		g_string_append_printf (s, "looks for %s where they were %.0f s ago, %.0f m away, and gives up after %.0f s", who, mind->age, foe, one->nature.patience);
		break;
	case LRG_FIGHTER_DOES_TRACK:
		g_string_append_printf (s, "follows footprints, the next %.1f m away", apart (one->now.position, view->print));
		break;
	case LRG_FIGHTER_DOES_FIGHT:
		g_string_append_printf (s, "sees %s, %.0f m away, ", who, foe);
		if (!one->armed)
			g_string_append (s, "and has no gun to shoot with");
		else if (foe > one->nature.range)
			g_string_append_printf (s, "and does not shoot: it is more than their %.0f m", one->nature.range);
		else
			g_string_append (s, view->covered ? "and shoots from behind cover" : "and shoots");
		break;
	case LRG_FIGHTER_DOES_HIDE:
		g_string_append_printf (s, "%s: bullets went by or hit", view->covered ? "stays down behind cover" : view->has_cover ? "runs for cover" : "lies flat, for there is no cover");
		break;
	case LRG_FIGHTER_DOES_RELOAD:
		g_string_append (s, "changes the magazine: the gun is empty");
		break;
	case LRG_FIGHTER_DOES_CLEAR:
		g_string_append_printf (s, "clears the gun, which has jammed%s%s", one->jam != NULL ? ": " : "", one->jam != NULL ? one->jam : "");
		break;
	case LRG_FIGHTER_DOES_FLEE:
		g_string_append_printf (s, "runs from a %s, %.0f m away", one->danger != NULL ? one->danger : "danger", apart (one->now.position, view->danger_at));
		break;
	default:
		break;
	}
	return keep (look, s->str);
}

static void
say_shield (GString                 *s,
            const EditorFightShield *shield,
            gboolean                 stops)
{
	if (isinf (shield->thick))
	{
		g_string_append_printf (s, "%s, which is ground", shield->name);
		return;
	}
	if (shield->made != NULL)
		g_string_append_printf (s, "%s: %.0f mm of %s, and %.0f mm %s a bullet of a rifle", shield->name, shield->thick, shield->made, shield->needs, stops ? "stop" : "would stop");
	else
		g_string_append_printf (s, "%s: %.0f mm of nobody says what, which counts as brick, and %.0f mm %s a bullet of a rifle", shield->name, shield->thick, shield->needs, stops ? "stop" : "would stop");
}

gchar *
editor_fight_say_cover (const EditorFighter *one)
{
	GString *s = g_string_new (NULL);

	if (!one->searched || one->id == 0 || !one->now.alive)
		return g_string_free (s, FALSE);
	if (one->against == NULL)
		return g_string_free (g_string_append (s, "There is nobody to hide from."), FALSE);
	g_string_append_printf (s, "From %s ", one->against);
	if (one->covered)
		g_string_append (s, "they are covered where they are, by ");
	else if (one->has_cover)
		g_string_append_printf (s, "the nearest cover is %.1f m away, behind ", apart (one->now.position, one->cover));
	else
		g_string_append_printf (s, "there is no cover within %.0f m", NEAR_BY);
	if (one->covered || one->has_cover)
		say_shield (s, &one->shield, TRUE);
	else if (one->weak.name != NULL)
	{
		g_string_append (s, ". Too thin is ");
		say_shield (s, &one->weak, FALSE);
	}
	g_string_append_c (s, '.');
	return g_string_free (s, FALSE);
}

static void
read_ground_and_air (EditorFightLook *look,
                     LrgWorld3D      *world)
{
	const gdouble        now = lrg_world3d_get_fixed_time (world);
	const LrgTrailPrint *print;
	EditorFightPuff      puff;
	guint                i;

	for (i = 0; (print = _lrg_trail_peek (lrg_trail_of (world), i)) != NULL; i++)
	{
		EditorFightPrint one;

		memcpy (one.at, print->at, sizeof one.at);
		one.way = print->way;
		one.clear = lrg_trail_get_clearness (print, now);
		one.who = print->who;
		g_array_append_val (look->prints, one);
	}
	/* asking makes one */
	if (!_lrg_smoke_veil_is_used (world))
		return;
	for (i = 0; _lrg_smoke_veil_peek (lrg_smoke_veil_of (world), i, puff.at, &puff.radius, &puff.depth); i++)
		g_array_append_val (look->puffs, puff);
}

EditorFightLook *
editor_fight_read (LrgWorld3D  *world,
                   const gchar *guid)
{
	EditorFightLook     *look = new_look ();
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_FIGHTER_COMPONENT);
	guint                i;

	look->has_life = lrg_life_component_find (world) != NULL;
	look->seconds = lrg_world3d_get_fixed_time (world);
	for (i = 0; i < all->len; i++)
	{
		LrgFighterComponent *fighter = g_ptr_array_index (all, i);
		LrgEntity3D         *entity = lrg_component_get_entity (LRG_COMPONENT (fighter));
		LrgComponent        *creature = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_CREATURE_COMPONENT) : NULL;
		LrgLife             *life = creature != NULL ? lrg_creature_component_get_life (LRG_CREATURE_COMPONENT (creature)) : NULL;
		LrgFirearmComponent *gun;
		g_autofree gchar    *team = NULL;
		EditorFighter        one;

		if (entity == NULL)
			continue;
		memset (&one, 0, sizeof one);
		g_object_get (fighter, "team", &team, NULL);
		one.guid = keep (look, lrg_entity3d_ensure_guid (entity));
		one.name = keep (look, entity_name (entity) != NULL ? entity_name (entity) : "Somebody");
		one.team = keep (look, team != NULL ? team : "");
		one.nature = *lrg_fighter_component_get_nature (fighter);
		lrg_fighter_component_get_mind (fighter, &one.mind);
		lrg_fighter_component_get_view (fighter, &one.view);
		gun = editor_fight_gun_of (entity);
		one.armed = gun != NULL;
		if (gun != NULL && lrg_firearm_component_get_action (gun) != NULL)
		{
			LrgActionReading now;

			lrg_action_read (lrg_firearm_component_get_action (gun), &now);
			one.rounds = now.left + (now.loaded ? 1u : 0u);
			one.jam = now.jam != LRG_ACTION_JAM_NONE ? sp_nick (LRG_TYPE_ACTION_JAM, (gint) now.jam) : NULL;
		}
		if (life != NULL && lrg_life_read (life, lrg_creature_component_get_id (LRG_CREATURE_COMPONENT (creature)), &one.now))
		{
			/* these texts go with the life */
			one.now.species = one.now.name = one.now.routine = one.now.task = NULL;
			one.id = lrg_creature_component_get_id (LRG_CREATURE_COMPONENT (creature));
			read_senses (look, &one, world, life);
			if (one.now.alive && (guid == NULL || strcmp (guid, one.guid) == 0))
				read_cover (look, &one, fighter, world);
		}
		one.why = say_why (look, &one);
		g_array_append_val (look->fighters, one);
	}
	read_ground_and_air (look, world);
	return look;
}

typedef struct
{
	gboolean armed;
} Strip;

static gboolean
strip_node (LrgNode  *node,
            gpointer  data)
{
	static const gchar *const lives[] = {
		"life3d", "creature3d", "fighter3d", "place3d", "region3d", "door3d", "rigid-body3d", "collider3d", "material-parts3d", "weight3d", "failure-panel3d", "air-surface3d",
		"landscape3d", "terrain3d", "ground3d", "ground-patch3d", "destructible-mesh3d", "destructible-terrain3d", NULL
	};
	static const gchar *const fights[] = {
		"firearm3d", "air-gun3d", "shooter3d", "person3d", "living3d", "wound3d", "wounds3d", "walker3d", "air-flow3d", "smoke3d", "grenade3d", "air-charge3d", "flame3d", "fire3d",
		"joint3d", "failure3d", "destructible3d", NULL
	};
	const gboolean  armed = ((Strip *) data)->armed;
	GPtrArray      *components = lrg_node_get_components (node);
	LrgNodeVisual  *visual = lrg_node_get_visual (node);
	gboolean        solid;
	guint           i;

	for (i = components->len; i-- > 0;)
	{
		LrgComponentDesc *desc = g_ptr_array_index (components, i);
		const gchar      *type = lrg_component_desc_get_type_name (desc);
		gboolean          stays = type != NULL && (g_strv_contains (lives, type) || (armed && g_strv_contains (fights, type)));

		/* one of no species would be warned of again and again; the Life panel tells of it */
		if (stays && strcmp (type, "creature3d") == 0 && *editor_air_word (desc, "species-path", "") == '\0' && *editor_air_word (desc, "species", "") == '\0')
			stays = FALSE;
		if (!stays)
			lrg_node_remove_component_at (node, i);
	}
	if (lrg_node_find_component (node, "air-flow3d") != NULL)
		lrg_component_desc_set_boolean (lrg_node_find_component (node, "air-flow3d"), "smoke", FALSE);
	if (visual == NULL)
		return TRUE;
	/* bodies may take their shape from what is seen, and lamps show who stands below them; all other
	 * models only cost time */
	solid = lrg_node_get_physics (node) != NULL || lrg_node_find_component (node, "collider3d") != NULL || lrg_node_find_component (node, "rigid-body3d") != NULL;
	if (lrg_node_visual_get_kind (visual) != LRG_NODE_VISUAL_LIGHT
	    && (!solid || (lrg_node_visual_get_kind (visual) != LRG_NODE_VISUAL_PRIMITIVE && lrg_node_visual_get_kind (visual) != LRG_NODE_VISUAL_MESH_ASSET)))
		lrg_node_set_visual (node, NULL);
	return TRUE;
}

void
editor_fight_strip (LrgLevel *level,
                    gboolean  armed)
{
	Strip strip = { armed };

	if (lrg_level_get_root (level) != NULL)
		lrg_node_foreach (lrg_level_get_root (level), strip_node, &strip);
}

EditorFightLook *
editor_fight_look (LrgEditor    *editor,
                   const gchar  *project_dir,
                   GError      **error)
{
	g_autofree gchar      *dir = NULL;
	g_autoptr(LrgLevel)    level = editor_air_copy_level (editor, project_dir, &dir, error);
	g_autoptr(LrgWorld3D)  world = NULL;
	EditorFightLook       *look = NULL;
	SubstanceNotes         notes;
	guint                  steps, i;

	if (level == NULL)
		return NULL;
	editor_fight_strip (level, FALSE);
	/* the level may be of a project that is closed by now, whose materials went with it */
	_lrg_substance_library_keep_notes (&notes);
	world = lrg_world3d_new ();
	if (lrg_level_instantiate_3d_with_base_dir (level, world, NULL, dir, error))
	{
		(void) lrg_world3d_ensure_physics (world);
		/* one more: in the first the level gets its bodies, and nobody lives yet */
		for (steps = (guint) (EDITOR_FIGHT_SETTLE * 60.0) + 1u; steps > 0; steps--)
			lrg_world3d_step (world, 1.0f / 60.0f);
		look = editor_fight_read (world, NULL);
	}
	_lrg_substance_library_return_project (&notes);
	/* the copy has no guns, the level may */
	for (i = 0; look != NULL && i < look->fighters->len; i++)
	{
		EditorFighter   *one = &g_array_index (look->fighters, EditorFighter, i);
		EditorFightSpec  spec;

		one->armed = editor_fight_read_node (editor, lrg_editor_find_node (editor, one->guid), &spec) && spec.gun != NULL;
		one->why = say_why (look, one);
	}
	return look;
}

/* ==========================================================================
 * fight.*
 * ========================================================================== */

/* the node that a method means: the one it names, the selected one, or the only one there is */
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
	node = lrg_editor_selection_get_primary (lrg_editor_get_selection (editor));
	if (node != NULL && lrg_node_get_parent (node) != NULL)
		return node;
	all = editor_fight_in_level (editor);
	if (all->len == 1)
		return g_ptr_array_index (all, 0);
	g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
	             all->len == 0 ? "Nobody in this level has a fighter3d: fight.give makes one" : "Who? Name the node: there are %u of them", all->len);
	return NULL;
}

static LrgNode *
named_fighter (LrgEditor   *editor,
               JsonObject  *params,
               GError     **error)
{
	LrgNode *node = named (editor, params, error);
	LrgNode *fighter = editor_fight_of (node);

	if (node != NULL && fighter == NULL)
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "'%s' has no fighter3d: fight.give gives it one", name_of (node));
	return fighter;
}

static void
set_number (JsonObject  *o,
            const gchar *key,
            gdouble      v)
{
	/* JSON has no numbers that are none */
	if (isfinite (v))
		json_object_set_double_member (o, key, round (v * 1000.0) / 1000.0);
}

static void
set_place (JsonObject    *o,
           const gchar   *key,
           const gdouble *at)
{
	JsonArray *a = json_array_new ();
	guint      k;

	for (k = 0; k < 3; k++)
		json_array_add_double_element (a, round (at[k] * 100.0) / 100.0);
	json_object_set_array_member (o, key, a);
}

static void
say_spec (JsonObject            *o,
          const EditorFightSpec *spec)
{
	json_object_set_string_member (o, "team", spec->team);
	if (*spec->foes != '\0')
		json_object_set_string_member (o, "foes", spec->foes);
	if (spec->species != NULL)
		json_object_set_string_member (o, "species", spec->species);
	if (spec->gun != NULL)
	{
		json_object_set_string_member (o, "gun", spec->firearm);
		json_object_set_string_member (o, "gun_node", lrg_node_get_guid (spec->gun));
	}
	set_number (o, "reaction", spec->nature.reaction);
	set_number (o, "courage", spec->nature.courage);
	set_number (o, "patience", spec->nature.patience);
	set_number (o, "range", spec->nature.range);
}

/* fight.list: who fights in the level, and what fight.give can make */
static JsonNode *
m_list (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditor           *editor = lrg_editor_server_get_editor (server);
	const gchar         *project = lrg_editor_server_get_project_dir (server);
	g_autoptr(GPtrArray) all = editor_fight_in_level (editor);
	JsonObject          *o = json_object_new ();
	JsonArray           *a = json_array_new ();
	const gchar         *who = NULL;
	guint                i;

	(void) params;
	(void) user_data;
	(void) error;
	for (i = 0; i < all->len; i++)
	{
		LrgNode         *node = g_ptr_array_index (all, i);
		JsonObject      *r = json_object_new ();
		EditorFightSpec  spec;

		(void) editor_fight_read_node (editor, node, &spec);
		json_object_set_string_member (r, "node", lrg_node_get_guid (node));
		json_object_set_string_member (r, "name", name_of (node));
		say_spec (r, &spec);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "in_level", a);
	a = json_array_new ();
	for (i = 0; i < G_N_ELEMENTS (presets); i++)
		json_array_add_string_element (a, presets[i].name);
	json_object_set_array_member (o, "presets", a);
	json_object_set_boolean_member (o, "tracking", editor_bench_decide (editor, project, NULL, LRG_FIGHT_SYSTEM_TRACKING, &who) == LRG_SUBSTANCE_SWITCH_ON);
	json_object_set_boolean_member (o, "smoke_hides", editor_bench_decide (editor, project, NULL, LRG_FLAME_SYSTEM_SMOKE_HIDES, &who) == LRG_SUBSTANCE_SWITCH_ON);
	return sp_node (o);
}

static JsonObject *
shield_to_json (const EditorFightShield *shield)
{
	JsonObject *o = json_object_new ();

	json_object_set_string_member (o, "name", shield->name);
	if (shield->guid != NULL)
		json_object_set_string_member (o, "node", shield->guid);
	if (isinf (shield->thick))
	{
		json_object_set_boolean_member (o, "ground", TRUE);
		return o;
	}
	if (shield->made != NULL)
		json_object_set_string_member (o, "made_of", shield->made);
	set_number (o, "thickness", 1e-3 * shield->thick);
	set_number (o, "needs", 1e-3 * shield->needs);
	return o;
}

static JsonObject *
cover_to_json (const EditorFighter *one)
{
	JsonObject       *o = json_object_new ();
	g_autofree gchar *text = editor_fight_say_cover (one);

	json_object_set_string_member (o, "text", text);
	if (one->against != NULL)
		json_object_set_string_member (o, "against", one->against);
	json_object_set_boolean_member (o, "covered", one->covered);
	json_object_set_boolean_member (o, "found", one->covered || one->has_cover);
	if (one->covered || one->has_cover)
	{
		set_place (o, "location", one->cover);
		set_number (o, "distance", apart (one->now.position, one->cover));
	}
	if (one->shield.name != NULL)
		json_object_set_object_member (o, "behind", shield_to_json (&one->shield));
	if (one->weak.name != NULL)
		json_object_set_object_member (o, "too_thin", shield_to_json (&one->weak));
	return o;
}

static JsonObject *
place_to_json (const EditorFighter *one,
               const gdouble       *at,
               const gchar         *what,
               const gchar         *guid)
{
	JsonObject *o = json_object_new ();

	if (what != NULL)
		json_object_set_string_member (o, "what", what);
	if (guid != NULL)
		json_object_set_string_member (o, "node", guid);
	set_place (o, "location", at);
	set_number (o, "distance", apart (one->now.position, at));
	return o;
}

JsonNode *
editor_fight_info (LrgEditor    *editor,
                   const gchar  *project_dir,
                   LrgWorld3D   *live,
                   JsonObject   *params,
                   GError      **error)
{
	LrgNode                    *node = named_fighter (editor, params, error);
	g_autoptr(EditorFightLook)  look = NULL;
	const EditorFighter        *one;
	EditorFightSpec             spec;
	JsonObject                 *o;

	if (node == NULL)
		return NULL;
	look = live != NULL ? editor_fight_read (live, lrg_node_get_guid (node)) : editor_fight_look (editor, project_dir, error);
	if (look == NULL)
		return NULL;
	(void) editor_fight_read_node (editor, node, &spec);
	o = json_object_new ();
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "name", name_of (node));
	json_object_set_boolean_member (o, "playing", live != NULL);
	say_spec (o, &spec);
	one = editor_fight_look_find (look, lrg_node_get_guid (node));
	if (one == NULL || one->id == 0)
	{
		json_object_set_boolean_member (o, "lives", FALSE);
		json_object_set_string_member (o, "why", one == NULL ? "is not there: hidden, switched off or gone"
		                                         : !look->has_life ? "does nothing: the level has no life3d" : "does nothing: they have no creature3d of a known species");
		return sp_node (o);
	}
	json_object_set_boolean_member (o, "lives", one->now.alive);
	json_object_set_string_member (o, "does", sp_nick (LRG_TYPE_FIGHTER_DOES, (gint) one->mind.does));
	json_object_set_string_member (o, "why", one->why);
	set_place (o, "location", one->now.position);
	set_number (o, "health", one->now.health);
	set_number (o, "fear", one->mind.fear);
	if (live != NULL && one->armed)
	{
		json_object_set_int_member (o, "rounds", one->rounds);
		if (one->jam != NULL)
			json_object_set_string_member (o, "jam", one->jam);
	}
	if (one->view.sees)
		json_object_set_object_member (o, "sees", place_to_json (one, one->view.foe, one->foe, one->foe_guid));
	if (one->view.hears)
		json_object_set_object_member (o, "hears", place_to_json (one, one->view.heard, one->heard, NULL));
	if (one->view.danger)
		json_object_set_object_member (o, "fears", place_to_json (one, one->view.danger_at, one->danger, NULL));
	if (one->mind.knows && !one->view.sees)
	{
		JsonObject *r = place_to_json (one, one->mind.last, one->foe, one->foe_guid);

		set_number (r, "age", one->mind.age);
		json_object_set_object_member (o, "remembers", r);
	}
	if (one->view.has_print)
		json_object_set_object_member (o, "print", place_to_json (one, one->view.print, NULL, NULL));
	if (one->searched)
		json_object_set_object_member (o, "cover", cover_to_json (one));
	return sp_node (o);
}

/* fight.info {node?}; the application answers for a level that plays */
static JsonNode *
m_info (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	(void) user_data;
	return editor_fight_info (lrg_editor_server_get_editor (server), lrg_editor_server_get_project_dir (server), NULL, params, error);
}

/* fight.give {node?, preset, team?} */
static JsonNode *
m_give (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditor   *editor = lrg_editor_server_get_editor (server);
	LrgNode     *node;
	const gchar *preset, *team;
	JsonObject  *o;

	(void) user_data;
	if (!sp_str (params, "preset", TRUE, &preset, error) || !sp_str (params, "team", FALSE, &team, error))
		return NULL;
	node = named (editor, params, error);
	if (node == NULL || !editor_fight_give (editor, node, preset, team, error))
		return NULL;
	o = json_object_new ();
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "preset", preset);
	return sp_node (o);
}

/* fight.run {seconds?, smoke?, throw?}: a job */
static JsonNode *
m_run (LrgEditorServer  *server,
       JsonObject       *params,
       gpointer          user_data,
       GError          **error)
{
	LrgEditor        *editor = lrg_editor_server_get_editor (server);
	g_autoptr(GError) local = NULL;
	LrgEditorJob     *job;
	gdouble           seconds = EDITOR_FIGHT_SECONDS;
	gfloat            smoke[3] = { 0.0f, 0.0f, 0.0f }, thrown[3] = { 0.0f, 0.0f, 0.0f };
	gboolean          smokes = FALSE, throws = FALSE;

	(void) user_data;
	if (!sp_num (params, "seconds", 0.1, EDITOR_FIGHT_MOST_SECONDS, &seconds, error) || !sp_vec (params, "smoke", 3, smoke, &smokes, error) || !sp_vec (params, "throw", 3, thrown, &throws, error))
		return NULL;
	job = editor_fight_run (editor, lrg_editor_server_get_project_dir (server), smokes ? smoke : NULL, throws ? thrown : NULL, seconds, &local);
	return editor_job_reply (job, local, error);
}

/* fight.problems {node?} */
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
		node = named_fighter (editor, params, error);
		if (node == NULL)
			return NULL;
	}
	findings = editor_fight_check (editor, lrg_editor_server_get_project_dir (server), node);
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
editor_server_register_fight (LrgEditorServer *self)
{
	lrg_editor_server_register_method (self, "fight.list", m_list, NULL, NULL);
	lrg_editor_server_register_method (self, "fight.info", m_info, NULL, NULL);
	lrg_editor_server_register_method (self, "fight.give", m_give, NULL, NULL);
	lrg_editor_server_register_method (self, "fight.run", m_run, NULL, NULL);
	lrg_editor_server_register_method (self, "fight.problems", m_problems, NULL, NULL);
}
