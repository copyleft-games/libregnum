/* lrg-person-hair.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>

#include "lrg-person-hair-private.h"
#include "lrg-person-private.h"
#include "../core/lrg-math3d.h"
#include "../groom/lrg-groom-motion-private.h"
#include "../groom/lrg-groom-private.h"
#include "../groom/lrg-groom-component-private.h"
#include "../substance/lrg-substance-parts.h"
#include "../world3d/lrg-world3d.h"

/* shorter hair stands by itself: brows, stubble, a crew cut */
#define SHORTEST (0.04f)

typedef struct
{
	guint              part;
	LrgEntity3D       *entity;
	LrgGroomComponent *fur;
	LrgGroomCoat      *pressed;      /* nullable: how it lay under a hat */
} Tuft;

struct _PersonHair
{
	GArray      *tufts;
	guint        asked;
	gboolean     is_on;
	gboolean     tried;
	gboolean     near_by;
	gboolean     bare;         /* nothing is worn over it any more */
	gboolean     changes;      /* and that is new */
	gfloat       flat;         /* 1 .. 0: how much of being pressed is left */
	gfloat       shown_flat;   /* what the guides know of it */
	gfloat       flat_time;    /* s */
	LrgPerson   *person;       /* only compared */
};

static void
drop_tufts (PersonHair *hair)
{
	guint i;

	for (i = 0; i < hair->tufts->len; i++)
	{
		Tuft *t = &g_array_index (hair->tufts, Tuft, i);

		(void) lrg_entity3d_set_parent (t->entity, NULL, FALSE);
		g_object_unref (t->fur);
		g_clear_object (&t->pressed);
		g_object_unref (t->entity);
	}
	g_array_set_size (hair->tufts, 0);
	hair->tried = FALSE;
}

void
_lrg_person_hair_free (PersonHair *hair)
{
	if (hair == NULL)
		return;
	drop_tufts (hair);
	g_array_unref (hair->tufts);
	g_free (hair);
}

static void
make_tufts (PersonHair  *hair,
            LrgEntity3D *entity,
            LrgPerson   *person)
{
	const guint n = lrg_person_get_n_parts (person);
	guint       i, k;

	hair->tried = TRUE;
	for (i = 0; i < n; i++)
	{
		guint                     layer = 0, n_layers;
		const LrgMeshData        *skin = NULL;
		LrgGroomCoat             *coat = _lrg_person_get_part_coat (person, i, &layer, &skin), *pressed = coat, *bare;
		const LrgMeshData        *solid = NULL;
		const GroomCoatLayer     *l = coat != NULL ? _lrg_groom_coat_peek_layer (coat, layer) : NULL;
		g_autoptr(LrgGroomMotion) motion = NULL;
		g_autoptr(GError)         error = NULL;
		gfloat                    longest = 0.0f;
		Tuft                      t;

		bare = _lrg_person_get_part_bare (person, i, &solid);
		if (bare != NULL && hair->bare)
		{
			coat = bare;
			l = _lrg_groom_coat_peek_layer (coat, layer);
		}
		if (l == NULL || l->kind != LRG_GROOM_KIND_HAIR || l->n_strands == 0)
			continue;
		for (k = 0; k < MIN (l->n_strands, 200u); k++)
			longest = MAX (longest, l->strands[k].length);
		if (longest < SHORTEST)
			continue;
		motion = lrg_groom_motion_new (coat, layer, 120, "human-hair", &error);
		if (motion == NULL)
		{
			g_warning ("person3d: %s", error->message);
			continue;
		}
		/* the head turns with its hair; collar, shoulders and hands come and go as they are,
		 * with all else that is near (lrg-person-near.c) */
		if (skin != NULL)
			lrg_groom_motion_set_skin (motion, skin);
		if (bare != NULL && !hair->bare)
			_lrg_groom_motion_set_worn (motion, solid);
		t.pressed = NULL;
		if (bare != NULL && hair->bare && hair->flat > 0.0f)
		{
			t.pressed = g_object_ref (pressed);
			_lrg_groom_motion_set_pressed (motion, pressed, hair->flat);
		}
		lrg_groom_motion_set_owner (motion, G_OBJECT (entity));
		t.part = i;
		t.entity = lrg_entity3d_new_with_name ("(hair)");
		t.fur = lrg_groom_component_new (coat);
		g_object_set (t.fur, "best-detail", LRG_GROOM_DETAIL_FULL, "card-distance", 1000.0f, "simple-distance", 2000.0f, "motion-distance", 1000.0f,
		              "motion-response", 0.0f, NULL);
		lrg_groom_component_set_motion (t.fur, motion);
		_lrg_groom_component_set_whose (t.fur, entity);
		/* a coat of several layers has a tuft for each, and each draws its own */
		n_layers = lrg_groom_coat_get_n_layers (coat);
		for (k = 0; k < n_layers; k++)
			if (k != layer)
				_lrg_groom_component_leave_out (t.fur, k);
		lrg_entity3d_add_component (t.entity, LRG_COMPONENT (t.fur));
		(void) lrg_entity3d_set_parent (t.entity, entity, FALSE);
		g_array_append_val (hair->tufts, t);
	}
}

