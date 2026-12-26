/* lrg-made-of-fire.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How an LrgFireSystem, which knows destructibles and names of materials, comes to know
 * what the things of a level are made of.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-ageing-component.h"
#include "lrg-condition-component.h"
#include "lrg-made-of-private.h"
#include "lrg-substance-parts.h"
#include "lrg-weight-component.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-deformable-component.h"
#include "../world3d/components/lrg-destructible-component.h"
#include "../world3d/components/lrg-destructible-mesh-component.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-world3d.h"

#define PREFIX "made-of:"

gchar *
_lrg_made_of_to_name (LrgMadeOf *self,
                      GObject   *thing)
{
	const gdouble speed = CLAMP (lrg_substance_part_get_factor (thing, "heat"), 0.0, 1e6);
	const gdouble creep = CLAMP (lrg_substance_part_get_setting (thing, "heat", "spreads"), 0.0, 1e6);
	gchar         paces[2][G_ASCII_DTOSTR_BUF_SIZE];
	const gfloat *size = _lrg_made_of_get_size (self);
	gchar         numbers[4][G_ASCII_DTOSTR_BUF_SIZE];
	gdouble       temperature;
	gdouble       wetness;
	gdouble       lost;

	/* in steps, or a thing that dries has a hundred names */
	lrg_made_of_get_state (self, &temperature, &wetness, &lost);
	g_ascii_formatd (numbers[0], sizeof numbers[0], "%.4g", size[0] > 0.0f ? MIN (MIN (size[0], size[1]), size[2]) : _lrg_made_of_get_through (self));
	g_ascii_formatd (numbers[1], sizeof numbers[1], "%.0f", 50.0 * floor (MIN (temperature, 1e4) / 50.0 + 0.5));
	g_ascii_formatd (numbers[2], sizeof numbers[2], "%.2f", MIN (wetness, 100.0));
	g_ascii_formatd (numbers[3], sizeof numbers[3], "%.4f", MIN (lost, 1e3));
	if (speed == 1.0 && creep == 1.0)
		return g_strdup_printf (PREFIX "%s|%s|%s|%s|%s", lrg_made_of_get_text (self), numbers[0], numbers[1], numbers[2], numbers[3]);
	g_ascii_formatd (paces[0], sizeof paces[0], "%.6g", speed);
	g_ascii_formatd (paces[1], sizeof paces[1], "%.6g", creep);
	return g_strdup_printf (PREFIX "%s|%s|%s|%s|%s|%s|%s", lrg_made_of_get_text (self), numbers[0], numbers[1], numbers[2], numbers[3], paces[0], paces[1]);
}

/* How many times as fast @text says; a saved game may say anything. */
static gdouble
read_pace (const gchar *text)
{
	const gdouble pace = g_ascii_strtod (text, NULL);

	return isfinite (pace) ? CLAMP (pace, 0.0, 1e6) : 1.0;
}

LrgMadeOf *
_lrg_made_of_new_from_name (const gchar *name,
                            gdouble     *out_speed,
                            gdouble     *out_creep)
{
	g_auto(GStrv)  words = NULL;
	LrgMadeOf     *self;
	guint          n;

	if (name == NULL || !g_str_has_prefix (name, PREFIX))
		return NULL;
	words = g_strsplit (name + strlen (PREFIX), "|", -1);
	n = g_strv_length (words);
	if (n != 5 && n != 7)
		return NULL;
	*out_speed = n == 7 ? read_pace (words[5]) : 1.0;
	*out_creep = n == 7 ? read_pace (words[6]) : 1.0;
	self = lrg_made_of_new (words[0], g_ascii_strtod (words[1], NULL), NULL);
	if (self != NULL)
		lrg_made_of_set_state (self, g_ascii_strtod (words[2], NULL), g_ascii_strtod (words[3], NULL), g_ascii_strtod (words[4], NULL));
	return self;
}

/* ==========================================================================
 * Destructibles
 * ========================================================================== */

typedef struct
{
	GWeakRef entity;
	gboolean block;              /* @name was said and stays */
	gchar   *name;
	gdouble  share;              /* of its volume that is solid */
	gdouble  time;               /* of the level, when @name was looked up */
	guint    generation;         /* and what was said of the parts by then */
	gboolean asked;
} Note;

