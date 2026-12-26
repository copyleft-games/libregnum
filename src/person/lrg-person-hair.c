/* lrg-person-hair.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include "lrg-person-hair-private.h"
#include "../groom/lrg-groom-private.h"
#include "../groom/lrg-groom-component-private.h"
#include "../substance/lrg-substance-parts.h"

/* shorter hair stands by itself: brows, stubble, a crew cut */
#define SHORTEST (0.04f)

typedef struct
{
	guint              part;
	LrgEntity3D       *entity;
	LrgGroomComponent *fur;
} Tuft;

struct _PersonHair
{
	GArray      *tufts;
	guint        asked;
	gboolean     is_on;
	gboolean     tried;
	gboolean     near_by;
	LrgPerson   *person;       /* only compared */
	LrgMaterial *nothing;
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
	g_clear_object (&hair->nothing);
	g_free (hair);
}

/* The skin with what is worn below the middle of the head: a collar, shoulders.  Of clothes
 * only what looks outwards counts, so that between collar and neck there is no room.  They
 * are taken as the body stands at rest; a head that turns on its neck takes them along. */
static LrgMeshData *
dressed (LrgPerson         *person,
         guint              own,
         const LrgMeshData *skin)
{
	LrgMeshData *all = lrg_mesh_data_copy (skin);
	const guint  n = lrg_person_get_n_parts (person);
	gfloat       lo[3], hi[3], slo[3], shi[3], middle[3];
	guint        i, k;

	if (!lrg_mesh_data_get_bounds (skin, slo, shi))
		return all;
	for (k = 0; k < 3; k++)
		middle[k] = 0.5f * (slo[k] + shi[k]);
	for (i = 0; i < n; i++)
	{
		const LrgMeshData    *part = lrg_person_get_part_mesh (person, i, 0);
		g_autoptr(GArray)     positions = NULL, indices = NULL;
		const gfloat         *p;
		const guint32        *t;
		gsize                 n_t, j;

		guint                 layer = 0;
		const LrgMeshData    *under = NULL;

		if (i == own || part == NULL || part == skin || _lrg_person_get_part_coat (person, i, &layer, &under) != NULL)
			continue;
		/* eyes and teeth are in the head already */
		if (!lrg_mesh_data_get_bounds (part, lo, hi) || hi[1] - lo[1] < 0.15f)
			continue;
		p = lrg_mesh_data_get_positions (part, NULL);
		t = lrg_mesh_data_get_indices (part, &n_t);
		positions = g_array_new (FALSE, FALSE, sizeof (gfloat));
		indices = g_array_new (FALSE, FALSE, sizeof (guint32));
		for (j = 0; j + 2 < n_t; j += 3)
		{
			const GroomV3 a = gv_load (p + (gsize) t[j] * 3), b = gv_load (p + (gsize) t[j + 1] * 3), c = gv_load (p + (gsize) t[j + 2] * 3);
			const GroomV3 at = gv_scale (gv_add (gv_add (a, b), c), 1.0f / 3.0f);
			const GroomV3 way = gv_cross (gv_sub (b, a), gv_sub (c, a));
			const GroomV3 out = gv (at.x - middle[0], at.y - (slo[1] - 0.15f), at.z - middle[2]);

			/* as far as hair hangs, and no farther: the field would get coarse */
			if (at.y > middle[1] || at.y < slo[1] - 0.05f || fabsf (at.x - middle[0]) > 0.2f || fabsf (at.z - middle[2]) > 0.2f || !(gv_dot (way, out) > 0.0f))
				continue;
			for (k = 0; k < 3; k++)
			{
				const guint32 number = positions->len / 3;

				g_array_append_vals (positions, p + (gsize) t[j + k] * 3, 3);
				g_array_append_val (indices, number);
			}
		}
		if (indices->len > 0)
		{
			g_autoptr(LrgMeshData) more = lrg_mesh_data_new ();

			(void) lrg_mesh_data_add_vertices (more, (const gfloat *) (gconstpointer) positions->data, positions->len);
			(void) lrg_mesh_data_add_indices (more, (const guint32 *) (gconstpointer) indices->data, indices->len);
			lrg_mesh_data_append (all, more, NULL);
		}
	}
	return all;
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
		LrgGroomCoat             *coat = _lrg_person_get_part_coat (person, i, &layer, &skin);
		const GroomCoatLayer     *l = coat != NULL ? _lrg_groom_coat_peek_layer (coat, layer) : NULL;
		g_autoptr(LrgGroomMotion) motion = NULL;
		g_autoptr(GError)         error = NULL;
		gfloat                    longest = 0.0f;
		Tuft                      t;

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
		if (skin != NULL)
		{
			g_autoptr(LrgMeshData) all = dressed (person, i, skin);

			lrg_groom_motion_set_skin (motion, all);
		}
		lrg_groom_motion_set_owner (motion, G_OBJECT (entity));
		t.part = i;
		t.entity = lrg_entity3d_new_with_name ("(hair)");
		t.fur = lrg_groom_component_new (coat);
		g_object_set (t.fur, "best-detail", LRG_GROOM_DETAIL_FULL, "card-distance", 1000.0f, "simple-distance", 2000.0f, "motion-distance", 1000.0f,
		              "motion-response", 0.0f, NULL);
		lrg_groom_component_set_motion (t.fur, motion);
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
	if (!hair->tried && hair->near_by)
		make_tufts (hair, entity, person);
	for (i = 0; i < hair->tufts->len; i++)
	{
		Tuft *t = &g_array_index (hair->tufts, Tuft, i);

		lrg_entity3d_set_local_matrix (t->entity, head);
		_lrg_groom_component_bend_skin (t->fur, pose, n_joints, head);
		lrg_groom_motion_set_wind (lrg_groom_component_get_motion (t->fur), wind[0], wind[1], wind[2]);
	}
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

LrgMaterial *
_lrg_person_hair_get_nothing (PersonHair *hair)
{
	if (hair->nothing == NULL)
	{
		hair->nothing = lrg_material_new ();
		lrg_material_set_base_color (hair->nothing, 0.0f, 0.0f, 0.0f, 0.0f);
		lrg_material_set_blend_mode (hair->nothing, LRG_MATERIAL_BLEND_CUTOUT);
		lrg_material_set_alpha_cutoff (hair->nothing, 0.99f);
	}
	return hair->nothing;
}
