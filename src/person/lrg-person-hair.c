/* lrg-person-hair.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include "lrg-person-hair-private.h"
#include "lrg-person-skin-private.h"
#include "../core/lrg-math3d.h"
#include "../groom/lrg-groom-motion-private.h"
#include "../groom/lrg-groom-private.h"
#include "../groom/lrg-groom-component-private.h"
#include "../physics/lrg-collide.h"
#include "../soft/lrg-soft-body.h"
#include "../soft/lrg-soft-level.h"
#include "../substance/lrg-substance-parts.h"
#include "../world3d/lrg-world3d.h"

/* shorter hair stands by itself: brows, stubble, a crew cut */
#define SHORTEST (0.04f)

/* balls below collar, shoulders and back that hair lies on where these are now */
#define BALL        (0.09f)      /* m, where there is that much below the skin */
#define BALLS_APART (0.055f)
#define BALLS_MOST  (96u)
#define BALL_LEAST  (0.008f)
#define REACHES     (0.07f)      /* m from hair at which a ball is there for it */
#define JUMP        (0.25f)      /* m in a frame: nobody moved there, they were put there */

/* a corner of a soft thing that hair may come to */
typedef struct
{
	gfloat at[3];
	gfloat normal[3];
} Spot;

typedef struct
{
	guint            place;      /* of the skin */
	guint            number;     /* of the collider */
	gfloat           radius;
	gfloat           at[3];
	LrgPhysicsShape *shape;
} Below;

typedef struct
{
	guint              part;
	LrgEntity3D       *entity;
	LrgGroomComponent *fur;
	GArray            *below;    /* Below; NULL: it lies on what stands still at the head */
} Tuft;

struct _PersonHair
{
	GArray      *tufts;
	guint        asked;
	gboolean     is_on;
	gboolean     tried;
	gboolean     near_by;
	GArray      *spots;        /* Spot: of soft things near by; nullable */
	GArray      *bodies;       /* guint: those near by that are not theirs; nullable */
	LrgDynamicsWorld *physics; /* not owned, of this frame */
	LrgPhysicsShape  *probe;
	gboolean     again;        /* what they lay on is gone */
	PersonSkin  *skin;         /* not owned */
	LrgPerson   *person;       /* only compared */
	LrgMaterial *nothing;
};

static void
below_clear (gpointer data)
{
	Below *it = data;

	g_object_unref (it->shape);
}