static GQuark
note_quark (void)
{
	return g_quark_from_static_string ("lrg-made-of-entity");
}

static void
note_free (gpointer data)
{
	Note *note = data;

	g_weak_ref_clear (&note->entity);
	g_free (note->name);
	g_free (note);
}

void
_lrg_made_of_note_entity (GObject     *material,
                          LrgEntity3D *entity)
{
	Note *note = g_new0 (Note, 1);

	g_weak_ref_init (&note->entity, entity);
	g_object_set_qdata_full (material, note_quark (), note, note_free);
}

const gchar *
_lrg_made_of_burns_as (GObject *material,
                       gdouble *out_share)
{
	Note                   *note = lrg_substance_parts_get_generation () != 0 ? g_object_get_qdata (material, note_quark ()) : NULL;
	g_autoptr(LrgEntity3D)  entity = note != NULL ? g_weak_ref_get (&note->entity) : NULL;
	LrgWorld3D             *world = entity != NULL ? lrg_entity3d_get_world (entity) : NULL;
	gdouble                 now;

	if (note == NULL)
		return NULL;
	*out_share = note->share;
	if (note->block)
		return note->name;
	now = world != NULL ? lrg_world3d_get_fixed_time (world) : 0.0;
	if (!note->asked || note->time != now || note->generation != lrg_substance_parts_get_generation ())
	{
		g_autoptr(LrgMadeOf) made = lrg_made_of_find_for (entity, "heat");

		g_free (note->name);
		note->name = made != NULL ? _lrg_made_of_to_name (made, G_OBJECT (entity)) : NULL;
		note->share = made != NULL ? _lrg_made_of_get_solid_share (made) : 1.0;
		note->time = now;
		note->generation = lrg_substance_parts_get_generation ();
		note->asked = TRUE;
	}
	*out_share = note->share;
	return note->name;
}

/* ==========================================================================
 * Blocks
 * ========================================================================== */

LrgMadeOf *
_lrg_made_of_find_block (LrgVoxelWorld *blocks,
                         guint16        id,
                         const gchar   *part)
{
	LrgVoxelBlockRegistry  *registry;
	Note                   *note;
	g_autoptr(LrgEntity3D)  entity = NULL;
	const gchar            *words;

	if (lrg_substance_parts_get_generation () == 0 || id == 0)
		return NULL;
	registry = lrg_voxel_world_get_registry (blocks);
	words = registry != NULL ? lrg_voxel_block_registry_get_made_of (registry, id) : NULL;
	if (words == NULL)
		return NULL;
	note = g_object_get_qdata (G_OBJECT (blocks), note_quark ());
	entity = note != NULL ? g_weak_ref_get (&note->entity) : NULL;
	return lrg_substance_part_is_on (G_OBJECT (entity), part) ? lrg_made_of_new (words, lrg_voxel_world_get_voxel_size (blocks), NULL) : NULL;
}

LrgDestructionMaterial *
_lrg_made_of_make_block (LrgVoxelWorld          *blocks,
                         guint16                 id,
                         LrgDestructionMaterial *otherwise)
{
	g_autoptr(LrgMadeOf)    breaks = _lrg_made_of_find_block (blocks, id, "breaking");
	g_autoptr(LrgMadeOf)    burns = _lrg_made_of_find_block (blocks, id, "heat");
	LrgDestructionMaterial *out;

	if (breaks == NULL && burns == NULL)
		return NULL;
	out = breaks != NULL ? lrg_made_of_make_destruction_material (breaks) : lrg_destruction_material_copy (otherwise);
	if (burns != NULL)
	{
		Note                  *note = g_new0 (Note, 1);
		Note                  *shown = g_object_get_qdata (G_OBJECT (blocks), note_quark ());
		g_autoptr(LrgEntity3D) entity = shown != NULL ? g_weak_ref_get (&shown->entity) : NULL;

		g_weak_ref_init (&note->entity, NULL);
		note->block = TRUE;
		note->name = _lrg_made_of_to_name (burns, G_OBJECT (entity));
		note->share = _lrg_made_of_get_solid_share (burns);
		g_object_set_qdata_full (G_OBJECT (out), note_quark (), note, note_free);
	}
	return out;
}

/* ==========================================================================
 * All others
 * ========================================================================== */