void
_lrg_person_hair_follow (PersonHair  **where,
                         LrgEntity3D  *entity,
                         LrgPerson    *person,
                         const gfloat *pose,
                         guint         n_joints,
                         const gfloat *head,
                         const gfloat *wind)
{
	PersonHair *hair = *where;
	guint       i;

	if (hair == NULL)
	{
		/* a game that does not ask for it pays for this question */
		if (!lrg_substance_part_is_on (G_OBJECT (entity), "strands"))
			return;
		hair = *where = g_new0 (PersonHair, 1);
		hair->tufts = g_array_new (FALSE, FALSE, sizeof (Tuft));
		hair->near_by = TRUE;
	}
	if (hair->asked != lrg_substance_parts_get_generation ())
	{
		hair->asked = lrg_substance_parts_get_generation ();
		hair->is_on = lrg_substance_part_is_on (G_OBJECT (entity), "strands");
	}
	if (!hair->is_on || hair->person != person)
	{
		drop_tufts (hair);
		hair->person = person;
	}
	if (!hair->is_on || person == NULL || head == NULL)
		return;
	if (hair->changes)
	{
		drop_tufts (hair);
		hair->changes = FALSE;
	}
	if (!hair->tried && hair->near_by)
	{
		make_tufts (hair, entity, person);
		hair->shown_flat = hair->flat;
	}
	/* it gets up again, by steps that nobody sees */
	if (hair->bare && fabsf (hair->shown_flat - hair->flat) > 0.01f)
	{
		hair->shown_flat = hair->flat;
		for (i = 0; i < hair->tufts->len; i++)
		{
			Tuft *t = &g_array_index (hair->tufts, Tuft, i);

			if (t->pressed != NULL)
				_lrg_groom_motion_set_pressed (lrg_groom_component_get_motion (t->fur), t->pressed, hair->flat);
		}
	}
	for (i = 0; i < hair->tufts->len; i++)
	{
		Tuft *t = &g_array_index (hair->tufts, Tuft, i);

		lrg_entity3d_set_local_matrix (t->entity, head);
		_lrg_groom_component_bend_skin (t->fur, pose, n_joints, head);
		lrg_groom_motion_set_wind (lrg_groom_component_get_motion (t->fur), wind[0], wind[1], wind[2]);
	}
}

void
_lrg_person_hair_set_bare (PersonHair **where,
                           gboolean     bare,
                           gfloat       flat)
{
	PersonHair *hair = *where;

	/* hair that does not swing knows nothing of this */
	if (hair == NULL || hair->bare == bare)
		return;
	hair->bare = bare;
	hair->changes = TRUE;
	hair->flat = bare ? 1.0f : 0.0f;
	hair->flat_time = MAX (flat, 0.0f);
}

void
_lrg_person_hair_rise (PersonHair *hair,
                       gfloat      delta)
{
	if (hair == NULL || !hair->bare || !(hair->flat > 0.0f))
		return;
	hair->flat = hair->flat_time > 0.0f ? hair->flat * expf (-delta / hair->flat_time) : 0.0f;
	if (hair->flat < 0.012f)
		hair->flat = 0.0f;
}

gfloat
_lrg_person_hair_get_flat (PersonHair *hair)
{
	return hair != NULL && hair->bare ? hair->flat : 0.0f;
}

void
_lrg_person_hair_show (PersonHair *hair,
                       gboolean    near_by)
{
	guint i;

	if (hair == NULL || hair->near_by == near_by)
		return;
	hair->near_by = near_by;
	for (i = 0; i < hair->tufts->len; i++)
		lrg_component_set_enabled (LRG_COMPONENT (g_array_index (hair->tufts, Tuft, i).fur), near_by);
}

gboolean
_lrg_person_hair_covers (PersonHair *hair,
                         guint       part)
{
	guint i;

	for (i = 0; hair != NULL && hair->near_by && i < hair->tufts->len; i++)
		if (g_array_index (hair->tufts, Tuft, i).part == part)
			return TRUE;
	return FALSE;
}

gfloat *
_lrg_person_hair_get_points (PersonHair *hair,
                             guint      *out_n)
{
	g_autoptr(GArray) points = g_array_new (FALSE, FALSE, 3 * sizeof (gfloat));
	guint             i;

	for (i = 0; hair != NULL && i < hair->tufts->len; i++)
	{
		guint         n, nodes;
		const gfloat *combed = _lrg_groom_motion_get_combed (lrg_groom_component_get_motion (g_array_index (hair->tufts, Tuft, i).fur), &n, &nodes);

		g_array_append_vals (points, combed, n * nodes);
	}
	*out_n = points->len;
	return points->len > 0 ? (gfloat *) (gpointer) g_array_free (g_steal_pointer (&points), FALSE) : NULL;
}

LrgMaterial *
_lrg_person_hair_get_nothing (void)
{
	/* each thread has its own: an editor's jobs have worlds of their own */
	static GPrivate  kept = G_PRIVATE_INIT (g_object_unref);
	LrgMaterial     *nothing = g_private_get (&kept);

	if (nothing == NULL)
	{
		nothing = lrg_material_new ();
		lrg_material_set_base_color (nothing, 0.0f, 0.0f, 0.0f, 0.0f);
		lrg_material_set_blend_mode (nothing, LRG_MATERIAL_BLEND_CUTOUT);
		lrg_material_set_alpha_cutoff (nothing, 0.99f);
		g_private_set (&kept, nothing);
	}
	return nothing;
}
