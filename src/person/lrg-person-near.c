/* lrg-person-near.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The skin and clothes of all people near some hair, their own and those of others: what
 * hair lies on, and what combs through it.  Somebody whose hair is not near anybody costs
 * a look at where they are.
 */

#include "config.h"

#include <string.h>

#include "../animation/lrg-rig-private.h"
#include "../groom/lrg-groom-near-private.h"
#include "lrg-living-component.h"
#include "lrg-person-component-private.h"
#include "lrg-person-component.h"
#include "lrg-person-near-private.h"
#include "lrg-person-skin-private.h"

#define WORLD_KEY "lrg-person-near"
#define SKIN_KEY  "lrg-person-near-skin"
#define AGAIN     (0.25)      /* s after which a level is looked through for people */
#define TALL      (2.2f)      /* m from their root, between the feet, that anything of somebody may be */
#define GRIP      (0.3f)      /* of hair on skin and cloth (a guess) */

typedef struct
{
	gdouble    looked;
	GPtrArray *people;       /* LrgPersonComponent */
} Crowd;

/* what hair needs of one person */
typedef struct
{
	PersonSkin *skin;
	LrgPerson  *person;      /* only compared, but held: another one could be made at its address */
	LrgFlesh   *flesh;       /* the same */
	guint8     *own;         /* corners of the head: its hair has it as a field */
	gfloat     *palette;
	guint       n_bones;
	gdouble     posed;
} Near;

static void
crowd_free (gpointer data)
{
	Crowd *crowd = data;

	g_clear_pointer (&crowd->people, g_ptr_array_unref);
	g_free (crowd);
}

static void
near_free (gpointer data)
{
	Near *near_by = data;

	g_clear_pointer (&near_by->skin, _lrg_person_skin_free);
	g_clear_object (&near_by->person);
	g_clear_object (&near_by->flesh);
	g_free (near_by->own);
	g_free (near_by->palette);
	g_free (near_by);
}

static void
look_again (LrgWorld3D  *world,
            LrgEntity3D *entity,
            gpointer     data)
{
	(void) world;
	(void) entity;
	((Crowd *) data)->looked = -1.0;
}

static GPtrArray *
people_of (LrgWorld3D *world)
{
	const gdouble now = lrg_world3d_get_fixed_time (world);
	Crowd        *crowd = g_object_get_data (G_OBJECT (world), WORLD_KEY);
	guint         i;

	if (crowd == NULL)
	{
		crowd = g_new0 (Crowd, 1);
		g_object_set_data_full (G_OBJECT (world), WORLD_KEY, crowd, crowd_free);
		g_signal_connect (world, "entity-added", G_CALLBACK (look_again), crowd);
	}
	if (crowd->people != NULL && crowd->looked >= 0.0 && now >= crowd->looked && now < crowd->looked + AGAIN)
		return crowd->people;
	crowd->looked = now;
	g_clear_pointer (&crowd->people, g_ptr_array_unref);
	crowd->people = lrg_world3d_get_components_of_type (world, LRG_TYPE_PERSON_COMPONENT);
	for (i = 0; i < crowd->people->len; i++)
		g_object_ref (g_ptr_array_index (crowd->people, i));
	g_ptr_array_set_free_func (crowd->people, g_object_unref);
	return crowd->people;
}

static LrgFleshComponent *
flesh_of (LrgPersonComponent *person)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (person));

	return entity != NULL ? (LrgFleshComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_FLESH_COMPONENT) : NULL;
}

/* the skin of one of them, where it is drawn now */
static PersonSkin *
skin_of (LrgPersonComponent *person,
         Near               *it,
         LrgRig             *rig,
         gdouble             now,
         gfloat              dt)
{
	LrgPerson         *who = lrg_person_component_get_person (person);
	LrgFleshComponent *component = flesh_of (person);
	LrgFlesh          *flesh = component != NULL ? lrg_flesh_component_get_flesh (component) : NULL;
	const gfloat      *m = lrg_entity3d_peek_world_matrix (lrg_component_get_entity (LRG_COMPONENT (person)));
	const gfloat      *palette;
	g_autofree gfloat *there = NULL;
	guint              n = 0, i, r, c;
	gboolean           is_new = FALSE;

	if (it->person != who || it->flesh != flesh)
	{
		gfloat swell = 1.0f;

		g_clear_pointer (&it->skin, _lrg_person_skin_free);
		g_clear_pointer (&it->palette, g_free);
		g_clear_pointer (&it->own, g_free);
		g_set_object (&it->person, who);
		g_set_object (&it->flesh, flesh);
		if (component != NULL)
			g_object_get (component, "swell", &swell, NULL);
		if (who != NULL)
			it->skin = _lrg_person_skin_new_for_hair (who, rig, flesh, swell);
		is_new = TRUE;
	}
	palette = _lrg_person_component_get_palette (person, &n);
	if (it->skin == NULL || palette == NULL || m == NULL)
		return NULL;
	there = g_new (gfloat, 16 * (gsize) MAX (n, 1u));
	for (i = 0; i < n; i++)
		for (c = 0; c < 4; c++)
			for (r = 0; r < 4; r++)
			{
				const gfloat *b = palette + 16 * i + 4 * c;

				there[16 * i + 4 * c + r] = m[r] * b[0] + m[4 + r] * b[1] + m[8 + r] * b[2] + m[12 + r] * b[3];
			}
	if (is_new || it->palette == NULL || it->n_bones != n || it->posed != now || memcmp (there, it->palette, 16 * (gsize) n * sizeof *there) != 0)
	{
		/* twice, so that one who stands still has no speed left from before */
		_lrg_person_skin_pose (it->skin, there, n, is_new ? 0.0f : dt);
		g_free (it->palette);
		it->palette = g_steal_pointer (&there);
		it->n_bones = n;
		it->posed = now;
	}
	return it->skin;
}