static void
drop_tufts (PersonHair *hair)
{
	guint i;

	for (i = 0; i < hair->tufts->len; i++)
	{
		Tuft *t = &g_array_index (hair->tufts, Tuft, i);

		(void) lrg_entity3d_set_parent (t->entity, NULL, FALSE);
		g_clear_pointer (&t->below, g_array_unref);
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
	g_clear_pointer (&hair->spots, g_array_unref);
	g_clear_pointer (&hair->bodies, g_array_unref);
	g_clear_object (&hair->probe);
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
		t.below = NULL;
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
	if (!hair->is_on || hair->person != person || hair->again)
	{
		drop_tufts (hair);
		hair->again = FALSE;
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

/* ==========================================================================
 * On skin that moves
 * ========================================================================== */

gboolean
_lrg_person_hair_wants_skin (PersonHair *hair)
{
	return hair != NULL && hair->is_on && hair->near_by && hair->tufts->len > 0;
}

void
_lrg_person_hair_leave_skin (PersonHair *hair)
{
	guint i;

	if (hair == NULL)
		return;
	hair->skin = NULL;
	for (i = 0; i < hair->tufts->len; i++)
	{
		Tuft *t = &g_array_index (hair->tufts, Tuft, i);

		if (t->below == NULL)
			continue;
		_lrg_groom_motion_set_ground (lrg_groom_component_get_motion (t->fur), NULL, NULL, NULL);
		hair->again = TRUE;
	}
}

/* what @point is near of what is not theirs: a plane n . x = d on it, and how far over it
 * the point is; FALSE: nothing within @reach */
static gboolean
find_outside (PersonHair   *hair,
              const gfloat *point,
              gfloat        reach,
              gfloat       *out_plane,
              gfloat       *out_over)
{
	gfloat best = 0.09f * 0.09f;
	guint  i, k, q;
	gint   nearest = -1;

	*out_over = G_MAXFLOAT;
	for (i = 0; hair->spots != NULL && i < hair->spots->len; i++)
	{
		const Spot  *spot = &g_array_index (hair->spots, Spot, i);
		const gfloat x = point[0] - spot->at[0], y = point[1] - spot->at[1], z = point[2] - spot->at[2];

		if (x * x + y * y + z * z < best)
		{
			best = x * x + y * y + z * z;
			nearest = (gint) i;
		}
	}
	if (nearest >= 0)
	{
		const Spot  *spot = &g_array_index (hair->spots, Spot, nearest);
		const gfloat d = spot->normal[0] * spot->at[0] + spot->normal[1] * spot->at[1] + spot->normal[2] * spot->at[2];
		const gfloat over = spot->normal[0] * point[0] + spot->normal[1] * point[1] + spot->normal[2] * point[2] - d;

		if (over < reach)
		{
			memcpy (out_plane, spot->normal, sizeof spot->normal);
			out_plane[3] = d;
			*out_over = over;
		}
	}
	for (i = 0; hair->bodies != NULL && hair->physics != NULL && i < hair->bodies->len; i++)
	{
		const guint            body = g_array_index (hair->bodies, guint, i);
		LrgPhysicsShape       *shape = lrg_dynamics_world_get_shape (hair->physics, body);
		g_autoptr(GArray)      touches = NULL;
		gfloat                 there[16], at[16], low[3], high[3];

		if (shape == NULL || !lrg_dynamics_world_get_transform (hair->physics, body, there, NULL) || !lrg_dynamics_world_get_body_aabb (hair->physics, body, low, high, NULL))
			continue;
		for (k = 0; k < 3 && point[k] > low[k] - reach && point[k] < high[k] + reach; k++)
			;
		if (k < 3)
			continue;
		touches = g_array_new (FALSE, FALSE, sizeof (LrgContactManifold));
		lrg_math3d_identity (at);
		memcpy (at + 12, point, 3 * sizeof *at);
		if (lrg_collide_shapes_all (shape, there, hair->probe, at, reach, touches) == 0)
			continue;
		for (k = 0; k < touches->len; k++)
		{
			const LrgContactManifold *touch = &g_array_index (touches, LrgContactManifold, k);

			for (q = 0; q < touch->n_points; q++)
			{
				/* the probe has a millimetre */
				const gfloat over = 0.001f - touch->depths[q];

				if (over >= *out_over)
					continue;
				*out_over = over;
				memcpy (out_plane, touch->normal, 3 * sizeof *out_plane);
				out_plane[3] = out_plane[0] * point[0] + out_plane[1] * point[1] + out_plane[2] * point[2] - over;
			}
		}
	}
	return *out_over < reach;
}

static gboolean
find_ground (const gfloat *point,
             gfloat        above,
             gfloat       *out_push,
             gpointer      data)
{
	PersonHair *hair = data;
	gfloat      plane[4], velocity[3], deep = 0.0f, over;
	gboolean    any = FALSE;
	guint       k;

	if (hair->skin != NULL && _lrg_person_skin_find (hair->skin, point, plane, velocity))
	{
		deep = plane[3] + above - (plane[0] * point[0] + plane[1] * point[1] + plane[2] * point[2]);
		any = deep > 0.0f;
		for (k = 0; k < 3 && any; k++)
			out_push[k] = deep * plane[k];
	}
	/* between the head and a pillow it is the head that counts */
	if (!any && find_outside (hair, point, above, plane, &over))
	{
		any = TRUE;
		for (k = 0; k < 3; k++)
			out_push[k] = (above - over) * plane[k];
	}
	return any;
}

/* what is near the hair that is not theirs */
static void
look_round (PersonHair     *hair,
            LrgEntity3D    *entity,
            LrgSoftThing   *rods,
            PersonOwnFunc   is_own,
            gpointer        own_data)
{
	LrgWorld3D   *world = lrg_entity3d_get_world (entity);
	LrgSoftWorld *soft;
	gfloat        low[3], high[3];
	guint         i, k, v;

	if (hair->spots == NULL)
	{
		hair->spots = g_array_new (FALSE, FALSE, sizeof (Spot));
		hair->bodies = g_array_new (FALSE, FALSE, sizeof (guint));
		hair->probe = lrg_physics_shape_new_sphere (0.001f);
	}
	g_array_set_size (hair->spots, 0);
	g_array_set_size (hair->bodies, 0);
	hair->physics = world != NULL ? lrg_world3d_get_physics (world) : NULL;
	if (world == NULL || !lrg_soft_thing_get_bounds (rods, low, high))
		return;
	for (k = 0; k < 3; k++)
	{
		low[k] -= 0.1f;
		high[k] += 0.1f;
	}
	soft = lrg_substance_part_is_on (G_OBJECT (entity), "soft") ? lrg_soft_world_get_for_level (world) : NULL;
	for (i = 0; soft != NULL && i < lrg_soft_world_get_n_things (soft); i++)
	{
		LrgSoftThing *thing = lrg_soft_world_get_thing (soft, i);
		const gfloat *p, *n;
		gfloat        l[3], h[3];
		guint         many;

		if (!LRG_IS_SOFT_BODY (thing) || !lrg_soft_thing_get_bounds (thing, l, h) ||
		    l[0] > high[0] || h[0] < low[0] || l[1] > high[1] || h[1] < low[1] || l[2] > high[2] || h[2] < low[2])
			continue;
		p = lrg_soft_thing_get_points (thing, &many);
		n = lrg_soft_body_get_normals (LRG_SOFT_BODY (thing), NULL);
		for (v = 0; p != NULL && n != NULL && v + 2 < many; v += 3)
		{
			Spot spot;

			if (p[v] < low[0] || p[v] > high[0] || p[v + 1] < low[1] || p[v + 1] > high[1] || p[v + 2] < low[2] || p[v + 2] > high[2])
				continue;
			memcpy (spot.at, p + v, sizeof spot.at);
			memcpy (spot.normal, n + v, sizeof spot.normal);
			g_array_append_val (hair->spots, spot);
		}
	}
	if (hair->physics != NULL)
	{
		g_autoptr(GArray) found = lrg_dynamics_world_overlap_aabb (hair->physics, low, high, G_MAXUINT32);

		for (i = 0; found != NULL && i < found->len; i++)
		{
			const guint body = g_array_index (found, guint, i);

			if (!lrg_dynamics_world_get_sensor (hair->physics, body) && !is_own (body, own_data))
				g_array_append_val (hair->bodies, body);
		}
	}
}

/* The head keeps its own field and balls; collar, shoulders and back get balls that go
 * with the skin.  They begin where they are at rest, on which the hair settles. */
static void
lay_on (Tuft       *t,
        PersonSkin *skin,
        LrgPerson  *person)
{
	LrgGroomMotion     *motion = lrg_groom_component_get_motion (t->fur);
	const gfloat       *m = lrg_entity3d_peek_world_matrix (t->entity);
	const LrgMeshData  *head = NULL;
	const gfloat       *combed;
	g_autoptr(GArray)   places = NULL;
	gfloat              low[3], high[3], lowest;
	guint               layer, n, nodes, i, j, k;

	t->below = g_array_new (FALSE, FALSE, sizeof (Below));
	g_array_set_clear_func (t->below, below_clear);
	if (_lrg_person_get_part_coat (person, t->part, &layer, &head) == NULL || head == NULL || !lrg_mesh_data_get_bounds (head, low, high))
		return;
	lrg_groom_motion_set_skin (motion, head);
	combed = _lrg_groom_motion_get_combed (motion, &n, &nodes);
	lowest = low[1];
	for (i = 0; i < n * nodes; i++)
		lowest = MIN (lowest, combed[3 * i + 1]);
	for (k = 0; k < 3; k++)
	{
		const gfloat middle = 0.5f * (low[k] + high[k]);

		low[k] = k == 1 ? lowest - 0.08f : middle - 0.24f;
		high[k] = k == 1 ? middle : middle + 0.24f;
	}
	places = _lrg_person_skin_spread (skin, low, high, BALLS_APART);
	for (i = 0; i < places->len && t->below->len < BALLS_MOST; i++)
	{
		Below  it = { 0 };
		gfloat at[3], normal[3], world[3], room = BALL;

		it.place = g_array_index (places, guint, i);
		_lrg_person_skin_get (skin, it.place, TRUE, at, normal);
		/* no root is in one: smaller where hair begins below a collar */
		for (j = 0; j < 6; j++)
		{
			gfloat nearest = G_MAXFLOAT;

			for (k = 0; k < 3; k++)
				world[k] = at[k] - (room + 0.002f) * normal[k];
			for (k = 0; k < n; k++)
			{
				const gfloat *root = combed + 3 * (gsize) k * nodes;

				nearest = MIN (nearest, (root[0] - world[0]) * (root[0] - world[0]) + (root[1] - world[1]) * (root[1] - world[1]) + (root[2] - world[2]) * (root[2] - world[2]));
			}
			/* and none looks out on another side: a shoulder is thinner than a back */
			if (sqrtf (nearest) > room + 0.001f && _lrg_person_skin_get_room (skin, world) > room - 0.004f)
				break;
			room *= 0.65f;
		}
		if (j == 6 || room < BALL_LEAST)
			continue;
		it.radius = room;
		it.shape = lrg_physics_shape_new_sphere (room);
		for (k = 0; k < 3; k++)
			at[k] -= (room + 0.002f) * normal[k];
		lrg_math3d_transform_point (m, at, it.at);
		it.number = _lrg_groom_motion_put_ball (motion, 0, it.shape, it.at, TRUE);
		g_array_append_val (t->below, it);
	}
}

/* whether any hair is near enough to touch a ball in the next steps */
static gboolean
is_reached (const gfloat *points,
            guint         n_floats,
            const gfloat *at,
            gfloat        reach)
{
	guint i;

	for (i = 0; i + 2 < n_floats; i += 3)
	{
		const gfloat x = points[i] - at[0], y = points[i + 1] - at[1], z = points[i + 2] - at[2];

		if (x * x + y * y + z * z < reach * reach)
			return TRUE;
	}
	return FALSE;
}

/* LrgGroomGroundFunc: hair that lies on a pillow or on the floor */
static gboolean
find_bed (const gfloat *point,
          gfloat        above,
          gfloat       *out_push,
          gpointer      data)
{
	PersonHair *hair = data;
	gfloat      plane[4], over;
	guint       k;

	if (hair->skin == NULL || !find_outside (hair, point, above, plane, &over) || over < -0.08f)
		return FALSE;
	for (k = 0; k < 3; k++)
		out_push[k] = (above - over) * plane[k];
	return TRUE;
}

void
_lrg_person_hair_lie (PersonHair    *hair,
                      LrgEntity3D   *entity,
                      PersonSkin    *skin,
                      PersonOwnFunc  is_own,
                      gpointer       own_data)
{
	guint i, j, k;

	hair->skin = skin;
	for (i = 0; i < hair->tufts->len; i++)
	{
		Tuft           *t = &g_array_index (hair->tufts, Tuft, i);
		LrgGroomMotion *motion = lrg_groom_component_get_motion (t->fur);
		const gfloat   *points;
		guint           n = 0;

		if (t->below == NULL)
		{
			/* the first step settles them on it as it is at rest */
			lay_on (t, skin, hair->person);
			_lrg_groom_motion_set_ground (motion, find_ground, find_bed, hair);
			continue;
		}
		points = lrg_soft_thing_get_points (LRG_SOFT_THING (lrg_groom_motion_get_rods (motion)), &n);
		for (j = 0; j < t->below->len; j++)
		{
			Below   *it = &g_array_index (t->below, Below, j);
			gfloat   at[3], normal[3], far = 0.0f;

			_lrg_person_skin_get (skin, it->place, FALSE, at, normal);
			for (k = 0; k < 3; k++)
			{
				at[k] -= (it->radius + 0.002f) * normal[k];
				far += (at[k] - it->at[k]) * (at[k] - it->at[k]);
				it->at[k] = at[k];
			}
			/* most of a back is out of reach, and each ball that is there costs */
			if (!is_reached (points, n, at, it->radius + REACHES))
			{
				_lrg_groom_motion_take_ball (motion, it->number);
				it->number = 0;
				continue;
			}
			it->number = _lrg_groom_motion_put_ball (motion, it->number, it->shape, at, far > JUMP * JUMP);
		}
		look_round (hair, entity, LRG_SOFT_THING (lrg_groom_motion_get_rods (motion)), is_own, own_data);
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