typedef struct
{
	LrgWorld3D *world;           /* it owns whom this hangs on, and says when it goes */
	GArray     *things;          /* MadeOfThing */
	GHashTable *burnt;           /* guid: gdouble, m that fires took from it in the mean */
	gdouble     time;
	guint       generation;
	gboolean    asked;
} Level;

static void
clear_thing (gpointer data)
{
	g_free (((MadeOfThing *) data)->name);
	g_free (((MadeOfThing *) data)->owner);
}

static void
level_free (gpointer data)
{
	Level *level = data;

	g_clear_weak_pointer (&level->world);
	g_array_unref (level->things);
	g_clear_pointer (&level->burnt, g_hash_table_unref);
	g_free (level);
}

void
_lrg_made_of_note_world (GObject    *destruction,
                         LrgWorld3D *world)
{
	Level *level = g_new0 (Level, 1);

	g_set_weak_pointer (&level->world, world);
	level->things = g_array_new (FALSE, TRUE, sizeof (MadeOfThing));
	g_array_set_clear_func (level->things, clear_thing);
	g_object_set_data_full (destruction, "lrg-made-of-level", level, level_free);
}

LrgWorld3D *
_lrg_made_of_get_world (GObject *destruction)
{
	Level *level = g_object_get_data (destruction, "lrg-made-of-level");

	return level != NULL ? level->world : NULL;
}

/* where it is, as a box in the world */
static gboolean
find_box (LrgEntity3D *entity,
          LrgMadeOf   *made,
          MadeOfThing *out)
{
	LrgComponent    *shown = lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	const gfloat    *m = lrg_entity3d_peek_world_matrix (entity);
	const gfloat    *size = _lrg_made_of_get_size (made);
	LrgBoundingBox3D box;
	gdouble          volume = 1.0;
	guint            i;
	guint            k;

	if (shown == NULL)
		shown = lrg_entity3d_get_component (entity, LRG_TYPE_COLLIDER_COMPONENT3D);
	if (shown == NULL || !lrg_component_get_bounds (shown, &box))
		return FALSE;
	for (k = 0; k < 3; k++)
	{
		out->low[k] = G_MAXDOUBLE;
		out->high[k] = -G_MAXDOUBLE;
	}
	for (i = 0; i < 8; i++)
		for (k = 0; k < 3; k++)
		{
			const gdouble at = (gdouble) m[k] * ((i & 1u) ? box.max.x : box.min.x) + (gdouble) m[4u + k] * ((i & 2u) ? box.max.y : box.min.y) +
			                   (gdouble) m[8u + k] * ((i & 4u) ? box.max.z : box.min.z) + m[12u + k];

			out->low[k] = MIN (out->low[k], at);
			out->high[k] = MAX (out->high[k], at);
		}
	for (k = 0; k < 3; k++)
		volume *= out->high[k] - out->low[k];
	if (!(volume > 0.0) || !isfinite (volume))
		return FALSE;
	out->fills = size[0] > 0.0f ? CLAMP ((gdouble) size[0] * size[1] * size[2] / volume, 0.0, 1.0) : 1.0;
	return TRUE;
}

static void
find_things (Level *level)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (level->world, LRG_TYPE_WEIGHT_COMPONENT);
	guint                i;

	g_array_set_size (level->things, 0);
	for (i = 0; i < all->len; i++)
	{
		LrgComponent        *weight = g_ptr_array_index (all, i);
		LrgEntity3D         *entity = lrg_component_get_entity (weight);
		g_autoptr(LrgMadeOf) made = NULL;
		MadeOfThing          thing;

		if (entity == NULL || !lrg_component_get_enabled (weight) || !lrg_entity3d_is_active_in_hierarchy (entity) ||
		    lrg_entity3d_get_component (entity, LRG_TYPE_DESTRUCTIBLE_MESH_COMPONENT) != NULL ||
		    lrg_entity3d_get_component (entity, LRG_TYPE_DEFORMABLE_COMPONENT) != NULL)
			continue;
		made = lrg_made_of_find_for (entity, "heat");
		memset (&thing, 0, sizeof thing);
		if (made == NULL || !find_box (entity, made, &thing))
			continue;
		if (level->burnt != NULL && lrg_entity3d_get_guid (entity) != NULL)
		{
			const gdouble *gone = g_hash_table_lookup (level->burnt, lrg_entity3d_get_guid (entity));

			/* a fire remembers by itself which spots it has burnt: what it took is not
			 * gone from the others too */
			if (gone != NULL)
			{
				gdouble lost;

				lrg_made_of_get_state (made, NULL, NULL, &lost);
				lrg_made_of_set_state (made, NAN, NAN, MAX (lost - *gone, 0.0));
			}
		}
		thing.fills *= _lrg_made_of_get_solid_share (made);
		thing.name = _lrg_made_of_to_name (made, G_OBJECT (entity));
		thing.owner = g_strdup (lrg_entity3d_get_guid (entity));
		g_array_append_val (level->things, thing);
	}
}