/* The head and all that hangs on it moves with the hair, which knows it better. */
static const guint8 *
own_corners (Near       *it,
             PersonSkin *skin,
             LrgRig     *rig)
{
	const LrgRigBone    *bones;
	g_autofree gboolean *of_head = NULL;
	guint                n, i;

	if (it->own != NULL)
		return it->own;
	bones = _lrg_rig_get_bones (rig, &n);
	of_head = g_new0 (gboolean, MAX (n, 1u));
	for (i = 0; i < n; i++)
		of_head[i] = g_strcmp0 (bones[i].name, "head") == 0 || (bones[i].parent >= 0 && (guint) bones[i].parent < i && of_head[bones[i].parent]);
	it->own = _lrg_person_skin_mark (skin, of_head);
	return it->own;
}

static void
find_people (GroomSpots     *spots,
             LrgGroomMotion *motion,
             LrgWorld3D     *world,
             LrgEntity3D    *entity,
             gfloat          dt)
{
	GPtrArray *people = people_of (world);
	guint      i, k;

	for (i = 0; i < people->len; i++)
	{
		LrgPersonComponent *person = g_ptr_array_index (people, i);
		LrgEntity3D        *of = lrg_component_get_entity (LRG_COMPONENT (person));
		const LrgBonePose  *local;
		LrgBonePose         root;
		gfloat              velocity[3];
		LrgRig             *rig;
		PersonSkin         *skin;
		Near               *it;

		if (of == NULL || lrg_component_get_world3d (LRG_COMPONENT (person)) != world || !lrg_component_get_enabled (LRG_COMPONENT (person)) || !lrg_entity3d_is_active_in_hierarchy (of) ||
		    (rig = _lrg_person_component_peek (person, &local, &root, velocity)) == NULL)
			continue;
		for (k = 0; k < 3 && (&root.position_x)[k] > spots->low[k] - TALL && (&root.position_x)[k] < spots->high[k] + TALL; k++)
			;
		if (k < 3)
			continue;
		it = g_object_get_data (G_OBJECT (person), SKIN_KEY);
		if (it == NULL)
		{
			it = g_new0 (Near, 1);
			g_object_set_data_full (G_OBJECT (person), SKIN_KEY, it, near_free);
		}
		skin = skin_of (person, it, rig, lrg_world3d_get_fixed_time (world), dt);
		if (skin != NULL)
			_lrg_person_skin_look_later (skin, motion, spots, of == entity ? own_corners (it, skin, rig) : NULL, GRIP);
	}
}

static gboolean
owns_body (LrgWorld3D *world,
           guint       body)
{
	GPtrArray   *people = people_of (world);
	LrgEntity3D *of = lrg_world3d_find_body_entity (world, body);
	guint        i, k;

	/* a hat that is just leaving a head is round it still */
	if (of != NULL && g_object_get_data (G_OBJECT (of), LRG_PERSON_LEAVES_KEY) != NULL)
		return TRUE;
	for (i = 0; i < people->len; i++)
	{
		LrgPersonComponent *person = g_ptr_array_index (people, i);
		LrgFleshComponent  *flesh;
		LrgEntity3D        *of_entity = lrg_component_get_entity (LRG_COMPONENT (person));
		LrgRagdoll         *ragdoll;

		if (lrg_component_get_world3d (LRG_COMPONENT (person)) != world)
			continue;
		if (of != NULL && of == of_entity)
			return TRUE;
		flesh = flesh_of (person);
		if (flesh != NULL && _lrg_flesh_component_is_part (flesh, body))
			return TRUE;
		{
			LrgLivingComponent *living = of_entity != NULL ? (LrgLivingComponent *) lrg_entity3d_get_component (of_entity, LRG_TYPE_LIVING_COMPONENT) : NULL;
			LrgLivingBody      *alive = living != NULL ? lrg_living_component_get_body (living) : NULL;

			ragdoll = alive != NULL ? lrg_living_body_get_ragdoll (alive) : lrg_person_component_get_ragdoll (person);
		}
		for (k = 0; ragdoll != NULL && k < lrg_ragdoll_get_part_count (ragdoll); k++)
			if (lrg_ragdoll_get_body (ragdoll, k) == body)
				return TRUE;
	}
	return FALSE;
}

static gboolean
is_person (LrgEntity3D *entity)
{
	return lrg_entity3d_get_component (entity, LRG_TYPE_PERSON_COMPONENT) != NULL;
}

void
_lrg_person_near_tell (void)
{
	static const GroomPeople them = { find_people, owns_body, is_person };

	_lrg_groom_near_set_people (&them);
}