void
_lrg_made_of_burn (GObject       *destruction,
                   const gchar   *owner,
                   const gdouble *position,
                   gdouble        radius,
                   gdouble        volume)
{
	Level               *level = lrg_substance_parts_get_generation () != 0 ? g_object_get_data (destruction, "lrg-made-of-level") : NULL;
	LrgEntity3D         *entity;
	LrgComponent        *weight;
	LrgComponent        *condition;
	g_autoptr(LrgMadeOf) made = NULL;
	const gfloat        *size;
	const gfloat         at[3] = { (gfloat) position[0], (gfloat) position[1], (gfloat) position[2] };
	gdouble             *gone;
	gdouble              area;
	gdouble              deep;

	if (level == NULL || level->world == NULL || !(volume > 0.0) || !isfinite (volume))
		return;
	/* destructibles fall apart by the damage a fire does to them */
	entity = lrg_world3d_find_by_guid (level->world, owner);
	made = entity != NULL ? lrg_made_of_find_for (entity, "heat") : NULL;
	if (made == NULL)
		return;
	/* An ageing3d that the fire heats chars by its own reckoning, through its thickness,
	 * and says so itself: this is for things that have none. */
	{
		LrgComponent *ageing = lrg_entity3d_get_component (entity, LRG_TYPE_AGEING_COMPONENT);

		if (ageing != NULL && lrg_component_get_enabled (ageing) && lrg_ageing_component_get_heating (LRG_AGEING_COMPONENT (ageing)) != NULL &&
		    lrg_substance_part_get_setting (G_OBJECT (entity), "heat", "fires") > 0.0)
			return;
	}
	size = _lrg_made_of_get_size (made);
	area = 2.0 * ((gdouble) size[0] * size[1] + (gdouble) size[1] * size[2] + (gdouble) size[0] * size[2]);
	if (!(area > 0.0))
		return;
	deep = volume / area;
	if (level->burnt == NULL)
		level->burnt = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
	gone = g_hash_table_lookup (level->burnt, owner);
	if (gone == NULL)
	{
		gone = g_new0 (gdouble, 1);
		g_hash_table_insert (level->burnt, g_strdup (owner), gone);
	}
	*gone += deep;
	condition = lrg_entity3d_get_component (entity, LRG_TYPE_CONDITION_COMPONENT);
	if (condition != NULL && lrg_condition_component_happen (LRG_CONDITION_COMPONENT (condition), LRG_CONDITION_CHAR, at, radius, volume) > 0.0)
		return;
	/* nothing remembers where: it is thinner all over */
	weight = lrg_entity3d_get_component (entity, LRG_TYPE_WEIGHT_COMPONENT);
	if (weight != NULL)
	{
		gdouble charred;

		g_object_get (weight, "charred", &charred, NULL);
		g_object_set (weight, "charred", MIN (charred + deep, 100.0), NULL);
	}
}

const GArray *
_lrg_made_of_get_things (GObject *destruction)
{
	Level  *level = lrg_substance_parts_get_generation () != 0 ? g_object_get_data (destruction, "lrg-made-of-level") : NULL;
	gdouble now;

	if (level == NULL || level->world == NULL)
		return NULL;
	now = lrg_world3d_get_fixed_time (level->world);
	if (!level->asked || level->time != now || level->generation != lrg_substance_parts_get_generation ())
	{
		find_things (level);
		level->time = now;
		level->generation = lrg_substance_parts_get_generation ();
		level->asked = TRUE;
	}
	return level->things->len > 0 ? level->things : NULL;
}
